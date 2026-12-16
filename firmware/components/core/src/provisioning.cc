// SPDX-License-Identifier: MIT
#include "owui/provisioning.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>

#include "cJSON.h"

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

std::string Trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int Hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string UrlDecode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out += ' ';
        } else if (s[i] == '%' && i + 2 < s.size() && Hex(s[i + 1]) >= 0 && Hex(s[i + 2]) >= 0) {
            out += static_cast<char>(Hex(s[i + 1]) * 16 + Hex(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

void Esc(std::string& out, std::string_view s) {
    out += '"';
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '<': out += "\\u003c"; break;  // JSON wird auch in HTML-Seiten gelesen
            default:
                if (static_cast<unsigned char>(c) < 0x20) out += ' ';
                else out += c;
        }
    }
    out += '"';
}

bool AllDigits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

const char* StateName(SetupFlow::State s) {
    switch (s) {
        case SetupFlow::State::Idle: return "idle";
        case SetupFlow::State::Joining: return "joining";
        case SetupFlow::State::Pairing: return "pairing";
        case SetupFlow::State::Approve: return "approve";
        case SetupFlow::State::Checking: return "checking";
        case SetupFlow::State::Done: return "done";
        case SetupFlow::State::Failed: return "failed";
    }
    return "idle";
}

const char* ProblemName(SetupProblem p) {
    switch (p) {
        case SetupProblem::None: return "";
        case SetupProblem::WifiMissing: return "wifi";
        case SetupProblem::UrlMissing:
        case SetupProblem::UrlInvalid: return "url";
        case SetupProblem::KeyMissing: return "key";
        case SetupProblem::HubInvalid: return "hub";
        case SetupProblem::CodeInvalid: return "code";
    }
    return "";
}

}  // namespace

bool IsLocalHost(std::string_view host_in) {
    std::string host = Lower(std::string(host_in));
    if (host.empty()) return false;
    if (host == "localhost") return true;
    if (host.find('.') == std::string::npos) return true;  // z. B. "owui" im Heimnetz
    auto ends = [&](std::string_view suf) {
        return host.size() > suf.size() && host.compare(host.size() - suf.size(), suf.size(), suf) == 0;
    };
    if (ends(".lan") || ends(".local") || ends(".home.arpa") || ends(".internal") || ends(".fritz.box")) return true;
    int a = -1, b = -1, c = -1, d = -1;
    char tail = 0;
    if (std::sscanf(host.c_str(), "%d.%d.%d.%d%c", &a, &b, &c, &d, &tail) == 4) {
        if (a == 10 || a == 127) return true;
        if (a == 192 && b == 168) return true;
        if (a == 172 && b >= 16 && b <= 31) return true;
        if (a == 100 && b >= 64 && b <= 127) return true;  // Tailscale/CGNAT
    }
    return false;
}

std::string NormalizeUrl(std::string_view in) {
    std::string s = Trim(in);
    if (s.empty()) return {};
    for (char c : s)
        if (std::isspace(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) < 0x20) return {};
    std::string scheme;
    size_t p = s.find("://");
    if (p != std::string::npos) {
        scheme = Lower(s.substr(0, p));
        if (scheme != "http" && scheme != "https") return {};
        s = s.substr(p + 3);
    }
    while (!s.empty() && s.back() == '/') s.pop_back();
    if (s.empty()) return {};
    size_t host_end = s.find_first_of(":/?#");
    std::string host = s.substr(0, host_end);
    if (host.empty() || host.find('@') != std::string::npos) return {};
    for (char c : host)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_')) return {};
    if (host_end != std::string::npos && s[host_end] == ':') {
        size_t port_end = s.find_first_of("/?#", host_end + 1);
        std::string port = s.substr(host_end + 1, port_end == std::string::npos ? std::string::npos : port_end - host_end - 1);
        if (!AllDigits(port) || port.size() > 5 || std::stoi(port) > 65535 || std::stoi(port) == 0) return {};
    }
    if (s.find_first_of("?#") != std::string::npos) return {};
    if (scheme.empty()) scheme = IsLocalHost(host) ? "http" : "https";
    return scheme + "://" + Lower(host) + s.substr(host.size());
}

