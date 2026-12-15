// Werkstatt am Gerät: Parser und Abläufe über den Hub (/api/werkstatt/*) gegen eine nachgebaute Plattform.
#include "owui/app_controller.h"
#include "owui/workshop.h"

#include "../fakes/fake_platform.h"
#include "check.h"

using namespace owui;
using namespace owui::fake;

static bool Contains(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

static const char* kDetail = R"({"id":"7","title":"Text ändern","state":"bereit","detail":"Prüfungen bestanden",
 "updated":1797195329,"kind":"task","seq":9,"text":"Ändere den Text","branch":"werkstatt/7-text",
 "summary":"Ich habe den Text geändert.","files":[{"path":"firmware/components/core/src/i18n.cc","add":2,"del":2},
 {"path":"host/tests/test_i18n.cc","add":3,"del":0}],"files_total":2,"add":5,"del":2,
 "checks":[{"stage":"ctest","ok":true,"secs":40},{"stage":"e2e","ok":true,"secs":41}],"tests_changed":true,
 "preview":true,"version":"","firmware":"","log":["Aufgabe angelegt","liest i18n.cc"],
 "actions":["accept","message","discard"],"check_log":""})";

static void TestParsers() {
    auto l = ParseWorkshopList(R"({"tasks":[{"id":"2","title":"B","state":"arbeitet","detail":"","updated":5},
        {"id":1,"title":"A","state":"übernommen"},{"title":"ohne id"}],"busy":"2","preview":"1"})");
    CHECK(l.has_value());
    if (l) {
        CHECK_EQ(l->tasks.size(), size_t{2});
        CHECK_EQ(l->tasks[1].id, std::string("1"));  // Zahl als id geht auch
        CHECK(l->tasks[0].running());
        CHECK(!l->tasks[1].running());
        CHECK_EQ(l->preview, std::string("1"));
    }
    CHECK(!ParseWorkshopList("<html>"));
    CHECK(!ParseWorkshopList(R"({"configured":false})"));

    auto d = ParseWorkshopDetail(kDetail);
    CHECK(d.has_value());
    if (d) {
        CHECK_EQ(d->state, std::string("bereit"));
        CHECK_EQ(d->files.size(), size_t{2});
        CHECK_EQ(d->files[0].add, 2);
        CHECK_EQ(d->add, 5);
        CHECK_EQ(d->checks.size(), size_t{2});
        CHECK(d->checks[1].ok);
        CHECK(d->tests_changed && d->preview);
        CHECK(d->Can("accept") && !d->Can("revert"));
        CHECK_EQ(d->log.size(), size_t{2});
        CHECK_EQ(d->summary, std::string("Ich habe den Text geändert."));
    }
    CHECK(!ParseWorkshopDetail(R"({"detail":"Unbekannte Aufgabe"})"));
    CHECK_EQ(WorkshopTextBody("Sag \"Hallo\"\nzweite Zeile"), std::string(R"({"text":"Sag \"Hallo\"\nzweite Zeile"})"));
    CHECK_EQ(std::string(WorkshopStateMark("bereit")), std::string("✓"));
    // Planmodus: Plan und Phase, „approve“ als Aktion, {"plan":true} beim Anlegen
    auto p = ParseWorkshopDetail(R"({"id":"8","title":"T","state":"geplant","phase":"plan","plan":"1. a\n2. b",)"
                                 R"("summary":"1. a\n2. b","actions":["approve","message","discard"]})");
    CHECK(p.has_value());
    if (p) {
        CHECK_EQ(p->phase, std::string("plan"));
        CHECK_EQ(p->plan, std::string("1. a\n2. b"));
        CHECK(p->Can("approve") && !p->Can("accept"));
        CHECK(!p->running());
    }
    CHECK_EQ(WorkshopTextBody("Plane das", true), std::string(R"({"text":"Plane das","plan":true})"));
    CHECK_EQ(WorkshopTextBody("Mach das"), std::string(R"({"text":"Mach das"})"));
}

static AppConfig HubCfg() {
    AppConfig c;
    c.url_primary = "http://owui.lan:8080";
    c.api_key = "sk-test";
    c.hub_url = "http://hub.lan:8800/";
    c.hub_auth = "Bearer dev-token";
    return c;
}

