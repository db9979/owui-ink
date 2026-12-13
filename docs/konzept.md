# Konzept: OWUI Ink

> Stand 13.12.2026 · freigegebener Projektplan. Mockups: siehe README.


## Kontext
Der Metalio E-Ink4 Plus soll ein reiner, moderner KI-Sprachassistent werden, der an die **eigene OpenWebUI-Instanz** des Nutzers angebunden ist (URL + API-Key frei hinterlegbar). Spracheingabe, Sprachausgabe und die Modelle, Assistenten (Workspace-Modelle), Tools und Wissensdatenbanken der Instanz werden genutzt. UI auf Deutsch/Englisch. Entscheidungen des Nutzers: **komplett neue Firmware**, **nur Assistent** (keine Reader/Wallpaper/Hersteller-Cloud-Apps; später erweiterbar), **Gerät kommt noch** (erst Simulator + PC-Tests), **Repo: https://github.com/db9979/owui-ink**, **feste Hochformat-Nutzung** (684×1216, keine Rotation), **Docking-Modus**, **maximale Reaktionsgeschwindigkeit** als oberstes UX-Ziel, **Bilder aus OpenWebUI-Antworten anzeigen**, alles Web-/Server-seitige als **Docker-Container**, **4G (Mobilfunk) muss unterstützt und nutzbar sein**. Kein eigenes Design-System vorhanden → Mockups im Look „Papier Klassisch“ (#FFFFFF / #111111 / #1A1A1A / #7A7A7A). duoreader.pages.dev war aus der Sandbox nicht erreichbar (DNS blockiert) – Inhalte bitte bei Bedarf nachliefern.

### Erkenntnisse aus dem Hersteller-Repo (CloudZao/Metalio-E-INK4-Plus, MIT)
- MCU **ESP32-S31** (RISC-V, 16 MB Flash, Octal-PSRAM), **ESP-IDF 6.1** Pflicht.
- Display ED047TC2 4,7" parallel, 684×1216 (Portrait), Treiber **EPDiy + TPS65185**, Touch FT6336U (I2C 0x38), IO-Expander TCA9555 (0x20), Akku BQ27220, Lader CX25601N, RTC PCF8563, Frontlight GPIO6/7.
- **Audio läuft über einen externen BT-Audio-Chip**: UART1 (GPIO39/38, 115200, AT-Befehle, Mode 1 = lokales Audio) + I2S (BCLK42/WS43/DOUT44/DIN45, ESP ist I2S-Slave, 16 kHz, Stereo 32-bit-Slots, Capture >>12). PA_EN = TCA P0.4, BT/PA-Rail = TCA P1.4. Doku: `docs/ble_chip-audio-protocol.en.md`.
- Tasten: BOOT GPIO61, POWER = TCA P1.7, Vol+/- = TCA P1.0/P1.1, Touch-Bezel-Tasten HOME/PREV/NEXT (FT-Koordinaten y≈1600).
- **4G-Modul „NT26“** (Cat-1, AT-Befehle im Eigencomm-Stil, externe + interne SIM wählbar) an UART2: TX GPIO58, RX GPIO59, MRDY GPIO60, SRDY GPIO3. Datenpfad: **Ethernet-Frames über UART (UHCI-DMA) → `iot_eth` → echtes lwIP-Netif** (`main/boards/common/board/uart_eth_modem.{h,cc}`, Apache-2.0; Komponenten `components/78__uart-uhci`, `components/espressif__iot_eth`). Reset teilt sich das Modul mit dem Touch (TCA P1.2, muss high bleiben), Versorgung mit BT/PA (TCA P1.4). Hersteller erkennt das Modul beim ersten Start und speichert es; die „global“-Variante ist nur WLAN. Hersteller wechselt WLAN↔4G nur mit Neustart – wir machen das nahtlos.
- **Offizielles Minimal-Skelett** für neue Firmware: `tools/firmware-pocket-skill/metalio-plus-firmware/skills/firmware-build/assets/plus-app-base/` (epdiy-Board, `plus_hal`: Power-Key, Volume-Key, BQ27220, CX25601N, Mono/Gray4-Frames). Ideal als Hardware-Startpunkt für „komplett neu“.
- Lizenz: EPDiy ist **LGPL-3.0** (`skills/license-compliance/licenses/driver-origin.md`), Waveforms Apache-2.0 → unsere Firmware wird **Open Source** veröffentlicht (eigener Code MIT, EPDiy als separate LGPL-Komponente).

„Komplett neu“ heißt hier: eigene Architektur, eigene App/UI/Netz/Audio-Logik. Low-Level-Treiber (EPDiy-Board, Power-ICs, BT-Chip-Init, Pinout) übernehmen wir gezielt mit Quellenangabe aus dem Skelett – alles andere wäre Monate reiner Reverse-Engineering-Arbeit ohne UX-Gewinn.

---

