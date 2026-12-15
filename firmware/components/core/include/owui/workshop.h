// SPDX-License-Identifier: MIT
// Werkstatt: Aufträge an den lokalen Coding-Agenten (über den Hub, /api/werkstatt/*).
// Hier nur Datentypen und Parser; die Abläufe stehen im AppController (app_workshop.cc).
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct WorkshopTask {
    std::string id, title, state, detail, kind;  // state: wartet, arbeitet, prüft, bereit, fehlgeschlagen, …
    int64_t updated = 0;
    // Läuft noch etwas (Agent, Prüfungen, Übernehmen)?
    bool running() const { return state == "wartet" || state == "arbeitet" || state == "prüft" || state == "übernimmt"; }
};

struct WorkshopFile {
    std::string path;
    int add = 0, del = 0;
};

struct WorkshopCheck {
    std::string stage;
    bool ok = false;
    int secs = 0;
};

struct WorkshopDetail : WorkshopTask {
    std::string text, summary, version, firmware, check_log;
    std::string plan, phase;  // Planmodus: phase "plan" bis „Plan umsetzen“, dann "build"
    std::vector<WorkshopFile> files;
    int files_total = 0, add = 0, del = 0;
    std::vector<WorkshopCheck> checks;
    bool tests_changed = false, preview = false;
    std::vector<std::string> log, actions;
    bool Can(std::string_view action) const {
        for (auto& a : actions) if (a == action) return true;
        return false;
    }
};

struct WorkshopList {
    std::vector<WorkshopTask> tasks;
    std::string preview;  // Aufgabe, deren Stand in der Vorschau läuft
};

std::optional<WorkshopList> ParseWorkshopList(std::string_view json);
std::optional<WorkshopDetail> ParseWorkshopDetail(std::string_view json);
// {"text": "…"} für neue Aufträge und Nachbesserungen; plan: erst planen ({"plan": true})
std::string WorkshopTextBody(std::string_view text, bool plan = false);
// Symbol für den Zustand in Listen (✓ ✗ …), passt zur Geräteschrift
const char* WorkshopStateMark(std::string_view state);

}  // namespace owui
