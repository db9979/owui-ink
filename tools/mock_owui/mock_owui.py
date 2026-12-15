#!/usr/bin/env python3
"""OpenAI-kompatibler Mock für Tests (LLM, STT, TTS) – nur Python-Standardbibliothek.

Spielt zusätzlich die OpenWebUI-Endpunkte nach, die das Gerät nutzt (/api/models, /api/chat/completions
mit Quellen, /api/v1/audio/*, /api/v1/chats/*, Antwortvorschläge). So laufen virtuelles Gerät und
End-to-End-Tests auch ohne echte OpenWebUI.

OpenWebUI wird im Testbed auf diesen Server zeigen (OPENAI_API_BASE_URL), damit
Integrationstests deterministisch und ohne echtes Sprachmodell laufen.

Start:  python3 tools/mock_owui/mock_owui.py --port 9100
"""
import argparse
import io
import json
import math
import struct
import threading
import time
import uuid
import wave
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ANSWER = (
    "## Morgen in Freiburg\n\n"
    "- 14 °C, ab 15 Uhr Schauer [1]\n"
    "- Wind 15 km/h aus Südwest\n\n"
    "Nimm eine leichte Regenjacke mit. Am Vormittag bleibt es trocken.\n\n"
    "![Temperatur](/api/v1/files/mock-temperatur/content)"
)
# Kleinste gültige MP3-ähnliche Nutzlast genügt für Format-/Header-Tests.
FAKE_MP3 = b"ID3\x03\x00\x00\x00\x00\x00\x00" + b"\xff\xfb\x90\x64" + b"\x00" * 400

OWUI_MODELS = {"data": [
    {"id": "mock-llm", "name": "mock-llm", "owned_by": "openai"},
    {"id": "ink-assistant", "name": "Ink Assistant", "owned_by": "openai", "preset": True,
     "info": {"base_model_id": "mock-llm", "meta": {"description": "Sprachassistent (Mock)",
                                                    "voice": {"voice": "nova"}}}}]}
_SRC_META = [
    ("https://example.org/wetter", "Wetter Freiburg"),
    ("https://www.dwd.example/vorhersage/baden-wuerttemberg/freiburg-im-breisgau?tag=morgen&einheit=metrisch",
     "Deutscher Wetterdienst – Vorhersage Freiburg im Breisgau"),
    ("https://regenradar.example/de/karte", "Regenradar Südbaden"),
    ("https://news.example.com/2026/12/wetter-wochenende-schwarzwald", "Wetter am Wochenende im Schwarzwald"),
    ("https://example.net/pollenflug", "Pollenflug-Kalender"),
    ("https://wiki.example.org/wiki/Freiburg_im_Breisgau#Klima", "Freiburg im Breisgau – Klima"),
    ("https://example.org/unwetter", "Unwetterwarnungen"),
]
# Eine Websuche liefert in OpenWebUI 0.14 eine Quelle mit mehreren metadata-Einträgen
SOURCES = {"sources": [{"source": {"name": "wetter freiburg", "type": "web_search"},
                        "document": ["a"] * len(_SRC_META),
                        "metadata": [{"source": u, "title": t, "link": u} for u, t in _SRC_META]}]}
FOLLOW_UPS = {"follow_ups": ["Und übermorgen?", "Brauche ich einen Schirm?", "Wie wird das Wochenende?"]}


def _beep_wav(seconds=0.25, freq=660, rate=16000) -> bytes:
    """Hörbarer kurzer Ton statt Sprache – der Browser kann WAV direkt abspielen."""
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        n = int(seconds * rate)
        w.writeframes(b"".join(struct.pack("<h", int(6000 * math.sin(2 * math.pi * freq * i / rate)
                                                      * min(1, i / 400, (n - i) / 400))) for i in range(n)))
    return buf.getvalue()


BEEP_WAV = _beep_wav()


