// SPDX-License-Identifier: MIT
#include "owui/owui_protocol.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>

#include "cJSON.h"

namespace owui {
namespace {

struct JsonDeleter {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

Json Parse(std::string_view s) { return Json(cJSON_ParseWithLength(s.data(), s.size())); }

std::string Print(cJSON* j) {
    char* p = cJSON_PrintUnformatted(j);
    std::string r = p ? p : "";
    cJSON_free(p);
    return r;
}

std::string Str(const cJSON* obj, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

const cJSON* Path(const cJSON* j, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        if (!j) return nullptr;
        j = cJSON_GetObjectItemCaseSensitive(j, k);
    }
    return j;
}

cJSON* MessagesArray(const std::vector<ChatMessage>& msgs) {
    cJSON* arr = cJSON_CreateArray();
    for (const auto& m : msgs) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "role", m.role.c_str());
        cJSON_AddStringToObject(o, "content", m.content.c_str());
        cJSON_AddItemToArray(arr, o);
    }
    return arr;
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

}  // namespace

std::string BuildChatRequest(const ChatRequestOptions& opt) {
    Json root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "model", opt.model.c_str());
    cJSON_AddBoolToObject(root.get(), "stream", opt.stream);
    std::vector<ChatMessage> msgs;
    if (opt.voice_optimized) {
        msgs.push_back({"system", opt.language.rfind("de", 0) == 0
            ? "Antworte knapp und gut vorlesbar: kurze Sätze, keine Tabellen, Listen nur wenn nötig. "
              "Die Antwort wird auf einem kleinen E-Ink-Display angezeigt und vorgelesen."
            : "Answer concisely and in a way that reads well aloud: short sentences, no tables, lists only "
              "when needed. The answer is shown on a small e-ink display and spoken."});
    }
    msgs.insert(msgs.end(), opt.messages.begin(), opt.messages.end());
    cJSON_AddItemToObject(root.get(), "messages", MessagesArray(msgs));
    if (opt.web_search) {
        cJSON* features = cJSON_AddObjectToObject(root.get(), "features");
        cJSON_AddBoolToObject(features, "web_search", true);
    }
    if (!opt.tool_ids.empty()) {
        cJSON* ids = cJSON_AddArrayToObject(root.get(), "tool_ids");
        for (const auto& t : opt.tool_ids) cJSON_AddItemToArray(ids, cJSON_CreateString(t.c_str()));
    }
    // Ohne Socket-Verbindung führt OpenWebUI Werkzeuge, Websuche und Wissen nur im „legacy“-Modus aus
    // (native Werkzeugaufrufe laufen dort nur für die Weboberfläche). Daher immer legacy.
    cJSON* params = cJSON_AddObjectToObject(root.get(), "params");
    cJSON_AddStringToObject(params, "function_calling", "legacy");
    return Print(root.get());
}

std::string BuildSpeechRequest(std::string_view text, std::string_view voice) {
    Json root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "input", std::string(text).c_str());
    if (!voice.empty()) cJSON_AddStringToObject(root.get(), "voice", std::string(voice).c_str());
    return Print(root.get());
}

std::string BuildFollowUpRequest(std::string_view model, const std::vector<ChatMessage>& messages) {
    Json root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "model", std::string(model).c_str());
    cJSON_AddItemToObject(root.get(), "messages", MessagesArray(messages));
    return Print(root.get());
}

namespace {
std::vector<Source> ParseSources(const cJSON* src) {
        std::vector<Source> out;
        const cJSON* s;
        cJSON_ArrayForEach(s, src) {
            // OpenWebUI 0.14: {source:{name,urls,docs}, document:[…], metadata:[{source,title,link}], citation_ids}
            // Die Zitatnummern [n] zählen über alle metadata-Einträge in Reihenfolge.
            const cJSON* metas = cJSON_GetObjectItemCaseSensitive(s, "metadata");
            const cJSON* meta;
            size_t before = out.size();
            cJSON_ArrayForEach(meta, metas) {
                Source item;
                item.url = Str(meta, "link");
                if (item.url.empty()) item.url = Str(meta, "source");
                item.title = Str(meta, "title");
                if (item.title.empty()) item.title = Str(meta, "name");
                if (item.title.empty()) item.title = item.url;
                out.push_back(std::move(item));
            }
            if (out.size() == before) {  // ohne metadata: Quelle als Ganzes
                const cJSON* so = cJSON_GetObjectItemCaseSensitive(s, "source");
                Source item;
                item.url = Str(so, "url");
                if (item.url.empty()) {
                    const cJSON* u = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(so, "urls"), 0);
                    if (cJSON_IsString(u)) item.url = u->valuestring;
                }
                item.title = Str(so, "name");
                if (item.title.empty()) item.title = item.url;
                if (!item.title.empty()) out.push_back(std::move(item));
            }
        }
        return out;
}
}  // namespace

