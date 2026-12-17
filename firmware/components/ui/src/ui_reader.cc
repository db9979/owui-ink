// SPDX-License-Identifier: MIT
// Lesemodus: eine lange Antwort seitenweise wie ein Buch – nur Text, blättern mit Tasten,
// Wischen oder Antippen der Ränder; Mitte antippen zeigt Schrift, Vorlesen und Schließen.
#include <cstdio>
#include <cstdlib>

#include "owui/markdown_blocks.h"
#include "ui_impl.h"

namespace owui::ui {
namespace {

constexpr int kTopH = 56;   // Titel und Seitenzahl
constexpr int kBarH = 112;  // Leiste beim Antippen der Mitte
constexpr size_t kMaxBookmarks = 50;

const UiMessage* FindMsg(const AppController& app, const std::string& id) {
    for (const auto& m : app.messages())
        if (m.id == id) return &m;
    return nullptr;
}

// Erste Zeile des Texts als Titel (Überschrift oder Satzanfang)
std::string TitleOf(const std::string& md) {
    for (const MdBlock& b : ParseMarkdownBlocks(md)) {
        std::string t;
        for (const auto& sp : b.spans) t += sp.text;
        if (!t.empty()) return t.size() > 80 ? t.substr(0, 80) : t;
    }
    return {};
}

// Text-Container nehmen keine Klicks an, damit das Antippen bei der Seite ankommt (Bilder behalten ihre)
void PassClicks(lv_obj_t* o) {
    if (lv_obj_get_event_count(o) == 0) lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) PassClicks(lv_obj_get_child(o, i));
}

}  // namespace

void Ui::Impl::OpenReader(const std::string& msg_id) {
    if (screen != Screen::Reader) {
        reader_return_scroll = content ? lv_obj_get_scroll_y(content) : -1;
        reader_back = Screen::Conversation;
    }
    reader_kind = ReaderKind::Message;
    reader_msg = msg_id;
    std::string saved = app.platform().storage.Get("read:" + msg_id, "");
    reader_jump = saved.empty() ? 0 : std::atoi(saved.c_str());
    reader_toast = reader_jump > 1;
    screen = Screen::Reader;
    Build();
}

void Ui::Impl::OpenNoteReader(const std::string& note_id) {
    if (screen != Screen::Reader) { reader_back = screen; reader_return_scroll = -1; }
    reader_kind = ReaderKind::Note;
    reader_msg = note_id;
    app.OpenNote(note_id);
    std::string saved = app.platform().storage.Get("read:n:" + note_id, "");
    reader_jump = saved.empty() ? 0 : std::atoi(saved.c_str());
    reader_toast = reader_jump > 1;
    screen = Screen::Reader;
    Build();
}

void Ui::Impl::OpenBook(const std::string& book_id, int chapter, int page) {
    if (screen != Screen::Reader) { reader_back = Screen::Library; reader_return_scroll = -1; }
    reader_kind = ReaderKind::Book;
    reader_msg = book_id;
    reader_jump = chapter >= 0 && page > 1 ? page : 0;  // Markierung: gleich auf die Seite
    reader_toast = false;
    if (chapter < 0) {  // Lesestand „Kapitel:Seite“
        std::string saved = app.platform().storage.Get("book:" + book_id, "");
        chapter = std::atoi(saved.c_str());
        size_t colon = saved.find(':');
        if (colon != std::string::npos) reader_jump = std::atoi(saved.c_str() + colon + 1);
        reader_toast = reader_jump > 1;
    }
    reader_chapter = chapter < 0 ? 0 : chapter;
    reader_page = 0;
    reader_pages.clear();
    app.OpenChapter(book_id, reader_chapter);
    screen = Screen::Reader;
    Build();
}

bool Ui::Impl::ReaderPageView() const {
    if (reader_kind != ReaderKind::Book) return false;
    for (const auto& b : app.books()) if (b.id == reader_msg) return b.PageView();
    return false;
}

