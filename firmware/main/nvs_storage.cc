// SPDX-License-Identifier: MIT
#include "nvs_storage.h"

#include <cstdio>
#include <string>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace owui::esp {
namespace {

constexpr const char* kPart = "appdata";
constexpr const char* kNs = "owui";
const char* TAG = "storage";

// NVS erlaubt höchstens 15 Zeichen; längere Schlüssel (z. B. Lesezeichen "read:<chat-id>") → "#" + FNV-1a
std::string NvsKey(std::string_view k) {
    if (k.size() <= 15) return std::string(k);
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : k) h = (h ^ c) * 1099511628211ULL;
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%014llx", static_cast<unsigned long long>(h & 0x00FFFFFFFFFFFFFFULL));
    return buf;
}

}  // namespace

bool NvsStorage::Init() {
    esp_err_t err = nvs_flash_init_partition(kPart);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Partition %s wird neu angelegt", kPart);
        nvs_flash_erase_partition(kPart);
        err = nvs_flash_init_partition(kPart);
    }
    if (err != ESP_OK) return false;
    nvs_handle_t h = 0;
    if (nvs_open_from_partition(kPart, kNs, NVS_READWRITE, &h) != ESP_OK) return false;
    handle_ = h;
    return true;
}

std::string NvsStorage::Get(std::string_view key, std::string_view fallback) const {
    if (!handle_) return std::string(fallback);
    std::string k = NvsKey(key);
    size_t len = 0;
    if (nvs_get_blob(handle_, k.c_str(), nullptr, &len) != ESP_OK) return std::string(fallback);
    std::string out(len, '\0');
    if (nvs_get_blob(handle_, k.c_str(), out.data(), &len) != ESP_OK) return std::string(fallback);
    out.resize(len);
    return out;
}

void NvsStorage::Set(std::string_view key, std::string_view value) {
    if (!handle_) return;
    std::string k = NvsKey(key);
    esp_err_t err = value.empty() ? nvs_erase_key(handle_, k.c_str())
                                  : nvs_set_blob(handle_, k.c_str(), value.data(), value.size());
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    if (err == ESP_OK) err = nvs_commit(handle_);
    if (err != ESP_OK) ESP_LOGW(TAG, "Speichern von %s fehlgeschlagen: %s", k.c_str(), esp_err_to_name(err));
}

}  // namespace owui::esp
