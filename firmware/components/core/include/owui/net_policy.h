// SPDX-License-Identifier: MIT
// Netzregeln ohne Hardware: welcher Weg (WLAN/4G), welche Instanz-URL, wie sparsam.
// Der net_manager der Firmware (und der Szenario-Regler im virtuellen Gerät) liefert die Zustände,
// diese Klasse entscheidet. Dadurch sind Failover und Datensparmodus host-testbar.
#pragma once
#include <cstdint>
#include <string>

namespace owui {

enum class NetLink { None, Wifi, Cellular };
enum class NetMode { Auto, WifiOnly, CellularOnly };

struct LinkState {
    bool wifi_up = false;      // verbunden + IP
    bool cellular_up = false;  // registriert + Daten-Netif aktiv
    bool wifi_healthy = true;  // letzter Health-Ping zur Instanz über WLAN ok
};

// Auto: WLAN bevorzugt; fällt auf 4G, wenn WLAN fehlt oder die Instanz darüber nicht antwortet.
NetLink SelectLink(NetMode mode, const LinkState& s);

// Zwei Instanz-URLs: primär (oft LAN, nur im WLAN sinnvoll) und öffentlich (Reverse-Proxy/Tunnel).
// Über 4G wird direkt die öffentliche URL genommen. Im WLAN zuerst primär; nach `kMaxFailures`
// Fehlschlägen in Folge auf die öffentliche wechseln, bis ein Linkwechsel neu bewertet.
class UrlSelector {
public:
    static constexpr int kMaxFailures = 2;
    UrlSelector(std::string primary, std::string secondary)
        : primary_(std::move(primary)), secondary_(std::move(secondary)) {}

    const std::string& Current(NetLink link) const;
    void ReportSuccess(NetLink link);
    void ReportFailure(NetLink link);
    void OnLinkChanged();  // neu bewerten (z. B. nach WLAN-Wechsel)
    bool has_secondary() const { return !secondary_.empty(); }

private:
    std::string primary_, secondary_;
    int failures_ = 0;
    bool use_secondary_ = false;
};

enum class DataSaver { Off, Auto, On };  // Auto = nur über 4G

struct TransferPolicy {
    int opus_bitrate = 24000;        // Aufnahme
    int max_image_width = 1216;      // Bild-Downloads (Vollbild-Ansicht)
    uint32_t max_image_bytes = 4u << 20;
    bool prefetch_images = true;     // Bilder schon während des Streams laden
    bool background_sync = true;     // Verlauf/Modelle im Hintergrund aktualisieren
    bool follow_ups = true;          // Antwortvorschläge holen
    bool saving = false;
};
TransferPolicy MakeTransferPolicy(NetLink link, DataSaver saver);

// Monatlicher Datenzähler (nur 4G zählt). Monat als Schlüssel JJJJMM, Rollover setzt zurück.
class DataUsage {
public:
    void Add(NetLink link, uint64_t bytes, int month_key);
    uint64_t used(int month_key) const { return month_key == month_ ? used_ : 0; }
    void set_limit(uint64_t bytes) { limit_ = bytes; }  // 0 = kein Limit
    // Ein Hinweis bei 80 %, einer bei 100 %; jeder nur einmal pro Monat.
    enum class Warn { None, Near, Reached };
    Warn TakeWarning();
    bool limit_reached() const { return limit_ && used_ >= limit_; }

    // Für NVS: Zustand speichern/laden
    int month() const { return month_; }
    void Restore(int month_key, uint64_t used) { month_ = month_key; used_ = used; warned_ = 0; }

private:
    int month_ = 0;
    uint64_t used_ = 0, limit_ = 0;
    int warned_ = 0;  // 0 nichts, 1 Near gemeldet, 2 Reached gemeldet
};

}  // namespace owui
