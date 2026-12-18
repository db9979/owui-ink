// SPDX-License-Identifier: MIT
#include "board_plus.h"

#include <atomic>
#include <cstring>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "plus_hal.h"

namespace owui::esp {
namespace {

const char* TAG = "board";
constexpr int kW = plus_hal::kLogicalWidth;    // 684
constexpr int kH = plus_hal::kLogicalHeight;   // 1216
constexpr int kNW = plus_hal::kNativeWidth;    // 1216
constexpr size_t kGrayBytes = size_t(plus_hal::kNativeWidth) * plus_hal::kNativeHeight / 2;
constexpr gpio_num_t kBootKey = GPIO_NUM_61;   // BOOT/KI-Taste, low aktiv

uint8_t* g_gray = nullptr;
ui::Ui* g_ui = nullptr;
uint32_t g_revision = 0;
bool g_pending = false;      // Bild wartet, weil das Panel noch zeichnet
bool g_pending_full = false;
const uint8_t* g_fb = nullptr;

// Hochformat L8 (0 schwarz … 255 weiß) → natives Querformat 4 bpp: logisch (x, y) → physisch (y, 683 − x),
// gerades physisches x im unteren Halbbyte.
void Convert(const uint8_t* fb) {
    for (int y = 0; y < kH; ++y) {
        const uint8_t* row = fb + size_t(y) * kW;
        const int px = y;
        const int shift = (px & 1) ? 4 : 0;
        const uint8_t keep = static_cast<uint8_t>(~(0x0F << shift));
        for (int x = 0; x < kW; ++x) {
            const int py = kW - 1 - x;
            uint8_t& b = g_gray[(size_t(py) * kNW + px) / 2];
            b = static_cast<uint8_t>((b & keep) | ((row[x] >> 4) << shift));
        }
    }
}

bool Submit(bool full) {
    Convert(g_fb);
    std::string err;
    if (plus_hal::QueueGray4(g_gray, full, ++g_revision, &err)) return true;
    if (!err.empty()) ESP_LOGW(TAG, "Bild abgelehnt: %s", err.c_str());
    return false;
}

void Flush(lv_display_t* d, const lv_area_t*, uint8_t* px) {
    if (lv_display_flush_is_last(d)) {
        g_fb = px;
        bool full = g_ui && g_ui->refresh_hint() == RefreshMode::Full;
        if (plus_hal::DisplayBusy() || !Submit(full)) {
            g_pending = true;  // nächster Poll reicht das neueste Bild nach
            g_pending_full = g_pending_full || full;
        } else {
            g_pending = false;
            g_pending_full = false;
        }
    }
    lv_display_flush_ready(d);
}

void ReadTouch(lv_indev_t*, lv_indev_data_t* data) {
    int x = 0, y = 0;
    bool down = plus_hal::ReadPointer(&x, &y);
    data->point.x = static_cast<int32_t>(x);
    data->point.y = static_cast<int32_t>(y);
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

}  // namespace

void PlusBoard::EarlyWake() { plus_hal::EarlyWakeGate(); }

bool PlusBoard::Init(std::string* error) {
    g_gray = static_cast<uint8_t*>(heap_caps_malloc(kGrayBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_gray) {
        if (error) *error = "kein PSRAM für das Panelbild";
        return false;
    }
    std::memset(g_gray, 0xFF, kGrayBytes);
    ready_ = plus_hal::Init(error);
    if (ready_) ESP_LOGI(TAG, "Metalio E-Ink4 Plus bereit");
    return ready_;
}

void PlusBoard::Attach(lv_display_t* disp, ui::Ui* ui) {
    g_ui = ui;
    lv_display_set_flush_cb(disp, Flush);
    lv_indev_t* touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, ReadTouch);
}

void PlusBoard::Poll(ui::Ui& ui, ui::DeviceStatus& status, int64_t now_ms) {
    if (!ready_) return;
    if (g_pending && g_fb && !plus_hal::DisplayBusy() && Submit(g_pending_full)) {
        g_pending = false;
        g_pending_full = false;
    }
    // Akku und USB-Strom (alle 30 s, auch im Standby; plus_hal liest höchstens alle 10 s)
    if (now_ms >= battery_due_) {
        battery_due_ = now_ms + 30000;
        plus_hal::PowerInfo p;
        if (plus_hal::ReadPower(&p)) {
            bool changed = p.percent != status.battery || p.usb != status.docked || p.charging != status.charging;
            status.battery = p.percent;
            status.docked = p.usb;  // Dock oder Kabel: Regeln „im Dock“ greifen
            status.charging = p.charging;
            status.battery_ma = p.ma;
            status.battery_mv = p.mv;
            status.power_known = true;
            if (changed) ui.SetDeviceStatus(status);  // sichtbar: Akku, Dock
            else ui.SetPowerReading(status);          // nur Messwerte, kein Neuzeichnen
        }
    }
    // Bereitschaft über die Power-Taste: UI meldet dann den Energiezustand „standby“
    const bool hw_standby = plus_hal::IsStandby();
    if (hw_standby != status.standby) {
        status.standby = hw_standby;
        ui.SetPowerReading(status);
    }
    if (hw_standby) return;  // plus_hal zeigt das Bereitschaftsbild; Eingaben ruhen

    // BOOT halten = sprechen (30 ms entprellt; plus_hal liefert nur Klicks)
    bool raw = gpio_get_level(kBootKey) == 0;
    if (raw != talk_raw_) { talk_raw_ = raw; talk_since_ = now_ms; }
    if (raw != talk_down_ && now_ms - talk_since_ >= 30) {
        talk_down_ = raw;
        ui.OnKey(ui::Key::Talk, talk_down_);
    }
    for (int d = plus_hal::PollVolumeDelta(); d != 0; d += d > 0 ? -1 : 1) {
        ui::Key k = d > 0 ? ui::Key::VolUp : ui::Key::VolDown;
        ui.OnKey(k, true);
        ui.OnKey(k, false);
    }
    for (int ex, ey; plus_hal::PollEdgeTouch(&ex, &ey);) ui.OnEdgeTouch(ex, ey);  // Rahmentasten messen
    if (plus_hal::PollPowerOff()) ui.Show(ui::Screen::PowerMenu);  // 5 s gehalten: Ausschalten-Menü
}

}  // namespace owui::esp
