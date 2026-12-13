# Lizenzen und Herkunft

- **Eigener Code** dieses Repos: MIT (siehe `LICENSE`).
- **Hardware-Treiber aus dem Hersteller-Repo** [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus) (MIT), Stand Commit `ad8edf41`, werden ab Phase 2 mit Herkunftsangabe übernommen:
  - EPDiy (Display-Treiber): **LGPL-3.0** – bleibt eine eigene Komponente mit vollständigem Quelltext. Wer Binärdateien verteilt, muss das erneute Linken ermöglichen; da dieses Projekt Open Source ist, ist das durch den veröffentlichten Quelltext erfüllt.
  - Graustufen-Waveforms: Apache-2.0 (Copyright mindreset), Hinweise bleiben erhalten.
  - `uart_eth_modem` (4G-Datenpfad), `iot_eth`, `uart-uhci`: Apache-2.0.
- **stb_image** 2.30 (Public Domain bzw. MIT, Sean Barrett): unverändert in `firmware/components/core/third_party/stb/` (Commit f58f558). Dekodiert JPEG, PNG, GIF und BMP auf Gerät, Simulator und WebAssembly.
- **libwebp** 1.5.0 (BSD-3-Clause, The WebM project authors): nur der Decoder, unverändert in `firmware/components/core/third_party/libwebp/` (Lizenz und Patentgewährung in `COPYING`/`PATENTS`, Details in `README.owui.md`). Dekodiert WebP auf Gerät, Simulator und WebAssembly.
- **Monocypher** 4.0.2 (BSD-2-Clause oder CC0, Loup Vaillant u. a.): unverändert in `firmware/components/core/third_party/monocypher/` (Lizenz in `LICENCE.md`). Prüft die Ed25519-Signatur von Firmware-Updates.
- **Pillow** (MIT-CMU, im Hub-Container): wandelt Bilder fremder Seiten in Graustufen-PNG um.
- **cJSON** 1.7.18 (MIT, Dave Gamble): unverändert in `firmware/components/core/third_party/cjson/` mit Lizenzdatei. Mitgeliefert statt über den Komponenten-Manager, damit Host-Tests, Firmware und WebAssembly-Build dieselbe Version nutzen.
- **LVGL** 9.5.0 (MIT): wird beim Bauen von GitHub geholt (`firmware/cmake/lvgl.cmake`), nicht im Repo abgelegt.
- **Inter** (SIL Open Font License 1.1, The Inter Project Authors): Teilmenge (Latin, Latin-1, Satzzeichen, Pfeile und einige Symbole) in `firmware/components/ui/assets/fonts/`, Lizenz in `OFL.txt`. Die Teilmenge ist eine nach OFL erlaubte Abwandlung und trägt weiter den Namen nur intern.
- **Emscripten** (MIT/UIUC): erzeugt WebAssembly und Laufzeit-JavaScript des virtuellen Geräts; die Laufzeit steht unter derselben Lizenz.
- Weitere Komponenten (ab Phase 2): minimp3 (CC0), Opus (BSD).

Jede übernommene Datei bekommt einen Kopfkommentar mit Quelle, Commit und Lizenz.
