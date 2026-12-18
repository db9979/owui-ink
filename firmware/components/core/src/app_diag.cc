// SPDX-License-Identifier: MIT
// Diagnose: Audio-Test (Ton, Mikrofon) und Rahmentasten messen. Teil von AppController.
#include <cctype>
#include <cmath>
#include <cstdio>

#include "owui/app_controller.h"
#include "owui/i18n.h"

namespace owui {

namespace {
void PutLe(std::string& s, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}
}  // namespace

std::string AppController::ToneWav(int hz, int ms, int rate) {
    const uint32_t n = static_cast<uint32_t>(int64_t(rate) * ms / 1000);
    std::string wav = "RIFF";
    PutLe(wav, 36 + n * 2, 4);
    wav += "WAVEfmt ";
    PutLe(wav, 16, 4);
    PutLe(wav, 1, 2);
    PutLe(wav, 1, 2);
    PutLe(wav, static_cast<uint32_t>(rate), 4);
    PutLe(wav, static_cast<uint32_t>(rate) * 2, 4);
    PutLe(wav, 2, 2);
    PutLe(wav, 16, 2);
    wav += "data";
    PutLe(wav, n * 2, 4);
    const uint32_t fade = static_cast<uint32_t>(rate / 50);  // 20 ms ein- und ausblenden (kein Knacken)
    for (uint32_t i = 0; i < n; ++i) {
        double env = 1.0;
        if (i < fade) env = double(i) / fade;
        if (n - i < fade) env = double(n - i) / fade;
        double v = std::sin(2 * 3.14159265358979 * hz * double(i) / rate) * env * 0.5;
        PutLe(wav, static_cast<uint16_t>(static_cast<int16_t>(v * 32767)), 2);
    }
    return wav;
}

bool AppController::AudioTestTone() {
    if (fsm_.state() != ConvState::Idle || audio_test_.recording || book_.active) return false;
    if (audio_status() == AudioStatus::Failed) {
        SetNotice(std::string(Tr(StrId::AudioRow)) + ": " + Tr(StrId::AudioFailed));
        return false;
    }
    p_.audio_out.Stop();
    p_.audio_out.Enqueue(ToneWav(440, 600));
    audio_test_.playing = true;
    Notify(kDirtyDiag);
    return true;
}

bool AppController::AudioTestRecord() {
    if (fsm_.state() != ConvState::Idle || audio_test_.recording || meeting_.active || book_.active) return false;
    if (audio_status() == AudioStatus::Failed) {
        SetNotice(std::string(Tr(StrId::AudioRow)) + ": " + Tr(StrId::AudioFailed));
        return false;
    }
    p_.audio_out.Stop();
    p_.audio_in.Start();
    audio_test_.recording = true;
    audio_test_.playing = false;
    audio_test_.done = false;
    audio_test_.peak = 0;
    audio_test_.level = 0;
    audio_test_.until = p_.system.NowMs() + kAudioTestMs;
    Notify(kDirtyDiag);
    return true;
}

void AppController::TickAudioTest() {
    AudioTest& t = audio_test_;
    if (t.playing && !t.recording && !p_.audio_out.Busy()) {
        t.playing = false;
        Notify(kDirtyDiag);
    }
    if (!t.recording) return;
    float lv = p_.audio_in.Level();
    if (lv > t.peak) t.peak = lv;
    // Anzeige nur bei merklicher Änderung (E-Ink)
    if (std::fabs(lv - t.level) >= 0.05f) {
        t.level = lv;
        Notify(kDirtyDiag);
    }
    if (p_.system.NowMs() < t.until) return;
    std::string wav = p_.audio_in.StopAndTakeWav();
    t.recording = false;
    t.level = -1;
    t.done = true;
    t.seconds = wav.size() > 44 ? double(wav.size() - 44) / 32000.0 : 0;
    SetNotice(AudioTestResult());
    if (t.seconds > 0) {
        p_.audio_out.Enqueue(std::move(wav));
        t.playing = true;
    }
    Notify(kDirtyDiag);
}

std::string AppController::AudioTestResult() const {
    const AudioTest& t = audio_test_;
    if (!t.done) return {};
    if (t.seconds <= 0 || t.peak < 0.002f) return Tr(StrId::AudioSilent);
    char buf[96];
    std::snprintf(buf, sizeof buf, Tr(StrId::AudioResult), t.seconds, static_cast<int>(t.peak * 100 + 0.5f));
    std::string r = buf;
    if (GetUiLang() == UiLang::De)  // Dezimalkomma
        for (size_t i = 1; i + 1 < r.size(); ++i)
            if (r[i] == '.' && isdigit(static_cast<unsigned char>(r[i - 1])) && isdigit(static_cast<unsigned char>(r[i + 1]))) r[i] = ',';
    return r;
}

void AppController::AddEdgeTouch(int x, int y) {
    edge_touches_.emplace_back(x, y);
    if (edge_touches_.size() > 10) edge_touches_.erase(edge_touches_.begin());
    Notify(kDirtyDiag);
}

void AppController::ClearEdgeTouches() {
    edge_touches_.clear();
    Notify(kDirtyDiag);
}

}  // namespace owui
