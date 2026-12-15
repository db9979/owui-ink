// Tests für das OpenWebUI-Protokoll. Die JSON-Beispiele sind gekürzte Mitschnitte von OpenWebUI 0.14.0.
#include "owui/owui_protocol.h"

#include "check.h"

using namespace owui;

static bool Contains(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

static void TestBuildChatRequest() {
    ChatRequestOptions o;
    o.model = "ink-assistant";
    o.messages = {{"user", "Wie wird das \"Wetter\"?\n"}};
    std::string b = BuildChatRequest(o);
    CHECK(Contains(b, "\"model\":\"ink-assistant\""));
    CHECK(Contains(b, "\"stream\":true"));
    CHECK(Contains(b, "\\\"Wetter\\\"?\\n"));  // korrekt escaped
    CHECK(Contains(b, "\"function_calling\":\"legacy\""));  // immer: sonst keine Werkzeuge/Wissen per API
    CHECK(!Contains(b, "tool_ids"));
    CHECK(!Contains(b, "\"system\""));
    o.tool_ids = {"kiwix_suchen", "server:mcp:wetter"};
    CHECK(Contains(BuildChatRequest(o), "\"tool_ids\":[\"kiwix_suchen\",\"server:mcp:wetter\"]"));
    o.tool_ids.clear();

    o.web_search = true;
    o.voice_optimized = true;
    b = BuildChatRequest(o);
    CHECK(Contains(b, "\"features\":{\"web_search\":true}"));
    CHECK(Contains(b, "\"function_calling\":\"legacy\""));
    CHECK(Contains(b, "{\"role\":\"system\",\"content\":\"Antworte knapp"));
    // Systemhinweis steht vor der Nutzerfrage
    CHECK(b.find("\"system\"") < b.find("\"user\""));
    o.language = "en";
    CHECK(Contains(BuildChatRequest(o), "Answer concisely"));
}

static void TestStreamDecoder() {
    ChatStreamDecoder d;
    std::string text, finish, err;
    std::vector<Source> sources;
    int done_calls = 0;
    d.on_delta = [&](std::string_view s) { text += s; };
    d.on_sources = [&](const std::vector<Source>& s) { sources = s; };
    d.on_done = [&](std::string_view f) { finish = f; ++done_calls; };
    d.on_error = [&](std::string_view e) { err = e; };

    CHECK(d.HandleData(R"({"sources":[{"source":{"docs":[],"name":"wetter berlin","type":"web_search","urls":["https://example.org/wetter","https://example.org/news"]},"document":["Heute sonnig, 12 Grad.","Nachrichten des Tages."],"metadata":[{"source":"https://example.org/wetter","title":"Wetter Berlin","link":"https://example.org/wetter"},{"source":"https://example.org/news","title":"News","link":"https://example.org/news"}],"citation_ids":[1,2]}]})"));
    CHECK_EQ(sources.size(), size_t{2});
    if (sources.size() == 2) {
        CHECK_EQ(sources[0].title, std::string("Wetter Berlin"));
        CHECK_EQ(sources[1].url, std::string("https://example.org/news"));
    }
    CHECK(d.HandleData(R"({"id": "chatcmpl-mock", "object": "chat.completion.chunk", "choices": [{"index": 0, "delta": {"role": "assistant", "content": "**Hallo!** D"}, "finish_reason": null}]})"));
    CHECK(d.HandleData(R"({"choices": [{"index": 0, "delta": {"content": "as ist äöü"}, "finish_reason": null}]})"));
    CHECK(d.HandleData(R"({"choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}], "usage": {"total_tokens": 30}})"));
    CHECK(d.HandleData("[DONE]"));
    CHECK_EQ(text, std::string("**Hallo!** Das ist äöü"));
    CHECK_EQ(finish, std::string("stop"));
    CHECK_EQ(done_calls, 1);  // finish_reason + [DONE] melden nur einmal
    CHECK(d.done());
    CHECK(err.empty());

    CHECK(!d.HandleData("{kaputt"));

    ChatStreamDecoder e;
    e.on_error = [&](std::string_view m) { err = m; };
    CHECK(e.HandleData(R"({"error": {"message": "Model not found"}})"));
    CHECK_EQ(err, std::string("Model not found"));
    CHECK(e.done());
    CHECK(e.HandleData(R"({"error": "Rate limit"})"));
    CHECK_EQ(err, std::string("Rate limit"));

    // Quelle ohne metadata
    ChatStreamDecoder f;
    f.on_sources = [&](const std::vector<Source>& s) { sources = s; };
    f.HandleData(R"({"sources":[{"source":{"name":"Handbuch.pdf"}}]})");
    CHECK_EQ(sources.size(), size_t{1});
    if (!sources.empty()) CHECK_EQ(sources[0].title, std::string("Handbuch.pdf"));
}

static void TestCompletionAndTranscription() {
    auto t = ParseCompletionText(R"({"id":"x","choices":[{"index":0,"message":{"role":"assistant","content":"Ende."},"finish_reason":"stop"}]})");
    CHECK(t.has_value());
    if (t) CHECK_EQ(*t, std::string("Ende."));
    std::string err;
    CHECK(!ParseCompletionText(R"({"detail":"401 Unauthorized"})", &err));
    CHECK_EQ(err, std::string("401 Unauthorized"));
    CHECK(!ParseCompletionText("<!doctype html><html>", &err));

    auto tr = ParseTranscription(R"({"text":"Wie spät ist es?"})");
    CHECK(tr.has_value());
    if (tr) CHECK_EQ(*tr, std::string("Wie spät ist es?"));
    CHECK(!ParseTranscription(R"({"detail":"Not found"})"));
}

static void TestModels() {
    auto m = ParseModels(R"({"data":[
      {"id":"mock-gpt","name":"mock-gpt","owned_by":"openai","info":null},
      {"id":"ink-assistant","name":"Ink Assistant","owned_by":"openai","preset":true,
       "info":{"base_model_id":"mock-gpt","meta":{"description":"Sprachassistent","voice":{"voice":"nova"}},"params":{}}},
      {"id":"arena-model","name":"Arena","owned_by":"arena"},
      {"id":"Alpha","name":"alpha","owned_by":"ollama"},
      {"name":"ohne id"}]})");
    CHECK_EQ(m.size(), size_t{3});
    if (m.size() == 3) {
        CHECK_EQ(m[0].id, std::string("ink-assistant"));
        CHECK(m[0].is_assistant);
        CHECK_EQ(m[0].voice, std::string("nova"));
        CHECK_EQ(m[0].description, std::string("Sprachassistent"));
        CHECK_EQ(m[1].name, std::string("alpha"));  // Groß-/Kleinschreibung egal
        CHECK_EQ(m[2].id, std::string("mock-gpt"));
        CHECK(!m[2].is_assistant);
    }
    CHECK(ParseModels("<html>").empty());
}

