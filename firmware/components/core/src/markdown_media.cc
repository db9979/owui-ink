// SPDX-License-Identifier: MIT
#include "owui/markdown_media.h"

#include <algorithm>
#include <cctype>

namespace owui {
namespace {

std::string Lower(std::string_view s) {
    std::string r(s);
    std::transform(r.begin(), r.end(), r.begin(), [](unsigned char c) { return std::tolower(c); });
    return r;
}

// "https://host:port/pfad" -> "https://host:port" (kleingeschrieben)
std::string Origin(std::string_view url) {
    size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) return {};
    size_t path = url.find_first_of("/?#", scheme + 3);
    return Lower(url.substr(0, path == std::string_view::npos ? url.size() : path));
}

bool StartsWithCi(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && Lower(s.substr(0, p.size())) == p;
}

}  // namespace

std::vector<MarkdownImage> ExtractImages(std::string_view md) {
    std::vector<MarkdownImage> out;
    size_t pos = 0;
    while ((pos = md.find("![", pos)) != std::string_view::npos) {
        size_t close = md.find(']', pos + 2);
        if (close == std::string_view::npos || close + 1 >= md.size() || md[close + 1] != '(') {
            pos += 2;
            continue;
        }
        size_t start = close + 2;
        size_t end = md.find(')', start);
        if (end == std::string_view::npos) break;
        std::string_view inner = md.substr(start, end - start);
        // Titel abschneiden: ![a](url "titel")
        if (size_t sp = inner.find(' '); sp != std::string_view::npos) inner = inner.substr(0, sp);
        if (!inner.empty() && inner.front() == '<' && inner.back() == '>') inner = inner.substr(1, inner.size() - 2);
        if (!inner.empty()) {
            out.push_back({std::string(md.substr(pos + 2, close - pos - 2)), std::string(inner), pos});
        }
        pos = end + 1;
    }
    return out;
}

std::string ResolveUrl(std::string_view base, std::string_view url) {
    if (url.empty()) return {};
    if (StartsWithCi(url, "data:image/")) return std::string(url);
    if (StartsWithCi(url, "https://") || StartsWithCi(url, "http://")) return std::string(url);
    if (url.find("://") != std::string_view::npos || StartsWithCi(url, "data:") ||
        StartsWithCi(url, "javascript:"))
        return {};
    while (!base.empty() && base.back() == '/') base.remove_suffix(1);
    if (url.substr(0, 2) == "//") {
        size_t scheme = base.find("://");
        return scheme == std::string_view::npos ? std::string() : std::string(base.substr(0, scheme + 1)) + std::string(url);
    }
    if (url.front() == '/') return std::string(base) + std::string(url);
    return std::string(base) + "/" + std::string(url);
}

bool IsSameOrigin(std::string_view base, std::string_view abs) {
    std::string a = Origin(base), b = Origin(abs);
    return !a.empty() && a == b;
}

}  // namespace owui
