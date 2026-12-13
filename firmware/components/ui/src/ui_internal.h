// SPDX-License-Identifier: MIT
// Interne Bausteine der Oberfläche: Schriften, Theme, kleine Helfer.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "lvgl.h"
#include "owui_ui/ui.h"

namespace owui::ui {

// ---- Raster (aus den Mockups) ----
constexpr int kW = 684, kH = 1216;
constexpr int kStatusH = 56;
constexpr int kBottomH = 128;
constexpr int kPadX = 32;
constexpr int kContentY = kStatusH;
constexpr int kContentH = kH - kStatusH - kBottomH;

// ---- Farben (Graustufen, „Papier Klassisch“) ----
lv_color_t Paper();     // #FFFFFF
lv_color_t Ink();       // #111111
lv_color_t Text();      // #1A1A1A
lv_color_t Muted();     // #5C5C5C (auf E-Ink noch gut lesbar)
lv_color_t Line();      // #CCCCCC
lv_color_t Wash();      // #EEEEEE

struct Fonts {
    lv_font_t* small;     // 20
    lv_font_t* small_b;   // 20 halbfett
    lv_font_t* status;    // 22 halbfett
    lv_font_t* body;      // 26
    lv_font_t* body_b;    // 26 halbfett
    lv_font_t* h2;        // 30 halbfett
    lv_font_t* h1;        // 36 halbfett
    lv_font_t* button;    // 24 halbfett
    lv_font_t* key;       // 28
    lv_font_t* clock;     // 150 halbfett
    lv_font_t* big;       // 44 halbfett
};
const Fonts& F();
void SetFontScale(int scale);  // 0 klein, 1 normal, 2 groß (Lesetext)
int FontScale();

// ---- Helfer ----
lv_obj_t* Box(lv_obj_t* parent);                       // leerer Container ohne Stil
lv_obj_t* Label(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color);
lv_obj_t* Button(lv_obj_t* parent, const std::string& text, bool filled, int w, int h);
lv_obj_t* Hr(lv_obj_t* parent);
void OnClick(lv_obj_t* obj, std::function<void()> fn);
void OnEvent(lv_obj_t* obj, lv_event_code_t code, std::function<void(lv_event_t*)> fn);
lv_obj_t* SignalBars(lv_obj_t* parent, int bars);      // 4 Balken
void SetFlexCol(lv_obj_t* obj, int gap);
void SetFlexRow(lv_obj_t* obj, int gap);
// Listen-Bildschirme (Einstellungen, Netz, Assistenten)
lv_obj_t* ListBox(lv_obj_t* root, int y);                // blätterbarer Inhalt ab y
lv_obj_t* Section(lv_obj_t* parent, const char* title);  // Abschnittsüberschrift
lv_obj_t* Row(lv_obj_t* parent);                         // Zeile mit Trennlinie
std::string ChatDate(int64_t ts, int64_t now);           // Uhrzeit (heute), „Gestern“, sonst Datum

// Seitenweises Blättern in einem Container (kein Scrollen auf E-Ink)
struct Pager {
    lv_obj_t* obj = nullptr;
    int Step() const;
    int Page() const;
    int Count() const;
    int Total() const;  // Höhe des ganzen Inhalts
    void Next();
    void Prev();
    void Last();
    void ScrollTo(int y);
};

}  // namespace owui::ui
