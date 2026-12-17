// SPDX-License-Identifier: MIT
// Assistenten, Netzwerk, Dock und Einrichtung.
#include <cstdio>
#include <ctime>

#include "owui/provisioning.h"
#include "owui/sentence_splitter.h"
#include "ui_impl.h"

namespace owui::ui {
lv_obj_t* ListBox(lv_obj_t* root, int y) {
    lv_obj_t* l = Box(root);
    lv_obj_set_pos(l, 0, y);
    lv_obj_set_size(l, kW, kH - y);
    lv_obj_set_style_pad_hor(l, kPadX, 0);
    lv_obj_set_style_pad_bottom(l, 24, 0);
    SetFlexCol(l, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(l, LV_DIR_NONE);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    return l;
}

lv_obj_t* Section(lv_obj_t* parent, const char* title) {
    lv_obj_t* l = Label(parent, title, F().small_b, Muted());
    lv_obj_set_style_pad_top(l, 22, 0);
    lv_obj_set_style_pad_bottom(l, 6, 0);
    return l;
}

lv_obj_t* Row(lv_obj_t* parent) {
    lv_obj_t* r = Box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(r, 18, 0);
    lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(r, 2, 0);
    lv_obj_set_style_border_color(r, Line(), 0);
    lv_obj_set_style_bg_color(r, Wash(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    return r;
}

namespace {

std::string FormatBytes(uint64_t b) {
    char buf[32];
    if (b >= (1ull << 30)) std::snprintf(buf, sizeof buf, "%.1f GB", static_cast<double>(b) / (1ull << 30));
    else std::snprintf(buf, sizeof buf, "%.0f MB", static_cast<double>(b) / (1ull << 20));
    return buf;
}

}  // namespace

void Ui::Impl::BuildAssistants() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::ChooseAssistant));
    list.obj = ListBox(root, kStatusH + 96);
    bool any_assist = false, any_model = false;
    for (const auto& m : app.models()) (m.is_assistant ? any_assist : any_model) = true;
    for (int pass = 0; pass < 2; ++pass) {
        bool assist = pass == 0;
        if (assist ? !any_assist : !any_model) continue;
        Section(list.obj, Tr(assist ? StrId::Assistants : StrId::Models));
        for (const auto& m : app.models()) {
            if (m.is_assistant != assist) continue;
            lv_obj_t* r = Row(list.obj);
            lv_obj_t* name = Label(r, m.name, F().body_b, Ink());
            lv_obj_set_width(name, kW - 2 * kPadX - 70);
            lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
            if (!m.description.empty()) {
                lv_obj_t* d = Label(r, m.description, F().small, Muted());
                lv_obj_set_width(d, kW - 2 * kPadX - 70);
                lv_obj_set_pos(d, 0, 38);
                lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_DOTS);
            }
            if (m.id == app.config().model) {
                lv_obj_t* check = Label(r, "✓", F().h1, Ink());
                lv_obj_align(check, LV_ALIGN_RIGHT_MID, 0, 0);
            }
            std::string id = m.id;
            OnClick(r, [this, id] {
                app.SelectModel(id);
                screen = Screen::Conversation;
                Build();
            });
        }
    }
    if (app.models().empty()) Label(list.obj, Tr(StrId::InstanceUnreachable), F().body, Muted());
}

