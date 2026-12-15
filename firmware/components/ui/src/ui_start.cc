// SPDX-License-Identifier: MIT
// Startbildschirm (leeres Gespräch): Begrüßung, Karte „Für dich“ (neueste Mitteilung), Schnellstart-Fragen
// und die Funktionen als Kacheln mit gezeichneten Symbolen. Nur Linien und Flächen in Graustufen (E-Ink).
#include <cstdio>
#include <ctime>

#include "ui_impl.h"

namespace owui::ui {
namespace {

enum class Icon { Meeting, Chats, Notes, Books, Inbox, Workshop };


// Linienzug; die Punkte müssen leben, solange die Linie existiert – daher statisch je Symbol
void Stroke(lv_obj_t* parent, const lv_point_precise_t* pts, uint32_t n) {
    lv_obj_t* l = lv_line_create(parent);
    lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_width(l, 3, 0);
    lv_obj_set_style_line_color(l, Ink(), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
}

lv_obj_t* Frame(lv_obj_t* parent, int x, int y, int w, int h, int radius) {
    lv_obj_t* b = Box(parent);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, Ink(), 0);
    lv_obj_set_style_radius(b, radius, 0);
    return b;
}

// 48×48-Symbol
lv_obj_t* DrawIcon(lv_obj_t* parent, Icon icon) {
    lv_obj_t* c = Box(parent);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(c, 48, 48);
    switch (icon) {
        case Icon::Meeting: {  // Mikrofon
            static const lv_point_precise_t arc[] = {{9, 22}, {10, 28}, {15, 33}, {24, 35}, {33, 33}, {38, 28}, {39, 22}};
            static const lv_point_precise_t stem[] = {{24, 35}, {24, 44}};
            static const lv_point_precise_t base[] = {{16, 45}, {32, 45}};
            Frame(c, 15, 2, 18, 28, 9);
            Stroke(c, arc, 7);
            Stroke(c, stem, 2);
            Stroke(c, base, 2);
            break;
        }
        case Icon::Chats: {  // Sprechblase
            static const lv_point_precise_t tail[] = {{13, 32}, {10, 44}, {23, 33}};
            Frame(c, 3, 5, 42, 29, 11);
            Stroke(c, tail, 3);
            break;
        }
        case Icon::Notes: {  // Blatt mit Zeilen
            static const lv_point_precise_t l1[] = {{15, 15}, {33, 15}};
            static const lv_point_precise_t l2[] = {{15, 23}, {33, 23}};
            static const lv_point_precise_t l3[] = {{15, 31}, {27, 31}};
            Frame(c, 8, 3, 32, 42, 5);
            Stroke(c, l1, 2);
            Stroke(c, l2, 2);
            Stroke(c, l3, 2);
            break;
        }
        case Icon::Books: {  // aufgeschlagenes Buch
            static const lv_point_precise_t left[] = {{24, 11}, {14, 7}, {3, 9}, {3, 40}, {14, 38}, {24, 42}};
            static const lv_point_precise_t right[] = {{24, 11}, {34, 7}, {45, 9}, {45, 40}, {34, 38}, {24, 42}};
            static const lv_point_precise_t spine[] = {{24, 11}, {24, 42}};
            Stroke(c, left, 6);
            Stroke(c, right, 6);
            Stroke(c, spine, 2);
            break;
        }
        case Icon::Workshop: {  // Hammer
            Frame(c, 5, 5, 38, 14, 4);
            Frame(c, 19, 19, 10, 27, 4);
            break;
        }
        case Icon::Inbox: {  // Glocke
            static const lv_point_precise_t bell[] = {{8, 36}, {12, 31}, {12, 21}, {15, 13}, {24, 9},
                                                      {33, 13}, {36, 21}, {36, 31}, {40, 36}, {8, 36}};
            static const lv_point_precise_t clap[] = {{19, 40}, {24, 44}, {29, 40}};
            static const lv_point_precise_t top[] = {{24, 4}, {24, 9}};
            Stroke(c, bell, 10);
            Stroke(c, clap, 3);
            Stroke(c, top, 2);
            break;
        }
    }
    return c;
}

}  // namespace

void Ui::Impl::BuildStart(lv_obj_t* parent) {
    // Begrüßung nach Tageszeit, darüber das Datum
    StrId greet = StrId::GreetHello;
    if (int64_t now_s = app.unix_now(); now_s > 0) {
        std::time_t t = static_cast<std::time_t>(now_s);
        std::tm tm{};
        localtime_r(&t, &tm);
        greet = tm.tm_hour < 5 ? StrId::GreetEvening : tm.tm_hour < 11 ? StrId::GreetMorning
              : tm.tm_hour < 18 ? StrId::GreetDay : StrId::GreetEvening;
    }
    lv_obj_t* head = Box(parent);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    SetFlexCol(head, 2);
    lv_obj_set_style_pad_bottom(head, 8, 0);
    if (!dev.date.empty()) Label(head, dev.date, F().small_b, Muted());
    Label(head, Tr(greet), F().big, Ink());

    if (app.photo()) PhotoStrip(parent, kW - 2 * kPadX, 150);  // Foto vom Handy: Frage dazu sprechen oder tippen
    if (app.has_hub() && ds.inbox) InboxCard(parent);

    // Schnellstart: hellgraue Flächen, zwei Spalten
    const auto& qa = app.quick_actions();
    if (!qa.empty()) {
        lv_obj_t* sec = Label(parent, Tr(StrId::QuickActions), F().small_b, Muted());
        lv_obj_set_style_pad_top(sec, 10, 0);
        lv_obj_t* grid = Box(parent);
        lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(grid, 12, 0);
        lv_obj_set_style_pad_row(grid, 12, 0);
        for (size_t i = 0; i < qa.size(); ++i) {
            const QuickAction q = qa[i];
            lv_obj_t* t = Box(grid);
            lv_obj_set_size(t, (kW - 2 * kPadX - 12) / 2, 100);
            lv_obj_set_style_radius(t, 16, 0);
            lv_obj_set_style_pad_hor(t, 18, 0);
            lv_obj_set_style_pad_ver(t, 14, 0);
            lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(t, Wash(), 0);
            lv_obj_set_style_bg_color(t, Line(), LV_STATE_PRESSED);
            lv_obj_t* l = Label(t, q.label, F().body_b, Ink());
            lv_obj_set_width(l, lv_pct(100) );
            lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
            const char* sub = q.edit ? Tr(StrId::EditFirst) : q.web ? Tr(StrId::WebSearchShort) : "";
            lv_obj_t* s = Label(t, std::string(sub).empty() ? std::string("→") : std::string(sub) + "  →", F().small, Muted());
            lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 0, 0);
            OnClick(t, [this, q] {
                if (q.edit) {
                    kb_draft = q.prompt;
                    if (!kb_draft.empty() && kb_draft.back() != ' ') kb_draft += ' ';  // gleich weitertippen
                    screen = Screen::Keyboard;
                    Build();
                } else {
                    app.Ask(q.prompt, q.web);
                }
            });
        }
    }

