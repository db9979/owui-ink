// SPDX-License-Identifier: MIT
// Notizen (OpenWebUI Notes), Bücher (EPUB aus dem Hub) und das Foto vom Handy.
#include <cstdio>
#include <cstdlib>

#include "ui_impl.h"

namespace owui::ui {
namespace {

// Erste Textzeile, die nicht der Titel ist (Vorschau in der Liste)
std::string Preview(const NoteSummary& n) {
    std::string_view md = n.md;
    size_t a = 0;
    while (a < md.size()) {
        size_t e = md.find('\n', a);
        if (e == std::string_view::npos) e = md.size();
        std::string_view line = md.substr(a, e - a);
        while (!line.empty() && (line.front() == '#' || line.front() == '-' || line.front() == '*' || line.front() == ' '))
            line.remove_prefix(1);
        if (!line.empty() && line != n.title) return std::string(line);
        a = e + 1;
    }
    return {};
}

}  // namespace

// ---------------------------------------------------------------- Notizen

void Ui::Impl::OpenNotes() {
    note_menu_id.clear();
    note_delete_armed = false;
    app.LoadNotes();
    screen = Screen::Notes;
    Build();
}

void Ui::Impl::RebuildNotes() {
    int page = list.obj ? list.Page() : 1;
    soft_build = true;
    Build();
    soft_build = false;
    hint = RefreshMode::Fast;
    if (list.obj && page > 1) {
        lv_obj_update_layout(list.obj);
        list.ScrollTo((page - 1) * list.Step());
    }
}

void Ui::Impl::EditNote(const std::string& id, const std::string& text) {
    note_edit_id = id;
    note_draft = text;
    if (!note_draft.empty() && note_draft.back() != '\n') note_draft += '\n';
    screen = Screen::NoteEdit;
    Build();
}

void Ui::Impl::BuildNotes() {
    BuildStatusBar(root);
    lv_obj_t* head = Header(root, Tr(StrId::Notes));
    lv_obj_t* find = Button(head, Tr(StrId::Search), false, 170, 60);
    lv_obj_align(find, LV_ALIGN_RIGHT_MID, -186, 0);
    OnClick(find, [this] {
        kb_note_search = true;
        screen = Screen::Keyboard;
        Build();
    });
    list.obj = ListBox(root, kStatusH + 96);

    const std::string& query = app.note_query();
    if (query.empty()) {
        lv_obj_t* nw = Row(list.obj);
        lv_obj_t* plus = Label(nw, "+  " + std::string(Tr(StrId::NewNote)), F().body_b, Ink());
        lv_obj_align(plus, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(nw, [this] { EditNote({}, {}); });
    } else {
        lv_obj_t* r = Row(list.obj);
        char buf[300];
        std::snprintf(buf, sizeof buf, Tr(StrId::SearchFor), query.c_str());
        lv_obj_t* t = Label(r, buf, F().body_b, Ink());
        lv_obj_set_size(t, kW - 2 * kPadX - 230, 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* x = Button(r, Tr(StrId::Notes), false, 210, 60);
        lv_obj_align(x, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(x, [this] {
            note_menu_id.clear();
            app.SearchNotes("");
            Build();
        });
    }
    if (size_t q = app.notes_queued()) {
        char buf[96];
        std::snprintf(buf, sizeof buf, Tr(StrId::NotesQueuedCount), int(q));
        lv_obj_t* l = Label(list.obj, buf, F().small_b, Muted());
        lv_obj_set_style_pad_ver(l, 12, 0);
    }

    int64_t now = app.unix_now();
    for (const auto& n : app.notes()) {
        lv_obj_t* r = Row(list.obj);
        bool open_menu = n.id == note_menu_id;
        int text_w = kW - 2 * kPadX - 96;
        lv_obj_t* t = Label(r, n.title.empty() ? "…" : n.title, F().body_b, Ink());
        lv_obj_set_size(t, text_w, 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        std::string pv = Preview(n);
        int y = 40;
        if (!pv.empty()) {
            lv_obj_t* p = Label(r, pv, F().small, Ink());
            lv_obj_set_size(p, text_w, 30);
            lv_label_set_long_mode(p, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(p, 0, y);
            y += 34;
        }
        std::string date = ChatDate(n.updated_at, now);
        if (n.pinned) date += " · " + std::string(Tr(StrId::PinnedChats));
        lv_obj_t* d = Label(r, date, F().small, Muted());
        lv_obj_set_pos(d, 0, y);
        std::string id = n.id;
        lv_obj_t* more = Button(r, "…", open_menu, 80, 60);
        lv_obj_align(more, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(more, [this, id] {
            note_menu_id = note_menu_id == id ? std::string() : id;
            note_delete_armed = false;
            RebuildNotes();
        });
        OnClick(r, [this, id] {
            note_menu_id.clear();
            OpenNoteReader(id);
        });
        if (open_menu) {
            lv_obj_t* acts = Row(list.obj);
            SetFlexRow(acts, 12);
            lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_style_pad_row(acts, 12, 0);
            std::string md = n.md;
            lv_obj_t* ed = Button(acts, Tr(StrId::NoteEdit), false, 200, 64);
            OnClick(ed, [this, id] {
                note_menu_id.clear();
                app.OpenNote(id);  // vollständigen Text laden; bis dahin die gekürzte Fassung
                const auto& on = app.open_note();
                EditNote(id, on ? on->md : std::string());
            });
            lv_obj_t* pin = Button(acts, Tr(n.pinned ? StrId::Unpin : StrId::Pin), false, 180, 64);
            OnClick(pin, [this, id] {
                note_menu_id.clear();
                app.TogglePinNote(id);
                RebuildNotes();
            });
            lv_obj_t* del = Button(acts, Tr(note_delete_armed ? StrId::DeleteConfirm : StrId::Delete),
                                   note_delete_armed, 228, 64);
            OnClick(del, [this, id] {
                if (!note_delete_armed) {
                    note_delete_armed = true;
                    RebuildNotes();
                    return;
                }
                note_menu_id.clear();
                note_delete_armed = false;
                app.DeleteNote(id);
                RebuildNotes();
            });
            lv_obj_t* ds = Button(acts, Tr(StrId::NoteDiscuss), false, 380, 64);
            OnClick(ds, [this, id] {
                note_menu_id.clear();
                app.OpenNote(id);
                const auto& on = app.open_note();
                if (!on) return;
                std::string text = on->md;
                screen = Screen::Conversation;
                app.DiscussNote(text);
                Build();
            });
            lv_obj_t* cancel = Button(acts, Tr(StrId::Cancel), false, 188, 64);
            OnClick(cancel, [this] {
                note_menu_id.clear();
                note_delete_armed = false;
                RebuildNotes();
            });
        }
    }
    if (app.notes_loading() && app.notes().empty()) {
        lv_obj_t* l = Label(list.obj, Tr(StrId::Loading), F().body, Muted());
        lv_obj_set_style_pad_top(l, 24, 0);
    } else if (app.notes().empty()) {
        lv_obj_t* l = Label(list.obj, Tr(query.empty() ? StrId::NotesEmpty : StrId::NothingFound), F().body, Muted());
        lv_obj_set_width(l, kW - 2 * kPadX);
        lv_obj_set_style_pad_top(l, 24, 0);
    }
}

// ---------------------------------------------------------------- Bücher

void Ui::Impl::OpenLibrary() {
    lib_toc.clear();
    lib_dir.clear();
    app.LoadBooks();
    screen = Screen::Library;
    Build();
}

void Ui::Impl::BuildLibrary() {
    BuildStatusBar(root);
    const BookInfo* toc = nullptr;
    for (const auto& b : app.books()) if (b.id == lib_toc) toc = &b;
    if (!toc) lib_toc.clear();
    const LibraryLevel level = ListLibrary(app.books(), app.book_folders(), lib_dir);
    if (!toc && !lib_dir.empty() && level.folders.empty() && level.books.empty() && !app.books_loading()) {
        lib_dir.clear();  // Ordner gibt es nicht mehr (im Hub verschoben oder gelöscht)
        BuildLibrary();
        return;
    }
    std::string head = toc ? toc->title : lib_dir.empty() ? std::string(Tr(StrId::Library))
                                                          : lib_dir.substr(lib_dir.rfind('/') + 1);
    Header(root, head);
    list.obj = ListBox(root, kStatusH + 96);
    Storage& st = app.platform().storage;

    if (toc) {  // Inhaltsverzeichnis
        std::string saved = st.Get("book:" + toc->id, "");
        int cur = saved.empty() ? -1 : std::atoi(saved.c_str());
        // Offline: ganzes Buch auf das Gerät laden (Fortschritt), oder Hinweis, dass es schon da ist
        const auto& dl = app.book_download();
        int have = app.offline_chapters(*toc), total = int(toc->chapters.size());
        if (dl.active && dl.book_id == toc->id) {
            char buf[96];
            std::snprintf(buf, sizeof buf, Tr(StrId::BookDownloading), dl.done, dl.total);
            lv_obj_t* l = Label(list.obj, buf, F().body, Muted());
            lv_obj_set_style_pad_ver(l, 14, 0);
        } else if (total > 0 && have >= total) {
            lv_obj_t* l = Label(list.obj, Tr(StrId::BookDownloaded), F().body, Muted());
            lv_obj_set_style_pad_ver(l, 14, 0);
        } else if (total > 0 && app.has_hub()) {
            lv_obj_t* r = Row(list.obj);
            lv_obj_t* b = Button(r, Tr(StrId::BookDownload), false, kW - 2 * kPadX, 60);
            lv_obj_align(b, LV_ALIGN_LEFT_MID, 0, 0);
            std::string id = toc->id;
            OnClick(b, [this, id] { app.DownloadBook(id); });
        }
        Section(list.obj, Tr(StrId::Contents));
        for (size_t i = 0; i < toc->chapters.size(); ++i) {
            lv_obj_t* r = Row(list.obj);
            std::string name = toc->chapters[i].empty() ? std::to_string(i + 1) : toc->chapters[i];
            lv_obj_t* t = Label(r, name, int(i) == cur ? F().body_b : F().body, Ink());
            lv_obj_set_size(t, kW - 2 * kPadX - 60, 34);
            lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
            if (int(i) == cur) {
                lv_obj_t* mark = Label(r, "●", F().body_b, Ink());
                lv_obj_align(mark, LV_ALIGN_RIGHT_MID, 0, 0);
            }
            std::string id = toc->id;
            int ch = int(i);
            OnClick(r, [this, id, ch] {
                lib_toc.clear();
                OpenBook(id, ch);
            });
        }
        // Markierungen („Merken“ im Lesemodus): Auszug, Kapitel und Seite; antippen springt hin
        std::string marks = st.Get("marks:" + toc->id, "");
        if (!marks.empty()) {
            Section(list.obj, Tr(StrId::BookMarks));
            size_t a = 0;
            while (a < marks.size()) {
                size_t e = marks.find('\n', a);
                std::string line = marks.substr(a, e == std::string::npos ? std::string::npos : e - a);
                a = e == std::string::npos ? marks.size() : e + 1;
                size_t tab = line.find('\t');
                if (tab == std::string::npos) continue;
                int ch = std::atoi(line.c_str());
                size_t colon = line.find(':');
                int page = colon != std::string::npos && colon < tab ? std::atoi(line.c_str() + colon + 1) : 1;
                lv_obj_t* r = Row(list.obj);
                lv_obj_set_height(r, LV_SIZE_CONTENT);
                SetFlexCol(r, 2);
                lv_obj_set_style_pad_ver(r, 10, 0);
                lv_obj_t* t = Label(r, line.substr(tab + 1), F().body, Ink());
                lv_obj_set_size(t, kW - 2 * kPadX, lv_font_get_line_height(F().body));
                lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
                char where[96];
                std::snprintf(where, sizeof where, Tr(StrId::BookMarkWhere), ch + 1, page);
                Label(r, where, F().small, Muted());
                std::string id = toc->id;
                OnClick(r, [this, id, ch, page] {
                    lib_toc.clear();
                    OpenBook(id, ch, page);
                });
            }
        }
        return;
    }

    for (const auto& f : level.folders) {  // Ordner zuerst, schwarz hinterlegtes Symbol
        lv_obj_t* r = Row(list.obj);
        lv_obj_t* icon = Box(r);
        lv_obj_set_size(icon, 44, 34);
        lv_obj_set_style_bg_color(icon, Ink(), 0);
        lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(icon, 6, 0);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 0, 4);
        lv_obj_t* tab = Box(r);  // Reiter oben links: liest sich als Ordner
        lv_obj_set_size(tab, 20, 10);
        lv_obj_set_style_bg_color(tab, Ink(), 0);
        lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(tab, 3, 0);
        lv_obj_align(tab, LV_ALIGN_LEFT_MID, 0, -16);
        lv_obj_t* t = Label(r, f.name, F().body_b, Ink());
        lv_obj_set_size(t, kW - 2 * kPadX - 130, 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(t, 62, 0);
        char buf[48];
        if (f.books == 1) std::snprintf(buf, sizeof buf, "%s", Tr(StrId::LibFolderBook));
        else std::snprintf(buf, sizeof buf, Tr(StrId::LibFolderBooks), f.books);
        lv_obj_t* s = Label(r, buf, F().small, Muted());
        lv_obj_set_pos(s, 62, 40);
        lv_obj_t* chev = Label(r, "›", F().h2, Ink());
        lv_obj_align(chev, LV_ALIGN_RIGHT_MID, -8, 0);
        std::string path = f.path;
        OnClick(r, [this, path] {
            lib_dir = path;
            Build();
        });
    }
    for (size_t bi : level.books) {
        const BookInfo& b = app.books()[bi];
        lv_obj_t* r = Row(list.obj);
        lv_obj_t* t = Label(r, b.title.empty() ? b.id : b.title, F().body_b, Ink());
        lv_obj_set_size(t, kW - 2 * kPadX - 166, 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        std::string sub = b.author;
        std::string saved = st.Get("book:" + b.id, "");
        if (!saved.empty()) {
            char buf[64];
            std::snprintf(buf, sizeof buf, Tr(StrId::BookChapter), std::atoi(saved.c_str()) + 1, int(b.chapters.size()));
            sub += (sub.empty() ? "" : "  ·  ") + std::string(buf);
        }
        if (int have = app.offline_chapters(b); have > 0) {  // ohne Netz lesbar
            char buf[48];
            if (have >= int(b.chapters.size())) std::snprintf(buf, sizeof buf, "%s", Tr(StrId::BookOffline));
            else std::snprintf(buf, sizeof buf, Tr(StrId::BookOfflinePart), have, int(b.chapters.size()));
            sub += (sub.empty() ? "" : "  ·  ") + std::string(buf);
        }
        lv_obj_t* s = Label(r, sub, F().small, Muted());
        lv_obj_set_size(s, kW - 2 * kPadX - 166, 30);
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(s, 0, 40);
        std::string id = b.id;
        lv_obj_t* more = Button(r, Tr(StrId::Contents), false, 150, 60);
        lv_obj_align(more, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(more, [this, id] {
            lib_toc = id;
            RebuildNotes();  // gleicher Neuaufbau mit Seitenerhalt
        });
        OnClick(r, [this, id] { OpenBook(id); });
    }
    if (app.books_loading() && app.books().empty()) {
        lv_obj_t* l = Label(list.obj, Tr(StrId::Loading), F().body, Muted());
        lv_obj_set_style_pad_top(l, 24, 0);
    } else if (app.books().empty()) {
        lv_obj_t* l = Label(list.obj, Tr(app.has_hub() ? StrId::LibraryEmpty : StrId::BooksMissing), F().body, Muted());
        lv_obj_set_width(l, kW - 2 * kPadX);
        lv_obj_set_style_pad_top(l, 24, 0);
    }
}

// ---------------------------------------------------------------- Foto vom Handy

void Ui::Impl::PhotoStrip(lv_obj_t* parent, int w, int h) {
    const auto& p = app.photo();
    if (!p) return;
    lv_obj_t* box = Box(parent);
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, Ink(), 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_t* img = Box(box);
    lv_obj_set_size(img, h - 20, h - 20);
    lv_obj_align(img, LV_ALIGN_LEFT_MID, 0, 0);
    AddImage(img, p->preview, {}, h - 20, h - 20);
    lv_obj_t* l = Label(box, Tr(StrId::PhotoReady), F().small_b, Ink());
    lv_obj_set_width(l, w - h - 20);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, h, 4);
    lv_obj_t* x = Button(box, Tr(StrId::PhotoRemove), false, 250, 56);
    lv_obj_align(x, LV_ALIGN_BOTTOM_LEFT, h, 0);
    OnClick(x, [this] { app.DropPhoto(); });
}

}  // namespace owui::ui
