#include "owui/net_policy.h"

#include "check.h"

using namespace owui;

static void TestSelectLink() {
    LinkState s;
    CHECK(SelectLink(NetMode::Auto, s) == NetLink::None);
    s.wifi_up = true;
    CHECK(SelectLink(NetMode::Auto, s) == NetLink::Wifi);
    s.cellular_up = true;
    CHECK(SelectLink(NetMode::Auto, s) == NetLink::Wifi);
    s.wifi_healthy = false;  // WLAN da, aber Instanz antwortet nicht → 4G
    CHECK(SelectLink(NetMode::Auto, s) == NetLink::Cellular);
    s.cellular_up = false;   // ohne 4G lieber das kranke WLAN als nichts
    CHECK(SelectLink(NetMode::Auto, s) == NetLink::Wifi);
    s.wifi_up = false; s.cellular_up = true;
    CHECK(SelectLink(NetMode::Auto, s) == NetLink::Cellular);
    CHECK(SelectLink(NetMode::WifiOnly, s) == NetLink::None);
    CHECK(SelectLink(NetMode::CellularOnly, s) == NetLink::Cellular);
    s.wifi_up = true; s.cellular_up = false;
    CHECK(SelectLink(NetMode::CellularOnly, s) == NetLink::None);
}

static void TestUrlSelector() {
    UrlSelector single("http://owui.lan", "");
    single.ReportFailure(NetLink::Wifi); single.ReportFailure(NetLink::Wifi);
    CHECK_EQ(single.Current(NetLink::Cellular), std::string("http://owui.lan"));

    UrlSelector u("http://owui.lan:8080", "https://owui.example.org");
    CHECK_EQ(u.Current(NetLink::Wifi), std::string("http://owui.lan:8080"));
    CHECK_EQ(u.Current(NetLink::Cellular), std::string("https://owui.example.org"));
    u.ReportFailure(NetLink::Wifi);
    u.ReportSuccess(NetLink::Wifi);   // Erfolg setzt den Zähler zurück
    u.ReportFailure(NetLink::Wifi);
    CHECK_EQ(u.Current(NetLink::Wifi), std::string("http://owui.lan:8080"));
    u.ReportFailure(NetLink::Wifi);
    CHECK_EQ(u.Current(NetLink::Wifi), std::string("https://owui.example.org"));
    u.ReportFailure(NetLink::Cellular);  // 4G-Fehler ändern die WLAN-Wahl nicht
    u.OnLinkChanged();
    CHECK_EQ(u.Current(NetLink::Wifi), std::string("http://owui.lan:8080"));
}

static void TestTransferPolicy() {
    CHECK(!MakeTransferPolicy(NetLink::Wifi, DataSaver::Auto).saving);
    auto c = MakeTransferPolicy(NetLink::Cellular, DataSaver::Auto);
    CHECK(c.saving);
    CHECK_EQ(c.opus_bitrate, 16000);
    CHECK_EQ(c.max_image_width, 652);
    CHECK(!c.prefetch_images);
    CHECK(!c.background_sync);
    CHECK(!MakeTransferPolicy(NetLink::Cellular, DataSaver::Off).saving);
    CHECK(MakeTransferPolicy(NetLink::Wifi, DataSaver::On).saving);
}

static void TestDataUsage() {
    DataUsage d;
    d.Add(NetLink::Wifi, 1000, 202612);
    CHECK_EQ(d.used(202612), uint64_t{0});  // WLAN zählt nicht
    d.set_limit(1000);
    d.Add(NetLink::Cellular, 500, 202612);
    CHECK(d.TakeWarning() == DataUsage::Warn::None);
    d.Add(NetLink::Cellular, 300, 202612);
    CHECK(d.TakeWarning() == DataUsage::Warn::Near);
    CHECK(d.TakeWarning() == DataUsage::Warn::None);  // nur einmal
    d.Add(NetLink::Cellular, 250, 202612);
    CHECK(d.limit_reached());
    CHECK(d.TakeWarning() == DataUsage::Warn::Reached);
    CHECK(d.TakeWarning() == DataUsage::Warn::None);
    d.Add(NetLink::Cellular, 10, 202701);  // neuer Monat
    CHECK_EQ(d.used(202701), uint64_t{10});
    CHECK_EQ(d.used(202612), uint64_t{0});
    CHECK(!d.limit_reached());
    DataUsage r;
    r.Restore(202701, 42);
    CHECK_EQ(r.used(202701), uint64_t{42});
}

int main() {
    TestSelectLink();
    TestUrlSelector();
    TestTransferPolicy();
    TestDataUsage();
    TEST_MAIN_END();
}