// Nach dem Aufbau: gemerkte Seite (oder letzte) anspringen, sobald der Text da ist
void Ui::Impl::ApplyReaderJump() {
    if (ReaderPageView()) return;  // Seitenansicht: springt schon beim Aufbau (BuildReader)
    if (!reader_jump || !list.obj || !reader_col) return;
    lv_obj_update_layout(list.obj);
    int page = reader_jump < 0 ? list.Count() : reader_jump;
    if (page > list.Count()) page = list.Count();
    if (page > 1) list.ScrollTo((page - 1) * list.Step());
    UpdatePage();
    if (reader_toast && page > 1) {
        char buf[64];
        std::snprintf(buf, sizeof buf, Tr(StrId::ReaderResumed), page);
        ShowToast(buf);
    }
    reader_jump = 0;
    reader_toast = false;
}

std::string Ui::Impl::ReaderText() const {
    switch (reader_kind) {
        case ReaderKind::Message:
            if (const UiMessage* m = FindMsg(app, reader_msg)) return m->text;
            return {};
        case ReaderKind::Note:
            if (const auto& n = app.open_note(); n && n->id == reader_msg) {
                // Titel als Überschrift, wenn der Text nicht schon damit beginnt
                std::string t = TitleOf(n->md);
                return t == n->title || n->title.empty() ? n->md : "# " + n->title + "\n\n" + n->md;
            }
            return {};
        case ReaderKind::Book: {
            const auto& c = app.chapter();
            return c.book_id == reader_msg && c.index == reader_chapter ? c.text : std::string();
        }
        case ReaderKind::Inbox:
            if (const InboxItem* i = app.inbox_item(reader_msg)) {
                std::string head = TitleOf(i->text) == i->title || i->title.empty() ? "" : "# " + i->title + "\n\n";
                if (!i->from.empty() && i->from != i->title) head += "*" + i->from + "*\n\n";
                return head + i->text;
            }
            return {};
    }
    return {};
}

std::string Ui::Impl::ReaderTitle() const {
    if (reader_kind == ReaderKind::Book) {
        for (const auto& b : app.books()) if (b.id == reader_msg) return b.title;
        return {};
    }
    if (reader_kind == ReaderKind::Note) {
        if (const auto& n = app.open_note(); n && n->id == reader_msg && !n->title.empty()) return n->title;
    }
    if (reader_kind == ReaderKind::Inbox) {
        if (const InboxItem* i = app.inbox_item(reader_msg); i && !i->title.empty()) return i->title;
    }
    return TitleOf(ReaderText());
}

void Ui::Impl::SaveBookmark() {
    if (reader_msg.empty() || !list.obj || !reader_col || reader_kind == ReaderKind::Inbox) return;
    Storage& st = app.platform().storage;
    int page = ReaderPageView() ? reader_page + 1 : list.Page();
    if (reader_kind == ReaderKind::Book) {  // Lesestand je Buch: Kapitel und Seite
        st.Set("book:" + reader_msg, std::to_string(reader_chapter) + ":" + std::to_string(page));
        for (const auto& b : app.books())  // Startbildschirm „Weiterlesen“: zuletzt gelesenes Buch
            if (b.id == reader_msg)
                st.Set("last_book", b.id + "\n" + b.title + "\n" + std::to_string(b.chapters.size()));
        return;
    }
    std::string idx_id = reader_kind == ReaderKind::Note ? "n:" + reader_msg : reader_msg;
    std::string key = "read:" + idx_id;
    std::string old = st.Get(key, "");
    std::string val = page > 1 && page < list.Count() ? std::to_string(page) : "";  // Anfang/Ende: nichts merken
    if (old == val) return;
    st.Set(key, val);
    // Verzeichnis der Lesezeichen, älteste fallen heraus
    std::string idx = st.Get("read_idx", "");
    std::vector<std::string> ids;
    for (size_t a = 0; a < idx.size();) {
        size_t e = idx.find(',', a);
        if (e == std::string::npos) e = idx.size();
        std::string id = idx.substr(a, e - a);
        if (!id.empty() && id != idx_id) ids.push_back(id);
        a = e + 1;
    }
    if (!val.empty()) ids.insert(ids.begin(), idx_id);
    while (ids.size() > kMaxBookmarks) {
        st.Set("read:" + ids.back(), "");
        ids.pop_back();
    }
    std::string out;
    for (const auto& id : ids) out += (out.empty() ? "" : ",") + id;
    st.Set("read_idx", out);
}

