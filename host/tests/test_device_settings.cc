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

int main() {
    TestLoadSave();
    TestPowerPolicy();
    TEST_MAIN_END();
}