## Das Team (Rollen; in der Umsetzung als spezialisierte Sub-Agenten, ich koordiniere)
| Rolle | Verantwortung |
|---|---|
| Product/UX-Lead | Flows, Mockups, Akzeptanzkriterien, Texte DE/EN |
| E-Ink-UI-Designer | Layout-Raster, Typo, Graustufen, Refresh-Strategie (keine Scroll-UI, Seiten) |
| Embedded-Lead | ESP-IDF-Architektur, HAL, Tasks/Speicher, Power-Management |
| Audio/Voice-Engineer | BT-Chip/I2S, Aufnahme→Ogg/Opus, MP3-Wiedergabe, Push-to-Talk, Barge-in |
| OpenWebUI-Integrations-Engineer | API-Client, SSE-Streaming, STT/TTS, Chat-Sync, Kompatibilitätsmatrix |
| Web/Setup-Engineer | Alles als **Docker-Container** (siehe Abschnitt „Docker-Stack“): Companion-Hub (Web-Flasher, OTA-Server, Geräteverwaltung), Build- und Test-Container; dazu die Einrichtungsseite des Geräts |
| Security-Engineer | Schlüsselablage, TLS/eigene CA, Flash-/NVS-Verschlüsselung, Threat-Model |
| QA | Host-Unit-Tests, Mock-Server, echte OpenWebUI im Test, Hardware-Testmatrix |

---

## Produktkonzept & UX

**Bedienprinzip:** Eine Geste für alles – **BOOT-Taste oder großen „Halten zum Sprechen“-Button halten**, loslassen = senden. Antwort erscheint seitenweise (PREV/NEXT bzw. Wischen) und wird gleichzeitig vorgelesen. Erneutes Halten unterbricht die Sprachausgabe (Barge-in). Vol+/- = Lautstärke, HOME = zurück.

**Texteingabe per Bildschirmtastatur (gleichwertig zur Sprache):**
- Bottom-Bar hat einen Umschalter 🎤 ⇄ ⌨. Mit ⌨ fährt eine E-Ink-optimierte Tastatur hoch (unteres Drittel, große Tasten ≈ 60×80 px), darüber ein mehrzeiliges Eingabefeld und [Senden].
- Layouts: **QWERTZ (Deutsch)** mit eigener Umlaut-Reihe (ä ö ü ß), **QWERTY (Englisch)**; Ebenen für Zahlen/Sonderzeichen, Shift/Caps, Lange-Drücken für Akzente, Cursor-Steuerung per Wischen auf der Leertaste.
- **Reaktionszeit:** jeder Tastendruck = Haptik + Teil-Refresh nur von Taste und Textzeile mit schneller Waveform (Ziel < 80 ms sichtbar); voller Refresh der Tastatur erst beim Schließen.
- **Wortvorschläge** (DE/EN-Wörterbuch im Flash, lernt lokal dazu) über der Tastatur.
- **Hybrid:** diktieren ins Eingabefeld (STT-Ergebnis erst bearbeiten, dann senden), Text bearbeiten und erneut senden, Antwort kopieren und als Basis für eine neue Frage nehmen.
- Die gleiche Tastatur dient als Rückfall für WLAN-Passwort, APN/SIM-PIN und Instanz-URL/API-Key direkt am Gerät (der QR-/Hub-Weg bleibt der bequemste).
- Später optional: Bluetooth-Tastatur (BLE-HID; der NimBLE-Central-Stack ist vorhanden).

**Ausrichtung:** ausschließlich Hochformat 684×1216; Layout-Raster, Fonts und Bildskalierung sind fest darauf ausgelegt (kein Rotationscode, Beschleunigungssensor nur für Aufwachen/Docking-Erkennung).

**Docking-Modus** (automatisch, sobald USB-Strom anliegt – erkannt über CX25601N/BQ27220; manuell abschaltbar):
- „Immer bereit“: kein Deep-Sleep, WLAN ohne Power-Save, TLS-Verbindung zur Instanz warm gehalten, Audio-Rail vorgewärmt → Sprechen ohne Aufwachverzögerung.
- Dock-Screen: große Uhr, Datum, gewählter Assistent, letzte Antwort-Kurzfassung, großer Sprech-Button; Tippen irgendwo = Sprechen starten (Hands-free-Variante: Tippen startet, Sprechpause beendet automatisch per VAD).
- Frontlight optional nach Zeitplan, periodischer Voll-Refresh gegen Ghosting nachts.
- Später: Wake-Word nur im Docking-Modus (Strom ist da).
- Abziehen → zurück in den Akku-Sparmodus, laufendes Gespräch bleibt erhalten.

**Zustände sichtbar machen (E-Ink-gerecht, nur Teil-Refresh der Statuszone):** Bereit → Hört zu (großer Indikator) → Transkribiert → Denkt nach → Schreibt/Spricht → Fertig. Haptik-Puls bei Start/Ende der Aufnahme.