SetupData ParseSetupForm(std::string_view body) {
    SetupData d;
    size_t pos = 0;
    while (pos <= body.size()) {
        size_t amp = body.find('&', pos);
        std::string_view pair = body.substr(pos, amp == std::string_view::npos ? std::string_view::npos : amp - pos);
        size_t eq = pair.find('=');
        std::string key = UrlDecode(pair.substr(0, eq));
        std::string val = eq == std::string_view::npos ? "" : UrlDecode(pair.substr(eq + 1));
        if (key == "ssid") d.wifi_ssid = val;
        else if (key == "pass") d.wifi_pass = val;
        else if (key == "url") d.url_primary = Trim(val);
        else if (key == "url2") d.url_secondary = Trim(val);
        else if (key == "key") d.api_key = Trim(val);
        else if (key == "hub") d.hub_url = Trim(val);
        else if (key == "code") {
            for (char c : val) if (c >= '0' && c <= '9') d.pair_code += c;  // "123 456" erlaubt
        }
        else if (key == "lang") d.lang = ParseUiLang(val.c_str());
        else if (key == "force") d.force = val == "1" || val == "on";
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return d;
}

SetupProblem ValidateSetup(SetupData& d, bool need_wifi) {
    if (need_wifi && d.wifi_ssid.empty()) return SetupProblem::WifiMissing;
    if (!d.hub_url.empty()) {
        std::string hub = NormalizeUrl(d.hub_url);
        if (hub.empty()) return SetupProblem::HubInvalid;
        d.hub_url = hub;
    }
    if (!d.pair_code.empty() || (d.url_primary.empty() && !d.hub_url.empty())) {
        if (d.hub_url.empty()) return SetupProblem::HubInvalid;
        if (!d.pair_code.empty() && d.pair_code.size() != 6) return SetupProblem::CodeInvalid;
        return SetupProblem::None;  // Adressen und Schlüssel kommen vom Hub (ohne Code: Kopplung über Konten)
    }
    if (d.url_primary.empty()) return SetupProblem::UrlMissing;
    std::string u = NormalizeUrl(d.url_primary);
    if (u.empty()) return SetupProblem::UrlInvalid;
    d.url_primary = u;
    if (!d.url_secondary.empty()) {
        std::string u2 = NormalizeUrl(d.url_secondary);
        if (u2.empty()) return SetupProblem::UrlInvalid;
        d.url_secondary = u2 == u ? "" : u2;
    }
    if (d.api_key.empty()) return SetupProblem::KeyMissing;
    return SetupProblem::None;
}

StrId SetupProblemText(SetupProblem p) {
    switch (p) {
        case SetupProblem::None: return StrId::SetupWaiting;
        case SetupProblem::WifiMissing: return StrId::SetupWifiMissing;
        case SetupProblem::UrlMissing: return StrId::SetupUrlMissing;
        case SetupProblem::UrlInvalid: return StrId::SetupUrlInvalid;
        case SetupProblem::KeyMissing: return StrId::SetupKeyMissing;
        case SetupProblem::HubInvalid: return StrId::SetupHubInvalid;
        case SetupProblem::CodeInvalid: return StrId::SetupCodeInvalid;
    }
    return StrId::SetupWaiting;
}

bool LoadStoredConfig(const Storage& s, AppConfig& cfg) {
    std::string raw = s.Get("cfg", "");
    Json j(cJSON_ParseWithLength(raw.data(), raw.size()));
    if (!cJSON_IsObject(j.get())) return false;
    std::string url = Str(j.get(), "url");
    std::string key = Str(j.get(), "key");
    if (url.empty() || key.empty()) return false;
    cfg.url_primary = url;
    cfg.url_secondary = Str(j.get(), "url2");
    cfg.api_key = key;
    cfg.hub_url = Str(j.get(), "hub");
    cfg.hub_auth = Str(j.get(), "hub_auth");
    std::string lang = Str(j.get(), "lang");
    if (!lang.empty()) cfg.lang = ParseUiLang(lang.c_str());
    return true;
}

void SaveStoredConfig(Storage& s, const AppConfig& cfg) {
    std::string out = "{\"url\":";
    Esc(out, cfg.url_primary);
    out += ",\"url2\":";
    Esc(out, cfg.url_secondary);
    out += ",\"key\":";
    Esc(out, cfg.api_key);
    out += ",\"hub\":";
    Esc(out, cfg.hub_url);
    out += ",\"hub_auth\":";
    Esc(out, cfg.hub_auth);
    out += ",\"lang\":";
    Esc(out, cfg.lang == UiLang::De ? "de" : "en");
    out += '}';
    s.Set("cfg", out);
}

std::vector<WifiCred> LoadWifi(const Storage& s) {
    std::vector<WifiCred> out;
    std::string raw = s.Get("wifi", "");
    Json j(cJSON_ParseWithLength(raw.data(), raw.size()));
    const cJSON* it = nullptr;
    cJSON_ArrayForEach(it, j.get()) {
        WifiCred w{Str(it, "ssid"), Str(it, "pass")};
        if (!w.ssid.empty()) out.push_back(std::move(w));
    }
    return out;
}

void AddWifi(Storage& s, WifiCred w) {
    if (w.ssid.empty()) return;
    auto list = LoadWifi(s);
    list.erase(std::remove_if(list.begin(), list.end(), [&](const WifiCred& o) { return o.ssid == w.ssid; }),
               list.end());
    list.insert(list.begin(), std::move(w));
    if (list.size() > 5) list.resize(5);
    std::string out = "[";
    for (size_t i = 0; i < list.size(); ++i) {
        if (i) out += ',';
        out += "{\"ssid\":";
        Esc(out, list[i].ssid);
        out += ",\"pass\":";
        Esc(out, list[i].pass);
        out += '}';
    }
    out += ']';
    s.Set("wifi", out);
}

void ForgetSetup(Storage& s) {
    s.Set("cfg", "");
    s.Set("wifi", "");
}

std::string PairRequestJson(std::string_view code, std::string_view device_name) {
    std::string out = "{\"code\":";
    Esc(out, code);
    out += ",\"name\":";
    Esc(out, device_name);
    out += '}';
    return out;
}

bool ApplyPairResponse(std::string_view json, AppConfig& cfg) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    std::string url = NormalizeUrl(Str(j.get(), "url_primary"));
    std::string key = Str(j.get(), "api_key");
    if (url.empty() || key.empty()) return false;
    cfg.url_primary = url;
    cfg.url_secondary = NormalizeUrl(Str(j.get(), "url_secondary"));
    cfg.api_key = key;
    std::string token = Str(j.get(), "hub_token");
    cfg.hub_auth = token.empty() ? "" : "Bearer " + token;
    return true;
}

