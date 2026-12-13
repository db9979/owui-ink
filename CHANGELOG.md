# Changelog

Alle wichtigen Änderungen an diesem Projekt. Format nach [Keep a Changelog](https://keepachangelog.com/de/1.1.0/), Versionen nach [SemVer](https://semver.org/lang/de/).

## [0.1.1] – 2026-12-13

### Hinzugefügt
- Installation über Portainer: Stack-Datei `deploy/portainer/docker-compose.yml` und Anleitung `docs/portainer.md`.
- Hub: Konfiguration über Umgebungsvariablen (`OWUI_URL`, `OWUI_API_KEY`), Login-Schutz (`OWUI_INK_HUB_PASSWORD`),
  Statusseite `/api/status` (OpenWebUI erreichbar, Schlüssel gültig).
- Hub: Update-Button – prüft das neueste GitHub-Release und startet das Update über einen Portainer-Stack-Webhook
  (`PORTAINER_WEBHOOK_URL`).
- CI: Hub-Image wird bei `main` und Versions-Tags nach `ghcr.io/db9979/owui-ink-hub` veröffentlicht (amd64/arm64).

## [0.1.0] – 2026-12-13

### Hinzugefügt
- Konzept und Architektur (`docs/konzept.md`, `docs/architektur.md`), Mockups aller Gerätescreens.
- Portabler, host-getesteter Firmware-Kern (`firmware/components/core`):
  SSE-Parser, Satz-Zerleger für satzweise Sprachausgabe (DE/EN, Markdown-Bereinigung),
  Gesprächs-Zustandsautomat mit Barge-in, Bild-Erkennung/URL-Auflösung, DE/EN-Texte.
- ESP-IDF-6.1-Projekt für ESP32-S31 mit eigener Partitionstabelle (Dual-OTA, Rollback).
- Docker: Build-Container (ESP-IDF), Hub-Grundgerüst (Health, OTA-Manifest), Mock-Server, Testbed mit OpenWebUI.
- CI: Host-Tests mit Sanitizern, Firmware-Build, Hub-Image (amd64/arm64).