def _chart_png(w=600, h=260) -> bytes:
    """Temperaturkurve als Graustufen-PNG (nur Standardbibliothek)."""
    temps = [9, 10, 12, 14, 14, 13, 11, 10]
    rows = []
    for y in range(h):
        row = bytearray([0])  # Filter: keiner
        for x in range(w):
            t = temps[0] + (temps[-1] - temps[0]) * 0
            i = x * (len(temps) - 1) / (w - 1)
            k = min(int(i), len(temps) - 2)
            t = temps[k] + (temps[k + 1] - temps[k]) * (i - k)
            ty = h - 20 - (t - 8) * (h - 40) / 7
            v = 255
            if y > ty:
                v = 200 - int(80 * (y - ty) / h)  # Fläche unter der Kurve
            if abs(y - ty) < 2.5:
                v = 20
            if y % 52 == 0:
                v = min(v, 180)
            row.append(max(0, v))
        rows.append(bytes(row))
    raw = zlib.compress(b"".join(rows), 9)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)) +
            chunk(b"IDAT", raw) + chunk(b"IEND", b""))


CHART_PNG = _chart_png()


_NOW = int(time.time())
MOCK_CHATS = [
    {"id": "chat-dresden", "title": "Frauenkirche Dresden", "updated_at": _NOW - 3600,
     "q": "Wann wurde die Frauenkirche wieder aufgebaut?",
     "a": "Der Wiederaufbau dauerte von 1994 bis 2005; geweiht wurde sie am 30. Oktober 2005."},
    {"id": "chat-rezept", "title": "Rezept Linsensuppe", "updated_at": _NOW - 86400 - 600,
     "q": "Rezept für Linsensuppe?", "a": "Linsen, Karotten, Sellerie, Kartoffeln – 40 Minuten köcheln."},
    {"id": "chat-reise", "title": "Zugverbindung nach Wien", "updated_at": _NOW - 6 * 86400,
     "q": "Wie komme ich am besten nach Wien?", "a": "Mit dem Nightjet ab München, Ankunft 6:30 Uhr."},
]


# Nativer Ablauf wie OpenWebUI 0.14: der Server führt den Chat, das Gerät liest per GET mit.
LIVE: dict[str, dict] = {}
LIVE_LOCK = threading.Lock()


def _native_run(chat: dict, mid: str, question: str, web: bool, delay: float):
    msg = chat["chat"]["history"]["messages"][mid]
    if "wetter" in question.lower():
        with LIVE_LOCK:
            msg["output"] = [{"type": "function_call", "call_id": "call-1", "name": "wetter",
                              "arguments": "{}", "status": "in_progress"}]
            # wie die Werkzeuge im Homelab: Statusmeldung über __event_emitter__
            msg["statusHistory"] = [{"description": "Hole Wetter für Freiburg …", "done": False}]
        time.sleep(max(0.6, delay * 10))
        with LIVE_LOCK:
            msg["statusHistory"].append({"description": "Wetter für Freiburg geladen", "done": True})
            msg["output"].append({"type": "function_call_output", "call_id": "call-1", "output": "14 °C"})
            msg["output"][0]["status"] = "completed"
    if web:
        with LIVE_LOCK:
            msg["sources"] = SOURCES["sources"]
    words = ANSWER.split(" ")
    for i, w in enumerate(words):
        with LIVE_LOCK:
            if msg.get("done"):
                return  # abgebrochen
            msg["content"] += w + (" " if i < len(words) - 1 else "")
        time.sleep(delay)
    with LIVE_LOCK:
        msg["done"] = True
        if not chat["title"]:
            chat["title"] = "Wetter morgen" if "wetter" in question.lower() else question[:40]
    time.sleep(0.3)
    with LIVE_LOCK:
        msg["followUps"] = FOLLOW_UPS["follow_ups"]


def _stored_chat(cid: str) -> dict | None:
    for c in MOCK_CHATS:
        if c["id"] == cid:
            msgs = {cid + "-u": {"id": cid + "-u", "parentId": None, "role": "user", "content": c["q"]},
                    cid + "-a": {"id": cid + "-a", "parentId": cid + "-u", "role": "assistant",
                                 "content": c["a"], "done": True}}
            cur = cid + "-a"
            for i, (q, a, done) in enumerate(c.get("more") or []):  # in der Weboberfläche weitergeführt
                u, m = f"{cid}-u{i + 2}", f"{cid}-a{i + 2}"
                msgs[u] = {"id": u, "parentId": cur, "role": "user", "content": q}
                msgs[m] = {"id": m, "parentId": u, "role": "assistant", "content": a, "done": done}
                cur = m
            return {"id": cid, "title": c["title"], "chat": {
                "models": ["ink-assistant"], "history": {"currentId": cur, "messages": msgs}}}
    return None


