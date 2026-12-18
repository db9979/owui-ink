// Abgleich mit dem Hub: Einstellungen aus der Ferne, Gerätebericht, Wörter vergessen.
#include <string>

#include "owui/hub_sync.h"
#include "owui/word_suggest.h"
#include "../fakes/fake_platform.h"
#include "check.h"

using namespace owui;

static void TestSettings() {
    DeviceSettings s;
    int64_t rev = 0;
    // Teilweise: nur Licht und Schrift
    CHECK(ApplyHubSettings(R"({"rev":3,"settings":{"light":70,"font":2}})", s, rev));
    CHECK_EQ(s.light, 70);
    CHECK_EQ(s.font, 2);
    CHECK_EQ(s.volume, 60);
    CHECK_EQ(rev, 3);
    // gleicher rev: am Gerät geänderte Werte bleiben
    s.light = 10;
    CHECK(!ApplyHubSettings(R"({"rev":3,"settings":{"light":70}})", s, rev));
    CHECK_EQ(s.light, 10);
    // neuer rev, Werte begrenzt, falsche Typen ignoriert
    CHECK(ApplyHubSettings(R"({"rev":4,"settings":{"light":500,"warmth":"x","light_off_s":60,"sleep_min":15,"dock_light":false,"deep_standby":true}})", s, rev));
    CHECK_EQ(s.light, 100);
    CHECK_EQ(s.warmth, 40);
    CHECK_EQ(s.light_off_s, 60);
    CHECK_EQ(s.sleep_min, 15);
    CHECK(!s.dock_light);
    CHECK(s.deep_standby);
    // nichts gesetzt im Hub / kaputt
    CHECK(!ApplyHubSettings(R"({"rev":0,"settings":null})", s, rev));
    CHECK(!ApplyHubSettings("kaputt", s, rev));
    CHECK(!ApplyHubSettings("", s, rev));
    CHECK_EQ(rev, 4);
    // Rundreise über das eigene JSON
    DeviceSettings t;
    int64_t r2 = 0;
    CHECK(ApplyHubSettings("{\"rev\":1,\"settings\":" + DeviceSettingsJson(s) + "}", t, r2));
    CHECK_EQ(t.light, s.light);
    CHECK_EQ(t.sleep_min, s.sleep_min);
    CHECK(t.dock_light == s.dock_light);
    CHECK(t.deep_standby);
    // Standard-Assistent
    std::string model = "alt";
    CHECK(ApplyHubSettings(R"({"rev":2,"settings":{"model":"ink"}})", t, r2, &model));
    CHECK_EQ(model, std::string("ink"));
    CHECK(ApplyHubSettings(R"({"rev":3,"settings":{"light":10}})", t, r2, &model));
    CHECK_EQ(model, std::string(""));  // nicht gesetzt = nichts ändern
}

