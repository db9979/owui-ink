"""OWUI Ink Werkstatt – Aufgaben vom Gerät an einen lokalen Coding-Agenten (opencode) geben.

Ablauf einer Aufgabe: Zweig vom aktuellen `main` → opencode arbeitet in der Arbeitskopie → Änderung committen →
Prüfungen (`werkstatt/check.sh` vom Stand `main`) → bei Erfolg Vorschau (WASM) → „Übernehmen“: Version erhöhen,
erneut prüfen, nach `main` mergen, pushen, Firmware signieren und für das OTA des Hubs ablegen.

Der Dienst hält die Geheimnisse (Git-Token, OTA-Signaturschlüssel). opencode läuft als eigener Nutzer ohne diese.
Nur im Docker-Netz erreichbar; der Hub reicht `/api/werkstatt/*` an diesen Dienst weiter.
"""
from __future__ import annotations

import asyncio
import json
import os
import sys
import queue
import re
import shutil
import subprocess
import threading
import time
from contextlib import asynccontextmanager
from pathlib import Path

import httpx
from fastapi import FastAPI, HTTPException, Request
from fastapi.responses import PlainTextResponse, StreamingResponse

sys.path.insert(0, str(Path(__file__).resolve().parent))
import llm as llmcfg  # noqa: E402

DATA = Path(os.environ.get("WERKSTATT_DATA", "/data/werkstatt"))
WORK = Path(os.environ.get("WERKSTATT_WORK", str(DATA / "work")))
RUNS = DATA / "runs"
VORSCHAU = Path(os.environ.get("WERKSTATT_VORSCHAU", "/data/vorschau"))
FIRMWARE = Path(os.environ.get("WERKSTATT_FIRMWARE", "/data/firmware"))
REPO_URL = os.environ.get("WERKSTATT_REPO", "")
MAIN = os.environ.get("WERKSTATT_BRANCH", "main")
OPENCODE = os.environ.get("OPENCODE_URL", "http://127.0.0.1:4096").rstrip("/")
TOKEN = os.environ.get("WERKSTATT_TOKEN", "")
GIT_TOKEN_FILE = os.environ.get("WERKSTATT_GIT_TOKEN_FILE", "")
OTA_KEY_FILE = os.environ.get("OTA_SIGNING_KEY_FILE", "")


def _own_version() -> str:
    """Version dieses Dienstes: im Image /opt/werkstatt/VERSION, im Repo ../VERSION."""
    here = Path(__file__).resolve().parent
    for p in (here / "VERSION", here.parent / "VERSION"):
        try:
            return p.read_text().strip()
        except OSError:
            pass
    return ""


SERVICE_VERSION = _own_version()
MAX_LINES = int(os.environ.get("WERKSTATT_MAX_LINES", "1500"))
TIMEOUT = int(os.environ.get("WERKSTATT_TIMEOUT", "1800"))
STAGES = os.environ.get("WERKSTATT_STAGES", "")  # leer = alle Stufen aus check.sh
AUTO_FIX = int(os.environ.get("WERKSTATT_AUTO_FIX", "1"))
PUSH = os.environ.get("WERKSTATT_PUSH", "1") != "0"

STATES = ("wartet", "arbeitet", "prüft", "geplant", "bereit", "fehlgeschlagen", "übernimmt", "übernommen", "verworfen")
# Pfade, deren Änderung das Gerät als „Tests geändert“ kennzeichnet
TEST_PATHS = ("host/tests/", "hub/tests/", "web/device/tests/", "werkstatt/", "host/sim/", ".github/", ".gitea/")

@asynccontextmanager
async def _lifespan(_app):
    _startup()
    yield


app = FastAPI(title="OWUI Ink Werkstatt", lifespan=_lifespan)
_lock = threading.RLock()
_jobs: "queue.Queue[tuple[str, str, dict]]" = queue.Queue()
_tasks: dict[str, dict] = {}
_current: dict = {"task": None, "session": None, "abort": False}


# ------------------------------------------------------------------ Aufgaben speichern

def _tasks_file() -> Path:
    return DATA / "tasks.json"


def _load():
    f = _tasks_file()
    if f.is_file():
        try:
            for t in json.loads(f.read_text(encoding="utf-8")).get("tasks", []):
                # Nach einem Neustart läuft nichts mehr
                if t["state"] in ("wartet", "arbeitet", "prüft", "übernimmt"):
                    t["state"], t["detail"] = "fehlgeschlagen", "Dienst wurde neu gestartet"
                _tasks[t["id"]] = t
        except (ValueError, KeyError):
            pass


_save_lock = threading.Lock()


def _save():
    # Eigene Sperre: Auftrags-Thread, Lebenszeichen und Anfragen speichern gleichzeitig;
    # ohne sie ersetzt einer die gemeinsame .tmp-Datei, bevor der andere sie umbenennt.
    with _save_lock:
        with _lock:
            data = json.dumps({"tasks": list(_tasks.values())}, ensure_ascii=False, indent=1)
        tmp = _tasks_file().with_suffix(".tmp")
        tmp.write_text(data, encoding="utf-8")
        tmp.replace(_tasks_file())


def _new_id() -> str:
    with _lock:
        n = max((int(i) for i in _tasks), default=0) + 1
    return str(n)


def _slug(text: str) -> str:
    repl = {"ä": "ae", "ö": "oe", "ü": "ue", "ß": "ss"}
    s = "".join(repl.get(c, c) for c in text.lower())
    s = re.sub(r"[^a-z0-9]+", "-", s).strip("-")
    return s[:32].strip("-") or "aufgabe"


def _log(t: dict, text: str):
    with _lock:
        t.setdefault("log", []).append({"t": int(time.time()), "text": text[:300]})
        t["log"] = t["log"][-400:]
        t["updated"] = int(time.time())
        t["seq"] = t.get("seq", 0) + 1
    _save()


def _set(t: dict, state: str, detail: str = ""):
    assert state in STATES
    with _lock:
        t["state"], t["detail"] = state, detail
        t["updated"] = int(time.time())
        t["seq"] = t.get("seq", 0) + 1
    _save()


# ------------------------------------------------------------------ Git

def _git_env() -> dict:
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0",
               GIT_AUTHOR_NAME="OWUI Ink Werkstatt", GIT_AUTHOR_EMAIL="werkstatt@owui-ink.local",
               GIT_COMMITTER_NAME="OWUI Ink Werkstatt", GIT_COMMITTER_EMAIL="werkstatt@owui-ink.local")
    token_file = GIT_TOKEN_FILE
    if not token_file and os.environ.get("WERKSTATT_GIT_TOKEN"):
        # Token aus der Umgebung in eine nur für den Dienst lesbare Datei (der Agent sieht beides nicht)
        f = DATA / ".git-token"
        if not f.is_file():
            f.touch(mode=0o600)
            f.write_text(os.environ["WERKSTATT_GIT_TOKEN"].strip())
        token_file = str(f)
    if token_file and Path(token_file).is_file():
        # Token nur über einen Askpass-Helfer, nie in der URL oder im Log
        helper = DATA / "askpass.sh"
        if not helper.is_file():
            helper.write_text('#!/bin/sh\ncase "$1" in *sername*) echo werkstatt;; *) cat "$WERKSTATT_GIT_TOKEN_FILE";; esac\n')
            helper.chmod(0o700)
        env["GIT_ASKPASS"] = str(helper)
        env["WERKSTATT_GIT_TOKEN_FILE"] = token_file
    return env


