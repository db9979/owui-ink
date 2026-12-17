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
    void SetVolume(int percent) { volume_ = percent; }

private:
    static void Task(void* self);
    void Run();
    void PlayOne(const std::string& mp3, uint32_t gen);
    std::mutex mu_;
    std::deque<std::string> queue_;
    std::atomic<size_t> pending_{0};
    std::atomic<uint32_t> gen_{0};
    std::atomic<int> volume_{70};
    TaskHandle_t task_ = nullptr;
};

}  // namespace owui::esp
