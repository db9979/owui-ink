// SPDX-License-Identifier: MIT
// Erinnerungen: fällige als Karte über dem Bildschirm (Erledigt / In 10 Min.), Liste, nächste auf dem Start.
// Anlegen per „Erinnere mich …“ (AppController::SubmitText) oder im Hub; Vibration macht der AppController.
#include <cstdio>

#include "ui_impl.h"

namespace {
constexpr int kCtlH = 72;
}

namespace owui::ui {

void Ui::Impl::CloseReminderCard() {
    if (!rem_card) return;
    // Nicht löschen: läuft evtl. im Klick-Ereignis der Karte; der nächste Aufbau räumt sie ab
    lv_obj_add_flag(rem_card, LV_OBJ_FLAG_HIDDEN);
    rem_card = nullptr;
    rem_card_id.clear();
    RequestFull();
}

void Ui::Impl::ReminderCard() {
    const Reminder* r = app.due_reminder();
    if (!r || screen == Screen::Sleep || screen == Screen::Setup || screen == Screen::PowerMenu) {
        if (!r) CloseReminderCard();
        return;  // Standby: nur Vibration, die Karte erscheint nach dem Aufwachen
    }
    if (rem_card && rem_card_id == r->id) return;
    CloseReminderCard();
    rem_card_id = r->id;
    rem_card = Box(root);
    lv_obj_set_size(rem_card, kW, kH - kStatusH);
    lv_obj_set_pos(rem_card, 0, kStatusH);
    lv_obj_set_style_bg_opa(rem_card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(rem_card, Paper(), 0);
    lv_obj_add_flag(rem_card, LV_OBJ_FLAG_CLICKABLE);  // nichts darunter antippen
    lv_obj_t* c = Box(rem_card);
    lv_obj_set_size(c, kW - 2 * kPadX, LV_SIZE_CONTENT);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 120);
    lv_obj_set_style_radius(c, 24, 0);
    lv_obj_set_style_border_width(c, 3, 0);
    lv_obj_set_style_border_color(c, Ink(), 0);
    lv_obj_set_style_pad_all(c, 36, 0);
    SetFlexCol(c, 18);
    Label(c, std::string(Tr(StrId::Reminder)) + "  ·  " + ReminderWhen(r->at, app.unix_now()), F().small_b, Muted());
    lv_obj_t* t = Label(c, r->text.empty() ? "…" : r->text, F().h1, Ink());
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t* row = Box(c);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(row, 18, 0);
    SetFlexRow(row, 16);
    std::string id = r->id;
    lv_obj_t* done = Button(row, Tr(StrId::ReminderDone), true, 100, kCtlH);
    lv_obj_set_flex_grow(done, 1);
    OnClick(done, [this, id] {
        CloseReminderCard();
        app.DoneReminder(id);
    });
    lv_obj_t* later = Button(row, Tr(StrId::ReminderSnooze), false, 100, kCtlH);
    lv_obj_set_flex_grow(later, 1);
    OnClick(later, [this, id] {
        CloseReminderCard();
        app.SnoozeReminder(id, 10);
    });
    lv_obj_move_foreground(rem_card);
    if (toast_box) lv_obj_move_foreground(toast_box);
    RequestFull();
}

bool Ui::Impl::NextReminderLine(lv_obj_t* parent) {
    int64_t now = app.unix_now();
    if (!AppController::ClockValid(now)) return false;
    const Reminder* r = app.reminders().Next(now);
    if (!r) return false;
    char buf[400];
    std::snprintf(buf, sizeof buf, Tr(StrId::ReminderNext), ReminderWhen(r->at, now).c_str(), r->text.c_str());
    lv_obj_t* l = Label(parent, buf, F().small_b, Ink());
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_ver(l, 6, 0);
    OnClick(l, [this] { OpenReminders(); });
    return true;
}

void Ui::Impl::OpenReminders() {
    screen = Screen::Reminders;
    Build();
}

void Ui::Impl::BuildReminders() {
    BuildStatusBar(root);
    Header(root, Tr(StrId::Reminders));
    list.obj = ListBox(root, kStatusH + 96);
    int64_t now = app.unix_now();
    int text_w = kW - 2 * kPadX - 200;
    for (const Reminder& r : app.reminders().items()) {
        lv_obj_t* row = Row(list.obj);
        lv_obj_t* when = Label(row, ReminderWhen(r.at, now), F().small, r.at <= now ? Ink() : Muted());
        lv_obj_set_size(when, text_w, 30);
        lv_obj_t* t = Label(row, r.text, F().body, Ink());
        lv_obj_set_width(t, text_w);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_max_height(t, 3 * lv_font_get_line_height(F().body), 0);
        lv_obj_set_pos(t, 0, 36);
        lv_obj_t* del = Button(row, Tr(StrId::ReminderDone), false, 180, 60);
        lv_obj_align(del, LV_ALIGN_RIGHT_MID, 0, 0);
        std::string id = r.id;
        OnClick(del, [this, id] { app.DoneReminder(id); });
    }
    if (app.reminders().items().empty()) {
        lv_obj_t* l = Label(list.obj, Tr(StrId::RemindersEmpty), F().body, Muted());
        lv_obj_set_width(l, kW - 2 * kPadX);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_top(l, 24, 0);
    }
}

void Ui::Impl::RemindersChanged(uint32_t dirty) {
    if (!(dirty & kDirtyReminders)) return;
    if (screen == Screen::Reminders) Rebuild();
    else if (screen == Screen::Conversation && app.messages().empty() && !rem_card) Rebuild();  // nächste auf dem Start
    ReminderCard();
}

}  // namespace owui::ui
