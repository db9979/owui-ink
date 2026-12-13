// SPDX-License-Identifier: MIT
#include "owui/word_suggest.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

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

// Häufige Wortfolgen: Vorgängerwort (gefaltet) → typische nächste Wörter
struct Next { const char* prev; const char* next; };  // next: durch | getrennt
constexpr Next kNextDe[] = {
    {"wie", "wird|ist|geht|viel|lange|spät|komme"}, {"wird", "das|es|morgen|heute"},
    {"das", "Wetter|ist|war|wird"}, {"ist", "das|es|der|die|heute"}, {"was", "ist|kann|gibt|kostet|bedeutet"},
    {"ich", "habe|bin|möchte|brauche|will|muss|kann"}, {"kannst", "du"}, {"du", "mir|bitte|das"},
    {"mir", "bitte|helfen|sagen|erklären"}, {"bitte", "erkläre|fasse|übersetze|schreibe|suche"},
    {"guten", "Morgen|Tag|Abend"}, {"vielen", "Dank"}, {"bis", "morgen|später|bald"},
    {"in", "der|die|den|Berlin"}, {"heute", "Abend|Morgen|Nachmittag"}, {"morgen", "früh|Abend"},
    {"um", "wie|Uhr"}, {"wo", "ist|kann|gibt"}, {"wann", "ist|kommt|fährt|öffnet"},
    {"welche", "Termine"}, {"habe", "ich"}, {"gibt", "es"}, {"fasse", "zusammen"},
    {"erkläre", "mir"}, {"erinnere", "mich"}, {"mich", "an|um"}, {"auf", "Englisch|Deutsch"},
    {"wetter", "morgen|heute|am"}, {"am", "Wochenende|Montag|Dienstag|Mittwoch|Donnerstag|Freitag|Samstag|Sonntag"},
    {"der", "Zug|Termin"}, {"die", "Nachrichten"}, {"zum", "Beispiel"}, {"kein", "Problem"},
};
constexpr Next kNextEn[] = {
    {"what", "is|are|about|time"}, {"how", "do|is|much|many|long|are"}, {"is", "the|it|there"},
    {"i", "need|have|want|am|would"}, {"can", "you|i"}, {"you", "please|help"}, {"please", "explain|summarize|translate|write"},
    {"good", "morning|night"}, {"thank", "you"}, {"the", "weather|news"}, {"weather", "today|tomorrow"},
    {"what's", "the"}, {"in", "the"}, {"to", "the"}, {"remind", "me"}, {"see", "you"},
};

