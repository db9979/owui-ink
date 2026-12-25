# Gitea als führendes Repo

Ziel: Dein eigenes Gitea ist das Haupt-Repo. Dort landen die Änderungen aus der Werkstatt und aus Claude, dort
werden die Images gebaut, und der Hub prüft dort auf Updates. GitHub bekommt eine Kopie (Spiegel) und führt seine
CI weiter als zusätzliche Prüfung aus.

```
Werkstatt ──push──┐
Claude ─────push──┤
                  ▼
              Gitea (main) ──Push-Spiegel──► GitHub (CI als Zusatzprüfung)
                  │
                  ├─ Gitea Actions: Hub- und Werkstatt-Image → Gitea-Registry
                  └─ danach Release vX.Y.Z ──► Hub: „Update verfügbar“ ──► Portainer zieht neues Image
Firmware fürs Gerät: baut und signiert die Werkstatt selbst, der Hub verteilt sie per OTA (unverändert).
```

Platzhalter unten: `<gitea>` = Adresse deines Gitea (z. B. `https://gitea.example.lan`), `<ich>` = dein Benutzer.

## 1. Spiegel in ein normales Repo umwandeln

Ist `owui-ink` in Gitea als **Spiegel von GitHub** angelegt, ist es schreibgeschützt: Weder die Werkstatt noch
sonst jemand kann dorthin pushen.

1. Repo öffnen → **Einstellungen → Repository** → **Jetzt synchronisieren** (holt den neuesten Stand von GitHub).
2. Ganz unten unter **Gefahrenzone**: **In ein normales Repository umwandeln**.
3. Unter **Einstellungen → Repository → Standardzweig** auf `main` stellen.

## 2. Gitea Actions einschalten und einen Runner starten

1. Gitea-Server: Actions müssen erlaubt sein (ab Gitea 1.21 standardmäßig an; sonst in `app.ini`
   `[actions] ENABLED = true`).
2. Repo → **Einstellungen → Repository → Erweiterte Einstellungen**: Haken bei **Actions**.
3. Repo → **Einstellungen → Actions → Runner** → **Neuen Runner erstellen** → Registrierungstoken kopieren.
4. In Portainer: **Stacks → Add stack**, Name z. B. `owui-ink-runner`, Build method **Repository**:
   - Repository URL `<gitea>/<ich>/owui-ink`, Reference `refs/heads/main`
   - **Compose path `deploy/portainer/docker-compose.gitea-runner.yml`** – nicht das vorgeschlagene
     `docker-compose.yml`. Der Pfad lässt sich später nicht mehr ändern; bei falschem Pfad den Stack löschen
     und neu anlegen. (Mit `docker-compose.yml` entsteht ein Stack ohne Container.)
   - Environment variables: `GITEA_INSTANCE_URL` = `<gitea>`,
     `GITEA_RUNNER_REGISTRATION_TOKEN` = Token aus Schritt 3
5. Im Container-Log von `owui-ink-gitea-runner` steht „registered successfully“; danach steht der Runner in
   Gitea als „Idle“. Der Runner braucht `/var/run/docker.sock` (bei Docker Desktop unter Windows mit WSL2
   vorhanden).

Platz: Das Werkstatt-Image ist groß (ESP-IDF, Emscripten, Chromium). Der Docker-Host braucht beim Bauen etwa
15–20 GB frei. Der Workflow räumt auf dem Host nichts ab; alte Build-Reste bei Bedarf selbst entfernen
(Portainer → Images → „Unused“ bzw. `docker builder prune`).

## 3. Token für die Registry anlegen

Der Workflow `.gitea/workflows/images.yml` braucht einen Token, um Images hochzuladen und das Release anzulegen.

1. Gitea → Profilbild → **Einstellungen → Anwendungen → Zugriffstoken verwalten** → Name z. B. `owui-ink-images`.
2. Berechtigungen: **package: Lesen und Schreiben**, **repository: Lesen und Schreiben**.
3. Repo → **Einstellungen → Actions → Secrets** → **Secret hinzufügen**: Name `REGISTRY_TOKEN`, Wert = der Token.
   (Gehört der Token einem anderen Benutzer als dem Repo-Besitzer, zusätzlich `REGISTRY_USER` = dessen Name.)
4. Meldet der Schritt „Anmelden“ `unauthorized`: Token mit **package: Lesen und Schreiben** neu erzeugen (beim
   Bearbeiten lassen sich Rechte nicht ändern), Secret ersetzen. Der Token muss dem Benutzer gehören, der im Log
   bei „Anmeldung als …“ steht – sonst `REGISTRY_USER` setzen.
5. Meldet der Werkstatt-Schritt `413 Request Entity Too Large`, lässt der Reverse Proxy vor Gitea die großen
   Schichten nicht durch. Entweder dort `client_max_body_size 0;` setzen, oder am Proxy vorbei pushen:
   - Docker auf dem Runner-Host muss die interne Adresse über HTTP erlauben. Docker Desktop → Settings →
     **Docker Engine** → `"insecure-registries": ["<ip>:<port>"]` ergänzen → **Apply & restart**
     (startet alle Container neu, auch den Runner).
   - Repo → **Einstellungen → Actions → Variablen** → `REGISTRY_HOST` = `<ip>:<port>` (ohne `http://`).
   - Die Images heißen dann beim Push `<ip>:<port>/<ich>/…`; in Portainer werden sie weiter über die öffentliche
     Adresse gezogen (dieselbe Registry).

Ab jetzt baut jeder Push auf `main` beide Images:

