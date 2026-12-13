// SPDX-License-Identifier: MIT
#include "owui/sse_parser.h"

namespace owui {

void SseParser::Feed(std::string_view chunk) {
    for (char c : chunk) {
        if (skip_lf_) {
            skip_lf_ = false;
            if (c == '\n') continue;
        }
        if (c == '\r' || c == '\n') {
            if (c == '\r') skip_lf_ = true;
            if (!overflow_) HandleLine(line_);
            line_.clear();
            overflow_ = false;
            continue;
        }
        if (line_.size() >= kMaxLine) {
            overflow_ = true;
            continue;
        }
        line_.push_back(c);
    }
}

void SseParser::Reset() {
    line_.clear();
    pending_ = SseEvent{};
    has_data_ = false;
    skip_lf_ = false;
    overflow_ = false;
}

void SseParser::Finish() {
    if (!line_.empty() && !overflow_) HandleLine(line_);
    line_.clear();
    Dispatch();
}

void SseParser::HandleLine(std::string_view line) {
    if (line.empty()) {
        Dispatch();
        return;
    }
    if (line.front() == ':') return;  // Kommentar / Keep-Alive
    std::string_view field = line, value;
    if (auto pos = line.find(':'); pos != std::string_view::npos) {
        field = line.substr(0, pos);
        value = line.substr(pos + 1);
        if (!value.empty() && value.front() == ' ') value.remove_prefix(1);
    }
    if (field == "data") {
        if (has_data_) pending_.data.push_back('\n');
        pending_.data.append(value);
        has_data_ = true;
    } else if (field == "event") {
        pending_.event.assign(value);
    } else if (field == "id") {
        pending_.id.assign(value);
    }
}

void SseParser::Dispatch() {
    if (has_data_ && cb_) cb_(pending_);
    pending_.data.clear();
    pending_.event.clear();
    has_data_ = false;  // id bleibt laut Spezifikation erhalten
}

}  // namespace owui