void Ui::Impl::CloseReader() {
    SaveBookmark();
    int y = reader_return_scroll;
    reader_msg.clear();
    screen = reader_back;
    Build();
    if (screen == Screen::Conversation && content && y >= 0) {
        follow_anchor = false;
        lv_obj_update_layout(content);
        pager.ScrollTo(y);
        UpdatePage();
    }
}

void Ui::Impl::ReaderTurn(bool fwd) {
    if (!list.obj) return;
    bool pages = ReaderPageView();
    if (pages && reader_col) {  // Seitenansicht: nächstes Seitenbild im Kapitel
        int n = static_cast<int>(reader_pages.size());
        int next = reader_page + (fwd ? 1 : -1);
        if (next >= 0 && next < n) {
            reader_page = next;
            reader_jump = 0;
            Build();
            RequestFull();
            return;
        }
    }
    if (reader_kind == ReaderKind::Book && reader_col) {  // am Kapitelende ins nächste bzw. vorige Kapitel
        int chapters = 0;
        for (const auto& b : app.books()) if (b.id == reader_msg) chapters = int(b.chapters.size());
        bool at_end = pages ? reader_page + 1 >= static_cast<int>(reader_pages.size()) : list.Page() >= list.Count();
        bool at_start = pages ? reader_page <= 0 : list.Page() <= 1;
        if ((fwd && at_end && reader_chapter + 1 < chapters) || (!fwd && at_start && reader_chapter > 0)) {
            int next = reader_chapter + (fwd ? 1 : -1);
            app.platform().storage.Set("book:" + reader_msg, std::to_string(next) + ":" + (fwd ? "1" : "0"));
            reader_chapter = next;
            reader_jump = fwd ? 0 : -1;
            reader_page = 0;
            reader_pages.clear();
            app.OpenChapter(reader_msg, next);
            Build();
            return;
        }
        if (pages) return;  // erste bzw. letzte Seite des Buchs
    }
    int before = list.Page();
    fwd ? list.Next() : list.Prev();
    if (list.Page() != before) RequestFull();
    UpdatePage();
}

// Markdown → Vorlesetext: ohne Code, Bilder und Linien; Überschriften und Listenpunkte enden mit Punkt
std::string SpeakableText(const std::vector<MdBlock>& blocks, size_t first) {
    std::string text;
    for (size_t i = first; i < blocks.size(); ++i) {
        const MdBlock& b = blocks[i];
        if (b.type == MdBlockType::Code || b.type == MdBlockType::Image || b.type == MdBlockType::Rule) continue;
        std::string t;
        for (const auto& sp : b.spans) t += sp.text;
        if (t.empty()) continue;
        char last = t.back();
        if (last != '.' && last != '!' && last != '?' && last != ':') t += '.';
        text += t + "\n\n";
    }
    return text;
}
std::string SpeakableText(const std::string& md) { return SpeakableText(ParseMarkdownBlocks(md), 0); }

std::string Ui::Impl::ReaderPageText(size_t max_chars) {
    std::string src = ReaderText();
    if (src.empty() || !reader_col || !list.obj) return {};
    lv_obj_update_layout(list.obj);
    lv_area_t area;
    lv_obj_get_content_coords(list.obj, &area);
    auto blocks = ParseMarkdownBlocks(src);
    std::string out;
    uint32_t n = lv_obj_get_child_count(reader_col);
    for (uint32_t i = 0; i < n && i < blocks.size(); ++i) {
        lv_area_t c;
        lv_obj_get_coords(lv_obj_get_child(reader_col, i), &c);
        if (c.y2 <= area.y1 || c.y1 >= area.y2) continue;  // nicht auf dieser Seite
        const MdBlock& b = blocks[i];
        if (b.type == MdBlockType::Image || b.type == MdBlockType::Rule) continue;
        std::string t;
        for (const auto& sp : b.spans) t += sp.text;
        if (t.empty()) continue;
        if (!out.empty()) out += "\n\n";
        out += t;
        if (out.size() >= max_chars) break;
    }
    if (out.size() > max_chars) {  // an einer Zeichengrenze kürzen
        size_t cut = max_chars;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out = out.substr(0, cut) + " …";
    }
    return out;
}

static std::string BookTitle(const std::vector<BookInfo>& books, const std::string& id) {
    for (const auto& b : books) if (b.id == id) return b.title;
    return {};
}

