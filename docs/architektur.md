# Architektur (Kurzfassung)

```
            ┌──────────── Gerät (ESP32-S31) ────────────┐
 Tasten ──► │ ui (LVGL, E-Ink-Refresh-Planer, Tastatur)  │
 Touch  ──► │        ▲ Zustandswechsel                   │
            │ core: AppController ◄► Platform-Interface  │
            │       ConversationFsm · SentenceSplitter   │
            │       SseParser · markdown_blocks · i18n   │
            │       owui_protocol · net_policy (cJSON)   │
            │       RefreshPlanner (E-Ink)               │
            │        ▼                                    │
 Mikro ──►  │ audio: I2S ◄► BT-Audio-Chip, Opus, MP3      │
            │ net:   WLAN + 4G (lwIP-Netifs), HTTPS/SSE  │──► OpenWebUI (direkt)
            │ image: JPEG/PNG/WebP → 16 Graustufen       │──► owui-ink-hub (optional: Relay, OTA)
            └────────────────────────────────────────────┘
```

## Grundsätze
- **`core/` ist portabel**: keine ESP-IDF-Abhängigkeit, läuft im Host-Test, im Firmware-Build und (Phase 1) als WebAssembly im virtuellen Gerät des Hubs. Alle Logik, die getestet werden kann, gehört dorthin.
- **UI blockiert nie**: getrennte Tasks für UI, Netz, Audio-Aufnahme, Audio-Wiedergabe und Bilddekodierung; Kommunikation über Warteschlangen.
- **Ein Netzwerkweg im Code**: WLAN und 4G sind beide lwIP-Netifs; HTTPS/SSE-Code kennt den Unterschied nicht. Der `net_manager` wählt Route und URL (LAN/öffentlich).
- **Der API-Key verlässt das Gerät nur zur eigenen Instanz** (`IsSameOrigin`), Bilder fremder Hosts werden ohne Key geladen.

## Datenfluss einer Sprachfrage
1. `PttDown` → FSM `Listening`; sofort Haptik und Teil-Refresh; TLS-Verbindung wird vorgewärmt.
2. Opus-Pakete gehen schon während des Sprechens per Chunked-Upload raus.
3. `PttUp` → `Transcribing` → Transkript → `Thinking` → `/api/chat/completions` (SSE).
4. `SseParser` → Text-Deltas → Renderer (zeilenweise) **und** `SentenceSplitter` → TTS je Satz → Wiedergabe-Warteschlange.
5. `StreamDone` + `SpeechDone` → `Idle`. Erneutes `PttDown` jederzeit = Barge-in.

## Schichten
- **`core/platform.h`**: die einzige Stelle, an der der Kern die Außenwelt sieht (`Http`, `AudioIn`, `AudioOut`, `Storage`, `System`). Das Gerät (Phase 2), das virtuelle Gerät im Hub (WebAssembly) und die Host-Tests liefern je eine Umsetzung. Alle Callbacks kommen im UI-Thread an.
- **`core/app_controller`**: die ganze Gesprächslogik ohne Bildschirm: Modelle laden, Text/Sprache senden, Stream, satzweise TTS, Barge-in, Verlauf speichern, Follow-ups, Fehler mit Lösungshinweis, Netzwahl (WLAN/4G, zwei URLs), Datenzähler. Getestet mit `host/fakes/fake_platform.h`.
- **`ui/`** (LVGL 9.5, 8-bit Graustufen, Inter als TrueType): liest nur Getter des AppControllers und ruft dessen Aktionen. Keine Scroll-Ansichten, sondern Seiten; Streaming-Text wird alle 300 ms gebündelt. Zu jeder Zeichnung liefert `Ui::refresh_hint()` den passenden Panel-Refresh (schnell / Qualität / voll) für den `RefreshPlanner`.
- **`web/device/`** (virtuelles Gerät): derselbe Kern und dieselbe Oberfläche als WebAssembly. `device_main.cc` setzt das Platform-Interface auf Browser-Funktionen um (`device_lib.js` → `page/device.js`): `fetch` mit Streaming, Web Audio für Wiedergabe und Mikrofon (WAV 16 kHz), `localStorage`, Canvas mit 16 Graustufen und Blinken beim Vollrefresh. Anfragen gehen an den Hub-Proxy `/api/device/owui/…`, der den API-Schlüssel einsetzt und nur freigegebene Pfade durchlässt. Playwright prüft den Ablauf in CI gegen den Mock.
- **`host/sim/owui_sim`**: rendert alle Bildschirme in DE/EN als PNG (684×1216, 16 Graustufen) und prüft eine Touch-Eingabe. Läuft in CI, die Bilder liegen als Artefakt „bildschirme“ bereit.

Details und Entscheidungen: `docs/konzept.md`, API-Details: `docs/api-compat.md`.

## Meeting-Aufnahme (ab 0.8.0)

- `AppController::Meeting*` (`core/src/app_meeting.cc`): Aufnahme in Abschnitten von `kMeetingSegmentMs` (30 s).
  Am Abschnittsende wird `AudioIn::StopAndTakeWav()` gefolgt von `Start()` aufgerufen (nahtlos) und der Abschnitt
  an `POST /api/v1/audio/transcriptions` geschickt, immer nur einer gleichzeitig, in Reihenfolge.
- Ohne Netz bzw. bei Fehlern bleibt das Audio im Speicher und wird später erneut gesendet. Obergrenze 24 MB
  (≈ 12 min bei 16 kHz/16 Bit); danach pausiert die Aufnahme. Auf dem Gerät sollen wartende Abschnitte später
  im Flash liegen statt im PSRAM (dann deutlich längere Offline-Meetings, Phase 2).
- „Zusammenfassen“ startet einen neuen Chat mit Transkript (Zeitmarken `[mm:ss]`) und Zusammenfassungs-Bitte.
  `UiMessage::sent` hält den gesendeten Text, `text` die kurze Anzeige.