bool ParsePairStart(std::string_view json, PairStart& out) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    out.device_code = Str(j.get(), "device_code");
    out.user_code = Str(j.get(), "user_code");
    const cJSON* e = cJSON_GetObjectItemCaseSensitive(j.get(), "expires_in");
    const cJSON* i = cJSON_GetObjectItemCaseSensitive(j.get(), "interval");
    out.expires_s = cJSON_IsNumber(e) ? static_cast<int>(e->valuedouble) : 600;
    out.interval_s = cJSON_IsNumber(i) ? std::max(2, std::min(30, static_cast<int>(i->valuedouble))) : 3;
    return !out.device_code.empty() && !out.user_code.empty() && out.user_code.size() <= 12;
}

std::string ApplyAccountPair(std::string_view json, const std::string& hub_url, AppConfig& cfg) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    std::string st = Str(j.get(), "status");
    if (st != "approved") return st == "pending" || st == "slow" ? st : "";
    std::string token = Str(j.get(), "hub_token");
    std::string path = Str(j.get(), "owui_path");
    if (token.empty() || path.empty() || path[0] != '/') return "";
    cfg.hub_url = hub_url;
    cfg.hub_auth = "Bearer " + token;
    cfg.url_primary = hub_url + path;   // OpenWebUI über den Hub
    cfg.url_secondary.clear();
    cfg.api_key = token;                // gilt nur am Hub, nicht an OpenWebUI
    return st;
}