bool ChatStreamDecoder::HandleData(std::string_view data) {
    if (data == "[DONE]") {
        if (!done_ && on_done) on_done("stop");
        done_ = true;
        return true;
    }
    Json j = Parse(data);
    if (!j) return false;
    if (const cJSON* err = cJSON_GetObjectItemCaseSensitive(j.get(), "error")) {
        std::string msg = cJSON_IsString(err) ? err->valuestring : Str(err, "message");
        if (msg.empty()) msg = Str(j.get(), "detail");
        if (on_error) on_error(msg.empty() ? "unbekannter Fehler" : msg);
        done_ = true;
        return true;
    }
    if (const cJSON* src = cJSON_GetObjectItemCaseSensitive(j.get(), "sources"); cJSON_IsArray(src)) {
        if (on_sources) on_sources(ParseSources(src));
    }
    const cJSON* choice = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j.get(), "choices"), 0);
    if (choice) {
        const cJSON* content = Path(choice, {"delta", "content"});
        if (cJSON_IsString(content) && content->valuestring[0] && on_delta) on_delta(content->valuestring);
        const cJSON* fin = cJSON_GetObjectItemCaseSensitive(choice, "finish_reason");
        if (cJSON_IsString(fin) && !done_) {
            done_ = true;
            if (on_done) on_done(fin->valuestring);
        }
    }
    return true;
}


std::optional<std::string> ParseCompletionText(std::string_view json, std::string* error) {
    Json j = Parse(json);
    if (!j) { if (error) *error = "ungültiges JSON"; return std::nullopt; }
    if (std::string d = Str(j.get(), "detail"); !d.empty()) { if (error) *error = d; return std::nullopt; }
    const cJSON* c = Path(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j.get(), "choices"), 0),
                          {"message", "content"});
    if (!cJSON_IsString(c)) { if (error) *error = "keine Antwort"; return std::nullopt; }
    return std::string(c->valuestring);
}

std::vector<ModelInfo> ParseModels(std::string_view json) {
    std::vector<ModelInfo> out;
    Json j = Parse(json);
    const cJSON* data = cJSON_GetObjectItemCaseSensitive(j.get(), "data");
    const cJSON* m;
    cJSON_ArrayForEach(m, data) {
        ModelInfo info;
        info.id = Str(m, "id");
        if (info.id.empty()) continue;
        info.name = Str(m, "name");
        if (info.name.empty()) info.name = info.id;
        const cJSON* meta = Path(m, {"info", "meta"});
        info.description = Str(meta, "description");
        info.voice = Str(Path(meta, {"voice"}), "voice");
        const cJSON* preset = cJSON_GetObjectItemCaseSensitive(m, "preset");
        info.is_assistant = cJSON_IsTrue(preset) || !Str(Path(m, {"info"}), "base_model_id").empty();
        const cJSON* t;
        cJSON_ArrayForEach(t, Path(meta, {"toolIds"})) {
            if (cJSON_IsString(t) && t->valuestring[0]) info.tool_ids.emplace_back(t->valuestring);
        }
        cJSON_ArrayForEach(t, Path(meta, {"defaultFeatureIds"})) {
            if (cJSON_IsString(t) && t->valuestring[0]) info.default_features.emplace_back(t->valuestring);
        }
        const cJSON* vis = Path(meta, {"capabilities", "vision"});
        if (cJSON_IsBool(vis)) info.vision = cJSON_IsTrue(vis);
        // Interne Hilfsmodelle (z. B. Arena) und in OpenWebUI ausgeblendete Modelle überspringen
        if (Str(m, "owned_by") == "arena" || cJSON_IsTrue(Path(meta, {"hidden"}))) continue;
        out.push_back(std::move(info));
    }
    std::stable_sort(out.begin(), out.end(), [](const ModelInfo& a, const ModelInfo& b) {
        if (a.is_assistant != b.is_assistant) return a.is_assistant;
        return Lower(a.name) < Lower(b.name);
    });
    return out;
}

std::optional<std::string> ParseTranscription(std::string_view json) {
    Json j = Parse(json);
    const cJSON* t = cJSON_GetObjectItemCaseSensitive(j.get(), "text");
    if (!cJSON_IsString(t)) return std::nullopt;
    return std::string(t->valuestring);
}

std::vector<std::string> ParseFollowUps(std::string_view json, size_t limit) {
    std::vector<std::string> out;
    auto text = ParseCompletionText(json);
    if (!text) return out;
    // Inhalt ist ein JSON-String, teils in ```json … ``` eingepackt
    size_t b = text->find('{'), e = text->rfind('}');
    if (b == std::string::npos || e == std::string::npos || e < b) return out;
    Json inner = Parse(std::string_view(*text).substr(b, e - b + 1));
    const cJSON* arr = cJSON_GetObjectItemCaseSensitive(inner.get(), "follow_ups");
    const cJSON* f;
    cJSON_ArrayForEach(f, arr) {
        if (cJSON_IsString(f) && f->valuestring[0]) out.emplace_back(f->valuestring);
        if (out.size() >= limit) break;
    }
    return out;
}

