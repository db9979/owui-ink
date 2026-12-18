// Geräteeinstellungen speichern/laden und die Regeln für Licht und Standby.
#include "owui/device_settings.h"
#include "check.h"
#include "../fakes/fake_platform.h"

using namespace owui;

static void TestLoadSave() {
    owui::fake::FakeStorage st;
    DeviceSettings d;
    d.Load(st);  // leer: Vorgaben
    CHECK_EQ(d.volume, 60);
    CHECK_EQ(d.font, 1);
    d.volume = 80; d.light = 55; d.warmth = 90; d.light_off_s = 60; d.font = 2; d.sleep_min = 0; d.dock_light = false;
    d.Save(st);
    DeviceSettings e;
    e.Load(st);
    CHECK_EQ(e.volume, 80);
    CHECK_EQ(e.light, 55);
    CHECK_EQ(e.warmth, 90);
    CHECK_EQ(e.light_off_s, 60);
    CHECK_EQ(e.font, 2);
    CHECK_EQ(e.sleep_min, 0);
    CHECK(!e.dock_light);
    CHECK(!e.deep_standby);
    d.deep_standby = true;
    d.Save(st);
    e.Load(st);
    CHECK(e.deep_standby);
    // kaputte oder unsinnige Werte
    st.Set("volume", "abc");
    st.Set("light", "250");
    st.Set("font", "-3");
    e.Load(st);
    CHECK_EQ(e.volume, 60);
    CHECK_EQ(e.light, 100);
    CHECK_EQ(e.font, 0);
}

static void TestPowerPolicy() {
    DeviceSettings d;
    d.light = 40; d.light_off_s = 30; d.sleep_min = 5;
    PowerPolicy p(d);
    p.Activity(0);
    CHECK_EQ(p.LightLevel(10000), 40);
    CHECK_EQ(p.LightLevel(31000), 0);   // Akku: Licht aus nach 30 s
    CHECK(!p.ShouldSleep(299000));
    CHECK(p.ShouldSleep(300000));       // Standby nach 5 Min
    p.SetBusy(true);                    // Antwort läuft: weder Licht aus noch Standby
    CHECK_EQ(p.LightLevel(400000), 40);
    CHECK(!p.ShouldSleep(400000));
    p.SetBusy(false);
    p.SetDocked(true);                  // angedockt: Licht bleibt, kein Standby
    CHECK_EQ(p.LightLevel(400000), 40);
    CHECK(!p.ShouldSleep(400000));
    d.dock_light = false;
    CHECK_EQ(p.LightLevel(400000), 0);
    p.SetDocked(false);
    p.Sleep();
    CHECK(p.asleep());
    CHECK_EQ(p.LightLevel(400000), 0);
    CHECK(!p.ShouldSleep(900000));
    p.Activity(900000);                 // Taste weckt
    CHECK(!p.asleep());
    CHECK_EQ(p.LightLevel(900000), 40);
    d.light = 0;                        // Licht ganz aus
    CHECK_EQ(p.LightLevel(900000), 0);
}

static void TestActiveAndMeter() {
    DeviceSettings d;
    PowerPolicy p(d);
    p.Activity(0);
    CHECK(p.Active(29000));
    CHECK(!p.Active(31000));            // 30 s ohne Bedienung: Takt darf sinken
    p.SetBusy(true);
    CHECK(p.Active(100000));
    p.SetBusy(false);
    p.Sleep();
    CHECK(!p.Active(100000));
    CHECK(std::string(PowerModeName(PowerMode::Standby)) == "standby");

    PowerMeter m;
    m.Sample(PowerMode::Active, -150, true, 0);
    m.Sample(PowerMode::Active, -50, true, 20000);  // 20 s mit 150 mA
    m.Sample(PowerMode::Idle, -50, true, 40000);    // 20 s mit 50 mA, beides „aktiv“
    m.Sample(PowerMode::Standby, -5, false, 60000); // 20 s Idle mit 50 mA; danach am USB: zählt nicht
    m.Sample(PowerMode::Standby, -5, true, 90000);
    m.Sample(PowerMode::Standby, -5, true, 95000);  // nur 5 s Standby: zu kurz
    auto u = m.Take();
    CHECK_EQ(u.size(), size_t(2));
    CHECK(u[0].mode == PowerMode::Active && u[0].avg_ma == 100 && u[0].seconds == 40);
    CHECK(u[1].mode == PowerMode::Idle && u[1].avg_ma == 50 && u[1].seconds == 20);
    CHECK(m.Take().empty());                         // zurückgesetzt
    m.Sample(PowerMode::Standby, -5, true, 95000 + 31 * 60000);  // Lücke über 30 min (Neustart): nicht zählen
    CHECK(m.Take().empty());
}

int main() {
    TestLoadSave();
    TestPowerPolicy();
    TestActiveAndMeter();
    TEST_MAIN_END();
}
