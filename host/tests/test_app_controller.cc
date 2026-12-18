// Abläufe des AppControllers gegen eine nachgebaute Plattform.
#include "owui/app_controller.h"
#include "owui/hub_sync.h"

#include "../fakes/fake_platform.h"
#include "check.h"

using namespace owui;
using namespace owui::fake;

static bool Contains(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

static AppConfig Cfg() {
    AppConfig c;
    c.url_primary = "http://owui.lan:8080";
    c.url_secondary = "https://owui.example.org";
    c.api_key = "sk-test";
    c.native = false;  // Legacy-SSE-Ablauf; nativ siehe TestNative*
    c.stt_tail_ms = 0;  // Nachlauf siehe TestSttTailAndLanguage
    return c;
}

static void LoadModels(FakePlatform& f, AppController& app) {
    app.Start();
    auto* r = f.http.Find("/api/models");
    CHECK(r != nullptr);
    if (r) f.http.Respond(r->id, 200, "application/json", {kModelsJson});
}

static void TestModelsAndHeaders() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    CHECK_EQ(app.models().size(), size_t{2});
    CHECK(app.current_model() && app.current_model()->id == "ink-assistant");  // Assistent zuerst
    CHECK_EQ(f.http.reqs[0].header("Authorization"), std::string("Bearer sk-test"));
    CHECK_EQ(f.http.reqs[0].req.url, std::string("http://owui.lan:8080/api/models"));
}

static void TestHtmlInsteadOfApi() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    app.Start();
    f.http.Respond(1, 200, "text/html; charset=utf-8", {"<!doctype html>"});
    CHECK(app.error() && app.error()->id == StrId::NotOpenWebUi);
}

static void TestTextTurnWithSpeech() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    std::vector<ConvState> states;
    app.on_change = [&](uint32_t d) { if (d & kDirtyState) states.push_back(app.state()); };

    app.SubmitText("Wie wird das Wetter?");
    CHECK(app.state() == ConvState::Thinking);
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (!chat) return;
    CHECK(Contains(chat->req.body, "\"model\":\"ink-assistant\""));
    CHECK(Contains(chat->req.body, "Wie wird das Wetter?"));
    CHECK_EQ(chat->header("Accept"), std::string("text/event-stream"));
    uint32_t chat_id = chat->id;

    f.sys.now += 800;
    // Teilstücke an beliebigen Grenzen
    std::string stream = Sse("Morgen wird es sonnig und warm. ") + Sse("Am Abend zieht Regen auf, nimm einen Schirm mit.") + kSseEnd;
    f.http.Respond(chat_id, 200, "text/event-stream; charset=utf-8",
                   {stream.substr(0, 37), stream.substr(37, 100), stream.substr(137)});
    CHECK_EQ(app.messages().size(), size_t{2});
    CHECK_EQ(app.messages()[1].text, std::string("Morgen wird es sonnig und warm. Am Abend zieht Regen auf, nimm einen Schirm mit."));
    CHECK(!app.messages()[1].streaming);
    CHECK_EQ(app.latency().first_token, int64_t{800});
    CHECK(app.state() == ConvState::Answering);  // Sprachausgabe läuft noch

    // TTS: zwei Sätze, höchstens zwei gleichzeitig, Stimme des Assistenten
    CHECK_EQ(f.http.CountPath("/api/v1/audio/speech"), size_t{2});
    auto* t1 = &f.http.reqs[f.http.reqs.size() - 1];
    for (auto& r : f.http.reqs) if (Contains(r.req.url, "/audio/speech")) { t1 = &r; break; }
    CHECK(Contains(t1->req.body, "\"voice\":\"nova\""));
    CHECK(Contains(t1->req.body, "Morgen wird es sonnig"));

    // Verlauf speichern + Vorschläge laufen parallel
    auto* save = f.http.Find("/api/v1/chats/new");
    CHECK(save != nullptr);
    auto* fu = f.http.Find("/api/v1/system_model/follow_up/completions");
    CHECK(fu != nullptr);
    if (save) {
        CHECK(Contains(save->req.body, "\"title\":\"Wie wird das Wetter?\""));
        f.http.Respond(save->id, 200, "application/json", {R"({"id":"chat-123","title":"x"})"});
    }
    CHECK_EQ(app.chat_id(), std::string("chat-123"));
    if (fu) f.http.Respond(fu->id, 200, "application/json",
                           {R"({"choices":[{"message":{"content":"{\"follow_ups\":[\"Und übermorgen?\"]}"}}]})"});
    CHECK_EQ(app.follow_ups().size(), size_t{1});

    // Zweiter Satz kommt zuerst zurück: Wiedergabe bleibt in Reihenfolge
    std::vector<uint32_t> tts_ids;
    for (auto& r : f.http.reqs) if (Contains(r.req.url, "/audio/speech")) tts_ids.push_back(r.id);
    f.http.Respond(tts_ids[1], 200, "audio/mpeg", {"MP3-2"});
    CHECK(f.out.played.empty());
    f.sys.now += 400;
    f.http.Respond(tts_ids[0], 200, "audio/mpeg", {"MP3-", "1"});
    CHECK_EQ(f.out.played.size(), size_t{2});
    if (f.out.played.size() == 2) {
        CHECK_EQ(f.out.played[0], std::string("MP3-1"));
        CHECK_EQ(f.out.played[1], std::string("MP3-2"));
    }
    CHECK_EQ(app.latency().first_audio, int64_t{1200});
    CHECK(app.state() == ConvState::Answering);
    f.out.FinishAll();
    CHECK(app.state() == ConvState::Idle);

    // Zweiter Durchlauf aktualisiert denselben Chat und schickt den Verlauf mit
    app.ChooseFollowUp(0);
    auto* chat2 = f.http.Find("/api/chat/completions");
    CHECK(chat2 && Contains(chat2->req.body, "Morgen wird es sonnig"));
    CHECK(chat2 && Contains(chat2->req.body, "Und übermorgen?"));
    if (chat2) f.http.Respond(chat2->id, 200, "text/event-stream", {Sse("Auch sonnig."), kSseEnd});
    auto* save2 = f.http.Find("/api/v1/chats/chat-123");
    CHECK(save2 != nullptr);
    if (save2) CHECK(Contains(save2->req.body, "\"currentId\""));
}

static void TestBargeIn() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.SubmitText("Erzähl eine lange Geschichte");
    auto* chat = f.http.Find("/api/chat/completions");
    uint32_t chat_id = chat->id;
    // nur ein Teil kommt an, dann drückt der Nutzer die Sprechtaste
    PendingRequest r = *chat;
    r.h.on_head({200, "text/event-stream"});
    r.h.on_data(Sse("Es war einmal ein kleiner Drache. "));
    CHECK(app.state() == ConvState::Answering);
    app.PttDown();
    CHECK(f.http.reqs[chat_id - 1].cancelled);
    CHECK(f.out.stops >= 1);
    CHECK(app.state() == ConvState::Listening);
    CHECK(f.in.recording);
    CHECK(app.messages().back().interrupted);
    CHECK(f.http.Find("/api/v1/chats/new") != nullptr);  // angefangene Antwort wird trotzdem gespeichert

    // Loslassen → Transkription als multipart/WAV
    app.PttUp();
    CHECK(app.state() == ConvState::Transcribing);
    auto* stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    if (!stt) return;
    CHECK(Contains(stt->header("Content-Type"), "multipart/form-data; boundary=owuiink"));
    CHECK(Contains(stt->req.body, "filename=\"speech.wav\""));
    CHECK(Contains(stt->req.body, "Content-Type: audio/wav"));
    f.sys.now += 900;
    f.http.Respond(stt->id, 200, "application/json", {R"({"text":" Wie spät ist es? "})"});
    CHECK_EQ(app.latency().transcript, int64_t{900});
    CHECK(app.state() == ConvState::Thinking);
    CHECK_EQ(app.messages().back().role, std::string("assistant"));
    CHECK_EQ(app.messages()[app.messages().size() - 2].text, std::string("Wie spät ist es?"));
}

static void TestSttTailAndLanguage() {
    FakePlatform f;
    AppConfig c = Cfg();
    c.stt_tail_ms = 300;
    AppController app(f.platform, c);
    LoadModels(f, app);
    app.PttDown();
    app.PttUp();
    CHECK(app.state() == ConvState::Transcribing);  // Anzeige sofort
    CHECK(f.in.recording);                           // Aufnahme läuft nach
    CHECK_EQ(f.http.CountPath("/api/v1/audio/transcriptions"), size_t{0});
    f.sys.now += 200;
    app.Tick(f.sys.now);
    CHECK(f.in.recording);
    // im Nachlauf erneut gedrückt: weiter aufnehmen statt neu anfangen
    app.PttDown();
    CHECK(app.state() == ConvState::Listening && f.in.recording && !app.stt_tail_pending());
    app.PttUp();
    f.sys.now += 300;
    app.Tick(f.sys.now);
    CHECK(!f.in.recording);
    auto* stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    if (!stt) return;
    CHECK(Contains(stt->req.body, "name=\"language\"\r\n\r\nde\r\n"));
    CHECK(stt->req.body.find("name=\"language\"") < stt->req.body.find("name=\"file\""));
}

static void TestShortPressAndEmptyTranscript() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    f.in.seconds_x10 = 1;  // 0,1 s: versehentlich gedrückt
    app.PttDown();
    app.PttUp();
    CHECK(app.state() == ConvState::Idle);
    CHECK_EQ(f.http.CountPath("/api/v1/audio/transcriptions"), size_t{0});

    f.in.seconds_x10 = 20;
    app.PttDown();
    app.PttUp();
    auto* stt = f.http.Find("/api/v1/audio/transcriptions");
    f.http.Respond(stt->id, 200, "application/json", {R"({"text":""})"});
    CHECK(app.state() == ConvState::Idle);
    CHECK(app.error() && app.error()->id == StrId::NothingUnderstood && !app.error()->fatal);
}

static void TestDictation() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    uint32_t seen = 0;
    app.on_change = [&seen](uint32_t d) { seen |= d; };
    app.PttDown(true);
    CHECK(app.dictating());
    app.PttUp();
    auto* stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    if (!stt) return;
    f.http.Respond(stt->id, 200, "application/json", {R"({"text":" Termin am Montag "})"});
    CHECK(app.state() == ConvState::Idle);  // nichts gesendet
    CHECK_EQ(f.http.CountPath("/api/chat/completions"), size_t{0});
    CHECK(seen & kDirtyDictation);
    CHECK(!app.dictating());
    CHECK_EQ(app.TakeDictation(), std::string("Termin am Montag"));
    CHECK_EQ(app.TakeDictation(), std::string(""));
    // normale Sprechtaste danach sendet wieder
    app.PttDown();
    app.PttUp();
    stt = f.http.Find("/api/v1/audio/transcriptions");
    f.http.Respond(stt->id, 200, "application/json", {R"({"text":"Hallo"})"});
    CHECK_EQ(f.http.CountPath("/api/chat/completions"), size_t{1});
}