def git(*args, check=True, cwd: Path | None = None) -> str:
    r = subprocess.run(["git", *args], cwd=cwd or WORK, env=_git_env(), capture_output=True, text=True,
                       timeout=600)
    if check and r.returncode:
        raise RuntimeError(f"git {' '.join(args[:2])}: {(r.stderr or r.stdout).strip()[-400:]}")
    return r.stdout.strip()


def _ensure_repo():
    WORK.mkdir(parents=True, exist_ok=True)
    if not (WORK / ".git").exists():
        if not REPO_URL:
            raise RuntimeError("WERKSTATT_REPO ist nicht gesetzt")
        git("clone", REPO_URL, ".")
    git("fetch", "origin", "--prune")


def _fresh_main():
    """Arbeitskopie sauber auf origin/main setzen (Agent-Reste verwerfen)."""
    _ensure_repo()
    git("reset", "--hard")
    git("clean", "-fdq", "-e", "build/")
    git("checkout", "-B", MAIN, f"origin/{MAIN}")


def _numstat(base: str, branch: str) -> list[dict]:
    out = git("diff", "--numstat", f"{base}...{branch}")
    files = []
    for line in out.splitlines():
        a, d, p = line.split("\t", 2)
        files.append({"path": p, "add": int(a) if a.isdigit() else 0, "del": int(d) if d.isdigit() else 0})
    return files


# ------------------------------------------------------------------ opencode

def _oc(method: str, path: str, timeout: float = 30, **kw):
    r = httpx.request(method, OPENCODE + path, params={"directory": str(WORK)}, timeout=timeout, **kw)
    r.raise_for_status()
    return r.json() if r.content else None


def _describe(part: dict) -> str | None:
    """opencode-Werkzeugaufruf als kurze deutsche Statuszeile."""
    st = part.get("state") or {}
    tool, inp = part.get("tool", ""), st.get("input") or {}
    path = inp.get("filePath") or inp.get("path") or ""
    if path.startswith(str(WORK)):
        path = path[len(str(WORK)):].lstrip("/")
    if st.get("status") == "error":
        return f"Werkzeug {tool} fehlgeschlagen: {str(st.get('error', ''))[:120]}"
    if st.get("status") != "running":
        return None
    if tool == "read":
        return f"liest {path}"
    if tool == "write":
        return f"schreibt {path}"
    if tool in ("edit", "patch", "multiedit"):
        return f"ändert {path}"
    if tool == "bash":
        return f"führt aus: {str(inp.get('command', ''))[:100]}"
    if tool in ("grep", "glob"):
        return f"sucht {inp.get('pattern', '')}"
    if tool == "list":
        return f"sieht sich {path or 'den Ordner'} an"
    if tool == "todowrite":
        todos = inp.get("todos") or []
        return "plant: " + "; ".join(str(x.get("content", "")) for x in todos[:3])[:150]
    return f"{tool}"


class _EventBus:
    """Eine dauerhafte Verbindung zu opencodes /event für alle Leser (Aufträge, Verbindungstest).
    opencode (1.19) hält für rund 45 s komplett an, auch /global/health, wenn ein Client /event trennt –
    deshalb nie trennen, sondern die Ereignisse hier an die Abonnenten verteilen. Nur wenn opencode selbst
    die Verbindung beendet (Neustart), wird neu verbunden."""

    def __init__(self):
        self._subs: dict[int, tuple[str, object]] = {}
        self._n = 0
        self._mx = threading.Lock()
        self.connected = threading.Event()
        self._thread: threading.Thread | None = None

    def start(self):
        with self._mx:
            if self._thread is None or not self._thread.is_alive():
                self._thread = threading.Thread(target=self._run, daemon=True, name="opencode-events")
                self._thread.start()

    def subscribe(self, sid: str, cb, wait: float = 5) -> int:
        """cb(ev) für Ereignisse der Sitzung sid; wartet bis zu wait s auf die Verbindung."""
        self.start()
        with self._mx:
            self._n += 1
            self._subs[self._n] = (sid, cb)
            token = self._n
        self.connected.wait(wait)
        return token

    def unsubscribe(self, token: int):
        with self._mx:
            self._subs.pop(token, None)

    def _dispatch(self, ev: dict):
        sid = (ev.get("properties") or {}).get("sessionID")
        if not sid:
            return
        with self._mx:
            cbs = [cb for s, cb in self._subs.values() if s == sid]
        for cb in cbs:
            try:
                cb(ev)
            except Exception:  # noqa: BLE001 – ein fehlerhafter Leser darf die Verbindung nicht beenden
                pass

    def _run(self):
        while True:
            try:
                with httpx.stream("GET", OPENCODE + "/event", params={"directory": str(WORK)},
                                  timeout=httpx.Timeout(10, read=None)) as r:
                    r.raise_for_status()
                    self.connected.set()
                    for line in r.iter_lines():
                        if not line.startswith("data:"):
                            continue
                        try:
                            ev = json.loads(line[5:])
                        except ValueError:
                            continue
                        self._dispatch(ev)
            except Exception:  # noqa: BLE001 – opencode startet neu oder ist noch nicht da
                pass
            self.connected.clear()
            time.sleep(1)


_events = _EventBus()


def _task_event_handler(t: dict):
    """Ereignisse von opencode als Statuszeilen an die Aufgabe hängen."""
    seen: set[str] = set()

    def handle(ev: dict):
        props = ev.get("properties") or {}
        if ev.get("type") == "message.part.updated":
            part = props.get("part") or {}
            if part.get("type") == "tool":
                text = _describe(part)
                key = f"{part.get('id')}:{(part.get('state') or {}).get('status')}"
                if text and key not in seen:
                    seen.add(key)
                    _log(t, text)
        elif ev.get("type") == "session.error":
            err = props.get("error") or {}
            _log(t, "Fehler beim Modell: " + str((err.get("data") or {}).get("message") or err)[:200]
                 + f" – {LLM_HINT}")
        elif (msg := _event_problem(ev)) and msg not in seen:
            seen.add(msg)
            _log(t, "Modell: " + msg)
    return handle


def _stop_agent(sid: str):
    """Laufende opencode-Sitzung abbrechen und kurz warten, bis sie keine Dateien mehr schreibt."""
    try:
        _oc("POST", f"/session/{sid}/abort", timeout=10)
    except Exception:  # noqa: BLE001 – opencode nicht erreichbar: nichts mehr anzuhalten
        return
    time.sleep(2)


def _session_exists(sid: str) -> bool:
    try:
        _oc("GET", f"/session/{sid}", timeout=10)
    except httpx.HTTPStatusError as e:
        return e.response.status_code != 404
    except httpx.HTTPError:  # opencode gerade nicht erreichbar: die eigentliche Anfrage meldet den Fehler
        pass
    return True


