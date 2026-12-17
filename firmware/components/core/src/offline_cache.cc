// SPDX-License-Identifier: MIT
#include "owui/offline_cache.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace owui {
namespace {

constexpr const char* kIndex = "idx";
constexpr const char* kMagic = "owui-cache 1";

uint64_t Fnv64(std::string_view s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

std::string Clean(std::string_view key) {
    std::string out;
    out.reserve(key.size());
    for (char c : key) out += (c == '\t' || c == '\n' || c == '\r') ? ' ' : c;
    return out;
}

// Anteil der Partition je Art: zusammen ~75 % (SPIFFS wird sonst beim Aufräumen langsam)
size_t Share(CacheKind k, size_t cap) {
    switch (k) {
        case CacheKind::Chapter: return std::min<size_t>(3u << 20, cap * 55 / 100);
        case CacheKind::Chat: return std::min<size_t>(1200u << 10, cap * 16 / 100);
        case CacheKind::Lists: return std::min<size_t>(200u << 10, cap * 4 / 100);
    }
    return 0;
}

}  // namespace

OfflineCache::OfflineCache(FileStore& fs) : fs_(fs) { Load(); }

size_t OfflineCache::Budget(CacheKind k) const { return Share(k, fs_.Capacity()); }

size_t OfflineCache::MaxEntry(CacheKind k) const {
    switch (k) {
        case CacheKind::Chapter: return std::min<size_t>(1u << 20, Budget(k));
        case CacheKind::Chat: return std::min<size_t>(400u << 10, Budget(k));
        case CacheKind::Lists: return std::min<size_t>(96u << 10, Budget(k));
    }
    return 0;
}

std::string OfflineCache::FileName(CacheKind k, std::string_view key) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%c%016llx", static_cast<char>(k),
                  static_cast<unsigned long long>(Fnv64(key)));
    return buf;
}

void OfflineCache::Load() {
    idx_.clear();
    std::string raw;
    bool ok = fs_.Read(kIndex, raw) && raw.rfind(kMagic, 0) == 0;
    if (ok) {
        size_t pos = raw.find('\n');
        while (pos != std::string::npos && pos + 1 < raw.size()) {
            size_t end = raw.find('\n', pos + 1);
            std::string line = raw.substr(pos + 1, end == std::string::npos ? std::string::npos : end - pos - 1);
            pos = end;
            if (line.empty()) continue;
            std::vector<std::string> f;
            size_t a = 0;
            for (int i = 0; i < 5; ++i) {
                size_t b = line.find('\t', a);
                if (b == std::string::npos) break;
                f.push_back(line.substr(a, b - a));
                a = b + 1;
            }
            if (f.size() != 5 || f[0].size() != 1) { ok = false; break; }
            Entry e;
            e.kind = static_cast<CacheKind>(f[0][0]);
            e.name = f[1];
            e.size = std::strtoull(f[2].c_str(), nullptr, 10);
            e.saved = std::strtoll(f[3].c_str(), nullptr, 10);
            e.used = std::strtoull(f[4].c_str(), nullptr, 10);
            e.key = line.substr(a);
            if (e.name != FileName(e.kind, e.key)) { ok = false; break; }
            clock_ = std::max(clock_, e.used);
            idx_.push_back(std::move(e));
        }
    }
    // Abgleich mit den Dateien: fehlende Einträge raus, verwaiste Dateien weg
    std::set<std::string> files;
    for (const FileInfo& fi : fs_.List()) files.insert(fi.name);
    if (!ok) idx_.clear();
    std::set<std::string> known{kIndex};
    std::vector<Entry> kept;
    for (Entry& e : idx_) {
        if (files.count(e.name)) {
            known.insert(e.name);
            kept.push_back(std::move(e));
        }
    }
    bool changed = kept.size() != idx_.size() || !ok;
    idx_ = std::move(kept);
    for (const std::string& f : files) {
        if (!known.count(f)) { fs_.Remove(f); changed = true; }
    }
    if (changed) Save();
}

