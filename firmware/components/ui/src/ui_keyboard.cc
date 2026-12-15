// SPDX-License-Identifier: MIT
// Bildschirmtastatur: große Tasten (≈60×84 px), QWERTZ mit Umlauten bzw. QWERTY, Zahlenebene.
#include <cctype>
#include <cstdio>

#include "ui_impl.h"

namespace owui::ui {
namespace {

constexpr const char* kShift = "⇧";
constexpr const char* kBack = "⌫";
constexpr const char* kNum = "123";
constexpr const char* kAbc = "ABC";
constexpr const char* kEnter = "⏎";

std::string Upper(const std::string& s) {
    // Umlaute (UTF-8, 2 Byte) und ASCII
    if (s == "ä") return "Ä";
    if (s == "ö") return "Ö";
    if (s == "ü") return "Ü";
    if (s.size() == 1 && std::islower(static_cast<unsigned char>(s[0])))
        return std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(s[0]))));
    return s;
}

}  // namespace

void Ui::Impl::SetKeyboardLayer(int layer, bool sh) {
    kb_layer = layer;
    shift = sh;
    bool de = GetUiLang() == UiLang::De;
    std::vector<std::vector<std::string>> rows;
    if (layer == 0) {
        if (de)
            rows = {{"q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "ü"},
                    {"a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä"},
                    {kShift, "y", "x", "c", "v", "b", "n", "m", "ß", kBack}};
        else
            rows = {{"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
                    {"a", "s", "d", "f", "g", "h", "j", "k", "l"},
                    {kShift, "z", "x", "c", "v", "b", "n", "m", kBack}};
        if (sh)
            for (auto& r : rows)
                for (auto& k : r) k = Upper(k);
        rows.push_back({kNum, ",", Tr(StrId::Space), ".", "?", kEnter});
    } else {
        rows = {{"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
                {"-", "/", ":", ";", "(", ")", "€", "&", "@", "\""},
                {"#", "+", "=", "%", "'", "!", "*", "_", kBack},
                {kAbc, ",", Tr(StrId::Space), ".", "?", kEnter}};
    }
    kb_text.clear();
    for (auto& r : rows) {
        for (auto& k : r) kb_text.push_back(k);
        kb_text.push_back("\n");
    }
    kb_text.pop_back();
    kb_map.clear();
    for (auto& s : kb_text) kb_map.push_back(s.c_str());
    kb_map.push_back("");
    lv_buttonmatrix_set_map(kb, kb_map.data());
    // Breiten: Leertaste breit, Sondertasten etwas breiter
    uint32_t id = 0;
    for (auto& s : kb_text) {
        if (s == "\n") continue;
        uint32_t w = 2;
        if (s == Tr(StrId::Space)) w = 8;
        else if (s == kShift || s == kBack || s == kNum || s == kAbc || s == kEnter) w = 3;
        lv_buttonmatrix_set_button_width(kb, id, w);
        lv_buttonmatrix_set_button_ctrl(kb, id, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
        if ((s == kShift && shift) || s == kEnter)  // Senden-Taste immer dunkel hervorgehoben
            lv_buttonmatrix_set_button_ctrl(kb, id, LV_BUTTONMATRIX_CTRL_CHECKED);
        ++id;
    }
}

void Ui::Impl::KeyPressed(const char* txt) {
    if (!txt || !ta) return;
    std::string k = txt;
    hint = RefreshMode::Fast;  // Tastendruck: schnellste Waveform
    if (k == kShift) { SetKeyboardLayer(0, !shift); return; }
    if (k == kNum) { SetKeyboardLayer(1, false); return; }
    if (k == kAbc) { SetKeyboardLayer(0, false); return; }
    if (k == kBack) { lv_textarea_delete_char(ta); RefreshSuggestions(); return; }
    if (k == kEnter) { SubmitKeyboard(); return; }
    if (k == Tr(StrId::Space)) { lv_textarea_add_char(ta, ' '); RefreshSuggestions(); return; }
    lv_textarea_add_text(ta, k.c_str());
    if (shift && kb_layer == 0) SetKeyboardLayer(0, false);  // Shift gilt für einen Buchstaben
    RefreshSuggestions();
}

namespace {
lv_obj_t* Chip(lv_obj_t* parent, const std::string& text, int w, bool strong, bool compact = false) {
    lv_obj_t* chip = Box(parent);
    lv_obj_set_size(chip, w, 56);
    lv_obj_set_style_border_width(chip, 2, 0);
    lv_obj_set_style_border_color(chip, strong ? Ink() : Line(), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(chip, Paper(), 0);
    lv_obj_set_style_radius(chip, 30, 0);
    lv_obj_set_style_pad_hor(chip, 14, 0);
    lv_obj_set_ext_click_area(chip, 8);  // ganze Leistenhöhe trifft
    lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
    constexpr lv_style_selector_t kPressed = uint32_t(LV_PART_MAIN) | uint32_t(LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, kPressed);
    lv_obj_set_style_bg_color(chip, Ink(), kPressed);
    const lv_font_t* font = compact ? F().small : (strong ? F().body_b : F().body);
    lv_obj_t* l = Label(chip, text, font, Text());
    lv_obj_set_style_text_color(l, Paper(), kPressed);
    lv_obj_set_width(l, LV_PCT(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(font));  // eine Zeile, Rest als …
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_center(l);
    return chip;
}
}  // namespace

void Ui::Impl::RefreshSuggestions() {
    if (!sugg || !ta) return;
    std::string text = lv_textarea_get_text(ta);
    std::vector<std::string> words;
    if (!text.empty()) words = app.words().Suggest(text, 3);
    // Zustand vergleichen: nur neu zeichnen, wenn sich die Leiste ändert
    ConvState cs = app.state();
    bool rec = app.dictating() && (cs == ConvState::Listening || cs == ConvState::Transcribing);
    std::string state = rec ? std::string(cs == ConvState::Listening ? "L" : "T") : text.empty() ? std::string("F") : std::string("W");
    static const std::vector<std::string> kNone;
    bool plain = kb_search || kb_note_search || kb_workshop || screen == Screen::NoteEdit;
    const auto& fu = plain ? kNone : app.follow_ups();  // Suche/Notiz: keine Antwortvorschläge
    if (!rec)
        for (const auto& w : text.empty() ? fu : words) state += "|" + w;
    if (state == sugg_shown) return;
    sugg_shown = state;
    sugg_words = words;
    lv_obj_clean(sugg);
    hint = RefreshMode::Fast;
    int full = kW - 2 * 12;
    if (rec) {  // Diktat läuft: Leiste zeigt den Zustand
        lv_obj_t* l = Label(sugg, cs == ConvState::Listening ? Tr(StrId::DictateListening) : Tr(StrId::Transcribing),
                            F().body_b, Ink());
        lv_obj_set_width(l, full);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(l, 12, 0);
        sugg_words.clear();
        return;
    }
    if (text.empty()) {
        // Antwortvorschläge als Schnelleingabe
        for (size_t i = 0; i < fu.size() && i < 2; ++i) {
            std::string t = fu[i];
            OnClick(Chip(sugg, t, (full - 6) / 2, false, true), [this, t] {
                lv_textarea_set_text(ta, t.c_str());
                RefreshSuggestions();
            });
        }
        return;
    }
    for (size_t i = 0; i < words.size(); ++i) {
        std::string w = words[i];
        OnClick(Chip(sugg, w, (full - 12) / 3, i == 0), [this, w] { ChooseWord(w); });
    }
}

void Ui::Impl::InsertDictation(const std::string& d) {
    if (!ta || d.empty()) return;
    std::string t = lv_textarea_get_text(ta);
    if (!t.empty() && t.back() != ' ' && t.back() != '\n') t += ' ';
    t += d;
    lv_textarea_set_text(ta, t.c_str());
    lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
    hint = RefreshMode::Fast;
    RefreshSuggestions();
}

void Ui::Impl::ChooseWord(const std::string& w) {
    if (!ta) return;
    std::string t = WordSuggest::Apply(lv_textarea_get_text(ta), w);
    lv_textarea_set_text(ta, t.c_str());
    lv_textarea_set_cursor_pos(ta, LV_TEXTAREA_CURSOR_LAST);
    if (shift && kb_layer == 0) SetKeyboardLayer(0, false);
    hint = RefreshMode::Fast;
    RefreshSuggestions();
}

void Ui::Impl::SubmitKeyboard() {
    std::string t = lv_textarea_get_text(ta);
    if (screen == Screen::NoteEdit) {  // Notiz speichern, zurück zur Liste
        std::string id = note_edit_id;
        note_draft.clear();
        note_edit_id.clear();
        app.SaveNote(id, {}, t);
        screen = Screen::Notes;
        Build();
        return;
    }
    if (kb_workshop == 5) {  // Frage zur Buchseite: neuer Chat mit der Seite als Zitat
        kb_workshop = 0;
        if (t.empty()) { screen = Screen::Reader; Build(); return; }
        std::string q = book_ask_context + t;
        book_ask_context.clear();
        reader_msg.clear();
        app.NewChat();
        screen = Screen::Conversation;
        Build();
        app.SubmitText(q);
        return;
    }
    if (kb_workshop == 3) {  // Antwort auf eine Kanalnachricht, zurück zur Mitteilung
        kb_workshop = 0;
        app.ReplyInbox(inbox_reply_id, t);
        screen = Screen::Reader;
        Build();
        return;
    }
    if (kb_workshop) {  // Werkstatt: Auftrag oder Nachbesserung
        int mode = kb_workshop;
        kb_workshop = 0;
        if (mode == 1 || mode == 4) app.WorkshopSubmit(t, mode == 4);
        else app.WorkshopReply(t);
        ws_detail = true;
        ws_accept_armed = false;
        screen = Screen::Workshop;
        Build();
        return;
    }
    if (kb_note_search) {
        kb_note_search = false;
        note_menu_id.clear();
        screen = Screen::Notes;
        app.SearchNotes(t);
        Build();
        return;
    }
    if (kb_search) {  // Chat-Suche: Ergebnisliste statt Frage
        kb_search = false;
        chat_menu_id.clear();
        screen = Screen::Chats;
        app.SearchChats(t);
        Build();
        return;
    }
    kb_draft.clear();
    screen = Screen::Conversation;
    Build();
    app.SubmitText(t);
}

// Tastatur am unteren Rand, Vorschlagsleiste direkt darüber (gleicher Hintergrund)
constexpr int kKbH = 4 * 84 + 3 * 10 + 24;
constexpr int kSuggH = 74;
constexpr int kSuggY = kH - kKbH - kSuggH;

void Ui::Impl::BuildKeyboard() {
    BuildStatusBar(root);

    // Kopfzeile: Abbrechen · Senden
    lv_obj_t* head = Box(root);
    lv_obj_set_size(head, kW, 96);
    lv_obj_set_pos(head, 0, kStatusH);
    lv_obj_set_style_pad_hor(head, kPadX, 0);
    lv_obj_t* cancel = Button(head, Tr(StrId::Cancel), false, 190, 64);
    lv_obj_align(cancel, LV_ALIGN_LEFT_MID, 0, 0);
    OnClick(cancel, [this] {
        if (screen == Screen::NoteEdit) {
            note_draft.clear();
            note_edit_id.clear();
            screen = Screen::Notes;
        } else if (kb_workshop == 3 || kb_workshop == 5) {
            kb_workshop = 0;
            book_ask_context.clear();
            screen = Screen::Reader;
        } else if (kb_workshop) {
            kb_workshop = 0;
            screen = Screen::Workshop;
        } else if (kb_note_search) {
            kb_note_search = false;
            screen = Screen::Notes;
        } else if (kb_search) {
            kb_search = false;
            screen = Screen::Chats;
        } else {
            kb_draft = lv_textarea_get_text(ta);
            screen = Screen::Conversation;
        }
        Build();
    });
    bool note_edit = screen == Screen::NoteEdit;
    StrId send_txt = note_edit ? StrId::NoteSave : (kb_search || kb_note_search) ? StrId::Search : StrId::Send;
    lv_obj_t* send = Button(head, Tr(send_txt), true, 190, 64);
    lv_obj_align(send, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(send, [this] { SubmitKeyboard(); });
    // Diktieren: halten und sprechen, der Text landet im Feld (wie BOOT auf diesem Bildschirm)
    lv_obj_t* dict = Button(head, Tr(StrId::Dictate), false, 200, 64);
    lv_obj_align(dict, LV_ALIGN_CENTER, 0, 0);
    OnEvent(dict, LV_EVENT_PRESSED, [this](lv_event_t*) { app.PttDown(true); });
    OnEvent(dict, LV_EVENT_RELEASED, [this](lv_event_t*) { app.PttUp(); });
    OnEvent(dict, LV_EVENT_PRESS_LOST, [this](lv_event_t*) { app.PttUp(); });

    // Foto vom Handy: Vorschau über dem Textfeld (nur beim Fragen)
    int ta_y = kStatusH + 104;
    bool ask = !note_edit && !kb_search && !kb_note_search && !kb_workshop;
    if (ask && app.photo()) {
        lv_obj_t* ph = Box(root);
        lv_obj_set_pos(ph, kPadX, ta_y);
        lv_obj_set_size(ph, kW - 2 * kPadX, 150);
        PhotoStrip(ph, kW - 2 * kPadX, 150);
        ta_y += 166;
    }
    ta = lv_textarea_create(root);
    lv_obj_remove_style_all(ta);
    lv_obj_set_pos(ta, kPadX, ta_y);
    lv_obj_set_size(ta, kW - 2 * kPadX, kSuggY - ta_y - 16);
    lv_obj_set_style_border_width(ta, 2, 0);
    lv_obj_set_style_border_color(ta, Ink(), 0);
    lv_obj_set_style_radius(ta, 14, 0);
    lv_obj_set_style_pad_all(ta, 20, 0);
    lv_obj_set_style_text_font(ta, F().body, 0);
    lv_obj_set_style_text_color(ta, Ink(), 0);
    lv_obj_set_style_text_line_space(ta, 8, 0);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR);
    lv_obj_set_style_border_width(ta, 3, LV_PART_CURSOR);
    lv_obj_set_style_border_color(ta, Ink(), LV_PART_CURSOR);
    lv_obj_set_style_anim_duration(ta, 0, LV_PART_CURSOR);  // kein Blinken (E-Ink)
    lv_obj_set_style_text_color(ta, Muted(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_scrollbar_mode(ta, LV_SCROLLBAR_MODE_OFF);
    const auto& wst = app.workshop_task();
    StrId ph_txt = kb_workshop == 5 ? StrId::BookAskHint
                 : kb_workshop ? (kb_workshop == 1 ? StrId::WsTaskHint : kb_workshop == 4 ? StrId::WsPlanTaskHint
                                  : wst && wst->state == "geplant" ? StrId::WsPlanChangeHint : StrId::WsReplyHint)
                 : note_edit ? StrId::NotePlaceholder : kb_note_search ? StrId::NoteSearchHint
                 : kb_search ? StrId::SearchChats : StrId::TypeMessage;
    lv_textarea_set_placeholder_text(ta, Tr(ph_txt));
    if (kb_workshop == 3) {  // „Antwort an Anna“
        const InboxItem* it = app.inbox_item(inbox_reply_id);
        char buf[160];
        std::snprintf(buf, sizeof buf, Tr(StrId::InboxReplyTo), it ? (it->from.empty() ? it->title : it->from).c_str() : "");
        lv_textarea_set_placeholder_text(ta, buf);
    }
    static const std::string kEmpty;
    const std::string& start = kb_workshop ? kEmpty : note_edit ? note_draft : kb_note_search ? app.note_query()
                             : kb_search ? app.chat_query() : kb_draft;
    lv_textarea_set_text(ta, start.c_str());
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    if (std::string d = app.TakeDictation(); !d.empty()) InsertDictation(d);  // Diktat kam, während die Tastatur zu war

    // Leiste direkt auf der Tastatur: Antwortvorschläge (leeres Feld) oder Wortvorschläge (beim Tippen)
    sugg = Box(root);
    lv_obj_set_pos(sugg, 0, kSuggY);
    lv_obj_set_size(sugg, kW, kSuggH);
    lv_obj_set_style_bg_opa(sugg, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sugg, Wash(), 0);
    lv_obj_set_style_pad_hor(sugg, 12, 0);
    lv_obj_set_style_pad_top(sugg, 10, 0);
    lv_obj_set_style_border_side(sugg, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(sugg, 2, 0);
    lv_obj_set_style_border_color(sugg, Line(), 0);
    SetFlexRow(sugg, 6);
    RefreshSuggestions();

    kb = lv_buttonmatrix_create(root);
    lv_obj_remove_style_all(kb);
    lv_obj_set_size(kb, kW, kKbH);
    lv_obj_set_pos(kb, 0, kH - kKbH);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(kb, Wash(), 0);
    lv_obj_set_style_pad_all(kb, 12, 0);
    lv_obj_set_style_pad_row(kb, 10, 0);
    lv_obj_set_style_pad_column(kb, 6, 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, Paper(), LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 2, LV_PART_ITEMS);
    lv_obj_set_style_border_color(kb, Line(), LV_PART_ITEMS);
    lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, F().key, LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, Ink(), LV_PART_ITEMS);
    // Teil und Zustand als Zahl verknüpfen (C++26 verbietet | zwischen verschiedenen Enums)
    constexpr lv_style_selector_t kItemsPressed = uint32_t(LV_PART_ITEMS) | uint32_t(LV_STATE_PRESSED);
    constexpr lv_style_selector_t kItemsChecked = uint32_t(LV_PART_ITEMS) | uint32_t(LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, Ink(), kItemsPressed);
    lv_obj_set_style_text_color(kb, Paper(), kItemsPressed);
    lv_obj_set_style_bg_color(kb, Ink(), kItemsChecked);
    lv_obj_set_style_text_color(kb, Paper(), kItemsChecked);
    SetKeyboardLayer(0, false);
    OnEvent(kb, LV_EVENT_VALUE_CHANGED, [this](lv_event_t*) {
        uint32_t id = lv_buttonmatrix_get_selected_button(kb);
        if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
        KeyPressed(lv_buttonmatrix_get_button_text(kb, id));
    });
}

}  // namespace owui::ui