**Screens**
1. **Erststart:** Sprache wählen (Deutsch / English).
2. **Einrichtung ohne Tippen am Gerät:** Gerät öffnet WLAN „OWUI-Ink-XXXX“, zeigt QR-Code → Handy verbindet sich, Captive-Portal öffnet Einrichtungsseite: WLAN wählen, **OpenWebUI-URL**, **API-Key** (Hinweis: OpenWebUI → Einstellungen → Konto → API-Schlüssel), optional eigene CA / Zusatz-Header (z. B. Cloudflare Access). Button „Verbindung testen“ prüft `/api/version`, `/api/models`, STT/TTS-Verfügbarkeit und zeigt klar, was fehlt. Alternativ: Gerät im `owui-ink-hub`-Container per Pairing-Code koppeln und dort konfigurieren.
3. **Gespräch (Hauptscreen):** Statusleiste (Assistentenname, Uhrzeit, WLAN, Akku) · Gesprächsseite mit Markdown-Rendering (Überschriften, Fett, Listen, Code, einfache Tabellen) · Seitenzahl · Bottom-Bar: [Assistent] [● Halten zum Sprechen] [Neu].
4. **Assistent wählen:** Liste der Modelle/Workspace-Assistenten der Instanz (Name, Beschreibung), Favoriten oben.
5. **Verlauf:** Chats aus OpenWebUI (werden synchronisiert → auch im Browser sichtbar), fortsetzen.
6. **Einstellungen:** Sprache · Stimme (TTS an/aus, Stimme aus `/api/v1/audio/voices`, Tempo) · Antwortmodus (Sprechen+Text / nur Text) · Websuche an/aus · Instanz (URL, Test, Key ändern via QR-Portal) · WLAN · Display (Refresh-Modus, Frontlight) · Energie · Update · Über · Zurücksetzen.
7. **Standby:** Uhr, Akku, letzte Antwort-Kurzfassung, Hinweis „BOOT halten zum Sprechen“ (E-Ink hält Bild stromlos).
8. **Fehler mit Lösungsweg:** Instanz nicht erreichbar · Key ungültig · STT/TTS auf der Instanz nicht konfiguriert · kein WLAN · Akku leer.

**ASCII-Skizze Hauptscreen (684×1216)**
```
┌──────────────────────────────────────┐
│ ◆ Recherche-Assistent   14:32 ▂▄▆ 82%│
├──────────────────────────────────────┤
│ Du: Was steht heute an?              │
│                                      │
│ Assistent:                           │
│ ## Dein Tag                          │
│ • 10:00 Team-Call                    │
│ • 13:30 Zahnarzt …                   │
│                                      │
│                              2 / 3   │
├──────────────────────────────────────┤
│ [Assistent]  ( ● Halten )   [ Neu ]  │
└──────────────────────────────────────┘
```
Ausführliche, klickbare Mockups (alle Screens + Einrichtungs-Webseite) folgen als HTML-Artefakt direkt nach Freigabe.

---

## Technische Architektur

**Stack:** ESP-IDF 6.1, C++17, FreeRTOS-Tasks, **LVGL 9** (4-bit Graustufen-Rendering, eigener EPD-Flush mit Refresh-Scheduler: Teil-Refresh DU für Status/Streaming-Text, GC16-Vollrefresh bei Seitenwechsel bzw. alle N Teil-Refreshes gegen Ghosting), Schrift: Inter/Noto Sans (OFL) mit Latin-Ext (Umlaute, ß, „“) als vorgerenderte LVGL-Fonts.

**OpenWebUI-Anbindung (direkt vom Gerät, kein Zusatzserver nötig)**
- Auth: `Authorization: Bearer <API-Key>`.
- `GET /api/version`, `GET /api/config` → Kompatibilitätscheck.
- `GET /api/models` → Modelle + Workspace-Assistenten (System-Prompt, Tools, Wissen sind serverseitig am Modell gebunden → Gerät wählt nur das Modell).
- `POST /api/chat/completions` mit `stream:true` (SSE), optional `tool_ids`, `features.web_search`.
- `POST /api/v1/audio/transcriptions` (multipart, Ogg/Opus 16 kHz mono, Fallback WAV) → nutzt die STT-Engine der Instanz (Whisper/OpenAI/…).
- `POST /api/v1/audio/speech` → TTS der Instanz (MP3) → Dekodierung mit minimp3.
- `POST /api/v1/chats/new` / `/api/v1/chats/{id}` → Verlauf landet in OpenWebUI.
- **Geprüft gegen OpenWebUI 0.14.0** – Ergebnis und gewählter Aufrufweg (Schnell-Pfad mit Streaming, Voll-Pfad über Hub-Relay bzw. Polling): `docs/api-compat.md`, Abschnitt 9.

**Geschwindigkeit & Reaktionszeit (oberstes UX-Ziel)**

Latenz-Budget (Ziel im LAN, Messpunkte werden in der Firmware geloggt und im Hub angezeigt):
| Ereignis | Ziel |
|---|---|
| Taste/Touch → Haptik + sichtbare Reaktion | < 100 ms |
| Tastendruck Bildschirmtastatur → Zeichen sichtbar | < 80 ms |
| Aufwachen aus Standby → bereit zum Sprechen | < 1,5 s (Docking: 0 s) |
| Loslassen → Transkript sichtbar | < 1,5 s (abhängig von STT der Instanz) |
| Loslassen → erstes Antwort-Token auf dem Display | < 2,5 s |
| Loslassen → erste Sprachausgabe | < 3,5 s |