static void TestAvailability() {
    FakePlatform f;
    AppConfig c = HubCfg();
    AppController app(f.platform, c);
    uint32_t dirty = 0;
    app.on_change = [&](uint32_t d) { dirty |= d; };
    app.Tick(f.sys.NowMs());
    auto* st = f.http.Find("/api/werkstatt/status");
    CHECK(st != nullptr);
    if (!st) return;
    CHECK_EQ(st->req.url, std::string("http://hub.lan:8800/api/werkstatt/status"));
    CHECK_EQ(st->header("Authorization"), std::string("Bearer dev-token"));
    CHECK_EQ(st->header("X-OWUI-Ink"), std::string("1"));
    f.http.Respond(st->id, 200, "application/json", {R"({"ok":true,"agent":true})"});
    CHECK(app.workshop_available());
    CHECK(dirty & kDirtyWorkshop);
    // nicht bei jedem Takt erneut fragen
    app.Tick(f.sys.NowMs() + 1000);
    CHECK_EQ(f.http.CountPath("/api/werkstatt/status"), size_t{1});
    // zehn Minuten später: Hub ohne Werkstatt → Eintrag verschwindet
    app.Tick(f.sys.NowMs() + 11 * 60 * 1000);
    st = f.http.Find("/api/werkstatt/status");
    CHECK(st != nullptr);
    if (st) f.http.Respond(st->id, 404, "application/json", {R"({"configured":false})"});
    CHECK(!app.workshop_available());

    // ohne Hub: nie fragen
    FakePlatform g;
    AppConfig nohub = HubCfg();
    nohub.hub_url.clear();
    AppController app2(g.platform, nohub);
    app2.Tick(g.sys.NowMs());
    CHECK_EQ(g.http.CountPath("/api/werkstatt/status"), size_t{0});
}