static void TestErrors() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.SubmitText("Hallo");
    auto* chat = f.http.Find("/api/chat/completions");
    f.http.Respond(chat->id, 401, "application/json", {R"({"detail":"Not authenticated"})"});
    CHECK(app.state() == ConvState::Error);
    CHECK(app.error() && app.error()->id == StrId::InvalidApiKey);
    CHECK_EQ(app.messages().size(), size_t{1});  // leere Antwort entfernt, Frage bleibt

    // STT nicht eingerichtet
    app.PttDown();
    app.PttUp();
    auto* stt = f.http.Find("/api/v1/audio/transcriptions");
    f.http.Respond(stt->id, 500, "application/json", {R"({"detail":"STT engine not configured"})"});
    CHECK(app.error() && app.error()->id == StrId::SttMissing);

    // Verbindungsfehler zweimal → zweite URL
    app.DismissError();
    CHECK(app.state() == ConvState::Idle);
    for (int i = 0; i < 2; ++i) {
        app.SubmitText("Test");
        auto* c = f.http.Find("/api/chat/completions");
        CHECK(Contains(c->req.url, "owui.lan"));
        f.http.Respond(c->id, 0, "", {}, HttpError::Connect);
        CHECK(app.error() && app.error()->id == StrId::InstanceUnreachable);
    }
    app.SubmitText("Test");
    CHECK(Contains(f.http.Find("/api/chat/completions")->req.url, "owui.example.org"));
}

static void TestTtsMissingKeepsText() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.SubmitText("Hallo");
    auto* chat = f.http.Find("/api/chat/completions");
    f.http.Respond(chat->id, 200, "text/event-stream", {Sse("Hallo, schön dich zu hören! Wie kann ich helfen?"), kSseEnd});
    auto* tts = f.http.Find("/api/v1/audio/speech");
    CHECK(tts != nullptr);
    if (tts) f.http.Respond(tts->id, 500, "application/json", {R"({"detail":"TTS not configured"})"});
    CHECK(app.error() && app.error()->id == StrId::TtsMissing && !app.error()->fatal);
    CHECK(app.state() == ConvState::Idle);
    CHECK_EQ(app.messages().back().text, std::string("Hallo, schön dich zu hören! Wie kann ich helfen?"));
}

static void TestNoSpeechAndNetwork() {
    FakePlatform f;
    AppConfig c = Cfg();
    c.speech = false;
    AppController app(f.platform, c);
    LoadModels(f, app);
    app.SubmitText("Hallo");
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(!Contains(chat->req.body, "\"system\""));  // ohne Vorlesen kein Sprach-Hinweis
    f.http.Respond(chat->id, 200, "text/event-stream", {Sse("Hi!"), kSseEnd});
    CHECK(app.state() == ConvState::Idle);
    CHECK_EQ(f.http.CountPath("/api/v1/audio/speech"), size_t{0});

    // Über 4G: öffentliche URL, Datensparmodus, Datenzähler
    LinkState s;
    s.cellular_up = true;
    app.SetLinkState(s);
    CHECK(app.link() == NetLink::Cellular);
    CHECK(app.policy().saving);
    app.SubmitText("Über 4G");
    auto* c4 = f.http.Find("/api/chat/completions");
    CHECK(Contains(c4->req.url, "https://owui.example.org/"));
    f.http.Respond(c4->id, 200, "text/event-stream", {Sse("Ok."), kSseEnd});
    CHECK(app.data_usage().used(202612) > 0);

    // Kein Netz: Frage wird gemerkt und mit dem Netz gesendet
    app.SetLinkState(LinkState{false, false, true});
    size_t reqs = f.http.reqs.size();
    app.SubmitText("Hallo?");
    CHECK(!app.error());
    CHECK_EQ(app.queued_question(), std::string("Hallo?"));
    CHECK(app.messages().back().id == AppController::kQueuedId && app.messages().back().text == "Hallo?");
    CHECK_EQ(f.http.reqs.size(), reqs);
    app.SubmitText("Und noch was?");  // zweite Frage reiht sich ein
    CHECK_EQ(app.queued_questions().size(), size_t(2));
    CHECK(AppController::IsQueuedId(app.messages().back().id) && app.messages().back().text == "Und noch was?");
    size_t n = app.messages().size();
    app.SetLinkState(s);  // wieder online: die erste geht ab, die zweite wartet
    CHECK_EQ(app.queued_questions().size(), size_t(1));
    auto* cq = f.http.Find("/api/chat/completions");
    CHECK(cq && Contains(cq->req.body, "Hallo?") && !Contains(cq->req.body, "Und noch was?"));
    CHECK_EQ(app.messages().size(), n);  // zwei Platzhalter durch Frage + Antwort ersetzt
    for (const auto& m : app.messages()) CHECK(!AppController::IsQueuedId(m.id));
    f.http.Respond(cq->id, 200, "text/event-stream", {Sse("Hallo."), kSseEnd});
    for (int i = 0; i < 5 && app.queued_questions().size(); ++i) app.Tick(100000 + i * 100);
    CHECK(app.queued_questions().empty());
    auto* cq2 = f.http.Find("/api/chat/completions");
    CHECK(cq2 && cq2 != cq && Contains(cq2->req.body, "Und noch was?"));
    // höchstens kMaxQueued; die älteste fällt weg
    f.http.Respond(cq2->id, 200, "text/event-stream", {Sse("Ja."), kSseEnd});
    app.SetLinkState(LinkState{false, false, true});
    for (int i = 0; i < 7; ++i) app.SubmitText("Q" + std::to_string(i));
    CHECK_EQ(app.queued_questions().size(), AppController::kMaxQueued);
    CHECK_EQ(app.queued_question(), std::string("Q2"));
    app.DropQueuedQuestion();
    for (const auto& m : app.messages()) CHECK(!AppController::IsQueuedId(m.id));
}

static void TestNewChatAndModelSwitch() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.SubmitText("Hallo");
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "text/event-stream", {Sse("Hi."), kSseEnd});
    f.http.Respond(f.http.Find("/api/v1/chats/new")->id, 200, "application/json", {R"({"id":"c1"})"});
    app.SelectModel("mock-gpt");
    CHECK(app.messages().empty());
    CHECK(app.chat_id().empty());
    CHECK_EQ(f.storage.Get("model", ""), std::string("mock-gpt"));
    app.SubmitText("Neu");
    CHECK(Contains(f.http.Find("/api/chat/completions")->req.body, "\"model\":\"mock-gpt\""));
}

static void TestMultipart() {
    std::string m = BuildMultipartFile("B", "file", "a.wav", "audio/wav", std::string("x\0y", 3));
    static const char kExpected[] = "--B\r\nContent-Disposition: form-data; name=\"file\"; filename=\"a.wav\"\r\n"
                                    "Content-Type: audio/wav\r\n\r\nx\0y\r\n--B--\r\n";
    CHECK_EQ(m, std::string(kExpected, sizeof kExpected - 1));
}

static const char* kToolModelsJson = R"({"data":[
  {"id":"kiwix-bot","name":"Kiwix","owned_by":"openai","preset":true,
   "info":{"base_model_id":"mock-gpt","meta":{"toolIds":["kiwix_suchen","wetter"]}}}]})";

static void TestToolsHiddenAndSent() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    app.Start();
    f.http.Respond(f.http.Find("/api/models")->id, 200, "application/json", {kToolModelsJson});
    app.SubmitText("Frauenkirche?");
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (!chat) return;
    CHECK(Contains(chat->req.body, "\"tool_ids\":[\"kiwix_suchen\",\"wetter\"]"));
    CHECK(Contains(chat->req.body, "\"function_calling\":\"legacy\""));
    bool saw_tool = false;
    app.on_change = [&](uint32_t) { if (app.tool_running()) saw_tool = true; };
    f.http.Respond(chat->id, 200, "text/event-stream",
                   {Sse("<tool_"), Sse("call> <function=kiwix_suchen> <parameter=q> Frauenkirche"),
                    Sse(" </tool_call>"), Sse("Die Frauenkirche steht in Dresden."), kSseEnd});
    CHECK(saw_tool);
    CHECK(!app.tool_running());
    CHECK_EQ(app.messages().back().text, std::string("Die Frauenkirche steht in Dresden."));
    for (auto& r : f.http.reqs)
        if (Contains(r.req.url, "/audio/speech")) CHECK(!Contains(r.req.body, "tool_call") && !Contains(r.req.body, "kiwix"));
}

static void TestHistoryOpenAndContinue() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.LoadChats();
    auto* list = f.http.Find("/api/v1/chats/?page=1");
    CHECK(list != nullptr);
    if (!list) return;
    f.http.Respond(list->id, 200, "application/json",
                   {R"([{"id":"c-old","title":"Dresden","updated_at":1797000000},{"id":"c-2","title":"Rezept","updated_at":1796000000}])"});
    CHECK_EQ(app.chats().size(), size_t{2});
    CHECK(app.chats_more());
    app.LoadChats(true);
    auto* list2 = f.http.Find("/api/v1/chats/?page=2");
    CHECK(list2 != nullptr);
    if (list2) f.http.Respond(list2->id, 200, "application/json", {"[]"});
    CHECK_EQ(app.chats().size(), size_t{2});
    CHECK(!app.chats_more());

    app.OpenChat("c-old");
    auto* get = f.http.Find("/api/v1/chats/c-old");
    CHECK(get != nullptr);
    if (!get) return;
    f.http.Respond(get->id, 200, "application/json", {R"({"id":"c-old","title":"Dresden","chat":{"models":["mock-gpt"],
      "history":{"currentId":"a1","messages":{
        "u1":{"id":"u1","parentId":null,"role":"user","content":"Wo ist die Frauenkirche?"},
        "a1":{"id":"a1","parentId":"u1","role":"assistant","content":"<details type=\"tool_calls\">x</details>In Dresden."}}}}})"});
    CHECK_EQ(app.chat_id(), std::string("c-old"));
    CHECK_EQ(app.messages().size(), size_t{2});
    if (app.messages().size() == 2) CHECK_EQ(app.messages()[1].text, std::string("In Dresden."));
    CHECK(app.current_model() && app.current_model()->id == "mock-gpt");

    app.SubmitText("Wann gebaut?");
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat && Contains(chat->req.body, "Wo ist die Frauenkirche?"));
    if (chat) f.http.Respond(chat->id, 200, "text/event-stream", {Sse("1743 fertig."), kSseEnd});
    CHECK_EQ(f.http.CountPath("/api/v1/chats/new"), size_t{0});
    auto* save = f.http.Find("/api/v1/chats/c-old");
    CHECK(save != nullptr);
    if (save) {
        CHECK(Contains(save->req.body, "\"parentId\":\"a1\""));
        CHECK(!Contains(save->req.body, "\"title\""));
    }
}