Maßnahmen:
- **Sofort-Feedback lokal**: Haptik + schneller E-Ink-Teil-Refresh (A2/DU-Waveform) nur der betroffenen Region, bevor irgendeine Netzanfrage läuft.
- **Upload während des Sprechens**: Ogg/Opus wird per Chunked-Transfer schon während der Aufnahme gestreamt; beim Loslassen fehlen nur die letzten Millisekunden.
- **Warme Verbindungen**: HTTP-Keep-Alive + TLS-Session-Resumption zur Instanz, Vorab-Verbindungsaufbau beim Drücken der Taste (vor dem Sprechen).
- **Streaming überall**: LLM per SSE; Text wird zeilenweise gerendert (nur geänderte Zeilen, Batching ~250–400 ms, Waveform „schnell“; sauberer GC16-Refresh erst, wenn die Seite fertig ist).
- **Satzweise TTS-Pipeline**: erster Satz sofort an `/audio/speech`, bis zu 2 Requests parallel, Wiedergabe-Queue; Markdown/Code für TTS bereinigt („Codeblock ausgelassen“).
- **Barge-in**: Taste unterbricht Wiedergabe und Stream sofort (Request-Abbruch, Queue leeren).
- **Vorladen & Cache**: Modellliste, Stimmen, letzte Chats, Fonts-Glyphen im PSRAM; Einstellungen ändern ohne Neustart.
- **Performance-Profil während Interaktion**: CPU auf Maximaltakt, WLAN-Power-Save aus; danach zurück in Sparmodus.
- **Task-Architektur**: getrennte Tasks für UI/Render, Netzwerk, Audio-Capture, Audio-Playback, Bilddekodierung mit klaren Prioritäten → UI blockiert nie auf Netz oder Dekodierung.
- **VAD** (Sprechpausenerkennung) optional: beendet Aufnahme automatisch im Hands-free-/Docking-Modus.

**Bilder aus OpenWebUI-Antworten**
- Erkennung: Markdown-Bilder `![…](url)` (inkl. relativer Instanz-Pfade wie `/api/v1/files/{id}/content` und Bildgenerierung), `files`/Bild-Anhänge in der Antwort sowie `data:`-URIs.
- Laden mit Auth-Header vom Instanz-Host, Größenlimit + Abbruch bei Seitenwechsel.
- Dekodierung: JPEG (esp_new_jpeg, Downscale beim Dekodieren), PNG (libspng), WebP (libwebp-Decoder) in PSRAM; Skalierung auf Inhaltsbreite (≈652 px), Graustufen-Wandlung mit Gamma + Dithering auf 16 Graustufen, GC16-Refresh nur für die Bildregion.
- Darstellung: Bild inline in der Seitenpaginierung (Platzhalter mit Ladeanzeige, Text läuft sofort weiter), Tippen → Vollbild-Ansicht 684×1216, Zurück per HOME.
- Optionaler Hub-Proxy: der `owui-ink-hub` kann sehr große/exotische Bilder (GIF, AVIF, SVG) serverseitig verkleinern und als Graustufen-PNG liefern.

**4G / Mobilfunk**
- **Ein Netzwerk-Manager für WLAN + 4G**: beide als lwIP-Netif (4G über `uart_eth_modem` + `iot_eth`), dadurch läuft derselbe HTTPS/SSE/Upload-Code über beide Wege. Modi: *Automatisch* (WLAN bevorzugt, 4G als Fallback), *Nur WLAN*, *Nur 4G*. **Umschalten ohne Neustart**; ein laufendes Gespräch wird nach einem Wechsel automatisch wiederaufgenommen (Request-Retry mit Idempotenz, Chat-ID bleibt).
- **Schneller Failover**: WLAN-Verlust wird über Link-Events + Health-Ping zur Instanz erkannt; das 4G-Modul bleibt im Akkubetrieb im Modem-Sleep (MRDY/SRDY) registriert und ist in ~1 s datenbereit statt kalt zu starten. Im Docking-Modus beide Wege aktiv („Hot Standby“).
- **Einrichtung**: SIM-Auswahl (extern/intern), SIM-PIN, APN (automatisch aus Provider-Liste für DE/AT/CH + manuell), Roaming an/aus – auf dem Gerät, in der Einrichtungsseite und im Hub.
- **Anzeige**: Statusleiste zeigt Netztyp (WLAN/4G), Signalstärke (CSQ), Provider; Einstellungen zeigen IMEI/ICCID, Registrierung, Datenverbrauch.
- **Datensparmodus auf 4G** (automatisch, abschaltbar): Opus-Aufnahme 16 kbit/s, Bilder nur bis Displaygröße laden (bzw. über Hub-Proxy verkleinert), TTS-Format kompakt, keine Hintergrund-Syncs; Datenzähler pro Monat mit optionalem Limit/Warnung.
- **Erreichbarkeit der Instanz über 4G**: Die OpenWebUI-Instanz muss aus dem Internet erreichbar sein (Reverse-Proxy, Tailscale-Funnel, Cloudflare Tunnel o. ä.). Die Einrichtungsseite unterstützt eine **zweite URL** (z. B. LAN-URL für WLAN zu Hause, öffentliche URL unterwegs) und Zusatz-Header (Cloudflare Access); Gerät wählt automatisch die erreichbare.
- **Energie**: Modul-Power-Save (PSM/eDRX wo verfügbar), Abschaltung im Deep-Sleep, sofern kein Docking.
- **Risiko Frequenzbänder**: Ob das verbaute NT26 die deutschen LTE-Bänder (v. a. B20/800 MHz, B7, B28) unterstützt, wird per `AT`-Abfrage und Praxistest mit deutscher SIM geprüft, sobald das Gerät da ist (B1/B3/B8 sind wahrscheinlich).