- `<gitea-host>/<ich>/owui-ink-hub:latest`, `…:X.Y.Z`
- `<gitea-host>/<ich>/owui-ink-werkstatt:latest`, `…:X.Y.Z`

Danach legt er das Release `vX.Y.Z` an. Den Lauf siehst du unter Repo → **Actions**. Einmal von Hand starten geht
dort mit **Workflow ausführen**. Vor dem Hochladen des Werkstatt-Images läuft der opencode-Rauchtest
(`werkstatt/opencode-smoke.sh`); schlägt er fehl, wird nichts veröffentlicht.

### opencode automatisch aktualisieren

`.gitea/workflows/opencode-update.yml` prüft montags früh, ob es auf npm eine neuere stabile opencode-Version gibt
als die in `docker/Dockerfile.werkstatt`. Wenn ja: Rauchtest mit der neuen Version (in einem `node`-Container auf dem
Runner), dann Version im Dockerfile anheben, Patch-Version von OWUI Ink erhöhen, CHANGELOG-Eintrag und Push auf
`main` als „OWUI Ink Bot“. Der Push startet `images.yml`, es entsteht ein neues Release, und der Hub spielt es nachts
ein ([portainer.md](portainer.md#nachts-automatisch-aktualisieren)). Schlägt der Rauchtest fehl, ändert sich nichts;
der Lauf ist rot und versucht es nächste Woche erneut.

Gepusht wird mit `REGISTRY_TOKEN`; dafür braucht er **repository: Lesen und Schreiben** (Schritt 2). Ist `main`
geschützt, den Besitzer des Tokens in den Schutzregeln zum Pushen zulassen. Von Hand starten: Repo → **Actions** →
„opencode aktualisieren“ → **Workflow ausführen** (bei aktueller Version endet er ohne Änderung).

## 4. GitHub als Spiegel

1. Auf GitHub einen **Fine-grained Token** anlegen: nur Repo `owui-ink`, Berechtigungen **Contents: Read and write** und
   **Workflows: Read and write** (sonst lehnt GitHub jeden Commit ab, der `.github/workflows/` ändert).
2. Gitea → Repo → **Einstellungen → Repository → Spiegeleinstellungen → Push-Spiegel**:
   - Adresse `https://github.com/<github-benutzer>/owui-ink.git`
   - Benutzer = dein GitHub-Name, Passwort = der Token
   - Haken bei **Synchronisieren, wenn Commits gepusht werden**
3. Wichtig: Ein Push-Spiegel überschreibt GitHub. Wer danach noch direkt nach GitHub pusht, verliert diese Commits
   beim nächsten Spiegeln. Also nur noch nach Gitea pushen.
4. Ohne Spiegel landen Werkstatt-Übernahmen nur in Gitea. GitHub (und die ghcr-Images) bleiben dann zurück, und ein
   Hub, der noch GitHub fragt, zeigt „Neuer als die Update-Quelle“. Die Zeile „Update-Quelle“ im Hub unter System
   zeigt, welche Quelle er wirklich nutzt.

## 5. Portainer auf Gitea umstellen

In den Stacks `owui-ink` (und `owui-ink-werkstatt`) unter **Environment variables**:

| Variable | Wert |
|---|---|
| `IMAGE_PREFIX` | `<gitea-host>/<ich>` (ohne `https://`, z. B. `gitea.example.lan/ich`) |
| `OWUI_INK_UPDATE_REPO` | `<gitea>/<ich>/owui-ink` |
| `OWUI_INK_UPDATE_TOKEN` | nur bei privatem Repo: Token mit **repository: Lesen** |
| `WERKSTATT_REPO` (Werkstatt-Stack) | `<gitea>/<ich>/owui-ink.git` |

- Ist dein Gitea-Benutzer bzw. das Repo **privat**, sind auch die Images privat: Portainer → **Registries → Add
  registry → Custom registry**, Adresse `<gitea-host>`, Benutzer und ein Token mit **package: Lesen**.
- Dann **Update the stack** mit **Re-pull image**.

Danach zeigt der Hub unter **System** „neueste Version ist … (laut Gitea)“, und **Jetzt aktualisieren** zieht das
Image aus deinem Gitea.

## 6. Zugang für Claude (Cloud-Sitzungen)

Damit Claude nach Gitea statt nach GitHub pusht:

1. In Gitea einen Token anlegen: **repository: Lesen und Schreiben** (sonst nichts).
2. In der Claude-Umgebung (Umgebungsmenü in der Titelleiste → **Bearbeiten → Netzwerk-Secrets → Secret
   hinzufügen**):
   - Secret-Typ **Bearer**
   - Erlaubte Websites = dein Gitea-Host ohne `https://`
   - Pfad-Präfixe leer lassen (Git braucht `/<ich>/owui-ink.git/…`, die API `/api/v1/…`)
   - Header `Authorization`, Präfix `Bearer`, Wert = nur der Token (Gitea nimmt `Bearer` wie `token`)
3. Wirkt ab der nächsten Sitzung. Den Token nie in den Chat kopieren.

## Prüfen

- Gitea → Repo → **Actions**: Lauf „Images bauen (Gitea)“ grün.
- Gitea → Profil → **Pakete**: `owui-ink-hub` und `owui-ink-werkstatt` mit der aktuellen Version.
- Gitea → Repo → **Releases**: `vX.Y.Z`.
- Hub → **System** → **Erneut prüfen**: Quelle „Gitea“.
- GitHub zeigt denselben Stand wie Gitea.
