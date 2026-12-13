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
    CHECK(!Contains(b, "function_calling"));
    CHECK(!Contains(b, "\"system\""));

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

int main() {
    TestBuildChatRequest();
    TestStreamDecoder();
    TestCompletionAndTranscription();
    TestModels();
    TestFollowUps();
    TestChatSave();
    TestContentType();
    TEST_MAIN_END();
}