**Sicherheit:** API-Key in verschlüsseltem NVS (Flash-Encryption + NVS-Encryption), TLS mit ESP-CA-Bundle, optional eigene CA (PEM) über Einrichtungsseite, HTTP nur im LAN mit deutlicher Warnung, Setup-AP mit Zufallspasswort im QR-Code, Werksreset (POWER+Vol- lang).

**Energie:** Light-Sleep im Leerlauf, Deep-Sleep nach einstellbarer Zeit mit Standby-Screen; Aufwachen per BOOT/POWER, WLAN-Fast-Reconnect (gespeicherter Kanal/BSSID); Audio-Rail (TCA P1.4) nur während Sprache aktiv.

**Updates:** Dual-OTA (Partitionen wie Hersteller: 2×5 MB), Update-Check gegen den `owui-ink-hub`-Container (Fallback: GitHub-Releases-Manifest), signierte Images. Erstinstallation per Web-Flasher im Hub (ESP Web Tools – S31-Unterstützung prüfen, Fallback `esptool.py` im Build-Container).

### Docker-Stack (Web/Setup-Engineer)
Alles Web-/Server-seitige läuft als Container; eine `docker-compose.yml` im Repo, Images über GitHub Container Registry (`ghcr.io/<user>/owui-ink-*`), multi-arch (amd64/arm64, z. B. für NAS/Raspberry Pi neben OpenWebUI).

| Container | Zweck |
|---|---|
| **`owui-ink-hub`** (für Endnutzer) | Companion-Web-App im Heimnetz, optional mit **Relay-Modus** (siehe Optimierungen) und Firmware-Backup/Restore beim Flashen: **Web-Flasher** (Erstinstallation per USB im Browser), **OTA-Update-Server** (Firmware-Manifest + signierte Images, Gerät fragt den Hub statt GitHub), **Geräteverwaltung** (Gerät meldet sich per mDNS/Pairing-Code an; Instanz-URL, API-Key, Stimme, Assistent bequem am PC setzen statt am Gerät), Diagnose/Logs. Läuft typischerweise neben OpenWebUI im selben Compose-Stack. Optional – das Gerät funktioniert auch ohne Hub. |
| **`owui-ink-build`** (Entwicklung/CI) | ESP-IDF 6.1 + Toolchain für esp32s31, reproduzierbare Firmware-Builds (`docker compose run build`), erzeugt `merged.bin` + OTA-Image + Manifest. |
| **`owui-ink-sim`** (Entwicklung) | LVGL-Simulator headless → PNG-Screenshots aller Screens DE/EN; zusätzlich Live-Vorschau der Einrichtungsseite im Browser. |
| **`owui-ink-testbed`** (Test) | `open-webui` (gepinnte Version) + Fake-LLM/STT/TTS-Mock (OpenAI-kompatibel) + Integrationstest-Runner. |

### Virtuelles Gerät im Hub (alles im Browser prüfen)
Der Hub enthält einen **Simulator, der die echte Firmware-Logik ausführt**: `core/` + `ui/` (LVGL) werden zusätzlich per Emscripten zu **WebAssembly** gebaut. Was du im Browser siehst, ist derselbe Code, der später auf dem Gerät läuft, kein nachgebautes Mockup.
- **Display-Emulation** 684×1216 in Originalgröße/skaliert, 16 Graustufen, simuliertes E-Ink-Verhalten (Refresh-Dauer, Blitzen beim Vollrefresh, Ghosting optional).
- **Hardware zum Anklicken**: BOOT (halten = sprechen), POWER, Vol+/-, Bezel-Tasten HOME/PREV/NEXT, Touch per Maus/Touchscreen, Vibration als visuelles Signal.
- **Echte Sprache**: Browser-Mikrofon und -Lautsprecher ersetzen den BT-Chip; die Audio-Pipeline (Opus, satzweise TTS, Barge-in) läuft wie auf dem Gerät.
- **Echte OpenWebUI**: Anfragen gehen über den Hub (kein CORS-Problem, API-Key bleibt serverseitig) an deine Instanz; alternativ an den eingebauten Mock.
- **Szenario-Regler**: Akku-Stand/Laden → Docking-Modus, WLAN ↔ 4G umschalten, Netz drosseln/Latenz/Abriss simulieren (Failover testen), Datensparmodus, Instanz nicht erreichbar, falscher Key, STT/TTS fehlt, Erststart/Einrichtung durchspielen.
- **Messwerte-Overlay**: Latenz-Budget live (Loslassen→Transkript/erstes Token/erste Sprachausgabe), Datenverbrauch, Refresh-Anzahl.
- **Screenshot/Aufnahme & teilbarer Link** für Feedback; Sprache DE/EN umschaltbar.
- Grenzen (ehrlich): echte Waveform-Optik, Lautsprecher-/Mikrofonqualität des Geräts, Akkulaufzeit und 4G-Funkbänder lassen sich nur auf der Hardware prüfen.

