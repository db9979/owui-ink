// SPDX-License-Identifier: MIT
// Erinnerungen: anlegen, fällig, schlummern, Abgleich mit dem Hub. Teil von AppController (aus app_controller.cc ausgelagert).
#include "owui/app_controller.h"
#include "owui/hub_sync.h"
#include "owui/markdown_blocks.h"
#include "owui/markdown_media.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace owui {

// ---------------------------------------------------------------- Erinnerungen

void AppController::SaveReminders() {
    p_.storage.Set("reminders", reminders_.items().empty() && reminders_.deleted().empty() ? "" : reminders_.Serialize());
    rem_sync_due_ = 0;  // bald mit dem Hub abgleichen
    Notify(kDirtyReminders);
}

void AppController::AddReminder(int64_t at, std::string text) {
    reminders_.Add(at, std::move(text), "r-" + NewId().substr(0, 13));
    SaveReminders();
    std::string when = ReminderWhen(at, p_.system.UnixSeconds());
    char buf[96];
    std::snprintf(buf, sizeof buf, Tr(StrId::ReminderSaved), when.c_str());
    SetNotice(buf);
}

void AppController::DoneReminder(const std::string& id) {
    if (reminders_.Remove(id)) SaveReminders();
    if (reminder_fired_ == id) reminder_fired_.clear();
}

void AppController::SnoozeReminder(const std::string& id, int min) {
    if (reminders_.Snooze(id, p_.system.UnixSeconds() + static_cast<int64_t>(min) * 60)) SaveReminders();
    if (reminder_fired_ == id) reminder_fired_.clear();
}

const Reminder* AppController::due_reminder() const {
    int64_t now = p_.system.UnixSeconds();
    return ClockValid(now) ? reminders_.Due(now) : nullptr;
}

void AppController::TickReminders(int64_t now_ms) {
    if (const Reminder* r = due_reminder(); r && r->id != reminder_fired_) {
        reminder_fired_ = r->id;
        for (int i = 0; i < 3; ++i) p_.system.Haptic(2);  // auch im Standby spürbar
        Notify(kDirtyReminders);
    }
    if (has_hub() && link_ != NetLink::None && !rem_sync_busy_ && now_ms >= rem_sync_due_) SyncReminders();
}

void AppController::SyncReminders() {
    if (!has_hub() || rem_sync_busy_) return;
    rem_sync_busy_ = true;
    rem_sync_due_ = now_ + 5 * 60 * 1000;
    HubCall("GET", "/api/device/reminders", {}, [this](int st, std::string& body) {
        int64_t rev = 0;
        std::vector<Reminder> hub;
        if (st != 200 || !ParseHubReminders(body, &rev, &hub)) {
            rem_sync_busy_ = false;  // ältere Hubs kennen den Endpunkt nicht: still später
            return;
        }
        int64_t known = std::atoll(p_.storage.Get("rem_rev", "0").c_str());
        bool local = reminders_.dirty();
        if (rev == known && !local) {
            rem_sync_busy_ = false;
            return;
        }
        std::vector<std::string> gone = reminders_.deleted();
        reminders_.MergeHub(hub);
        p_.storage.Set("reminders", reminders_.items().empty() ? "" : reminders_.Serialize());
        Notify(kDirtyReminders);
        if (!local) {
            p_.storage.Set("rem_rev", std::to_string(rev));
            rem_sync_busy_ = false;
            return;
        }
        // base_rev: hat sich im Hub inzwischen etwas geändert, lehnt er ab (409) und der nächste Abgleich führt zusammen
        std::string put = "{\"base_rev\":" + std::to_string(rev) + ",\"items\":" + reminders_.ItemsJson() + "}";
        HubCall("PUT", "/api/device/reminders", std::move(put), [this, gone](int st2, std::string& b2) {
            rem_sync_busy_ = false;
            int64_t r2 = 0;
            std::vector<Reminder> ignore;
            if (st2 == 200 && ParseHubReminders(b2, &r2, &ignore)) {
                p_.storage.Set("rem_rev", std::to_string(r2));
            } else {
                // nicht angekommen: eigene Änderungen gelten weiter als offen (alles wieder „neu“)
                for (const auto& r : reminders_.items()) reminders_.Snooze(r.id, r.at);
                for (const auto& id : gone) reminders_.MarkDeleted(id);
                p_.storage.Set("reminders", reminders_.Serialize());
                if (st2 == 409) rem_sync_due_ = now_ + 2000;
            }
        });
    });
}

}  // namespace owui
