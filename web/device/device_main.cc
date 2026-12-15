// SPDX-License-Identifier: MIT
// Virtuelles Gerät: die echte Firmware-Logik (core + ui) als WebAssembly im Browser.
// Die Plattform (HTTP, Audio, Speicher, Display) liefert device_lib.js; Anfragen an OpenWebUI
// laufen über den Hub-Proxy, der den API-Schlüssel serverseitig einsetzt.
#include <emscripten.h>
#include <emscripten/html5.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>

#include "lvgl.h"
#include "owui/app_controller.h"
#include "owui/eink_refresh.h"
#include "owui/hub_sync.h"
#include "owui/i18n.h"
#include "owui_ui/ui.h"

extern "C" {
// device_lib.js
void js_http_send(uint32_t id, const char* method, const char* url, const char* headers, const uint8_t* body,
                  size_t len);
void js_http_cancel(uint32_t id);
void js_audio_enqueue(const uint8_t* data, size_t len);
void js_audio_stop();
int js_audio_busy();
void js_mic_start();
size_t js_mic_stop();
void js_mic_copy(uint8_t* dst);
void js_haptic(int ms);
void js_volume(int v);
void js_frontlight(int level, int warmth);
void js_standby(int on);
void js_power_off();
void js_restart();
void js_present(const uint8_t* fb, int stride, int x, int y, int w, int h, int mode);
char* js_storage_get(const char* key);
void js_storage_set(const char* key, const char* value);
void js_changed();
}

using namespace owui;

