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

## Regeln
1. Kleine, klar umrissene Änderungen. Erst lesen (`grep`, Dateien öffnen), dann ändern.
2. UI-Texte nie fest im Code: neue Texte mit
   `python3 tools/addstr.py NameId "Deutsch" "English"` anlegen und als `Tr(StrId::NameId)` verwenden.
3. Jede Verhaltensänderung bekommt einen Test (`host/tests/…` oder `hub/tests/…`) oder eine Sim-Szene.
   Bestehende Tests nicht abschwächen oder löschen.
4. Schnelle Prüfung während der Arbeit: `werkstatt/quick-check.sh` (Kern-Tests). Die vollständigen Prüfungen
   (Hub, WASM, E2E, Firmware-Build) laufen danach automatisch.
5. Keine Geheimnisse, Schlüssel, Passwörter oder privaten Adressen ins Repo.
6. Die Version nie per Hand ändern (`VERSION`, `PROJECT_VER`, README-Status) – das macht `tools/bump_version.py`
   beim Übernehmen. Einen kurzen Eintrag unter dem obersten CHANGELOG-Abschnitt darfst du ergänzen.
7. Code-Kommentare und Doku auf Deutsch, Bezeichner auf Englisch, Stil wie im umgebenden Code.
8. Keine neuen Abhängigkeiten ohne ausdrücklichen Auftrag; kein Netzwerkzugriff, kein `git push`.
9. Zum Schluss in zwei, drei Sätzen auf Deutsch zusammenfassen, was du geändert hast und warum.
