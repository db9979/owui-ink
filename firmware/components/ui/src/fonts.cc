// SPDX-License-Identifier: MIT
#include <cstddef>
#include <map>

#include "ui_internal.h"

extern "C" const unsigned char* owui_font_regular(size_t* len);
extern "C" const unsigned char* owui_font_semibold(size_t* len);
extern "C" const unsigned char* owui_font_emoji(size_t* len);

namespace owui::ui {

namespace {
int g_scale = 1;

// Noto Emoji (einfarbig) je Größe, geteilt von normal und fett; Tiny TTF lädt Glyphen erst bei Bedarf
lv_font_t* Emoji(int px) {
    static std::map<int, lv_font_t*> cache;
    auto it = cache.find(px);
    if (it != cache.end()) return it->second;
    size_t len = 0;
    const unsigned char* d = owui_font_emoji(&len);
    lv_font_t* f = len ? lv_tiny_ttf_create_data(d, len, px) : nullptr;
    cache[px] = f;
    return f;
}

lv_font_t* Get(bool semi, int px) {
    static std::map<int, lv_font_t*> cache;  // Schrift bleibt bis zum Ende (Tiny TTF rendert je Größe)
    int key = px * 2 + (semi ? 1 : 0);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    size_t len = 0;
    const unsigned char* d = semi ? owui_font_semibold(&len) : owui_font_regular(&len);
    lv_font_t* f = lv_tiny_ttf_create_data(d, len, px);
    if (f) f->fallback = Emoji(px);  // Zeichen, die Inter nicht hat (Emojis, Symbole), aus Noto Emoji
    cache[key] = f;
    return f;
}

Fonts Make(int scale) {
    // Lesetext in drei Größen; Bedienelemente bleiben gleich groß, damit das Raster hält
    static const int kBody[] = {22, 26, 31};
    static const int kH1[] = {31, 36, 42};
    static const int kH2[] = {27, 30, 35};
    static const int kSmall[] = {20, 20, 23};
    Fonts x{};
    x.small = Get(false, kSmall[scale]);
    x.small_b = Get(true, kSmall[scale]);
    x.status = Get(true, 22);
    x.body = Get(false, kBody[scale]);
    x.body_b = Get(true, kBody[scale]);
    x.h2 = Get(true, kH2[scale]);
    x.h1 = Get(true, kH1[scale]);
    x.button = Get(true, 24);
    x.key = Get(false, 28);
    x.clock = Get(true, 150);
    x.big = Get(true, 44);
    return x;
}
}  // namespace

void SetFontScale(int scale) { g_scale = scale < 0 ? 0 : scale > 2 ? 2 : scale; }
int FontScale() { return g_scale; }

const Fonts& F() {
    static Fonts sets[3] = {};
    static bool made[3] = {};
    if (!made[g_scale]) { sets[g_scale] = Make(g_scale); made[g_scale] = true; }
    return sets[g_scale];
}

}  // namespace owui::ui
