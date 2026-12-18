// SPDX-License-Identifier: MIT
// Einstellungen am Gerät, Schnelleinstellungen, Licht/Lautstärke, Standby und Ausschalten.
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ui_impl.h"

#ifndef OWUI_VERSION
#define OWUI_VERSION ""
#endif

namespace owui::ui {

namespace {

constexpr int kCtlH = 72;  // Fingerziel ≈ 6 mm, mit erweitertem Klickbereich mehr

std::string Fmt(StrId id, int v) {
    char b[64];
    std::snprintf(b, sizeof b, Tr(id), v);
    return b;
}

std::string Percent(int v) { return v <= 0 ? std::string(Tr(StrId::Off)) : std::to_string(v) + " %"; }

lv_obj_t* RowLabel(lv_obj_t* r, const std::string& text, const std::string& sub = {}) {
    lv_obj_t* l = Label(r, text, F().body, Ink());
    if (sub.empty()) {
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        return l;
    }
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t* s = Label(r, sub, F().small, Muted());
    lv_obj_align_to(s, l, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
    return l;
}

// [−]  Wert  [+]
void Stepper(lv_obj_t* parent, const std::string& label, const std::string& value, const std::string& sub,
             std::function<void()> minus, std::function<void()> plus) {
    lv_obj_t* r = Row(parent);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_STATE_PRESSED);
    lv_obj_set_height(r, sub.empty() ? kCtlH + 28 : kCtlH + 40);
    RowLabel(r, label, sub);
    lv_obj_t* box = Box(r);
    lv_obj_set_size(box, LV_SIZE_CONTENT, kCtlH);
    lv_obj_align(box, LV_ALIGN_RIGHT_MID, 0, 0);
    SetFlexRow(box, 10);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t* m = Button(box, "−", false, 84, kCtlH);
    lv_obj_t* v = Label(box, value, F().body_b, Ink());
    lv_obj_set_width(v, 110);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t* p = Button(box, "+", false, 84, kCtlH);
    for (lv_obj_t* b : {m, p}) lv_obj_set_style_text_font(lv_obj_get_child(b, 0), F().h1, 0);  // große Zeichen
    OnClick(m, std::move(minus));
    OnClick(p, std::move(plus));
}

void Toggle(lv_obj_t* parent, const std::string& label, bool on, std::function<void()> fn) {
    lv_obj_t* r = Row(parent);
    lv_obj_set_height(r, kCtlH + 28);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    RowLabel(r, label);
    // Schalter wie gewohnt: gefüllt = an, Knopf rechts
    lv_obj_t* sw = Box(r);
    lv_obj_set_size(sw, 96, 52);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_radius(sw, 26, 0);
    lv_obj_set_style_border_width(sw, 3, 0);
    lv_obj_set_style_border_color(sw, Ink(), 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sw, on ? Ink() : Paper(), 0);
    lv_obj_t* knob = Box(sw);
    lv_obj_set_size(knob, 36, 36);
    lv_obj_set_style_radius(knob, 18, 0);
    lv_obj_set_style_bg_opa(knob, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(knob, on ? Paper() : Ink(), 0);
    lv_obj_align(knob, on ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, on ? -5 : 5, 0);
    lv_obj_t* st = Label(r, Tr(on ? StrId::On : StrId::Off), F().small_b, Muted());
    lv_obj_align_to(st, sw, LV_ALIGN_OUT_LEFT_MID, -14, 0);
    OnClick(r, std::move(fn));
}

// Mehrfachauswahl als Segmente (wie iOS „Segmented Control“), ganze Breite
void Segmented(lv_obj_t* parent, const std::string& label, const std::vector<std::string>& opts, int selected,
               std::function<void(int)> fn, const std::vector<const lv_font_t*>& fonts = {}) {
    lv_obj_t* r = Row(parent);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_STATE_PRESSED);
    SetFlexCol(r, 12);
    Label(r, label, F().body, Ink());
    lv_obj_t* seg = Box(r);
    lv_obj_set_size(seg, lv_pct(100), kCtlH);
    SetFlexRow(seg, 0);
    lv_obj_set_style_border_width(seg, 2, 0);
    lv_obj_set_style_border_color(seg, Ink(), 0);
    lv_obj_set_style_radius(seg, 14, 0);
    lv_obj_set_style_clip_corner(seg, true, 0);
    for (size_t i = 0; i < opts.size(); ++i) {
        bool sel = static_cast<int>(i) == selected;
        lv_obj_t* c = Box(seg);
        lv_obj_set_height(c, lv_pct(100));
        lv_obj_set_flex_grow(c, 1);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, sel ? Ink() : Paper(), 0);
        lv_obj_set_style_bg_color(c, sel ? Ink() : Wash(), LV_STATE_PRESSED);
        if (i > 0) {
            lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(c, 2, 0);
            lv_obj_set_style_border_color(c, Ink(), 0);
        }
        const lv_font_t* f = i < fonts.size() ? fonts[i] : F().button;
        lv_obj_t* l = Label(c, opts[i], f, sel ? Paper() : Ink());
        lv_obj_center(l);
        int idx = static_cast<int>(i);
        OnClick(c, [fn, idx] { fn(idx); });
    }
}

void Link(lv_obj_t* parent, const std::string& label, const std::string& value, std::function<void()> fn) {
    lv_obj_t* r = Row(parent);
    lv_obj_set_height(r, kCtlH + 28);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    RowLabel(r, label);
    lv_obj_t* v = Label(r, value.empty() ? "›" : value + "  ›", F().body, Muted());
    lv_obj_set_width(v, 300);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(r, std::move(fn));
}

int IndexOf(const int* arr, size_t n, int v) {
    for (size_t i = 0; i < n; ++i)
        if (arr[i] == v) return static_cast<int>(i);
    return -1;
}

std::string DurationLabel(int v, bool minutes) {
    if (v <= 0) return Tr(StrId::Never);
    if (!minutes && v >= 60) return Fmt(StrId::FmtMinutes, v / 60);
    return Fmt(minutes ? StrId::FmtMinutes : StrId::FmtSeconds, v);
}

std::string AudioStatusText(AudioStatus st) {
    switch (st) {
        case AudioStatus::Ready: return Tr(StrId::AudioReady);
        case AudioStatus::Starting: return Tr(StrId::AudioStarting);
        case AudioStatus::Failed: return Tr(StrId::AudioFailed);
        case AudioStatus::Unknown: break;
    }
    return "–";
}

lv_obj_t* WrapText(lv_obj_t* parent, const std::string& text, const lv_font_t* font, lv_color_t color) {
    lv_obj_t* l = Label(parent, text, font, color);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_ver(l, 16, 0);
    return l;
}

}  // namespace

