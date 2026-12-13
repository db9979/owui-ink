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
    "QR-Code mit dem Handy scannen",
    "Die Einrichtungsseite öffnet sich",
    "OpenWebUI-Adresse und API-Schlüssel eintragen",
    "WLAN",
    "Passwort",
    "verbunden",
    "Bereitschaft",
    "nicht verbunden",
    "lädt",
    "Letzte Antwort",
    "Abbrechen",
    "Leerzeichen",
    "Mobilfunk",
    "Verbindung",
    "In OpenWebUI unter Einstellungen → Konto einen neuen API-Schlüssel erzeugen und über die Einrichtung eintragen.",
    "Läuft OpenWebUI? Unterwegs braucht das Gerät die öffentliche Adresse (zweite URL in der Einrichtung).",
    "Die Adresse in der Einrichtung prüfen – sie muss auf die OpenWebUI-Startseite zeigen.",
    "In OpenWebUI unter Admin → Einstellungen → Audio eine Engine wählen.",
    "WLAN oder 4G unter Netzwerk prüfen.",
    "Chats",
    "Neuer Chat",
    "Lädt …",
    "Noch keine Chats",
    "Weitere laden",
    "Heute",
    "Gestern",
    "Nachrichten",
    "Was sind die wichtigsten Nachrichten von heute? Fasse die 5 wichtigsten Meldungen kurz zusammen, mit Quelle.",
    "Nutzt Werkzeug …",
    "Schnellstart",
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
    "Scan the QR code with your phone",
    "The setup page opens",
    "Enter your OpenWebUI address and API key",
    "Wi-Fi",
    "Password",
    "connected",
    "standby",
    "not connected",
    "charging",
    "Last answer",
    "Cancel",
    "space",
    "Cellular",
    "Connection",
    "Create a new API key in OpenWebUI under Settings → Account and enter it via setup.",
    "Is OpenWebUI running? On the go the device needs the public address (second URL in setup).",
    "Check the address in setup – it must point to the OpenWebUI start page.",
    "Choose an engine in OpenWebUI under Admin → Settings → Audio.",
    "Check Wi-Fi or 4G under Network.",
    "Chats",
    "New chat",
    "Loading …",
    "No chats yet",
    "Load more",
    "Today",
    "Yesterday",
    "News",
    "What are today's top news? Briefly summarize the 5 most important stories, with sources.",
    "Using a tool …",
    "Quick start",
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
