# Hardware (Phase 2) – Stand und Inbetriebnahme

Ziel: Metalio **E-Ink4 Plus** (ESP32-S31). Die Board-Schicht stammt aus dem offiziellen Hersteller-Repo
[CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus) (MIT). Übernommen sind das
App-Skelett `plus-app-base` (`tools/firmware-pocket-skill/…/assets/plus-app-base`) und die Hardwarebeschreibung
`plus-hardware.md`.

## Was schon in der Firmware steckt (baut, ungetestet auf dem Gerät)

| Teil | Datei | Stand |
|---|---|---|
| Display-Treiber EPDiy (Metalio-Variante, LCD-Bus) | `firmware/components/epdiy/` | übernommen, zwei Aufrufe an IDF 6.1 angepasst (Gruppen-ID statt Registerzeiger) |
| Board-HAL: Panel, Touch FT6336U, Tasten, Akku, Standby, Ausschalten | `firmware/components/plus_hal/` | übernommen; Bereitschafts- und Aus-Bild eigene (DE/EN, `tools/posters/make_posters.py`) |
| Anbindung an LVGL und App | `firmware/main/board_plus.cc` | LVGL-Graustufen → natives 4-Bit-Bild, gedreht auf hochkant 684×1216; voll oder schnell nach `RefreshPlanner`; Touch als Zeiger |
| Tasten | `board_plus.cc` | AI/BOOT (GPIO61) → sprechen; Lautstärke-Wippe → ±; Power 5 s → Ausschalten-Menü |
| WLAN, Einrichtungs-WLAN, DNS-Umleitung | `firmware/main/wifi_net.cc` | fertig |
| HTTP(S) mit Zertifikatsbündel, Streaming, Verbindungs-Vorrat, TLS-Session-Tickets, Vorab-Aufbau | `firmware/main/esp_http.cc` | fertig; Wiederverwendung im Log prüfen (`EspHttp::Stats`) |
| Speicher (NVS-Partition `appdata`) | `firmware/main/nvs_storage.cc` | fertig |
| Offline-Speicher (SPIFFS auf der Partition `assets`, 5,5 MB, unter `/cache`): Bücher, Chats, Listen | `firmware/main/file_store_esp.cc` | ab 0.35; die Partitionstabelle bleibt gleich, kommt also per Update. Beim ersten Start wird die Partition formatiert (sie war ungenutzt) |
| PSRAM Octal 200 MHz, Flash DIO 80 MHz, Konsole über USB | `firmware/sdkconfig.defaults` | wie im Herstellerskelett |

## Inbetriebnahme – Prüfliste für den ersten Start

1. **Flashen mit dem Web-Flasher** (einfachster Weg): im Hub *Konto → Gerät hinzufügen → Per USB flashen* oder
   *System → Firmware → Web-Flasher* (`flash.html`). Geht in Chrome oder Edge am Computer über https, ohne weitere
   Programme. Die Seite nimmt die Firmware, die der Hub aus dem Release geholt hat, prüft, dass ein ESP32-S31
   antwortet, und liest auf Wunsch vorher den ganzen Speicher (16 MB) als `original-<MAC>.bin` aus. **Beim ersten Mal
   die Sicherung anhaken und „Alles löschen“ wählen.** Erkennt der Browser das Gerät nicht: BOOT halten, RESET
   drücken, BOOT loslassen.
   Von Hand geht es weiter so: Original mit `esptool.py --chip esp32s31 read_flash 0 ALL original.bin` sichern, dann
   `docker compose run --rm build` und `idf.py -p /dev/ttyACM0 flash monitor`.
   Zurück zur Hersteller-Firmware: `esptool.py --chip esp32s31 write_flash 0 original-<MAC>.bin`.
2. Log ansehen (nur von Hand, `idf.py monitor`) oder am Gerät prüfen.
3. Log prüfen: PSRAM erkannt (32 MB), `plus_hal` initialisiert, keine Meldung „Hardware nicht bereit“.
4. **Display:** Der Einrichtungsbildschirm mit QR-Code erscheint aufrecht und scharf. Falls gespiegelt oder
   verdreht: die Umrechnung in `PlusBoard::Flush` anpassen (logisch (x,y) → physisch (y, 683−x)).
5. **Touch:** Tippen trifft die Knöpfe. Falls versetzt: die Achsen in `ReadPointer` prüfen.
6. **Tasten:** BOOT halten zeigt „Ich höre zu“, die Lautstärke-Wippe zeigt die Einblendung, Power 5 s öffnet das Menü.
7. **Einrichtung** am Handy durchspielen (`bedienung.md` → Ersteinrichtung). Nach dem Neustart erscheint die
   Unterhaltung.
8. **Standby:** Power kurz drücken → Bereitschafts-Bild, erneut drücken → zurück. Ausschalten → Aus-Bild bleibt stehen.
9. Akku-Anzeige in der Statusleiste plausibel.
10. Mit dem Hub-**Selbsttest** Schlüssel und Modelle prüfen, dann eine getippte Frage stellen.
11. **Latenz messen:** Loslassen → Transkript, erstes Wort, erster Ton (stehen im Log und in `latency()`). Mit und ohne
    Hub-Relay vergleichen; die zweite Frage sollte über die offene Verbindung spürbar schneller starten.

