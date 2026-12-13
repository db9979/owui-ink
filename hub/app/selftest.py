"""Praxistest: prüft eine echte OpenWebUI auf alles, was OWUI Ink braucht.

Im Hub über „Verbindung prüfen“ (nutzt OWUI_URL und den API-Schlüssel des Hubs) oder am PC:

    OWUI_API_KEY=sk-… python -m app.selftest https://owui.example.org [--ask]

Jede Prüfung liefert ok (True/False/None = übersprungen) und einen kurzen Hinweis auf Deutsch.
Der Schlüssel wird nie ausgegeben.
"""
from __future__ import annotations

import asyncio
import io
import os
import struct
import sys
import time
import wave

import httpx


def _silence_wav(ms: int = 600) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(struct.pack("<h", 0) * (16 * ms))
    return buf.getvalue()


def _result(check_id: str, label: str, ok, detail: str, ms: int | None = None) -> dict:
    return {"id": check_id, "label": label, "ok": ok, "detail": detail, "ms": ms}


async def run_checks(base_url: str, api_key: str, ask: bool = False, model: str | None = None,
                     client: httpx.AsyncClient | None = None) -> dict:
    """Führt alle Prüfungen nacheinander aus und gibt {"ok", "checks", "models"} zurück."""
    base = base_url.rstrip("/")
    own = client is None
    client = client or httpx.AsyncClient(timeout=httpx.Timeout(60, connect=8))
    auth = {"Authorization": f"Bearer {api_key}"} if api_key else {}
    checks: list[dict] = []
    models: list[dict] = []

    async def timed(method: str, path: str, **kw):
        t = time.monotonic()
        r = await client.request(method, base + path, **kw)
        return r, int((time.monotonic() - t) * 1000)

    try:
        # 1. Erreichbar und wirklich OpenWebUI?
        try:
            r, ms = await timed("GET", "/api/version")
            is_json = r.headers.get("content-type", "").startswith("application/json")
            version = r.json().get("version") if is_json and r.status_code == 200 else None
            if version:
                checks.append(_result("reachable", "OpenWebUI erreichbar", True, f"Version {version}", ms))
            else:
                checks.append(_result("reachable", "OpenWebUI erreichbar", False,
                                      f"Antwort {r.status_code}, aber keine OpenWebUI-Version – zeigt die Adresse "
                                      "auf die OpenWebUI-Startseite?", ms))
                return {"ok": False, "checks": checks, "models": models}
        except httpx.HTTPError as e:
            checks.append(_result("reachable", "OpenWebUI erreichbar", False, f"Keine Verbindung ({type(e).__name__})"))
            return {"ok": False, "checks": checks, "models": models}

        # 2. Schlüssel und Modelle
        if not api_key:
            checks.append(_result("key", "API-Schlüssel", False, "Kein API-Schlüssel gesetzt"))
            return {"ok": False, "checks": checks, "models": models}
        r, ms = await timed("GET", "/api/models", headers=auth)
        if r.status_code in (401, 403):
            checks.append(_result("key", "API-Schlüssel", False,
                                  "Wird abgelehnt – in OpenWebUI unter Einstellungen → Konto einen neuen erzeugen "
                                  "(und API-Schlüssel in Admin → Einstellungen erlauben)", ms))
            return {"ok": False, "checks": checks, "models": models}
        data = r.json().get("data", []) if r.status_code == 200 else []
        for m in data:
            caps = ((m.get("info") or {}).get("meta") or {}).get("capabilities") or {}
            models.append({"id": m.get("id"), "name": m.get("name") or m.get("id"),
                           "vision": caps.get("vision", True) is not False,
                           "assistant": bool((m.get("info") or {}).get("base_model_id"))})
        checks.append(_result("key", "API-Schlüssel", r.status_code == 200, "gültig" if r.status_code == 200
                              else f"Antwort {r.status_code}", ms))
        n_assist = sum(1 for m in models if m["assistant"])
        checks.append(_result("models", "Modelle und Assistenten", bool(models),
                              f"{len(models)} Modelle, davon {n_assist} Assistenten" if models
                              else "Keine Modelle freigegeben – in OpenWebUI Modelle für diesen Nutzer freigeben", ms))
        n_vision = sum(1 for m in models if m["vision"])
        checks.append(_result("vision", "Bilder ansehen (Fragen zu Fotos)", n_vision > 0 if models else None,
                              f"{n_vision} Modelle können Bilder ansehen" if n_vision
                              else "Kein Modell mit Bildfähigkeit – Fotos lassen sich nicht fragen"))

        # 3. Sprache: Erkennung und Ausgabe
        try:
            r, ms = await timed("POST", "/api/v1/audio/transcriptions", headers=auth,
                                files={"file": ("test.wav", _silence_wav(), "audio/wav")}, data={"language": "de"})
            ok = r.status_code == 200
            checks.append(_result("stt", "Spracherkennung", ok, "eingerichtet" if ok else
                                  f"Antwort {r.status_code} – in Admin → Einstellungen → Audio eine Engine wählen", ms))
        except httpx.HTTPError as e:
            checks.append(_result("stt", "Spracherkennung", False, f"Fehler ({type(e).__name__})"))
        try:
            r, ms = await timed("POST", "/api/v1/audio/speech", headers=auth, json={"input": "Test.", "voice": ""})
            ok = r.status_code == 200 and r.headers.get("content-type", "").startswith("audio")
            checks.append(_result("tts", "Sprachausgabe", ok, f"{len(r.content)} Byte Audio" if ok else
                                  f"Antwort {r.status_code} – in Admin → Einstellungen → Audio eine Engine wählen", ms))
        except httpx.HTTPError as e:
            checks.append(_result("tts", "Sprachausgabe", False, f"Fehler ({type(e).__name__})"))

        # 4. Verlauf und Notizen
        r, ms = await timed("GET", "/api/v1/chats/?page=1", headers=auth)
        checks.append(_result("chats", "Verlauf", r.status_code == 200, "lesbar" if r.status_code == 200
                              else f"Antwort {r.status_code}", ms))
        r, ms = await timed("GET", "/api/v1/notes/?page=1", headers=auth)
        notes_ok = r.status_code == 200
        checks.append(_result("notes", "Notizen", notes_ok, "lesbar" if notes_ok else
                              f"Antwort {r.status_code} – Notizen in Admin → Einstellungen → Allgemein aktivieren "
                              "bzw. für den Nutzer erlauben", ms))

        # 5. Optional: eine echte Testfrage
        if ask and models:
            mid = model or models[0]["id"]
            try:
                r, ms = await timed("POST", "/api/chat/completions", headers=auth, json={
                    "model": mid, "stream": False,
                    "messages": [{"role": "user", "content": "Antworte nur mit dem Wort OK."}]})
                text = ""
                if r.status_code == 200:
                    text = ((r.json().get("choices") or [{}])[0].get("message") or {}).get("content", "")
                checks.append(_result("ask", f"Testfrage an {mid}", bool(text.strip()),
                                      f"Antwort: {' '.join(text.split())[:60]}" if text.strip() else f"Antwort {r.status_code}", ms))
            except httpx.HTTPError as e:
                checks.append(_result("ask", f"Testfrage an {mid}", False, f"Fehler ({type(e).__name__})"))
        else:
            checks.append(_result("ask", "Testfrage an ein Modell", None, "übersprungen"))
    finally:
        if own:
            await client.aclose()
    ok = all(c["ok"] is not False for c in checks if c["id"] not in ("vision", "notes"))
    return {"ok": ok, "checks": checks, "models": models}


def _main(argv: list[str]) -> int:
    args = [a for a in argv if not a.startswith("--")]
    if not args:
        print(__doc__)
        return 2
    model = next((a.split("=", 1)[1] for a in argv if a.startswith("--model=")), None)
    res = asyncio.run(run_checks(args[0], os.environ.get("OWUI_API_KEY", ""), ask="--ask" in argv, model=model))
    for c in res["checks"]:
        mark = {True: "OK  ", False: "FEHL", None: " –  "}[c["ok"]]
        ms = f" ({c['ms']} ms)" if c["ms"] is not None else ""
        print(f"[{mark}] {c['label']}: {c['detail']}{ms}")
    print("Ergebnis:", "alles bereit" if res["ok"] else "es fehlt noch etwas")
    return 0 if res["ok"] else 1


if __name__ == "__main__":
    sys.exit(_main(sys.argv[1:]))
