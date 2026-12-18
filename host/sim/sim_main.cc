// PC-Simulator: rendert alle Bildschirme der echten Oberfläche (LVGL + AppController) als PNG,
// 684×1216, auf 16 Graustufen reduziert wie auf dem E-Ink-Panel.
//   owui_sim <ausgabeordner>
#include <chrono>
#include <functional>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../fakes/fake_platform.h"
#include "lvgl.h"
#include "owui/app_controller.h"
#include "owui/hid_keyboard.h"
#include "owui/provisioning.h"
#include "owui_ui/ui.h"
#include "png_writer.h"
#include "owui/image_pipeline.h"
#include "sim_image.inc"

using namespace owui;
using namespace owui::fake;

namespace {

constexpr int W = 684, H = 1216;
uint32_t g_ms = 0;
uint32_t Tick() { return g_ms; }

std::vector<uint8_t> g_fb(W * H, 0xFF);
RefreshPlanner g_planner;
ui::Ui* g_ui = nullptr;
int g_ops_fast = 0, g_ops_quality = 0, g_ops_full = 0;

struct Touch {
    bool down = false;
    int x = 0, y = 0;
} g_touch;

void Flush(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    // DIRECT-Modus: px ist der ganze Framebuffer; nur Bereich an den Planer melden
    (void)px;
    if (g_ui)
        g_planner.Invalidate({a->x1, a->y1, a->x2 - a->x1 + 1, a->y2 - a->y1 + 1}, g_ui->refresh_hint());
    if (lv_display_flush_is_last(d)) {
        for (auto& op : g_planner.Plan()) {
            if (op.mode == RefreshMode::Fast) ++g_ops_fast;
            else if (op.mode == RefreshMode::Quality) ++g_ops_quality;
            else ++g_ops_full;
        }
    }
    lv_display_flush_ready(d);
}

void ReadTouch(lv_indev_t*, lv_indev_data_t* data) {
    data->point.x = g_touch.x;
    data->point.y = g_touch.y;
    data->state = g_touch.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void Pump(int ms = 50) {
    for (int t = 0; t < ms; t += 10) {
        g_ms += 10;
        if (g_ui) g_ui->Tick(g_ms);
        lv_timer_handler();
    }
    lv_refr_now(nullptr);
}

template <typename... A>
std::string Fmt(const char* f, A... a) {
    char buf[256];
    std::snprintf(buf, sizeof buf, f, a...);
    return buf;
}

void Tap(int x, int y) {
    g_touch = {true, x, y};
    Pump(60);
    g_touch.down = false;
    Pump(60);
}

// Tippt auf die Mitte des ersten sichtbaren Labels mit genau diesem Text; false = keins
bool FindLabel(lv_obj_t* o, const char* text, lv_area_t& out) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
    if (lv_obj_check_type(o, &lv_label_class) && std::strcmp(lv_label_get_text(o), text) == 0) {
        lv_obj_get_coords(o, &out);
        return true;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i)
        if (FindLabel(lv_obj_get_child(o, i), text, out)) return true;
    return false;
}
// Label, dessen Text sub enthält; Mitte des ersten Buchstabens von sub in Bildschirmkoordinaten
bool FindTextPos(lv_obj_t* o, const char* sub, lv_point_t& out) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return false;
    bool span = lv_obj_check_type(o, &lv_spangroup_class);
    if (lv_obj_check_type(o, &lv_label_class) || span) {
        std::string t;
        const lv_font_t* font = nullptr;
        if (span) {
            for (uint32_t i = 0; i < lv_spangroup_get_span_count(o); ++i) {
                lv_span_t* sp = lv_spangroup_get_child(o, static_cast<int32_t>(i));
                if (const char* x = lv_span_get_text(sp)) t += x;
                lv_style_value_t v;
                if (!font && lv_style_get_prop(lv_span_get_style(sp), LV_STYLE_TEXT_FONT, &v) == LV_STYLE_RES_FOUND)
                    font = static_cast<const lv_font_t*>(v.ptr);
            }
        } else {
            t = lv_label_get_text(o);
        }
        size_t f = t.find(sub);
        if (f != std::string::npos) {
            uint32_t letter = 0;
            for (size_t k = 0; k < f; ++k) if ((static_cast<unsigned char>(t[k]) & 0xC0) != 0x80) ++letter;
            lv_area_t a;
            lv_obj_get_coords(o, &a);
            lv_obj_t* l = o;
            if (span) {  // wie in ui_lookup.cc: gleich umbrochenes, unsichtbares Label
                l = lv_label_create(lv_obj_get_parent(o));
                lv_obj_add_flag(l, LV_OBJ_FLAG_IGNORE_LAYOUT);
                lv_obj_set_width(l, lv_area_get_width(&a));
                if (font) lv_obj_set_style_text_font(l, font, 0);
                lv_obj_set_style_text_line_space(l, lv_obj_get_style_text_line_space(o, LV_PART_MAIN), 0);
                lv_label_set_text(l, t.c_str());
                lv_obj_update_layout(l);
            }
            lv_point_t p;
            lv_label_get_letter_pos(l, letter + 1, &p);
            if (span) lv_obj_delete(l);
            out = {a.x1 + p.x + 4, a.y1 + p.y + 12};
            return true;
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i)
        if (FindTextPos(lv_obj_get_child(o, i), sub, out)) return true;
    return false;
}

void LongPress(int x, int y) {
    g_touch = {true, x, y};
    Pump(800);
    g_touch.down = false;
    Pump(60);
}

bool TapText(const char* text) {
    lv_area_t a;
    if (!FindLabel(lv_screen_active(), text, a)) return false;
    Tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
    return true;
}

std::string g_out;
std::vector<std::pair<std::string, std::string>> g_shots;

#include "sim_photo.inc"

int g_tap_y_first_pinned = 56 + 96 + 125 + 60;
// Texte, die aus ihrem Kasten oder vom Bildschirm ragen (z. B. lange englische/deutsche Wörter in festen Knöpfen)
int g_overflow = 0;
static bool Scrolls(lv_obj_t* o) {
    for (; o; o = lv_obj_get_parent(o))
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) && (lv_obj_get_scroll_top(o) || lv_obj_get_scroll_bottom(o) ||
                                                           lv_obj_get_scroll_left(o) || lv_obj_get_scroll_right(o)))
            return true;
    return false;
}
static void CheckOverflow(lv_obj_t* o, const std::string& shot) {
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t* c = lv_obj_get_child(o, i);
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        if (lv_obj_check_type(c, &lv_label_class)) {
            lv_area_t a, p;
            lv_obj_get_coords(c, &a);
            lv_obj_get_coords(o, &p);
            const char* t = lv_label_get_text(c);
            bool off = a.x1 < 0 || a.x2 >= W;
            bool out = a.x1 < p.x1 - 1 || a.x2 > p.x2 + 1;
            if (t && *t && (off || out) && !Scrolls(o)) {
                ++g_overflow;
                std::printf("  Text ragt heraus (%s): „%.40s“ x %d..%d, Kasten %d..%d\n", shot.c_str(), t, (int)a.x1, (int)a.x2,
                            (int)p.x1, (int)p.x2);
            }
        }
        CheckOverflow(c, shot);
    }
}

void Shot(const std::string& name, const std::string& caption) {
    Pump(400);
    CheckOverflow(lv_screen_active(), name);
    std::vector<uint8_t> q(g_fb.size());
    for (size_t i = 0; i < g_fb.size(); ++i) q[i] = static_cast<uint8_t>(((g_fb[i] * 15 + 127) / 255) * 17);  // 16 Graustufen
    std::string file = g_out + "/" + name + ".png";
    sim::WritePngGray(file, q.data(), W, H, W);
    g_shots.push_back({name, caption});
    std::printf("%-28s fast=%d quality=%d full=%d  page %d/%d\n", name.c_str(), g_ops_fast, g_ops_quality, g_ops_full,
                g_ui ? g_ui->page() : 0, g_ui ? g_ui->page_count() : 0);
    g_ops_fast = g_ops_quality = g_ops_full = 0;
}

const char* kAnswerDe =
    "## Dein Tag\n"
    "Heute ist es in Berlin **sonnig bei 12 Grad** [1]. Am Nachmittag ziehen Wolken auf.\n\n"
    "- 10:00 Team-Call mit dem Projektteam\n"
    "- 13:30 Zahnarzt in der Torstraße\n"
    "- 18:00 Laufen im Park\n\n"
    "Denk an einen leichten Schirm – laut Nachrichten [2] kann es abends kurz regnen.";
const char* kAnswerEn =
    "## Your day\n"
    "It is **sunny and 12 °C** in Berlin today [1]. Clouds move in during the afternoon.\n\n"
    "- 10:00 team call\n- 13:30 dentist\n- 18:00 run in the park\n\n"
    "Take a light umbrella – the news [2] says it may rain briefly tonight.";
const char* kSources8 =
    R"({"sources":[{"source":{"name":"websuche","type":"web_search"},"document":["a","b","c","d","e","f","g","h"],"metadata":[)"
    R"({"source":"https://www.wetter.example/heidelberg","title":"Wetter Heidelberg – 14-Tage-Vorhersage","link":"https://www.wetter.example/heidelberg"},)"
    R"({"source":"https://www.dwd.example/DE/wetter/vorhersagen_und_uebersichten/baden-wuerttemberg/rhein-neckar.html?view=morgen","title":"Deutscher Wetterdienst – Vorhersage Rhein-Neckar","link":"https://www.dwd.example/DE/wetter/vorhersagen_und_uebersichten/baden-wuerttemberg/rhein-neckar.html?view=morgen"},)"
    R"({"source":"https://regenradar.example/karte","title":"Regenradar","link":"https://regenradar.example/karte"},)"
    R"({"source":"https://news.example.com/2026/12/13/glaette-am-montagmorgen","title":"Glätte am Montagmorgen: Was Pendler wissen müssen","link":"https://news.example.com/2026/12/13/glaette-am-montagmorgen"},)"
    R"({"source":"https://example.net/pollen","title":"Pollenflug","link":"https://example.net/pollen"},)"
    R"({"source":"https://wiki.example.org/wiki/Heidelberg#Klima","title":"Heidelberg – Klima","link":"https://wiki.example.org/wiki/Heidelberg#Klima"},)"
    R"({"source":"https://example.org/unwetter","title":"Unwetterwarnungen","link":"https://example.org/unwetter"},)"
    R"({"source":"https://verkehr.example/a5","title":"Verkehrslage A5","link":"https://verkehr.example/a5"}]}]})";
const char* kSources =
    R"({"sources":[{"source":{"name":"wetter berlin","type":"web_search"},"document":["a","b"],"metadata":[{"source":"https://www.wetter.de/berlin","title":"Wetter Berlin","link":"https://www.wetter.de/berlin"},{"source":"https://example.org/news","title":"Nachrichten des Tages","link":"https://example.org/news"}]}]})";

struct Session {
    FakePlatform f;
    std::unique_ptr<AppController> app;
    std::unique_ptr<ui::Ui> ui;
    lv_display_t* disp;

    Session(lv_display_t* d, UiLang lang, bool speech = true, bool hub = false, bool configured = true) : disp(d) {
        AppConfig c;
        if (hub) c.hub_url = "http://hub.lan:8800";
        if (configured) c.url_primary = "http://owui.lan:8080";
        c.url_secondary = "https://owui.example.org";
        c.api_key = "sk-sim";
        c.lang = getenv("OWUI_SIM_LANG_EN") ? UiLang::En : lang;  // Textlängen-Lauf: alles auf Englisch
        c.speech = speech;
        app = std::make_unique<AppController>(f.platform, c);
        ui = std::make_unique<ui::Ui>(*app, d, &g_planner);
        g_ui = ui.get();
        app->on_change = [this](uint32_t dirty) { ui->OnAppChange(dirty); };
        ui::DeviceStatus s;
        s.time = "14:32";
        s.date = lang == UiLang::De ? "Sonntag, 13. Dezember" : "Sunday, December 13";
        s.battery = 82;
        s.wifi_bars = 3;
        s.cell_bars = 2;
        s.ssid = "Zuhause";
        s.operator_name = "Telekom.de";
        s.setup_ssid = "OWUI-Ink-4F2A";
        s.setup_password = "fern-7193-kiesel";
        ui->SetDeviceStatus(s);
        if (!configured) return;  // Ersteinrichtung: nichts laden
        app->Start();
        f.http.Respond(f.http.Find("/api/models")->id, 200, "application/json", {kModelsJson});
    }
    ~Session() { g_ui = nullptr; }
    const char* sources_json = nullptr;  // statt kSources

    void Ask(const std::string& q, const std::string& answer, bool sources, bool finish = true) {
        app->SubmitText(q);
        auto* chat = f.http.Find("/api/chat/completions");
        std::vector<std::string> chunks;
        if (sources) chunks.push_back(std::string("data: ") + (sources_json ? sources_json : kSources) + "\n\n");
        for (size_t i = 0; i < answer.size(); i += 40) chunks.push_back(Sse(answer.substr(i, 40)));
        if (!finish) {
            PendingRequest r = *chat;
            r.h.on_head({200, "text/event-stream"});
            for (auto& c : chunks) r.h.on_data(c);
            return;
        }
        chunks.push_back(kSseEnd);
        f.http.Respond(chat->id, 200, "text/event-stream", chunks);
        if (auto* s = f.http.Find("/api/v1/chats/new")) f.http.Respond(s->id, 200, "application/json", {R"({"id":"c1"})"});
        for (auto* t = f.http.Find("/api/v1/audio/speech"); t; t = f.http.Find("/api/v1/audio/speech"))
            f.http.Respond(t->id, 200, "audio/mpeg", {"ID3"});
        f.out.FinishAll();
    }
    void FollowUps(const std::string& json) {
        if (auto* fu = f.http.Find("/api/v1/system_model/follow_up/completions"))
            f.http.Respond(fu->id, 200, "application/json", {json});
    }
};

void WriteIndex() {
    std::string html = "<!doctype html><meta charset=utf-8><title>OWUI Ink – Simulator</title>"
                       "<style>body{font-family:system-ui;background:#f4f4f4;margin:24px}figure{display:inline-block;"
                       "margin:12px;text-align:center}img{width:342px;border:1px solid #999;background:#fff}"
                       "figcaption{font-size:14px;margin-top:6px}</style><h1>OWUI Ink – Bildschirme aus dem Simulator</h1>";
    for (auto& [n, c] : g_shots) html += "<figure><img src='" + n + ".png'><figcaption>" + c + "</figcaption></figure>";
    FILE* f = std::fopen((g_out + "/index.html").c_str(), "wb");
    if (f) { std::fwrite(html.data(), 1, html.size(), f); std::fclose(f); }
}

}  // namespace

