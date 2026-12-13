// Ersteinrichtung: Formular, Adressen, gespeicherte Verbindung, Kopplung und Ablauf.
#include "owui/provisioning.h"

#include "../fakes/fake_platform.h"
#include "check.h"

using namespace owui;
using namespace owui::fake;

static bool Contains(const std::string& s, const char* sub) { return s.find(sub) != std::string::npos; }

static void TestNormalizeUrl() {
    CHECK_EQ(NormalizeUrl("owui.lan:8080/"), std::string("http://owui.lan:8080"));
    CHECK_EQ(NormalizeUrl(" 192.168.1.10:3000 "), std::string("http://192.168.1.10:3000"));
    CHECK_EQ(NormalizeUrl("owui.example.org"), std::string("https://owui.example.org"));
    CHECK_EQ(NormalizeUrl("HTTPS://Owui.Example.org/"), std::string("https://owui.example.org"));
    CHECK_EQ(NormalizeUrl("http://owui.example.org/sub/"), std::string("http://owui.example.org/sub"));
    CHECK_EQ(NormalizeUrl("http://open-webui"), std::string("http://open-webui"));
    CHECK_EQ(NormalizeUrl("ftp://x.org"), std::string());
    CHECK_EQ(NormalizeUrl("http://"), std::string());
    CHECK_EQ(NormalizeUrl("http://a b.org"), std::string());
    CHECK_EQ(NormalizeUrl("http://user@evil.org"), std::string());
    CHECK_EQ(NormalizeUrl("owui.lan:99999"), std::string());
    CHECK_EQ(NormalizeUrl("owui.lan:abc"), std::string());
    CHECK_EQ(NormalizeUrl("https://x.org/?a=1"), std::string());
    CHECK(IsLocalHost("10.0.0.5"));
    CHECK(IsLocalHost("172.20.1.1"));
    CHECK(!IsLocalHost("172.32.1.1"));
    CHECK(IsLocalHost("nas.fritz.box"));
    CHECK(IsLocalHost("100.101.1.2"));
    CHECK(!IsLocalHost("8.8.8.8"));
}

static void TestForm() {
    SetupData d = ParseSetupForm("ssid=Mein+WLAN&pass=p%26w%3D1&url=owui.lan%3A8080&url2=&key=sk-1&lang=en&code=");
    CHECK_EQ(d.wifi_ssid, std::string("Mein WLAN"));
    CHECK_EQ(d.wifi_pass, std::string("p&w=1"));
    CHECK(d.lang == UiLang::En);
    CHECK(ValidateSetup(d) == SetupProblem::None);
    CHECK_EQ(d.url_primary, std::string("http://owui.lan:8080"));

    SetupData h = ParseSetupForm("ssid=x&hub=192.168.1.20%3A8810&code=123+456");
    CHECK_EQ(h.pair_code, std::string("123456"));
    CHECK(ValidateSetup(h) == SetupProblem::None);
    CHECK_EQ(h.hub_url, std::string("http://192.168.1.20:8810"));

    SetupData e1 = ParseSetupForm("pass=x&url=a.lan&key=k");
    CHECK(ValidateSetup(e1) == SetupProblem::WifiMissing);
    CHECK(ValidateSetup(e1, false) == SetupProblem::None);
    SetupData e2 = ParseSetupForm("ssid=x&key=k");
    CHECK(ValidateSetup(e2) == SetupProblem::UrlMissing);
    SetupData e3 = ParseSetupForm("ssid=x&url=ftp%3A%2F%2Fa&key=k");
    CHECK(ValidateSetup(e3) == SetupProblem::UrlInvalid);
    SetupData e4 = ParseSetupForm("ssid=x&url=a.lan");
    CHECK(ValidateSetup(e4) == SetupProblem::KeyMissing);
    SetupData e5 = ParseSetupForm("ssid=x&hub=h.lan&code=12");
    CHECK(ValidateSetup(e5) == SetupProblem::CodeInvalid);
    SetupData e6 = ParseSetupForm("ssid=x&code=123456");
    CHECK(ValidateSetup(e6) == SetupProblem::HubInvalid);
    SetupData e7 = ParseSetupForm("ssid=x&url=a.lan&url2=a.lan&key=k");
    CHECK(ValidateSetup(e7) == SetupProblem::None);
    CHECK(e7.url_secondary.empty());  // gleiche Adresse zweimal ist keine Ersatzadresse
}