// In OpenWebUI weitergeführter Chat: auf Wunsch still nachladen, nichts vorlesen
static void TestChatRefresh() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    auto chat_json = [](const std::string& extra, const std::string& cur) {
        return R"({"id":"c-r","title":"Web","chat":{"history":{"currentId":")" + cur + R"(","messages":{
          "u1":{"id":"u1","parentId":null,"role":"user","content":"Hallo"},
          "a1":{"id":"a1","parentId":"u1","role":"assistant","content":"Hi!","done":true})" + extra + "}}}}";
    };
    app.RefreshChat();  // ohne offenen Chat: nichts
    CHECK_EQ(f.http.CountPath("/api/v1/chats/"), size_t{0});
    app.OpenChat("c-r");
    f.http.Respond(f.http.Find("/api/v1/chats/c-r")->id, 200, "application/json", {chat_json("", "a1")});
    CHECK_EQ(app.messages().size(), size_t{2});
    CHECK(app.can_refresh());

    // unverändert: nichts ändert sich
    app.RefreshChat();
    CHECK(app.refreshing());
    CHECK(!app.can_refresh());
    f.http.Respond(f.http.Find("/api/v1/chats/c-r")->id, 200, "application/json", {chat_json("", "a1")});
    CHECK(!app.refreshing());
    CHECK_EQ(app.messages().size(), size_t{2});

    // in der Weboberfläche weitergeführt, Antwort läuft noch
    app.RefreshChat();
    f.http.Respond(f.http.Find("/api/v1/chats/c-r")->id, 200, "application/json", {chat_json(R"(,
          "u2":{"id":"u2","parentId":"a1","role":"user","content":"Und weiter?"},
          "a2":{"id":"a2","parentId":"u2","role":"assistant","content":"<details type=\"reasoning\">x</details>Gleich","done":false})", "a2")});
    CHECK_EQ(app.messages().size(), size_t{4});
    if (app.messages().size() == 4) {
        CHECK_EQ(app.messages()[2].text, std::string("Und weiter?"));
        CHECK_EQ(app.messages()[3].text, std::string("Gleich"));
        CHECK(!app.messages()[3].streaming);
    }
    CHECK(app.remote_running());
    // nochmal: Antwort ist fertig, Text ersetzt
    app.RefreshChat();
    f.http.Respond(f.http.Find("/api/v1/chats/c-r")->id, 200, "application/json", {chat_json(R"(,
          "u2":{"id":"u2","parentId":"a1","role":"user","content":"Und weiter?"},
          "a2":{"id":"a2","parentId":"u2","role":"assistant","content":"Gleich geht es weiter.","done":true})", "a2")});
    CHECK_EQ(app.messages().size(), size_t{4});
    if (app.messages().size() == 4) CHECK_EQ(app.messages()[3].text, std::string("Gleich geht es weiter."));
    CHECK(!app.remote_running());
    CHECK_EQ(f.http.CountPath("/api/v1/audio/speech"), size_t{0});  // nur anzeigen, nicht vorlesen
    CHECK(app.state() == ConvState::Idle);

    // Fehler beim Nachladen: still, Gespräch bleibt
    app.RefreshChat();
    f.http.Respond(f.http.Find("/api/v1/chats/c-r")->id, 500, "application/json", {R"({"detail":"x"})"});
    CHECK(!app.error());
    CHECK_EQ(app.messages().size(), size_t{4});

    // eigene Frage hängt an die neue letzte Antwort an
    app.SubmitText("Danke");
    CHECK(!app.can_refresh());
    size_t gets = f.http.reqs.size();
    app.RefreshChat();  // während der eigenen Frage: nichts
    CHECK_EQ(f.http.reqs.size(), gets);
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat && Contains(chat->req.body, "Gleich geht es weiter."));
    if (chat) f.http.Respond(chat->id, 200, "text/event-stream", {Sse("Gern."), kSseEnd});
    auto* save = f.http.Find("/api/v1/chats/c-r");
    CHECK(save && save->req.method == "POST");
    if (save) CHECK(Contains(save->req.body, "\"parentId\":\"a2\""));
}

// Zweige: zwei Antworten auf dieselbe Frage (in OpenWebUI neu erzeugt) – am Gerät umschalten
static void TestChatBranches() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    const std::string json = R"({"id":"c-b","title":"Zweige","chat":{"history":{"currentId":"a2","messages":{
      "u1":{"id":"u1","parentId":null,"role":"user","content":"Witz?","childrenIds":["a1","a2"]},
      "a1":{"id":"a1","parentId":"u1","role":"assistant","content":"Erster Witz","childrenIds":["u2"],"done":true},
      "u2":{"id":"u2","parentId":"a1","role":"user","content":"Noch einer","childrenIds":["a3"]},
      "a3":{"id":"a3","parentId":"u2","role":"assistant","content":"Dritter Witz","childrenIds":[],"done":true},
      "a2":{"id":"a2","parentId":"u1","role":"assistant","content":"Zweiter Witz","childrenIds":[],"done":true}}}}})";
    app.OpenChat("c-b");
    f.http.Respond(f.http.Find("/api/v1/chats/c-b")->id, 200, "application/json", {json});
    CHECK_EQ(app.messages().size(), size_t{2});
    if (app.messages().size() < 2) return;
    CHECK_EQ(app.messages()[1].text, std::string("Zweiter Witz"));
    CHECK_EQ(app.messages()[1].siblings.size(), size_t{2});
    CHECK_EQ(app.messages()[1].branch, 1);
    CHECK(app.messages()[0].siblings.empty());
    app.SwitchBranch("a2", +1);  // schon die letzte: nichts
    CHECK(!app.refreshing());
    app.SwitchBranch("a2", -1);
    auto* g = f.http.Find("/api/v1/chats/c-b");
    CHECK(g != nullptr);
    if (g) f.http.Respond(g->id, 200, "application/json", {json});
    CHECK_EQ(app.messages().size(), size_t{4});  // Zweig über a1 bis zur neuesten Antwort darunter
    if (app.messages().size() == 4) {
        CHECK_EQ(app.messages()[1].text, std::string("Erster Witz"));
        CHECK_EQ(app.messages()[1].branch, 0);
        CHECK_EQ(app.messages()[3].text, std::string("Dritter Witz"));
    }
    // Nachladen bleibt auf dem gewählten Zweig
    app.RefreshChat();
    if (auto* r = f.http.Find("/api/v1/chats/c-b")) f.http.Respond(r->id, 200, "application/json", {json});
    CHECK_EQ(app.messages().size(), size_t{4});
    // eigene Frage hängt am gewählten Zweig an
    app.SubmitText("Und noch?");
    if (auto* c = f.http.Find("/api/chat/completions")) f.http.Respond(c->id, 200, "text/event-stream", {Sse("Gut."), kSseEnd});
    auto* save = f.http.Find("/api/v1/chats/c-b");
    CHECK(save && Contains(save->req.body, "\"parentId\":\"a3\""));
}

static void TestLateSaveAfterNewChat() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.SubmitText("Hallo");
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "text/event-stream", {Sse("Hi."), kSseEnd});
    auto* save = f.http.Find("/api/v1/chats/new");
    CHECK(save != nullptr);
    uint32_t sid = save ? save->id : 0;
    app.NewChat();
    if (sid) f.http.Respond(sid, 200, "application/json", {R"({"id":"c-late"})"});
    CHECK(app.chat_id().empty());
}

static void TestQuickActions() {
    FakePlatform f;
    {
        AppController app(f.platform, Cfg());
        LoadModels(f, app);
        CHECK(!app.quick_actions().empty());  // Vorgaben
        uint32_t seen = 0;
        app.on_change = [&](uint32_t d) { seen |= d; };
        app.SetQuickActions(R"({"actions":[{"label":"Bundesliga","prompt":"Ergebnisse von heute?","web":true}]})");
        CHECK(seen & kDirtyQuick);
        CHECK_EQ(app.quick_actions().size(), size_t{1});
        app.Ask(app.quick_actions()[0].prompt, true);
        auto* chat = f.http.Find("/api/chat/completions");
        CHECK(chat && Contains(chat->req.body, "\"web_search\":true"));
        if (chat) f.http.Respond(chat->id, 200, "text/event-stream", {Sse("Ok."), kSseEnd});
        app.SubmitText("Und sonst?");  // nächste Frage ohne erzwungene Websuche
        auto* chat2 = f.http.Find("/api/chat/completions");
        CHECK(chat2 && !Contains(chat2->req.body, "web_search"));
    }
    {
        AppController app(f.platform, Cfg());  // gespeichert über den Neustart
        CHECK_EQ(app.quick_actions().size(), size_t{1});
        app.SetQuickActions(R"({"actions":[]})");
        CHECK(app.quick_actions().size() > 1);  // zurück zu den Vorgaben
    }
}


// ---------------------------------------------------------------- nativer Ablauf (OpenWebUI führt den Chat)

static AppConfig NativeCfg() { AppConfig c = Cfg(); c.native = true; return c; }

static std::string LiveChat(const std::string& mid, const std::string& content, bool done,
                            const std::string& extra = {}) {
    std::string esc;
    for (char c : content) { if (c == '"' || c == '\\') esc += '\\'; esc += c; }
    return R"({"id":"c-1","title":"Wetter","chat":{"history":{"messages":{")" + mid + R"(":{"id":")" + mid +
           R"(","role":"assistant","content":")" + esc + R"(","done":)" + (done ? "true" : "false") + extra + "}}}}}";
}

static void TestNativeTurn() {
    FakePlatform f;
    AppController app(f.platform, NativeCfg());
    LoadModels(f, app);
    app.Tick(1000);
    app.SubmitText("Wetter?");
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (!chat) return;
    CHECK(Contains(chat->req.body, "\"session_id\":\"owui-ink-"));
    CHECK(Contains(chat->req.body, "\"parent_id\":null"));
    CHECK(Contains(chat->req.body, "\"user_message\""));
    CHECK(!Contains(chat->req.body, "legacy"));
    std::string mid = app.messages().back().id;
    f.http.Respond(chat->id, 200, "application/json", {R"({"status":true,"run_ids":["r1"],"chat_id":"c-1"})"});
    CHECK_EQ(app.chat_id(), std::string("c-1"));

    // 1. Abruf: Werkzeug läuft, erster Text
    auto* get = f.http.Find("/api/v1/chats/c-1");
    CHECK(get != nullptr);
    if (!get) return;
    f.http.Respond(get->id, 200, "application/json",
                   {LiveChat(mid, "Ich hole die Wetterdaten.", false,
                             R"(,"output":[{"type":"function_call","call_id":"x1","name":"wetter","status":"in_progress"}])")});
    CHECK(app.tool_running());
    CHECK_EQ(app.tool_name(), std::string("wetter"));
    CHECK_EQ(app.messages().back().text, std::string("Ich hole die Wetterdaten."));
    CHECK(app.messages().back().streaming);
    CHECK(app.latency().first_token >= 0);
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);  // erst nach der Pause wieder
    app.Tick(1200);
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);
    app.Tick(1400);
    get = f.http.Find("/api/v1/chats/c-1");
    CHECK(get != nullptr);
    if (!get) return;

    // 2. Abruf: fertig, Werkzeug hat geantwortet
    f.http.Respond(get->id, 200, "application/json",
                   {LiveChat(mid, "Ich hole die Wetterdaten. Heute sonnig bei 5 Grad.", true,
                             R"(,"output":[{"type":"function_call","call_id":"x1","name":"wetter"},)"
                             R"({"type":"function_call_output","call_id":"x1"}],"sources":[{"source":{"name":"wetter"}}])")});
    CHECK(!app.tool_running());
    CHECK(!app.messages().back().streaming);
    CHECK_EQ(app.messages().back().text, std::string("Ich hole die Wetterdaten. Heute sonnig bei 5 Grad."));
    CHECK_EQ(f.http.CountPath("/api/v1/chats/new"), size_t{0});           // speichert OpenWebUI selbst
    CHECK_EQ(f.http.CountPath("/api/chat/completed"), size_t{0});
    for (auto& r : f.http.reqs) CHECK(!(r.req.method == "POST" && Contains(r.req.url, "/api/v1/chats/")));
    CHECK(f.http.CountPath("/api/v1/audio/speech") >= 1);                  // vorgelesen

    // Antwortvorschläge kommen kurz danach
    app.Tick(2400);
    get = f.http.Find("/api/v1/chats/c-1");
    CHECK(get != nullptr);
    if (!get) return;
    f.http.Respond(get->id, 200, "application/json",
                   {LiveChat(mid, "Ich hole die Wetterdaten. Heute sonnig bei 5 Grad.", true,
                             R"(,"followUps":["Und morgen?","Regnet es?"])")});
    CHECK_EQ(app.follow_ups().size(), size_t{2});
    app.Tick(9000);
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);  // fertig, kein weiteres Nachsehen

    // nächste Frage hängt am selben Chat
    app.SubmitText("Und morgen?");
    chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (chat) {
        CHECK(Contains(chat->req.body, "\"chat_id\":\"c-1\""));
        CHECK(Contains(chat->req.body, ("\"parent_id\":\"" + mid + "\"").c_str()));
    }
}

