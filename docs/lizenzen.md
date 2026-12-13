# Lizenzen und Herkunft

- **Eigener Code** dieses Repos: MIT (siehe `LICENSE`).
- **Hardware-Treiber aus dem Hersteller-Repo** [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus) (MIT), Stand Commit `ad8edf41`, werden ab Phase 2 mit Herkunftsangabe übernommen:
  - EPDiy (Display-Treiber): **LGPL-3.0** – bleibt eine eigene Komponente mit vollständigem Quelltext. Wer Binärdateien verteilt, muss das erneute Linken ermöglichen; da dieses Projekt Open Source ist, ist das durch den veröffentlichten Quelltext erfüllt.
  - Graustufen-Waveforms: Apache-2.0 (Copyright mindreset), Hinweise bleiben erhalten.
  - `uart_eth_modem` (4G-Datenpfad), `iot_eth`, `uart-uhci`: Apache-2.0.
- **cJSON** 1.7.18 (MIT, Dave Gamble): unverändert in `firmware/components/core/third_party/cjson/` mit Lizenzdatei. Mitgeliefert statt über den Komponenten-Manager, damit Host-Tests, Firmware und WebAssembly-Build dieselbe Version nutzen.
- Weitere Komponenten: minimp3 (CC0), Opus (BSD), LVGL (MIT), Inter/Noto Sans (OFL-1.1).

Jede übernommene Datei bekommt einen Kopfkommentar mit Quelle, Commit und Lizenz.
