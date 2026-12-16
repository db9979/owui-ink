// SPDX-License-Identifier: MIT
#include "ota_esp.h"

#include <vector>

#include "esp_app_desc.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_crt_bundle.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "main_queue.h"

namespace owui::esp {
namespace {
const char* TAG = "owui-ota";
}

const char* OtaPublicKey() { return OWUI_OTA_PUBLIC_KEY; }

const char* ToString(OtaInstallResult r) {
    switch (r) {
        case OtaInstallResult::Ok: return "ok";
        case OtaInstallResult::Rejected: return "rejected";
        case OtaInstallResult::Network: return "network";
        case OtaInstallResult::Flash: return "flash";
        case OtaInstallResult::Verify: return "verify";
    }
    return "?";
}

void OtaBootInit(BootHealth& health) {
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    bool pending = running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
                   state == ESP_OTA_IMG_PENDING_VERIFY;
    if (pending) ESP_LOGW(TAG, "Neues Image läuft auf Probe (%s)", esp_app_get_description()->version);
    health.Start(pending, 0);
}

void OtaHealthTick(BootHealth& health, int64_t now_ms) {
    switch (health.Tick(now_ms)) {
        case BootHealth::Decision::MarkValid:
            ESP_LOGI(TAG, "Update gesund – als gültig markiert");
            esp_ota_mark_app_valid_cancel_rollback();
            break;
        case BootHealth::Decision::Rollback:
            ESP_LOGE(TAG, "Update erreicht den Server nicht – zurück zur alten Version");
            esp_ota_mark_app_invalid_rollback_and_reboot();
            break;
        case BootHealth::Decision::Nothing: break;
    }
}

OtaInstallResult OtaInstall(const std::string& base_url, const OtaManifest& m, OtaCheck* check_out) {
    const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
    if (!target) return OtaInstallResult::Flash;
    OtaCheck check = CheckOtaManifest(m, esp_app_get_description()->version, OtaPublicKey(), target->size);
    if (check_out) *check_out = check;
    if (check != OtaCheck::Ok) {
        ESP_LOGW(TAG, "Update abgelehnt: %s", ToString(check));
        return OtaInstallResult::Rejected;
    }
    std::string url = m.url.rfind("http", 0) == 0 ? m.url : base_url + m.url;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.timeout_ms = 15000;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (!http) return OtaInstallResult::Network;
    OtaInstallResult result = OtaInstallResult::Ok;
    esp_ota_handle_t ota = 0;
    OtaImageVerifier verify(m);
    std::vector<char> buf(4096);
    if (esp_http_client_open(http, 0) != ESP_OK || esp_http_client_fetch_headers(http) < 0 ||
        esp_http_client_get_status_code(http) != 200) {
        result = OtaInstallResult::Network;
    } else if (esp_ota_begin(target, m.size, &ota) != ESP_OK) {
        result = OtaInstallResult::Flash;
    } else {
        for (;;) {
            int n = esp_http_client_read(http, buf.data(), int(buf.size()));
            if (n < 0) { result = OtaInstallResult::Network; break; }
            if (n == 0) break;
            if (!verify.Feed(buf.data(), size_t(n))) { result = OtaInstallResult::Verify; break; }
            if (esp_ota_write(ota, buf.data(), size_t(n)) != ESP_OK) { result = OtaInstallResult::Flash; break; }
        }
        if (result == OtaInstallResult::Ok && verify.Finish() != OtaImageVerifier::Result::Ok)
            result = OtaInstallResult::Verify;  // Prüfsumme passt nicht zum signierten Manifest
        if (result == OtaInstallResult::Ok) {
            if (esp_ota_end(ota) != ESP_OK || esp_ota_set_boot_partition(target) != ESP_OK)
                result = OtaInstallResult::Flash;
        } else {
            esp_ota_abort(ota);
        }
    }
    esp_http_client_close(http);
    esp_http_client_cleanup(http);
    ESP_LOGI(TAG, "Update %s: %s", m.version.c_str(), ToString(result));
    return result;
}

namespace {
struct InstallJob {
    std::string base_url;
    OtaManifest m;
    std::function<void(bool, const std::string&)> done;
};

void InstallTask(void* arg) {
    auto* job = static_cast<InstallJob*>(arg);
    OtaCheck check = OtaCheck::Ok;
    OtaInstallResult r = OtaInstall(job->base_url, job->m, &check);
    if (r == OtaInstallResult::Ok) {
        ESP_LOGI(TAG, "Update %s installiert – Neustart", job->m.version.c_str());
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
    std::string why = r == OtaInstallResult::Rejected ? ToString(check) : ToString(r);
    ESP_LOGW(TAG, "Update %s fehlgeschlagen: %s", job->m.version.c_str(), why.c_str());
    auto done = std::move(job->done);
    delete job;
    PostToMain([done, why] { if (done) done(false, why); });
    vTaskDelete(nullptr);
}
}  // namespace

void OtaInstallAsync(const std::string& base_url, const OtaManifest& m,
                     std::function<void(bool ok, const std::string& why)> done) {
    auto* job = new InstallJob{base_url, m, std::move(done)};
    // TLS und Flash-Schreiben brauchen Stack; eigene Task, damit die Oberfläche weiterläuft
    if (xTaskCreate(InstallTask, "owui-ota", 8192, job, 5, nullptr) != pdPASS) {
        auto d = std::move(job->done);
        delete job;
        if (d) d(false, "task");
    }
}

}  // namespace owui::esp