static void TestNativeCancel() {
    FakePlatform f;
    AppController app(f.platform, NativeCfg());
    LoadModels(f, app);
    app.Tick(1000);
    app.SubmitText("Erzähl was Langes");
    std::string mid = app.messages().back().id;
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json",
                   {R"({"status":true,"run_ids":["r1"],"chat_id":"c-1"})"});
    f.http.Respond(f.http.Find("/api/v1/chats/c-1")->id, 200, "application/json", {LiveChat(mid, "Es war einmal", false)});
    app.Cancel();
    CHECK_EQ(f.http.CountPath("/api/v1/chats/c-1/runs/cancel"), size_t{1});
    CHECK_EQ(app.messages().back().text, std::string("Es war einmal"));
    CHECK(!app.messages().back().streaming);
    app.Tick(5000);
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);
    // weiter im selben Chat, an der abgebrochenen Antwort
    app.SubmitText("Weiter");
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat && Contains(chat->req.body, ("\"parent_id\":\"" + mid + "\"").c_str()));
}

static void TestNativeErrorAndFallback() {
    {   // Fehler von OpenWebUI im Lauf
        FakePlatform f;
        AppController app(f.platform, NativeCfg());
        LoadModels(f, app);
        app.SubmitText("Hallo");
        std::string mid = app.messages().back().id;
        f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json",
                       {R"({"status":true,"chat_id":"c-1"})"});
        f.http.Respond(f.http.Find("/api/v1/chats/c-1")->id, 200, "application/json",
                       {LiveChat(mid, "", true, R"(,"error":{"content":"Modell nicht erreichbar"})")});
        CHECK(app.error().has_value());
        CHECK(app.error() && Contains(app.error()->detail, "Modell nicht erreichbar"));
    }
    {   // ältere Instanz streamt direkt: Gerät speichert wie bisher selbst
        FakePlatform f;
        AppController app(f.platform, NativeCfg());
        LoadModels(f, app);
        app.SubmitText("Hallo");
        f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "text/event-stream", {Sse("Hi!"), kSseEnd});
        CHECK_EQ(app.messages().back().text, std::string("Hi!"));
        CHECK(!app.messages().back().streaming);
        CHECK_EQ(f.http.CountPath("/api/v1/chats/new"), size_t{1});
    }
}

static void TestSpeechToggleMidAnswer() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    CHECK(app.config().speech);
    app.SubmitText("Erzähl");
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (!chat) return;
    app.SetSpeech(false);  // noch während des Streams
    CHECK_EQ(f.storage.kv["speech"], std::string("0"));
    f.http.Respond(chat->id, 200, "text/event-stream", {Sse("Satz eins. "), Sse("Satz zwei."), kSseEnd});
    CHECK_EQ(f.http.CountPath("/api/v1/audio/speech"), size_t{0});
    CHECK(app.state() == ConvState::Idle);
    app.SetSpeech(true);
    CHECK_EQ(f.storage.kv["speech"], std::string("1"));
}

static void TestNativeEmbedGallery() {
    FakePlatform f;
    AppController app(f.platform, NativeCfg());
    LoadModels(f, app);
    app.SubmitText("Frauenkirche?");
    std::string mid = app.messages().back().id;
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json", {R"({"status":true,"chat_id":"c-1"})"});
    // 1×1-PNG (weiß) als eingebettetes Bild, dazu ein Bild per Adresse
    const char* png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAAAAAA6fptVAAAACklEQVR4nGP4DwABAQEAG7buVgAAAABJRU5ErkJggg==";
    std::string embed = std::string("<figure><img src=\\\"data:image/png;base64,") + png +
                        "\\\" alt=\\\"Frauenkirche\\\"></figure><img src=\\\"/api/v1/files/f2/content\\\" alt=\\\"Entwurf\\\">";
    f.http.Respond(f.http.Find("/api/v1/chats/c-1")->id, 200, "application/json",
                   {LiveChat(mid, "Hier ist, was Kiwix weiß.", true,
                             R"(,"output":[{"type":"function_call","call_id":"k1","name":"kiwix_suchen"},)"
                             R"({"type":"function_call_output","call_id":"k1","embeds":[")" + embed + R"("]}])")});
    const auto& imgs = app.messages().back().images;
    CHECK_EQ(imgs.size(), size_t{2});
    if (imgs.size() != 2) return;
    CHECK_EQ(imgs[0].alt, std::string("Frauenkirche"));
    const ImageSlot* s0 = app.RequestImage(imgs[0].key);
    CHECK(s0 && s0->state == ImageSlot::State::Ready && s0->img.w == 1);  // sofort dekodiert, kein Netz
    CHECK_EQ(imgs[1].key, std::string("/api/v1/files/f2/content"));
    app.RequestImage(imgs[1].key);
    CHECK(f.http.Find("/api/v1/files/f2/content") != nullptr);
    app.NewChat();
    CHECK(app.RequestImage(imgs.empty() ? "" : "embed:" + mid + ":0") != nullptr);  // Schlüssel ungültig → kein Absturz
}

static void TestMeeting() {
    FakePlatform f;
    AppController app(f.platform, NativeCfg());
    LoadModels(f, app);
    app.MeetingStart();
    CHECK(app.meeting().active);
    CHECK(f.in.recording);
    f.sys.now += 10000;
    app.Tick(f.sys.now);
    CHECK_EQ(app.meeting().segments.size(), size_t{0});
    CHECK_EQ(app.meeting().elapsed_ms, int64_t{10000});
    f.sys.now += 20000;
    app.Tick(f.sys.now);  // 30 s → erster Abschnitt
    CHECK_EQ(app.meeting().segments.size(), size_t{1});
    CHECK(f.in.recording);  // nahtlos weiter
    auto* stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    if (!stt) return;
    CHECK(Contains(stt->req.body, "meeting.wav"));
    f.http.Respond(stt->id, 200, "application/json", {R"({"text":" Hallo zusammen, wir starten. "})"});
    CHECK_EQ(app.meeting().done(), size_t{1});

    // ohne Netz: Abschnitt wartet, später nachgereicht
    app.SetLinkState({false, false, true});
    f.sys.now += 30000;
    app.Tick(f.sys.now);
    CHECK_EQ(app.meeting().segments.size(), size_t{2});
    CHECK(f.http.Find("/api/v1/audio/transcriptions") == nullptr);
    CHECK_EQ(app.meeting().waiting(), size_t{1});
    app.SetLinkState({true, false, true});
    app.Tick(f.sys.now);
    stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    if (!stt) return;
    f.http.Respond(stt->id, 500, "application/json", {R"({"detail":"busy"})"});  // kurzer Fehler: erneut
    CHECK_EQ(app.meeting().waiting(), size_t{1});
    app.Tick(f.sys.now + 1000);
    CHECK(f.http.Find("/api/v1/audio/transcriptions") == nullptr);
    f.sys.now += 6000;
    app.Tick(f.sys.now);
    stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    if (stt) f.http.Respond(stt->id, 200, "application/json", {R"({"text":"Budget ist freigegeben."})"});

    app.MeetingPause(true);
    CHECK(!f.in.recording);
    app.MeetingPause(false);
    CHECK(f.in.recording);
    f.sys.now += 5000;
    app.MeetingStop();
    CHECK(app.meeting().finished && !app.meeting().active && !f.in.recording);
    stt = f.http.Find("/api/v1/audio/transcriptions");
    CHECK(stt != nullptr);
    app.MeetingSummarize();  // wartet noch auf den letzten Abschnitt
    CHECK(f.http.Find("/api/chat/completions") == nullptr);
    // restliche Abschnitte (Pause und Ende) nacheinander beantworten
    for (int i = 0; stt && i < 5; ++i, stt = f.http.Find("/api/v1/audio/transcriptions"))
        f.http.Respond(stt->id, 200, "application/json", {R"({"text":"Danke, bis morgen."})"});
    CHECK_EQ(app.meeting().waiting(), size_t{0});
    std::string tr = app.MeetingTranscript();
    CHECK(Contains(tr, "[00:00] Hallo zusammen, wir starten."));
    CHECK(Contains(tr, "Budget ist freigegeben."));
    CHECK(Contains(tr, "Danke, bis morgen."));
    app.MeetingSummarize();
    CHECK(!app.meeting().any());
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (!chat) return;
    CHECK(Contains(chat->req.body, "Transkript eines Meetings"));
    CHECK(Contains(chat->req.body, "Budget ist freigegeben."));
    CHECK(Contains(chat->req.body, "\"parent_id\":null"));  // neuer Chat
    CHECK(Contains(app.messages()[0].text, "Zusammenfassung"));
    CHECK(!Contains(app.messages()[0].text, "Budget"));        // Anzeige kurz, Transkript nur gesendet
}

static void TestNotes() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.LoadNotes();
    auto* list = f.http.Find("/api/v1/notes/?page=1");
    CHECK(list != nullptr);
    if (!list) return;
    f.http.Respond(list->id, 200, "application/json", {R"([
        {"id":"n1","title":"Einkauf","data":{"content":{"md":"Milch, Brot"}},"is_pinned":false,"updated_at":1797000000000000000},
        {"id":"n2","title":"Ideen","data":{"content":{"md":"Garten"}},"is_pinned":true,"updated_at":1700000000000000000}])"});
    CHECK_EQ(app.notes().size(), size_t{2});
    CHECK(app.notes()[0].id == "n2");  // angepinnte zuerst
    CHECK_EQ(app.notes()[1].updated_at, int64_t{1797000000});

    // gesprochen: „Notiz: …“ wird gespeichert, nicht gefragt
    app.SubmitText("notiz: morgen Reifen wechseln");
    auto* create = f.http.Find("/api/v1/notes/create");
    CHECK(create && create->req.method == "POST");
    CHECK(f.http.Find("/api/chat/completions") == nullptr);
    if (create) {
        CHECK(Contains(create->req.body, "\"md\":\"Morgen Reifen wechseln\""));
        CHECK(Contains(create->req.body, "\"title\":\"Morgen Reifen wechseln\""));
        f.http.Respond(create->id, 200, "application/json",
                       {R"({"id":"n3","title":"Morgen Reifen wechseln","data":{"content":{"md":"Morgen Reifen wechseln"}},"updated_at":1797000001000000000})"});
    }
    CHECK_EQ(app.notes().size(), size_t{3});
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::NoteSaved)));

    // öffnen, ändern, anpinnen, löschen
    app.OpenNote("n1");
    CHECK(app.open_note() && app.open_note()->md == "Milch, Brot");  // gekürzte Fassung sofort
    auto* get = f.http.Find("/api/v1/notes/n1");
    if (get) f.http.Respond(get->id, 200, "application/json", {R"({"id":"n1","title":"Einkauf","data":{"content":{"md":"Milch, Brot, Käse"}}})"});
    CHECK(app.open_note() && app.open_note()->md == "Milch, Brot, Käse");
    app.SaveNote("n1", "Einkauf", "Milch, Brot, Käse, Eier");
    auto* upd = f.http.Find("/api/v1/notes/n1/update");
    CHECK(upd && Contains(upd->req.body, "Eier"));
    if (upd) f.http.Respond(upd->id, 200, "application/json", {R"({"id":"n1","title":"Einkauf","data":{"content":{"md":"Milch, Brot, Käse, Eier"}}})"});
    app.TogglePinNote("n1");
    auto* pin = f.http.Find("/api/v1/notes/n1/pin");
    if (pin) f.http.Respond(pin->id, 200, "application/json", {R"({"id":"n1","is_pinned":true})"});
    CHECK(app.notes()[0].pinned);
    app.DeleteNote("n3");
    auto* del = f.http.Find("/api/v1/notes/n3/delete");
    CHECK(del && del->req.method == "DELETE");
    if (del) f.http.Respond(del->id, 200, "application/json", {"true"});
    CHECK_EQ(app.notes().size(), size_t{2});

    // ohne Netz: gemerkt, beim Wiederverbinden übertragen
    app.SetLinkState({false, false, true});
    app.SaveNote("", "", "Zahnarzt anrufen");
    CHECK_EQ(app.notes_queued(), size_t{1});
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::NoteQueued)));
    app.SetLinkState({true, false, true});
    create = f.http.Find("/api/v1/notes/create");
    CHECK(create && Contains(create->req.body, "Zahnarzt"));
    if (create) f.http.Respond(create->id, 200, "application/json", {R"({"id":"n4","title":"Zahnarzt anrufen"})"});
    CHECK_EQ(app.notes_queued(), size_t{0});
    CHECK(f.http.Find("/api/v1/notes/?page=1") != nullptr);  // danach Liste frisch

    CHECK(!AppController::IsNotePrefix("Notizbuch kaufen", nullptr));
    CHECK(AppController::IsNotePrefix("Note: buy milk", nullptr));
}