// Tippfehler-Abstand (Levenshtein mit Vertauschung benachbarter Zeichen), Bytes der gefalteten Wörter
int Distance(const std::string& a, const std::string& b, int limit) {
    int n = int(a.size()), m = int(b.size());
    if (std::abs(n - m) > limit) return limit + 1;
    std::vector<int> pp(m + 1), p(m + 1), c(m + 1);
    for (int j = 0; j <= m; ++j) p[j] = j;
    for (int i = 1; i <= n; ++i) {
        c[0] = i;
        int best = c[0];
        for (int j = 1; j <= m; ++j) {
            int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            c[j] = std::min({p[j] + 1, c[j - 1] + 1, p[j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) c[j] = std::min(c[j], pp[j - 2] + 1);
            best = std::min(best, c[j]);
        }
        if (best > limit) return limit + 1;
        pp = p;
        p = c;
    }
    return p[m];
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

void WordSuggest::LearnPair(const std::string& prev, const std::string& next) {
    for (auto& p : pairs_)
        if (p.prev == prev && Fold(p.next) == Fold(next)) {
            p.count++;
            p.next = next;
            return;
        }
    if (pairs_.size() >= kMaxPairs) {
        auto it = std::min_element(pairs_.begin(), pairs_.end(),
                                   [](const Pair& a, const Pair& b) { return a.count < b.count; });
        pairs_.erase(it);
    }
    pairs_.push_back({prev, next, 1});
}

void WordSuggest::Learn(std::string_view text) {
    size_t i = 0;
    std::string prev;  // gefaltetes Vorgängerwort im selben Satz
    while (i < text.size()) {
        size_t gap = i;
        while (i < text.size() && !IsWordByte(static_cast<unsigned char>(text[i]))) ++i;
        for (size_t k = gap; k < i; ++k)  // Satzende oder Komma trennt Wortfolgen
            if (text[k] == '.' || text[k] == '!' || text[k] == '?' || text[k] == ',' || text[k] == '\n') prev.clear();
        size_t start = i;
        while (i < text.size() && IsWordByte(static_cast<unsigned char>(text[i]))) ++i;
        std::string_view w = text.substr(start, i - start);
        while (!w.empty() && (w.back() == '-' || w.back() == '\'')) w.remove_suffix(1);
        while (!w.empty() && (w.front() == '-' || w.front() == '\'')) w.remove_prefix(1);
        if (w.size() < 2 || w.size() > 32 || !HasLetter(w)) {
            prev.clear();
            continue;
        }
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
        if (!prev.empty()) LearnPair(prev, word);
        prev = folded;
        dirty_ = true;
    }
}

std::vector<std::pair<std::string, uint32_t>> WordSuggest::Learned() const {
    std::vector<std::pair<std::string, uint32_t>> out;
    for (const auto& e : learned_) out.emplace_back(e.word, e.count);
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

bool WordSuggest::Forget(std::string_view word) {
    std::string f = Fold(word);
    size_t before = learned_.size() + pairs_.size();
    learned_.erase(std::remove_if(learned_.begin(), learned_.end(), [&](const Entry& e) { return Fold(e.word) == f; }),
                   learned_.end());
    pairs_.erase(std::remove_if(pairs_.begin(), pairs_.end(),
                                [&](const Pair& p) { return p.prev == f || Fold(p.next) == f; }),
                 pairs_.end());
    bool changed = learned_.size() + pairs_.size() != before;
    dirty_ |= changed;
    return changed;
}

void WordSuggest::ForgetAll() {
    dirty_ |= !learned_.empty() || !pairs_.empty();
    learned_.clear();
    pairs_.clear();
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

    if (fp.empty()) {
        // Nächstes Wort: gelernte Wortfolgen, dann eingebaute, dann oft benutzte eigene Wörter
        size_t pe = before.size();
        while (pe > 0 && (before[pe - 1] == ' ')) --pe;
        std::string_view pw = before.substr(0, pe);
        std::string prev = (pe > 0 && IsWordByte(static_cast<unsigned char>(before[pe - 1])))
                               ? Fold(pw.substr(WordStart(pw)))
                               : std::string();
        if (!prev.empty()) {
            std::vector<const Pair*> follow;
            for (const auto& p : pairs_)
                if (p.prev == prev) follow.push_back(&p);
            std::stable_sort(follow.begin(), follow.end(), [](const Pair* a, const Pair* b) { return a->count > b->count; });
            for (const Pair* p : follow) {
                if (out.size() >= n) return out;
                add(p->next);
            }
            const Next* tb = lang_ == UiLang::De ? std::begin(kNextDe) : std::begin(kNextEn);
            const Next* te = lang_ == UiLang::De ? std::end(kNextDe) : std::end(kNextEn);
            for (const Next* t = tb; t != te; ++t) {
                if (prev != t->prev) continue;
                std::string_view list = t->next;
                while (!list.empty() && out.size() < n) {
                    size_t bar = list.find('|');
                    add(std::string(list.substr(0, bar)));
                    list = bar == std::string_view::npos ? std::string_view() : list.substr(bar + 1);
                }
            }
        }
    }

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
    // 4. Tippfehler: ähnliche Wörter (ab 3 Buchstaben ein Fehler, ab 6 zwei), eigene zuerst
    if (out.size() < n && fp.size() >= 3) {
        int limit = fp.size() >= 6 ? 2 : 1;
        auto near = [&](const std::string& w) {
            std::string f = Fold(w);
            if (f == fp) return false;
            if (Distance(f, fp, limit) <= limit) return true;
            // auch Wortanfänge („wtter“ → Anfang von „Wettervorhersage“)
            return f.size() > fp.size() + 1 && Distance(f.substr(0, fp.size()), fp, 1) <= 1 && fp.size() >= 4;
        };
        for (const auto& e : learned_)
            if (out.size() < n && near(e.word)) add(e.word);
        for (const List& l : lists)
            for (auto p = l.b; p != l.e && out.size() < n; ++p)
                if (near(*p)) add(*p);
    }
    return out;
}

namespace {
// "eintrag:zahl;eintrag:zahl;…"
template <class Fn>
void ParseCounts(const std::string& v, Fn&& fn) {
    size_t i = 0;
    while (i < v.size()) {
        size_t end = v.find(';', i);
        if (end == std::string::npos) end = v.size();
        std::string_view item(v.data() + i, end - i);
        size_t colon = item.rfind(':');
        if (colon != std::string_view::npos && colon > 0) {
            uint32_t c = 0;
            for (char ch : item.substr(colon + 1))
                if (ch >= '0' && ch <= '9') c = c * 10 + uint32_t(ch - '0');
            if (c > 0) fn(item.substr(0, colon), c);
        }
        i = end + 1;
    }
}
}  // namespace

void WordSuggest::Load(const Storage& s) {
    learned_.clear();
    pairs_.clear();
    ParseCounts(s.Get("vocab"), [this](std::string_view w, uint32_t c) {
        if (learned_.size() < kMaxLearned) learned_.push_back({std::string(w), c});
    });
    ParseCounts(s.Get("vocab2"), [this](std::string_view w, uint32_t c) {
        size_t sp = w.find(' ');
        if (sp == std::string_view::npos || sp == 0 || sp + 1 >= w.size() || pairs_.size() >= kMaxPairs) return;
        pairs_.push_back({std::string(w.substr(0, sp)), std::string(w.substr(sp + 1)), c});
    });
    dirty_ = false;
}

void WordSuggest::Save(Storage& s) {
    if (!dirty_) return;
    std::string v;
    for (const auto& e : learned_) v += e.word + ':' + std::to_string(e.count) + ';';
    s.Set("vocab", v);
    v.clear();
    for (const auto& p : pairs_) v += p.prev + ' ' + p.next + ':' + std::to_string(p.count) + ';';
    s.Set("vocab2", v);
    dirty_ = false;
}

}  // namespace owui
