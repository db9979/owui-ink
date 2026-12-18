// SPDX-License-Identifier: MIT
// Einstiegspunkt. Stand: Speicher (NVS), WLAN, HTTP(S) und Ersteinrichtung laufen; Display (EPDiy),
// Touch, Tasten und Audio folgen mit dem Gerät in Phase 2 (siehe docs/hardware.md).
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <memory>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "board_plus.h"
#include "esp_http.h"
#include "file_store_esp.h"
#include "plus_hal.h"
#include "audio_esp.h"
#include "main_queue.h"
#include "nvs_flash.h"
#include "nvs_storage.h"
#include "owui/app_controller.h"
#include "owui/i18n.h"
#include "owui/provisioning.h"
#include "owui/reminders.h"
#include "owui_ui/ui.h"
#include "ota_esp.h"
#include "power_esp.h"
#include "wifi_net.h"

static const char* TAG = "owui-ink";

namespace {

class EspSystem : public owui::System {
public:
    explicit EspSystem(owui::esp::EspAudioOut& out) : out_(out) {}
    int64_t NowMs() const override { return esp_timer_get_time() / 1000; }
    int64_t UnixSeconds() const override {
        time_t t = time(nullptr);
        return t > 1700000000 ? static_cast<int64_t>(t) : 0;  // vor der ersten Zeitsynchronisation: unbekannt
    }
    uint32_t Random() override { return esp_random(); }
    void Restart() override { esp_restart(); }
    void PowerOff() override { plus_hal::PowerOff(); }  // Aus-Bild, Panel fertig, Tiefschlaf (kehrt nicht zurück)
    void Haptic(int) override { plus_hal::Pulse(); }  // fester kurzer Puls (Erinnerungen, Tasten)
    void SetVolume(int percent) override { out_.SetVolume(percent); }
    void SetFrontlight(int level, int warmth) override { plus_hal::SetFrontlightLevel(level, warmth); }
    void SetPowerMode(owui::PowerMode mode, bool deep) override { owui::esp::PowerSetMode(mode, deep); }

private:
    owui::esp::EspAudioOut& out_;
};

uint32_t TickMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void NoFlush(lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); }  // ohne Panel

// Passwort des Einrichtungs-WLANs: einmal zufällig, dann gleich (QR-Code bleibt gültig)
std::string SetupPassword(owui::Storage& s, owui::System& sys) {
    std::string pw = s.Get("ap_pass", "");
    if (pw.size() >= 8) return pw;
    const char* cons = "bdfgklmnprstvz";
    const char* vow = "aeiou";
    auto word = [&] {
        std::string w;
        for (int i = 0; i < 2; ++i) { w += cons[sys.Random() % 14]; w += vow[sys.Random() % 5]; }
        return w;
    };
    pw = word() + "-" + std::to_string(1000 + sys.Random() % 9000) + "-" + word();
    s.Set("ap_pass", pw);
    return pw;
}

// Uhr: Zeitzone aus den Einstellungen (POSIX-TZ), Uhrzeit und Datum in der Statuszeile, sobald SNTP gültig ist
void ClockTick(owui::ui::Ui& ui, owui::ui::DeviceStatus& status, const owui::System& sys) {
    static std::string tz;
    static int64_t last_min = -1;
    if (ui.settings().tz != tz) {
        tz = ui.settings().tz;
        setenv("TZ", tz.c_str(), 1);
        tzset();
        last_min = -1;
    }
    int64_t now = sys.UnixSeconds();
    if (!owui::AppController::ClockValid(now) || now / 60 == last_min) return;
    last_min = now / 60;
    std::string t, d;
    owui::FormatClock(now, owui::GetUiLang() == owui::UiLang::En, &t, &d);
    if (t == status.time && d == status.date) return;
    status.time = t;
    status.date = d;
    ui.SetDeviceStatus(status);
}

}  // namespace

