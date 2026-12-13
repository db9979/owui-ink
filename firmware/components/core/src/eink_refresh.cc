// SPDX-License-Identifier: MIT
#include "owui/eink_refresh.h"

#include <algorithm>

namespace owui {

Rect RefreshPlanner::Clip(Rect r) const {
    int x1 = std::max(0, r.x), y1 = std::max(0, r.y);
    int x2 = std::min(cfg_.width, r.x + r.w), y2 = std::min(cfg_.height, r.y + r.h);
    return {x1, y1, std::max(0, x2 - x1), std::max(0, y2 - y1)};
}

Rect RefreshPlanner::Union(Rect a, Rect b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    int x1 = std::min(a.x, b.x), y1 = std::min(a.y, b.y);
    int x2 = std::max(a.x + a.w, b.x + b.w), y2 = std::max(a.y + a.h, b.y + b.h);
    return {x1, y1, x2 - x1, y2 - y1};
}

bool RefreshPlanner::Near(Rect a, Rect b) const {
    int g = cfg_.merge_gap;
    return a.x - g <= b.x + b.w && b.x - g <= a.x + a.w && a.y - g <= b.y + b.h && b.y - g <= a.y + a.h;
}

void RefreshPlanner::Merge(std::vector<Rect>& rs) const {
    bool merged = true;
    while (merged) {
        merged = false;
        for (size_t i = 0; i < rs.size() && !merged; ++i)
            for (size_t j = i + 1; j < rs.size(); ++j)
                if (Near(rs[i], rs[j])) {
                    rs[i] = Union(rs[i], rs[j]);
                    rs.erase(rs.begin() + static_cast<long>(j));
                    merged = true;
                    break;
                }
    }
}

void RefreshPlanner::Invalidate(Rect r, RefreshMode mode) {
    r = Clip(r);
    if (r.empty()) return;
    if (mode == RefreshMode::Full) { full_requested_ = true; return; }
    (mode == RefreshMode::Fast ? fast_ : quality_).push_back(r);
}

std::vector<RefreshPlanner::Op> RefreshPlanner::Plan() {
    std::vector<Op> ops;
    const Rect screen{0, 0, cfg_.width, cfg_.height};
    if (!full_requested_ && fast_count_ >= cfg_.fast_limit && (!fast_.empty() || !quality_.empty()))
        full_requested_ = true;  // zu viele schnelle Refreshes: Ghosting löschen
    if (!full_requested_) {
        int qarea = 0;
        for (auto& r : quality_) qarea += r.area();
        if (qarea * 100 >= screen.area() * cfg_.full_area_percent) full_requested_ = true;
    }
    if (full_requested_) {
        ops.push_back({screen, RefreshMode::Full});
        full_requested_ = false;
        fast_count_ = 0;
        ghost_ = {};
        fast_.clear();
        quality_.clear();
        return ops;
    }
    Merge(quality_);
    Merge(fast_);
    // Was ohnehin in Quality neu gezeichnet wird, braucht keinen Fast-Durchlauf
    fast_.erase(std::remove_if(fast_.begin(), fast_.end(), [&](const Rect& f) {
        for (auto& q : quality_)
            if (f.x >= q.x && f.y >= q.y && f.x + f.w <= q.x + q.w && f.y + f.h <= q.y + q.h) return true;
        return false;
    }), fast_.end());
    for (auto& r : fast_) {
        ops.push_back({r, RefreshMode::Fast});
        ghost_ = Union(ghost_, r);
        ++fast_count_;
    }
    for (auto& r : quality_) ops.push_back({r, RefreshMode::Quality});
    fast_.clear();
    quality_.clear();
    return ops;
}

std::vector<RefreshPlanner::Op> RefreshPlanner::Settle() {
    std::vector<Op> ops;
    if (ghost_.empty()) return ops;
    const int screen_area = cfg_.width * cfg_.height;
    if (ghost_.area() * 100 >= screen_area * cfg_.full_area_percent)
        ops.push_back({{0, 0, cfg_.width, cfg_.height}, RefreshMode::Full});
    else
        ops.push_back({ghost_, RefreshMode::Quality});
    ghost_ = {};
    fast_count_ = 0;
    return ops;
}

}  // namespace owui
