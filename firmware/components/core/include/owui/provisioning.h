// SPDX-License-Identifier: MIT
// Ersteinrichtung: Einrichtungsseite im eigenen WLAN des Geräts, Kopplung über den Hub und die
// gespeicherte Verbindung (OpenWebUI-Adressen, API-Schlüssel, Hub, WLAN).
//
// Ablauf (siehe docs/bedienung.md, Abschnitt „Ersteinrichtung“):
//   1. Ohne gespeicherte Verbindung öffnet das Gerät das WLAN „OWUI-Ink-XXXX“ und zeigt dessen QR-Code.
//   2. Das Handy verbindet sich, die Einrichtungsseite (SetupFlow::Handle) öffnet sich.
//   3. Eingabe: WLAN + entweder Hub-Adresse und Kopplungscode oder OpenWebUI-Adresse und API-Schlüssel.
//   4. Das Gerät verbindet sich mit dem WLAN, holt beim Hub die Verbindung (Kopplung), prüft den
//      Schlüssel an OpenWebUI, speichert alles und startet neu.
//
// Der Ablauf kennt keine Hardware: WLAN-Verbindung und Neustart übernimmt die Plattform.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "owui/app_controller.h"
#include "owui/i18n.h"
#include "owui/platform.h"

namespace owui {

struct WifiCred {
    std::string ssid;
    std::string pass;
};

struct SetupData {
    std::string wifi_ssid;
    std::string wifi_pass;
    std::string url_primary;    // OpenWebUI zu Hause
    std::string url_secondary;  // OpenWebUI unterwegs (optional)
    std::string api_key;
    std::string hub_url;        // optional; mit pair_code Pflicht
    std::string pair_code;      // 6 Ziffern aus dem Hub; dann kommen Adressen und Schlüssel vom Hub
    UiLang lang = UiLang::De;
    bool force = false;         // trotz nicht erreichbarer OpenWebUI speichern
};

enum class SetupProblem { None, WifiMissing, UrlMissing, UrlInvalid, KeyMissing, HubInvalid, CodeInvalid };

// "owui.lan:8080/" → "http://owui.lan:8080"; öffentliche Namen ohne Schema bekommen https://.
// Leer bei ungültiger Eingabe (Leerzeichen, fremdes Schema, kein Host).
std::string NormalizeUrl(std::string_view in);
// true für Adressen im eigenen Netz (192.168.x, 10.x, 172.16–31.x, *.lan, *.local, *.home.arpa, ohne Punkt)
bool IsLocalHost(std::string_view host);

// application/x-www-form-urlencoded (Einrichtungsseite)
SetupData ParseSetupForm(std::string_view body);
// Prüft und normalisiert die Adressen. need_wifi=false für Geräte ohne eigenes WLAN (virtuelles Gerät).
SetupProblem ValidateSetup(SetupData& d, bool need_wifi = true);
StrId SetupProblemText(SetupProblem p);

// Gespeicherte Verbindung (Storage-Schlüssel "cfg" und "wifi").
// Lädt nur die Felder der Einrichtung; true, wenn eine Verbindung eingerichtet ist.
bool LoadStoredConfig(const Storage& s, AppConfig& cfg);
void SaveStoredConfig(Storage& s, const AppConfig& cfg);
std::vector<WifiCred> LoadWifi(const Storage& s);
void AddWifi(Storage& s, WifiCred w);  // neuestes zuerst, höchstens 5, gleiche SSID ersetzt
void ForgetSetup(Storage& s);          // Verbindung und WLANs löschen (Zurücksetzen)

// Kopplung: POST {hub}/api/device/pair  {"code":"123456","name":"OWUI Ink 4F2A"}
//           → {"url_primary":…,"url_secondary":…,"api_key":…,"hub_token":…}
std::string PairRequestJson(std::string_view code, std::string_view device_name);
bool ApplyPairResponse(std::string_view json, AppConfig& cfg);

class SetupFlow {
public:
    enum class State { Idle, Joining, Pairing, Checking, Done, Failed };
    struct Response {
        int status = 200;
        std::string content_type = "application/json";
        std::string body;
        std::string location;  // für Weiterleitungen (Erkennung von Anmeldeseiten am Handy)
    };

    // device_name z. B. "OWUI Ink 4F2A"; need_wifi=false: Gerät ist schon im Netz
    SetupFlow(Platform& p, std::string device_name, bool need_wifi = true);
    ~SetupFlow();

    // Webserver der Einrichtungsseite: jede Anfrage hierher geben
    Response Handle(std::string_view method, std::string_view path, std::string_view body);
    void SetScanResults(std::vector<std::string> ssids);
    // Rückmeldung der Plattform nach join_wifi
    void OnWifiResult(bool connected);

    State state() const { return state_; }
    StrId message() const { return message_; }  // was gerade passiert bzw. warum es scheiterte
    const AppConfig& config() const { return cfg_; }
    std::string StatusJson() const;

    // Plattform: mit diesem WLAN verbinden und danach OnWifiResult melden
    std::function<void(const std::string& ssid, const std::string& pass)> join_wifi;
    std::function<void()> on_change;  // Zustand geändert (Bildschirm neu zeichnen)

private:
    void Set(State s, StrId msg);
    void AfterWifi();
    void Pair();
    void Check(size_t which);
    void Finish();

    Platform& p_;
    std::string name_;
    bool need_wifi_;
    State state_ = State::Idle;
    StrId message_ = StrId::SetupWaiting;
    SetupData data_;
    AppConfig cfg_;
    std::vector<std::string> scan_;
    uint32_t req_ = 0;
    std::string buf_;
    int status_ = 0;
};

const char* SetupPageHtml();

}  // namespace owui
