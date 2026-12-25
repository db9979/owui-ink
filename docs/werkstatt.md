# Werkstatt – OWUI Ink vom Gerät aus weiterentwickeln

Die Werkstatt ist ein **lokaler Coding-Agent** für dieses Projekt. Du gibst am Gerät (oder im Hub) einen Auftrag,
z. B. „Ändere den Hinweis ‚Halten zum Sprechen‘ in ‚Gedrückt halten‘“. Der Agent ändert den Code, alle Prüfungen
laufen, und das Ergebnis ist **sofort im virtuellen Gerät** zu sehen (`/vorschau/` im Hub). Aufs **echte Gerät**
kommt es erst, wenn du **Übernehmen** tippst: dann als signiertes Update per OTA, mit dem gewohnten Rückfall.

Es wird **keine externe KI** benutzt. Der Agent ist [opencode](https://opencode.ai) (MIT) und spricht
mit deinem eigenen Modell, über deine OpenWebUI oder direkt über einen OpenAI-kompatiblen Endpunkt.

```
Gerät ──(Hub-Token)──► Hub /api/werkstatt/* ──► Werkstatt-Container
                                                 ├─ Werkstatt-Dienst (steuert alles, hält die Schlüssel)
                                                 ├─ opencode serve (Agent, eigener Nutzer, ohne Schlüssel)
                                                 │     └─► dein Modell (OpenWebUI /api, mit Werkzeugaufrufen)
                                                 ├─ Arbeitskopie deines Gitea-Repos (Zweig werkstatt/<n>-…)
                                                 └─ Prüfungen: Host-Tests, Hub-Tests, Simulator, WASM, E2E, IDF-Build
Ergebnis: WASM → /vorschau/ im Hub · Firmware (signiert) → /data/firmware/<version>/ → OTA
```

## Einrichtung

### 1. Repo auf deinem Gitea
- Lege das Repo auf deinem Gitea als **normales Repo** an (kein Pull-Spiegel: in einen Spiegel kann die Werkstatt
  nicht pushen). Wie Gitea zum führenden Repo wird, mit Images und Update-Prüfung: [`gitea.md`](gitea.md).
- Erstelle einen **Zugriffstoken** mit Schreibrecht nur auf dieses Repo, und zwar für einen eigenen Benutzer, z. B. `werkstatt`. Unter Gitea findest du das unter *Einstellungen → Anwendungen → Token*, Bereich `repository: write`.
- Ein Schutz von `main` ist möglich. Der Werkstatt-Benutzer muss dann aber per Fast-Forward pushen dürfen.

### 2. Modell für den Agenten
- Der Agent braucht ein Modell, das **Werkzeugaufrufe** (`tool_calls`) beherrscht, z. B. Qwen3 (Coder) auf deinem DGX.
- Lege in OpenWebUI dafür ein eigenes Modell bzw. einen eigenen Assistenten an:
  - **mit Denkmodus**, anders als beim Ink-Assistenten fürs Gerät;
  - **ohne** in OpenWebUI eingetragene Werkzeuge: Die Werkzeuge bringt opencode selbst mit. OpenWebUI reicht sie bei Anfragen ohne Chat unverändert durch, siehe [`api-compat.md`](api-compat.md) §2.
- Erzeuge für den Agenten einen **eigenen API-Schlüssel**, am besten unter einem eigenen OpenWebUI-Benutzer, damit du ihn jederzeit sperren kannst.

### 3. Stack in Portainer
- Nimm statt `deploy/portainer/docker-compose.yml` den Stack
  [`deploy/portainer/docker-compose.werkstatt.yml`](../deploy/portainer/docker-compose.werkstatt.yml). Er enthält Hub und Werkstatt, die sich das Volume `owui-ink-data` teilen.
- Die Variablen des Hubs bleiben wie in [`portainer.md`](portainer.md). Dazu kommen:

| Variable | Pflicht | Beispiel | Bedeutung |
|---|---|---|---|
| `WERKSTATT_TOKEN` | ja | langes Zufallswort | Hub und Werkstatt teilen es; die Werkstatt nimmt nur Anfragen mit diesem Token an |
| `WERKSTATT_REPO` | ja | `https://gitea.example.lan/ich/owui-ink.git` | dein Gitea-Repo (HTTPS) |
| `WERKSTATT_GIT_TOKEN` | ja | `…` | Gitea-Token aus Schritt 1, wird nur vom Dienst benutzt |
| `WERKSTATT_LLM_URL` | ja, oder im Hub | `http://open-webui:8080/api` | OpenAI-kompatibler Endpunkt; bei OpenWebUI mit `/api` |
| `WERKSTATT_LLM_KEY` | ja, oder im Hub | `sk-…` | eigener Schlüssel für den Agenten (Schritt 2) |
| `WERKSTATT_MODEL` | ja, oder im Hub | `qwen3-coder` | Modell-ID wie in OpenWebUI |
| `OTA_SIGNING_KEY` | für echte Updates | 64 Hex-Zeichen | privater OTA-Schlüssel ([`updates.md`](updates.md)); leer = nur virtuelles Gerät |
| `WERKSTATT_TAG` | nein | `latest` | Image-Version |

Statt als Variable können die Schlüssel auch als Datei kommen, z. B. Docker-Secrets. Dafür gibt es `WERKSTATT_GIT_TOKEN_FILE`, `OTA_SIGNING_KEY_FILE` und `WERKSTATT_LLM_KEY_FILE`. Die Dateien sollte nur root bzw. der Nutzer `werkstatt` (UID 1101) lesen können. Ist eine davon für den Agenten lesbar, warnt der Container beim Start.

Für Container im selben Docker-Netz wie OpenWebUI schaltest du die auskommentierten `networks:`-Zeilen ein. Die
Werkstatt hat **keinen Port nach außen**, nur der Hub spricht mit ihr.

Beim ersten Start klont die Werkstatt das Repo. Danach erscheint im Hub die Karte **Werkstatt** und am Gerät unter
*Einstellungen → Werkstatt* der neue Bildschirm.

Lokal geht es auch mit Compose:
```bash
docker compose --profile hub --profile werkstatt up -d --build
```
Die Variablen kommen dann aus einer `.env`-Datei. Lege sie nicht ins Repo.

### Modell-Verbindung im Hub (Adresse, Modell, Schlüssel)

Adresse, Modell und Schlüssel lassen sich ab 0.34 im Hub einstellen: *Werkstatt → Modell-Verbindung*. Werte dort gehen
vor den Stack-Variablen; leere Felder nehmen den Wert aus dem Stack, *Auf Stack-Werte zurücksetzen* löscht alle drei.

- **Laden** holt die Modell-Liste von der eingetragenen Adresse, das Feld *Modell* bietet sie dann zur Auswahl an.
- **Speichern und testen** speichert, startet den Agenten neu (wenige Sekunden) und prüft die Verbindung.
- Der Schlüssel liegt nur im Datenordner der Werkstatt (`llm.json`, nur für den Dienst lesbar). Der Hub zeigt ihn nie
  wieder an, und das Gerät kann diese Einstellungen weder lesen noch ändern.
- Bei einer **neuen Adresse** muss der Schlüssel neu eingegeben werden: Der bisherige geht nie an einen anderen Server.
- Während ein Auftrag läuft, lässt sich die Verbindung nicht ändern.

Im Stack bleiben `WERKSTATT_LLM_URL`, `WERKSTATT_MODEL` und `WERKSTATT_LLM_KEY` als Rückfallwerte; sie dürfen auch leer
sein, wenn alles im Hub steht.

**Verbindung testen** prüft in Schritten und zeigt, wo es hängt:

1. *Adresse*: `<adresse>/models` erreichbar (mit `/api` am Ende).
2. *Schlüssel*: angenommen.
3. *Modell*: steht in der Liste, die das Agenten-Konto sieht (sonst nennt der Test die verfügbaren).
4. *Antwort direkt*: eine kurze Frage direkt an OpenWebUI, mit Zeit – ein großes Modell braucht beim ersten Mal länger.
5. *Agent*: dieselbe Frage über opencode (Plan-Agent, ändert nichts). Wiederholt opencode intern, weil das Modell einen
   Fehler meldet, steht dessen Meldung hier statt nur „keine Antwort“.

Läuft der Agent nicht, zeigen Test und Statuszeile (Maus darüber) seine letzte Ausgabe (`agent.log` im Datenordner,
ohne Schlüssel). Der Agent startet nach einem Absturz von selbst neu.

Bis zu 3 Minuten je Schritt. Klappt 4, aber nicht 5, liegt es meist am Modell: Es muss Werkzeugaufrufe (tool calling)
beherrschen und den langen Systemtext des Agenten verkraften (Kontextlänge in OpenWebUI bzw. im Modell-Server).

| Meldung beim Test | Ursache |
|---|---|
| 401, „Unauthorized“, „invalid api key“ | Schlüssel falsch oder von der alten Instanz |
| „model not found“, 404 | Modell-ID falsch, oder das Agenten-Konto darf das Modell nicht nutzen |
| „connection refused“, „fetch failed“, Zeitüberschreitung | Adresse falsch (fehlt `/api`?) oder anderes Docker-Netz |
| „Agent (opencode) läuft nicht“ | Container-Log ansehen; meist fehlt eine der Variablen |

## Bedienung

**Am Gerät** (Kachel *Werkstatt* auf dem Startbildschirm oder *Einstellungen → Werkstatt*):
- Die Kachel erscheint, sobald der Hub eine Werkstatt meldet. Ihre Zahl zeigt Aufträge, die auf dich warten (bereit oder Plan bereit).
- Die Liste ist gruppiert: *Braucht dich*, *Läuft*, *Fehlgeschlagen*. Erledigte klappst du mit *Erledigte zeigen* auf.
- Im Auftrag zeigt eine Leiste den Fortschritt: Auftrag · Agent · Prüfungen · Bereit · Fertig.

1. **+ Neuer Auftrag**: Tippe den Auftrag oder diktiere ihn und sende ihn ab.
2. Der Auftrag zeigt live, was der Agent tut, z. B. „liest ui_keyboard.cc“, „ändert i18n.cc“, „Prüfung wasm: bestanden“.
3. **bereit**:
   - Du siehst eine Zusammenfassung, die geänderten Dateien mit ± Zeilen und die Prüfungen ✓/×.
   - **Vorschau** zeigt einen QR-Code zu `/vorschau/` im Hub. Dort läuft das geänderte Gerät im Browser, ohne dass sich das echte Gerät ändert.
   - Steht dort „**! Tests geändert**“, hat der Agent Tests oder Prüfskripte angefasst. Sieh dir diese Änderung genau an.
4. **Übernehmen** (zweimal tippen):
   - Der Zweig wird auf den aktuellen Stand gebracht und erneut geprüft.
   - Die Version steigt (Patch-Stufe), die Änderung wird gemergt und nach Gitea gepusht.
   - Die Firmware wird gebaut und signiert. Das Gerät meldet danach wie gewohnt „Update verfügbar“.
5. **Nachbessern**: Sag dem Agenten, was noch nicht stimmt. Er arbeitet in derselben Sitzung weiter.
6. **Verwerfen** löscht den Zweig. **Abbrechen** stoppt einen laufenden Auftrag.
7. **Zurücknehmen** (bei übernommenen Aufträgen) erzeugt einen neuen Auftrag mit `git revert`, der wieder alle Prüfungen durchläuft.

**Im Hub** (Karte *Werkstatt*) geht dasselbe. Zusätzlich gibt es dort den **ganzen Diff** zum Lesen.

### Planmodus: erst planen, dann umsetzen
Willst du vorher sehen, was der Agent vorhat, wähle am Gerät **? Erst planen** statt *+ Neuer Auftrag*.
Im Hub setzt du dafür vor dem Absenden den Haken **Erst planen**.
1. Der Agent liest sich ein und schreibt einen kurzen Plan auf Deutsch: welche Dateien, was dort, wie geprüft wird.
   - Er läuft dabei als opencode-Agent `plan`. Der darf nichts bearbeiten und in der Shell nur lesen (`git status/diff/log`, `ls`, `cat`, `grep` …).
   - Ändert er trotzdem etwas, verwirft die Werkstatt das vor dem Anzeigen. Am Ende ist garantiert nichts geändert.
2. Der Auftrag steht auf **Plan bereit**.
   - **Plan ändern**: Schreib, was anders sein soll. Der Agent plant in derselben Sitzung neu.
   - **Umsetzen**: Der Plan ist freigegeben. Der Agent setzt ihn um, danach laufen die Prüfungen wie gewohnt bis **bereit**.
   - **Verwerfen**: Der Auftrag endet, ohne dass etwas passiert ist.
3. Bis **Übernehmen** gilt alles wie oben. Der freigegebene Plan bleibt im Hub im Gespräch sichtbar.

Der Planmodus lohnt sich bei größeren oder unklaren Aufträgen. Für kleine Textänderungen reicht ein direkter Auftrag.

### Gute Aufträge
- Klein und klar umrissen: ein Text, ein Knopf, eine Einstellung, ein Fehler mit Beschreibung.
- Nenne, wo es sichtbar ist („im Einstellungsbildschirm“, „im Hub auf der Karte Bücher“).
- Ein lokales Modell mit rund 30 Milliarden Parametern ist kein erfahrener Entwickler. Die Prüfungen fangen Fehler
  ab; ein fehlgeschlagener Auftrag kostet nichts. Der Agent bekommt das Prüf-Log einmal automatisch zum Nachbessern.
  Vorher macht die Werkstatt eine **Gegenprobe**: dieselben Prüfstufen auf `main` ohne die Änderungen. Scheitern sie
  dort auch, liegt es an der Werkstatt selbst (Rechte, Werkzeuge im Image, Netz) – der Auftrag endet dann mit
  „Umgebungsfehler“, der Agent wird nicht losgeschickt. Nach der Korrektur mit „Nachbessern“ (z. B. „erneut prüfen“)
  weitermachen. Bestandene Gegenproben merkt sich der Dienst je Stand von `main`.

### Wenn ein Auftrag zu lange dauert
- Nach **30 min** (`WERKSTATT_TIMEOUT`) hält der Dienst den Agenten an. Bei laufender Arbeit steht alle 10 min
  „arbeitet seit … min“ im Verlauf.
- Was bis dahin geändert ist, wird als **Zwischenstand** auf dem Zweig gesichert. Mit **Nachbessern**, z. B. „mach
  weiter“, arbeitet der Agent in derselben Sitzung weiter und kennt seinen bisherigen Stand.
- Zusätzlich endet ein Lauf nach **100 Schritten** des Agenten mit einer Zusammenfassung (`agent.build.steps` in
  `werkstatt/opencode.json`).
- Lokale Modelle suchen gern lange im Code. Die Karte „wo steht was“ in [`AGENTS.md`](../AGENTS.md) hilft. Für
  neue Bereiche lohnt es sich, sie dort zu ergänzen.

## Sicherheitsmodell
- **Der Agent hat keine Schlüssel und kein Push-Recht.**
  - Er läuft als eigener Linux-Nutzer `agent` und bekommt nur Modell-Adresse, Modell-Schlüssel und Modell-ID.
  - Er darf nur die Arbeitskopie schreiben.
  - Shell-Befehle sind bis auf Lesebefehle, `git status/diff/log/show`, `tools/addstr.py` und `werkstatt/quick-check.sh` (Kern; mit `hub` die Hub-Tests, mit `alle` beides, mit `neu` Kern-Build neu aufsetzen; LVGL liegt dafür im Image unter `/opt/lvgl`) verboten. Kein `git push`, kein Netzwerk, kein Docker.
  - Websuche und Webabruf sind aus (`werkstatt/opencode.json`).
  - opencode liest **keine Konfiguration aus der Arbeitskopie** (`OPENCODE_DISABLE_PROJECT_CONFIG`). Sonst könnte der
    Agent per `opencode.json` oder `.opencode/` seine eigenen Rechte erweitern. Abrufe bei opencode-Servern sind
    ebenfalls aus: Modellkatalog, Updates, Plugins.
  - opencode aktualisiert sich deshalb nie selbst im Container. Die Version ist in `docker/Dockerfile.werkstatt`
    festgelegt; eine wöchentliche Prüfung in Gitea hebt sie an, sobald `werkstatt/opencode-smoke.sh` mit der neuen
    Version besteht ([gitea.md](gitea.md#opencode-automatisch-aktualisieren)). Der Rauchtest prüft die
    Schnittstellen, die der Dienst nutzt (Sitzungen, Ereignisstrom, Abbruch).
- **`main` ändert nur der Dienst.** Er tut das nach bestandenen Prüfungen und nur nach deinem „Übernehmen“.
  - Das Prüfskript nimmt der Dienst immer vom Stand `main`, nicht aus dem Zweig. So kann der Agent die Prüfungen nicht abschwächen.
  - Die Projektregeln für den Agenten stehen in [`AGENTS.md`](../AGENTS.md).
- **Echtes Gerät:**
  - Es installiert nur Images mit gültiger Ed25519-Signatur und fällt bei einem misslungenen Start zurück.
  - Den Signaturschlüssel kennt nur der Dienst-Nutzer `werkstatt`.
- **Zugriff:**
  - Das Gerät nutzt sein Hub-Token, die Hub-Seite das Hub-Passwort.
  - Die Werkstatt prüft zusätzlich `WERKSTATT_TOKEN` und ist nur im Docker-Netz erreichbar.
- **Grenzen:**
  - Es läuft ein Auftrag gleichzeitig, die anderen warten in der Schlange.
  - Ein Lauf darf höchstens 30 min dauern (`WERKSTATT_TIMEOUT`).
  - Eine Änderung darf höchstens 1500 geänderte Zeilen haben (`WERKSTATT_MAX_LINES`).

## Weitere Einstellungen
| Variable | Standard | Bedeutung |
|---|---|---|
| `WERKSTATT_BRANCH` | `main` | Hauptzweig |
| `WERKSTATT_STAGES` | alle | Prüfstufen, z. B. `ctest,hub,sim,wasm,e2e` ohne IDF-Build (schneller, aber ohne Firmware) |
| `WERKSTATT_AUTO_FIX` | `1` | automatische Nachbesserungen nach einer fehlgeschlagenen Prüfung |
| `WERKSTATT_PUSH` | `1` | `0` = nicht nach Gitea pushen (zum Ausprobieren) |
| `WERKSTATT_TIMEOUT` | `1800` | Sekunden je Lauf |
| `WERKSTATT_MAX_LINES` | `1500` | größte erlaubte Änderung |

## Entwicklung und Tests
- Der Dienst wird mit einem nachgebauten opencode und einem lokalen Git-Repo getestet:
  `python -m unittest werkstatt.tests.test_service`.
- `tools/mock_werkstatt.py` spielt die Werkstatt für Hub und virtuelles Gerät nach. Der E2E-Test
  (`web/device/tests/e2e.cjs`) gibt damit einen Auftrag, wartet auf „bereit“, öffnet die Vorschau und übernimmt.
- `tools/mock_owui` kann einen einfachen Werkzeugaufruf vorspielen: Eine Nachricht mit `WERKSTATT-DEMO <pfad> <text>` lässt den echten opencode eine Datei schreiben.
- Die CI baut das Werkstatt-Image und prüft die eingebauten Werkzeuge. Veröffentlicht wird es beim Release als `ghcr.io/db9979/owui-ink-werkstatt` (amd64 und arm64).
