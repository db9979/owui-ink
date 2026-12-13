# Firmware-Updates (OTA) – sicher und mit Rückfall

Das Gerät holt neue Firmware vom Hub (`GET /api/ota/manifest`, danach das Image). Es installiert nur Images, die
mit **deinem** privaten Schlüssel signiert sind. Wer den Hub oder das Netz übernimmt, kann dir also keine
fremde Firmware unterschieben.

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

## Einrichtung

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
4. Optional in der CI: den privaten Schlüssel (64 Hex-Zeichen) als Repository-Secret `OTA_SIGNING_KEY` anlegen.
   Der Firmware-Job legt dann `owui-ink.bin.sig` neben das Image.

Schlüssel verloren? Dann neues Paar erzeugen, öffentlichen Schlüssel tauschen und **einmal per USB** flashen –
über das Netz nimmt das Gerät nur Images des alten Schlüssels an.