void Ui::Impl::MarkReaderPage() {
    if (reader_kind != ReaderKind::Book || reader_msg.empty()) return;
    std::string text = ReaderPageText(600);
    if (text.empty()) return;
    int page = list.Page();
    std::string title = BookTitle(app.books(), reader_msg);
    // lokal: „Kapitel:Seite<TAB>Auszug“ je Zeile, neueste zuerst, höchstens 30
    // Auszug: erster richtiger Absatz (keine Überschrift), sonst der Anfang
    std::string excerpt = text.substr(0, text.find("\n"));
    for (size_t a = 0; a < text.size();) {
        size_t e = text.find("\n\n", a);
        std::string para = text.substr(a, e == std::string::npos ? std::string::npos : e - a);
        if (para.size() >= 40) { excerpt = para; break; }
        if (e == std::string::npos) break;
        a = e + 2;
    }
    for (char& ch : excerpt) if (ch == '\n') ch = ' ';
    if (excerpt.size() > 160) {
        size_t cut = 160;
        while (cut > 0 && (static_cast<unsigned char>(excerpt[cut]) & 0xC0) == 0x80) --cut;
        excerpt = excerpt.substr(0, cut) + " …";
    }
    for (char& ch : excerpt) if (ch == '\t') ch = ' ';
    Storage& st = app.platform().storage;
    std::string marks = std::to_string(reader_chapter) + ":" + std::to_string(page) + "\t" + excerpt + "\n" +
                        st.Get("marks:" + reader_msg, "");
    size_t lines = 0, pos = 0;
    while (pos < marks.size() && lines < 30) { pos = marks.find('\n', pos); if (pos == std::string::npos) break; ++pos; ++lines; }
    st.Set("marks:" + reader_msg, marks.substr(0, pos == std::string::npos ? marks.size() : pos));
    // als Notiz in OpenWebUI (ohne Netz wartet sie in der Notiz-Warteschlange)
    char where[96];
    std::snprintf(where, sizeof where, Tr(StrId::BookMarkWhere), reader_chapter + 1, page);
    std::string quoted;
    size_t a = 0;
    while (a <= text.size()) {
        size_t e = text.find('\n', a);
        quoted += "> " + text.substr(a, e == std::string::npos ? std::string::npos : e - a) + "\n";
        if (e == std::string::npos) break;
        a = e + 1;
    }
    app.SaveNote({}, title + " – " + where, quoted + "\n— " + title + ", " + where);
    ShowToast(Tr(StrId::BookMarked));
}

void Ui::Impl::AskAboutReaderPage() {
    if (reader_kind != ReaderKind::Book) return;
    std::string text = ReaderPageText(1500);
    if (text.empty()) return;
    char head[256];
    std::snprintf(head, sizeof head, Tr(StrId::BookAskPrompt), BookTitle(app.books(), reader_msg).c_str(),
                  reader_chapter + 1);
    std::string quoted;
    size_t a = 0;
    while (a <= text.size()) {
        size_t e = text.find('\n', a);
        quoted += "> " + text.substr(a, e == std::string::npos ? std::string::npos : e - a) + "\n";
        if (e == std::string::npos) break;
        a = e + 1;
    }
    book_ask_context = std::string(head) + "\n\n" + quoted + "\n";
    SaveBookmark();
    kb_workshop = 5;
    screen = Screen::Keyboard;
    Build();
}

// erster Block, der auf dieser Seite beginnt; ragt nur einer von der Vorseite herein, dieser
size_t Ui::Impl::ReaderFirstBlock() {
    if (!reader_col || !list.obj) return 0;
    lv_obj_update_layout(list.obj);
    lv_area_t area;
    lv_obj_get_content_coords(list.obj, &area);
    uint32_t n = lv_obj_get_child_count(reader_col);
    size_t first = 0;
    bool overlap_found = false;
    for (uint32_t i = 0; i < n; ++i) {
        lv_area_t c;
        lv_obj_get_coords(lv_obj_get_child(reader_col, i), &c);
        if (c.y1 >= area.y1 - 2 && c.y1 < area.y2) { first = i; overlap_found = true; break; }
        if (c.y2 > area.y1 && !overlap_found) { first = i; overlap_found = true; }
    }
    return first;
}

