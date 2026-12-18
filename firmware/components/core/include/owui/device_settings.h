// SPDX-License-Identifier: MIT
// Geräteeinstellungen (Licht, Ton, Schrift, Energie) und die Logik dahinter – portabel und host-testbar.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "owui/platform.h"

namespace owui {

struct DeviceSettings {
    int volume = 60;          // 0–100 (Sprachausgabe)
    int light = 30;           // Frontlight 0–100, 0 = aus
    int warmth = 40;          // 0 = kalt, 100 = warm
    int light_off_s = 30;     // Akku: Licht nach so vielen Sekunden ohne Bedienung aus, 0 = nie
    int font = 1;             // 0 klein, 1 normal, 2 groß
    int sleep_min = 5;        // Akku: Standby nach so vielen Minuten ohne Bedienung, 0 = nie
    bool dock_light = true;   // angedockt: Licht bleibt an (sonst wie im Akkubetrieb)
    bool deep_standby = false;  // Stromsparen im Standby „Stark“: automatischer Light-Sleep (nur Akku)
    bool inbox = true;        // Mitteilungen aus OpenWebUI (über den Hub) zeigen
    int inbox_min = 15;       // im Standby alle so viele Minuten nach Mitteilungen sehen, 0 = nie
    int start_recent = 3;     // Startbildschirm: höchstens so viele „Letzte Chats“ (0–4)
    int start_tiles = kAllTiles;  // Startbildschirm: sichtbare Funktionskacheln (Bits kTile…)
    std::string tz = kDefaultTz;  // Zeitzone als POSIX-TZ (Uhr, Erinnerungen)
    static constexpr const char* kDefaultTz = "CET-1CEST,M3.5.0,M10.5.0/3";
    static bool ValidTz(const std::string& tz);  // kurz, nur Zeichen einer POSIX-TZ

    static constexpr int kTileMeeting = 1, kTileChats = 2, kTileNotes = 4, kTileBooks = 8, kTileWorkshop = 16;
    static constexpr int kAllTiles = 31;

    static constexpr int kStep = 10;
    static constexpr int kLightOffChoices[] = {0, 15, 30, 60, 300};
    static constexpr int kSleepChoices[] = {0, 2, 5, 15, 30};
    static constexpr int kInboxChoices[] = {0, 5, 15, 30, 60};

    void Load(const Storage& s);
    void Save(Storage& s) const;
    void Clamp();
};

// Entscheidet, wann Licht und Standby greifen. Die UI meldet Bedienungen, die Plattform setzt um.
class PowerPolicy {
public:
    explicit PowerPolicy(const DeviceSettings& s) : s_(s) {}

    void Activity(int64_t now_ms) { last_ = now_ms; asleep_ = false; }
    void SetDocked(bool d) { docked_ = d; }
    void SetBusy(bool b) { busy_ = b; }  // Gespräch/Meeting läuft: kein Standby
    void Sleep() { asleep_ = true; }
    bool asleep() const { return asleep_; }

    // Licht, das jetzt brennen soll (0 = aus)
    int LightLevel(int64_t now_ms) const;
    // true, wenn der Standby jetzt beginnen soll
    bool ShouldSleep(int64_t now_ms) const;
    // Volle Rechenleistung nötig: nicht im Standby und (Antwort/Audio läuft, angedockt oder Bedienung < 30 s her)
    bool Active(int64_t now_ms) const;
    static constexpr int64_t kActiveMs = 30000;

private:
    const DeviceSettings& s_;
    int64_t last_ = 0;
    bool docked_ = false, busy_ = false, asleep_ = false;
};

// Mittlerer Akkustrom je Energiezustand zwischen zwei Berichten (nur im Akkubetrieb gemessen).
struct PowerUse {
    PowerMode mode;
    int avg_ma;   // Verbrauch, positiv
    int seconds;  // gemessene Dauer
};
class PowerMeter {
public:
    // ma: Akkustrom (negativ = Entladen), valid = Messwert vorhanden und ohne USB-Strom
    void Sample(PowerMode mode, int ma, bool valid, int64_t now_ms);
    std::vector<PowerUse> Take();  // Zustände mit mindestens 10 s, setzt zurück
private:
    int64_t last_ = -1;
    PowerMode mode_ = PowerMode::Active;
    int ma_ = 0;
    bool valid_ = false;
    double ms_[3] = {}, charge_[3] = {};  // ms und mA·ms je Zustand
};

}  // namespace owui
