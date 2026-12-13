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
import time
import uuid
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ANSWER = (
    "## Morgen in Freiburg\n\n"
    "- 14 °C, ab 15 Uhr Schauer [1]\n"
    "- Wind 15 km/h aus Südwest\n\n"
    "Nimm eine leichte Regenjacke mit. Am Vormittag bleibt es trocken.\n\n"
    "![Temperatur](https://example.com/temperatur.png)"
)
# Kleinste gültige MP3-ähnliche Nutzlast genügt für Format-/Header-Tests.
FAKE_MP3 = b"ID3\x03\x00\x00\x00\x00\x00\x00" + b"\xff\xfb\x90\x64" + b"\x00" * 400

OWUI_MODELS = {"data": [
    {"id": "mock-llm", "name": "mock-llm", "owned_by": "openai"},
    {"id": "ink-assistant", "name": "Ink Assistant", "owned_by": "openai", "preset": True,
     "info": {"base_model_id": "mock-llm", "meta": {"description": "Sprachassistent (Mock)",
                                                    "voice": {"voice": "nova"}}}}]}
SOURCES = {"sources": [{"source": {"name": "wetter freiburg", "type": "web_search"}, "document": ["a"],
                        "metadata": [{"source": "https://example.org/wetter", "title": "Wetter Freiburg",
                                      "link": "https://example.org/wetter"}]}]}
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


class Handler(BaseHTTPRequestHandler):
    server_version = "mock-owui/0.1"
    token_delay = 0.02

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
        if self.path.rstrip("/") in ("/v1/models", "/models"):
            return self._json(200, {"object": "list", "data": [
                {"id": "mock-llm", "object": "model", "owned_by": "mock"},
                {"id": "tts-1", "object": "model", "owned_by": "mock"},
                {"id": "whisper-1", "object": "model", "owned_by": "mock"}]})
        if self.path == "/api/models":
            return self._json(200, OWUI_MODELS)
        if self.path == "/api/version":
            return self._json(200, {"version": "0.14.0-mock"})
        if self.path == "/health":
            return self._json(200, {"status": True})
        if self.path.startswith("/api/v1/chats/?page="):
            page = int(self.path.rsplit("=", 1)[1] or 1)
            return self._json(200, MOCK_CHATS if page == 1 else [])
        if self.path.startswith("/api/v1/chats/"):
            cid = self.path.rsplit("/", 1)[1]
            for c in MOCK_CHATS:
                if c["id"] == cid:
                    return self._json(200, {"id": cid, "title": c["title"], "chat": {
                        "models": ["ink-assistant"], "history": {"currentId": cid + "-a", "messages": {
                            cid + "-u": {"id": cid + "-u", "parentId": None, "role": "user", "content": c["q"]},
                            cid + "-a": {"id": cid + "-a", "parentId": cid + "-u", "role": "assistant",
                                         "content": c["a"]}}}}})
        self._json(404, {"error": "not found"})

    def do_POST(self):
        path = self.path.rstrip("/")
        raw = self._body()
        if path == "/api/v1/chats/new":
            return self._json(200, {"id": str(uuid.uuid4())})
        if path.startswith("/api/v1/chats/"):
            return self._json(200, {"id": path.rsplit("/", 1)[1]})
        if path == "/api/v1/system_model/follow_up/completions":
            return self._json(200, {"choices": [{"message": {"role": "assistant",
                                                             "content": json.dumps(FOLLOW_UPS, ensure_ascii=False)}}]})
        if path.endswith("/chat/completions"):
            req = json.loads(raw or b"{}")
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
    a = ap.parse_args()
    Handler.token_delay = a.token_delay
    print(f"mock-owui hört auf {a.host}:{a.port}", flush=True)
    ThreadingHTTPServer((a.host, a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