static void TestInbox() {
    FakePlatform f;
    AppConfig c = NativeCfg();
    c.hub_url = "http://hub.lan:8800/";
    AppController app(f.platform, c);
    LoadModels(f, app);
    app.Tick(f.sys.NowMs());
    auto* r = f.http.Find("/api/device/inbox");
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(r->header("X-OWUI-Ink") == "1" && r->header("Authorization").empty() && r->header("X-OWUI-Key") == c.api_key);
    f.http.Respond(r->id, 200, "application/json", {R"({"rev":3,"unread":1,"quiet":false,"items":[
        {"id":"a:r1","kind":"automation","title":"Morgen-Briefing","text":"Guten Morgen","at":100,"chat_id":"chat-1","read":false},
        {"id":"c:m0","kind":"channel","title":"#familie","text":"alt","from":"Anna","at":50,"channel_id":"ch1","read":true}]})"});
    CHECK(app.inbox().size() == 2 && app.inbox_unread() == 1);
    CHECK(app.inbox()[0].id == "a:r1" && !app.inbox()[0].CanReply() && app.inbox()[1].CanReply());
    CHECK(app.TakeInboxNews().empty());  // erster Abruf: alter Stand, kein Hinweis
    // vor Ablauf der Minute keine neue Anfrage
    f.sys.now += 30000;
    app.Tick(f.sys.NowMs());
    CHECK(f.http.Find("/api/device/inbox?since=3") == nullptr);
    f.sys.now += 31000;
    app.Tick(f.sys.NowMs());
    r = f.http.Find("/api/device/inbox?since=3");
    CHECK(r != nullptr);
    if (!r) return;
    f.http.Respond(r->id, 304, "", {});
    CHECK(app.inbox().size() == 2);
    f.sys.now += 61000;
    app.Tick(f.sys.NowMs());
    r = f.http.Find("/api/device/inbox?since=3");
    if (!r) { CHECK(false); return; }
    f.http.Respond(r->id, 200, "application/json", {R"({"rev":4,"items":[
        {"id":"c:m1","kind":"channel","title":"#familie","text":"Essen um 7?","from":"Anna","at":200,"channel_id":"ch1"},
        {"id":"a:r1","kind":"automation","title":"Morgen-Briefing","text":"Guten Morgen","at":100,"chat_id":"chat-1"},
        {"id":"c:m0","kind":"channel","title":"#familie","text":"alt","at":50,"channel_id":"ch1","read":true}]})"});
    auto news = app.TakeInboxNews();
    CHECK(news.size() == 1 && news[0] == "c:m1");
    CHECK(app.TakeInboxNews().empty());
    CHECK(app.inbox_unread() == 2 && app.inbox()[0].id == "c:m1");
    // gelesen: sofort am Gerät, der Hub erfährt es
    app.MarkInboxRead("a:r1");
    CHECK(app.inbox_unread() == 1);
    auto* rd = f.http.Find("/api/device/inbox/a%3Ar1/read");
    CHECK(rd && rd->req.method == "POST");
    // Antwort im Kanal geht über den Hub
    app.ReplyInbox("a:r1", "x");  // Briefing: nur im Chat
    CHECK(f.http.Find("/reply") == nullptr);
    app.ReplyInbox("c:m1", "Ja, \"gern\"");
    auto* rp = f.http.Find("/api/device/inbox/c%3Am1/reply");
    CHECK(rp && rp->req.body == R"({"text":"Ja, \"gern\""})");
    if (rp) f.http.Respond(rp->id, 200, "application/json", {R"({"ok":true})"});
    CHECK(app.inbox_unread() == 0);
    CHECK(app.TakeNotice() == Tr(StrId::InboxReplySent));
    // Standby: nur nach Einstellung nachsehen
    app.SetInboxSchedule(true, 15);
    app.SetStandby(true);
    f.sys.now += 5 * 60000;
    app.Tick(f.sys.NowMs());
    CHECK(f.http.Find("/api/device/inbox?since=4") == nullptr);
    f.sys.now += 11 * 60000;
    app.Tick(f.sys.NowMs());
    r = f.http.Find("/api/device/inbox?since=4");
    CHECK(r != nullptr);
    if (r) f.http.Respond(r->id, 304, "", {});
    app.SetStandby(false);  // aufwachen: sofort
    app.Tick(f.sys.NowMs());
    CHECK(f.http.Find("/api/device/inbox?since=4") != nullptr);
    // ausgeschaltet: nichts mehr, Liste leer
    app.SetInboxSchedule(false, 15);
    CHECK(app.inbox().empty());
}

// Ohne Netz: Bücher, Chats, Mitteilungen und Warteschlange aus dem Offline-Speicher (auch nach Neustart)
static void TestOffline() {
    FakePlatform f;
    AppConfig c = Cfg();
    c.hub_url = "http://hub.lan:8800/";
    const HttpError kOff = HttpError::Connect;
    {
        AppController app(f.platform, c);
        LoadModels(f, app);
        app.LoadBooks();
        auto* bl = f.http.Find("/api/books");
        if (!bl) { CHECK(false); return; }
        f.http.Respond(bl->id, 200, "application/json",
                       {R"({"books":[{"id":"b1","title":"Effi","chapters":["Eins","Zwei"]},)"
                        R"({"id":"b2","title":"Stechlin","chapters":["A","B","C"]}]})"});
        app.OpenChapter("b1", 0);
        auto* ch = f.http.Find("/api/books/b1/chapter/0");
        if (!ch) { CHECK(false); return; }
        f.http.Respond(ch->id, 200, "text/markdown", {"# Eins"});
        // WLAN: das nächste Kapitel lädt im Hintergrund vor
        app.Tick(f.sys.NowMs());
        auto* pre = f.http.Find("/api/books/b1/chapter/1");
        CHECK(pre != nullptr);
        if (pre) f.http.Respond(pre->id, 200, "text/markdown", {"# Zwei"});
        CHECK_EQ(app.offline_chapters(app.books()[0]), 2);
        // ganzes Buch für offline
        app.DownloadBook("b2");
        CHECK(app.book_download().active && app.book_download().total == 3 && app.book_download().done == 0);
        for (int i = 0; i < 3; ++i) {
            app.Tick(f.sys.NowMs());
            auto* r = f.http.Find("/api/books/b2/chapter/" + std::to_string(i));
            if (!r) { CHECK(false); return; }
            f.http.Respond(r->id, 200, "text/markdown", {"Kapitel " + std::to_string(i)});
        }
        CHECK(!app.book_download().active && app.book_download().done == 3);
        CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::BookDownloaded)));

        // Chats: Liste und geöffneter Chat werden gespeichert
        app.LoadChats();
        auto* list = f.http.Find("/api/v1/chats/?page=1");
        if (!list) { CHECK(false); return; }
        f.http.Respond(list->id, 200, "application/json",
                       {R"([{"id":"c1","title":"Dresden","updated_at":1797000000},{"id":"c2","title":"Rezept","updated_at":1796000000}])"});
        if (auto* pin = f.http.Find("/api/v1/chats/pinned")) f.http.Respond(pin->id, 200, "application/json", {"[]"});
        app.OpenChat("c1");
        auto* get = f.http.Find("/api/v1/chats/c1");
        if (!get) { CHECK(false); return; }
        f.http.Respond(get->id, 200, "application/json", {R"({"id":"c1","title":"Dresden","chat":{"models":["mock-gpt"],
          "history":{"currentId":"a1","messages":{
            "u1":{"id":"u1","parentId":null,"role":"user","content":"Wo ist die Frauenkirche?"},
            "a1":{"id":"a1","parentId":"u1","role":"assistant","content":"In Dresden."}}}}})"});
        CHECK(app.chat_offline() == 0);

        // Mitteilungen
        app.Tick(f.sys.NowMs());
        auto* ib = f.http.Find("/api/device/inbox");
        if (!ib) { CHECK(false); return; }
        f.http.Respond(ib->id, 200, "application/json", {R"({"rev":3,"unread":1,"items":[
            {"id":"c:m1","kind":"channel","title":"#familie","text":"Essen um 7?","from":"Anna","at":200,"channel_id":"ch1","read":false}]})"});
        CHECK_EQ(app.inbox_unread(), 1);
    }
    // „Neustart“ ohne Netz: neuer Controller, gleicher Speicher
    f.http.reqs.clear();
    {
        AppController app(f.platform, c);
        LoadModels(f, app);
        CHECK(app.books().size() == 2 && app.books_offline() > 0);
        CHECK_EQ(app.offline_chapters(app.books()[1]), 3);
        CHECK(app.inbox().size() == 1 && app.inbox_unread() == 1 && app.inbox_offline() > 0);
        app.SetLinkState(LinkState{false, false, true});
        size_t before = f.http.reqs.size();
        app.OpenChapter("b1", 1);  // aus dem Speicher, ohne Anfrage
        CHECK(!app.chapter().loading && app.chapter().text == "# Zwei");
        CHECK_EQ(f.http.reqs.size(), before);
        app.OpenChapter("b1", 0);
        CHECK_EQ(app.chapter().text, std::string("# Eins"));
        // Bücherliste ohne Hub: gespeicherter Stand, kein Fehler
        app.LoadBooks();
        if (auto* bl = f.http.Find("/api/books")) f.http.Respond(bl->id, 0, "", {}, kOff);
        CHECK(!app.error() && app.books().size() == 2);
        CHECK(Contains(app.TakeNotice(), "Offline"));
        // Chat-Liste und Chat ohne Netz
        app.LoadChats();
        if (auto* pin = f.http.Find("/api/v1/chats/pinned")) f.http.Respond(pin->id, 0, "", {}, kOff);
        if (auto* l = f.http.Find("/api/v1/chats/?page=1")) f.http.Respond(l->id, 0, "", {}, kOff);
        CHECK(!app.error() && app.chats().size() == 2 && app.chats_offline() > 0 && !app.chats_more());
        app.OpenChat("c1");
        if (auto* g = f.http.Find("/api/v1/chats/c1")) f.http.Respond(g->id, 0, "", {}, kOff);
        CHECK(!app.error() && app.chat_id() == "c1" && app.messages().size() == 2 && app.chat_offline() > 0);
        app.OpenChat("c2");  // nie geöffnet: Fehler wie bisher
        if (auto* g = f.http.Find("/api/v1/chats/c2")) f.http.Respond(g->id, 0, "", {}, kOff);
        CHECK(app.error().has_value());
        app.DismissError();
        CHECK_EQ(app.chat_id(), std::string("c1"));
        // Frage im offline geöffneten Chat: wartet, auch über einen Neustart
        app.SubmitText("Wann gebaut?\nUnd von wem?");
        CHECK_EQ(app.queued_questions().size(), size_t(1));
        std::string chat;
        auto q = AppController::ParseQueue(f.storage.kv["q_queue"], &chat);
        CHECK(chat == "c1" && q.size() == 1 && q[0].text == "Wann gebaut?\nUnd von wem?");
        // Mitteilung offline gelesen und beantwortet
        app.MarkInboxRead("c:m1");
        CHECK_EQ(app.inbox_unread(), 0);
        CHECK(!f.storage.kv["inbox_ops"].empty());
        app.ReplyInbox("c:m1", "Ja, gern");
        CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::InboxReplyLater)));
        CHECK(f.http.Find("/reply") == nullptr);
    }
    f.http.reqs.clear();
    {
        AppController app(f.platform, c);
        LoadModels(f, app);  // Start öffnet den Chat der Warteschlange
        app.SetLinkState(LinkState{false, false, true});
        CHECK_EQ(app.inbox_unread(), 0);  // gemerkte Gelesen-Markierung gilt weiter
        auto* g = f.http.Find("/api/v1/chats/c1");
        if (!g) { CHECK(false); return; }
        f.http.Respond(g->id, 0, "", {}, kOff);
        CHECK(app.chat_id() == "c1" && app.queued_questions().size() == 1);
        CHECK(AppController::IsQueuedId(app.messages().back().id));
        // Netz wieder da: Mitteilungen nachreichen, Frage im richtigen Chat senden
        LinkState on;
        on.wifi_up = true;
        app.SetLinkState(on);
        auto* rd = f.http.Find("/api/device/inbox/c%3Am1/read");
        CHECK(rd != nullptr);
        if (rd) f.http.Respond(rd->id, 200, "application/json", {"{}"});
        auto* rp = f.http.Find("/api/device/inbox/c%3Am1/reply");
        CHECK(rp && Contains(rp->req.body, "Ja, gern"));
        if (rp) f.http.Respond(rp->id, 200, "application/json", {"{}"});
        CHECK(f.storage.kv["inbox_ops"].empty());
        auto* cq = f.http.Find("/api/chat/completions");
        CHECK(cq && Contains(cq->req.body, "Frauenkirche") && Contains(cq->req.body, "Wann gebaut?"));
        CHECK(app.queued_questions().empty() && f.storage.kv["q_queue"].empty());
    }
    // Serialisierung: Sonderzeichen überstehen
    std::string chat;
    auto q = AppController::ParseQueue(
        AppController::SerializeQueue("", {{"a\\b\tc", true}, {"zwei\nZeilen", false}}), &chat);
    CHECK(chat.empty() && q.size() == 2 && q[0].text == "a\\b\tc" && q[0].web && q[1].text == "zwei\nZeilen");
    CHECK(AppController::ParseQueue("Müll", nullptr).empty());
}

