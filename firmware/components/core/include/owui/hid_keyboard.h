// SPDX-License-Identifier: MIT
// Bluetooth-Tastaturen und Seitenwender (HID): Berichte im Boot-Protokoll in Tasten und Text
// übersetzen, mit deutscher (QWERTZ) oder US-Belegung. Der Funkteil (BLE-HID-Host) liefert nur die
// Rohberichte; siehe docs/hardware.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "owui/i18n.h"

namespace owui {

enum class HidKey { Text, Backspace, Enter, Escape, Tab, Left, Right, Up, Down, PageUp, PageDown, Home, End,
                    Delete, VolUp, VolDown, PlayPause };

struct HidEvent {
    HidKey key = HidKey::Text;
    std::string text;  // nur bei Text (UTF-8)
};

class HidKeyboard {
public:
    explicit HidKeyboard(UiLang layout = UiLang::De) : layout_(layout) {}
    void SetLayout(UiLang layout) { layout_ = layout; }
    UiLang layout() const { return layout_; }

    // Tastaturbericht (8 Byte: Modifier, reserviert, bis zu 6 Tastencodes; ein vorangestellte
    // Report-ID wird bei 9 Byte übersprungen). Liefert nur neu gedrückte Tasten.
    std::vector<HidEvent> Report(const uint8_t* data, size_t len);
    // Consumer-Control-Bericht (Medientasten, viele Seitenwender): 16-Bit-Usage, 0 = losgelassen
    std::vector<HidEvent> Consumer(uint16_t usage);

private:
    bool Translate(uint8_t code, uint8_t mods, HidEvent& out);
    UiLang layout_;
    uint8_t prev_[6] = {};
    bool caps_ = false;
    uint16_t prev_consumer_ = 0;
};

}  // namespace owui
