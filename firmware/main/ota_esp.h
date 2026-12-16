// SPDX-License-Identifier: MIT
// Firmware-Updates auf dem Gerät (ESP-IDF): Probelauf nach einem Update und sichere Installation.
#pragma once
#include <functional>
#include <string>

#include "owui/firmware_update.h"

namespace owui::esp {

// Beim Start: läuft ein frisch installiertes Image auf Probe? (Bootloader-Rollback aktiv)
void OtaBootInit(BootHealth& health);
// Regelmäßig: gesund → gültig markieren; gescheitert → alte Version starten
void OtaHealthTick(BootHealth& health, int64_t now_ms);

enum class OtaInstallResult { Ok, Rejected, Network, Flash, Verify };
const char* ToString(OtaInstallResult r);
// Manifest prüfen (Signatur, Version, Größe), Image laden, beim Schreiben prüfen, Boot-Partition setzen.
// Blockiert; aus einer eigenen Task aufrufen. Danach esp_restart().
OtaInstallResult OtaInstall(const std::string& base_url, const OtaManifest& m, OtaCheck* check = nullptr);
// Wie OtaInstall, aber in einer eigenen Task: bei Erfolg Neustart, sonst done(false, Grund) in der UI-Schleife.
void OtaInstallAsync(const std::string& base_url, const OtaManifest& m,
                     std::function<void(bool ok, const std::string& why)> done);
// Öffentlicher Schlüssel aus firmware/ota_signing_key.pub (leer = Updates aus)
const char* OtaPublicKey();

}  // namespace owui::esp
