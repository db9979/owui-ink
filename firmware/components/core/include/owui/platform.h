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

class AudioOut {
public:
    virtual ~AudioOut() = default;
    // Hängt eine MP3-Datei (TTS eines Satzes) an die Wiedergabe-Warteschlange.
    virtual void Enqueue(std::string mp3) = 0;
    virtual void Stop() = 0;  // sofort stumm, Warteschlange leeren
    virtual bool Busy() const = 0;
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
};

}  // namespace owui