// ---------------------------------------------------------------- Einstellungen laden/anwenden

void Ui::Impl::LoadSettings() {
    ds.Load(app.platform().storage);
    SetFontScale(ds.font);
    ApplyInboxSchedule();
}

void Ui::Impl::SaveSettings() {
    ds.Clamp();
    ds.Save(app.platform().storage);
    ApplyHardware();
    ApplyInboxSchedule();
}

void Ui::Impl::ApplyHardware(bool force) {
    System& sys = app.platform().system;
    if (force || ds.volume != hw_volume) {
        hw_volume = ds.volume;
        sys.SetVolume(ds.volume);
    }
    int level = power.LightLevel(now);
    if (force || level != hw_light || ds.warmth != hw_warmth) {
        hw_light = level;
        hw_warmth = ds.warmth;
        sys.SetFrontlight(level, ds.warmth);
    }
    PowerMode mode = CurrentPowerMode();
    bool deep = ds.deep_standby && !dev.docked;
    if (force || mode != hw_mode || int(deep) != hw_deep) {
        hw_mode = mode;
        hw_deep = deep;
        sys.SetPowerMode(mode, deep);
    }
    if (now >= meter_due) {  // Verbrauch je Zustand mitschreiben (Messwert kommt alle 30 s vom Gerät)
        meter_due = now + 5000;
        meter.Sample(mode, dev.battery_ma, dev.power_known && !dev.docked && !dev.charging, now);
    }
}

PowerMode Ui::Impl::CurrentPowerMode() const {
    if (screen == Screen::Sleep || dev.standby) return PowerMode::Standby;
    if (power.Active(now) || app.reading_aloud() || app.hands_free() || app.dictating() ||
        app.platform().audio_out.Busy() || app.audio_test().recording || app.audio_test().playing)
        return PowerMode::Active;
    return PowerMode::Idle;
}

void Ui::Impl::ChangeVolume(int delta) {
    ds.volume += delta;
    SaveSettings();
    ShowToast(Fmt(StrId::ToastVolume, ds.volume));
    if (quick) FillQuick();
}