namespace {
// full: neuer bzw. eigener Chat (Titel, Modelle, lineare Liste); sonst nur neue Nachrichten an einen
// bestehenden Verlauf anhängen – OpenWebUI führt den Verlauf beim Speichern zusammen.
std::string BuildSave(std::string_view title, std::string_view model, const std::vector<ChatTurn>& turns,
                      std::string_view root_parent, bool full) {
    Json root(cJSON_CreateObject());
    cJSON* chat = cJSON_AddObjectToObject(root.get(), "chat");
    if (full) {
        cJSON_AddStringToObject(chat, "title", std::string(title).c_str());
        cJSON* models = cJSON_AddArrayToObject(chat, "models");
        cJSON_AddItemToArray(models, cJSON_CreateString(std::string(model).c_str()));
    }
    cJSON* history = cJSON_AddObjectToObject(chat, "history");
    cJSON* map = cJSON_AddObjectToObject(history, "messages");
    cJSON* linear = full ? cJSON_AddArrayToObject(chat, "messages") : nullptr;
    std::string parent(root_parent);
    for (size_t i = 0; i < turns.size(); ++i) {
        const ChatTurn& t = turns[i];
        auto add = [&](const std::string& id, const char* role, const std::string& content,
                       const std::string& parent_id, const std::string& child_id) {
            cJSON* m = cJSON_CreateObject();
            cJSON_AddStringToObject(m, "id", id.c_str());
            if (parent_id.empty()) cJSON_AddNullToObject(m, "parentId");
            else cJSON_AddStringToObject(m, "parentId", parent_id.c_str());
            cJSON* children = cJSON_AddArrayToObject(m, "childrenIds");
            if (!child_id.empty()) cJSON_AddItemToArray(children, cJSON_CreateString(child_id.c_str()));
            cJSON_AddStringToObject(m, "role", role);
            cJSON_AddStringToObject(m, "content", content.c_str());
            cJSON_AddNumberToObject(m, "timestamp", static_cast<double>(t.timestamp));
            if (role[0] == 'a') {
                cJSON_AddStringToObject(m, "model", std::string(model).c_str());
                cJSON* ms = cJSON_AddArrayToObject(m, "models");
                cJSON_AddItemToArray(ms, cJSON_CreateString(std::string(model).c_str()));
                cJSON_AddBoolToObject(m, "done", true);
            }
            cJSON_AddItemToObject(map, id.c_str(), cJSON_Duplicate(m, true));
            if (linear) cJSON_AddItemToArray(linear, m);
            else cJSON_Delete(m);
        };
        std::string next_user = i + 1 < turns.size() ? turns[i + 1].user_id : "";
        add(t.user_id, "user", t.user_content, parent, t.assistant_id);
        add(t.assistant_id, "assistant", t.assistant_content, t.user_id, next_user);
        parent = t.assistant_id;
    }
    if (parent.empty()) cJSON_AddNullToObject(history, "currentId");
    else cJSON_AddStringToObject(history, "currentId", parent.c_str());
    return Print(root.get());
}
}  // namespace

std::string BuildChatSave(std::string_view title, std::string_view model, const std::vector<ChatTurn>& turns) {
    return BuildSave(title, model, turns, {}, true);
}

std::string BuildChatExtend(std::string_view parent_id, std::string_view model, const std::vector<ChatTurn>& turns) {
    return BuildSave({}, model, turns, parent_id, false);
}

std::vector<ChatSummary> ParseChatList(std::string_view json) {
    std::vector<ChatSummary> out;
    Json j = Parse(json);
    const cJSON* c;
    cJSON_ArrayForEach(c, j.get()) {
        ChatSummary s;
        s.id = Str(c, "id");
        if (s.id.empty()) continue;
        s.title = Str(c, "title");
        const cJSON* u = cJSON_GetObjectItemCaseSensitive(c, "updated_at");
        if (cJSON_IsNumber(u)) s.updated_at = static_cast<int64_t>(u->valuedouble);
        s.pinned = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(c, "pinned"));
        out.push_back(std::move(s));
    }
    return out;
}

std::string UrlEncode(std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

namespace {
std::string HtmlAttr(std::string_view tag, std::string_view name) {
    // name="…" oder name='…' (Groß-/Kleinschreibung egal), Wortgrenze davor
    for (size_t i = 0; i + name.size() + 2 < tag.size(); ++i) {
        bool boundary = i == 0 || tag[i - 1] == ' ' || tag[i - 1] == '\n' || tag[i - 1] == '\t';
        if (!boundary) continue;
        bool match = true;
        for (size_t k = 0; k < name.size() && match; ++k)
            match = std::tolower(static_cast<unsigned char>(tag[i + k])) == name[k];
        if (!match) continue;
        size_t j = i + name.size();
        while (j < tag.size() && tag[j] == ' ') ++j;
        if (j >= tag.size() || tag[j] != '=') continue;
        ++j;
        while (j < tag.size() && tag[j] == ' ') ++j;
        if (j >= tag.size()) return {};
        char q = tag[j];
        size_t end;
        if (q == '"' || q == '\'') {
            end = tag.find(q, j + 1);
            ++j;
        } else {
            end = tag.find_first_of(" >", j);
        }
        if (end == std::string_view::npos) end = tag.size();
        return std::string(tag.substr(j, end - j));
    }
    return {};
}

std::string HtmlUnescape(std::string s) {
    static const std::pair<const char*, const char*> kEnt[] = {
        {"&amp;", "&"}, {"&quot;", "\""}, {"&#x27;", "'"}, {"&#39;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}};
    for (auto [from, to] : kEnt)
        for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + 1)) s.replace(p, std::strlen(from), to);
    return s;
}

void CollectEmbeds(const cJSON* embeds, std::vector<EmbedImage>& out) {
    const cJSON* e;
    cJSON_ArrayForEach(e, embeds) {
        if (!cJSON_IsString(e)) continue;
        for (auto& im : ExtractHtmlImages(e->valuestring))
            if (out.size() < 8 && std::find(out.begin(), out.end(), im) == out.end()) out.push_back(std::move(im));
    }
}

// embeds der Nachricht (Ereignisweg) und der Werkzeugergebnisse in output[] (nativer Weg)
std::vector<EmbedImage> MessageEmbedImages(const cJSON* m) {
    std::vector<EmbedImage> out;
    CollectEmbeds(cJSON_GetObjectItemCaseSensitive(m, "embeds"), out);
    const cJSON* it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(m, "output")) {
        CollectEmbeds(cJSON_GetObjectItemCaseSensitive(it, "embeds"), out);
    }
    return out;
}
}  // namespace

