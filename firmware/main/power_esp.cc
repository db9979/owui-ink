// SPDX-License-Identifier: MIT
#include "power_esp.h"

#include "esp_log.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "plus_hal.h"
#include "sdkconfig.h"

namespace owui::esp {

namespace {
const char* TAG = "power";
esp_pm_lock_handle_t g_cpu = nullptr;  // voller Takt, solange die UI aktiv ist
bool g_held = false, g_pm = false, g_light_sleep = false;
int g_min_mhz = 0;
PowerMode g_mode = PowerMode::Active;

bool Configure(bool light_sleep) {
    esp_pm_config_t cfg = {};
    cfg.max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
    cfg.min_freq_mhz = g_min_mhz;
    cfg.light_sleep_enable = light_sleep;
    esp_err_t err = esp_pm_configure(&cfg);
    if (err != ESP_OK) ESP_LOGW(TAG, "esp_pm_configure(%d-%d MHz, light_sleep=%d): %s", g_min_mhz,
                                CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, int(light_sleep), esp_err_to_name(err));
    return err == ESP_OK;
}

void Hold(bool on) {
    if (!g_cpu || on == g_held) return;
    on ? esp_pm_lock_acquire(g_cpu) : esp_pm_lock_release(g_cpu);
    g_held = on;
}
}  // namespace

void PowerInit() {
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ui_active", &g_cpu) != ESP_OK) g_cpu = nullptr;
    Hold(true);
    // Untergrenze: 80 MHz hält den APB-Takt für Anzeige, Licht-PWM und I2S stabil; sonst die nächste mögliche
    for (int mhz : {80, 160, 40}) {
        g_min_mhz = mhz;
        if (Configure(false)) {
            g_pm = true;
            break;
        }
    }
    ESP_LOGI(TAG, "Taktsenkung %s (%d-%d MHz)", g_pm ? "an" : "nicht verfügbar", g_min_mhz,
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
}

void PowerSetMode(PowerMode mode, bool deep) {
    const bool standby = mode == PowerMode::Standby;
    Hold(mode == PowerMode::Active);
    if (standby != (g_mode == PowerMode::Standby)) {
        esp_wifi_set_ps(standby ? WIFI_PS_MAX_MODEM : WIFI_PS_MIN_MODEM);
        plus_hal::SetTouchIdlePoll(standby ? 200 : 20);
    }
    const bool light_sleep = g_pm && standby && deep;
    if (light_sleep != g_light_sleep && Configure(light_sleep)) g_light_sleep = light_sleep;
    if (mode != g_mode)
        ESP_LOGI(TAG, "Energie: %s%s", PowerModeName(mode), g_light_sleep ? " (Light-Sleep)" : "");
    g_mode = mode;
}

bool PowerInStandby() { return g_mode == PowerMode::Standby; }

}  // namespace owui::esp
