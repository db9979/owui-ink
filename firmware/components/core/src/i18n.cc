// SPDX-License-Identifier: MIT
#include "owui/i18n.h"

#include <atomic>

namespace owui {
namespace {

constexpr size_t kN = static_cast<size_t>(StrId::Count);

constexpr const char* kDe[kN] = {
    "Halten zum Sprechen",
    "Loslassen = Senden",
    "Ich höre zu …",
    "Verstehe …",
    "Denkt nach …",
    "Spricht …",
    "Stopp",
    "Du",
    "Assistent",
    "Neu",
    "Assistent wählen",
    "Senden",
    "Tippen für Vollbild",
    "Kein Netz",
    "OpenWebUI nicht erreichbar",
    "API-Schlüssel ungültig",
    "Spracherkennung ist in OpenWebUI nicht eingerichtet",
    "Sprachausgabe ist in OpenWebUI nicht eingerichtet",
    "Angedockt",
    "Antippen und sprechen",
    "Automatisch",
    "Nur WLAN",
    "Nur 4G",
    "Datensparmodus",
    "Mit dem Handy einrichten",
    "Unter dieser Adresse läuft keine OpenWebUI",
    "Anfrage fehlgeschlagen",
    "Nichts verstanden – bitte noch einmal",
    "unterbrochen",
    "Quellen",
    "Vorschläge",
    "Nachricht eingeben …",
    "Tastatur",
    "Mikro",
    "Einstellungen",
    "Netzwerk",
    "Datenverbrauch diesen Monat",
    "Erneut versuchen",
    "Assistenten",
    "Modelle",
    "Schließen",
};

constexpr const char* kEn[kN] = {
    "Hold to talk",
    "Release to send",
    "Listening …",
    "Transcribing …",
    "Thinking …",
    "Speaking …",
    "Stop",
    "You",
    "Assistant",
    "New",
    "Choose assistant",
    "Send",
    "Tap for full screen",
    "No network",
    "OpenWebUI unreachable",
    "Invalid API key",
    "Speech recognition is not set up in OpenWebUI",
    "Text-to-speech is not set up in OpenWebUI",
    "Docked",
    "Tap and speak",
    "Automatic",
    "Wi-Fi only",
    "4G only",
    "Data saver",
    "Set up with your phone",
    "No OpenWebUI at this address",
    "Request failed",
    "Didn't catch that – please try again",
    "interrupted",
    "Sources",
    "Suggestions",
    "Type a message …",
    "Keyboard",
    "Mic",
    "Settings",
    "Network",
    "Data used this month",
    "Try again",
    "Assistants",
    "Models",
    "Close",
};

std::atomic<UiLang> g_lang{UiLang::De};

}  // namespace

void SetUiLang(UiLang lang) { g_lang = lang; }
UiLang GetUiLang() { return g_lang; }

const char* Tr(StrId id, UiLang lang) {
    size_t i = static_cast<size_t>(id);
    if (i >= kN) return "";
    const char* s = (lang == UiLang::De ? kDe : kEn)[i];
    return s ? s : "";
}

const char* Tr(StrId id) { return Tr(id, g_lang); }

UiLang ParseUiLang(const char* code) {
    if (code && (code[0] == 'd' || code[0] == 'D') && (code[1] == 'e' || code[1] == 'E')) return UiLang::De;
    return UiLang::En;
}

}  // namespace owui
