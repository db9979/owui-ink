// SPDX-License-Identifier: MIT
// Wortvorschläge für die Bildschirmtastatur: eingebaute Häufigkeitsliste (DE/EN)
// plus Wörter, die die Person selbst benutzt (gelernt aus gesendeten Fragen).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "owui/i18n.h"

namespace owui {

class Storage;

class WordSuggest {
public:
    static constexpr size_t kMaxLearned = 300;

    void SetLang(UiLang lang) { lang_ = lang; }
    void Load(const Storage& s);   // Schlüssel "vocab"
    void Save(Storage& s);         // nur, wenn sich etwas geändert hat
    bool dirty() const { return dirty_; }

    // Wörter eines gesendeten Texts merken (Zähler steigt)
    void Learn(std::string_view text);
    size_t learned() const { return learned_.size(); }

    // Bis zu n Vorschläge für das Wort, das gerade getippt wird.
    // Leeres Präfix direkt nach einem Leerzeichen: häufigste eigene Wörter.
    std::vector<std::string> Suggest(std::string_view text, size_t n = 3) const;

    // Byte-Position, an der das aktuelle Wort beginnt
    static size_t WordStart(std::string_view text);
    // Aktuelles Wort durch word ersetzen und ein Leerzeichen anhängen
    static std::string Apply(std::string_view text, std::string_view word);
    // Kleinbuchstaben, Umlaute ohne Punkte, ß → ss (für den Vergleich)
    static std::string Fold(std::string_view s);

private:
    struct Entry {
        std::string word;
        uint32_t count = 0;
    };
    Entry* FindLearned(std::string_view folded);
    UiLang lang_ = UiLang::De;
    std::vector<Entry> learned_;
    bool dirty_ = false;
};

}  // namespace owui
