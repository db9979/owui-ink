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
   | Repository reference | `refs/heads/main` (bis zum ersten Merge: `refs/heads/claude/grundgeruest`) |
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
| `PORTAINER_WEBHOOK_URL` | für den Update-Button | `https://portainer.lan:9443/api/stacks/webhooks/…` | Webhook des Stacks, siehe „Update-Button“. Ohne ihn zeigt der Hub neue Versionen nur an |
| `PORTAINER_VERIFY_TLS` | nein | `false` | Nur bei Portainer mit selbstsigniertem Zertifikat auf `false` setzen |
| `HUB_PORT` | nein | `8800` | Port auf dem Server |
| `HUB_TAG` | nein | `latest` | Image-Version, z. B. `0.2.0` für eine feste Version |
| `TZ` | nein | `Europe/Berlin` | Zeitzone für Logs und Anzeige |

## Update-Button im Hub

Oben auf der Hub-Startseite steht die laufende Version. Gibt es ein neueres Release, erscheint **Jetzt aktualisieren**.
Der Button bittet Portainer über einen Webhook, das neue Image zu laden und den Stack neu zu starten (etwa eine Minute; die Seite lädt danach von selbst neu).

Einrichten (nur bei Variante A – Stacks aus Git; Portainer CE bietet für Web-Editor-Stacks keinen Stack-Webhook):
1. Stack `owui-ink` öffnen → **Edit** bzw. **GitOps updates** aktivieren
2. **Mechanism:** *Webhook* → angezeigte URL kopieren
3. **Re-pull image** aktivieren (sonst bleibt das alte Image)
4. Die URL als Umgebungsvariable `PORTAINER_WEBHOOK_URL` eintragen → **Update the stack**
5. Der Hub muss Portainer erreichen: als Adresse die IP des Servers verwenden (nicht `localhost`)

Ohne Webhook: Stack öffnen → **Pull and redeploy** mit *Re-pull image*.

## Voraussetzungen in OpenWebUI

- API-Schlüssel erlauben: OpenWebUI-Container mit `ENABLE_API_KEYS=true` (Admin → Einstellungen → Allgemein → *API-Schlüssel aktivieren*).
  Für normale Benutzer zusätzlich die Berechtigung *API-Schlüssel* (`USER_PERMISSIONS_FEATURES_API_KEYS=true`).
- Spracherkennung und Sprachausgabe: Admin → Einstellungen → **Audio** → STT- und TTS-Engine wählen.
  Das offizielle OpenWebUI-Image enthält das nötige `ffmpeg`.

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
| `pull access denied` / `unauthorized` beim Deploy | Das Image-Paket auf GitHub ist noch privat: GitHub → Profil → Packages → `owui-ink-hub` → Package settings → *Change visibility* → Public. Oder in Portainer unter **Registries** `ghcr.io` mit Token hinterlegen |
| Hub erreicht OpenWebUI nicht | `OWUI_URL` aus Sicht des Containers prüfen: `localhost` zeigt auf den Hub selbst, nicht auf den Server |
| `401` in `/api/status` | API-Schlüssel falsch oder in OpenWebUI nicht erlaubt (siehe oben) |
| Seite fragt nach Login | Benutzer `admin`, Passwort = `OWUI_INK_HUB_PASSWORD` |
