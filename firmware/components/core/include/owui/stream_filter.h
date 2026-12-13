// SPDX-License-Identifier: MIT
// Entfernt Blöcke aus Modellantworten, die nicht für Menschen gedacht sind:
//   <tool_call>…</tool_call>   (Werkzeugaufruf als Text, wenn das Modell ihn nicht strukturiert liefert)
//   <think>…</think>, <thinking>…</thinking>, <reasoning>…</reasoning>   (Denkprozess)
//   <details …>…</details>     (so speichert OpenWebUI Werkzeug-Ergebnisse und Denkprozess im Verlauf)
// Funktioniert auch während des Streamens: ein Tag darf über mehrere Teile verteilt ankommen.
#pragma once
#include <string>
#include <string_view>

namespace owui {

class StreamTagFilter {
public:
    // Liefert den sichtbaren Teil; ein möglicher Tag-Anfang am Ende wird zurückgehalten.
    std::string Feed(std::string_view chunk);
    // Ende des Streams: Zurückgehaltenes ausgeben (ein offener Block bleibt verborgen).
    std::string Finish();
    void Reset();
    // true, solange gerade ein verborgener Block läuft (z. B. „Werkzeug läuft“ anzeigen)
    bool inside() const { return depth_ > 0; }

private:
    std::string pending_;  // noch nicht entschiedener Text ab einem '<'
    int depth_ = 0;        // Verschachtelung gleichnamiger Blöcke (<details> in <details>)
    std::string open_;     // Tag-Name des aktuellen Blocks
};

// Für fertige Texte (z. B. aus dem Verlauf geladen)
std::string StripHiddenBlocks(std::string_view text);
// Für Zwischenstände (Antwort läuft noch): ein möglicher Tag-Anfang am Ende bleibt verborgen
std::string VisiblePrefix(std::string_view text);

}  // namespace owui