static void TestFollowUps() {
    auto f = ParseFollowUps(R"({"choices":[{"message":{"content":"```json\n{\"follow_ups\":[\"Und morgen?\",\"Wie warm wird es?\",\"Regnet es?\",\"Vierter\"]}\n```"}}]})");
    CHECK_EQ(f.size(), size_t{3});
    if (!f.empty()) CHECK_EQ(f[0], std::string("Und morgen?"));
    CHECK(ParseFollowUps(R"({"choices":[{"message":{"content":"keine Vorschläge"}}]})").empty());
    std::string body = BuildFollowUpRequest("ink-assistant", {{"user", "a"}, {"assistant", "b"}});
    CHECK(Contains(body, "\"model\":\"ink-assistant\""));
    CHECK(Contains(body, "{\"role\":\"assistant\",\"content\":\"b\"}"));
}

static void TestChatSave() {
    std::vector<ChatTurn> turns = {
        {"u1", "Erste Frage", "a1", "Erste Antwort", 1797164500},
        {"u2", "Zweite", "a2", "Antwort 2", 1797164600},
    };
    std::string b = BuildChatSave("Wetter", "ink-assistant", turns);
    CHECK(Contains(b, "\"title\":\"Wetter\""));
    CHECK(Contains(b, "\"models\":[\"ink-assistant\"]"));
    CHECK(Contains(b, "\"currentId\":\"a2\""));
    CHECK(Contains(b, "\"u1\":{\"id\":\"u1\",\"parentId\":null,\"childrenIds\":[\"a1\"]"));
    CHECK(Contains(b, "\"a1\":{\"id\":\"a1\",\"parentId\":\"u1\",\"childrenIds\":[\"u2\"]"));
    CHECK(Contains(b, "\"u2\":{\"id\":\"u2\",\"parentId\":\"a1\""));
    CHECK(Contains(b, "\"a2\":{\"id\":\"a2\",\"parentId\":\"u2\",\"childrenIds\":[]"));
    CHECK(Contains(BuildChatSave("leer", "m", {}), "\"currentId\":null"));

    auto id = ParseChatId(R"({"id":"32c2d481-1eca-48d7-beb3-abb55a47e693","title":"Test"})");
    CHECK(id.has_value());
    CHECK(!ParseChatId("null"));
}