Wichtig: Das **Captive-Portal beim Erststart muss auf dem Gerät selbst laufen** (es gibt da noch kein Netz). Dessen Webseite wird aber im Repo unter `web/setup/` entwickelt, im Sim-Container vorgeschaut und beim Build ins Firmware-Image eingebettet. Die gleiche UI-Bibliothek nutzt der Hub → einheitliches Design.

### Projektstruktur (Repo `db9979/owui-ink`)
```
firmware/
  main/app_main.cc
  components/
    board_metalio_plus/   # HAL: epdiy (LGPL, aus plus-app-base), tca9555, ft6336u, keys,
                          #      frontlight, bq27220/cx25601n (aus plus_hal/power), rtc, bt_audio_chip
    core/                 # portabel + host-testbar: owui_client, sse_parser, md_layout (Paginierung inkl.
                          #      Bild-Blöcke), conversation_fsm, tts_sentence_splitter, i18n (de/en),
                          #      settings, power_mode (Akku/Docking), latency_metrics
    image/                # Bild-Fetch, JPEG/PNG/WebP-Dekodierung, Skalierung, Dithering 16 Graustufen
    audio/                # i2s_capture, ogg_opus_writer, mp3_player (minimp3), playback_queue
    net/                  # net_manager (WLAN+4G, Failover, Routing), wifi_mgr, cellular (uart_eth_modem,
                          #      SIM/APN/PIN, Signal, Datenzähler), captive_portal + setup_web, https, ota
    ui/                   # LVGL-Screens, eink_refresh_scheduler, theme, keyboard (QWERTZ/QWERTY,
                          #      Ebenen, Vorschläge; Layout-/Vorschlagslogik in core/ host-testbar)
  partitions.csv, sdkconfig.defaults
host/                     # Unit-Tests (GoogleTest) + LVGL-Simulator → PNG-Screenshots 684×1216
web/setup/                # Einrichtungsseite (leichtgewichtig, ohne Framework, < 60 KB gz)
tools/mock_owui/          # Python-Mock-Server für deterministische Tests
hub/                      # Companion-Hub (Backend + Web-UI, Web-Flasher, OTA, Geräteverwaltung)
docker/                   # Dockerfiles: hub, build, sim, testbed
docker-compose.yml        # Profile: hub | dev | test
docs/                     # Architektur, API-Matrix, Handbuch DE/EN, Lizenzen
```

**Wiederverwendung aus dem Hersteller-Repo (mit Attribution):**
- `.../plus-app-base/components/epdiy/` (inkl. `epd_board_metalio_eink4_plus.c`, `bus/tps65185.c`, Waveforms)
- `.../plus-app-base/components/plus_hal/` (power_key, volume_key, power/bq27220_gauge, power/cx25601n)
- BT-Chip-Init & I2S-Parameter nach `main/boards/common/audio/bluetooth/{bluetooth_audio,bt_audio_codec}.cc` und `docs/ble_chip-audio-protocol.en.md`
- FT6336U-Ansteuerung nach `main/boards/common/input/touch/ft6336u/`
- 4G: `main/boards/common/board/uart_eth_modem.{h,cc}` (Apache-2.0), `components/78__uart-uhci`, `components/espressif__iot_eth`; AT-Abfragen (CSQ, CEREG, COPS, CGSN, ECICCID) und Modul-Erkennung nach `nt26_board.cc` / `dual_network_board.cc`
- Komponenten `78/esp-opus-encoder`, `components/minimp3`

---

