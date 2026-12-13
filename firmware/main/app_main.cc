// SPDX-License-Identifier: MIT
// Einstiegspunkt. Stand Phase 1: Kern + Oberfläche laufen mit Platzhalter-Plattform und einem
// Framebuffer im PSRAM. Display-Treiber (EPDiy), Touch, Audio und Netz folgen in Phase 2,
// sobald das Gerät da ist (siehe docs/konzept.md).
#include <cstdint>
#include <cstdlib>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "owui/app_controller.h"
#include "owui/i18n.h"
#include "owui_ui/ui.h"
#include "ota_esp.h"

static const char* TAG = "owui-ink";

namespace {

// Platzhalter bis Phase 2: kein Netz, kein Audio, Einstellungen nur im RAM.
class NoHttp : public owui::Http {
public:
    uint32_t Send(owui::HttpRequest, owui::HttpHandlers h) override {
        if (h.on_done) h.on_done(owui::HttpError::Connect);
        return ++next_;
    }
    void Cancel(uint32_t) override {}
private:
    uint32_t next_ = 0;
};
class NoAudioIn : public owui::AudioIn {
public:
    void Start() override {}
    std::string StopAndTakeWav() override { return {}; }
};
class NoAudioOut : public owui::AudioOut {
public:
    void Enqueue(std::string) override {}
    void Stop() override {}
    bool Busy() const override { return false; }
};
class RamStorage : public owui::Storage {
public:
    std::string Get(std::string_view, std::string_view fb) const override { return std::string(fb); }
    void Set(std::string_view, std::string_view) override {}
};
class EspSystem : public owui::System {
public:
    int64_t NowMs() const override { return esp_timer_get_time() / 1000; }
    int64_t UnixSeconds() const override { return 0; }
    uint32_t Random() override { return esp_random(); }
};

uint32_t TickMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    // Phase 2: Bereich über den RefreshPlanner an EPDiy übergeben.
    lv_display_flush_ready(d);
}

}  // namespace

extern "C" void app_main(void) {
    // Probelauf nach einem Update: erst gültig, wenn Oberfläche und Server laufen (sonst Rückfall)
    static owui::BootHealth health;
    owui::esp::OtaBootInit(health);
    owui::SetUiLang(owui::UiLang::De);
    ESP_LOGI(TAG, "OWUI Ink startet – %s", owui::Tr(owui::StrId::HoldToTalk));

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
    lv_display_set_flush_cb(disp, Flush);

    static NoHttp http;
    static NoAudioIn ain;
    static NoAudioOut aout;
    static RamStorage storage;
    static EspSystem sys;
    static owui::Platform platform{http, ain, aout, storage, sys};
    static owui::RefreshPlanner planner;
    static owui::AppController app(platform, owui::AppConfig{});
    static owui::ui::Ui ui(app, disp, &planner);
    app.on_change = [](uint32_t dirty) { ui.OnAppChange(dirty); };
    ui.Show(owui::ui::Screen::Setup);
    health.UiReady(sys.NowMs());

    for (;;) {
        ui.Tick(sys.NowMs());
        if (!app.models().empty()) health.ServerReached(sys.NowMs());  // OpenWebUI hat geantwortet
        owui::esp::OtaHealthTick(health, sys.NowMs());
        uint32_t wait = lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(wait < 10 ? 10 : (wait > 100 ? 100 : wait)));
    }
}
