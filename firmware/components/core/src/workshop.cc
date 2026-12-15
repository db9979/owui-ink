// SPDX-License-Identifier: MIT
#include "owui/workshop.h"

#include <memory>

#include "cJSON.h"

namespace owui {
namespace {

struct Del {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, Del>;

std::string Str(const cJSON* o, const char* k) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
    if (cJSON_IsNumber(v)) return std::to_string(static_cast<long long>(v->valuedouble));
    return {};
}

int64_t Num(const cJSON* o, const char* k) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) ? static_cast<int64_t>(v->valuedouble) : 0;
}

bool Bool(const cJSON* o, const char* k) { return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, k)); }

void FillTask(const cJSON* o, WorkshopTask& t) {
    t.id = Str(o, "id");
    t.title = Str(o, "title");
    t.state = Str(o, "state");
    t.detail = Str(o, "detail");
    t.kind = Str(o, "kind");
    t.updated = Num(o, "updated");
}

std::vector<std::string> Strings(const cJSON* arr, size_t max) {
    std::vector<std::string> out;
    const cJSON* s;
    cJSON_ArrayForEach(s, arr) {
        if (cJSON_IsString(s) && s->valuestring) out.emplace_back(s->valuestring);
    }
    if (out.size() > max) out.erase(out.begin(), out.end() - static_cast<long>(max));  // die letzten behalten
    return out;
}

}  // namespace

std::optional<WorkshopList> ParseWorkshopList(std::string_view json) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    const cJSON* arr = cJSON_GetObjectItemCaseSensitive(j.get(), "tasks");
    if (!cJSON_IsArray(arr)) return std::nullopt;
    WorkshopList l;
    const cJSON* t;
    cJSON_ArrayForEach(t, arr) {
        WorkshopTask w;
        FillTask(t, w);
        if (!w.id.empty()) l.tasks.push_back(std::move(w));
    }
    l.preview = Str(j.get(), "preview");
    return l;
}

std::optional<WorkshopDetail> ParseWorkshopDetail(std::string_view json) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    if (!cJSON_IsObject(j.get())) return std::nullopt;
    WorkshopDetail d;
    FillTask(j.get(), d);
    if (d.id.empty() || d.state.empty()) return std::nullopt;
    d.text = Str(j.get(), "text");
    d.summary = Str(j.get(), "summary");
    d.version = Str(j.get(), "version");
    d.firmware = Str(j.get(), "firmware");
    d.check_log = Str(j.get(), "check_log");
    d.plan = Str(j.get(), "plan");
    d.phase = Str(j.get(), "phase");
    d.files_total = static_cast<int>(Num(j.get(), "files_total"));
    d.add = static_cast<int>(Num(j.get(), "add"));
    d.del = static_cast<int>(Num(j.get(), "del"));
    d.tests_changed = Bool(j.get(), "tests_changed");
    d.preview = Bool(j.get(), "preview");
    const cJSON* f;
    cJSON_ArrayForEach(f, cJSON_GetObjectItemCaseSensitive(j.get(), "files")) {
        WorkshopFile wf{Str(f, "path"), static_cast<int>(Num(f, "add")), static_cast<int>(Num(f, "del"))};
        if (!wf.path.empty() && d.files.size() < 40) d.files.push_back(std::move(wf));
    }
    if (d.files_total < static_cast<int>(d.files.size())) d.files_total = static_cast<int>(d.files.size());
    const cJSON* c;
    cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(j.get(), "checks")) {
        WorkshopCheck wc{Str(c, "stage"), Bool(c, "ok"), static_cast<int>(Num(c, "secs"))};
        if (!wc.stage.empty()) d.checks.push_back(std::move(wc));
    }
    d.log = Strings(cJSON_GetObjectItemCaseSensitive(j.get(), "log"), 60);
    d.actions = Strings(cJSON_GetObjectItemCaseSensitive(j.get(), "actions"), 8);
    return d;
}

std::string WorkshopTextBody(std::string_view text, bool plan) {
    Json o(cJSON_CreateObject());
    cJSON_AddItemToObject(o.get(), "text", cJSON_CreateString(std::string(text).c_str()));
    if (plan) cJSON_AddItemToObject(o.get(), "plan", cJSON_CreateTrue());
    char* p = cJSON_PrintUnformatted(o.get());
    std::string r = p ? p : "{}";
    cJSON_free(p);
    return r;
}

const char* WorkshopStateMark(std::string_view s) {
    if (s == "bereit") return "✓";
    if (s == "geplant") return "?";
    if (s == "übernommen") return "✓✓";
    if (s == "fehlgeschlagen") return "×";
    if (s == "verworfen") return "–";
    return "…";
}

}  // namespace owui