// Relatives Datum für die Chat-Liste: Uhrzeit (heute), „Gestern“, sonst TT.MM.(JJJJ)
std::string ChatDate(int64_t ts, int64_t now) {
    if (ts <= 0) return "";
    if (ts > 100000000000LL) ts /= 1000000000;  // OpenWebUI liefert teils Nanosekunden
    std::time_t t = static_cast<std::time_t>(ts), n = static_cast<std::time_t>(now);
    std::tm a{}, b{};
    localtime_r(&t, &a);
    localtime_r(&n, &b);
    char buf[32];
    std::tm y = b;
    y.tm_mday -= 1;
    std::time_t yt = std::mktime(&y);
    std::tm yd{};
    localtime_r(&yt, &yd);
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
        std::snprintf(buf, sizeof buf, "%s, %02d:%02d", Tr(StrId::Today), a.tm_hour, a.tm_min);
    } else if (a.tm_year == yd.tm_year && a.tm_yday == yd.tm_yday) {
        std::snprintf(buf, sizeof buf, "%s", Tr(StrId::Yesterday));
    } else if (a.tm_year == b.tm_year) {
        std::snprintf(buf, sizeof buf, "%02d.%02d.", a.tm_mday, a.tm_mon + 1);
    } else {
        std::snprintf(buf, sizeof buf, "%02d.%02d.%04d", a.tm_mday, a.tm_mon + 1, a.tm_year + 1900);
    }
    return buf;
}

void Ui::Impl::OpenChats() {
    chat_menu_id.clear();
    chat_delete_armed = false;
    app.LoadChats();
    screen = Screen::Chats;
    Build();
}

