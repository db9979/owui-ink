// SPDX-License-Identifier: MIT
#include "owui/device_settings.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>

namespace owui {

namespace {
int GetInt(const Storage& s, const char* key, int fallback) {
    std::string v = s.Get(key, "");
    if (v.empty()) return fallback;
    char* end = nullptr;
    long n = std::strtol(v.c_str(), &end, 10);
    return end && *end == '\0' ? static_cast<int>(n) : fallback;
}
}  // namespace

void DeviceSettings::Load(const Storage& s) {
    DeviceSettings d;
    volume = GetInt(s, "volume", d.volume);
    light = GetInt(s, "light", d.light);
    warmth = GetInt(s, "warmth", d.warmth);
    light_off_s = GetInt(s, "light_off_s", d.light_off_s);
    font = GetInt(s, "font", d.font);
    sleep_min = GetInt(s, "sleep_min", d.sleep_min);
    dock_light = GetInt(s, "dock_light", d.dock_light ? 1 : 0) != 0;
    inbox = GetInt(s, "inbox", d.inbox ? 1 : 0) != 0;
    deep_standby = GetInt(s, "deep_standby", d.deep_standby ? 1 : 0) != 0;
    inbox_min = GetInt(s, "inbox_min", d.inbox_min);
    start_recent = GetInt(s, "start_recent", d.start_recent);
    start_tiles = GetInt(s, "start_tiles", d.start_tiles);
    tz = s.Get("tz", d.tz);
    Clamp();
}

void DeviceSettings::Save(Storage& s) const {
    s.Set("volume", std::to_string(volume));
    s.Set("light", std::to_string(light));
    s.Set("warmth", std::to_string(warmth));
    s.Set("light_off_s", std::to_string(light_off_s));
    s.Set("font", std::to_string(font));
    s.Set("sleep_min", std::to_string(sleep_min));
    s.Set("dock_light", dock_light ? "1" : "0");
    s.Set("inbox", inbox ? "1" : "0");
    s.Set("deep_standby", deep_standby ? "1" : "0");
    s.Set("inbox_min", std::to_string(inbox_min));
    s.Set("start_recent", std::to_string(start_recent));
    s.Set("start_tiles", std::to_string(start_tiles));
    s.Set("tz", tz);
}

void DeviceSettings::Clamp() {
    volume = std::clamp(volume, 0, 100);
    light = std::clamp(light, 0, 100);
    warmth = std::clamp(warmth, 0, 100);
    light_off_s = std::clamp(light_off_s, 0, 3600);
    font = std::clamp(font, 0, 2);
    sleep_min = std::clamp(sleep_min, 0, 240);
    inbox_min = std::clamp(inbox_min, 0, 240);
    start_recent = std::clamp(start_recent, 0, 4);
    start_tiles = std::clamp(start_tiles, 0, kAllTiles);
    if (!ValidTz(tz)) tz = kDefaultTz;
}

bool DeviceSettings::ValidTz(const std::string& tz) {
    if (tz.empty() || tz.size() > 48) return false;
    for (char c : tz)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              std::string_view(",./+-<>:").find(c) != std::string_view::npos))
            return false;
    return true;
}

int PowerPolicy::LightLevel(int64_t now_ms) const {
    if (asleep_ || s_.light <= 0) return 0;
    if (docked_ && s_.dock_light) return s_.light;
    if (busy_ || s_.light_off_s <= 0) return s_.light;
    return now_ms - last_ < static_cast<int64_t>(s_.light_off_s) * 1000 ? s_.light : 0;
}

bool PowerPolicy::ShouldSleep(int64_t now_ms) const {
    if (asleep_ || docked_ || busy_ || s_.sleep_min <= 0) return false;
    return now_ms - last_ >= static_cast<int64_t>(s_.sleep_min) * 60000;
}

bool PowerPolicy::Active(int64_t now_ms) const {
    if (asleep_) return false;
    return busy_ || docked_ || now_ms - last_ < kActiveMs;
}

const char* PowerModeName(PowerMode m) {
    switch (m) {
        case PowerMode::Active: return "active";
        case PowerMode::Idle: return "idle";
        case PowerMode::Standby: return "standby";
    }
    return "active";
}

void PowerMeter::Sample(PowerMode mode, int ma, bool valid, int64_t now_ms) {
    if (last_ >= 0 && valid_ && now_ms > last_ && now_ms - last_ < 30 * 60 * 1000) {  // Lücken (Neustart) nicht zählen
        int i = static_cast<int>(mode_);
        double dt = static_cast<double>(now_ms - last_);
        ms_[i] += dt;
        charge_[i] += dt * std::max(0, -ma_);
    }
    last_ = now_ms;
    mode_ = mode;
    ma_ = ma;
    valid_ = valid;
}

std::vector<PowerUse> PowerMeter::Take() {
    std::vector<PowerUse> out;
    for (int i = 0; i < 3; ++i) {
        if (ms_[i] >= 10000)
            out.push_back({static_cast<PowerMode>(i), static_cast<int>(charge_[i] / ms_[i] + 0.5),
                           static_cast<int>(ms_[i] / 1000)});
        ms_[i] = charge_[i] = 0;
    }
    return out;
}

}  // namespace owui
