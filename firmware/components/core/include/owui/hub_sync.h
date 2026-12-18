// SPDX-License-Identifier: MIT
// Abgleich mit dem Hub: Einstellungen aus der Ferne, Bericht des Geräts, eigene Wörter vergessen.
//
// Ablauf (siehe docs/bedienung.md):
//   1. GET  /api/device/settings  → {"rev":N,"settings":{…}}; nur ein neuerer rev wird übernommen,
//      danach gilt wieder, was am Gerät eingestellt wird.
//   2. POST /api/device/report    ← DeviceReportJson(); Antwort {"forget":[…],"forget_all":false}
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "owui/device_settings.h"
#include "owui/platform.h"

namespace owui {

class WordSuggest;

// Übernimmt die im JSON enthaltenen Felder (fehlende bleiben), wenn rev neuer als last_rev ist.
// Gibt true zurück, wenn etwas übernommen wurde; last_rev wird dann aktualisiert.
// model (optional): Standard-Assistent aus dem Hub, leer = keiner gesetzt.
bool ApplyHubSettings(std::string_view json, DeviceSettings& s, int64_t& last_rev, std::string* model = nullptr);

std::string DeviceSettingsJson(const DeviceSettings& s);

// Zustand des Geräts für die Statusanzeige im Hub (nur Anzeige, der Hub ändert nichts daran)
struct ReportStatus {
    int battery = -1;  // Prozent, -1 = unbekannt
    bool charging = false;
    bool docked = false;
    int wifi_bars = 0;  // 0–4
    bool online = false;
    std::string screen;  // z. B. "conversation", "reader"
    std::string chat;    // Titel des offenen Chats
    std::string book;    // zuletzt gelesenes Buch
    int queued = 0;      // Fragen, die aufs Netz warten
    // Firmware-Update (leer = nichts): angeboten, zuletzt fehlgeschlagen (Version, Grund), aktualisiert von
    std::string update_offer, update_failed, update_reason, updated_from;
    std::string audio;  // "ready", "starting", "failed" (leer = unbekannt)
    std::vector<std::pair<int, int>> edge_touches;  // gemessene Berührungen am Rahmen (Rohwerte), neueste zuletzt
    std::string power;          // Energiezustand: "active", "idle", "standby" (leer = nicht melden)
    bool power_known = false;   // Akkustrom/-spannung gemessen
    int ma = 0, mv = 0;         // Akkustrom (negativ = Entladen) und -spannung
    std::vector<PowerUse> usage;  // mittlerer Verbrauch je Zustand seit dem letzten Bericht
};

// Update-Stand aus NVS: „ota_try“ (versuchte Version), „ota_from“ (Version davor), „ota_fail“ (Version\nGrund).
// Läuft die versuchte Version, gilt „aktualisiert von“; läuft noch die alte und es wird nicht gerade installiert,
// ist das Update gescheitert (ohne gemerkten Grund: Rückfall auf die alte Version nach dem Neustart).
void FillUpdateStatus(ReportStatus& st, std::string_view running, const Storage& storage, bool installing);

// {"version":…,"settings":{…},"words":[["Wort",n],…],"pairs":n[,"status":{…}]}
// model: gewählter Assistent (steht in "settings", damit der Hub ihn anzeigen und beibehalten kann)
std::string DeviceReportJson(std::string_view version, const DeviceSettings& s, const WordSuggest& words,
                             std::string_view model = {}, const ReportStatus* status = nullptr);

// Antwort auf den Bericht: soll das Gerät ein Bild des Bildschirms schicken? ({"snapshot":true})
bool WantsSnapshot(std::string_view report_response);

// Bildschirm für den Hub: 8-Bit-Graustufen → 4 Bit, lauflängenkodiert als Paare (Anzahl 1–255, Wert 0–15).
// Der Hub macht daraus ein PNG (POST /api/device/snapshot, Content-Type application/x-owui-gray4).
std::string EncodeGray4Rle(const uint8_t* l8, int w, int h, int stride);

struct ForgetRequest {
    std::vector<std::string> words;
    bool all = false;
};
ForgetRequest ParseForgetRequest(std::string_view json);

}  // namespace owui
