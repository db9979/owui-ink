# OWUI Ink

Eigene Open-Source-Firmware für den **Metalio E-Ink4 Plus** (ESP32-S31, 4,7" E-Ink, optional 4G): ein moderner KI-Sprachassistent für **deine eigene [OpenWebUI](https://github.com/open-webui/open-webui)-Instanz**. Sprechen oder tippen, Antworten lesen und hören, mit deinen Modellen, Assistenten, Werkzeugen und Wissensdatenbanken. Oberfläche auf Deutsch und Englisch.

> **Status: 0.36.0 – bereit für das Gerät.** Kern, Oberfläche (DE/EN), Hub, Ersteinrichtung und signierte Updates sind fertig und getestet: im PC-Simulator, als WebAssembly-Gerät im Hub und gegen eine echte OpenWebUI 0.14. Die Firmware baut für den ESP32-S31 mit WLAN, Einrichtungs-WLAN und der **Board-Schicht des Herstellers** (Display, Touch, Tasten, Akku). Noch **nicht auf dem Gerät erprobt**; Audio, Vorderlicht, 4G und Bluetooth fehlen noch ([`docs/hardware.md`](docs/hardware.md)).

## Was es kann
Fertig in Kern und Oberfläche (läuft heute im virtuellen Gerät):
- **Halten zum Sprechen** (BOOT-Taste oder Bildschirm), Antwort erscheint live und wird Satz für Satz vorgelesen; erneut drücken unterbricht. **Live-Status** von Websuche, Wissen und Werkzeugen.
- **Bildschirmtastatur** QWERTZ/QWERTY mit Umlauten, **Wortvorschlägen, nächstem Wort und Tippfehler-Korrektur**, Diktieren ins Textfeld.
- **Modelle, Assistenten, Werkzeuge, Wissen** aus deiner OpenWebUI; Quellen-Seite mit allen Links.
- **Chats** fortsetzen, durchsuchen, anpinnen und löschen.
- **Lesemodus** für lange Antworten, **Notizen** (OpenWebUI, auch „Notiz: …“ per Sprache, offline gepuffert),
  **Bücher** (EPUB und PDF über den Hub, in Ordnern, Lesestand am Gerät) und **Fragen zu Fotos** (Foto vom Handy über den Hub).
- **Einstellungen am Gerät** (Licht, Lichtfarbe, Schriftgröße, Lautstärke, Standby) – oder **aus der Ferne im Hub**.
- **Ersteinrichtung** am Handy (QR-Code, WLAN-Liste) mit **Kopplung über den Hub** per Code oder Eintragen von Hand; **Verbindung prüfen** im Hub.
- **Bluetooth-Tastatur** (Bedienlogik, DE/US) und **Freihand fragen** bis zur Sprechpause – Treiber folgen mit der Hardware.
- **Schnell:** Relay über den Hub, offene Verbindungen, Vorlesen ab dem ersten Teilsatz; Geschwindigkeitsvergleich der Modelle im Hub.
- **Werkstatt:** OWUI Ink vom Gerät aus weiterentwickeln. Ein lokaler Coding-Agent (opencode mit deinem eigenen Modell, ohne externe KI) setzt Aufträge um, alle Prüfungen laufen, das Ergebnis ist sofort im virtuellen Gerät zu sehen und kommt nach „Übernehmen“ als signiertes Update aufs Gerät ([`docs/werkstatt.md`](docs/werkstatt.md)).
- **Signierte Firmware-Updates** mit automatischem Rückfall; der Hub zeigt je Gerät, ob ein Update klappte ([`docs/updates.md`](docs/updates.md)).
- **Ohne Netz:** gelesene und für offline geladene Bücher, die letzten Chats und Mitteilungen bleiben lesbar; Fragen, Notizen, Gelesen-Markierungen und Antworten warten auch über einen Neustart aufs Netz ([`docs/bedienung.md`](docs/bedienung.md#ohne-netz)).

Geplant bzw. erst auf der Hardware prüfbar:
- **Bilder** aus Antworten (auch generierte) direkt auf dem E-Ink-Display.
- **WLAN und 4G** mit nahtlosem Umschalten, Datensparmodus, zweite Instanz-URL für unterwegs.
- **Docking-Modus** am USB-Strom: immer bereit, große Uhr, freihändig.
- **owui-ink-hub** (Docker, Weboberfläche mit Seitenleiste im E-Ink-Stil): virtuelles Gerät im Browser ✅, Geräte-Einstellungen und eigene Wörter ✅, Bücher und Foto-Seite ✅, Updates ✅, Relay für schnellere Antworten ✅, Web-Flasher mit Backup der Originalfirmware.
- Ideen und ihr Stand (Bluetooth-Tastatur und Aktivierungswort: Logik fertig, Treiber offen; E-Book-Vorlagen wie CrossPoint Reader): [`docs/ideen.md`](docs/ideen.md). Alle Änderungen: [`CHANGELOG.md`](CHANGELOG.md).

Hardware und Inbetriebnahme: [`docs/hardware.md`](docs/hardware.md) · Installation mit Portainer: [`docs/portainer.md`](docs/portainer.md) · Bedienung und Tasten: [`docs/bedienung.md`](docs/bedienung.md) · Ausführlich: [`docs/konzept.md`](docs/konzept.md) · Architektur: [`docs/architektur.md`](docs/architektur.md) · OpenWebUI-API: [`docs/api-compat.md`](docs/api-compat.md)

## Aufbau
| Pfad | Inhalt |
|---|---|
| `firmware/` | ESP-IDF-6.1-Projekt (Ziel `esp32s31`) |
| `firmware/components/core/` | portabler Kern: AppController (Gesprächsablauf), OpenWebUI-Protokoll, Netzregeln, Markdown, E-Ink-Refresh, DE/EN |
| `firmware/components/epdiy/`, `plus_hal/` | Display-Treiber und Board-HAL des Herstellers (LGPL-3.0 bzw. MIT) |
| `firmware/main/` | Gerät: WLAN, HTTPS, Speicher, Board-Anbindung |
| `firmware/components/ui/` | Oberfläche (LVGL 9.5): alle Bildschirme, Bildschirmtastatur |
| `host/` | Host-Tests des Kerns und PC-Simulator (Screenshots aller Bildschirme) |
| `web/device/` | virtuelles Gerät: Kern + Oberfläche als WebAssembly, läuft im Hub unter `/device/` |
| `hub/` | Begleit-Server (FastAPI) |
| `werkstatt/`, `AGENTS.md` | Werkstatt: Dienst, Prüfskript, opencode-Konfiguration, Regeln für den Agenten |
| `tools/` | Mocks für Tests (`mock_owui/`, `mock_werkstatt.py`), OTA-Signatur, `addstr.py` (UI-Texte), `bump_version.py` |
| `docker/`, `docker-compose.yml` | Build-, Hub-, Mock- und Testbed-Container |

## Schnellstart (Entwicklung)
Kern-Tests:
```bash
cmake -S host -B build/host && cmake --build build/host -j && ctest --test-dir build/host --output-on-failure
```
Firmware bauen (Ergebnis in `dist/`):
```bash
docker compose run --rm build
```
Hub starten (http://localhost:8800):
```bash
docker compose --profile hub up -d --build
```
Virtuelles Gerät bauen und gegen den Mock testen (Emscripten, Node mit Playwright):
```bash
emcmake cmake -S web/device -B build/device -DCMAKE_BUILD_TYPE=Release && cmake --build build/device -j
python3 tools/mock_owui/mock_owui.py --port 9200 &
(cd hub && OWUI_URL=http://127.0.0.1:9200 OWUI_API_KEY=test OWUI_INK_DEVICE_DIR=../build/device/dist uvicorn app.main:app --port 8810 &)
node web/device/tests/e2e.cjs http://127.0.0.1:8810/device/ build/e2e
```
Werkstatt-Prüfungen wie im Container (Stufen frei wählbar):
```bash
WERKSTATT_STAGES=ctest,hub,sim werkstatt/check.sh . build/check
```
Testbed mit OpenWebUI 0.14.0 und Mock (http://localhost:3000):
```bash
docker compose --profile test up --build
```

## Fahrplan
| Phase | Inhalt |
|---|---|
| 0 ✅ | Konzept, Mockups, Kern, Container, API-Prüfung |
| 1 ✅ | Kern vollständig, virtuelles Gerät (WebAssembly) im Hub, Einrichtungsseite, Hub v1 |
| 2 🟡 | Hardware: Board-Schicht des Herstellers (Display, Touch, Tasten, Akku), WLAN, Einrichtung – **baut, wartet auf den Test am Gerät**; offen: Audio, Vorderlicht, 4G, Bluetooth, Aktivierungswort ([`docs/hardware.md`](docs/hardware.md)) |
| 3 🟡 | Sprache & Text Ende-zu-Ende, Bilder, Verlauf – Software fertig, Test auf der Hardware offen |
| 4 🟡 | Docking, Energie, Latenz, OTA, Sicherheit – signierte OTA mit Rückfall fertig; Energie/Latenz nur auf Hardware messbar |
| 4b ✅ | Extras ohne Hardware: Lesemodus, Notizen, Fragen zu Fotos, E-Book-Reader (0.12.0) |
| 5 | Beta |

## Lizenz
MIT für eigenen Code; übernommene Treiber behalten ihre Lizenzen (u. a. EPDiy LGPL-3.0), siehe [`docs/lizenzen.md`](docs/lizenzen.md).
