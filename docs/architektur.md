# Architektur (Kurzfassung)

```
            ┌──────────── Gerät (ESP32-S31) ────────────┐
 Tasten ──► │ ui (LVGL, E-Ink-Refresh-Planer, Tastatur)  │
 Touch  ──► │        ▲ Zustandswechsel                   │
            │ core: ConversationFsm · SentenceSplitter   │
            │       SseParser · markdown_media · i18n    │
            │       owui_protocol · net_policy (cJSON)   │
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

Details und Entscheidungen: `docs/konzept.md`, API-Details: `docs/api-compat.md`.
