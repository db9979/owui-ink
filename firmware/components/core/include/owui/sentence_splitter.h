// SPDX-License-Identifier: MIT
// Zerlegt gestreamten LLM-Text in vorlesbare Sätze für die satzweise TTS.
// Markdown wird für die Sprachausgabe bereinigt (Code, Links, Bilder, Formatierung).
#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace owui {

enum class Lang { De, En };

class SentenceSplitter {
public:
    using Callback = std::function<void(const std::string& sentence)>;
    SentenceSplitter(Lang lang, Callback cb) : lang_(lang), cb_(std::move(cb)) {}

    void Feed(std::string_view delta);  // neue Tokens
    void Flush();                       // Stream-Ende: Rest ausgeben
    void Reset();

    // Kurze Sätze werden mit dem nächsten zusammengelegt (weniger TTS-Requests).
    size_t min_chars = 24;
    // Der erste Satz wird schon ab dieser Länge ausgegeben (schnelle erste Silbe).
    size_t first_min_chars = 8;
    // Bis zum ersten Satzende kann es dauern: Der Anfang wird schon an einem Komma oder Gedankenstrich
    // vorgelesen, sobald er so lang ist (0 = aus). Spart beim ersten Ton oft eine ganze Satzlänge.
    size_t first_clause_chars = 40;

private:
    void Process(bool final);
    bool IsBoundary(size_t i) const;
    bool IsClauseBreak(size_t i) const;
    void Emit(std::string text);

    Lang lang_;
    Callback cb_;
    std::string raw_;       // noch nicht verarbeiteter Rohtext
    std::string carry_;     // zu kurzer Satz, wartet auf den nächsten
    bool in_code_ = false;  // innerhalb ``` ... ```
    bool code_announced_ = false;
    bool emitted_any_ = false;
};

// Entfernt Markdown-Auszeichnung aus einem Textstück (ohne Codeblöcke).
std::string StripMarkdownForSpeech(std::string_view text);

}  // namespace owui
