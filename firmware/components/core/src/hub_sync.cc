// SPDX-License-Identifier: MIT
#include "owui/hub_sync.h"

#include <cstring>
#include <memory>

#include "cJSON.h"
#include "owui/firmware_update.h"
#include "owui/word_suggest.h"

namespace owui {
namespace {

struct JsonDeleter {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

bool GetInt(const cJSON* obj, const char* key, int& out) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(v)) {
        out = static_cast<int>(v->valuedouble);
        return true;
    }
    return false;
}

void Esc(std::string& out, std::string_view s) {
    out += '"';
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) out += ' ';
                else out += c;
        }
    }
    out += '"';
}

}  // namespace

bool ApplyHubSettings(std::string_view json, DeviceSettings& s, int64_t& last_rev, std::string* model) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    const cJSON* rev = cJSON_GetObjectItemCaseSensitive(j.get(), "rev");
    const cJSON* set = cJSON_GetObjectItemCaseSensitive(j.get(), "settings");
    if (!cJSON_IsNumber(rev) || !cJSON_IsObject(set)) return false;
    int64_t r = static_cast<int64_t>(rev->valuedouble);
    if (r <= last_rev) return false;
    DeviceSettings n = s;
    GetInt(set, "volume", n.volume);
    GetInt(set, "light", n.light);
    GetInt(set, "warmth", n.warmth);
    GetInt(set, "light_off_s", n.light_off_s);
    GetInt(set, "font", n.font);
    GetInt(set, "sleep_min", n.sleep_min);
    const cJSON* dock = cJSON_GetObjectItemCaseSensitive(set, "dock_light");
    if (cJSON_IsBool(dock)) n.dock_light = cJSON_IsTrue(dock);
    const cJSON* deep = cJSON_GetObjectItemCaseSensitive(set, "deep_standby");
    if (cJSON_IsBool(deep)) n.deep_standby = cJSON_IsTrue(deep);
    const cJSON* inbox = cJSON_GetObjectItemCaseSensitive(set, "inbox");
    if (cJSON_IsBool(inbox)) n.inbox = cJSON_IsTrue(inbox);
    GetInt(set, "inbox_min", n.inbox_min);
    GetInt(set, "start_recent", n.start_recent);
    GetInt(set, "start_tiles", n.start_tiles);
    const cJSON* tz = cJSON_GetObjectItemCaseSensitive(set, "tz");
    if (cJSON_IsString(tz) && DeviceSettings::ValidTz(tz->valuestring)) n.tz = tz->valuestring;
    n.Clamp();
    s = n;
    last_rev = r;
    if (model) {
        const cJSON* m = cJSON_GetObjectItemCaseSensitive(set, "model");
        *model = cJSON_IsString(m) && std::strlen(m->valuestring) <= 200 ? m->valuestring : "";
    }
    return true;
}

std::string DeviceSettingsJson(const DeviceSettings& s) {
    return "{\"volume\":" + std::to_string(s.volume) + ",\"light\":" + std::to_string(s.light) +
           ",\"warmth\":" + std::to_string(s.warmth) + ",\"light_off_s\":" + std::to_string(s.light_off_s) +
           ",\"font\":" + std::to_string(s.font) + ",\"sleep_min\":" + std::to_string(s.sleep_min) +
           ",\"dock_light\":" + (s.dock_light ? "true" : "false") + ",\"inbox\":" + (s.inbox ? "true" : "false") +
           ",\"deep_standby\":" + (s.deep_standby ? "true" : "false") +
           ",\"inbox_min\":" + std::to_string(s.inbox_min) + ",\"start_recent\":" + std::to_string(s.start_recent) +
           ",\"start_tiles\":" + std::to_string(s.start_tiles) + ",\"tz\":\"" + s.tz + "\"}";  // tz: nur sichere Zeichen
}

