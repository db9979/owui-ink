// Erinnerungen: Sätze erkennen, Liste, Abgleich mit dem Hub.
#include <cstdlib>
#include <ctime>

#include "owui/reminders.h"
#include "check.h"

using namespace owui;

static int64_t Local(int y, int mo, int d, int h, int mi) {
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

static void TestParse() {
    int64_t now = Local(2026, 12, 17, 14, 0);
    auto r = ParseReminder("Erinnere mich in 20 Minuten an den Tee", now);
    CHECK(r && r->at == now + 1200 && r->text == "den Tee");
    r = ParseReminder("erinnere mich um 17 Uhr daran, die Wäsche aufzuhängen.", now);
    CHECK(r && r->at == Local(2026, 12, 17, 17, 0) && r->text == "die Wäsche aufzuhängen");
    r = ParseReminder("Erinnere mich um 17:30 an Mama", now);
    CHECK(r && r->at == Local(2026, 12, 17, 17, 30) && r->text == "Mama");
    r = ParseReminder("Erinnere mich um 17 Uhr 45 an Mama", now);
    CHECK(r && r->at == Local(2026, 12, 17, 17, 45));
    r = ParseReminder("Erinnere mich um 9 an den Arzt", now);  // schon vorbei → morgen
    CHECK(r && r->at == Local(2026, 12, 18, 9, 0) && r->text == "den Arzt");
    r = ParseReminder("Bitte erinnere mich morgen um 8 Uhr an die Müllabfuhr", now);
    CHECK(r && r->at == Local(2026, 12, 18, 8, 0) && r->text == "die Müllabfuhr");
    r = ParseReminder("Erinnere mich morgen an den Geburtstag", now);
    CHECK(r && r->at == Local(2026, 12, 18, 9, 0) && r->text == "den Geburtstag");
    r = ParseReminder("Erinnere mich in einer halben Stunde", now);
    CHECK(r && r->at == now + 1800 && r->text.empty());
    r = ParseReminder("Erinnere mich in zwei Stunden an das Brot", now);
    CHECK(r && r->at == now + 7200 && r->text == "das Brot");
    r = ParseReminder("Remind me at 5pm to call Ben", now);
    CHECK(r && r->at == Local(2026, 12, 17, 17, 0) && r->text == "call Ben");
    r = ParseReminder("remind me tomorrow at 7:15 am about the train", now);
    CHECK(r && r->at == Local(2026, 12, 18, 7, 15) && r->text == "the train");
    r = ParseReminder("Remind me in 10 minutes to check the oven", now);
    CHECK(r && r->at == now + 600 && r->text == "check the oven");
    // keine Zeit, kein Auftakt: an das Modell
    CHECK(!ParseReminder("Erinnere mich an den Tee", now));
    CHECK(!ParseReminder("Was ist eine Erinnerung?", now));
    CHECK(!ParseReminder("Erinnere", now));
    // über Mitternacht
    int64_t late = Local(2026, 12, 31, 23, 50);
    r = ParseReminder("Erinnere mich um 0:10 an Sekt", late);
    CHECK(r && r->at == Local(2027, 1, 1, 0, 10));
}

static void TestList() {
    ReminderList l;
    l.Add(300, "b", "id-b");
    l.Add(100, "a\tmit\nZeile", "id-a");
    CHECK(l.items()[0].id == "id-a" && l.dirty());
    CHECK(!l.Due(50) && l.Due(100) && l.Due(100)->id == "id-a");
    CHECK(l.Next(100) && l.Next(100)->id == "id-b");
    ReminderList m;
    m.Parse(l.Serialize());
    CHECK(m.items().size() == 2 && m.items()[0].text == "a\tmit\nZeile");
    CHECK(m.Snooze("id-a", 400) && m.items()[1].id == "id-a");
    // Abgleich: Hub kennt h1 und id-b (schon abgeglichen), hier wurde id-a angelegt und c gelöscht
    ReminderList s;
    s.MergeHub({{"id-b", 300, "b", true}, {"c", 500, "c", true}});
    CHECK(!s.dirty() && s.items().size() == 2);
    s.Remove("c");
    s.Add(100, "neu", "n1");
    CHECK(s.dirty() && s.deleted().size() == 1);
    s.MergeHub({{"id-b", 300, "b", true}, {"c", 500, "c", true}, {"h1", 50, "vom Handy", true}});
    CHECK(!s.dirty() && s.items().size() == 3);
    CHECK(s.items()[0].id == "h1" && s.items()[1].id == "n1" && s.items()[2].id == "id-b");
    // im Hub gelöscht → hier weg
    s.MergeHub({{"n1", 100, "neu", true}});
    CHECK(s.items().size() == 1 && s.items()[0].id == "n1");
    CHECK(s.ItemsJson() == R"([{"id":"n1","at":100,"text":"neu"}])");
    int64_t rev = 0;
    std::vector<Reminder> items;
    CHECK(ParseHubReminders(R"({"rev":4,"items":[{"id":"x","at":7,"text":"t"},{"id":"","at":1}]})", &rev, &items));
    CHECK(rev == 4 && items.size() == 1 && items[0].synced);
    CHECK(!ParseHubReminders("kaputt", &rev, &items));
}

int main() {
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    TestParse();
    TestList();
    std::string t, d;
    FormatClock(1797168720, false, &t, &d);
    CHECK(t == "14:32" && d == "Sonntag, 13. Dezember");
    FormatClock(1783148700, true, &t, &d);
    CHECK(t == "09:05" && d == "Saturday, July 4");  // Sommerzeit
    TEST_MAIN_END();
}
