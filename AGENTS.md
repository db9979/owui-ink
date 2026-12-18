# Regeln für Coding-Agenten (OWUI Ink)

Dieses Repo ist die Firmware „OWUI Ink“ für den Metalio E-Ink4 Plus (ESP32-S31), ein Hub (Python/FastAPI)
und ein virtuelles Gerät (WebAssembly). Du arbeitest in einer Arbeitskopie auf einem eigenen Zweig.
Gepusht und übernommen wird nicht von dir, sondern erst nach bestandenen Prüfungen und Freigabe.

## Aufbau
- `firmware/components/core/` – portabler Kern (C++17): OpenWebUI-Protokoll, AppController, Parser.
  Läuft auf dem Gerät, im PC-Simulator und als WASM. Keine ESP-IDF-Header hier.
- `firmware/components/ui/` – LVGL-Oberfläche (`ui_*.cc`), Bildschirme über `Screen::…`.
- `firmware/main/`, `firmware/components/plus_hal`, `epdiy` – nur Gerät; Herstellercode nicht umbauen.
- `host/tests/` – Kern-Tests (ctest), `host/sim/` – Simulator mit Szenen (PNG je Bildschirm).
- `hub/app/` – Hub (`main.py`, `static/index.html`), Tests in `hub/tests/`.
- `web/device/` – WASM-Gerät, E2E-Test `web/device/tests/e2e.cjs`.
- `docs/` – Doku auf Deutsch.

## Arbeitsweise (wichtig, die Zeit ist begrenzt)
- Du stehst im Repo-Wurzelordner. Nutze relative Pfade und die eingebauten Werkzeuge **read, grep, glob, list,
  edit**. Shell nur für die erlaubten Befehle: `git status/diff/log/show/rev-parse/ls-files`,
  `git branch --show-current`, `ls`, `cat`, `head`, `tail`, `wc`, `grep`, `tools/addstr.py`, `werkstatt/quick-check.sh`.
  Ein Befehl pro Aufruf (keine `;`, `&&`). Wird ein Befehl abgelehnt, nicht umformuliert erneut versuchen.
- Erst die Karte unten lesen, dann gezielt höchstens 10–15 Dateien öffnen, dann ändern. Nicht das ganze Repo
  durchsuchen. Ein Lauf hat ein Zeitlimit (meist 30 min); was bis dahin geändert ist, bleibt erhalten.
- Lieber eine kleine, fertige Änderung mit Test als eine große, halbe.
- Fehlt etwas Grundlegendes (z. B. eine Datenquelle auf dem Gerät), baue nicht drumherum, sondern sag es in der
  Zusammenfassung und schlage den nötigen Schritt vor.

