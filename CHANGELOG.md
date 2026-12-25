# Changelog

Alle wichtigen Änderungen an diesem Projekt. Format nach [Keep a Changelog](https://keepachangelog.com/de/1.1.0/), Versionen nach [SemVer](https://semver.org/lang/de/).

## [0.39.0] – 2026-12-25

### Neu
- **Hub aktualisiert sich nachts selbst.** Ist das Update per Klick (Portainer) eingerichtet, spielt der Hub neue Releases zwischen 3 und 5 Uhr ein, nur wenn die Werkstatt gerade keinen Auftrag bearbeitet, und höchstens einmal je Version und Nacht. Schalter und letztes Ergebnis unter **System**, Mitteilung an die Admins nach dem Neustart, Eintrag im Protokoll. `OWUI_INK_AUTO_UPDATE=0` schaltet es im Stack ab.
- **opencode bleibt aktuell.** Eine wöchentliche Prüfung in Gitea (`.gitea/workflows/opencode-update.yml`) testet neue opencode-Versionen mit einem Rauchtest gegen die Schnittstellen der Werkstatt und hebt die Version bei Erfolg selbst an. Daraus entsteht ein neues Release, das der Hub nachts einspielt.
- **Rauchtest für opencode** (`werkstatt/opencode-smoke.sh`) läuft auch beim Bauen des Werkstatt-Images in Gitea und in der GitHub-CI; ohne bestandenen Test wird kein Image veröffentlicht.

### Behoben
- **„Agent nicht erreichbar“, obwohl der Test „Agent: OK“ meldet.** opencode hält für rund 45 s komplett an, wenn ein Client seinen Ereignisstrom trennt, und genau das tat die Werkstatt nach jedem Auftrag und jedem Verbindungstest. Sie hält jetzt eine einzige dauerhafte Verbindung und verteilt die Ereignisse selbst. Die Statuszeile im Hub fragt nach dem Verbindungstest neu und, solange sie „nicht erreichbar“ zeigt, alle 10 s.

## [0.38.0] – 2026-12-18

### Neu
- **Energie messen.** Das Gerät liest Akkustrom und -spannung sowie USB-Strom und meldet sie mit dem Energiezustand (in Bedienung, Licht aus, Standby) an den Hub, auch aus dem Standby (alle 30 Minuten). Die Geräteseite zeigt den Verbrauch je Zustand der letzten 24 h, Ladephasen im Akku-Diagramm und die geschätzte Restlaufzeit.
- **Taktsenkung.** Ohne Bedienung läuft der Prozessor mit 80 statt 320 MHz; sobald bedient wird, eine Antwort oder Audio läuft oder die Anzeige zeichnet, wieder mit vollem Takt.
- **Standby spart wirklich.** WLAN im stärksten Stromsparmodus, Touch-Abfrage seltener, längere Pausen in der Hauptschleife.
- **Stromsparen im Standby: Stark** (Einstellungen → Gerät, auch im Hub): zusätzlich Light-Sleep im Standby, nur im Akkubetrieb. Zum Testen; Vorgabe bleibt *Normal*.

### Behoben
- Das Gerät meldet jetzt USB-Strom und Laden. Damit greifen am echten Gerät „kein Standby im Dock“ und „Licht im Dock“, und der Hub zeigt „lädt“.

## [0.37.0] – 2026-12-18

### Neu
- **Vorderlicht am Gerät.** Beleuchtung und Lichtfarbe wirken jetzt auf die kalt- und warmweißen LEDs (Formel des Herstellers, höchstens 20 % Leistung). Bisher lief das Licht fest auf der kleinsten Stufe.
- **Audio testen** (Einstellungen → Ton & Sprache): zeigt, ob der Audio-Chip bereit ist, spielt einen Testton und nimmt 3 s mit Pegelbalken auf, die danach abgespielt werden. Der Zustand steht auch auf der Geräteseite im Hub. Das Gerät spielt dafür jetzt auch WAV ohne Dekoder.
- **Rahmentasten messen** (Einstellungen → Gerät): zeigt die Koordinaten, die der Touch-Controller beim Drücken von HOME, ‹ und › am Rahmen meldet. Die letzten zehn Werte gehen an den Hub (Geräteseite). Grundlage für die spätere Tastenbelegung.

### Geändert
- Der Simulator läuft auch englisch ohne Fehlprüfungen; CI und `werkstatt/check.sh` prüfen beide Sprachen.
- `app_controller.cc` ist aufgeteilt (Notizen, Bücher, Erinnerungen, Bilder, Diagnose in eigenen Dateien), ohne Änderung am Verhalten.

## [0.36.0] – 2026-12-17

### Neu
- **Audio am Gerät (gebaut, Test am Gerät offen).** Mikrofon und Lautsprecher laufen über den Bluetooth-Audio-Chip: Start per AT-Befehl, I2S-Duplex mit 16 kHz, MP3-Wiedergabe mit minimp3, Lautstärke über die Tasten. Damit gehen am echten Gerät Sprechtaste, Freihand-Pegel, Sprachausgabe und Vorlesen. Startet der Chip nicht, läuft das Gerät stumm weiter. Prüfablauf in `docs/hardware.md`.
- **Hörbuch im Reader.** **Vorlesen** liest das Buch kapitelweise ab der aktuellen Seite, blättert mit und merkt sich die Stelle. Schlaf-Timer 15, 30 oder 60 Minuten oder bis Kapitelende; oben steht „Liest vor · noch 23 min“.
- **Erinnerungen.** „Erinnere mich um 17 Uhr an …“, „in 20 Minuten“, „morgen um 8“ (auch Englisch) legt das Gerät selbst an, auch ohne Netz. Fällig: dreimal Vibration und eine Karte mit **Erledigt** / **In 10 Min.** Liste am Gerät, nächste Erinnerung auf dem Startbildschirm, Anlegen und Löschen auch im Hub (Geräteseite), Abgleich in beide Richtungen.
- **Uhr am Gerät.** Uhrzeit und Datum in der Statuszeile aus SNTP, Zeitzone im Hub wählbar (Assistent → Zeitzone).
- **Wörterbuch im Reader.** Langer Druck auf ein Wort zeigt eine kurze Erklärung im Satzzusammenhang (ohne neuen Chat). **Als Vokabel merken** hängt sie an die OpenWebUI-Notiz „Vokabeln“ an.

## [0.35.0] – 2026-12-17

### Neu
- **Ohne Netz bleibt das Gerät brauchbar (Offline-Speicher).**
  - Gerät: SPIFFS auf der bisher ungenutzten Partition `assets` (5,5 MB). Die Partitionstabelle bleibt gleich, es kommt per Update.
  - Bücher: Gelesene Kapitel werden gespeichert, im WLAN die nächsten zwei vorgeladen. Neu im Inhaltsverzeichnis: **Für offline laden** (ganzes Buch, mit Fortschritt). Die Bibliothek zeigt „offline“ bzw. „x/y offline“.
  - Chats: Chat-Liste und die zuletzt geöffneten Chats (höchstens 12, je bis 400 KB) sind ohne Netz lesbar, mit „Offline – Stand von …“.
  - Mitteilungen: Der letzte Stand ist nach einem Neustart sofort da. Offline gelesen oder beantwortet geht raus, sobald das Netz da ist.
  - Warteschlange: Offline gestellte Fragen überstehen Neustart und Ausschalten und landen im richtigen Chat.
- **Update-Stand je Gerät im Hub.** Das Gerät meldet ein bereitliegendes Update, einen Fehlschlag (Version und Grund, auch Rückfall nach dem Neustart) und von welcher Version es zuletzt aktualisiert wurde. Zu sehen unter Gerät → Zustand und System → Firmware.

## [0.34.2] – 2026-12-17

### Geändert
- **Werkstatt-Test: Der Hinweis passt zum Schritt, der scheitert.**
  - Den Hinweis auf Adresse, Modell und Schlüssel gibt es nur noch, wenn Schritt 1–3 scheitert.
  - Läuft ein Schritt danach in die Zeitgrenze, sagt der Test: Die Verbindung stimmt, das Modell ist nur langsam (Server
    ausgelastet oder Modell wird geladen).
- Eine direkte Antwort über 30 s ist als „langsam“ markiert. Scheitert danach der Agent, nennt die Meldung beide Zeiten.
- Das eigene „Aborted“ nach dem Zeitlimit erscheint nicht mehr als Ursache.

## [0.34.1] – 2026-12-17

### Behoben
- **Werkstatt: „Agent läuft nicht“ direkt nach dem Speichern der Modell-Verbindung.** Der Dienst hielt den alten
  Agenten, der beim Beenden noch kurz antwortet, schon für den neuen. Dann lief der Test in die Lücke des Neustarts. Jetzt
  wartet er, bis der Wächter den neuen Agenten gestartet hat. Der Test wartet zusätzlich bis 45 s, falls der Agent gerade
  neu startet.

### Neu
- Läuft der Agent nicht, zeigen *Verbindung testen* und die Statuszeile seine letzte Ausgabe (`agent.log`, Schlüssel
  entfernt). Ein Blick ins Container-Log ist dafür nicht mehr nötig.

## [0.34.0] – 2026-12-17

### Neu
- **Werkstatt: Modell-Verbindung im Hub.** OpenWebUI-Adresse, Modell und Schlüssel des Agenten lassen sich auf der
  Werkstatt-Seite einstellen, ohne den Stack anzufassen.
  - *Laden* holt die Modell-Liste zur Auswahl.
  - Nach dem Speichern startet der Agent von selbst neu.
  - Leere Felder und *Zurücksetzen* nehmen die Stack-Werte.
  - Der Schlüssel bleibt in der Werkstatt (nur für den Dienst lesbar). Der Hub zeigt ihn nie an, das Gerät hat keinen
    Zugriff, und bei neuer Adresse muss er neu eingegeben werden.
- **Verbindung testen in Schritten:** Adresse, Schlüssel, Modell in der Liste, Antwort direkt (mit Zeit), Antwort über
  den Agenten. Der Test nennt verfügbare Modelle und zeigt Fehler, die opencode sonst still wiederholt. Zeitlimit 3 min
  je Schritt statt 90 s.

### Geändert
- Aufträge zeigen Wiederholungen des Modells im Verlauf („Modell: Wiederholung 2: …“) statt nur zu warten.
- Der Agent startet nach einem Absturz von selbst neu. Fehlen Adresse oder Modell, startet der Container trotzdem; sie
  lassen sich dann im Hub eintragen.

## [0.33.1] – 2026-12-17

### Neu
- **Werkstatt: „Verbindung testen“.** Der Knopf auf der Werkstatt-Seite im Hub schickt eine kurze Testfrage an das
  Modell, über denselben Weg wie ein Auftrag (Plan-Agent, ändert nichts). Er zeigt sofort, ob OpenWebUI-Adresse,
  Schlüssel und Modell stimmen. Fehler nennen die Variable, die zu prüfen ist.

### Geändert
- Die Statuszeile sagt „Agent läuft“ statt „Agent bereit“. Sie prüft nur, ob opencode läuft, nicht das Modell.
- „Fehler beim Modell“ in Aufträgen nennt jetzt `WERKSTATT_LLM_URL`, `WERKSTATT_MODEL` und `WERKSTATT_LLM_KEY`.
- Doku `werkstatt.md`: Abschnitt „Adresse oder Modell gewechselt“ mit Fehlertabelle.

## [0.33.0] – 2026-12-16

### Neu
- **Updates übers Netz am Gerät:** Bisher konnte das Gerät Updates zwar prüfen und installieren, fragte aber nie
  danach – der Linker warf die Installation samt eingebautem Schlüssel weg. Jetzt fragt es den Hub zwei Minuten nach dem
  Start und alle 6 Stunden (`/api/ota/manifest`).
  - Ein neueres, gültig signiertes Update steht unter *Einstellungen → Update x.y.z → Installieren*.
  - Am Strom und in Ruhe installiert es sich von selbst; von Hand ohne Strom erst ab 30 % Akku.
  - Fehlschläge werden gemeldet und nicht von selbst wiederholt.
  - Installation in einer eigenen Task, danach Neustart und Probelauf mit Rückfall wie bisher.
- Kern: `EvaluateOtaManifest` und `OtaPolicy` (Tests), Simulator-Szene `81y_update_angeboten` mit Ablauf-Prüfung.

## [0.32.3] – 2026-12-16

### Behoben
- Der öffentliche Update-Schlüssel kam im ESP-IDF-Bau nicht in der Firmware an (0.32.2 war signiert, prüfte selbst
  aber nichts). Die Datei wird jetzt als Text gelesen, der Bau meldet den eingebauten Schlüssel, und der
  Firmware-Bau der CI bricht ab, wenn ein eingetragener Schlüssel im Image fehlt.

## [0.32.2] – 2026-12-16

### Geändert
- Öffentlicher Update-Schlüssel in `firmware/ota_signing_key.pub` eingetragen: Die Firmware prüft ab jetzt die Signatur
  jedes Updates übers Netz. Die CI signiert die Firmware mit dem Secret `OTA_SIGNING_KEY`. Geräte einmal per
  Web-Flasher flashen, danach kommen Updates von selbst.

## [0.32.1] – 2026-12-16

### Geändert
- *System → Firmware:* Die Warnung bei unsignierter Firmware nennt jetzt die Abhilfe (Secret `OTA_SIGNING_KEY`,
  öffentlicher Schlüssel in `firmware/ota_signing_key.pub`) und dass Geräte ohne eingebauten Schlüssel einmal per
  Web-Flasher geflasht werden müssen.

## [0.32.0] – 2026-12-16

### Neu
- **Firmware automatisch:** Die Gitea-CI baut bei jedem Release auch die Geräte-Firmware (`docker/Dockerfile.firmware`)
  und hängt sie ans Release, mit Secret `OTA_SIGNING_KEY` signiert.
  - Der Hub holt sie selbst aus dem neuesten Release (kurz nach dem Start und alle 6 Stunden, `OWUI_INK_FIRMWARE_AUTO`)
    und verteilt sie über `/api/ota/manifest` an die Geräte.
  - Neue Karte *System → Firmware*: Version im Hub, letzter Abruf, Warnung bei unsignierter Firmware, Stand je Gerät,
    Knopf *Jetzt holen*.
- **Web-Flasher:** `flash.html` spielt OWUI Ink per USB auf (Chrome/Edge, Web Serial, esptool-js 0.7.1).
  - Prüft den Chip (ESP32-S31), liest auf Wunsch vorher den ganzen Speicher als Sicherung aus.
  - Wahl zwischen *Einstellungen behalten* und *Alles löschen*; Dateien und Offsets aus `/api/flash/manifest`.
  - Verlinkt unter *Konto → Gerät hinzufügen*, *Ältere Geräte* und *System → Firmware*.
- **Konten für Admins:** neuer Bereich *Konten* mit allen Personen (Zugang, Geräte, Anmeldungen, letzte Anmeldung),
  *Abmelden erzwingen* und *Zugang entfernen*.
- **Protokoll:** *Konten → Protokoll* zeigt `audit.log` mit deutschen Beschriftungen, Namen und Filter. Die Datei rotiert
  bei 5 MB.
- **Automatische Sicherung:** täglich nach `/data/backups/` (ohne Bücher, die letzten 7 bleiben;
  `OWUI_INK_AUTO_BACKUP`, `OWUI_INK_BACKUP_BOOKS`, `OWUI_INK_BACKUP_KEEP`). Download unter *System → Sicherung*,
  Fehler unter *System → Zustand*.

### Behoben
- Doppelte Überschrift 0.31.0 im CHANGELOG.

## [0.31.0] – 2026-12-16

### Neu
- **Ältere Geräte übernehmen:** Ein Admin ordnet ein Gerät, das vor den Konten gekoppelt wurde, unter *Ältere Geräte →
  Konto zuordnen* einer Person zu.
  - Beim nächsten Abgleich stellt das Gerät auf den Hub-Zugang dieser Person um und vergisst den API-Schlüssel des
    Hubs.
  - Es startet dafür einmal neu, aber nur in Ruhe.
  - Einstellungen, Bericht und Akkuverlauf nimmt es mit.
  - Das Umstellen braucht Firmware ab 0.31.
- **Ungültiger Zugang wird gemeldet:** Lehnt OpenWebUI den hinterlegten Zugang einer Person ab (Schlüssel ersetzt
  oder gelöscht, Anmeldung abgelaufen), zeigt der Hub das an:
  - Hinweis unter *Konto* und in der *Übersicht*
  - einmalige Mitteilung auf den Geräten
  - Eintrag unter *System → Zustand*

  Neu: *Konto → Zugang prüfen*.
- **Anmeldungen verwalten:** *Konto → Angemeldet* zeigt alle Anmeldungen mit Browser, Adresse und letzter Aktivität.
  Man kann einzelne oder *Überall sonst abmelden*.
- **Geräte umbenennen** unter *Konto → Meine Geräte*.
- **Mitteilung bei IP-Sperre:** Die Admins bekommen eine Mitteilung, im Hub und auf ihren Geräten.
- **Sicherung:** *System → Sicherung* lädt Konten, Geräte, Einstellungen, Mitteilungen und wahlweise Bücher als ZIP
  herunter und spielt sie wieder ein.
  - Nicht in der Sicherung: Anmeldungen und der Ablage-Schlüssel.
  - Gespeicherte Zugänge gelten nur mit demselben `OWUI_INK_SECRET_KEY`. Der Hub sagt beim Einspielen, ob sie passen.
- **System → Zustand** fasst zusammen:
  - ob OpenWebUI erreichbar ist
  - ob der Hub-Schlüssel gilt
  - wie viele Konten einen Zugang haben und welche nicht mehr gelten
  - wie die Mitteilungen laufen

### Behoben
- **Geräteliste aktuell:** Nach einer Änderung liest der Hub die Geräteliste sofort neu, auch wenn die Datei im selben
  Zeitschritt geschrieben wurde.

## [0.30.2] – 2026-12-15

## [0.30.2] – 2026-12-15

### Behoben
- **„Eigenen Schlüssel eintragen“ wurde immer abgelehnt.** Die aktuelle OpenWebUI beantwortet `GET /api/v1/auths/` nur
  noch für Anmelde-Sitzungen, nicht für API-Schlüssel. Der Hub prüft den Schlüssel jetzt anders:
  - **Abgleich:** mit dem Hinweis auf den Kontoschlüssel (`GET /api/v1/auths/api_key` mit der Sitzung).
  - **Probe:** ein Abruf der Modelle mit dem Schlüssel.
  - **Fehlermeldungen:** einzeln, z. B. „nicht der aktuelle Schlüssel“, „OpenWebUI nimmt ihn nicht an“, „neu anmelden“.
  - **Kopieren:** Leerzeichen vom Kopieren stören nicht. Bei einem Fehler bleibt das Feld offen.
- **Mitteilungen je Person:** Eigene Kanal-Nachrichten erscheinen nicht mehr als Mitteilung. Der Hub kennt die
  eigene ID jetzt aus dem Konto, statt sie über den API-Schlüssel zu erfragen.
- **Mock-OpenWebUI:** verhält sich hier wie die echte (`/api/v1/auths/` lehnt API-Schlüssel ab).

## [0.30.1] – 2026-12-15

## [0.30.1] – 2026-12-15

### Behoben
- **Koppeln mit Konten nur noch an einer Stelle:** Mit Konten war *Einrichtung → Code erzeugen* eine Sackgasse, weil
  das Gerät den alten Code ablehnt.
  - **Ältere Geräte:** Die Seite heißt jetzt *Ältere Geräte*. Sie verweist auf *Konto → Gerät hinzufügen* und zeigt
    nur noch Geräte, die vor den Konten gekoppelt wurden.
  - **Hub lehnt ab:** Der Hub lehnt dort einen Code mit Hinweis ab.
  - **Fremde Geräte:** Geräte anderer Personen erscheinen dort nicht mehr und lassen sich dort nicht entfernen.

## [0.30.0] – 2026-12-15

## [0.30.0] – 2026-12-15

### Neu
- **Zwei-Faktor-Anmeldung (OpenWebUI-MFA) im Hub:** Verlangt OpenWebUI für ein Konto einen zweiten Faktor, fragt die
  Anmeldung nach dem Passwort den Code aus der Authenticator-App ab. Ein Wiederherstellungscode geht auch.
  - **Prüfung:** OpenWebUI prüft den Code. Seine Challenge bleibt im Hub und gilt nur einmal.
  - **Falsche Codes:** zählen für die IP-Sperre; nach 3 falschen Codes beginnt die Anmeldung von vorn.
  - **MFA noch nicht eingerichtet:** Der Hub sagt das, statt mit „Unerwartete Antwort“ abzubrechen.

### Intern
- `POST /api/auth/mfa`, `Accounts.login_mfa`. Mock-OpenWebUI: Konto `mara@mock.test` mit MFA. Neue Tests in
  `test_accounts.py` und `ui_accounts.cjs`.

## [0.29.1] – 2026-12-15

## [0.29.1] – 2026-12-15

### Behoben
- **`OWUI_INK_ACCOUNTS` großzügiger gelesen:** Der Hub erkennt jetzt auch `"on"` mit Anführungszeichen, Leerzeichen,
  `yes` und `an`.
- **Fehlersuche:** Unter **System** zeigt die Zeile „Konten:“, ob die Variable im Container ankommt, leer ist oder
  einen unbekannten Wert hat.
- **Doku:** neuer Eintrag in `docs/portainer.md` unter *Häufige Probleme*. Ursache ist meist, dass die Variable im
  Compose unter `environment:` fehlt.

## [0.29.0] – 2026-12-15

## [0.29.0] – 2026-12-15

### Neu
- **Mitteilungen je Person** (mit Konten): Der Hub fragt OpenWebUI für jedes Konto mit dem eigenen Zugang ab.
  - **Eigenes:** Automationen, Kanäle und Posteingang gehören jeder Person selbst. Sie erscheinen auf ihren Geräten
    und im Hub unter *Inhalte → Mitteilungen*.
  - **Eigene Einstellungen:** Quellen, Kanäle und Ruhezeit stellt jede Person für sich ein.
  - **Als diese Person:** „Gelesen“ und Antworten in Kanälen gehen mit ihrem Zugang an OpenWebUI.
  - **Getrennt:** Andere Personen sehen nichts davon.
  - Der Tab *Mitteilungen* ist jetzt für alle sichtbar, nicht mehr nur für Admins.
- **Vom Hub-Passwort zum eigenen Konto:** Ist der Browser noch mit dem Hub-Passwort angemeldet, zeigt *Konto* das an.
  - **Mit OpenWebUI-Konto anmelden:** Die Konto-Sitzung geht danach vor dem Hub-Passwort.
  - **Abmelden:** führt zurück zur Verwaltung.

### Sicherheit
- **Mitteilungen ändern:** Abrufen, Leeren und Einstellungen brauchen jetzt den Header `X-OWUI-Ink`, wie alle anderen
  Änderungen.

## [0.28.0] – 2026-12-15

## [0.28.0] – 2026-12-15

### Sicherheit
- **IP-Sperre nach 5 Fehlanmeldungen:** Nach 5 Fehlversuchen in 15 Minuten sperrt der Hub die Adresse für 60 Minuten
  (`OWUI_INK_BLOCK_MINUTES`).
  - **Was zählt:** falsches Hub-Passwort, falsche OpenWebUI-Anmeldung, falscher Kopplungscode.
  - **Wie weit:** Die Sperre gilt für den ganzen Hub und übersteht einen Neustart.
  - **Was weiterläuft:** Gekoppelte Geräte und angemeldete Sitzungen hinter derselben Adresse.
- **Hub → System → Gesperrte Adressen:** zeigt die Sperren mit Grund und Uhrzeit. Ein Klick gibt eine Adresse frei.
- **Echte Adresse hinter dem Reverse-Proxy:** `X-Forwarded-For` gilt nur von vertrauenswürdigen Proxys
  (`OWUI_INK_TRUSTED_PROXIES`, Vorgabe: private Netze). Vorher sah der Hub hinter dem Proxy nur dessen Adresse.
- **Erfolgreiche Anmeldung setzt den Adresszähler nicht mehr zurück.** Ein Angreifer mit einem eigenen Konto kann so
  nicht zwischen Rateversuchen zurücksetzen.

### Intern
- `hub/app/ipblock.py`, Endpunkte `GET/DELETE /api/security/blocked`, Tests `hub/tests/test_ipblock.py`, Sperre im
  Ablauf von `ui_accounts.cjs`.

## [0.27.0] – 2026-12-15

## [0.27.0] – 2026-12-15

### Neu
- **Konten: ein OpenWebUI-Konto pro Person** (`OWUI_INK_ACCOUNTS=on`, siehe `docs/konten.md`).
  - **Anmeldung im Hub** mit E-Mail und Passwort des OpenWebUI-Kontos.
  - **Zugang für die Geräte:** Schlüssel anlegen, eigenen Schlüssel eintragen oder die Anmeldung nutzen.
  - **Geräte selbst koppeln:** Das Gerät zeigt einen Code, die Person gibt ihn im Hub ein.
  - **Getrennte Daten:** Jede Person sieht nur ihre eigenen Geräte, Chats, Fotos und Bildschirmbilder.
  - **Verwaltung nur für Admins:** Werkstatt, System, Updates, Bücher hochladen und Mitteilungen bleiben
    OpenWebUI-Admins und dem Hub-Passwort vorbehalten.
- **Gerät:** Bleibt bei der Einrichtung das Code-Feld leer, zeigt das Gerät einen großen Kopplungscode und wartet auf
  die Bestätigung im Hub.

### Sicherheit
- **Zugang bleibt im Hub:** Der OpenWebUI-Zugang verlässt den Hub nie und liegt dort verschlüsselt. Das Gerät
  bekommt nur ein eigenes Hub-Token, das sich im Hub sofort sperren lässt.
- **Passwörter:** werden nie gespeichert. Anmelde- und Code-Versuche sind begrenzt.
- **Sitzungen:** Cookies mit `HttpOnly` und `SameSite=Strict`. Sitzungen und Tokens liegen nur als Hash vor.
- **Protokoll:** `settings/audit.log` hält Anmeldungen und Kopplungen fest.

### Intern
- `hub/app/accounts.py`, Endpunkte `/api/auth/*`, `/api/me`, `/api/me/access`, `/api/device/pair/start|poll`,
  `/api/pair/approve`, `DELETE /api/devices/{id}`. Neue Abhängigkeit `cryptography`.
- Firmware: `SetupFlow` mit Zustand `Approve`, `ParsePairStart`, `ApplyAccountPair`, `SetupFlow::Tick`.
- Mock-OpenWebUI: Anmeldung und API-Schlüssel. Tests: `hub/tests/test_accounts.py`, `hub/tests/ui_accounts.cjs`,
  `test_provisioning` (Kopplung über Konten), Sim-Szene `87b_einrichtung_konto_code`.

## [0.26.0] – 2026-12-15

### Neu
- **Hub-Abgleich am echten Gerät:** alle 5 Minuten (und kurz nach dem Aufwachen) holt das Gerät Schnellstart-Kacheln
  und Einstellungen aus dem Hub und meldet Version, Wörter und Zustand. Bisher konnte das nur das virtuelle Gerät.
- **Vorlesen unter jeder Antwort**, auch in wieder geöffneten Chats.
- **Suchen am Start:** neben *Alle Chats →* öffnet **Suchen …** direkt die Chat-Suche.
- **Mehrere Fragen ohne Netz:** bis zu fünf getippte Fragen warten und gehen der Reihe nach ab.
- **Buch: Merken und Fragen.** *Merken* hält die Seite als Markierung fest (unter *Inhalt*, antippen springt hin) und
  legt eine Notiz mit dem Zitat an. *Fragen* stellt eine Frage zur aktuellen Seite, mit dem Seitentext als Kontext.
- **Hub: Akkuverlauf** der letzten 7 Tage als Linie im Gerätezustand.
- **Hub: Bildschirm anfordern.** Das Gerät schickt beim nächsten Abgleich ein Bild seines Bildschirms (echtes Gerät
  als 4-Bit-Graustufen, virtuelles als PNG). Ohne Anforderung nimmt der Hub kein Bild an.
- **Hub: mehrere Geräte.** Zustand, Akku, Bildschirm, Einstellungen und Wörter getrennt je Gerät, mit Geräteauswahl.

### Verbessert
- **Lange Chats:** das Gerät baut nur die letzten 40 Nachrichten auf, ältere auf Wunsch („Ältere Nachrichten zeigen“).
  Ein Chat mit 160 Nachrichten braucht damit rund ein Viertel der Bildschirmobjekte und lädt etwa siebenmal schneller.
- Englisch: „Chapter 2 · Page 1“.

### Intern
- `WantsSnapshot`, `EncodeGray4Rle` (core/hub_sync); `AppController::HubCall`; `ui_hubsync.cc`.
- `ReportStatus.queued` ist jetzt die Anzahl wartender Fragen (der Hub nimmt von älterer Firmware weiter wahr/falsch).
- Sim prüft bei jedem Bild, ob Texte aus ihrem Kasten ragen; ein Lauf mit `OWUI_SIM_LANG_EN=1` zeigt alle Szenen auf
  Englisch (116 Bildschirme, nichts ragt heraus). Neue Szenen: langer Chat, ältere Nachrichten, Markierungen,
  Buchfrage, Vorlesen.
- Tests: `MultiDeviceTest` (Hub), Bildschirmbild nur nach Anforderung, `ui.cjs` (Akkuverlauf, Bild, Geräteauswahl).

## [0.25.1] – 2026-12-15

### Neu
- **Warnung bei veralteter Firmware:** Der Gerätezustand im Hub zeigt die Firmware des Geräts. Ist sie älter als der
  Hub oder als die neueste Version der Update-Quelle, steht dort „veraltet, x.y.z ist verfügbar“, und die Übersicht
  meldet „Firmware veraltet“.

## [0.25.0] – 2026-12-15

### Neu
- **Hub zeigt den Gerätezustand** (Gerät → Einstellungen): Akku, Dock, Netz, aktueller Bildschirm, offener Chat,
  zuletzt gelesenes Buch und eine wartende Frage, wie zuletzt gemeldet.
- **Startbildschirm im Hub einstellen:** Anzahl der *Letzten Chats* (0–4) und die sichtbaren Funktionskacheln
  (Meeting, Chats, Notizen, Bücher, Werkstatt). Das Gerät baut den Start nach dem Abgleich sofort neu auf.

### Intern
- `DeviceSettings.start_recent` und `start_tiles` (Bitmaske). Neues `ReportStatus` im Gerätebericht (`"status"`), vom Hub
  bereinigt (`_clean_status`).
- Tests: `test_hub_sync` (Start-Einstellungen, Status-JSON), `hub/tests/test_device_status.py`, `ui.cjs` (Zustand und
  Start senden), Sim-Szene `81x_start_reduziert`.

## [0.24.0] – 2026-12-15

### Behoben
- **Foto-Frage zeigte beim erneuten Öffnen den Bildcode** (`![](data:image/…)`) statt des Bildes. Bilder in eigenen Fragen
  werden jetzt als Bild gezeigt, der Code wird aus dem Text entfernt.
- **HOME im Chat ohne Wirkung:** HOME führt aus einem Chat jetzt zum Startbildschirm. HOME zweimal schnell am Start öffnet
  den letzten Chat wieder.

### Neu
- **Zweige wie im Web:** Unter neu erzeugten Antworten bzw. bearbeiteten Fragen steht „‹ Antwort 2 / 3 ›“. Die Pfeile
  schalten um.
- **Ohne Netz fragen:** Eine getippte Frage wartet im Chat („Wartet auf Netz …“) und geht ab, sobald das Netz wieder da ist.
- **Start:** Die Karte „Weiter“ zeigt „im Web weitergeführt“, wenn der Chat seit dem letzten Blick am Gerät weiterging.
  Dazu kommt eine Zeile für den ersten Werkstatt-Auftrag, der bereit oder geplant ist. Ein leerer Start zeigt einen
  Hinweis. Die Schnellstart-Marken stehen in zwei gleich breiten Spalten.
- **Standby ohne Mitteilungen:** „Du liest: … · Kapitel x / y“ und „Zuletzt: <Chat>“. Antippen weckt und setzt fort.

### Intern
- `ParseChat(json, via)` liefert Geschwister und Zweig. `SwitchBranch`, `ReloadChat`, `MarkChatSeen` (`chat_seen`).
- Offline-Warteschlange `QueueQuestion` und `SendQueuedQuestion`.
- Tests robuster: e2e öffnet Bücher mit Wiederholung und wartet auf das PDF-Seitenbild; `ui.cjs` setzt die Kanalwahl selbst zurück.
- Tests `TestChatBranches` und `TestChatUserPhoto`. Neue Sim-Szenen: 20c–20e (Zweige, Foto-Frage), 81y (Standby).

## [0.23.0] – 2026-12-15

### Geändert
- **Startbildschirm neu (Variante „Kompakt-Übersicht“):** Die Begrüßung „Guten Tag“ entfällt.
  - **Kopf:** kurzes Datum. Rechts stehen Marken für Wartendes („2 neu“, „1 bereit“), antippbar.
  - **Karte „Weiter“:** zuletzt geänderter Chat („Weiter: …“) und zuletzt gelesenes Buch („Weiterlesen: …“) mit Kapitel und Fortschrittsleiste. Ein Tipp setzt fort, HOME aus dem Buch führt zurück zum Start.
  - **Schnellstart:** schmale Marken. „…“ heißt erst bearbeiten.
  - **Funktionen:** flachere Kacheln mit Symbol links.
  - **Letzte Chats:** drei Einträge mit Datum und *Alle Chats →*. Ist oben eine Mitteilung oder ein Foto, ist es einer.
- Die Chat-Liste lädt der Start still (höchstens einmal pro Minute, ohne Fehlermeldung).

### Intern
- `LoadChats(more, quiet)`.
- Der Lesestand merkt sich das zuletzt gelesene Buch (`last_book`).
- Die Texte für die Begrüßung sind entfernt.
- Neue Simulator-Szene `81z_start_weiter` mit Prüfung „passt auf eine Seite“ und „Weiterlesen öffnet das Kapitel“.

## [0.22.1] – 2026-12-15

### Behoben
- **Geöffneter Chat blieb stehen, wenn er in OpenWebUI weiterging.** Das Gerät holt den Stand jetzt nach:
  - beim Zurückkehren in den Chat (aus Chat-Liste, Reader, Standby usw.)
  - mit dem neuen Knopf **Aktualisieren** in der Leiste

  Neue Fragen und Antworten werden still angezeigt, nichts wird vorgelesen. Läuft die Antwort im Web noch, steht dort „Läuft noch im Web …“. Es gibt kein Abfragen im Hintergrund.
- Eine eigene Frage danach hängt an die neueste Antwort an statt an den alten Stand.

### Intern
- `AppController::RefreshChat()`: führt den geladenen Zweig zusammen und ersetzt nur ab der ersten Abweichung. Quellen bleiben erhalten.
- `ParseChat` liest `done` je Nachricht.
- Mock-OpenWebUI: `/mock/continue` führt einen Chat „in der Weboberfläche“ weiter.
- Neue Tests: Host-Test, Simulator-Szene `20b_chat_nachgeladen` und E2E-Schritt.

## [0.22.0] – 2026-12-15

### Neu
- **Werkstatt als Kachel auf dem Startbildschirm** (unter „Funktionen“, mit gezeichnetem Hammer):
  - Die Kachel erscheint, sobald der Hub eine Werkstatt meldet.
  - Der Zähler zeigt Aufträge, die auf dich warten (bereit oder Plan bereit). Dafür lädt das Gerät die Auftragsliste beim regelmäßigen Werkstatt-Check still mit.
  - Der Weg über die Einstellungen bleibt.

### Geändert
- **Werkstatt am Gerät übersichtlicher:**
  - **Neuer Auftrag / Erst planen:** zwei große Knöpfe oben nebeneinander.
  - **Liste:** gruppiert wie im Hub (Braucht dich · Läuft · Fehlgeschlagen). Erledigte sind eingeklappt („Erledigte zeigen (n)“). Die Nummer steht in einer eigenen Spalte, der Titel bis zu zwei Zeilen.
  - **Im Auftrag:** Eine Fortschrittsleiste zeigt Auftrag · Agent · Prüfungen · Bereit · Fertig, Fehler sind markiert.
- Tests tippen Werkstatt-Knöpfe über ihren Text an statt über feste Koordinaten.

## [0.21.1] – 2026-12-15

### Geändert
- **Hub → Werkstatt neu angeordnet:** Die Liste und ein Auftrag erscheinen nicht mehr nebeneinander. Jede Ansicht nutzt die volle Breite für sich.
  - **Neuer Auftrag:** eine breite Eingabe oben. „Erst planen“, „Strg+Enter“ und „Auftrag geben“ stehen in einer Zeile.
  - **Aufträge:** Die Liste ist gruppiert in **Braucht dich** (bereit, Plan bereit), **Läuft**, **Fehlgeschlagen** und **Erledigt**. „Erledigt“ ist eingeklappt.
  - **Filter:** Alle · Offen · Fehler · Erledigt, jeweils mit Anzahl. Die Wahl bleibt gespeichert.
  - **Zeilen:** Titel stehen in voller Länge mit fester Nummernspalte. Am Handy steht der Status unter dem Titel.
  - **Ein Auftrag:** Er öffnet als eigene Ansicht unter `#werkstatt/<id>`. Zurück-Taste und Neu laden funktionieren, „← Aufträge“ führt zur Liste.
  - **Übersicht:** Die Kachel springt direkt zum aktiven Auftrag. Der Punkt in der Navigation zeigt auch einen wartenden Plan an.

## [0.21.0] – 2026-12-15

### Neu
- **Werkstatt: Planmodus.** Auf Wunsch setzt der Agent einen Auftrag nicht sofort um, sondern schlägt erst einen Plan vor.
  - **Starten:** am Gerät über **? Erst planen**, im Hub mit dem Haken **Erst planen**.
  - **Wie geplant wird:** Der Agent läuft dabei als opencode-Agent `plan`. Er darf nichts bearbeiten und in der Shell nur lesen. Versehentliche Änderungen verwirft der Dienst.
  - **Plan bereit:** Mit **Umsetzen** gibst du den Plan frei, dann geht es weiter wie gewohnt bis zu den Prüfungen. Mit **Plan ändern** plant der Agent in derselben Sitzung neu. Mit **Verwerfen** endet der Auftrag ohne Änderung.
  - **Schnittstelle:** neu sind `POST /tasks` mit `"plan": true` und `POST /tasks/{id}/approve`. Der Zustand heißt `geplant`, dazu kommen die Felder `plan` und `phase`.
- **Emojis am Gerät:** Noto Emoji (einfarbig, OFL) ist Rückfallschrift für alle Zeichen, die Inter nicht hat. Wetter, Kalender, ✅, ⚠️, ⏱ usw. erscheinen als Symbole statt als leere Kästchen.
  - **Aufgeräumt werden:** Variantenzeichen, Verbinder und Hauttöne. Unbekannte Emojis fallen weg (`CleanGlyphs`).
  - **Vorlesen:** Emojis und Pfeile werden nicht vorgelesen.
  - **Schrift erzeugen:** `tools/make_emoji_font.py` erzeugt die Schrift und die Zeichenliste.
- **Tabellen am Gerät:**
  - Bis 3 Spalten erscheinen sie als echte Tabelle mit fetter Kopfzeile und Linien, die Spaltenbreiten richten sich nach dem Inhalt.
  - Ab 4 Spalten bekommt jede Zeile einen eigenen Block: die erste Zelle fett, darunter „Kopf: Wert“. Leere Zellen und „–“ entfallen.

### Geändert
- **Hub → Eigene Wörter:**
  - Die Wörter sind gruppiert (Oft genutzt / Manchmal / Einmal) und alternativ von A–Z nach Anfangsbuchstaben sortierbar.
  - Der Zähler bleibt in seiner Box.
- Das Mock-Briefing für Tests enthält jetzt Emojis und eine Tabelle, wie echte Briefings.

### Hinweise
- Die Firmware und das virtuelle Gerät werden durch die Emoji-Schrift um rund 750 KB größer.

## [0.20.0] – 2026-12-15

### Neu
- **Mitteilungen aus OpenWebUI am Gerät:** Morgen-Briefing und andere Automationen, Nachrichten in gewählten Kanälen und der Posteingang (Erwähnungen, Erinnerungen, Ankündigungen).
  - **Hub:** `hub/app/inbox.py` sammelt jede Minute und bietet `GET /api/device/inbox?since=` (304 ohne Änderung), `…/read` (gelesen, auch in OpenWebUI) und `…/reply` (Antwort im Kanal-Thread).
  - **Neue Hub-Seite Inhalte → Mitteilungen:** Quellen, Kanäle zum Ankreuzen, Ruhezeit, Jetzt abrufen, letzte Einträge.
  - **Gerät:**
    - Hinweis „Neu: …“ zum Antippen
    - Liste mit Ungelesen-Punkt und „Alle gelesen“
    - Lesen im Lesemodus mit **Im Chat weiter** (Automation) bzw. **Antworten** (Kanal, auch per Sprechtaste diktiert)
  - **Standby:** Die bis zu drei neuesten ungelesenen stehen unter der Uhr. Neues zeichnet das Standby-Bild einmal neu.
  - **Neue Einstellungen:** Mitteilungen zeigen, Im Standby nachsehen (5/15/30/60 Min./nie), auch im Hub unter Gerät → Energie.
- Virtuelles Gerät: `owuiDevice.findText()` für Tests (Knöpfe und Kacheln über ihren Text antippen).

### Geändert
- **Startbildschirm neu gestaltet:**
  - Datum und Begrüßung nach Tageszeit
  - dunkle Karte **Für dich** mit der neuesten ungelesenen Mitteilung
  - Schnellstart als hellgraue Flächen
  - **Funktionen** als Kacheln mit gezeichneten Symbolen und Zähler-Abzeichen (statt schwarzer Blöcke)

### Am echten Gerät zu prüfen
- Ob `plus_hal` im Standby ein neues App-Bild zeigt oder sein eigenes Bereitschaftsbild davor lässt.
- Ob das WLAN im Standby verbunden bleibt.

## [0.19.0] – 2026-12-15

### Neu
- **PDFs mit Bildern, Darstellung je Buch wählbar** (Hub → Inhalte → Bücher, Auswahl neben dem PDF):
  - **Text mit Bildern:** Mehrspaltige Seiten werden Spalte für Spalte gelesen. Kopf- und Fußzeilen samt Seitenzahlen fallen weg. Absätze laufen über Seitengrenzen weiter. Ein Absatz beginnt auch bei Einzug neu. Abbildungen (Fotos und Vektordiagramme) stehen an ihrer Stelle im Text, als Ausschnitt der gerenderten Seite.
  - **Ganze Seiten:** jede Seite als Bild, weiße Ränder abgeschnitten.
  - **Seiten quer (größer):** obere und untere Seitenhälfte gedreht, Gerät nach links drehen.
- Gescannte PDFs werden angenommen und als Seiten gezeigt (keine Texterkennung).
- Hub: `GET /api/books/{id}/page/{n}` (mit `half=0|1`) und `/fig/{n}` liefern Graustufen-PNGs in 16 Stufen, zwischengespeichert. `PATCH /api/books/{id}` nimmt `mode` an (`text`, `seiten`, `quer`). Die Original-PDF wird dafür aufbewahrt.
- Gerät: Bildadressen `hub:/…` lädt das Gerät vom eigenen Hub, mit Hub-Kennung und nie mit dem OpenWebUI-Schlüssel. Die Seitenansicht im Reader zeigt ein Seitenbild bildschirmfüllend und lädt die nächste Seite vor. Antippen oder Wischen blättert, auch über Kapitelgrenzen. Der Lesestand wird je Seite gemerkt.
- Neue Abhängigkeit im Hub: pypdfium2 (PDFium) zum Rendern (siehe docs/lizenzen.md).

### Geändert
- Die Bildansicht kehrt zum Reader an dieselbe Stelle zurück, wenn sie von dort geöffnet wurde (vorher immer ins Gespräch).
- Wird die Darstellung eines Buchs im Hub umgestellt, lädt das Gerät das Kapitel beim nächsten Öffnen neu.
- `tools/bump_version.py` erlaubt, dass die Versionsnummer kürzer wird (0.18.17 → 0.19.0).

### Behoben
- Bilder im Reader (z. B. in langen Antworten) blieben bei „Bild lädt …“ stehen, weil fertig geladene Bilder nur im Gespräch nachgezeichnet wurden.

### Hinweis
- PDFs von vor 0.19 kennen nur den Text. Für Bilder und Seiten einmal neu hochladen; ID, Ordner und Lesestand bleiben.

## [0.18.17] – 2026-12-15

### Neu
- Hub → System zeigt die Update-Quelle („GitHub (Standard – OWUI_INK_UPDATE_REPO ist im Hub-Container nicht gesetzt)“ bzw. „Gitea · Adresse“).
- Ist der Hub neuer als die Quelle, meldet er „Neuer als die Update-Quelle“ statt „Aktuell“. Das passiert etwa, wenn Werkstatt-Übernahmen nur in Gitea landen und GitHub ohne Spiegel zurückbleibt.

### Geändert
- docs/gitea.md: Der Token für den Push-Spiegel braucht auch „Workflows: Read and write“.

## [0.18.16] – 2026-12-15

### Geändert
- Upload-Grenze für Bücher (EPUB/PDF) von 50 auf 500 MB erhöhen, mit Test

## [0.18.15] – 2026-12-15

### Neu
- Hub: Die Upload-Grenze für Bücher (EPUB/PDF) liegt jetzt bei 500 MB statt 50 MB.

### Behoben
- Werkstatt: Nach jedem Neustart scheiterte `quick-check.sh` beim Konfigurieren mit `configure_file: Operation not permitted`. Der Start hatte mit `chown -R` auch die Build-Ordner des Agenten dem Dienst übertragen, und CMake darf Rechte nur an eigenen Dateien setzen. `work/build` bleibt jetzt beim Agenten. Die Schrift-Einbettung (`components/ui`) schreibt ohne `configure_file`, nur bei geändertem Inhalt.
- `quick-check.sh` legt einen unbrauchbaren Build-Ordner (Kern und WASM) selbst einmal neu an, statt den Agenten suchen zu lassen.
- AGENTS.md: keine Build-Dateien im Repo ändern, um Umgebungsfehler zu umgehen. Ein solcher Fehler wird gemeldet, danach hört der Agent auf.

## [0.18.14] – 2026-12-15

### Neu
- Werkstatt meldet ihre Version (`/status`, Startzeile im Log). Der Hub zeigt sie in der Statusanzeige der Werkstatt-Seite an und warnt, wenn das Werkstatt-Image nicht zur Hub-Version passt. Dann im Werkstatt-Stack „Re-pull image“ ausführen, damit keine längst behobenen Fehler mehr auftreten.

## [0.18.13] – 2026-12-15

### Behoben
- Werkstatt: Die Vorschau wurde in einem Nachbarordner (`/hubdata/vorschau.neu`) zusammengebaut. Im Hub-Volume gehört dieser Elternordner root, daher scheiterte ein Auftrag nach bestandenen Prüfungen mit „Permission denied“. Der Zwischenstand liegt jetzt in `vorschau/.neu`. Ein Test prüft, dass außerhalb des Vorschau-Ordners nichts geschrieben wird.

## [0.18.12] – 2026-12-14

### Neu
- Werkstatt: Gegenprobe bei fehlgeschlagener Prüfung – dieselben Stufen laufen auf `main` ohne die Änderungen. Scheitern sie dort auch, endet der Auftrag als „Umgebungsfehler – liegt nicht am Auftrag“; der Agent wird nicht zum Nachbessern geschickt und sucht nicht mehr in Systemordnern. Der Hub erklärt das in einem eigenen Hinweis.

### Behoben
- Werkstatt-Image: Der Aufwärmschritt für den Emscripten-Cache (0.18.11) lief unter `sh` und fand `emcc` nicht; der Image-Bau brach ab. Läuft jetzt unter `bash`.

## [0.18.11] – 2026-12-14

### Behoben
- Werkstatt: Die Prüfung „wasm“ scheiterte im Container immer nach wenigen Sekunden – der Emscripten-Cache gehörte root, Dienst und Agent laufen als eigene Nutzer (`Permission denied` auf die Sperrdateien). Der Cache wird jetzt beim Bau des Images gefüllt und ist für die Gruppe `werk` beschreibbar.
- Werkstatt: Vollständige Prüfung (`check.sh`) nimmt LVGL ebenfalls aus dem Image, statt es bei jedem Lauf von GitHub zu laden.

### Neu
- `werkstatt/quick-check.sh wasm` baut das virtuelle Gerät wie die Prüfung. AGENTS.md: bei Umgebungsfehlern nicht in Systemordnern suchen, sondern melden.

## [0.18.10] – 2026-12-14

### Verbessert
- Hub: nutzt breite Bildschirme besser (Inhalt bis 1680 px statt 1120 px). Die Werkstatt nimmt die ganze Fensterbreite; Gespräch und Diff wachsen mit der Fensterhöhe, die Auftragsliste bleibt beim Scrollen stehen. Der Browser-Test prüft die Breite bei 1920 px.

## [0.18.9] – 2026-12-14

### Behoben
- Werkstatt: Das Sichern der Agentenarbeit scheiterte mit „git add -A: The following paths are ignored … build“, sobald ein `build/`-Ordner in der Arbeitskopie lag (seit `quick-check.sh` ihn anlegt). Jetzt `git add -A` ohne Pfadausschluss, `build/` bleibt per `.gitignore` draußen. Die Werkstatt-Tests legen dafür immer einen Build-Ordner an.
- Hub, Werkstatt: Lange Logzeilen (z. B. Fehlermeldungen in zugeklappten Schrittgruppen) machten die Seite breiter als das Fenster; Nachbesserungs-Blasen lagen dann rechts außerhalb. Die Spalten sind jetzt auf die Fensterbreite begrenzt; der Browser-Test prüft das mit einem solchen Verlauf.

## [0.18.8] – 2026-12-14

### Verbessert
- Werkstatt: Der Agent darf zusätzlich die reinen Lesebefehle `git branch --show-current`, `git rev-parse` und `git ls-files`. Auftrags- und Fortsetzungstext sagen, dass ein abgelehnter Befehl nicht umformuliert wiederholt wird; AGENTS.md listet die erlaubten Befehle. Ein Test hält die Freigaben eng.

## [0.18.7] – 2026-12-14

### Behoben
- Werkstatt: Der schnelle Kern-Build des Agenten lud LVGL beim ersten Lauf von GitHub und blieb daran hängen. LVGL liegt jetzt im Werkstatt-Image (`/opt/lvgl`, gleiche Version wie `firmware/cmake/lvgl.cmake`), `quick-check.sh` nutzt es. Neu: `werkstatt/quick-check.sh neu` setzt einen kaputten Build-Ordner neu auf; CMake-Fehler werden mit Hinweis ausgegeben.

## [0.18.6] – 2026-12-14

### Verbessert
- Werkstatt: `werkstatt/quick-check.sh hub` führt die Hub-Tests aus (`alle` = Kern und Hub). Bisher konnte der Agent bei Hub-Änderungen keine Tests starten, weil andere Testbefehle gesperrt sind. AGENTS.md und Auftragstext nennen das.

## [0.18.5] – 2026-12-14

### Neu
- Gitea-Workflow: optionale Actions-Variable `REGISTRY_HOST` (interne Adresse `IP:Port` von Gitea). Dann wird am Reverse Proxy vorbei gepusht – nötig, wenn der Proxy große Image-Schichten mit `413 Request Entity Too Large` abweist. Gezogen wird weiter über die öffentliche Adresse.

## [0.18.4] – 2026-12-14

### Verbessert
- Gitea-Workflow: Token wird vor der Registry-Anmeldung geprüft und die Fehlermeldung sagt, woran es liegt (ungültig, fehlende Paketrechte, falscher Benutzer). Leerzeichen und Zeilenumbrüche im Secret werden entfernt.

## [0.18.3] – 2026-12-14

### Behoben
- Gitea-Workflow: Aufräum-Schritt ruft kein `docker image prune` mehr auf (der Runner nutzt den Docker des Hosts; das räumte dort auch fremde, unbenannte Images ab) und meldet sich nur ab, wenn eine Registry feststeht.

## [0.18.2] – 2026-12-14

### Doku
- `docs/gitea.md`: Runner-Stack in Portainer genauer – Compose path `deploy/portainer/docker-compose.gitea-runner.yml` (nicht `docker-compose.yml`), Log-Prüfung, Docker-Socket.

## [0.18.1] – 2026-12-14

### Doku
- `docs/gitea.md`: Netzwerk-Secret für Claude passend zum Dialog beschrieben (Typ Bearer, Host, Header).

## [0.18.0] – 2026-12-14

### Hinzugefügt
- **Eigenes Gitea als führendes Repo** ([`docs/gitea.md`](docs/gitea.md)).
  - Gitea Actions (`.gitea/workflows/images.yml`): Jeder Push auf `main` baut Hub- und Werkstatt-Image in die
    Registry deines Gitea. Erst danach entsteht das Release `vX.Y.Z`, damit der Hub kein Update meldet, für das es
    noch kein Image gibt.
  - Runner-Stack für Portainer: `deploy/portainer/docker-compose.gitea-runner.yml`.
  - Stacks: Image-Quelle über `IMAGE_PREFIX` einstellbar (Standard weiter `ghcr.io/db9979`).
- **Update-Prüfung gegen GitHub oder Gitea:** `OWUI_INK_UPDATE_REPO` (Web-Adresse des Repos), bei privatem Repo
  `OWUI_INK_UPDATE_TOKEN(_FILE)`. Der Hub zeigt, welche Quelle er gefragt hat.

### Geändert
- Werkstatt: Änderungen an `.gitea/` gelten wie `.github/` als „Tests/Prüfungen geändert“.

## [0.17.0] – 2026-12-14

### Hinzugefügt
- **PDF-Bücher.** Der Hub wandelt PDF mit Textebene in Kapitel um: aus Lesezeichen, sonst aus großen Überschriften,
  sonst je bis zu 12 Seiten. Absätze und Überschriften erkennt er an Abstand und Schriftgröße, Silbentrennung am
  Zeilenende wird aufgehoben. Gescannte und passwortgeschützte PDFs werden mit klarer Meldung abgelehnt. Neue
  Abhängigkeit im Hub: pypdf (BSD-3-Clause).
- **Ordner für Bücher** (bis 4 Ebenen).
  - Hub: Brotkrumen-Navigation, Suche über alle Ordner, „Neuer Ordner“, Bücher per Ziehen oder „Verschieben“
    einsortieren, Ordner umbenennen oder auflösen. Hochladen landet im geöffneten Ordner.
  - Gerät: Die Bibliothek zeigt oben die Ordner (mit Zahl der Bücher), darunter die Bücher der Ebene; „Schließen“ geht
    eine Ebene zurück. Ältere Hubs ohne Ordner funktionieren weiter.
  - API: `folder` je Buch und `folders` in `GET /api/books`, `PATCH /api/books/{id}`, `POST /api/books/folders`,
    `POST /api/books/folders/move`, Header `X-Folder` beim Hochladen.

## [0.16.1] – 2026-12-14

### Geändert
- **Werkstatt im Hub übersichtlicher und interaktiver:**
  - Fortschrittsleiste: Auftrag → Agent → Prüfungen → Bereit → Übernommen.
  - Reiter „Gespräch“, „Änderungen“ und „Prüfungen“. Das Gespräch zeigt Auftrag und Nachbesserungen als
    Sprechblasen, die Schritte des Agenten gruppiert und aufklappbar, live mit dem letzten Schritt.
  - Antwortfeld mit Schnellbausteinen (z. B. „mach weiter“) direkt unter dem Gespräch statt Dialog.
  - Änderungen: Datei anklicken springt in den Diff, der Diff lädt von selbst.

### Behoben
- Werkstatt: „Nachbessern“ nach einem Neustart des Containers (z. B. nach einem Update) scheiterte mit
  „404 Not Found“, weil opencode die alte Sitzung nicht mehr kennt. Jetzt startet eine neue Sitzung mit dem
  ursprünglichen Auftrag und dem Hinweis, den Stand aus dem Git-Zweig zu lesen.
- Hub: lange Fehlermeldungen liefen aus der Auftragsliste heraus.
## [0.16.0] – 2026-12-14

### Geändert
- **Neue Hub-Oberfläche** im E-Ink-Stil: Papierweiß, Schwarz, feine Linien, Schrift Inter.
  - Seitenleiste mit den Bereichen Übersicht, Gerät, Inhalte, Werkstatt, Einrichtung und System; am Handy eine
    Leiste unten. Adressen wie `#geraet/schnellstart` funktionieren als Lesezeichen und mit „Zurück“.
  - **Übersicht** mit Statuskacheln für Gerät, OpenWebUI, Hub-Version, Werkstatt und Bücher.
  - Einstellungen mit Schaltern und einer Speicherleiste, die erst bei Änderungen aktiv wird; Schnellstart-Kacheln
    als Karten mit Reihenfolge; Bücher per Drag & Drop; QR-Code zur Foto-Seite.
  - Werkstatt zweispaltig: Aufträge links, rechts Status, Prüfstufen, Live-Verlauf und eingefärbter Diff.
  - Eigene Dialoge und Meldungen statt Browser-Pop-ups.
- **Virtuelles Gerät** und **Foto-Seite** im selben Stil. Unter `/vorschau/` zeigt das Gerät ein Abzeichen
  „Vorschau (Werkstatt)“; „Netz“ und „Fehler durchspielen“ sind standardmäßig eingeklappt.
- Platzhalter-Karten (Web-Flasher, Update-Manifest) entfernt; das Manifest steht als Link unter System.

### Behoben
- Hub: Meldungen der Werkstatt landeten wegen einer doppelten Element-ID bei „Eigene Wörter“.
- Werkstatt: Speicherten zwei Abläufe gleichzeitig die Auftragsliste, konnte das Speichern mit
  „No such file or directory“ scheitern.

### Tests
- Neuer Browser-Test `hub/tests/ui.cjs` (Navigation, Einstellungen, Kacheln, Bücher, Kopplung, Werkstatt,
  Handy-Ansicht, keine doppelten IDs, keine Konsolenfehler), läuft in der CI.

## [0.15.1] – 2026-12-14

### Behoben
- **Werkstatt: Zeitlimit.** Nach 30 min hält der Dienst den Agenten jetzt wirklich an. Bisher arbeitete er im
  Hintergrund weiter und konnte den nächsten Auftrag stören. Bisherige Änderungen bleiben als Zwischenstand
  erhalten; „Nachbessern“ (z. B. „mach weiter“) setzt in derselben Sitzung fort. Alle 10 min steht ein
  Lebenszeichen im Verlauf.
- Werkstatt: `git log/diff/status` scheiterte beim Agenten, weil die Arbeitskopie einem anderen Nutzer gehört
  (`safe.directory`).

### Sicherheit
- opencode liest keine Konfiguration mehr aus der Arbeitskopie. Bisher hätte der Agent per `opencode.json`
  oder `.opencode/` seine eigenen Rechte erweitern können. Keine Abrufe bei opencode-Servern mehr
  (Modellkatalog, Updates, Plugins).
- Shell-Freigabe `find` entfernt: Mit `-exec` hätte sie beliebige Befehle zugelassen.

### Geändert
- Agent: höchstens 100 Schritte je Lauf, danach Zusammenfassung.
- `AGENTS.md`: Arbeitsweise und eine Karte „wo steht was“, damit lokale Modelle nicht lange suchen. Die Karte
  vermerkt auch, dass das echte Gerät noch keine Uhrzeitquelle hat.

## [0.15.0] – 2026-12-13

### Hinzugefügt
- **Werkstatt: OWUI Ink vom Gerät aus weiterentwickeln** – ohne externe KI ([`docs/werkstatt.md`](docs/werkstatt.md)).
  - **Container `owui-ink-werkstatt`** mit dem Coding-Agenten opencode, der dein eigenes Modell über OpenWebUI
    nutzt, sowie ESP-IDF, Emscripten und Playwright für die Prüfungen. Veröffentlicht für amd64 und arm64.
  - **Werkstatt-Dienst:** Aufträge in der Warteschlange; je Auftrag ein Zweig auf deinem Gitea. Live-Statuszeilen
    zeigen, was der Agent liest, ändert und ausführt. Die Prüfungen sind Host-Tests, Hub-Tests, Simulator, WASM, E2E
    und IDF-Build; das Prüfskript kommt immer vom Stand `main`. Schlägt eine Prüfung fehl, bessert der Agent einmal
    automatisch nach. Ändert ein Auftrag Tests, erscheint ein Hinweis.
  - **Sofort im virtuellen Gerät:** Bestandene Aufträge erscheinen im Hub unter `/vorschau/`; `/device/` bleibt
    stabil.
  - **Übernehmen:** Rebase, neue Version, erneute Prüfung, Merge und Push. Danach wird die Firmware signiert und
    als OTA-Update bereitgestellt. Dazu kommen Nachbessern, Verwerfen, Abbrechen und Zurücknehmen (`git revert` als
    neuer, geprüfter Auftrag).
  - **Bildschirm „Werkstatt“ am Gerät** (*Einstellungen → Werkstatt*, nur wenn der Hub sie meldet): Aufträge
    tippen oder diktieren, live mitlesen, QR-Code zur Vorschau, Übernehmen mit zweitem Tippen.
  - **Hub-Karte „Werkstatt“** mit Live-Verlauf und ganzem Diff. Der Hub reicht `/api/werkstatt/*` zur
    Werkstatt durch.
  - **Sicherheit:** Der Agent läuft als eigener Nutzer ohne Schlüssel, ohne Push, ohne Netz-Werkzeuge und mit
    eng begrenzter Shell. Gitea-Token und OTA-Schlüssel kennt nur der Dienst.
- `tools/bump_version.py` setzt die Version an allen Stellen und bricht ab, wenn dabei eine Datei leer würde.
  `tools/addstr.py` fügt UI-Texte (DE/EN) ein.
- `AGENTS.md`: Projektregeln für Coding-Agenten.

## [0.14.2] – 2026-12-13

### Geändert
- Hub-Messungen (Testfrage, Geschwindigkeit) erkennen, wenn ein Assistent ein Werkzeug aufruft: Das führt OpenWebUI
  nur im Chat-Ablauf aus (wie am Gerät), die Messung zeigt es als Hinweis statt als leere Antwort.
- Doku: welche Werkzeuge das Gerät nutzt (am Assistenten eingetragen) und welche nicht.

## [0.14.1] – 2026-12-13

### Hinzugefügt
- **Standard-Assistent im Hub** (*Gerät einstellen*): Auswahl aus den Modellen der OpenWebUI; gilt sofort, wenn kein
  Gespräch läuft, sonst ab dem nächsten neuen Chat. Der Gerätebericht zeigt den gewählten Assistenten.

### Behoben
- Der am Gerät gewählte Assistent wurde zwar gespeichert, nach einem Neustart aber nicht wieder geladen; es galt
  wieder der erste Assistent der Liste.

## [0.14.0] – 2026-12-13

### Hinzugefügt
- **Relay über den Hub** (`GET /api/device/live`): Der Hub liest einen laufenden OpenWebUI-Lauf alle 0,15 s aus
  der Nähe mit und schickt dem Gerät nur die laufende Nachricht als SSE, bis die Antwortvorschläge da sind. Das Gerät
  spart die Abfrage des ganzen Chats alle 0,4 s. Abbruch, alter Hub (404) oder zu große Nachrichten (Bilder) →
  das Gerät fragt nahtlos selbst ab. Der Chat bleibt im Konto des Geräteschlüssels.
- **Geschwindigkeit vergleichen** im Hub und als `python -m app.selftest URL --speed=a,b`: Zeit bis zum ersten Wort
  und bis zur fertigen Antwort für bis zu 4 Modelle.
- **Früher Ton:** Ein langer erster Satz wird schon am ersten Komma bzw. Gedankenstrich (ab 40 Zeichen) vorgelesen.
- Doku: „Schnelle Antworten“ in `bedienung.md` (eigener Assistent fürs Gerät, Aufgabenmodell, was das Gerät tut).

### Geändert
- **Firmware-HTTP:** Verbindungen werden wiederverwendet (Vorrat je Host, Keep-Alive), TLS-Session-Tickets
  beschleunigen den Wiederaufbau, beim Drücken der Sprechtaste und beim Öffnen der Tastatur wird die Verbindung
  vorab aufgebaut (`Http::Warm`). TLS-Puffer liegen im PSRAM.

## [0.13.0] – 2026-12-13

### Hinzugefügt
- **Ersteinrichtung am Gerät:** eigenes WLAN „OWUI-Ink-XXXX“ mit QR-Code, Einrichtungsseite am Handy (DE/EN,
  WLAN-Liste, zwei Wege: *Mit Hub koppeln* per sechsstelligem Code oder *Selbst eintragen*). Das Gerät prüft
  WLAN, Adresse und API-Schlüssel und meldet Fehler am betroffenen Feld. Adressen werden ergänzt (Heimnetz `http://`,
  sonst `https://`). Bis zu 5 WLANs werden gespeichert. *Einstellungen → Einrichtung* zeigt die Adressen und kann die
  Verbindung zurücksetzen (`core/provisioning.cc`, `setup_page.cc`).
- **Hub: Gerät koppeln:** Code erzeugen (10 Minuten gültig, nur einmal nutzbar, nach 5 Fehlversuchen gesperrt), das
  Gerät erhält Adressen, Schlüssel und einen eigenen Hub-Zugang. Gekoppelte Geräte werden angezeigt und lassen sich
  entfernen. Optional `OWUI_INK_DEVICE_API_KEY` als eigener Geräteschlüssel.
- **Hub: Verbindung prüfen** (`hub/app/selftest.py`, auch als `python -m app.selftest`): Version, Schlüssel,
  Modelle und Assistenten, Bilder, Spracherkennung, Vorlesen, Chats, Notizen, optional eine Testfrage.
- **Bluetooth-Tastatur (Bedienlogik):** HID-Berichte mit deutscher und US-Belegung, AltGr, Umlauten und Medientasten;
  Tippen, Senden, Zurück und Blättern auf allen Bildschirmen. Der BLE-Treiber folgt mit der Hardware.
- **Freihand fragen:** Aufnahme bis zur Sprechpause (Grundlage für das Aktivierungswort), heute über Play/Pause.
- **Firmware-Grundlagen für das Gerät:** WLAN mit Wiederverbindung, Einrichtungs-WLAN mit DNS-Umleitung,
  HTTPS-Client mit Streaming, Speicher in eigener NVS-Partition, Uhrzeit per SNTP.
- **Board-Schicht Metalio E-Ink4 Plus** aus dem Herstellerskelett (MIT): EPDiy-Display, Touch, Tasten, Akku,
  Standby und Ausschalten mit eigenen Bildern; LVGL zeichnet jetzt auf das Panel. Inbetriebnahme und offene Punkte
  stehen in `docs/hardware.md`.
- Mock-OpenWebUI prüft auf Wunsch den API-Schlüssel (`--key`).
- Tests: Einrichtung, Kopplung und Tastatur im Kern; Kopplung und Selbsttest im Hub; Simulator-Szenen 85–90.

### Geändert
- Partitionstabelle: eigene Datenpartition `appdata` (256 KB) für Einstellungen, Assets-Partition kleiner.
- PSRAM- und Flash-Einstellungen wie im Herstellerskelett (Octal 200 MHz, DIO 80 MHz, Konsole über USB).
- `docs/api-compat.md`: Praxistest gegen die echte Instanz (OpenWebUI 0.14.0).

## [0.12.0] – 2026-12-13

### Hinzugefügt
- **Lesemodus** für lange Antworten: „Lesen ›“ unter der Antwort, nur Text über die ganze Seite, blättern mit Tasten,
  Wischen oder Antippen der Ränder; Mitte antippen zeigt Schrift A−/A+, „Vorlesen ab hier“ und Schließen. Lesezeichen
  je Antwort („Weiter auf Seite 7“).
- **Notizen** aus OpenWebUI (`/api/v1/notes`): Liste mit angepinnten zuerst, Suche, lesen, schreiben, bearbeiten,
  anpinnen, löschen, „Mit Assistent besprechen“. **„Notiz: …“** gesprochen oder getippt speichert direkt. Ohne Netz
  wartet die Notiz im Gerät und wird beim Verbinden übertragen.
- **Bücher (EPUB):** Upload im Hub, Umwandlung in Kapitel (`hub/app/epub.py`, nur Standardbibliothek, Schutz vor
  Zip-Bomben und XML-Entitäten), Bücherliste mit Lesestand und Inhaltsverzeichnis am Gerät, Kapitelwechsel beim
  Blättern, Vorlesen.
- **Fragen zu Fotos:** Foto am Handy über die Hub-Seite `photo.html`; der Hub verkleinert es (1024 px, ohne EXIF), das
  Gerät zeigt eine Vorschau und schickt es mit der nächsten Frage (`image_url` + `files` wie die Weboberfläche).
  Modelle ohne Bildverständnis (`capabilities.vision`) werden erkannt.
- Hub-Proxy gibt die Notiz-Endpunkte frei; Mock-OpenWebUI kennt Notizen und meldet, ob ein Bild mitkam.
- Tests: Notizen, Foto und Bücher im Kern, Simulator-Szenen 67–84, EPUB-Unit-Tests im Hub, E2E im Browser.
- `docs/ideen.md`: E-Book-Recherche mit Vorlagen (u. a. CrossPoint Reader, der den Metalio E-Ink 4 schon unterstützt).

### Geändert
- README auf den aktuellen Stand gebracht (Status, Funktionen, Fahrplan).

## [0.11.0] – 2026-12-13

### Hinzugefügt
- **Nächstes Wort vorhersagen:** Nach einem Leerzeichen schlägt die Tastatur das nächste Wort vor (gelernte Wortfolgen,
  eingebaute Folgen wie „wird das“ → „Wetter“, dann häufige eigene Wörter). Wortfolgen werden unter `vocab2` gespeichert.
- **Tippfehler korrigieren:** Ähnliche Wörter (vertauschte, fehlende, falsche Buchstaben) erscheinen, wenn kein
  Wortanfang passt.
- **Hub: Gerät einstellen** – Licht, Lichtfarbe, Lautstärke, Schrift, Licht-aus- und Standby-Zeit, Licht im Dock aus
  der Ferne setzen; das Gerät meldet seinen Stand und seine Firmware-Version.
- **Hub: Eigene Wörter** ansehen, durchsuchen und löschen (einzeln oder alle).
- **Chats durchsuchen, anpinnen und löschen:** Suche in Titel und Inhalt, angepinnte Chats oben, Aktionen „…“ je Chat
  mit Bestätigung beim Löschen.
- **Diktieren auf der Tastatur:** Taste „Diktieren“ bzw. BOOT halten schreibt ins Textfeld statt zu senden.
- **Live-Status:** Statusmeldungen aus OpenWebUI (Websuche, Wissen, Werkzeuge) erscheinen während der Antwort;
  bekannte englische Meldungen werden übersetzt.
- **Signierte Firmware-Updates mit Rückfall:** Ed25519-Signatur über Version, Größe und SHA-256; das Gerät prüft vor
  und nach dem Download und fällt automatisch auf die alte Firmware zurück, wenn die neue nicht gesund startet
  (siehe `docs/updates.md`).
- `docs/ideen.md`: Aktivierungswort, Bluetooth-Tastatur, Lesemodus, Notizen und Fragen zu Fotos ausgearbeitet.

### Geändert
- Englische Oberfläche durchgesehen: natürlichere Texte, einheitlich amerikanisches Englisch, „Wi-Fi“ in der
  Statusleiste.
- Hub-Proxy: erlaubt zusätzlich die Chat-Suche, Anpinnen und – nur für einzelne Chats – Löschen.

## [0.10.1] – 2026-12-13

### Geändert
- Wortvorschläge sitzen jetzt direkt auf der Tastatur (eine Leiste über die volle Breite mit Tastatur-Hintergrund);
  das Textfeld ist dadurch größer.

### Behoben
- Bei englisch gespeicherter Gerätesprache kamen für deutsche Wörter kaum Vorschläge: Die zweite Sprache füllt jetzt auf.

## [0.10.0] – 2026-12-13

### Hinzugefügt
- **Wortvorschläge über der Bildschirmtastatur:** bis zu drei passende Wörter zum angefangenen Wort. Antippen ersetzt
  das Wort. Eingebaute Wortlisten (Deutsch, Englisch) und ein auf dem Gerät gelernter eigener Wortschatz (bis 300
  Wörter, Schlüssel `vocab`). Umlaute ohne Punkte, Großschreibung am Satzanfang. Bei leerem Feld stehen weiter die
  Antwortvorschläge.
- **Quellen-Seite:** Die Kurzliste unter einer Antwort ist antippbar („Alle N ›“) und zeigt alle Quellen mit Titel,
  Website und vollständiger Adresse, blätterbar; HOME führt an dieselbe Stelle im Gespräch zurück.
- Virtuelles Gerät: Zustand enthält `suggestions` und `kb_text`; Testfunktionen `chooseWord` und `openSources`.
- `tools/wordlists/`: Quelle und Generator der Wortlisten.

### Behoben
- Eine neu gestartete Oberfläche zählte die Leerlaufzeit ab Uhrzeit 0 und konnte deshalb sofort in den Standby gehen.
- Kurzliste der Quellen: lange Einträge werden mit „…“ gekürzt statt mitten im Wort umbrochen.

## [0.9.0] – 2026-12-13

### Hinzugefügt
- **Einstellungen am Gerät** (blätterbar): Beleuchtung, Lichtfarbe, Licht-aus-Zeit, Licht im Dock, drei
  Schriftgrößen, Lautstärke, Vorlesen, Sprache, Assistent, Websuche, Netzwerk, Datensparmodus, Standby-Zeit,
  Tastenbelegung, Einrichtung, Version, Neu starten und Ausschalten. Gespeichert auf dem Gerät.
- **Schnelleinstellungen** (HOME halten oder Uhrzeit/Akku antippen): Licht, Lautstärke, Vorlesen, Websuche.
- **Alle Hardwaretasten belegt:** + / − Lautstärke (halten: Licht), POWER Standby (2 s halten: Ausschalten-Menü),
  HOME halten = Schnelleinstellungen, ‹ › halten = Anfang/Ende, BOOT im Meeting = Pause/Weiter. Übersicht in
  `docs/bedienung.md` und am Gerät unter *Einstellungen → Tastenbelegung*.
- **Frontlight-Steuerung:** Licht geht im Akkubetrieb nach der eingestellten Zeit aus und bei jeder Bedienung wieder
  an; angedockt bleibt es an. **Standby** nach einstellbarer Zeit mit stromlos stehendem Uhr-Bild.
- Plattform-Schnittstelle für Lautstärke, Frontlight (Helligkeit + Farbe), Standby, Ausschalten und Neustart.
- Virtuelles Gerät: Seitentasten funktionieren (auch mit Halten), Lichtsimulation mit Farbe, Lautstärke wirkt auf
  die Sprachausgabe, Standby/Aus-Anzeige, Tastenkürzel `+` `−` `P`, Messwerte „Licht“ und „Lautstärke“.

### Verbessert (GUI-Review aus Handheld-, iOS- und Frontend-Sicht)
- Fingerziele: Knöpfe unter 80 px Höhe bekommen einen erweiterten Klickbereich (≈ 7 mm).
- Kontrast: Grau für Nebentexte von #7A7A7A auf #5C5C5C (E-Ink zeigt helles Grau sehr blass).
- Deutsche Komposita werden nicht mehr mitten im Wort umbrochen („Schnellei-nstellungen“): Zwangsumbruch erst ab
  28 Zeichen.
- Blättern bricht an Zeilen um statt durch sie hindurch (Listen, Einstellungen).
- Schalter, Segmente und Stufenregler im iOS-Stil, alle mindestens 72 px hoch.

### Behoben
- Virtuelles Gerät: Die Tasten ‹ und › waren vertauscht.
- Sprache: Seite und Firmware speicherten die Sprache unterschiedlich unter demselben Schlüssel.

## [0.8.2] – 2026-12-13

### Behoben
- **WebP-Bilder** (z. B. Kiwix/Wikipedia-Galerien von `kiwix_suchen`) zeigten „Bildformat wird nicht unterstützt“.
  Das Gerät dekodiert WebP jetzt selbst (libwebp-Decoder, verlustbehaftet, verlustfrei und mit Transparenz),
  große Bilder werden schon beim Dekodieren verkleinert. Animierte WebP bleiben außen vor.
- Platzhalter in der Galerie: Die Bildunterschrift steht unter der Kachel und überdeckt den Hinweis nicht mehr;
  lange Titel werden nach zwei Zeilen gekürzt.
- Im CHANGELOG fehlten die Überschriften von 0.6.1, 0.7.0 und 0.8.0.

### Verbessert
- **Spracherkennung:** Das Gerät schickt die Sprache (`language=de` bzw. `en`) mit; Whisper muss sie bei kurzen
  Sätzen nicht mehr raten (und übersetzt nicht mehr versehentlich). Gilt auch für die Meeting-Aufnahme.
- Nach dem Loslassen der Sprechtaste läuft die Aufnahme 0,3 s nach, damit die letzte Silbe nicht abgeschnitten
  wird; erneutes Drücken in dieser Zeit nimmt einfach weiter auf.
- Virtuelles Gerät: 0,35 s Vorlauf vor dem Drücken (Wortanfang) und sauberes Herunterrechnen von 48/44,1 kHz auf
  16 kHz mit Tiefpass statt einfachem Auslassen von Abtastwerten (das erzeugte Rückfaltungs-Rauschen).

## [0.8.1] – 2026-12-13

### Behoben
- **Bildergalerien von Werkzeugen fehlten** (z. B. `kiwix_suchen`): Werkzeuge, die HTML zurückgeben, landen in
  OpenWebUI als Einbettung (`embeds`) an der Nachricht bzw. am Werkzeugergebnis, nicht im Antworttext. Das Gerät
  zieht jetzt die `<img>`-Bilder samt Bildunterschrift heraus und zeigt sie wie OpenWebUI über der Antwort,
  zwei Spalten, antippbar fürs Vollbild. Eingebettete `data:`-Bilder werden sofort dekodiert (kein Netz nötig),
  winzige Bilder (Zählpixel, Symbole) ausgelassen. Gilt auch für alte Chats aus dem Verlauf.
- Größere Chats (mehrere Galerien) werden bis 16 MB gelesen statt bis 4 MB.

## [0.8.0] – 2026-12-13

### Hinzugefügt
- **Meeting-Aufnahme:** neue Kachel „Meeting“ im Schnellstart. Das Gerät nimmt in 30-Sekunden-Abschnitten auf;
  jeder Abschnitt wird sofort über die Spracherkennung deiner OpenWebUI transkribiert, das Protokoll wächst live
  mit Zeitmarken mit. Pause/Weiter und Beenden; Laufzeit und Fortschritt („3 Abschnitte übertragen · 1 wartet“).
- **Ohne Netz:** Die Aufnahme läuft weiter, die Abschnitte warten und werden nachgereicht, sobald wieder Netz da ist
  (bei kurzen Fehlern der Instanz alle 5 s neu). Wird der Zwischenspeicher voll (≈ 12 Minuten Audio), hält die
  Aufnahme an, statt etwas zu verlieren.
- **Zusammenfassen:** Nach dem Beenden schickt „Zusammenfassen“ das Transkript an den gewählten Assistenten
  (neuer Chat): Thema, wichtigste Punkte, Entscheidungen, Aufgaben mit Verantwortlichen. Im Gespräch steht nur
  „Meeting <Datum> · <Dauer> – Zusammenfassung“; das volle Transkript liegt im Chat in OpenWebUI.

## [0.7.0] – 2026-12-13

### Hinzugefügt
- **Bilder in Antworten:** Markdown-Bilder, eingebettete `data:`-Bilder und von OpenWebUI erzeugte Bilder
  (`files`) erscheinen direkt in der Antwort, verkleinert auf Displaybreite und auf 16 Graustufen gedithert
  (JPEG, PNG, GIF, BMP). Solange ein Bild lädt, steht ein Platzhalter mit Alternativtext da.
- **Vollbild:** Bild antippen zeigt es bildschirmfüllend; erneutes Tippen führt zurück auf dieselbe Seite.
- **Datensparmodus:** Bilder laden erst auf Tippen, dann aber in voller Größe.
- **Hub holt Bilder fremder Seiten** (`/api/device/image`): lädt sie serverseitig, wandelt auch WebP, AVIF,
  animierte GIFs usw. in Graustufen-PNG um und verkleinert sie. Nur öffentliche Adressen (kein Zugriff ins
  Heimnetz), höchstens 8 MB, Weiterleitungen werden einzeln geprüft. Der API-Schlüssel geht nie an fremde Hosts.
- Mock-Server liefert ein Testbild (Temperaturkurve).

## [0.6.1] – 2026-12-13

### Hinzugefügt
- **Vorlesen am Gerät an/aus:** Lautsprecher-Symbol in der Statusleiste (neben der Uhrzeit). Antippen schaltet um,
  durchgestrichen = aus. Beim Ausschalten endet eine laufende Sprachausgabe sofort, auch wenn die Antwort noch
  geschrieben wird; der Text läuft weiter. Die Einstellung bleibt gespeichert, das Häkchen im virtuellen Gerät folgt.

## [0.6.0] – 2026-12-13

### Geändert
- **Nativer OpenWebUI-Ablauf (wie die Weboberfläche):** Das Gerät startet die Antwort als Lauf in OpenWebUI
  (`chat_id`/`parent_id`/`session_id`, `user_message`) und liest den Chat live mit (`GET /api/v1/chats/{id}`, alle
  400 ms, im Datensparmodus 1 s). Damit führt OpenWebUI alles so aus, wie es am Modell eingestellt ist:
  natives Function Calling, MCP-Server (z. B. Home Assistant), eigene Tools, Filter, Wissen, eingebaute Werkzeuge
  und Standard-Features (`defaultFeatureIds`). Den Chat speichert OpenWebUI selbst, inklusive Titel und
  Antwortvorschlägen.
- Statuszeile zeigt das laufende Werkzeug mit Namen („Nutzt Werkzeug: wetter“).
- Stopp bricht den Lauf auch auf dem Server ab (`POST /api/v1/chats/{id}/runs/cancel`); der bisherige Text bleibt.
- In OpenWebUI versteckte Modelle (`meta.hidden`) erscheinen nicht mehr in der Assistentenliste.
- Ältere Instanzen, die direkt streamen, laufen automatisch weiter wie bisher (Gerät speichert selbst).

### Behoben
- Assistenten mit nativem Function Calling (z. B. „Agent“) blieben bei „Denkt nach …“ stehen, weil das Werkzeug nie
  lief und das Modell den Aufruf nur als Text schrieb.

### Hub / Mock
- Proxy erlaubt `v1/chats/{id}/runs/cancel`.
- Mock-Server spielt den nativen Ablauf nach (Lauf im Hintergrund, Werkzeugaufruf, Quellen, Vorschläge, Abbruch).

## [0.5.1] – 2026-12-13

### Behoben
- Werkzeugaufrufe in weiteren Schreibweisen (`<tool><tool_name>…</tool>`, `<function_calls>`, `<tool_use>` u. a.)
  erscheinen nicht mehr als Rohtext und werden nicht vorgelesen.

## [0.5.0] – 2026-12-13

### Hinzugefügt
- **Schnellstart-Kacheln:** Im leeren Gespräch stehen Kacheln in zwei Spalten, ein Tipp stellt die Frage.
  Vorgaben: Nachrichten, Wetter heute (beide mit Websuche), Übersetzen, Einfach erklärt (beide „erst bearbeiten“:
  der Text öffnet sich in der Tastatur). Dazu eine dunkle Kachel „Chats“.
- **Kacheln im Hub pflegen:** Auf der Hub-Startseite „Schnellstart am Gerät“ mit bis zu 8 Kacheln (Name, Frage,
  Websuche, erst bearbeiten, Reihenfolge, Vorgaben wiederherstellen). Gespeichert im Volume `/data`,
  API `GET/PUT /api/device/quick`. Das virtuelle Gerät übernimmt sie beim Öffnen und wenn der Tab wieder sichtbar wird.

## [0.4.0] – 2026-12-13

### Hinzugefügt
- **Verlauf:** neuer Bildschirm „Chats“ (Taste unten rechts) mit den Chats aus OpenWebUI, Datum als „Heute, 13:29“ /
  „Gestern“ / Datum, „Weitere laden“. Antippen öffnet den Chat; die nächste Frage wird im selben Chat weitergeführt
  und ist danach auch in der OpenWebUI-Weboberfläche zu sehen.
- **Werkzeuge und Wissen der Assistenten:** Das Gerät schickt die Werkzeuge des gewählten Assistenten mit und nutzt
  den Aufrufweg, über den OpenWebUI sie für API-Clients selbst ausführt. Während ein Werkzeug läuft, steht unten
  „Nutzt Werkzeug …“.
- **Tastatur:** Enter-Taste ⏎ zum Senden. Im virtuellen Gerät tippt die echte PC-Tastatur mit (Enter sendet, Rücktaste löscht).
- **Schnellstart** im leeren Gespräch: „Nachrichten“ (die wichtigsten Meldungen des Tages, immer mit Websuche) und „Chats“.

### Behoben
- Rohtext wie `<tool_call> <function=…>` oder Denkprozess-Blöcke (`<think>`) erschien in der Antwort und wurde
  vorgelesen. Solche Blöcke werden jetzt beim Streamen ausgeblendet, auch wenn sie über mehrere Teilstücke verteilt ankommen.
- Kam die Speicher-Antwort von OpenWebUI erst nach „Neuer Chat“ an, landete die nächste Frage im alten Chat.

## [0.3.1] – 2026-12-13

### Behoben
- Virtuelles Gerät: Gehäuse war in Safari viel breiter als das Display (Breite des Displays wird jetzt fest berechnet);
  Gerät etwas kleiner, damit die Sprechtaste ohne Scrollen sichtbar bleibt.

## [0.3.0] – 2026-12-13

### Hinzugefügt
- **Virtuelles Gerät im Hub** (`/device/`): die echte Firmware-Logik (Kern + Oberfläche) als WebAssembly im Browser.
  Sprechen über das Browser-Mikrofon (Taste halten oder Leertaste), Antworten vorlesen, Bildschirmtastatur per
  Maus/Touch, Tasten HOME/PREV/NEXT, E-Ink-Darstellung mit 16 Graustufen und Blinken beim Vollrefresh.
- Szenario-Regler: Sprache, Akku, Docking, WLAN/WLAN gestört/4G, Datensparmodus, zusätzliche Latenz,
  Fehlerfälle (Instanz nicht erreichbar, Schlüssel ungültig, keine OpenWebUI, STT/TTS fehlt), Einrichtung zeigen.
- Messwerte: Zustand, Latenz bis Transkript / erstes Token / erste Sprachausgabe, 4G-Datenverbrauch, Refreshes.
- Hub-Proxy `/api/device/owui/…`: setzt den API-Schlüssel serverseitig ein, streamt Antworten ohne Puffer durch und
  lässt nur die Endpunkte durch, die das Gerät braucht. Warnung im Gerät, wenn der Hub kein Passwort hat.
- Mock-OpenWebUI spielt jetzt auch die OpenWebUI-Endpunkte des Geräts nach (Modelle, Quellen, Verlauf, Vorschläge, TTS als Ton).
- CI: End-to-End-Test des virtuellen Geräts mit Playwright und Fake-Mikrofon, Screenshots als Artefakt „virtuelles-geraet“.
- Anleitung: Reverse-Proxy-Einstellungen (Nginx Proxy Manager) und virtuelles Gerät in `docs/portainer.md`.

### Behoben
- Eine neue Frage stand nicht oben auf einer frischen Seite, wenn die vorige Antwort kurz war – die Ansicht blieb auf
  der alten Seite und die neue Antwort war nicht zu sehen. Die Seite bleibt jetzt an der Frage, bis man selbst blättert.

## [0.2.0] – 2026-12-13

### Hinzugefügt
- Kern: Platform-Interface (`platform.h`) – Http mit Streaming, Audio ein/aus, Speicher, System.
  Gerät, virtuelles Gerät im Hub und Tests liefern je eine Umsetzung.
- Kern: `AppController` – kompletter Gesprächsablauf ohne Bildschirm: Text oder Sprache senden, Stream,
  satzweise Vorlesen (höchstens 2 TTS-Anfragen gleichzeitig), Unterbrechen per Taste, Verlauf in OpenWebUI
  speichern, Antwortvorschläge, Assistentenwahl, WLAN/4G mit zweiter URL, Datensparmodus, Datenzähler,
  Fehler mit Lösungshinweis (Schlüssel ungültig, Instanz nicht erreichbar, keine OpenWebUI, STT/TTS fehlt).
- Kern: Markdown in Blöcke zerlegen (`markdown_blocks`, auch während des Streamens) und E-Ink-Refresh-Planer
  (`eink_refresh`: schnell / Qualität / voll, Bereiche zusammenfassen, Vollrefresh gegen Geisterbilder).
- Oberfläche (`firmware/components/ui`, LVGL 9.5, Look „Papier Klassisch“, Inter): Gespräch mit Seiten,
  Hört-zu-Anzeige, Quellen und Vorschläge, Bildschirmtastatur QWERTZ/QWERTY mit Umlauten und Zahlenebene,
  Assistenten, Netzwerk (WLAN/4G, Datensparen, Verbrauch), Dock mit großer Uhr, Einrichtung mit QR-Code,
  Fehlerhinweise. Deutsch und Englisch.
- PC-Simulator `host/sim/owui_sim`: rendert 18 Bildschirme als PNG (16 Graustufen) und prüft eine
  Touch-Eingabe; CI lädt die Bilder als Artefakt „bildschirme“ hoch.
- Firmware startet Kern und Oberfläche (Platzhalter für Display, Netz und Audio bis zum Hardware-Start).

### Behoben
- Formatierung der Chat-IDs auf dem ESP32 (`uint32_t` ist dort `long`).
- Absturz, wenn ein Klick den Bildschirm neu aufbaut (Handler wurde während des Aufrufs freigegeben;
  vom AddressSanitizer im Simulator gefunden).

## [0.1.2] – 2026-12-13

### Geändert
- Hub-Update-Button nutzt jetzt die Portainer-API mit Zugriffstoken (`PORTAINER_URL`, `PORTAINER_API_TOKEN`).
  Funktioniert mit Portainer CE und mit Web-Editor- wie Git-Stacks; der Stack-Webhook (Business Edition)
  bleibt als Alternative.

### Hinzugefügt
- Kern: OpenWebUI-Protokoll (`owui_protocol`) für den Schnell-Pfad – Chat-Anfrage (Websuche mit Quellen,
  sprachoptimierter Systemhinweis), Stream-Dekoder (Text, Quellen, Ende, Fehler), Modell-/Assistentenliste mit
  TTS-Stimme, Transkription, Antwortvorschläge, Speichern des Verlaufs in OpenWebUI (gegen 0.14.0 geprüft:
  Chat erscheint in der Weboberfläche).
- Kern: Netzregeln (`net_policy`) – WLAN/4G-Auswahl mit Failover, zweite Instanz-URL für unterwegs,
  Datensparmodus, monatlicher 4G-Datenzähler mit Warnungen.
- cJSON 1.7.18 als mitgelieferte Abhängigkeit.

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
