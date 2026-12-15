// SPDX-License-Identifier: MIT
#include "owui/sentence_splitter.h"
#include "owui/glyphs.h"

#include <array>
#include <cctype>

namespace owui {
namespace {

constexpr std::array<std::string_view, 22> kAbbrevDe = {
    "z", "B", "d", "h", "u", "a", "bzw", "ca", "Dr", "Prof", "Nr", "usw", "evtl", "ggf",
    "inkl", "vgl", "Str", "Hr", "Fr", "etc", "S", "Mio"};
constexpr std::array<std::string_view, 12> kAbbrevEn = {
    "e", "g", "i", "Mr", "Mrs", "Ms", "Dr", "Prof", "vs", "etc", "No", "St"};

bool IsSpace(char c) { return c == ' ' || c == '\n' || c == '\t'; }

std::string Trim(std::string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && IsSpace(s[b])) ++b;
    while (e > b && IsSpace(s[e - 1])) --e;
    return std::string(s.substr(b, e - b));
}

}  // namespace

std::string StripMarkdownForSpeech(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    bool line_start = true;
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (line_start) {
            size_t j = i;
            while (j < in.size() && in[j] == ' ') ++j;
            // Überschriften, Zitate, Listenpunkte
            size_t k = j;
            while (k < in.size() && (in[k] == '#' || in[k] == '>')) ++k;
            if (k > j && k < in.size() && in[k] == ' ') { i = k; line_start = false; continue; }
            if (j + 1 < in.size() && (in[j] == '-' || in[j] == '*' || in[j] == '+') && in[j + 1] == ' ') {
                i = j + 1; line_start = false; continue;
            }
            line_start = false;
        }
        if (c == '\n') { out.push_back(' '); line_start = true; continue; }
        if (c == '!' && i + 1 < in.size() && in[i + 1] == '[') {  // Bild: komplett entfernen
            size_t close = in.find(']', i);
            if (close != std::string_view::npos && close + 1 < in.size() && in[close + 1] == '(') {
                size_t paren = in.find(')', close);
                if (paren != std::string_view::npos) { i = paren; continue; }
            }
        }
        if (c == '[') {  // Link: nur Text behalten; Zitatmarker [1] entfernen
            size_t close = in.find(']', i);
            if (close != std::string_view::npos) {
                std::string_view inner = in.substr(i + 1, close - i - 1);
                bool numeric = !inner.empty();
                for (char d : inner) numeric = numeric && std::isdigit(static_cast<unsigned char>(d));
                if (close + 1 < in.size() && in[close + 1] == '(') {
                    size_t paren = in.find(')', close);
                    if (paren != std::string_view::npos) { out.append(inner); i = paren; continue; }
                }
                if (numeric) { i = close; continue; }
            }
        }
        if (c == '*' || c == '_' || c == '`' || c == '~' || c == '|') continue;
        out.push_back(c);
    }
    out = StripEmoji(out);  // Emojis und Symbole nicht vorlesen
    // Mehrfache Leerzeichen zusammenfassen
    std::string compact;
    compact.reserve(out.size());
    for (char c : out) {
        if (IsSpace(c) && !compact.empty() && compact.back() == ' ') continue;
        compact.push_back(IsSpace(c) ? ' ' : c);
    }
    return Trim(compact);
}

void SentenceSplitter::Feed(std::string_view delta) {
    raw_.append(delta);
    Process(false);
}

void SentenceSplitter::Flush() {
    Process(true);
    std::string rest = Trim(carry_);
    carry_.clear();
    if (!rest.empty()) {
        emitted_any_ = true;
        if (cb_) cb_(rest);
    }
}

void SentenceSplitter::Reset() {
    raw_.clear();
    carry_.clear();
    in_code_ = false;
    code_announced_ = false;
    emitted_any_ = false;
}