def _mock_continue(cid: str, q: str, a: str, done: bool) -> dict:
    """Simuliert: Chat wird in der Weboberfläche weitergeführt (bzw. die letzte Antwort dort fertig)."""
    with LIVE_LOCK:
        if cid in LIVE:  # vom Gerät nativ geführter Chat: dort anhängen
            h = LIVE[cid]["chat"]["history"]
            last = h["messages"][h["currentId"]]
            if not q and last.get("role") == "assistant":
                last.update(content=a, done=done)
                return {"ok": True}
            n = len(h["messages"]) + 1
            u, m = f"web-u{n}", f"web-a{n}"
            h["messages"][u] = {"id": u, "parentId": h["currentId"], "role": "user", "content": q}
            h["messages"][m] = {"id": m, "parentId": u, "role": "assistant", "content": a, "done": done}
            h["currentId"] = m
            return {"ok": True}
    for c in MOCK_CHATS:
        if c["id"] == cid:
            more = c.setdefault("more", [])
            if not q and more:
                more[-1] = (more[-1][0], a, done)
            else:
                more.append((q or "Und weiter?", a, done))
            c["updated_at"] = int(time.time())
            return {"ok": True}
    return {"ok": False}


def _summary(c: dict) -> dict:
    return {"id": c["id"], "title": c["title"], "updated_at": c["updated_at"], "created_at": c["updated_at"],
            "pinned": bool(c.get("pinned"))}


MOCK_CHATS_START = json.loads(json.dumps(MOCK_CHATS))

# Mitteilungen (OpenWebUI 0.14): Automationen, Kanäle, Posteingang – Zeiten in Nanosekunden.
# /mock/briefing, /mock/channel?text=…, /mock/announce?text=… spielen neue Einträge ein; /mock/posts zeigt Antworten.
MOCK_ME = "mock-user"
# Anmeldung für Konten im Hub: E-Mail → (Passwort, ID, Rolle, Name); Anmelde-Tokens gelten wie der API-Schlüssel
MOCK_LOGINS = {"anna@mock.test": ("mock-pass", MOCK_ME, "admin", "Anna"),
               "ben@mock.test": ("mock-pass", "mock-ben", "user", "Ben"),
               "mara@mock.test": ("mock-pass", "mock-mara", "user", "Mara")}
# Konten mit Zwei-Faktor-Anmeldung (OpenWebUI-MFA): Code aus der App bzw. Wiederherstellungscode
MOCK_MFA = {"mara@mock.test": ("123456", "RECOVER-0001")}
MOCK_CHALLENGES: dict[str, str] = {}
MOCK_USER_KEY = "sk-" + "5e" * 16   # API-Schlüssel der Mock-Konten (Schlüssel anlegen / eintragen)
MOCK_JWTS: dict[str, str] = {}


def _mock_jwt(uid: str) -> str:
    import base64 as _b
    import time as _t
    enc = lambda d: _b.urlsafe_b64encode(json.dumps(d).encode()).decode().rstrip("=")  # noqa: E731
    tok = enc({"alg": "HS256"}) + "." + enc({"id": uid, "exp": int(_t.time()) + 28 * 86400}) + "." + enc({"n": len(MOCK_JWTS)})
    MOCK_JWTS[tok] = uid
    return tok
MOCK_AUTOMATIONS: list = []
MOCK_CHANNELS = [{"id": "ch-familie", "name": "familie", "type": None, "last_message_at": _NOW * 10**9},
                 {"id": "ch-arbeit", "name": "arbeit", "type": None, "last_message_at": _NOW * 10**9}]
MOCK_CHANNEL_MSGS: dict = {"ch-familie": [], "ch-arbeit": []}
MOCK_INBOX: list = []
MOCK_POSTS: list = []
# wie echte Briefings: Emojis (mit Variantenzeichen) und eine Tabelle mit 4 Spalten
BRIEFING = ("## ☀️ Guten Morgen!\n\n🌤️ Heute in Freiburg: **14 °C**, vormittags Nebel, ab Mittag sonnig.\n\n"
            "### 📅 Termine heute\n\n"
            "| Zeit | Termin | Ort | Hinweis |\n|---|---|---|---|\n"
            "| 10:00 | Zahnarzt | Torstraße 4 | Karte mitnehmen |\n"
            "| 15:30 | Abholung Kita | – | ⏱ pünktlich |\n\n"
            "✅ **Nachrichten:** Der Gemeinderat hat den neuen Radweg an der Dreisam beschlossen.")