// Erinnerungen: am Gerät erkannt (ohne Modell), fällig mit Vibration, Abgleich mit dem Hub
// Hörbuch: liest kapitelweise, meldet die Stelle, geht ins nächste Kapitel, Timer stoppt
static void TestAudiobook() {
    FakePlatform f;
    AppConfig c = Cfg();
    c.hub_url = "http://hub.lan:8800/";
    AppController app(f.platform, c);
    LoadModels(f, app);
    app.LoadBooks();
    if (auto* bl = f.http.Find("/api/books"))
        f.http.Respond(bl->id, 200, "application/json",
                       {R"({"books":[{"id":"b1","title":"Effi","chapters":["Eins","Zwei"]}]})"});
    auto answer_tts = [&] {  // alle offenen Sprachanfragen der Reihe nach beantworten
        for (size_t i = 0; i < f.http.reqs.size(); ++i) {
            auto& r = f.http.reqs[i];
            if (!r.cancelled && !r.finished && Contains(r.req.url, "/audio/speech"))
                f.http.Respond(r.id, 200, "audio/mpeg", {"mp3:" + r.req.body.substr(0, 40)});
        }
    };
    CHECK(app.ReadBook("b1", 0, 1));
    CHECK(app.audiobook().active && app.audiobook().loading);
    auto* ch = f.http.Find("/api/books/b1/chapter/0");
    if (!ch) { CHECK(false); return; }
    f.http.Respond(ch->id, 200, "text/markdown", {"# Eins\n\nSatz eins. Satz zwei.\n\n```\ncode\n```\n\nAbsatz drei."});
    app.Tick(f.sys.NowMs());
    CHECK(!app.audiobook().loading && app.reading_aloud());
    for (auto& r : f.http.reqs)
        if (Contains(r.req.url, "/audio/speech")) CHECK(!Contains(r.req.body, "# Eins") && !Contains(r.req.body, "code"));
    for (int i = 0; i < 4; ++i) { answer_tts(); app.Tick(f.sys.NowMs()); }
    CHECK_EQ(f.out.played.size(), size_t{3});  // zwei Sätze aus Block 1, einer aus Block 3
    CHECK_EQ(app.audiobook().block, 1);
    f.out.FinishOne();
    f.out.FinishOne();
    app.Tick(f.sys.NowMs());
    CHECK_EQ(app.audiobook().block, 3);
    CHECK_EQ(f.storage.kv["listen:b1"], std::string("0:3"));
    // Kapitel zu Ende: nächstes
    f.out.FinishAll();
    app.Tick(f.sys.NowMs());
    CHECK(app.audiobook().chapter == 1 && app.audiobook().active);
    CHECK(f.http.Find("/api/books/b1/chapter/1") != nullptr);
    while (auto* ch2 = f.http.Find("/api/books/b1/chapter/1"))  // Vorladen und Öffnen
        f.http.Respond(ch2->id, 200, "text/markdown", {"# Zwei\n\nErster. Zweiter. Dritter. Vierter."});
    app.Tick(f.sys.NowMs());
    CHECK(app.reading_aloud());
    // Timer: 15 Minuten, danach nur noch auslaufen lassen
    app.SetBookTimer(15);
    CHECK_EQ(app.book_minutes_left(), 15);
    answer_tts();
    app.Tick(f.sys.NowMs());
    size_t before = f.http.CountPath("/api/v1/audio/speech");
    f.sys.now += 15 * 60 * 1000;
    app.Tick(f.sys.NowMs());
    CHECK(app.audiobook().stopping);
    answer_tts();
    app.Tick(f.sys.NowMs());
    CHECK_EQ(f.http.CountPath("/api/v1/audio/speech"), before);  // nichts Neues angefordert
    f.out.FinishAll();
    app.Tick(f.sys.NowMs());
    CHECK(!app.audiobook().active);
    CHECK(Contains(app.TakeNotice(), "beendet"));
    // Kapitelende-Timer: bleibt am Ende des Kapitels stehen
    CHECK(app.ReadBook("b1", 0, 0));
    app.SetBookTimer(-1);
    app.Tick(f.sys.NowMs());
    for (int i = 0; i < 4; ++i) { answer_tts(); app.Tick(f.sys.NowMs()); }
    f.out.FinishAll();
    app.Tick(f.sys.NowMs());
    CHECK(!app.audiobook().active);
    // Sprechtaste unterbricht das Hörbuch
    CHECK(app.ReadBook("b1", 0, 0));
    app.Tick(f.sys.NowMs());
    app.PttDown();
    app.Tick(f.sys.NowMs());
    CHECK(!app.audiobook().active);
    app.Cancel();
    // ohne Netz: nicht starten
    app.SetLinkState(LinkState{false, false, true});
    CHECK(!app.ReadBook("b1", 0, 0));
    CHECK(Contains(app.TakeNotice(), "Netz"));
}

static void TestAudioDiag() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    // Testton: gültiges WAV (16 kHz mono, 0,6 s) landet in der Wiedergabe
    std::string wav = AppController::ToneWav(440, 600);
    CHECK_EQ(wav.size(), size_t(44 + 9600 * 2));
    CHECK(wav.compare(0, 4, "RIFF") == 0 && wav.compare(8, 8, "WAVEfmt ") == 0 && wav.compare(36, 4, "data") == 0);
    CHECK(app.AudioTestTone());
    CHECK_EQ(f.out.played.size(), size_t(1));
    CHECK(app.audio_test().playing);
    f.out.FinishAll();
    app.Tick(f.sys.now);
    CHECK(!app.audio_test().playing);
    // Mikrofon: 3 s aufnehmen, Pegel merken, danach abspielen und Ergebnis melden
    f.in.level = 0.2f;
    f.in.seconds_x10 = 30;
    CHECK(app.AudioTestRecord());
    CHECK(f.in.recording && app.audio_test().recording);
    f.sys.now += 1000;
    app.Tick(f.sys.now);
    CHECK(app.audio_test().recording && app.audio_test().peak > 0.19f);
    f.sys.now += AppController::kAudioTestMs;
    app.Tick(f.sys.now);
    CHECK(!f.in.recording && !app.audio_test().recording && app.audio_test().done);
    CHECK_EQ(f.out.played.size(), size_t(2));  // Aufnahme wird abgespielt
    CHECK(app.audio_test().seconds > 2.9 && app.audio_test().seconds < 3.1);
    std::string n = app.TakeNotice();
    CHECK(Contains(n, "3,0 s") && Contains(n, "20 %"));
    // Ohne Ton vom Mikrofon: Hinweis
    f.out.FinishAll();
    f.in.level = 0;
    CHECK(app.AudioTestRecord());
    f.sys.now += AppController::kAudioTestMs;
    app.Tick(f.sys.now);
    CHECK_EQ(app.TakeNotice(), std::string(Tr(StrId::AudioSilent)));
    // Audio-Chip ausgefallen: kein Test, Hinweis
    f.out.FinishAll();
    f.out.status = AudioStatus::Failed;
    CHECK(!app.AudioTestTone());
    CHECK(Contains(app.TakeNotice(), Tr(StrId::AudioFailed)));
    // Rahmentasten: höchstens 10, neueste zuletzt; gehen in den Hub-Bericht
    for (int i = 0; i < 12; ++i) app.AddEdgeTouch(i, 1600 + i);
    CHECK_EQ(app.edge_touches().size(), size_t(10));
    CHECK(app.edge_touches().front().first == 2 && app.edge_touches().back().second == 1611);
    ReportStatus st;
    st.audio = "failed";
    st.edge_touches = app.edge_touches();
    st.power = "standby";
    st.power_known = true;
    st.ma = -12;
    st.mv = 3850;
    st.usage = {{PowerMode::Active, 140, 600}, {PowerMode::Standby, 4, 1800}};
    DeviceSettings ds;
    WordSuggest words;
    std::string rep = DeviceReportJson("0.37.0", ds, words, {}, &st);
    CHECK(Contains(rep, "\"audio\":\"failed\"") && Contains(rep, "\"edge_touches\":[[2,1602]") && Contains(rep, "[11,1611]]"));
    CHECK(Contains(rep, "\"power\":\"standby\",\"ma\":-12,\"mv\":3850,\"usage\":[[\"active\",140,600],[\"standby\",4,1800]]"));
    CHECK(Contains(rep, "\"deep_standby\":false"));
    app.ClearEdgeTouches();
    CHECK(app.edge_touches().empty());
}