namespace {

constexpr int W = 684, H = 1216;

// ------------------------------------------------------------------ Plattform

class WebHttp : public Http {
public:
    uint32_t Send(HttpRequest req, HttpHandlers h) override {
        uint32_t id = ++next_;
        std::string headers;
        for (auto& [k, v] : req.headers) headers += k + ": " + v + "\n";
        handlers_[id] = std::move(h);
        js_http_send(id, req.method.c_str(), req.url.c_str(), headers.c_str(),
                     reinterpret_cast<const uint8_t*>(req.body.data()), req.body.size());
        return id;
    }
    void Cancel(uint32_t id) override {
        if (handlers_.erase(id)) js_http_cancel(id);
    }
    void Head(uint32_t id, int status, const char* ctype) {
        auto it = handlers_.find(id);
        if (it != handlers_.end() && it->second.on_head) it->second.on_head({status, ctype ? ctype : ""});
    }
    void Data(uint32_t id, const uint8_t* p, size_t n) {
        auto it = handlers_.find(id);
        if (it != handlers_.end() && it->second.on_data)
            it->second.on_data(std::string_view(reinterpret_cast<const char*>(p), n));
    }
    void Done(uint32_t id, int err) {
        auto it = handlers_.find(id);
        if (it == handlers_.end()) return;
        auto done = std::move(it->second.on_done);
        handlers_.erase(it);
        if (done) done(static_cast<HttpError>(err));
    }
    void Clear() {
        for (auto& [id, h] : handlers_) js_http_cancel(id);
        handlers_.clear();
    }

private:
    uint32_t next_ = 0;
    std::map<uint32_t, HttpHandlers> handlers_;
};

class WebAudioOut : public AudioOut {
public:
    void Enqueue(std::string mp3) override {
        js_audio_enqueue(reinterpret_cast<const uint8_t*>(mp3.data()), mp3.size());
    }
    void Stop() override { js_audio_stop(); }
    bool Busy() const override { return js_audio_busy() != 0; }
};

class WebAudioIn : public AudioIn {
public:
    void Start() override { js_mic_start(); }
    std::string StopAndTakeWav() override {
        size_t n = js_mic_stop();
        std::string wav(n, '\0');
        if (n) js_mic_copy(reinterpret_cast<uint8_t*>(wav.data()));
        return wav;
    }
};

class WebStorage : public Storage {
public:
    std::string Get(std::string_view key, std::string_view fallback) const override {
        char* v = js_storage_get(std::string(key).c_str());
        if (!v) return std::string(fallback);
        std::string s(v);
        std::free(v);
        return s;
    }
    void Set(std::string_view key, std::string_view value) override {
        js_storage_set(std::string(key).c_str(), std::string(value).c_str());
    }
};

class WebSystem : public System {
public:
    int64_t NowMs() const override { return static_cast<int64_t>(emscripten_get_now()); }
    int64_t UnixSeconds() const override { return static_cast<int64_t>(emscripten_date_now() / 1000.0); }
    uint32_t Random() override { return rd_(); }
    void Haptic(int ms) override { js_haptic(ms); }
    void SetVolume(int v) override { volume = v; js_volume(v); }
    void SetFrontlight(int l, int w) override { light = l; js_frontlight(l, w); }
    void Standby(bool on) override { js_standby(on ? 1 : 0); }
    void PowerOff() override { js_power_off(); }
    void Restart() override { js_restart(); }
    int volume = 0, light = 0;

private:
    std::random_device rd_;
};

// ------------------------------------------------------------------ Gerät

WebHttp g_http;
WebAudioOut g_out;
WebAudioIn g_in;
WebStorage g_storage;
WebSystem g_sys;
Platform g_platform{g_http, g_in, g_out, g_storage, g_sys};

uint8_t* g_fb = nullptr;
lv_display_t* g_disp = nullptr;
RefreshPlanner g_planner;
std::unique_ptr<AppController> g_app;
std::unique_ptr<ui::Ui> g_ui;
ui::DeviceStatus g_status;
std::string g_url;

// Kurze Klicks: LVGL fragt den Touch nur alle ~30 ms ab. Ein Druck bleibt deshalb bis zur
// nächsten Abfrage bestehen, auch wenn das Loslassen schon vorher kam.
struct {
    bool down = false;
    bool seen = true;             // Druck wurde von LVGL schon gelesen
    bool release_pending = false;
    int x = 0, y = 0;
} g_touch;

uint32_t Tick() { return static_cast<uint32_t>(emscripten_get_now()); }

void Present(const std::vector<RefreshPlanner::Op>& ops) {
    for (auto& op : ops)
        js_present(g_fb, W, op.rect.x, op.rect.y, op.rect.w, op.rect.h, static_cast<int>(op.mode));
}

void Flush(lv_display_t* d, const lv_area_t* a, uint8_t*) {
    if (g_ui) g_planner.Invalidate({a->x1, a->y1, a->x2 - a->x1 + 1, a->y2 - a->y1 + 1}, g_ui->refresh_hint());
    if (lv_display_flush_is_last(d)) Present(g_planner.Plan());
    lv_display_flush_ready(d);
}

void ReadTouch(lv_indev_t*, lv_indev_data_t* data) {
    data->point.x = g_touch.x;
    data->point.y = g_touch.y;
    data->state = g_touch.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    g_touch.seen = true;
    if (g_touch.release_pending) {
        g_touch.release_pending = false;
        g_touch.down = false;
    }
}

void Boot(UiLang lang) {
    // Reihenfolge: erst Oberfläche, dann App abbauen (die Oberfläche hält eine Referenz auf die App)
    g_ui.reset();
    g_app.reset();
    g_http.Clear();
    js_audio_stop();
    SetUiLang(lang);
    AppConfig c;
    c.url_primary = g_url;
    c.url_secondary = g_url;
    // Der Hub liefert die Seite aus: Bücher und Foto vom Handy kommen von dort (ohne den OpenWebUI-Proxy)
    if (size_t p = g_url.rfind("/api/device/owui"); p != std::string::npos) c.hub_url = g_url.substr(0, p);
    c.api_key = "hub";  // Platzhalter – der Hub setzt den echten Schlüssel ein
    c.lang = lang;
    c.speech = g_storage.Get("speech", "1") == "1";
    c.web_search = g_storage.Get("web_search", "0") == "1";
    g_app = std::make_unique<AppController>(g_platform, c);
    g_ui = std::make_unique<ui::Ui>(*g_app, g_disp, &g_planner);
    g_app->on_change = [](uint32_t dirty) {
        g_ui->OnAppChange(dirty);
        js_changed();
    };
    g_ui->SetDeviceStatus(g_status);
    g_planner.RequestFull();
    g_app->Start();
}

void Loop() {
    if (!g_ui) return;
    g_ui->Tick(g_sys.NowMs());
    lv_timer_handler();
}

// ------------------------------------------------------------------ JSON für die Seite (Messwerte, Tests)

void Esc(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    out += b;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

const char* ScreenName(ui::Screen s) {
    switch (s) {
        case ui::Screen::Conversation: return "conversation";
        case ui::Screen::Keyboard: return "keyboard";
        case ui::Screen::Assistants: return "assistants";
        case ui::Screen::Network: return "network";
        case ui::Screen::Dock: return "dock";
        case ui::Screen::Setup: return "setup";
        case ui::Screen::Chats: return "chats";
        case ui::Screen::Image: return "image";
        case ui::Screen::Meeting: return "meeting";
        case ui::Screen::Settings: return "settings";
        case ui::Screen::Keys: return "keys";
        case ui::Screen::Sleep: return "sleep";
        case ui::Screen::PowerMenu: return "power";
        case ui::Screen::Sources: return "sources";
        case ui::Screen::Reader: return "reader";
        case ui::Screen::Notes: return "notes";
        case ui::Screen::NoteEdit: return "note_edit";
        case ui::Screen::Library: return "library";
        case ui::Screen::Workshop: return "workshop";
        case ui::Screen::Inbox: return "inbox";
    }
    return "?";
}

}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void owui_init(const char* url, int lang) {
    g_url = url;
    lv_init();
    lv_tick_set_cb(Tick);
    g_fb = static_cast<uint8_t*>(std::malloc(W * H));
    std::memset(g_fb, 0xFF, W * H);
    g_disp = lv_display_create(W, H);
    lv_display_set_color_format(g_disp, LV_COLOR_FORMAT_L8);
    lv_display_set_buffers(g_disp, g_fb, nullptr, W * H, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(g_disp, Flush);
    lv_indev_t* touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, ReadTouch);
    g_status.setup_ssid = "OWUI-Ink-WEB1";
    g_status.setup_password = "virtuell-0000";
    g_status.ssid = "Browser";
    Boot(lang == 1 ? UiLang::En : UiLang::De);
    emscripten_set_main_loop(Loop, 0, false);
}

EMSCRIPTEN_KEEPALIVE void owui_restart(int lang) { Boot(lang == 1 ? UiLang::En : UiLang::De); }

// Plattform-Rückrufe aus device_lib.js
EMSCRIPTEN_KEEPALIVE void owui_http_head(uint32_t id, int status, const char* ctype) { g_http.Head(id, status, ctype); }
EMSCRIPTEN_KEEPALIVE void owui_http_data(uint32_t id, const uint8_t* p, size_t n) { g_http.Data(id, p, n); }
EMSCRIPTEN_KEEPALIVE void owui_http_done(uint32_t id, int err) { g_http.Done(id, err); }
EMSCRIPTEN_KEEPALIVE void owui_audio_idle() {
    if (g_out.on_idle) g_out.on_idle();
}

// Bedienung
EMSCRIPTEN_KEEPALIVE void owui_touch(int x, int y, int down) {
    g_touch.x = x;
    g_touch.y = y;
    if (down) {
        if (!g_touch.down) g_touch.seen = false;
        g_touch.down = true;
        g_touch.release_pending = false;
    } else if (g_touch.down && !g_touch.seen) {
        g_touch.release_pending = true;
    } else {
        g_touch.down = false;
    }
}
EMSCRIPTEN_KEEPALIVE void owui_key(int key, int pressed) {
    if (g_ui) g_ui->OnKey(static_cast<ui::Key>(key), pressed != 0);
}
EMSCRIPTEN_KEEPALIVE void owui_show(int screen) {
    if (g_ui) g_ui->Show(static_cast<ui::Screen>(screen));
}

// Szenarien
EMSCRIPTEN_KEEPALIVE void owui_set_clock(const char* time, const char* date) {
    g_status.time = time;
    g_status.date = date;
    if (g_ui) g_ui->SetDeviceStatus(g_status);
}
EMSCRIPTEN_KEEPALIVE void owui_set_power(int battery, int charging, int docked) {
    g_status.battery = battery;
    g_status.charging = charging != 0;
    g_status.docked = docked != 0;
    if (g_ui) g_ui->SetDeviceStatus(g_status);
}
EMSCRIPTEN_KEEPALIVE void owui_set_network(int wifi_up, int wifi_healthy, int cell_up, int cellular_present) {
    g_status.wifi_bars = wifi_up ? (wifi_healthy ? 4 : 1) : 0;
    g_status.cell_bars = cell_up ? 3 : 0;
    g_status.cellular_present = cellular_present != 0;
    g_status.operator_name = cell_up ? "Virtuell 4G" : "";
    if (g_ui) g_ui->SetDeviceStatus(g_status);
    if (g_app) g_app->SetLinkState({wifi_up != 0, cell_up != 0, wifi_healthy != 0});
}
EMSCRIPTEN_KEEPALIVE void owui_set_data_saver(int mode) {
    if (g_app) g_app->SetDataSaver(static_cast<DataSaver>(mode));
}
EMSCRIPTEN_KEEPALIVE void owui_set_speech(int on) {
    g_storage.Set("speech", on ? "1" : "0");
    if (g_app) g_app->SetSpeech(on != 0);
}
EMSCRIPTEN_KEEPALIVE void owui_set_web_search(int on) {
    g_storage.Set("web_search", on ? "1" : "0");
    if (g_app) g_app->SetWebSearch(on != 0);
}
EMSCRIPTEN_KEEPALIVE void owui_submit_text(const char* text) {
    if (g_app) g_app->SubmitText(text);
}
// Schnellstart-Kacheln aus dem Hub ("" = Vorgaben des Geräts)
EMSCRIPTEN_KEEPALIVE void owui_set_quick(const char* json) {
    if (g_app) g_app->SetQuickActions(json);
}
// Abgleich mit dem Hub (hub_sync.h): Einstellungen aus der Ferne, Bericht, Wörter vergessen
EMSCRIPTEN_KEEPALIVE int owui_hub_settings(const char* json) {
    if (!g_ui) return 0;
    int64_t rev = std::atoll(g_storage.Get("hub_rev", "0").c_str());
    DeviceSettings s = g_ui->settings();
    std::string model;
    if (!ApplyHubSettings(json, s, rev, &model)) return 0;
    g_storage.Set("hub_rev", std::to_string(rev));
    g_ui->SetSettings(s);
    if (g_app && !model.empty()) g_app->SetDefaultModel(model);
    return 1;
}
EMSCRIPTEN_KEEPALIVE const char* owui_device_report() {
    static std::string out;
    if (!g_app || !g_ui) return "{}";
    ReportStatus st;
    st.battery = g_status.battery;
    st.charging = g_status.charging;
    st.docked = g_status.docked;
    st.wifi_bars = g_status.wifi_bars;
    st.online = g_app->link() != NetLink::None;
    st.screen = ScreenName(g_ui->screen());
    for (const auto& c : g_app->chats())
        if (!g_app->chat_id().empty() && c.id == g_app->chat_id()) st.chat = c.title;
    std::string lb = g_storage.Get("last_book", "");
    size_t a = lb.find('\n');
    if (a != std::string::npos) st.book = lb.substr(a + 1, lb.find('\n', a + 1) - a - 1);
    st.queued = !g_app->queued_question().empty();
    out = DeviceReportJson(OWUI_VERSION, g_ui->settings(), g_app->words(), g_app->config().model, &st);
    return out.c_str();
}
EMSCRIPTEN_KEEPALIVE void owui_forget_words(const char* json) {
    if (g_app) g_app->ForgetWords(json);
}
// Verlauf (für Tests; am Gerät über die Chat-Liste)
EMSCRIPTEN_KEEPALIVE void owui_search_chats(const char* q) {
    if (g_app) g_app->SearchChats(q);
}
EMSCRIPTEN_KEEPALIVE void owui_pin_chat(const char* id) {
    if (g_app) g_app->TogglePinChat(id);
}
EMSCRIPTEN_KEEPALIVE void owui_delete_chat(const char* id) {
    if (g_app) g_app->DeleteChat(id);
}
// PC-Tastatur → Bildschirmtastatur; 1 = verarbeitet (sonst gelten die Gerätetasten)
EMSCRIPTEN_KEEPALIVE int owui_kb_input(const char* utf8) { return g_ui && g_ui->KeyboardInput(utf8) ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE int owui_kb_back() { return g_ui && g_ui->KeyboardBackspace() ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE int owui_kb_submit() { return g_ui && g_ui->KeyboardSubmit() ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE int owui_kb_choose(int i) { return g_ui && i >= 0 && g_ui->ChooseSuggestion(size_t(i)) ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE void owui_save_note(const char* text) {
    if (g_app) g_app->SaveNote({}, {}, text ? text : "");
}
// Für Tests: Mitte des ersten sichtbaren Texts (Label) mit genau diesem Inhalt, als x * 65536 + y; -1 = keiner
static int FindText(lv_obj_t* o, const char* text) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return -1;
    if (lv_obj_check_type(o, &lv_label_class) && std::strcmp(lv_label_get_text(o), text) == 0) {
        lv_area_t a;
        lv_obj_get_coords(o, &a);
        return ((a.x1 + a.x2) / 2) * 65536 + (a.y1 + a.y2) / 2;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i)
        if (int r = FindText(lv_obj_get_child(o, i), text); r >= 0) return r;
    return -1;
}
EMSCRIPTEN_KEEPALIVE int owui_find_text(const char* text) { return FindText(lv_screen_active(), text); }
EMSCRIPTEN_KEEPALIVE int owui_open_reader() { return g_ui && g_ui->OpenReader() ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE int owui_open_sources() { return g_ui && g_ui->OpenSources() ? 1 : 0; }

// Zustand als JSON (Messwerte-Leiste und Playwright-Tests)
EMSCRIPTEN_KEEPALIVE const char* owui_state_json() {
    static std::string out;
    out.clear();
    if (!g_app || !g_ui) return "{}";
    out += "{\"state\":";
    Esc(out, ToString(g_app->state()));
    out += ",\"screen\":";
    Esc(out, ScreenName(g_ui->screen()));
    out += ",\"page\":" + std::to_string(g_ui->page()) + ",\"pages\":" + std::to_string(g_ui->page_count());
    out += ",\"link\":" + std::to_string(static_cast<int>(g_app->link()));
    out += ",\"model\":";
    const ModelInfo* m = g_app->current_model();
    Esc(out, m ? m->name : "");
    out += ",\"models\":" + std::to_string(g_app->models().size());
    out += ",\"chat_id\":";
    Esc(out, g_app->chat_id());
    out += std::string(",\"speech\":") + (g_app->config().speech ? "true" : "false");
    out += std::string(",\"web_search\":") + (g_app->config().web_search ? "true" : "false");
    out += ",\"images\":" + std::to_string(g_app->images_ready());
    out += ",\"status\":";
    Esc(out, g_app->live_status());
    out += ",\"chat_query\":";
    Esc(out, g_app->chat_query());
    out += std::string(",\"loading\":") + (g_app->chats_loading() ? "true" : "false") + ",\"chats\":[";
    for (size_t i = 0; i < g_app->chats().size(); ++i) {
        const auto& c = g_app->chats()[i];
        if (i) out += ",";
        out += "{\"id\":";
        Esc(out, c.id);
        out += ",\"title\":";
        Esc(out, c.title);
        out += std::string(",\"pinned\":") + (c.pinned ? "true" : "false") + "}";
    }
    out += "]";
    out += ",\"notes\":[";
    for (size_t i = 0; i < g_app->notes().size(); ++i) {
        const auto& n = g_app->notes()[i];
        if (i) out += ",";
        out += "{\"id\":";
        Esc(out, n.id);
        out += ",\"title\":";
        Esc(out, n.title);
        out += std::string(",\"pinned\":") + (n.pinned ? "true" : "false") + "}";
    }
    out += "],\"notes_queued\":" + std::to_string(g_app->notes_queued());
    out += ",\"books\":" + std::to_string(g_app->books().size());
    out += ",\"chapter\":" + std::to_string(g_app->chapter().index) + ",\"chapter_chars\":" +
           std::to_string(g_app->chapter().text.size());
    out += std::string(",\"photo\":") + (g_app->photo() ? "true" : "false");
    out += ",\"inbox\":{\"items\":" + std::to_string(g_app->inbox().size()) + ",\"unread\":" +
           std::to_string(g_app->inbox_unread()) + "}";
    out += std::string(",\"workshop\":{\"available\":") + (g_app->workshop_available() ? "true" : "false") +
           ",\"tasks\":" + std::to_string(g_app->workshop_tasks().size()) + ",\"task\":";
    if (const auto& t = g_app->workshop_task()) {
        out += "{\"id\":";
        Esc(out, t->id);
        out += ",\"state\":";
        Esc(out, t->state);
        out += ",\"preview\":" + std::string(t->preview ? "true" : "false") + ",\"actions\":" +
               std::to_string(t->actions.size()) + ",\"firmware\":";
        Esc(out, t->firmware);
        out += "}";
    } else {
        out += "null";
    }
    out += "}";
    out += ",\"kb_text\":";
    Esc(out, g_ui->keyboard_text());
    out += ",\"suggestions\":[";
    for (size_t i = 0; i < g_ui->suggestions().size(); ++i) {
        if (i) out += ",";
        Esc(out, g_ui->suggestions()[i]);
    }
    out += "]";
    {
        const DeviceSettings& ds = g_ui->settings();
        out += ",\"lang\":\"" + std::string(g_app->config().lang == UiLang::De ? "de" : "en") + "\"";
        out += ",\"volume\":" + std::to_string(ds.volume) + ",\"light\":" + std::to_string(g_sys.light) +
               ",\"light_setting\":" + std::to_string(ds.light) + ",\"warmth\":" + std::to_string(ds.warmth) +
               ",\"font\":" + std::to_string(ds.font) + ",\"quick_open\":" + (g_ui->quick_open() ? "true" : "false");
    }
    {
        const MeetingState& mt = g_app->meeting();
        out += ",\"meeting\":{\"active\":" + std::string(mt.active ? "true" : "false") +
               ",\"finished\":" + (mt.finished ? "true" : "false") +
               ",\"segments\":" + std::to_string(mt.segments.size()) + ",\"done\":" + std::to_string(mt.done()) + "}";
    }
    out += ",\"tool\":";
    Esc(out, g_app->tool_name());
    out += ",\"error\":";
    if (g_app->error()) {
        out += "{\"text\":";
        Esc(out, Tr(g_app->error()->id));
        out += ",\"detail\":";
        Esc(out, g_app->error()->detail);
        out += g_app->error()->fatal ? ",\"fatal\":true}" : ",\"fatal\":false}";
    } else {
        out += "null";
    }
    const auto& lat = g_app->latency();
    out += ",\"latency\":{\"transcript\":" + std::to_string(lat.transcript) +
           ",\"first_token\":" + std::to_string(lat.first_token) + ",\"first_audio\":" + std::to_string(lat.first_audio) +
           "}";
    const auto& u = g_app->data_usage();
    out += ",\"data_month\":" + std::to_string(u.used(u.month()));
    out += ",\"follow_ups\":[";
    for (size_t i = 0; i < g_app->follow_ups().size(); ++i) {
        if (i) out += ',';
        Esc(out, g_app->follow_ups()[i]);
    }
    out += "],\"quick\":[";
    for (size_t i = 0; i < g_app->quick_actions().size(); ++i) {
        if (i) out += ',';
        Esc(out, g_app->quick_actions()[i].label);
    }
    out += "],\"messages\":[";
    bool first = true;
    for (auto& msg : g_app->messages()) {
        if (!first) out += ',';
        first = false;
        out += "{\"role\":";
        Esc(out, msg.role);
        out += ",\"text\":";
        Esc(out, msg.text);
        out += ",\"sources\":" + std::to_string(msg.sources.size());
        out += msg.streaming ? ",\"streaming\":true" : ",\"streaming\":false";
        out += msg.interrupted ? ",\"interrupted\":true}" : ",\"interrupted\":false}";
    }
    out += "]}";
    return out.c_str();
}

}  // extern "C"
