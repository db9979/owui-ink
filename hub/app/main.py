"""owui-ink-hub – Begleit-Server im Heimnetz (Phase 0: Grundgerüst).

Geplante Bereiche (siehe docs/konzept.md): virtuelles Gerät (WebAssembly),
Web-Flasher mit Firmware-Backup, OTA-Server, Geräteverwaltung, Relay-Modus.
Bisher umgesetzt: Health-Check, OTA-Manifest aus dem Firmware-Verzeichnis, Startseite.
"""
import hashlib
import json
import os
from pathlib import Path

from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from fastapi.staticfiles import StaticFiles

VERSION = "0.1.0"
FIRMWARE_DIR = Path(os.environ.get("OWUI_INK_FIRMWARE_DIR", "/data/firmware"))
STATIC_DIR = Path(__file__).parent / "static"

app = FastAPI(title="OWUI Ink Hub", version=VERSION)


@app.get("/health")
def health():
    return {"status": "ok", "version": VERSION}


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 16), b""):
            h.update(block)
    return h.hexdigest()


@app.get("/api/ota/manifest")
def ota_manifest():
    """Neueste Firmware für das Gerät. Erwartet <FIRMWARE_DIR>/<version>/owui-ink.bin."""
    if not FIRMWARE_DIR.is_dir():
        raise HTTPException(404, "Kein Firmware-Verzeichnis")
    builds = []
    for d in FIRMWARE_DIR.iterdir():
        image = d / "owui-ink.bin"
        if d.is_dir() and image.is_file():
            meta_file = d / "meta.json"
            meta = json.loads(meta_file.read_text()) if meta_file.is_file() else {}
            builds.append((d.name, image, meta))
    if not builds:
        raise HTTPException(404, "Keine Firmware gefunden")

    def key(b):
        return tuple(int(p) if p.isdigit() else 0 for p in b[0].split("."))

    name, image, meta = max(builds, key=key)
    return {
        "version": name,
        "url": f"/api/ota/firmware/{name}/owui-ink.bin",
        "size": image.stat().st_size,
        "sha256": _sha256(image),
        "notes": meta.get("notes", ""),
    }


@app.get("/api/ota/firmware/{version}/owui-ink.bin")
def ota_image(version: str):
    if "/" in version or ".." in version:
        raise HTTPException(400, "Ungültige Version")
    image = FIRMWARE_DIR / version / "owui-ink.bin"
    if not image.is_file():
        raise HTTPException(404, "Nicht gefunden")
    return FileResponse(image, media_type="application/octet-stream")


app.mount("/", StaticFiles(directory=STATIC_DIR, html=True), name="static")