static void TestLookup() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    size_t chats = f.http.CountPath("/api/v1/chats/new");
    app.LookupWord("Sonnenschein", "fiel heller Sonnenschein auf die Dorfstraße");
    CHECK(app.lookup().open && app.lookup().busy);
    auto* r = f.http.Find("/api/chat/completions");
    if (!r) { CHECK(false); return; }
    CHECK(Contains(r->req.body, "\"stream\":false") && Contains(r->req.body, "Sonnenschein") && Contains(r->req.body, "Dorfstraße"));
    f.http.Respond(r->id, 200, "application/json",
                   {R"({"choices":[{"message":{"content":"<think>hm</think>\nLicht der Sonne. Grundform: der Sonnenschein."}}]})"});
    CHECK(!app.lookup().busy && !app.lookup().failed);
    CHECK_EQ(app.lookup().text, std::string("Licht der Sonne. Grundform: der Sonnenschein."));
    CHECK_EQ(f.http.CountPath("/api/v1/chats/new"), chats);  // kein Chat in OpenWebUI
    // Vokabel: neue Notiz „Vokabeln“, danach dieselbe Notiz erweitern
    app.SaveVocab();
    auto* n = f.http.Find("/api/v1/notes/create");
    CHECK(n && Contains(n->req.body, "Vokabeln") && Contains(n->req.body, "**Sonnenschein**"));
    if (n) f.http.Respond(n->id, 200, "application/json", {R"({"id":"v1","title":"Vokabeln","data":{"content":{"md":"x"}}})"});
    CHECK_EQ(f.storage.kv["vocab_id"], std::string("v1"));
    CHECK(app.lookup().saved);
    app.LookupWord("mittagsstill", "die mittagsstille Dorfstraße");
    r = f.http.Find("/api/chat/completions");
    if (r) f.http.Respond(r->id, 200, "application/json", {R"({"choices":[{"message":{"content":"Ruhig wie am Mittag."}}]})"});
    app.SaveVocab();
    n = f.http.Find("/api/v1/notes/v1/update");
    CHECK(n && Contains(n->req.body, "Sonnenschein") && Contains(n->req.body, "mittagsstill"));
    app.CloseLookup();
    CHECK(!app.lookup().open);
    // ohne Netz: Hinweis, keine Anfrage
    app.SetLinkState(LinkState{false, false, true});
    size_t before = f.http.reqs.size();
    app.LookupWord("Herrenhaus", "des Herrenhauses");
    CHECK(app.lookup().open && app.lookup().offline && !app.lookup().busy);
    CHECK_EQ(f.http.reqs.size(), before);
}

static void TestReminders() {
    FakePlatform f;
    AppConfig c = Cfg();
    c.hub_url = "http://hub.lan:8800/";
    AppController app(f.platform, c);
    LoadModels(f, app);
    app.SetLinkState(LinkState{false, false, true});  // geht auch ohne Netz
    size_t before = f.http.reqs.size();
    app.SubmitText("Erinnere mich in 20 Minuten an den Tee");
    CHECK_EQ(f.http.reqs.size(), before);
    CHECK(app.reminders().items().size() == 1 && app.reminders().items()[0].text == "den Tee");
    CHECK(Contains(app.TakeNotice(), "gespeichert"));
    CHECK(!f.storage.kv["reminders"].empty());
    app.Tick(f.sys.NowMs());
    CHECK(app.due_reminder() == nullptr && f.sys.haptics == 0);
    f.sys.unix_s += 1200;
    app.Tick(f.sys.NowMs());
    CHECK(app.due_reminder() && app.due_reminder()->text == "den Tee" && f.sys.haptics == 3);
    app.Tick(f.sys.NowMs());
    CHECK_EQ(f.sys.haptics, 3);  // nur einmal
    std::string id = app.due_reminder()->id;
    app.SnoozeReminder(id, 10);
    CHECK(app.due_reminder() == nullptr);
    f.sys.unix_s += 600;
    app.Tick(f.sys.NowMs());
    CHECK(app.due_reminder() && f.sys.haptics == 6);
    // Abgleich: Hub hat eine vom Handy, das Gerät eine eigene → beide, PUT an den Hub
    LinkState on;
    on.wifi_up = true;
    app.SetLinkState(on);
    f.sys.now += 1000;
    app.Tick(f.sys.NowMs());
    auto* g = f.http.Find("/api/device/reminders");
    if (!g) { CHECK(false); return; }
    f.http.Respond(g->id, 200, "application/json",
                   {R"({"rev":2,"items":[{"id":"h1","at":)" + std::to_string(f.sys.unix_s + 3600) + R"(,"text":"vom Handy"}]})"});
    CHECK(app.reminders().items().size() == 2);
    auto* put = f.http.Find("/api/device/reminders");
    CHECK(put && put->req.method == "PUT" && Contains(put->req.body, "vom Handy") && Contains(put->req.body, "den Tee"));
    if (put) f.http.Respond(put->id, 200, "application/json", {R"({"rev":3,"items":[]})"});
    CHECK_EQ(f.storage.kv["rem_rev"], std::string("3"));
    app.DoneReminder(id);
    CHECK(app.reminders().items().size() == 1 && app.reminders().dirty());
    // „Erinnere mich an …“ ohne Zeit geht wie bisher an das Modell
    app.SubmitText("Erinnere mich an nichts");
    CHECK(f.http.Find("/api/chat/completions") != nullptr);
}

static void TestPhotoAndBooks() {
    FakePlatform f;
    AppConfig c = NativeCfg();
    c.hub_url = "http://hub.lan:8800/";
    AppController app(f.platform, c);
    LoadModels(f, app);
    // Foto: Tick fragt beim Hub nach
    app.Tick(f.sys.NowMs());
    auto* ph = f.http.Find("/api/device/photo");
    CHECK(ph && ph->req.url == "http://hub.lan:8800/api/device/photo");
    if (!ph) return;
    for (auto& h : ph->req.headers) CHECK(h.first != "Authorization");  // kein OpenWebUI-Schlüssel an den Hub
    f.http.Respond(ph->id, 200, "application/json",
                   {R"({"id":"p1","image":"data:image/jpeg;base64,AAAA","preview":"data:image/png;base64,BBBB"})"});
    CHECK(app.photo() && app.photo()->id == "p1");
    app.SubmitText("");  // nur Foto: Standardfrage
    auto* chat = f.http.Find("/api/chat/completions");
    CHECK(chat != nullptr);
    if (chat) {
        CHECK(Contains(chat->req.body, "\"image_url\":{\"url\":\"data:image/jpeg;base64,AAAA\"}"));
        CHECK(Contains(chat->req.body, "\"files\":[{\"type\":\"image\""));
        CHECK(Contains(chat->req.body, Tr(StrId::PhotoDefaultQ)));
    }
    CHECK(!app.photo());
    auto* del = f.http.Find("/api/device/photo?id=p1");
    CHECK(del && del->req.method == "DELETE");
    const UiMessage& um = app.messages()[app.messages().size() - 2];
    CHECK(um.role == "user" && um.images.size() == 1 && um.images[0].key == "data:image/png;base64,BBBB");

    // Bücher
    app.LoadBooks();
    auto* bl = f.http.Find("/api/books");
    CHECK(bl != nullptr);
    if (!bl) return;
    f.http.Respond(bl->id, 200, "application/json",
                   {R"({"books":[{"id":"b1","title":"Effi Briest","author":"Theodor Fontane","chapters":["Erstes Kapitel","Zweites Kapitel"]},{"id":"leer","chapters":[]}]})"});
    CHECK_EQ(app.books().size(), size_t{1});
    app.OpenChapter("b1", 1);
    CHECK(app.chapter().loading);
    auto* ch = f.http.Find("/api/books/b1/chapter/1");
    CHECK(ch != nullptr);
    if (ch) f.http.Respond(ch->id, 200, "text/markdown", {"# Zweites Kapitel\n\nText."});
    CHECK(!app.chapter().loading && app.chapter().text == "# Zweites Kapitel\n\nText.");
    CHECK(!app.books()[0].PageView());

    // PDF in Seitenansicht: Seitenbilder kommen vom Hub („hub:“-Adressen), nie mit dem OpenWebUI-Schlüssel
    app.LoadBooks();
    bl = f.http.Find("/api/books");
    if (bl) f.http.Respond(bl->id, 200, "application/json",
                           {R"({"books":[{"id":"p1","title":"Heft","mode":"quer","chapters":["Seiten 1–3"]}]})"});
    CHECK(app.books().size() == 1 && app.books()[0].PageView() && app.books()[0].mode == "quer");
    const ImageSlot* slot = app.RequestImage("hub:/api/books/p1/page/2?half=1");
    CHECK(slot != nullptr);
    auto* img = f.http.Find("/api/books/p1/page/2?half=1");
    CHECK(img && img->req.url == "http://hub.lan:8800/api/books/p1/page/2?half=1");
    if (img) {
        bool hub_header = false;
        for (auto& h : img->req.headers) {
            CHECK(!(h.first == "Authorization" && Contains(h.second, "sk-test")));
            hub_header |= h.first == "X-OWUI-Ink";
        }
        CHECK(hub_header);
    }
    // ohne Hub: kein Abruf, sauberer Fehler
    AppConfig nohub = NativeCfg();
    FakePlatform f2;
    AppController app2(f2.platform, nohub);
    const ImageSlot* s2 = app2.RequestImage("hub:/api/books/p1/page/1");
    app2.Tick(f2.sys.NowMs());
    CHECK(s2 != nullptr && f2.http.Find("/api/books/p1/page/1") == nullptr);
    CHECK(app2.RequestImage("hub:/api/books/p1/page/1")->state == ImageSlot::State::Failed);
}

