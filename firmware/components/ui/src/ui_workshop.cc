// SPDX-License-Identifier: MIT
// Werkstatt: Aufträge an den lokalen Coding-Agenten. Liste der Aufgaben, Details einer Aufgabe mit Live-Verlauf,
// Prüfergebnis, Vorschau (QR-Code zum virtuellen Gerät im Hub) und den Aktionen Übernehmen/Nachbessern/Verwerfen.
#include <cstdio>

#include "ui_impl.h"

namespace owui::ui {
namespace {

StrId StateText(const std::string& s) {
    if (s == "wartet") return StrId::WsStateWaiting;
    if (s == "arbeitet") return StrId::WsStateWorking;
    if (s == "prüft") return StrId::WsStateChecking;
    if (s == "bereit") return StrId::WsStateReady;
    if (s == "geplant") return StrId::WsStatePlanned;
    if (s == "fehlgeschlagen") return StrId::WsStateFailed;
    if (s == "übernimmt") return StrId::WsStateAccepting;
    if (s == "übernommen") return StrId::WsStateAccepted;
    return StrId::WsStateDiscarded;
}

std::string StateLine(const WorkshopTask& t) {
    std::string s = std::string(WorkshopStateMark(t.state)) + " " + Tr(StateText(t.state));
    if (!t.detail.empty()) s += " · " + t.detail;  // Detail kommt vom Dienst (deutsch)
    return s;
}

lv_obj_t* Wrapped(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color) {
    lv_obj_t* l = Label(parent, text, font, color);
    lv_obj_set_width(l, kW - 2 * kPadX);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

}  // namespace

void Ui::Impl::OpenWorkshop() {
    ws_detail = ws_qr = ws_accept_armed = ws_show_done = false;
    app.CloseWorkshopTask();
    app.LoadWorkshop();
    screen = Screen::Workshop;
    Build();
}

void Ui::Impl::OpenWorkshopTask(const std::string& id) {
    ws_detail = true;
    ws_qr = ws_accept_armed = false;
    app.OpenWorkshopTask(id);
    screen = Screen::Workshop;
    Build();
}

void Ui::Impl::RebuildWorkshop() {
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

void Ui::Impl::BuildWorkshop() {
    if (ws_detail) { BuildWorkshopTask(); return; }
    BuildStatusBar(root);
    Header(root, Tr(StrId::Workshop));
    list.obj = ListBox(root, kStatusH + 96);

    // Neuer Auftrag / Erst planen als große Knöpfe nebeneinander
    lv_obj_t* top = Box(list.obj);
    lv_obj_set_size(top, kW - 2 * kPadX, LV_SIZE_CONTENT);
    SetFlexRow(top, 12);
    lv_obj_set_style_pad_ver(top, 8, 0);
    int bw = (kW - 2 * kPadX - 12) / 2;
    lv_obj_t* nb = Button(top, "+  " + std::string(Tr(StrId::WsNewTask)), true, bw, 76);
    OnClick(nb, [this] {
        kb_workshop = 1;
        screen = Screen::Keyboard;
        Build();
    });
    // Planmodus: der Agent schlägt erst einen Plan vor, geändert wird erst nach „Umsetzen“
    lv_obj_t* pb = Button(top, "?  " + std::string(Tr(StrId::WsNewPlan)), false, bw, 76);
    OnClick(pb, [this] {
        kb_workshop = 4;
        screen = Screen::Keyboard;
        Build();
    });

    const auto& tasks = app.workshop_tasks();
    if (tasks.empty()) {
        lv_obj_t* e = Wrapped(list.obj, app.workshop_loading() ? "…" : Tr(StrId::WsEmpty), F().body, Muted());
        lv_obj_set_style_pad_ver(e, 24, 0);
        return;
    }
    auto row = [this](const WorkshopTask& t) {
        lv_obj_t* r = Row(list.obj);
        int text_w = kW - 2 * kPadX - 76 - 40;
        lv_obj_t* num = Label(r, "#" + t.id, F().body_b, Muted());
        lv_obj_set_pos(num, 0, 0);
        lv_obj_t* title = Label(r, t.title, F().body_b, Ink());
        lv_obj_set_size(title, text_w, LV_SIZE_CONTENT);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_max_height(title, 2 * lv_font_get_line_height(F().body_b) + 4, 0);
        lv_obj_set_pos(title, 76, 0);
        lv_obj_t* st = Label(r, StateLine(t), F().small, t.state == "fehlgeschlagen" ? Ink() : Muted());
        lv_obj_set_width(st, text_w);
        lv_label_set_long_mode(st, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align_to(st, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);
        if (t.id == app.workshop_preview()) {
            lv_obj_t* pv = Label(r, "●", F().body_b, Ink());  // läuft in der Vorschau
            lv_obj_align(pv, LV_ALIGN_RIGHT_MID, 0, 0);
        }
        std::string id = t.id;
        OnClick(r, [this, id] { OpenWorkshopTask(id); });
    };
    // Gruppen wie im Hub: was auf mich wartet zuerst, Erledigtes eingeklappt
    auto group = [&](StrId name, std::initializer_list<const char*> states) {
        bool any = false;
        for (const auto& t : tasks)
            for (const char* st : states)
                if (t.state == st) {
                    if (!any) Section(list.obj, Tr(name));
                    any = true;
                    row(t);
                }
    };
    group(StrId::WsGroupNeed, {"bereit", "geplant"});
    group(StrId::WsGroupRunning, {"wartet", "arbeitet", "prüft", "übernimmt"});
    group(StrId::WsGroupFailed, {"fehlgeschlagen"});
    int done = 0;
    for (const auto& t : tasks) done += t.state == "übernommen" || t.state == "verworfen";
    if (done > 0) {
        char buf[80];
        std::snprintf(buf, sizeof buf, Tr(StrId::WsShowDone), done);
        lv_obj_t* tg = Row(list.obj);
        lv_obj_t* tl = Label(tg, ws_show_done ? std::string(Tr(StrId::WsHideDone)) : std::string(buf) + "  ›", F().body_b, Muted());
        lv_obj_align(tl, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(tg, [this] {
            ws_show_done = !ws_show_done;
            RebuildWorkshop();
        });
        if (ws_show_done)
            for (const auto& t : tasks)
                if (t.state == "übernommen" || t.state == "verworfen") row(t);
    }
}

// Fortschritt wie im Hub: Auftrag · Agent · Prüfungen · Bereit · Übernommen
void Ui::Impl::WorkshopSteps(lv_obj_t* parent, const WorkshopDetail& t) {
    int cur = 0;
    bool done = false, err = false;
    bool failed_check = false;
    for (const auto& c : t.checks) failed_check = failed_check || !c.ok;
    const std::string& s = t.state;
    if (s == "verworfen") return;
    if (s == "wartet") cur = 0;
    else if (s == "arbeitet" || s == "geplant") cur = 1;
    else if (s == "prüft") cur = 2;
    else if (s == "bereit") { cur = 3; done = true; }
    else if (s == "übernimmt") cur = 4;
    else if (s == "übernommen") { cur = 4; done = true; }
    else if (s == "fehlgeschlagen") { cur = failed_check ? 2 : 1; err = true; }
    static const StrId kNames[] = {StrId::WsStepTask, StrId::WsStepAgent, StrId::WsStepChecks, StrId::WsStepReady,
                                   StrId::WsStepDone};
    lv_obj_t* bar = Box(parent);
    lv_obj_set_size(bar, kW - 2 * kPadX, LV_SIZE_CONTENT);
    SetFlexRow(bar, 6);
    lv_obj_set_style_pad_top(bar, 6, 0);
    int w = (kW - 2 * kPadX - 4 * 6) / 5;
    for (int i = 0; i < 5; ++i) {
        bool reached = i < cur || (i == cur && done);
        bool now = i == cur && !done;
        lv_obj_t* seg = Box(bar);
        lv_obj_set_size(seg, w, LV_SIZE_CONTENT);
        lv_obj_set_style_border_side(seg, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(seg, reached || now ? 5 : 3, 0);
        lv_obj_set_style_border_color(seg, reached || now ? Ink() : Line(), 0);
        lv_obj_set_style_pad_top(seg, 8, 0);
        std::string name = Tr(kNames[i]);
        if (now && err) name = "× " + name;
        lv_obj_t* l = Label(seg, name, reached || now ? F().small_b : F().small, reached || now ? Ink() : Muted());
        lv_obj_set_size(l, w, lv_font_get_line_height(F().small_b));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    }
}

void Ui::Impl::BuildWorkshopTask() {
    BuildStatusBar(root);
    const auto& opt = app.workshop_task();
    lv_obj_t* head = Header(root, opt ? "#" + opt->id + "  " + opt->title : std::string(Tr(StrId::Workshop)));
    if (lv_obj_t* title = lv_obj_get_child(head, 0)) {  // langer Titel: kürzen, „Schließen“ bleibt frei
        lv_obj_set_size(title, kW - 2 * kPadX - 190, 40);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    }
    list.obj = ListBox(root, kStatusH + 96);
    if (!opt) {
        Wrapped(list.obj, "…", F().body, Muted());
        return;
    }
    const WorkshopDetail& t = *opt;
    WorkshopSteps(list.obj, t);
    lv_obj_t* sl = Wrapped(list.obj, StateLine(t), F().body_b, Ink());
    lv_obj_set_style_pad_top(sl, 12, 0);

    // Aktionen zuerst: auf dem Gerät soll man nicht erst blättern müssen
    lv_obj_t* acts = Box(list.obj);
    lv_obj_set_size(acts, kW - 2 * kPadX, LV_SIZE_CONTENT);
    SetFlexRow(acts, 12);
    lv_obj_set_flex_flow(acts, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(acts, 12, 0);
    lv_obj_set_style_pad_ver(acts, 14, 0);
    bool busy = app.workshop_busy();
    auto button = [&](StrId label, bool filled, std::function<void()> fn, int w = 300) {
        lv_obj_t* b = Button(acts, Tr(label), filled, w, 64);
        if (busy) lv_obj_add_state(b, LV_STATE_DISABLED);
        else OnClick(b, std::move(fn));
    };
    if (t.Can("approve")) button(StrId::WsApprove, true, [this] { app.WorkshopAction("approve"); });
    if (t.Can("accept"))
        button(ws_accept_armed ? StrId::WsAcceptConfirm : StrId::WsAccept, true, [this] {
            if (!ws_accept_armed) {  // zweimal tippen, wie beim Zurücksetzen
                ws_accept_armed = true;
                RebuildWorkshop();
                return;
            }
            ws_accept_armed = false;
            app.WorkshopAction("accept");
        }, ws_accept_armed ? kW - 2 * kPadX : 300);
    if (t.preview && !app.WorkshopPreviewUrl().empty())
        button(StrId::WsPreview, false, [this] { ws_qr = !ws_qr; RebuildWorkshop(); });
    if (t.Can("message"))
        button(t.state == "geplant" ? StrId::WsPlanChange : StrId::WsReply, false, [this] {
            kb_workshop = 2;
            screen = Screen::Keyboard;
            Build();
        });
    if (t.Can("discard")) button(StrId::WsDiscard, false, [this] { app.WorkshopAction("discard"); });
    if (t.Can("abort")) button(StrId::Cancel, false, [this] { app.WorkshopAction("abort"); });
    if (t.Can("revert")) button(StrId::WsRevert, false, [this] { app.WorkshopAction("revert"); });

    if (ws_qr && t.preview) {
        std::string url = app.WorkshopPreviewUrl();
        lv_obj_t* box = Box(list.obj);
        lv_obj_set_size(box, kW - 2 * kPadX, LV_SIZE_CONTENT);
        SetFlexCol(box, 10);
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t* qr = lv_qrcode_create(box);
        lv_qrcode_set_size(qr, 300);
        lv_qrcode_set_dark_color(qr, Ink());
        lv_qrcode_set_light_color(qr, Paper());
        lv_qrcode_update(qr, url.data(), static_cast<uint32_t>(url.size()));
        Wrapped(box, Tr(StrId::WsPreviewHint), F().small, Muted());
        Wrapped(box, url, F().small_b, Ink());
    }

    if (!t.firmware.empty()) {
        char buf[160];
        std::snprintf(buf, sizeof buf, Tr(StrId::WsVersion), t.firmware.c_str());
        Wrapped(list.obj, buf, F().body_b, Ink());
    }
    if (t.phase == "plan" && !t.plan.empty()) {  // Plan: abgesetzt mit Rahmen links, damit klar ist, dass noch nichts geändert ist
        Section(list.obj, Tr(StrId::WsPlanTitle));
        lv_obj_t* s = Wrapped(list.obj, t.plan, F().body, Text());
        lv_obj_set_width(s, kW - 2 * kPadX - 18);
        lv_obj_set_style_pad_left(s, 14, 0);
        lv_obj_set_style_border_side(s, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(s, 4, 0);
        lv_obj_set_style_border_color(s, Ink(), 0);
        lv_obj_set_style_pad_ver(s, 6, 0);
    } else if (!t.summary.empty()) {
        lv_obj_t* s = Wrapped(list.obj, t.summary, F().body, Text());
        lv_obj_set_style_pad_ver(s, 10, 0);
    }
    if (t.files_total > 0) {
        char buf[120];
        std::snprintf(buf, sizeof buf, Tr(StrId::WsFiles), t.files_total, t.add, t.del);
        Wrapped(list.obj, buf, F().small_b, Ink());
        size_t shown = 0;
        for (const auto& f : t.files) {
            if (++shown > 8) break;
            char line[300];
            std::snprintf(line, sizeof line, "%s  +%d −%d", f.path.c_str(), f.add, f.del);
            Wrapped(list.obj, line, F().small, Muted());
        }
        if (t.tests_changed) {
            lv_obj_t* w = Wrapped(list.obj, std::string("! ") + Tr(StrId::WsTestsChanged), F().small_b, Ink());
            lv_obj_set_style_pad_ver(w, 6, 0);
        }
    }
    if (!t.checks.empty()) {
        Section(list.obj, Tr(StrId::WsChecks));
        std::string line;
        for (const auto& c : t.checks) {
            if (!line.empty()) line += "   ";
            line += std::string(c.ok ? "✓ " : "× ") + c.stage;
        }
        Wrapped(list.obj, line, F().body, Ink());
        if (!t.check_log.empty()) Wrapped(list.obj, t.check_log, F().small, Muted());
    }
    if (!t.log.empty()) {
        Section(list.obj, Tr(StrId::WsLog));
        size_t from = t.log.size() > 14 ? t.log.size() - 14 : 0;  // die letzten Schritte
        for (size_t i = from; i < t.log.size(); ++i) Wrapped(list.obj, t.log[i], F().small, Text());
    }
}

}  // namespace owui::ui
