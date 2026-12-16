// SPDX-License-Identifier: MIT
// Sichere Firmware-Updates: signiertes Manifest (Ed25519), Prüfsumme des Images (SHA-256),
// kein Downgrade, und die Regel, wann ein neu gestartetes Image als gesund gilt (Rollback).
// Rein logisch und host-testbar; das Schreiben in den Flash macht die Plattform (ESP-IDF esp_ota_*).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace owui {

class Sha256 {
public:
    Sha256();
    void Update(const void* data, size_t len);
    std::array<uint8_t, 32> Final();
    static std::string Hex(std::string_view data);  // Bequemlichkeit für Tests

private:
    void Block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t buf_len_ = 0;
    uint64_t total_ = 0;
};

std::string ToHex(const uint8_t* p, size_t n);
bool FromHex(std::string_view hex, uint8_t* out, size_t n);         // genau n Bytes
bool FromBase64(std::string_view b64, uint8_t* out, size_t n);      // genau n Bytes

// "1.2.3" < "1.10.0"; fehlende Teile zählen als 0. <0, 0, >0
int CompareVersions(std::string_view a, std::string_view b);

// GET /api/ota/manifest des Hubs
struct OtaManifest {
    std::string version, url, sha256, signature, notes;
    size_t size = 0;
};
std::optional<OtaManifest> ParseOtaManifest(std::string_view json);

// Genau dieser Text wird signiert (tools/ota/ota_sign.py erzeugt ihn identisch)
std::string OtaSignedMessage(std::string_view version, size_t size, std::string_view sha256_hex);

enum class OtaCheck {
    Ok,
    NotNewer,       // gleiche oder ältere Version (kein Downgrade)
    NoKey,          // Gerät hat keinen öffentlichen Schlüssel: Updates aus
    Unsigned,       // Manifest ohne Signatur
    BadSignature,
    BadManifest,    // Felder fehlen oder unsinnig
    TooLarge,       // passt nicht in die Update-Partition
};
const char* ToString(OtaCheck c);
// public_key_hex: 64 Hex-Zeichen (leer = keine Updates)
OtaCheck CheckOtaManifest(const OtaManifest& m, std::string_view current_version, std::string_view public_key_hex,
                          size_t max_size);

// Antwort von GET /api/ota/manifest bewerten. Ok: out ist das angebotene Update.
// Kaputte oder fehlende Antwort: BadManifest.
OtaCheck EvaluateOtaManifest(std::string_view json, std::string_view current_version, std::string_view public_key_hex,
                             size_t max_size, OtaManifest* out);

// Wann das Gerät nach Updates fragt und wann es ein angebotenes Update von selbst installiert
struct OtaPolicy {
    static constexpr int64_t kFirstCheckMs = 2 * 60 * 1000;      // nach dem Start (erst Netz und Hub)
    static constexpr int64_t kCheckEveryMs = 6 * 3600 * 1000LL;  // danach alle 6 Stunden
    static constexpr int64_t kRetryMs = 30 * 60 * 1000;          // nach einem Fehlschlag
    static constexpr int kMinBattery = 30;                       // ohne Strom: so viel Akku mindestens
    // Von selbst nur in Ruhe: am Strom (Dock oder Ladekabel), nichts los, kein Fehlschlag mit dieser Version
    static bool AutoInstall(bool on_power, bool idle, bool failed_before) { return on_power && idle && !failed_before; }
    // Von Hand: nicht bei fast leerem Akku (Abbruch mitten im Schreiben schadet nicht, kostet aber den Versuch)
    static bool ManualAllowed(bool on_power, int battery) { return on_power || battery < 0 || battery >= kMinBattery; }
};

// Prüft das Image beim Herunterladen, Block für Block
class OtaImageVerifier {
public:
    enum class Result { Ok, SizeMismatch, HashMismatch };
    explicit OtaImageVerifier(const OtaManifest& m) : size_(m.size), sha_(m.sha256) {}
    bool Feed(const void* data, size_t len);  // false: mehr Daten als angekündigt → abbrechen
    Result Finish();
    size_t received() const { return got_; }

private:
    size_t size_;
    std::string sha_;
    size_t got_ = 0;
    Sha256 hash_;
};

// Rückfall: Ein frisch installiertes Image startet „auf Probe“. Es gilt als gesund, wenn die Oberfläche
// läuft und OpenWebUI erreicht wurde und es danach eine Weile stabil bleibt. Erreicht es den Server trotz
// Netz nicht, oder hängt es vorher, startet der Bootloader wieder die alte Version.
class BootHealth {
public:
    static constexpr int64_t kStableMs = 15000;        // so lange nach Erfolg ohne Absturz
    static constexpr int64_t kGiveUpMs = 10 * 60000;   // so lange Netz da, aber Server nie erreicht → zurück

    enum class Decision { Nothing, MarkValid, Rollback };
    void Start(bool pending_verify, int64_t now) { pending_ = pending_verify; start_ = now; }
    void UiReady(int64_t now) { if (ui_ < 0) ui_ = now; }
    void ServerReached(int64_t now) { if (server_ < 0) server_ = now; }
    void NetworkUp(int64_t now) { if (net_ < 0) net_ = now; }
    Decision Tick(int64_t now);
    bool pending() const { return pending_; }

private:
    bool pending_ = false;
    int64_t start_ = 0, ui_ = -1, server_ = -1, net_ = -1;
};

}  // namespace owui
