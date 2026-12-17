// SPDX-License-Identifier: MIT
#include "file_store_esp.h"

#include <dirent.h>
#include <sys/stat.h>

#include <cstdio>

#include "esp_log.h"
#include "esp_spiffs.h"
#include "freertos/task.h"

namespace owui::esp {
namespace {
constexpr const char* kLabel = "assets";
constexpr const char* kBase = "/cache";
const char* TAG = "cache";

struct Lock {
    explicit Lock(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(m_); }
    SemaphoreHandle_t m_;
};
}  // namespace

std::string SpiffsFileStore::Path(std::string_view name) {
    return std::string(kBase) + "/" + std::string(name);
}

bool SpiffsFileStore::Init() {
    esp_vfs_spiffs_conf_t conf = {};
    conf.base_path = kBase;
    conf.partition_label = kLabel;
    conf.max_files = 4;
    conf.format_if_mount_failed = true;  // Partition war bisher ungenutzt; der Inhalt ist nur ein Cache
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPIFFS nicht eingehängt: %s", esp_err_to_name(err));
        return false;
    }
    size_t total = 0, used = 0;
    if (esp_spiffs_info(kLabel, &total, &used) != ESP_OK || total == 0) {
        ESP_LOGW(TAG, "SPIFFS unlesbar, wird formatiert");
        esp_spiffs_format(kLabel);
        if (esp_spiffs_info(kLabel, &total, &used) != ESP_OK) return false;
    }
    capacity_ = total;
    mu_ = xSemaphoreCreateMutex();
    wake_ = xSemaphoreCreateBinary();
    if (!mu_ || !wake_) return false;
    // niedrige Priorität: Flash-Schreiben bremst weder Oberfläche noch Netz
    if (xTaskCreate(&SpiffsFileStore::TaskMain, "cache_wr", 4096, this, 1, nullptr) != pdPASS) return false;
    ready_ = true;
    ESP_LOGI(TAG, "Offline-Speicher: %u KB, belegt %u KB", unsigned(total / 1024), unsigned(used / 1024));
    return true;
}

bool SpiffsFileStore::Read(std::string_view name, std::string& out) const {
    if (!ready_) return false;
    {
        Lock l(mu_);
        auto it = pending_.find(name);
        if (it != pending_.end()) {
            if (!it->second.data) return false;
            out = *it->second.data;
            return true;
        }
    }
    FILE* f = std::fopen(Path(name).c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[1024];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool SpiffsFileStore::Write(std::string_view name, std::string_view data) {
    if (!ready_) return false;
    {
        Lock l(mu_);
        Pending& p = pending_[std::string(name)];
        p.data = std::string(data);
        p.gen = ++gen_;
    }
    xSemaphoreGive(wake_);
    return true;
}

void SpiffsFileStore::Remove(std::string_view name) {
    if (!ready_) return;
    {
        Lock l(mu_);
        Pending& p = pending_[std::string(name)];
        p.data.reset();
        p.gen = ++gen_;
    }
    xSemaphoreGive(wake_);
}

std::vector<FileInfo> SpiffsFileStore::List() const {
    std::vector<FileInfo> out;
    if (!ready_) return out;
    std::map<std::string, size_t> files;
    if (DIR* d = opendir(kBase)) {
        while (dirent* e = readdir(d)) {
            struct stat st {};
            if (stat(Path(e->d_name).c_str(), &st) == 0) files[e->d_name] = static_cast<size_t>(st.st_size);
        }
        closedir(d);
    }
    {
        Lock l(mu_);
        for (const auto& [n, p] : pending_) {
            if (p.data) files[n] = p.data->size();
            else files.erase(n);
        }
    }
    for (auto& [n, s] : files) out.push_back({n, s});
    return out;
}

void SpiffsFileStore::TaskMain(void* self) { static_cast<SpiffsFileStore*>(self)->Run(); }

void SpiffsFileStore::Run() {
    for (;;) {
        xSemaphoreTake(wake_, portMAX_DELAY);
        for (;;) {
            std::string name;
            Pending job;
            {
                Lock l(mu_);
                if (pending_.empty()) break;
                auto it = pending_.begin();
                name = it->first;
                job = it->second;  // Kopie: Lesen sieht die Daten weiter, bis sie im Flash stehen
            }
            std::string path = Path(name);
            if (job.data) {
                FILE* f = std::fopen(path.c_str(), "wb");
                bool ok = f && std::fwrite(job.data->data(), 1, job.data->size(), f) == job.data->size();
                if (f) std::fclose(f);
                if (!ok) {
                    ESP_LOGW(TAG, "%s nicht geschrieben (voll?)", name.c_str());
                    std::remove(path.c_str());  // halbe Datei: lieber keine (der Index merkt es an der Größe)
                }
            } else {
                std::remove(path.c_str());
            }
            Lock l(mu_);
            auto it = pending_.find(name);
            if (it != pending_.end() && it->second.gen == job.gen) pending_.erase(it);  // sonst inzwischen neu
        }
    }
}

}  // namespace owui::esp