std::vector<EmbedImage> ExtractHtmlImages(std::string_view html, size_t max) {
    std::vector<EmbedImage> out;
    size_t pos = 0;
    while (out.size() < max) {
        size_t a = std::string_view::npos;
        for (size_t p = pos; p + 4 < html.size(); ++p)
            if (html[p] == '<' && (html[p + 1] | 0x20) == 'i' && (html[p + 2] | 0x20) == 'm' && (html[p + 3] | 0x20) == 'g' &&
                (html[p + 4] == ' ' || html[p + 4] == '\n')) { a = p; break; }
        if (a == std::string_view::npos) break;
        size_t b = html.find('>', a);
        if (b == std::string_view::npos) break;
        std::string_view tag = html.substr(a + 5, b - a - 5);
        pos = b + 1;
        std::string src = HtmlUnescape(HtmlAttr(tag, "src"));
        if (src.empty() || src[0] == '#') continue;
        if (src.rfind("data:image/", 0) != 0 && src.rfind("http", 0) != 0 && src[0] != '/') continue;
        out.push_back({std::move(src), HtmlUnescape(HtmlAttr(tag, "alt"))});
    }
    return out;
}

namespace {
// Von OpenWebUI erzeugte Bilder stehen in files[] statt im Text → als Markdown-Bild anhängen
std::string WithFileImages(const cJSON* m, std::string content) {
    const cJSON* files = cJSON_GetObjectItemCaseSensitive(m, "files");
    const cJSON* f;
    cJSON_ArrayForEach(f, files) {
        if (Str(f, "type") != "image") continue;
        std::string url = Str(f, "url");
        if (url.empty() || content.find(url) != std::string::npos) continue;
        content += (content.empty() ? "" : "\n\n");
        content += "![](" + url + ")";
    }
    return content;
}
}  // namespace

std::optional<LoadedChat> ParseChat(std::string_view json, std::string_view via) {
    Json j = Parse(json);
    LoadedChat out;
    out.id = Str(j.get(), "id");
    if (out.id.empty()) return std::nullopt;
    out.title = Str(j.get(), "title");
    const cJSON* chat = cJSON_GetObjectItemCaseSensitive(j.get(), "chat");
    const cJSON* models = cJSON_GetObjectItemCaseSensitive(chat, "models");
    if (cJSON_IsArray(models) && cJSON_GetArraySize(models) > 0 && cJSON_IsString(cJSON_GetArrayItem(models, 0)))
        out.model = cJSON_GetArrayItem(models, 0)->valuestring;
    const cJSON* map = Path(chat, {"history", "messages"});
    std::string id = Str(Path(chat, {"history"}), "currentId");
    if (!via.empty() && cJSON_GetObjectItemCaseSensitive(map, std::string(via).c_str())) {
        // vom gewählten Zweig bis zum jüngsten Kind absteigen (wie die Weboberfläche beim Umschalten)
        id = std::string(via);
        for (size_t guard = 0; guard < 10000; ++guard) {
            const cJSON* kids = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(map, id.c_str()), "childrenIds");
            int n = cJSON_IsArray(kids) ? cJSON_GetArraySize(kids) : 0;
            const cJSON* last = n > 0 ? cJSON_GetArrayItem(kids, n - 1) : nullptr;
            if (!cJSON_IsString(last) || !cJSON_GetObjectItemCaseSensitive(map, last->valuestring)) break;
            id = last->valuestring;
        }
    }
    // Vom aktuellen Blatt zur Wurzel laufen (das ist der Zweig, den die Weboberfläche zeigt)
    std::vector<LoadedMessage> rev;
    for (size_t guard = 0; !id.empty() && guard < 10000; ++guard) {
        const cJSON* m = cJSON_GetObjectItemCaseSensitive(map, id.c_str());
        if (!m) break;
        LoadedMessage lm{id, Str(m, "role"), Str(m, "content"), MessageEmbedImages(m), true, {}, 0};
        if (lm.role == "user") {
            // Fotos der Frage (files[] oder als Markdown-Bild im Text) als Bilder führen, nie als Text zeigen
            const cJSON* f;
            cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(m, "files")) {
                std::string url = Str(f, "url");
                if (Str(f, "type") == "image" && !url.empty()) lm.embed_images.push_back({std::move(url), {}});
            }
            for (size_t a; (a = lm.content.find("![")) != std::string::npos;) {
                size_t mid = lm.content.find("](", a), end = mid == std::string::npos ? mid : lm.content.find(')', mid);
                if (end == std::string::npos) break;
                std::string src = lm.content.substr(mid + 2, end - mid - 2);
                if (src.rfind("data:image/", 0) != 0 && src.rfind("http", 0) != 0 && src.rfind("/", 0) != 0) break;
                bool dup = false;
                for (const auto& e : lm.embed_images) dup = dup || e.src == src;
                if (!dup) lm.embed_images.push_back({std::move(src), {}});
                lm.content.erase(a, end + 1 - a);
            }
            while (!lm.content.empty() && (lm.content.back() == '\n' || lm.content.back() == ' ')) lm.content.pop_back();
        } else {
            lm.content = WithFileImages(m, std::move(lm.content));
        }
        if (const cJSON* d = cJSON_GetObjectItemCaseSensitive(m, "done"); cJSON_IsBool(d)) lm.done = cJSON_IsTrue(d);
        std::string parent = Str(m, "parentId");
        if (const cJSON* p = parent.empty() ? nullptr : cJSON_GetObjectItemCaseSensitive(map, parent.c_str())) {
            const cJSON* k;
            cJSON_ArrayForEach(k, cJSON_GetObjectItemCaseSensitive(p, "childrenIds")) {
                if (!cJSON_IsString(k)) continue;
                const cJSON* km = cJSON_GetObjectItemCaseSensitive(map, k->valuestring);
                if (!km || Str(km, "role") != lm.role) continue;
                if (id == k->valuestring) lm.branch = static_cast<int>(lm.siblings.size());
                lm.siblings.emplace_back(k->valuestring);
            }
            if (lm.siblings.size() < 2) lm.siblings.clear(), lm.branch = 0;
        }
        if (lm.role == "assistant" && out.model.empty()) out.model = Str(m, "model");
        if (lm.role == "user" || lm.role == "assistant") rev.push_back(std::move(lm));
        id = Str(m, "parentId");
    }
    out.path.assign(rev.rbegin(), rev.rend());
    return out;
}