## Ergänzungen aus dem Plan-Review (essenziell)
1. **Sicherung der Werksfirmware & werksseitiger Kalibrierwerte**: Vor dem ersten Flashen wird der komplette Flash gesichert (`esptool read_flash`, im Build-Container/Web-Flasher geführt) → jederzeit Rückkehr zur Originalfirmware. Die VCOM-Kalibrierung des Panels (im BT-Chip/NVS gespeichert) und die Gerätevariante werden ausgelesen und übernommen, sonst leidet die Bildqualität.
2. **Gerät kann nicht unbrauchbar werden**: OTA-Rollback bei Bootfehlern, Safe-Mode (Vol- beim Einschalten) mit minimaler UI + Update/Reset, Watchdog-Wiederherstellung, Coredump an Hub (opt-in).
3. **Varianten-Erkennung**: Eine Firmware für 4G- und Nur-WLAN-Variante; 4G-UI wird nur bei erkanntem Modul gezeigt.
4. **Funktionsgleichheit der API zur Weboberfläche prüfen**: Websuche, Tools, Bildgenerierung, Quellen/Zitate und Status-Meldungen („Durchsuche das Web…“) laufen in OpenWebUI teils über die Chat-Middleware bzw. Socket.IO-Events. Der API-Spike in Phase 0 klärt genau, welcher Aufrufweg (inkl. `chat_id`/`session_id`, ggf. Socket.IO-Client) alle Features liefert. Das ist der wichtigste technische Klärungspunkt.
5. **OpenWebUI-Features, die auf E-Ink glänzen**: Antwortvorschläge (Follow-ups) als antippbare Chips, Quellenangaben mit Nummern und Quellen-Seite, automatische Chat-Titel im Verlauf, Status-Zeile während Tool-Nutzung.
6. **Sprachoptimierte Antworten**: Option „Für Sprache optimiert“ hängt einen kurzen System-Hinweis an (knapp, ohne Tabellen, vorlesbar), bei längeren Antworten „Kurzfassung vorlesen, Rest anzeigen“.
7. **Audio-Qualität**: automatische Pegelregelung (AGC) und Rauschunterdrückung für das Mikrofon, Lautstärke pro Modus (Akku/Dock), Mikrofon-Indikator und Stummschaltung (Privatsphäre: kein Dauerzuhören, außer Wake-Word wird im Dock-Modus bewusst aktiviert).
8. **Offline-Verhalten**: Verlauf und letzte Antworten sind offline lesbar; Fragen ohne Netz werden vorgemerkt und auf Wunsch gesendet, sobald Netz da ist.
9. **Barrierefreiheit**: drei Schriftgrößen für Antworten, Fett-/Kontrastmodus, Bedienhilfen vorlesen.
10. **Akkulaufzeit als Zielwert**: z. B. ≥ 5 Tage Standby, ≥ 150 Fragen pro Ladung; wird in der Hardware-Testmatrix gemessen.

## Optimierungen
- **Hub-Relay-Modus (optional, größter Geschwindigkeitshebel unterwegs)**: Läuft der `owui-ink-hub`, kann das Gerät statt 3 getrennter Anfragen (STT, Chat, TTS-Sätze) **eine** WebSocket-Verbindung zum Hub halten. Der Hub sitzt neben OpenWebUI, empfängt Audio live, ruft STT/Chat/TTS mit minimaler Netzlatenz auf und streamt Text, Bilder (bereits auf 652 px Graustufen verkleinert) und Opus-Audio kompakt zurück → weniger Round-Trips, weniger Daten auf 4G, schwächere Geräteanforderungen. Ohne Hub fällt das Gerät automatisch auf die Direktanbindung zurück. **Stand 0.14.0:** Text-Relay umgesetzt (`GET /api/device/live`, SSE mit der laufenden Nachricht); Audio über den Hub folgt mit dem Audio-Treiber.
- **Glyphen-Cache und vorgerenderte Schriftgrößen** (4-bit Kantenglättung) im PSRAM → schnellere Paginierung.
- **Spekulatives Vorladen**: beim Drücken der Sprechtaste TLS + Modell-Info schon warm; beim Öffnen des Verlaufs die oberste Konversation vorladen.
- **Frühzeitig an echte Hardware**: Weil Audio über den BT-Chip und das 4G-Modul die größten Unbekannten sind, ziehen wir einen Mini-Hardwaretest (Display, Mikrofon/Lautsprecher, 4G-Daten) an den Anfang von Phase 2 vor, bevor die UI auf der Hardware feingeschliffen wird.

## Phasen & Lieferungen
| Phase | Inhalt | Ergebnis |
|---|---|---|
| **0 – Konzept (jetzt, ohne Gerät)** | Klickbare HTML-Mockups aller Screens + Einrichtungsseite + Hub; Architektur-Doc; Docker-Gerüst (`build`, `testbed`); API-Spike gegen echte OpenWebUI im Testbed-Container inkl. STT/TTS; CI (Host-Tests + `idf.py build` für esp32s31 im Build-Container) | Mockup-Artefakt, Kompatibilitätsmatrix, grüner CI-Build |
| **1 – Kern, Simulator & Hub** | `core/` komplett (Client, SSE, Markdown-Paginierung, FSM, i18n), **virtuelles Gerät (WebAssembly) im Hub**, Setup-Webseite, `owui-ink-hub` v1 (Simulator, Web-Flasher, OTA-Manifest, Geräteverwaltung), Mock-Server-Tests | Du testest den kompletten Assistenten im Browser gegen deine OpenWebUI; Hub läuft per `docker compose --profile hub up`, Tests grün |
| **2 – Hardware-Bring-up (Gerät da)** | EPD + Refresh-Scheduler, Touch/Tasten, WLAN, **4G (Modul-Erkennung, SIM, APN, Daten über Netif, Bänder-Check mit deutscher SIM)**, Akku, BT-Chip-Audio (Aufnahme/Wiedergabe) | Hardware-Testmatrix bestanden |
| **3 – Sprache & Text Ende-zu-Ende** | PTT → STT → Stream → satzweise TTS, Barge-in, Bildschirmtastatur + Diktieren-und-Bearbeiten, Verlaufssync, Assistentenwahl, Bildanzeige | Gesprächsdemo auf dem Gerät, Latenz-Budget gemessen |
| **4 – Feinschliff** | Docking-Modus, Energie/Standby, Latenz-Tuning bis Budget erreicht, OTA, Security-Härtung, Fehlerscreens, Haptik, Handbuch | Release-Candidate |
| **5 – Beta** | Tests mit verschiedenen OpenWebUI-Setups (Whisper lokal, OpenAI-TTS, Reverse-Proxy) | v1.0 |

