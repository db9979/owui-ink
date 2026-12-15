// SPDX-License-Identifier: MIT
#include <memory>

#include "owui/glyphs.h"
#include "ui_internal.h"

namespace owui::ui {

lv_color_t Paper() { return lv_color_hex(0xFFFFFF); }
lv_color_t Ink() { return lv_color_hex(0x111111); }
lv_color_t Text() { return lv_color_hex(0x1A1A1A); }
lv_color_t Muted() { return lv_color_hex(0x5C5C5C); }
lv_color_t Line() { return lv_color_hex(0xCCCCCC); }
lv_color_t Wash() { return lv_color_hex(0xEEEEEE); }

lv_obj_t* Box(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    return o;
}

lv_obj_t* Label(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, CleanGlyphs(text).c_str());  // unbekannte Emojis weg statt leerer Kästchen
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t* Button(lv_obj_t* parent, const std::string& text, bool filled, int w, int h) {
    lv_obj_t* b = Box(parent);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, Ink(), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, filled ? Ink() : Paper(), 0);
    lv_obj_set_style_bg_color(b, filled ? Muted() : Wash(), LV_STATE_PRESSED);  // sofort sichtbares Feedback
    lv_obj_set_style_pad_hor(b, 16, 0);
    // Fingerziel mindestens ~80 px (≈ 7 mm), auch wenn der Knopf schmaler gezeichnet ist
    if (h < 80) lv_obj_set_ext_click_area(b, (80 - h) / 2 + 2);
    lv_obj_t* l = Label(b, text, F().button, filled ? Paper() : Ink());
    lv_obj_center(l);
    return b;
}

lv_obj_t* Hr(lv_obj_t* parent) {
    lv_obj_t* o = Box(parent);
    lv_obj_set_size(o, lv_pct(100), 2);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, Line(), 0);
    return o;
}

namespace {
struct Handler {
    std::function<void(lv_event_t*)> fn;
};
void Dispatch(lv_event_t* e) {
    auto* h = static_cast<Handler*>(lv_event_get_user_data(e));
    if (lv_event_get_code(e) == LV_EVENT_DELETE) {
        delete h;
        return;
    }
    // Kopie: ein Handler darf den Bildschirm neu aufbauen und damit sein eigenes Objekt löschen
    // (LV_EVENT_DELETE gibt h frei, während fn noch läuft).
    if (auto fn = h->fn) fn(e);
}
}  // namespace

void OnEvent(lv_obj_t* obj, lv_event_code_t code, std::function<void(lv_event_t*)> fn) {
    auto* h = new Handler{std::move(fn)};
    lv_obj_add_event_cb(obj, Dispatch, code, h);
    lv_obj_add_event_cb(obj, Dispatch, LV_EVENT_DELETE, h);
}

void OnClick(lv_obj_t* obj, std::function<void()> fn) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    OnEvent(obj, LV_EVENT_CLICKED, [fn = std::move(fn)](lv_event_t*) { fn(); });
}

lv_obj_t* SignalBars(lv_obj_t* parent, int bars) {
    lv_obj_t* c = Box(parent);
    lv_obj_set_size(c, 30, 22);
    for (int i = 0; i < 4; ++i) {
        lv_obj_t* b = Box(c);
        int h = 6 + i * 5;
        lv_obj_set_size(b, 5, h);
        lv_obj_set_pos(b, i * 8, 22 - h);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, i < bars ? Ink() : Line(), 0);
    }
    return c;
}

void SetFlexCol(lv_obj_t* obj, int gap) {
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(obj, gap, 0);
}

void SetFlexRow(lv_obj_t* obj, int gap) {
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(obj, gap, 0);
}

// ---- Pager ----
static int TotalHeight(lv_obj_t* o) {
    lv_obj_update_layout(o);
    return lv_obj_get_scroll_y(o) + lv_obj_get_scroll_bottom(o) + lv_obj_get_content_height(o);
}

int Pager::Total() const { return TotalHeight(obj); }

int Pager::Step() const { return lv_obj_get_content_height(obj) - 48; }  // etwas Überlappung zum Weiterlesen

int Pager::Count() const {
    int total = TotalHeight(obj), view = lv_obj_get_content_height(obj), step = Step();
    if (total <= view || step <= 0) return 1;
    return 1 + (total - view + step - 1) / step;
}

int Pager::Page() const {
    int step = Step();
    if (step <= 0) return 1;
    int y = lv_obj_get_scroll_y(obj);
    int p = 1 + (y + step / 2) / step;
    if (lv_obj_get_scroll_bottom(obj) <= 0) p = Count();
    return p;
}

void Pager::ScrollTo(int y) {
    lv_obj_update_layout(obj);
    int max = TotalHeight(obj) - lv_obj_get_content_height(obj);
    if (y > max) y = max;
    if (y < 0) y = 0;
    lv_obj_scroll_to_y(obj, y, LV_ANIM_OFF);
}

void Pager::Next() {
    // Seitenumbruch an einer Zeile statt mitten hindurch: Zeile, die unten angeschnitten wäre, kommt nach oben
    lv_obj_update_layout(obj);
    int y = lv_obj_get_scroll_y(obj), view = lv_obj_get_content_height(obj);
    int target = y + Step();
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
        lv_obj_t* c = lv_obj_get_child(obj, static_cast<int32_t>(i));
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        int top = lv_obj_get_y(c), bottom = top + lv_obj_get_height(c);
        if (top < y + view && bottom > y + view) {
            if (top > y + view / 2) target = top;  // nur bei kleinen Zeilen, große Blöcke normal blättern
            break;
        }
    }
    ScrollTo(target);
}
void Pager::Prev() { ScrollTo(lv_obj_get_scroll_y(obj) - Step()); }
void Pager::Last() { ScrollTo(1 << 28); }

}  // namespace owui::ui