int main(int argc, char** argv) {
    g_out = argc > 1 ? argv[1] : ".";
    lv_init();
    lv_tick_set_cb(Tick);
    lv_display_t* disp = lv_display_create(W, H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_L8);
    lv_display_set_buffers(disp, g_fb.data(), nullptr, static_cast<uint32_t>(g_fb.size()), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, Flush);
    lv_indev_t* touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, ReadTouch);

    const char* fu_de = R"({"choices":[{"message":{"content":"{\"follow_ups\":[\"Wie wird das Wetter morgen?\",\"Erinnere mich um 13 Uhr an den Zahnarzt\",\"Welche Laufstrecke passt heute?\"]}"}}]})";
    const char* fu_en = R"({"choices":[{"message":{"content":"{\"follow_ups\":[\"What about tomorrow?\",\"Remind me about the dentist at 1 pm\"]}"}}]})";

    {
        Session s(disp, UiLang::De, true, false, /*configured=*/false);
        s.ui->Show(ui::Screen::Setup);
        Shot("01_einrichtung", "Einrichtung per QR-Code");
    }
    {
        Session s(disp, UiLang::De);
        Shot("02_start", "Leerer Gesprächsbildschirm");
        s.ui->OnKey(ui::Key::Talk, true);
        Shot("03_zuhoeren", "Sprechtaste gehalten – hört zu");
        s.ui->OnKey(ui::Key::Talk, false);
        Shot("04_verstehe", "Loslassen – Spracherkennung läuft");
        s.f.sys.now += 400;  // Nachlauf der Aufnahme (stt_tail_ms)
        s.app->Tick(s.f.sys.now);
        auto* stt = s.f.http.Find("/api/v1/audio/transcriptions");
        s.f.http.Respond(stt->id, 200, "application/json", {R"({"text":"Was steht heute an?"})"});
        Shot("05_denkt_nach", "Frage gesendet – denkt nach");
        auto* chat = s.f.http.Find("/api/chat/completions");
        PendingRequest r = *chat;  // Kopie: reqs wächst, sobald TTS-Anfragen dazukommen
        r.h.on_head({200, "text/event-stream"});
        r.h.on_data(std::string("data: ") + kSources + "\n\n");
        std::string a = kAnswerDe;
        r.h.on_data(Sse(a.substr(0, 150)));
        Shot("06_antwortet", "Antwort kommt an und wird vorgelesen");
        r.h.on_data(Sse(a.substr(150)));
        r.h.on_data(kSseEnd);
        r.h.on_done(HttpError::None);
        s.f.http.reqs[r.id - 1].finished = true;
        for (auto* t = s.f.http.Find("/api/v1/audio/speech"); t; t = s.f.http.Find("/api/v1/audio/speech"))
            s.f.http.Respond(t->id, 200, "audio/mpeg", {"ID3"});
        s.f.out.FinishAll();
        s.FollowUps(fu_de);
        Shot("07_antwort_fertig", "Fertige Antwort mit Quellen und Vorschlägen");
    }
    {
        Session s(disp, UiLang::De);
        std::string longer;
        for (int i = 1; i <= 9; ++i)
            longer += "### Schritt " + std::to_string(i) + "\nEin etwas längerer Absatz, damit die Antwort über mehrere Seiten "
                      "läuft und das Blättern mit den Tasten sichtbar wird.\n\n";
        longer += "```\nsudo systemctl restart open-webui\n```\n\n![Diagramm der Architektur](/api/v1/files/abc/content)";
        s.Ask("Wie richte ich das ein?", longer, false);
        Shot("08_lange_antwort_s1", "Lange Antwort – Seite 1");
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, true);
        Shot("09_lange_antwort_weiter", "Weitergeblättert (Code und Bild)");
    }
    {
        Session s(disp, UiLang::De);
        s.Ask("Was steht heute an?", kAnswerDe, true);
        s.FollowUps(fu_de);
        s.ui->Show(ui::Screen::Keyboard);
        s.ui->SetKeyboardText("Verschieb den Zahnarzt auf 15 Uhr und sag Bescheid");
        Shot("10_tastatur", "Bildschirmtastatur (QWERTZ mit Umlauten)");
        s.ui->Show(ui::Screen::Assistants);
        Shot("11_assistenten", "Assistent wählen");
        LinkState ls;
        ls.wifi_up = false;
        ls.cellular_up = true;
        s.app->SetLinkState(ls);
        s.ui->Show(ui::Screen::Network);
        Shot("12_netzwerk_4g", "Netzwerk: unterwegs über 4G");
        ui::DeviceStatus d;
        d.time = "07:45";
        d.date = "Montag, 14. Dezember";
        d.battery = 64;
        d.charging = true;
        d.docked = true;
        d.wifi_bars = 4;
        s.app->SetLinkState(LinkState{true, true, true});
        s.ui->Show(ui::Screen::Conversation);
        s.ui->SetDeviceStatus(d);
        Shot("13_dock", "Docking-Modus");
    }
    {
        Session s(disp, UiLang::De);
        s.app->SubmitText("Hallo?");
        auto* chat = s.f.http.Find("/api/chat/completions");
        s.f.http.Respond(chat->id, 401, "application/json", {R"({"detail":"Not authenticated"})"});
        Shot("14_fehler_schluessel", "Fehler mit Lösungsweg");
    }
    {
        Session s(disp, UiLang::En);
        s.Ask("What's on today?", kAnswerEn, true);
        s.FollowUps(fu_en);
        Shot("15_en_answer", "English: answer");
        s.ui->Show(ui::Screen::Keyboard);
        s.ui->SetKeyboardText("Move the dentist to 3 pm");
        Shot("16_en_keyboard", "English: QWERTY keyboard");
    }
    {
        // Bedienung per Touch: Tastatur öffnen, tippen, senden
        Session s(disp, UiLang::De);
        Tap(24 + 75, H - 64);  // „Tastatur“
        int kb_top = H - (4 * 84 + 3 * 10 + 24);
        int key_w = (W - 24) / 11;
        auto key = [&](int row, int col) { Tap(12 + col * key_w + key_w / 2, kb_top + 12 + row * 94 + 42); };
        key(0, 4);  // t
        key(0, 2);  // e
        key(1, 1);  // s
        key(0, 4);  // t
        Shot("17_touch_tippen", "Per Touch getippt");
        Tap(W - 32 - 95, 56 + 48);  // „Senden“
        Shot("18_touch_gesendet", "Gesendet");
        auto* chat = s.f.http.Find("/api/chat/completions");
        std::printf("Touch-Test: %s\n", chat && chat->req.body.find("\"test\"") != std::string::npos ? "OK" : "FEHLER");
        if ((!chat || chat->req.body.find("\"test\"") == std::string::npos)) return 1;
    }
    {
        // Verlauf: Liste, Chat öffnen, weiterführen; Werkzeug läuft
        Session s(disp, UiLang::De);
        s.ui->Show(ui::Screen::Conversation);
        Tap(W - 24 - 75, H - 64);  // „Chats“
        int64_t now = s.f.sys.unix_s;
        std::string list = "[{\"id\":\"c1\",\"title\":\"Frauenkirche Dresden\",\"updated_at\":" + std::to_string(now - 3600) +
                           "},{\"id\":\"c2\",\"title\":\"Rezept Linsensuppe\",\"updated_at\":" + std::to_string(now - 90000) +
                           "},{\"id\":\"c3\",\"title\":\"Zugverbindung nach Wien über München und Salzburg\",\"updated_at\":" +
                           std::to_string(now - 6 * 86400) + "},{\"id\":\"c4\",\"title\":\"Steuererklärung 2025\",\"updated_at\":" +
                           std::to_string(now - 400 * 86400) + "}]";
        if (auto* r = s.f.http.Find("/api/v1/chats/?page=1")) s.f.http.Respond(r->id, 200, "application/json", {list});
        Shot("19_chats", "Verlauf: Chats aus OpenWebUI");
        Tap(W / 2, 56 + 96 + 125);  // erster Chat unter „Neuer Chat“
        if (auto* r = s.f.http.Find("/api/v1/chats/c1"))
            s.f.http.Respond(r->id, 200, "application/json", {R"({"id":"c1","title":"Frauenkirche Dresden","chat":{"models":["ink-assistant"],"history":{"currentId":"a1","messages":{"u1":{"id":"u1","parentId":null,"role":"user","content":"Wann wurde die Frauenkirche wieder aufgebaut?"},"a1":{"id":"a1","parentId":"u1","role":"assistant","content":"Der **Wiederaufbau** dauerte von 1994 bis 2005. Geweiht wurde sie am 30. Oktober 2005."}}}}})"});
        Shot("20_chat_geoeffnet", "Alten Chat geöffnet – weiterreden");
        // In der Weboberfläche weitergeführt: „Aktualisieren“ holt den Stand, Antwort läuft dort noch
        Pump(200);
        bool refresh_tap = TapText(Tr(StrId::ChatRefresh));
        if (auto* r = s.f.http.Find("/api/v1/chats/c1"))
            s.f.http.Respond(r->id, 200, "application/json", {R"({"id":"c1","title":"Frauenkirche Dresden","chat":{"models":["ink-assistant"],"history":{"currentId":"a2","messages":{"u1":{"id":"u1","parentId":null,"role":"user","content":"Wann wurde die Frauenkirche wieder aufgebaut?"},"a1":{"id":"a1","parentId":"u1","role":"assistant","content":"Der **Wiederaufbau** dauerte von 1994 bis 2005. Geweiht wurde sie am 30. Oktober 2005.","done":true},"u2":{"id":"u2","parentId":"a1","role":"user","content":"Wie hoch ist die Kuppel?"},"a2":{"id":"a2","parentId":"u2","role":"assistant","content":"Die steinerne Kuppel ist rund 91 Meter hoch und","done":false}}}}})"});
        Shot("20b_chat_nachgeladen", "In OpenWebUI weitergeführt – nachgeladen, Antwort läuft dort noch");
        std::printf("Nachladen-Test: %s\n", refresh_tap && s.app->messages().size() == 4 && s.app->remote_running() ? "OK" : "FEHLER");
        if ((!refresh_tap || s.app->messages().size() != 4)) return 1;
        s.app->SubmitText("Wer hat das bezahlt?");
        if (auto* c = s.f.http.Find("/api/chat/completions")) {
            PendingRequest r = *c;
            r.h.on_head({200, "text/event-stream"});
            r.h.on_data(Sse("<tool_call> <function=kiwix_suchen> <parameter=q> Frauenkirche Finanzierung"));
            Shot("21_werkzeug", "Assistent nutzt ein Werkzeug (Rohtext verborgen)");
        }
        std::printf("Verlauf-Test: %s\n", s.app->chat_id() == "c1" ? "OK" : "FEHLER");
        if ((s.app->chat_id() != "c1")) return 1;
    }
    {
        // Zweige: in OpenWebUI neu erzeugte Antwort – „‹ Antwort 2 / 2 ›“ blättert zur ersten
        Session s(disp, UiLang::De);
        s.ui->Show(ui::Screen::Conversation);
        const char* json = R"({"id":"cb","title":"Zweige","chat":{"history":{"currentId":"a2","messages":{
          "u1":{"id":"u1","parentId":null,"role":"user","content":"Erzähl mir einen kurzen Witz.","childrenIds":["a1","a2"]},
          "a1":{"id":"a1","parentId":"u1","role":"assistant","content":"Treffen sich zwei Magnete. Sagt der eine: *Was soll ich heute bloß anziehen?*","childrenIds":[],"done":true},
          "a2":{"id":"a2","parentId":"u1","role":"assistant","content":"Warum können Geister so schlecht lügen? Weil man durch sie hindurchsieht.","childrenIds":[],"done":true}}}}})";
        s.app->OpenChat("cb");
        if (auto* r = s.f.http.Find("/api/v1/chats/cb")) s.f.http.Respond(r->id, 200, "application/json", {json});
        Pump(200);
        Shot("20c_zweige", "Zwei Antworten aus OpenWebUI: Antwort 2 / 2");
        bool tap = TapText("‹");
        if (auto* r = s.f.http.Find("/api/v1/chats/cb")) s.f.http.Respond(r->id, 200, "application/json", {json});
        Pump(200);
        Shot("20d_zweig_gewechselt", "Zur ersten Antwort geblättert");
        bool ok = tap && s.app->messages().size() == 2 && s.app->messages()[1].id == "a1";
        // Foto in einer gespeicherten Frage: als Bild zeigen, nicht als Base64-Text
        s.app->OpenChat("cp");
        if (auto* r = s.f.http.Find("/api/v1/chats/cp")) s.f.http.Respond(r->id, 200, "application/json", {std::string(R"J({"id":"cp","title":"Foto","chat":{"history":{"currentId":"a","messages":{
          "u":{"id":"u","parentId":null,"role":"user","content":"Was siehst du auf dem Foto?","files":[{"type":"image","url":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAHgAAABaCAIAAAD8YgW4AAABwklEQVR4nO3cUU7CUBRFUTAOucPowDosPt4PiVGBePc5xb2/jdyuXB7FmF6P47jYfB/pAf5LQkMJDSU0lNBQQkMJDSU0lNBQQkMJDSU0lNBQQkN9pgd4qG3bfv6Bfd+ZSV7uWvv36F9xv6sTvRH6ZeL72riLoP/E92sl4i0fhkPKo7/5qfIbjUFkVzu80eS6ZVc7Cc1fedA6Bp265tTrZqCz7+LIqwegG24D+Blo6AblFTwJCt2jvCLn4aDblFfYVC3fDN8+CLpznVfMbAR0s/IKmNCjA0poqHHo/nNjNT2nGw01C32WdV6NTutGQwkNJTTUIPS5DujV3MxuNJTQUEJDCQ0lNJTQUEJDCQ0lNJTQUIPQJf8B/lRzM7vRUEJDCQ01C32uY3p0Wjcaahz6LEs9PacbDSU0FAHdf3oAE0Ib3WzNzObRAcVBdy41NhW60W3W5Dz00dFjDU8SOKMbrPkZMh+GWevIq8fuOlLWqddN3t7x1xx8J4Xvo8krz55X+Uf9rEb/x7fh47flm+GcRYPypWej7/O5d2g+yTGQzya1R2v5MHz7hIYSGkpoKKGhhIYSGkpoKKGhhIYSGkpoKKGhbvVJhx2zL6udAAAAAElFTkSuQmCC"}]},
          "a":{"id":"a","parentId":"u","role":"assistant","content":"Einen dunklen Kreis auf grauem Grund.","done":true}}}}})J")});
        Pump(200);
        Shot("20e_foto_frage_geladen", "Gespeicherte Frage mit Foto: Bild statt Base64");
        ok = ok && s.app->messages().size() == 2 && s.app->messages()[0].images.size() == 1 &&
             s.app->messages()[0].text == "Was siehst du auf dem Foto?";
        // Leistung: langer Chat (80 Fragen und Antworten) laden und blättern
        {
            std::string msgs, prev = "null";
            for (int i = 0; i < 80; ++i) {
                std::string u = "u" + std::to_string(i), a = "a" + std::to_string(i);
                std::string ans = "## Teil " + std::to_string(i) + "\\n\\nDas ist eine **längere Antwort** mit mehreren Sätzen. ";
                for (int k = 0; k < 6; ++k) ans += "Hier steht noch ein ganzer Absatz Text, damit die Antwort realistisch lang wird. ";
                ans += "\\n\\n- Punkt eins\\n- Punkt zwei\\n- Punkt drei";
                if (!msgs.empty()) msgs += ",";
                msgs += "\"" + u + "\":{\"id\":\"" + u + "\",\"parentId\":" + prev + ",\"role\":\"user\",\"content\":\"Frage " +
                        std::to_string(i) + "?\"},\"" + a + "\":{\"id\":\"" + a + "\",\"parentId\":\"" + u +
                        "\",\"role\":\"assistant\",\"content\":\"" + ans + "\",\"done\":true}";
                prev = "\"" + a + "\"";
            }
            std::string big = R"({"id":"cl","title":"Lang","chat":{"history":{"currentId":"a79","messages":{)" + msgs + "}}}}";
            auto t0 = std::chrono::steady_clock::now();
            s.app->OpenChat("cl");
            if (auto* r = s.f.http.Find("/api/v1/chats/cl")) s.f.http.Respond(r->id, 200, "application/json", {big});
            Pump(100);
            auto t1 = std::chrono::steady_clock::now();
            std::function<int(lv_obj_t*)> count = [&](lv_obj_t* o) {
                int n = 1;
                for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) n += count(lv_obj_get_child(o, i));
                return n;
            };
            int objs = count(lv_screen_active());
            auto t2 = std::chrono::steady_clock::now();
            for (int i = 0; i < 5; ++i) { s.ui->OnKey(ui::Key::Prev, true); s.ui->OnKey(ui::Key::Prev, false); Pump(50); }
            auto t3 = std::chrono::steady_clock::now();
            auto ms = [](auto a, auto b) { return (int)std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
            std::printf("Langer Chat: %zu Nachrichten, %d Objekte, laden %d ms, 5× blättern %d ms (%d KB JSON)\n",
                        s.app->messages().size(), objs, ms(t0, t1), ms(t2, t3), (int)(big.size() / 1024));
            ok = ok && s.app->messages().size() == 160 && objs < 700;
            Shot("20f_langer_chat", "Langer Chat (160 Nachrichten), zurückgeblättert");
            for (int i = 0; i < 80; ++i) { s.ui->OnKey(ui::Key::Prev, true); s.ui->OnKey(ui::Key::Prev, false); }
            Pump(50);
            bool older = TapText(Fmt(Tr(StrId::OlderMessages), 120).c_str());
            Pump(100);
            int objs2 = count(lv_screen_active());
            std::printf("  nach „Ältere Nachrichten“: %d Objekte\n", objs2);
            ok = ok && older && objs2 > objs;
            if (!older) std::printf("  Prüfung fehlgeschlagen: Knopf „Ältere Nachrichten“\n");
            Shot("20g_aeltere_nachrichten", "Langer Chat: ältere Nachrichten nachgeladen");
        }
        std::printf("Zweig-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        Session s(disp, UiLang::De);
        Shot("22_schnellstart", "Leeres Gespräch mit Schnellstart");
    }
    {
        // Bilder: Foto aus der Antwort, gedithert auf 16 Graustufen; Vollbild per Tippen
        Session s(disp, UiLang::De);
        s.Ask("Zeig mir ein Bild vom Bergsee", "Hier ist ein Bild vom Bergsee am Morgen:\n\n![Bergsee](/api/v1/files/foto/content)", false);
        Shot("23_bild_laedt", "Bild wird geladen");
        auto* img = s.f.http.Find("/api/v1/files/foto/content");
        bool auth = img && img->header("Authorization") == "Bearer sk-sim";
        if (img) s.f.http.Respond(img->id, 200, "image/jpeg", {DecodeDataUri(std::string("data:image/jpeg;base64,") + kSimPhotoB64)});
        Shot("24_bild", "Bild in der Antwort");
        Tap(W / 2, 400);
        Shot("25_bild_vollbild", "Bild im Vollbild");
        Tap(W / 2, 600);
        std::printf("Bild-Test: %s\n", img && auth ? "OK" : "FEHLER");
        if ((!img || !auth)) return 1;
    }
    {
        Session s(disp, UiLang::De);
        s.app->SetDataSaver(DataSaver::On);
        s.Ask("Und ein Bild?", "Bitte sehr:\n\n![Bergsee](https://bilder.example.com/see.webp)", false);
        Shot("26_bild_datensparen", "Datensparmodus: Bild erst auf Tippen");
        bool none = s.f.http.Find("bilder.example.com/see.webp") == nullptr;
        Tap(W / 2, 330);
        auto* img = s.f.http.Find("bilder.example.com/see.webp");
        bool nokey = img && img->header("Authorization").empty();
        if (img) s.f.http.Respond(img->id, 200, "image/webp", {std::string("RIFF\x10\0\0\0WEBPVP8 abcdefgh", 24)});
        Shot("27_bild_format", "Nicht unterstütztes Format");
        std::printf("Datenspar-Test: %s\n", none && nokey ? "OK" : "FEHLER");
        if ((!none || !nokey)) return 1;
    }
    {
        // Meeting: aufnehmen, laufend transkribieren, zusammenfassen
        Session s(disp, UiLang::De);
        Shot("28_start_meeting_kachel", "Schnellstart mit Meeting-Kachel");
        s.app->MeetingStart();
        s.f.sys.now += 30000;
        s.app->Tick(s.f.sys.now);
        if (auto* t = s.f.http.Find("/api/v1/audio/transcriptions"))
            s.f.http.Respond(t->id, 200, "application/json", {R"({"text":"Gut, dann fangen wir an. Erstes Thema ist der Umzug des Servers ins neue Rack."})"});
        s.f.sys.now += 30000;
        s.app->Tick(s.f.sys.now);
        if (auto* t = s.f.http.Find("/api/v1/audio/transcriptions"))
            s.f.http.Respond(t->id, 200, "application/json", {R"({"text":"Anna kümmert sich um die Stromversorgung, Ben bestellt bis Freitag die Schienen."})"});
        s.app->SetLinkState({false, false, true});
        s.f.sys.now += 30000;
        s.app->Tick(s.f.sys.now);
        s.f.sys.now += 12000;
        s.app->Tick(s.f.sys.now);
        Shot("29_meeting_laeuft", "Meeting läuft (ohne Netz: wird nachgereicht)");
        s.app->SetLinkState({true, false, true});
        s.app->MeetingStop();
        for (auto* t = s.f.http.Find("/api/v1/audio/transcriptions"); t; t = s.f.http.Find("/api/v1/audio/transcriptions"))
            s.f.http.Respond(t->id, 200, "application/json", {R"({"text":"Termin für die Umstellung ist der 20. Dezember."})"});
        Shot("30_meeting_beendet", "Meeting beendet – zusammenfassen");
        s.app->MeetingSummarize();
        if (auto* c = s.f.http.Find("/api/chat/completions"))
            s.f.http.Respond(c->id, 200, "text/event-stream",
                             {Sse("**Thema:** Umzug des Servers ins neue Rack.\n\n- Anna: Stromversorgung\n- Ben: Schienen bis Freitag\n- Umstellung am 20. Dezember"), kSseEnd});
        Shot("31_meeting_zusammenfassung", "Zusammenfassung im neuen Chat");
        bool ok = s.ui->screen() == ui::Screen::Conversation;
        std::printf("Meeting-Test: %s\n", ok ? "OK" : "FEHLER");
    }
    {
        // Bildergalerie eines Werkzeugs (HTML-Einbettung wie kiwix_suchen) über der Antwort
        Session s(disp, UiLang::De);
        s.app->Tick(1000);
        s.app->SubmitText("Was kannst du mir über die Dresdner Frauenkirche erzählen? Schau in Wikipedia.");
        std::string mid = s.app->messages().back().id;
        if (auto* c = s.f.http.Find("/api/chat/completions"))
            s.f.http.Respond(c->id, 200, "application/json", {R"({"status":true,"chat_id":"c-kiwix"})"});
        // Kiwix liefert WebP; dazu ein SVG (nicht unterstützt, lange Unterschrift) und ein JPEG
        std::string webp = std::string("data:image/webp;base64,") + kSimPhotoWebpB64;
        std::string jpg = std::string("data:image/jpeg;base64,") + kSimPhotoB64;
        std::string svg = "data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciLz4=";
        const char* caps[] = {"Frauenkirche Dresden", "Entwurf von George Bähr",
                              "Bernardo Bellotto, gen. Canaletto: Der Neumarkt in Dresden vom Jüdenhofe aus (1749)",
                              "Frauenkirche um 1870"};
        const std::string* srcs[] = {&webp, &webp, &svg, &jpg};
        std::string html = "<div class=\\\"g\\\">";
        for (int k = 0; k < 4; ++k)
            html += "<figure><img src=\\\"" + *srcs[k] + "\\\" alt=\\\"" + caps[k] + "\\\"><figcaption>" + caps[k] + "</figcaption></figure>";
        html += "</div>";
        std::string chat = R"({"id":"c-kiwix","title":"Frauenkirche","chat":{"history":{"messages":{")" + mid + R"(":{"role":"assistant",)"
            R"("content":"Hier ist, was die Offline-Wikipedia (Kiwix) zur **Frauenkirche Dresden** zu erzählen hat – die Bilder dazu siehst du oben.\n\n## Kurzporträt\n\n- **Was:** Evangelisch-lutherischer Sakralbau am Neumarkt, 91 m hoher Kuppelbau.",)"
            R"("done":true,"output":[{"type":"function_call","call_id":"k1","name":"kiwix_suchen"},{"type":"function_call_output","call_id":"k1","embeds":[")" +
            html + R"("]}]}}}}})";
        if (auto* g = s.f.http.Find("/api/v1/chats/c-kiwix")) s.f.http.Respond(g->id, 200, "application/json", {chat});
        for (auto* t = s.f.http.Find("/api/v1/audio/speech"); t; t = s.f.http.Find("/api/v1/audio/speech"))
            s.f.http.Respond(t->id, 200, "audio/mpeg", {"ID3"});
        s.f.out.FinishAll();
        Shot("32_galerie", "Bildergalerie eines Werkzeugs (Kiwix)");
        bool ok = s.app->messages().back().images.size() == 4 && s.app->images_ready() >= 3;
        std::printf("Galerie-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Einstellungen, Schnelleinstellungen, Tasten, Licht, Standby, Ausschalten
        Session s(disp, UiLang::De);
        bool ok = true;
        auto tick = [&](int ms) { g_ms += ms; s.f.sys.now += ms; s.ui->Tick(g_ms); lv_timer_handler(); };  // UI-Takt = g_ms
        auto press = [&](ui::Key k, int hold_ms) {
            s.ui->OnKey(k, true);
            for (int t = 0; t < hold_ms; t += 100) tick(100);
            s.ui->OnKey(k, false);
        };
        s.Ask("Was steht heute an?", kAnswerDe, true);
        tick(100);
        ok = ok && s.f.sys.volume == 60 && s.f.sys.light == 30;  // Vorgaben beim Start angewendet
        press(ui::Key::VolUp, 0);
        if (!(s.f.sys.volume == 70 && s.ui->settings().volume == 70)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.f.sys.volume == 70 && s.ui->settings().volume == 70"); }
        Shot("33_lautstaerke", "Lauter-Taste: Lautstärke mit kurzer Einblendung");
        press(ui::Key::VolUp, 1300);  // halten: Licht heller, wiederholt
        if (!(s.ui->settings().light >= 50 && s.f.sys.light == s.ui->settings().light)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.ui->settings().light >= 50 && s.f.sys.light == s.ui->settings().light"); }
        tick(2000);
        press(ui::Key::Home, 800);  // halten: Schnelleinstellungen
        if (!(s.ui->quick_open())) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.ui->quick_open()"); }
        Shot("34_schnelleinstellungen", "HOME halten oder Uhrzeit antippen: Schnelleinstellungen");
        press(ui::Key::Home, 0);
        if (!(!s.ui->quick_open())) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "!s.ui->quick_open()"); }
        s.ui->Show(ui::Screen::Settings);
        Shot("35_einstellungen", "Einstellungen – Anzeige & Licht, Ton & Sprache");
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, false);
        {
            lv_area_t a;
            if (!FindLabel(lv_screen_active(), Tr(StrId::StandbySaving), a)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "Stromsparen im Standby sichtbar"); }
        }
        Shot("36_einstellungen_s2", "Einstellungen – Assistent, Verbindung, Gerät (mit Stromsparen im Standby)");
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, false);
        Shot("37_einstellungen_s3", "Einstellungen – Ende (Version, Neustart, Ausschalten)");
        s.ui->Show(ui::Screen::Keys);
        Shot("38_tastenbelegung", "Tastenbelegung");
        s.ui->Show(ui::Screen::Conversation);
        press(ui::Key::Power, 0);  // kurz: Standby
        if (!(s.ui->screen() == ui::Screen::Sleep && s.f.sys.standby && s.f.sys.light == 0)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.ui->screen() == ui::Screen::Sleep && s.f.sys.standby && s.f.sys.light == 0"); }
        if (!(s.f.sys.power_mode == PowerMode::Standby)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "Energiezustand Standby"); }
        Shot("39_standby", "POWER kurz: Standby (Bild bleibt stromlos stehen)");
        press(ui::Key::Next, 0);  // jede Taste weckt, ohne zu blättern
        if (!(s.ui->screen() == ui::Screen::Conversation && !s.f.sys.standby && s.f.sys.light > 0)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.ui->screen() == ui::Screen::Conversation && !s.f.sys.standby && s.f.sys.light > 0"); }
        if (!(s.f.sys.power_mode == PowerMode::Active)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "Energiezustand nach dem Aufwecken aktiv"); }
        press(ui::Key::Power, 2100);  // halten: Ausschalten-Menü
        if (!(s.ui->screen() == ui::Screen::PowerMenu)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.ui->screen() == ui::Screen::PowerMenu"); }
        Shot("40_ausschalten", "POWER 2 s halten: Ausschalten oder neu starten");
        s.ui->Show(ui::Screen::Conversation);
        // Licht geht im Akkubetrieb nach 30 s ohne Bedienung aus, Standby nach 5 Min.
        tick(31000);
        if (!(s.f.sys.light == 0)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.f.sys.light == 0"); }
        tick(300000);
        if (!(s.ui->screen() == ui::Screen::Sleep)) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", "s.ui->screen() == ui::Screen::Sleep"); }
        press(ui::Key::Home, 0);
        DeviceSettings big = s.ui->settings();
        big.font = 2;
        s.ui->SetSettings(big);
        Shot("41_schrift_gross", "Schriftgröße „Groß“");
        big.font = 1;
        s.ui->SetSettings(big);
        std::printf("Einstellungs-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Wortvorschläge über der Tastatur und Quellen-Seite
        Session s(disp, UiLang::De);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.sources_json = kSources8;
        s.Ask("Wie wird das Wetter in Heidelberg?", kAnswerDe, true);
        s.FollowUps(fu_de);
        s.ui->Show(ui::Screen::Keyboard);
        expect(s.ui->suggestions().empty(), "leeres Feld: keine Wortvorschläge");
        s.ui->SetKeyboardText("Ich bra");
        const auto& sg = s.ui->suggestions();
        expect(std::find(sg.begin(), sg.end(), "brauche") != sg.end(), "„bra“ → brauche");
        Shot("42_wortvorschlag", "Wortvorschläge über der Tastatur");
        s.ui->SetKeyboardText("Und morgen in hei");
        expect(!s.ui->suggestions().empty() && s.ui->suggestions()[0] == "Heidelberg", "gelerntes Wort zuerst");
        Tap(12 + (W - 24 - 12) / 6, H - (4 * 84 + 3 * 10 + 24) - 74 + 10 + 28);  // erster Vorschlag
        expect(s.ui->keyboard_text() == "Und morgen in Heidelberg ", "Vorschlag ersetzt das Wort");
        Shot("43_wortvorschlag_gewaehlt", "Vorschlag angetippt");
        // Diktieren: BOOT auf der Tastatur schreibt ins Feld statt zu senden
        size_t chats_before = s.f.http.CountPath("/api/chat/completions");
        s.ui->OnKey(ui::Key::Talk, true);
        expect(s.ui->screen() == ui::Screen::Keyboard, "Tastatur bleibt beim Diktieren offen");
        Shot("47_diktat", "Diktieren: BOOT oder „Diktieren“ halten auf der Tastatur");
        s.ui->OnKey(ui::Key::Talk, false);
        s.f.sys.now += 400;
        s.app->Tick(s.f.sys.now);
        if (auto* stt = s.f.http.Find("/api/v1/audio/transcriptions"))
            s.f.http.Respond(stt->id, 200, "application/json", {R"({"text":"und am Dienstag auch."})"});
        Shot("48_diktat_eingefuegt", "Diktat im Textfeld – bearbeiten, dann senden");
        expect(s.ui->keyboard_text() == "Und morgen in Heidelberg und am Dienstag auch.", "Diktat eingefügt");
        expect(s.f.http.CountPath("/api/chat/completions") == chats_before, "Diktat sendet nicht");
        s.ui->Show(ui::Screen::Conversation);
        Shot("44_quellen_kurz", "Antwort mit 8 Quellen – antippen zeigt alle");
        expect(s.ui->OpenSources(), "Quellen-Seite öffnet");
        expect(s.ui->screen() == ui::Screen::Sources, "Bildschirm Quellen");
        Shot("45_quellen_seite", "Quellen der Antwort mit vollständigen Adressen");
        int pages = s.ui->page_count();
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, false);
        expect(pages > 1 && s.ui->page() == 2, "Quellen-Seite blättert");
        Shot("46_quellen_seite2", "Quellen – Seite 2");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.ui->screen() == ui::Screen::Conversation, "HOME zurück ins Gespräch");
        std::printf("Wortvorschlag-/Quellen-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Verlauf: angepinnte oben, Aktionen je Chat, Löschen mit Rückfrage, Suche
        Session s(disp, UiLang::De);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.ui->Show(ui::Screen::Conversation);
        Tap(W - 24 - 75, H - 64);  // „Chats“
        int64_t now = s.f.sys.unix_s;
        auto item = [now](const char* id, const char* title, int64_t ago) {
            return std::string("{\"id\":\"") + id + "\",\"title\":\"" + title + "\",\"updated_at\":" + std::to_string(now - ago) + "}";
        };
        if (auto* r = s.f.http.Find("/api/v1/chats/pinned"))
            s.f.http.Respond(r->id, 200, "application/json", {"[" + item("p1", "Einkaufsliste Wochenende", 5 * 86400) + "]"});
        if (auto* r = s.f.http.Find("/api/v1/chats/?page=1"))
            s.f.http.Respond(r->id, 200, "application/json",
                             {"[" + item("c1", "Frauenkirche Dresden", 3600) + "," + item("c2", "Rezept Linsensuppe", 90000) + "," +
                              item("c3", "Zugverbindung nach Wien", 6 * 86400) + "]"});
        Shot("49_chats_angepinnt", "Verlauf: angepinnte Chats oben");
        expect(s.app->chats().size() == 4 && s.app->chats()[0].pinned, "angepinnter Chat oben");
        Tap(W - 24 - 40, g_tap_y_first_pinned);
        Shot("50_chat_aktionen", "„…“: Anpinnen/Lösen und Löschen");
        Tap(32 + 180 + 12 + 114, g_tap_y_first_pinned + 102);  // „Löschen“
        Shot("51_chat_loeschen", "Löschen erst nach zweitem Tipp");
        expect(s.f.http.Find("/api/v1/chats/p1") == nullptr, "erster Tipp löscht noch nicht");
        Tap(32 + 180 + 12 + 114, g_tap_y_first_pinned + 102);  // „Wirklich löschen“
        auto* del = s.f.http.Find("/api/v1/chats/p1");
        expect(del && del->req.method == "DELETE", "zweiter Tipp löscht in OpenWebUI");
        if (del) s.f.http.Respond(del->id, 200, "application/json", {"true"});
        Shot("52_chat_geloescht", "Chat gelöscht");
        expect(s.app->chats().size() == 3, "Chat aus der Liste entfernt");
        Tap(380, 104);  // „Suchen“
        expect(s.ui->screen() == ui::Screen::Keyboard, "Suchen öffnet die Tastatur");
        s.ui->SetKeyboardText("Wien");
        Shot("53_chat_suche_tastatur", "Chats durchsuchen");
        s.ui->KeyboardSubmit();
        auto* sr = s.f.http.Find("/api/v1/chats/search?text=Wien&page=1");
        expect(sr != nullptr && s.ui->screen() == ui::Screen::Chats, "Suche an OpenWebUI");
        if (sr) s.f.http.Respond(sr->id, 200, "application/json", {"[" + item("c3", "Zugverbindung nach Wien", 6 * 86400) + "]"});
        Shot("54_chat_suche_ergebnis", "Suchergebnis");
        expect(s.app->chats().size() == 1, "ein Treffer");
        Tap(W - 32 - 105, 56 + 96 + 55);  // „Alle Chats“
        expect(s.app->chat_query().empty(), "Suche zurückgesetzt");
        std::printf("Chat-Verlauf-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Englische Oberfläche: neue Bildschirme durchsehen (Längen, Umbrüche)
        Session s(disp, UiLang::En);
        auto tick = [&](int ms) { g_ms += ms; s.f.sys.now += ms; s.ui->Tick(g_ms); lv_timer_handler(); };
        s.sources_json = kSources8;
        s.Ask("What's on today?", kAnswerEn, true);
        s.ui->Show(ui::Screen::Settings);
        Shot("55_en_settings", "English: settings, page 1");
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, false);
        Shot("56_en_settings2", "English: settings, page 2");
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, false);
        Shot("57_en_settings3", "English: settings, page 3");
        s.ui->Show(ui::Screen::Keys);
        Shot("58_en_keys", "English: buttons");
        s.ui->Show(ui::Screen::Conversation);
        s.ui->OnKey(ui::Key::Home, true);
        tick(800);
        s.ui->OnKey(ui::Key::Home, false);
        Shot("59_en_quick", "English: quick settings");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        s.ui->Show(ui::Screen::Conversation);
        Shot("60_en_sources_short", "English: answer with sources");
        s.ui->OpenSources();
        Shot("61_en_sources", "English: sources page");
        s.ui->Show(ui::Screen::PowerMenu);
        Shot("62_en_power", "English: power menu");
        s.ui->Show(ui::Screen::Keyboard);
        s.ui->SetKeyboardText("Will the weathre");
        Shot("63_en_keyboard_typo", "English: typo correction");
        s.ui->SetKeyboardText("What is the ");
        Shot("64_en_keyboard_next", "English: next word");
        s.ui->Show(ui::Screen::Conversation);
        Tap(W - 24 - 75, H - 64);  // „Chats“
        int64_t now = s.f.sys.unix_s;
        if (auto* r = s.f.http.Find("/api/v1/chats/pinned"))
            s.f.http.Respond(r->id, 200, "application/json",
                             {"[{\"id\":\"p1\",\"title\":\"Shopping list\",\"updated_at\":" + std::to_string(now - 3 * 86400) + "}]"});
        if (auto* r = s.f.http.Find("/api/v1/chats/?page=1"))
            s.f.http.Respond(r->id, 200, "application/json",
                             {"[{\"id\":\"c1\",\"title\":\"Train to Vienna\",\"updated_at\":" + std::to_string(now - 3600) + "}]"});
        Tap(W - 24 - 40, g_tap_y_first_pinned);
        Tap(32 + 180 + 12 + 114, g_tap_y_first_pinned + 102);
        Shot("65_en_chats", "English: chats with actions");
        s.ui->Show(ui::Screen::Sleep);
        Shot("66_en_sleep", "English: standby");
    }
    {
        // Lesemodus: lange Antwort seitenweise, Lesezeichen, Schrift, Vorlesen ab hier
        Session s(disp, UiLang::De);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        std::string longa = "# Die Geschichte der Frauenkirche\n\n";
        for (int i = 1; i <= 14; ++i)
            longa += "## Abschnitt " + std::to_string(i) + "\n\nDie Frauenkirche in Dresden wurde zwischen 1726 und 1743 nach Plänen von "
                     "George Bähr erbaut. Ihre steinerne Kuppel, die „Steinerne Glocke“, prägte das Stadtbild über zwei "
                     "Jahrhunderte. Im Februar 1945 brannte sie aus und stürzte ein; die Ruine blieb als Mahnmal stehen. "
                     "Ab 1994 wurde sie mit vielen originalen Steinen wieder aufgebaut und 2005 geweiht.\n\n";
        s.Ask("Erzähl mir die Geschichte der Frauenkirche", longa, false);
        Shot("67_lesen_knopf", "Lange Antwort: „Lesen ›“");
        expect(s.ui->OpenReader(), "Lesemodus öffnet");
        expect(s.ui->screen() == ui::Screen::Reader && s.ui->page_count() >= 3, "mehrere Seiten");
        Shot("68_lesemodus", "Lesemodus: nur Text, Seite oben rechts");
        s.ui->OnKey(ui::Key::Next, true);
        s.ui->OnKey(ui::Key::Next, false);
        Tap(W - 60, H / 2);  // rechter Rand: weiterblättern
        expect(s.ui->page() == 3, "Taste und rechter Rand blättern");
        Tap(W / 2, H / 2);  // Mitte: Leiste
        Shot("69_lesemodus_leiste", "Mitte antippen: Schrift, Vorlesen, Schließen");
        size_t tts_before = s.f.http.CountPath("/api/v1/audio/speech");
        expect(s.ui->ReaderReadAloud(), "Vorlesen ab hier");
        std::string first_new;
        size_t seen = 0;
        for (auto& r : s.f.http.reqs)
            if (r.req.url.find("/api/v1/audio/speech") != std::string::npos && seen++ == tts_before) first_new = r.req.body;
        expect(!first_new.empty() && first_new.find("Geschichte der Frauenkirche") == std::string::npos,
               "liest ab dieser Seite vor, nicht vom Anfang");
        expect(s.app->reading_aloud(), "liest vor");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(!s.app->reading_aloud() && s.ui->screen() == ui::Screen::Reader, "HOME stoppt zuerst das Vorlesen");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.ui->screen() == ui::Screen::Conversation, "HOME schließt den Lesemodus");
        expect(s.f.storage.Get("read:" + s.app->messages().back().id, "") == "3", "Lesezeichen gemerkt");
        s.ui->OpenReader();
        expect(s.ui->page() == 3, "weiter auf Seite 3");
        Shot("70_lesemodus_weiter", "Wieder geöffnet: weiter auf Seite 3");
        std::printf("Lesemodus-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Notizen: Liste, lesen, bearbeiten, „Notiz: …“ gesprochen, ohne Netz gemerkt
        Session s(disp, UiLang::De);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        int64_t now = s.f.sys.unix_s;
        s.ui->Show(ui::Screen::Notes);
        auto* nl = s.f.http.Find("/api/v1/notes/?page=1");
        expect(nl != nullptr, "Notizen geladen");
        std::string ns = std::to_string(now - 600) + "000000000";
        std::string ny = std::to_string(now - 86400 - 3600) + "000000000";
        if (nl) s.f.http.Respond(nl->id, 200, "application/json", {"[{\"id\":\"n1\",\"title\":\"Einkauf Samstag\",\"data\":{\"content\":{\"md\":\"# Einkauf Samstag\\n- Milch\\n- Brot\\n- Tomaten\"}},\"is_pinned\":true,\"updated_at\":" + ny + "},"
            "{\"id\":\"n2\",\"title\":\"Ideen für den Garten\",\"data\":{\"content\":{\"md\":\"Hochbeet an der Südseite, Kräuterspirale, Regentonne am Fallrohr\"}},\"updated_at\":" + ns + "},"
            "{\"id\":\"n3\",\"title\":\"Reifenwechsel\",\"data\":{\"content\":{\"md\":\"Termin bei der Werkstatt am 2. April, Winterreifen einlagern\"}},\"updated_at\":" + std::to_string(now - 9 * 86400) + "000000000}]"});
        expect(s.app->notes().size() == 3 && s.app->notes()[0].id == "n1", "angepinnte Notiz oben");
        Shot("71_notizen", "Notizen aus OpenWebUI, angepinnte oben");
        Tap(W - 24 - 40, g_tap_y_first_pinned - 60);  // „…“ der ersten Notiz
        Shot("72_notiz_aktionen", "Notiz: Bearbeiten, Anpinnen, Löschen, Besprechen");
        s.ui->Show(ui::Screen::Notes);
        if (auto* r = s.f.http.Find("/api/v1/notes/?page=1")) s.f.http.Respond(r->id, 200, "application/json", {"[]"});
        // Notiz lesen
        s.app->LoadNotes();
        if (auto* r = s.f.http.Find("/api/v1/notes/?page=1")) s.f.http.Respond(r->id, 200, "application/json",
            {"[{\"id\":\"n2\",\"title\":\"Ideen für den Garten\",\"data\":{\"content\":{\"md\":\"Hochbeet\"}},\"updated_at\":" + ns + "}]"});
        Tap(W / 2, g_tap_y_first_pinned - 60);
        expect(s.ui->screen() == ui::Screen::Reader, "Notiz öffnet im Lesemodus");
        if (auto* r = s.f.http.Find("/api/v1/notes/n2")) s.f.http.Respond(r->id, 200, "application/json",
            {R"J({"id":"n2","title":"Ideen für den Garten","data":{"content":{"md":"## Beete\n\nHochbeet an der Südseite (Lärche, 2 × 1 m), daneben eine Kräuterspirale aus Natursteinen.\n\n## Wasser\n\nRegentonne am Fallrohr, später eine zweite an der Garage.\n\n## Pflanzen\n\n- Tomaten und Paprika ins Hochbeet\n- Thymian, Salbei, Rosmarin oben in die Spirale\n- Minze unten (feucht)"}}})J"});
        Tap(W / 2, H / 2);
        Shot("73_notiz_lesen", "Notiz im Lesemodus mit Bearbeiten und Besprechen");
        // Bearbeiten über die Leiste
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.ui->screen() == ui::Screen::Notes, "HOME zurück zu den Notizen");
        // gesprochen: „Notiz: …“
        s.ui->Show(ui::Screen::Conversation);
        s.app->PttDown();
        s.app->PttUp();
        s.f.sys.now += 400;
        s.app->Tick(s.f.sys.now);
        if (auto* r = s.f.http.Find("/api/v1/audio/transcriptions"))
            s.f.http.Respond(r->id, 200, "application/json", {R"({"text":"Notiz: Zahnarzt wegen Kontrolle anrufen"})"});
        auto* cr = s.f.http.Find("/api/v1/notes/create");
        expect(cr != nullptr && cr->req.body.find("Zahnarzt wegen Kontrolle anrufen") != std::string::npos, "gesprochene Notiz gespeichert");
        expect(s.f.http.Find("/api/chat/completions") == nullptr, "keine Frage an den Assistenten");
        if (cr) s.f.http.Respond(cr->id, 200, "application/json", {R"({"id":"n4","title":"Zahnarzt wegen Kontrolle anrufen","data":{"content":{"md":"Zahnarzt wegen Kontrolle anrufen"}}})"});
        Shot("74_notiz_gesprochen", "„Notiz: …“ gesprochen: gespeichert, keine Frage");
        // neue Notiz tippen
        s.ui->Show(ui::Screen::Notes);
        Tap(W / 2, 56 + 96 + 50);  // „+ Neue Notiz“
        expect(s.ui->screen() == ui::Screen::NoteEdit, "Neue Notiz öffnet die Tastatur");
        s.ui->SetKeyboardText("Fahrrad: Kette ölen, Licht vorne tauschen");
        Shot("75_notiz_schreiben", "Neue Notiz schreiben");
        s.ui->KeyboardSubmit();
        cr = s.f.http.Find("/api/v1/notes/create");
        expect(cr != nullptr && cr->req.body.find("\"title\":\"Fahrrad: Kette ölen, Licht vorne tauschen\"") != std::string::npos, "getippte Notiz gespeichert");
        // ohne Netz
        LinkState off;
        off.wifi_up = false;
        s.app->SetLinkState(off);
        s.app->SaveNote("", "", "Ohne Netz geschrieben");
        expect(s.app->notes_queued() == 1, "ohne Netz gemerkt");
        s.ui->Show(ui::Screen::Notes);
        Shot("76_notizen_offline", "Ohne Netz: Notiz wartet auf Übertragung");
        std::printf("Notizen-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Bücher aus dem Hub, Kapitel lesen, ins nächste Kapitel blättern, Inhaltsverzeichnis
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        Shot("77_start_mit_buechern", "Start mit Kachel „Bücher“ (Hub eingerichtet)");
        s.ui->Show(ui::Screen::Library);
        auto* bl = s.f.http.Find("/api/books");
        expect(bl != nullptr && bl->req.url == "http://hub.lan:8800/api/books", "Bücher vom Hub");
        if (bl) s.f.http.Respond(bl->id, 200, "application/json", {R"({"books":[
            {"id":"effi","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel","Zweites Kapitel","Drittes Kapitel"]},
            {"id":"schimmel","title":"Der Schimmelreiter","author":"Theodor Storm","chapters":["Der Schimmelreiter"]}]})"});
        s.f.storage.Set("book:schimmel", "0:4");
        s.ui->Show(ui::Screen::Library);
        if (auto* r = s.f.http.Find("/api/books")) s.f.http.Respond(r->id, 200, "application/json", {R"({"books":[
            {"id":"effi","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel","Zweites Kapitel","Drittes Kapitel"]},
            {"id":"schimmel","title":"Der Schimmelreiter","author":"Theodor Storm","chapters":["Der Schimmelreiter"]}]})"});
        Shot("78_buecher", "Bücher aus dem Hub mit Lesestand");
        Tap(W / 3, 56 + 96 + 50);
        expect(s.ui->screen() == ui::Screen::Reader, "Buch öffnet");
        Shot("79_kapitel_laedt", "Kapitel wird geladen");
        std::string ch1 = "# Erstes Kapitel\n\n";
        for (int i = 0; i < 9; ++i)
            ch1 += "In Front des schon seit Kurfürst Georg Wilhelm von der Familie von Briest bewohnten Herrenhauses zu Hohen-Cremmen "
                   "fiel heller Sonnenschein auf die mittagsstille Dorfstraße, während nach der Park- und Gartenseite hin ein "
                   "rechtwinklig angebauter Seitenflügel einen breiten Schatten erst auf einen weiß und grün quadrierten Fliesengang "
                   "und dann über diesen hinaus auf ein großes, in seiner Mitte mit einer Sonnenuhr besetztes Rondell warf.\n\n";
        if (auto* r = s.f.http.Find("/api/books/effi/chapter/0")) s.f.http.Respond(r->id, 200, "text/markdown", {ch1});
        expect(s.ui->page_count() >= 2, "Kapitel hat mehrere Seiten");
        Shot("80_buch_lesen", "Effi Briest, Kapitel 1");
        for (int i = 0; i < s.ui->page_count(); ++i) { s.ui->OnKey(ui::Key::Next, true); s.ui->OnKey(ui::Key::Next, false); }
        expect(s.app->chapter().index == 1, "am Kapitelende weiter ins nächste Kapitel");
        if (auto* r = s.f.http.Find("/api/books/effi/chapter/1")) s.f.http.Respond(r->id, 200, "text/markdown", {"# Zweites Kapitel\n\nEffi kam erst, als die Mama schon zu Tisch saß.\n"});
        expect(s.f.storage.Get("book:effi", "") == "1:1", "Lesestand: Kapitel 2");
        Tap(W / 2, H / 2);
        Shot("81_buch_leiste", "Leiste im Buch: Schrift, Vorlesen, Inhalt, Merken, Fragen");
        // Stelle merken: lokal (Inhaltsverzeichnis) und als Notiz in OpenWebUI
        expect(TapText(Tr(StrId::BookMark)), "„Merken“ in der Leiste");
        {
            auto* nr = s.f.http.Find("/api/v1/notes/create");
            expect(nr && nr->req.body.find("Effi kam erst") != std::string::npos &&
                       nr->req.body.find("Effi Briest") != std::string::npos, "Markierung als Notiz mit Zitat");
            if (nr) s.f.http.Respond(nr->id, 200, "application/json", {R"({"id":"n-mark","title":"x"})"});
            expect(s.f.storage.Get("marks:effi", "").rfind("1:1\tEffi kam erst", 0) == 0, "Markierung lokal gemerkt");
        }
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.ui->screen() == ui::Screen::Library, "HOME zurück zu den Büchern");
        // Inhaltsverzeichnis zeigt die Markierung; antippen springt hin
        {
            lv_area_t ar;
            if (auto* r = s.f.http.Find("/api/books")) s.f.http.Respond(r->id, 200, "application/json", {R"({"books":[
            {"id":"effi","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel","Zweites Kapitel","Drittes Kapitel"]},
            {"id":"schimmel","title":"Der Schimmelreiter","author":"Theodor Storm","chapters":["Der Schimmelreiter"]}]})"});
            Pump(100);
            Tap(W / 3, 56 + 96 + 50);  // zurück ins Buch (Lesestand Kapitel 2)
            expect(s.ui->screen() == ui::Screen::Reader, "Buch öffnet am Lesestand");
            if (auto* r = s.f.http.Find("/api/books/effi/chapter/1")) s.f.http.Respond(r->id, 200, "text/markdown", {"# Zweites Kapitel\n\nEffi kam erst, als die Mama schon zu Tisch saß.\n"});
            Tap(W / 2, H / 2);
            expect(TapText(Tr(StrId::Contents)), "Inhalt öffnen");
            Pump(50);
            expect(FindLabel(lv_screen_active(), Tr(StrId::BookMarks), ar), "Abschnitt „Markierungen“ im Inhalt");
            Shot("81a_markierungen", "Inhaltsverzeichnis mit Markierung");
            expect(TapText("Effi kam erst, als die Mama schon zu Tisch saß."), "Markierung antippen");
            expect(s.ui->screen() == ui::Screen::Reader && s.app->chapter().index == 1, "springt ins Kapitel der Markierung");
            if (auto* r = s.f.http.Find("/api/books/effi/chapter/1")) s.f.http.Respond(r->id, 200, "text/markdown", {"# Zweites Kapitel\n\nEffi kam erst, als die Mama schon zu Tisch saß.\n"});
            // Frage zur Seite: Tastatur, dann neuer Chat mit der Seite als Zitat
            Tap(W / 2, H / 2);
            expect(TapText(Tr(StrId::BookAsk)), "„Fragen“ in der Leiste");
            expect(s.ui->screen() == ui::Screen::Keyboard, "Tastatur für die Frage zur Seite");
            s.ui->SetKeyboardText("Warum kommt Effi zu spät?");
            Shot("81b_buch_frage", "Frage zur Buchseite tippen");
            s.ui->KeyboardSubmit();
            auto* cq = s.f.http.Find("/api/chat/completions");
            if (!cq) cq = s.f.http.Find("/api/v1/chats/new");
            expect(cq && cq->req.body.find("Effi kam erst") != std::string::npos &&
                       cq->req.body.find("Warum kommt Effi zu sp") != std::string::npos, "Frage geht mit der Seite als Zitat");
            expect(s.ui->screen() == ui::Screen::Conversation, "Antwort im Gespräch");
            s.app->Cancel();
            s.app->NewChat();
            s.ui->Show(ui::Screen::Library);
            Pump(50);
        }
        // Startbildschirm (Variante „Kompakt“): Weiter im letzten Chat, Weiterlesen, letzte Chats
        expect(s.f.storage.Get("last_book", "").rfind("effi\nEffi Briest\n3", 0) == 0, "zuletzt gelesenes Buch gemerkt");
        s.f.storage.Set("chat_seen", "c1\n" + std::to_string(s.f.sys.unix_s - 3600));  // vor 1 h am Gerät, danach im Web
        s.ui->Show(ui::Screen::Conversation);
        Pump(100);
        {
            int64_t now = s.f.sys.unix_s;
            std::string list = "[{\"id\":\"c1\",\"title\":\"Frauenkirche Dresden\",\"updated_at\":" + std::to_string(now - 1200) +
                               "},{\"id\":\"c2\",\"title\":\"Rezept Linsensuppe\",\"updated_at\":" + std::to_string(now - 90000) +
                               "},{\"id\":\"c3\",\"title\":\"Zugverbindung nach Wien über München und Salzburg\",\"updated_at\":" +
                               std::to_string(now - 5 * 86400) + "},{\"id\":\"c4\",\"title\":\"Steuererklärung 2025\",\"updated_at\":" +
                               std::to_string(now - 40 * 86400) + "}]";
            auto* cl = s.f.http.Find("/api/v1/chats/?page=1");
            expect(cl != nullptr, "Start lädt die Chat-Liste still");
            if (cl) s.f.http.Respond(cl->id, 200, "application/json", {list});
            if (auto* pn = s.f.http.Find("/api/v1/chats/pinned")) s.f.http.Respond(pn->id, 200, "application/json", {"[]"});
        }
        Pump(100);
        Shot("81z_start_weiter", "Start: Weiter im letzten Chat, Weiterlesen, letzte Chats");
        expect(s.ui->page_count() == 1, "Start passt auf eine Seite");
        expect(TapText((std::string(Tr(StrId::StartKeepReading)) + "Effi Briest").c_str()), "Zeile „Weiterlesen“");
        expect(s.ui->screen() == ui::Screen::Reader && s.app->chapter().index == 1, "Weiterlesen öffnet Kapitel 2");
        if (auto* r = s.f.http.Find("/api/books/effi/chapter/1")) s.f.http.Respond(r->id, 200, "text/markdown", {"# Zweites Kapitel\n\nEffi kam erst.\n"});
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.ui->screen() == ui::Screen::Conversation, "HOME aus dem Buch zurück zum Start");
        // Standby zeigt, was zuletzt war; Tippen setzt dort fort
        s.ui->OnKey(ui::Key::Power, true);
        s.ui->OnKey(ui::Key::Power, false);
        expect(s.ui->screen() == ui::Screen::Sleep, "POWER kurz: Standby");
        Shot("81y_standby_weiter", "Standby: du liest Effi Briest, zuletzt Frauenkirche Dresden");
        expect(TapText(Fmt(Tr(StrId::SleepLastChat), "Frauenkirche Dresden").c_str()), "Zeile „Zuletzt“ im Standby");
        expect(s.ui->screen() != ui::Screen::Sleep && s.f.http.Find("/api/v1/chats/c1") != nullptr, "weckt und öffnet den Chat");
        if (auto* r = s.f.http.Find("/api/v1/chats/c1")) s.f.http.Respond(r->id, 404, "application/json", {"{}"});
        s.app->DismissError();
        s.app->NewChat();
        // HOME zweimal auf dem Start: weiter im letzten Chat
        for (int i = 0; i < 2; ++i) { s.ui->OnKey(ui::Key::Home, true); s.ui->OnKey(ui::Key::Home, false); }
        expect(s.f.http.Find("/api/v1/chats/c1") != nullptr, "HOME zweimal öffnet den letzten Chat");
        if (auto* r = s.f.http.Find("/api/v1/chats/c1")) s.f.http.Respond(r->id, 200, "application/json", {R"({"id":"c1","title":"Frauenkirche Dresden","chat":{"history":{"currentId":"a1","messages":{"u1":{"id":"u1","parentId":null,"role":"user","content":"Wann?"},"a1":{"id":"a1","parentId":"u1","role":"assistant","content":"2005.","done":true}}}}})"});
        expect(s.app->messages().size() == 2, "letzter Chat geladen");
        Pump(100);
        {
            size_t before = s.f.http.CountPath("/audio/speech");
            expect(TapText(Tr(StrId::SpeakAnswer)), "„Vorlesen“ unter der Antwort im wieder geöffneten Chat");
            Pump(50);
            expect(s.f.http.CountPath("/audio/speech") > before, "Vorlesen fordert Sprache an");
            s.app->Cancel();
            Pump(50);
        }
        Shot("81w_chat_vorlesen", "Wieder geöffneter Chat: Vorlesen unter der Antwort");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.app->messages().empty() && s.ui->screen() == ui::Screen::Conversation, "HOME aus dem Chat führt zum Start");
        // Suchen direkt vom Start: Tastatur für die Chat-Suche
        if (s.app->chats().size() > 1) {
            expect(TapText(Tr(StrId::StartSearchChats)), "„Suchen …“ unter den letzten Chats");
            expect(s.ui->screen() == ui::Screen::Keyboard, "öffnet die Tastatur für die Suche");
            s.ui->OnKey(ui::Key::Home, true);
            s.ui->OnKey(ui::Key::Home, false);
            Pump(50);
        }
        // Startbildschirm aus dem Hub eingestellt: nur Chats und Notizen, keine letzten Chats
        {
            DeviceSettings keep = s.ui->settings(), red = keep;
            red.start_tiles = DeviceSettings::kTileChats | DeviceSettings::kTileNotes;
            red.start_recent = 0;
            s.ui->SetSettings(red);
            Pump(100);
            lv_area_t a;
            expect(!FindLabel(lv_screen_active(), Tr(StrId::Meeting), a) && FindLabel(lv_screen_active(), Tr(StrId::Notes), a),
                   "Start zeigt nur die im Hub gewählten Kacheln");
            expect(!FindLabel(lv_screen_active(), Tr(StrId::StartRecentChats), a), "keine „Letzte Chats“ bei 0");
            Shot("81x_start_reduziert", "Start aus dem Hub eingestellt: zwei Kacheln, keine letzten Chats");
            s.ui->SetSettings(keep);
            Pump(100);
            expect(FindLabel(lv_screen_active(), Tr(StrId::Meeting), a), "Kacheln wieder alle da");
        }
        // Abgleich mit dem Hub wie am echten Gerät: Kacheln, Einstellungen (rev), Bericht mit Zustand
        {
            s.f.storage.Set("hub_rev", "0");
            s.ui->EnableHubSync(true);
            Pump(30);
            auto* q = s.f.http.Find("/api/device/quick");
            expect(q != nullptr, "Abgleich holt die Schnellstart-Kacheln");
            if (q) s.f.http.Respond(q->id, 200, "application/json", {R"({"actions":[{"label":"Hub-Kachel","prompt":"Hallo","web":false,"edit":false}]})"});
            auto* st = s.f.http.Find("/api/device/settings");
            expect(st != nullptr, "danach die Einstellungen");
            if (st) s.f.http.Respond(st->id, 200, "application/json", {R"({"rev":7,"settings":{"light":70,"start_recent":1}})"});
            expect(s.ui->settings().light == 70 && s.ui->settings().start_recent == 1, "Einstellungen aus dem Hub übernommen");
            auto* rp = s.f.http.Find("/api/device/report");
            expect(rp && rp->req.method == "POST" && rp->req.body.find("\"status\":{") != std::string::npos &&
                       rp->req.body.find("\"screen\":\"conversation\"") != std::string::npos,
                   "Bericht mit Zustand an den Hub");
            if (rp) s.f.http.Respond(rp->id, 200, "application/json", {R"({"forget":[],"forget_all":false})"});
            Pump(100);
            lv_area_t a;
            expect(FindLabel(lv_screen_active(), "Hub-Kachel", a), "Kachel aus dem Hub auf dem Start");
            size_t n = s.f.http.CountPath("/api/device/quick");
            Pump(2000);
            expect(s.f.http.CountPath("/api/device/quick") == n, "kein zweiter Abgleich sofort danach");
            // derselbe rev noch einmal: am Gerät Geändertes bleibt
            DeviceSettings mine = s.ui->settings();
            mine.light = 20;
            s.ui->SetSettings(mine);
            s.ui->EnableHubSync(true);  // neu anstoßen
            Pump(30);
            if (auto* q2 = s.f.http.Find("/api/device/quick")) s.f.http.Respond(q2->id, 200, "application/json", {"{}"});
            if (auto* s2 = s.f.http.Find("/api/device/settings")) s.f.http.Respond(s2->id, 200, "application/json", {R"({"rev":7,"settings":{"light":70}})"});
            expect(s.ui->settings().light == 20, "alter rev überschreibt nichts");
            // Bildschirmbild im Hub angefordert → Gerät schickt es (4 Bit, lauflängenkodiert)
            if (auto* r2 = s.f.http.Find("/api/device/report")) s.f.http.Respond(r2->id, 200, "application/json", {R"({"snapshot":true})"});
            auto* snap = s.f.http.Find("/api/device/snapshot");
            bool hdr = false;
            if (snap) for (auto& h : snap->req.headers) hdr |= h.first == "Content-Type" && h.second == "application/x-owui-gray4";
            size_t px = 0;
            if (snap) for (size_t i = 0; i + 1 < snap->req.body.size(); i += 2) px += static_cast<uint8_t>(snap->req.body[i]);
            expect(snap && hdr && snap->req.method == "POST", "Bildschirmbild an den Hub");
            expect(px == static_cast<size_t>(W) * H, "Bildschirmbild hat alle Pixel");
            expect(snap && snap->req.body.size() < static_cast<size_t>(W) * H / 4, "Bildschirmbild ist kompakt");
            if (snap) s.f.http.Respond(snap->id, 200, "application/json", {R"({"ok":true})"});
            s.ui->EnableHubSync(false);
            DeviceSettings back = s.ui->settings();
            back.light = 30;
            back.start_recent = 3;
            s.ui->SetSettings(back);
            s.app->SetQuickActions("");
            Pump(100);
            std::printf("Hub-Abgleich-Test: %s\n", "OK");
        }
        // Firmware-Update übers Netz: Hub bietet ein signiertes Update an (Testschlüssel aus test_firmware_update.cc)
        {
            const char* kPub = "03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8";
            std::string manifest = R"({"version":"99.0.0","url":"/api/ota/firmware/99.0.0/owui-ink.bin","size":1900,)"
                R"("sha256":"20a2285d4ef4c171f6b285d82866b616b4d3a4c4e3f4372e96bc2d73d0fff7d3","signature":)"
                R"("LlWH9imVLnOSPC0/7QmDPfsSWOVcyVGF5nMWi3go87AS+bO97K4jFvdvg2+xtZvj+WQ+Xl3gnuQmBp4yD5jADA==","signed":true})";
            int installs = 0;
            std::function<void(bool, const std::string&)> pending;
            ui::Updater upd;
            upd.public_key = kPub;
            upd.max_size = 0x500000;
            upd.install = [&](const OtaManifest& m, std::function<void(bool, const std::string&)> done) {
                ++installs;
                expect(m.version == "99.0.0", "installiert die angebotene Version");
                pending = std::move(done);
            };
            ui::DeviceStatus battery;
            battery.battery = 80;
            s.ui->SetDeviceStatus(battery);
            s.ui->Show(ui::Screen::Settings);
            s.ui->SetUpdater(upd);
            Pump(30);
            expect(!s.f.http.Find("/api/ota/manifest"), "nicht sofort nach dem Start nach Updates fragen");
            g_ms += 125000;
            Pump(30);
            auto* om = s.f.http.Find("/api/ota/manifest");
            expect(om != nullptr, "nach zwei Minuten fragt das Gerät den Hub nach Updates");
            if (om) s.f.http.Respond(om->id, 200, "application/json", {manifest});
            Pump(100);
            expect(s.ui->update_offer() == "99.0.0", "gültig signiertes Update wird angeboten");
            lv_area_t a;
            std::string row = std::string(Tr(StrId::UpdateRow)) + " 99.0.0";
            expect(FindLabel(lv_screen_active(), row.c_str(), a), "Einstellungen zeigen „Update 99.0.0“");
            expect(installs == 0, "ohne Strom installiert es sich nicht von selbst");
            // Liste bis zur Update-Zeile blättern und von Hand installieren
            for (int i = 0; i < 6 && a.y1 > H - 120; ++i) { s.ui->OnKey(ui::Key::Next, true); s.ui->OnKey(ui::Key::Next, false); Pump(60); FindLabel(lv_screen_active(), row.c_str(), a); }
            Shot("81y_update_angeboten", "Einstellungen: Update 99.0.0 vom Hub angeboten");
            Tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
            Pump(60);
            expect(installs == 1, "Tippen auf „Installieren“ startet das Update");
            if (pending) pending(false, "network");
            Pump(60);
            expect(s.ui->update_offer() == "99.0.0", "nach dem Fehlschlag bleibt das Angebot stehen");
            // am Strom von selbst – aber nicht noch einmal dieselbe Version nach einem Fehlschlag
            ui::DeviceStatus docked = battery;
            docked.docked = true;
            s.ui->SetDeviceStatus(docked);
            s.ui->Show(ui::Screen::Conversation);
            Pump(100);
            expect(installs == 1, "nach einem Fehlschlag nicht von selbst wiederholen");
            // keine Updates ohne Schlüssel; älteres Angebot verschwindet
            ui::Updater none;
            s.ui->SetUpdater(none);
            s.ui->SetDeviceStatus(battery);
            Pump(30);
            std::printf("Update-Test: %s\n", "OK");
        }
        // Ordner: oben Ordner, darunter lose Bücher; Ordner öffnen, „Schließen“ geht eine Ebene hoch
        s.ui->Show(ui::Screen::Library);
        if (auto* r = s.f.http.Find("/api/books")) s.f.http.Respond(r->id, 200, "application/json", {R"({"books":[
            {"id":"effi","title":"Effi Briest","author":"Theodor Fontane","folder":"Romane","chapters":["1","2","3"]},
            {"id":"krimi","title":"Der Richter und sein Henker","author":"Friedrich Dürrenmatt","folder":"Romane/Krimis","chapters":["1"]},
            {"id":"skript","title":"Physik-Skript","author":"Prof. Muster","folder":"Uni","chapters":["Einleitung","Hauptteil"]},
            {"id":"schimmel","title":"Der Schimmelreiter","author":"Theodor Storm","chapters":["Der Schimmelreiter"]}],
            "folders":["Romane","Romane/Krimis","Uni"]})"});
        Shot("81a_buecher_ordner", "Bibliothek mit Ordnern");
        Tap(W / 3, 56 + 96 + 50);
        expect(s.ui->screen() == ui::Screen::Library, "Ordner öffnet in der Bibliothek");
        Shot("81b_buecher_unterordner", "Ordner „Romane“ mit Unterordner „Krimis“");
        Tap(W - 100, 56 + 48);
        expect(s.ui->screen() == ui::Screen::Library, "Schließen im Ordner bleibt in der Bibliothek (eine Ebene hoch)");
        std::printf("Bücher-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Foto vom Handy: erscheint am Gerät, Frage geht mit Bild an das Modell
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.app->Tick(s.f.sys.NowMs());
        auto* ph = s.f.http.Find("/api/device/photo");
        expect(ph != nullptr, "Gerät fragt beim Hub nach einem Foto");
        if (ph) s.f.http.Respond(ph->id, 200, "application/json",
                                 {std::string("{\"id\":\"ph1\",\"image\":\"") + kSimPhoto + "\",\"preview\":\"" + kSimPhoto + "\"}"});
        expect(s.app->photo().has_value(), "Foto da");
        Shot("82_foto_start", "Foto vom Handy auf dem Startbildschirm");
        s.ui->Show(ui::Screen::Keyboard);
        s.ui->SetKeyboardText("Wie oft muss ich die gießen?");
        Shot("83_foto_frage", "Frage zum Foto tippen");
        s.ui->KeyboardSubmit();
        auto* chat = s.f.http.Find("/api/chat/completions");
        expect(chat != nullptr && chat->req.body.find("image_url") != std::string::npos, "Bild geht mit der Frage");
        if (chat) {
            std::string ans = "Das sieht nach einer **Zimmerpflanze mit festen Blättern** aus. Gieße sie, wenn die oberen zwei Zentimeter "
                              "der Erde trocken sind – im Sommer etwa einmal pro Woche, im Winter alle zwei bis drei Wochen.";
            std::vector<std::string> chunks;
            for (size_t i = 0; i < ans.size(); i += 40) chunks.push_back(Sse(ans.substr(i, 40)));
            chunks.push_back(kSseEnd);
            s.f.http.Respond(chat->id, 200, "text/event-stream", chunks);
        }
        expect(!s.app->photo().has_value(), "Foto danach verworfen");
        Shot("84_foto_antwort", "Antwort zum Foto, Foto über der Frage");
        std::printf("Foto-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Ersteinrichtung: Einrichtungsseite am Handy, Fortschritt am Gerät
        bool ok = true;
        auto expect = [&](bool c, const char* what) { if (!c) { std::printf("  FEHLER: %s\n", what); ok = false; } };
        Session s(disp, UiLang::De, true, false, /*configured=*/false);
        SetupFlow flow(s.f.platform, "OWUI Ink 4F2A");
        auto status = [&]() {
            ui::DeviceStatus st;
            st.time = "14:32";
            st.battery = 82;
            st.setup_ssid = "OWUI-Ink-4F2A";
            st.setup_password = "fern-7193-kiesel";
            st.setup_note = flow.Note();
            st.setup_failed = flow.state() == SetupFlow::State::Failed;
            s.ui->SetDeviceStatus(st);
        };
        flow.join_wifi = [](const std::string&, const std::string&) {};
        flow.on_change = status;
        s.ui->Show(ui::Screen::Setup);
        flow.Handle("POST", "/setup", "ssid=Zuhause&pass=x&hub=192.168.1.20:8810&code=482913");
        expect(flow.state() == SetupFlow::State::Joining, "verbindet mit WLAN");
        flow.OnWifiResult(true);
        Shot("85_einrichtung_kopplung", "Einrichtung: koppelt mit dem Hub");
        auto* p = s.f.http.Find("/api/device/pair");
        expect(p != nullptr, "Kopplungsanfrage");
        if (p) s.f.http.Respond(p->id, 410, "application/json", {"{}"});
        expect(flow.message() == StrId::SetupCodeWrong, "Code abgelaufen erkannt");
        Shot("86_einrichtung_fehler", "Einrichtung: Code abgelaufen");
        flow.Handle("POST", "/setup", "ssid=Zuhause&pass=x&hub=192.168.1.20:8810&code=771204");
        flow.OnWifiResult(true);
        p = s.f.http.Find("/api/device/pair");
        if (p) s.f.http.Respond(p->id, 200, "application/json",
                                {R"({"url_primary":"http://192.168.1.10:3000","url_secondary":"https://owui.example.org","api_key":"sk-x","hub_token":"t"})"});
        auto* m = s.f.http.Find("/api/models");
        if (m) s.f.http.Respond(m->id, 200, "application/json", {kModelsJson});
        expect(flow.state() == SetupFlow::State::Done, "Einrichtung fertig");
        Shot("87_einrichtung_fertig", "Einrichtung fertig, Neustart folgt");
        AppConfig loaded;
        expect(LoadStoredConfig(s.f.storage, loaded) && loaded.hub_auth == "Bearer t", "Verbindung gespeichert");
        // Hub mit Konten: Code leer → Gerät zeigt einen Code fürs Hub und wartet auf Bestätigung
        flow.Handle("POST", "/setup", "ssid=Zuhause&pass=x&hub=192.168.1.20:8810&code=");
        flow.OnWifiResult(true);
        if (auto* r = s.f.http.Find("/api/device/pair/start"))
            s.f.http.Respond(r->id, 200, "application/json", {R"({"device_code":"d","user_code":"K7QM-4XPA","expires_in":600,"interval":3})"});
        expect(flow.state() == SetupFlow::State::Approve, "wartet auf Bestätigung im Hub");
        lv_area_t ca;
        Pump(50);
        expect(FindLabel(lv_screen_active(), "K7QM-4XPA", ca) || FindLabel(lv_screen_active(), flow.Note().c_str(), ca),
               "Code am Gerät sichtbar");
        Shot("87b_einrichtung_konto_code", "Einrichtung über Konten: Code fürs Hub");
        std::printf("Einrichtungs-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        Session s(disp, UiLang::De, true, /*hub=*/true);
        s.ui->Show(ui::Screen::Settings);
        s.ui->Show(ui::Screen::Setup);
        Shot("88_verbindung", "Einrichtung aus den Einstellungen: Verbindung und Zurücksetzen");
    }
    {
        // Bluetooth-Tastatur und Freihand-Modus (Seitenwender mit Play-Taste)
        bool ok = true;
        auto expect = [&](bool c, const char* what) { if (!c) { std::printf("  FEHLER: %s\n", what); ok = false; } };
        Session s(disp, UiLang::De);
        HidKeyboard kb(UiLang::De);
        auto type = [&](const std::vector<uint8_t>& codes, uint8_t mods = 0) {
            for (uint8_t c : codes) {
                uint8_t down[8] = {mods, 0, c};
                uint8_t up[8] = {};
                for (auto& ev : kb.Report(down, 8)) s.ui->OnHid(ev);
                kb.Report(up, 8);
            }
        };
        // "Grüß dich" auf QWERTZ: G r ü ß Leer d i c h
        type({0x0A}, 0x02);
        type({0x15, 0x2F, 0x2D, 0x2C, 0x07, 0x0C, 0x06, 0x0B});
        expect(s.ui->screen() == ui::Screen::Keyboard, "Tastatur öffnet sich beim Tippen");
        expect(s.ui->keyboard_text() == "Grüß dich", "Text über BT-Tastatur");
        Shot("89_bt_tastatur", "Bluetooth-Tastatur: Tippen öffnet das Textfeld");
        uint8_t esc[8] = {0, 0, 0x29};
        uint8_t up[8] = {};
        for (auto& ev : kb.Report(esc, 8)) s.ui->OnHid(ev);
        kb.Report(up, 8);
        expect(s.ui->screen() == ui::Screen::Conversation, "Esc schließt die Tastatur");
        for (auto& ev : kb.Consumer(0x00CD)) s.ui->OnHid(ev);
        kb.Consumer(0);
        expect(s.app->hands_free() && s.app->state() == ConvState::Listening, "Play startet Freihand");
        Shot("90_freihand", "Freihändig fragen: Aufnahme endet nach einer Sprechpause");
        s.f.in.level = 0.2f;
        s.f.sys.now += 1200; s.app->Tick(s.f.sys.now);
        s.f.in.level = 0.0f;
        s.f.sys.now += 1000; s.app->Tick(s.f.sys.now);
        expect(s.app->state() == ConvState::Transcribing, "Sprechpause beendet die Aufnahme");
        std::printf("Tastatur/Freihand-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Werkstatt: Auftrag vom Gerät an den lokalen Coding-Agenten, live mitlesen, Vorschau, Übernehmen
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.app->Tick(s.f.sys.NowMs());
        if (auto* st = s.f.http.Find("/api/werkstatt/status")) s.f.http.Respond(st->id, 200, "application/json", {R"J({"ok":true})J"});
        expect(s.app->workshop_available(), "Hub meldet die Werkstatt");
        // Liste wird still mitgeladen: Startkachel „Werkstatt“ mit Zähler (bereit / Plan bereit)
        if (auto* ql = s.f.http.Find("/api/werkstatt/tasks?limit=30")) s.f.http.Respond(ql->id, 200, "application/json", {R"J({"tasks":[
            {"id":"3","title":"Antwortvorschläge größer darstellen","state":"bereit","detail":"Prüfungen bestanden"},
            {"id":"2","title":"Akku-Anzeige in Prozent","state":"geplant","detail":"Umsetzen oder Plan ändern"}],"preview":"3"})J"});
        expect(s.app->workshop_attention() == 2, "zwei Aufträge warten");
        s.ui->Show(ui::Screen::Conversation);
        Pump(100);
        Shot("90b_start_werkstatt", "Startbildschirm: Kachel Werkstatt mit Zähler");
        expect(TapText(Tr(StrId::Workshop)), "Kachel „Werkstatt“");
        expect(s.ui->screen() == ui::Screen::Workshop, "Kachel öffnet die Werkstatt");
        s.ui->Show(ui::Screen::Settings);
        s.ui->Show(ui::Screen::Workshop);
        auto* l = s.f.http.Find("/api/werkstatt/tasks?limit=30");
        expect(l != nullptr, "Aufgabenliste vom Hub");
        if (l) s.f.http.Respond(l->id, 200, "application/json", {R"J({"tasks":[
            {"id":"3","title":"Antwortvorschläge größer darstellen","state":"übernommen","detail":"Version 0.14.4"},
            {"id":"2","title":"Akku-Anzeige in Prozent","state":"fehlgeschlagen","detail":"Prüfung wasm fehlgeschlagen"},
            {"id":"1","title":"Tippfehler in der Hilfe","state":"verworfen"}],"preview":"3"})J"});
        Shot("91_werkstatt", "Werkstatt: Aufträge an den lokalen Coding-Agenten");
        expect(TapText(("+  " + std::string(Tr(StrId::WsNewTask))).c_str()), "Knopf „+ Neuer Auftrag“");
        expect(s.ui->screen() == ui::Screen::Keyboard, "Neuer Auftrag öffnet die Tastatur");
        s.ui->SetKeyboardText("Ändere den Hinweis „Halten zum Sprechen“ in „Gedrückt halten“");
        Shot("92_werkstatt_auftrag", "Auftrag tippen oder diktieren");
        s.ui->KeyboardSubmit();
        auto* post = s.f.http.Find("/api/werkstatt/tasks");
        expect(post && post->req.method == "POST", "Auftrag geht an den Hub");
        expect(s.ui->screen() == ui::Screen::Workshop, "zurück in der Werkstatt");
        if (post) s.f.http.Respond(post->id, 200, "application/json", {R"J({"id":"4","title":"Ändere den Hinweis „Halten zum Sprechen“ in „Gedrückt halten“",
            "state":"arbeitet","detail":"Agent arbeitet","log":["Aufgabe angelegt","liest firmware/components/core/src/i18n.cc",
            "ändert firmware/components/core/src/i18n.cc","führt aus: werkstatt/quick-check.sh"],"actions":["abort"]})J"});
        Shot("93_werkstatt_laeuft", "Agent arbeitet: Schritte live");
        expect(s.f.http.Find("/api/werkstatt/tasks/4/events") != nullptr, "liest live mit");
        s.app->OpenWorkshopTask("4");
        if (auto* d = s.f.http.Find("/api/werkstatt/tasks/4?log=40")) s.f.http.Respond(d->id, 200, "application/json", {R"J({"id":"4",
            "title":"Ändere den Hinweis „Halten zum Sprechen“ in „Gedrückt halten“","state":"bereit","detail":"Prüfungen bestanden",
            "summary":"Ich habe den Text in i18n.cc (deutsch und englisch) geändert und den i18n-Test angepasst.",
            "files":[{"path":"firmware/components/core/src/i18n.cc","add":2,"del":2},{"path":"host/tests/test_i18n.cc","add":3,"del":0}],
            "files_total":2,"add":5,"del":2,"checks":[{"stage":"ctest","ok":true,"secs":44},{"stage":"hub","ok":true,"secs":3},
            {"stage":"sim","ok":true,"secs":40},{"stage":"wasm","ok":true,"secs":52},{"stage":"e2e","ok":true,"secs":41},
            {"stage":"idf","ok":true,"secs":190}],"tests_changed":true,"preview":true,
            "log":["Aufgabe angelegt","liest firmware/components/core/src/i18n.cc","ändert firmware/components/core/src/i18n.cc",
            "Prüfung ctest: bestanden (44 s)","Prüfung e2e: bestanden (41 s)","Vorschau im virtuellen Gerät bereit"],
            "actions":["accept","message","discard"]})J"});
        expect(s.app->workshop_task() && s.app->workshop_task()->state == "bereit", "Aufgabe bereit");
        Shot("94_werkstatt_bereit", "Bereit: Zusammenfassung, Dateien, Prüfungen, Übernehmen");
        expect(TapText(Tr(StrId::WsAccept)), "Knopf „Übernehmen“");  // erster Tipp
        expect(s.f.http.CountPath("/accept") == 0, "erster Tipp übernimmt noch nicht");
        Shot("95_werkstatt_uebernehmen", "Übernehmen: zweiter Tipp bestätigt");
        expect(TapText(Tr(StrId::WsAcceptConfirm)), "zweiter Tipp bestätigt");
        expect(s.f.http.Find("/api/werkstatt/tasks/4/accept") != nullptr, "zweiter Tipp übernimmt");
        if (auto* a = s.f.http.Find("/api/werkstatt/tasks/4/accept")) s.f.http.Respond(a->id, 200, "application/json", {R"J({"id":"4",
            "title":"Ändere den Hinweis „Halten zum Sprechen“ in „Gedrückt halten“","state":"übernimmt","detail":"Übernehmen nach main",
            "preview":true,"log":["Version 0.14.4"],"actions":[]})J"});
        Pump(4000);  // Hinweis „Wird übernommen“ ausblenden lassen
        expect(TapText(Tr(StrId::WsPreview)), "Knopf „Vorschau“");
        Shot("96_werkstatt_vorschau", "Vorschau: QR-Code zum virtuellen Gerät im Hub");

        // Planmodus: erst ein Plan, geändert wird erst nach „Umsetzen“
        s.ui->Show(ui::Screen::Settings);
        s.ui->Show(ui::Screen::Workshop);
        if (auto* l2 = s.f.http.Find("/api/werkstatt/tasks?limit=30")) s.f.http.Respond(l2->id, 200, "application/json", {R"J({"tasks":[
            {"id":"4","title":"Ändere den Hinweis „Halten zum Sprechen“","state":"übernommen","detail":"Version 0.14.4"}],"preview":"4"})J"});
        Pump(200);
        expect(TapText(("?  " + std::string(Tr(StrId::WsNewPlan))).c_str()), "Knopf „Erst planen“");
        expect(s.ui->screen() == ui::Screen::Keyboard, "Erst planen öffnet die Tastatur");
        s.ui->SetKeyboardText("Akku-Anzeige zusätzlich in Prozent");
        s.ui->KeyboardSubmit();
        auto* pp = s.f.http.Find("/api/werkstatt/tasks");
        expect(pp && pp->req.body.find("\"plan\":true") != std::string::npos, "Auftrag mit plan:true");
        if (pp) s.f.http.Respond(pp->id, 200, "application/json", {R"J({"id":"5","title":"Akku-Anzeige zusätzlich in Prozent",
            "state":"geplant","phase":"plan","detail":"Umsetzen oder Plan ändern",
            "plan":"1. ui_statusbar.cc: neben dem Akku-Symbol die Prozentzahl (small)\n2. Einstellung „Akku in Prozent“ (aus/an) in config\n3. Test in test_app_controller für die Einstellung\n4. Simulator-Bild der Statusleiste",
            "summary":"","log":["Aufgabe angelegt (erst planen)","liest firmware/components/ui/src/ui_statusbar.cc",
            "Änderungen aus dem Planen verworfen (im Planmodus wird nichts geändert)"],"actions":["approve","message","discard"]})J"});
        expect(s.app->workshop_task() && s.app->workshop_task()->state == "geplant", "Plan bereit");
        Shot("96b_werkstatt_plan", "Planmodus: Plan lesen, umsetzen oder ändern");
        expect(TapText(Tr(StrId::WsApprove)), "Knopf „Umsetzen“");
        expect(s.f.http.Find("/api/werkstatt/tasks/5/approve") != nullptr, "Umsetzen gibt den Plan frei");
        if (auto* a = s.f.http.Find("/api/werkstatt/tasks/5/approve")) s.f.http.Respond(a->id, 409, "application/json", {R"J({"detail":"x"})J"});
        std::printf("Werkstatt-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Mitteilungen aus OpenWebUI: Morgen-Briefing, Kanalnachricht, Posteingang (über den Hub)
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        auto inbox_req = [&s]() -> PendingRequest* {
            for (auto it = s.f.http.reqs.rbegin(); it != s.f.http.reqs.rend(); ++it)
                if (!it->finished && !it->cancelled && it->req.url.find("/api/device/inbox") != std::string::npos &&
                    it->req.method == "GET")
                    return &*it;
            return nullptr;
        };
        const int64_t t0 = s.f.sys.unix_s;
        auto feed = [t0](int rev, bool fresh) {
            std::string items = R"({"id":"c:m0","kind":"channel","title":"#familie","text":"Wer holt morgen die Kinder ab?","from":"Ben","at":)" +
                                std::to_string(t0 - 90000) + R"(,"read":true,"channel_id":"ch1"})";
            if (fresh)
                items = R"({"id":"a:r1","kind":"automation","title":"Morgen-Briefing","from":"","at":)" + std::to_string(t0 - 600) +
                        R"(,"read":false,"chat_id":"b1","text":"## ☀️ Guten Morgen!\n\n🌤️ **Wetter:** 3 °C, ab Mittag Regen ☔ – Schirm mitnehmen.\n\n### 📅 Termine heute\n\n| Zeit | Termin | Ort | Hinweis |\n|---|---|---|---|\n| 09:30 | Zahnarzt | Torstraße 4 | Versichertenkarte |\n| 12:00 | Mittag mit Jana | – | 🍝 Pasta-Bar |\n| 16:00 | Elternabend | Schule, Raum 12 | ⏱ 1 h |\n\n### 🌡️ Woche\n\n| Tag | Wetter | °C |\n|:--|:--|--:|\n| Mo | 🌧️ Regen | 3 |\n| Di | ⛅ wechselhaft | 6 |\n| Mi | ☀️ sonnig | 9 |\n\n✅ Müll rausstellen · ⚠️ Glatteis · 👍🏽 alles im Plan"},)"
                        R"({"id":"c:m2","kind":"channel","title":"#familie","from":"Anna","at":)" + std::to_string(t0 - 300) +
                        R"(,"read":false,"channel_id":"ch1","text":"Ich bin heute um 18 Uhr zu Hause. Kochst du oder soll ich etwas mitbringen?"},)"
                        R"({"id":"n:7","kind":"inbox","title":"Ankündigung","from":"Admin","at":)" + std::to_string(t0 - 1200) +
                        R"(,"read":false,"text":"OpenWebUI wird heute Nacht um 2 Uhr kurz neu gestartet."},)" + items;
            return std::string(R"({"rev":)") + std::to_string(rev) + R"(,"unread":)" + (fresh ? "3" : "0") +
                   R"(,"quiet":false,"items":[)" + items + "]}";
        };
        Pump(100);
        auto* r = inbox_req();
        expect(r != nullptr && r->req.url == "http://hub.lan:8800/api/device/inbox", "Gerät fragt den Hub nach Mitteilungen");
        if (r) s.f.http.Respond(r->id, 200, "application/json", {feed(1, false)});
        s.ui->OnKey(ui::Key::Power, true);
        s.ui->OnKey(ui::Key::Power, false);
        expect(s.ui->screen() == ui::Screen::Sleep, "Standby");
        s.app->LoadInbox();  // im Standby nach Einstellung
        r = inbox_req();
        expect(r != nullptr && r->req.url.find("since=1") != std::string::npos, "nur Änderungen seit rev 1");
        if (r) s.f.http.Respond(r->id, 200, "application/json", {feed(2, true)});
        expect(s.ui->screen() == ui::Screen::Sleep && s.app->inbox_unread() == 3, "drei neue im Standby");
        Shot("97_standby_mitteilungen", "Standby: neue Mitteilungen unter der Uhr (Morgen-Briefing zuerst)");
        Tap(W / 2, 420);
        expect(s.ui->screen() == ui::Screen::Inbox, "Antippen weckt und zeigt die Mitteilungen");
        if ((r = inbox_req())) s.f.http.Respond(r->id, 304, "application/json", {});
        Shot("97a_mitteilungen", "Mitteilungen: Briefing, Kanal, Posteingang");
        Tap(W / 2, 56 + 96 + 60);  // oben die neueste: Annas Nachricht im Kanal
        expect(s.ui->screen() == ui::Screen::Reader, "Kanalnachricht öffnet im Lesemodus");
        expect(s.f.http.CountPath("/api/device/inbox/c%3Am2/read") == 1, "als gelesen an den Hub");
        expect(s.app->inbox_unread() == 2, "Zähler sinkt");
        Tap(W / 2, H / 2);
        Shot("97b_kanal_leiste", "Kanalnachricht: Leiste mit „Antworten“");
        Tap(140, 1156);
        expect(s.ui->screen() == ui::Screen::Keyboard, "Antworten öffnet die Tastatur");
        s.ui->SetKeyboardText("Ich koche, bring bitte Brot mit.");
        Shot("97c_antwort", "Antwort auf die Kanalnachricht (Sprechtaste diktiert)");
        s.ui->KeyboardSubmit();
        auto* rep = s.f.http.Find("/api/device/inbox/c%3Am2/reply");
        expect(rep != nullptr && rep->req.body == R"({"text":"Ich koche, bring bitte Brot mit."})", "Antwort geht über den Hub");
        if (rep) s.f.http.Respond(rep->id, 200, "application/json", {R"({"ok":true})"});
        expect(s.ui->screen() == ui::Screen::Reader, "zurück zur Mitteilung");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        expect(s.ui->screen() == ui::Screen::Inbox, "HOME zurück zur Liste");
        if ((r = inbox_req())) s.f.http.Respond(r->id, 304, "application/json", {});
        Pump(100);  // Liste ist neu aufgebaut, bevor getippt wird
        Tap(W / 2, 56 + 96 + 200);  // zweite Zeile: Morgen-Briefing
        expect(s.ui->screen() == ui::Screen::Reader && s.app->inbox_unread() == 1, "Briefing öffnet, gelesen");
        Shot("97d_briefing_lesen", "Morgen-Briefing im Lesemodus");
        Tap(W / 2, H / 2);
        Tap(160, 1156);
        expect(s.ui->screen() == ui::Screen::Conversation && s.f.http.Find("/api/v1/chats/b1") != nullptr,
               "„Im Chat weiter“ öffnet den Chat des Briefings");
        // Neues im Wachbetrieb: Hinweis auf dem Startbildschirm
        s.app->NewChat();
        s.ui->Show(ui::Screen::Conversation);
        s.app->LoadInbox();
        if ((r = inbox_req())) {
            std::string f = feed(3, true);
            f.replace(f.find("\"items\":[") + 9, 0,
                      R"({"id":"c:m3","kind":"channel","title":"#familie","from":"Ben","at":)" + std::to_string(t0 - 5) +
                      R"(,"read":false,"channel_id":"ch1","text":"Ich bringe Brot mit."},)");
            s.f.http.Respond(r->id, 200, "application/json", {f});
        }
        Pump(100);
        Shot("97e_hinweis_neu", "Neue Mitteilung im Wachbetrieb: Hinweis und Zähler auf der Kachel");
        std::printf("Mitteilungs-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Offline: Buch für offline laden, ohne Netz lesen, gespeicherte Chat-Liste
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        const char* books = R"({"books":[
            {"id":"effi","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel","Zweites Kapitel","Drittes Kapitel"]},
            {"id":"schimmel","title":"Der Schimmelreiter","author":"Theodor Storm","chapters":["Der Schimmelreiter"]}]})";
        s.ui->Show(ui::Screen::Library);
        if (auto* r = s.f.http.Find("/api/books")) s.f.http.Respond(r->id, 200, "application/json", {books});
        Pump(50);
        expect(TapText(Tr(StrId::Contents)), "Inhaltsverzeichnis öffnen");
        Pump(50);
        expect(TapText(Tr(StrId::BookDownload)), "„Für offline laden“");
        std::string text = "# %s\n\nIn Front des schon seit Kurfürst Georg Wilhelm von der Familie von Briest bewohnten "
                           "Herrenhauses zu Hohen-Cremmen fiel heller Sonnenschein auf die mittagsstille Dorfstraße.\n";
        const char* names[] = {"Erstes Kapitel", "Zweites Kapitel", "Drittes Kapitel"};
        for (int i = 0; i < 3; ++i) {
            Pump(50);
            auto* r = s.f.http.Find("/api/books/effi/chapter/" + std::to_string(i));
            expect(r != nullptr, "Kapitel wird für offline geladen");
            std::string t = text;
            t.replace(t.find("%s"), 2, names[i]);
            if (r) s.f.http.Respond(r->id, 200, "text/markdown", {t});
            Pump(50);
            if (i == 0) Shot("98_offline_laden", "Buch wird für offline geladen (Fortschritt)");
        }
        expect(!s.app->book_download().active && s.app->book_download().done == 3, "alle Kapitel gespeichert");
        Shot("98a_offline_verfuegbar", "Buch ist offline verfügbar");
        // Chat-Liste einmal mit Netz laden (wird gespeichert)
        s.ui->Show(ui::Screen::Conversation);
        Tap(W - 24 - 75, H - 64);  // „Chats“
        int64_t now = s.f.sys.unix_s;
        auto item = [now](const char* id, const char* title, int64_t ago) {
            return std::string("{\"id\":\"") + id + "\",\"title\":\"" + title + "\",\"updated_at\":" + std::to_string(now - ago) + "}";
        };
        if (auto* r = s.f.http.Find("/api/v1/chats/pinned")) s.f.http.Respond(r->id, 200, "application/json", {"[]"});
        if (auto* r = s.f.http.Find("/api/v1/chats/?page=1"))
            s.f.http.Respond(r->id, 200, "application/json",
                             {"[" + item("c1", "Frauenkirche Dresden", 3600) + "," + item("c2", "Rezept Linsensuppe", 90000) + "]"});
        // Netz weg
        LinkState off;
        off.wifi_up = false;
        s.app->SetLinkState(off);
        s.f.sys.unix_s += 2 * 3600;
        s.ui->Show(ui::Screen::Library);
        if (auto* r = s.f.http.Find("/api/books")) s.f.http.Respond(r->id, 0, "", {}, HttpError::Connect);
        Pump(50);
        expect(s.app->books().size() == 2 && !s.app->error(), "Bücherliste aus dem Speicher");
        Shot("98b_buecher_offline", "Ohne Netz: Bücher aus dem Speicher, „offline“ markiert");
        Tap(W / 3, 56 + 96 + 50);
        expect(s.ui->screen() == ui::Screen::Reader && !s.app->chapter().loading &&
                   s.app->chapter().text.find("Erstes Kapitel") != std::string::npos, "Kapitel ohne Netz lesbar");
        Shot("98c_lesen_offline", "Ohne Netz lesen");
        s.ui->Show(ui::Screen::Conversation);
        Tap(W - 24 - 75, H - 64);  // „Chats“
        if (auto* r = s.f.http.Find("/api/v1/chats/pinned")) s.f.http.Respond(r->id, 0, "", {}, HttpError::Connect);
        if (auto* r = s.f.http.Find("/api/v1/chats/?page=1")) s.f.http.Respond(r->id, 0, "", {}, HttpError::Connect);
        Pump(50);
        expect(s.app->chats().size() == 2 && s.app->chats_offline() > 0 && !s.app->error(), "Chat-Liste aus dem Speicher");
        Shot("98d_chats_offline", "Ohne Netz: gespeicherte Chat-Liste");
        std::printf("Offline-Test: %s\n", ok ? "OK" : "FEHLER");
        if ((!ok)) return 1;
    }
    {
        // Erinnerungen: „Erinnere mich …“, nächste auf dem Start, Liste, fällige Karte (Später / Erledigt)
        setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
        tzset();
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        bool en = getenv("OWUI_SIM_LANG_EN") != nullptr;
        s.ui->Show(ui::Screen::Keyboard);
        s.ui->SetKeyboardText(en ? "Remind me in 20 minutes to take the tea out" : "Erinnere mich in 20 Minuten an den Tee");
        s.ui->KeyboardSubmit();
        Pump(50);
        expect(s.app->reminders().items().size() == 1, "Erinnerung angelegt");
        expect(s.f.http.CountPath("/api/chat/completions") == 0, "ohne Modell");
        s.app->AddReminder(s.f.sys.unix_s + 86400 - 4 * 3600, en ? "Call the dentist" : "Zahnarzt anrufen");
        s.ui->Show(ui::Screen::Conversation);
        Pump(50);
        Shot("99_erinnerung_start", "Start: nächste Erinnerung unter dem Datum");
        s.ui->Show(ui::Screen::Reminders);
        Pump(50);
        expect(s.ui->screen() == ui::Screen::Reminders, "Bildschirm Erinnerungen");
        Shot("99a_erinnerungen", "Erinnerungen: Liste mit „Erledigt“");
        s.ui->Show(ui::Screen::Conversation);
        int hap = s.f.sys.haptics;
        s.f.sys.unix_s += 21 * 60;
        Pump(100);
        expect(s.f.sys.haptics - hap == 3, "dreimal Vibration");
        Shot("99b_erinnerung_faellig", "Fällige Erinnerung: Karte mit „Erledigt“ und „In 10 Min.“");
        expect(TapText(Tr(StrId::ReminderSnooze)), "„In 10 Min.“");
        Pump(50);
        expect(s.app->due_reminder() == nullptr && s.app->reminders().items().size() == 2, "später erneut");
        s.f.sys.unix_s += 11 * 60;
        Pump(100);
        expect(s.app->due_reminder() != nullptr, "wieder fällig");
        expect(TapText(Tr(StrId::ReminderDone)), "„Erledigt“");
        Pump(50);
        expect(s.app->reminders().items().size() == 1 && s.app->due_reminder() == nullptr, "erledigt");
        std::printf("Erinnerungs-Test: %s\n", ok ? "OK" : "FEHLER");
        if (!ok) return 1;
    }
    {
        // Diagnose: Audio testen (Ton, Mikrofon mit Pegel) und Rahmentasten messen
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.ui->Show(ui::Screen::Settings);
        Pump(30);
        expect(TapText(Tr(StrId::AudioTitle)), "Zeile „Audio testen“");
        Pump(30);
        expect(s.ui->screen() == ui::Screen::AudioTest, "Audio-Test offen");
        size_t played = s.f.out.played.size();
        expect(TapText(Tr(StrId::AudioPlayTone)), "Knopf „Ton abspielen“");
        Pump(30);
        expect(s.f.out.played.size() == played + 1, "Ton abgespielt");
        s.f.out.FinishAll();
        Pump(30);  // Ende des Tons baut den Bildschirm neu
        s.f.in.level = 0.35f;
        s.f.in.seconds_x10 = 30;
        expect(TapText(Tr(StrId::AudioTestMic)), "Knopf „Mikrofon testen“");
        Pump(30);
        expect(s.app->audio_test().recording, "nimmt auf");
        Shot("99c_audiotest_aufnahme", "Audio testen: Aufnahme mit Pegel");
        s.f.sys.now += AppController::kAudioTestMs + 100;
        Pump(30);
        expect(!s.app->audio_test().recording && s.f.out.played.size() == played + 2, "Aufnahme abgespielt");
        Shot("99d_audiotest_ergebnis", "Audio testen: Ergebnis");
        s.f.out.FinishAll();
        s.ui->OnEdgeTouch(96, 1608);
        s.ui->OnEdgeTouch(342, 1611);
        s.ui->OnEdgeTouch(590, 1606);
        s.ui->Show(ui::Screen::EdgeKeys);
        Pump(30);
        expect(s.ui->screen() == ui::Screen::EdgeKeys, "Messung offen");
        lv_point_t p{};
        expect(FindTextPos(lv_screen_active(), "x 342   y 1611", p), "Messpunkt sichtbar");
        Shot("99e_rahmentasten", "Rahmentasten messen");
        expect(TapText(Tr(StrId::EdgeClear)), "Knopf „Liste leeren“");
        Pump(30);
        expect(s.app->edge_touches().empty(), "Liste geleert");
        std::printf("Diagnose-Test: %s\n", ok ? "OK" : "FEHLER");
        if (!ok) return 1;
    }
    {
        // Wörterbuch: lange auf ein Wort im Buch drücken → Erklärung, als Vokabel merken; ohne Netz Hinweis
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.ui->Show(ui::Screen::Library);
        if (auto* r = s.f.http.Find("/api/books"))
            s.f.http.Respond(r->id, 200, "application/json",
                             {R"({"books":[{"id":"effi","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel"]}]})"});
        Pump(50);
        Tap(W / 3, 56 + 96 + 50);
        if (auto* r = s.f.http.Find("/api/books/effi/chapter/0"))
            s.f.http.Respond(r->id, 200, "text/markdown",
                             {"# Erstes Kapitel\n\nIn Front des schon seit Kurfürst Georg Wilhelm von der Familie von Briest bewohnten "
                              "Herrenhauses zu Hohen-Cremmen fiel heller Sonnenschein auf die mittagsstille Dorfstraße. Nach der "
                              "Park- und Gartenseite hin schloss sich ein rechtwinklig angebauter Seitenflügel an.\n"});
        Pump(100);
        expect(s.ui->screen() == ui::Screen::Reader, "Buch offen");
        lv_point_t p{};
        expect(FindTextPos(lv_screen_active(), "Sonnenschein", p), "Wort auf der Seite");
        int page = s.ui->page();
        LongPress(p.x, p.y);
        auto* q = s.f.http.Find("/api/chat/completions");
        expect(q && q->req.body.find("Sonnenschein") != std::string::npos && q->req.body.find("Dorfstraße") != std::string::npos,
               "Anfrage mit Wort und Satz");
        expect(s.app->lookup().word == "Sonnenschein", "Wort erkannt");
        expect(s.ui->page() == page, "langer Druck blättert nicht");
        Shot("9a_woerterbuch_laedt", "Wörterbuch: lange auf ein Wort drücken");
        if (q) s.f.http.Respond(q->id, 200, "application/json",
                                {R"({"choices":[{"message":{"content":"Helles Licht der Sonne. Grundform: der Sonnenschein. Hier: die Straße liegt im vollen Sonnenlicht."}}]})"});
        Pump(50);
        Shot("9b_woerterbuch", "Wörterbuch: Erklärung mit „Als Vokabel merken“");
        expect(TapText(Tr(StrId::LookupSave)), "„Als Vokabel merken“");
        auto* n = s.f.http.Find("/api/v1/notes/create");
        expect(n && n->req.body.find(Tr(StrId::VocabNote)) != std::string::npos, "Notiz Vokabeln");
        if (n) s.f.http.Respond(n->id, 200, "application/json", {R"({"id":"v1","title":"Vokabeln"})"});
        Pump(50);
        expect(s.app->lookup().saved, "gemerkt");
        expect(TapText(Tr(StrId::Close)), "Schließen");
        Pump(50);
        expect(!s.app->lookup().open && s.ui->screen() == ui::Screen::Reader, "Fenster zu, Reader bleibt");
        LinkState off;
        off.wifi_up = false;
        s.app->SetLinkState(off);
        expect(FindTextPos(lv_screen_active(), "Herrenhauses", p), "zweites Wort");
        LongPress(p.x, p.y);
        Pump(50);
        expect(s.app->lookup().open && s.app->lookup().offline, "ohne Netz: Hinweis");
        Shot("9c_woerterbuch_offline", "Wörterbuch ohne Netz");
        std::printf("Wörterbuch-Test: %s\n", ok ? "OK" : "FEHLER");
        if (!ok) return 1;
    }
    {
        // Hörbuch: Vorlesen ab der Seite, Timer, Seite blättert mit, nächstes Kapitel
        Session s(disp, UiLang::De, true, true);
        bool ok = true;
        auto expect = [&ok](bool c, const char* what) { if (!c) { ok = false; std::printf("  Prüfung fehlgeschlagen: %s\n", what); } };
        s.ui->Show(ui::Screen::Library);
        if (auto* r = s.f.http.Find("/api/books"))
            s.f.http.Respond(r->id, 200, "application/json",
                             {R"({"books":[{"id":"effi","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel","Zweites Kapitel"]}]})"});
        Pump(50);
        Tap(W / 3, 56 + 96 + 50);
        std::string ch1 = "# Erstes Kapitel\n\n";
        for (int i = 0; i < 8; ++i)
            ch1 += "In Front des schon seit Kurfürst Georg Wilhelm von der Familie von Briest bewohnten Herrenhauses zu "
                   "Hohen-Cremmen fiel heller Sonnenschein auf die mittagsstille Dorfstraße. Nach der Park- und Gartenseite "
                   "hin schloss sich ein rechtwinklig angebauter Seitenflügel an, der einen breiten Schatten warf.\n\n";
        while (auto* r = s.f.http.Find("/api/books/effi/chapter/0")) s.f.http.Respond(r->id, 200, "text/markdown", {ch1});
        while (auto* r = s.f.http.Find("/api/books/effi/chapter/1"))
            s.f.http.Respond(r->id, 200, "text/markdown", {"# Zweites Kapitel\n\nEffi kam erst, als die Mama schon zu Tisch saß.\n"});
        Pump(100);
        expect(s.ui->screen() == ui::Screen::Reader && s.ui->page_count() >= 2, "Buch mit mehreren Seiten");
        Tap(W / 2, H / 2);  // Leiste
        Pump(50);
        Shot("9d_hoerbuch_leiste", "Buch-Leiste: „Vorlesen“ und „Timer“");
        expect(TapText((std::string(Tr(StrId::BookTimer)) + ": " + Tr(StrId::TimerOff)).c_str()), "Timer-Knopf");
        Pump(50);
        expect(s.app->audiobook().timer_min == 15, "Timer 15 Min.");
        expect(TapText(Tr(StrId::BookListen)), "„Vorlesen“");
        Pump(50);
        expect(s.app->audiobook().active, "Hörbuch läuft");
        auto answer = [&] {
            for (size_t i = 0; i < s.f.http.reqs.size(); ++i) {
                auto& r = s.f.http.reqs[i];
                if (!r.cancelled && !r.finished && r.req.url.find("/audio/speech") != std::string::npos)
                    s.f.http.Respond(r.id, 200, "audio/mpeg", {"mp3"});
            }
        };
        for (int i = 0; i < 4; ++i) { answer(); Pump(50); }
        expect(s.f.out.played.size() >= 2, "Sätze werden gespielt");
        Shot("9e_hoerbuch_liest", "Hörbuch: „Liest vor · noch 15 min“ in der Kopfzeile");
        int page = s.ui->page();
        // weiter vorlesen, bis die Stelle auf der nächsten Seite liegt
        for (int k = 0; k < 40 && s.ui->page() == page && s.app->audiobook().chapter == 0; ++k) {
            s.f.out.FinishOne();
            answer();
            Pump(50);
        }
        expect(s.ui->page() > page, "Seite blättert mit");
        expect(!s.f.storage.Get("listen:effi", "").empty(), "Stelle gemerkt");
        Shot("9f_hoerbuch_blaettert", "Hörbuch: Seite blättert mit");
        for (int k = 0; k < 200 && s.app->audiobook().chapter == 0; ++k) {
            s.f.out.FinishAll();
            answer();
            Pump(50);
        }
        while (auto* r = s.f.http.Find("/api/books/effi/chapter/1"))
            s.f.http.Respond(r->id, 200, "text/markdown", {"# Zweites Kapitel\n\nEffi kam erst, als die Mama schon zu Tisch saß.\n"});
        Pump(100);
        expect(s.app->audiobook().chapter == 1 && s.app->audiobook().active, "nächstes Kapitel");
        Shot("9g_hoerbuch_kapitel2", "Hörbuch: weiter im nächsten Kapitel");
        s.ui->OnKey(ui::Key::Home, true);
        s.ui->OnKey(ui::Key::Home, false);
        Pump(50);
        expect(!s.app->audiobook().active, "HOME stoppt");
        std::printf("Hörbuch-Test: %s\n", ok ? "OK" : "FEHLER");
        if (!ok) return 1;
    }
    if (FILE* hf = std::fopen((g_out + "/setup_page.html").c_str(), "wb")) {  // Einrichtungsseite zum Ansehen
        std::fputs(SetupPageHtml(), hf);
        std::fclose(hf);
    }
    WriteIndex();
    std::printf("%zu Bildschirme nach %s geschrieben\n", g_shots.size(), g_out.c_str());
    return 0;
}
