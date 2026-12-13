// SPDX-License-Identifier: MIT
// WLAN: gespeicherte Netze verbinden, Einrichtungs-WLAN (Access Point) mit Webserver und DNS für die
// Einrichtungsseite. Ereignisse kommen über die Main-Queue in der UI-Schleife an.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "owui/provisioning.h"

namespace owui::esp {

class WifiNet {
public:
    bool Init();
    // Gespeicherte Netze der Reihe nach versuchen (stärkstes bekanntes zuerst)
    void Connect(std::vector<WifiCred> nets);
    // Einmal versuchen; Ergebnis über on_join (true = verbunden mit IP)
    void Join(const std::string& ssid, const std::string& pass);
    // Einrichtung: eigenes WLAN + Webserver + DNS (alle Namen → 192.168.4.1); bleibt neben STA aktiv
    bool StartSetup(const std::string& ssid, const std::string& pass, SetupFlow* flow);
    std::vector<std::string> Scan();  // blockiert ~2 s; aus der UI-Schleife nur bei Bedarf
    std::string MacSuffix() const;     // z. B. "4F2A"
    int Bars() const;                  // 0–4 aus RSSI
    std::string Ssid() const;

    std::function<void(bool up)> on_link;  // WLAN mit IP da / weg
    std::function<void(bool ok)> on_join;  // Ergebnis von Join
};

}  // namespace owui::esp
