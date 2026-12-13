// SPDX-License-Identifier: MIT
#include "owui/stream_filter.h"

#include <cctype>

namespace owui {

namespace {

// Werkzeugaufrufe als Text (je nach Modell unterschiedlich geschrieben), Denkprozess, OpenWebUI-Details
constexpr const char* kHidden[] = {"tool_call", "tool_calls", "tool", "tool_use", "tool_result", "function_call",
                                   "function_calls", "think", "thinking", "reasoning", "details"};
constexpr size_t kMaxTag = 200;  // längster Tag, den wir abwarten (<details type="…" …>)

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// Tag-Name nach '<' bzw. '</' lesen; leer, wenn keiner
std::string TagName(std::string_view s, size_t from) {
    size_t e = from;
    while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_')) ++e;
    return Lower(s.substr(from, e - from));
}

bool IsHidden(const std::string& name) {
    for (const char* h : kHidden)
        if (name == h) return true;
    return false;
}

// Kann der unvollständige Tag am Ende noch ein verborgener Tag werden? Sonst sofort als Text zeigen
// (z. B. „a < b“ soll nicht bis zum nächsten '>' warten).
bool CouldBeHidden(std::string_view rest) {
    size_t i = 1;
    if (i < rest.size() && rest[i] == '/') ++i;
    size_t e = i;
    while (e < rest.size() && (std::isalnum(static_cast<unsigned char>(rest[e])) || rest[e] == '_')) ++e;
    std::string name = Lower(rest.substr(i, e - i));
    if (e < rest.size()) return IsHidden(name);  // Name ist vollständig
    for (const char* h : kHidden)
        if (std::string_view(h).substr(0, name.size()) == name) return true;
    return false;
}

}  // namespace

std::string StreamTagFilter::Feed(std::string_view chunk) {
    std::string in = pending_;
    in.append(chunk);
    pending_.clear();
    std::string out;
    size_t i = 0;
    while (i < in.size()) {
        size_t lt = in.find('<', i);
        if (lt == std::string::npos) {
            if (depth_ == 0) out.append(in, i, std::string::npos);
            break;
        }
        if (depth_ == 0) out.append(in, i, lt - i);
        size_t gt = in.find('>', lt);
        if (gt == std::string::npos) {
            // Tag noch unvollständig: zurückhalten, falls es ein verborgener Tag werden kann
            std::string_view rest(in.data() + lt, in.size() - lt);
            if (depth_ == 0 && !CouldBeHidden(rest)) {
                out.append(rest);
            } else if (rest.size() < kMaxTag) {
                pending_ = std::string(rest);
            } else if (depth_ == 0) {
                out.append(rest);
            }
            break;
        }
        bool closing = lt + 1 < in.size() && in[lt + 1] == '/';
        std::string name = TagName(in, lt + (closing ? 2 : 1));
        if (depth_ == 0) {
            if (!closing && IsHidden(name)) {
                open_ = name;
                depth_ = 1;
            } else {
                out.append(in, lt, gt - lt + 1);
            }
        } else if (name == open_) {
            depth_ += closing ? -1 : 1;
        }
        i = gt + 1;
    }
    return out;
}

std::string StreamTagFilter::Finish() {
    std::string out;
    if (depth_ == 0) out = pending_;
    Reset();
    return out;
}

void StreamTagFilter::Reset() {
    pending_.clear();
    open_.clear();
    depth_ = 0;
}

static std::string TrimLeading(std::string out) {
    size_t b = out.find_first_not_of(" \n\r\t");
    return b == std::string::npos ? std::string() : out.substr(b);
}

std::string VisiblePrefix(std::string_view text) {
    StreamTagFilter f;
    return TrimLeading(f.Feed(text));
}

std::string StripHiddenBlocks(std::string_view text) {
    StreamTagFilter f;
    std::string out = f.Feed(text);
    out += f.Finish();
    // Leerzeilen am Anfang, die ein entfernter Block hinterlässt
    size_t b = out.find_first_not_of(" \n\r\t");
    return b == std::string::npos ? std::string() : out.substr(b);
}

}  // namespace owui