std::optional<std::string> ParseChatId(std::string_view json) {
    Json j = Parse(json);
    std::string id = Str(j.get(), "id");
    if (id.empty()) return std::nullopt;
    return id;
}

bool IsJsonContentType(std::string_view ct) {
    std::string l = Lower(std::string(ct));
    return l.rfind("application/json", 0) == 0;
}

std::string BuildNativeChatRequest(const NativeTurn& t) {
    Json root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "model", t.model.c_str());
    cJSON_AddBoolToObject(root.get(), "stream", true);
    // parent_id vorhanden = OpenWebUI verwaltet den Chat (null = neuer Chat)
    if (t.chat_id.empty()) cJSON_AddNullToObject(root.get(), "parent_id");
    else {
        cJSON_AddStringToObject(root.get(), "chat_id", t.chat_id.c_str());
        if (t.parent_id.empty()) cJSON_AddNullToObject(root.get(), "parent_id");
        else cJSON_AddStringToObject(root.get(), "parent_id", t.parent_id.c_str());
    }
    cJSON_AddStringToObject(root.get(), "id", t.assistant_id.c_str());
    cJSON_AddStringToObject(root.get(), "session_id", t.session_id.c_str());
    cJSON* um = cJSON_AddObjectToObject(root.get(), "user_message");
    cJSON_AddStringToObject(um, "id", t.user_id.c_str());
    if (t.parent_id.empty()) cJSON_AddNullToObject(um, "parentId");
    else cJSON_AddStringToObject(um, "parentId", t.parent_id.c_str());
    cJSON_AddArrayToObject(um, "childrenIds");
    cJSON_AddStringToObject(um, "role", "user");
    cJSON_AddStringToObject(um, "content", t.content.c_str());
    if (!t.image.empty()) {  // wie die Weboberfläche: Bild als Datei der Nachricht
        cJSON* files = cJSON_AddArrayToObject(um, "files");
        cJSON* f = cJSON_CreateObject();
        cJSON_AddStringToObject(f, "type", "image");
        cJSON_AddStringToObject(f, "url", t.image.c_str());
        cJSON_AddItemToArray(files, f);
    }
    cJSON* models = cJSON_AddArrayToObject(um, "models");
    cJSON_AddItemToArray(models, cJSON_CreateString(t.model.c_str()));
    cJSON_AddNumberToObject(um, "timestamp", static_cast<double>(t.timestamp));
    // Bei gespeicherten Chats lädt OpenWebUI den Verlauf selbst; für neue reicht die Frage
    cJSON* msgs = cJSON_AddArrayToObject(root.get(), "messages");
    cJSON* m = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "role", "user");
    if (t.image.empty()) {
        cJSON_AddStringToObject(m, "content", t.content.c_str());
    } else {  // OpenAI-Form: Text und Bild
        cJSON* parts = cJSON_AddArrayToObject(m, "content");
        cJSON* tx = cJSON_CreateObject();
        cJSON_AddStringToObject(tx, "type", "text");
        cJSON_AddStringToObject(tx, "text", t.content.c_str());
        cJSON_AddItemToArray(parts, tx);
        cJSON* im = cJSON_CreateObject();
        cJSON_AddStringToObject(im, "type", "image_url");
        cJSON_AddStringToObject(cJSON_AddObjectToObject(im, "image_url"), "url", t.image.c_str());
        cJSON_AddItemToArray(parts, im);
    }
    cJSON_AddItemToArray(msgs, m);
    if (!t.tool_ids.empty()) {
        cJSON* ids = cJSON_AddArrayToObject(root.get(), "tool_ids");
        for (const auto& id : t.tool_ids) cJSON_AddItemToArray(ids, cJSON_CreateString(id.c_str()));
    }
    if (!t.features.empty()) {
        cJSON* f = cJSON_AddObjectToObject(root.get(), "features");
        for (const auto& name : t.features) cJSON_AddBoolToObject(f, name.c_str(), true);
    }
    cJSON* bg = cJSON_AddObjectToObject(root.get(), "background_tasks");
    cJSON_AddBoolToObject(bg, "title_generation", true);
    cJSON_AddBoolToObject(bg, "tags_generation", true);
    cJSON_AddBoolToObject(bg, "follow_up_generation", true);
    return Print(root.get());
}