## Audio (gebaut, Test am Gerät offen)

Mikrofon und Lautsprecher hängen am Bluetooth-Audio-Chip; das ESP ist dort I2S-Slave.

- **Komponente `bt_audio`** (nach dem MIT-Code des Herstellers): UART1 (TX 39, RX 38, 115200) schickt `AT+RX=2`, dann
  `AT+MODE=1`, und wartet auf `SET MODE 1` (drei Wiederholungen). Danach I2S-Duplex: BCLK 42, WS 43, DOUT 44, DIN 45,
  16 kHz, 32 bit stereo; links Mikrofon, rechts Rücksignal. Verstärker über `plus_hal::SetAudioAmplifier`, nur während
  der Wiedergabe an.
- **`firmware/main/audio_esp.cc`:** `EspAudioIn` nimmt bis 60 s als WAV (16 kHz mono) im PSRAM auf und liefert den
  Pegel für den Freihand-Modus. `EspAudioOut` dekodiert die MP3 aus OpenWebUI mit minimp3, rechnet auf 16 kHz mono um,
  regelt die Lautstärke und meldet das Ende über die UI-Schleife. WAV (16 bit PCM, mono oder stereo) spielt es ohne
  Dekoder, etwa den Testton und die Mikrofonaufnahme aus *Audio testen*.
- Startet der Chip nicht, läuft das Gerät stumm weiter; das Log sagt `bt_audio: Audio nicht verfügbar`.

**Prüfablauf am Gerät** (ohne USB; Details stehen zusätzlich im Log über `idf.py monitor`):

1. **Einstellungen → Ton & Sprache → Audio testen.** Die Zeile oben zeigt den Zustand des Chips: *bereit*,
   *startet …* oder *nicht verfügbar*. Derselbe Zustand steht auf der Geräteseite im Hub (Zeile „Audio“). Bei
   *nicht verfügbar* sagt das Log, ob der Chip auf die AT-Befehle geantwortet hat (dreimal „Audio-Modus nicht
   bestätigt“ = keine Antwort).
2. **Ton abspielen:** Ein Sinuston (440 Hz, 0,6 s) ist zu hören. Klingt er deutlich höher oder tiefer, stimmt die
   Abtastrate des Chips nicht mit 16 kHz überein.
3. **Mikrofon testen:** 3 s sprechen; der Balken zeigt den Pegel, danach wird die Aufnahme abgespielt und das Ergebnis
   angezeigt („Aufnahme 3,0 s, lautester Pegel x %“). Bleibt der Pegel bei 0, liegt das Mikrofon vermutlich im anderen
   Kanal (in `bt_audio::ReadMic` den rechten Kanal nehmen) oder die Verschiebung `>> 12` passt nicht.
4. Eine Frage stellen mit Sprachausgabe an: Die Antwort ist zu hören, die Lautstärketasten wirken.
5. Sprechtaste halten und eine Frage sprechen: Im Log steht `audio_esp: Aufnahme: x,x s`, die Frage erscheint als
   Text. Ist sie leer oder Rauschen, liegt das Mikrofon vermutlich im anderen Kanal (in `bt_audio::ReadMic` den
   rechten Kanal nehmen) oder der Pegel passt nicht (Verschiebung `>> 12`).
6. Im Buch **Vorlesen** mit 15-Minuten-Timer: blättert mit und stoppt.
7. Klingt die Ausgabe zu schnell, zu langsam oder verzerrt, stimmt die Abtastrate des Chips nicht mit 16 kHz überein.

## Vorderlicht

`plus_hal::SetFrontlightLevel(level, warmth)` (je 0–100) steuert die beiden PWM-Kanäle (kalt, warm) nach der Formel des
Herstellers (`boards/common/display/frontlight.cc`): Duty = 1023 · level · 20 / 10000, also höchstens 20 %; kalt ×
min(100, 2·(100−warmth)) %, warm × min(100, 2·warmth) %. Die Werte kommen aus *Beleuchtung* und *Lichtfarbe*
(`EspSystem::SetFrontlight`). In Bereitschaft, beim Ausschalten und während des Flash-Schreibens bleibt das Licht
wie bisher aus.

## Rahmentasten messen

HOME und ‹ › sind Touchflächen der Abdeckung außerhalb des Panels. `plus_hal` merkt sich die rohen Koordinaten des ersten
Punkts jeder Berührung dort (`PollEdgeTouch`, Log `edge touch raw x=… y=…`).

1. **Einstellungen → Gerät → Rahmentasten messen** öffnen.
2. HOME, ‹ und › je dreimal drücken. Die Werte erscheinen als Liste („x … y …“).
3. Die letzten zehn Werte gehen mit dem Gerätebericht an den Hub (Geräteseite, Zeile „Rahmentasten (gemessen)“).
   Von dort können sie für die Tastenbelegung übernommen werden.

Erscheint nichts, meldet der Touch-Controller den Rahmen nicht; dann braucht es einen anderen Weg (Schaltplan).