bool SentenceSplitter::IsBoundary(size_t i) const {
    char c = raw_[i];
    if (c == '\n') return i + 1 < raw_.size() && raw_[i + 1] == '\n';  // Absatz
    if (c != '.' && c != '!' && c != '?' && c != ':' && c != ';') return false;
    if (i + 1 >= raw_.size()) return false;  // noch unklar: auf mehr Text warten
    char next = raw_[i + 1];
    if (c == '.' && (next == '.' || std::isdigit(static_cast<unsigned char>(next)))) return false;
    if (!IsSpace(next) && next != '"' && next != ')' && next != '*') return false;
    if (c == ':' || c == ';') return next == '\n';  // nur am Zeilenende trennen
    if (c != '.') return true;
    // Wort vor dem Punkt prüfen: Zahl (Datum "14. Dezember") oder Abkürzung?
    size_t b = i;
    while (b > 0 && std::isalnum(static_cast<unsigned char>(raw_[b - 1]))) --b;
    std::string_view word(raw_.data() + b, i - b);
    if (word.empty()) return true;
    bool digits = true;
    for (char d : word) digits = digits && std::isdigit(static_cast<unsigned char>(d));
    if (digits) {
        // Deutsch: "14. Dezember" ist ein Ordinal, kein Satzende -> nur am Zeilenende trennen.
        // Englisch: "costs 5. Then ..." -> trennen, wenn ein Großbuchstabe folgt.
        size_t n = i + 1;
        while (n < raw_.size() && raw_[n] == ' ') ++n;
        if (n >= raw_.size()) return false;
        if (raw_[n] == '\n') return true;
        return lang_ == Lang::En && std::isupper(static_cast<unsigned char>(raw_[n]));
    }
    const auto check = [&](auto& list) {
        for (auto a : list) if (word == a) return false;
        return true;
    };
    return lang_ == Lang::De ? check(kAbbrevDe) : check(kAbbrevEn);
}

bool SentenceSplitter::IsClauseBreak(size_t i) const {
    // ", " (nicht "3,5"), " – " / " — " und " - " als Pause im Satz
    if (i + 1 >= raw_.size()) return false;
    if (raw_[i] == ',') return raw_[i + 1] == ' ';
    if (raw_[i] == ' ' && i + 2 < raw_.size() && raw_[i + 2] == ' ') {
        char d = raw_[i + 1];
        return d == '-';
    }
    // Gedankenstriche (UTF-8 E2 80 93 / E2 80 94), davor ein Leerzeichen
    if (static_cast<unsigned char>(raw_[i]) == 0x93 || static_cast<unsigned char>(raw_[i]) == 0x94)
        return i >= 3 && static_cast<unsigned char>(raw_[i - 1]) == 0x80 &&
               static_cast<unsigned char>(raw_[i - 2]) == 0xE2 && raw_[i - 3] == ' ' && raw_[i + 1] == ' ';
    return false;
}

void SentenceSplitter::Process(bool final) {
    size_t start = 0;
    size_t i = 0;
    while (i < raw_.size()) {
        if (raw_.compare(i, 3, "```") == 0) {
            if (!in_code_) {
                std::string before = raw_.substr(start, i - start);
                if (!Trim(before).empty()) Emit(Trim(before));
                in_code_ = true;
                if (!code_announced_) {
                    Emit(lang_ == Lang::De ? "Codeblock ausgelassen." : "Code block skipped.");
                    code_announced_ = true;
                }
            } else {
                in_code_ = false;
            }
            i += 3;
            start = i;
            continue;
        }
        if (in_code_) { ++i; start = i; continue; }
        if (IsBoundary(i)) {
            Emit(raw_.substr(start, i + 1 - start));
            start = i + 1;
        } else if (!emitted_any_ && carry_.empty() && first_clause_chars > 0 && i + 1 - start >= first_clause_chars &&
                   IsClauseBreak(i)) {
            Emit(raw_.substr(start, i + 1 - start));  // erster Teilsatz: früher Ton
            start = i + 1;
        }
        ++i;
    }
    if (in_code_) {
        // Code merken wir nicht; nur eventuell angefangenes ``` behalten
        size_t keep = raw_.size() >= 2 ? 2 : raw_.size();
        raw_ = raw_.substr(raw_.size() - keep);
        return;
    }
    raw_ = raw_.substr(start);
    if (final && !raw_.empty()) {
        Emit(raw_);
        raw_.clear();
    }
}

void SentenceSplitter::Emit(std::string text) {
    std::string clean = StripMarkdownForSpeech(text);
    if (clean.empty()) return;
    if (!carry_.empty()) clean = carry_ + " " + clean;
    size_t need = emitted_any_ ? min_chars : first_min_chars;
    if (clean.size() < need) {
        carry_ = clean;
        return;
    }
    carry_.clear();
    emitted_any_ = true;
    if (cb_) cb_(clean);
}

}  // namespace owui