bool ApplyHubMove(std::string_view json, AppConfig& cfg) {
    Json j(cJSON_ParseWithLength(json.data(), json.size()));
    const cJSON* mv = cJSON_GetObjectItemCaseSensitive(j.get(), "move");
    if (!cJSON_IsObject(mv)) return false;
    std::string path = Str(mv, "owui_path");
    const std::string bearer = "Bearer ";
    if (path.compare(0, 5, "/api/") != 0 || path.find("://") != std::string::npos) return false;   // nur am Hub
    if (cfg.hub_url.empty() || cfg.hub_auth.compare(0, bearer.size(), bearer) != 0) return false;
    std::string token = cfg.hub_auth.substr(bearer.size());
    std::string url = cfg.hub_url + path;
    if (token.empty()) return false;
    if (cfg.url_primary == url && cfg.api_key == token && cfg.url_secondary.empty()) return false;
    cfg.url_primary = url;
    cfg.url_secondary.clear();
    cfg.api_key = token;   // gilt nur am Hub
    return true;
}

// ---------------------------------------------------------------- SetupFlow

SetupFlow::SetupFlow(Platform& p, std::string device_name, bool need_wifi)
    : p_(p), name_(std::move(device_name)), need_wifi_(need_wifi) {}

SetupFlow::~SetupFlow() {
    if (req_) p_.http.Cancel(req_);
}

void SetupFlow::Set(State s, StrId msg) {
    state_ = s;
    message_ = msg;
    if (on_change) on_change();
}

void SetupFlow::SetScanResults(std::vector<std::string> ssids) {
    scan_.clear();
    for (auto& s : ssids)
        if (!s.empty() && std::find(scan_.begin(), scan_.end(), s) == scan_.end() && scan_.size() < 30)
            scan_.push_back(std::move(s));
}

std::string SetupFlow::StatusJson() const {
    std::string out = "{\"state\":\"";
    out += StateName(state_);
    out += "\",\"message\":";
    Esc(out, Tr(message_, data_.lang));
    if (state_ == State::Approve) {
        out += ",\"code\":";
        Esc(out, pair_.user_code);
    }
    out += ",\"unreachable\":";
    out += message_ == StrId::SetupUnreachable ? "true" : "false";
    out += '}';
    return out;
}

