"""owui-ink-hub – Begleit-Server im Heimnetz (Phase 0: Grundgerüst).

Geplante Bereiche (siehe docs/konzept.md): virtuelles Gerät (WebAssembly),
Web-Flasher mit Firmware-Backup, OTA-Server, Geräteverwaltung, Relay-Modus.
Bisher umgesetzt: Health-Check, Status, Update per Portainer-API, OTA-Manifest, Startseite.
"""
import base64
import hashlib
import hmac
import json
import asyncio
import os
from pathlib import Path

import httpx
from fastapi import FastAPI, HTTPException, Request
from fastapi.responses import FileResponse, JSONResponse, Response
from fastapi.staticfiles import StaticFiles

def _read_version() -> str:
    for candidate in (Path(__file__).parent / "VERSION", Path(__file__).parents[2] / "VERSION"):
        if candidate.is_file():
            return candidate.read_text().strip()
    return "0.0.0"


VERSION = _read_version()
FIRMWARE_DIR = Path(os.environ.get("OWUI_INK_FIRMWARE_DIR", "/data/firmware"))
STATIC_DIR = Path(__file__).parent / "static"

OWUI_URL = os.environ.get("OWUI_URL", "").rstrip("/")
OWUI_API_KEY = os.environ.get("OWUI_API_KEY", "")
HUB_PASSWORD = os.environ.get("OWUI_INK_HUB_PASSWORD", "")
# Update über Portainer, zwei Wege (siehe docs/portainer.md):
# 1. Portainer-API mit Zugriffstoken – geht auch in der Community Edition (empfohlen).
PORTAINER_URL = os.environ.get("PORTAINER_URL", "").rstrip("/")
PORTAINER_API_TOKEN = os.environ.get("PORTAINER_API_TOKEN", "")
PORTAINER_STACK_NAME = os.environ.get("PORTAINER_STACK_NAME", "owui-ink")
PORTAINER_STACK_ID = os.environ.get("PORTAINER_STACK_ID", "")
# 2. Stack-Webhook (Business Edition bzw. GitOps-Webhook).
PORTAINER_WEBHOOK_URL = os.environ.get("PORTAINER_WEBHOOK_URL", "")
PORTAINER_VERIFY_TLS = os.environ.get("PORTAINER_VERIFY_TLS", "true") != "false"
RELEASES_URL = os.environ.get(
    "OWUI_INK_RELEASES_URL", "https://api.github.com/repos/db9979/owui-ink/releases/latest")
# Rückfall ohne GitHub-Release: VERSION-Datei auf dem main-Branch.
VERSION_FILE_URL = os.environ.get(
    "OWUI_INK_VERSION_URL", "https://raw.githubusercontent.com/db9979/owui-ink/main/VERSION")
# Ohne Login erreichbar: Health-Check und Firmware-Updates für das Gerät.
PUBLIC_PREFIXES = ("/health", "/api/ota/")

app = FastAPI(title="OWUI Ink Hub", version=VERSION)


def _authorized(header: str) -> bool:
    if not header.startswith("Basic "):
        return False
    try:
        user, _, password = base64.b64decode(header[6:]).decode().partition(":")
    except Exception:
        return False
    return hmac.compare_digest(user, "admin") and hmac.compare_digest(password, HUB_PASSWORD)


@app.middleware("http")
async def require_login(request: Request, call_next):
    if HUB_PASSWORD and not request.url.path.startswith(PUBLIC_PREFIXES):
        if not _authorized(request.headers.get("authorization", "")):
            return Response(status_code=401, headers={"WWW-Authenticate": 'Basic realm="OWUI Ink Hub"'})
    return await call_next(request)


@app.get("/health")
def health():
    return {"status": "ok", "version": VERSION}


@app.get("/api/status")
async def status():
    """Prüft, ob die konfigurierte OpenWebUI erreichbar ist und der API-Schlüssel gilt."""
    result = {"hub": VERSION, "owui_url": OWUI_URL or None, "password_set": bool(HUB_PASSWORD),
              "reachable": False, "api_key_valid": False, "owui_version": None, "models": None}
    if not OWUI_URL:
        result["error"] = "OWUI_URL ist nicht gesetzt"
        return result
    try:
        async with httpx.AsyncClient(timeout=8) as client:
            v = await client.get(f"{OWUI_URL}/api/version")
            result["reachable"] = v.status_code == 200
            if v.headers.get("content-type", "").startswith("application/json"):
                result["owui_version"] = v.json().get("version")
            if OWUI_API_KEY:
                m = await client.get(f"{OWUI_URL}/api/models",
                                     headers={"Authorization": f"Bearer {OWUI_API_KEY}"})
                result["api_key_valid"] = m.status_code == 200
                if m.status_code == 200:
                    result["models"] = len(m.json().get("data", []))
            else:
                result["error"] = "OWUI_API_KEY ist nicht gesetzt"
    except httpx.HTTPError as e:
        result["error"] = f"OpenWebUI nicht erreichbar: {type(e).__name__}"
    return result


def _version_tuple(v: str):
    return tuple(int(p) if p.isdigit() else 0 for p in v.lstrip("v").split("."))


