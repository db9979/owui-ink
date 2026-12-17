# Lizenzen und Herkunft

- **Eigener Code** dieses Repos: MIT (siehe `LICENSE`).
- **Hardware-Treiber aus dem Hersteller-Repo** [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus) (MIT), Stand Commit `6ef40d7c` (plus_hal-Stand `ad8edf41`), sind mit Herkunftsangabe übernommen (`PROVENANCE.upstream.json` je Komponente):
  - **plus_hal** (Board-HAL aus `plus-app-base`): MIT, in `firmware/components/plus_hal/` mit `LICENSE`. Eigene
    Bereitschafts- und Aus-Bilder ersetzen die des Herstellers.
  - **EPDiy** (Display-Treiber, Metalio-Variante, `firmware/components/epdiy/`): **LGPL-3.0** mit MIT-Anteilen von
    CloudZao (`LICENSE.CloudZao-MIT`); zwei Zeilen für ESP-IDF 6.1 angepasst und markiert. Bleibt eine eigene Komponente mit vollständigem Quelltext. Wer Binärdateien verteilt, muss das erneute Linken ermöglichen; da dieses Projekt Open Source ist, ist das durch den veröffentlichten Quelltext erfüllt.
  - **bt_audio** (`firmware/components/bt_audio/`): neu geschrieben nach `main/boards/common/audio/bluetooth/`
    (`bluetooth_audio.cc`, `bt_audio_codec.cc`) des Hersteller-Repos, MIT, mit `LICENSE` und `README.owui.md`.
  - Graustufen-Waveforms: Apache-2.0 (Copyright mindreset), Hinweise bleiben erhalten.
  - `uart_eth_modem` (4G-Datenpfad), `iot_eth`, `uart-uhci`: Apache-2.0.
- **minimp3** (CC0, lieff): unverändert aus dem Hersteller-Repo in `firmware/components/minimp3/` mit Lizenzdatei.
  Dekodiert am Gerät die MP3-Sprachausgabe von OpenWebUI.
- **stb_image** 2.30 (Public Domain bzw. MIT, Sean Barrett): unverändert in `firmware/components/core/third_party/stb/` (Commit f58f558). Dekodiert JPEG, PNG, GIF und BMP auf Gerät, Simulator und WebAssembly.
- **libwebp** 1.5.0 (BSD-3-Clause, The WebM project authors): nur der Decoder, unverändert in `firmware/components/core/third_party/libwebp/` (Lizenz und Patentgewährung in `COPYING`/`PATENTS`, Details in `README.owui.md`). Dekodiert WebP auf Gerät, Simulator und WebAssembly.
- **Monocypher** 4.0.2 (BSD-2-Clause oder CC0, Loup Vaillant u. a.): unverändert in `firmware/components/core/third_party/monocypher/` (Lizenz in `LICENCE.md`). Prüft die Ed25519-Signatur von Firmware-Updates.
- **Pillow** (MIT-CMU, im Hub-Container): wandelt Bilder fremder Seiten in Graustufen-PNG um.
- **pypdf** 7.3.1 (BSD-3-Clause, Mathieu Fenniak u. a., im Hub-Container): liest Text, Lesezeichen und Metadaten aus PDF-Büchern.
- **pypdfium2** 5.15.2 mit **PDFium** (pypdfium2: Apache-2.0 oder BSD-3-Clause; PDFium: BSD-3-Clause, The PDFium Authors, mit eigenen Fremdbibliotheken unter freien Lizenzen; im Hub-Container): rendert PDF-Seiten und Abbildungen und liefert die Lage von Text und Bildern.
- **cJSON** 1.7.18 (MIT, Dave Gamble): unverändert in `firmware/components/core/third_party/cjson/` mit Lizenzdatei. Mitgeliefert statt über den Komponenten-Manager, damit Host-Tests, Firmware und WebAssembly-Build dieselbe Version nutzen.
- **LVGL** 9.5.0 (MIT): wird beim Bauen von GitHub geholt (`firmware/cmake/lvgl.cmake`), nicht im Repo abgelegt.
- **Inter** (SIL Open Font License 1.1, The Inter Project Authors): Teilmenge (Latin, Latin-1, Satzzeichen, Pfeile und einige Symbole) in `firmware/components/ui/assets/fonts/`, Lizenz in `OFL.txt`. Die Teilmenge ist eine nach OFL erlaubte Abwandlung und trägt weiter den Namen nur intern. Dieselben Dateien liefert der Hub für seine Weboberfläche aus (`hub/app/static/fonts/`, mit `OFL.txt`).
- **Noto Emoji** (SIL Open Font License 1.1, Google): einfarbige Emoji-Schrift als Rückfall für Zeichen, die Inter nicht hat. Statische Regular-Instanz als Teilmenge in `firmware/components/ui/assets/fonts/NotoEmoji-Subset.ttf`, erzeugt mit `tools/make_emoji_font.py`; Lizenz ebenfalls in `OFL.txt` (gleiche Lizenz).
- **qrcode-generator** 1.4.4 (MIT, Kazuhiko Arase): unverändert in `hub/app/static/vendor/qrcode.js` mit Lizenzkopf. Erzeugt im Browser den QR-Code zur Foto-Seite; kein Netzzugriff.
- **esptool-js** 0.7.1 (Apache-2.0, Espressif Systems): unverändert als ESM-Bundle in `hub/app/static/vendor/esptool.js`, Lizenztext in `vendor/esptool.LICENSE`. Der Web-Flasher (`flash.html`) spricht damit per Web Serial mit dem Bootloader des ESP32-S31; kein Netzzugriff.
- **Emscripten** (MIT/UIUC): erzeugt WebAssembly und Laufzeit-JavaScript des virtuellen Geräts; die Laufzeit steht unter derselben Lizenz.
- **opencode** (MIT, Anomaly/SST): Coding-Agent im Werkstatt-Container, per npm in fester Version installiert, nicht im Repo.
- **Playwright** und Chromium (Apache-2.0 bzw. BSD-3-Clause): E2E-Prüfung im Werkstatt-Container und in der CI, nicht im Repo.
- **freeink-SDK** (MIT) und **CrossPoint Reader** (MIT): nur als Nachschlagewerk genutzt, kein Code übernommen.
- Weitere Komponenten (ab Phase 2): minimp3 (CC0), Opus (BSD).

Jede übernommene Datei bekommt einen Kopfkommentar mit Quelle, Commit und Lizenz.