static void TestContentType() {
    CHECK(IsJsonContentType("application/json"));
    CHECK(IsJsonContentType("Application/JSON; charset=utf-8"));
    CHECK(!IsJsonContentType("text/html; charset=utf-8"));
    CHECK(!IsJsonContentType(""));
}

static void TestToolIdsAndHistory() {
    auto models = ParseModels(R"({"data":[{"id":"a","name":"Agent","preset":true,
        "info":{"base_model_id":"x","meta":{"toolIds":["kiwix_suchen","server:mcp:wetter"]}}}]})");
    CHECK_EQ(models.size(), size_t{1});
    if (!models.empty()) CHECK_EQ(models[0].tool_ids.size(), size_t{2});

    auto list = ParseChatList(R"([{"id":"c1","title":"Dresden","updated_at":1765630000,"created_at":1},
                                  {"id":"c2","title":"Wetter","updated_at":1765620000,"created_at":1}])");
    CHECK_EQ(list.size(), size_t{2});
    if (list.size() == 2) {
        CHECK_EQ(list[0].title, std::string("Dresden"));
        CHECK_EQ(list[1].updated_at, int64_t{1765620000});
    }

    // Verlauf mit zwei Zweigen: currentId bestimmt, welcher gezeigt wird
    auto chat = ParseChat(R"({"id":"c1","title":"Dresden","chat":{"models":["agent"],"history":{"currentId":"a2","messages":{
        "u1":{"id":"u1","parentId":null,"role":"user","content":"dresden"},
        "a1":{"id":"a1","parentId":"u1","role":"assistant","content":"<details type=\"tool_calls\">x</details>Die Frauenkirche."},
        "u2":{"id":"u2","parentId":"a1","role":"user","content":"innen?"},
        "a2":{"id":"a2","parentId":"u2","role":"assistant","content":"Barock."},
        "a2b":{"id":"a2b","parentId":"u2","role":"assistant","content":"anderer Zweig"}}}}})");
    CHECK(chat.has_value());
    if (chat) {
        CHECK_EQ(chat->model, std::string("agent"));
        CHECK_EQ(chat->path.size(), size_t{4});
        if (chat->path.size() == 4) {
            CHECK_EQ(chat->path[0].id, std::string("u1"));
            CHECK_EQ(chat->path[3].content, std::string("Barock."));
        }
    }

    // Weiterführen: nur die neuen Nachrichten, verknüpft mit dem letzten des Zweigs, ohne Titel/Liste
    std::string ext = BuildChatExtend("a2", "agent", {{"u3", "und heute?", "a3", "Offen bis 18 Uhr.", 5}});
    CHECK(Contains(ext, "\"parentId\":\"a2\""));
    CHECK(Contains(ext, "\"currentId\":\"a3\""));
    CHECK(!Contains(ext, "\"title\""));
    CHECK(!Contains(ext, "\"u1\""));
}