@app.get("/api/update/check")
async def update_check():
    """Vergleicht die laufende Hub-Version mit dem neuesten GitHub-Release."""
    result = {"current": VERSION, "latest": None, "update_available": False,
              "can_apply": _update_method() is not None, "notes": "", "url": None}
    try:
        async with httpx.AsyncClient(timeout=8, headers={"Accept": "application/vnd.github+json"}) as c:
            r = await c.get(RELEASES_URL)
        if r.status_code == 200:
            data = r.json()
            latest = str(data.get("tag_name", "")).lstrip("v")
            result.update(latest=latest or None, notes=(data.get("body") or "")[:2000],
                          url=data.get("html_url"))
            result["update_available"] = bool(latest) and _version_tuple(latest) > _version_tuple(VERSION)
        elif r.status_code == 404:
            async with httpx.AsyncClient(timeout=8) as c:
                v = await c.get(VERSION_FILE_URL)
            if v.status_code == 200 and v.text.strip():
                latest = v.text.strip().lstrip("v")
                result.update(latest=latest, url="https://github.com/db9979/owui-ink/blob/main/CHANGELOG.md")
                result["update_available"] = _version_tuple(latest) > _version_tuple(VERSION)
            else:
                result["error"] = "Keine Versionsinformation gefunden"
        else:
            result["error"] = f"GitHub antwortet mit {r.status_code}"
    except httpx.HTTPError as e:
        result["error"] = f"Update-Prüfung fehlgeschlagen: {type(e).__name__}"
    return result


def _update_method():
    if PORTAINER_URL and PORTAINER_API_TOKEN:
        return "api"
    if PORTAINER_WEBHOOK_URL:
        return "webhook"
    return None


_background_tasks: set = set()


def _portainer_client(timeout: float) -> httpx.AsyncClient:
    return httpx.AsyncClient(base_url=PORTAINER_URL, timeout=timeout, verify=PORTAINER_VERIFY_TLS,
                             headers={"X-API-Key": PORTAINER_API_TOKEN})


async def _portainer_prepare() -> tuple[str, dict]:
    """Findet den Stack und baut die Redeploy-Anfrage. Fehler kommen sofort zurück (Token, Name …)."""
    async with _portainer_client(15) as c:
        if PORTAINER_STACK_ID:
            stack_id = PORTAINER_STACK_ID
        else:
            r = await c.get("/api/stacks")
            if r.status_code in (401, 403):
                raise HTTPException(502, "Portainer lehnt das Zugriffstoken ab (PORTAINER_API_TOKEN)")
            r.raise_for_status()
            matches = [st for st in r.json() if st.get("Name") == PORTAINER_STACK_NAME]
            if len(matches) != 1:
                raise HTTPException(409, f"Stack „{PORTAINER_STACK_NAME}“ in Portainer {'nicht gefunden' if not matches else 'mehrfach vorhanden'} – "
                                         "PORTAINER_STACK_NAME oder PORTAINER_STACK_ID setzen")
            stack_id = str(matches[0]["Id"])
        r = await c.get(f"/api/stacks/{stack_id}")
        if r.status_code in (401, 403):
            raise HTTPException(502, "Portainer lehnt das Zugriffstoken ab (PORTAINER_API_TOKEN)")
        if r.status_code == 404:
            raise HTTPException(409, f"Stack {stack_id} nicht gefunden (PORTAINER_STACK_ID)")
        r.raise_for_status()
        stack = r.json()
        endpoint = stack.get("EndpointId")
        env = stack.get("Env") or []
        # Neuer und alter Feldname, damit ältere Portainer-Versionen ebenfalls neu ziehen.
        repull = {"RepullImageAndRedeploy": True, "PullImage": True}
        git = stack.get("GitConfig")
        if git:
            auth = git.get("Authentication") or {}
            body = {"RepositoryReferenceName": git.get("ReferenceName", ""),
                    "RepositoryAuthentication": bool(auth),
                    "RepositoryUsername": auth.get("Username", ""),
                    "RepositoryPassword": "",  # leer = gespeicherte Zugangsdaten behalten
                    "Env": env, "Prune": False, **repull}
            return f"/api/stacks/{stack_id}/git/redeploy?endpointId={endpoint}", body
        r = await c.get(f"/api/stacks/{stack_id}/file")
        r.raise_for_status()
        body = {"StackFileContent": r.json()["StackFileContent"], "Env": env, "Prune": False, **repull}
        return f"/api/stacks/{stack_id}?endpointId={endpoint}", body


async def _portainer_redeploy(path: str, body: dict) -> None:
    # Läuft im Hintergrund: Portainer ersetzt dabei auch diesen Container, die Antwort kommt evtl. nie an.
    try:
        async with _portainer_client(600) as c:
            await c.put(path, json=body)
    except httpx.HTTPError:
        pass


@app.post("/api/update/apply")
async def update_apply(request: Request):
    """Löst das Update aus: Portainer zieht das neue Image und startet den Hub neu."""
    # Schutz gegen Cross-Site-Requests: Browser-Formulare können diesen Header nicht setzen.
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    method = _update_method()
    if method is None:
        raise HTTPException(409, "Update nicht eingerichtet: PORTAINER_URL und PORTAINER_API_TOKEN setzen – siehe docs/portainer.md")
    try:
        if method == "api":
            path, body = await _portainer_prepare()
            task = asyncio.create_task(_portainer_redeploy(path, body))
            _background_tasks.add(task)
            task.add_done_callback(_background_tasks.discard)
        else:
            async with httpx.AsyncClient(timeout=15, verify=PORTAINER_VERIFY_TLS) as c:
                r = await c.post(PORTAINER_WEBHOOK_URL)
            if r.status_code >= 300:
                raise HTTPException(502, f"Portainer antwortet mit {r.status_code}")
    except httpx.HTTPStatusError as e:
        raise HTTPException(502, f"Portainer antwortet mit {e.response.status_code}")
    except httpx.HTTPError as e:
        raise HTTPException(502, f"Portainer nicht erreichbar: {type(e).__name__}")
    return JSONResponse({"status": "gestartet",
                         "message": "Portainer lädt das neue Image; der Hub startet in etwa einer Minute neu."},
                        status_code=202)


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