std::optional<std::string> ParseNativeStart(std::string_view json) {
    Json j = Parse(json);
    if (!cJSON_IsObject(j.get()) || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j.get(), "status"))) return std::nullopt;
    std::string id = Str(j.get(), "chat_id");
    if (id.empty()) return std::nullopt;
    return id;
}

LiveMessage ParseLiveMessage(std::string_view chat_json, std::string_view message_id) {
    LiveMessage out;
    Json j = Parse(chat_json);
    out.title = Str(j.get(), "title");
    const cJSON* m = cJSON_GetObjectItemCaseSensitive(Path(j.get(), {"chat", "history", "messages"}),
                                                      std::string(message_id).c_str());
    if (!cJSON_IsObject(m)) return out;
    out.found = true;
    out.done = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(m, "done"));
    out.content = WithFileImages(m, Str(m, "content"));
    out.embed_images = MessageEmbedImages(m);
    const cJSON* fu = cJSON_GetObjectItemCaseSensitive(m, "followUps");
    const cJSON* f;
    cJSON_ArrayForEach(f, fu) {
        if (cJSON_IsString(f) && f->valuestring[0] && out.follow_ups.size() < 3) out.follow_ups.emplace_back(f->valuestring);
    }
    if (const cJSON* src = cJSON_GetObjectItemCaseSensitive(m, "sources"); cJSON_IsArray(src)) out.sources = ParseSources(src);
    const cJSON* err = cJSON_GetObjectItemCaseSensitive(m, "error");
    if (cJSON_IsString(err)) out.error = err->valuestring;
    else if (cJSON_IsObject(err)) out.error = Str(err, "content");
    // Werkzeug läuft: Aufruf ohne Ergebnis in output (OpenResponses-Format von OpenWebUI 0.14)
    const cJSON* output = cJSON_GetObjectItemCaseSensitive(m, "output");
    std::vector<std::string> results;
    const cJSON* it;
    cJSON_ArrayForEach(it, output) {
        if (Str(it, "type") == "function_call_output") results.push_back(Str(it, "call_id"));
    }
    cJSON_ArrayForEach(it, output) {
        if (Str(it, "type") != "function_call") continue;
        std::string call = Str(it, "call_id");
        if (call.empty()) call = Str(it, "id");
        if (Str(it, "status") == "failed" || Str(it, "status") == "incomplete") continue;
        if (std::find(results.begin(), results.end(), call) == results.end()) out.tool_running = Str(it, "name");
    }
    if (out.done) out.tool_running.clear();
    // Statusmeldungen (Werkzeuge/Websuche über __event_emitter__): letzte sichtbare zählt
    const cJSON* hist = cJSON_GetObjectItemCaseSensitive(m, "statusHistory");
    const cJSON* st;
    cJSON_ArrayForEach(st, hist) {
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(st, "hidden"))) continue;
        std::string d = Str(st, "description");
        std::string action = Str(st, "action");
        const cJSON* q = cJSON_GetObjectItemCaseSensitive(st, "queries");
        if (d.empty() && cJSON_IsArray(q)) {  // web_search_queries_generated, queries_generated
            const cJSON* qi;
            cJSON_ArrayForEach(qi, q) {
                if (!cJSON_IsString(qi)) continue;
                d += d.empty() ? "Searching \"" : ", \"";
                d += qi->valuestring;
                d += "\"";
            }
        }
        if (d.empty() && action == "knowledge_search") d = "Searching knowledge";
        if (d.empty()) continue;
        // {{count}} wie in der Weboberfläche ersetzen
        size_t pos = d.find("{{count}}");
        if (pos != std::string::npos) {
            int n = 0;
            const cJSON* c = cJSON_GetObjectItemCaseSensitive(st, "count");
            if (cJSON_IsNumber(c)) n = c->valueint;
            else n = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(st, "urls"));
            d.replace(pos, 9, std::to_string(n));
        }
        out.status = d;
        out.status_done = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(st, "done"));
    }
    return out;
}