static void TestNative() {
    NativeTurn t;
    t.model = "agent"; t.user_id = "u1"; t.assistant_id = "a1"; t.session_id = "owui-ink-x";
    t.content = "Wetter?"; t.tool_ids = {"wetter"}; t.features = {"web_search"}; t.timestamp = 1797164500;
    std::string b = BuildNativeChatRequest(t);
    CHECK(b.find("\"parent_id\":null") != std::string::npos);
    CHECK(b.find("\"chat_id\"") == std::string::npos);
    CHECK(b.find("\"session_id\":\"owui-ink-x\"") != std::string::npos);
    CHECK(b.find("\"id\":\"a1\"") != std::string::npos);
    CHECK(b.find("legacy") == std::string::npos);
    t.chat_id = "c1"; t.parent_id = "a0";
    b = BuildNativeChatRequest(t);
    CHECK(b.find("\"chat_id\":\"c1\"") != std::string::npos && b.find("\"parent_id\":\"a0\"") != std::string::npos);

    CHECK_EQ(ParseNativeStart(R"({"status":true,"run_ids":["r"],"chat_id":"c9"})").value_or(""), std::string("c9"));
    CHECK(!ParseNativeStart("null").has_value());
    CHECK(!ParseNativeStart(R"({"status":false,"chat_id":"c9"})").has_value());

    const char* chat = R"({"title":"Wetter","chat":{"history":{"messages":{"a1":{"content":"Moment","done":false,
      "output":[{"type":"function_call","call_id":"k1","name":"wetter"},
                {"type":"function_call","call_id":"k2","name":"kiwix","status":"failed"}]}}}}})";
    LiveMessage lm = ParseLiveMessage(chat, "a1");
    CHECK(lm.found && !lm.done);
    CHECK_EQ(lm.tool_running, std::string("wetter"));
    CHECK_EQ(lm.title, std::string("Wetter"));
    CHECK(!ParseLiveMessage(chat, "zz").found);
    lm = ParseLiveMessage(R"({"chat":{"history":{"messages":{"a1":{"content":"Fertig","done":true,
      "output":[{"type":"function_call","call_id":"k1","name":"wetter"}],
      "followUps":["a","b","c","d"],"error":{"content":"x"}}}}}})", "a1");
    CHECK(lm.done && lm.tool_running.empty());
    CHECK_EQ(lm.follow_ups.size(), size_t{3});
    CHECK_EQ(lm.error, std::string("x"));
}

static void TestEmbedImages() {
    const char* html = R"(<style>img{width:100%}</style><div class="g"><figure><img src="data:image/png;base64,AAAA" alt="Frauenkirche Dresden"><figcaption>x</figcaption></figure>)"
                       R"(<figure><IMG class='a' alt='Entwurf von George B&auml;hr &amp; Co' src='/api/v1/files/f1/content'></figure>)"
                       R"x(<img src="javascript:alert(1)"><img id="zi" alt=""><img src="#x"></div>)x";
    auto imgs = ExtractHtmlImages(html);
    CHECK_EQ(imgs.size(), size_t{2});
    if (imgs.size() == 2) {
        CHECK_EQ(imgs[0].src, std::string("data:image/png;base64,AAAA"));
        CHECK_EQ(imgs[0].alt, std::string("Frauenkirche Dresden"));
        CHECK_EQ(imgs[1].src, std::string("/api/v1/files/f1/content"));
        CHECK_EQ(imgs[1].alt, std::string("Entwurf von George B&auml;hr & Co"));
    }
    // nativer Weg: embeds am Werkzeugergebnis; Ereignisweg: embeds an der Nachricht (doppelt → einmal)
    std::string chat = R"({"chat":{"history":{"messages":{"a1":{"content":"Text","done":true,
      "embeds":["<img src=\"https://x.org/a.jpg\" alt=\"A\">"],
      "output":[{"type":"function_call_output","call_id":"k","embeds":["<img src=\"https://x.org/a.jpg\" alt=\"A\"><img src=\"https://x.org/b.jpg\" alt=\"B\">"]}]}}}}})";
    LiveMessage lm = ParseLiveMessage(chat, "a1");
    CHECK_EQ(lm.embed_images.size(), size_t{2});
    auto loaded = ParseChat(R"({"id":"c","chat":{"history":{"currentId":"a1","messages":{"a1":{"role":"assistant","content":"T",)"
                            R"("embeds":["<img src=\"https://x.org/a.jpg\" alt=\"A\">"]}}}}})");
    CHECK(loaded && loaded->path.size() == 1 && loaded->path[0].embed_images.size() == 1);
}

