// SPDX-License-Identifier: MIT
#include "owui/glyphs.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace owui {
namespace {

const uint32_t kDrawable[] = {
#include "emoji_set.inc"
};

// Ein UTF-8-Zeichen lesen; len = Bytes. Ungültige Bytes: cp = 0xFFFFFFFF, len = 1 (werden unverändert übernommen).
uint32_t Next(std::string_view s, size_t i, size_t& len) {
    auto b = [&](size_t k) { return static_cast<unsigned char>(s[i + k]); };
    unsigned char c = b(0);
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (n == 0 || i + n > s.size()) { len = 1; return 0xFFFFFFFF; }
    uint32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
    for (int k = 1; k < n; ++k) {
        if ((b(k) & 0xC0) != 0x80) { len = 1; return 0xFFFFFFFF; }
        cp = (cp << 6) | (b(k) & 0x3F);
    }
    len = static_cast<size_t>(n);
    return cp;
}

bool Invisible(uint32_t cp) {
    return cp == 0x200D || cp == 0x20E3 || cp == 0xFE0E || cp == 0xFE0F || (cp >= 0x1F3FB && cp <= 0x1F3FF) ||
           (cp >= 0xE0000 && cp <= 0xE007F);
}

// Doppelte Leerzeichen, die durch weggefallene Zeichen entstehen, zusammenziehen
void PushSpaceAware(std::string& out, std::string_view piece, bool dropped_before) {
    if (dropped_before && !piece.empty() && piece[0] == ' ' && (out.empty() || out.back() == ' ')) piece.remove_prefix(1);
    out.append(piece);
}

template <class Keep>
std::string Filter(std::string_view s, Keep keep) {
    std::string out;
    out.reserve(s.size());
    bool dropped = false;
    for (size_t i = 0; i < s.size();) {
        size_t len;
        uint32_t cp = Next(s, i, len);
        if (cp != 0xFFFFFFFF && !keep(cp)) {
            dropped = true;
            i += len;
            continue;
        }
        PushSpaceAware(out, s.substr(i, len), dropped);
        dropped = false;
        i += len;
    }
    return out;
}

}  // namespace

bool InEmojiRange(uint32_t cp) {
    return (cp >= 0x2190 && cp <= 0x2BFF) || (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x3030 && cp <= 0x303D) ||
           (cp >= 0x3297 && cp <= 0x3299);
}

std::string CleanGlyphs(std::string_view s) {
    // schneller Weg: reiner ASCII-/Umlauttext ohne Emoji-Bereiche bleibt unverändert
    bool any = false;
    for (unsigned char c : s) if (c >= 0xE2) { any = true; break; }
    if (!any) return std::string(s);
    return Filter(s, [](uint32_t cp) {
        if (Invisible(cp)) return false;
        if (!InEmojiRange(cp)) return true;
        return std::binary_search(std::begin(kDrawable), std::end(kDrawable), cp);
    });
}

std::string StripEmoji(std::string_view s) {
    bool any = false;
    for (unsigned char c : s) if (c >= 0xE2) { any = true; break; }
    if (!any) return std::string(s);
    return Filter(s, [](uint32_t cp) {
        return !Invisible(cp) && !InEmojiRange(cp);
    });
}

}  // namespace owui
