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

AudioStatus EspAudioOut::Status() const {
    switch (bt_audio::GetState()) {
        case bt_audio::State::Ready: return AudioStatus::Ready;
        case bt_audio::State::Starting: return AudioStatus::Starting;
        case bt_audio::State::Failed: return AudioStatus::Failed;
        case bt_audio::State::Off: break;
    }
    return AudioStatus::Unknown;
}

bool EspAudioOut::Emit(const int16_t* mono, int samples, int hz, uint32_t gen) {
    static int16_t out[MINIMP3_MAX_SAMPLES_PER_FRAME * 2];
    if (samples <= 0 || hz <= 0) return true;
    // linear auf 16 kHz (rs_prev_ = letzter Wert des vorigen Blocks)
    const double step = double(hz) / kRate;
    int n = 0;
    while (rs_pos_ < samples && n < MINIMP3_MAX_SAMPLES_PER_FRAME * 2) {
        int i = static_cast<int>(rs_pos_);
        double f = rs_pos_ - i;
        int a = i == 0 ? rs_prev_ : mono[i - 1];
        int b = mono[i];
        out[n++] = static_cast<int16_t>(a + (b - a) * f);
        rs_pos_ += step;
    }
    rs_pos_ -= samples;
    if (rs_pos_ < 0) rs_pos_ = 0;
    rs_prev_ = mono[samples - 1];
    for (int off = 0; off < n;) {
        if (gen != gen_) return false;
        int w = bt_audio::Write(out + off, std::min(n - off, 1024), volume_);
        if (w <= 0) return false;
        off += w;
    }
    return true;
}

void EspAudioOut::PlayOne(const std::string& data, uint32_t gen) {
    rs_pos_ = 0;
    rs_prev_ = 0;
    if (data.size() > 44 && data.compare(0, 4, "RIFF") == 0 && data.compare(8, 4, "WAVE") == 0) {
        PlayWav(data, gen);
        return;
    }
    static mp3dec_t dec;
    mp3dec_init(&dec);
    static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    const auto* p = reinterpret_cast<const uint8_t*>(data.data());
    size_t left = data.size();
    while (left > 0 && gen == gen_) {
        mp3dec_frame_info_t info;
        int samples = mp3dec_decode_frame(&dec, p, static_cast<int>(left), pcm, &info);
        if (info.frame_bytes <= 0) break;
        p += info.frame_bytes;
        left -= static_cast<size_t>(info.frame_bytes);
        if (samples <= 0 || info.hz <= 0) continue;
        if (info.channels > 1)  // mono mischen
            for (int i = 0; i < samples; ++i) pcm[i] = static_cast<int16_t>((int(pcm[2 * i]) + pcm[2 * i + 1]) / 2);
        if (!Emit(pcm, samples, info.hz, gen)) return;
    }
}

// WAV (16 bit PCM, mono oder stereo): Chunks durchsuchen, in Blöcken ausgeben (Audio-Test)
void EspAudioOut::PlayWav(const std::string& wav, uint32_t gen) {
    auto u16 = [&](size_t o) { return uint32_t(uint8_t(wav[o])) | uint32_t(uint8_t(wav[o + 1])) << 8; };
    auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
    int channels = 1, hz = kRate, bits = 16;
    size_t pos = 12, data = 0, data_len = 0;
    while (pos + 8 <= wav.size()) {
        uint32_t len = u32(pos + 4);
        if (wav.compare(pos, 4, "fmt ") == 0 && pos + 24 <= wav.size()) {
            channels = static_cast<int>(u16(pos + 10));
            hz = static_cast<int>(u32(pos + 12));
            bits = static_cast<int>(u16(pos + 22));
        } else if (wav.compare(pos, 4, "data") == 0) {
            data = pos + 8;
            data_len = std::min<size_t>(len, wav.size() - data);
            break;
        }
        pos += 8 + len + (len & 1);
    }
    if (!data || bits != 16 || channels < 1 || channels > 2) {
        ESP_LOGW(TAG, "WAV nicht abspielbar (%d bit, %d Kanäle)", bits, channels);
        return;
    }
    static int16_t block[1024];
    const size_t frame = size_t(channels) * 2;
    for (size_t off = 0; off + frame <= data_len && gen == gen_;) {
        int n = 0;
        for (; n < 1024 && off + frame <= data_len; ++n, off += frame) {
            int v = static_cast<int16_t>(u16(data + off));
            if (channels == 2) v = (v + static_cast<int16_t>(u16(data + off + 2))) / 2;
            block[n] = static_cast<int16_t>(v);
        }
        if (!Emit(block, n, hz, gen)) return;
    }
}

}  // namespace owui::esp
