# Installation mit Portainer

Der **OWUI Ink Hub** läuft als ein Container, am besten auf demselben Server wie OpenWebUI.
Das Gerät funktioniert auch ohne Hub. Der Hub bringt aber das virtuelle Gerät im Browser,
den Web-Flasher mit Backup, Updates und den schnelleren Relay-Modus.

## Variante A: Stack aus dem Git-Repository (empfohlen, einfache Updates)

1. Portainer → **Stacks** → **Add stack**
2. **Name:** `owui-ink`
3. **Build method:** *Repository*
   | Feld | Wert |
   |---|---|
   | Repository URL | `https://github.com/db9979/owui-ink` |
   | Repository reference | `refs/heads/main` |
   | Compose path | `deploy/portainer/docker-compose.yml` |
   | Authentication | aus (öffentliches Repo); bei privatem Repo: GitHub-Benutzer + Personal Access Token mit `read:packages`/`repo` |
   | GitOps updates | optional an, *Polling* alle 5 min → Stack aktualisiert sich bei neuen Versionen |
4. **Environment variables** (Button *Add an environment variable*), siehe Tabelle unten.
5. **Deploy the stack**.
6. Aufrufen: `http://<server-ip>:8800`

## Variante B: Web-Editor (ohne Git)

1. Portainer → **Stacks** → **Add stack** → Name `owui-ink`, Build method **Web editor**
2. Inhalt von [`deploy/portainer/docker-compose.yml`](../deploy/portainer/docker-compose.yml) einfügen
3. Umgebungsvariablen wie unten eintragen → **Deploy the stack**

Updates: Stack öffnen → **Pull and redeploy** (Häkchen *Re-pull image* setzen).

## Umgebungsvariablen

| Variable | Pflicht | Beispiel | Bedeutung |
|---|---|---|---|
| `OWUI_URL` | ja | `http://open-webui:8080` | Adresse deiner OpenWebUI aus Sicht des Hubs. Im selben Docker-Netz: Containername + interner Port `8080`. Sonst die normale Adresse, z. B. `https://owui.example.de` |
| `OWUI_API_KEY` | ja | `sk-…` | API-Schlüssel aus OpenWebUI → Einstellungen → Konto → API-Schlüssel. Wird nur im Hub gespeichert und nie an den Browser gegeben |
| `OWUI_INK_HUB_PASSWORD` | dringend empfohlen | langes Passwort | Schützt die Hub-Oberfläche (Benutzername `admin`). Ohne Passwort kann jeder im Netz über den Hub mit deinem Schlüssel Anfragen stellen |
| `OWUI_INK_ACCOUNTS` | nein | `on` | Konten: jede Person meldet sich mit ihrem OpenWebUI-Konto an und koppelt ihre Geräte selbst (siehe [konten.md](konten.md)) |
| `OWUI_INK_SECRET_KEY` | mit Konten empfohlen | langer Zufallstext | Verschlüsselt die OpenWebUI-Zugänge im Hub. Besser als Docker-Secret über `OWUI_INK_SECRET_KEY_FILE` |
| `OWUI_INK_BLOCK_MINUTES` | nein | `60` | Wie lange eine Adresse nach 5 Fehlanmeldungen gesperrt bleibt |
| `OWUI_INK_FIRMWARE_AUTO` | nein | `1` | Der Hub holt die Geräte-Firmware selbst aus dem neuesten Release (beim Start und alle 6 Stunden). `0` = aus. Siehe [updates.md](updates.md) |
| `OWUI_INK_AUTO_BACKUP` | nein | `1` | Tägliche Sicherung nach `/data/backups/owui-ink-<datum>.zip`. `0` = aus |
| `OWUI_INK_BACKUP_BOOKS` | nein | `0` | `1` = Bücher in die automatische Sicherung aufnehmen (kann groß werden) |
| `OWUI_INK_BACKUP_KEEP` | nein | `7` | So viele automatische Sicherungen bleiben |
| `OWUI_INK_TRUSTED_PROXIES` | nein | `172.18.0.0/16` | Reverse-Proxys, deren `X-Forwarded-For` gilt (Komma-Liste). Leer = private Netze und localhost, `none` = keinem |
| `PORTAINER_URL` | für den Update-Button | `https://192.168.1.10:9443` | Adresse von Portainer aus Sicht des Hubs (Server-IP, nicht `localhost`). Siehe „Update-Button“ |
| `PORTAINER_API_TOKEN` | für den Update-Button | `ptr_…` | Zugriffstoken aus Portainer → Mein Konto → *Access tokens*. Bleibt im Hub, geht nie an den Browser |
| `PORTAINER_STACK_NAME` | nein | `owui-ink` | Name des Stacks in Portainer, falls anders benannt (alternativ `PORTAINER_STACK_ID`) |
| `PORTAINER_VERIFY_TLS` | nein | `false` | Nur bei Portainer mit selbstsigniertem Zertifikat (Standard bei Port 9443) auf `false` setzen |
| `HUB_PORT` | nein | `8800` | Port auf dem Server |
| `HUB_TAG` | nein | `latest` | Image-Version, z. B. `0.2.0` für eine feste Version |
| `TZ` | nein | `Europe/Berlin` | Zeitzone für Logs und Anzeige |