static void TestStatusHistory() {
    // eigene Werkzeug-Meldung (deutsch) – letzte sichtbare zählt
    LiveMessage lm = ParseLiveMessage(R"({"chat":{"history":{"messages":{"a1":{"content":"","statusHistory":[
        {"description":"Kiwix: suche „Dresden“ …","done":false},
        {"description":"intern","done":false,"hidden":true}]}}}}})", "a1");
    CHECK_EQ(lm.status, std::string("Kiwix: suche „Dresden“ …"));
    CHECK(!lm.status_done);
    // Websuche von OpenWebUI: {{count}} ersetzen, Abfragen ohne description
    lm = ParseLiveMessage(R"({"chat":{"history":{"messages":{"a1":{"statusHistory":[
        {"action":"web_search","description":"Searching the web","done":false},
        {"action":"web_search","description":"Searched {{count}} sites","urls":["a","b","c"],"done":true}]}}}}})", "a1");
    CHECK_EQ(lm.status, std::string("Searched 3 sites"));
    CHECK(lm.status_done);
    CHECK_EQ(LocalizeStatus(lm.status, true), std::string("3 Seiten durchsucht"));
    CHECK_EQ(LocalizeStatus(lm.status, false), std::string("Searched 3 sites"));
    lm = ParseLiveMessage(R"({"chat":{"history":{"messages":{"a1":{"statusHistory":[
        {"action":"web_search_queries_generated","queries":["wetter dresden","regen"],"done":false}]}}}}})", "a1");
    CHECK_EQ(LocalizeStatus(lm.status, true), std::string("Suche \"wetter dresden\", \"regen\""));
    CHECK_EQ(LocalizeStatus("Searching the web", true), std::string("Durchsuche das Web …"));
    CHECK_EQ(LocalizeStatus("Wetter für Dresden geladen", true), std::string("Wetter für Dresden geladen"));
    // ohne Status
    lm = ParseLiveMessage(R"({"chat":{"history":{"messages":{"a1":{"content":"x"}}}}})", "a1");
    CHECK(lm.status.empty());
}

static void TestNotesProtocol() {
    auto l = ParseNoteList(R"({"items":[{"id":"a","title":"T","data":{"content":{"md":"x"}},"updated_at":1765630000123}],"total":1})");
    CHECK_EQ(l.size(), size_t{1});
    CHECK_EQ(l[0].updated_at, int64_t{1765630000});
    CHECK(ParseNoteList("<html>").empty());
    auto body = BuildNoteSave("Titel", "Zeile <1>\nZeile 2");
    CHECK(body.find("<p>Zeile &lt;1&gt;</p><p>Zeile 2</p>") != std::string::npos);
    CHECK(body.find("\"md\":\"Zeile <1>\\nZeile 2\"") != std::string::npos);
    CHECK_EQ(NoteTitleFrom("\n# Einkauf\n- Milch"), std::string("Einkauf"));
    std::string longt = NoteTitleFrom("Ein sehr langer erster Satz der Notiz, der weit über sechzig Zeichen hinausgeht und abgeschnitten wird");
    CHECK(longt.size() <= 64 && longt.find("…") != std::string::npos);
    auto rt = ParseNoteList(SerializeNotes(l));
    CHECK(rt.size() == 1 && rt[0].md == "x" && rt[0].id == "a");
}