def _mock_briefing() -> dict:
    import time as _t
    n = len(MOCK_AUTOMATIONS) + 1
    cid = f"chat-briefing-{n}"
    MOCK_CHATS.insert(0, {"id": cid, "title": "Morgen-Briefing", "updated_at": int(_t.time()),
                          "q": "Erstelle mein Morgen-Briefing.", "a": BRIEFING})
    run = {"id": f"run-{n}", "automation_id": "auto-briefing", "chat_id": cid, "status": "success",
           "output": None, "created_at": _t.time_ns()}
    MOCK_AUTOMATIONS[:] = [{"id": "auto-briefing", "name": "Morgen-Briefing", "last_run": run}]
    return run


def _mock_channel_msg(text: str, who: str = "Anna") -> dict:
    import time as _t
    t = _t.time_ns()
    m = {"id": f"msg-{t}", "user_id": "user-" + who.lower(), "channel_id": "ch-familie", "content": text,
         "parent_id": None, "created_at": t, "updated_at": t, "user": {"id": "user-" + who.lower(), "name": who}}
    MOCK_CHANNEL_MSGS["ch-familie"].insert(0, m)
    MOCK_CHANNELS[0]["last_message_at"] = t
    return m

# Notizen wie /api/v1/notes (OpenWebUI 0.14): Zeiten in Nanosekunden
MOCK_NOTES_START = [
    {"id": "note-einkauf", "title": "Einkauf Samstag", "is_pinned": True, "updated_at": (_NOW - 86400) * 10**9,
     "data": {"content": {"md": "# Einkauf Samstag\n- Milch\n- Brot\n- Tomaten"}}},
    {"id": "note-garten", "title": "Ideen für den Garten", "is_pinned": False, "updated_at": (_NOW - 3600) * 10**9,
     "data": {"content": {"md": "## Beete\n\nHochbeet an der Südseite, daneben eine Kräuterspirale.\n\n## Wasser\n\nRegentonne am Fallrohr."}}},
]
MOCK_NOTES = json.loads(json.dumps(MOCK_NOTES_START))


LAST_REQUEST = {"image": False}  # für Tests: ging mit der letzten Frage ein Bild mit?


def _note_by_id(nid):
    return next((n for n in MOCK_NOTES if n["id"] == nid), None)


def _agent_demo(req):
    """Anfrage eines Coding-Agenten mit dem Auftrag „WERKSTATT-DEMO <datei> <text>“? -> (datei, text)."""
    if not req.get("tools"):
        return None
    names = {(t.get("function") or {}).get("name") for t in req["tools"]}
    if "write" not in names:
        return None
    for m in req.get("messages") or []:
        c = m.get("content")
        if isinstance(c, list):
            c = " ".join(p.get("text", "") for p in c if isinstance(p, dict))
        if m.get("role") == "user" and isinstance(c, str) and "WERKSTATT-DEMO " in c:
            rest = c.split("WERKSTATT-DEMO ", 1)[1].strip().split(" ", 1)
            if len(rest) == 2:
                return rest[0], rest[1].splitlines()[0]
    return None


