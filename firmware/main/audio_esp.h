// SPDX-License-Identifier: MIT
// Mikrofon und Lautsprecher am Gerät (über components/bt_audio). Aufnahme und Wiedergabe laufen in eigenen
// Tasks; on_idle kommt über main_queue in der UI-Schleife an.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "owui/platform.h"

namespace owui::esp {

// Startet den BT-Audio-Chip im Hintergrund (Verstärker über plus_hal).
void AudioHardwareStart();

class EspAudioIn : public AudioIn {
public:
    void Start() override;
    std::string StopAndTakeWav() override;
    float Level() const override;

private:
    static void Task(void* self);
    void Run();
    std::atomic<bool> recording_{false};
    std::atomic<bool> stopped_{true};
    std::atomic<float> level_{-1};
    int16_t* buf_ = nullptr;  // PSRAM, höchstens kMaxSamples
    std::atomic<size_t> n_{0};
    TaskHandle_t task_ = nullptr;
};

class EspAudioOut : public AudioOut {
public:
    void Enqueue(std::string mp3) override;
    void Stop() override;
    bool Busy() const override { return pending_.load() > 0; }
    size_t Pending() const override { return pending_.load(); }
    AudioStatus Status() const override;
    void SetVolume(int percent) { volume_ = percent; }

private:
    static void Task(void* self);
    void Run();
    void PlayOne(const std::string& mp3, uint32_t gen);
    void PlayWav(const std::string& wav, uint32_t gen);
    // Mono-Block (Abtastrate hz) auf 16 kHz umrechnen und ausgeben; false = abgebrochen/Fehler
    bool Emit(const int16_t* mono, int samples, int hz, uint32_t gen);
    double rs_pos_ = 0;   // Leseposition der Umrechnung (Quellabtastwerte)
    int16_t rs_prev_ = 0;  // letzter Wert des vorigen Blocks
    std::mutex mu_;
    std::deque<std::string> queue_;
    std::atomic<size_t> pending_{0};
    std::atomic<uint32_t> gen_{0};
    std::atomic<int> volume_{70};
    TaskHandle_t task_ = nullptr;
};

}  // namespace owui::esp