static void TestReportAndForget() {
    WordSuggest w;
    w.Learn("Kiwix \"Zitat\" Kiwix Heidelberg");
    DeviceSettings s;
    std::string j = DeviceReportJson("0.11.0", s, w);
    CHECK(j.find("\"version\":\"0.11.0\"") != std::string::npos);
    CHECK(j.find("[\"Kiwix\",2]") != std::string::npos);
    CHECK(j.find("[\"Heidelberg\",1]") != std::string::npos);
    CHECK(j.find("\"pairs\":") != std::string::npos);
    CHECK(j.find("\"light\":30") != std::string::npos);
    CHECK(j.find("model") == std::string::npos);
    std::string jm = DeviceReportJson("0.14.0", s, w, "ink-\"x");
    CHECK(jm.find("\"start_tiles\":31,\"tz\":\"CET-1CEST,M3.5.0,M10.5.0/3\",\"model\":\"ink-\\\"x\"}") != std::string::npos);
    // Startbildschirm aus dem Hub, begrenzt
    {
        int64_t r3 = 0;
        DeviceSettings st;
        CHECK(ApplyHubSettings(R"({"rev":1,"settings":{"start_recent":9,"start_tiles":5}})", st, r3));
        CHECK_EQ(st.start_recent, 4);
        CHECK_EQ(st.start_tiles, 5);
        CHECK(ApplyHubSettings(R"({"rev":2,"settings":{"start_tiles":-3}})", st, r3));
        CHECK_EQ(st.start_tiles, 0);
        // Zeitzone: nur gültige POSIX-TZ
        CHECK(ApplyHubSettings(R"({"rev":3,"settings":{"tz":"GMT0BST,M3.5.0/1,M10.5.0"}})", st, r3));
        CHECK_EQ(st.tz, std::string("GMT0BST,M3.5.0/1,M10.5.0"));
        CHECK(ApplyHubSettings(R"({"rev":4,"settings":{"tz":"x;rm -rf"}})", st, r3));
        CHECK_EQ(st.tz, std::string("GMT0BST,M3.5.0/1,M10.5.0"));
    }
    // Zustand für die Statusanzeige im Hub
    {
        ReportStatus rs;
        rs.battery = 81;
        rs.docked = true;
        rs.online = true;
        rs.screen = "reader";
        rs.book = "Faust \"I\"";
        std::string js = DeviceReportJson("1", s, w, {}, &rs);
        CHECK(js.find("\"status\":{\"battery\":81,\"charging\":false,\"docked\":true") != std::string::npos);
        CHECK(js.find("\"screen\":\"reader\"") != std::string::npos);
        CHECK(js.find("\"book\":\"Faust \\\"I\\\"\",\"update\":{}}}") != std::string::npos);
        rs.update_offer = "0.36.0";
        rs.updated_from = "0.34.2";
        js = DeviceReportJson("1", s, w, {}, &rs);
        CHECK(js.find("\"update\":{\"offer\":\"0.36.0\",\"from\":\"0.34.2\"}}}") != std::string::npos);
    }
    // Bildschirmbild: Anforderung und Kodierung
    CHECK(WantsSnapshot(R"({"forget":[],"snapshot":true})"));
    CHECK(!WantsSnapshot(R"({"snapshot":false})"));
    CHECK(!WantsSnapshot("kaputt"));
    {
        std::vector<uint8_t> px(600, 0xFF);   // 2 Zeilen à 300, Stride 300
        px[0] = 0x00;
        px[299] = 0x80;
        std::string rle = EncodeGray4Rle(px.data(), 300, 2, 300);
        // 1×0, 255×15, 43×15 → erst 1×0, dann 255×15, 43×15, 1×8, 300×15 = 255+45
        size_t n = 0;
        bool ok = true;
        for (size_t i = 0; i + 1 < rle.size(); i += 2) {
            n += static_cast<uint8_t>(rle[i]);
            ok &= static_cast<uint8_t>(rle[i]) >= 1 && static_cast<uint8_t>(rle[i + 1]) <= 15;
        }
        CHECK(ok);
        CHECK_EQ(n, size_t{600});
        CHECK_EQ(static_cast<uint8_t>(rle[1]), uint8_t{0});
        CHECK(EncodeGray4Rle(nullptr, 3, 3, 3).empty());
    }
    // Mitteilungen aus dem Hub
    int64_t r2 = 0;
    DeviceSettings m;
    CHECK(ApplyHubSettings(R"({"rev":9,"settings":{"inbox":false,"inbox_min":999}})", m, r2));
    CHECK(!m.inbox);
    CHECK_EQ(m.inbox_min, 240);

    ForgetRequest f = ParseForgetRequest(R"({"forget":["Kiwix","",3],"forget_all":false})");
    CHECK_EQ(f.words.size(), size_t(1));
    CHECK(!f.all);
    CHECK(w.Forget(f.words[0]));
    CHECK(DeviceReportJson("x", s, w).find("Kiwix") == std::string::npos);
    f = ParseForgetRequest(R"({"forget_all":true})");
    CHECK(f.all && f.words.empty());
    f = ParseForgetRequest("{}");
    CHECK(!f.all && f.words.empty());
}

// Update-Stand für den Hub aus den NVS-Merkern
static void TestUpdateStatus() {
    fake::FakeStorage sto;
    ReportStatus a;
    FillUpdateStatus(a, "0.35.0", sto, false);
    CHECK(a.update_failed.empty() && a.updated_from.empty());  // nie aktualisiert
    sto.Set("ota_try", "0.35.0");
    sto.Set("ota_from", "0.34.2");
    ReportStatus b;
    FillUpdateStatus(b, "0.35.0", sto, false);
    CHECK(b.updated_from == "0.34.2" && b.update_failed.empty());
    // Download läuft noch: kein Fehlschlag
    sto.Set("ota_try", "0.36.0");
    sto.Set("ota_from", "0.35.0");
    ReportStatus c;
    FillUpdateStatus(c, "0.35.0", sto, true);
    CHECK(c.update_failed.empty() && c.updated_from.empty());
    // nach dem Neustart wieder die alte Version: Rückfall
    ReportStatus d;
    FillUpdateStatus(d, "0.35.0", sto, false);
    CHECK(d.update_failed == "0.36.0" && d.update_reason == "rollback");
    // Grund gemerkt
    sto.Set("ota_fail", "0.36.0\nSignatur ungültig");
    ReportStatus e;
    FillUpdateStatus(e, "0.35.0", sto, false);
    CHECK(e.update_failed == "0.36.0" && e.update_reason == "Signatur ungültig");
    // per Kabel Neueres aufgespielt: kein Fehlschlag mehr
    ReportStatus f;
    FillUpdateStatus(f, "0.37.0", sto, false);
    CHECK(f.update_failed.empty());
}

int main() {
    TestSettings();
    TestUpdateStatus();
    TestReportAndForget();
    TEST_MAIN_END();
}
