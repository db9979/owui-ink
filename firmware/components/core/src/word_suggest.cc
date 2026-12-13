// SPDX-License-Identifier: MIT
#include "owui/word_suggest.h"

#include <algorithm>

#include "owui/platform.h"

namespace owui {
namespace {

#include "word_lists.inc"

bool IsWordByte(unsigned char c) {
    // Buchstaben, Ziffern, Bindestrich, Apostroph und alle UTF-8-Bytes (Umlaute …)
    return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
           c == '\'';
}

bool HasLetter(std::string_view w) {
    for (unsigned char c : w)
        if (c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
    return false;
}

// Erster Buchstabe groß? (ASCII und Ä Ö Ü)
bool StartsUpper(std::string_view w) {
    if (w.empty()) return false;
    unsigned char c = w[0];
    if (c >= 'A' && c <= 'Z') return true;
    if (c == 0xC3 && w.size() > 1) {
        unsigned char d = w[1];
        return d == 0x84 || d == 0x96 || d == 0x9C;
    }
    return false;
}

std::string Capitalize(std::string w) {
    if (w.empty()) return w;
    unsigned char c = w[0];
    if (c >= 'a' && c <= 'z') w[0] = char(c - 32);
    else if (c == 0xC3 && w.size() > 1) {
        unsigned char d = w[1];
        if (d == 0xA4 || d == 0xB6 || d == 0xBC) w[1] = char(d - 0x20);  // ä ö ü → Ä Ö Ü
    }
    return w;
}

std::string Lower(std::string_view w) {
    std::string out(w);
    for (size_t i = 0; i < out.size(); ++i) {
        unsigned char c = out[i];
        if (c >= 'A' && c <= 'Z') out[i] = char(c + 32);
        else if (c == 0xC3 && i + 1 < out.size()) {
            unsigned char d = out[i + 1];
            if (d == 0x84 || d == 0x96 || d == 0x9C) out[i + 1] = char(d + 0x20);
            ++i;
        }
    }
    return out;
}

// Satzanfang: nichts davor oder davor endet ein Satz
bool SentenceStart(std::string_view before) {
    size_t i = before.size();
    while (i > 0 && (before[i - 1] == ' ' || before[i - 1] == '\n')) --i;
    if (i == 0) return true;
    char c = before[i - 1];
    return c == '.' || c == '!' || c == '?' || (i < before.size() && before[i] == '\n');
}

}  // namespace

std::string WordSuggest::Fold(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = s[i];
        if (c >= 'A' && c <= 'Z') { out += char(c + 32); continue; }
        if (c == 0xC3 && i + 1 < s.size()) {
            unsigned char d = s[i + 1];
            char m = 0;
            switch (d) {
                case 0xA4: case 0x84: m = 'a'; break;  // ä Ä
                case 0xB6: case 0x96: m = 'o'; break;  // ö Ö
                case 0xBC: case 0x9C: m = 'u'; break;  // ü Ü
                case 0x9F: out += "ss"; ++i; continue; // ß
                case 0xA9: case 0x89: m = 'e'; break;  // é É
                default: break;
            }
            if (m) { out += m; ++i; continue; }
        }
        out += char(c);
    }
    return out;
}

size_t WordSuggest::WordStart(std::string_view text) {
    size_t i = text.size();
    while (i > 0 && IsWordByte(static_cast<unsigned char>(text[i - 1]))) --i;
    return i;
}

std::string WordSuggest::Apply(std::string_view text, std::string_view word) {
    std::string out(text.substr(0, WordStart(text)));
    out += word;
    out += ' ';
    return out;
}

WordSuggest::Entry* WordSuggest::FindLearned(std::string_view folded) {
    for (auto& e : learned_)
        if (Fold(e.word) == folded) return &e;
    return nullptr;
}

void WordSuggest::Learn(std::string_view text) {
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && !IsWordByte(static_cast<unsigned char>(text[i]))) ++i;
        size_t start = i;
        while (i < text.size() && IsWordByte(static_cast<unsigned char>(text[i]))) ++i;
        std::string_view w = text.substr(start, i - start);
        while (!w.empty() && (w.back() == '-' || w.back() == '\'')) w.remove_suffix(1);
        while (!w.empty() && (w.front() == '-' || w.front() == '\'')) w.remove_prefix(1);
        if (w.size() < 2 || w.size() > 32 || !HasLetter(w)) continue;
        std::string word(w);
        std::string folded = Fold(word);
        // Großgeschrieben nur wegen Satzanfang? Dann klein merken, wenn die Liste das Wort klein kennt
        if (StartsUpper(word) && SentenceStart(text.substr(0, start))) {
            std::string low = Lower(word);
            auto list_has = [&](const char* const* b, const char* const* e) {
                for (auto p = b; p != e; ++p)
                    if (low == *p) return true;
                return false;
            };
            bool known = list_has(std::begin(kWordsDe), std::end(kWordsDe)) ||
                         list_has(std::begin(kWordsEn), std::end(kWordsEn));
            if (known) word = low;
        }
        if (Entry* e = FindLearned(folded)) {
            e->count++;
            // Schreibweise übernehmen, wenn sie mitten im Satz anders ist (z. B. Nomen)
            if (!SentenceStart(text.substr(0, start))) e->word = word;
        } else {
            if (learned_.size() >= kMaxLearned) {
                // seltenstes (bei Gleichstand ältestes) Wort fällt weg
                auto it = std::min_element(learned_.begin(), learned_.end(),
                                           [](const Entry& a, const Entry& b) { return a.count < b.count; });
                learned_.erase(it);
            }
            learned_.push_back({word, 1});
        }
        dirty_ = true;
    }
}