static void TestLibraryFolders() {
    auto json = R"({"books":[
      {"id":"a","title":"Effi","folder":"Romane/Krimis","chapters":["1"]},
      {"id":"b","title":"Skript","folder":"Uni","chapters":["1","2"]},
      {"id":"c","title":"Lose","chapters":["1"]},
      {"id":"d","title":"Faust","folder":"Romane","chapters":["1"]}],
      "folders":["Romane","Romane/Krimis","leer","Uni"]})";
    auto books = ParseBookList(json);
    auto folders = ParseBookFolders(json);
    CHECK_EQ(books[0].folder, std::string("Romane/Krimis"));
    CHECK_EQ(folders.size(), size_t{4});
    auto top = ListLibrary(books, folders, "");
    CHECK_EQ(top.folders.size(), size_t{2});  // „leer“ ohne Buch fehlt
    CHECK_EQ(top.folders[0].name, std::string("Romane"));
    CHECK_EQ(top.folders[0].books, 2);         // Faust + Effi (tiefer)
    CHECK_EQ(top.folders[1].path, std::string("Uni"));
    CHECK_EQ(top.books.size(), size_t{1});
    CHECK_EQ(books[top.books[0]].id, std::string("c"));
    auto rom = ListLibrary(books, folders, "Romane");
    CHECK_EQ(rom.folders.size(), size_t{1});
    CHECK_EQ(rom.folders[0].name, std::string("Krimis"));
    CHECK_EQ(rom.folders[0].path, std::string("Romane/Krimis"));
    CHECK_EQ(rom.books.size(), size_t{1});
    CHECK_EQ(books[rom.books[0]].id, std::string("d"));
    CHECK(ListLibrary(books, folders, "Romane/Krimis").folders.empty());
    CHECK_EQ(ParentFolder("Romane/Krimis"), std::string("Romane"));
    CHECK_EQ(ParentFolder("Romane"), std::string(""));
    // alter Hub ohne Ordner: alles oben
    auto old = ParseBookList(R"({"books":[{"id":"x","chapters":["1"]}]})");
    CHECK(ListLibrary(old, {}, "").folders.empty() && ListLibrary(old, {}, "").books.size() == 1);
}

// Foto in der Frage: als Bild führen, nie als Base64-Text (files[] und Markdown im Text)
static void TestChatUserPhoto() {
    auto c = ParseChat(R"J({"id":"c","title":"Foto","chat":{"history":{"currentId":"a","messages":{
      "u":{"id":"u","parentId":null,"role":"user","content":"Was siehst du?\n\n![](data:image/jpeg;base64,/9j/AAAA)",
           "files":[{"type":"image","url":"data:image/jpeg;base64,/9j/AAAA"},{"type":"file","url":"/x.pdf"}]},
      "a":{"id":"a","parentId":"u","role":"assistant","content":"Ein Baum.","files":[{"type":"image","url":"/api/v1/files/1/content"}]}}}}})J");
    CHECK(c.has_value());
    if (!c || c->path.size() != 2) { CHECK(false); return; }
    CHECK_EQ(c->path[0].content, std::string("Was siehst du?"));
    CHECK_EQ(c->path[0].embed_images.size(), size_t{1});
    CHECK(c->path[0].embed_images[0].src.rfind("data:image/jpeg", 0) == 0);
    CHECK(Contains(c->path[1].content, "![](/api/v1/files/1/content)"));  // Antwortbilder bleiben im Text
}

int main() {
    TestChatUserPhoto();
    TestLibraryFolders();
    TestNotesProtocol();
    TestStatusHistory();
    TestEmbedImages();
    TestNative();
    TestToolIdsAndHistory();
    TestBuildChatRequest();
    TestStreamDecoder();
    TestCompletionAndTranscription();
    TestModels();
    TestFollowUps();
    TestChatSave();
    TestContentType();
    TEST_MAIN_END();
}