void OfflineCache::Save() {
    std::string out = kMagic;
    out += '\n';
    for (const Entry& e : idx_) {
        out += static_cast<char>(e.kind);
        out += '\t' + e.name + '\t' + std::to_string(e.size) + '\t' + std::to_string(e.saved) + '\t' +
               std::to_string(e.used) + '\t' + e.key + '\n';
    }
    fs_.Write(kIndex, out);
}

OfflineCache::Entry* OfflineCache::Find(CacheKind k, std::string_view key) {
    for (Entry& e : idx_)
        if (e.kind == k && e.key == key) return &e;
    return nullptr;
}

const OfflineCache::Entry* OfflineCache::Find(CacheKind k, std::string_view key) const {
    for (const Entry& e : idx_)
        if (e.kind == k && e.key == key) return &e;
    return nullptr;
}

bool OfflineCache::Has(CacheKind k, std::string_view key) const { return Find(k, Clean(key)) != nullptr; }

bool OfflineCache::Get(CacheKind k, std::string_view key, std::string& out, int64_t* saved) {
    Entry* e = Find(k, Clean(key));
    if (!e) return false;
    if (!fs_.Read(e->name, out) || out.size() != e->size) {  // Datei weg oder kaputt
        std::string name = e->name;
        idx_.erase(idx_.begin() + (e - idx_.data()));
        fs_.Remove(name);
        Save();
        out.clear();
        return false;
    }
    e->used = ++clock_;  // landet mit dem nächsten Speichern im Index
    if (saved) *saved = e->saved;
    return true;
}

size_t OfflineCache::Used(CacheKind k) const {
    size_t n = 0;
    for (const Entry& e : idx_) n += e.kind == k ? e.size : 0;
    return n;
}

size_t OfflineCache::Count(CacheKind k) const {
    size_t n = 0;
    for (const Entry& e : idx_) n += e.kind == k;
    return n;
}

void OfflineCache::Evict(CacheKind k, size_t need) {
    while (true) {
        size_t used = Used(k);
        bool too_many = k == CacheKind::Chat && Count(k) >= kMaxChats;
        if (used + need <= Budget(k) && !too_many) return;
        auto victim = idx_.end();
        for (auto it = idx_.begin(); it != idx_.end(); ++it)
            if (it->kind == k && (victim == idx_.end() || it->used < victim->used)) victim = it;
        if (victim == idx_.end()) return;
        fs_.Remove(victim->name);
        idx_.erase(victim);
    }
}

bool OfflineCache::Put(CacheKind k, std::string_view key, std::string_view data, int64_t now) {
    std::string ck = Clean(key);
    if (data.size() > MaxEntry(k)) {
        if (Find(k, ck)) Drop(k, ck);  // alter Stand passt nicht mehr zum neuen
        return false;
    }
    if (Entry* e = Find(k, ck)) {  // ersetzen: alten Platz freigeben
        std::string name = e->name;
        idx_.erase(idx_.begin() + (e - idx_.data()));
        if (Used(k) + data.size() > Budget(k)) fs_.Remove(name);
    }
    Evict(k, data.size());
    Entry e{k, FileName(k, ck), ck, data.size(), now, ++clock_};
    if (!fs_.Write(e.name, data)) {
        Save();
        return false;
    }
    idx_.push_back(std::move(e));
    Save();
    return true;
}

void OfflineCache::Drop(CacheKind k, std::string_view key) {
    Entry* e = Find(k, Clean(key));
    if (!e) return;
    fs_.Remove(e->name);
    idx_.erase(idx_.begin() + (e - idx_.data()));
    Save();
}

void OfflineCache::Clear() {
    for (const Entry& e : idx_) fs_.Remove(e.name);
    idx_.clear();
    Save();
}

}  // namespace owui