static void TestStoredConfig() {
    FakeStorage s;
    AppConfig c;
    CHECK(!LoadStoredConfig(s, c));
    c.url_primary = "http://owui.lan:8080";
    c.url_secondary = "https://owui.example.org";
    c.api_key = "sk-\"quote\"";
    c.hub_url = "http://hub.lan:8810";
    c.hub_auth = "Bearer t1";
    c.lang = UiLang::En;
    SaveStoredConfig(s, c);
    AppConfig l;
    CHECK(LoadStoredConfig(s, l));
    CHECK_EQ(l.url_primary, c.url_primary);
    CHECK_EQ(l.url_secondary, c.url_secondary);
    CHECK_EQ(l.api_key, c.api_key);
    CHECK_EQ(l.hub_url, c.hub_url);
    CHECK_EQ(l.hub_auth, c.hub_auth);
    CHECK(l.lang == UiLang::En);

    for (int i = 0; i < 7; ++i) AddWifi(s, {"net" + std::to_string(i), "pw"});
    AddWifi(s, {"net3", "neu"});
    auto w = LoadWifi(s);
    CHECK_EQ(w.size(), size_t{5});
    CHECK_EQ(w[0].ssid, std::string("net3"));
    CHECK_EQ(w[0].pass, std::string("neu"));
    CHECK_EQ(w[1].ssid, std::string("net6"));

    ForgetSetup(s);
    CHECK(!LoadStoredConfig(s, l));
    CHECK(LoadWifi(s).empty());
}

static void TestPairing() {
    CHECK(Contains(PairRequestJson("123456", "OWUI Ink \"4F\""), "\"name\":\"OWUI Ink \\\"4F\\\"\""));
    AppConfig c;
    CHECK(!ApplyPairResponse("{\"api_key\":\"k\"}", c));
    CHECK(ApplyPairResponse(R"({"url_primary":"owui.lan:3000","url_secondary":"","api_key":"sk-x","hub_token":"abc"})", c));
    CHECK_EQ(c.url_primary, std::string("http://owui.lan:3000"));
    CHECK_EQ(c.hub_auth, std::string("Bearer abc"));
}

static void TestFlowManual() {
    FakePlatform f;
    SetupFlow flow(f.platform, "OWUI Ink 4F2A");
    std::string joined;
    flow.join_wifi = [&](const std::string& s, const std::string& p) { joined = s + "/" + p; };
    flow.SetScanResults({"Heim", "Heim", "", "Nachbar"});

    auto page = flow.Handle("GET", "/", "");
    CHECK(Contains(page.content_type, "text/html"));
    CHECK(Contains(page.body, "name=\"ssid\""));
    auto scan = flow.Handle("GET", "/scan", "");
    CHECK_EQ(scan.body, std::string(R"({"networks":["Heim","Nachbar"],"device":"OWUI Ink 4F2A"})"));
    auto probe = flow.Handle("GET", "/generate_204", "");
    CHECK_EQ(probe.status, 302);
    CHECK_EQ(probe.location, std::string("http://192.168.4.1/"));

    auto bad = flow.Handle("POST", "/setup", "ssid=Heim&url=owui.lan");
    CHECK_EQ(bad.status, 400);
    CHECK(Contains(bad.body, "\"field\":\"key\""));
    CHECK(flow.state() == SetupFlow::State::Idle);

    auto ok = flow.Handle("POST", "/setup", "ssid=Heim&pass=geheim&url=owui.lan:8080&url2=owui.example.org&key=sk-1");
    CHECK_EQ(ok.status, 202);
    CHECK_EQ(joined, std::string("Heim/geheim"));
    CHECK(flow.state() == SetupFlow::State::Joining);
    CHECK_EQ(flow.Handle("POST", "/setup", "ssid=x").status, 409);  // läuft schon

    flow.OnWifiResult(true);
    CHECK(flow.state() == SetupFlow::State::Checking);
    auto* m = f.http.Find("/api/models");
    CHECK(m && m->req.url == "http://owui.lan:8080/api/models");
    CHECK(m && m->header("Authorization") == "Bearer sk-1");
    // Heimadresse antwortet nicht → Adresse für unterwegs
    if (m) f.http.Respond(m->id, 0, "", {}, HttpError::Connect);
    m = f.http.Find("/api/models");
    CHECK(m && m->req.url == "https://owui.example.org/api/models");
    if (m) f.http.Respond(m->id, 200, "application/json", {"{\"data\":[]}"});
    CHECK(flow.state() == SetupFlow::State::Done);
    CHECK(Contains(flow.StatusJson(), "\"state\":\"done\""));
    AppConfig l;
    CHECK(LoadStoredConfig(f.storage, l));
    CHECK_EQ(l.api_key, std::string("sk-1"));
    CHECK_EQ(LoadWifi(f.storage).at(0).ssid, std::string("Heim"));
}

