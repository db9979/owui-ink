// Nachgebaute Plattform für Host-Tests und den PC-Simulator.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "owui/platform.h"

namespace owui::fake {

struct PendingRequest {
    uint32_t id;
    HttpRequest req;
    HttpHandlers h;
    bool cancelled = false;
    bool finished = false;
    std::string header(const std::string& name) const {
        for (auto& [k, v] : req.headers) if (k == name) return v;
        return {};
    }
};

class FakeHttp : public Http {
public:
    std::vector<PendingRequest> reqs;
    uint32_t Send(HttpRequest req, HttpHandlers h) override {
        uint32_t id = static_cast<uint32_t>(reqs.size() + 1);
        reqs.push_back({id, std::move(req), std::move(h)});
        return id;
    }
    void Cancel(uint32_t id) override { reqs.at(id - 1).cancelled = true; }

    // Antwort auf Anfrage `id` in einem Rutsch (oder in Teilen) liefern
    void Respond(uint32_t id, int status, const std::string& ctype, const std::vector<std::string>& chunks,
                 HttpError err = HttpError::None) {
        PendingRequest r = reqs.at(id - 1);  // Kopie: Callbacks können neue Anfragen anhängen
        if (r.cancelled || r.finished) return;
        reqs.at(id - 1).finished = true;
        if (err == HttpError::None) {
            if (r.h.on_head) r.h.on_head({status, ctype});
            for (auto& c : chunks) {
                if (reqs.at(id - 1).cancelled) return;
                if (r.h.on_data) r.h.on_data(c);
            }
        }
        if (reqs.at(id - 1).cancelled) return;
        if (r.h.on_done) r.h.on_done(err);
    }
    // letzte offene Anfrage auf einen Pfad
    PendingRequest* Find(const std::string& path_suffix) {
        for (auto it = reqs.rbegin(); it != reqs.rend(); ++it)
            if (!it->cancelled && !it->finished && it->req.url.size() >= path_suffix.size() &&
                it->req.url.compare(it->req.url.size() - path_suffix.size(), path_suffix.size(), path_suffix) == 0)
                return &*it;
        return nullptr;
    }
    size_t CountPath(const std::string& path_suffix) const {
        size_t n = 0;
        for (auto& r : reqs)
            if (r.req.url.size() >= path_suffix.size() &&
                r.req.url.compare(r.req.url.size() - path_suffix.size(), path_suffix.size(), path_suffix) == 0) ++n;
        return n;
    }
};

class FakeAudioOut : public AudioOut {
public:
    std::vector<std::string> played;
    size_t queued = 0;
    int stops = 0;
    void Enqueue(std::string mp3) override { played.push_back(std::move(mp3)); ++queued; }
    void Stop() override { queued = 0; ++stops; }
    bool Busy() const override { return queued > 0; }
    size_t Pending() const override { return queued; }
    AudioStatus status = AudioStatus::Ready;
    AudioStatus Status() const override { return status; }
    void FinishOne() { if (queued > 0 && --queued == 0 && on_idle) on_idle(); }
    void FinishAll() { queued = 0; if (on_idle) on_idle(); }
};

class FakeAudioIn : public AudioIn {
public:
    bool recording = false;
    size_t seconds_x10 = 15;  // 1,5 s
    float level = -1;         // Pegel für den Freihand-Modus (-1 = unbekannt)
    void Start() override { recording = true; }
    float Level() const override { return recording ? level : -1; }
    std::string StopAndTakeWav() override {
        recording = false;
        return std::string(44 + 3200 * seconds_x10, '\0');
    }
};

class FakeStorage : public Storage {
public:
    std::map<std::string, std::string, std::less<>> kv;
    std::string Get(std::string_view k, std::string_view fb) const override {
        auto it = kv.find(k);
        return it == kv.end() ? std::string(fb) : it->second;
    }
    void Set(std::string_view k, std::string_view v) override { kv[std::string(k)] = std::string(v); }
};

class FakeSystem : public System {
public:
    int64_t now = 1000, unix_s = 1797164500;  // Dezember 2026
    uint32_t seed = 1;
    int haptics = 0;
    int64_t NowMs() const override { return now; }
    int64_t UnixSeconds() const override { return unix_s; }
    uint32_t Random() override { seed = seed * 1664525u + 1013904223u; return seed; }
    void Haptic(int) override { ++haptics; }
    int volume = -1, light = -1, warmth = -1, power_offs = 0, restarts = 0;
    bool standby = false;
    void SetVolume(int v) override { volume = v; }
    void SetFrontlight(int l, int w) override { light = l; warmth = w; }
    void Standby(bool on) override { standby = on; }
    PowerMode power_mode = PowerMode::Active;
    bool power_deep = false;
    void SetPowerMode(PowerMode m, bool deep) override { power_mode = m; power_deep = deep; }
    void PowerOff() override { ++power_offs; }
    void Restart() override { ++restarts; }
};

struct FakePlatform {
    FakeHttp http;
    FakeAudioIn in;
    FakeAudioOut out;
    FakeStorage storage;
    FakeSystem sys;
    MemFileStore files;  // Offline-Speicher; bleibt für einen zweiten Controller („Neustart“) erhalten
    Platform platform{http, in, out, storage, sys, &files};
};

inline std::string Sse(const std::string& delta) {
    std::string esc;
    for (char c : delta) { if (c == '"' || c == '\\') esc += '\\'; if (c == '\n') { esc += "\\n"; continue; } esc += c; }
    return "data: {\"choices\": [{\"index\": 0, \"delta\": {\"content\": \"" + esc + "\"}, \"finish_reason\": null}]}\n\n";
}
inline const char* kSseEnd =
    "data: {\"choices\": [{\"index\": 0, \"delta\": {}, \"finish_reason\": \"stop\"}]}\n\ndata: [DONE]\n\n";
inline const char* kModelsJson = R"({"data":[
  {"id":"mock-gpt","name":"mock-gpt","owned_by":"openai"},
  {"id":"ink-assistant","name":"Ink Assistant","owned_by":"openai","preset":true,
   "info":{"base_model_id":"mock-gpt","meta":{"description":"Sprachassistent","voice":{"voice":"nova"}}}}]})";

}  // namespace owui::fake
