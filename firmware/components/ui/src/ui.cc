// SPDX-License-Identifier: MIT
#include "owui_ui/ui.h"

#include "ui_impl.h"

namespace owui::ui {

static void DockTap(lv_event_t* e) {
    auto* m = static_cast<Ui::Impl*>(lv_event_get_user_data(e));
    if (m->screen != Screen::Dock) return;
    if (m->app.state() == ConvState::Listening) m->app.PttUp();
    else m->app.PttDown();
}

Ui::Ui(AppController& app, lv_display_t* disp, RefreshPlanner* planner)
    : impl_(std::make_unique<Impl>(app, disp, planner)) {
    impl_->root = lv_display_get_screen_active(disp);
    lv_obj_remove_style_all(impl_->root);
    lv_obj_set_style_bg_opa(impl_->root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(impl_->root, Paper(), 0);
    lv_obj_remove_flag(impl_->root, LV_OBJ_FLAG_SCROLLABLE);
    // Dock: Tippen irgendwo startet bzw. beendet das Zuhören (einmal registriert, gilt nur im Dock)
    lv_obj_add_flag(impl_->root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(impl_->root, DockTap, LV_EVENT_CLICKED, impl_.get());
    impl_->Build();
}

Ui::~Ui() {
    lv_obj_clean(impl_->root);
    lv_obj_remove_event_cb_with_user_data(impl_->root, DockTap, impl_.get());
}

RefreshMode Ui::refresh_hint() const { return impl_->hint; }

Screen Ui::screen() const { return impl_->screen; }

void Ui::Show(Screen s) {
    if (s == Screen::Keyboard && impl_->ta) impl_->kb_draft = lv_textarea_get_text(impl_->ta);
    impl_->screen = s;
    impl_->Build();
}

void Ui::Relayout() { impl_->Build(); }

void Ui::SetDeviceStatus(const DeviceStatus& s) {
    bool dock_changed = s.docked != impl_->dev.docked;
    impl_->dev = s;
    if (dock_changed) {
        bool idle = impl_->app.state() == ConvState::Idle;
        if (s.docked && impl_->screen == Screen::Conversation && idle) Show(Screen::Dock);
        else if (!s.docked && impl_->screen == Screen::Dock) Show(Screen::Conversation);
        else impl_->RefreshStatusBar();
        return;
    }
    if (impl_->screen == Screen::Dock) {
        impl_->Build();  // Uhr ist der Hauptinhalt (Teil-Refresh übernimmt der Planer)
        return;
    }
    impl_->hint = RefreshMode::Fast;
    impl_->RefreshStatusBar();
}

void Ui::OnAppChange(uint32_t dirty) {
    impl_->pending |= dirty;
    // Zustandswechsel und Fehler sofort zeigen (Reaktionszeit); Streaming-Text gebündelt in Tick()
    if (dirty & (kDirtyState | kDirtyError | kDirtyModels | kDirtyNet | kDirtyChats | kDirtyMeeting)) {
        impl_->Apply(impl_->pending);
        impl_->pending = 0;
    }
}

void Ui::Tick(int64_t now_ms) {
    Impl& m = *impl_;
    m.now = now_ms;
    m.app.Tick(now_ms);  // laufende Antwort in OpenWebUI mitlesen
    if (m.pending) {
        bool streaming = !m.app.messages().empty() && m.app.messages().back().streaming;
        if (!streaming || now_ms - m.last_render >= 300) {
            m.Apply(m.pending);
            m.pending = 0;
        }
    }
    if (m.toast_until && now_ms >= m.toast_until) {
        m.toast_until = 0;
        m.app.DismissError();
    }
    // Angedockt: nach einer Minute Ruhe zurück zur Uhr
    if (m.dev.docked && m.screen == Screen::Conversation && m.app.state() == ConvState::Idle && !m.app.error()) {
        if (!m.idle_since) m.idle_since = now_ms;
        if (now_ms - m.idle_since > 60000) {
            m.idle_since = 0;
            Show(Screen::Dock);
        }
    } else {
        m.idle_since = 0;
    }
}

int Ui::page() const { return impl_->content ? impl_->pager.Page() : (impl_->list.obj ? impl_->list.Page() : 1); }
int Ui::page_count() const { return impl_->content ? impl_->pager.Count() : (impl_->list.obj ? impl_->list.Count() : 1); }

void Ui::SetKeyboardText(const std::string& text) {
    impl_->kb_draft = text;
    if (impl_->ta) lv_textarea_set_text(impl_->ta, text.c_str());
}

bool Ui::KeyboardInput(const std::string& utf8) {
    if (impl_->screen != Screen::Keyboard || !impl_->ta) return false;
    impl_->hint = RefreshMode::Fast;
    lv_textarea_add_text(impl_->ta, utf8.c_str());
    return true;
}

bool Ui::KeyboardBackspace() {
    if (impl_->screen != Screen::Keyboard || !impl_->ta) return false;
    impl_->hint = RefreshMode::Fast;
    lv_textarea_delete_char(impl_->ta);
    return true;
}

bool Ui::KeyboardSubmit() {
    if (impl_->screen != Screen::Keyboard || !impl_->ta) return false;
    impl_->SubmitKeyboard();
    return true;
}

void Ui::OnKey(Key k, bool pressed) {
    Impl& m = *impl_;
    ConvState st = m.app.state();
    switch (k) {
        case Key::Talk:
            if (m.screen == Screen::Meeting) return;  // Aufnahme läuft: Sprechtaste ruht
            if (pressed) {
                if (m.screen != Screen::Conversation && m.screen != Screen::Dock) Show(Screen::Conversation);
                m.app.PttDown();
            } else {
                m.app.PttUp();
            }
            return;
        case Key::Home:
            if (!pressed) return;
            if (m.screen == Screen::Meeting) return;  // nur über Beenden/Verwerfen verlassen
            if (m.app.error()) { m.app.DismissError(); return; }
            if (st != ConvState::Idle && st != ConvState::Error) { m.app.Cancel(); return; }
            if (m.screen != Screen::Conversation) Show(m.dev.docked ? Screen::Dock : Screen::Conversation);
            else if (m.dev.docked) Show(Screen::Dock);
            return;
        case Key::Next:
        case Key::Prev:
            if (!pressed) return;
            {
                Pager* p = m.content ? &m.pager : (m.list.obj ? &m.list : nullptr);
                if (!p) return;
                m.follow_anchor = false;  // selbst geblättert: Seite nicht mehr an der Frage festhalten
                int before = p->Page();
                k == Key::Next ? p->Next() : p->Prev();
                if (p->Page() != before) m.RequestFull();  // Seitenwechsel: sauberes Bild
                m.UpdatePage();
            }
            return;
        default:
            return;  // Lautstärke/Power übernimmt die Plattform
    }
}

// ---------------------------------------------------------------- Aufbau

void Ui::Impl::Build() {
    lv_obj_clean(root);
    content = nullptr;
    followups = strip = strip_label = strip_stop = page_label = listen = error_box = talk_label = nullptr;
    st_time = st_net = st_batt = st_model = st_speech = nullptr;
    ta = kb = nullptr;
    list.obj = nullptr;
    pager.obj = nullptr;
    msg_views.clear();
    img_views.clear();
    mt_time = mt_status = mt_progress = mt_text = nullptr;
    tail = nullptr;
    anchor_idx = -1;
    follow_anchor = false;
    last_user_id.clear();
    followups_key.clear();
    hint = RefreshMode::Quality;
    RequestFull();
    switch (screen) {
        case Screen::Conversation: BuildConversation(); break;
        case Screen::Keyboard: BuildKeyboard(); break;
        case Screen::Assistants: BuildAssistants(); break;
        case Screen::Network: BuildNetwork(); break;
        case Screen::Dock: BuildDock(); break;
        case Screen::Setup: BuildSetup(); break;
        case Screen::Chats: BuildChats(); break;
        case Screen::Image: BuildImageViewer(); break;
        case Screen::Meeting: BuildMeeting(); break;
    }
}

void Ui::Impl::Apply(uint32_t dirty) {
    last_render = now;
    bool streaming = !app.messages().empty() && app.messages().back().streaming;
    hint = streaming ? RefreshMode::Fast : RefreshMode::Quality;
    if (screen == Screen::Dock) {
        ConvState s = app.state();
        if (s == ConvState::Thinking || s == ConvState::Transcribing || app.error()) {
            screen = Screen::Conversation;  // Antwort im Gesprächsbildschirm zeigen
            Build();
        } else if (dirty & kDirtyState) {
            Build();
        }
        if (screen == Screen::Dock) return;
    }
    if (app.meeting().any() && (screen == Screen::Conversation || screen == Screen::Dock)) {
        screen = Screen::Meeting;  // Assistenten-/Netz-Ansicht darf kurz offen sein, zurück geht es zum Meeting
        Build();
        return;
    }
    if (screen == Screen::Meeting) {
        if (!app.meeting().any()) { screen = Screen::Conversation; Build(); return; }
        if (dirty & (kDirtyMeeting | kDirtyNet)) RefreshMeeting();
        return;
    }
    if (screen == Screen::Assistants && (dirty & kDirtyModels)) { Build(); return; }
    if (screen == Screen::Chats && (dirty & kDirtyChats)) {
        int page = list.obj ? list.Page() : 1;  // „Weitere laden“: auf der Seite bleiben
        Build();
        if (list.obj && page > 1) {
            lv_obj_update_layout(list.obj);
            list.ScrollTo((page - 1) * list.Step());
        }
        return;
    }
    if (screen == Screen::Network && (dirty & kDirtyNet)) { Build(); return; }
    if (screen != Screen::Conversation) {
        if (dirty & kDirtyModels) RefreshStatusBar();
        return;
    }
    if (dirty & kDirtyModels) RefreshStatusBar();
    if (dirty & kDirtyNet) RefreshStatusBar();
    if (dirty & kDirtyMessages) RenderMessages();
    if (dirty & kDirtyImages) RefreshImages();
    if (dirty & (kDirtyFollowUps | kDirtyState | kDirtyMessages | kDirtyQuick)) RenderFollowUps();
    if (dirty & kDirtyState) { RenderState(); RefreshSpeechIcon(); }
    if (dirty & kDirtyError) RenderError();
    UpdatePage();
}

std::string Ui::Impl::ModelName() const {
    if (const ModelInfo* mi = app.current_model()) return mi->name;
    return app.config().model.empty() ? Tr(StrId::Assistant) : app.config().model;
}

lv_obj_t* Ui::Impl::Header(lv_obj_t* parent, const std::string& title, bool closable) {
    lv_obj_t* h = Box(parent);
    lv_obj_set_size(h, kW, 96);
    lv_obj_set_pos(h, 0, kStatusH);
    lv_obj_set_style_pad_hor(h, kPadX, 0);
    lv_obj_t* t = Label(h, title, F().h2, Text());
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
    if (!closable) return h;
    lv_obj_t* close = Button(h, Tr(StrId::Close), false, 170, 60);
    lv_obj_align(close, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(close, [this] {
        screen = dev.docked ? Screen::Dock : Screen::Conversation;
        Build();
    });
    return h;
}

void Ui::Impl::BuildStatusBar(lv_obj_t* parent) {
    lv_obj_t* bar = Box(parent);
    lv_obj_set_size(bar, kW, kStatusH);
    lv_obj_set_style_pad_hor(bar, 24, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(bar, 2, 0);
    lv_obj_set_style_border_color(bar, Line(), 0);

    st_model = Label(bar, "", F().status, Text());
    lv_obj_set_width(st_model, 270);
    lv_label_set_long_mode(st_model, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(st_model, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_flag(st_model, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(st_model, 16);
    OnClick(st_model, [this] { screen = Screen::Assistants; Build(); });

    lv_obj_t* right = Box(bar);
    lv_obj_set_size(right, LV_SIZE_CONTENT, kStatusH);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);
    SetFlexRow(right, 18);
    // Vorlesen an/aus: Lautsprecher-Symbol (gezeichnet, die Schrift hat keine Symbole)
    st_speech = Box(right);
    lv_obj_set_size(st_speech, 34, 26);
    lv_obj_add_flag(st_speech, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(st_speech, 18);
    OnClick(st_speech, [this] {
        app.SetSpeech(!app.config().speech);
        RefreshSpeechIcon();
    });
    st_time = Label(right, "", F().status, Text());
    st_net = Box(right);
    lv_obj_set_size(st_net, LV_SIZE_CONTENT, kStatusH);
    SetFlexRow(st_net, 6);
    lv_obj_add_flag(st_net, LV_OBJ_FLAG_CLICKABLE);
    OnClick(st_net, [this] { screen = Screen::Network; Build(); });
    st_batt = Label(right, "", F().status, Text());
    RefreshStatusBar();
}

void Ui::Impl::RefreshSpeechIcon() {
    if (!st_speech) return;
    static const lv_point_precise_t kBody[] = {{2, 9}, {8, 9}, {15, 3}, {15, 23}, {8, 17}, {2, 17}, {2, 9}};
    static const lv_point_precise_t kWave1[] = {{20, 9}, {22, 13}, {20, 17}};
    static const lv_point_precise_t kWave2[] = {{24, 5}, {28, 13}, {24, 21}};
    static const lv_point_precise_t kX1[] = {{21, 8}, {31, 18}};
    static const lv_point_precise_t kX2[] = {{31, 8}, {21, 18}};
    auto line = [this](const lv_point_precise_t* pts, uint32_t n) {
        lv_obj_t* l = lv_line_create(st_speech);
        lv_line_set_points(l, pts, n);
        lv_obj_set_style_line_width(l, 3, 0);
        lv_obj_set_style_line_color(l, Text(), 0);
        lv_obj_set_style_line_rounded(l, true, 0);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    };
    lv_obj_clean(st_speech);
    line(kBody, 7);
    if (app.config().speech) { line(kWave1, 3); line(kWave2, 3); }
    else { line(kX1, 2); line(kX2, 2); }
}

void Ui::Impl::RefreshStatusBar() {
    if (!st_time) return;
    RefreshSpeechIcon();
    lv_label_set_text(st_model, ("◆  " + ModelName()).c_str());
    lv_label_set_text(st_time, dev.time.c_str());
    lv_obj_clean(st_net);
    switch (app.link()) {
        case NetLink::Wifi:
            Label(st_net, "WLAN", F().small_b, Text());
            SignalBars(st_net, dev.wifi_bars);
            break;
        case NetLink::Cellular:
            Label(st_net, "4G", F().small_b, Text());
            SignalBars(st_net, dev.cell_bars);
            break;
        case NetLink::None:
            Label(st_net, Tr(StrId::NoNetwork), F().small_b, Text());
            break;
    }
    std::string b = dev.battery < 0 ? "" : std::to_string(dev.battery) + " %";
    if (dev.charging && !b.empty()) b += " ↑";
    lv_label_set_text(st_batt, b.c_str());
}

}  // namespace owui::ui
