// SPDX-License-Identifier: MIT
// Abgleich mit dem Hub am Gerät: Schnellstart-Kacheln, Einstellungen (rev), Bericht mit Zustand, Wörter vergessen.
// Wie device.js im virtuellen Gerät, aber in C++ (Firmware, Simulator). Nur wach und mit Netz.
#include <cstdlib>
#include <string>

#ifndef OWUI_VERSION
#define OWUI_VERSION ""
#endif

#include "owui/hub_sync.h"
#include "owui/provisioning.h"
#include "owui_ui/ui.h"
#include "ui_impl.h"

namespace owui::ui {

const char* ScreenName(Screen s) {
    switch (s) {
        case Screen::Conversation: return "conversation";
        case Screen::Keyboard: return "keyboard";
        case Screen::Assistants: return "assistants";
        case Screen::Network: return "network";
        case Screen::Dock: return "dock";
        case Screen::Setup: return "setup";
        case Screen::Chats: return "chats";
        case Screen::Image: return "image";
        case Screen::Meeting: return "meeting";
        case Screen::Settings: return "settings";
        case Screen::Keys: return "keys";
        case Screen::Sleep: return "sleep";
        case Screen::PowerMenu: return "power";
        case Screen::Sources: return "sources";
        case Screen::Reader: return "reader";
        case Screen::Notes: return "notes";
        case Screen::NoteEdit: return "note_edit";
        case Screen::Library: return "library";
        case Screen::Workshop: return "workshop";
        case Screen::Inbox: return "inbox";
    }
    return "?";
}

ReportStatus Ui::Impl::CurrentStatus() const {
    ReportStatus st;
    st.battery = dev.battery;
    st.charging = dev.charging;
    st.docked = dev.docked;
    st.wifi_bars = dev.wifi_bars;
    st.online = app.link() != NetLink::None;
    st.screen = ScreenName(screen);
    for (const auto& c : app.chats())
        if (!app.chat_id().empty() && c.id == app.chat_id()) st.chat = c.title;
    std::string lb = app.platform().storage.Get("last_book", "");
    size_t a = lb.find('\n');
    if (a != std::string::npos) st.book = lb.substr(a + 1, lb.find('\n', a + 1) - a - 1);
    st.queued = static_cast<int>(app.queued_questions().size());
    return st;
}

void Ui::Impl::TickHubSync() {
    if (!hub_sync_on || hub_sync_busy || !app.has_hub() || app.link() == NetLink::None) return;
    if (screen == Screen::Sleep || screen == Screen::Setup) return;
    if (hub_sync_due >= 0 && now < hub_sync_due) return;
    hub_sync_due = now + kHubSyncEveryMs;
    hub_sync_busy = true;
    // 1. Schnellstart-Kacheln
    app.HubCall("GET", "/api/device/quick", {}, [this](int st, std::string& body) {
        if (st == 200) app.SetQuickActions(body);
        // 2. Einstellungen: nur ein neuerer rev gilt (danach zählt wieder, was am Gerät eingestellt wird)
        app.HubCall("GET", "/api/device/settings", {}, [this](int st2, std::string& body2) {
            if (st2 == 200) {
                Storage& sto = app.platform().storage;
                int64_t rev = std::atoll(sto.Get("hub_rev", "0").c_str());
                DeviceSettings s = ds;
                std::string model;
                if (ApplyHubSettings(body2, s, rev, &model)) {
                    sto.Set("hub_rev", std::to_string(rev));
                    SetSettingsFromHub(s);
                    if (!model.empty()) app.SetDefaultModel(model);
                }
            }
            // 3. Bericht; die Antwort nennt Wörter, die im Hub gelöscht wurden
            ReportStatus status = CurrentStatus();
            app.HubCall("POST", "/api/device/report",
                        DeviceReportJson(OWUI_VERSION, ds, app.words(), app.config().model, &status),
                        [this](int st3, std::string& body3) {
                            hub_sync_busy = false;
                            if (st3 == 200) {
                                app.ForgetWords(body3);
                                if (WantsSnapshot(body3)) SendSnapshot();  // im Hub angefordert
                                MoveToHubIfAsked(body3);
                            } else if (st3 == 0) {
                                hub_sync_due = now + kHubSyncRetryMs;  // Netz weg: bald nochmal
                            }
                        });
        });
    });
}

// Älteres Gerät wurde im Hub einem Konto zugeordnet: auf den Hub-Zugang umstellen und neu starten.
// Nur in Ruhe (kein Gespräch, keine Aufnahme); sonst beim nächsten Abgleich wieder.
void Ui::Impl::MoveToHubIfAsked(const std::string& body) {
    AppConfig cfg = app.config();
    if (!ApplyHubMove(body, cfg)) return;
    if (screen != Screen::Dock && screen != Screen::Conversation && screen != Screen::Inbox) return;
    if (app.state() != ConvState::Idle || app.dictating() || app.hands_free() || app.reading_aloud()) return;
    SaveStoredConfig(app.platform().storage, cfg);
    app.platform().system.Restart();
}

// Bild des aktuellen Bildschirms an den Hub (nur auf Anforderung aus dem Hub)
void Ui::Impl::SendSnapshot() {
    lv_draw_buf_t* buf = lv_display_get_buf_active(disp);
    if (!buf || !buf->data || buf->header.cf != LV_COLOR_FORMAT_L8) return;
    int w = buf->header.w, h = buf->header.h;
    std::string body = EncodeGray4Rle(buf->data, w, h, buf->header.stride);
    app.HubCall("POST", "/api/device/snapshot", std::move(body), nullptr,
                {{"Content-Type", "application/x-owui-gray4"}, {"X-Width", std::to_string(w)},
                 {"X-Height", std::to_string(h)}});
}

}  // namespace owui::ui
