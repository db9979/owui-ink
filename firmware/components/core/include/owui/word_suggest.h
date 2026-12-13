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
    static constexpr size_t kMaxPairs = 400;  // gelernte Wortfolgen („wird das“ → „Wetter“)

    void SetLang(UiLang lang) { lang_ = lang; }
    void Load(const Storage& s);   // Schlüssel "vocab"
    void Save(Storage& s);         // nur, wenn sich etwas geändert hat
    bool dirty() const { return dirty_; }

    // Wörter eines gesendeten Texts merken (Zähler steigt)
    void Learn(std::string_view text);
    size_t learned() const { return learned_.size(); }
    size_t pairs() const { return pairs_.size(); }
    // Für die Verwaltung (Hub): eigene Wörter mit Zähler, häufigste zuerst; vergessen
    std::vector<std::pair<std::string, uint32_t>> Learned() const;
    bool Forget(std::string_view word);  // Wort und seine Wortfolgen
    void ForgetAll();

    // Bis zu n Vorschläge für das Wort, das gerade getippt wird: passende Wortanfänge, dann
    // Korrekturen bei Tippfehlern („Wetetr“ → „Wetter“).
    // Leeres Präfix direkt nach einem Leerzeichen: nächstes Wort („Wie wird das “ → „Wetter“).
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
    struct Pair {
        std::string prev;  // gefaltet
        std::string next;  // Schreibweise wie benutzt
        uint32_t count = 0;
    };
    Entry* FindLearned(std::string_view folded);
    void LearnPair(const std::string& prev_folded, const std::string& next);
    UiLang lang_ = UiLang::De;
    std::vector<Entry> learned_;
    std::vector<Pair> pairs_;
    bool dirty_ = false;
};

}  // namespace owui
