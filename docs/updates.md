# Firmware-Updates (OTA) – sicher und mit Rückfall

Das Gerät holt neue Firmware vom Hub (`GET /api/ota/manifest`, danach das Image). Es installiert nur Images, die
mit **deinem** privaten Schlüssel signiert sind. Wer den Hub oder das Netz übernimmt, kann dir also keine
fremde Firmware unterschieben.

## Wie das Gerät Updates holt

Ab 0.33 fragt das Gerät den Hub zwei Minuten nach dem Start und danach alle 6 Stunden nach `/api/ota/manifest`
(nur mit eingebautem Schlüssel, siehe unten). Ist dort eine neuere, gültig signierte Version:

- erscheint kurz „Update verfügbar: x.y.z“, und unter **Einstellungen → Update x.y.z** steht *Installieren*;
- am Strom (Dock oder Ladekabel) und in Ruhe (Start, Dock, Mitteilungen oder Standby, kein Gespräch) installiert es
  sich von selbst;
- von Hand geht es ohne Strom erst ab 30 % Akku.

Das Gerät lädt das Image, prüft Größe und SHA-256 beim Schreiben, startet neu und läuft dann auf Probe (Rückfall
unten). Schlägt ein Update fehl, meldet das Gerät den Grund und versucht dieselbe Version nicht mehr von selbst; von
Hand geht es weiter.

### Update-Stand im Hub

Das Gerät meldet mit seinem Bericht, welches Update bereitliegt, ob das letzte fehlschlug (Version und Grund;
„zurück zur alten Version“, wenn die neue nach dem Neustart nicht bestätigt wurde) und von welcher Version es
zuletzt aktualisiert wurde. Der Hub zeigt das unter **Gerät → Einstellungen → Zustand** und bei mehreren Geräten
unter **System → Firmware**. Die Merker liegen am Gerät im NVS (`ota_try`, `ota_from`, `ota_fail`), überstehen also
Neustarts.

## Was das Gerät prüft

| Prüfung | Ergebnis bei Fehler |
|---|---|
| Ed25519-Signatur über Version, Größe und SHA-256 des Images (`OtaSignedMessage` in `core/src/firmware_update.cc`) | Update abgelehnt |
| Version neuer als die laufende (kein Downgrade auf alte, evtl. unsichere Stände) | Update abgelehnt |
| Größe passt in die Update-Partition (5 MB) | Update abgelehnt |
| Beim Herunterladen: Größe und SHA-256 genau wie im signierten Manifest | Partition wird verworfen, alte Version bleibt |
| Kein öffentlicher Schlüssel eingebaut | keine Updates aus dem Netz (sicherer Standard) |

## Rückfall (Rollback)

Nach einem Update startet die neue Version **auf Probe**. Gültig wird sie erst, wenn die Oberfläche läuft,
OpenWebUI geantwortet hat und das Gerät danach 15 s stabil bleibt. Stürzt sie vorher ab oder hängt sie (Watchdog),
startet der Bootloader beim nächsten Neustart wieder die alte Version. Hat das Gerät Netz, erreicht aber 10 Minuten
lang den Server nicht, kehrt es selbst zur alten Version zurück. Ohne Netz wartet es ab, denn ein Netzproblem ist
kein Firmwarefehler.

## Woher die Firmware kommt

Ab 0.32 baut die Gitea-CI (`.gitea/workflows/images.yml`) bei jedem Release auch die Firmware (`docker/Dockerfile.firmware`,
ESP-IDF im Container) und hängt sie ans Release: `owui-ink.bin`, mit Secret `OTA_SIGNING_KEY` auch `owui-ink.bin.sig`,
dazu Bootloader, Partitionstabelle, otadata und `flasher_args.json` für den Web-Flasher.

Der Hub holt diese Dateien selbst aus dem neuesten Release seiner Update-Quelle (`OWUI_INK_UPDATE_REPO`, bei
privatem Repo mit `OWUI_INK_UPDATE_TOKEN`): kurz nach dem Start und dann alle 6 Stunden, sonst mit *System → Firmware →
Jetzt holen*. Er legt sie unter `/data/firmware/<version>/` ab, behält die zwei neuesten und meldet Fehler auf der
Karte. Dort steht auch, welches Gerät welche Version meldet. `OWUI_INK_FIRMWARE_AUTO=0` schaltet das Holen ab; von Hand
abgelegte Versionen (Schritt 3 unten) bleiben immer liegen.

Die Geräte prüfen die Signatur selbst; der Hub prüft nur Namen und Größen. Ist die Firmware unsigniert, warnt die
Karte: Geräte mit eingebautem Schlüssel nehmen sie nicht an.

## Einrichtung (einmalig)

1. Schlüsselpaar erzeugen (auf deinem Rechner, einmalig):
   ```bash
   pip install cryptography
   ```
   ```bash
   python3 tools/ota/ota_sign.py keygen --out ~/.owui-ink/ota_signing_key
   ```
   Der private Schlüssel bleibt in `~/.owui-ink/ota_signing_key` – **nie ins Repo**, nicht teilen.
2. Den ausgegebenen öffentlichen Schlüssel (64 Hex-Zeichen) als eigene Zeile in `firmware/ota_signing_key.pub`
   eintragen und die Firmware einmal per USB flashen. Ab dann prüft das Gerät jedes Update.
3. Neue Version signieren und im Hub ablegen:
   ```bash
   python3 tools/ota/ota_sign.py sign firmware/build/owui-ink.bin --version 0.11.0 --key ~/.owui-ink/ota_signing_key --publish <hub-daten>/firmware --notes "Was ist neu"
   ```
   Der Hub liefert die Signatur im Manifest mit (`signature`, `signed`).
4. In der CI: den privaten Schlüssel (64 Hex-Zeichen, Inhalt der Datei aus Schritt 1) in Gitea unter
   *Repository → Einstellungen → Actions → Secrets* als `OTA_SIGNING_KEY` anlegen. Ab dem nächsten Release ist die
   Firmware signiert und der Hub verteilt sie automatisch – Schritt 3 entfällt dann.
5. Einmal per USB flashen, damit der öffentliche Schlüssel auf dem Gerät ist: am einfachsten mit dem Web-Flasher im
   Hub (`flash.html`, [hardware.md](hardware.md)).

Schlüssel verloren? Dann neues Paar erzeugen, öffentlichen Schlüssel tauschen und **einmal per USB** flashen –
über das Netz nimmt das Gerät nur Images des alten Schlüssels an.