std::string LocalizeStatus(const std::string& text, bool german) {
    if (!german) return text;
    struct Map { const char* en; const char* de; };
    static const Map kExact[] = {
        {"Searching the web", "Durchsuche das Web …"},
        {"No search query generated", "Keine Suchanfrage erzeugt"},
        {"No search results found", "Keine Suchergebnisse"},
        {"An error occurred while searching the web", "Fehler bei der Websuche"},
        {"Creating image", "Erstelle Bild …"},
        {"Image created", "Bild erstellt"},
        {"An error occurred while generating an image", "Fehler beim Erstellen des Bildes"},
        {"Image generation is disabled", "Bilderzeugung ist ausgeschaltet"},
        {"Searching knowledge", "Durchsuche Wissen …"},
    };
    for (const Map& m : kExact)
        if (text == m.en) return m.de;
    // „Searched 5 sites“ → „5 Seiten durchsucht“
    if (text.rfind("Searched ", 0) == 0 && text.size() > 15 && text.compare(text.size() - 6, 6, " sites") == 0)
        return text.substr(9, text.size() - 15) + " Seiten durchsucht";
    if (text.rfind("Searching \"", 0) == 0) return "Suche " + text.substr(10);
    return text;
}

// ---------------------------------------------------------------- Notizen

namespace {
int64_t NoteTime(const cJSON* v) {
    if (!cJSON_IsNumber(v)) return 0;
    double t = v->valuedouble;
    if (t > 1e17) t /= 1e9;       // Nanosekunden
    else if (t > 1e14) t /= 1e6;  // Mikrosekunden
    else if (t > 1e11) t /= 1e3;  // Millisekunden
    return static_cast<int64_t>(t);
}

NoteSummary NoteFrom(const cJSON* c) {
    NoteSummary n;
    n.id = Str(c, "id");
    n.title = Str(c, "title");
    const cJSON* md = Path(c, {"data", "content", "md"});
    if (cJSON_IsString(md) && md->valuestring) n.md = md->valuestring;
    n.updated_at = NoteTime(cJSON_GetObjectItemCaseSensitive(c, "updated_at"));
    n.pinned = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(c, "is_pinned"));
    return n;
}

void HtmlEscape(std::string& out, std::string_view s) {
    for (char c : s) {
        switch (c) {
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '&': out += "&amp;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
}
}  // namespace

std::vector<NoteSummary> ParseNoteList(std::string_view json) {
    std::vector<NoteSummary> out;
    Json j = Parse(json);
    const cJSON* arr = j.get();
    if (cJSON_IsObject(arr)) arr = cJSON_GetObjectItemCaseSensitive(arr, "items");  // /search
    if (!cJSON_IsArray(arr)) return out;
    const cJSON* c;
    cJSON_ArrayForEach(c, arr) {
        NoteSummary n = NoteFrom(c);
        if (!n.id.empty()) out.push_back(std::move(n));
    }
    return out;
}

std::optional<NoteSummary> ParseNote(std::string_view json) {
    Json j = Parse(json);
    if (!cJSON_IsObject(j.get())) return std::nullopt;
    NoteSummary n = NoteFrom(j.get());
    if (n.id.empty()) return std::nullopt;
    return n;
}

std::string BuildNoteSave(std::string_view title, std::string_view md) {
    // Die Weboberfläche zeigt html/json; html aus Absätzen genügt, md bleibt die Quelle
    std::string html;
    size_t a = 0;
    while (a <= md.size()) {
        size_t e = md.find('\n', a);
        if (e == std::string_view::npos) e = md.size();
        std::string_view line = md.substr(a, e - a);
        html += "<p>";
        HtmlEscape(html, line);
        html += "</p>";
        a = e + 1;
    }
    Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "title", std::string(title).c_str());
    cJSON* data = cJSON_AddObjectToObject(j.get(), "data");
    cJSON* content = cJSON_AddObjectToObject(data, "content");
    cJSON_AddStringToObject(content, "md", std::string(md).c_str());
    cJSON_AddStringToObject(content, "html", html.c_str());
    return Print(j.get());
}

std::string SerializeNotes(const std::vector<NoteSummary>& notes) {
    Json arr(cJSON_CreateArray());
    for (const auto& n : notes) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", n.id.c_str());
        cJSON_AddStringToObject(o, "title", n.title.c_str());
        cJSON_AddNumberToObject(o, "updated_at", static_cast<double>(n.updated_at));
        cJSON* content = cJSON_AddObjectToObject(cJSON_AddObjectToObject(o, "data"), "content");
        cJSON_AddStringToObject(content, "md", n.md.c_str());
        cJSON_AddItemToArray(arr.get(), o);
    }
    return Print(arr.get());
}

std::string NoteTitleFrom(std::string_view md) {
    size_t a = md.find_first_not_of(" \t\n");
    if (a == std::string_view::npos) return {};
    size_t e = md.find('\n', a);
    std::string_view line = md.substr(a, e == std::string_view::npos ? md.size() - a : e - a);
    while (!line.empty() && (line.front() == '#' || line.front() == '-' || line.front() == '*' || line.front() == ' '))
        line.remove_prefix(1);
    while (!line.empty() && line.back() == ' ') line.remove_suffix(1);
    std::string t(line);
    if (t.size() > 60) {
        size_t cut = 60;
        while (cut > 0 && (static_cast<unsigned char>(t[cut]) & 0xC0) == 0x80) --cut;  // UTF-8 nicht zerschneiden
        size_t sp = t.rfind(' ', cut);
        t = t.substr(0, sp != std::string::npos && sp > 30 ? sp : cut) + "…";
    }
    return t;
}

