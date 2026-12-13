# Changelog

Alle wichtigen Änderungen an diesem Projekt. Format nach [Keep a Changelog](https://keepachangelog.com/de/1.1.0/), Versionen nach [SemVer](https://semver.org/lang/de/).

## [0.1.0] – 2026-12-13

### Hinzugefügt
- Konzept und Architektur (`docs/konzept.md`, `docs/architektur.md`), Mockups aller Gerätescreens.
- Portabler, host-getesteter Firmware-Kern (`firmware/components/core`):
  SSE-Parser, Satz-Zerleger für satzweise Sprachausgabe (DE/EN, Markdown-Bereinigung),
  Gesprächs-Zustandsautomat mit Barge-in, Bild-Erkennung/URL-Auflösung, DE/EN-Texte.
- ESP-IDF-6.1-Projekt für ESP32-S31 mit eigener Partitionstabelle (Dual-OTA, Rollback).
- Docker: Build-Container (ESP-IDF), Hub-Grundgerüst (Health, OTA-Manifest), Mock-Server, Testbed mit OpenWebUI.
- CI: Host-Tests mit Sanitizern, Firmware-Build, Hub-Image (amd64/arm64).
