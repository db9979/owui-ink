#!/usr/bin/env python3
"""Nachgebauter Werkstatt-Dienst für Tests und Simulator: Aufgaben laufen in wenigen Sekunden durch.

  python3 tools/mock_werkstatt.py --port 8091
  # Hub: WERKSTATT_URL=http://127.0.0.1:8091

Ablauf je Aufgabe: arbeitet (Statuszeilen) → prüft → bereit. Enthält der Auftrag „kaputt“, schlägt die Prüfung fehl.
Übernehmen → übernommen mit Version 0.99.<id>.
Mit "plan": true erst arbeitet → geplant (Plan, nichts geändert); approve → normaler Ablauf.
"""
import argparse
import json
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MOCK_VERSION = "0.0.1"  # absichtlich alt: der Hub soll vor dem veralteten Image warnen

TASKS: dict[str, dict] = {}
LOCK = threading.Lock()
STEP = 0.4


def short(t):
    return {k: t[k] for k in ("id", "title", "state", "detail", "updated", "kind", "seq")}


def full(t):
    d = short(t)
    d.update({k: t[k] for k in ("text", "branch", "summary", "files", "checks", "tests_changed", "preview",
                                "version", "firmware", "log", "check_log", "plan", "phase")})
    d["files_total"] = len(t["files"])
    d["add"] = sum(f["add"] for f in t["files"])
    d["del"] = sum(f["del"] for f in t["files"])
    s = t["state"]
    d["actions"] = (["abort"] if s in ("wartet", "arbeitet", "prüft") else
                    ["accept", "message", "discard"] if s == "bereit" else
                    ["approve", "message", "discard"] if s == "geplant" else
                    ["message", "discard"] if s == "fehlgeschlagen" else
                    ["revert"] if s == "übernommen" else [])
    return d


def touch(t, state=None, detail=None, line=None):
    with LOCK:
        if state:
            t["state"] = state
        if detail is not None:
            t["detail"] = detail
        if line:
            t["log"].append(line)
        t["seq"] += 1
        t["updated"] = int(time.time())


def run(t, fix=""):
    broken = "kaputt" in (t["text"] + fix).lower() and "repariere" not in fix.lower()
    touch(t, "arbeitet", "Agent arbeitet")
    for line in ("liest firmware/components/core/src/i18n.cc", "ändert firmware/components/core/src/i18n.cc",
                 "führt aus: werkstatt/quick-check.sh",
                 # lange Zeile ohne Umbruchstellen wie echte Werkzeugfehler – darf die Seite nicht verbreitern
                 "Werkzeug bash fehlgeschlagen: The_user_has_specified_a_rule_which_prevents_you_from_using_this_"
                 "specific_tool_call._Here_are_some_of_the_relevant_rules_" + "x" * 160):
        time.sleep(STEP)
        touch(t, line=line)
    t["summary"] = "Ich habe den Text in i18n.cc geändert und den Test angepasst."
    t["files"] = [{"path": "firmware/components/core/src/i18n.cc", "add": 2, "del": 2},
                  {"path": "host/tests/test_i18n.cc", "add": 3, "del": 0}]
    t["tests_changed"] = True
    touch(t, "prüft", "Prüfungen laufen")
    t["checks"] = []
    for stage in ("ctest", "hub", "wasm", "e2e"):
        time.sleep(STEP)
        ok = not (broken and stage == "wasm")
        t["checks"].append({"stage": stage, "ok": ok, "secs": 3})
        touch(t, line=f"Prüfung {stage}: {'bestanden' if ok else 'fehlgeschlagen'} (3 s)")
        if not ok:
            t["check_log"] = "error: use of undeclared identifier 'StrId::Kaputt'"
            touch(t, "fehlgeschlagen", f"Prüfung {stage} fehlgeschlagen")
            return
    for o in TASKS.values():
        o["preview"] = o is t
    touch(t, "bereit", "Prüfungen bestanden", "Vorschau im virtuellen Gerät bereit")


PLAN = ("1. firmware/components/core/src/i18n.cc: Text von StrId::HoldToTalk ändern\n"
        "2. host/tests/test_i18n.cc: Test für den neuen Text ergänzen\n"
        "3. Prüfen mit werkstatt/quick-check.sh")


def plan(t, wish=""):
    touch(t, "arbeitet", "Agent plant (ändert nichts)")
    for line in ("liest firmware/components/core/src/i18n.cc", "sucht HoldToTalk"):
        time.sleep(STEP)
        touch(t, line=line)
    t["plan"] = t["summary"] = PLAN + (f"\n4. Zusätzlich: {wish}" if wish else "")
    touch(t, "geplant", "Umsetzen oder Plan ändern")


def build(t):
    t["phase"] = "build"
    touch(t, line="Plan freigegeben")
    run(t)


def accept(t):
    touch(t, "übernimmt", "Übernehmen nach main")
    time.sleep(STEP * 2)
    t["version"] = t["firmware"] = f"0.99.{t['id']}"
    touch(t, "übernommen", f"Version {t['version']}", f"Firmware {t['version']} signiert – das Gerät findet sie als Update")