    // Funktionen: drei Spalten, Symbol oben, Name unten, Zähler als Abzeichen
    lv_obj_t* sec = Label(parent, Tr(StrId::Functions), F().small_b, Muted());
    lv_obj_set_style_pad_top(sec, 10, 0);
    lv_obj_t* grid = Box(parent);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 12, 0);
    lv_obj_set_style_pad_row(grid, 12, 0);
    auto tile = [&](Icon icon, const char* name, int badge, std::function<void()> fn) {
        lv_obj_t* t = Box(grid);
        lv_obj_set_size(t, (kW - 2 * kPadX - 24) / 3, 132);
        lv_obj_set_style_border_width(t, 2, 0);
        lv_obj_set_style_border_color(t, Ink(), 0);
        lv_obj_set_style_radius(t, 16, 0);
        lv_obj_set_style_pad_all(t, 16, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(t, Paper(), 0);
        lv_obj_set_style_bg_color(t, Wash(), LV_STATE_PRESSED);
        lv_obj_t* ic = DrawIcon(t, icon);
        lv_obj_align(ic, LV_ALIGN_TOP_LEFT, -2, -2);
        lv_obj_t* l = Label(t, name, F().button, Ink());
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        if (badge > 0) {
            lv_obj_t* b = Box(t);
            lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(b, LV_SIZE_CONTENT, 36);
            lv_obj_set_style_min_width(b, 36, 0);
            lv_obj_set_style_pad_hor(b, 10, 0);
            lv_obj_set_style_radius(b, 18, 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(b, Ink(), 0);
            lv_obj_t* n = Label(b, badge > 99 ? std::string("99+") : std::to_string(badge), F().small_b, Paper());
            lv_obj_center(n);
            lv_obj_align(b, LV_ALIGN_TOP_RIGHT, 4, -4);
        }
        OnClick(t, std::move(fn));
    };
    if (app.has_hub() && ds.inbox)
        tile(Icon::Inbox, Tr(StrId::InboxTitle), app.inbox_unread(), [this] { OpenInbox(); });
    tile(Icon::Meeting, Tr(StrId::Meeting), 0, [this] { app.MeetingStart(); });
    tile(Icon::Chats, Tr(StrId::Chats), 0, [this] { OpenChats(); });
    tile(Icon::Notes, Tr(StrId::Notes), 0, [this] { OpenNotes(); });
    if (app.has_hub()) tile(Icon::Books, Tr(StrId::Library), 0, [this] { OpenLibrary(); });
    // Werkstatt nur, wenn der Hub eine meldet; Zähler: Aufträge, die auf mich warten (bereit, Plan bereit)
    if (app.workshop_available())
        tile(Icon::Workshop, Tr(StrId::Workshop), app.workshop_attention(), [this] { from_settings = false; OpenWorkshop(); });
}

}  // namespace owui::ui
