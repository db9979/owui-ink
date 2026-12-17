// SPDX-License-Identifier: MIT
#include "audio_esp.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "bt_audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/idf_additions.h"
#include "main_queue.h"
#include "minimp3.h"
#include "plus_hal.h"

namespace owui::esp {
namespace {

const char* TAG = "audio_esp";
constexpr int kRate = 16000;
constexpr size_t kMaxSamples = 60 * kRate;  // höchstens 60 s Aufnahme
constexpr int kChunk = 320;                 // 20 ms

bool SetPa(bool on) { return plus_hal::SetAudioAmplifier(on); }

void PutLe(std::string& s, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}

}  // namespace

void AudioHardwareStart() {
    bt_audio::Config cfg;
    cfg.sample_rate = kRate;
    cfg.set_pa = SetPa;
    bt_audio::Start(cfg);
}

// ---------- Aufnahme ----------

void EspAudioIn::Start() {
    if (recording_) return;
    if (!buf_) {
        buf_ = static_cast<int16_t*>(heap_caps_malloc(kMaxSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!buf_) {
            ESP_LOGE(TAG, "Kein Speicher für die Aufnahme");
            return;
        }
    }
    if (bt_audio::GetState() != bt_audio::State::Ready)
        ESP_LOGW(TAG, "Aufnahme, aber Audio-Chip nicht bereit (Zustand %d)", static_cast<int>(bt_audio::GetState()));
    n_ = 0;
    level_ = 0;
    stopped_ = false;
    recording_ = true;
    if (!task_) {
        if (xTaskCreatePinnedToCoreWithCaps(Task, "mic", 4096, this, 6, &task_, tskNO_AFFINITY,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGE(TAG, "Aufnahme-Task nicht gestartet");
            task_ = nullptr;
            recording_ = false;
            stopped_ = true;
            return;
        }
    } else {
        xTaskNotifyGive(task_);
    }
}

void EspAudioIn::Task(void* self) { static_cast<EspAudioIn*>(self)->Run(); }

void EspAudioIn::Run() {
    int16_t chunk[kChunk];
    for (;;) {
        double sum = 0;
        int count = 0;
        while (recording_) {
            int got = bt_audio::ReadMic(chunk, kChunk);
            if (got <= 0) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            size_t at = n_;
            int take = static_cast<int>(std::min<size_t>(got, kMaxSamples - at));
            if (take > 0) {
                memcpy(buf_ + at, chunk, take * sizeof(int16_t));
                n_ = at + take;
            }
            for (int i = 0; i < got; ++i) sum += double(chunk[i]) * chunk[i];
            count += got;
            if (count >= kRate / 10) {  // ~100 ms
                level_ = static_cast<float>(std::sqrt(sum / count) / 32768.0);
                sum = 0;
                count = 0;
            }
        }
        stopped_ = true;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

std::string EspAudioIn::StopAndTakeWav() {
    if (!recording_ && stopped_ && n_ == 0) return {};
    recording_ = false;
    for (int i = 0; i < 50 && !stopped_; ++i) vTaskDelay(pdMS_TO_TICKS(10));  // laufendes Lesen abwarten
    level_ = -1;
    size_t n = n_;
    n_ = 0;
    if (n == 0 || !buf_) return {};
    const uint32_t data = static_cast<uint32_t>(n * 2);
    std::string wav;
    wav.reserve(44 + data);
    wav += "RIFF";
    PutLe(wav, 36 + data, 4);
    wav += "WAVEfmt ";
    PutLe(wav, 16, 4);
    PutLe(wav, 1, 2);  // PCM
    PutLe(wav, 1, 2);  // mono
    PutLe(wav, kRate, 4);
    PutLe(wav, kRate * 2, 4);
    PutLe(wav, 2, 2);
    PutLe(wav, 16, 2);
    wav += "data";
    PutLe(wav, data, 4);
    wav.append(reinterpret_cast<const char*>(buf_), data);
    ESP_LOGI(TAG, "Aufnahme: %.1f s", n / double(kRate));
    return wav;
}

float EspAudioIn::Level() const { return recording_ ? level_.load() : -1.f; }

// ---------- Wiedergabe ----------

void EspAudioOut::Enqueue(std::string mp3) {
    if (mp3.empty()) return;
    {
        std::lock_guard<std::mutex> lock(mu_);
        queue_.push_back(std::move(mp3));
        pending_ = pending_ + 1;
    }
    if (!task_) {
        // Der Decoder braucht viel Stack (minimp3: ~16 KB Scratch), darum im PSRAM
        if (xTaskCreatePinnedToCoreWithCaps(Task, "speaker", 32 * 1024, this, 6, &task_, tskNO_AFFINITY,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGE(TAG, "Wiedergabe-Task nicht gestartet");
            task_ = nullptr;
            std::lock_guard<std::mutex> lock(mu_);
            queue_.clear();
            pending_ = 0;
            PostToMain([this] { if (on_idle) on_idle(); });
            return;
        }
    } else {
        xTaskNotifyGive(task_);
    }
}

void EspAudioOut::Stop() {
    std::lock_guard<std::mutex> lock(mu_);
    gen_ = gen_ + 1;  // laufender Clip bricht nach dem aktuellen Block ab
    pending_ = pending_ - queue_.size();
    queue_.clear();
}

void EspAudioOut::Task(void* self) { static_cast<EspAudioOut*>(self)->Run(); }

void EspAudioOut::Run() {
    for (;;) {
        std::string mp3;
        uint32_t gen;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!queue_.empty()) {
                mp3 = std::move(queue_.front());
                queue_.pop_front();
            }
            gen = gen_;
        }
        if (mp3.empty()) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (!bt_audio::WaitReady(5000))
            ESP_LOGW(TAG, "Audio-Chip nicht bereit – Clip wird übersprungen");
        else
            PlayOne(mp3, gen);
        bool idle;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (pending_ > 0) pending_ = pending_ - 1;
            idle = pending_ == 0;
        }
        if (idle) {
            bt_audio::SetPa(false);
            PostToMain([this] {
                if (pending_ == 0 && on_idle) on_idle();
            });
        }
    }
}

void EspAudioOut::PlayOne(const std::string& mp3, uint32_t gen) {
    static mp3dec_t dec;
    mp3dec_init(&dec);
    static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    static int16_t out[MINIMP3_MAX_SAMPLES_PER_FRAME * 2];
    const auto* p = reinterpret_cast<const uint8_t*>(mp3.data());
    size_t left = mp3.size();
    double pos = 0;  // Leseposition (Quellabtastwerte) für die Umrechnung auf 16 kHz
    int16_t prev = 0;
    while (left > 0 && gen == gen_) {
        mp3dec_frame_info_t info;
        int samples = mp3dec_decode_frame(&dec, p, static_cast<int>(left), pcm, &info);
        if (info.frame_bytes <= 0) break;
        p += info.frame_bytes;
        left -= static_cast<size_t>(info.frame_bytes);
        if (samples <= 0 || info.hz <= 0) continue;
        const int ch = info.channels > 1 ? 2 : 1;
        // mono mischen
        for (int i = 0; i < samples; ++i)
            pcm[i] = ch == 2 ? static_cast<int16_t>((int(pcm[2 * i]) + pcm[2 * i + 1]) / 2) : pcm[i];
        // linear auf 16 kHz (prev = letzter Wert des vorigen Blocks)
        const double step = double(info.hz) / kRate;
        int n = 0;
        while (pos < samples && n < MINIMP3_MAX_SAMPLES_PER_FRAME * 2) {
            int i = static_cast<int>(pos);
            double f = pos - i;
            int a = i == 0 ? prev : pcm[i - 1];
            int b = pcm[i];
            out[n++] = static_cast<int16_t>(a + (b - a) * f);
            pos += step;
        }
        pos -= samples;
        prev = pcm[samples - 1];
        for (int off = 0; off < n && gen == gen_;) {
            int w = bt_audio::Write(out + off, std::min(n - off, 1024), volume_);
            if (w <= 0) return;
            off += w;
        }
    }
}

}  // namespace owui::esp
