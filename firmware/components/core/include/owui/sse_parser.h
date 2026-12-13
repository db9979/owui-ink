// SPDX-License-Identifier: MIT
// Inkrementeller Parser für Server-Sent Events (text/event-stream).
// Netzwerk-Chunks dürfen an beliebigen Bytegrenzen enden.
#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace owui {

struct SseEvent {
    std::string event;  // leer = "message"
    std::string data;   // mehrere data:-Zeilen werden mit '\n' verbunden
    std::string id;
};

class SseParser {
public:
    using Callback = std::function<void(const SseEvent&)>;
    explicit SseParser(Callback cb) : cb_(std::move(cb)) {}

    // Füttert rohe Bytes; ruft den Callback für jedes vollständige Ereignis.
    void Feed(std::string_view chunk);
    // Verwirft angefangene Zeilen/Ereignisse (z. B. nach Verbindungsabbruch).
    void Reset();
    // Gibt ein angefangenes Ereignis aus, falls der Stream ohne Leerzeile endet.
    void Finish();

    // Maximale Zeilenlänge; längere Zeilen werden verworfen (Speicherschutz).
    static constexpr size_t kMaxLine = 64 * 1024;

private:
    void HandleLine(std::string_view line);
    void Dispatch();

    Callback cb_;
    std::string line_;
    SseEvent pending_;
    bool has_data_ = false;
    bool skip_lf_ = false;
    bool overflow_ = false;
};

}  // namespace owui
