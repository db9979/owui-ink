// SPDX-License-Identifier: MIT
#include "owui/hid_keyboard.h"

#include <algorithm>
#include <cstring>

namespace owui {
namespace {

constexpr uint8_t kShift = 0x02 | 0x20;
constexpr uint8_t kCtrl = 0x01 | 0x10;
constexpr uint8_t kAltGr = 0x40;
constexpr uint8_t kGui = 0x08 | 0x80;

struct Keys {
    const char* plain;
    const char* shift;
    const char* altgr;
};

// Tastencodes 0x1E–0x38 (Ziffern und Satzzeichen) und 0x64 (Taste neben links-Shift)
const Keys kUs[] = {
    {"1", "!", nullptr}, {"2", "@", nullptr}, {"3", "#", nullptr}, {"4", "$", nullptr}, {"5", "%", nullptr},
    {"6", "^", nullptr}, {"7", "&", nullptr}, {"8", "*", nullptr}, {"9", "(", nullptr}, {"0", ")", nullptr},
    {}, {}, {}, {}, {" ", " ", nullptr},  // 0x28–0x2C: Enter, Esc, Backspace, Tab, Leertaste
    {"-", "_", nullptr}, {"=", "+", nullptr}, {"[", "{", nullptr}, {"]", "}", nullptr}, {"\\", "|", nullptr},
    {"#", "~", nullptr}, {";", ":", nullptr}, {"'", "\"", nullptr}, {"`", "~", nullptr}, {",", "<", nullptr},
    {".", ">", nullptr}, {"/", "?", nullptr},
};
const Keys kDe[] = {
    {"1", "!", nullptr}, {"2", "\"", "²"}, {"3", "§", "³"}, {"4", "$", nullptr}, {"5", "%", nullptr},
    {"6", "&", nullptr}, {"7", "/", "{"}, {"8", "(", "["}, {"9", ")", "]"}, {"0", "=", "}"},
    {}, {}, {}, {}, {" ", " ", nullptr},
    {"ß", "?", "\\"}, {"´", "`", nullptr}, {"ü", "Ü", nullptr}, {"+", "*", "~"}, {"#", "'", nullptr},
    {"#", "'", nullptr}, {"ö", "Ö", nullptr}, {"ä", "Ä", nullptr}, {"^", "°", nullptr}, {",", ";", nullptr},
    {".", ":", nullptr}, {"-", "_", nullptr},
};

bool Special(uint8_t code, HidEvent& out) {
    switch (code) {
        case 0x28: case 0x58: out.key = HidKey::Enter; return true;
        case 0x29: out.key = HidKey::Escape; return true;
        case 0x2A: out.key = HidKey::Backspace; return true;
        case 0x2B: out.key = HidKey::Tab; return true;
        case 0x4A: out.key = HidKey::Home; return true;
        case 0x4B: out.key = HidKey::PageUp; return true;
        case 0x4C: out.key = HidKey::Delete; return true;
        case 0x4D: out.key = HidKey::End; return true;
        case 0x4E: out.key = HidKey::PageDown; return true;
        case 0x4F: out.key = HidKey::Right; return true;
        case 0x50: out.key = HidKey::Left; return true;
        case 0x51: out.key = HidKey::Down; return true;
        case 0x52: out.key = HidKey::Up; return true;
        case 0x80: out.key = HidKey::VolUp; return true;
        case 0x81: out.key = HidKey::VolDown; return true;
        default: return false;
    }
}

}  // namespace

bool HidKeyboard::Translate(uint8_t code, uint8_t mods, HidEvent& out) {
    out = {};
    if (Special(code, out)) return true;
    if ((mods & (kCtrl | kGui)) != 0) return false;  // Tastenkürzel geben keinen Text
    bool de = layout_ == UiLang::De;
    bool shift = (mods & kShift) != 0;
    bool altgr = de && (mods & kAltGr) != 0;
    if (code >= 0x04 && code <= 0x1D) {  // Buchstaben
        char c = static_cast<char>('a' + code - 0x04);
        if (de && c == 'y') c = 'z';
        else if (de && c == 'z') c = 'y';
        if (altgr) {
            if (c == 'q') out.text = "@";
            else if (c == 'e') out.text = "€";
            else if (c == 'm') out.text = "µ";
            else return false;
            return true;
        }
        if (shift != caps_) c = static_cast<char>(c - 'a' + 'A');
        out.text = std::string(1, c);
        return true;
    }
    const Keys* table = de ? kDe : kUs;
    const char* s = nullptr;
    if (code >= 0x1E && code <= 0x38) {
        const Keys& k = table[code - 0x1E];
        s = altgr ? k.altgr : shift ? k.shift : k.plain;
        // Umlaute folgen der Feststelltaste wie Buchstaben
        if (de && caps_ && !altgr && (code == 0x2F || code == 0x33 || code == 0x34)) s = shift ? k.plain : k.shift;
    } else if (code == 0x64) {  // ISO-Taste: < > |
        s = de ? (altgr ? "|" : shift ? ">" : "<") : (shift ? "|" : "\\");
    }
    if (!s) return false;
    out.text = s;
    return true;
}

std::vector<HidEvent> HidKeyboard::Report(const uint8_t* data, size_t len) {
    std::vector<HidEvent> out;
    if (len == 9) { ++data; --len; }  // Report-ID vorne
    if (!data || len < 3) return out;
    uint8_t mods = data[0];
    uint8_t now[6] = {};
    size_t n = std::min<size_t>(6, len - 2);
    std::memcpy(now, data + 2, n);
    if (now[0] == 0x01) return out;  // Rollover-Fehler: zu viele Tasten
    for (size_t i = 0; i < n; ++i) {
        uint8_t code = now[i];
        if (code == 0 || std::find(prev_, prev_ + 6, code) != prev_ + 6) continue;  // nur neu gedrückte
        if (code == 0x39) { caps_ = !caps_; continue; }
        HidEvent ev;
        if (!Translate(code, mods, ev)) continue;
        // Text hintereinander zusammenfassen (schnelles Tippen in einem Bericht)
        if (ev.key == HidKey::Text && !out.empty() && out.back().key == HidKey::Text) out.back().text += ev.text;
        else out.push_back(std::move(ev));
    }
    std::memcpy(prev_, now, 6);
    return out;
}

std::vector<HidEvent> HidKeyboard::Consumer(uint16_t usage) {
    std::vector<HidEvent> out;
    if (usage == prev_consumer_) return out;
    prev_consumer_ = usage;
    HidEvent ev;
    switch (usage) {
        case 0x00E9: ev.key = HidKey::VolUp; break;
        case 0x00EA: ev.key = HidKey::VolDown; break;
        case 0x00CD: case 0x00B0: case 0x00B1: ev.key = HidKey::PlayPause; break;
        case 0x00B5: ev.key = HidKey::PageDown; break;  // nächster Titel → weiterblättern
        case 0x00B6: ev.key = HidKey::PageUp; break;
        default: return out;
    }
    out.push_back(ev);
    return out;
}

}  // namespace owui