// ---------------------------------------------------------------- Hub: Foto, Bücher

std::optional<HubPhoto> ParseHubPhoto(std::string_view json) {
    Json j = Parse(json);
    if (!cJSON_IsObject(j.get())) return std::nullopt;
    HubPhoto p;
    p.id = Str(j.get(), "id");
    p.image = Str(j.get(), "image");
    p.preview = Str(j.get(), "preview");
    if (p.id.empty() || p.image.rfind("data:image/", 0) != 0) return std::nullopt;
    if (p.preview.rfind("data:image/", 0) != 0) p.preview = p.image;
    return p;
}

std::vector<BookInfo> ParseBookList(std::string_view json) {
    std::vector<BookInfo> out;
    Json j = Parse(json);
    const cJSON* b;
    cJSON_ArrayForEach(b, cJSON_GetObjectItemCaseSensitive(j.get(), "books")) {
        BookInfo i;
        i.id = Str(b, "id");
        if (i.id.empty()) continue;
        i.title = Str(b, "title");
        i.author = Str(b, "author");
        i.folder = Str(b, "folder");
        if (std::string m = Str(b, "mode"); m == "seiten" || m == "quer") i.mode = m;
        const cJSON* c;
        cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(b, "chapters")) {
            i.chapters.emplace_back(cJSON_IsString(c) && c->valuestring ? c->valuestring : "");
        }
        if (i.chapters.empty()) continue;
        out.push_back(std::move(i));
    }
    return out;
}

std::optional<InboxFeed> ParseInbox(std::string_view json) {
    Json j = Parse(json);
    const cJSON* rev = cJSON_GetObjectItemCaseSensitive(j.get(), "rev");
    if (!cJSON_IsNumber(rev)) return std::nullopt;
    InboxFeed f;
    f.rev = static_cast<int64_t>(rev->valuedouble);
    f.quiet = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j.get(), "quiet"));
    const cJSON* it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(j.get(), "items")) {
        InboxItem i;
        i.id = Str(it, "id");
        if (i.id.empty()) continue;
        i.kind = Str(it, "kind");
        i.title = Str(it, "title");
        i.text = Str(it, "text");
        i.from = Str(it, "from");
        i.chat_id = Str(it, "chat_id");
        i.channel_id = Str(it, "channel_id");
        const cJSON* at = cJSON_GetObjectItemCaseSensitive(it, "at");
        if (cJSON_IsNumber(at)) i.at = static_cast<int64_t>(at->valuedouble);
        i.read = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "read"));
        if (!i.read) ++f.unread;
        f.items.push_back(std::move(i));
    }
    std::stable_sort(f.items.begin(), f.items.end(), [](const InboxItem& a, const InboxItem& b) { return a.at > b.at; });
    return f;
}

std::vector<std::string> ParseBookFolders(std::string_view json) {
    std::vector<std::string> out;
    Json j = Parse(json);
    const cJSON* f;
    cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(j.get(), "folders")) {
        if (cJSON_IsString(f) && f->valuestring && *f->valuestring) out.emplace_back(f->valuestring);
    }
    return out;
}

std::string ParentFolder(std::string_view dir) {
    size_t p = dir.rfind('/');
    return p == std::string_view::npos ? std::string() : std::string(dir.substr(0, p));
}

LibraryLevel ListLibrary(const std::vector<BookInfo>& books, const std::vector<std::string>& folders,
                         std::string_view dir) {
    LibraryLevel lv;
    const std::string prefix = dir.empty() ? std::string() : std::string(dir) + "/";
    auto in_dir = [&](const std::string& f) {  // liegt Ordner f in dir (auch tiefer)?
        return dir.empty() ? !f.empty() : f.compare(0, prefix.size(), prefix) == 0;
    };
    auto child_of = [&](const std::string& f) -> std::string {  // direkter Unterordner von dir, der f enthält
        size_t end = f.find('/', prefix.size());
        return f.substr(0, end == std::string::npos ? f.size() : end);
    };
    std::vector<std::string> names;
    for (const auto& f : folders) if (in_dir(f)) names.push_back(child_of(f));
    for (const auto& b : books) if (in_dir(b.folder)) names.push_back(child_of(b.folder));
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    for (const auto& path : names) {
        LibraryLevel::Folder f{path, path.substr(prefix.size()), 0};
        for (const auto& b : books) {
            if (b.folder == path || b.folder.compare(0, path.size() + 1, path + "/") == 0) ++f.books;
        }
        if (f.books > 0) lv.folders.push_back(std::move(f));
    }
    std::stable_sort(lv.folders.begin(), lv.folders.end(), [](const auto& a, const auto& b) {
        return Lower(a.name) < Lower(b.name);
    });
    for (size_t i = 0; i < books.size(); ++i) if (books[i].folder == dir) lv.books.push_back(i);
    return lv;
}

}  // namespace owui
