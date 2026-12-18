// SPDX-License-Identifier: MIT
// Schnittstelle zur Plattform: Gerät (ESP-IDF), virtuelles Gerät (WebAssembly im Hub) und Host-Tests
// liefern je eine Umsetzung. Der Kern bleibt dadurch frei von Hardware- und Betriebssystem-Code.
//
// Thread-Modell: Der AppController läuft in genau einem Thread (UI-Schleife). Alle Callbacks einer
// Plattform-Umsetzung müssen in diesem Thread ankommen (z. B. über eine Queue, die die UI-Schleife
// abarbeitet). Nach Cancel() kommt für diese Anfrage kein Callback mehr.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owui {

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

struct HttpHead {
    int status = 0;
    std::string content_type;
};

enum class HttpError { None, Connect, Timeout, Tls, Io };

struct HttpHandlers {
    std::function<void(const HttpHead&)> on_head;      // einmal, vor den Daten
    std::function<void(std::string_view)> on_data;     // beliebig viele Teile
    std::function<void(HttpError)> on_done;            // genau einmal (außer nach Cancel)
};

class Http {
public:
    virtual ~Http() = default;
    virtual uint32_t Send(HttpRequest req, HttpHandlers h) = 0;  // Rückgabe != 0
    virtual void Cancel(uint32_t id) = 0;
    // Verbindung zu diesem Host vorab aufbauen (TLS), Antwort wird verworfen. Optional.
    virtual void Warm(const std::string& url) { (void)url; }
};

enum class AudioStatus { Unknown, Starting, Ready, Failed };

class AudioOut {
public:
    virtual ~AudioOut() = default;
    // Hängt eine MP3-Datei (TTS eines Satzes) an die Wiedergabe-Warteschlange. WAV (16 bit PCM) geht auch
    // (Audio-Test).
    virtual void Enqueue(std::string mp3) = 0;
    virtual void Stop() = 0;  // sofort stumm, Warteschlange leeren
    virtual bool Busy() const = 0;
    // Clips, die noch nicht zu Ende gespielt sind (der laufende eingeschlossen). Für das Mitblättern beim
    // Vorlesen; ohne genaue Zahl: läuft etwas, gilt der zuletzt angehängte Clip als der laufende.
    virtual size_t Pending() const { return Busy() ? 1 : 0; }
    // Zustand der Audio-Hardware (Gerät: BT-Audio-Chip). Ohne eigene Hardware: bereit.
    virtual AudioStatus Status() const { return AudioStatus::Ready; }
    // Wird gerufen, wenn die Warteschlange leergespielt ist.
    std::function<void()> on_idle;
};

class AudioIn {
public:
    virtual ~AudioIn() = default;
    virtual void Start() = 0;
    // Beendet die Aufnahme und liefert sie als WAV (16 kHz, mono, 16 bit).
    virtual std::string StopAndTakeWav() = 0;
    // Pegel der letzten ~100 ms (RMS, 0–1) während der Aufnahme; -1 = unbekannt. Für den
    // Freihand-Modus (Aktivierungswort): Ende der Frage an der Sprechpause erkennen.
    virtual float Level() const { return -1; }
};

class Storage {
public:
    virtual ~Storage() = default;
    virtual std::string Get(std::string_view key, std::string_view fallback = {}) const = 0;
    virtual void Set(std::string_view key, std::string_view value) = 0;
};

// Dateien für den Offline-Speicher (Gerät: SPIFFS auf der Partition "assets"). Ein Cache: Inhalt darf
// jederzeit verloren gehen. Namen kurz halten (SPIFFS: höchstens 31 Zeichen), nur [a-z0-9_.].
struct FileInfo {
    std::string name;
    size_t size = 0;
};

class FileStore {
public:
    virtual ~FileStore() = default;
    virtual bool Read(std::string_view name, std::string& out) const = 0;
    virtual bool Write(std::string_view name, std::string_view data) = 0;  // ganz ersetzen
    virtual void Remove(std::string_view name) = 0;
    virtual std::vector<FileInfo> List() const = 0;
    virtual size_t Capacity() const = 0;  // nutzbare Bytes insgesamt
};

// Im RAM (Host-Tests, virtuelles Gerät, Rückfall ohne Dateisystem)
class MemFileStore : public FileStore {
public:
    explicit MemFileStore(size_t capacity = 8u << 20) : cap_(capacity) {}
    bool Read(std::string_view name, std::string& out) const override {
        for (const auto& [n, d] : files_)
            if (n == name) { out = d; return true; }
        return false;
    }
    bool Write(std::string_view name, std::string_view data) override {
        for (auto& [n, d] : files_)
            if (n == name) { d.assign(data); ++writes; return true; }
        files_.emplace_back(std::string(name), std::string(data));
        ++writes;
        return true;
    }
    void Remove(std::string_view name) override {
        for (size_t i = 0; i < files_.size(); ++i)
            if (files_[i].first == name) { files_.erase(files_.begin() + static_cast<long>(i)); return; }
    }
    std::vector<FileInfo> List() const override {
        std::vector<FileInfo> out;
        for (const auto& [n, d] : files_) out.push_back({n, d.size()});
        return out;
    }
    size_t Capacity() const override { return cap_; }
    int writes = 0;

private:
    size_t cap_;
    std::vector<std::pair<std::string, std::string>> files_;
};

enum class PowerMode { Active, Idle, Standby };
const char* PowerModeName(PowerMode m);  // "active", "idle", "standby"

class System {
public:
    virtual ~System() = default;
    virtual int64_t NowMs() const = 0;        // monoton
    virtual int64_t UnixSeconds() const = 0;  // Uhrzeit (0, solange unbekannt)
    virtual uint32_t Random() = 0;            // für IDs
    virtual void Haptic(int ms) { (void)ms; }
    // Hardware, die die UI steuert (Gerät: BT-Audio-Chip, Frontlight GPIO6/7, Power-ICs)
    virtual void SetVolume(int percent) { (void)percent; }                  // 0–100
    virtual void SetFrontlight(int level, int warmth) { (void)level; (void)warmth; }  // je 0–100
    // Energiezustand für die Taktsenkung: Active = Bedienung/Antwort/Audio (voller Takt), Idle = Licht aus,
    // Standby = Bereitschaft (WLAN sparsamer; deep = automatischer Light-Sleep erlaubt, nur Akku)
    virtual void SetPowerMode(PowerMode mode, bool deep) { (void)mode; (void)deep; }
    virtual void Standby(bool on) { (void)on; }  // Display bleibt stehen, Funk/CPU sparen (aufwecken per Taste)
    virtual void PowerOff() {}
    virtual void Restart() {}
};

struct Platform {
    Http& http;
    AudioIn& audio_in;
    AudioOut& audio_out;
    Storage& storage;
    System& system;
    FileStore* files = nullptr;  // Offline-Speicher; nullptr = nur im RAM (geht beim Neustart verloren)
};

}  // namespace owui