class Handler(BaseHTTPRequestHandler):
    server_version = "mock-owui/0.1"
    token_delay = 0.02
    api_key = ""  # gesetzt: Anfragen ohne passenden Schlüssel bekommen 401 (wie OpenWebUI)

    def _denied(self):
        if not self.api_key or self.path in ("/api/version", "/health") or self.path.startswith("/mock/"):
            return False
        if self.path.rstrip("/") in ("/api/v1/auths/signin", "/api/v1/auths/mfa/verify"):
            return False
        auth = self.headers.get("Authorization", "")
        if auth == "Bearer " + self.api_key or auth[7:] in MOCK_JWTS:
            return False
        self._json(401, {"detail": "Not authenticated"})
        return True

    def log_message(self, fmt, *args):  # ruhiger Testlauf
        pass

    def _json(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n) if n else b""

    def do_GET(self):
        if self._denied():
            return
        if self.path == "/mock/reset":  # Testlauf beginnt: Chat-Liste wie beim Start (angepinnt/gelöscht)
            MOCK_CHATS[:] = json.loads(json.dumps(MOCK_CHATS_START))
            MOCK_NOTES[:] = json.loads(json.dumps(MOCK_NOTES_START))
            MOCK_AUTOMATIONS.clear(); MOCK_INBOX.clear(); MOCK_POSTS.clear()
            for v in MOCK_CHANNEL_MSGS.values():
                v.clear()
            return self._json(200, {"ok": True})
        if self.path == "/mock/last":
            return self._json(200, LAST_REQUEST)
        if self.path.startswith("/mock/"):
            from urllib.parse import parse_qs, urlsplit
            u = urlsplit(self.path)
            q = parse_qs(u.query)
            if u.path == "/mock/briefing":
                return self._json(200, _mock_briefing())
            if u.path == "/mock/channel":
                return self._json(200, _mock_channel_msg((q.get("text") or ["Kommst du heute zum Essen?"])[0],
                                                         (q.get("from") or ["Anna"])[0]))
            if u.path == "/mock/announce":
                import time as _t
                MOCK_INBOX.insert(0, {"id": f"n-{len(MOCK_INBOX) + 1}", "event_type": "system.announcement",
                                      "created_at": str(_t.time_ns()), "read_at": None, "seen_at": None,
                                      "title": "", "preview": "", "actor": None, "resource_type": None,
                                      "object_type": None,
                                      "data": {"message": (q.get("text") or ["Wartung heute um 22 Uhr"])[0]}})
                return self._json(200, MOCK_INBOX[0])
            if u.path == "/mock/continue":  # ?chat=…&q=…&a=…&done=0|1 (q leer = letzte Antwort ersetzen)
                g = lambda k, d="": (q.get(k) or [d])[0]
                r = _mock_continue(g("chat"), g("q"), g("a", "Weiter in der Weboberfläche."), g("done", "1") != "0")
                return self._json(200 if r["ok"] else 404, r)
            if u.path == "/mock/posts":
                return self._json(200, MOCK_POSTS)
        if self.path.rstrip("/") == "/api/v1/auths":
            # wie OpenWebUI: nur Sitzungen (JWT), API-Schlüssel bekommen 403
            auth = self.headers.get("Authorization", "")
            if auth[7:] in MOCK_JWTS:
                return self._json(200, {"id": MOCK_JWTS[auth[7:]], "name": "Mock", "role": "user"})
            if auth.startswith("Bearer sk-") or self.api_key:
                return self._json(403, {"detail": "A human session is required."})
            return self._json(200, {"id": MOCK_ME, "name": "Mock", "role": "user"})
        if self.path.rstrip("/") == "/api/v1/auths/api_key":   # nur der Hinweis auf den Schlüssel des Kontos
            k = self.api_key or MOCK_USER_KEY
            return self._json(200, {"api_key": f"{k[:3]}…{k[-4:]}"})
        if self.path.startswith("/api/v1/automations/list"):
            return self._json(200, {"items": MOCK_AUTOMATIONS, "total": len(MOCK_AUTOMATIONS)})
        if self.path.rstrip("/") == "/api/v1/channels":
            return self._json(200, MOCK_CHANNELS)
        if self.path.startswith("/api/v1/channels/") and "/messages" in self.path:
            cid = self.path.split("/")[4]
            return self._json(200, MOCK_CHANNEL_MSGS.get(cid, [])[:20])
        if self.path.startswith("/api/v1/notifications/inbox"):
            return self._json(200, {"items": MOCK_INBOX, "next_cursor": None})
        if self.path.startswith("/api/v1/notes/?page="):
            page = int(self.path.rsplit("=", 1)[1] or 1)
            return self._json(200, sorted(MOCK_NOTES, key=lambda n: -n["updated_at"]) if page == 1 else [])
        if self.path.startswith("/api/v1/notes/search?"):
            from urllib.parse import parse_qs, urlsplit
            q = (parse_qs(urlsplit(self.path).query).get("query") or [""])[0].lower()
            hits = [n for n in MOCK_NOTES if q in (n["title"] + " " + n["data"]["content"]["md"]).lower()]
            return self._json(200, {"items": hits, "total": len(hits)})
        if self.path.startswith("/api/v1/notes/"):
            n = _note_by_id(self.path.rstrip("/").rsplit("/", 1)[1])
            return self._json(200, n) if n else self._json(404, {"detail": "not found"})
        if self.path.rstrip("/") in ("/v1/models", "/models"):
            return self._json(200, {"object": "list", "data": [
                {"id": "mock-llm", "object": "model", "owned_by": "mock"},
                {"id": "tts-1", "object": "model", "owned_by": "mock"},
                {"id": "whisper-1", "object": "model", "owned_by": "mock"}]})
        if self.path == "/api/models":
            return self._json(200, OWUI_MODELS)
        if self.path == "/api/version":
            return self._json(200, {"version": "0.14.0-mock"})
        if self.path.startswith("/api/v1/files/") and self.path.endswith("/content"):
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(CHART_PNG)))
            self.end_headers()
            self.wfile.write(CHART_PNG)
            return
        if self.path == "/health":
            return self._json(200, {"status": True})
        if self.path.startswith("/api/v1/chats/?page="):
            page = int(self.path.rsplit("=", 1)[1] or 1)
            return self._json(200, [_summary(c) for c in MOCK_CHATS if not c.get("pinned")] if page == 1 else [])
        if self.path == "/api/v1/chats/pinned":
            return self._json(200, [_summary(c) for c in MOCK_CHATS if c.get("pinned")])
        if self.path.startswith("/api/v1/chats/search?"):
            from urllib.parse import parse_qs, urlsplit
            q = parse_qs(urlsplit(self.path).query)
            text = (q.get("text") or [""])[0].lower()
            page = int((q.get("page") or ["1"])[0] or 1)
            hits = [_summary(c) for c in MOCK_CHATS if text in (c["title"] + " " + c["q"] + " " + c["a"]).lower()]
            return self._json(200, hits if page == 1 else [])
        if self.path.startswith("/api/v1/chats/"):
            cid = self.path.rsplit("/", 1)[1]
            with LIVE_LOCK:
                live = json.loads(json.dumps(LIVE[cid])) if cid in LIVE else None
            if live:
                return self._json(200, live)
            if stored := _stored_chat(cid):
                return self._json(200, stored)
        self._json(404, {"error": "not found"})

    def do_PATCH(self):
        if self._denied():
            return
        if self.path.startswith("/api/v1/notifications/inbox/"):
            nid = self.path.rsplit("/", 1)[1]
            for n in MOCK_INBOX:
                if n["id"] == nid:
                    n["read_at"] = n["seen_at"] = str(__import__("time").time_ns())
                    return self._json(200, n)
        self._json(404, {"error": "not found"})

    def do_DELETE(self):
        if self._denied():
            return
        if self.path.startswith("/api/v1/notes/") and self.path.rstrip("/").endswith("/delete"):
            n = _note_by_id(self.path.split("/")[4])
            if n:
                MOCK_NOTES.remove(n)
            return self._json(200 if n else 404, True if n else {"detail": "not found"})
        cid = self.path.rstrip("/").rsplit("/", 1)[1]
        for c in list(MOCK_CHATS):
            if c["id"] == cid:
                MOCK_CHATS.remove(c)
                return self._json(200, True)
        self._json(401, {"detail": "not found"})

    def do_POST(self):
        if self._denied():
            return
        path = self.path.rstrip("/")
        raw = self._body()
        if path == "/api/v1/auths/signin":
            d = json.loads(raw or b"{}")
            u = MOCK_LOGINS.get(str(d.get("email", "")).lower())
            if not u or u[0] != d.get("password"):
                return self._json(400, {"detail": "The email or password provided is incorrect."})
            email = str(d.get("email", "")).lower()
            if email in MOCK_MFA:   # wie OpenWebUI: erst eine Challenge, das Token gibt es nach dem Code
                tok = u[1] + "." + "c" * 32 + str(len(MOCK_CHALLENGES))
                MOCK_CHALLENGES[tok] = email
                return self._json(200, {"next_step": "verify", "challenge_token": tok, "expires_in": 300})
            return self._json(200, {"id": u[1], "email": d["email"], "name": u[3], "role": u[2], "token": _mock_jwt(u[1])})
        if path == "/api/v1/auths/mfa/verify":
            d = json.loads(raw or b"{}")
            email = MOCK_CHALLENGES.get(str(d.get("challenge_token", "")))
            if not email:
                return self._json(401, {"detail": "This authentication step expired. Please start again."})
            code, rec = MOCK_MFA[email]
            if str(d.get("code", "")) != (rec if d.get("recovery") else code):
                return self._json(400, {"detail": "Invalid authentication code."})
            MOCK_CHALLENGES.pop(str(d.get("challenge_token", "")))
            u = MOCK_LOGINS[email]
            return self._json(200, {"id": u[1], "email": email, "name": u[3], "role": u[2], "token": _mock_jwt(u[1]),
                                    "token_type": "Bearer"})
        if path == "/api/v1/auths/api_key":
            return self._json(200, {"api_key": self.api_key or MOCK_USER_KEY})
        if path.startswith("/api/v1/chats/") and path.endswith("/runs/cancel"):
            cid = path.split("/")[4]
            with LIVE_LOCK:
                for m in (LIVE.get(cid) or {}).get("chat", {}).get("history", {}).get("messages", {}).values():
                    if m.get("role") == "assistant" and not m.get("done"):
                        m["done"] = True
            return self._json(200, {"status": True})
        if path.startswith("/api/v1/channels/") and path.endswith("/messages/post"):
            import time as _t
            body = json.loads(raw or b"{}")
            MOCK_POSTS.append({"channel_id": path.split("/")[4], **body})
            t = _t.time_ns()
            return self._json(200, {"id": f"msg-{t}", "user_id": MOCK_ME, "created_at": t, **body})
        if path == "/api/v1/chats/new":
            return self._json(200, {"id": str(uuid.uuid4())})
        if path == "/api/v1/notes/create" or (path.startswith("/api/v1/notes/") and path.endswith("/update")):
            req = json.loads(raw or b"{}")
            n = _note_by_id(path.split("/")[4]) if path.endswith("/update") else None
            if path.endswith("/update") and not n:
                return self._json(404, {"detail": "not found"})
            if not n:
                n = {"id": str(uuid.uuid4()), "is_pinned": False}
                MOCK_NOTES.append(n)
            n.update(title=req.get("title", ""), data=req.get("data") or {"content": {"md": ""}},
                     updated_at=int(time.time() * 10**9))
            return self._json(200, n)
        if path.startswith("/api/v1/notes/") and path.endswith("/pin"):
            n = _note_by_id(path.split("/")[4])
            if not n:
                return self._json(404, {"detail": "not found"})
            n["is_pinned"] = not n.get("is_pinned")
            return self._json(200, n)
        if path.startswith("/api/v1/chats/") and path.endswith("/pin"):
            cid = path.split("/")[4]
            for c in MOCK_CHATS:
                if c["id"] == cid:
                    c["pinned"] = not c.get("pinned")
                    return self._json(200, {**_summary(c), "chat": {}})
            return self._json(401, {"detail": "not found"})
        if path.startswith("/api/v1/chats/"):
            return self._json(200, {"id": path.rsplit("/", 1)[1]})
        if path == "/api/v1/system_model/follow_up/completions":
            return self._json(200, {"choices": [{"message": {"role": "assistant",
                                                             "content": json.dumps(FOLLOW_UPS, ensure_ascii=False)}}]})
        if path.endswith("/chat/completions"):
            req = json.loads(raw or b"{}")
            LAST_REQUEST["image"] = any(isinstance(m.get("content"), list) and
                                        any(p.get("type") == "image_url" for p in m["content"])
                                        for m in req.get("messages") or [])
            if path == "/api/chat/completions" and req.get("session_id") and "parent_id" in req:
                return self._native(req)
            demo = _agent_demo(req)
            if demo:
                return self._agent_reply(req, demo)
            if req.get("stream"):
                web = bool((req.get("features") or {}).get("web_search"))
                return self._stream(req.get("model", "mock-llm"), sources=web and path.startswith("/api/"))
            return self._json(200, {
                "id": "chatcmpl-mock", "object": "chat.completion", "created": int(time.time()),
                "model": req.get("model", "mock-llm"),
                "choices": [{"index": 0, "finish_reason": "stop",
                             "message": {"role": "assistant", "content": ANSWER}}]})
        if path.endswith("/audio/transcriptions"):
            return self._json(200, {"text": "Wie wird das Wetter morgen in Freiburg?"})
        if path == "/api/v1/audio/speech":
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(BEEP_WAV)))
            self.end_headers()
            self.wfile.write(BEEP_WAV)
            return
        if path.endswith("/audio/speech"):
            self.send_response(200)
            self.send_header("Content-Type", "audio/mpeg")
            self.send_header("Content-Length", str(len(FAKE_MP3)))
            self.end_headers()
            self.wfile.write(FAKE_MP3)
            return
        self._json(404, {"error": "not found"})

    def _native(self, req):
        um = req.get("user_message") or {}
        mid = req.get("id") or str(uuid.uuid4())
        web = bool((req.get("features") or {}).get("web_search"))
        with LIVE_LOCK:
            cid = req.get("chat_id") or str(uuid.uuid4())
            if cid not in LIVE:
                LIVE[cid] = _stored_chat(cid) or {"id": cid, "title": "", "chat": {"history": {"messages": {}}}}
            chat = LIVE[cid]
            msgs = chat["chat"]["history"]["messages"]
            msgs[um.get("id", mid + "-u")] = {"id": um.get("id"), "parentId": req.get("parent_id"),
                                              "role": "user", "content": um.get("content", "")}
            msgs[mid] = {"id": mid, "parentId": um.get("id"), "role": "assistant", "content": "", "done": False,
                         "model": req.get("model")}
            chat["chat"]["history"]["currentId"] = mid
        threading.Thread(target=_native_run, args=(chat, mid, um.get("content", ""), web, self.token_delay),
                         daemon=True).start()
        return self._json(200, {"status": True, "run_ids": [str(uuid.uuid4())], "chat_id": cid})

    def _agent_reply(self, req, demo):
        """Werkstatt-Agent nachspielen: erst ein Werkzeugaufruf `write`, nach dessen Ergebnis eine Zusammenfassung."""
        path, text = demo
        model = req.get("model", "mock-llm")
        done_tool = any(m.get("role") == "tool" for m in req.get("messages") or [])
        if done_tool:
            delta, finish = {"role": "assistant", "content": f"Fertig: {path} angelegt."}, "stop"
        else:
            args = json.dumps({"filePath": path, "content": text + "\n"}, ensure_ascii=False)
            delta = {"role": "assistant", "tool_calls": [{"index": 0, "id": "call_demo", "type": "function",
                                                           "function": {"name": "write", "arguments": args}}]}
            finish = "tool_calls"
        if not req.get("stream"):
            msg = dict(delta)
            if "tool_calls" in msg:
                msg["tool_calls"] = [{k: v for k, v in c.items() if k != "index"} for c in msg["tool_calls"]]
            return self._json(200, {"id": "chatcmpl-mock", "object": "chat.completion", "model": model,
                                    "choices": [{"index": 0, "finish_reason": finish, "message": msg}]})
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        for chunk in ({"choices": [{"index": 0, "delta": delta, "finish_reason": None}]},
                      {"choices": [{"index": 0, "delta": {}, "finish_reason": finish}]}):
            chunk.update({"id": "chatcmpl-mock", "object": "chat.completion.chunk", "model": model})
            self.wfile.write(f"data: {json.dumps(chunk, ensure_ascii=False)}\n\n".encode())
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def _stream(self, model, sources=False):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        if sources:
            self.wfile.write(f"data: {json.dumps(SOURCES, ensure_ascii=False)}\n\n".encode())
        words = ANSWER.split(" ")
        for i, w in enumerate(words):
            chunk = {"id": "chatcmpl-mock", "object": "chat.completion.chunk", "model": model,
                     "choices": [{"index": 0, "delta": {"content": w + (" " if i < len(words) - 1 else "")},
                                  "finish_reason": None}]}
            self.wfile.write(f"data: {json.dumps(chunk, ensure_ascii=False)}\n\n".encode())
            self.wfile.flush()
            time.sleep(self.token_delay)
        done = {"id": "chatcmpl-mock", "object": "chat.completion.chunk", "model": model,
                "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}]}
        self.wfile.write(f"data: {json.dumps(done)}\n\ndata: [DONE]\n\n".encode())
        self.wfile.flush()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=9100)
    ap.add_argument("--token-delay", type=float, default=0.02)
    ap.add_argument("--key", default="", help="nur Anfragen mit diesem API-Schlüssel annehmen")
    a = ap.parse_args()
    Handler.token_delay = a.token_delay
    Handler.api_key = a.key
    print(f"mock-owui hört auf {a.host}:{a.port}", flush=True)
    ThreadingHTTPServer((a.host, a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
