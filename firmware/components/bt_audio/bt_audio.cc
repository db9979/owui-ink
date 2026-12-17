// SPDX-License-Identifier: MIT
// Nach bluetooth_audio.cc / bt_audio_codec.cc des Herstellers (MIT, siehe README.owui.md).
#include "bt_audio.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

#include "driver/i2s_std.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"

namespace bt_audio {
namespace {

const char* TAG = "bt_audio";
constexpr int kRetries = 3;
constexpr int kAckTimeoutMs = 1000;
constexpr int kSettleMs = 700;
constexpr int kDmaFrames = 240;

Config g_cfg;
std::atomic<State> g_state{State::Off};
i2s_chan_handle_t g_tx = nullptr, g_rx = nullptr;
std::mutex g_tx_mu, g_rx_mu;
bool g_pa = false;

bool Send(const char* s) {
    int n = uart_write_bytes(static_cast<uart_port_t>(g_cfg.uart_port), s, strlen(s));
    return n == static_cast<int>(strlen(s));
}

// Liest UART-Zeilen bis zum Ablauf; true bei "SET MODE 1", false bei ERROR/FAIL oder Zeitablauf.
// want_mode=false: nur auf Fehler achten und die ganze Zeit warten.
bool AwaitReply(int ms, bool want_mode, bool* error) {
    const int64_t end = esp_timer_get_time() + int64_t(ms) * 1000;
    static char line[128];
    static size_t len = 0;
    uint8_t buf[64];
    while (esp_timer_get_time() < end) {
        int n = uart_read_bytes(static_cast<uart_port_t>(g_cfg.uart_port), buf, sizeof buf, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; ++i) {
            char c = static_cast<char>(buf[i]);
            if (c == '\r' || c == '\n') {
                line[len] = 0;
                if (len) ESP_LOGD(TAG, "< %s", line);
                if (strstr(line, "ERROR") || strstr(line, "FAIL")) *error = true;
                const char* m = strstr(line, "SET MODE 1");
                bool ack = m && (m[10] == 0 || m[10] == ' ');
                len = 0;
                if (*error) return false;
                if (want_mode && ack) return true;
            } else if (c >= 32 && c < 127 && len + 1 < sizeof line) {
                line[len++] = c;
            }
        }
    }
    return false;
}

bool ApplyMode() {
    uart_flush_input(static_cast<uart_port_t>(g_cfg.uart_port));
    bool error = false;
    if (!Send("AT+RX=2\r\n")) return false;
    AwaitReply(kSettleMs, false, &error);
    if (error) return false;
    if (!Send("AT+MODE=1\r\n")) return false;
    return AwaitReply(kAckTimeoutMs, true, &error);
}

bool StartI2s() {
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_SLAVE);
    chan.dma_desc_num = 4;
    chan.dma_frame_num = kDmaFrames;
    chan.auto_clear_after_cb = true;  // ohne Daten sendet der DMA Stille
    if (i2s_new_channel(&chan, &g_tx, &g_rx) != ESP_OK) {
        ESP_LOGE(TAG, "I2S-Kanal nicht angelegt");
        g_tx = g_rx = nullptr;
        return false;
    }
    // Slave + 32 bit stereo wie beim Hersteller; BCLK kommt vom BT-Chip
    i2s_std_config_t std_cfg = {};
    std_cfg.clk_cfg.sample_rate_hz = static_cast<uint32_t>(g_cfg.sample_rate);
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_DEFAULT;
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    std_cfg.slot_cfg.data_bit_width = I2S_DATA_BIT_WIDTH_32BIT;
    std_cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO;
    std_cfg.slot_cfg.slot_mode = I2S_SLOT_MODE_STEREO;
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    std_cfg.slot_cfg.ws_width = I2S_DATA_BIT_WIDTH_32BIT;
    std_cfg.slot_cfg.ws_pol = false;
    std_cfg.slot_cfg.bit_shift = true;
#if SOC_I2S_HW_VERSION_2
    std_cfg.slot_cfg.left_align = true;
    std_cfg.slot_cfg.big_endian = false;
    std_cfg.slot_cfg.bit_order_lsb = false;
#endif
    std_cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    std_cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(g_cfg.bclk);
    std_cfg.gpio_cfg.ws = static_cast<gpio_num_t>(g_cfg.ws);
    std_cfg.gpio_cfg.dout = static_cast<gpio_num_t>(g_cfg.dout);
    std_cfg.gpio_cfg.din = static_cast<gpio_num_t>(g_cfg.din);
    esp_err_t err = i2s_channel_init_std_mode(g_tx, &std_cfg);
    if (err == ESP_OK) err = i2s_channel_init_std_mode(g_rx, &std_cfg);
    if (err == ESP_OK) err = i2s_channel_enable(g_tx);
    if (err == ESP_OK) err = i2s_channel_enable(g_rx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S-Start fehlgeschlagen: %s", esp_err_to_name(err));
        i2s_del_channel(g_tx);
        i2s_del_channel(g_rx);
        g_tx = g_rx = nullptr;
        return false;
    }
    return true;
}

void Worker(void*) {
    vTaskDelay(pdMS_TO_TICKS(kSettleMs));  // Versorgung nach dem Start beruhigen lassen
    bool ok = false;
    for (int attempt = 0; attempt <= kRetries && !ok; ++attempt) {
        ok = ApplyMode();
        if (!ok) {
            ESP_LOGW(TAG, "Audio-Modus nicht bestätigt (Versuch %d/%d)", attempt + 1, kRetries + 1);
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    if (ok) ok = StartI2s();
    g_state = ok ? State::Ready : State::Failed;
    if (ok)
        ESP_LOGI(TAG, "Audio bereit (I2S-Slave, %d Hz)", g_cfg.sample_rate);
    else
        ESP_LOGE(TAG, "Audio nicht verfügbar – Gerät läuft ohne Mikrofon und Lautsprecher");
    vTaskDelete(nullptr);
}

}  // namespace

void Start(const Config& cfg) {
    if (g_state != State::Off) return;
    g_cfg = cfg;
    SetPa(false);
    const auto port = static_cast<uart_port_t>(cfg.uart_port);
    uart_config_t uc = {};
    uc.baud_rate = 115200;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(port, 1024, 0, 0, nullptr, 0) != ESP_OK || uart_param_config(port, &uc) != ESP_OK ||
        uart_set_pin(port, cfg.uart_tx, cfg.uart_rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        ESP_LOGE(TAG, "UART zum Audio-Chip nicht verfügbar");
        g_state = State::Failed;
        return;
    }
    g_state = State::Starting;
    if (xTaskCreate(Worker, "bt_audio_init", 4096, nullptr, 4, nullptr) != pdPASS) g_state = State::Failed;
}

State GetState() { return g_state; }

bool WaitReady(int timeout_ms) {
    const int64_t end = esp_timer_get_time() + int64_t(timeout_ms) * 1000;
    while (g_state == State::Starting && esp_timer_get_time() < end) vTaskDelay(pdMS_TO_TICKS(20));
    return g_state == State::Ready;
}

void SetPa(bool on) {
    if (on == g_pa && on) return;
    g_pa = on;
    if (g_cfg.set_pa) g_cfg.set_pa(on);
}

int Write(const int16_t* mono, int samples, int volume) {
    std::lock_guard<std::mutex> lock(g_tx_mu);
    if (g_state != State::Ready || !g_tx || samples <= 0) return 0;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    const int64_t factor = static_cast<int64_t>((volume / 100.0) * (volume / 100.0) * 65536);
    static std::vector<int32_t> buf;
    buf.resize(static_cast<size_t>(samples) * 2);
    for (int i = 0; i < samples; ++i) {
        int64_t v = int64_t(mono[i]) * factor;
        int32_t s = v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : static_cast<int32_t>(v);
        buf[size_t(i) * 2] = s;
        buf[size_t(i) * 2 + 1] = s;
    }
    SetPa(true);
    size_t written = 0;
    esp_err_t err = i2s_channel_write(g_tx, buf.data(), buf.size() * sizeof(int32_t), &written, 1000);
    if (err != ESP_OK) ESP_LOGW(TAG, "I2S-Schreiben: %s", esp_err_to_name(err));
    return static_cast<int>(written / (2 * sizeof(int32_t)));
}

int ReadMic(int16_t* mono, int frames) {
    std::lock_guard<std::mutex> lock(g_rx_mu);
    if (g_state != State::Ready || !g_rx || frames <= 0) return 0;
    static std::vector<int32_t> buf;
    buf.resize(static_cast<size_t>(frames) * 2);  // links Mikrofon, rechts Rücksignal
    size_t got = 0;
    if (i2s_channel_read(g_rx, buf.data(), buf.size() * sizeof(int32_t), &got, 250) != ESP_OK && got == 0) return 0;
    int n = static_cast<int>(got / (2 * sizeof(int32_t)));
    for (int i = 0; i < n; ++i) {
        int32_t v = buf[size_t(i) * 2] >> 12;
        mono[i] = v > INT16_MAX ? INT16_MAX : v < -INT16_MAX ? -INT16_MAX : static_cast<int16_t>(v);
    }
    return n;
}

}  // namespace bt_audio