SetupFlow::Response SetupFlow::Handle(std::string_view method, std::string_view path_in, std::string_view body) {
    Response r;
    std::string_view path = path_in.substr(0, path_in.find('?'));
    if (method == "GET" && (path == "/" || path == "/index.html" || path == "/setup")) {
        r.content_type = "text/html; charset=utf-8";
        r.body = SetupPageHtml();
        return r;
    }
    if (method == "GET" && path == "/scan") {
        r.body = "{\"networks\":[";
        for (size_t i = 0; i < scan_.size(); ++i) {
            if (i) r.body += ',';
            Esc(r.body, scan_[i]);
        }
        r.body += "],\"device\":";
        Esc(r.body, name_);
        r.body += '}';
        return r;
    }
    if (method == "GET" && path == "/status") {
        r.body = StatusJson();
        return r;
    }
    if (method == "POST" && path == "/setup") {
        if (state_ == State::Joining || state_ == State::Pairing || state_ == State::Checking) {
            r.status = 409;
            r.body = StatusJson();
            return r;
        }
        SetupData d = ParseSetupForm(body);
        SetupProblem prob = ValidateSetup(d, need_wifi_);
        if (prob != SetupProblem::None) {
            r.status = 400;
            r.body = "{\"ok\":false,\"field\":\"";
            r.body += ProblemName(prob);
            r.body += "\",\"message\":";
            Esc(r.body, Tr(SetupProblemText(prob), d.lang));
            r.body += '}';
            return r;
        }
        data_ = std::move(d);
        cfg_ = AppConfig{};
        cfg_.lang = data_.lang;
        cfg_.hub_url = data_.hub_url;
        if (data_.pair_code.empty()) {
            cfg_.url_primary = data_.url_primary;
            cfg_.url_secondary = data_.url_secondary;
            cfg_.api_key = data_.api_key;
        }
        r.status = 202;
        if (need_wifi_ && join_wifi) {
            Set(State::Joining, StrId::SetupJoining);
            r.body = StatusJson();
            join_wifi(data_.wifi_ssid, data_.wifi_pass);
        } else {
            AfterWifi();
            r.body = StatusJson();
        }
        return r;
    }
    if (method == "GET") {
        // Handys prüfen mit festen Adressen, ob es Internet gibt (generate_204, hotspot-detect …):
        // Weiterleitung auf die Einrichtungsseite öffnet sie von selbst.
        r.status = 302;
        r.location = "http://192.168.4.1/";
        r.content_type = "text/plain";
        return r;
    }
    r.status = 404;
    r.body = "{\"ok\":false}";
    return r;
}

void SetupFlow::OnWifiResult(bool connected) {
    if (state_ != State::Joining) return;
    if (!connected) {
        Set(State::Failed, StrId::SetupWifiFailed);
        return;
    }
    AfterWifi();
}

void SetupFlow::AfterWifi() {
    if (!data_.pair_code.empty()) Pair();
    else if (!data_.hub_url.empty() && data_.url_primary.empty()) PairStartReq();
    else Check(0);
}

std::string SetupFlow::Note() const {
    if (state_ == State::Idle) return "";
    std::string s = Tr(message_, data_.lang);
    if (state_ == State::Approve) s += "\n" + pair_.user_code;
    return s;
}

void SetupFlow::PairStartReq() {
    Set(State::Pairing, StrId::SetupPairing);
    HttpRequest req;
    req.method = "POST";
    req.url = data_.hub_url + "/api/device/pair/start";
    req.headers = {{"Content-Type", "application/json"}, {"X-OWUI-Ink", "1"}};
    req.body = "{\"name\":";
    Esc(req.body, name_);
    req.body += '}';
    buf_.clear();
    status_ = 0;
    req_ = p_.http.Send(std::move(req), {
        [this](const HttpHead& h) { status_ = h.status; },
        [this](std::string_view d) { if (buf_.size() < 4096) buf_.append(d); },
        [this](HttpError e) {
            req_ = 0;
            if (e != HttpError::None) return Set(State::Failed, StrId::SetupHubUnreachable);
            if (status_ == 404) return Set(State::Failed, StrId::SetupNeedCode);  // Hub ohne Konten
            if (status_ != 200 || !ParsePairStart(buf_, pair_)) return Set(State::Failed, StrId::SetupHubUnreachable);
            int64_t now = p_.system.NowMs();
            pair_until_ = now + int64_t(pair_.expires_s) * 1000;
            poll_at_ = now + int64_t(pair_.interval_s) * 1000;
            account_ = true;
            Set(State::Approve, StrId::SetupApprove);
        }});
}

void SetupFlow::Tick() {
    if (state_ != State::Approve || req_) return;
    int64_t now = p_.system.NowMs();
    if (now > pair_until_) return Set(State::Failed, StrId::SetupCodeExpired);
    if (now >= poll_at_) PairPoll();
}

