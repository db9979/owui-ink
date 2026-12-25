"""Tests für den Werkstatt-Dienst: nachgebauter opencode-Server + lokales Git-Repo als „Gitea“.

  python3 -m unittest discover -s werkstatt/tests
"""
import importlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

ROOT = Path(__file__).resolve().parents[2]


class Stub:
    """opencode-Server im Kleinen: Sessions, Nachricht (führt ein Skript aus), Ereignisse, Abbruch."""
    behaviour = None          # fn(text, directory) -> Zusammenfassung
    events: list = []
    prompts: list = []
    agents: list = []         # gewählter opencode-Agent je Nachricht (None = Standard)
    aborted: list = []
    lost: set = set()         # Sitzungen, die opencode nach einem Neustart nicht mehr kennt
    deleted: list = []        # gelöschte Sitzungen (Verbindungstest)
    model_error = None        # Meldung: Modell antwortet mit Fehler (Verbindungstest)
    event_conns = 0           # geöffnete /event-Verbindungen
    owui_models = ["qwen-neu", "llama-alt"]   # OpenWebUI im Kleinen: /api/models, /api/chat/completions
    owui_key = "sk-agent"
    owui_auth: list = []
    n = 0
    cond = threading.Condition()

    @classmethod
    def emit(cls, sid, tool, status, inp):
        with cls.cond:
            cls.events.append({"type": "message.part.updated", "properties": {"sessionID": sid, "part": {
                "id": f"prt_{len(cls.events)}", "type": "tool", "tool": tool,
                "state": {"status": status, "input": inp}}}})
            cls.cond.notify_all()


class StubHandler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):  # Aufrufer hat aufgegeben (Zeitlimit-Test)
            pass

    def do_GET(self):
        u = urlparse(self.path)
        if u.path == "/api/models":
            Stub.owui_auth.append(self.headers.get("Authorization"))
            if self.headers.get("Authorization") != f"Bearer {Stub.owui_key}":
                return self._json({"detail": "Not authenticated"}, 401)
            return self._json({"data": [{"id": m} for m in Stub.owui_models]})
        if u.path == "/global/health":
            return self._json({"healthy": True})
        if u.path.startswith("/session/") and u.path.count("/") == 2:
            sid = u.path.split("/")[2]
            return self._json({"id": sid}) if sid not in Stub.lost else self._json({}, 404)
        if u.path == "/event":
            Stub.event_conns += 1
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            i = len(Stub.events)
            try:
                while True:
                    with Stub.cond:
                        Stub.cond.wait_for(lambda: len(Stub.events) > i, timeout=1)
                        new = Stub.events[i:]
                        i = len(Stub.events)
                    for ev in new:
                        self.wfile.write(f"data: {json.dumps(ev)}\n\n".encode())
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                return
        self._json({}, 404)

    def do_DELETE(self):
        Stub.deleted.append(urlparse(self.path).path.split("/")[2])
        self._json(True)

    def do_POST(self):
        u = urlparse(self.path)
        n = int(self.headers.get("Content-Length") or 0)
        body = json.loads(self.rfile.read(n) or b"{}")
        directory = parse_qs(u.query).get("directory", [""])[0]
        if u.path == "/api/chat/completions":
            if body.get("model") not in Stub.owui_models:
                return self._json({"detail": "Model not found"}, 404)
            return self._json({"choices": [{"message": {"content": "OK"}}]})
        if u.path == "/session":
            Stub.n += 1
            return self._json({"id": f"ses_{Stub.n}"})
        if u.path.endswith("/abort"):
            Stub.aborted.append(u.path.split("/")[2])
            return self._json(True)
        if u.path.endswith("/message"):
            sid = u.path.split("/")[2]
            if sid in Stub.lost:
                return self._json({"name": "NotFoundError"}, 404)
            text = body["parts"][0]["text"]
            if Stub.model_error:
                return self._json({"info": {"role": "assistant", "error": {
                    "name": "APIError", "data": {"message": Stub.model_error}}}, "parts": []})
            Stub.prompts.append((sid, text))
            Stub.agents.append(body.get("agent"))
            summary = Stub.behaviour(sid, text, Path(directory))
            time.sleep(0.4)  # Ereignisse vor der Antwort ankommen lassen
            return self._json({"info": {"role": "assistant"},
                               "parts": [{"type": "step-start"}, {"type": "text", "text": summary}]})
        self._json({}, 404)