static void TestFlowFailures() {
    FakePlatform f;
    SetupFlow flow(f.platform, "OWUI Ink");
    flow.join_wifi = [](const std::string&, const std::string&) {};
    flow.Handle("POST", "/setup", "ssid=Heim&url=owui.lan&key=sk-falsch");
    flow.OnWifiResult(false);
    CHECK(flow.state() == SetupFlow::State::Failed);
    CHECK(flow.message() == StrId::SetupWifiFailed);

    // erneut, Schlüssel falsch
    flow.Handle("POST", "/setup", "ssid=Heim&url=owui.lan&key=sk-falsch");
    flow.OnWifiResult(true);
    auto* m = f.http.Find("/api/models");
    if (m) f.http.Respond(m->id, 401, "application/json", {"{}"});
    CHECK(flow.message() == StrId::SetupKeyInvalid);

    // nicht erreichbar → Hinweis, mit force trotzdem speichern
    flow.Handle("POST", "/setup", "ssid=Heim&url=owui.lan&key=sk-1");
    flow.OnWifiResult(true);
    m = f.http.Find("/api/models");
    if (m) f.http.Respond(m->id, 0, "", {}, HttpError::Timeout);
    CHECK(flow.message() == StrId::SetupUnreachable);
    CHECK(Contains(flow.StatusJson(), "\"unreachable\":true"));
    AppConfig l;
    CHECK(!LoadStoredConfig(f.storage, l));
    flow.Handle("POST", "/setup", "ssid=Heim&url=owui.lan&key=sk-1&force=1");
    flow.OnWifiResult(true);
    m = f.http.Find("/api/models");
    if (m) f.http.Respond(m->id, 0, "", {}, HttpError::Timeout);
    CHECK(flow.state() == SetupFlow::State::Done);
    CHECK(LoadStoredConfig(f.storage, l));
}

static void TestFlowHub() {
    FakePlatform f;
    SetupFlow flow(f.platform, "OWUI Ink 4F2A", /*need_wifi=*/false);
    auto r = flow.Handle("POST", "/setup", "hub=hub.lan:8810&code=654321&lang=de");
    CHECK_EQ(r.status, 202);
    CHECK(flow.state() == SetupFlow::State::Pairing);
    auto* p = f.http.Find("/api/device/pair");
    CHECK(p && p->req.url == "http://hub.lan:8810/api/device/pair");
    CHECK(p && Contains(p->req.body, "\"code\":\"654321\""));
    CHECK(p && p->header("X-OWUI-Ink") == "1");
    if (p) f.http.Respond(p->id, 403, "application/json", {"{}"});
    CHECK(flow.message() == StrId::SetupCodeWrong);

    flow.Handle("POST", "/setup", "hub=hub.lan:8810&code=111111");
    p = f.http.Find("/api/device/pair");
    if (p) f.http.Respond(p->id, 200, "application/json",
                          {R"({"url_primary":"http://owui.lan:3000","api_key":"sk-hub","hub_token":"tok"})"});
    CHECK(flow.state() == SetupFlow::State::Checking);
    auto* m = f.http.Find("/api/models");
    CHECK(m && m->header("Authorization") == "Bearer sk-hub");
    if (m) f.http.Respond(m->id, 200, "application/json", {"{\"data\":[]}"});
    CHECK(flow.state() == SetupFlow::State::Done);
    AppConfig l;
    CHECK(LoadStoredConfig(f.storage, l));
    CHECK_EQ(l.hub_url, std::string("http://hub.lan:8810"));
    CHECK_EQ(l.hub_auth, std::string("Bearer tok"));
    CHECK(LoadWifi(f.storage).empty());
}

static void TestFlowCancelOnDestroy() {
    FakePlatform f;
    {
        SetupFlow flow(f.platform, "x", false);
        flow.Handle("POST", "/setup", "url=a.lan&key=k");
    }
    CHECK(f.http.reqs.back().cancelled);
}

int main() {
    TestNormalizeUrl();
    TestForm();
    TestStoredConfig();
    TestPairing();
    TestFlowManual();
    TestFlowFailures();
    TestFlowHub();
    TestFlowCancelOnDestroy();
    TEST_MAIN_END();
}