Später erweiterbar (Architektur vorbereitet): Wake-Word, BLE-Tastatur, Reader, Bild-/Kamerafragen, Notizen – ausgearbeitet in [ideen.md](ideen.md).

## Risiken
- ESP32-S31 + ESP-IDF 6.1 sind jung → frühe CI-Builds, IDF-Version pinnen.
- BT-Audio-Chip ist Blackbox (Firmware ≥ 1.08 nötig) → früh Mode-1-Aufnahme/Wiedergabe auf Hardware testen.
- OpenWebUI-API ändert sich zwischen Versionen → Kompatibilitätsmatrix + Versionscheck beim Setup.
- 4G: Bandunterstützung des NT26 für Deutschland unklar; Instanz muss für 4G öffentlich erreichbar sein (Dual-URL + Tunnel-Anleitung im Handbuch).
- STT/TTS muss auf der Instanz konfiguriert sein → Einrichtungstest zeigt klar, was fehlt.

## Verifikation
- **Host:** `ctest` in `host/` – SSE-Parser (fragmentierte Chunks), Markdown-Paginierung (Umlaute, lange Wörter, Code, Bild-Blöcke), Bild-Pipeline (JPEG/PNG/WebP → 16 Graustufen, Golden-PNGs), FSM-Übergänge, Akku↔Docking-Wechsel, Satz-Splitter DE/EN, Settings-Migration.
- **Netzwerk-Manager (Host):** simulierte Netifs testen Failover WLAN→4G→WLAN während eines laufenden Streams, Wiederaufnahme ohne doppelte Nachricht, Datensparmodus-Regeln, Dual-URL-Auswahl, APN-Provider-Tabelle.
- **4G auf Hardware:** Registrierung mit deutscher SIM, Durchsatz/Latenz zur Instanz über 4G, WLAN-Abriss mitten im Gespräch → Fortsetzung über 4G, Standby-Verbrauch mit Modem-Sleep.
- **Latenz:** Integrationstest misst Loslassen→Transkript/erstes Token/erste TTS-Audiodaten gegen das Testbed; Regression > 20 % lässt CI fehlschlagen.
- **Integration:** echte OpenWebUI (pip, gepinnte Version) + OpenAI-kompatibler Fake-LLM/TTS/STT-Mock; Testskript spielt WAV/Ogg-Aufnahme ein und prüft Transkript → Stream → TTS-Audio → Chat im Verlauf.
- **Virtuelles Gerät:** Playwright steuert den WASM-Simulator im Hub (Tasten, Touch, Fake-Mikrofon mit WAV), prüft Ablauf Sprechen→Antwort→Vorlesen, Tastatur-Eingabe, Bildanzeige, Docking- und Failover-Szenarien gegen das Testbed.
- **UI:** Simulator rendert jeden Screen/Zustand in DE/EN als PNG (684×1216, 16 Graustufen) → visuelle Abnahme.
- **Firmware:** `docker compose run build` (ESP-IDF 6.1, esp32s31) in CI; Größen-/Speicherbudget prüfen.
- **Docker:** `docker compose --profile test up --abort-on-container-exit` (Testbed grün); Hub-Container: Health-Check, Web-Flasher-Seite lädt, OTA-Manifest wird von einem simulierten Gerät (Python-Client) abgefragt und Image-Signatur geprüft; Images für amd64+arm64 bauen.
- **Hardware (sobald Gerät da):** Testmatrix (Display-Refresh/Ghosting, Touch, Tasten, Audio-Pegel, Latenz PTT→erste Sprachausgabe < 4 s im LAN, Standby-Verbrauch, OTA-Rollback).

## Erste Schritte (erledigt in 0.1.0 bzw. laufend)
1. HTML-Mockup-Artefakt (alle Gerätescreens, Zustände, Einrichtungsseite, Hub-Oberfläche, DE/EN umschaltbar) veröffentlichen.
2. Repo `db9979/owui-ink` per add_repo (Push-Zugriff) anbinden, Gerüst inkl. `docker/` + `docker-compose.yml` + CI + Konzept-/Architektur-Docs auf einem Feature-Branch pushen (Version 0.1.0 + CHANGELOG).
3. OpenWebUI im Testbed-Container starten und API-Spike durchführen → Kompatibilitätsmatrix. (Falls Docker in dieser Cloud-Sandbox nicht läuft: gleiche Versionen per pip/venv, Dockerfiles werden in CI gebaut.)