## Karte: wo steht was
| Thema | Dateien |
|---|---|
| Bildschirme (Liste) | `firmware/components/ui/include/owui_ui/ui.h` (`enum class Screen`, `struct DeviceStatus`) |
| Bildschirm bauen | `ui_screens.cc` (Assistenten, Chats, Netz, **Dock**, Einrichtung, Meeting), `ui_settings.cc` (Einstellungen, Tasten, **Standby/`BuildSleep`**, Ausschalten), `ui_conversation.cc` (Gespräch, Bild, Quellen), `ui_keyboard.cc`, `ui_reader.cc`, `ui_notes.cc` (Notizen, Bücher), `ui_workshop.cc` – alle in `firmware/components/ui/src/` |
| Ablauf der Oberfläche | `firmware/components/ui/src/ui.cc` (`Show`, `Build`, Statusleiste `BuildStatusBar`, Tasten `OnKey`), Zustand in `ui_impl.h` |
| Schriften, Farben, Bausteine | `ui_internal.h` (`F().clock`, `Label`, `Button`, `Box`), `theme.cc`, `fonts.cc` |
| UI-Texte DE/EN | `firmware/components/core/include/owui/i18n.h` (`StrId`), `src/i18n.cc` – neue nur mit `tools/addstr.py` |
| Gesprächslogik, Hub, Werkstatt | `firmware/components/core/src/app_controller.cc` (Gespräch, Chats, HTTP-Hilfen), `app_workshop.cc`, `app_meeting.cc`, `app_notes.cc` (Notizen, Vokabeln), `app_books.cc` (Bücher, Foto vom Handy, Wörterbuch, Hörbuch), `app_reminders.cc`, `app_images.cc` (Bilder), `app_diag.cc` (Audio-Test, Rahmentasten), `include/owui/app_controller.h`; neue Datei in `OWUI_CORE_SRCS` (`firmware/components/core/CMakeLists.txt`) |
| Geräte-Einstellungen | `include/owui/device_settings.h`, `src/device_settings.cc`, Test `host/tests/test_device_settings.cc` |
| Uhrzeit/Datum | Text in `DeviceStatus::time/date`. Gerät: SNTP plus Zeitzone aus der Einstellung `tz`, gesetzt jede Minute von `ClockTick` (`firmware/main/app_main.cc`, Format aus `FormatClock` in `owui/reminders.h`). Virtuelles Gerät: `owui_set_clock`; Tests spulen mit `owui_advance_clock` vor. |
| Gerät (nur Hardware) | `firmware/main/app_main.cc` (setzt `DeviceStatus`), `board_plus.cc`; Herstellercode `plus_hal/`, `epdiy/` nicht ändern (eigene Ergänzungen in `plus_hal` wie `SetFrontlightLevel`, `PollEdgeTouch` und `ReadPower` stehen in `PROVENANCE.upstream.json`); Energie (Taktsenkung, Standby) in `power_esp.cc`, Zustand aus `System::SetPowerMode` |
| Kern-Tests | `host/tests/test_*.cc` mit `host/tests/check.h`; neue Datei in `host/CMakeLists.txt` (foreach-Liste) eintragen |
| Simulator-Szenen | `host/sim/sim_main.cc` (Szenen nummeriert, je ein PNG); läuft auch englisch (`OWUI_SIM_LANG_EN=1`) – Texte in Prüfungen deshalb über `Tr(StrId::…)` |
| Hub | `hub/app/main.py`, Oberfläche `hub/app/static/`, Tests `hub/tests/` |
| Virtuelles Gerät | `web/device/device_main.cc`, `web/device/page/`, E2E `web/device/tests/e2e.cjs` |

## Regeln
1. Kleine, klar umrissene Änderungen. Erst lesen (`grep`, Dateien öffnen), dann ändern.
2. UI-Texte nie fest im Code: neue Texte mit
   `python3 tools/addstr.py NameId "Deutsch" "English"` anlegen und als `Tr(StrId::NameId)` verwenden.
3. Jede Verhaltensänderung bekommt einen Test (`host/tests/…` oder `hub/tests/…`) oder eine Sim-Szene.
   Bestehende Tests nicht abschwächen oder löschen.
4. Schnelle Prüfung während der Arbeit: `werkstatt/quick-check.sh` (Kern-Tests), `werkstatt/quick-check.sh hub`
   (Hub-Tests), `werkstatt/quick-check.sh wasm` (virtuelles Gerät) oder `werkstatt/quick-check.sh alle`. Einen unbrauchbaren Build-Ordner legt das Skript selbst
   neu an; im Zweifel einmal `werkstatt/quick-check.sh neu`. Nicht selbst in `build/`, CMake-Interna, Dateirechte oder
   Nutzer/Gruppen suchen und keine Build-Dateien im Repo (`CMakeLists.txt`, `*.cmake`, `quick-check.sh`) ändern, um die
   Umgebung zu umgehen – das ist ein Umgebungsfehler (siehe unten). Andere Testbefehle (`python3 -m unittest …`, `ctest`) sind
   gesperrt – immer über dieses Skript. Die vollständigen Prüfungen (Hub, WASM, E2E, Firmware-Build) laufen danach
   automatisch. Scheitert eine Prüfung an der Umgebung (fehlende Rechte, fehlende Werkzeuge im Container) statt an
   deinem Code, nicht in Systemordnern suchen: kurz in der Zusammenfassung melden und aufhören.
5. Keine Geheimnisse, Schlüssel, Passwörter oder privaten Adressen ins Repo.
6. Die Version nie per Hand ändern (`VERSION`, `PROJECT_VER`, README-Status) – das macht `tools/bump_version.py`
   beim Übernehmen. Einen kurzen Eintrag unter dem obersten CHANGELOG-Abschnitt darfst du ergänzen.
7. Code-Kommentare und Doku auf Deutsch, Bezeichner auf Englisch, Stil wie im umgebenden Code.
8. Keine neuen Abhängigkeiten ohne ausdrücklichen Auftrag; kein Netzwerkzugriff, kein `git push`.
9. Zum Schluss in zwei, drei Sätzen auf Deutsch zusammenfassen, was du geändert hast und warum.