def new_task(text, kind="task", planned=False):
    tid = str(len(TASKS) + 1)
    title = text.splitlines()[0][:80]
    t = {"id": tid, "title": title, "text": text, "branch": f"werkstatt/{tid}", "kind": kind, "state": "wartet",
         "detail": "startet", "updated": int(time.time()), "seq": 1, "summary": "", "files": [], "checks": [],
         "tests_changed": False, "preview": False, "version": "", "firmware": "", "log": ["Aufgabe angelegt"],
         "check_log": "", "plan": "", "phase": "plan" if planned else "build"}
    if planned:
        t["log"] = ["Aufgabe angelegt (erst planen)"]
    TASKS[tid] = t
    threading.Thread(target=plan if planned else run, args=(t,), daemon=True).start()
    return t


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, obj, code=200):
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def task(self, tid):
        t = TASKS.get(tid)
        if not t:
            self.send({"detail": "Unbekannte Aufgabe"}, 404)
        return t

    def do_GET(self):
        path = self.path.split("?")[0].strip("/")
        if path == "status":
            return self.send({"ok": True, "agent": True, "model": "mock", "busy": None, "version": MOCK_VERSION})
        if path == "tasks":
            items = sorted(TASKS.values(), key=lambda t: int(t["id"]), reverse=True)
            return self.send({"tasks": [short(t) for t in items], "busy": None,
                              "preview": next((t["id"] for t in TASKS.values() if t["preview"]), None)})
        if m := re.fullmatch(r"tasks/(\d+)", path):
            if t := self.task(m[1]):
                self.send(full(t))
            return
        if m := re.fullmatch(r"tasks/(\d+)/diff", path):
            if t := self.task(m[1]):
                body = ("diff --git a/firmware/components/core/src/i18n.cc b/firmware/components/core/src/i18n.cc\n"
                        "index 1a2b3c4..5d6e7f8 100644\n--- a/firmware/components/core/src/i18n.cc\n"
                        "+++ b/firmware/components/core/src/i18n.cc\n@@ -120,3 +120,3 @@ const char* kDe[] = {\n"
                        "     \"Tastatur\",\n-    \"Halten zum Sprechen\",\n+    \"Gedrückt halten\",\n     \"Chats\",\n"
                        "diff --git a/host/tests/test_i18n.cc b/host/tests/test_i18n.cc\n"
                        "--- a/host/tests/test_i18n.cc\n+++ b/host/tests/test_i18n.cc\n@@ -40,2 +40,5 @@\n"
                        "     CHECK(Tr(StrId::Talk) != nullptr);\n+    // Werkstatt: neuer Hinweistext\n"
                        "+    CHECK(std::string(Tr(StrId::HoldToTalk)) == \"Gedrückt halten\");\n+\n").encode()
                self.send_response(200)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            return
        if m := re.fullmatch(r"tasks/(\d+)/events", path):
            t = self.task(m[1])
            if not t:
                return
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            seq, sent = -1, max(0, len(t["log"]) - 20)
            try:
                while True:
                    if t["seq"] != seq:
                        seq = t["seq"]
                        for line in t["log"][sent:]:
                            self.wfile.write(f"event: line\ndata: {json.dumps({'text': line}, ensure_ascii=False)}\n\n".encode())
                        sent = len(t["log"])
                        self.wfile.write(f"event: task\ndata: {json.dumps(short(t), ensure_ascii=False)}\n\n".encode())
                        self.wfile.flush()
                    time.sleep(0.1)
            except (BrokenPipeError, ConnectionResetError):
                return
        self.send({"detail": "nicht gefunden"}, 404)

    def do_POST(self):
        path = self.path.split("?")[0].strip("/")
        n = int(self.headers.get("Content-Length") or 0)
        try:
            body = json.loads(self.rfile.read(n) or b"{}")
        except ValueError:
            body = {}
        if path == "check":
            time.sleep(0.5)
            return self.send({"ok": True, "model": "mock", "reply": "OK", "seconds": 0.5})
        if path == "tasks":
            text = str(body.get("text", "")).strip()
            if len(text) < 3:
                return self.send({"detail": "Auftrag fehlt"}, 400)
            return self.send(full(new_task(text, planned=body.get("plan") is True)))
        if m := re.fullmatch(r"tasks/(\d+)/(message|approve|accept|discard|abort)", path):
            t = self.task(m[1])
            if not t:
                return
            action, state = m[2], t["state"]
            if action == "accept" and state == "bereit":
                threading.Thread(target=accept, args=(t,), daemon=True).start()
            elif action == "approve" and state == "geplant":
                threading.Thread(target=build, args=(t,), daemon=True).start()
            elif action == "message" and state == "geplant":
                t["log"].append("Planänderung: " + str(body.get("text", ""))[:200])
                threading.Thread(target=plan, args=(t, str(body.get("text", ""))), daemon=True).start()
            elif action == "message" and state in ("bereit", "fehlgeschlagen"):
                t["log"].append("Nachbessern: " + str(body.get("text", ""))[:200])
                threading.Thread(target=run, args=(t, str(body.get("text", ""))), daemon=True).start()
            elif action == "discard" and state in ("bereit", "fehlgeschlagen", "geplant"):
                touch(t, "verworfen", "")
            elif action == "abort" and state in ("wartet", "arbeitet", "prüft"):
                touch(t, "fehlgeschlagen", "Abgebrochen")
            else:
                return self.send({"detail": "Gerade nicht möglich"}, 409)
            return self.send(full(t))
        if m := re.fullmatch(r"revert/(\d+)", path):
            t = self.task(m[1])
            if t and t["state"] == "übernommen":
                return self.send(full(new_task(f"Zurücknehmen: {t['title']}", "revert")))
            return self.send({"detail": "Gerade nicht möglich"}, 409)
        self.send({"detail": "nicht gefunden"}, 404)


def main():
    global STEP
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8091)
    ap.add_argument("--step", type=float, default=0.4, help="Sekunden je Schritt")
    a = ap.parse_args()
    STEP = a.step
    print(f"mock-werkstatt hört auf 127.0.0.1:{a.port}", flush=True)
    ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()


if __name__ == "__main__":
    main()
