// SPDX-License-Identifier: MIT
#include "owui_ui/ui.h"

#include <algorithm>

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
    impl_->LoadSettings();
    impl_->power.Activity(0);
    impl_->Build();
    impl_->ApplyHardware(true);
}

const DeviceSettings& Ui::settings() const { return impl_->ds; }
bool Ui::quick_open() const { return impl_->quick != nullptr; }

void Ui::SetUpdater(Updater u) {
    impl_->updater = std::move(u);
    impl_->ota_due = -1;
}
std::string Ui::update_offer() const { return impl_->ota_offer ? impl_->ota_offer->version : std::string(); }
void Ui::EnableHubSync(bool on) {
    impl_->hub_sync_on = on;
    impl_->hub_sync_due = -1;
}
ReportStatus Ui::report_status() const { return impl_->CurrentStatus(); }
void Ui::Impl::SetSettingsFromHub(const DeviceSettings& s) {
    bool font = s.font != ds.font;
    bool start = s.start_tiles != ds.start_tiles || s.start_recent != ds.start_recent;
    bool inbox = s.inbox != ds.inbox || s.inbox_min != ds.inbox_min;
    ds = s;
    SetFontScale(ds.font);
    SaveSettings();
    ApplyHardware();  // Licht und Lautstärke gleich übernehmen
    if (inbox) ApplyInboxSchedule();
    if ((font || (start && screen == Screen::Conversation)) && screen != Screen::Sleep) Build();
}

void Ui::SetSettings(const DeviceSettings& s) { impl_->SetSettingsFromHub(s); }

// Jede Berührung zählt als Bedienung (Licht an, Standby-Uhr neu)
static void TouchActivity(lv_event_t* e) {
    auto* m = static_cast<Ui::Impl*>(lv_event_get_user_data(e));
    bool lit = m->power.LightLevel(m->now) > 0;
    m->power.Activity(m->now);
    if (!lit) m->ApplyHardware();
}

static void TouchActivity(lv_event_t* e);

Ui::~Ui() {
    for (lv_indev_t* i : impl_->watched) lv_indev_remove_event_cb_with_user_data(i, TouchActivity, impl_.get());
    lv_obj_clean(impl_->root);
    lv_obj_remove_event_cb_with_user_data(impl_->root, DockTap, impl_.get());
}

RefreshMode Ui::refresh_hint() const { return impl_->hint; }

Screen Ui::screen() const { return impl_->screen; }

void Ui::Show(Screen s) {
    if (s == Screen::Keyboard && impl_->ta && !impl_->kb_search && !impl_->kb_note_search && !impl_->kb_workshop &&
        impl_->screen == Screen::Keyboard)
        impl_->kb_draft = lv_textarea_get_text(impl_->ta);
    if (s == Screen::Chats) { impl_->OpenChats(); return; }  // Liste frisch laden
    if (s == Screen::Notes) { impl_->OpenNotes(); return; }
    if (s == Screen::Library) { impl_->OpenLibrary(); return; }
    if (s == Screen::Workshop) { impl_->OpenWorkshop(); return; }
    if (s == Screen::Inbox) { impl_->OpenInbox(); return; }
    if (s == Screen::Reminders) { impl_->OpenReminders(); return; }
    impl_->screen = s;
    impl_->Build();
}

void Ui::Relayout() { impl_->Build(); }

void Ui::OnEdgeTouch(int x, int y) { impl_->app.AddEdgeTouch(x, y); }

void Ui::SetPowerReading(const DeviceStatus& s) {
    impl_->dev.power_known = s.power_known;
    impl_->dev.battery_ma = s.battery_ma;
    impl_->dev.battery_mv = s.battery_mv;
    impl_->dev.standby = s.standby;
}

void Ui::SetDeviceStatus(const DeviceStatus& s) {
    bool dock_changed = s.docked != impl_->dev.docked;
    bool setup_changed = s.setup_note != impl_->dev.setup_note || s.setup_failed != impl_->dev.setup_failed;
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
    if (impl_->screen == Screen::Setup && setup_changed) {
        impl_->Build();  // Fortschritt der Einrichtung
        return;
    }
    impl_->hint = RefreshMode::Fast;
    impl_->RefreshStatusBar();
}

