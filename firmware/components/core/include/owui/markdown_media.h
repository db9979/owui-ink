// SPDX-License-Identifier: MIT
// Findet Bilder in Antworten und löst Instanz-relative URLs auf.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct MarkdownImage {
    std::string alt;
    std::string url;     // wie im Text
    size_t offset = 0;   // Position im Text (für die Paginierung)
};

// Alle Markdown-Bilder ![alt](url "titel") im Text.
std::vector<MarkdownImage> ExtractImages(std::string_view markdown);

// Macht eine Bild-URL absolut. Relative Pfade (/api/v1/files/...) beziehen sich auf die
// Instanz-Basis-URL. data:-URIs bleiben unverändert. Gibt "" für ungültige Schemes zurück.
std::string ResolveUrl(std::string_view base_url, std::string_view url);

// true, wenn die URL zur Instanz gehört (dann wird der API-Key mitgeschickt).
// Niemals den Key an fremde Hosts senden.
bool IsSameOrigin(std::string_view base_url, std::string_view absolute_url);

}  // namespace owui