def _ask_agent(t: dict, text: str, agent: str | None = None) -> str:
    """Auftrag an opencode schicken und warten, bis der Agent fertig ist. Liefert seine Zusammenfassung.
    agent="plan": opencodes Plan-Agent, der nur liest und nichts ändert (Planmodus)."""
    sid = t.get("session")
    if sid and not _session_exists(sid):
        # opencode hält Sitzungen nur bis zum Neustart des Containers (z. B. nach einem Update)
        _log(t, "frühere Agenten-Sitzung ist nach einem Neustart weg – neue Sitzung mit dem Stand des Zweigs")
        sid = None
        text = ("Du setzt eine frühere Arbeit fort, kennst den Verlauf aber nicht. Der bisherige Stand liegt im "
                f"aktuellen Git-Zweig: sieh dir zuerst `git status`, `git log --oneline -5` und `git diff {MAIN}...HEAD --stat` "
                f"an (jeweils ein eigener Aufruf). {SHELL_HINT}"
                f"\n\nUrsprünglicher Auftrag:\n{t.get('text', '')}\n\n{text}")
    if not sid:
        sid = _oc("POST", "/session", json={"title": f"Werkstatt #{t['id']}: {t['title'][:60]}"})["id"]
        with _lock:
            t["session"] = sid
        _save()
    _current["session"] = sid
    stop = threading.Event()
    # erst zuhören, dann den Auftrag schicken – sonst fehlen die ersten Schritte
    token = _events.subscribe(sid, _task_event_handler(t))
    t0 = time.time()

    def heartbeat():  # lange Läufe: alle 10 min ein Lebenszeichen mit verbleibender Zeit
        while not stop.wait(600):
            mins = int((time.time() - t0) // 60)
            _log(t, f"arbeitet seit {mins} min (Zeitlimit {TIMEOUT // 60} min)")
    threading.Thread(target=heartbeat, daemon=True).start()
    try:
        body = {"parts": [{"type": "text", "text": text}]}
        if agent:
            body["agent"] = agent
        res = _oc("POST", f"/session/{sid}/message", timeout=TIMEOUT, json=body)
    except httpx.TimeoutException:
        # Agent anhalten, sonst arbeitet er im Hintergrund weiter und stört den nächsten Auftrag
        _stop_agent(sid)
        saved = _commit_agent_work(t, f"Werkstatt #{t['id']}: Zwischenstand nach Zeitlimit")
        raise RuntimeError(f"Zeitlimit von {TIMEOUT // 60} min erreicht"
                           + (" – Zwischenstand gesichert" if saved else "")
                           + ". Mit „Nachbessern“ (z. B. „mach weiter“) fortsetzen oder den Auftrag kleiner fassen.")
    finally:
        time.sleep(0.3)
        stop.set()
        _events.unsubscribe(token)
    info = (res or {}).get("info") or {}
    if info.get("error"):
        err = info["error"]
        raise RuntimeError("Agent: " + str((err.get("data") or {}).get("message") or err.get("name") or err)[:300])
    texts = [p.get("text", "") for p in (res or {}).get("parts", []) if p.get("type") == "text"]
    return "\n".join(x for x in texts if x).strip()


# ------------------------------------------------------------------ Prüfungen

def _check_script() -> Path:
    """check.sh immer vom Stand main – der Agent kann die Prüfungen auf seinem Zweig nicht abschwächen."""
    script = DATA / "check-main.sh"
    script.write_text(git("show", f"origin/{MAIN}:werkstatt/check.sh") + "\n", encoding="utf-8")
    script.chmod(0o755)
    return script


def _run_checks(t: dict, out: Path) -> bool:
    _set(t, "prüft", "Prüfungen laufen")
    script = _check_script()
    env = dict(os.environ, WERKSTATT_BUILD=str(DATA / "build"))
    if STAGES:
        env["WERKSTATT_STAGES"] = STAGES
    checks = []
    with _lock:
        t["checks"] = checks
    proc = subprocess.Popen([str(script), str(WORK), str(out)], cwd=WORK, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    _current["proc"] = proc
    deadline = time.time() + TIMEOUT
    for line in proc.stdout:
        line = line.strip()
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if not isinstance(r, dict) or "stage" not in r:
            continue
        with _lock:
            checks.append({"stage": r["stage"], "ok": bool(r.get("ok")), "secs": r.get("secs", 0)})
            if not r.get("ok"):
                t["check_log"] = str(r.get("log", ""))[-1500:]
        _log(t, f"Prüfung {r['stage']}: {'bestanden' if r.get('ok') else 'fehlgeschlagen'} ({r.get('secs', 0)} s)")
        if time.time() > deadline:
            proc.kill()
    rc = proc.wait()
    _current["proc"] = None
    return rc == 0 and bool(checks) and all(c["ok"] for c in checks)


_main_ok: set[tuple[str, str]] = set()  # (Commit von main, Stufen), die dort schon bestanden haben


def _main_fails_too(t: dict, stages: list[str]) -> bool:
    """Gegenprobe: dieselben Stufen auf main ohne die Änderungen des Auftrags. Scheitern sie dort auch, liegt der
    Fehler an der Werkstatt-Umgebung (Rechte, Werkzeuge, Netz) und nicht am Auftrag – dann nicht nachbessern lassen.
    Nur Erfolge werden gemerkt: ist die Umgebung repariert, besteht main beim nächsten Mal."""
    try:
        sha = git("rev-parse", f"origin/{MAIN}")
        key = (sha, ",".join(stages))
        if key in _main_ok:
            return False
        _log(t, f"Gegenprobe: Prüfung {stages[-1]} auf {MAIN} ohne die Änderungen")
        wt = DATA / "main-check"
        if (wt / ".git").exists():
            git("checkout", "-q", "--force", "--detach", sha, cwd=wt)
            git("clean", "-q", "-fdx", "-e", "build", cwd=wt)
        else:
            shutil.rmtree(wt, ignore_errors=True)
            git("worktree", "prune")
            git("worktree", "add", "-q", "--force", "--detach", str(wt), sha)
        out = RUNS / "main-check"
        shutil.rmtree(out, ignore_errors=True)
        env = dict(os.environ, WERKSTATT_BUILD=str(DATA / "build-main"), WERKSTATT_STAGES=",".join(stages))
        proc = subprocess.Popen([str(_check_script()), str(wt), str(out)], cwd=wt, env=env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        _current["proc"] = proc
        try:
            res = [json.loads(x) for x in proc.communicate(timeout=TIMEOUT)[0].splitlines() if x.startswith("{")]
        except subprocess.TimeoutExpired:
            proc.kill()
            return False
        finally:
            _current["proc"] = None
        ok = proc.returncode == 0 and bool(res) and all(r.get("ok") for r in res if isinstance(r, dict))
        if ok:
            _main_ok.add(key)
        _log(t, f"Gegenprobe auf {MAIN}: {'bestanden – Fehler kommt aus dem Auftrag' if ok else 'auch dort fehlgeschlagen'}")
        return not ok
    except Exception as e:  # Gegenprobe selbst kaputt: wie bisher den Agenten nachbessern lassen
        _log(t, f"Gegenprobe nicht möglich: {e}")
        return False


# ------------------------------------------------------------------ Abläufe

SHELL_HINT = ("Shell nur für die in AGENTS.md erlaubten Befehle; einen abgelehnten Befehl nicht umformuliert wiederholen, sondern die Dateiwerkzeuge oder werkstatt/quick-check.sh nehmen.")


def _prompt(t: dict) -> str:
    return (f"Auftrag vom Gerät (Werkstatt #{t['id']}):\n{t['text']}\n\n"
            "Halte dich an AGENTS.md. Ändere nur, was für den Auftrag nötig ist, ergänze passende Tests und "
            "prüfe mit werkstatt/quick-check.sh (Kern) bzw. werkstatt/quick-check.sh hub (Hub). "
            f"{SHELL_HINT} Fasse am Ende auf Deutsch in zwei, drei Sätzen zusammen.")


def _plan_prompt(t: dict) -> str:
    return (f"Auftrag vom Gerät (Werkstatt #{t['id']}), zunächst nur planen:\n{t['text']}\n\n"
            "Halte dich an AGENTS.md. Sieh dir den Code an und ändere noch nichts. Schreibe einen kurzen Plan auf "
            "Deutsch: was du änderst (Dateien), wie du es testest und was offen ist. Höchstens 12 Zeilen, als Liste. "
            f"{SHELL_HINT}")


def _discard_changes():
    """Planmodus ändert nichts: falls der Agent doch etwas geschrieben hat, verwerfen."""
    if git("status", "--porcelain"):
        git("reset", "-q", "--hard")
        git("clean", "-qfd", "-e", "build")
        return True
    return False


def plan_task(t: dict, wish: str = ""):
    """Planmodus: der Agent liest nur und schlägt vor; umgesetzt wird erst nach „Umsetzen“."""
    _fresh_main()
    git("checkout", "-B", t["branch"], f"origin/{MAIN}")
    with _lock:
        t["phase"] = "plan"
    if wish:
        _set(t, "arbeitet", "überarbeitet den Plan")
        _log(t, f"Planänderung: {wish[:200]}")
        text = (f"Änderungswunsch zum Plan von Werkstatt #{t['id']}:\n{wish}\n\n"
                "Überarbeite den Plan entsprechend. Ändere noch keine Dateien. Gib den ganzen Plan neu aus.")
    else:
        _set(t, "arbeitet", "Agent plant")
        text = _plan_prompt(t)
    plan = _ask_agent(t, text, agent="plan")
    if _current["abort"]:
        return
    if _discard_changes():
        _log(t, "Änderungen aus dem Planen verworfen (im Planmodus wird nichts geändert)")
    with _lock:
        t["plan"] = plan or "(kein Plan erhalten)"
        t["summary"] = t["plan"]
    _set(t, "geplant", "Umsetzen oder Plan ändern")
    git("checkout", "-q", MAIN)


def build_plan(t: dict):
    """Freigegebenen Plan umsetzen: gleiche Sitzung, jetzt mit dem Agenten, der schreiben darf."""
    _fresh_main()
    git("checkout", "-B", t["branch"], f"origin/{MAIN}")
    with _lock:
        t["phase"] = "build"
    _set(t, "arbeitet", "setzt den Plan um")
    _log(t, "Plan freigegeben")
    summary = _ask_agent(t, "Der Plan ist freigegeben. Setze ihn jetzt um.\n\n" + _prompt(t), agent="build")
    t["summary"] = summary
    if _current["abort"]:
        return
    if not _commit_agent_work(t, f"Werkstatt #{t['id']}: {t['title']}\n\n{t['text']}"):
        with _lock:
            t["files"] = []
        _set(t, "fehlgeschlagen", "Keine Änderung – siehe Antwort des Agenten")
        return
    if _evaluate(t):
        _publish_preview(t)
        _set(t, "bereit", "Prüfungen bestanden")
    git("checkout", "-q", MAIN)


def _commit_agent_work(t: dict, msg: str) -> bool:
    # Build-Ordner sind per .gitignore ausgeschlossen. Ein Pfadausschluss wie ":(exclude)build" lässt git add
    # scheitern, sobald der (ignorierte) Ordner existiert – daher alles hinzufügen und build/ sicherheitshalber
    # wieder austragen, falls es jemand nicht ignoriert.
    git("add", "-A")
    git("reset", "-q", "--", "build")
    if not git("status", "--porcelain", "--untracked-files=no"):
        return False
    git("commit", "-q", "-m", msg)
    return True


def _evaluate(t: dict) -> bool:
    """Diff erfassen, Grenzen prüfen, Prüfungen laufen lassen (mit einmaligem automatischem Nachbessern)."""
    files = _numstat(f"origin/{MAIN}", t["branch"])
    lines = sum(f["add"] + f["del"] for f in files)
    with _lock:
        t["files"] = files
        t["tests_changed"] = any(f["path"].startswith(TEST_PATHS) for f in files)
    if not files:
        _set(t, "fehlgeschlagen", "Keine Änderung")
        return False
    if lines > MAX_LINES:
        _set(t, "fehlgeschlagen", f"Zu groß: {lines} Zeilen (höchstens {MAX_LINES})")
        return False
    out = RUNS / t["id"]
    shutil.rmtree(out, ignore_errors=True)
    with _lock:
        t["env_error"] = False
    for attempt in range(AUTO_FIX + 1):
        if _run_checks(t, out):
            return True
        if _current["abort"]:
            break
        failed = next((c["stage"] for c in t["checks"] if not c["ok"]), "?")
        if _main_fails_too(t, [c["stage"] for c in t["checks"]]):
            with _lock:
                t["env_error"] = True
            _set(t, "fehlgeschlagen", f"Umgebungsfehler: Prüfung {failed} scheitert auch auf {MAIN} – "
                                      "liegt an der Werkstatt, nicht am Auftrag")
            return False
        if attempt == AUTO_FIX:
            break
        _set(t, "arbeitet", f"bessert nach ({failed})")
        _log(t, f"Prüfung {failed} fehlgeschlagen – Agent bessert nach")
        summary = _ask_agent(t, f"Die Prüfung „{failed}“ ist fehlgeschlagen. Ende des Logs:\n```\n"
                                f"{t.get('check_log', '')}\n```\nBitte behebe den Fehler, ohne Tests abzuschwächen.")
        if summary:
            t["summary"] = summary
        _commit_agent_work(t, f"Werkstatt #{t['id']}: Nachbesserung")
        with _lock:
            t["files"] = _numstat(f"origin/{MAIN}", t["branch"])
            t["tests_changed"] = any(f["path"].startswith(TEST_PATHS) for f in t["files"])
    failed = next((c["stage"] for c in t.get("checks", []) if not c["ok"]), "")
    _set(t, "fehlgeschlagen", f"Prüfung {failed} fehlgeschlagen" if failed else "Prüfungen fehlgeschlagen")
    return False


def _publish_preview(t: dict):
    src = RUNS / t["id"] / "wasm"
    if not src.is_dir():
        return
    VORSCHAU.mkdir(parents=True, exist_ok=True)
    # Zwischenstand IN der Vorschau anlegen, nicht daneben: der Elternordner
    # (/hubdata, Volume des Hubs) gehört root und ist für uns nicht beschreibbar.
    tmp = VORSCHAU / ".neu"
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(src, tmp)
    (tmp / "werkstatt.json").write_text(json.dumps({"task": t["id"], "title": t["title"]}, ensure_ascii=False))
    # Inhalt austauschen (VORSCHAU selbst kann ein Volume sein und darf nicht verschwinden)
    for p in VORSCHAU.iterdir():
        if p == tmp:
            continue
        shutil.rmtree(p) if p.is_dir() else p.unlink()
    for p in tmp.iterdir():
        shutil.move(str(p), VORSCHAU / p.name)
    tmp.rmdir()
    with _lock:
        for other in _tasks.values():
            other["preview"] = other is t
    _log(t, "Vorschau im virtuellen Gerät bereit")


def run_task(t: dict, base_ref: str | None = None):
    _fresh_main()
    git("checkout", "-B", t["branch"], f"origin/{MAIN}")
    if t.get("kind") == "revert":
        _set(t, "arbeitet", "nimmt Änderung zurück")
        git("revert", "--no-edit", f"{t['revert_from']}..{t['revert_to']}")
        _log(t, "Änderung zurückgenommen")
        t["summary"] = f"Nimmt Aufgabe #{t['revert_of']} zurück."
    else:
        _set(t, "arbeitet", "Agent arbeitet")
        summary = _ask_agent(t, _prompt(t))
        t["summary"] = summary
        if _current["abort"]:
            return
        if not _commit_agent_work(t, f"Werkstatt #{t['id']}: {t['title']}\n\n{t['text']}"):
            with _lock:
                t["files"] = []
            _set(t, "fehlgeschlagen", "Keine Änderung – siehe Antwort des Agenten")
            return
    if _evaluate(t):
        _publish_preview(t)
        _set(t, "bereit", "Prüfungen bestanden")
    git("checkout", "-q", MAIN)


def nachbessern(t: dict, text: str):
    _fresh_main()
    git("checkout", "-q", t["branch"])
    _set(t, "arbeitet", "bessert nach")
    _log(t, f"Nachbessern: {text[:200]}")
    if t.get("kind") == "revert" or not t.get("session"):
        t["session"] = None
    summary = _ask_agent(t, f"Nachbesserung zu Werkstatt #{t['id']}:\n{text}")
    if summary:
        t["summary"] = summary
    if _current["abort"]:
        return
    _commit_agent_work(t, f"Werkstatt #{t['id']}: Nachbesserung\n\n{text}")
    if _evaluate(t):
        _publish_preview(t)
        _set(t, "bereit", "Prüfungen bestanden")
    git("checkout", "-q", MAIN)


def accept(t: dict):
    _fresh_main()
    old_main = git("rev-parse", f"origin/{MAIN}")
    git("checkout", "-q", t["branch"])
    _set(t, "übernimmt", "Zweig auf aktuellen Stand bringen")
    r = subprocess.run(["git", "rebase", f"origin/{MAIN}"], cwd=WORK, env=_git_env(), capture_output=True, text=True)
    if r.returncode:
        git("rebase", "--abort", check=False)
        _set(t, "fehlgeschlagen", "Konflikt mit neuerem Stand – bitte Aufgabe neu stellen")
        return
    # Version erhöhen (nur über das Skript), dann alles noch einmal prüfen – inklusive Firmware-Build
    bump = WORK / "tools" / "bump_version.py"
    version = ""
    if bump.is_file():
        version = subprocess.run(["python3", str(bump), "patch", "--notes", t["title"]], cwd=WORK,
                                 capture_output=True, text=True, check=True).stdout.strip().splitlines()[-1]
        git("commit", "-q", "-am", f"{version}: {t['title']} (Werkstatt #{t['id']})")
        _log(t, f"Version {version}")
    out = RUNS / t["id"]
    shutil.rmtree(out, ignore_errors=True)
    if not _run_checks(t, out):
        failed = next((c["stage"] for c in t["checks"] if not c["ok"]), "")
        git("checkout", "-q", MAIN)
        _set(t, "fehlgeschlagen", f"Prüfung {failed} vor dem Übernehmen fehlgeschlagen")
        return
    _set(t, "übernimmt", "Übernehmen nach main")
    git("checkout", "-q", MAIN)
    git("merge", "--ff-only", "-q", t["branch"])
    new_main = git("rev-parse", "HEAD")
    if PUSH:
        git("push", "-q", "origin", MAIN)
        git("push", "-q", "origin", "--delete", t["branch"], check=False)
        _log(t, "Nach main übernommen und gepusht")
    with _lock:
        t["merged"] = {"from": old_main, "to": new_main}
        t["version"] = version
    _publish_preview(t)
    _publish_firmware(t, out, version)
    _set(t, "übernommen", f"Version {version}" if version else "Übernommen")


def _publish_firmware(t: dict, out: Path, version: str):
    image = out / "firmware" / "owui-ink.bin"
    if not version or not image.is_file():
        _log(t, "Keine Firmware gebaut – kein Update fürs Gerät")
        return
    if not _signing():
        _log(t, "Kein Signaturschlüssel – Update nur im virtuellen Gerät")
        return
    key = ["--key", OTA_KEY_FILE] if OTA_KEY_FILE and Path(OTA_KEY_FILE).is_file() else []  # sonst OTA_SIGNING_KEY
    r = subprocess.run(["python3", "tools/ota/ota_sign.py", "sign", str(image), "--version", version, *key,
                        "--publish", str(FIRMWARE), "--notes", t["title"]],
                       cwd=WORK, capture_output=True, text=True)
    if r.returncode:
        _log(t, "Signieren fehlgeschlagen: " + (r.stderr or r.stdout).strip()[-200:])
        return
    with _lock:
        t["firmware"] = version
    _log(t, f"Firmware {version} signiert – das Gerät findet sie als Update")


def _signing() -> bool:
    return bool((OTA_KEY_FILE and Path(OTA_KEY_FILE).is_file()) or len(os.environ.get("OTA_SIGNING_KEY", "")) == 64)


def discard(t: dict):
    _fresh_main()
    git("branch", "-D", t["branch"], check=False)
    if PUSH:
        git("push", "-q", "origin", "--delete", t["branch"], check=False)
    _set(t, "verworfen", "")


def _worker():
    while True:
        tid, action, args = _jobs.get()
        t = _tasks.get(tid)
        if not t:
            continue
        _current.update(task=tid, session=None, abort=False, proc=None)
        try:
            if action != "discard" and t["state"] != "wartet":
                continue  # inzwischen abgebrochen oder verworfen
            {"run": lambda: run_task(t), "plan": lambda: plan_task(t), "approve": lambda: build_plan(t),
             "message": lambda: (plan_task(t, args["text"]) if t.get("phase") == "plan" else nachbessern(t, args["text"])),
             "accept": lambda: accept(t), "discard": lambda: discard(t)}[action]()
        except Exception as e:  # noqa: BLE001 – jeder Fehler landet sichtbar an der Aufgabe
            if _current["abort"]:
                _set(t, "fehlgeschlagen", "Abgebrochen")
            else:
                _log(t, f"Fehler: {e}")
                _set(t, "fehlgeschlagen", str(e)[:160])
            try:
                git("rebase", "--abort", check=False)
                git("checkout", "-qf", MAIN, check=False)
            except Exception:  # noqa: BLE001
                pass
        finally:
            if _current["abort"] and t["state"] not in ("fehlgeschlagen", "verworfen"):
                _set(t, "fehlgeschlagen", "Abgebrochen")
            _current.update(task=None, session=None, abort=False, proc=None)
            _save()


# ------------------------------------------------------------------ HTTP

def _auth(request: Request):
    if TOKEN and request.headers.get("authorization", "") != f"Bearer {TOKEN}":
        raise HTTPException(401, "Nicht angemeldet")


def _actions(t: dict) -> list[str]:
    s = t["state"]
    if s in ("wartet", "arbeitet", "prüft"):
        return ["abort"]
    if s == "geplant":
        return ["approve", "message", "discard"]
    if s == "bereit":
        return ["accept", "message", "discard"]
    if s == "fehlgeschlagen":
        return ["message", "discard"] if t.get("branch_exists", True) else ["discard"]
    if s == "übernommen":
        return [] if t.get("reverted_by") else ["revert"]
    return []


def _short(t: dict) -> dict:
    return {"id": t["id"], "title": t["title"], "state": t["state"], "detail": t.get("detail", ""),
            "updated": t.get("updated", 0), "kind": t.get("kind", "task"), "seq": t.get("seq", 0)}


def _full(t: dict, log_lines: int = 60) -> dict:
    d = _short(t)
    files = t.get("files") or []
    d.update({
        "text": t.get("text", ""), "branch": t.get("branch", ""), "summary": t.get("summary", ""),
        "plan": t.get("plan", ""), "phase": t.get("phase", ""),
        "files": files[:40], "files_total": len(files),
        "add": sum(f["add"] for f in files), "del": sum(f["del"] for f in files),
        "checks": t.get("checks") or [], "tests_changed": bool(t.get("tests_changed")),
        "preview": bool(t.get("preview")), "version": t.get("version", ""), "firmware": t.get("firmware", ""),
        "log": [x["text"] for x in (t.get("log") or [])[-log_lines:]], "actions": _actions(t),
        "check_log": t.get("check_log", "") if t["state"] == "fehlgeschlagen" else "",
        "env_error": bool(t.get("env_error")) and t["state"] == "fehlgeschlagen",
    })
    return d


def _get(tid: str) -> dict:
    t = _tasks.get(tid)
    if not t:
        raise HTTPException(404, "Unbekannte Aufgabe")
    return t


def _agent_ok() -> bool:
    try:
        return httpx.get(OPENCODE + "/global/health", timeout=5).status_code == 200  # während einer Antwort langsamer
    except httpx.HTTPError:
        return False


def _startup():
    print(f"Werkstatt {SERVICE_VERSION or '(Version unbekannt)'}", flush=True)
    DATA.mkdir(parents=True, exist_ok=True)
    RUNS.mkdir(parents=True, exist_ok=True)
    _load()
    threading.Thread(target=_worker, daemon=True).start()
    _events.start()


@app.get("/status")
def status():
    agent = _agent_ok()   # außerhalb der Sperre: bis 5 s, soll andere Anfragen nicht aufhalten
    with _lock:
        return {"ok": True, "agent": agent, "agent_log": "" if agent else _agent_log_tail(), "model": _llm()["model"], "busy": _current["task"],
                "queue": _jobs.qsize(), "secret_warning": bool(os.environ.get("WERKSTATT_SECRET_WARNING")),
                "signing": _signing(), "version": SERVICE_VERSION}


LLM_HINT = ("Adresse (mit /api), Modell und Schlüssel unter „Modell-Verbindung“ im Hub prüfen "
            "(oder WERKSTATT_LLM_URL, WERKSTATT_MODEL, WERKSTATT_LLM_KEY im Werkstatt-Stack)")
SLOW_DIRECT = 30   # s: direkte Mini-Antwort langsamer → Server ausgelastet
SLOW_HINT = ("Die Verbindung stimmt, das Modell ist nur langsam – Server ausgelastet oder Modell wird geladen. "
             "Später erneut testen; echte Aufträge haben 30 min Zeit")
AGENT_RESTART_WAIT = float(os.environ.get("WERKSTATT_RESTART_WAIT", "3"))   # 0 = nicht auf Neustart warten (Tests)
AGENT_WAIT = float(os.environ.get("WERKSTATT_AGENT_WAIT", "45"))
CHECK_TIMEOUT = int(os.environ.get("WERKSTATT_CHECK_TIMEOUT", "180"))


def _llm() -> dict:
    llmcfg.DATA = DATA
    return llmcfg.effective()


def _llm_headers(key: str) -> dict:
    return {"Authorization": f"Bearer {key}"} if key else {}


def _err_text(r: httpx.Response) -> str:
    try:
        d = r.json()
        e = d.get("detail") or d.get("error") or d
        if isinstance(e, dict):
            e = e.get("message") or e
        return f"HTTP {r.status_code}: {str(e)[:200]}"
    except ValueError:
        return f"HTTP {r.status_code}: {r.text[:200]}"


def _list_models(url: str, key: str) -> list[str]:
    """Modell-IDs von OpenWebUI; wirft httpx-Fehler bzw. RuntimeError mit lesbarer Meldung."""
    r = httpx.get(url + "/models", headers=_llm_headers(key), timeout=15)
    if r.status_code in (401, 403):
        raise PermissionError(_err_text(r))
    if r.status_code != 200:
        raise RuntimeError(_err_text(r))
    try:
        data = r.json()
    except ValueError:
        raise RuntimeError("Antwort ist kein JSON – stimmt die Adresse (mit /api am Ende)?")
    items = data.get("data") if isinstance(data, dict) else data
    if not isinstance(items, list):
        raise RuntimeError("Keine Modell-Liste – stimmt die Adresse (mit /api am Ende)?")
    return [str(m.get("id")) for m in items if isinstance(m, dict) and m.get("id")]


def _event_problem(ev: dict) -> str | None:
    """Fehler oder Wiederholung aus einem opencode-Ereignis als Text."""
    props = ev.get("properties") or {}
    if ev.get("type") == "session.error":
        err = props.get("error") or {}
        return str((err.get("data") or {}).get("message") or err.get("name") or err)[:300]
    if ev.get("type") == "session.status":
        st = props.get("status") or {}
        if st.get("type") == "retry":
            return f"Wiederholung {st.get('attempt', '?')}: {str(st.get('message') or '')[:300]}"
    return None


@app.post("/check")
def check_connection(request: Request):
    """Verbindungstest in Schritten: Adresse → Schlüssel → Modell → Antwort direkt → Antwort über den Agenten."""
    _auth(request)
    with _lock:
        if _current["task"]:
            raise HTTPException(409, "Die Werkstatt arbeitet gerade an einem Auftrag – Test danach wiederholen")
    cfg = _llm()
    url, model, key = cfg["url"], cfg["model"], cfg["key"]
    steps: list[dict] = []

    def done(ok: bool, error: str = "", hint: str = LLM_HINT, **extra):
        out = {"ok": ok, "model": model, "url": url, "steps": steps, **extra}
        if not ok:
            out["error"], out["hint"] = error, hint
        return out

    def step(name: str, ok: bool, detail: str = "", t0: float | None = None):
        steps.append({"name": name, "ok": ok, "detail": detail,
                      **({"seconds": round(time.time() - t0, 1)} if t0 is not None else {})})

    if not url or not model:
        step("Einstellungen", False, "Adresse oder Modell fehlt")
        return done(False, "Adresse oder Modell fehlt")
    # 1–3: direkt an OpenWebUI
    t0 = time.time()
    try:
        ids = _list_models(url, key)
        step("Adresse", True, url, t0)
        step("Schlüssel", True, "angenommen" if key else "ohne Schlüssel")
    except PermissionError as e:
        step("Adresse", True, url, t0)
        step("Schlüssel", False, str(e))
        return done(False, "Schlüssel abgelehnt: " + str(e))
    except RuntimeError as e:
        step("Adresse", False, str(e), t0)
        return done(False, str(e))
    except httpx.HTTPError as e:
        step("Adresse", False, f"nicht erreichbar ({type(e).__name__})", t0)
        return done(False, f"OpenWebUI unter {url} nicht erreichbar ({type(e).__name__})")
    if model not in ids:
        near = [i for i in ids if model.lower()[:6] in i.lower()][:5] or ids[:8]
        step("Modell", False, "nicht in der Liste. Verfügbar u. a.: " + ", ".join(near))
        return done(False, f"Modell „{model}“ gibt es dort nicht (oder das Konto darf es nicht nutzen)", models=ids[:50])
    step("Modell", True, model)
    t0 = time.time()
    try:
        r = httpx.post(url + "/chat/completions", headers=_llm_headers(key), timeout=CHECK_TIMEOUT, json={
            "model": model, "stream": False, "max_tokens": 32,
            "messages": [{"role": "user", "content": "Antworte nur mit dem Wort OK."}]})
        if r.status_code != 200:
            step("Antwort direkt", False, _err_text(r), t0)
            return done(False, "Modell antwortet mit Fehler: " + _err_text(r))
        direct_s = time.time() - t0
        step("Antwort direkt", True, "langsam – Server ausgelastet?" if direct_s > SLOW_DIRECT else "", t0)
    except httpx.TimeoutException:
        step("Antwort direkt", False, f"keine Antwort in {CHECK_TIMEOUT} s", t0)
        return done(False, f"Das Modell antwortet nicht in {CHECK_TIMEOUT} s", hint=SLOW_HINT)
    except httpx.HTTPError as e:
        step("Antwort direkt", False, type(e).__name__, t0)
        return done(False, f"Verbindung abgebrochen ({type(e).__name__})")
    # 4: über den Agenten, wie ein Auftrag (Plan-Agent, ändert nichts)
    t0 = time.time()
    if not _wait_agent(AGENT_WAIT):   # startet er gerade neu (nach dem Speichern), kurz warten
        log = _agent_log_tail()
        step("Agent", False, "opencode läuft nicht" + (" – letzte Ausgabe unten" if log else ""), t0)
        return done(False, "Agent (opencode) läuft nicht", log=log)
    t0, sid, seen, token = time.time(), None, [], None

    def note(ev: dict):   # Wiederholungen und Fehler von opencode mitschreiben (sonst nur „keine Antwort“)
        msg = _event_problem(ev)
        if msg:
            seen.append(msg)
    try:
        sid = _oc("POST", "/session", json={"title": "Verbindungstest"})["id"]
        token = _events.subscribe(sid, note)
        res = _oc("POST", f"/session/{sid}/message", timeout=CHECK_TIMEOUT, json={
            "agent": "plan", "parts": [{"type": "text", "text": "Antworte nur mit dem Wort OK."}]})
        err = ((res or {}).get("info") or {}).get("error")
        if err:
            msg = str((err.get("data") or {}).get("message") or err.get("name") or err)[:300]
            step("Agent", False, msg, t0)
            return done(False, "Agent: " + msg)
        texts = [p.get("text", "") for p in (res or {}).get("parts", []) if p.get("type") == "text"]
        reply = " ".join(x for x in texts if x).strip()
        if not reply:
            step("Agent", False, "leere Antwort", t0)
            return done(False, "Das Modell hat dem Agenten leer geantwortet (Werkzeugaufrufe unterstützt?)")
        step("Agent", True, reply[:80], t0)
        return done(True, reply=reply[:80], seconds=round(time.time() - t0, 1))
    except httpx.TimeoutException:
        if sid:
            _stop_agent(sid)
        # „Aborted“ o. Ä. ist unser eigener Abbruch nach dem Zeitlimit, keine Ursache
        real = [m for m in seen if "abort" not in m.lower()]
        slow = f"direkte Antwort brauchte {direct_s:.0f} s, " if direct_s > SLOW_DIRECT else ""
        why = f"{slow}mit dem Systemtext des Agenten reichten {CHECK_TIMEOUT} s nicht"
        if real:
            why += f" (zuletzt: {real[-1]})"
        step("Agent", False, f"keine Antwort in {CHECK_TIMEOUT} s", t0)
        return done(False, f"Agent bekommt keine Antwort: {why}", hint=SLOW_HINT)
    except httpx.HTTPError as e:
        step("Agent", False, type(e).__name__, t0)
        return done(False, f"opencode: {type(e).__name__}")
    finally:
        if token:
            _events.unsubscribe(token)
        if sid:
            try:
                _oc("DELETE", f"/session/{sid}", timeout=10)
            except Exception:
                pass


@app.get("/config")
def get_config(request: Request):
    """Modell-Verbindung ohne Schlüssel: nur ob einer gesetzt ist und woher die Werte kommen."""
    _auth(request)
    cfg = _llm()
    st = llmcfg.stack()
    return {"url": cfg["url"], "model": cfg["model"], "key_set": bool(cfg["key"]), "source": cfg["source"],
            "stack": {"url": st["url"], "model": st["model"], "key_set": bool(st["key"])}}


def _agent_started() -> float:
    try:
        return float((DATA / "agent.started").read_text().strip() or 0)
    except (OSError, ValueError):
        return 0.0


def _await_agent_restart(since: float):
    """Warten, bis der Wächter (entrypoint.sh) den Agenten neu gestartet hat und dieser antwortet.
    Erst agent.started abwarten: Der alte Agent antwortet beim Beenden noch kurz."""
    if AGENT_RESTART_WAIT <= 0:
        return
    end = time.time() + 60
    while time.time() < end and _agent_started() < since - 1:
        time.sleep(0.5)
    while time.time() < end and not _agent_ok():
        time.sleep(1)


def _agent_log_tail(lines: int = 15) -> str:
    """Letzte Zeilen der Agenten-Ausgabe, ohne Schlüssel."""
    try:
        with open(DATA / "agent.log", "rb") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - 16000))
            text = f.read().decode("utf-8", "replace")
    except OSError:
        return ""
    key = _llm()["key"]
    if key:
        text = text.replace(key, "***")
    return "\n".join(text.strip().splitlines()[-lines:])


def _wait_agent(seconds: float) -> bool:
    end = time.time() + seconds
    while True:
        if _agent_ok():
            return True
        if time.time() >= end:
            return False
        time.sleep(1)


@app.post("/config")
async def set_config(request: Request):
    """Werte aus dem Hub speichern; leer = Wert aus dem Stack. Der Agent startet danach neu (entrypoint.sh)."""
    _auth(request)
    try:
        body = await request.json()
    except ValueError:
        raise HTTPException(400, "Ungültige Anfrage")
    with _lock:
        if _current["task"]:
            raise HTTPException(409, "Die Werkstatt arbeitet gerade – Änderung danach speichern")
    old = _llm()
    llmcfg.DATA = DATA
    cur = llmcfg.saved()
    url = llmcfg.norm_url(str(body.get("url", cur["url"]) or ""))
    model = str(body.get("model", cur["model"]) or "").strip()
    if url and (msg := llmcfg.check_url(url)):
        raise HTTPException(400, msg)
    if len(model) > 200 or any(c.isspace() for c in model):
        raise HTTPException(400, "Modell-ID ungültig")
    new_key = body.get("key")
    key = cur["key"] if new_key is None else str(new_key).strip()
    if body.get("clear_key"):
        key = ""
    if len(key) > 500 or any(c.isspace() for c in key):
        raise HTTPException(400, "Schlüssel ungültig")
    eff_url = url or llmcfg.stack()["url"]
    eff_key = key or llmcfg.stack()["key"]
    if (new_key is None or not str(new_key).strip()) and eff_key and old["url"] and eff_url \
            and not llmcfg.same_host(eff_url, old["url"]):
        raise HTTPException(400, "Bei einer neuen Adresse bitte den Schlüssel neu eingeben – der bisherige geht nicht "
                                 "an einen anderen Server.")
    since = time.time()
    llmcfg.save({"url": url, "model": model, "key": key})
    await asyncio.to_thread(_await_agent_restart, since)
    return get_config(request)


@app.post("/config/reset")
async def reset_config(request: Request):
    _auth(request)
    with _lock:
        if _current["task"]:
            raise HTTPException(409, "Die Werkstatt arbeitet gerade – danach zurücksetzen")
    llmcfg.DATA = DATA
    since = time.time()
    llmcfg.reset()
    await asyncio.to_thread(_await_agent_restart, since)
    return get_config(request)


@app.post("/models")
async def models(request: Request):
    """Modelle einer (auch noch ungespeicherten) Adresse; den gespeicherten Schlüssel nur an denselben Server."""
    _auth(request)
    try:
        body = await request.json()
    except ValueError:
        body = {}
    cfg = _llm()
    url = llmcfg.norm_url(str(body.get("url") or cfg["url"]))
    if not url or (msg := llmcfg.check_url(url)):
        raise HTTPException(400, msg if url else "Adresse fehlt")
    key = str(body.get("key") or "").strip()
    if not key and cfg["url"] and llmcfg.same_host(url, cfg["url"]):
        key = cfg["key"]
    try:
        ids = await asyncio.to_thread(_list_models, url, key)
    except PermissionError as e:
        raise HTTPException(400, "Schlüssel abgelehnt: " + str(e))
    except RuntimeError as e:
        raise HTTPException(400, str(e))
    except httpx.HTTPError as e:
        raise HTTPException(400, f"{url} nicht erreichbar ({type(e).__name__})")
    return {"models": sorted(ids)}


@app.get("/tasks")
def list_tasks(request: Request, limit: int = 30):
    _auth(request)
    with _lock:
        items = sorted(_tasks.values(), key=lambda t: int(t["id"]), reverse=True)[:max(1, min(limit, 100))]
        return {"tasks": [_short(t) for t in items], "busy": _current["task"],
                "preview": next((t["id"] for t in _tasks.values() if t.get("preview")), None)}


def _enqueue(t: dict, action: str, args: dict | None = None):
    if action != "discard" or _current["task"] == t["id"]:
        _set(t, "wartet", "in der Warteschlange" if _current["task"] else "startet")
    _jobs.put((t["id"], action, args or {}))


@app.post("/tasks")
async def create_task(request: Request):
    _auth(request)
    body = await request.json()
    text = str(body.get("text", "")).strip()
    if not 3 <= len(text) <= 4000:
        raise HTTPException(400, "Auftrag fehlt oder ist zu lang")
    tid = _new_id()
    title = text.splitlines()[0][:80]
    planned = body.get("plan") is True  # Planmodus: erst Plan, umgesetzt wird nach „Umsetzen“
    t = {"id": tid, "title": title, "text": text, "branch": f"werkstatt/{tid}-{_slug(title)}", "kind": "task",
         "state": "wartet", "detail": "", "created": int(time.time()), "updated": int(time.time()), "log": [],
         "phase": "plan" if planned else ""}
    with _lock:
        _tasks[tid] = t
    _log(t, "Aufgabe angelegt (erst planen)" if planned else "Aufgabe angelegt")
    _enqueue(t, "plan" if planned else "run")
    return _full(t)


@app.get("/tasks/{tid}")
def get_task(tid: str, request: Request, log: int = 60):
    _auth(request)
    with _lock:
        return _full(_get(tid), max(1, min(log, 400)))


@app.post("/tasks/{tid}/message")
async def message(tid: str, request: Request):
    _auth(request)
    t = _get(tid)
    text = str((await request.json()).get("text", "")).strip()
    if not text:
        raise HTTPException(400, "Text fehlt")
    if "message" not in _actions(t):
        raise HTTPException(409, "Gerade nicht möglich")
    _enqueue(t, "message", {"text": text[:4000]})
    return _full(t)


@app.post("/tasks/{tid}/approve")
def approve_task(tid: str, request: Request):
    _auth(request)
    t = _get(tid)
    if "approve" not in _actions(t):
        raise HTTPException(409, "Nur geplante Aufgaben lassen sich umsetzen")
    _enqueue(t, "approve")
    return _full(t)


@app.post("/tasks/{tid}/accept")
def accept_task(tid: str, request: Request):
    _auth(request)
    t = _get(tid)
    if "accept" not in _actions(t):
        raise HTTPException(409, "Nur fertige, geprüfte Aufgaben lassen sich übernehmen")
    _enqueue(t, "accept")
    return _full(t)


@app.post("/tasks/{tid}/discard")
def discard_task(tid: str, request: Request):
    _auth(request)
    t = _get(tid)
    if "discard" not in _actions(t):
        raise HTTPException(409, "Gerade nicht möglich")
    _set(t, "verworfen", "")
    _jobs.put((t["id"], "discard", {}))
    return _full(t)


@app.post("/tasks/{tid}/abort")
def abort_task(tid: str, request: Request):
    _auth(request)
    t = _get(tid)
    if t["state"] == "wartet" and _current["task"] != tid:
        _set(t, "fehlgeschlagen", "Abgebrochen")
        return _full(t)
    if _current["task"] != tid:
        raise HTTPException(409, "Läuft nicht")
    _current["abort"] = True
    if _current.get("session"):
        try:
            _oc("POST", f"/session/{_current['session']}/abort", timeout=5)
        except httpx.HTTPError:
            pass
    if _current.get("proc"):
        _current["proc"].kill()
    _log(t, "Abbruch angefordert")
    return _full(t)


@app.post("/revert/{tid}")
def revert(tid: str, request: Request):
    _auth(request)
    src = _get(tid)
    if "revert" not in _actions(src) or not src.get("merged"):
        raise HTTPException(409, "Nur übernommene Aufgaben lassen sich zurücknehmen")
    nid = _new_id()
    title = f"Zurücknehmen: {src['title']}"[:80]
    t = {"id": nid, "title": title, "text": title, "branch": f"werkstatt/{nid}-zuruecknehmen-{src['id']}",
         "kind": "revert", "revert_of": src["id"], "revert_from": src["merged"]["from"],
         "revert_to": src["merged"]["to"], "state": "wartet", "created": int(time.time()), "log": []}
    with _lock:
        _tasks[nid] = t
        src["reverted_by"] = nid
    _log(t, f"Nimmt Aufgabe #{src['id']} zurück")
    _enqueue(t, "run")
    return _full(t)


@app.get("/tasks/{tid}/diff", response_class=PlainTextResponse)
def diff(tid: str, request: Request):
    _auth(request)
    t = _get(tid)
    base = t["merged"]["from"] if t.get("merged") else f"origin/{MAIN}"
    head = t["merged"]["to"] if t.get("merged") else t["branch"]
    try:
        return git("diff", f"{base}...{head}")[:400_000]
    except RuntimeError:
        raise HTTPException(404, "Kein Diff vorhanden")


@app.get("/tasks/{tid}/events")
async def events(tid: str, request: Request):
    """Server-Sent Events: `task` (Kurzfassung bei jeder Änderung) und `line` (neue Statuszeilen)."""
    _auth(request)
    t = _get(tid)
    import asyncio

    async def gen():
        seq, sent = -1, max(0, len(t.get("log") or []) - 20)  # die letzten Zeilen gleich mitschicken
        idle = 0.0
        while not await request.is_disconnected():
            if t.get("seq", 0) != seq:
                seq = t.get("seq", 0)
                log = t.get("log") or []
                sent = min(sent, len(log))
                for x in log[sent:]:
                    yield f"event: line\ndata: {json.dumps({'text': x['text']}, ensure_ascii=False)}\n\n"
                sent = len(log)
                yield f"event: task\ndata: {json.dumps(_short(t), ensure_ascii=False)}\n\n"
                idle = 0.0
            await asyncio.sleep(0.5)
            idle += 0.5
            if idle >= 15:
                yield ": ping\n\n"
                idle = 0.0

    return StreamingResponse(gen(), media_type="text/event-stream", headers={"Cache-Control": "no-cache"})