void Ui::Impl::ChangeLight(int delta) {
    ds.light += delta;
    SaveSettings();
    ShowToast(ds.light <= 0 ? std::string(Tr(StrId::ToastLightOff)) : Fmt(StrId::ToastLight, ds.light));
    if (quick) FillQuick();
    else if (screen == Screen::Settings) Rebuild();
}

void Ui::Impl::ShowToast(const std::string& text) {
    if (screen == Screen::Sleep) return;
    if (!toast_box) {
        toast_box = Box(root);
        lv_obj_set_style_bg_opa(toast_box, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(toast_box, Ink(), 0);
        lv_obj_set_style_radius(toast_box, 36, 0);
        lv_obj_set_style_pad_hor(toast_box, 34, 0);
        lv_obj_set_size(toast_box, LV_SIZE_CONTENT, 72);
        Label(toast_box, "", F().body_b, Paper());
    }
    lv_obj_t* l = lv_obj_get_child(toast_box, 0);
    lv_label_set_text(l, text.c_str());
    lv_obj_center(l);
    lv_obj_align(toast_box, LV_ALIGN_BOTTOM_MID, 0, -(kBottomH + 24));
    lv_obj_move_foreground(toast_box);
    toast_hide = now + 1500;
    hint = RefreshMode::Fast;
}

void Ui::Impl::Rebuild() {
    int y = list.obj ? lv_obj_get_scroll_y(list.obj) : 0;
    soft_build = true;
    Build();
    soft_build = false;
    if (list.obj && y > 0) {
        lv_obj_update_layout(list.obj);
        list.ScrollTo(y);
    }
    hint = RefreshMode::Fast;
}

// ---------------------------------------------------------------- Einstellungen

void Ui::Impl::BuildSettings() {
    from_settings = false;
    BuildStatusBar(root);
    Header(root, Tr(StrId::Settings));
    list.obj = ListBox(root, kStatusH + 96);
    const AppConfig& cfg = app.config();
    auto save = [this] { SaveSettings(); Rebuild(); };

    Section(list.obj, Tr(StrId::SecDisplay));
    Stepper(list.obj, Tr(StrId::Frontlight), Percent(ds.light), {},
            [this] { ChangeLight(-DeviceSettings::kStep); }, [this] { ChangeLight(DeviceSettings::kStep); });
    Stepper(list.obj, Tr(StrId::Warmth), std::to_string(ds.warmth) + " %",
            std::string(Tr(StrId::WarmthCool)) + " ← → " + Tr(StrId::WarmthWarm),
            [this, save] { ds.warmth -= 20; save(); }, [this, save] { ds.warmth += 20; save(); });
    {
        std::vector<std::string> o;
        for (int v : DeviceSettings::kLightOffChoices) o.push_back(DurationLabel(v, false));
        Segmented(list.obj, Tr(StrId::LightOffAfter), o,
                  IndexOf(DeviceSettings::kLightOffChoices, 5, ds.light_off_s),
                  [this, save](int i) { ds.light_off_s = DeviceSettings::kLightOffChoices[i]; save(); });
    }
    Toggle(list.obj, Tr(StrId::LightDocked), ds.dock_light, [this, save] { ds.dock_light = !ds.dock_light; save(); });
    {
        // Jede Option in ihrer eigenen Größe zeigen
        int keep = FontScale();
        std::vector<const lv_font_t*> fonts;
        for (int i = 0; i < 3; ++i) { SetFontScale(i); fonts.push_back(F().body_b); }
        SetFontScale(keep);
        Segmented(list.obj, Tr(StrId::FontSize),
                  {Tr(StrId::FontSmall), Tr(StrId::FontNormal), Tr(StrId::FontLarge)}, ds.font,
                  [this](int i) {
                      ds.font = i;
                      SetFontScale(i);
                      SaveSettings();
                      Rebuild();
                      RequestFull();
                  }, fonts);
    }

    Section(list.obj, Tr(StrId::SecSound));
    Stepper(list.obj, Tr(StrId::Volume), Percent(ds.volume), {},
            [this] { ChangeVolume(-DeviceSettings::kStep); Rebuild(); },
            [this] { ChangeVolume(DeviceSettings::kStep); Rebuild(); });
    Link(list.obj, Tr(StrId::AudioTitle), AudioStatusText(app.audio_status()),
         [this] { from_settings = true; screen = Screen::AudioTest; Build(); });
    Toggle(list.obj, Tr(StrId::ReadAloud), cfg.speech, [this] { app.SetSpeech(!app.config().speech); Rebuild(); });
    Segmented(list.obj, Tr(StrId::Language), {"Deutsch", "English"}, cfg.lang == UiLang::De ? 0 : 1, [this](int i) {
        app.SetLanguage(i == 0 ? UiLang::De : UiLang::En);
        Rebuild();
    });

    Section(list.obj, Tr(StrId::Assistant));
    Link(list.obj, Tr(StrId::Assistant), ModelName(), [this] { from_settings = true; screen = Screen::Assistants; Build(); });
    Toggle(list.obj, Tr(StrId::WebSearch), cfg.web_search,
           [this] { app.SetWebSearch(!app.config().web_search); Rebuild(); });

    Section(list.obj, Tr(StrId::Connection));
    std::string link = app.link() == NetLink::Wifi ? (dev.ssid.empty() ? std::string(Tr(StrId::WifiNetwork)) : dev.ssid)
                     : app.link() == NetLink::Cellular ? std::string("4G")
                                                      : std::string(Tr(StrId::NoNetwork));
    Link(list.obj, Tr(StrId::Network), link, [this] { from_settings = true; screen = Screen::Network; Build(); });
    Segmented(list.obj, Tr(StrId::DataSaver), {Tr(StrId::NetworkAuto), Tr(StrId::On), Tr(StrId::Off)},
              cfg.data_saver == DataSaver::Auto ? 0 : cfg.data_saver == DataSaver::On ? 1 : 2, [this](int i) {
                  app.SetDataSaver(i == 0 ? DataSaver::Auto : i == 1 ? DataSaver::On : DataSaver::Off);
                  Rebuild();
              });

    Section(list.obj, Tr(StrId::SecDevice));
    {
        std::vector<std::string> o;
        for (int v : DeviceSettings::kSleepChoices) o.push_back(DurationLabel(v, true));
        Segmented(list.obj, Tr(StrId::SleepAfter), o, IndexOf(DeviceSettings::kSleepChoices, 5, ds.sleep_min),
                  [this, save](int i) { ds.sleep_min = DeviceSettings::kSleepChoices[i]; save(); });
        Segmented(list.obj, Tr(StrId::StandbySaving), {Tr(StrId::SavingNormal), Tr(StrId::SavingStrong)},
                  ds.deep_standby ? 1 : 0, [this, save](int i) { ds.deep_standby = i == 1; save(); });
    }
    if (app.has_hub()) {  // Mitteilungen aus OpenWebUI sammelt der Hub
        Toggle(list.obj, Tr(StrId::InboxShow), ds.inbox, [this, save] { ds.inbox = !ds.inbox; save(); });
        if (ds.inbox) {
            std::vector<std::string> o;
            for (int v : DeviceSettings::kInboxChoices) o.push_back(DurationLabel(v, true));
            Segmented(list.obj, Tr(StrId::InboxStandbyCheck), o,
                      IndexOf(DeviceSettings::kInboxChoices, 5, ds.inbox_min),
                      [this, save](int i) { ds.inbox_min = DeviceSettings::kInboxChoices[i]; save(); });
        }
    }
    Link(list.obj, Tr(StrId::KeysRow), {}, [this] { screen = Screen::Keys; Build(); });
    Link(list.obj, Tr(StrId::EdgeRow), app.edge_touches().empty() ? std::string() : std::to_string(app.edge_touches().size()),
         [this] { from_settings = true; screen = Screen::EdgeKeys; Build(); });
    if (app.workshop_available())  // nur, wenn der Hub eine Werkstatt meldet (docs/werkstatt.md)
        Link(list.obj, Tr(StrId::Workshop), {}, [this] { from_settings = true; OpenWorkshop(); });
    Link(list.obj, Tr(StrId::SetupRow), {}, [this] { from_settings = true; setup_reset_armed = false; screen = Screen::Setup; Build(); });
    {
        lv_obj_t* r = Row(list.obj);
        lv_obj_set_height(r, kCtlH + 28);
        RowLabel(r, Tr(StrId::Version));
        std::string ver = dev.version.empty() ? std::string(OWUI_VERSION) : dev.version;
        lv_obj_t* v = Label(r, ver.empty() ? "–" : ver, F().body, Muted());
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (ota_offer)  // neueres, gültig signiertes Update vom Hub
        Link(list.obj, std::string(Tr(StrId::UpdateRow)) + " " + ota_offer->version,
             Tr(ota_installing ? StrId::UpdateInstalling : StrId::UpdateInstall),
             [this] { StartUpdate(true); });
    lv_obj_t* btns = Box(list.obj);
    lv_obj_set_size(btns, lv_pct(100), kCtlH + 48);
    lv_obj_set_style_pad_top(btns, 28, 0);
    lv_obj_t* rs = Button(btns, Tr(StrId::RestartBtn), false, 300, kCtlH);
    lv_obj_align(rs, LV_ALIGN_LEFT_MID, 0, 0);
    OnClick(rs, [this] { app.platform().system.Restart(); });
    lv_obj_t* off = Button(btns, Tr(StrId::PowerOffBtn), true, 300, kCtlH);
    lv_obj_align(off, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(off, [this] { screen = Screen::PowerMenu; Build(); });
}

void Ui::Impl::BuildKeys() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::KeysRow));
    list.obj = ListBox(root, kStatusH + 96);
    struct K { const char* name; StrId text; };
    for (K k : {K{"BOOT", StrId::KeysTalk}, K{"HOME", StrId::KeysHome}, K{"‹  ›", StrId::KeysPage},
                K{"+  −", StrId::KeysVolume}, K{"POWER", StrId::KeysPower}, K{"Touch", StrId::KeysTouch}}) {
        // Zwei Spalten: Taste | was sie tut
        lv_obj_t* r = Row(list.obj);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_STATE_PRESSED);
        lv_obj_t* n = Label(r, k.name, F().body_b, Ink());
        lv_obj_set_pos(n, 0, 0);
        lv_obj_t* t = Label(r, Tr(k.text), F().body, Text());
        lv_obj_set_width(t, kW - 2 * kPadX - 150);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_pos(t, 150, 0);
    }
}