## Energie

**Messen:** `plus_hal::ReadPower` liest höchstens alle 10 s Ladestand, Spannung und Strom der Akku-Anzeige (BQ27220)
sowie USB-Strom und Ladezustand des Ladechips (CX25601N). `PlusBoard::Poll` übernimmt das alle 30 s, auch im Standby.
USB-Strom gilt als „angedockt“: kein Standby, Licht nach *Licht im Dock*, nach einer Minute Ruhe die Dock-Uhr.

Die UI kennt drei Energiezustände (`PowerMode`): *aktiv* (Bedienung in den letzten 30 s, Antwort, Audio, Diktat,
angedockt), *Ruhe* (Licht aus, nichts läuft) und *Standby*. Sie misst den mittleren Akkustrom je Zustand
(`PowerMeter`) und schickt ihn mit dem Gerätebericht an den Hub; im Standby geht nur der Bericht, alle 30 Minuten.
Die Geräteseite im Hub zeigt Strom, Spannung, Zustand, den Verbrauch je Zustand der letzten 24 h, die Ladephasen im
Akku-Diagramm und, sobald genug Werte da sind, die geschätzte Restlaufzeit.

**Sparen** (`firmware/main/power_esp.cc`):

- Taktsenkung über `esp_pm` (320 MHz ↔ 80 MHz). Solange die UI *aktiv* meldet, hält eine Sperre den vollen Takt;
  das Zeichnen der Anzeige nimmt eine eigene Sperre (`plus_hal`, wegen des Timings von epdiy). 80 MHz als Untergrenze
  hält den APB-Takt für Anzeige, Licht-PWM und I2S gleich.
- Standby: WLAN `WIFI_PS_MAX_MODEM`, Touch-Ausweichabfrage alle 200 ms statt 20 ms (der Interrupt weckt sofort), die
  Hauptschleife wartet bis 250 ms. Mitteilungen und Erinnerungen laufen weiter.
- **Stromsparen im Standby: Stark** (Einstellung, Vorgabe *Normal*): im Standby zusätzlich automatischer Light-Sleep,
  nur ohne USB-Strom (das USB-Log bleibt beim Entwickeln). Geweckt wird über die Timer der Tasten- und Touch-Abfrage.
- Das Log zeigt `power: Taktsenkung an (80-320 MHz)` und bei jedem Wechsel `power: Energie: idle/active/standby`.

**Prüfen am Gerät:** am USB-Kabel zeigt der Hub „USB-Strom“, das Gerät geht nicht in den Standby. Eine Stunde
benutzen und eine Nacht im Standby liegen lassen, dann im Hub den Verbrauch je Zustand ablesen; danach dasselbe mit
*Stark*. Wacht das Gerät mit *Stark* per Power-Taste und Touch zuverlässig auf und kommen Mitteilungen an, kann *Stark*
die Vorgabe werden.

## Uhr

SNTP stellt die Uhr, sobald WLAN da ist. Die Zeitzone ist eine Geräteeinstellung (`tz`, POSIX-Format, im Hub wählbar).
Die UI-Schleife setzt jede Minute Uhrzeit und Datum in der Statuszeile (`ClockTick` in `firmware/main/app_main.cc`).

## Noch offen (braucht das Gerät)

| Lücke | Warum offen | Ansatz |
|---|---|---|
| **HOME und ‹ ›** (Tasten am Rahmen) | Messwerkzeug fertig (siehe *Rahmentasten messen*); die Grenzen fehlen noch | Messwerte am Gerät aufnehmen, dann Flächen in `plus_hal` auf Tasten abbilden |
| **4G** | Modem über `uart_eth_modem` (Apache-2.0) | Phase 2b, nach WLAN |
| **Bluetooth-Tastatur** | Bedienlogik (`hid_keyboard.cc`, `Ui::OnHid`) fertig; es fehlt der BLE-HID-Host | NimBLE-Central mit HID-over-GATT; als Vorlage `BleKeyboardHost` aus dem freeink-SDK (MIT), Bericht an `HidKeyboard::Report` |
| **Aktivierungswort** | Freihand-Ablauf (`AppController::HandsFree`) fertig; es fehlt die Erkennung | ESP-SR/WakeNet, falls für den S31 verfügbar, sonst eigenes kleines Modell; nur im Dock |
| **Energie** | Messung und Taktsenkung fertig (siehe *Energie*); Light-Sleep nur als Test („Stark“) | Verbrauch im Hub ablesen, dann „Stark“ zur Vorgabe machen und Zeiten anpassen |

## Quellen

- Hersteller: CloudZao/Metalio-E-INK4-Plus (MIT, © Shenzhen Xinzhi Future Technology Co., Ltd.).
- freeink-SDK (MIT, abgeleitet vom open-x4-epaper community-sdk): unterstützt den Metalio E-Ink 4 (ESP32-S3); als
  Nachschlagewerk für Audio, BLE-HID und Ausschalten.
- CrossPoint Reader (MIT): Lesegerät-Firmware auf freeink-Basis, Vorlage für Bedienung und Lesemodus.