bool Ui::Impl::ListeningHere() const {
    return reader_kind == ReaderKind::Book && app.audiobook().active && app.audiobook().book_id == reader_msg;
}

void Ui::Impl::ReaderReadAloud() {
    std::string src = ReaderText();
    if (src.empty() || !reader_col || !list.obj) return;
    if (reader_kind == ReaderKind::Book) {  // Hörbuch: liest ab hier weiter, Kapitel für Kapitel
        if (ListeningHere()) app.StopBook();
        else app.ReadBook(reader_msg, reader_chapter, static_cast<int>(ReaderFirstBlock()));
    } else if (app.reading_aloud()) {
        app.Cancel();
    } else {
        std::string text = SpeakableText(ParseMarkdownBlocks(src), ReaderFirstBlock());
        if (!text.empty()) app.ReadAloud(text);
    }
    if (reader_bar) lv_obj_add_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
    UpdateReaderSpeak();
    hint = RefreshMode::Fast;
}

void Ui::Impl::UpdateReaderSpeak() {
    if (reader_head) lv_label_set_text(reader_head, ReaderHeadText().c_str());
    if (reader_timer) {
        lv_obj_t* tl = lv_obj_get_child(reader_timer, 0);
        if (tl) lv_label_set_text(tl, TimerText().c_str());
    }
    if (!reader_speak) return;
    bool book = reader_kind == ReaderKind::Book;
    bool on = book ? ListeningHere() : app.reading_aloud();
    lv_obj_t* lbl = lv_obj_get_child(reader_speak, 0);
    if (lbl) lv_label_set_text(lbl, Tr(on ? StrId::StopReading : book ? StrId::BookListen : StrId::ReadFromHere));
}