void SetupFlow::PairPoll() {
    HttpRequest req;
    req.method = "POST";
    req.url = data_.hub_url + "/api/device/pair/poll";
    req.headers = {{"Content-Type", "application/json"}, {"X-OWUI-Ink", "1"}};
    req.body = "{\"device_code\":";
    Esc(req.body, pair_.device_code);
    req.body += '}';
    buf_.clear();
    status_ = 0;
    poll_at_ = p_.system.NowMs() + int64_t(pair_.interval_s) * 1000;
    req_ = p_.http.Send(std::move(req), {
        [this](const HttpHead& h) { status_ = h.status; },
        [this](std::string_view d) { if (buf_.size() < 4096) buf_.append(d); },
        [this](HttpError e) {
            req_ = 0;
            if (e != HttpError::None) return;  // Netz kurz weg: beim nächsten Mal wieder fragen
            if (status_ == 410) return Set(State::Failed, StrId::SetupCodeExpired);
            if (status_ != 200) return;
            if (ApplyAccountPair(buf_, data_.hub_url, cfg_) == "approved") Check(0);
        }});
}

void SetupFlow::Pair() {
    Set(State::Pairing, StrId::SetupPairing);
    HttpRequest req;
    req.method = "POST";
    req.url = data_.hub_url + "/api/device/pair";
    req.headers = {{"Content-Type", "application/json"}, {"X-OWUI-Ink", "1"}};
    req.body = PairRequestJson(data_.pair_code, name_);
    buf_.clear();
    status_ = 0;
    req_ = p_.http.Send(std::move(req), {
        [this](const HttpHead& h) { status_ = h.status; },
        [this](std::string_view d) { if (buf_.size() < 16384) buf_.append(d); },
        [this](HttpError e) {
            req_ = 0;
            if (e != HttpError::None) return Set(State::Failed, StrId::SetupHubUnreachable);
            if (status_ == 200 && ApplyPairResponse(buf_, cfg_)) return Check(0);
            Set(State::Failed, status_ == 404 || status_ == 403 || status_ == 410 || status_ == 429
                                   ? StrId::SetupCodeWrong : StrId::SetupHubUnreachable);
        }});
}

void SetupFlow::Check(size_t which) {
    // Schlüssel gegen OpenWebUI prüfen; unterwegs-Adresse als Ersatz, wenn die Heimadresse nicht antwortet
    const std::string& base = which == 0 ? cfg_.url_primary : cfg_.url_secondary;
    Set(State::Checking, StrId::SetupChecking);
    HttpRequest req;
    req.url = base + "/api/models";
    req.headers = {{"Authorization", "Bearer " + cfg_.api_key}};
    status_ = 0;
    req_ = p_.http.Send(std::move(req), {
        [this](const HttpHead& h) { status_ = h.status; },
        nullptr,
        [this, which](HttpError e) {
            req_ = 0;
            if (e == HttpError::None && status_ == 200) return Finish();
            // Über Konten gekoppelt: fehlt im Hub noch der Zugang (401), ist die Kopplung trotzdem gültig –
            // das Gerät sagt es nach dem Start mit Lösungsweg.
            if (account_ && e == HttpError::None && status_ == 401) return Finish();
            if (e == HttpError::None && (status_ == 401 || status_ == 403))
                return Set(State::Failed, StrId::SetupKeyInvalid);
            if (which == 0 && !cfg_.url_secondary.empty()) return Check(1);
            if (data_.force) return Finish();  // z. B. Heimadresse, während das Gerät woanders ist
            Set(State::Failed, StrId::SetupUnreachable);
        }});
}

void SetupFlow::Finish() {
    SaveStoredConfig(p_.storage, cfg_);
    if (!data_.wifi_ssid.empty()) AddWifi(p_.storage, {data_.wifi_ssid, data_.wifi_pass});
    Set(State::Done, StrId::SetupDone);
}

}  // namespace owui
