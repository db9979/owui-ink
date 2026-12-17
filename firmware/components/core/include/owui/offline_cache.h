// SPDX-License-Identifier: MIT
// Offline-Speicher: Bücherkapitel, Chats und Listen, damit das Gerät ohne Netz lesbar bleibt.
// Liegt auf einem FileStore (Gerät: SPIFFS). Je Art ein Budget; ist es voll, fliegt das am längsten
// nicht Benutzte. Der Speicher ist ein Cache: Ist der Index kaputt, wird alles verworfen.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "owui/platform.h"

namespace owui {

enum class CacheKind : char {
    Lists = 'l',    // Bücherliste, Chat-Liste, Mitteilungen
    Chapter = 'b',  // Buchkapitel (Markdown)
    Chat = 'c',     // geöffnete Chats (JSON aus OpenWebUI)
};

class OfflineCache {
public:
    explicit OfflineCache(FileStore& fs);

    // Budget je Art (Bytes) und größter Einzeleintrag; skaliert mit kleinem Speicher herunter
    size_t Budget(CacheKind k) const;
    size_t MaxEntry(CacheKind k) const;
    static constexpr size_t kMaxChats = 12;

    // false = nicht da. saved: Unix-Zeit beim Speichern
    bool Get(CacheKind k, std::string_view key, std::string& out, int64_t* saved = nullptr);
    bool Has(CacheKind k, std::string_view key) const;
    // false = zu groß für diese Art (nichts gespeichert). now: Unix-Zeit, used: monotone Zählung
    bool Put(CacheKind k, std::string_view key, std::string_view data, int64_t now);
    void Drop(CacheKind k, std::string_view key);
    size_t Used(CacheKind k) const;
    size_t Count(CacheKind k) const;
    void Clear();

    static std::string FileName(CacheKind k, std::string_view key);

private:
    struct Entry {
        CacheKind kind;
        std::string name, key;
        size_t size = 0;
        int64_t saved = 0;
        uint64_t used = 0;
    };
    FileStore& fs_;
    std::vector<Entry> idx_;
    uint64_t clock_ = 0;  // „zuletzt benutzt“ als Zähler (die Uhr kann ohne Netz falsch sein)
    void Load();
    void Save();
    Entry* Find(CacheKind k, std::string_view key);
    const Entry* Find(CacheKind k, std::string_view key) const;
    void Evict(CacheKind k, size_t need);
};

}  // namespace owui
