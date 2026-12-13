// Bluetooth-Tastatur: Berichte → Text und Tasten (QWERTZ und US).
#include "owui/hid_keyboard.h"

#include "check.h"

using namespace owui;

static std::string Type(HidKeyboard& kb, uint8_t mods, uint8_t code) {
    uint8_t down[8] = {mods, 0, code, 0, 0, 0, 0, 0};
    uint8_t up[8] = {};
    auto ev = kb.Report(down, 8);
    kb.Report(up, 8);
    if (ev.size() != 1 || ev[0].key != HidKey::Text) return "<keine>";
    return ev[0].text;
}

static void TestGerman() {
    HidKeyboard kb(UiLang::De);
    CHECK_EQ(Type(kb, 0, 0x1C), std::string("z"));  // QWERTZ: Y-Position ist z
    CHECK_EQ(Type(kb, 0, 0x1D), std::string("y"));
    CHECK_EQ(Type(kb, 0x02, 0x04), std::string("A"));
    CHECK_EQ(Type(kb, 0, 0x2F), std::string("ü"));
    CHECK_EQ(Type(kb, 0x20, 0x34), std::string("Ä"));
    CHECK_EQ(Type(kb, 0, 0x2D), std::string("ß"));
    CHECK_EQ(Type(kb, 0x02, 0x24), std::string("/"));
    CHECK_EQ(Type(kb, 0x40, 0x14), std::string("@"));  // AltGr+Q
    CHECK_EQ(Type(kb, 0x40, 0x08), std::string("€"));
    CHECK_EQ(Type(kb, 0x40, 0x25), std::string("["));
    CHECK_EQ(Type(kb, 0, 0x64), std::string("<"));
    CHECK_EQ(Type(kb, 0x01, 0x04), std::string("<keine>"));  // Strg+A ist kein Text
    // Feststelltaste: Buchstaben und Umlaute groß, Shift kehrt um
    uint8_t caps[8] = {0, 0, 0x39};
    uint8_t up[8] = {};
    kb.Report(caps, 8);
    kb.Report(up, 8);
    CHECK_EQ(Type(kb, 0, 0x33), std::string("Ö"));
    CHECK_EQ(Type(kb, 0x02, 0x05), std::string("b"));
}

static void TestUsAndSpecial() {
    HidKeyboard kb(UiLang::En);
    CHECK_EQ(Type(kb, 0, 0x1C), std::string("y"));
    CHECK_EQ(Type(kb, 0x02, 0x1F), std::string("@"));
    CHECK_EQ(Type(kb, 0, 0x2C), std::string(" "));
    uint8_t r[8] = {0, 0, 0x28};
    auto ev = kb.Report(r, 8);
    CHECK(ev.size() == 1 && ev[0].key == HidKey::Enter);
    // gehaltene Taste: kein zweites Ereignis; neue Taste im selben Bericht schon
    uint8_t r2[8] = {0, 0, 0x28, 0x4E};
    ev = kb.Report(r2, 8);
    CHECK(ev.size() == 1 && ev[0].key == HidKey::PageDown);
    // mehrere Buchstaben auf einmal werden zusammengefasst
    uint8_t up[8] = {};
    kb.Report(up, 8);
    uint8_t r3[8] = {0, 0, 0x0B, 0x0C};
    ev = kb.Report(r3, 8);
    CHECK(ev.size() == 1 && ev[0].text == "hi");
    // mit Report-ID (9 Byte)
    kb.Report(up, 8);
    uint8_t r4[9] = {1, 0, 0, 0x29};
    ev = kb.Report(r4, 9);
    CHECK(ev.size() == 1 && ev[0].key == HidKey::Escape);
    // Rollover-Fehler wird ignoriert
    uint8_t r5[8] = {0, 0, 1, 1, 1, 1, 1, 1};
    CHECK(kb.Report(r5, 8).empty());
}

static void TestConsumer() {
    HidKeyboard kb;
    auto ev = kb.Consumer(0x00B5);
    CHECK(ev.size() == 1 && ev[0].key == HidKey::PageDown);
    CHECK(kb.Consumer(0x00B5).empty());  // gehalten
    CHECK(kb.Consumer(0).empty());
    ev = kb.Consumer(0x00CD);
    CHECK(ev.size() == 1 && ev[0].key == HidKey::PlayPause);
    kb.Consumer(0);
    CHECK(kb.Consumer(0x1234).empty());
}

int main() {
    TestGerman();
    TestUsAndSpecial();
    TestConsumer();
    TEST_MAIN_END();
}
