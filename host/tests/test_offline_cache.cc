// Offline-Speicher: Budgets, Verdrängung, Neuladen, kaputter Index, Dateinamen
#include "check.h"
#include "owui/offline_cache.h"

using namespace owui;

int main() {
    MemFileStore fs(5590u * 1024);  // wie die Partition "assets"
    {
        OfflineCache c(fs);
        CHECK_EQ(c.Budget(CacheKind::Chapter), size_t(3u << 20));
        CHECK(c.Put(CacheKind::Chapter, "buch1/0", "Kapitel eins", 100));
        std::string out;
        int64_t saved = 0;
        CHECK(c.Get(CacheKind::Chapter, "buch1/0", out, &saved));
        CHECK_EQ(out, std::string("Kapitel eins"));
        CHECK_EQ(saved, int64_t(100));
        CHECK(!c.Get(CacheKind::Chat, "buch1/0", out));  // andere Art, anderer Eintrag
        CHECK(c.Put(CacheKind::Chat, "chat-a", "{\"id\":\"a\"}", 200));
        // ersetzen
        CHECK(c.Put(CacheKind::Chapter, "buch1/0", "Kapitel eins, neu", 300));
        CHECK(c.Get(CacheKind::Chapter, "buch1/0", out));
        CHECK_EQ(out, std::string("Kapitel eins, neu"));
        CHECK_EQ(c.Count(CacheKind::Chapter), size_t(1));
    }
    {   // Neu laden: Index übersteht den Neustart
        OfflineCache c(fs);
        std::string out;
        CHECK(c.Get(CacheKind::Chapter, "buch1/0", out));
        CHECK(c.Has(CacheKind::Chat, "chat-a"));
        // zu groß für die Art → nichts gespeichert
        CHECK(!c.Put(CacheKind::Chat, "riesig", std::string(500u << 10, 'x'), 1));
        CHECK(!c.Has(CacheKind::Chat, "riesig"));
        // höchstens 12 Chats: der am längsten nicht benutzte fliegt
        for (int i = 0; i < 12; ++i) c.Put(CacheKind::Chat, "chat-" + std::to_string(i), "{}", 1);
        CHECK_EQ(c.Count(CacheKind::Chat), OfflineCache::kMaxChats);
        CHECK(!c.Has(CacheKind::Chat, "chat-a"));
        c.Get(CacheKind::Chat, "chat-1", out);  // benutzt → bleibt
        c.Put(CacheKind::Chat, "chat-neu", "{}", 1);
        CHECK(c.Has(CacheKind::Chat, "chat-1"));
        CHECK(!c.Has(CacheKind::Chat, "chat-0"));
        // Budget: Kapitel verdrängen sich gegenseitig, Chats bleiben
        std::string big(900u << 10, 'k');
        for (int i = 0; i < 5; ++i) CHECK(c.Put(CacheKind::Chapter, "b/" + std::to_string(i), big, 1));
        CHECK(c.Used(CacheKind::Chapter) <= c.Budget(CacheKind::Chapter));
        CHECK(!c.Has(CacheKind::Chapter, "b/0"));
        CHECK(c.Has(CacheKind::Chapter, "b/4"));
        CHECK_EQ(c.Count(CacheKind::Chat), OfflineCache::kMaxChats);
    }
    // Dateinamen kurz (SPIFFS) und nur [a-z0-9]
    std::string n = OfflineCache::FileName(CacheKind::Chat, std::string(300, 'z') + "\t\n/äö");
    CHECK(n.size() <= 31);
    for (char ch : n) CHECK((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'));
    {   // kaputter Index → alles verworfen, verwaiste Dateien gelöscht
        fs.Write("idx", "Unsinn");
        fs.Write("zverwaist", "x");
        OfflineCache c(fs);
        CHECK_EQ(c.Count(CacheKind::Chat), size_t(0));
        for (const FileInfo& f : fs.List()) CHECK_EQ(f.name, std::string("idx"));
        CHECK(c.Put(CacheKind::Lists, "books", "[]", 5));
    }
    {   // Datei fehlt trotz Index → Eintrag fällt weg statt falscher Daten
        OfflineCache c(fs);
        fs.Remove(OfflineCache::FileName(CacheKind::Lists, "books"));
        std::string out;
        CHECK(!c.Get(CacheKind::Lists, "books", out));
        CHECK(!c.Has(CacheKind::Lists, "books"));
    }
    {   // kleiner Speicher (virtuelles Gerät): Budgets skalieren herunter
        MemFileStore small(1u << 20);
        OfflineCache c(small);
        CHECK(c.Budget(CacheKind::Chapter) < (1u << 20));
        CHECK(c.Budget(CacheKind::Chapter) + c.Budget(CacheKind::Chat) + c.Budget(CacheKind::Lists) <= (1u << 20));
    }
    TEST_MAIN_END();
}