## Werkstatt (optional)

Mit dem Stack [`deploy/portainer/docker-compose.werkstatt.yml`](../deploy/portainer/docker-compose.werkstatt.yml)
läuft neben dem Hub ein lokaler Coding-Agent, mit dem du OWUI Ink vom Gerät aus weiterentwickelst. Er nutzt dein
eigenes Modell, kein externes. Die zusätzlichen Variablen (`WERKSTATT_TOKEN`, `WERKSTATT_REPO`, `WERKSTATT_GIT_TOKEN`,
`WERKSTATT_LLM_URL`, `WERKSTATT_LLM_KEY`, `WERKSTATT_MODEL`, `OTA_SIGNING_KEY`) und das Sicherheitsmodell stehen in
[`werkstatt.md`](werkstatt.md).

## Update-Button im Hub

Die laufende Version steht im Hub links unter dem Logo und unter **System**. Gibt es ein neueres Release, erscheint in der **Übersicht** und unter **System** der Knopf **Jetzt aktualisieren**.
Geprüft wird gegen das Repo in `OWUI_INK_UPDATE_REPO` (Standard: GitHub). Mit eigenem Gitea als Quelle für Images und
Updates siehe [`gitea.md`](gitea.md).
Der Button bittet Portainer über einen Webhook, das neue Image zu laden und den Stack neu zu starten (etwa eine Minute; die Seite lädt danach von selbst neu).

Der Hub nutzt dafür die **Portainer-API mit einem Zugriffstoken**. Das geht in der kostenlosen Community Edition,
für Web-Editor- und Git-Stacks gleichermaßen (den Stack-Webhook gibt es dagegen nur in der Business Edition).

Einrichten:
1. Portainer → oben rechts auf deinen Benutzer → **My account** → **Access tokens** → **Add access token**,
   Beschreibung z. B. `owui-ink-hub` → Token kopieren (wird nur einmal angezeigt).
   Das Token hat die Rechte deines Benutzers; er muss den Stack bearbeiten dürfen (z. B. Administrator).
2. Stack `owui-ink` öffnen → **Editor** → unter *Environment variables* ergänzen:
   - `PORTAINER_URL` = Adresse von Portainer, z. B. `https://192.168.1.10:9443`
   - `PORTAINER_API_TOKEN` = das Token aus Schritt 1
   - `PORTAINER_VERIFY_TLS` = `false`, wenn Portainer sein eigenes selbstsigniertes Zertifikat nutzt
   - nur falls der Stack anders heißt: `PORTAINER_STACK_NAME`
3. **Update the stack**. Danach zeigt der Hub bei neuen Versionen **Jetzt aktualisieren**.

Was beim Klick passiert: Der Hub sucht seinen Stack, übergibt Portainer dieselbe Stack-Datei und dieselben Variablen
mit „Image neu laden“ (*Re-pull image*). Portainer lädt das neue Image und ersetzt den Hub-Container.
Deine Einstellungen bleiben erhalten.

Alternativ (Business Edition oder GitOps-Webhook): `PORTAINER_WEBHOOK_URL` mit der Webhook-URL des Stacks setzen.
Ist beides gesetzt, nutzt der Hub die API.

Ohne Einrichtung zeigt der Hub neue Versionen nur an; dann in Portainer Stack öffnen → **Pull and redeploy**
mit *Re-pull image*.

### Nachts automatisch aktualisieren

Ist das Update per Klick eingerichtet, spielt der Hub neue Releases auch selbst ein:

- zwischen **3 und 5 Uhr** (Zeitzone des Containers, `TZ` im Stack, z. B. `Europe/Berlin`), alle 30 Minuten geprüft,
- nur wenn die **Werkstatt gerade keinen Auftrag bearbeitet** und keiner wartet (der Neustart würde ihn abbrechen),
- höchstens **einmal je Version und Nacht**. Startet der Hub danach nicht mit der neuen Version, steht das unter
  **System**, und in der nächsten Nacht folgt ein neuer Versuch.

