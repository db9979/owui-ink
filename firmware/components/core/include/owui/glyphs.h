// SPDX-License-Identifier: MIT
// Zeichen, die das Gerät zeichnen kann: Inter für Text, Noto Emoji als Rückfall (siehe tools/make_emoji_font.py).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace owui {

// Text für die Anzeige: entfernt Variantenzeichen (U+FE0E/FE0F), Verbinder (ZWJ), Keycap-Zeichen, Hauttöne und
// Tag-Zeichen; Emojis und Symbole, die keine der Schriften hat, fallen weg statt als leeres Kästchen zu erscheinen.
// ZWJ-Folgen (👨‍👩‍👧) werden so zu ihren Einzelsymbolen. Buchstaben und alles außerhalb der Emoji-Bereiche bleibt.
std::string CleanGlyphs(std::string_view text);

// Text für die Sprachausgabe: alle Emojis, Symbole und Pfeile entfernen (die Stimme soll sie nicht vorlesen).
std::string StripEmoji(std::string_view text);

// Liegt der Codepoint in einem Emoji-/Symbolbereich (dort filtert CleanGlyphs)?
bool InEmojiRange(uint32_t cp);

}  // namespace owui