extern "C" void app_main(void) {
    owui::esp::PlusBoard::EarlyWake();  // muss zuerst: kurzes Antippen der Power-Taste weckt nicht
    // Probelauf nach einem Update: erst gültig, wenn Oberfläche und Server laufen (sonst Rückfall)
    static owui::BootHealth health;
    owui::esp::OtaBootInit(health);
    owui::esp::MainQueueInit();
    if (nvs_flash_init() != ESP_OK) {  // Standard-NVS für den WLAN-Treiber
        nvs_flash_erase();
        nvs_flash_init();
    }
    static owui::esp::NvsStorage storage;
    if (!storage.Init()) ESP_LOGE(TAG, "Speicher (appdata) nicht verfügbar – Einstellungen gehen beim Neustart verloren");

    owui::AppConfig cfg;
    const bool configured = owui::LoadStoredConfig(storage, cfg);
    owui::SetUiLang(cfg.lang);
    ESP_LOGI(TAG, "OWUI Ink startet – %s", configured ? "eingerichtet" : "Ersteinrichtung");

    lv_init();
    lv_tick_set_cb(TickMs);
    constexpr int kW = 684, kH = 1216;
    const size_t fb_size = static_cast<size_t>(kW) * kH;  // L8: 1 Byte pro Pixel
    auto* fb = static_cast<uint8_t*>(heap_caps_malloc(fb_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!fb) fb = static_cast<uint8_t*>(malloc(fb_size));
    if (!fb) {
        ESP_LOGE(TAG, "Kein Speicher für den Framebuffer");
        return;
    }
    lv_display_t* disp = lv_display_create(kW, kH);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_L8);
    lv_display_set_buffers(disp, fb, nullptr, fb_size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, NoFlush);

    static owui::esp::EspHttp http;
    static owui::esp::EspAudioIn ain;
    static owui::esp::EspAudioOut aout;
    static EspSystem sys(aout);
    static owui::esp::SpiffsFileStore files;  // Offline-Speicher (Bücher, Chats, Listen)
    bool files_ok = files.Init();
    static owui::Platform platform{http, ain, aout, storage, sys, files_ok ? &files : nullptr};
    static owui::RefreshPlanner planner;
    static owui::esp::WifiNet wifi;
    if (!wifi.Init()) ESP_LOGE(TAG, "WLAN konnte nicht gestartet werden");
    owui::esp::PowerInit();  // Taktsenkung; voller Takt, bis die UI „Ruhe“ meldet

    static owui::AppController app(platform, cfg);
    static owui::ui::Ui ui(app, disp, &planner);
    app.on_change = [](uint32_t dirty) { ui.OnAppChange(dirty); };
    static owui::esp::PlusBoard board;
    std::string board_err;
    if (board.Init(&board_err)) {
        board.Attach(disp, &ui);
        owui::esp::AudioHardwareStart();  // BT-Audio-Chip im Hintergrund; ohne ihn läuft das Gerät stumm weiter
    } else {
        ESP_LOGE(TAG, "Hardware nicht bereit: %s", board_err.c_str());
    }

    static owui::ui::DeviceStatus status;
    status.setup_ssid = "OWUI-Ink-" + wifi.MacSuffix();
    status.setup_password = SetupPassword(storage, sys);
    static std::unique_ptr<owui::SetupFlow> setup;
    static int64_t restart_at = 0;

    if (configured) {
        static owui::LinkState link;
        wifi.on_link = [](bool up) {
            link.wifi_up = up;
            app.SetLinkState(link);
            status.ssid = up ? wifi.Ssid() : "";
            status.wifi_bars = up ? wifi.Bars() : 0;
            ui.SetDeviceStatus(status);
            if (up) {
                static bool sntp = false;
                if (!sntp) {
                    esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
                    sntp = esp_netif_sntp_init(&sc) == ESP_OK;
                }
                app.Start();
            }
        };
        wifi.Connect(owui::LoadWifi(storage));
        ui.EnableHubSync(true);  // Einstellungen, Schnellstart und Bericht mit dem Hub abgleichen
        // Updates übers Netz: nur mit eingebautem Schlüssel (firmware/ota_signing_key.pub)
        owui::ui::Updater upd;
        upd.public_key = owui::esp::OtaPublicKey();
        const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
        upd.max_size = next ? next->size : 0;
        upd.install = [](const owui::OtaManifest& m, std::function<void(bool, const std::string&)> done) {
            owui::esp::OtaInstallAsync(app.config().hub_url, m, std::move(done));
        };
        if (upd.public_key.empty()) ESP_LOGW(TAG, "Kein OTA-Schlüssel eingebaut – keine Updates übers Netz");
        ui.SetUpdater(std::move(upd));
        ui.SetDeviceStatus(status);
        ui.Show(owui::ui::Screen::Conversation);
    } else {
        setup = std::make_unique<owui::SetupFlow>(platform, "OWUI Ink " + wifi.MacSuffix());
        setup->join_wifi = [](const std::string& ssid, const std::string& pass) { wifi.Join(ssid, pass); };
        wifi.on_join = [](bool ok) { setup->OnWifiResult(ok); };
        setup->on_change = [] {
            status.setup_note = setup->Note();  // bei Kopplung über Konten mit dem Code fürs Hub
            status.setup_failed = setup->state() == owui::SetupFlow::State::Failed;
            ui.SetDeviceStatus(status);
            if (setup->state() == owui::SetupFlow::State::Done) restart_at = sys.NowMs() + 4000;  // Seite zeigt „Fertig“
        };
        setup->SetScanResults(wifi.Scan());
        if (!wifi.StartSetup(status.setup_ssid, status.setup_password, setup.get()))
            ESP_LOGE(TAG, "Einrichtungs-WLAN konnte nicht gestartet werden");
        ui.SetDeviceStatus(status);
        ui.Show(owui::ui::Screen::Setup);
    }
    health.UiReady(sys.NowMs());

    for (;;) {
        ui.Tick(sys.NowMs());
        if (setup) setup->Tick();  // Kopplung über Konten: beim Hub nach der Bestätigung fragen
        board.Poll(ui, status, sys.NowMs());
        ClockTick(ui, status, sys);
        if (!app.models().empty()) health.ServerReached(sys.NowMs());  // OpenWebUI hat geantwortet
        owui::esp::OtaHealthTick(health, sys.NowMs());
        if (restart_at && sys.NowMs() > restart_at) esp_restart();
        uint32_t wait = lv_timer_handler();
        // Wartezeit nutzen, um Antworten aus HTTP/WLAN/Webserver sofort abzuarbeiten
        // im Standby länger warten (Netz-Antworten wecken die Schleife trotzdem sofort)
        const uint32_t limit = owui::esp::PowerInStandby() ? 250 : 100;
        owui::esp::DrainMain(wait < 10 ? 10 : (wait > limit ? limit : wait));
    }
}
