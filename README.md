# OWUI Ink

Eigene Open-Source-Firmware für den **Metalio E-Ink4 Plus** (ESP32-S31, 4,7" E-Ink, optional 4G): ein moderner KI-Sprachassistent für **deine eigene [OpenWebUI](https://github.com/open-webui/open-webui)-Instanz**. Sprechen oder tippen, Antworten lesen und hören, mit deinen Modellen, Assistenten, Werkzeugen und Wissensdatenbanken. Oberfläche auf Deutsch und Englisch.

> **Status: 0.1.0 – Grundgerüst.** Konzept, Mockups, getesteter Firmware-Kern und Container stehen. Das Gerät selbst wird noch nicht unterstützt (siehe Fahrplan).

## Was es können soll
- **Halten zum Sprechen** (BOOT-Taste oder Bildschirm), Antwort erscheint live und wird Satz für Satz vorgelesen; erneut drücken unterbricht.
- **Bildschirmtastatur** QWERTZ/QWERTY mit Umlauten und Wortvorschlägen, Diktieren und Bearbeiten.
- **Bilder** aus Antworten (auch generierte) direkt auf dem E-Ink-Display.
- **WLAN und 4G** mit nahtlosem Umschalten, Datensparmodus, zweite Instanz-URL für unterwegs.
- **Docking-Modus** am USB-Strom: immer bereit, große Uhr, freihändig.
- **Einrichtung per QR-Code** am Handy oder über den Hub – ohne Tippen am Gerät.
- **owui-ink-hub** (Docker): virtuelles Gerät im Browser, Web-Flasher mit Backup der Originalfirmware, Updates, Relay für schnellere Antworten.

Installation mit Portainer: [`docs/portainer.md`](docs/portainer.md) · Bedienung und Tasten: [`docs/bedienung.md`](docs/bedienung.md) · Ausführlich: [`docs/konzept.md`](docs/konzept.md) · Architektur: [`docs/architektur.md`](docs/architektur.md) · OpenWebUI-API: [`docs/api-compat.md`](docs/api-compat.md)

## Aufbau
| Pfad | Inhalt |
|---|---|
| `firmware/` | ESP-IDF-6.1-Projekt (Ziel `esp32s31`) |
| `firmware/components/core/` | portabler Kern: AppController (Gesprächsablauf), OpenWebUI-Protokoll, Netzregeln, Markdown, E-Ink-Refresh, DE/EN |
| `firmware/components/ui/` | Oberfläche (LVGL 9.5): alle Bildschirme, Bildschirmtastatur |
| `host/` | Host-Tests des Kerns und PC-Simulator (Screenshots aller Bildschirme) |
| `web/device/` | virtuelles Gerät: Kern + Oberfläche als WebAssembly, läuft im Hub unter `/device/` |
| `hub/` | Begleit-Server (FastAPI) |
| `tools/mock_owui/` | OpenAI-kompatibler Mock für Tests |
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
Testbed mit OpenWebUI 0.14.0 und Mock (http://localhost:3000):
```bash
docker compose --profile test up --build
```

## Fahrplan
| Phase | Inhalt |
|---|---|
| 0 ✅ | Konzept, Mockups, Kern, Container, API-Prüfung |
| 1 | Kern vollständig, virtuelles Gerät (WebAssembly) im Hub, Einrichtungsseite, Hub v1 |
| 2 | Hardware: Display, Touch, Tasten, WLAN, 4G, Akku, Audio (sobald das Gerät da ist) |
| 3 | Sprache & Text Ende-zu-Ende, Bilder, Verlauf |
| 4 | Docking, Energie, Latenz-Feinschliff, OTA, Sicherheit |
| 5 | Beta |

## Lizenz
MIT für eigenen Code; übernommene Treiber behalten ihre Lizenzen (u. a. EPDiy LGPL-3.0), siehe [`docs/lizenzen.md`](docs/lizenzen.md).