std::string DeviceReportJson(std::string_view version, const DeviceSettings& s, const WordSuggest& words,
                             std::string_view model, const ReportStatus* status) {
    std::string out = "{\"version\":";
    Esc(out, version);
    std::string settings = DeviceSettingsJson(s);
    if (!model.empty()) {
        settings.pop_back();  // "}"
        settings += ",\"model\":";
        Esc(settings, model);
        settings += '}';
    }
    out += ",\"settings\":" + settings + ",\"words\":[";
    bool first = true;
    for (const auto& [w, n] : words.Learned()) {
        if (!first) out += ',';
        first = false;
        out += '[';
        Esc(out, w);
        out += ',' + std::to_string(n) + ']';
    }
    out += "],\"pairs\":" + std::to_string(words.pairs());
    if (status) {
        const ReportStatus& st = *status;
        out += ",\"status\":{\"battery\":" + std::to_string(st.battery) +
               ",\"charging\":" + (st.charging ? "true" : "false") + ",\"docked\":" + (st.docked ? "true" : "false") +
               ",\"wifi\":" + std::to_string(st.wifi_bars) + ",\"online\":" + (st.online ? "true" : "false") +
               ",\"queued\":" + std::to_string(st.queued) + ",\"screen\":";
        Esc(out, st.screen);
        out += ",\"chat\":";
        Esc(out, st.chat);
        out += ",\"book\":";
        Esc(out, st.book);
        if (!st.audio.empty()) {
            out += ",\"audio\":";
            Esc(out, st.audio);
        }
        if (!st.power.empty()) {
            out += ",\"power\":";
            Esc(out, st.power);
        }
        if (st.power_known) out += ",\"ma\":" + std::to_string(st.ma) + ",\"mv\":" + std::to_string(st.mv);
        if (!st.usage.empty()) {
            out += ",\"usage\":[";
            for (size_t i = 0; i < st.usage.size(); ++i) {
                if (i) out += ',';
                out += "[\"" + std::string(PowerModeName(st.usage[i].mode)) + "\"," + std::to_string(st.usage[i].avg_ma) +
                       ',' + std::to_string(st.usage[i].seconds) + ']';
            }
            out += ']';
        }
        if (!st.edge_touches.empty()) {
            out += ",\"edge_touches\":[";
            for (size_t i = 0; i < st.edge_touches.size(); ++i) {
                if (i) out += ',';
                out += '[' + std::to_string(st.edge_touches[i].first) + ',' + std::to_string(st.edge_touches[i].second) + ']';
            }
            out += ']';
        }
        out += ",\"update\":{";
        bool any = false;
        for (auto [k, v] : {std::pair<const char*, const std::string*>{"offer", &st.update_offer},
                            {"failed", &st.update_failed}, {"reason", &st.update_reason}, {"from", &st.updated_from}}) {
            if (v->empty()) continue;
            if (any) out += ',';
            any = true;
            out += '"';
            out += k;
            out += "\":";
            Esc(out, *v);
        }
        out += "}}";
    }
    out += '}';
    return out;
}

void FillUpdateStatus(ReportStatus& st, std::string_view running, const Storage& storage, bool installing) {
    std::string tried = storage.Get("ota_try", ""), from = storage.Get("ota_from", ""), fail = storage.Get("ota_fail", "");
    if (tried.empty()) return;
    if (tried == running) {
        if (!from.empty() && from != running) st.updated_from = from;
        return;  // ein älterer Fehlschlag zählt nicht mehr
    }
    if (installing || CompareVersions(running, tried) > 0) return;  // per Kabel schon Neueres aufgespielt
    st.update_failed = tried;
    size_t nl = fail.find('\n');
    if (!fail.empty() && fail.substr(0, nl) == tried) st.update_reason = nl == std::string::npos ? "" : fail.substr(nl + 1);
    else st.update_reason = "rollback";  // neue Version gestartet, aber nicht bestätigt: alte läuft wieder
}

bool WantsSnapshot(std::string_view json) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j.get(), "snapshot"));
}

std::string EncodeGray4Rle(const uint8_t* l8, int w, int h, int stride) {
    std::string out;
    if (!l8 || w <= 0 || h <= 0) return out;
    out.reserve(4096);
    int run = 0, cur = -1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = l8 + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x) {
            int v = row[x] >> 4;
            if (v == cur && run < 255) { ++run; continue; }
            if (run) { out += static_cast<char>(run); out += static_cast<char>(cur); }
            cur = v;
            run = 1;
        }
    }
    if (run) { out += static_cast<char>(run); out += static_cast<char>(cur); }
    return out;
}

ForgetRequest ParseForgetRequest(std::string_view json) {
    ForgetRequest r;
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    r.all = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j.get(), "forget_all"));
    const cJSON* arr = cJSON_GetObjectItemCaseSensitive(j.get(), "forget");
    const cJSON* it = nullptr;
    cJSON_ArrayForEach(it, arr) {
        if (cJSON_IsString(it) && it->valuestring && *it->valuestring && r.words.size() < 500)
            r.words.emplace_back(it->valuestring);
    }
    return r;
}

}  // namespace owui