void Ui::Impl::BuildReader() {
    std::string text = ReaderText();
    bool loading = text.empty() && ((reader_kind == ReaderKind::Book && app.chapter().loading) ||
                                    (reader_kind == ReaderKind::Note && app.note_loading()));
    // Kopfzeile: Titel · Seite
    lv_obj_t* top = Box(root);
    lv_obj_set_size(top, kW, kTopH);
    lv_obj_set_style_pad_hor(top, kPadX, 0);
    lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(top, 1, 0);
    lv_obj_set_style_border_color(top, Line(), 0);
    std::string head = ReaderTitle();
    if (reader_kind == ReaderKind::Book) {
        int chapters = 0;
        for (const auto& b : app.books()) if (b.id == reader_msg) chapters = int(b.chapters.size());
        char buf[64];
        std::snprintf(buf, sizeof buf, Tr(StrId::BookChapter), reader_chapter + 1, chapters);
        head = head.empty() ? std::string(buf) : head + "  ·  " + buf;
    }
    if (head.empty() && !loading) head = Tr(StrId::SourcesGone);
    reader_head_base = head;
    lv_obj_t* title = Label(top, ReaderHeadText(), F().small_b, Muted());
    reader_head = title;
    lv_obj_set_size(title, kW - 2 * kPadX - 130, lv_font_get_line_height(F().small_b));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);
    page_label = Label(top, "", F().small_b, Muted());
    lv_obj_align(page_label, LV_ALIGN_RIGHT_MID, 0, 0);

    // Text über die ganze Fläche
    list.obj = Box(root);
    lv_obj_set_pos(list.obj, 0, kTopH);
    lv_obj_set_size(list.obj, kW, kH - kTopH);
    lv_obj_set_style_pad_hor(list.obj, kPadX, 0);
    lv_obj_set_style_pad_top(list.obj, 24, 0);
    lv_obj_set_style_pad_bottom(list.obj, 24, 0);
    lv_obj_add_flag(list.obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list.obj, LV_DIR_NONE);
    lv_obj_set_scrollbar_mode(list.obj, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(list.obj, LV_OBJ_FLAG_CLICKABLE);
    reader_col = nullptr;
    if (loading) {
        lv_obj_t* l = Label(list.obj, Tr(reader_kind == ReaderKind::Book ? StrId::BookLoading : StrId::Loading),
                            F().body, Muted());
        lv_obj_set_style_pad_top(l, 40, 0);
    } else if (!text.empty() && ReaderPageView()) {
        // Seitenansicht: das Kapitel ist eine Liste von Seitenbildern, eines füllt die Fläche
        reader_pages.clear();
        for (const MdBlock& b : ParseMarkdownBlocks(text))
            if (b.type == MdBlockType::Image && !b.code.empty()) reader_pages.push_back(b.code);
        int n = static_cast<int>(reader_pages.size());
        if (reader_jump) {  // gemerkte Seite bzw. letzte (beim Zurückblättern ins vorige Kapitel)
            if (reader_toast && reader_jump > 1 && reader_jump <= n) {
                char buf[64];
                std::snprintf(buf, sizeof buf, Tr(StrId::ReaderResumed), reader_jump);
                ShowToast(buf);
            }
            reader_page = reader_jump < 0 ? n - 1 : reader_jump - 1;
            reader_jump = 0;
            reader_toast = false;
        }
        if (reader_page >= n) reader_page = n - 1;
        if (reader_page < 0) reader_page = 0;
        lv_obj_set_style_pad_all(list.obj, 0, 0);
        reader_col = Box(list.obj);
        lv_obj_set_size(reader_col, kW, kH - kTopH);
        if (n > 0) {
            const std::string& url = reader_pages[reader_page];
            app.LoadImageNow(url);  // auch im Datensparmodus: ohne Bild keine Seite
            AddImage(reader_col, url, "", kW, kH - kTopH, false, false);
            if (reader_page + 1 < n) app.RequestImage(reader_pages[reader_page + 1]);  // nächste Seite vorladen
        }
    } else if (!text.empty()) {
        reader_col = RenderMarkdown(list.obj, text,
                                    [this](lv_obj_t* h, const std::string& u, const std::string& a) { AddImage(h, u, a); });
        PassClicks(reader_col);
    }
    // Wischen: hoch/links = weiter, runter/rechts = zurück
    OnEvent(list.obj, LV_EVENT_GESTURE, [this](lv_event_t*) {
        lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
        if (d == LV_DIR_TOP || d == LV_DIR_LEFT) ReaderTurn(true);
        else if (d == LV_DIR_BOTTOM || d == LV_DIR_RIGHT) ReaderTurn(false);
    });
    // Lange auf ein Wort drücken: nachschlagen (Wörterbuch); das Loslassen danach blättert nicht
    OnEvent(list.obj, LV_EVENT_PRESSED, [this](lv_event_t*) { reader_long = false; });
    OnEvent(list.obj, LV_EVENT_LONG_PRESSED, [this](lv_event_t*) { reader_long = ReaderLongPress(); });
    // Antippen: linkes Drittel zurück, rechtes weiter, Mitte zeigt die Leiste
    OnClick(list.obj, [this] {
        if (reader_long) { reader_long = false; return; }
        if (app.lookup().open) { app.CloseLookup(); return; }  // Tipp neben das Fenster schließt es
        lv_point_t pt{};
        if (lv_indev_t* in = lv_indev_active()) lv_indev_get_point(in, &pt);
        if (pt.x < kW / 3) { ReaderTurn(false); return; }
        if (pt.x > kW * 2 / 3) { ReaderTurn(true); return; }
        if (!reader_bar) return;
        UpdateReaderSpeak();
        if (lv_obj_has_flag(reader_bar, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
        hint = RefreshMode::Fast;
    });

    // Leiste (versteckt): Schrift − / + · Vorlesen · Schließen
    reader_bar = Box(root);
    lv_obj_set_size(reader_bar, kW, kBarH);
    lv_obj_set_pos(reader_bar, 0, kH - kBarH);
    lv_obj_set_style_bg_opa(reader_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(reader_bar, Paper(), 0);
    lv_obj_set_style_border_side(reader_bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(reader_bar, 2, 0);
    lv_obj_set_style_border_color(reader_bar, Ink(), 0);
    lv_obj_set_style_pad_hor(reader_bar, 16, 0);
    SetFlexRow(reader_bar, 10);
    lv_obj_set_flex_align(reader_bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    auto font_btn = [this](const char* txt, int delta) {
        lv_obj_t* b = Button(reader_bar, txt, false, 84, 72);
        bool can = delta < 0 ? ds.font > 0 : ds.font < 2;
        if (!can) lv_obj_add_state(b, LV_STATE_DISABLED);
        OnClick(b, [this, delta] {
            int nf = ds.font + delta;
            if (nf < 0 || nf > 2 || !list.obj) return;
            // Lesestelle als Anteil merken, nach dem Umbruch dorthin
            int total = list.Total();
            double frac = total > 0 ? double(lv_obj_get_scroll_y(list.obj)) / total : 0;
            ds.font = nf;
            SetFontScale(nf);
            SaveSettings();
            Build();
            lv_obj_update_layout(list.obj);
            int y = int(frac * list.Total());
            int step = list.Step();
            list.ScrollTo(step > 0 ? (y / step) * step : 0);
            UpdatePage();
            if (reader_bar) lv_obj_remove_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
        });
    };
    bool book_text = reader_kind == ReaderKind::Book && !ReaderPageView();
    reader_speak = reader_timer = nullptr;
    if (!ReaderPageView()) {  // Seitenbilder: keine Schriftgröße, nichts vorzulesen
        font_btn("A−", -1);
        font_btn("A+", +1);
        if (!book_text) {  // Bücher: Vorlesen und Timer in der dritten Zeile
            lv_obj_t* speak = Button(reader_bar, Tr(app.reading_aloud() ? StrId::StopReading : StrId::ReadFromHere),
                                     app.reading_aloud(), 290, 72);
            reader_speak = speak;
            OnClick(speak, [this] { ReaderReadAloud(); });
        }
    }
    lv_obj_t* close = Button(reader_bar, Tr(StrId::Close), true, 160, 72);
    OnClick(close, [this] { CloseReader(); });
    lv_obj_add_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
    // Zweite Zeile je nach Quelle: Inhalt (Buch), Bearbeiten (Notiz) bzw. Weiter/Antworten (Mitteilung)
    const InboxItem* inbox_item = reader_kind == ReaderKind::Inbox ? app.inbox_item(reader_msg) : nullptr;
    bool second_row = reader_kind == ReaderKind::Note || reader_kind == ReaderKind::Book ||
                      (inbox_item && (!inbox_item->chat_id.empty() || inbox_item->CanReply()));
    if (second_row) {
        int rows = book_text ? 3 : 2;
        lv_obj_set_size(reader_bar, kW, kBarH * rows - 20 * (rows - 1));
        lv_obj_set_pos(reader_bar, 0, kH - (kBarH * rows - 20 * (rows - 1)));
        lv_obj_set_flex_flow(reader_bar, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(reader_bar, 12, 0);
        lv_obj_set_style_pad_ver(reader_bar, 12, 0);
        if (reader_kind == ReaderKind::Book) {
            lv_obj_t* toc = Button(reader_bar, Tr(StrId::Contents), false, 220, 72);
            OnClick(toc, [this] {
                SaveBookmark();
                lib_toc = reader_msg;
                reader_msg.clear();
                screen = Screen::Library;
                Build();
            });
            if (!ReaderPageView()) {  // Text: Stelle merken, Frage zur Seite
                lv_obj_t* mk = Button(reader_bar, Tr(StrId::BookMark), false, 170, 72);
                OnClick(mk, [this] {
                    MarkReaderPage();
                    if (reader_bar) lv_obj_add_flag(reader_bar, LV_OBJ_FLAG_HIDDEN);
                });
                lv_obj_t* ask = Button(reader_bar, Tr(StrId::BookAsk), false, 170, 72);
                OnClick(ask, [this] { AskAboutReaderPage(); });
                // Hörbuch: ab dieser Seite vorlesen, Schlaf-Timer (aus → 15 → 30 → 60 Min. → Kapitelende)
                bool on = ListeningHere();
                reader_speak = Button(reader_bar, Tr(on ? StrId::StopReading : StrId::BookListen), !on, 300, 72);
                OnClick(reader_speak, [this] { ReaderReadAloud(); });
                reader_timer = Button(reader_bar, TimerText(), false, 300, 72);
                OnClick(reader_timer, [this] {
                    static const int kSteps[] = {0, 15, 30, 60, -1};
                    int cur = app.audiobook().timer_min, next = 0;
                    for (size_t i = 0; i < 5; ++i)
                        if (kSteps[i] == cur) next = kSteps[(i + 1) % 5];
                    app.SetBookTimer(next);
                    UpdateReaderSpeak();
                    hint = RefreshMode::Fast;
                });
            }
        } else if (inbox_item) {
            if (!inbox_item->chat_id.empty()) {  // Automation: im Chat weiterfragen
                lv_obj_t* go = Button(reader_bar, Tr(StrId::InboxOpenChat), false, 300, 72);
                std::string chat = inbox_item->chat_id;
                OnClick(go, [this, chat] {
                    reader_msg.clear();
                    app.OpenChat(chat);
                    screen = Screen::Conversation;
                    Build();
                });
            }
            if (inbox_item->CanReply()) {  // Kanal: antworten (Tastatur, Sprechtaste diktiert)
                lv_obj_t* re = Button(reader_bar, Tr(StrId::InboxReply), false, 260, 72);
                std::string id = inbox_item->id;
                OnClick(re, [this, id] { ReplyToInbox(id); });
            }
        } else {
            lv_obj_t* ed = Button(reader_bar, Tr(StrId::NoteEdit), false, 220, 72);
            OnClick(ed, [this] {
                const auto& n = app.open_note();
                if (!n) return;
                SaveBookmark();
                EditNote(n->id, n->md);
            });
            lv_obj_t* ds = Button(reader_bar, Tr(StrId::NoteDiscuss), false, 380, 72);
            OnClick(ds, [this] {
                const auto& n = app.open_note();
                if (!n) return;
                std::string md = n->md;
                reader_msg.clear();
                screen = Screen::Conversation;
                app.DiscussNote(md);
                Build();
            });
        }
    }

    lv_obj_update_layout(list.obj);
    UpdatePage();
    ApplyReaderJump();
}

std::string Ui::Impl::TimerText() const {
    int t = app.audiobook().timer_min;
    std::string v;
    if (t == 0) v = Tr(StrId::TimerOff);
    else if (t < 0) v = Tr(StrId::TimerChapter);
    else {
        char buf[32];
        std::snprintf(buf, sizeof buf, Tr(StrId::TimerMin), t);
        v = buf;
    }
    return std::string(Tr(StrId::BookTimer)) + ": " + v;
}

std::string Ui::Impl::ReaderHeadText() const {
    if (!ListeningHere()) return reader_head_base;
    char buf[64];
    int left = app.book_minutes_left();
    if (left >= 0) std::snprintf(buf, sizeof buf, Tr(StrId::ListeningLeft), left);
    else std::snprintf(buf, sizeof buf, "%s", Tr(app.audiobook().timer_min < 0 ? StrId::ListeningChapter : StrId::ListeningOn));
    return buf;
}

// Hörbuch: Reader folgt der vorgelesenen Stelle (Kapitel wechseln, auf die Seite des Blocks blättern)
void Ui::Impl::AudiobookChanged(uint32_t dirty) {
    if (!(dirty & (kDirtyAudiobook | kDirtyState)) || screen != Screen::Reader) return;
    const AppController::Audiobook& ab = app.audiobook();
    if (reader_kind == ReaderKind::Book && ab.active && ab.book_id == reader_msg) {
        if (ab.chapter != reader_chapter) {  // nächstes Kapitel: dorthin wechseln
            reader_chapter = ab.chapter;
            reader_jump = 0;
            Build();
            return;
        }
        if (reader_col && list.obj && !ReaderPageView() && ab.block >= 0 &&
            ab.block < static_cast<int>(lv_obj_get_child_count(reader_col))) {
            lv_obj_update_layout(list.obj);
            lv_area_t area, c;
            lv_obj_get_content_coords(list.obj, &area);
            lv_obj_get_coords(lv_obj_get_child(reader_col, ab.block), &c);
            int y = c.y1 - area.y1 + lv_obj_get_scroll_y(list.obj);
            int step = list.Step();
            int target = step > 0 ? (y / step) * step : 0;
            if (c.y1 < area.y1 || c.y1 >= area.y2) {  // Block beginnt nicht auf dieser Seite
                list.ScrollTo(target);
                UpdatePage();
                SaveBookmark();
                hint = RefreshMode::Quality;
            }
        }
    }
    UpdateReaderSpeak();
}

}  // namespace owui::ui

