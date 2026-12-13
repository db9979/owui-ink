// SPDX-License-Identifier: MIT
// Meeting-Aufnahme: in Abschnitten aufnehmen, laufend über die Instanz transkribieren (ohne Netz: nachreichen),
// am Ende vom gewählten Assistenten zusammenfassen lassen.
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <memory>

#include "owui/app_controller.h"

namespace owui {
namespace {
constexpr size_t kQueueBytes = 24u << 20;    // Audio, das auf die Transkription wartet (≈ 12 min bei 16 kHz)
constexpr size_t kMinSegmentBytes = 44 + 16000;  // < 0,5 s: nicht senden
constexpr int64_t kRetryMs = 5000;

std::string Stamp(int64_t ms) {
    long s = ms > 0 ? static_cast<long>(ms / 1000) : 0;
    std::string m = std::to_string(s / 60), sec = std::to_string(s % 60);
    return (m.size() < 2 ? "0" + m : m) + ":" + (sec.size() < 2 ? "0" + sec : sec);
}
}  // namespace

void AppController::MeetingStart() {
    if (meeting_.active) return;
    AbortTurn();
    if (fsm_.state() != ConvState::Idle && fsm_.state() != ConvState::Error) fsm_.Handle(ConvEvent::Cancel);
    meeting_ = {};
    meeting_.active = true;
    meeting_.started_unix = p_.system.UnixSeconds();
    meeting_chunk_start_ = meeting_tick_ = p_.system.NowMs();
    p_.audio_in.Start();
    p_.system.Haptic(20);
    Notify(kDirtyMeeting);
}

void AppController::MeetingPause(bool pause) {
    if (!meeting_.active || meeting_.paused == pause) return;
    if (pause) {
        MeetingCut(false);
        p_.audio_in.StopAndTakeWav();  // MeetingCut hat neu gestartet
        meeting_.paused = true;
    } else {
        if (meeting_.storage_full) return;
        meeting_.paused = false;
        meeting_chunk_start_ = meeting_tick_ = p_.system.NowMs();
        p_.audio_in.Start();
    }
    p_.system.Haptic(10);
    Notify(kDirtyMeeting);
}

void AppController::MeetingStop() {
    if (!meeting_.active) return;
    if (!meeting_.paused) MeetingCut(true);
    meeting_.active = false;
    meeting_.paused = false;
    meeting_.finished = true;
    p_.system.Haptic(20);
    MeetingPump();
    Notify(kDirtyMeeting);
}

void AppController::MeetingDiscard() {
    if (meeting_req_) { p_.http.Cancel(meeting_req_); meeting_req_ = 0; }
    if (meeting_.active && !meeting_.paused) p_.audio_in.StopAndTakeWav();
    meeting_ = {};
    Notify(kDirtyMeeting);
}

void AppController::MeetingCut(bool final_cut) {
    int64_t now = p_.system.NowMs();
    meeting_.elapsed_ms += now - meeting_tick_;
    meeting_tick_ = now;
    std::string wav = p_.audio_in.StopAndTakeWav();
    if (!final_cut) p_.audio_in.Start();  // nahtlos weiter aufnehmen
    int64_t len = now - meeting_chunk_start_;
    meeting_chunk_start_ = now;
    if (wav.size() < kMinSegmentBytes) return;
    MeetingSegment seg;
    seg.offset_ms = meeting_.elapsed_ms - len;
    if (seg.offset_ms < 0) seg.offset_ms = 0;
    seg.wav = std::move(wav);
    meeting_.segments.push_back(std::move(seg));
    size_t queued = 0;
    for (auto& s : meeting_.segments) queued += s.wav.size();
    if (queued > kQueueBytes && !final_cut) {
        // Speicher voll (lange ohne Netz): anhalten statt Audio zu verlieren
        meeting_.storage_full = true;
        p_.audio_in.StopAndTakeWav();
        meeting_.paused = true;
    }
    MeetingPump();
}

void AppController::MeetingPump() {
    if (meeting_req_ || p_.system.NowMs() < meeting_retry_) return;
    MeetingSegment* seg = nullptr;
    size_t idx = 0;
    for (size_t i = 0; i < meeting_.segments.size(); ++i)
        if (meeting_.segments[i].state == MeetingSegment::State::Queued) { seg = &meeting_.segments[i]; idx = i; break; }
    if (!seg || link_ == NetLink::None) return;
    char boundary[40];
    std::snprintf(boundary, sizeof boundary, "owuiink%08x%08x", unsigned(p_.system.Random()), unsigned(p_.system.Random()));
    std::string body = BuildMultipartFile(boundary, "file", "meeting.wav", "audio/wav", seg->wav, SttLanguage());
    auto req = MakeRequest("POST", "/api/v1/audio/transcriptions", std::move(body),
                           ("multipart/form-data; boundary=" + std::string(boundary)).c_str());
    seg->state = MeetingSegment::State::Sending;
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    int64_t started = meeting_.started_unix;
    meeting_req_ = Send(std::move(req),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (256u << 10)) resp->append(d); },
         [this, head, resp, idx, started](HttpError e) {
             meeting_req_ = 0;
             if (meeting_.started_unix != started || idx >= meeting_.segments.size()) return;  // verworfen
             MeetingSegment& s = meeting_.segments[idx];
             auto text = (e == HttpError::None && head->status == 200) ? ParseTranscription(*resp) : std::nullopt;
             if (!text) {
                 // Netz weg oder Instanz kurz nicht erreichbar: später erneut (Audio bleibt erhalten)
                 s.state = MeetingSegment::State::Queued;
                 meeting_retry_ = p_.system.NowMs() + kRetryMs;
                 if (e == HttpError::None && (head->status == 401 || head->status == 403 || head->status == 404))
                     HandleHttpFailure(head->status, e, *resp, StrId::SttMissing);
                 Notify(kDirtyMeeting | kDirtyError);
                 return;
             }
             std::string t = *text;
             while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
             while (!t.empty() && (t.front() == ' ' || t.front() == '\n')) t.erase(0, 1);
             s.text = std::move(t);
             s.wav.clear();
             s.wav.shrink_to_fit();
             s.state = MeetingSegment::State::Done;
             if (meeting_.storage_full) meeting_.storage_full = false;  // wieder Platz
             Notify(kDirtyMeeting);
             MeetingPump();
         }});
}

std::string AppController::MeetingTranscript() const {
    std::string out;
    for (const auto& s : meeting_.segments) {
        if (s.state != MeetingSegment::State::Done || s.text.empty()) continue;
        if (!out.empty()) out += "\n";
        out += "[" + Stamp(s.offset_ms) + "] " + s.text;
    }
    return out;
}

void AppController::MeetingSummarize() {
    if (!meeting_.finished || meeting_.waiting() > 0) return;
    std::string transcript = MeetingTranscript();
    if (transcript.empty()) { MeetingDiscard(); return; }
    char when[64] = "";
    std::time_t t = static_cast<std::time_t>(meeting_.started_unix);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    if (meeting_.started_unix > 0) std::strftime(when, sizeof when, "%d.%m.%Y %H:%M", &tm);
    long minutes = std::max(1L, static_cast<long>((meeting_.elapsed_ms + 30000) / 60000));
    char display[160];
    std::snprintf(display, sizeof display, Tr(StrId::MeetingDisplay), when, minutes);
    std::string prompt = std::string(Tr(StrId::MeetingSummaryPrompt)) + "\n\n" + transcript;
    meeting_ = {};
    Notify(kDirtyMeeting);
    NewChat();
    turn_display_ = display;
    SubmitText(std::move(prompt));
    turn_display_.clear();
}

}  // namespace owui
