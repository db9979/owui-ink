// SPDX-License-Identifier: MIT
#include "owui/net_policy.h"

namespace owui {

NetLink SelectLink(NetMode mode, const LinkState& s) {
    switch (mode) {
        case NetMode::WifiOnly: return s.wifi_up ? NetLink::Wifi : NetLink::None;
        case NetMode::CellularOnly: return s.cellular_up ? NetLink::Cellular : NetLink::None;
        case NetMode::Auto: break;
    }
    if (s.wifi_up && (s.wifi_healthy || !s.cellular_up)) return NetLink::Wifi;
    if (s.cellular_up) return NetLink::Cellular;
    return NetLink::None;
}

const std::string& UrlSelector::Current(NetLink link) const {
    if (secondary_.empty()) return primary_;
    if (link == NetLink::Cellular || use_secondary_) return secondary_;
    return primary_;
}

void UrlSelector::ReportSuccess(NetLink) { failures_ = 0; }

void UrlSelector::ReportFailure(NetLink link) {
    if (secondary_.empty() || link != NetLink::Wifi || use_secondary_) return;
    if (++failures_ >= kMaxFailures) {
        use_secondary_ = true;
        failures_ = 0;
    }
}

void UrlSelector::OnLinkChanged() {
    use_secondary_ = false;
    failures_ = 0;
}

TransferPolicy MakeTransferPolicy(NetLink link, DataSaver saver) {
    TransferPolicy p;
    bool saving = saver == DataSaver::On || (saver == DataSaver::Auto && link == NetLink::Cellular);
    if (!saving) return p;
    p.saving = true;
    p.opus_bitrate = 16000;
    p.max_image_width = 652;  // Inhaltsbreite statt Vollbild
    p.max_image_bytes = 512u << 10;
    p.prefetch_images = false;  // erst laden, wenn die Seite sichtbar ist
    p.background_sync = false;
    p.follow_ups = true;  // kleine Anfrage, großer UX-Gewinn
    return p;
}

void DataUsage::Add(NetLink link, uint64_t bytes, int month_key) {
    if (month_key != month_) {
        month_ = month_key;
        used_ = 0;
        warned_ = 0;
    }
    if (link == NetLink::Cellular) used_ += bytes;
}

DataUsage::Warn DataUsage::TakeWarning() {
    if (!limit_) return Warn::None;
    if (used_ >= limit_ && warned_ < 2) { warned_ = 2; return Warn::Reached; }
    if (used_ * 10 >= limit_ * 8 && warned_ < 1) { warned_ = 1; return Warn::Near; }
    return Warn::None;
}

}  // namespace owui