void Ui::OnAppChange(uint32_t dirty) {
    impl_->pending |= dirty;
    // Zustandswechsel und Fehler sofort zeigen (Reaktionszeit); Streaming-Text gebündelt in Tick()
    if (dirty & (kDirtyState | kDirtyError | kDirtyModels | kDirtyNet | kDirtyChats | kDirtyMeeting | kDirtyNotes |
                 kDirtyBooks | kDirtyNotice | kDirtyPhoto | kDirtyWorkshop | kDirtyInbox)) {
        impl_->Apply(impl_->pending);
        impl_->pending = 0;
    }
}

void Ui::Tick(int64_t now_ms) {
    Impl& m = *impl_;
    m.now = now_ms;
    m.TickHubSync();
    m.TickOta();
    if (!m.ticked) {  // Leerlauf zählt ab dem ersten Takt, nicht ab Uhrzeit 0
        m.ticked = true;
        m.power.Activity(now_ms);
    }
    // Touch-Eingaben beobachten (Eingabegeräte entstehen evtl. erst nach der UI)
    for (lv_indev_t* i = lv_indev_get_next(nullptr); i; i = lv_indev_get_next(i)) {
        if (std::find(m.watched.begin(), m.watched.end(), i) != m.watched.end()) continue;
        m.watched.push_back(i);
        lv_indev_add_event_cb(i, TouchActivity, LV_EVENT_PRESSED, impl_.get());
    }
    // Tasten halten: nach 0,7 s (POWER 2 s) die Halten-Belegung, Lautstärketasten wiederholen
    for (int k = 0; k < 7; ++k) {
        if (m.key_down[k] < 0 || static_cast<Key>(k) == Key::Talk) continue;
        int64_t held = now_ms - m.key_down[k];
        int64_t need = static_cast<Key>(k) == Key::Power ? 2000 : 700;
        if (!m.key_long[k] && held >= need) {
            m.key_long[k] = true;
            m.key_repeat = now_ms + 400;
            m.KeyLong(static_cast<Key>(k));
        } else if (m.key_long[k] && (static_cast<Key>(k) == Key::VolUp || static_cast<Key>(k) == Key::VolDown) &&
                   now_ms >= m.key_repeat) {
            m.key_repeat = now_ms + 400;
            m.KeyLong(static_cast<Key>(k));
        }
    }
    // Licht und Standby
    ConvState cs = m.app.state();
    m.power.SetDocked(m.dev.docked);
    m.power.SetBusy((cs != ConvState::Idle && cs != ConvState::Error) || m.app.meeting().active);
    if (m.screen != Screen::Sleep && m.power.ShouldSleep(now_ms)) m.GoToSleep();
    m.ApplyHardware();
    if (m.toast_box && now_ms >= m.toast_hide) {
        lv_obj_delete(m.toast_box);
        m.toast_box = nullptr;
        m.hint = RefreshMode::Fast;
    }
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

int Ui::page() const {
    if (impl_->screen == Screen::Reader && impl_->ReaderPageView() && !impl_->reader_pages.empty())
        return impl_->reader_page + 1;  // Seitenansicht: Seitenbild im Kapitel
    return impl_->content ? impl_->pager.Page() : (impl_->list.obj ? impl_->list.Page() : 1); }
int Ui::page_count() const {
    if (impl_->screen == Screen::Reader && impl_->ReaderPageView() && !impl_->reader_pages.empty())
        return static_cast<int>(impl_->reader_pages.size());
    return impl_->content ? impl_->pager.Count() : (impl_->list.obj ? impl_->list.Count() : 1); }

void Ui::SetKeyboardText(const std::string& text) {
    impl_->kb_draft = text;
    if (impl_->ta) {
        lv_textarea_set_text(impl_->ta, text.c_str());
        impl_->RefreshSuggestions();
    }
}

const std::vector<std::string>& Ui::suggestions() const { return impl_->sugg_words; }

std::string Ui::keyboard_text() const {
    return impl_->ta ? std::string(lv_textarea_get_text(impl_->ta)) : impl_->kb_draft;
}

bool Ui::ChooseSuggestion(size_t index) {
    if (!impl_->Typing() || !impl_->ta || index >= impl_->sugg_words.size()) return false;
    std::string w = impl_->sugg_words[index];
    impl_->ChooseWord(w);
    return true;
}

bool Ui::OpenReader(const std::string& msg_id) {
    const auto& msgs = impl_->app.messages();
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (it->role == "assistant" && !it->streaming && (msg_id.empty() ? it->text.size() >= Impl::kReaderMinChars : it->id == msg_id)) {
            impl_->OpenReader(it->id);
            return true;
        }
    return false;
}

bool Ui::ReaderReadAloud() {
    if (impl_->screen != Screen::Reader) return false;
    impl_->ReaderReadAloud();
    return true;
}

bool Ui::OpenSources() {
    const auto& msgs = impl_->app.messages();
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (!it->sources.empty()) {
            impl_->OpenSources(it->id);
            return true;
        }
    return false;
}

bool Ui::KeyboardInput(const std::string& utf8) {
    if (!impl_->Typing() || !impl_->ta) return false;
    impl_->hint = RefreshMode::Fast;
    lv_textarea_add_text(impl_->ta, utf8.c_str());
    impl_->RefreshSuggestions();
    return true;
}

bool Ui::KeyboardBackspace() {
    if (!impl_->Typing() || !impl_->ta) return false;
    impl_->hint = RefreshMode::Fast;
    lv_textarea_delete_char(impl_->ta);
    impl_->RefreshSuggestions();
    return true;
}

bool Ui::KeyboardSubmit() {
    if (!impl_->Typing() || !impl_->ta) return false;
    impl_->SubmitKeyboard();
    return true;
}

// Bluetooth-Tastatur / Seitenwender: Text geht ins Textfeld (öffnet es im Gespräch), Pfeile und
// Bildtasten blättern, Esc wirkt wie HOME, Play/Pause fragt freihändig.
bool Ui::OnHid(const HidEvent& ev) {
    Impl& m = *impl_;
    auto tap = [this](Key k) { OnKey(k, true); OnKey(k, false); };
    if (m.screen == Screen::Sleep) { tap(Key::Home); return true; }  // weckt nur auf
    bool typing = m.Typing();
    switch (ev.key) {
        case HidKey::Text:
            if (!typing) {
                if (m.screen != Screen::Conversation) return false;
                Show(Screen::Keyboard);
            }
            return KeyboardInput(ev.text);
        case HidKey::Backspace: return KeyboardBackspace();
        case HidKey::Enter: return KeyboardSubmit();
        case HidKey::Escape: tap(Key::Home); return true;
        case HidKey::PageDown: case HidKey::Down: case HidKey::Right:
            if (typing && ev.key != HidKey::PageDown) return false;
            tap(Key::Next);
            return true;
        case HidKey::PageUp: case HidKey::Up: case HidKey::Left:
            if (typing && ev.key != HidKey::PageUp) return false;
            tap(Key::Prev);
            return true;
        case HidKey::VolUp: tap(Key::VolUp); return true;
        case HidKey::VolDown: tap(Key::VolDown); return true;
        case HidKey::PlayPause:
            m.power.Activity(m.now);
            if (m.app.state() == ConvState::Listening) m.app.PttUp();
            else m.app.HandsFree();
            return true;
        default: return false;
    }
}

// Tastenbelegung (siehe auch Bildschirm „Tastenbelegung“ und docs/bedienung.md):
//   BOOT   halten = sprechen · im Meeting kurz = Pause/Weiter
//   HOME   kurz = zurück/stoppen · halten = Schnelleinstellungen
//   ‹ ›    kurz = blättern · halten = Anfang/Ende
//   + −    kurz = Lautstärke · halten = Licht (wiederholt)
//   POWER  kurz = Standby/aufwecken · 2 s = Ausschalten-Menü
// Im Standby weckt jede Taste nur auf (der Druck löst sonst nichts aus).
void Ui::OnKey(Key k, bool pressed) {
    Impl& m = *impl_;
    int i = static_cast<int>(k);
    if (i < 0 || i >= 7) return;
    m.power.Activity(m.now);
    if (m.screen == Screen::Sleep) {
        if (pressed) { m.Wake(); m.key_swallow[i] = true; }
        else m.key_swallow[i] = false;
        return;
    }
    if (m.key_swallow[i]) { if (!pressed) m.key_swallow[i] = false; return; }
    m.ApplyHardware();
    if (k == Key::Talk) {
        if (m.screen == Screen::Meeting) {  // kurz drücken: Pause/Weiter
            if (pressed) { m.key_down[i] = m.now; return; }
            bool shortp = m.key_down[i] >= 0 && m.now - m.key_down[i] < 700;
            m.key_down[i] = -1;
            const MeetingState& mt = m.app.meeting();
            if (shortp && mt.active) m.app.MeetingPause(!mt.paused);
            return;
        }
        if (pressed) {
            m.CloseQuick();
            if (m.Typing()) {  // auf der Tastatur: diktieren statt senden
                m.app.PttDown(true);
                return;
            }
            if (m.screen == Screen::Reader && m.reader_kind == Impl::ReaderKind::Inbox) {
                const InboxItem* it = m.app.inbox_item(m.reader_msg);
                if (it && it->CanReply()) {  // Kanalnachricht: Antwort diktieren (landet im Antwortfeld)
                    m.ReplyToInbox(m.reader_msg);
                    m.app.PttDown(true);
                    return;
                }
            }
            if (m.screen != Screen::Conversation && m.screen != Screen::Dock) Show(Screen::Conversation);
            m.app.PttDown();
        } else {
            m.app.PttUp();
        }
        return;
    }
    // Blättern reagiert sofort beim Drücken (Lesegerät), Halten springt zusätzlich an Anfang/Ende.
    // Die übrigen Tasten wirken beim Loslassen, weil Halten bei ihnen etwas anderes bedeutet.
    bool page_key = k == Key::Next || k == Key::Prev;
    if (pressed) {
        m.key_down[i] = m.now;
        m.key_long[i] = false;
        if (page_key) m.KeyShort(k);
        return;
    }
    if (page_key) { m.key_down[i] = -1; m.key_long[i] = false; return; }
    bool was_long = m.key_long[i];
    bool was_down = m.key_down[i] >= 0;
    m.key_down[i] = -1;
    m.key_long[i] = false;
    if (!was_long && was_down) m.KeyShort(k);
}

void Ui::Impl::KeyShort(Key k) {
    ConvState st = app.state();
    switch (k) {
        case Key::Home:
            if (quick) { CloseQuick(); return; }
            if (screen == Screen::Meeting) return;  // nur über Beenden/Verwerfen verlassen
            if (app.error()) { app.DismissError(); return; }
            if (st != ConvState::Idle && st != ConvState::Error) { app.Cancel(); return; }
            if (screen == Screen::Keys) { screen = Screen::Settings; Build(); return; }
            if (screen == Screen::Sources) { CloseSources(); return; }
            if (screen == Screen::Reader) {
                if (app.reading_aloud()) { ReaderReadAloud(); return; }
                CloseReader();
                return;
            }
            if (screen != Screen::Conversation) { screen = HomeScreen(); Build(); }
            else if (dev.docked) { screen = Screen::Dock; Build(); }
            else if (!app.messages().empty()) {
                // aus dem Chat zum Start; der Chat steht dort unter „Weiter“ (HOME zweimal öffnet ihn wieder)
                app.NewChat();
                last_home_ms = -1;
                return;
            }
            else if (last_home_ms >= 0 && now - last_home_ms < 700) {
                // HOME zweimal auf dem Start: weiter im zuletzt geänderten Chat
                const ChatSummary* top = nullptr;
                for (const auto& c : app.chats())
                    if (!top || c.updated_at > top->updated_at) top = &c;
                if (top) app.OpenChat(top->id);
                last_home_ms = -1;
                return;
            }
            last_home_ms = now;
            return;
        case Key::Next:
        case Key::Prev: {
            if (quick) return;
            if (screen == Screen::Reader) { ReaderTurn(k == Key::Next); return; }  // Buch: auch ins nächste Kapitel
            Pager* p = content ? &pager : (list.obj ? &list : nullptr);
            if (!p) return;
            follow_anchor = false;  // selbst geblättert: Seite nicht mehr an der Frage festhalten
            int before = p->Page();
            k == Key::Next ? p->Next() : p->Prev();
            if (p->Page() != before) RequestFull();  // Seitenwechsel: sauberes Bild
            UpdatePage();
            return;
        }
        case Key::VolUp: ChangeVolume(DeviceSettings::kStep); return;
        case Key::VolDown: ChangeVolume(-DeviceSettings::kStep); return;
        case Key::Power: GoToSleep(); return;
        default: return;
    }
}

void Ui::Impl::KeyLong(Key k) {
    switch (k) {
        case Key::Home:
            if (screen == Screen::Meeting) return;
            quick ? CloseQuick() : OpenQuick();
            return;
        case Key::Next:
        case Key::Prev: {
            Pager* p = content ? &pager : (list.obj ? &list : nullptr);
            if (!p) return;
            follow_anchor = false;
            k == Key::Next ? p->Last() : p->ScrollTo(0);
            RequestFull();
            UpdatePage();
            return;
        }
        case Key::VolUp: ChangeLight(DeviceSettings::kStep); return;
        case Key::VolDown: ChangeLight(-DeviceSettings::kStep); return;
        case Key::Power:
            CloseQuick();
            screen = Screen::PowerMenu;
            Build();
            return;
        default: return;
    }
}

// ---------------------------------------------------------------- Aufbau

void Ui::Impl::Build() {
    lv_obj_clean(root);
    quick = quick_sheet = toast_box = nullptr;
    rem_card = nullptr;
    lookup_box = nullptr;
    rem_card_id.clear();
    content = nullptr;
    followups = strip = strip_label = strip_stop = strip_refresh = page_label = listen = error_box = talk_label = nullptr;
    st_time = st_net = st_batt = st_model = st_speech = nullptr;
    ta = kb = sugg = nullptr;
    reader_col = reader_bar = reader_speak = reader_timer = reader_head = nullptr;
    sugg_words.clear();
    sugg_shown.clear();
    list.obj = nullptr;
    pager.obj = nullptr;
    msg_views.clear();
    msg_first = -1;
    older_btn = nullptr;
    img_views.clear();
    mt_time = mt_status = mt_progress = mt_text = nullptr;
    tail = nullptr;
    anchor_idx = -1;
    follow_anchor = false;
    last_user_id.clear();
    followups_key.clear();
    hint = RefreshMode::Quality;
    if (!soft_build) RequestFull();
    if (screen != Screen::Keyboard) {
        kb_search = kb_note_search = false;
        kb_workshop = 0;
    }
    switch (screen) {
        case Screen::Conversation: BuildConversation(); break;
        case Screen::Keyboard: BuildKeyboard(); app.WarmUp(); break;
        case Screen::Assistants: BuildAssistants(); break;
        case Screen::Network: BuildNetwork(); break;
        case Screen::Dock: BuildDock(); break;
        case Screen::Setup: BuildSetup(); break;
        case Screen::Chats: BuildChats(); break;
        case Screen::Image: BuildImageViewer(); break;
        case Screen::Meeting: BuildMeeting(); break;
        case Screen::Settings: BuildSettings(); break;
        case Screen::Keys: BuildKeys(); break;
        case Screen::Sleep: BuildSleep(); break;
        case Screen::PowerMenu: BuildPowerMenu(); break;
        case Screen::Sources: BuildSources(); break;
        case Screen::Reader: BuildReader(); break;
        case Screen::Notes: BuildNotes(); break;
        case Screen::NoteEdit: BuildKeyboard(); break;
        case Screen::Library: BuildLibrary(); break;
        case Screen::Workshop: BuildWorkshop(); break;
        case Screen::Inbox: BuildInbox(); break;
        case Screen::Reminders: BuildReminders(); break;
        case Screen::AudioTest: BuildAudioTest(); break;
        case Screen::EdgeKeys: BuildEdgeKeys(); break;
    }
    if (app.lookup().open) {  // Wörterbuch-Fenster gehört zum Reader
        if (screen == Screen::Reader) ShowLookup();
        else app.CloseLookup();
    }
    ReminderCard();  // fällige Erinnerung bleibt über jedem Bildschirm
    // Zurück im offenen Chat (aus Liste, Reader, Standby …): Stand aus OpenWebUI still nachladen
    if (screen == Screen::Conversation && built_screen != Screen::Conversation) app.RefreshChat();
    built_screen = screen;
}

void Ui::Impl::Apply(uint32_t dirty) {
    last_render = now;
    bool streaming = !app.messages().empty() && app.messages().back().streaming;
    hint = streaming ? RefreshMode::Fast : RefreshMode::Quality;
    InboxChanged(dirty);  // Hinweis, Zähler, Standby-Bild (auch im Dock)
    RemindersChanged(dirty);
    DiagChanged(dirty);
    if (dirty & kDirtyLookup) ShowLookup();
    AudiobookChanged(dirty);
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
    if (dirty & kDirtyNotice) {  // z. B. „Notiz gespeichert“
        std::string n = app.TakeNotice();
        if (!n.empty()) ShowToast(n);
    }
    // Bilder außerhalb des Gesprächs (Reader: Abbildungen, Seitenbilder) nachzeichnen, sobald sie geladen sind
    if (screen != Screen::Conversation && (dirty & kDirtyImages) && !img_views.empty()) RefreshImages();
    if (screen == Screen::Reader && (dirty & (kDirtyNotes | kDirtyBooks))) {
        // Text kam an (Kapitel geladen, Notiz vollständig): neu aufbauen, Seite halten
        if (!reader_col || reader_kind == ReaderKind::Note) {
            int page = list.obj && reader_col ? list.Page() : 0;
            if (page > 1 && !reader_jump) reader_jump = page;
            Build();
        }
        return;
    }
    if (screen == Screen::Notes && (dirty & kDirtyNotes)) { RebuildNotes(); return; }
    if (screen == Screen::Library && (dirty & kDirtyBooks)) { Build(); return; }
    if (screen == Screen::Workshop && (dirty & kDirtyWorkshop)) { RebuildWorkshop(); return; }
    if (screen == Screen::Settings && (dirty & kDirtyWorkshop)) { Rebuild(); return; }  // Eintrag ein/aus
    if (screen == Screen::Conversation && (dirty & kDirtyWorkshop)) RenderFollowUps();  // Startkachel, Zähler
    if (dirty & kDirtyPhoto) {
        if (screen == Screen::Keyboard && !kb_search && !kb_note_search && !kb_workshop && ta) {
            kb_draft = lv_textarea_get_text(ta);
            Build();
            return;
        }
        if (screen == Screen::Conversation && app.messages().empty()) { Build(); return; }
        if (app.photo()) ShowToast(Tr(StrId::PhotoReady));  // sonst nicht zu sehen: kurz Bescheid geben
    }
    if (screen == Screen::Keyboard || screen == Screen::NoteEdit) {
        if (dirty & kDirtyDictation) InsertDictation(app.TakeDictation());
        if (dirty & (kDirtyFollowUps | kDirtyState)) RefreshSuggestions();
        if ((dirty & kDirtyError) && app.error()) {  // z. B. nichts verstanden: kurz zeigen, Tastatur bleibt
            ShowToast(Tr(app.error()->id));
            app.DismissError();
        }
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
    if (dirty & (kDirtyFollowUps | kDirtyState | kDirtyMessages | kDirtyQuick | kDirtyChats)) RenderFollowUps();
    if (dirty & kDirtyState) { RenderState(); RefreshSpeechIcon(); }
    else if (dirty & kDirtyMessages) RenderState();  // Chat geladen oder geleert: Knopf „Aktualisieren“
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
        if (screen == Screen::Sources) { CloseSources(); return; }
        if (screen == Screen::Library && !lib_toc.empty()) { lib_toc.clear(); Build(); return; }
        if (screen == Screen::Library && !lib_dir.empty()) { lib_dir = ParentFolder(lib_dir); Build(); return; }
        if (screen == Screen::Workshop && ws_detail) {  // Aufgabe → Liste
            ws_detail = ws_qr = ws_accept_armed = false;
            app.CloseWorkshopTask();
            app.LoadWorkshop();
            Build();
            return;
        }
        // Unterseiten der Einstellungen führen zurück in die Einstellungen
        screen = (screen == Screen::Keys || from_settings) && screen != Screen::Settings ? Screen::Settings : HomeScreen();
        if (screen != Screen::Settings) from_settings = false;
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
    // Uhrzeit und Akku antippen: Schnelleinstellungen (wie das Kontrollzentrum oben rechts)
    for (lv_obj_t* o : {st_time, st_batt}) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(o, 16);
        OnClick(o, [this] { quick ? CloseQuick() : OpenQuick(); });
    }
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
            Label(st_net, Tr(StrId::WifiNetwork), F().small_b, Text());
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