static void TestTaskFlow() {
    FakePlatform f;
    AppController app(f.platform, HubCfg());
    app.LoadWorkshop();
    CHECK(app.workshop_loading());
    auto* list = f.http.Find("/api/werkstatt/tasks?limit=30");
    CHECK(list != nullptr);
    if (!list) return;
    f.http.Respond(list->id, 200, "application/json",
                   {R"({"tasks":[{"id":"6","title":"Alt","state":"übernommen"}],"preview":null})"});
    CHECK_EQ(app.workshop_tasks().size(), size_t{1});
    CHECK(!app.workshop_loading());

    // neuer Auftrag: POST, danach offen und live mitgelesen
    app.WorkshopSubmit("Ändere den Text  \n");
    auto* post = f.http.Find("/api/werkstatt/tasks");
    CHECK(post && post->req.method == "POST");
    if (!post) return;
    CHECK_EQ(post->req.body, std::string(R"({"text":"Ändere den Text"})"));
    CHECK_EQ(post->header("Content-Type"), std::string("application/json"));
    CHECK(app.workshop_busy());
    f.http.Respond(post->id, 200, "application/json",
                   {R"({"id":"7","title":"Ändere den Text","state":"wartet","detail":"startet","log":[],"actions":["abort"]})"});
    CHECK(!app.workshop_busy());
    CHECK_EQ(app.workshop_tasks().size(), size_t{2});
    CHECK_EQ(app.workshop_tasks()[0].id, std::string("7"));
    CHECK(app.workshop_task() && app.workshop_task()->state == "wartet");
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::WsSent)));
    auto* ev = f.http.Find("/api/werkstatt/tasks/7/events");
    CHECK(ev != nullptr);
    if (!ev) return;
    CHECK_EQ(ev->header("Accept"), std::string("text/event-stream"));

    // Ereignis → Details neu laden; zweites Ereignis während des Ladens → genau ein weiterer Abruf
    uint32_t evid = ev->id;
    PendingRequest evc = *ev;
    evc.h.on_head({200, "text/event-stream"});
    evc.h.on_data("event: line\ndata: {\"text\":\"liest i18n.cc\"}\n\n");
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/7?log=40"), size_t{1});
    evc.h.on_data("event: task\ndata: {\"id\":\"7\",\"state\":\"bereit\"}\n\n");
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/7?log=40"), size_t{1});
    auto* det = f.http.Find("/api/werkstatt/tasks/7?log=40");
    CHECK(det != nullptr);
    if (!det) return;
    f.http.Respond(det->id, 200, "application/json", {kDetail});
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/7?log=40"), size_t{2});
    det = f.http.Find("/api/werkstatt/tasks/7?log=40");
    if (det) f.http.Respond(det->id, 200, "application/json", {kDetail});
    CHECK(app.workshop_task() && app.workshop_task()->state == "bereit");
    CHECK_EQ(app.workshop_tasks()[0].state, std::string("bereit"));  // Liste mitgezogen
    CHECK_EQ(app.workshop_preview(), std::string("7"));
    CHECK_EQ(app.WorkshopPreviewUrl(), std::string("http://hub.lan:8800/vorschau/"));

    // Nachbessern und Übernehmen
    app.WorkshopReply("Bitte auch englisch");
    auto* msg = f.http.Find("/api/werkstatt/tasks/7/message");
    CHECK(msg && Contains(msg->req.body, "englisch"));
    if (msg) f.http.Respond(msg->id, 200, "application/json", {kDetail});
    app.WorkshopAction("accept");
    auto* acc = f.http.Find("/api/werkstatt/tasks/7/accept");
    CHECK(acc && acc->req.method == "POST");
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::WsAccepting)));
    // während eine Aktion läuft, keine zweite (doppeltes Tippen)
    app.WorkshopAction("discard");
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/7/discard"), size_t{0});
    if (acc) f.http.Respond(acc->id, 409, "application/json", {R"({"detail":"Gerade nicht möglich"})"});
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::WsActionFailed)));
    app.WorkshopAction("approve");  // Plan freigeben
    auto* apr = f.http.Find("/api/werkstatt/tasks/7/approve");
    CHECK(apr && apr->req.method == "POST");
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::WsApproving)));
    if (apr) f.http.Respond(apr->id, 200, "application/json", {kDetail});
    app.WorkshopSubmit("Plane bitte erst", true);
    auto* np = f.http.Find("/api/werkstatt/tasks");
    CHECK(np && Contains(np->req.body, "\"plan\":true"));
    if (np) f.http.Respond(np->id, 409, "application/json", {R"({"detail":"x"})"});
    app.TakeNotice();
    app.WorkshopAction("rm -rf");  // Unbekanntes geht nicht raus
    CHECK_EQ(f.http.CountPath("rm"), size_t{0});

    // Ereignisstrom bricht ab, solange die Aufgabe läuft → neu verbinden
    f.http.Respond(evid, 200, "text/event-stream", {}, HttpError::Connect);
    size_t before = f.http.CountPath("/api/werkstatt/tasks/7/events");
    app.Tick(f.sys.NowMs() + 60 * 1000);
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/7/events"), before);  // Aufgabe ist bereit: nicht nötig

    // Schließen: Strom wird beendet, späte Antworten ändern nichts
    app.OpenWorkshopTask("6");
    auto* ev6 = f.http.Find("/api/werkstatt/tasks/6/events");
    CHECK(ev6 != nullptr);
    app.CloseWorkshopTask();
    CHECK(ev6 && f.http.reqs.at(ev6->id - 1).cancelled);
    CHECK(!app.workshop_task());

    // Zurücknehmen einer übernommenen Aufgabe öffnet die neue Aufgabe
    app.OpenWorkshopTask("6");
    app.WorkshopAction("revert");
    auto* rv = f.http.Find("/api/werkstatt/revert/6");
    CHECK(rv && rv->req.method == "POST");
    if (rv) f.http.Respond(rv->id, 200, "application/json",
                           {R"({"id":"8","title":"Zurücknehmen: Alt","state":"wartet","kind":"revert","actions":["abort"]})"});
    CHECK(app.workshop_task() && app.workshop_task()->id == "8");
    CHECK(f.http.Find("/api/werkstatt/tasks/8/events") != nullptr);
    CHECK_EQ(app.TakeNotice(), std::string());  // kein „Auftrag geschickt“ beim Zurücknehmen
}

static void TestRunningTaskReconnects() {
    FakePlatform f;
    AppController app(f.platform, HubCfg());
    app.OpenWorkshopTask("3");
    auto* det = f.http.Find("/api/werkstatt/tasks/3?log=40");
    if (det) f.http.Respond(det->id, 200, "application/json",
                            {R"({"id":"3","title":"x","state":"arbeitet","actions":["abort"]})"});
    auto* ev = f.http.Find("/api/werkstatt/tasks/3/events");
    CHECK(ev != nullptr);
    if (!ev) return;
    f.http.Respond(ev->id, 502, "application/json", {}, HttpError::Connect);
    app.Tick(f.sys.NowMs() + 1000);
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/3/events"), size_t{1});
    app.Tick(f.sys.NowMs() + 5000);
    CHECK_EQ(f.http.CountPath("/api/werkstatt/tasks/3/events"), size_t{2});
}

int main() {
    TestParsers();
    TestAvailability();
    TestTaskFlow();
    TestRunningTaskReconnects();
    TEST_MAIN_END();
}
