// SPDX-License-Identifier: MIT
// Schnellstart-Kacheln im leeren Gespräch: feste Fragen mit einem Tipp (im Hub pflegbar).
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct QuickAction {
    std::string label;   // Text auf der Kachel
    std::string prompt;  // Frage an den Assistenten bzw. Anfang des Textes
    bool web = false;    // Websuche für diese Frage erzwingen
    bool edit = false;   // erst in der Tastatur öffnen (z. B. „Übersetze ins Englische: “)
};

constexpr size_t kMaxQuickActions = 8;

// {"actions":[{"label":…,"prompt":…,"web":true,"edit":false}, …]} oder nur das Feld.
// Ungültige Einträge werden übersprungen, höchstens kMaxQuickActions.
std::vector<QuickAction> ParseQuickActions(std::string_view json);
std::string SerializeQuickActions(const std::vector<QuickAction>& actions);
// Vorgaben in der aktuellen Sprache der Oberfläche
std::vector<QuickAction> DefaultQuickActions();

}  // namespace owui