std::vector<std::string> WordSuggest::Suggest(std::string_view text, size_t n) const {
    std::vector<std::string> out;
    if (n == 0 || text.empty()) return out;
    size_t ws = WordStart(text);
    std::string_view prefix = text.substr(ws);
    std::string_view before = text.substr(0, ws);
    bool cap = StartsUpper(prefix) || SentenceStart(before);
    std::string fp = Fold(prefix);
    std::vector<std::string> seen;  // gefaltet, gegen Doppelte

    auto add = [&](const std::string& w) {
        std::string f = Fold(w);
        if (std::find(seen.begin(), seen.end(), f) != seen.end()) return;
        seen.push_back(f);
        out.push_back(cap ? Capitalize(w) : w);
    };

    // 1. eigene Wörter, häufigste zuerst
    std::vector<const Entry*> mine;
    for (const auto& e : learned_) {
        if (fp.empty() && e.count < 2) continue;  // ohne Präfix nur wirklich oft benutzte
        std::string f = Fold(e.word);
        if (f.size() >= fp.size() && f.compare(0, fp.size(), fp) == 0 && f != fp) mine.push_back(&e);
    }
    std::stable_sort(mine.begin(), mine.end(), [](const Entry* a, const Entry* b) { return a->count > b->count; });
    for (const Entry* e : mine) {
        if (out.size() >= n) return out;
        add(e->word);
    }
    if (fp.empty()) return out;  // ohne Präfix keine Liste raten

    // 2. eingebaute Liste der Gerätesprache in Häufigkeitsfolge, dann die andere Sprache zum Auffüllen
    struct List { const char* const* b; const char* const* e; };
    const List de{std::begin(kWordsDe), std::end(kWordsDe)}, en{std::begin(kWordsEn), std::end(kWordsEn)};
    const List lists[2] = {lang_ == UiLang::De ? de : en, lang_ == UiLang::De ? en : de};
    for (const List& l : lists)
        for (auto p = l.b; p != l.e && out.size() < n; ++p) {
            std::string f = Fold(*p);
            if (f.size() > fp.size() && f.compare(0, fp.size(), fp) == 0) add(*p);
        }
    // 3. Schreibweise korrigieren, wenn das Wort schon vollständig getippt ist (fur → für)
    for (const List& l : lists)
        for (auto p = l.b; p != l.e && out.size() < n; ++p)
            if (Fold(*p) == fp && std::string_view(*p) != prefix) add(*p);
    return out;
}

void WordSuggest::Load(const Storage& s) {
    learned_.clear();
    std::string v = s.Get("vocab");
    size_t i = 0;
    while (i < v.size() && learned_.size() < kMaxLearned) {
        size_t end = v.find(';', i);
        if (end == std::string::npos) end = v.size();
        std::string_view item(v.data() + i, end - i);
        size_t colon = item.rfind(':');
        if (colon != std::string_view::npos && colon > 0) {
            uint32_t c = 0;
            for (char ch : item.substr(colon + 1))
                if (ch >= '0' && ch <= '9') c = c * 10 + uint32_t(ch - '0');
            if (c > 0) learned_.push_back({std::string(item.substr(0, colon)), c});
        }
        i = end + 1;
    }
    dirty_ = false;
}

void WordSuggest::Save(Storage& s) {
    if (!dirty_) return;
    std::string v;
    for (const auto& e : learned_) {
        v += e.word;
        v += ':';
        v += std::to_string(e.count);
        v += ';';
    }
    s.Set("vocab", v);
    dirty_ = false;
}

}  // namespace owui
