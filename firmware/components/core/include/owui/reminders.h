// SPDX-License-Identifier: MIT
// Erinnerungen: „Erinnere mich um 17 Uhr an …“ am Gerät erkennen, Liste führen (NVS „reminders“), fällige
// melden und mit dem Hub abgleichen (dort lassen sie sich auch vom Handy anlegen). Zeiten in Unix-Sekunden;
// Uhrzeiten gelten in der lokalen Zeitzone (TZ setzt die Plattform).
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct Reminder {
    std::string id;
    int64_t at = 0;      // fällig (Unix-Sekunden)
    std::string text;
    bool synced = false; // dem Hub schon bekannt
};

struct ParsedReminder {
    int64_t at = 0;
    std::string text;  // leer = ohne Text
};

// Deutsch und Englisch: „Erinnere mich in 20 Minuten an den Tee“, „… morgen um 8 …“, „remind me at 5pm to …“.
// Ohne erkennbare Zeit: nullopt (dann geht der Satz wie bisher an das Modell).
std::optional<ParsedReminder> ParseReminder(std::string_view text, int64_t now);

class ReminderList {
public:
    static constexpr size_t kMax = 50;
    const std::vector<Reminder>& items() const { return items_; }
    const std::vector<std::string>& deleted() const { return deleted_; }  // seit dem letzten Abgleich gelöscht
    bool dirty() const;  // etwas für den Hub (neu oder gelöscht)
    Reminder& Add(int64_t at, std::string text, std::string id);
    bool Remove(const std::string& id);              // erledigt oder gelöscht
    bool Snooze(const std::string& id, int64_t at);  // neue Zeit (gilt als Änderung für den Hub)
    const Reminder* Due(int64_t now) const;          // die früheste fällige
    const Reminder* Next(int64_t now) const;         // die nächste noch nicht fällige
    std::string Serialize() const;
    void Parse(std::string_view s);
    // Abgleich: Stand des Hubs übernehmen, eigene neue behalten, eigene Löschungen anwenden. Danach alles „synced“.
    void MergeHub(const std::vector<Reminder>& hub);
    void MarkDeleted(const std::string& id) { deleted_.push_back(id); }  // Löschung erneut melden (Abgleich fehlgeschlagen)
    std::string ItemsJson() const;  // [{"id","at","text"}] für den Hub

private:
    std::vector<Reminder> items_;
    std::vector<std::string> deleted_;
    void Sort();
};

// {"rev":n,"items":[{"id","at","text"}]} vom Hub; false = unlesbar
bool ParseHubReminders(std::string_view json, int64_t* rev, std::vector<Reminder>* items);

// Zeitpunkt kurz: „17:30“ (heute) oder „18.12. 08:00“
std::string ReminderWhen(int64_t at, int64_t now);
// Uhr in der Statuszeile: „14:32“ und „Sonntag, 13. Dezember“ / „Sunday, December 13“ (lokale Zeit)
void FormatClock(int64_t unix_s, bool english, std::string* time, std::string* date);

}  // namespace owui
