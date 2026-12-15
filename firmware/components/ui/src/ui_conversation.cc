// SPDX-License-Identifier: MIT
#include "owui/markdown_blocks.h"
#include <algorithm>
#include <cstdio>

#include "ui_impl.h"

namespace owui::ui {
namespace {

// Feste Span-Stile (Spangroups übernehmen die Werte)
struct SpanStyles {
    lv_style_t body, bold, code, muted, heading1, heading2, small, small_b, small_muted;
    SpanStyles() {
        auto init = [](lv_style_t& s, const lv_font_t* f, lv_color_t c) {
            lv_style_init(&s);
            lv_style_set_text_font(&s, f);
            lv_style_set_text_color(&s, c);
        };
        init(body, F().body, Text());
        init(bold, F().body_b, Ink());
        init(code, F().body_b, Muted());
        init(muted, F().body, Muted());
        init(heading1, F().h1, Ink());
        init(heading2, F().h2, Ink());
        init(small, F().small, Text());
        init(small_b, F().small_b, Ink());
        init(small_muted, F().small, Muted());
    }
};
const SpanStyles& S() {
    static SpanStyles s;
    return s;
}

lv_obj_t* Spans(lv_obj_t* parent, const std::vector<MdSpan>& spans, const lv_style_t* base) {
    lv_obj_t* sg = lv_spangroup_create(parent);
    lv_obj_set_width(sg, lv_pct(100));
    lv_obj_set_height(sg, LV_SIZE_CONTENT);
    lv_obj_set_style_text_line_space(sg, 8, 0);
    for (const auto& sp : spans) {
        lv_span_t* s = lv_spangroup_add_span(sg);
        lv_span_set_text(s, sp.text.c_str());
        const lv_style_t* st = base;
        if (base == &S().body) {
            if (sp.code) st = &S().code;
            else if (sp.bold) st = &S().bold;
        } else if (base == &S().small && (sp.code || sp.bold)) {
            st = &S().small_b;
        }
        lv_spangroup_set_span_style(sg, s, st);
    }
    lv_spangroup_refresh(sg);
    return sg;
}

std::string Host(const std::string& url) {
    size_t s = url.find("://");
    if (s == std::string::npos) return url;
    size_t e = url.find('/', s + 3);
    std::string h = url.substr(s + 3, e == std::string::npos ? std::string::npos : e - s - 3);
    if (h.rfind("www.", 0) == 0) h = h.substr(4);
    return h;
}

size_t Chars(const std::vector<MdSpan>& spans) {
    size_t n = 0;
    for (const auto& sp : spans)
        for (unsigned char c : sp.text) n += (c & 0xC0) != 0x80;
    return n;
}

bool EmptyCell(const std::vector<MdSpan>& cell) {
    std::string t;
    for (const auto& sp : cell) t += sp.text;
    return t.empty() || t == "-" || t == "–" || t == "—";
}

// Tabelle aus aufeinanderfolgenden TableRow-Blöcken. Je Block genau ein Kind in col (der Lesemodus ordnet
// Kinder und Blöcke einander zu). Bis 3 Spalten ein Raster, ab 4 Spalten je Zeile ein Block „Kopf: Wert“.
void RenderTable(lv_obj_t* col, const std::vector<MdBlock>& blocks, size_t from, size_t to) {
    size_t ncols = 0;
    for (size_t i = from; i < to; ++i) ncols = std::max(ncols, blocks[i].cells.size());
    const MdBlock* head = blocks[from].table_head ? &blocks[from] : nullptr;
    if (ncols <= 3) {
        // Spaltenbreiten im Verhältnis zur längsten Zelle, jede mindestens 22 %
        std::vector<double> w(ncols, 1.0);
        for (size_t i = from; i < to; ++i)
            for (size_t k = 0; k < blocks[i].cells.size(); ++k)
                w[k] = std::max(w[k], static_cast<double>(std::min<size_t>(Chars(blocks[i].cells[k]), 60)));
        double sum = 0;
        for (double x : w) sum += x;
        for (double& x : w) x = std::max(x / sum, 0.22);
        sum = 0;
        for (double x : w) sum += x;
        const lv_style_t* base = ncols >= 3 ? &S().small : &S().body;
        const lv_style_t* base_b = ncols >= 3 ? &S().small_b : &S().bold;
        for (size_t i = from; i < to; ++i) {
            const MdBlock& b = blocks[i];
            bool is_head = &b == head;
            lv_obj_t* row = Box(col);
            lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(row, 16, 0);
            lv_obj_set_style_pad_bottom(row, 10, 0);
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(row, is_head ? 2 : 1, 0);
            lv_obj_set_style_border_color(row, is_head ? Ink() : Line(), 0);
            for (size_t k = 0; k < ncols; ++k) {
                static const std::vector<MdSpan> kNone;
                const auto& cell = k < b.cells.size() ? b.cells[k] : kNone;
                lv_obj_t* sg = Spans(row, cell, is_head ? base_b : base);
                lv_obj_set_width(sg, 1);
                lv_obj_set_flex_grow(sg, static_cast<uint8_t>(std::max(1.0, 100.0 * w[k] / sum)));
            }
        }
        return;
    }
    for (size_t i = from; i < to; ++i) {
        const MdBlock& b = blocks[i];
        lv_obj_t* box = Box(col);
        lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
        if (&b == head) {  // Kopfzeile steckt in „Kopf: Wert“; eigenes (verborgenes) Kind für die Zuordnung
            lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        SetFlexCol(box, 4);
        lv_obj_set_style_pad_bottom(box, 10, 0);
        lv_obj_set_style_border_side(box, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, Line(), 0);
        if (!b.cells.empty()) Spans(box, b.cells[0], &S().bold);
        std::vector<MdSpan> rest;
        for (size_t k = 1; k < b.cells.size(); ++k) {
            if (EmptyCell(b.cells[k])) continue;
            if (!rest.empty()) rest.push_back({"  ·  ", false, false, false});
            if (head && k < head->cells.size() && !EmptyCell(head->cells[k])) {
                std::string h;
                for (const auto& sp : head->cells[k]) h += sp.text;
                rest.push_back({h + ": ", false, false, true});  // code-Markierung = Kopf (grau)
            }
            for (const auto& sp : b.cells[k]) rest.push_back(sp);
        }
        if (!rest.empty()) {
            lv_obj_t* sg = lv_spangroup_create(box);
            lv_obj_set_width(sg, lv_pct(100));
            lv_obj_set_height(sg, LV_SIZE_CONTENT);
            lv_obj_set_style_text_line_space(sg, 6, 0);
            for (const auto& sp : rest) {
                lv_span_t* s = lv_spangroup_add_span(sg);
                lv_span_set_text(s, sp.text.c_str());
                lv_spangroup_set_span_style(sg, s, sp.code ? &S().small_muted : sp.bold ? &S().small_b : &S().small);
            }
            lv_spangroup_refresh(sg);
        }
    }
}

}  // namespace

lv_obj_t* RenderMarkdown(lv_obj_t* parent, const std::string& md, const ImageHook& image) {
    lv_obj_t* col = Box(parent);
    lv_obj_set_size(col, lv_pct(100), LV_SIZE_CONTENT);
    SetFlexCol(col, 14);
    const std::vector<MdBlock> blocks = ParseMarkdownBlocks(md);
    for (size_t bi = 0; bi < blocks.size(); ++bi) {
        const MdBlock& b = blocks[bi];
        switch (b.type) {
            case MdBlockType::Paragraph:
                Spans(col, b.spans, &S().body);
                break;
            case MdBlockType::TableRow: {
                size_t end = bi + 1;
                while (end < blocks.size() && blocks[end].type == MdBlockType::TableRow && !blocks[end].table_head) ++end;
                RenderTable(col, blocks, bi, end);
                bi = end - 1;
                break;
            }
            case MdBlockType::Heading: {
                lv_obj_t* h = Spans(col, b.spans, b.level <= 1 ? &S().heading1 : b.level == 2 ? &S().heading2 : &S().bold);
                lv_obj_set_style_pad_top(h, 6, 0);
                break;
            }
            case MdBlockType::ListItem: {
                lv_obj_t* row = Box(col);
                lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
                lv_obj_set_style_pad_left(row, b.level * 28, 0);
                lv_obj_t* mk = Label(row, b.marker, b.marker == "•" ? F().body_b : F().body, Text());
                lv_obj_set_width(mk, b.marker == "•" ? 30 : 42);
                lv_obj_t* sg = Spans(row, b.spans, &S().body);
                lv_obj_set_width(sg, 1);
                lv_obj_set_flex_grow(sg, 1);
                break;
            }
            case MdBlockType::Quote: {
                lv_obj_t* q = Box(col);
                lv_obj_set_size(q, lv_pct(100), LV_SIZE_CONTENT);
                lv_obj_set_style_border_side(q, LV_BORDER_SIDE_LEFT, 0);
                lv_obj_set_style_border_width(q, 4, 0);
                lv_obj_set_style_border_color(q, Muted(), 0);
                lv_obj_set_style_pad_left(q, 18, 0);
                Spans(q, b.spans, &S().muted);
                break;
            }
            case MdBlockType::Code: {
                lv_obj_t* c = Box(col);
                lv_obj_set_size(c, lv_pct(100), LV_SIZE_CONTENT);
                lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(c, Wash(), 0);
                lv_obj_set_style_radius(c, 8, 0);
                lv_obj_set_style_pad_all(c, 16, 0);
                lv_obj_t* l = Label(c, b.code.empty() ? " " : b.code, F().small, Text());
                lv_obj_set_width(l, lv_pct(100));
                lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
                break;
            }
            case MdBlockType::Rule:
                Hr(col);
                break;
            case MdBlockType::Image: {
                if (image) {
                    lv_obj_t* holder = Box(col);
                    lv_obj_set_size(holder, lv_pct(100), LV_SIZE_CONTENT);
                    image(holder, b.code, b.alt);
                    break;
                }
                lv_obj_t* img = Box(col);
                lv_obj_set_size(img, lv_pct(100), 240);
                lv_obj_set_style_border_width(img, 2, 0);
                lv_obj_set_style_border_color(img, Line(), 0);
                lv_obj_set_style_radius(img, 8, 0);
                lv_obj_set_style_bg_opa(img, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(img, Wash(), 0);
                lv_obj_t* l = Label(img, b.alt.empty() ? "Bild" : b.alt, F().body_b, Muted());
                lv_obj_align(l, LV_ALIGN_CENTER, 0, -14);
                lv_obj_t* hint = Label(img, Tr(StrId::TapForFullscreen), F().small, Muted());
                lv_obj_align(hint, LV_ALIGN_CENTER, 0, 22);
                break;
            }
        }
    }
    return col;
}

void Ui::Impl::BuildConversation() {
    BuildStatusBar(root);

    content = Box(root);
    lv_obj_set_pos(content, 0, kContentY);
    lv_obj_set_size(content, kW, kContentH);
    lv_obj_set_style_pad_hor(content, kPadX, 0);
    lv_obj_set_style_pad_top(content, 28, 0);
    lv_obj_set_style_pad_bottom(content, 72, 0);  // Platz für Zustandszeile/Seitenzahl
    SetFlexCol(content, 30);
    lv_obj_add_flag(content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(content, LV_DIR_NONE);     // nur seitenweise blättern
    lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_OFF);
    pager.obj = content;
    // Wischen = blättern
    OnEvent(content, LV_EVENT_GESTURE, [this](lv_event_t*) {
        lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
        int before = pager.Page();
        follow_anchor = false;
        if (d == LV_DIR_TOP) pager.Next();
        else if (d == LV_DIR_BOTTOM) pager.Prev();
        if (pager.Page() != before) RequestFull();
        UpdatePage();
    });

    // Zustandszeile (unten im Inhaltsbereich)
    strip = Box(root);
    lv_obj_set_size(strip, kW, 64);
    lv_obj_set_pos(strip, 0, kH - kBottomH - 64);
    lv_obj_set_style_pad_hor(strip, kPadX, 0);
    lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(strip, Paper(), 0);
    strip_label = Label(strip, "", F().body_b, Ink());
    lv_obj_set_size(strip_label, kW - 2 * kPadX - 150, lv_font_get_line_height(F().body_b));
    lv_label_set_long_mode(strip_label, LV_LABEL_LONG_MODE_DOTS);  // lange Statusmeldungen kürzen
    lv_obj_align(strip_label, LV_ALIGN_LEFT_MID, 0, 0);
    strip_stop = Button(strip, Tr(StrId::Stop), false, 130, 52);
    lv_obj_align(strip_stop, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(strip_stop, [this] { app.Cancel(); });
    strip_refresh = Button(strip, Tr(StrId::ChatRefresh), false, 230, 52);
    lv_obj_align(strip_refresh, LV_ALIGN_LEFT_MID, 0, 0);
    OnClick(strip_refresh, [this] { app.RefreshChat(); });
    page_label = Label(strip, "", F().small_b, Muted());
    lv_obj_align(page_label, LV_ALIGN_RIGHT_MID, 0, 0);

    // Untere Leiste
    lv_obj_t* bottom = Box(root);
    lv_obj_set_size(bottom, kW, kBottomH);
    lv_obj_set_pos(bottom, 0, kH - kBottomH);
    lv_obj_set_style_border_side(bottom, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bottom, 2, 0);
    lv_obj_set_style_border_color(bottom, Line(), 0);
    lv_obj_set_style_pad_hor(bottom, 24, 0);
    lv_obj_t* kbd = Button(bottom, Tr(StrId::Keyboard), false, 150, 72);
    lv_obj_align(kbd, LV_ALIGN_LEFT_MID, 0, 0);
    OnClick(kbd, [this] { screen = Screen::Keyboard; Build(); });
    lv_obj_t* talk = Button(bottom, Tr(StrId::HoldToTalk), true, 318, 88);
    lv_obj_align(talk, LV_ALIGN_CENTER, 0, 0);
    talk_label = lv_obj_get_child(talk, 0);
    OnEvent(talk, LV_EVENT_PRESSED, [this](lv_event_t*) { app.PttDown(); });
    OnEvent(talk, LV_EVENT_RELEASED, [this](lv_event_t*) { app.PttUp(); });
    OnEvent(talk, LV_EVENT_PRESS_LOST, [this](lv_event_t*) { app.PttUp(); });
    lv_obj_t* chats = Button(bottom, Tr(StrId::Chats), false, 150, 72);
    lv_obj_align(chats, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(chats, [this] { OpenChats(); });

    RenderMessages();
    RenderFollowUps();
    RenderState();
    RenderError();
    if (!follow_anchor) pager.Last();  // sonst steht die letzte Frage oben
    UpdatePage();
}

static std::string MsgKey(const UiMessage& m) {
    return m.id + "|" + std::to_string(m.text.size()) + "|" + (m.streaming ? "s" : "") + (m.interrupted ? "i" : "") +
           std::to_string(m.sources.size()) + "|" + std::to_string(m.images.size()) + "|" + std::to_string(m.branch) + "/" +
           std::to_string(m.siblings.size());
}

// Zweige aus OpenWebUI: „‹  Antwort 2 / 3  ›“ – blättert zur anderen Antwort (bzw. bearbeiteten Frage)
void Ui::Impl::BranchBar(lv_obj_t* parent, const UiMessage& m) {
    lv_obj_t* bar = Box(parent);
    lv_obj_set_size(bar, lv_pct(100), 56);
    int n = static_cast<int>(m.siblings.size());
    char buf[48];
    std::snprintf(buf, sizeof buf, Tr(m.role == "user" ? StrId::BranchQuestion : StrId::BranchAnswer), m.branch + 1, n);
    std::string id = m.id;
    lv_obj_t* prev = Button(bar, "‹", false, 72, 52);
    lv_obj_align(prev, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* l = Label(bar, buf, F().small_b, Muted());
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 88, 0);
    lv_obj_t* next = Button(bar, "›", false, 72, 52);
    lv_obj_align_to(next, l, LV_ALIGN_OUT_RIGHT_MID, 16, 0);
    if (m.branch <= 0) lv_obj_set_style_opa(prev, LV_OPA_30, 0);
    else OnClick(prev, [this, id] { app.SwitchBranch(id, -1); });
    if (m.branch + 1 >= n) lv_obj_set_style_opa(next, LV_OPA_30, 0);
    else OnClick(next, [this, id] { app.SwitchBranch(id, +1); });
}

void Ui::Impl::RenderMessages() {
    if (!content) return;
    const auto& msgs = app.messages();
    bool was_on_last = pager.Page() == pager.Count();

    // Nicht mehr passende Ansichten ab der ersten Abweichung entfernen
    size_t keep = 0;
    while (keep < msg_views.size() && keep < msgs.size() && msg_views[keep].key == MsgKey(msgs[keep])) ++keep;
    if (older_more) {
        keep = 0;  // „Ältere Nachrichten“: ab dem neuen Anfang aufbauen
        older_more = false;
    } else if (keep == 0 || msg_first < 0) {
        // Neu aufgebaut (Chat geöffnet): lange Chats nur ab den letzten Nachrichten
        msg_first = msgs.size() > static_cast<size_t>(kShownMessages) ? static_cast<int>(msgs.size()) - kShownMessages : 0;
        keep = 0;
    } else if (keep < static_cast<size_t>(msg_first)) {
        keep = 0;  // Änderung vor dem gezeigten Bereich (anderer Zweig): alles neu
    }
    for (size_t i = keep; i < msg_views.size(); ++i)
        if (msg_views[i].obj) lv_obj_delete(msg_views[i].obj);
    msg_views.resize(keep);
    if (followups) { lv_obj_delete(followups); followups = nullptr; followups_key.clear(); }
    if (keep == 0 && older_btn) { lv_obj_delete(older_btn); older_btn = nullptr; }
    if (keep == 0 && msg_first > 0) {
        char t[64];
        std::snprintf(t, sizeof t, Tr(StrId::OlderMessages), msg_first);
        older_btn = Button(content, t, false, kW - 2 * kPadX, 60);
        lv_obj_move_to_index(older_btn, 0);
        OnClick(older_btn, [this] {
            lv_obj_add_flag(older_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_delete_async(older_btn);  // wir sind gerade in seinem Klick-Ereignis
            older_btn = nullptr;
            int old_first = msg_first;
            msg_first = msg_first > kShownMessages ? msg_first - kShownMessages : 0;
            for (auto& v : msg_views)
                if (v.obj) lv_obj_delete(v.obj);
            msg_views.clear();
            older_more = true;
            follow_anchor = false;
            RenderMessages();  // baut ab der neuen ersten Nachricht auf
            // Weiter rückwärts lesen: die Seite direkt vor der bisher ersten Nachricht zeigen
            if (old_first < static_cast<int>(msg_views.size()) && msg_views[old_first].obj) {
                lv_obj_update_layout(content);
                lv_area_t q, area;
                lv_obj_get_coords(msg_views[old_first].obj, &q);
                lv_obj_get_content_coords(content, &area);
                int y = lv_obj_get_scroll_y(content) + (q.y1 - area.y1) - lv_obj_get_content_height(content);
                pager.ScrollTo(y > 0 ? y : 0);
            }
            UpdatePage();
            RequestFull();
        });
    }

    std::string new_user_id;
    for (size_t i = keep; i < msgs.size(); ++i) {
        const UiMessage& m = msgs[i];
        if (static_cast<int>(i) < msg_first) {   // ältere Nachricht: nicht aufbauen
            msg_views.push_back({MsgKey(m), nullptr});
            continue;
        }
        lv_obj_t* box = Box(content);
        lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
        SetFlexCol(box, 10);
        if (m.role == "user") {
            Label(box, Tr(StrId::You), F().small_b, Muted());
            for (const auto& im : m.images) {  // mitgeschicktes Foto, klein über der Frage
                lv_obj_t* cell = Box(box);
                lv_obj_set_size(cell, 260, 260);
                AddImage(cell, im.key, {}, 260, 260);
            }
            lv_obj_t* t = Label(box, m.text, F().body_b, Ink());
            lv_obj_set_width(t, lv_pct(100));
            lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
            if (m.siblings.size() > 1) BranchBar(box, m);
            new_user_id = m.id;
        } else {
            Label(box, ModelName(), F().small_b, Muted());
            if (!m.images.empty()) {
                // Bildergalerie eines Werkzeugs (wie in OpenWebUI über der Antwort), zwei Spalten mit Unterschrift
                lv_obj_t* grid = Box(box);
                lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
                lv_obj_set_style_pad_column(grid, 14, 0);
                lv_obj_set_style_pad_row(grid, 18, 0);
                lv_obj_set_style_pad_bottom(grid, 8, 0);
                int cw = m.images.size() == 1 ? kW - 2 * kPadX : (kW - 2 * kPadX - 14) / 2;
                for (const auto& im : m.images) {
                    lv_obj_t* cell = Box(grid);
                    lv_obj_set_size(cell, cw, LV_SIZE_CONTENT);
                    AddImage(cell, im.key, im.alt, cw, m.images.size() == 1 ? 520 : 300, true);
                }
            }
            if (!m.text.empty()) RenderMarkdown(box, m.text, [this](lv_obj_t* h, const std::string& u, const std::string& a) { AddImage(h, u, a); });
            if (m.interrupted) Label(box, std::string("(") + Tr(StrId::Interrupted) + ")", F().small, Muted());
            if (m.siblings.size() > 1) BranchBar(box, m);
            if (!m.streaming && !m.text.empty()) {
                // Knöpfe unter fertigen Antworten: vorlesen (auch in wieder geöffneten Chats), lange im Lesemodus
                lv_obj_t* acts = Box(box);
                lv_obj_set_size(acts, lv_pct(100), LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_ROW);
                lv_obj_set_style_pad_column(acts, 12, 0);
                std::string id = m.id;
                lv_obj_t* sp = Button(acts, Tr(StrId::SpeakAnswer), false, 200, 60);
                std::string text = m.text;
                OnClick(sp, [this, text] {
                    if (app.reading_aloud()) app.Cancel();
                    else {
                        std::string t = SpeakableText(text);
                        if (!t.empty()) app.ReadAloud(t);
                    }
                });
                if (m.text.size() >= kReaderMinChars) {
                    lv_obj_t* rd = Button(acts, Tr(StrId::ReadMode), false, 200, 60);
                    OnClick(rd, [this, id] { OpenReader(id); });
                }
            }
            if (!m.sources.empty()) {
                // Kurzliste; antippen öffnet die Quellen-Seite mit allen Einträgen und Adressen
                lv_obj_t* src = Box(box);
                lv_obj_set_size(src, lv_pct(100), LV_SIZE_CONTENT);
                SetFlexCol(src, 4);
                lv_obj_set_style_pad_top(src, 8, 0);
                lv_obj_set_style_pad_bottom(src, 8, 0);
                lv_obj_set_style_radius(src, 10, 0);
                constexpr lv_style_selector_t kPressed = uint32_t(LV_PART_MAIN) | uint32_t(LV_STATE_PRESSED);
                lv_obj_set_style_bg_opa(src, LV_OPA_COVER, kPressed);
                lv_obj_set_style_bg_color(src, Wash(), kPressed);
                lv_obj_add_flag(src, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_t* head = Box(src);
                lv_obj_set_size(head, lv_pct(100), 40);
                lv_obj_t* t = Label(head, Tr(StrId::Sources), F().small_b, Muted());
                lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
                char all[48];
                std::snprintf(all, sizeof all, Tr(StrId::SourcesShowAll), int(m.sources.size()));
                lv_obj_t* more = Label(head, all, F().small_b, Ink());
                lv_obj_align(more, LV_ALIGN_RIGHT_MID, 0, 0);
                size_t n = m.sources.size() < 5 ? m.sources.size() : 5;
                for (size_t k = 0; k < n; ++k) {
                    const Source& s = m.sources[k];
                    std::string line = "[" + std::to_string(k + 1) + "]  " + (s.title.empty() ? Host(s.url) : s.title);
                    std::string host = Host(s.url);
                    if (!host.empty() && host != s.title) line += "  ·  " + host;
                    lv_obj_t* l = Label(src, line, F().small, Text());
                    lv_obj_set_size(l, lv_pct(100), lv_font_get_line_height(F().small));  // eine Zeile, Rest als …
                    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
                }
                if (m.sources.size() > n)
                    Label(src, "+" + std::to_string(m.sources.size() - n), F().small, Muted());
                std::string id = m.id;
                OnClick(src, [this, id] { OpenSources(id); });
            }
        }
        msg_views.push_back({MsgKey(m), box});
    }

    if (anchor_idx >= static_cast<int>(msg_views.size())) anchor_idx = -1;
    bool new_question = !new_user_id.empty() && new_user_id != last_user_id;
    if (new_question) {
        // Neue Frage beginnt oben auf einer frischen Seite (wie ein Buch, kein Scrollen)
        last_user_id = new_user_id;
        for (size_t i = 0; i < msgs.size() && i < msg_views.size(); ++i)
            if (msgs[i].id == new_user_id) anchor_idx = static_cast<int>(i);
        RequestFull();
    }
    UpdateTail(new_question);
    // Läuft die Antwort über die Seite hinaus, bleibt die Seite stehen (wie ein Buch); die Seitenzahl
    // zeigt, dass es weitergeht, und die Sprachausgabe liest ohnehin alles vor.
    (void)was_on_last;
}

void Ui::Impl::UpdateTail(bool new_anchor) {
    // Solange die Antwort kürzer als eine Seite ist, füllt der Leerraum den Rest der Seite auf –
    // sonst ließe sich die neue Frage nicht an den Seitenanfang blättern.
    if (!content) return;
    if (!tail) {
        tail = Box(content);
        lv_obj_set_size(tail, lv_pct(100), 0);
    }
    lv_obj_move_to_index(tail, -1);
    lv_obj_set_height(tail, 0);
    if (anchor_idx < 0 || !msg_views[anchor_idx].obj) return;
    lv_obj_update_layout(content);
    // Scrollposition, bei der die Frage genau am oberen Rand des Inhaltsbereichs steht
    lv_area_t q, area;
    lv_obj_get_coords(msg_views[anchor_idx].obj, &q);
    lv_obj_get_content_coords(content, &area);
    int anchor_y = lv_obj_get_scroll_y(content) + (q.y1 - area.y1);
    int missing = anchor_y + lv_obj_get_content_height(content) - pager.Total();
    if (missing > 0) lv_obj_set_height(tail, missing);
    if (new_anchor) follow_anchor = true;
    if (follow_anchor) pager.ScrollTo(anchor_y);
}

void Ui::Impl::RenderFollowUps() {
    if (!content) return;
    const auto& fu = app.follow_ups();
    bool idle = app.state() == ConvState::Idle;
    bool quick = idle && app.messages().empty();  // leeres Gespräch: Schnellstart anbieten
    bool show = quick || (idle && !fu.empty());
    std::string key = quick ? "#quick" : "";
    if (quick) {
        for (const auto& q : app.quick_actions()) key += q.label + "\n";
        if (app.has_hub() && ds.inbox) {  // Zähler der Kachel, Karte „Für dich“
            key += "#in" + std::to_string(app.inbox_unread());
            for (const auto& i : app.inbox())
                if (!i.read) { key += i.id; break; }
        }
        if (app.workshop_available()) {
            key += "#ws" + std::to_string(app.workshop_attention());
            for (const auto& t : app.workshop_tasks()) key += t.id + t.state + t.title + t.detail;
        }
        // „Weiter“ und „Letzte Chats“: neu aufbauen, wenn sich die Liste oder der Lesestand ändert
        for (const auto& c : app.chats()) key += "#c" + c.id + c.title + std::to_string(c.updated_at);
        key += "#s" + app.platform().storage.Get("chat_seen", "");
        key += "#t" + std::to_string(ds.start_tiles) + "/" + std::to_string(ds.start_recent);
        std::string lb = app.platform().storage.Get("last_book", "");
        if (!lb.empty()) key += "#b" + lb + app.platform().storage.Get("book:" + lb.substr(0, lb.find('\n')), "");
        // Chat-Liste still laden: beim ersten Mal und danach höchstens jede Minute
        if (app.chat_query().empty() && !app.chats_loading() && (start_chats_at < 0 || now - start_chats_at > 60000)) {
            start_chats_at = now;
            app.LoadChats(false, true);
        }
    }
    if (show && !quick)
        for (auto& f : fu) key += f + "\n";
    if (key == followups_key) return;
    followups_key = key;
    if (followups) { lv_obj_delete(followups); followups = nullptr; }
    if (!show) {
        UpdateTail(false);
        return;
    }
    followups = Box(content);
    lv_obj_set_size(followups, lv_pct(100), LV_SIZE_CONTENT);
    SetFlexCol(followups, 12);
    if (!quick) Label(followups, Tr(StrId::Suggestions), F().small_b, Muted());
    auto chip_for = [this](const std::string& text, std::function<void()> fn) {
        lv_obj_t* chip = Box(followups);
        lv_obj_set_size(chip, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_border_width(chip, 2, 0);
        lv_obj_set_style_border_color(chip, Ink(), 0);
        lv_obj_set_style_radius(chip, 14, 0);
        lv_obj_set_style_pad_hor(chip, 20, 0);
        lv_obj_set_style_pad_ver(chip, 14, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(chip, Paper(), 0);
        lv_obj_set_style_bg_color(chip, Wash(), LV_STATE_PRESSED);
        lv_obj_t* l = Label(chip, "→  " + text, F().body, Ink());
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        OnClick(chip, std::move(fn));
    };
    if (quick) {
        BuildStart(followups);
    } else {
        for (size_t i = 0; i < fu.size(); ++i) chip_for(fu[i], [this, i] { app.ChooseFollowUp(i); });
    }
    UpdateTail(false);  // Vorschläge stehen vor dem Leerraum
}

void Ui::Impl::RenderState() {
    if (!strip) return;
    ConvState s = app.state();
    const char* txt = "";
    bool stop = false;
    static std::string tool_txt;
    const char* tool = Tr(StrId::ToolRunning);
    if (!app.tool_name().empty()) {
        tool_txt = std::string(Tr(StrId::ToolNamed)) + app.tool_name();
        tool = tool_txt.c_str();
    }
    // Statusmeldung von OpenWebUI (z. B. „Kiwix: suche …“) hat Vorrang vor dem allgemeinen Text
    const std::string& live = app.live_status();
    bool live_open = !live.empty() && !app.live_status_done();
    switch (s) {
        case ConvState::Transcribing: txt = Tr(StrId::Transcribing); stop = true; break;
        case ConvState::Thinking:
            txt = !live.empty() ? live.c_str() : app.tool_running() ? tool : Tr(StrId::Thinking);
            stop = true;
            break;
        case ConvState::Answering:
            txt = live_open ? live.c_str() : app.tool_running() ? tool : app.config().speech ? Tr(StrId::Speaking) : "";
            stop = true;
            break;
        default: break;
    }
    // Offener Chat im Ruhezustand: Knopf zum Nachladen (in OpenWebUI weitergeführt)
    bool can_refresh = s == ConvState::Idle && !app.chat_id().empty();
    if (s == ConvState::Idle && app.refreshing()) txt = Tr(StrId::ChatRefreshing);
    else if (s == ConvState::Idle && app.remote_running()) txt = Tr(StrId::ChatStillRunning);
    else if (s == ConvState::Idle && !app.queued_question().empty()) txt = Tr(StrId::QuestionWaiting);
    if (strip_refresh) {
        if (can_refresh && !app.refreshing()) lv_obj_remove_flag(strip_refresh, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(strip_refresh, LV_OBJ_FLAG_HIDDEN);
        bool btn = can_refresh && !app.refreshing();
        lv_obj_set_width(strip_label, kW - 2 * kPadX - (stop ? 150 : 76) - (btn ? 246 : 0));
        lv_obj_align(strip_label, LV_ALIGN_LEFT_MID, btn ? 246 : 0, 0);
    }
    lv_label_set_text(strip_label, txt);
    if (stop) lv_obj_remove_flag(strip_stop, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(strip_stop, LV_OBJ_FLAG_HIDDEN);
    if (stop) lv_obj_add_flag(page_label, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(page_label, LV_OBJ_FLAG_HIDDEN);

    // Zuhören: große, eindeutige Anzeige über dem Inhalt
    if (s == ConvState::Listening && !listen) {
        listen = Box(root);
        lv_obj_set_pos(listen, 0, kContentY);
        lv_obj_set_size(listen, kW, kContentH);
        lv_obj_set_style_bg_opa(listen, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(listen, Paper(), 0);
        lv_obj_t* ring = Box(listen);
        lv_obj_set_size(ring, 260, 260);
        lv_obj_align(ring, LV_ALIGN_CENTER, 0, -120);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, 6, 0);
        lv_obj_set_style_border_color(ring, Ink(), 0);
        lv_obj_t* dot = Box(ring);
        lv_obj_set_size(dot, 150, 150);
        lv_obj_center(dot);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(dot, Ink(), 0);
        lv_obj_t* t = Label(listen, Tr(StrId::Listening), F().big, Ink());
        lv_obj_align(t, LV_ALIGN_CENTER, 0, 70);
        lv_obj_t* h = Label(listen, Tr(app.hands_free() ? StrId::HandsFreeHint : StrId::ReleaseToSend), F().body, Muted());
        lv_obj_set_width(h, kW - 4 * kPadX);
        lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(h, LV_ALIGN_CENTER, 0, 150);
        if (talk_label) lv_label_set_text(talk_label, Tr(app.hands_free() ? StrId::Listening : StrId::ReleaseToSend));
        hint = RefreshMode::Fast;  // sofortige Reaktion wichtiger als perfekte Graustufen
    } else if (s != ConvState::Listening && listen) {
        lv_obj_delete(listen);
        listen = nullptr;
        if (talk_label) lv_label_set_text(talk_label, Tr(StrId::HoldToTalk));
    }
}

void Ui::Impl::RenderError() {
    if (error_box) { lv_obj_delete(error_box); error_box = nullptr; }
    const auto& err = app.error();
    if (!err || !content) return;
    error_box = Box(root);
    lv_obj_set_width(error_box, kW - 48);
    lv_obj_set_height(error_box, LV_SIZE_CONTENT);
    lv_obj_align(error_box, LV_ALIGN_BOTTOM_MID, 0, -(kBottomH + 16));  // die eigene Frage bleibt sichtbar
    lv_obj_set_style_bg_opa(error_box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(error_box, Paper(), 0);
    lv_obj_set_style_border_width(error_box, 3, 0);
    lv_obj_set_style_border_color(error_box, Ink(), 0);
    lv_obj_set_style_radius(error_box, 14, 0);
    lv_obj_set_style_pad_all(error_box, 22, 0);
    SetFlexCol(error_box, 12);
    lv_obj_t* t = Label(error_box, Tr(err->id), F().body_b, Ink());
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    StrId hint_id = StrId::Count;
    switch (err->id) {
        case StrId::InvalidApiKey: hint_id = StrId::HintInvalidKey; break;
        case StrId::InstanceUnreachable: hint_id = StrId::HintUnreachable; break;
        case StrId::NotOpenWebUi: hint_id = StrId::HintNotOpenWebUi; break;
        case StrId::SttMissing:
        case StrId::TtsMissing: hint_id = StrId::HintAudioSetup; break;
        case StrId::NoNetwork: hint_id = StrId::HintNoNetwork; break;
        default: break;
    }
    if (hint_id != StrId::Count) {
        lv_obj_t* h = Label(error_box, Tr(hint_id), F().body, Text());
        lv_obj_set_width(h, lv_pct(100));
        lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
    }
    if (!err->detail.empty()) {
        lv_obj_t* d = Label(error_box, err->detail, F().small, Muted());
        lv_obj_set_width(d, lv_pct(100));
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
    }
    if (!err->fatal) {
        toast_until = now + 4000;  // Hinweis verschwindet von selbst
        return;
    }
    lv_obj_t* row = Box(error_box);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    SetFlexRow(row, 14);
    lv_obj_set_style_pad_top(row, 6, 0);
    bool transient = err->id == StrId::InstanceUnreachable || err->id == StrId::RequestFailed || err->id == StrId::NoNetwork;
    bool can_retry = transient && !app.messages().empty() && app.messages().back().role == "user";
    if (can_retry) {
        lv_obj_t* r = Button(row, Tr(StrId::Retry), true, 260, 60);
        OnClick(r, [this] { app.Retry(); });
    }
    lv_obj_t* c = Button(row, Tr(StrId::Close), false, 170, 60);
    OnClick(c, [this] { app.DismissError(); });
}

// ---------------------------------------------------------------- Bilder

void Ui::Impl::AddImage(lv_obj_t* holder, const std::string& url, const std::string& alt, int max_w, int max_h,
                        bool caption, bool open) {
    img_views.push_back({holder, url, alt, -1, max_w > 0 ? max_w : kW - 2 * kPadX, max_h > 0 ? max_h : kContentH - 220,
                         caption, open});
    // eigener Callback: OnEvent() belegt LV_EVENT_DELETE schon für die Freigabe seines Handlers
    lv_obj_add_event_cb(holder, [](lv_event_t* e) {
        auto* self = static_cast<Impl*>(lv_event_get_user_data(e));
        auto* h = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
        auto& v = self->img_views;
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i].holder == h) { v.erase(v.begin() + static_cast<long>(i)); break; }
    }, LV_EVENT_DELETE, this);
    FillImage(img_views.back());
}

lv_obj_t* Ui::Impl::ShowGray(lv_obj_t* parent, const std::string& url, const GrayImage& src, int max_w, int max_h) {
    std::string key = url + "|" + std::to_string(max_w) + "x" + std::to_string(max_h);
    std::shared_ptr<ImgBuf> buf = img_bufs[key].lock();
    if (!buf) {
        GrayImage g = FitImage(src, max_w, max_h);
        Dither16(g);
        buf = std::make_shared<ImgBuf>();
        buf->px = std::move(g.px);
        buf->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        buf->dsc.header.cf = LV_COLOR_FORMAT_L8;
        buf->dsc.header.w = static_cast<uint32_t>(g.w);
        buf->dsc.header.h = static_cast<uint32_t>(g.h);
        buf->dsc.header.stride = static_cast<uint32_t>(g.w);
        buf->dsc.data = buf->px.data();
        buf->dsc.data_size = static_cast<uint32_t>(buf->px.size());
        img_bufs[key] = buf;
        // abgelaufene Einträge aufräumen
        for (auto it = img_bufs.begin(); it != img_bufs.end();) it = it->second.expired() ? img_bufs.erase(it) : std::next(it);
    }
    lv_obj_t* im = lv_image_create(parent);
    lv_image_set_src(im, &buf->dsc);
    auto* keep = new std::shared_ptr<ImgBuf>(buf);
    lv_obj_add_event_cb(im, [](lv_event_t* e) { delete static_cast<std::shared_ptr<ImgBuf>*>(lv_event_get_user_data(e)); },
                        LV_EVENT_DELETE, keep);
    return im;
}

namespace {
// Seitenbilder im Reader: Tippen soll beim Reader ankommen (blättern), nicht am Bild hängen bleiben
void PassImageClicks(lv_obj_t* o) {
    if (lv_obj_get_event_count(o) == 0) lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) PassImageClicks(lv_obj_get_child(o, i));
}
}  // namespace

void Ui::Impl::FillImage(ImgView& v) {
    FillImageContent(v);
    if (v.open) return;
    PassImageClicks(v.holder);
    lv_obj_remove_flag(v.holder, LV_OBJ_FLAG_CLICKABLE);  // hat nur den Lösch-Callback, keinen Klick
}

void Ui::Impl::FillImageContent(ImgView& v) {
    const ImageSlot* s = app.RequestImage(v.url);
    int st = s ? static_cast<int>(s->state) : static_cast<int>(ImageSlot::State::Failed);
    if (st == v.shown) return;
    v.shown = st;
    lv_obj_clean(v.holder);  // Inhalt neu; Ereignisse hängen am inneren Objekt
    lv_obj_t* in = Box(v.holder);
    lv_obj_set_width(in, lv_pct(100));
    std::string url = v.url;
    if (s && s->state == ImageSlot::State::Ready && v.caption && (s->img.w < 48 || s->img.h < 48)) {
        lv_obj_add_flag(v.holder, LV_OBJ_FLAG_HIDDEN);  // Galerie: Zählpixel/Symbole aus HTML-Mails weglassen
        return;
    }
    if (s && s->state == ImageSlot::State::Ready) {
        lv_obj_set_height(in, LV_SIZE_CONTENT);
        lv_obj_t* im = ShowGray(in, url, s->img, v.max_w, v.max_h);
        lv_obj_align(im, LV_ALIGN_TOP_MID, 0, 0);
        if (v.caption && !v.alt.empty()) {
            lv_obj_update_layout(im);
            lv_obj_t* cap = Label(in, v.alt, F().small, Muted());
            lv_obj_set_width(cap, lv_pct(100));
            lv_label_set_long_mode(cap, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_pos(cap, 0, lv_obj_get_height(im) + 6);
        }
        if (v.open) {
            lv_obj_add_flag(in, LV_OBJ_FLAG_CLICKABLE);
            OnClick(in, [this, url] { OpenImage(url); });
        }
        RequestFull();  // Bilder brauchen den sauberen 16-Stufen-Refresh
        return;
    }
    // Platzhalter: in der Galerie steht die Bildunterschrift unter der Kachel (wie beim fertigen Bild)
    bool gallery = v.caption && !v.alt.empty();
    lv_obj_t* tile = in;
    if (gallery) {
        lv_obj_set_height(in, LV_SIZE_CONTENT);
        tile = Box(in);
        lv_obj_set_width(tile, lv_pct(100));
    }
    int tile_h = gallery ? std::min(v.max_h, 140) : std::min(v.max_h, 200);
    lv_obj_set_height(tile, tile_h);
    lv_obj_set_style_border_width(tile, 2, 0);
    lv_obj_set_style_border_color(tile, Line(), 0);
    lv_obj_set_style_radius(tile, 8, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tile, Wash(), 0);
    StrId hint = StrId::ImageLoading;
    bool tap = false;
    if (s && s->state == ImageSlot::State::Deferred) { hint = StrId::ImageTapToLoad; tap = true; }
    else if (!s || s->state == ImageSlot::State::Failed) {
        ImageError e = s ? s->error : ImageError::Corrupt;
        hint = e == ImageError::Unsupported ? StrId::ImageUnsupported
             : e == ImageError::TooLarge ? StrId::ImageTooLarge : StrId::ImageFailed;
        tap = hint == StrId::ImageFailed;
    }
    lv_obj_t* h = Label(tile, Tr(hint), F().small, Muted());
    lv_obj_set_width(h, v.max_w - 24);
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    if (gallery) {
        lv_obj_align(h, LV_ALIGN_CENTER, 0, 0);
        lv_obj_t* cap = Label(in, v.alt, F().small, Muted());
        lv_obj_set_width(cap, lv_pct(100));
        lv_label_set_long_mode(cap, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_pos(cap, 0, tile_h + 6);
    } else {
        // Titel höchstens zwei Zeilen, damit er den Hinweis nie überdeckt
        lv_obj_t* l = Label(tile, v.alt.empty() ? std::string(Tr(StrId::ImageWord)) : v.alt, F().body_b, Muted());
        lv_obj_set_width(l, v.max_w - 40);
        lv_obj_set_height(l, 2 * lv_font_get_line_height(F().body_b));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -22);
        lv_obj_align(h, LV_ALIGN_CENTER, 0, 30);
    }
    if (tap) {
        lv_obj_add_flag(in, LV_OBJ_FLAG_CLICKABLE);
        OnClick(in, [this, url] { app.LoadImageNow(url); });
    }
}

void Ui::Impl::RefreshImages() {
    bool changed = false;
    for (size_t i = 0; i < img_views.size(); ++i) {
        int before = img_views[i].shown;
        FillImage(img_views[i]);
        changed |= img_views[i].shown != before;
    }
    if (changed && content) UpdateTail(false);
}

void Ui::Impl::OpenImage(const std::string& url) {
    viewer_back = screen == Screen::Reader ? Screen::Reader : Screen::Conversation;
    if (viewer_back == Screen::Reader) {
        // Lesestelle merken: nach dem Schließen dieselbe Seite
        reader_jump = ReaderPageView() ? reader_page + 1 : (list.obj ? list.Page() : 0);
        reader_toast = false;
    }
    viewer_return_scroll = content ? lv_obj_get_scroll_y(content) : -1;
    viewer_url = url;
    screen = Screen::Image;
    Build();
}

void Ui::Impl::BuildImageViewer() {
    lv_obj_set_style_bg_color(root, Paper(), 0);
    lv_obj_t* area = Box(root);
    lv_obj_set_size(area, kW, kH);
    lv_obj_add_flag(area, LV_OBJ_FLAG_CLICKABLE);
    const ImageSlot* s = app.RequestImage(viewer_url);
    if (s && s->state == ImageSlot::State::Ready) {
        lv_obj_t* im = ShowGray(area, viewer_url, s->img, kW, kH - 60);
        lv_obj_align(im, LV_ALIGN_CENTER, 0, -24);
    }
    lv_obj_t* hint = Label(area, Tr(StrId::TapToClose), F().small, Muted());
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -16);
    OnClick(area, [this] {
        int y = viewer_return_scroll;
        screen = viewer_back;
        Build();
        if (screen == Screen::Reader) return;
        if (content && y >= 0) {
            follow_anchor = false;
            lv_obj_update_layout(content);
            pager.ScrollTo(y);
            UpdatePage();
        }
    });
}

void Ui::Impl::UpdatePage() {
    if (!page_label) return;
    if (screen == Screen::Reader && ReaderPageView()) {  // Seitenansicht: Seite im Kapitel
        int n = static_cast<int>(reader_pages.size());
        std::string s = n > 1 ? std::to_string(reader_page + 1) + " / " + std::to_string(n) : "";
        lv_label_set_text(page_label, s.c_str());
        return;
    }
    Pager* p = content ? &pager : (list.obj ? &list : nullptr);
    if (!p) return;
    int n = p->Count();
    if (n <= 1) {
        lv_label_set_text(page_label, "");
        return;
    }
    std::string s = std::to_string(p->Page()) + " / " + std::to_string(n);
    lv_label_set_text(page_label, s.c_str());
}

// ---- Quellen einer Antwort ----

void Ui::Impl::OpenSources(const std::string& msg_id) {
    src_return_scroll = content ? lv_obj_get_scroll_y(content) : -1;
    src_msg = msg_id;
    screen = Screen::Sources;
    Build();
}

void Ui::Impl::CloseSources() {
    int y = src_return_scroll;
    screen = Screen::Conversation;
    Build();
    if (content && y >= 0) {
        follow_anchor = false;
        lv_obj_update_layout(content);
        pager.ScrollTo(y);
        UpdatePage();
    }
}

void Ui::Impl::BuildSources() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::SourcesTitle));
    const UiMessage* msg = nullptr;
    for (const auto& m : app.messages())
        if (m.id == src_msg) msg = &m;

    constexpr int kFootH = 96;
    list.obj = ListBox(root, kStatusH + 96);
    lv_obj_set_height(list.obj, kH - kStatusH - 96 - kFootH);
    if (!msg || msg->sources.empty()) {
        lv_obj_t* l = Label(list.obj, Tr(StrId::SourcesGone), F().body, Muted());
        lv_obj_set_width(l, lv_pct(100));
        lv_obj_set_style_pad_top(l, 24, 0);
        return;
    }
    for (size_t i = 0; i < msg->sources.size(); ++i) {
        const Source& s = msg->sources[i];
        lv_obj_t* r = Row(list.obj);
        SetFlexRow(r, 18);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_t* num = Label(r, std::to_string(i + 1), F().h2, Ink());
        lv_obj_set_width(num, 52);
        lv_obj_t* col = Box(r);
        lv_obj_set_size(col, kW - 2 * kPadX - 52 - 18, LV_SIZE_CONTENT);
        SetFlexCol(col, 6);
        std::string host = Host(s.url);
        lv_obj_t* t = Label(col, s.title.empty() ? (host.empty() ? s.url : host) : s.title, F().body_b, Text());
        lv_obj_set_width(t, lv_pct(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        if (!host.empty() && host != s.title) Label(col, host, F().small_b, Muted());
        if (!s.url.empty() && s.url != s.title) {
            lv_obj_t* u = Label(col, s.url, F().small, Text());
            lv_obj_set_width(u, lv_pct(100));
            lv_label_set_long_mode(u, LV_LABEL_LONG_MODE_WRAP);
        }
    }
    // Wischen = blättern
    OnEvent(list.obj, LV_EVENT_GESTURE, [this](lv_event_t*) {
        lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
        int before = list.Page();
        if (d == LV_DIR_TOP) list.Next();
        else if (d == LV_DIR_BOTTOM) list.Prev();
        if (list.Page() != before) RequestFull();
        UpdatePage();
    });

    // Fußzeile: zurückblättern · Seite · weiterblättern
    lv_obj_t* foot = Box(root);
    lv_obj_set_size(foot, kW, kFootH);
    lv_obj_set_pos(foot, 0, kH - kFootH);
    lv_obj_set_style_pad_hor(foot, kPadX, 0);
    lv_obj_set_style_border_side(foot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(foot, 2, 0);
    lv_obj_set_style_border_color(foot, Line(), 0);
    lv_obj_t* prev = Button(foot, "‹", false, 120, 64);
    lv_obj_align(prev, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* next = Button(foot, "›", false, 120, 64);
    lv_obj_align(next, LV_ALIGN_RIGHT_MID, 0, 0);
    page_label = Label(foot, "", F().small_b, Muted());
    lv_obj_center(page_label);
    auto turn = [this](bool fwd) {
        int before = list.Page();
        fwd ? list.Next() : list.Prev();
        if (list.Page() != before) RequestFull();
        UpdatePage();
    };
    OnClick(prev, [turn] { turn(false); });
    OnClick(next, [turn] { turn(true); });
    lv_obj_update_layout(list.obj);
    UpdatePage();
}

}  // namespace owui::ui