void Ui::Impl::RebuildChats() {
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

void Ui::Impl::BuildChats() {
    BuildStatusBar(root);
    lv_obj_t* head = Header(root, Tr(StrId::Chats));
    lv_obj_t* find = Button(head, Tr(StrId::Search), false, 170, 60);
    lv_obj_align(find, LV_ALIGN_RIGHT_MID, -186, 0);
    OnClick(find, [this] {
        kb_search = true;
        screen = Screen::Keyboard;
        Build();
    });
    list.obj = ListBox(root, kStatusH + 96);

    const std::string& query = app.chat_query();
    if (query.empty()) {
        lv_obj_t* nw = Row(list.obj);
        lv_obj_t* plus = Label(nw, "+  " + std::string(Tr(StrId::NewChatLong)), F().body_b, Ink());
        lv_obj_align(plus, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(nw, [this] {
            app.NewChat();
            screen = Screen::Conversation;
            Build();
        });
        if (app.chats_offline() > 0) {  // ohne Netz: gespeicherte Liste
            lv_obj_t* l = Label(list.obj, app.OfflineLabel(app.chats_offline()), F().small, Muted());
            lv_obj_set_style_pad_ver(l, 10, 0);
        }
    } else {
        // Suchbegriff mit ✕ zum Zurücksetzen
        lv_obj_t* r = Row(list.obj);
        char buf[300];
        std::snprintf(buf, sizeof buf, Tr(StrId::SearchFor), query.c_str());
        lv_obj_t* t = Label(r, buf, F().body_b, Ink());
        lv_obj_set_size(t, kW - 2 * kPadX - 230, 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* x = Button(r, Tr(StrId::AllChats), false, 210, 60);
        lv_obj_align(x, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(x, [this] {
            chat_menu_id.clear();
            app.SearchChats("");
            Build();
        });
    }

    const auto& chats = app.chats();
    int64_t now = app.unix_now();
    bool any_pinned = false;
    for (const auto& c : chats) any_pinned = any_pinned || c.pinned;
    bool in_pinned = false, other_started = false;
    for (const auto& c : chats) {
        if (query.empty() && any_pinned) {  // Abschnitte nur ohne Suche
            if (c.pinned && !in_pinned) { Section(list.obj, Tr(StrId::PinnedChats)); in_pinned = true; }
            if (!c.pinned && !other_started) { Section(list.obj, Tr(StrId::OtherChats)); other_started = true; }
        }
        lv_obj_t* r = Row(list.obj);
        bool current = c.id == app.chat_id();
        bool open_menu = c.id == chat_menu_id;
        int title_w = kW - 2 * kPadX - 96 - (current ? 48 : 0);
        lv_obj_t* t = Label(r, c.title.empty() ? "…" : c.title, F().body_b, Ink());
        lv_obj_set_size(t, title_w, 34);  // eine Zeile, Rest als …
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        std::string date = ChatDate(c.updated_at, now);
        if (c.pinned && (!query.empty() || !any_pinned)) date += " · " + std::string(Tr(StrId::PinnedChats));
        lv_obj_t* d = Label(r, date, F().small, Muted());
        lv_obj_set_pos(d, 0, 40);
        if (current) {
            lv_obj_t* check = Label(r, "✓", F().h1, Ink());
            lv_obj_align(check, LV_ALIGN_RIGHT_MID, -96, 0);
        }
        std::string id = c.id;
        lv_obj_t* more = Button(r, "…", open_menu, 80, 60);
        lv_obj_align(more, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(more, [this, id] {
            chat_menu_id = chat_menu_id == id ? std::string() : id;
            chat_delete_armed = false;
            RebuildChats();
        });
        OnClick(r, [this, id, current] {
            chat_menu_id.clear();
            if (!current) app.OpenChat(id);
            screen = Screen::Conversation;
            Build();
        });
        if (open_menu) {
            // Aktionen direkt unter dem Chat: Anpinnen/Lösen · Löschen (zweiter Tipp bestätigt)
            lv_obj_t* acts = Row(list.obj);
            SetFlexRow(acts, 12);
            lv_obj_t* pin = Button(acts, Tr(c.pinned ? StrId::Unpin : StrId::Pin), false, 180, 64);
            OnClick(pin, [this, id] {
                chat_menu_id.clear();
                app.TogglePinChat(id);
                RebuildChats();
            });
            lv_obj_t* del = Button(acts, Tr(chat_delete_armed ? StrId::DeleteConfirm : StrId::Delete),
                                   chat_delete_armed, 228, 64);
            OnClick(del, [this, id] {
                if (!chat_delete_armed) {
                    chat_delete_armed = true;
                    RebuildChats();
                    return;
                }
                chat_menu_id.clear();
                chat_delete_armed = false;
                app.DeleteChat(id);
                RebuildChats();
            });
            lv_obj_t* cancel = Button(acts, Tr(StrId::Cancel), false, 188, 64);
            OnClick(cancel, [this] {
                chat_menu_id.clear();
                chat_delete_armed = false;
                RebuildChats();
            });
        }
    }
    if (app.chats_loading()) {
        lv_obj_t* l = Label(list.obj, Tr(StrId::Loading), F().body, Muted());
        lv_obj_set_style_pad_top(l, 24, 0);
    } else if (chats.empty()) {
        lv_obj_t* l = Label(list.obj, Tr(query.empty() ? StrId::NoChats : StrId::NothingFound), F().body, Muted());
        lv_obj_set_style_pad_top(l, 24, 0);
    } else if (app.chats_more()) {
        lv_obj_t* r = Row(list.obj);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_NONE, 0);
        lv_obj_t* more = Button(r, Tr(StrId::LoadMore), false, 300, 64);
        lv_obj_center(more);
        OnClick(more, [this] { app.LoadChats(true); });
    }
}

void Ui::Impl::BuildNetwork() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::Network));
    list.obj = ListBox(root, kStatusH + 96);
    const AppConfig& cfg = app.config();

    Section(list.obj, Tr(StrId::Connection));
    struct Opt { NetMode mode; StrId label; };
    for (Opt o : {Opt{NetMode::Auto, StrId::NetworkAuto}, Opt{NetMode::WifiOnly, StrId::WifiOnly},
                  Opt{NetMode::CellularOnly, StrId::CellularOnly}}) {
        if (o.mode == NetMode::CellularOnly && !dev.cellular_present) continue;
        lv_obj_t* r = Row(list.obj);
        lv_obj_t* radio = Label(r, cfg.net_mode == o.mode ? "●" : "○", F().h2, Ink());
        lv_obj_align(radio, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* l = Label(r, Tr(o.label), F().body, Ink());
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 50, 0);
        NetMode mode = o.mode;
        OnClick(r, [this, mode] { app.SetNetMode(mode); });
    }

    auto card = [&](const char* title, const std::string& name, bool up, bool active, int bars) {
        lv_obj_t* r = Row(list.obj);
        lv_obj_t* t = Label(r, title, F().body_b, Ink());
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 0);
        std::string sub = name.empty() ? "" : name + "  ·  ";
        sub += up ? (active ? Tr(StrId::Connected) : Tr(StrId::Standby)) : Tr(StrId::NotConnected);
        lv_obj_t* s = Label(r, sub, F().small, Muted());
        lv_obj_set_pos(s, 0, 40);
        lv_obj_t* b = SignalBars(r, up ? bars : 0);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    };
    Section(list.obj, Tr(StrId::Network));
    NetLink link = app.link();
    card(Tr(StrId::WifiNetwork), dev.ssid, !dev.ssid.empty(), link == NetLink::Wifi, dev.wifi_bars);
    if (dev.cellular_present)
        card(Tr(StrId::Cellular), dev.operator_name, dev.cell_bars > 0, link == NetLink::Cellular, dev.cell_bars);

    Section(list.obj, Tr(StrId::DataSaver));
    {
        lv_obj_t* r = Row(list.obj);
        const char* state = cfg.data_saver == DataSaver::Auto ? Tr(StrId::NetworkAuto)
                            : cfg.data_saver == DataSaver::On ? "An"
                                                              : "Aus";
        if (GetUiLang() == UiLang::En && cfg.data_saver != DataSaver::Auto)
            state = cfg.data_saver == DataSaver::On ? "On" : "Off";
        lv_obj_t* l = Label(r, Tr(StrId::DataSaver), F().body, Ink());
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* v = Label(r, state, F().body_b, Ink());
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(r, [this] {
            DataSaver next = app.config().data_saver == DataSaver::Auto ? DataSaver::On
                             : app.config().data_saver == DataSaver::On ? DataSaver::Off
                                                                        : DataSaver::Auto;
            app.SetDataSaver(next);
        });
    }
    if (dev.cellular_present) {
        lv_obj_t* r = Row(list.obj);
        lv_obj_t* l = Label(r, Tr(StrId::DataUsedThisMonth), F().body, Ink());
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        const DataUsage& u = app.data_usage();
        lv_obj_t* v = Label(r, FormatBytes(u.used(u.month())), F().body_b, Ink());
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

void Ui::Impl::BuildDock() {
    // Oben rechts: Angedockt · Akku
    lv_obj_t* top = Box(root);
    lv_obj_set_size(top, kW, kStatusH);
    lv_obj_set_style_pad_hor(top, 24, 0);
    std::string st = Tr(StrId::Docked);
    if (dev.battery >= 0) st += "  ·  " + std::to_string(dev.battery) + " %" + (dev.charging ? std::string(" ") + Tr(StrId::Charging) : "");
    lv_obj_t* s = Label(top, st, F().status, Muted());
    lv_obj_align(s, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_t* m = Label(top, "◆  " + ModelName(), F().status, Text());
    lv_obj_align(m, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t* clock = Label(root, dev.time, F().clock, Ink());
    lv_obj_align(clock, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_t* date = Label(root, dev.date, F().h2, Muted());
    lv_obj_align(date, LV_ALIGN_TOP_MID, 0, 340);

    // Letzte Antwort (Kurzfassung)
    const auto& msgs = app.messages();
    std::string last;
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (it->role == "assistant" && !it->text.empty()) { last = it->text; break; }
    if (!last.empty()) {
        lv_obj_t* box = Box(root);
        lv_obj_set_size(box, kW - 2 * kPadX, LV_SIZE_CONTENT);
        lv_obj_align(box, LV_ALIGN_TOP_MID, 0, 450);
        lv_obj_set_style_border_side(box, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(box, 2, 0);
        lv_obj_set_style_border_color(box, Line(), 0);
        lv_obj_set_style_pad_top(box, 22, 0);
        SetFlexCol(box, 10);
        Label(box, Tr(StrId::LastAnswer), F().small_b, Muted());
        std::string clean;
        for (char c : StripMarkdownForSpeech(last)) {
            if (c == '\n') c = ' ';
            if (c == ' ' && (clean.empty() || clean.back() == ' ')) continue;
            clean += c;
        }
        lv_obj_t* t = Label(box, clean, F().body, Text());
        lv_obj_set_width(t, lv_pct(100));
        lv_obj_set_height(t, 3 * 34);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    }

    // Großer Sprechknopf; Tippen irgendwo startet bzw. beendet das Zuhören
    bool listening = app.state() == ConvState::Listening;
    lv_obj_t* btn = Box(root);
    lv_obj_set_size(btn, 220, 220);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -150);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, listening ? Paper() : Ink(), 0);
    lv_obj_set_style_border_width(btn, 6, 0);
    lv_obj_set_style_border_color(btn, Ink(), 0);
    lv_obj_t* dot = Box(btn);
    lv_obj_set_size(dot, 70, 70);
    lv_obj_center(dot);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, listening ? Ink() : Paper(), 0);
    lv_obj_t* hint = Label(root, listening ? Tr(StrId::Listening) : Tr(StrId::TapAndSpeak), F().h2, Ink());
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -80);

}

void Ui::Impl::BuildSetup() {
    if (!app.config().url_primary.empty()) {
        // Schon eingerichtet (aus den Einstellungen): Verbindung zeigen, Zurücksetzen startet die Einrichtung neu
        BuildStatusBar(root);
        Header(root, Tr(StrId::SetupRow));
        lv_obj_t* box = Box(root);
        lv_obj_set_size(box, kW - 2 * kPadX, LV_SIZE_CONTENT);
        lv_obj_set_pos(box, kPadX, kStatusH + 96 + 24);
        SetFlexCol(box, 10);
        auto row = [&](const char* label, const std::string& value) {
            Label(box, label, F().small, Muted());
            lv_obj_t* v = Label(box, value.empty() ? "–" : value, F().body, Ink());
            lv_obj_set_width(v, lv_pct(100));
            lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_pad_bottom(v, 14, 0);
        };
        const AppConfig& c = app.config();
        row("OpenWebUI", c.url_primary);
        if (!c.url_secondary.empty()) row(Tr(StrId::SetupUrlAway), c.url_secondary);
        row("Hub", c.hub_url);
        if (setup_reset_armed) {
            lv_obj_t* hint = Label(box, Tr(StrId::SetupResetConfirm), F().body_b, Ink());
            lv_obj_set_width(hint, lv_pct(100));
            lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
        }
        lv_obj_t* btn = Button(root, Tr(StrId::SetupReset), setup_reset_armed, kW - 2 * kPadX, 88);
        lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -40);
        OnClick(btn, [this] {
            if (!setup_reset_armed) { setup_reset_armed = true; Build(); return; }
            ForgetSetup(app.platform().storage);
            app.platform().system.Restart();
        });
        return;
    }
    lv_obj_t* title = Label(root, "OWUI Ink", F().big, Ink());
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 90);
    lv_obj_t* sub = Label(root, Tr(StrId::SetupScanQr), F().h2, Text());
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 160);

    // QR-Code verbindet das Handy mit dem Einrichtungs-WLAN des Geräts
    std::string wifi = "WIFI:T:WPA;S:" + dev.setup_ssid + ";P:" + dev.setup_password + ";;";
    lv_obj_t* qr = lv_qrcode_create(root);
    lv_qrcode_set_size(qr, 380);
    lv_qrcode_set_dark_color(qr, Ink());
    lv_qrcode_set_light_color(qr, Paper());
    lv_qrcode_update(qr, wifi.data(), static_cast<uint32_t>(wifi.size()));
    lv_obj_align(qr, LV_ALIGN_TOP_MID, 0, 240);

    lv_obj_t* creds = Box(root);
    lv_obj_set_size(creds, kW - 2 * kPadX, LV_SIZE_CONTENT);
    lv_obj_align(creds, LV_ALIGN_TOP_MID, 0, 650);
    SetFlexCol(creds, 6);
    lv_obj_set_flex_align(creds, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Label(creds, std::string(Tr(StrId::WifiNetwork)) + ":  " + dev.setup_ssid, F().body_b, Ink());
    Label(creds, std::string(Tr(StrId::Password)) + ":  " + dev.setup_password, F().body_b, Ink());

    lv_obj_t* steps = Box(root);
    lv_obj_set_size(steps, kW - 2 * kPadX, LV_SIZE_CONTENT);
    lv_obj_align(steps, LV_ALIGN_TOP_MID, 0, 780);
    lv_obj_set_style_border_side(steps, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(steps, 2, 0);
    lv_obj_set_style_border_color(steps, Line(), 0);
    lv_obj_set_style_pad_top(steps, 28, 0);
    SetFlexCol(steps, 22);
    if (!dev.setup_note.empty()) {
        // Fortschritt von der Einrichtungsseite (WLAN, Kopplung, Prüfung) statt der Anleitung
        // Kopplung über Konten: die letzte Zeile ist der Code fürs Hub – groß und eingerahmt
        size_t nl = dev.setup_note.rfind('\n');
        std::string text = nl == std::string::npos ? dev.setup_note : dev.setup_note.substr(0, nl);
        lv_obj_t* note = Label(steps, text, F().h2, dev.setup_failed ? Ink() : Text());
        lv_obj_set_width(note, lv_pct(100));
        lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
        if (nl != std::string::npos) {
            lv_obj_t* box = Box(steps);
            lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
            lv_obj_set_style_border_width(box, 3, 0);
            lv_obj_set_style_border_color(box, Ink(), 0);
            lv_obj_set_style_radius(box, 14, 0);
            lv_obj_set_style_pad_ver(box, 22, 0);
            lv_obj_t* code = Label(box, dev.setup_note.substr(nl + 1), F().big, Ink());
            lv_obj_set_style_text_letter_space(code, 6, 0);
            lv_obj_align(code, LV_ALIGN_CENTER, 0, 0);
        }
        return;
    }
    int n = 1;
    for (StrId id : {StrId::SetupStep1, StrId::SetupStep2, StrId::SetupStep3}) {
        lv_obj_t* r = Box(steps);
        lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_t* num = Label(r, std::to_string(n++), F().h2, Ink());
        lv_obj_set_width(num, 50);
        lv_obj_t* t = Label(r, Tr(id), F().body, Text());
        lv_obj_set_flex_grow(t, 1);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    }
}

// ---------------------------------------------------------------- Meeting

void Ui::Impl::BuildMeeting() {
    const MeetingState& mt = app.meeting();
    mt_phase = mt.finished ? 2 : mt.paused ? 1 : 0;
    BuildStatusBar(root);
    Header(root, Tr(StrId::Meeting), false);
    int y = kStatusH + 96 + 8;
    mt_time = Label(root, "", F().big, Ink());
    lv_obj_set_pos(mt_time, kPadX, y);
    mt_status = Label(root, "", F().body_b, Ink());
    lv_obj_set_pos(mt_status, kPadX, y + 64);
    mt_progress = Label(root, "", F().small, Muted());
    lv_obj_set_width(mt_progress, kW - 2 * kPadX);
    lv_label_set_long_mode(mt_progress, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(mt_progress, kPadX, y + 104);

    lv_obj_t* box = Box(root);
    int top = y + 170;
    lv_obj_set_pos(box, kPadX, top);
    lv_obj_set_size(box, kW - 2 * kPadX, kH - kBottomH - 24 - top);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, Wash(), 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_set_style_pad_all(box, 20, 0);
    lv_obj_set_style_clip_corner(box, true, 0);
    mt_text = Label(box, "", F().body, Text());
    lv_obj_set_width(mt_text, lv_pct(100));
    lv_label_set_long_mode(mt_text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(mt_text, LV_ALIGN_BOTTOM_LEFT, 0, 0);  // neuester Text unten, Älteres läuft oben heraus

    lv_obj_t* bottom = Box(root);
    lv_obj_set_size(bottom, kW, kBottomH);
    lv_obj_set_pos(bottom, 0, kH - kBottomH);
    lv_obj_set_style_pad_hor(bottom, 24, 0);
    lv_obj_set_style_border_side(bottom, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bottom, 2, 0);
    lv_obj_set_style_border_color(bottom, Line(), 0);
    int bw = (kW - 48 - 20) / 2;
    if (!mt.finished) {
        lv_obj_t* pause = Button(bottom, Tr(mt.paused ? StrId::MeetingResumeBtn : StrId::MeetingPauseBtn), false, bw, 88);
        lv_obj_align(pause, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(pause, [this] { app.MeetingPause(!app.meeting().paused); });
        lv_obj_t* end = Button(bottom, Tr(StrId::MeetingEndBtn), true, bw, 88);
        lv_obj_align(end, LV_ALIGN_RIGHT_MID, 0, 0);
        OnClick(end, [this] { app.MeetingStop(); });
    } else {
        lv_obj_t* discard = Button(bottom, Tr(StrId::MeetingDiscardBtn), false, bw, 88);
        lv_obj_align(discard, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(discard, [this] { app.MeetingDiscard(); });
        lv_obj_t* sum = Button(bottom, Tr(StrId::MeetingSummarizeBtn), true, bw, 88);
        lv_obj_align(sum, LV_ALIGN_RIGHT_MID, 0, 0);
        if (mt.waiting() > 0) lv_obj_add_state(sum, LV_STATE_DISABLED);
        OnClick(sum, [this] { app.MeetingSummarize(); });
    }
    RefreshMeeting();
}

void Ui::Impl::RefreshMeeting() {
    if (!mt_time) return;
    const MeetingState& mt = app.meeting();
    int phase = mt.finished ? 2 : mt.paused ? 1 : 0;
    bool summarize_ready = mt.finished && mt.waiting() == 0;
    static bool last_ready = false;
    if (phase != mt_phase || (mt.finished && summarize_ready != last_ready)) {
        last_ready = summarize_ready;
        Build();  // andere Knöpfe
        return;
    }
    last_ready = summarize_ready;
    long s = static_cast<long>(mt.elapsed_ms / 1000);
    char t[24];
    std::snprintf(t, sizeof t, "%ld:%02ld", (s / 60) % 1000, s % 60);
    lv_label_set_text(mt_time, t);
    StrId st = mt.storage_full ? StrId::MeetingStorageFull
             : mt.finished ? (mt.waiting() ? StrId::MeetingWaiting : StrId::MeetingFinished)
             : mt.paused ? StrId::MeetingPaused : StrId::MeetingRecording;
    lv_label_set_text(mt_status, Tr(st));
    char p[160];
    std::snprintf(p, sizeof p, Tr(StrId::MeetingProgress), mt.done(), mt.waiting());
    std::string prog = p;
    if (mt.waiting() > 0 && app.link() == NetLink::None) prog += std::string("  ·  ") + Tr(StrId::MeetingOffline);
    if (app.error()) prog = Tr(app.error()->id);  // z. B. Spracherkennung fehlt auf der Instanz
    lv_label_set_text(mt_progress, prog.c_str());
    std::string tr = app.MeetingTranscript();
    if (tr.size() > 1400) {  // nur das Ende zeigen (UTF-8-sicher am Zeilen- bzw. Wortanfang schneiden)
        size_t cut = tr.find('\n', tr.size() - 1400);
        if (cut == std::string::npos) cut = tr.find(' ', tr.size() - 1400);
        tr = "… " + tr.substr(cut == std::string::npos ? tr.size() - 1400 : cut + 1);
    }
    lv_label_set_text(mt_text, tr.empty() ? Tr(StrId::MeetingNoText) : tr.c_str());
    if (tr.empty()) lv_obj_set_style_text_color(mt_text, Muted(), 0);
    else lv_obj_set_style_text_color(mt_text, Text(), 0);
}

}  // namespace owui::ui