// ---------------------------------------------------------------- Schnelleinstellungen

void Ui::Impl::OpenQuick() {
    if (quick || screen == Screen::Sleep || screen == Screen::PowerMenu) return;
    // Fängt Tipps außerhalb ab (schließt), Blatt liegt unter der Statusleiste wie das Kontrollzentrum
    quick = Box(root);
    lv_obj_set_size(quick, kW, kH - kStatusH);
    lv_obj_set_pos(quick, 0, kStatusH);
    // Deckend: auf E-Ink gibt es kein Abdunkeln, halb verdeckter Text darunter wäre nur Unruhe
    lv_obj_set_style_bg_opa(quick, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(quick, Paper(), 0);
    lv_obj_add_flag(quick, LV_OBJ_FLAG_CLICKABLE);
    OnClick(quick, [this] { CloseQuick(); });
    quick_sheet = Box(quick);
    lv_obj_set_size(quick_sheet, kW, LV_SIZE_CONTENT);
    lv_obj_add_flag(quick_sheet, LV_OBJ_FLAG_CLICKABLE);  // Tipps aufs Blatt schließen nicht
    lv_obj_set_style_bg_opa(quick_sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(quick_sheet, Paper(), 0);
    lv_obj_set_style_pad_hor(quick_sheet, kPadX, 0);
    lv_obj_set_style_pad_ver(quick_sheet, 20, 0);
    SetFlexCol(quick_sheet, 0);
    FillQuick();
    lv_obj_move_foreground(quick);
    if (toast_box) lv_obj_move_foreground(toast_box);
    RequestFull();
}

void Ui::Impl::FillQuick() {
    if (!quick_sheet) return;
    lv_obj_clean(quick_sheet);
    lv_obj_t* head = Box(quick_sheet);
    lv_obj_set_size(head, lv_pct(100), 80);
    lv_obj_t* t = Label(head, Tr(StrId::QuickTitle), F().h2, Text());
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* close = Button(head, Tr(StrId::Close), false, 170, 60);
    lv_obj_align(close, LV_ALIGN_RIGHT_MID, 0, 0);
    OnClick(close, [this] { CloseQuick(); });
    Stepper(quick_sheet, Tr(StrId::Frontlight), Percent(ds.light), {},
            [this] { ChangeLight(-DeviceSettings::kStep); }, [this] { ChangeLight(DeviceSettings::kStep); });
    Stepper(quick_sheet, Tr(StrId::Volume), Percent(ds.volume), {},
            [this] { ChangeVolume(-DeviceSettings::kStep); }, [this] { ChangeVolume(DeviceSettings::kStep); });
    // Große Kacheln für das Häufigste (wie im Kontrollzentrum)
    lv_obj_t* tiles = Box(quick_sheet);
    lv_obj_set_size(tiles, lv_pct(100), 132);
    lv_obj_set_style_pad_top(tiles, 24, 0);
    SetFlexRow(tiles, 16);
    auto tile = [&](const char* name, bool on, std::function<void()> fn) {
        lv_obj_t* c = Box(tiles);
        lv_obj_set_height(c, 108);
        lv_obj_set_flex_grow(c, 1);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(c, 16, 0);
        lv_obj_set_style_border_width(c, 2, 0);
        lv_obj_set_style_border_color(c, Ink(), 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, on ? Ink() : Paper(), 0);
        lv_obj_set_style_pad_all(c, 16, 0);
        lv_obj_t* n = Label(c, name, F().body_b, on ? Paper() : Ink());
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_t* s = Label(c, Tr(on ? StrId::On : StrId::Off), F().small, on ? Paper() : Muted());
        lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        OnClick(c, std::move(fn));
    };
    tile(Tr(StrId::ReadAloud), app.config().speech, [this] {
        app.SetSpeech(!app.config().speech);
        RefreshSpeechIcon();
        FillQuick();
    });
    tile(Tr(StrId::WebSearch), app.config().web_search, [this] {
        app.SetWebSearch(!app.config().web_search);
        FillQuick();
    });
    lv_obj_t* all = Button(quick_sheet, Tr(StrId::AllSettings), true, 620, kCtlH);
    lv_obj_set_style_margin_top(all, 24, 0);
    lv_obj_set_style_margin_bottom(all, 8, 0);
    OnClick(all, [this] {
        CloseQuick();
        screen = Screen::Settings;
        Build();
    });
    hint = RefreshMode::Fast;
}

void Ui::Impl::CloseQuick() {
    if (!quick) return;
    lv_obj_t* q = quick;
    quick = quick_sheet = nullptr;
    lv_obj_delete_async(q);  // läuft evtl. gerade im Klick-Ereignis des Blatts
    RequestFull();
}

// ---------------------------------------------------------------- Standby & Ausschalten

void Ui::Impl::GoToSleep() {
    if (screen == Screen::Sleep) return;
    if (app.state() != ConvState::Idle && app.state() != ConvState::Error) app.Cancel();
    sleep_return = (screen == Screen::PowerMenu || screen == Screen::Image) ? HomeScreen() : screen;
    screen = Screen::Sleep;
    app.SetStandby(true);  // Mitteilungen nur noch nach Einstellung abfragen
    Build();
    power.Sleep();
    ApplyHardware();
    app.platform().system.Standby(true);
}

void Ui::Impl::Wake() {
    if (screen != Screen::Sleep) return;
    app.platform().system.Standby(false);
    app.SetStandby(false);  // gleich nach Neuem sehen
    power.Activity(now);
    if (hub_sync_due > now + 3000) hub_sync_due = now + 3000;  // nach dem Aufwachen bald mit dem Hub abgleichen
    screen = sleep_return == Screen::Sleep ? HomeScreen() : sleep_return;
    Build();
    ApplyHardware();
}

void Ui::Impl::BuildSleep() {
    // Bleibt stromlos stehen: Uhrzeit vom Einschlafen, Akku, Hinweis zum Aufwecken.
    // Ungelesene Mitteilungen (z. B. das Morgen-Briefing) stehen unter der Uhr; Tippen darauf öffnet sie.
    if (ds.inbox && app.inbox_unread() > 0) {
        lv_obj_t* t = Label(root, dev.time, F().clock, Ink());
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 90);
        lv_obj_t* d = Label(root, dev.date, F().h2, Muted());
        lv_obj_align_to(d, t, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
        lv_obj_update_layout(root);
        int y = lv_obj_get_y2(d) + 40;
        lv_obj_t* catcher = Box(root);  // unter den Einträgen: Tippen weckt
        lv_obj_set_size(catcher, kW, kH);
        lv_obj_add_flag(catcher, LV_OBJ_FLAG_CLICKABLE);
        OnClick(catcher, [this] { Wake(); });
        lv_obj_t* col = Box(root);
        lv_obj_set_pos(col, kPadX, y);
        lv_obj_set_size(col, kW - 2 * kPadX, LV_SIZE_CONTENT);
        SetFlexCol(col, 0);
        lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);
        SleepInbox(col);
        OnClick(col, [this] {  // aufwecken und die Liste zeigen
            Wake();
            OpenInbox();
        });
        std::string foot = "◆  " + ModelName();
        if (dev.battery >= 0) foot += "   ·   " + std::to_string(dev.battery) + " %";
        lv_obj_t* m = Label(root, foot, F().body_b, Text());
        lv_obj_align(m, LV_ALIGN_BOTTOM_MID, 0, -120);
        lv_obj_t* h = Label(root, Tr(StrId::SleepHint), F().body, Muted());
        lv_obj_align(h, LV_ALIGN_BOTTOM_MID, 0, -64);
        return;
    }
    lv_obj_t* t = Label(root, dev.time, F().clock, Ink());
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -160);
    lv_obj_t* d = Label(root, dev.date, F().h2, Muted());
    lv_obj_align_to(d, t, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
    lv_obj_t* m = Label(root, "◆  " + ModelName(), F().body_b, Text());
    lv_obj_align(m, LV_ALIGN_CENTER, 0, 120);
    if (dev.battery >= 0) {
        lv_obj_t* b = Label(root, std::to_string(dev.battery) + " %", F().body, Muted());
        lv_obj_align_to(b, m, LV_ALIGN_OUT_BOTTOM_MID, 0, 12);
    }
    lv_obj_t* h = Label(root, Tr(StrId::SleepHint), F().body, Muted());
    lv_obj_align(h, LV_ALIGN_BOTTOM_MID, 0, -64);
    lv_obj_t* catcher = Box(root);
    lv_obj_set_size(catcher, kW, kH);
    lv_obj_add_flag(catcher, LV_OBJ_FLAG_CLICKABLE);
    OnClick(catcher, [this] { Wake(); });
    // Was zuletzt war: Buch und Chat; Tippen weckt und setzt dort fort (bleibt stromlos stehen)
    lv_obj_t* last = Box(root);
    lv_obj_set_size(last, kW - 4 * kPadX, LV_SIZE_CONTENT);
    SetFlexCol(last, 10);
    lv_obj_align(last, LV_ALIGN_BOTTOM_MID, 0, -150);
    char buf[160];
    std::string lb = app.has_hub() ? app.platform().storage.Get("last_book", "") : "";
    size_t a = lb.find('\n'), b = a == std::string::npos ? a : lb.find('\n', a + 1);
    if (b != std::string::npos) {
        std::string id = lb.substr(0, a), title = lb.substr(a + 1, b - a - 1);
        int n = std::atoi(lb.c_str() + b + 1);
        int ch = std::atoi(app.platform().storage.Get("book:" + id, "0").c_str());
        std::snprintf(buf, sizeof buf, Tr(StrId::SleepReading), title.c_str(), ch + 1, n > 0 ? n : 1);
        lv_obj_t* l = Label(last, buf, F().body, Text());
        lv_obj_set_size(l, lv_pct(100), lv_font_get_line_height(F().body));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
        OnClick(l, [this, id] {
            Wake();
            screen = Screen::Reader;  // Rücksprung zum Start statt zur Bibliothek
            reader_back = Screen::Conversation;
            reader_return_scroll = -1;
            OpenBook(id);
        });
    }
    const ChatSummary* top = nullptr;
    for (const auto& c : app.chats())
        if (!top || c.updated_at > top->updated_at) top = &c;
    if (top && !top->title.empty()) {
        std::snprintf(buf, sizeof buf, Tr(StrId::SleepLastChat), top->title.c_str());
        lv_obj_t* l = Label(last, buf, F().body, Text());
        lv_obj_set_size(l, lv_pct(100), lv_font_get_line_height(F().body));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
        std::string id = top->id;
        OnClick(l, [this, id] {
            Wake();
            app.OpenChat(id);
        });
    }
}

void Ui::Impl::BuildPowerMenu() {
    BuildStatusBar(root);
    lv_obj_t* box = Box(root);
    lv_obj_set_size(box, kW - 2 * kPadX, LV_SIZE_CONTENT);
    lv_obj_align(box, LV_ALIGN_CENTER, 0, -40);
    SetFlexCol(box, 22);
    lv_obj_t* t = Label(box, Tr(StrId::PowerMenuTitle), F().h1, Text());
    (void)t;
    lv_obj_t* h = Label(box, Tr(StrId::PowerMenuHint), F().body, Muted());
    lv_obj_set_width(h, lv_pct(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
    auto big = [&](StrId id, bool filled, std::function<void()> fn) {
        lv_obj_t* b = Button(box, Tr(id), filled, kW - 2 * kPadX, 88);
        OnClick(b, std::move(fn));
    };
    big(StrId::PowerOffBtn, true, [this] {
        power.Sleep();
        ApplyHardware();
        app.platform().system.PowerOff();
    });
    big(StrId::RestartBtn, false, [this] { app.platform().system.Restart(); });
    big(StrId::Cancel, false, [this] { screen = HomeScreen(); Build(); });
}

// ---------------------------------------------------------------- Diagnose

// Audio testen: Zustand des Audio-Chips, Ton (Lautsprecher), 3 s Aufnahme mit Pegel, danach Wiedergabe
void Ui::Impl::BuildAudioTest() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::AudioTitle));
    list.obj = ListBox(root, kStatusH + 96);
    const auto& t = app.audio_test();
    {
        lv_obj_t* r = Row(list.obj);
        lv_obj_set_height(r, kCtlH + 28);
        RowLabel(r, Tr(StrId::AudioRow));
        lv_obj_t* v = Label(r, AudioStatusText(app.audio_status()), F().body_b, Ink());
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    WrapText(list.obj, Tr(StrId::AudioHint), F().body, Muted());
    lv_obj_t* btns = Box(list.obj);
    lv_obj_set_size(btns, lv_pct(100), kCtlH + 24);
    SetFlexRow(btns, 20);
    lv_obj_t* tone = Button(btns, Tr(StrId::AudioPlayTone), true, 0, kCtlH);
    lv_obj_set_flex_grow(tone, 1);
    OnClick(tone, [this] { app.AudioTestTone(); });
    lv_obj_t* mic = Button(btns, Tr(StrId::AudioTestMic), false, 0, kCtlH);
    lv_obj_set_flex_grow(mic, 1);
    OnClick(mic, [this] { app.AudioTestRecord(); });
    if (t.recording) {
        WrapText(list.obj, Tr(StrId::AudioRecording), F().body_b, Ink());
        lv_obj_t* bar = lv_bar_create(list.obj);
        lv_obj_set_size(bar, lv_pct(100), 28);
        lv_bar_set_range(bar, 0, 100);
        lv_bar_set_value(bar, static_cast<int>(std::max(0.f, t.level) * 100), LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar, Wash(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, Ink(), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(bar, 6, LV_PART_INDICATOR);
        lv_obj_set_style_radius(bar, 6, 0);
    } else if (t.done) {
        WrapText(list.obj, app.AudioTestResult(), F().body_b, Ink());
        if (t.playing) WrapText(list.obj, Tr(StrId::AudioPlayback), F().body, Muted());
    }
}

// Rahmentasten messen: Rohpunkte von Berührungen außerhalb des Bildschirms (plus_hal::PollEdgeTouch)
void Ui::Impl::BuildEdgeKeys() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::EdgeRow));
    list.obj = ListBox(root, kStatusH + 96);
    WrapText(list.obj, Tr(StrId::EdgeHint), F().body, Muted());
    const auto& pts = app.edge_touches();
    if (pts.empty()) WrapText(list.obj, Tr(StrId::EdgeNone), F().body_b, Ink());
    for (size_t i = 0; i < pts.size(); ++i) {
        lv_obj_t* r = Row(list.obj);
        lv_obj_set_height(r, 64);
        RowLabel(r, std::to_string(i + 1) + ".");
        lv_obj_t* v = Label(r, "x " + std::to_string(pts[i].first) + "   y " + std::to_string(pts[i].second),
                            F().body_b, Ink());
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (!pts.empty()) {
        lv_obj_t* btns = Box(list.obj);
        lv_obj_set_size(btns, lv_pct(100), kCtlH + 48);
        lv_obj_set_style_pad_top(btns, 28, 0);
        lv_obj_t* clr = Button(btns, Tr(StrId::EdgeClear), false, 300, kCtlH);
        lv_obj_align(clr, LV_ALIGN_LEFT_MID, 0, 0);
        OnClick(clr, [this] { app.ClearEdgeTouches(); });
    }
}

void Ui::Impl::DiagChanged(uint32_t dirty) {
    if (!(dirty & kDirtyDiag)) return;
    if (screen == Screen::AudioTest || screen == Screen::EdgeKeys) Rebuild();
}

}  // namespace owui::ui
