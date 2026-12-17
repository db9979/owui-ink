// SPDX-License-Identifier: MIT
// Wörterbuch im Reader: lange auf ein Wort drücken → kurze Erklärung (AppController::LookupWord), darunter
// „Als Vokabel merken“ (Notiz „Vokabeln“) und „Schließen“. Nur für Text (die Seitenansicht hat kein Textlabel).
#include <cstring>

#include "ui_impl.h"

namespace owui::ui {
namespace {

// tiefstes sichtbares Text-Objekt (Label oder Spangroup) unter dem Punkt
lv_obj_t* TextAt(lv_obj_t* o, const lv_point_t& p) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return nullptr;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    if (p.x < a.x1 || p.x > a.x2 || p.y < a.y1 || p.y > a.y2) return nullptr;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i)
        if (lv_obj_t* l = TextAt(lv_obj_get_child(o, i), p)) return l;
    return lv_obj_check_type(o, &lv_label_class) || lv_obj_check_type(o, &lv_spangroup_class) ? o : nullptr;
}

// Text und Buchstabe unter dem Punkt. Spangroups kennen keine Buchstabenposition: ein unsichtbares Label mit
// demselben Text, derselben Breite und Schrift wird genauso umbrochen (Fettes kann minimal abweichen).
bool LetterAt(lv_obj_t* o, const lv_point_t& p, std::string* text, uint32_t* letter) {
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_point_t rel{p.x - a.x1, p.y - a.y1};
    if (lv_obj_check_type(o, &lv_label_class)) {
        *text = lv_label_get_text(o);
        *letter = lv_label_get_letter_on(o, &rel, false);
        return true;
    }
    text->clear();
    const lv_font_t* font = nullptr;
    for (uint32_t i = 0; i < lv_spangroup_get_span_count(o); ++i) {
        lv_span_t* sp = lv_spangroup_get_child(o, static_cast<int32_t>(i));
        if (const char* t = lv_span_get_text(sp)) *text += t;
        lv_style_value_t v;
        if (!font && lv_style_get_prop(lv_span_get_style(sp), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND)
            font = static_cast<const lv_font_t*>(v.ptr);
    }
    if (text->empty()) return false;
    lv_obj_t* shadow = lv_label_create(lv_obj_get_parent(o));
    lv_obj_add_flag(shadow, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_opa(shadow, LV_OPA_TRANSP, 0);
    lv_obj_set_width(shadow, lv_area_get_width(&a));
    if (font) lv_obj_set_style_text_font(shadow, font, 0);
    lv_obj_set_style_text_line_space(shadow, lv_obj_get_style_text_line_space(o, LV_PART_MAIN), 0);
    lv_label_set_text(shadow, text->c_str());
    lv_obj_update_layout(shadow);
    *letter = lv_label_get_letter_on(shadow, &rel, false);
    lv_obj_delete(shadow);
    return true;
}

size_t ByteOfLetter(const std::string& s, uint32_t letter) {  // UTF-8: n-tes Zeichen → Byte
    size_t i = 0;
    for (uint32_t n = 0; n < letter && i < s.size(); ++n) {
        ++i;
        while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    }
    return i;
}

bool WordByte(unsigned char c) {
    return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
           c == '\'';
}

// Satzzeichen in UTF-8 (Anführungszeichen, Gedankenstriche) gehören nicht zum Wort
bool PunctAt(const std::string& s, size_t i) {
    static const char* const kPunct[] = {"„", "“", "”", "‚", "‘", "’", "«", "»", "–", "—", "…"};
    for (const char* p : kPunct)
        if (s.compare(i, std::strlen(p), p) == 0) return true;
    return false;
}

}  // namespace

bool Ui::Impl::ReaderLongPress() {
    if (screen != Screen::Reader || !reader_col || ReaderPageView()) return false;
    lv_point_t pt{};
    if (lv_indev_t* in = lv_indev_active()) lv_indev_get_point(in, &pt);
    lv_obj_t* obj = TextAt(reader_col, pt);
    std::string txt;
    uint32_t letter = 0;
    if (!obj || !LetterAt(obj, pt, &txt, &letter)) return false;
    size_t i = ByteOfLetter(txt, letter);
    if (i >= txt.size()) return false;
    auto in_word = [&](size_t k) { return WordByte(static_cast<unsigned char>(txt[k])) && !PunctAt(txt, k); };
    if (!in_word(i)) return false;
    size_t b = i, e = i;
    while (b > 0 && in_word(b - 1)) --b;
    while (e < txt.size() && in_word(e)) ++e;
    // UTF-8: Anfang nicht mitten in einem Zeichen
    while (b < e && (static_cast<unsigned char>(txt[b]) & 0xC0) == 0x80) ++b;
    std::string word = txt.substr(b, e - b);
    while (!word.empty() && (word.back() == '-' || word.back() == '\'')) word.pop_back();
    while (!word.empty() && (word.front() == '-' || word.front() == '\'')) word.erase(0, 1);
    if (word.empty()) return false;
    // Satz: bis zum vorigen bzw. nächsten Satzende
    auto end_mark = [&](size_t k) { return txt[k] == '.' || txt[k] == '!' || txt[k] == '?' || txt[k] == '\n'; };
    size_t sb = b, se = e;
    while (sb > 0 && !end_mark(sb - 1)) --sb;
    while (se < txt.size() && !end_mark(se)) ++se;
    if (se < txt.size()) ++se;
    std::string sentence = txt.substr(sb, se - sb);
    while (!sentence.empty() && (sentence.front() == ' ' || sentence.front() == '\n')) sentence.erase(0, 1);
    while (!sentence.empty() && (sentence.back() == ' ' || sentence.back() == '\n')) sentence.pop_back();
    if (reader_bar) lv_obj_add_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
    app.LookupWord(word, sentence);
    return true;
}

void Ui::Impl::ShowLookup() {
    const AppController::Lookup& lk = app.lookup();
    if (lookup_box) {  // nicht löschen: kann im Klick-Ereignis laufen; der nächste Aufbau räumt ab
        lv_obj_add_flag(lookup_box, LV_OBJ_FLAG_HIDDEN);
        lookup_box = nullptr;
        RequestFull();
    }
    if (!lk.open || screen != Screen::Reader) return;
    lookup_box = Box(root);
    lv_obj_set_size(lookup_box, kW, LV_SIZE_CONTENT);
    lv_obj_align(lookup_box, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(lookup_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(lookup_box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(lookup_box, Paper(), 0);
    lv_obj_set_style_border_side(lookup_box, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(lookup_box, 3, 0);
    lv_obj_set_style_border_color(lookup_box, Ink(), 0);
    lv_obj_set_style_pad_hor(lookup_box, kPadX, 0);
    lv_obj_set_style_pad_top(lookup_box, 28, 0);
    lv_obj_set_style_pad_bottom(lookup_box, 24, 0);
    SetFlexCol(lookup_box, 14);
    lv_obj_t* w = Label(lookup_box, lk.word, F().h2, Ink());
    lv_obj_set_width(w, lv_pct(100));
    lv_label_set_long_mode(w, LV_LABEL_LONG_MODE_DOTS);
    const char* note = lk.busy ? Tr(StrId::LookupBusy)
                     : lk.offline ? Tr(StrId::NeedsNetwork)
                     : lk.failed ? Tr(StrId::LookupFailed) : nullptr;
    lv_obj_t* t = Label(lookup_box, note ? note : lk.text, F().body, note ? Muted() : Ink());
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_height(t, 7 * lv_font_get_line_height(F().body), 0);
    lv_obj_t* row = Box(lookup_box);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(row, 8, 0);
    SetFlexRow(row, 16);
    if (!lk.text.empty()) {
        lv_obj_t* save = Button(row, Tr(lk.saved ? StrId::LookupSaved : StrId::LookupSave), !lk.saved, 100, 68);
        lv_obj_set_flex_grow(save, 1);
        if (!lk.saved) OnClick(save, [this] { app.SaveVocab(); });
    }
    lv_obj_t* close = Button(row, Tr(StrId::Close), false, lk.text.empty() ? 620 : 200, 68);
    OnClick(close, [this] { app.CloseLookup(); });
    lv_obj_move_foreground(lookup_box);
    if (toast_box) lv_obj_move_foreground(toast_box);
    hint = RefreshMode::Fast;
}

}  // namespace owui::ui
