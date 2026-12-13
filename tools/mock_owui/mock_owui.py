#!/usr/bin/env python3
"""OpenAI-kompatibler Mock für Tests (LLM, STT, TTS) – nur Python-Standardbibliothek.

OpenWebUI wird im Testbed auf diesen Server zeigen (OPENAI_API_BASE_URL), damit
Integrationstests deterministisch und ohne echtes Sprachmodell laufen.

Start:  python3 tools/mock_owui/mock_owui.py --port 9100
"""
import argparse
import json
import time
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
        if self.path == "/health":
            return self._json(200, {"status": True})
        self._json(404, {"error": "not found"})

    def do_POST(self):
        path = self.path.rstrip("/")
        raw = self._body()
        if path.endswith("/chat/completions"):
            req = json.loads(raw or b"{}")
            if req.get("stream"):
                return self._stream(req.get("model", "mock-llm"))
            return self._json(200, {
                "id": "chatcmpl-mock", "object": "chat.completion", "created": int(time.time()),
                "model": req.get("model", "mock-llm"),
                "choices": [{"index": 0, "finish_reason": "stop",
                             "message": {"role": "assistant", "content": ANSWER}}]})
        if path.endswith("/audio/transcriptions"):
            return self._json(200, {"text": "Wie wird das Wetter morgen in Freiburg?"})
        if path.endswith("/audio/speech"):
            self.send_response(200)
            self.send_header("Content-Type", "audio/mpeg")
            self.send_header("Content-Length", str(len(FAKE_MP3)))
            self.end_headers()
            self.wfile.write(FAKE_MP3)
            return
        self._json(404, {"error": "not found"})

    def _stream(self, model):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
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