Da Hub und Werkstatt im selben Stack laufen, kommen beide neuen Images an, also auch ein neues opencode
([gitea.md](gitea.md#opencode-automatisch-aktualisieren)). Nach dem Neustart bekommen die Admins eine Mitteilung,
der Eintrag steht im Protokoll.

Abschalten: unter **System** den Schalter **Nachts automatisch aktualisieren** aus, oder dauerhaft im Stack
`OWUI_INK_AUTO_UPDATE=0`.

## Virtuelles Gerät

Im Hub unter **Virtuelles Gerät** (`/device/`) läuft die echte Firmware-Logik als WebAssembly im Browser:
sprechen über das Mikrofon des Browsers, tippen auf der Bildschirmtastatur, Tasten, Docking, WLAN/4G-Wechsel und
Fehlerfälle durchspielen. Die Anfragen gehen über den Hub an `OWUI_URL`; der Browser bekommt den API-Schlüssel nie zu sehen.
Der Hub lässt dabei nur die Endpunkte durch, die das Gerät braucht (Modelle, Chat, Audio, Verlauf, Antwortvorschläge, Dateien).

- Mikrofon im Browser geht nur über **https** oder `http://localhost`. Über `http://<server-ip>:8800` blockiert der
  Browser das Mikrofon – dann über den Reverse-Proxy mit Zertifikat öffnen (oder Text über die Tastatur eingeben).
- Ist der Hub aus dem Internet erreichbar, **unbedingt** `OWUI_INK_HUB_PASSWORD` setzen: sonst kann jeder über das
  virtuelle Gerät deine OpenWebUI mit deinem Schlüssel nutzen.

### Schnellstart-Kacheln

Im Hub unter **Gerät → Schnellstart** legst du bis zu 8 Kacheln an, die im leeren Gespräch
erscheinen (z. B. „Nachrichten“, „Bundesliga“, „Übersetzen“). Pro Kachel: Name, Frage, *Websuche* (erzwingt die
Websuche für diese Frage) und *erst bearbeiten* (öffnet den Text in der Tastatur, z. B. „Übersetze ins Englische:“).
Gespeichert wird im Volume `/data` des Stacks; das virtuelle Gerät übernimmt die Kacheln beim Öffnen der Seite.
**Vorgaben** stellt die eingebauten Kacheln wieder her.

## Reverse-Proxy (z. B. Nginx Proxy Manager)

Für beide Proxy-Hosts (OpenWebUI und Hub): Let's-Encrypt-Zertifikat, *Force SSL*, *HTTP/2*, *Websockets Support* an,
*Cache Assets* aus. Im Tab **Advanced**:

```nginx
proxy_buffering off;        # Antworten Wort für Wort statt am Stück (wichtig für die Reaktionszeit)
proxy_cache off;
proxy_read_timeout 300s;    # lange Antworten mit Websuche/Tools nicht abbrechen
proxy_send_timeout 300s;
client_max_body_size 25m;   # längere Sprachaufnahmen
```

Keine *Access List* mit Passwort auf den Hub legen: Das Gerät muss `/health` und `/api/ota/` ohne Login erreichen;
den Rest schützt der Hub selbst mit `OWUI_INK_HUB_PASSWORD`.

### IP-Sperre nach Fehlanmeldungen

Nach 5 Fehlanmeldungen in 15 Minuten sperrt der Hub die Adresse für 60 Minuten (`OWUI_INK_BLOCK_MINUTES`). Als
Fehlanmeldung zählen ein falsches Hub-Passwort, eine falsche OpenWebUI-Anmeldung und ein falscher Kopplungscode.

- **Was gesperrt wird:** der ganze Hub. Erreichbar bleiben nur `/health` und die Firmware-Updates.
- **Was weiterläuft:** Gekoppelte Geräte (mit eigenem Token) und bereits angemeldete Sitzungen laufen weiter. So
  sperrt sich der Haushalt hinter derselben Adresse nicht selbst aus.
- **Freigeben:** Im Hub unter **System → Gesperrte Adressen** auf *Freigeben*. Ist man selbst ausgesperrt, die
  Freigabe von einem anderen Netz aus machen (z. B. Handy ohne WLAN). Oder im Volume `settings/blocked.json` löschen.
- **Mitteilung:** Bei jeder Sperre bekommen die Admins eine Mitteilung (Hub und Geräte).

**Wichtig hinter dem Reverse-Proxy:** Der Hub muss die echte Adresse sehen, sonst sperrt er den Proxy und damit alle.

- Nginx Proxy Manager setzt `X-Forwarded-For` von sich aus.
- Der Hub glaubt diesem Kopf nur, wenn die Verbindung aus einem privaten Netz kommt (Docker-Netz, LAN). Das passt für
  Proxy und Hub auf demselben Server.
- **Prüfen:** Unter **System → Gesperrte Adressen** steht „Deine Adresse“. Von unterwegs aufgerufen muss dort deine
  öffentliche Adresse stehen, nicht die des Proxys (z. B. `172.18.0.x`).
- Steht der Proxy woanders, seine Adresse in `OWUI_INK_TRUSTED_PROXIES` eintragen.

## Voraussetzungen in OpenWebUI

- API-Schlüssel erlauben: OpenWebUI-Container mit `ENABLE_API_KEYS=true` (Admin → Einstellungen → Allgemein → *API-Schlüssel aktivieren*).
  Für normale Benutzer zusätzlich die Berechtigung *API-Schlüssel* (`USER_PERMISSIONS_FEATURES_API_KEYS=true`).
- Spracherkennung und Sprachausgabe: Admin → Einstellungen → **Audio** → STT- und TTS-Engine wählen.
  Das offizielle OpenWebUI-Image enthält das nötige `ffmpeg`.
- Werkzeuge (z. B. Kiwix, Wetter) im Workspace beim Assistenten anhaken (Modell bearbeiten → *Tools*). Das Gerät
  schickt genau diese Werkzeuge mit. Funktioniert am besten mit Modellen, die zuverlässig JSON ausgeben können.

## Hub und OpenWebUI im selben Docker-Host verbinden

1. Portainer → **Networks**: Netzwerk von OpenWebUI notieren (oft `openwebui_default` oder `<stackname>_default`).
2. In der Stack-Datei die beiden `networks`-Blöcke einkommentieren und den Namen eintragen.
3. `OWUI_URL=http://<containername-von-openwebui>:8080` (Containername steht unter **Containers**).

## Prüfen

- `http://<server-ip>:8800/health` → `{"status":"ok",…}`
- `http://<server-ip>:8800/api/status` (mit Login) zeigt, ob OpenWebUI erreichbar und der Schlüssel gültig ist.

## Häufige Probleme

| Problem | Lösung |
|---|---|
| Update-Button: „Portainer lehnt das Zugriffstoken ab“ | Token neu anlegen und in `PORTAINER_API_TOKEN` eintragen (ohne Leerzeichen) |
| Update-Button: „Portainer nicht erreichbar: ConnectError“ | `PORTAINER_URL` mit Server-IP statt `localhost`; bei `https://…:9443` zusätzlich `PORTAINER_VERIFY_TLS=false` |
| Update-Button: „Stack … nicht gefunden“ | `PORTAINER_STACK_NAME` auf den Namen setzen, der in Portainer unter **Stacks** steht |
| `pull access denied` / `unauthorized` beim Deploy | Das Image-Paket auf GitHub ist noch privat: GitHub → Profil → Packages → `owui-ink-hub` → Package settings → *Change visibility* → Public. Oder in Portainer unter **Registries** `ghcr.io` mit Token hinterlegen |
| Hub erreicht OpenWebUI nicht | `OWUI_URL` aus Sicht des Containers prüfen: `localhost` zeigt auf den Hub selbst, nicht auf den Server |
| `401` in `/api/status` | API-Schlüssel falsch oder in OpenWebUI nicht erlaubt (siehe oben) |
| Virtuelles Gerät: „Instanz nicht erreichbar“ | Oben erscheint der Grund vom Hub: `OWUI_URL`/`OWUI_API_KEY` fehlen oder OpenWebUI ist aus Sicht des Containers nicht erreichbar |
| Virtuelles Gerät: Mikrofon geht nicht | Seite über `https://…` öffnen und Mikrofon erlauben (Schalter „Mikrofon“ rechts) |
| Virtuelles Gerät: Antwort kommt erst am Ende auf einmal | Reverse-Proxy puffert: `proxy_buffering off;` setzen (siehe oben) |
| Schnellstart: „Speichern fehlgeschlagen … Volume“ | Im Stack fehlt `volumes: - owui-ink-data:/data` (siehe `deploy/portainer/docker-compose.yml`) |
| Seite fragt nach Login | Benutzer `admin`, Passwort = `OWUI_INK_HUB_PASSWORD` (mit Konten: eigenes OpenWebUI-Konto) |
| `OWUI_INK_ACCOUNTS=on` gesetzt, aber keine Konten | Die Variable steht nur unten bei *Environment variables*, nicht im Compose unter `environment:`. Die Zeile `OWUI_INK_ACCOUNTS: ${OWUI_INK_ACCOUNTS:-}` ergänzen, dann *Update the stack*. Unter **System** zeigt „Konten:“, was im Container ankommt |
| „Zu viele Fehlanmeldungen von dieser Adresse“ | Adresse ist gesperrt (siehe *IP-Sperre*). Ein Admin gibt sie unter **System → Gesperrte Adressen** frei, oder abwarten |
| Nach einer Sperre kommt niemand mehr hinein | Der Hub sieht nur die Adresse des Proxys. Unter **System** „Deine Adresse“ prüfen und `OWUI_INK_TRUSTED_PROXIES` setzen |
