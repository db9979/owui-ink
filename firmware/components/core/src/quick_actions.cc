// SPDX-License-Identifier: MIT
#include "owui/quick_actions.h"

#include <memory>

#include "cJSON.h"
#include "owui/i18n.h"

namespace owui {
namespace {

struct JsonDeleter {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

std::string Str(const cJSON* obj, const char* key) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

std::string Trim(std::string s, size_t max) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    s = s.substr(a, b - a + 1);
    if (s.size() > max) {
        s.resize(max);
        while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();  // UTF-8 nicht zerteilen
        if (!s.empty() && (static_cast<unsigned char>(s.back()) & 0x80)) s.pop_back();
    }
    return s;
}

}  // namespace

std::vector<QuickAction> ParseQuickActions(std::string_view json) {
    std::vector<QuickAction> out;
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    const cJSON* arr = cJSON_IsArray(j.get()) ? j.get() : cJSON_GetObjectItemCaseSensitive(j.get(), "actions");
    const cJSON* a;
    cJSON_ArrayForEach(a, arr) {
        if (out.size() >= kMaxQuickActions) break;
        QuickAction q;
        q.label = Trim(Str(a, "label"), 40);
        q.prompt = Trim(Str(a, "prompt"), 1000);
        q.web = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(a, "web"));
        q.edit = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(a, "edit"));
        if (q.prompt.empty() && !q.edit) continue;
        if (q.label.empty()) q.label = Trim(q.prompt, 40);
        if (q.label.empty()) continue;
        out.push_back(std::move(q));
    }
    return out;
}

std::string SerializeQuickActions(const std::vector<QuickAction>& actions) {
    Json root(cJSON_CreateObject());
    cJSON* arr = cJSON_AddArrayToObject(root.get(), "actions");
    for (const auto& q : actions) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", q.label.c_str());
        cJSON_AddStringToObject(o, "prompt", q.prompt.c_str());
        cJSON_AddBoolToObject(o, "web", q.web);
        cJSON_AddBoolToObject(o, "edit", q.edit);
        cJSON_AddItemToArray(arr, o);
    }
    char* p = cJSON_PrintUnformatted(root.get());
    std::string r = p ? p : "";
    cJSON_free(p);
    return r;
}

std::vector<QuickAction> DefaultQuickActions() {
    return {
        {Tr(StrId::News), Tr(StrId::NewsPrompt), true, false},
        {Tr(StrId::QuickWeather), Tr(StrId::QuickWeatherPrompt), true, false},
        {Tr(StrId::QuickTranslate), Tr(StrId::QuickTranslatePrompt), false, true},
        {Tr(StrId::QuickExplain), Tr(StrId::QuickExplainPrompt), false, true},
    };
}

}  // namespace owui
