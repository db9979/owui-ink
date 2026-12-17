// SPDX-License-Identifier: MIT
// Mitteilungen aus OpenWebUI: Morgen-Briefing und andere Automationen, Kanalnachrichten, Posteingang.
// Der Hub sammelt sie (hub/app/inbox.py), der Kern holt sie (app_inbox.cc). Hier: Liste, Hinweis bei
// Neuem, Anzeige im Reader, Antworten auf Kanalnachrichten und die neuesten auf dem Standby-Bildschirm.
#include <cstdio>

#include "ui_impl.h"

namespace owui::ui {
namespace {

StrId KindName(const std::string& kind) {
    if (kind == "automation") return StrId::InboxKindAutomation;
    if (kind == "channel") return StrId::InboxKindChannel;
    return StrId::InboxKindInbox;
}

// Eine Markdown-Zeile als schlichter Text: Aufzählungs- und Überschriftszeichen vorn, Hervorhebungen,
// Code-Striche und Links ([Text](Adresse) → Text) weg
std::string PlainLine(std::string_view line) {
    while (!line.empty() && (line.front() == '#' || line.front() == '-' || line.front() == '>' || line.front() == ' ' ||
                             (line.front() == '*' && line.size() > 1 && line[1] == ' ')))
        line.remove_prefix(1);
    std::string out;
    for (size_t k = 0; k < line.size(); ++k) {
        char c = line[k];
        if (c == '*' || c == '`' || c == '\r') continue;
        if (c == '_' && k + 1 < line.size() && line[k + 1] == '_') { ++k; continue; }
        if (c == '[') {
            size_t close = line.find("](", k);
            size_t end = close == std::string_view::npos ? close : line.find(')', close);
            if (end != std::string_view::npos) {
                out += line.substr(k + 1, close - k - 1);
                k = end;
                continue;
            }
        }
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Die ersten n Textzeilen (ohne Wiederholung des Titels), mit \n getrennt
std::string FirstLines(const InboxItem& i, int n) {
    std::string out;
    std::string_view md = i.text;
    size_t a = 0;
    while (a < md.size() && n > 0) {
        size_t e = md.find('\n', a);
        if (e == std::string_view::npos) e = md.size();
        std::string line = PlainLine(md.substr(a, e - a));
        if (!line.empty() && line != i.title) {
            out += (out.empty() ? "" : "\n") + line;
            --n;
        }
        a = e + 1;
    }
    return out;
}

std::string FirstLine(const InboxItem& i) { return FirstLines(i, 1); }

// Kopfzeile eines Eintrags: Art · Absender · Zeit
std::string MetaLine(const InboxItem& i, int64_t now) {
    std::string s = Tr(KindName(i.kind));
    if (!i.from.empty() && i.from != i.title && i.from != s) s += "  ·  " + i.from;
    std::string d = ChatDate(i.at, now);
    if (!d.empty()) s += "  ·  " + d;
    return s;
}

}  // namespace

void Ui::Impl::ApplyInboxSchedule() { app.SetInboxSchedule(ds.inbox, ds.inbox_min); }

void Ui::Impl::OpenInbox() {
    app.LoadInbox();
    screen = Screen::Inbox;
    Build();
}

void Ui::Impl::BuildInbox() {
    BuildStatusBar(root);
    lv_obj_t* head = Header(root, Tr(StrId::InboxTitle));
    if (app.inbox_unread() > 0) {
        lv_obj_t* all = Button(head, Tr(StrId::InboxAllRead), false, 230, 60);
        lv_obj_align(all, LV_ALIGN_RIGHT_MID, -186, 0);
        OnClick(all, [this] {
            std::vector<std::string> ids;
            for (const InboxItem& i : app.inbox())
                if (!i.read) ids.push_back(i.id);
            for (const auto& id : ids) app.MarkInboxRead(id);
        });
    }
    list.obj = ListBox(root, kStatusH + 96);
    int64_t now = app.unix_now();
    int text_w = kW - 2 * kPadX - 40;
    if (app.inbox_offline() > 0 && !app.inbox().empty()) {  // nach Neustart ohne Netz: gespeicherter Stand
        lv_obj_t* l = Label(list.obj, app.OfflineLabel(app.inbox_offline()), F().small, Muted());
        lv_obj_set_style_pad_ver(l, 10, 0);
    }
    for (const InboxItem& i : app.inbox()) {
        lv_obj_t* r = Row(list.obj);
        lv_obj_t* meta = Label(r, MetaLine(i, now), F().small, Muted());
        lv_obj_set_size(meta, text_w, 30);
        lv_label_set_long_mode(meta, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_t* t = Label(r, i.title.empty() ? "…" : i.title, i.read ? F().body : F().body_b, Ink());
        lv_obj_set_size(t, text_w, 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(t, 0, 36);
        std::string pv = FirstLine(i);
        if (!pv.empty()) {
            lv_obj_t* p = Label(r, pv, F().small, i.read ? Muted() : Ink());
            lv_obj_set_size(p, text_w, 30);
            lv_label_set_long_mode(p, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(p, 0, 76);
        }
        if (!i.read) {  // ungelesen: Punkt rechts
            lv_obj_t* dot = Label(r, "●", F().body_b, Ink());
            lv_obj_align(dot, LV_ALIGN_RIGHT_MID, 0, 0);
        }
        std::string id = i.id;
        OnClick(r, [this, id] { OpenInboxItem(id); });
    }
    if (app.inbox().empty()) {
        lv_obj_t* l = Label(list.obj, Tr(StrId::InboxEmpty), F().body, Muted());
        lv_obj_set_width(l, kW - 2 * kPadX);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_top(l, 24, 0);
    }
}

void Ui::Impl::OpenInboxItem(const std::string& id) {
    if (!app.inbox_item(id)) return;
    if (screen != Screen::Reader) {
        reader_back = screen == Screen::Sleep || screen == Screen::Keyboard ? Screen::Inbox : screen;
        reader_return_scroll = -1;
    }
    reader_kind = ReaderKind::Inbox;
    reader_msg = id;
    reader_jump = 0;
    reader_toast = false;
    app.MarkInboxRead(id);
    screen = Screen::Reader;
    Build();
}

void Ui::Impl::ReplyToInbox(const std::string& id) {
    const InboxItem* i = app.inbox_item(id);
    if (!i || !i->CanReply()) return;
    inbox_reply_id = id;
    kb_workshop = 3;
    screen = Screen::Keyboard;
    Build();
}

void Ui::Impl::InboxChanged(uint32_t dirty) {
    if (!(dirty & kDirtyInbox)) return;
    std::vector<std::string> news = app.TakeInboxNews();
    if (screen == Screen::Sleep) {
        // Im Standby: Bildschirm einmal neu (voller Refresh), damit das Neue unter der Uhr steht
        if (!news.empty()) Build();
        return;
    }
    if (screen == Screen::Inbox) {
        RebuildNotes();  // Neuaufbau mit Seitenerhalt
    } else if (screen == Screen::Conversation) {
        RenderFollowUps();  // Zähler auf der Kachel (nur bei geändertem Stand neu)
    }
    if (news.empty() || app.inbox_quiet() || Typing() || screen == Screen::Meeting || screen == Screen::Setup)
        return;
    ConvState st = app.state();
    if (st != ConvState::Idle && st != ConvState::Error) return;  // nicht mitten ins Gespräch
    const InboxItem* first = app.inbox_item(news.front());
    if (!first) return;
    char buf[200];
    std::snprintf(buf, sizeof buf, Tr(StrId::InboxNew), first->title.c_str());
    std::string text = buf;
    if (news.size() > 1) {
        std::snprintf(buf, sizeof buf, Tr(StrId::InboxMore), int(news.size() - 1));
        text += "  " + std::string(buf);
    }
    if (toast_box) {  // alten Hinweis ersetzen (sonst hinge der alte Klick daran)
        lv_obj_delete(toast_box);
        toast_box = nullptr;
    }
    ShowToast(text);
    if (!toast_box) return;
    toast_hide = now + 8000;  // länger stehen lassen als „Gespeichert“: Zeit zum Antippen
    lv_obj_add_flag(toast_box, LV_OBJ_FLAG_CLICKABLE);
    std::string id = news.size() > 1 ? std::string() : first->id;
    OnClick(toast_box, [this, id] {
        if (id.empty()) OpenInbox();
        else OpenInboxItem(id);
    });
}

bool Ui::Impl::InboxCard(lv_obj_t* parent) {
    const InboxItem* top = nullptr;
    for (const InboxItem& i : app.inbox())
        if (!i.read) { top = &i; break; }
    if (!top) return false;
    lv_obj_t* c = Box(parent);
    lv_obj_set_size(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(c, 18, 0);
    lv_obj_set_style_pad_hor(c, 24, 0);
    lv_obj_set_style_pad_ver(c, 20, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, Ink(), 0);
    lv_obj_set_style_bg_color(c, Text(), LV_STATE_PRESSED);
    SetFlexCol(c, 6);
    std::string meta = std::string(Tr(StrId::ForYou)) + "  ·  " + MetaLine(*top, app.unix_now());
    int more = app.inbox_unread() - 1;
    if (more > 0) {
        char buf[48];
        std::snprintf(buf, sizeof buf, Tr(StrId::InboxMore), more);
        meta += "  ·  " + std::string(buf);
    }
    lv_obj_t* m = Label(c, meta, F().small_b, Line());
    lv_obj_set_width(m, lv_pct(100));
    lv_label_set_long_mode(m, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t* t = Label(c, top->title.empty() ? "…" : top->title, F().h2, Paper());
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    std::string body = FirstLines(*top, 2);
    if (!body.empty()) {
        lv_obj_t* b = Label(c, body, F().small, Wash());
        lv_obj_set_width(b, lv_pct(100));
        lv_obj_set_style_max_height(b, 2 * lv_font_get_line_height(F().small) + 6, 0);
        lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_DOTS);
    }
    std::string id = top->id;
    OnClick(c, [this, id] { OpenInboxItem(id); });
    return true;
}

void Ui::Impl::SleepInbox(lv_obj_t* parent) {
    int64_t now = app.unix_now();
    int shown = 0;
    for (const InboxItem& i : app.inbox()) {
        if (i.read) continue;
        if (shown == 3) break;
        ++shown;
        lv_obj_t* box = Box(parent);
        lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);  // Tippen geht an die ganze Spalte
        lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_border_side(box, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(box, 2, 0);
        lv_obj_set_style_border_color(box, Line(), 0);
        lv_obj_set_style_pad_ver(box, 16, 0);
        SetFlexCol(box, 6);
        lv_obj_t* meta = Label(box, MetaLine(i, now), F().small, Muted());
        lv_obj_set_width(meta, lv_pct(100));
        lv_label_set_long_mode(meta, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_t* t = Label(box, i.title, F().body_b, Ink());
        lv_obj_set_width(t, lv_pct(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        std::string body = FirstLines(i, 2);  // beim Briefing die ersten Punkte
        if (!body.empty()) {
            lv_obj_t* b = Label(box, body, F().small, Text());
            lv_obj_set_width(b, lv_pct(100));
            lv_obj_set_height(b, 2 * lv_font_get_line_height(F().small) + 8);
            lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_DOTS);
        }
    }
    int rest = app.inbox_unread() - shown;
    if (rest > 0) {
        char buf[48];
        std::snprintf(buf, sizeof buf, Tr(StrId::InboxMore), rest);
        Label(parent, buf, F().small_b, Muted());
    }
}

}  // namespace owui::ui