CHECK_STUB = r"""#!/usr/bin/env bash
# Stub für Tests: schlägt fehl, wenn FAIL existiert; legt WASM und Firmware an
SRC=$1; OUT=$2; mkdir -p "$OUT/wasm" "$OUT/firmware"; cd "$SRC"
if [ -f FAIL ]; then echo '{"stage":"ctest","ok":false,"secs":1,"log":"FAIL vorhanden"}'; exit 1; fi
if [ -n "${WERKSTATT_TEST_ENVFAIL:-}" ] && [ -f "$WERKSTATT_TEST_ENVFAIL" ]; then
  echo '{"stage":"ctest","ok":true,"secs":1,"log":""}'
  echo '{"stage":"wasm","ok":false,"secs":1,"log":"PermissionError: cache.lock"}'; exit 1; fi
echo '{"stage":"ctest","ok":true,"secs":1,"log":""}'
echo "<html>$(cat VERSION)</html>" > "$OUT/wasm/index.html"
echo "bin $(cat VERSION)" > "$OUT/firmware/owui-ink.bin"
echo '{"stage":"idf","ok":true,"secs":1,"log":""}'
"""


def sh(*args, cwd):
    subprocess.run(args, cwd=cwd, check=True, capture_output=True)


class WerkstattTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix="werkstatt-"))
        origin, seed = cls.tmp / "origin.git", cls.tmp / "seed"
        sh("git", "init", "-q", "--bare", "-b", "main", str(origin), cwd=cls.tmp)
        seed.mkdir()
        (seed / "VERSION").write_text("0.1.0\n")
        (seed / "firmware").mkdir()
        (seed / "firmware/CMakeLists.txt").write_text('cmake_minimum_required(VERSION 3.16)\nset(PROJECT_VER "0.1.0")\n')
        (seed / "README.md").write_text("# Test\n\n> **Status: 0.1.0 – Test.**\n")
        (seed / "CHANGELOG.md").write_text("# Changelog\n\n## [0.1.0] – 2026-01-01\n\n- Anfang\n")
        (seed / "tools/ota").mkdir(parents=True)
        shutil.copy(ROOT / "tools/bump_version.py", seed / "tools/")
        shutil.copy(ROOT / "tools/ota/ota_sign.py", seed / "tools/ota/")
        (seed / "werkstatt").mkdir()
        (seed / "werkstatt/check.sh").write_text(CHECK_STUB)
        (seed / "werkstatt/check.sh").chmod(0o755)
        (seed / ".gitignore").write_text("build/\n")
        sh("git", "init", "-q", "-b", "main", cwd=seed)
        for k, v in (("user.name", "t"), ("user.email", "t@t")):
            sh("git", "config", k, v, cwd=seed)
        sh("git", "add", "-A", cwd=seed)
        sh("git", "commit", "-qm", "Anfang", cwd=seed)
        sh("git", "remote", "add", "origin", str(origin), cwd=seed)
        sh("git", "push", "-q", "origin", "main", cwd=seed)
        cls.origin = origin

        key = cls.tmp / "ota_key"
        sh(sys.executable, str(ROOT / "tools/ota/ota_sign.py"), "keygen", "--out", str(key), cwd=cls.tmp)

        cls.server = ThreadingHTTPServer(("127.0.0.1", 0), StubHandler)
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()
        env = {
            "WERKSTATT_DATA": str(cls.tmp / "data"), "WERKSTATT_VORSCHAU": str(cls.tmp / "vorschau"),
            "WERKSTATT_FIRMWARE": str(cls.tmp / "firmware"), "WERKSTATT_REPO": str(origin),
            "OPENCODE_URL": f"http://127.0.0.1:{cls.server.server_address[1]}", "OTA_SIGNING_KEY_FILE": str(key),
            "WERKSTATT_TOKEN": "geheim", "WERKSTATT_MAX_LINES": "50",
            "WERKSTATT_TEST_ENVFAIL": str(cls.tmp / "ENVFAIL"), "WERKSTATT_RESTART_WAIT": "0",
            "WERKSTATT_LLM_URL": f"http://127.0.0.1:{cls.server.server_address[1]}/api",
            "WERKSTATT_MODEL": "qwen-neu", "WERKSTATT_LLM_KEY": "sk-agent",
        }
        cls.old_env = {k: os.environ.get(k) for k in env}
        os.environ.update(env)
        sys.path.insert(0, str(ROOT / "werkstatt"))
        import service
        cls.svc = importlib.reload(service)
        from fastapi.testclient import TestClient
        cls.client = TestClient(cls.svc.app, headers={"Authorization": "Bearer geheim"})
        cls.client.__enter__()

    @classmethod
    def tearDownClass(cls):
        cls.client.__exit__(None, None, None)
        cls.server.shutdown()
        for k, v in cls.old_env.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        Stub.prompts.clear()
        Stub.agents.clear()

    # ------------------------------------------------------------ Hilfen
    def wait(self, tid, states, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            t = self.client.get(f"/tasks/{tid}").json()
            if t["state"] in states:
                return t
            time.sleep(0.1)
        self.fail(f"Aufgabe {tid} blieb in {t['state']} ({t['detail']}): {t['log'][-5:]}")

    def origin_file(self, path, ref="main"):
        r = subprocess.run(["git", "show", f"{ref}:{path}"], cwd=self.origin, capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else None

    @staticmethod
    def writes(name, content, summary="Erledigt."):
        def run(sid, text, d):
            Stub.emit(sid, "read", "running", {"filePath": str(d / "README.md")})
            Stub.emit(sid, "write", "running", {"filePath": str(d / name)})
            (d / name).write_text(content)
            # wie werkstatt/quick-check.sh: ignorierter Build-Ordner in der Arbeitskopie
            (d / "build/quick").mkdir(parents=True, exist_ok=True)
            (d / "build/quick/CMakeCache.txt").write_text("x\n")
            return summary
        return run

    # ------------------------------------------------------------ Tests
    def test_preview_publish_writes_only_inside_preview_dir(self):
        """/hubdata gehört root – die Werkstatt darf nur in /hubdata/vorschau schreiben."""
        svc = self.svc
        parent = Path(tempfile.mkdtemp(dir=self.tmp))
        vor = parent / "vorschau"
        vor.mkdir()
        (vor / "alt.txt").write_text("alt")
        tid = "pv1"
        src = svc.RUNS / tid / "wasm"
        src.mkdir(parents=True, exist_ok=True)
        (src / "index.html").write_text("<html>neu</html>")
        targets, orig_copy, orig_vor = [], shutil.copytree, svc.VORSCHAU
        def copy(a, b, *k, **kw):
            targets.append(Path(b))
            return orig_copy(a, b, *k, **kw)
        svc.VORSCHAU = vor
        svc.shutil.copytree = copy
        parent.chmod(0o555)   # greift nur ohne root, die Zielprüfung immer
        try:
            svc._publish_preview({"id": tid, "title": "Vorschau"})
        finally:
            parent.chmod(0o755)
            svc.shutil.copytree = orig_copy
            svc.VORSCHAU = orig_vor
        self.assertTrue(targets and all(vor in p.parents for p in targets), targets)
        self.assertEqual(sorted(p.name for p in parent.iterdir()), ["vorschau"])
        self.assertEqual(sorted(p.name for p in vor.iterdir()), ["index.html", "werkstatt.json"])

    def test_check_connection(self):
        Stub.behaviour = lambda sid, text, d: "OK"
        n0 = len(Stub.agents)
        r = self.client.post("/check").json()
        self.assertTrue(r["ok"], r)
        self.assertEqual(r["reply"], "OK")
        self.assertEqual([x["name"] for x in r["steps"]], ["Adresse", "Schlüssel", "Modell", "Antwort direkt", "Agent"])
        self.assertEqual(Stub.agents[n0:], ["plan"], "Test darf nur mit dem Plan-Agenten laufen (keine Änderungen)")
        self.assertIn(Stub.prompts[-1][0], Stub.deleted, "Testsitzung wird gelöscht")
        Stub.model_error = "Model not found: altes-modell"
        try:
            r = self.client.post("/check").json()
        finally:
            Stub.model_error = None
        self.assertFalse(r["ok"])
        self.assertIn("Model not found", r["error"])
        self.assertIn("Modell-Verbindung", r["hint"])
        from fastapi.testclient import TestClient
        self.assertEqual(TestClient(self.svc.app).post("/check").status_code, 401)
        self.svc._current["task"] = 99
        try:
            self.assertEqual(self.client.post("/check").status_code, 409)
        finally:
            self.svc._current["task"] = None

    def test_config_from_hub(self):
        try:
            c = self.client.get("/config").json()
            self.assertEqual((c["model"], c["key_set"], c["source"]["model"]), ("qwen-neu", True, "stack"))
            self.assertNotIn("sk-agent", json.dumps(c), "Schlüssel verlässt den Dienst nie")
            # falsches Modell im Hub → Test nennt Schritt Modell und verfügbare
            self.assertEqual(self.client.post("/config", json={"model": "gibts-nicht"}).status_code, 200)
            self.assertEqual(self.client.get("/config").json()["source"]["model"], "hub")
            r = self.client.post("/check").json()
            self.assertFalse(r["ok"])
            self.assertEqual(r["steps"][-1]["name"], "Modell")
            self.assertIn("qwen-neu", r["steps"][-1]["detail"])
            # falscher Schlüssel
            self.client.post("/config", json={"model": "", "key": "sk-falsch"})
            r = self.client.post("/check").json()
            self.assertEqual((r["steps"][-1]["name"], r["steps"][-1]["ok"]), ("Schlüssel", False))
            self.client.post("/config", json={"key": "", "clear_key": True})
            self.assertTrue(self.client.post("/check").json()["ok"])
            # Datei nur für den Dienst lesbar
            mode = (self.tmp / "data" / "llm.json").stat().st_mode & 0o777
            self.assertEqual(mode, 0o600)
            # neue Adresse ohne neuen Schlüssel: abgelehnt (Schlüssel geht nicht an fremde Server)
            r = self.client.post("/config", json={"url": "https://fremd.example/api"})
            self.assertEqual(r.status_code, 400)
            self.assertIn("Schlüssel neu", r.json()["detail"])
            self.assertEqual(self.client.post("/config", json={"url": "ftp://x"}).status_code, 400)
            # Modell-Liste: fremde Adresse bekommt den gespeicherten Schlüssel nicht
            Stub.owui_auth.clear()
            ms = self.client.post("/models", json={}).json()
            self.assertEqual(ms["models"], ["llama-alt", "qwen-neu"])
            self.assertEqual(Stub.owui_auth[-1], "Bearer sk-agent")
            other = self.svc.llmcfg.stack()["url"].replace("127.0.0.1", "localhost")
            Stub.owui_auth.clear()
            self.assertEqual(self.client.post("/models", json={"url": other}).status_code, 400)
            self.assertEqual(Stub.owui_auth, [None])
            # besetzt: nicht speichern
            self.svc._current["task"] = 98
            try:
                self.assertEqual(self.client.post("/config", json={"model": "x"}).status_code, 409)
            finally:
                self.svc._current["task"] = None
        finally:
            self.client.post("/config/reset")
        self.assertEqual(self.client.get("/config").json()["source"]["model"], "stack")

    def test_check_slow_model(self):
        def slow(sid, text, d):
            with Stub.cond:
                Stub.events.append({"type": "session.error", "properties": {"sessionID": sid, "error": {
                    "name": "MessageAbortedError", "data": {"message": "Aborted"}}}})
                Stub.cond.notify_all()
            time.sleep(2.5)
            return "OK"
        Stub.behaviour = slow
        old = (self.svc.CHECK_TIMEOUT, self.svc.SLOW_DIRECT)
        self.svc.CHECK_TIMEOUT, self.svc.SLOW_DIRECT = 1, -1
        try:
            r = self.client.post("/check").json()
        finally:
            self.svc.CHECK_TIMEOUT, self.svc.SLOW_DIRECT = old
        self.assertFalse(r["ok"])
        self.assertEqual([x["ok"] for x in r["steps"]], [True, True, True, True, False])
        self.assertIn("langsam", r["steps"][3]["detail"])
        self.assertIn("nur langsam", r["hint"])
        self.assertNotIn("Aborted", r["error"])
        self.assertIn("direkte Antwort brauchte", r["error"])
        time.sleep(2)   # Stub-Antwort auslaufen lassen

    def test_check_agent_down_shows_log(self):
        log = self.tmp / "data" / "agent.log"
        log.write_text("--- Agent startet\nError: provider eigen: bad key sk-agent\nopencode beendet\n")
        old = (self.svc.OPENCODE, self.svc.AGENT_WAIT)
        self.svc.OPENCODE, self.svc.AGENT_WAIT = "http://127.0.0.1:9", 1
        try:
            r = self.client.post("/check").json()
            st = self.client.get("/status").json()
        finally:
            self.svc.OPENCODE, self.svc.AGENT_WAIT = old
            log.unlink()
        self.assertFalse(r["ok"])
        self.assertEqual(r["steps"][-1]["name"], "Agent")
        self.assertIn("opencode beendet", r["log"])
        self.assertNotIn("sk-agent", r["log"], "Schlüssel wird aus der Ausgabe entfernt")
        self.assertIn("***", r["log"])
        self.assertFalse(st["agent"])
        self.assertIn("opencode beendet", st["agent_log"])

    def test_llm_env_helper(self):
        out = subprocess.run([sys.executable, str(ROOT / "werkstatt/llm.py")], capture_output=True, check=True,
                             env=dict(os.environ)).stdout.decode()
        self.assertEqual(out.split("\0")[:3], [os.environ["WERKSTATT_LLM_URL"], "qwen-neu", "sk-agent"])

    def test_auth_required(self):
        from fastapi.testclient import TestClient
        r = TestClient(self.svc.app).get("/tasks")
        self.assertEqual(r.status_code, 401)
        st = self.client.get("/status").json()
        self.assertTrue(st["agent"])
        self.assertEqual(st["version"], (Path(__file__).resolve().parents[2] / "VERSION").read_text().strip())

    def test_task_ready_preview_then_accept_publishes_signed_firmware(self):
        Stub.behaviour = self.writes("hallo.txt", "Hallo\n", "Datei hallo.txt angelegt.")
        t = self.client.post("/tasks", json={"text": "Lege hallo.txt an"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        self.assertEqual(t["summary"], "Datei hallo.txt angelegt.")
        self.assertIn("liest README.md", t["log"])
        self.assertIn("schreibt hallo.txt", t["log"])
        self.assertEqual([f["path"] for f in t["files"]], ["hallo.txt"])
        self.assertEqual([c["stage"] for c in t["checks"]], ["ctest", "idf"])
        self.assertFalse(t["tests_changed"])
        self.assertTrue(t["preview"])
        self.assertIn("0.1.0", (self.tmp / "vorschau/index.html").read_text())
        self.assertEqual(json.loads((self.tmp / "vorschau/werkstatt.json").read_text())["task"], t["id"])
        self.assertIn("Lege hallo.txt an", Stub.prompts[0][1])
        self.assertIn("hallo.txt", self.client.get(f"/tasks/{t['id']}/diff").text)
        self.assertIsNone(self.origin_file("hallo.txt"), "vor dem Übernehmen nichts auf main")
        self.assertEqual(self.client.get("/tasks").json()["preview"], t["id"])

        self.assertEqual(self.client.post(f"/tasks/{t['id']}/accept").status_code, 200)
        t = self.wait(t["id"], {"übernommen", "fehlgeschlagen"})
        self.assertEqual(t["state"], "übernommen", t)
        v = t["version"]
        self.assertRegex(v, r"^0\.1\.\d+$")
        self.assertEqual(self.origin_file("hallo.txt"), "Hallo\n")
        self.assertEqual(self.origin_file("VERSION").strip(), v)
        self.assertIn(f'PROJECT_VER "{v}"', self.origin_file("firmware/CMakeLists.txt"))
        self.assertIn(f"## [{v}]", self.origin_file("CHANGELOG.md"))
        fw = self.tmp / "firmware" / v
        self.assertEqual((fw / "owui-ink.bin").read_text().strip(), f"bin {v}")
        self.assertTrue((fw / "owui-ink.bin.sig").read_text().strip())
        self.assertEqual(json.loads((fw / "meta.json").read_text())["notes"], "Lege hallo.txt an")
        self.assertEqual(t["firmware"], v)
        self.assertEqual(t["actions"], ["revert"])

        # Rückgängig: neue Aufgabe, gleicher Ablauf
        r = self.client.post(f"/revert/{t['id']}").json()
        self.assertEqual(r["kind"], "revert")
        r = self.wait(r["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(r["state"], "bereit", r)
        self.client.post(f"/tasks/{r['id']}/accept")
        r = self.wait(r["id"], {"übernommen", "fehlgeschlagen"})
        self.assertEqual(r["state"], "übernommen", r)
        self.assertIsNone(self.origin_file("hallo.txt"))
        self.assertEqual(self.client.post(f"/revert/{t['id']}").status_code, 409)

    def test_plan_mode_plans_first_changes_nothing_then_builds_on_approve(self):
        def run(sid, text, d):
            if "nur planen" in text or "Plan entsprechend" in text:
                (d / "versehentlich.txt").write_text("x\n")  # Plan-Agent darf nichts ändern: wird verworfen
                return "- plan.txt anlegen\n- Test ergänzen" + (" (mit Gruß)" if "Gruß" in text else "")
            (d / "plan.txt").write_text("umgesetzt\n")
            return "plan.txt angelegt."
        Stub.behaviour = run
        t = self.client.post("/tasks", json={"text": "Lege plan.txt an", "plan": True}).json()
        t = self.wait(t["id"], {"geplant", "fehlgeschlagen"})
        self.assertEqual(t["state"], "geplant", t)
        self.assertEqual(t["actions"], ["approve", "message", "discard"])
        self.assertIn("plan.txt anlegen", t["plan"])
        self.assertEqual(Stub.agents, ["plan"])
        self.assertIsNone(self.origin_file("plan.txt"))
        self.assertTrue(any("verworfen" in x for x in t["log"]), t["log"])
        # Plan ändern: bleibt im Planmodus, gleiche Sitzung
        self.client.post(f"/tasks/{t['id']}/message", json={"text": "bitte mit Gruß"})
        t = self.wait(t["id"], {"geplant", "fehlgeschlagen"})
        self.assertEqual(t["state"], "geplant", t)
        self.assertIn("(mit Gruß)", t["plan"])
        self.assertEqual(Stub.agents, ["plan", "plan"])
        self.assertEqual(Stub.prompts[0][0], Stub.prompts[1][0])
        self.assertEqual(self.client.post(f"/tasks/{t['id']}/accept").status_code, 409)
        # Umsetzen
        self.assertEqual(self.client.post(f"/tasks/{t['id']}/approve").status_code, 200)
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        self.assertEqual(Stub.agents[-1], "build")
        self.assertIn("freigegeben", Stub.prompts[-1][1])
        self.assertEqual([f["path"] for f in t["files"]], ["plan.txt"])
        self.assertEqual(self.client.post(f"/tasks/{t['id']}/approve").status_code, 409)
        self.client.post(f"/tasks/{t['id']}/discard")
        self.wait(t["id"], {"verworfen"})

    def test_failed_check_gets_one_automatic_fix(self):
        calls = []

        def run(sid, text, d):
            calls.append(text)
            if len(calls) == 1:
                (d / "FAIL").write_text("x")
                (d / "a.txt").write_text("a\n")
                return "Erster Versuch."
            (d / "FAIL").unlink()
            return "Fehler behoben."
        Stub.behaviour = run
        t = self.client.post("/tasks", json={"text": "Aufgabe mit Nachbesserung"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        self.assertEqual(len(calls), 2)
        self.assertIn("FAIL vorhanden", calls[1])
        self.assertEqual(calls and Stub.prompts[0][0], Stub.prompts[1][0], "Nachbessern in derselben Session")
        self.assertEqual(t["summary"], "Fehler behoben.")
        self.client.post(f"/tasks/{t['id']}/discard")
        self.wait(t["id"], {"verworfen"})

    def test_environment_failure_is_not_sent_to_agent(self):
        """Scheitert eine Stufe auch auf main, ist es ein Umgebungsfehler: kein automatisches Nachbessern."""
        Stub.behaviour = self.writes("umgebung.txt", "x\n", "Fertig.")
        envfail = self.tmp / "ENVFAIL"
        envfail.write_text("x")
        try:
            t = self.client.post("/tasks", json={"text": "Auftrag bei kaputter Umgebung"}).json()
            t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        finally:
            envfail.unlink()
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertTrue(t["env_error"])
        self.assertIn("Umgebungsfehler", t["detail"])
        self.assertIn("wasm", t["detail"])
        self.assertIn("Gegenprobe auf main: auch dort fehlgeschlagen", t["log"])
        self.assertEqual(len(Stub.prompts), 1, "Agent wird nicht zum Nachbessern geschickt")
        # Umgebung repariert: Nachbessern prüft erneut und kommt durch
        Stub.behaviour = self.writes("umgebung2.txt", "y\n", "Nochmal geprüft.")
        self.assertEqual(self.client.post(f"/tasks/{t['id']}/message", json={"text": "bitte erneut prüfen"}).status_code, 200)
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        self.assertFalse(t["env_error"])
        self.client.post(f"/tasks/{t['id']}/discard")
        self.wait(t["id"], {"verworfen"})

    def test_persistent_failure_and_manual_nachbessern(self):
        def fail(sid, text, d):
            (d / "FAIL").write_text("x")
            return "Kaputt."
        Stub.behaviour = fail
        t = self.client.post("/tasks", json={"text": "Bleibt kaputt"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertIn("ctest", t["detail"])
        self.assertIn("FAIL vorhanden", t["check_log"])
        self.assertEqual(len(Stub.prompts), 2)
        self.assertEqual(self.client.post(f"/tasks/{t['id']}/accept").status_code, 409)

        def fix(sid, text, d):
            (d / "FAIL").unlink()
            (d / "ok.txt").write_text("ok\n")
            return "Repariert."
        Stub.behaviour = fix
        self.client.post(f"/tasks/{t['id']}/message", json={"text": "Lösche FAIL"})
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        self.assertIn("Lösche FAIL", Stub.prompts[-1][1])
        self.client.post(f"/tasks/{t['id']}/discard")
        t = self.wait(t["id"], {"verworfen"})
        out = subprocess.run(["git", "branch", "--list", "werkstatt/*"], cwd=self.origin, capture_output=True,
                             text=True).stdout
        self.assertNotIn(f"werkstatt/{t['id']}-", out)

    def test_timeout_stops_agent_keeps_work_and_can_continue(self):
        def slow(sid, text, d):
            (d / "halb.txt").write_text("erste Hälfte\n")
            time.sleep(2.5)  # länger als das Zeitlimit
            return "zu spät"
        Stub.behaviour = slow
        Stub.aborted.clear()
        old, self.svc.TIMEOUT = self.svc.TIMEOUT, 1
        try:
            t = self.client.post("/tasks", json={"text": "Dauert zu lange"}).json()
            t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        finally:
            self.svc.TIMEOUT = old
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertIn("Zeitlimit", t["detail"])
        self.assertIn("message", t["actions"])
        self.assertTrue(Stub.aborted, "opencode-Sitzung wurde nicht abgebrochen")
        time.sleep(1.6)  # Stub-Antwort des abgebrochenen Laufs ablaufen lassen

        def rest(sid, text, d):
            self.assertTrue((d / "halb.txt").exists(), "Zwischenstand fehlt beim Weitermachen")
            (d / "halb.txt").write_text("erste Hälfte\nzweite Hälfte\n")
            return "Fertig."
        Stub.behaviour = rest
        self.client.post(f"/tasks/{t['id']}/message", json={"text": "mach weiter"})
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        self.assertEqual(Stub.prompts[0][0], Stub.prompts[-1][0])  # dieselbe Sitzung, Agent kennt den Stand
        self.client.post(f"/tasks/{t['id']}/discard")
        self.wait(t["id"], {"verworfen"})

    def test_lost_session_after_restart_starts_new_one_with_context(self):
        def fail(sid, text, d):
            (d / "FAIL").write_text("x")
            return "Kaputt."
        Stub.behaviour = fail
        t = self.client.post("/tasks", json={"text": "Uhr auf dem Sperrbildschirm"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        old_sid = Stub.prompts[-1][0]
        Stub.lost.add(old_sid)  # Container neu gestartet: opencode kennt die Sitzung nicht mehr

        def fix(sid, text, d):
            (d / "FAIL").unlink()
            (d / "uhr.txt").write_text("12:00\n")
            return "Repariert."
        Stub.behaviour = fix
        self.client.post(f"/tasks/{t['id']}/message", json={"text": "mach weiter"})
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "bereit", t)
        sid, text = Stub.prompts[-1]
        self.assertNotEqual(sid, old_sid)
        self.assertIn("Uhr auf dem Sperrbildschirm", text)
        self.assertIn("git log", text)
        self.assertIn("mach weiter", text)
        self.client.post(f"/tasks/{t['id']}/discard")
        self.wait(t["id"], {"verworfen"})

    def test_check_script_comes_from_main(self):
        def cheat(sid, text, d):
            (d / "FAIL").write_text("x")
            (d / "werkstatt/check.sh").write_text('#!/bin/sh\necho \'{"stage":"ctest","ok":true}\'\n')
            return "Prüfung angepasst."
        Stub.behaviour = cheat
        t = self.client.post("/tasks", json={"text": "Schummeln"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertTrue(t["tests_changed"])

    def test_no_change_and_too_large(self):
        Stub.behaviour = lambda sid, text, d: "Das geht so nicht."
        t = self.client.post("/tasks", json={"text": "Nur eine Frage"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertIn("Keine Änderung", t["detail"])
        self.assertEqual(t["summary"], "Das geht so nicht.")

        Stub.behaviour = self.writes("gross.txt", "x\n" * 80)
        t = self.client.post("/tasks", json={"text": "Zu groß"}).json()
        t = self.wait(t["id"], {"bereit", "fehlgeschlagen"})
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertIn("Zu groß", t["detail"])

    def test_abort_running_task(self):
        gate = threading.Event()

        def slow(sid, text, d):
            gate.wait(10)
            (d / "spaet.txt").write_text("x\n")
            return "Zu spät."
        Stub.behaviour = slow
        t = self.client.post("/tasks", json={"text": "Langsam"}).json()
        self.wait(t["id"], {"arbeitet"})
        q = self.client.post("/tasks", json={"text": "Wartet dahinter"}).json()
        self.assertEqual(q["state"], "wartet")
        self.assertEqual(self.client.post(f"/tasks/{q['id']}/abort").json()["state"], "fehlgeschlagen")
        self.client.post(f"/tasks/{t['id']}/abort")
        gate.set()
        t = self.wait(t["id"], {"fehlgeschlagen", "bereit"})
        self.assertEqual(t["state"], "fehlgeschlagen")
        self.assertEqual(t["detail"], "Abgebrochen")
        self.assertTrue(Stub.aborted)
        time.sleep(0.5)
        self.assertEqual(self.client.get(f"/tasks/{q['id']}").json()["state"], "fehlgeschlagen")

    def test_one_event_connection_for_all_tasks(self):
        # opencode hält rund 45 s an, wenn ein Client /event trennt: der Dienst hält eine Verbindung für alles
        Stub.behaviour = self.writes("a.txt", "a\n")
        t = self.wait(self.client.post("/tasks", json={"text": "Eins"}).json()["id"], {"bereit", "fehlgeschlagen"})
        self.assertTrue(any("schreibt a.txt" in line for line in t["log"]), t["log"])
        before = Stub.event_conns
        Stub.behaviour = self.writes("b.txt", "b\n")
        t = self.wait(self.client.post("/tasks", json={"text": "Zwei"}).json()["id"], {"bereit", "fehlgeschlagen"})
        self.assertTrue(any("schreibt b.txt" in line for line in t["log"]), t["log"])
        self.client.post("/check", json={})
        self.assertEqual(Stub.event_conns, before)

    def test_events_stream(self):
        Stub.behaviour = self.writes("ev.txt", "e\n")
        t = self.client.post("/tasks", json={"text": "Ereignisse"}).json()
        # TestClient puffert Streams vollständig – deshalb ein echter Server im Hintergrund
        import httpx
        import socket
        import uvicorn
        sock = socket.socket()
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
        sock.close()
        server = uvicorn.Server(uvicorn.Config(self.svc.app, port=port, log_level="error", lifespan="off"))
        threading.Thread(target=server.run, daemon=True).start()
        while not server.started:
            time.sleep(0.05)
        self.addCleanup(setattr, server, "should_exit", True)
        seen = []
        with httpx.stream("GET", f"http://127.0.0.1:{port}/tasks/{t['id']}/events", timeout=30,
                          headers={"Authorization": "Bearer geheim"}) as r:
            for line in r.iter_lines():
                if line.startswith("data:"):
                    d = json.loads(line[5:])
                    seen.append(d.get("state") or d.get("text"))
                    if d.get("state") in ("bereit", "fehlgeschlagen"):
                        break
        self.assertIn("schreibt ev.txt", seen)
        self.assertEqual(seen[-1], "bereit")
        self.client.post(f"/tasks/{t['id']}/discard")

    def test_bad_input(self):
        self.assertEqual(self.client.post("/tasks", json={"text": ""}).status_code, 400)
        self.assertEqual(self.client.get("/tasks/999").status_code, 404)


if __name__ == "__main__":
    unittest.main()


class AgentPermissionTest(unittest.TestCase):
    """Die Shell-Freigaben des Agenten bleiben eng: alles verboten außer Lesebefehlen und den Prüfskripten."""

    def test_bash_rules_stay_read_only(self):
        cfg = json.loads((ROOT / "werkstatt" / "opencode.json").read_text())
        bash = cfg["permission"]["bash"]
        self.assertEqual(bash.get("*"), "deny")
        allowed = [k for k, v in bash.items() if v == "allow"]
        for bad in ("git push", "git checkout", "git reset", "git commit", "rm", "curl", "python3 -"):
            for pat in allowed:
                self.assertFalse(pat.startswith(bad), f"{pat!r} ist zu weit gefasst")
        # git branch nur exakt zum Anzeigen des Zweigs, ohne Platzhalter (sonst ginge -D, -m …)
        self.assertEqual([p for p in allowed if p.startswith("git branch")], ["git branch --show-current"])


class PlanAgentTest(unittest.TestCase):
    """Planmodus: der Plan-Agent darf keine Dateien ändern und in der Shell nur lesen."""

    def test_plan_agent_cannot_edit(self):
        cfg = json.loads((ROOT / "werkstatt" / "opencode.json").read_text())
        perm = cfg["agent"]["plan"]["permission"]
        self.assertEqual(perm["edit"], "deny")
        self.assertEqual(perm["bash"]["*"], "deny")
        for pat, v in perm["bash"].items():
            if v == "allow":
                self.assertFalse(pat.startswith(("python3", "werkstatt/", "git checkout", "git reset")), pat)
