// SPDX-License-Identifier: MIT
#include <cstddef>

#include "ui_internal.h"

extern "C" const unsigned char* owui_font_regular(size_t* len);
extern "C" const unsigned char* owui_font_semibold(size_t* len);

namespace owui::ui {

const Fonts& F() {
    static Fonts f = [] {
        size_t rl = 0, sl = 0;
        const unsigned char* r = owui_font_regular(&rl);
        const unsigned char* s = owui_font_semibold(&sl);
        auto reg = [&](int px) { return lv_tiny_ttf_create_data(r, rl, px); };
        auto semi = [&](int px) { return lv_tiny_ttf_create_data(s, sl, px); };
        Fonts x{};
        x.small = reg(20);
        x.small_b = semi(20);
        x.status = semi(22);
        x.body = reg(26);
        x.body_b = semi(26);
        x.h2 = semi(30);
        x.h1 = semi(36);
        x.button = semi(24);
        x.key = reg(28);
        x.clock = semi(150);
        x.big = semi(44);
        return x;
    }();
    return f;
}

}  // namespace owui::ui
