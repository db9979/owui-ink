// SPDX-License-Identifier: MIT
// Startbildschirm (leeres Gespräch): kurzes Datum mit Zählern, Karte „Für dich“ (neueste Mitteilung), „Weiter“
// (letzter Chat, zuletzt gelesenes Buch), Schnellstart, Funktionen als Kacheln mit gezeichneten Symbolen und die
// letzten Chats. Nur Linien und Flächen in Graustufen (E-Ink).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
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

// Kurzes Datum für den Kopf: „Di, 15. Dez“ bzw. „Tue, Dec 15“
std::string ShortDate(int64_t now_s, bool de) {
    if (now_s <= 0) return "";
    static const char* kDayDe[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
    static const char* kDayEn[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* kMonDe[] = {"Jan", "Feb", "März", "Apr", "Mai", "Juni", "Juli", "Aug", "Sep", "Okt", "Nov", "Dez"};
    static const char* kMonEn[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    std::time_t t = static_cast<std::time_t>(now_s);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[40];
    if (de) std::snprintf(buf, sizeof buf, "%s, %d. %s", kDayDe[tm.tm_wday], tm.tm_mday, kMonDe[tm.tm_mon]);
    else std::snprintf(buf, sizeof buf, "%s, %s %d", kDayEn[tm.tm_wday], kMonEn[tm.tm_mon], tm.tm_mday);
    return buf;
}

lv_obj_t* StartSection(lv_obj_t* parent, const char* text) {
    lv_obj_t* l = Label(parent, text, F().small_b, Muted());
    lv_obj_set_style_pad_top(l, 6, 0);
    return l;
}

// Runde Marke (schwarz gefüllt = braucht dich, hell = Schnellstart)
lv_obj_t* Chip(lv_obj_t* parent, const std::string& text, bool dark) {
    lv_obj_t* c = Box(parent);
    lv_obj_set_size(c, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_pad_hor(c, 12, 0);
    lv_obj_set_style_radius(c, 24, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, dark ? Ink() : Wash(), 0);
    lv_obj_set_style_bg_color(c, dark ? Text() : Line(), LV_STATE_PRESSED);
    lv_obj_t* l = Label(c, text, F().small_b, dark ? Paper() : Ink());
    lv_obj_center(l);
    return c;
}

}  // namespace

void Ui::Impl::BuildStart(lv_obj_t* parent) {
    bool de = app.config().lang == UiLang::De;
    int64_t now_s = app.unix_now();

    // Kopf: kurzes Datum, rechts was auf dich wartet (nur wenn es etwas gibt)
    lv_obj_t* head = Box(parent);
    lv_obj_set_size(head, lv_pct(100), 52);
    lv_obj_t* date = Label(head, ShortDate(now_s, de).empty() ? dev.date : ShortDate(now_s, de), F().h1, Ink());
    lv_obj_align(date, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* badges = Box(head);
    lv_obj_set_size(badges, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(badges, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(badges, 10, 0);
    lv_obj_align(badges, LV_ALIGN_RIGHT_MID, 0, 0);
    char buf[64];
    if (app.has_hub() && ds.inbox && app.inbox_unread() > 0) {
        std::snprintf(buf, sizeof buf, Tr(StrId::StartNewCount), app.inbox_unread());
        OnClick(Chip(badges, buf, true), [this] { OpenInbox(); });
    }
    if (app.workshop_available() && app.workshop_attention() > 0) {
        std::snprintf(buf, sizeof buf, Tr(StrId::StartReadyCount), app.workshop_attention());
        OnClick(Chip(badges, buf, true), [this] { from_settings = false; OpenWorkshop(); });
    }

    NextReminderLine(parent);
    if (app.photo()) PhotoStrip(parent, kW - 2 * kPadX, 150);  // Foto vom Handy: Frage dazu sprechen oder tippen
    bool card = app.has_hub() && ds.inbox && InboxCard(parent);

    // Weiter: letzter Chat und zuletzt gelesenes Buch
    std::vector<ChatSummary> chats = app.chats();
    std::stable_sort(chats.begin(), chats.end(),
                     [](const ChatSummary& a, const ChatSummary& b) { return a.updated_at > b.updated_at; });
    std::string book_id, book_title;
    int book_n = 0;
    if (app.has_hub()) {
        std::string lb = app.platform().storage.Get("last_book", "");
        size_t a = lb.find('\n'), b = a == std::string::npos ? a : lb.find('\n', a + 1);
        if (b != std::string::npos) {
            book_id = lb.substr(0, a);
            book_title = lb.substr(a + 1, b - a - 1);
            book_n = std::atoi(lb.c_str() + b + 1);
        }
    }
    // Werkstatt: der Auftrag, der auf dich wartet (bereit zum Übernehmen oder Plan zum Freigeben)
    const WorkshopTask* ws = nullptr;
    if (app.workshop_available())
        for (const auto& t : app.workshop_tasks())
            if (t.state == "bereit" || t.state == "geplant") { ws = &t; break; }
    if (!chats.empty() || !book_id.empty() || ws) {
        lv_obj_t* box = Box(parent);
        lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_border_width(box, 3, 0);
        lv_obj_set_style_border_color(box, Ink(), 0);
        lv_obj_set_style_radius(box, 18, 0);
        lv_obj_set_style_clip_corner(box, true, 0);
        SetFlexCol(box, 0);
        bool first = true;
        auto row = [&](Icon icon, const std::string& title, const std::string& sub, int pct, std::function<void()> fn) {
            lv_obj_t* r = Box(box);
            lv_obj_set_size(r, lv_pct(100), 84);
            lv_obj_set_style_pad_hor(r, 18, 0);
            lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(r, Paper(), 0);
            lv_obj_set_style_bg_color(r, Wash(), LV_STATE_PRESSED);
            if (!first) {
                lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
                lv_obj_set_style_border_width(r, 2, 0);
                lv_obj_set_style_border_color(r, Line(), 0);
            }
            first = false;
            lv_obj_t* ic = DrawIcon(r, icon);
            lv_obj_align(ic, LV_ALIGN_LEFT_MID, -4, 0);
            lv_obj_t* t = Label(r, title, F().body_b, Ink());
            lv_obj_set_size(t, kW - 2 * kPadX - 150, lv_font_get_line_height(F().body_b));
            lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_align(t, LV_ALIGN_TOP_LEFT, 62, 10);
            lv_obj_t* st = Label(r, sub, F().small, Muted());
            lv_obj_set_size(st, pct >= 0 ? kW - 2 * kPadX - 340 : kW - 2 * kPadX - 150, lv_font_get_line_height(F().small));
            lv_label_set_long_mode(st, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_align(st, LV_ALIGN_TOP_LEFT, 62, 44);
            if (pct >= 0) {  // Lesefortschritt als dünne Leiste
                lv_obj_t* bar = Box(r);
                lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(bar, 200, 6);
                lv_obj_set_style_radius(bar, 3, 0);
                lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(bar, Line(), 0);
                lv_obj_align(bar, LV_ALIGN_TOP_RIGHT, -50, 56);
                lv_obj_t* fill = Box(bar);
                lv_obj_remove_flag(fill, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(fill, 2 * (pct < 3 ? 3 : pct > 100 ? 100 : pct), 6);
                lv_obj_set_style_radius(fill, 3, 0);
                lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(fill, Ink(), 0);
            }
            lv_obj_t* go = Label(r, "→", F().h2, Ink());
            lv_obj_align(go, LV_ALIGN_RIGHT_MID, 0, 0);
            OnClick(r, std::move(fn));
        };
        if (ws) {
            std::string id = ws->id;
            std::string sub = Tr(ws->state == "bereit" ? StrId::WsStateReady : StrId::WsStatePlanned);
            if (!ws->detail.empty()) sub += " · " + ws->detail;
            row(Icon::Workshop, Tr(StrId::StartWorkshop) + ws->title, sub, -1,
                [this, id] { from_settings = false; OpenWorkshopTask(id); });
        }
        if (!chats.empty()) {
            const ChatSummary& c = chats.front();
            std::string id = c.id;
            std::string sub = ChatDate(c.updated_at, now_s);
            // Zuletzt am Gerät gesehen und seitdem in OpenWebUI geändert?
            std::string seen = app.platform().storage.Get("chat_seen", "");
            size_t nl = seen.find('\n');
            int64_t upd = c.updated_at > 100000000000LL ? c.updated_at / 1000000000 : c.updated_at;
            if (nl != std::string::npos && seen.compare(0, nl, c.id) == 0 &&
                upd > std::atoll(seen.c_str() + nl + 1) + 30)
                sub += Tr(StrId::StartWebContinued);
            row(Icon::Chats, Tr(StrId::StartContinue) + (c.title.empty() ? std::string("…") : c.title),
                sub, -1, [this, id] { app.OpenChat(id); });
        }
        if (!book_id.empty()) {
            int ch = std::atoi(app.platform().storage.Get("book:" + book_id, "0").c_str());
            std::string sub;
            int pct = -1;
            if (book_n > 0) {
                std::snprintf(buf, sizeof buf, Tr(StrId::BookChapter), ch + 1, book_n);
                sub = buf;
                pct = (ch + 1) * 100 / book_n;
            }
            row(Icon::Books, Tr(StrId::StartKeepReading) + book_title, sub, pct, [this, book_id] {
                reader_back = Screen::Conversation;
                reader_return_scroll = -1;
                screen = Screen::Reader;  // OpenBook setzt den Rücksprung dann nicht auf die Bibliothek
                if (app.books().empty()) app.LoadBooks();  // Seitenansicht (PDF) erkennen
                OpenBook(book_id);
            });
        }
    }

    // Schnellstart: schmale Marken in einer Zeile, „…“ = erst bearbeiten
    const auto& qa = app.quick_actions();
    if (!qa.empty()) {
        StartSection(parent, Tr(StrId::QuickActions));
        lv_obj_t* grid = Box(parent);
        lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(grid, 8, 0);
        lv_obj_set_style_pad_row(grid, 8, 0);
        for (size_t i = 0; i < qa.size(); ++i) {
            const QuickAction q = qa[i];
            lv_obj_t* t = Chip(grid, q.label + (q.edit ? "…" : ""), false);
            lv_obj_set_width(t, (kW - 2 * kPadX - 8) / 2);  // zwei gleich breite Spalten, ruhiges Raster
            lv_obj_t* tl = lv_obj_get_child(t, 0);
            lv_obj_set_width(tl, (kW - 2 * kPadX - 8) / 2 - 24);
            lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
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

    // Funktionen: drei Spalten, Symbol links, Name daneben, Zähler als Abzeichen
    lv_obj_t* fsec = StartSection(parent, Tr(StrId::Functions));
    lv_obj_t* grid = Box(parent);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 12, 0);
    lv_obj_set_style_pad_row(grid, 12, 0);
    auto tile = [&](Icon icon, const char* name, int badge, std::function<void()> fn) {
        lv_obj_t* t = Box(grid);
        lv_obj_set_size(t, (kW - 2 * kPadX - 24) / 3, 80);
        lv_obj_set_style_border_width(t, 2, 0);
        lv_obj_set_style_border_color(t, Ink(), 0);
        lv_obj_set_style_radius(t, 16, 0);
        lv_obj_set_style_pad_hor(t, 10, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(t, Paper(), 0);
        lv_obj_set_style_bg_color(t, Wash(), LV_STATE_PRESSED);
        lv_obj_t* ic = DrawIcon(t, icon);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, -2, 0);
        lv_obj_t* l = Label(t, name, F().small_b, Ink());
        lv_obj_set_width(l, (kW - 2 * kPadX - 24) / 3 - 20 - 52);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 52, 0);
        if (badge > 0) {
            lv_obj_t* b = Box(t);
            lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(b, LV_SIZE_CONTENT, 32);
            lv_obj_set_style_min_width(b, 32, 0);
            lv_obj_set_style_pad_hor(b, 8, 0);
            lv_obj_set_style_radius(b, 16, 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(b, Ink(), 0);
            lv_obj_t* n = Label(b, badge > 99 ? std::string("99+") : std::to_string(badge), F().small_b, Paper());
            lv_obj_center(n);
            lv_obj_align(b, LV_ALIGN_TOP_RIGHT, 6, -2);
        }
        OnClick(t, std::move(fn));
    };
    if (app.has_hub() && ds.inbox)
        tile(Icon::Inbox, Tr(StrId::InboxTitle), app.inbox_unread(), [this] { OpenInbox(); });
    // Welche Kacheln erscheinen, stellt der Hub ein (Gerät → Startbildschirm)
    auto on = [this](int bit) { return (ds.start_tiles & bit) != 0; };
    if (on(DeviceSettings::kTileMeeting)) tile(Icon::Meeting, Tr(StrId::Meeting), 0, [this] { app.MeetingStart(); });
    if (on(DeviceSettings::kTileChats)) tile(Icon::Chats, Tr(StrId::Chats), 0, [this] { OpenChats(); });
    if (on(DeviceSettings::kTileNotes)) tile(Icon::Notes, Tr(StrId::Notes), 0, [this] { OpenNotes(); });
    if (app.has_hub() && on(DeviceSettings::kTileBooks)) tile(Icon::Books, Tr(StrId::Library), 0, [this] { OpenLibrary(); });
    // Werkstatt nur, wenn der Hub eine meldet; Zähler: Aufträge, die auf mich warten (bereit, Plan bereit)
    if (app.workshop_available() && on(DeviceSettings::kTileWorkshop))
        tile(Icon::Workshop, Tr(StrId::Workshop), app.workshop_attention(), [this] { from_settings = false; OpenWorkshop(); });
    if (lv_obj_get_child_count(grid) == 0) {  // im Hub alle Kacheln abgewählt: keine leere Überschrift
        lv_obj_delete(grid);
        lv_obj_delete(fsec);
    }

    // Letzte Chats (ohne den unter „Weiter“); weniger, wenn oben eine Mitteilung oder ein Foto steht
    size_t max_recent = static_cast<size_t>(ds.start_recent);
    if (card || app.photo()) max_recent = std::min<size_t>(max_recent, 1);
    else if (ws && max_recent > 2) max_recent = 2;
    if (chats.empty() && book_id.empty() && !ws && !card) {  // neu eingerichtet: erklären statt Leere
        lv_obj_t* h = Label(parent, Tr(StrId::StartEmptyHint), F().body, Muted());
        lv_obj_set_width(h, lv_pct(100));
        lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_top(h, 18, 0);
    }
    if (chats.size() > 1 && max_recent > 0) {
        StartSection(parent, Tr(StrId::StartRecentChats));
        lv_obj_t* lst = Box(parent);
        lv_obj_set_size(lst, lv_pct(100), LV_SIZE_CONTENT);
        SetFlexCol(lst, 0);
        for (size_t i = 1; i < chats.size() && i <= max_recent; ++i) {
            const ChatSummary& c = chats[i];
            lv_obj_t* r = Box(lst);
            lv_obj_set_size(r, lv_pct(100), 54);
            lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(r, 2, 0);
            lv_obj_set_style_border_color(r, Line(), 0);
            lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(r, Paper(), 0);
            lv_obj_set_style_bg_color(r, Wash(), LV_STATE_PRESSED);
            lv_obj_t* t = Label(r, c.title.empty() ? std::string("…") : c.title, F().body, Ink());
            lv_obj_set_size(t, kW - 2 * kPadX - 150, lv_font_get_line_height(F().body));
            lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t* d = Label(r, ChatDate(c.updated_at, now_s), F().small, Muted());
            lv_obj_align(d, LV_ALIGN_RIGHT_MID, 0, 0);
            std::string id = c.id;
            OnClick(r, [this, id] { app.OpenChat(id); });
        }
        lv_obj_t* all = Box(lst);
        lv_obj_set_size(all, lv_pct(100), 52);
        // links: gleich suchen (Tastatur, Ergebnisse in der Chat-Liste); rechts: ganze Liste
        lv_obj_t* fb = Box(all);
        lv_obj_set_size(fb, 200, 52);
        lv_obj_align(fb, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* fl = Label(fb, Tr(StrId::StartSearchChats), F().small_b, Ink());
        lv_obj_align(fl, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(fb, [this] {
            kb_search = true;
            screen = Screen::Keyboard;
            Build();
        });
        lv_obj_t* ab = Box(all);
        lv_obj_set_size(ab, 260, 52);
        lv_obj_align(ab, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_t* al = Label(ab, Tr(StrId::StartAllChats), F().small_b, Ink());
        lv_obj_align(al, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(ab, [this] { OpenChats(); });
    }
}

}  // namespace owui::ui