static void TestChatSearchPinDelete() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    app.LoadChats();
    auto* pinned = f.http.Find("/api/v1/chats/pinned");
    auto* list = f.http.Find("/api/v1/chats/?page=1");
    CHECK(pinned && list);
    if (!pinned || !list) return;
    f.http.Respond(list->id, 200, "application/json",
                   {R"([{"id":"c1","title":"Dresden","updated_at":1797000000},{"id":"c2","title":"Rezept","updated_at":1796000000}])"});
    CHECK_EQ(app.chats().size(), size_t{2});
    f.http.Respond(pinned->id, 200, "application/json", {R"([{"id":"p1","title":"Einkauf","updated_at":1700000000}])"});
    CHECK_EQ(app.chats().size(), size_t{3});
    CHECK(app.chats()[0].id == "p1" && app.chats()[0].pinned);

    // anpinnen: wandert nach oben
    app.TogglePinChat("c2");
    auto* pin = f.http.Find("/api/v1/chats/c2/pin");
    CHECK(pin && pin->req.method == "POST");
    if (pin) f.http.Respond(pin->id, 200, "application/json", {R"({"id":"c2","pinned":true})"});
    CHECK(app.chats()[0].id == "c2" && app.chats()[0].pinned);
    CHECK_EQ(app.chats().size(), size_t{3});
    // lösen: zurück unter die übrigen, nach Datum
    app.TogglePinChat("p1");
    pin = f.http.Find("/api/v1/chats/p1/pin");
    if (pin) f.http.Respond(pin->id, 200, "application/json", {R"({"id":"p1","pinned":false})"});
    CHECK(app.chats().back().id == "p1" && !app.chats().back().pinned);

    // löschen, auch den offenen Chat
    app.OpenChat("c1");
    auto* get = f.http.Find("/api/v1/chats/c1");
    if (get) f.http.Respond(get->id, 200, "application/json", {R"({"id":"c1","title":"Dresden","chat":{"history":{"currentId":"a","messages":{
        "u":{"id":"u","parentId":null,"role":"user","content":"Hallo"},"a":{"id":"a","parentId":"u","role":"assistant","content":"Hi"}}}}})"});
    CHECK_EQ(app.chat_id(), std::string("c1"));
    app.DeleteChat("c1");
    auto* del = f.http.Find("/api/v1/chats/c1");
    CHECK(del && del->req.method == "DELETE");
    if (del) f.http.Respond(del->id, 200, "application/json", {"true"});
    CHECK(app.chat_id().empty() && app.messages().empty());
    for (const auto& c : app.chats()) CHECK(c.id != "c1");
    CHECK_EQ(app.chats().size(), size_t{2});
    // Fehler beim Löschen: Liste bleibt
    app.DeleteChat("c2");
    del = f.http.Find("/api/v1/chats/c2");
    if (del) f.http.Respond(del->id, 401, "application/json", {R"({"detail":"nope"})"});
    CHECK_EQ(app.chats().size(), size_t{2});
    app.DismissError();

    // Suche: eigene URL, ohne angepinnte vorneweg
    app.SearchChats("  Wetter in Köln ");
    CHECK_EQ(app.chat_query(), std::string("Wetter in Köln"));
    auto* search = f.http.Find("/api/v1/chats/search?text=Wetter%20in%20K%C3%B6ln&page=1");
    CHECK(search != nullptr);
    CHECK(app.chats().empty() && app.chats_loading());
    if (search) f.http.Respond(search->id, 200, "application/json",
                               {R"([{"id":"c9","title":"Wetter Köln","updated_at":1797000000},{"id":"c2","title":"Rezept","updated_at":1}])"});
    CHECK_EQ(app.chats().size(), size_t{2});
    CHECK(app.chats()[0].id == "c9");
    CHECK(app.chats()[1].pinned);  // c2 ist angepinnt: Markierung bleibt
    CHECK(!app.chats_more());      // weniger als eine volle Seite
    app.LoadChats(true);
    CHECK(f.http.Find("/api/v1/chats/search?text=Wetter%20in%20K%C3%B6ln&page=2") != nullptr);
    // zurück zur Liste
    app.SearchChats("");
    CHECK(app.chat_query().empty());
    CHECK(app.chats()[0].id == "c2");  // angepinnte sofort wieder oben
    CHECK(f.http.Find("/api/v1/chats/?page=1") != nullptr);
}


static std::string RelaySse(const std::string& data, const char* event = nullptr) {
    std::string s;
    if (event) s += std::string("event: ") + event + "\n";
    return s + "data: " + data + "\n\n";
}

static void TestNativeRelay() {
    FakePlatform f;
    AppConfig c = NativeCfg();
    c.hub_url = "http://hub.lan:8800";
    c.hub_auth = "Bearer hubtok";
    AppController app(f.platform, c);
    LoadModels(f, app);
    app.Tick(1000);
    app.SubmitText("Warum ist der Himmel blau?");
    std::string mid = app.messages().back().id;
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json",
                   {R"({"status":true,"run_ids":["r1"],"chat_id":"c-1"})"});
    // statt eigener Abfrage: eine Verbindung zum Hub
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);
    auto* live = f.http.Find("/api/device/live?chat=c-1&msg=" + mid);
    CHECK(live != nullptr);
    if (!live) return;
    CHECK(live->req.url.rfind("http://hub.lan:8800/", 0) == 0);
    bool key = false, auth = false;
    for (auto& h : live->req.headers) {
        key |= h.first == "X-OWUI-Key" && h.second == "sk-test";
        auth |= h.first == "Authorization" && h.second == "Bearer hubtok";
    }
    CHECK(key);
    CHECK(auth);
    // Teile kommen nacheinander, ohne dass das Gerät nachfragt
    PendingRequest r = *live;
    r.h.on_head({200, "text/event-stream"});
    r.h.on_data(RelaySse(LiveChat(mid, "Wegen der", false)));
    CHECK_EQ(app.messages().back().text, std::string("Wegen der"));
    CHECK(app.latency().first_token >= 0);
    app.Tick(5000);
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);  // keine Abfrage, solange das Relay läuft
    std::string ev = RelaySse(LiveChat(mid, "Wegen der Streuung des Lichts.", true));
    r.h.on_data(ev.substr(0, 20));  // beliebig geteilt
    r.h.on_data(ev.substr(20));
    CHECK(!app.messages().back().streaming);
    CHECK_EQ(app.messages().back().text, std::string("Wegen der Streuung des Lichts."));
    r.h.on_data(RelaySse(LiveChat(mid, "Wegen der Streuung des Lichts.", true, R"(,"followUps":["Und abends?"])")));
    CHECK_EQ(app.follow_ups().size(), size_t{1});
    r.h.on_data(RelaySse("{}", "end"));
    f.http.reqs.at(r.id - 1).finished = true;
    r.h.on_done(HttpError::None);
    app.Tick(7000);
    CHECK(f.http.Find("/api/v1/chats/c-1") == nullptr);  // alles da: kein Nachfragen

    // Relay bricht mitten in der Antwort ab: Gerät fragt selbst weiter
    app.SubmitText("Und abends?");
    mid = app.messages().back().id;
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json",
                   {R"({"status":true,"run_ids":["r2"],"chat_id":"c-1"})"});
    live = f.http.Find("/api/device/live?chat=c-1&msg=" + mid);
    CHECK(live != nullptr);
    if (!live) return;
    f.http.Respond(live->id, 200, "text/event-stream", {RelaySse(LiveChat(mid, "Abends", false))}, HttpError::None);
    CHECK_EQ(app.messages().back().text, std::string("Abends"));
    app.Tick(7100);
    auto* get = f.http.Find("/api/v1/chats/c-1");
    CHECK(get != nullptr);
    if (get) f.http.Respond(get->id, 200, "application/json", {LiveChat(mid, "Abends ist er rot.", true)});
    CHECK_EQ(app.messages().back().text, std::string("Abends ist er rot."));

    // älterer Hub ohne Relay (404): direkt abfragen und eine Weile nicht mehr versuchen
    app.Tick(30000);
    app.SubmitText("Danke");
    mid = app.messages().back().id;
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json",
                   {R"({"status":true,"run_ids":["r3"],"chat_id":"c-1"})"});
    live = f.http.Find("/api/device/live?chat=c-1&msg=" + mid);
    CHECK(live != nullptr);
    if (live) f.http.Respond(live->id, 404, "application/json", {R"({"detail":"Not Found"})"});
    app.Tick(30300);
    get = f.http.Find("/api/v1/chats/c-1");
    CHECK(get != nullptr);
    if (get) f.http.Respond(get->id, 200, "application/json", {LiveChat(mid, "Gern.", true)});
    app.Tick(60000);
    size_t before = f.http.CountPath("/api/device/live?chat=c-1&msg=" + mid);
    app.SubmitText("Noch was");
    f.http.Respond(f.http.Find("/api/chat/completions")->id, 200, "application/json",
                   {R"({"status":true,"run_ids":["r4"],"chat_id":"c-1"})"});
    size_t lives = 0;
    for (auto& q : f.http.reqs) lives += Contains(q.req.url, "/api/device/live");
    CHECK_EQ(lives, size_t{3});  // kein vierter Versuch
    CHECK(f.http.Find("/api/v1/chats/c-1") != nullptr);
    (void)before;
}


static void TestDefaultModel() {
    FakePlatform f;
    {
        AppController app(f.platform, NativeCfg());
        LoadModels(f, app);
        CHECK_EQ(app.config().model, std::string("ink-assistant"));  // Assistenten zuerst
        app.SelectModel("mock-gpt");
        CHECK_EQ(f.storage.kv["model"], std::string("mock-gpt"));
    }
    {   // Neustart: Wahl bleibt
        AppController app(f.platform, NativeCfg());
        LoadModels(f, app);
        CHECK_EQ(app.config().model, std::string("mock-gpt"));
        // Standard aus dem Hub, noch kein Gespräch: gilt sofort
        app.SetDefaultModel("ink-assistant");
        CHECK_EQ(app.config().model, std::string("ink-assistant"));
        // während eines Gesprächs: erst beim nächsten neuen Chat
        app.SelectModel("mock-gpt");
        app.SubmitText("Hallo");
        app.SetDefaultModel("ink-assistant");
        CHECK_EQ(app.config().model, std::string("mock-gpt"));
        app.NewChat();
        CHECK_EQ(app.config().model, std::string("ink-assistant"));
        // eigene Wahl am Gerät geht vor einem noch offenen Standard
        app.SubmitText("Hallo");
        app.SetDefaultModel("mock-gpt");
        app.SelectModel("ink-assistant");
        app.NewChat();
        CHECK_EQ(app.config().model, std::string("ink-assistant"));
    }
    {   // gespeichertes Modell gibt es nicht mehr: erster Assistent
        f.storage.kv["model"] = "geloescht";
        AppController app(f.platform, NativeCfg());
        LoadModels(f, app);
        CHECK_EQ(app.config().model, std::string("ink-assistant"));
    }
}

static void TestHandsFree() {
    FakePlatform f;
    AppController app(f.platform, Cfg());
    LoadModels(f, app);
    // Sprache, dann Pause → Frage geht von selbst los
    f.in.level = 0.0f;
    app.HandsFree();
    CHECK(app.state() == ConvState::Listening);
    CHECK(app.hands_free());
    f.sys.now += 500; app.Tick(f.sys.now);
    f.in.level = 0.2f;
    f.sys.now += 1500; app.Tick(f.sys.now);
    CHECK(app.state() == ConvState::Listening);
    f.in.level = 0.005f;
    f.sys.now += 500; app.Tick(f.sys.now);
    CHECK(app.state() == ConvState::Listening);  // kurze Pause zwischen Wörtern
    f.sys.now += 500; app.Tick(f.sys.now);
    CHECK(app.state() == ConvState::Transcribing);
    CHECK(!app.hands_free());
    CHECK(f.http.Find("/api/v1/audio/transcriptions") != nullptr);

    // niemand spricht → leise abbrechen
    FakePlatform g;
    AppController b(g.platform, Cfg());
    LoadModels(g, b);
    g.in.level = 0.0f;
    b.HandsFree();
    g.sys.now += 6100; b.Tick(g.sys.now);
    CHECK(b.state() == ConvState::Idle);
    CHECK(!g.in.recording);

    // ohne Pegelmessung: feste Länge
    FakePlatform h;
    AppController c(h.platform, Cfg());
    LoadModels(h, c);
    c.HandsFree();
    h.sys.now += 6100; c.Tick(h.sys.now);
    CHECK(c.state() == ConvState::Transcribing);
}

int main() {
    TestHandsFree();
    TestChatSearchPinDelete();
    TestNotes();
    TestPhotoAndBooks();
    TestOffline();
    TestReminders();
    TestLookup();
    TestAudiobook();
    TestAudioDiag();
    TestInbox();
    TestDictation();
    TestModelsAndHeaders();
    TestHtmlInsteadOfApi();
    TestTextTurnWithSpeech();
    TestBargeIn();
    TestSttTailAndLanguage();
    TestShortPressAndEmptyTranscript();
    TestErrors();
    TestTtsMissingKeepsText();
    TestNoSpeechAndNetwork();
    TestNewChatAndModelSwitch();
    TestMultipart();
    TestToolsHiddenAndSent();
    TestHistoryOpenAndContinue();
    TestChatRefresh();
    TestChatBranches();
    TestLateSaveAfterNewChat();
    TestQuickActions();
    TestNativeTurn();
    TestSpeechToggleMidAnswer();
    TestMeeting();
    TestNativeEmbedGallery();
    TestNativeCancel();
    TestNativeRelay();
    TestDefaultModel();
    TestNativeErrorAndFallback();
    TEST_MAIN_END();
}
