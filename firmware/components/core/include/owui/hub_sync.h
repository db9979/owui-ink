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

namespace owui {

class WordSuggest;

// Übernimmt die im JSON enthaltenen Felder (fehlende bleiben), wenn rev neuer als last_rev ist.
// Gibt true zurück, wenn etwas übernommen wurde; last_rev wird dann aktualisiert.
// model (optional): Standard-Assistent aus dem Hub, leer = keiner gesetzt.
bool ApplyHubSettings(std::string_view json, DeviceSettings& s, int64_t& last_rev, std::string* model = nullptr);

std::string DeviceSettingsJson(const DeviceSettings& s);

// {"version":…,"settings":{…},"words":[["Wort",n],…],"pairs":n}
// model: gewählter Assistent (steht in "settings", damit der Hub ihn anzeigen und beibehalten kann)
std::string DeviceReportJson(std::string_view version, const DeviceSettings& s, const WordSuggest& words,
                             std::string_view model = {});

struct ForgetRequest {
    std::vector<std::string> words;
    bool all = false;
};
ForgetRequest ParseForgetRequest(std::string_view json);

}  // namespace owui
