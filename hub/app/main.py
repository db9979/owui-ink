"""owui-ink-hub – Begleit-Server im Heimnetz (Phase 0: Grundgerüst).

Geplante Bereiche (siehe docs/konzept.md): virtuelles Gerät (WebAssembly),
Web-Flasher mit Firmware-Backup, OTA-Server, Geräteverwaltung, Relay-Modus.
Bisher umgesetzt: Health-Check, Status, Update per Portainer-API, OTA-Manifest, Startseite,
virtuelles Gerät unter /device/ mit Proxy zur OpenWebUI (API-Schlüssel bleibt auf dem Server).
"""
import base64
import io
import ipaddress
import socket
import hashlib
import hmac
import json
import asyncio
import os
import re
import shutil
import secrets
import time
import zipfile
from pathlib import Path
from urllib.parse import urljoin, urlsplit

import httpx
from fastapi import FastAPI, HTTPException, Request
from fastapi.responses import FileResponse, JSONResponse, RedirectResponse, Response, StreamingResponse
from fastapi.staticfiles import StaticFiles

from .accounts import SESSION_COOKIE, SESSION_TTL_S, Accounts
from .firmware import FirmwareFetcher, flash_file, flash_manifest
from .inbox import Inbox
from .ipblock import FAIL_MAX, IpBlock, block_minutes
from .selftest import measure_speed, run_checks

def _read_version() -> str:
    for candidate in (Path(__file__).parent / "VERSION", Path(__file__).parents[2] / "VERSION"):
        if candidate.is_file():
            return candidate.read_text().strip()
    return "0.0.0"


VERSION = _read_version()
FIRMWARE_DIR = Path(os.environ.get("OWUI_INK_FIRMWARE_DIR", "/data/firmware"))
STATIC_DIR = Path(__file__).parent / "static"
# Virtuelles Gerät (WebAssembly-Build aus web/device, im Image unter static/device)
DEVICE_DIR = Path(os.environ.get("OWUI_INK_DEVICE_DIR", STATIC_DIR / "device"))

# Einstellungen, die im Hub gepflegt werden (Volume /data im Stack)
DATA_DIR = Path(os.environ.get("OWUI_INK_DATA_DIR", "/data"))
QUICK_FILE = DATA_DIR / "settings" / "quick.json"
QUICK_MAX, QUICK_LABEL_MAX, QUICK_PROMPT_MAX = 8, 40, 1000
DEVICE_SETTINGS_FILE = DATA_DIR / "settings" / "device.json"   # im Hub gewünschte Einstellungen
REMINDERS_FILE = DATA_DIR / "settings" / "reminders.json"        # Erinnerungen je Gerät (auch vom Handy angelegt)
DEVICE_REPORT_FILE = DATA_DIR / "settings" / "report.json"     # letzter Bericht des Geräts
# Mehrere Geräte: das erste (bzw. das virtuelle) nutzt die Dateien oben, gekoppelte Geräte eigene je Geräte-ID.
BATTERY_KEEP_S = 7 * 86400
POWER_MODES = ("active", "idle", "standby")
SNAPSHOT_MAX_BYTES = 4 << 20


def _dev_file(base: Path, dev: str) -> Path:
    return base if not dev else base.with_name(f"{base.stem}-{dev}{base.suffix}")


def _battery_file(dev: str) -> Path:
    return _dev_file(DATA_DIR / "settings" / "battery.json", dev)


def _usage_file(dev: str) -> Path:
    return _dev_file(DATA_DIR / "settings" / "usage.json", dev)


def _snapshot_file(dev: str) -> Path:
    return _dev_file(DATA_DIR / "settings" / "snapshot.png", dev)
# Wertebereiche wie DeviceSettings::Clamp (device_settings.cc)
DEVICE_SETTING_RANGES = {"volume": (0, 100), "light": (0, 100), "warmth": (0, 100),
                         "light_off_s": (0, 3600), "font": (0, 2), "sleep_min": (0, 240),
                         "inbox_min": (0, 240), "start_recent": (0, 4), "start_tiles": (0, 31)}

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
# Woher die Update-Prüfung die neueste Version holt: Web-Adresse des Repos auf GitHub oder einem eigenen Gitea.
UPDATE_REPO = os.environ.get("OWUI_INK_UPDATE_REPO", "https://github.com/db9979/owui-ink").strip().rstrip("/")
UPDATE_BRANCH = os.environ.get("OWUI_INK_UPDATE_BRANCH", "main")


def _update_source(repo: str, branch: str) -> dict:
    """Adressen für Release, VERSION-Datei und CHANGELOG – GitHub oder Gitea (Gitea-API ist ähnlich aufgebaut)."""
    from urllib.parse import urlparse
    u = urlparse(repo)
    path = u.path.strip("/").removesuffix(".git")
    if u.hostname in ("github.com", "www.github.com"):
        return {"name": "GitHub", "host": "api.github.com",
                "releases": f"https://api.github.com/repos/{path}/releases/latest",
                "version": f"https://raw.githubusercontent.com/{path}/{branch}/VERSION",
                "changelog": f"https://github.com/{path}/blob/{branch}/CHANGELOG.md"}
    base = f"{u.scheme}://{u.netloc}"
    return {"name": "Gitea", "host": u.hostname,
            "releases": f"{base}/api/v1/repos/{path}/releases/latest",
            "version": f"{base}/{path}/raw/branch/{branch}/VERSION",
            "changelog": f"{base}/{path}/src/branch/{branch}/CHANGELOG.md"}


UPDATE_SOURCE = _update_source(UPDATE_REPO, UPDATE_BRANCH)
RELEASES_URL = os.environ.get("OWUI_INK_RELEASES_URL", UPDATE_SOURCE["releases"])
VERSION_FILE_URL = os.environ.get("OWUI_INK_VERSION_URL", UPDATE_SOURCE["version"])  # Rückfall ohne Release


def _update_token() -> str:
    """Token nur für private Repos (Gitea: Leserecht auf das Repo); aus Datei (Docker-Secret) oder Variable."""
    f = os.environ.get("OWUI_INK_UPDATE_TOKEN_FILE", "")
    if f:
        try:
            return Path(f).read_text().strip()
        except OSError:
            return ""
    return os.environ.get("OWUI_INK_UPDATE_TOKEN", "").strip()
# Ohne Login erreichbar: Health-Check, Firmware-Updates und die Kopplung (mit Einmalcode).
PUBLIC_PREFIXES = ("/health", "/api/ota/", "/api/device/pair")
# Mit Gerätetoken (aus der Kopplung) erreichbar, auch wenn der Hub ein Passwort hat
DEVICE_TOKEN_PREFIXES = ("/api/device/", "/api/books", "/api/werkstatt/")
DEVICE_API_KEY = os.environ.get("OWUI_INK_DEVICE_API_KEY", "")  # leer = OWUI_API_KEY

app = FastAPI(title="OWUI Ink Hub", version=VERSION)

# Konten (docs/konten.md): Anmeldung mit dem OpenWebUI-Konto, Geräte je Nutzer, Zugang bleibt im Hub
ACCOUNTS_RAW = os.environ.get("OWUI_INK_ACCOUNTS")   # None = kommt im Container nicht an


def _flag_on(v: str | None) -> bool:
    # großzügig lesen: Portainer übernimmt Anführungszeichen und Leerzeichen mit in den Wert
    return (v or "").strip().strip("\"'").strip().lower() in ("1", "on", "true", "ja", "yes", "an")


ACCOUNTS_ON = _flag_on(ACCOUNTS_RAW)
accounts = Accounts(DATA_DIR, OWUI_URL) if ACCOUNTS_ON else None
# Ohne Anmeldung erreichbar, wenn Konten an sind (die Seiten selbst enthalten keine Daten)
ACCOUNT_PUBLIC = ("/health", "/api/ota/", "/api/device/pair", "/api/auth/login", "/api/auth/mfa")   # Kopplung: start, poll (alter Weg: 410)
# Nur für Admins (Hub-Passwort oder OpenWebUI-Admin); Geräte nur, wenn sie einem Admin gehören
ADMIN_PREFIXES = ("/api/status", "/api/update/", "/api/pair/code", "/api/pair/devices", "/api/selftest",
                  "/api/werkstatt/", "/vorschau", "/api/security/", "/api/accounts", "/api/backup", "/api/firmware",
                  "/api/audit")

# IP-Sperre nach 5 Fehlanmeldungen (ipblock.py); gilt mit und ohne Konten
ipblock = IpBlock(DATA_DIR)
BLOCK_OPEN = ("/health", "/api/ota/")   # bleibt erreichbar: Gesundheitsprüfung und Firmware-Updates


def _block_log(ip: str, reason: str) -> None:
    if accounts is not None:
        accounts.audit("ip-blocked", ip=ip, reason=reason)
    print(f"[hub] Adresse {ip} gesperrt nach {reason}", flush=True)
    _notify_admins({"id": f"h:block:{ip}:{int(time.time())}", "title": "Adresse gesperrt",
                    "text": f"{ip} ist nach {FAIL_MAX} Fehlanmeldungen ({reason}) für {block_minutes()} Minuten gesperrt. "
                            "Freigeben: Hub → System → Gesperrte Adressen."})


ipblock.on_block = _block_log


def _authorized(header: str) -> bool:
    if not header.startswith("Basic "):
        return False
    try:
        user, _, password = base64.b64decode(header[6:]).decode().partition(":")
    except Exception:
        return False
    return hmac.compare_digest(user, "admin") and hmac.compare_digest(password, HUB_PASSWORD)


def _device_token_ok(header: str, path: str) -> bool:
    if not header.startswith("Bearer ") or not path.startswith(DEVICE_TOKEN_PREFIXES):
        return False
    digest = hashlib.sha256(header[7:].strip().encode()).hexdigest()
    return any(hmac.compare_digest(digest, d.get("token_sha256", "")) for d in _devices())


def _web_device(uid: str) -> str:
    """Virtuelles Gerät eines angemeldeten Nutzers (eigene Ablage im Hub)."""
    return hashlib.sha256(("web:" + uid).encode()).hexdigest()[:12]


def _device_id(request: Request) -> str:
    """Welches Gerät: aus dem Gerätetoken (gekoppelt), sonst ?device=<id> aus der Hub-Seite, sonst das erste.
    Mit Konten sieht ein Nutzer nur seine eigenen Geräte und sein virtuelles Gerät."""
    who = _who(request)
    if who.get("device") is not None:
        return _first_or(str(who["device"].get("id", "")))
    q = request.query_params.get("device", "")
    q = q if re.fullmatch(r"[0-9a-f]{12}", q) else ""
    if accounts is None or who.get("admin") and not who.get("user"):
        return q
    uid = who.get("user") or ""
    own = {_web_device(uid)} | {str(d.get("id")) for d in _devices() if d.get("user") == uid}
    if not q:
        return _web_device(uid)
    if q in own or who.get("admin"):
        return _first_or(q)
    raise HTTPException(403, "Nicht dein Gerät")


def _first_or(dev: str) -> str:
    """Das zuerst gekoppelte Gerät behält die bisherigen Dateien (keine Umstellung für bestehende Hubs)."""
    devs = _devices()   # (gilt nicht für Geräte mit Konto: die haben immer eigene Dateien)
    return "" if devs and devs[0].get("id") == dev and not devs[0].get("user") else dev


def _token_device(auth: str) -> dict | None:
    if not auth.startswith("Bearer "):
        return None
    digest = hashlib.sha256(auth[7:].strip().encode()).hexdigest()
    for d in _devices():
        if hmac.compare_digest(digest, d.get("token_sha256", "")):
            return d
    return None


def _identify(request: Request) -> dict:
    """Wer fragt: {"admin": bool, "user": OpenWebUI-Nutzer-ID|None, "device": Geräteeintrag|None, "via": …}"""
    auth = request.headers.get("authorization", "")
    if accounts is not None:
        # Eine Konto-Sitzung geht vor: der Browser schickt ein früher eingegebenes Hub-Passwort sonst immer weiter
        sid = request.cookies.get(SESSION_COOKIE, "")
        e = accounts.session(sid) if sid else None
        if e:
            u = accounts.user(e["user"]) or {}
            return {"admin": u.get("role") == "admin", "user": e["user"], "device": None, "via": "session", "sid": sid}
    if HUB_PASSWORD and _authorized(auth):
        return {"admin": True, "user": None, "device": None, "via": "basic"}
    dev = _token_device(auth)
    if dev is not None:
        uid = dev.get("user")
        if accounts is None or not uid:   # ohne Konten bzw. altes Gerät: wie bisher
            return {"admin": True, "user": None, "device": dev, "via": "device"}
        u = accounts.user(uid) or {}
        return {"admin": u.get("role") == "admin", "user": uid, "device": dev, "via": "device", "known": bool(u)}
    if accounts is not None:
        return {"admin": False, "user": None, "device": None, "via": None}
    # ohne Konten: offen bzw. mit Hub-Passwort (dann hat die Middleware schon geprüft)
    return {"admin": True, "user": None, "device": None, "via": "open"}


def _who(request: Request) -> dict:
    w = getattr(request.state, "who", None)
    return w if w is not None else _identify(request)


@app.middleware("http")
async def require_login(request: Request, call_next):
    path = request.url.path
    ip = _client_ip(request)
    auth = request.headers.get("authorization", "")
    left = ipblock.blocked(ip)
    if left and not path.startswith(BLOCK_OPEN) and not _known_client(request):
        if not path.startswith(("/api/", "/vorschau")):
            mins = max(1, (left + 59) // 60)
            return Response(f"<!doctype html><meta charset=utf-8><title>Gesperrt</title><body style='font-family:sans-serif;"
                            f"max-width:32em;margin:15vh auto;padding:0 1em'><h1>Vorübergehend gesperrt</h1><p>Von dieser "
                            f"Adresse kamen zu viele Fehlanmeldungen. Bitte in {mins} Minuten noch einmal versuchen.</p>",
                            status_code=429, media_type="text/html", headers={"Retry-After": str(left)})
        return _blocked_response(left)
    if HUB_PASSWORD and auth.startswith("Basic ") and not _authorized(auth):
        # falsches Hub-Passwort zählt als Fehlanmeldung
        if ipblock.fail(ip, "Hub-Passwort"):
            return _blocked_response(ipblock.blocked(ip))
    if accounts is None:
        if HUB_PASSWORD and not path.startswith(PUBLIC_PREFIXES):
            if not _authorized(auth) and not _device_token_ok(auth, path):
                return Response(status_code=401, headers={"WWW-Authenticate": 'Basic realm="OWUI Ink Hub"'})
        request.state.who = _identify(request)
        return await call_next(request)
    # Mit Konten: Seiten frei, Daten nur angemeldet; Verwaltung nur für Admins
    who = _identify(request)
    request.state.who = who
    if path.startswith(ACCOUNT_PUBLIC) or not path.startswith(("/api/", "/vorschau")):
        return await call_next(request)
    if who["via"] is None:
        return JSONResponse({"detail": "Bitte anmelden."}, status_code=401)
    if who["via"] == "device" and not path.startswith(DEVICE_TOKEN_PREFIXES):
        return JSONResponse({"detail": "Für Geräte nicht freigegeben"}, status_code=403)
    write = request.method not in ("GET", "HEAD")
    admin_only = path.startswith(ADMIN_PREFIXES) or path == "/api/pair" or (
        write and (path.startswith("/api/books") or path == "/api/device/quick"))
    if admin_only and not who["admin"]:
        return JSONResponse({"detail": "Nur für Admins"}, status_code=403)
    return await call_next(request)


@app.middleware("http")
async def device_no_cache(request: Request, call_next):
    # Nach einem Update sollen Seite und WebAssembly zusammenpassen: immer neu prüfen (ETag → 304)
    response = await call_next(request)
    path = request.url.path
    if path.startswith(("/device", "/vorschau", "/vendor/")) or path in (
            "/", "/index.html", "/hub.js", "/hub.css", "/ui.css", "/photo.html", "/flash.html", "/flash.js"):
        response.headers.setdefault("Cache-Control", "no-cache")
    return response


@app.get("/health")
def health():
    return {"status": "ok", "version": VERSION}


@app.get("/api/status")
async def status():
    """Prüft, ob die konfigurierte OpenWebUI erreichbar ist und der API-Schlüssel gilt."""
    result = {"hub": VERSION, "owui_url": OWUI_URL or None, "password_set": bool(HUB_PASSWORD),
              "reachable": False, "api_key_valid": False, "owui_version": None, "models": None,
              "inbox": {"last_poll": int(INBOX.last_poll), "error": INBOX.last_error},
              "backup": {"enabled": AUTO_BACKUP, **auto_backup_state},
              "firmware": {"auto": FIRMWARE_AUTO, "last_check": firmware.state["last_check"], "error": firmware.state["error"]}}
    if accounts is not None:
        users = accounts.list_users()
        result["accounts"] = {"users": len(users), "with_access": sum(1 for u in users if u["access"]),
                              "access_bad": [u["name"] or u["email"] for u in users if u["access_bad"]]}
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
    """Vergleicht die laufende Hub-Version mit dem neuesten Release auf GitHub oder Gitea (OWUI_INK_UPDATE_REPO)."""
    src = UPDATE_SOURCE
    result = {"current": VERSION, "latest": None, "update_available": False,
              "can_apply": _update_method() is not None, "notes": "", "url": None, "source": src["name"],
              # Woher die Prüfung kommt – damit im Hub sichtbar ist, ob OWUI_INK_UPDATE_REPO ankommt
              "source_url": UPDATE_REPO, "source_default": not os.environ.get("OWUI_INK_UPDATE_REPO", "").strip(),
              "ahead": False,
              # Ob OWUI_INK_ACCOUNTS im Container ankommt (wie bei der Update-Quelle, zur Fehlersuche)
              "accounts": {"on": accounts is not None,
                           "env": None if ACCOUNTS_RAW is None else ACCOUNTS_RAW.strip()[:24]}}
    headers = {"Accept": "application/vnd.github+json" if src["name"] == "GitHub" else "application/json"}
    token = _update_token()
    if token:   # nur an die Quelle selbst, nie an fremde Adressen
        headers["Authorization"] = ("Bearer " if src["name"] == "GitHub" else "token ") + token
    try:
        async with httpx.AsyncClient(timeout=8, headers=headers, follow_redirects=False) as c:
            r = await c.get(RELEASES_URL)
        if r.status_code == 200:
            data = r.json()
            latest = str(data.get("tag_name", "")).lstrip("v")
            result.update(latest=latest or None, notes=(data.get("body") or "")[:2000],
                          url=data.get("html_url"))
            result["update_available"] = bool(latest) and _version_tuple(latest) > _version_tuple(VERSION)
        elif r.status_code == 404:
            async with httpx.AsyncClient(timeout=8, headers=headers, follow_redirects=False) as c:
                v = await c.get(VERSION_FILE_URL)
            if v.status_code == 200 and v.text.strip():
                latest = v.text.strip().lstrip("v")
                result.update(latest=latest, url=src["changelog"])
                result["update_available"] = _version_tuple(latest) > _version_tuple(VERSION)
            else:
                result["error"] = "Keine Versionsinformation gefunden"
        else:
            result["error"] = f"{src['name']} antwortet mit {r.status_code}" + (
                " – privates Repo? Dann OWUI_INK_UPDATE_TOKEN_FILE setzen" if r.status_code in (401, 403) else "")
    except httpx.HTTPError as e:
        result["error"] = f"Update-Prüfung fehlgeschlagen: {type(e).__name__}"
    # Neuer als die Quelle: Quelle hängt hinterher (z. B. GitHub ohne Spiegel) oder ist die falsche
    result["ahead"] = bool(result["latest"]) and _version_tuple(VERSION) > _version_tuple(result["latest"])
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
    await _update_start()
    return JSONResponse({"status": "gestartet",
                         "message": "Portainer lädt das neue Image; der Hub startet in etwa einer Minute neu."},
                        status_code=202)


async def _update_start() -> None:
    """Portainer zieht die neuen Images und startet den Stack neu (Knopf und nächtliches Update)."""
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


# ------------------------------------------------------------------ Nachts automatisch aktualisieren
# Zwischen 3 und 5 Uhr (Zeitzone des Containers, TZ) spielt der Hub ein neues Release selbst über Portainer ein –
# nur wenn die Werkstatt gerade keinen Auftrag bearbeitet (der Neustart würde ihn abbrechen) und höchstens einmal
# je Version und Nacht. OWUI_INK_AUTO_UPDATE=0 schaltet es ganz ab, sonst gilt der Schalter unter System.

AUTO_UPDATE_ENV = os.environ.get("OWUI_INK_AUTO_UPDATE", "").strip()
AUTO_UPDATE_HOURS = (3, 5)
AUTO_UPDATE_EVERY_S = 1800
AUTO_UPDATE_PENDING_S = 1200   # so lange darf der Neustart nach dem Auslösen dauern


def _auto_update_file() -> Path:
    return DATA_DIR / "auto_update.json"


def _auto_update_state() -> dict:
    st = _read_json(_auto_update_file(), {})
    return st if isinstance(st, dict) else {}


def _auto_update_save(st: dict) -> None:
    try:
        _write_json(_auto_update_file(), st)
    except OSError as e:
        print(f"[hub] auto_update.json nicht gespeichert: {e}", flush=True)


def _auto_update_on(st: dict) -> bool:
    if AUTO_UPDATE_ENV == "0":
        return False
    return bool(st.get("enabled", True))


async def _werkstatt_busy() -> str:
    """Leer, wenn die Werkstatt frei ist (oder es keine gibt); sonst der Grund zum Warten."""
    if not WERKSTATT_URL:
        return ""
    try:
        async with httpx.AsyncClient(timeout=15) as c:
            d = (await c.get(f"{WERKSTATT_URL}/status")).json()
    except (httpx.HTTPError, ValueError):
        return ""   # Werkstatt läuft nicht: es gibt nichts abzubrechen, das Update hilft ihr eher
    if d.get("busy") or d.get("queue"):
        return "Werkstatt bearbeitet einen Auftrag"
    return ""


async def auto_update_tick(now: time.struct_time | None = None) -> str:
    """Einmal prüfen und ggf. auslösen. Liefert, was passiert ist (steht auch unter System)."""
    st = _auto_update_state()
    now = now or time.localtime()
    if st.get("pending_to") and st.get("pending_from") == VERSION and \
            time.time() - st.get("pending_at", 0) > AUTO_UPDATE_PENDING_S:
        st["last_error"] = f"Update auf {st['pending_to']} hat den Hub nicht neu gestartet"
        for k in ("pending_to", "pending_from", "pending_at"):
            st.pop(k, None)
        _auto_update_save(st)
    if not _auto_update_on(st) or _update_method() is None:
        return "aus"
    if not AUTO_UPDATE_HOURS[0] <= now.tm_hour < AUTO_UPDATE_HOURS[1]:
        return "außerhalb des Zeitfensters"

    def note(text: str) -> str:
        st["last_check"] = {"at": int(time.time()), "result": text}
        _auto_update_save(st)
        return text
    chk = await update_check()
    if chk.get("error"):
        return note(chk["error"])
    if not chk.get("update_available"):
        return note("aktuell")
    latest = chk["latest"]
    tried = f"{latest}@{time.strftime('%Y-%m-%d', now)}"
    if st.get("tried") == tried:
        return note(f"{latest} heute Nacht schon versucht")
    busy = await _werkstatt_busy()
    if busy:
        return note(f"{latest} wartet: {busy}")
    st.update(tried=tried, pending_from=VERSION, pending_to=latest, pending_at=int(time.time()))
    try:
        await _update_start()
    except HTTPException as e:
        for k in ("pending_to", "pending_from", "pending_at"):
            st.pop(k, None)
        st["last_error"] = str(e.detail)
        return note(f"Update auf {latest} nicht gestartet: {e.detail}")
    if accounts is not None:
        accounts.audit("auto-update", version=latest, previous=VERSION)
    return note(f"Update auf {latest} gestartet")


def _auto_update_after_restart() -> None:
    """Nach dem Neustart: geklappt? Dann Admins benachrichtigen."""
    st = _auto_update_state()
    if not st.get("pending_to") or st.get("pending_from") == VERSION:
        return
    prev = st.get("pending_from", "?")
    st["last_applied"] = {"at": int(time.time()), "from": prev, "to": VERSION}
    st.pop("last_error", None)
    for k in ("pending_to", "pending_from", "pending_at"):
        st.pop(k, None)
    _auto_update_save(st)
    _notify_admins({"id": f"h:auto-update:{VERSION}", "title": "Hub aktualisiert",
                    "text": f"Der Hub hat sich heute Nacht von {prev} auf {VERSION} aktualisiert "
                            "(Werkstatt eingeschlossen)."})


async def _auto_update_loop():
    await asyncio.sleep(90)
    while True:
        try:
            await auto_update_tick()
        except Exception as e:  # Schleife darf nie sterben
            print(f"[hub] nächtliches Update: {type(e).__name__}: {e}", flush=True)
        await asyncio.sleep(AUTO_UPDATE_EVERY_S)


@app.on_event("startup")
async def _start_auto_update():
    _auto_update_after_restart()
    if AUTO_UPDATE_ENV != "0" and _bg_tasks.get("auto_update") is None:
        _bg_tasks["auto_update"] = asyncio.create_task(_auto_update_loop())


@app.get("/api/update/auto")
def auto_update_get():
    st = _auto_update_state()
    return {"enabled": _auto_update_on(st), "locked": AUTO_UPDATE_ENV == "0", "configured": _update_method() is not None,
            "hours": list(AUTO_UPDATE_HOURS), "last_check": st.get("last_check"), "last_applied": st.get("last_applied"),
            "last_error": st.get("last_error", ""), "pending_to": st.get("pending_to", "")}


@app.put("/api/update/auto")
async def auto_update_put(request: Request):
    _require_header(request)
    body = await request.json()
    if not isinstance(body, dict) or not isinstance(body.get("enabled"), bool):
        raise HTTPException(400, "enabled (true/false) erwartet")
    if AUTO_UPDATE_ENV == "0":
        raise HTTPException(409, "Im Stack abgeschaltet (OWUI_INK_AUTO_UPDATE=0)")
    st = _auto_update_state()
    st["enabled"] = body["enabled"]
    _auto_update_save(st)
    if accounts is not None:
        accounts.audit("auto-update-setting", enabled=body["enabled"], by=_who(request).get("user") or "admin")
    return auto_update_get()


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
        if d.is_dir() and image.is_file() and not d.name.startswith("."):
            meta_file = d / "meta.json"
            meta = json.loads(meta_file.read_text()) if meta_file.is_file() else {}
            builds.append((d.name, image, meta))
    if not builds:
        raise HTTPException(404, "Keine Firmware gefunden")

    def key(b):
        return tuple(int(p) if p.isdigit() else 0 for p in b[0].split("."))

    name, image, meta = max(builds, key=key)
    # Signatur von tools/ota/ota_sign.py; das Gerät installiert nur signierte Images
    sig_file = image.with_name("owui-ink.bin.sig")
    signature = sig_file.read_text().strip() if sig_file.is_file() else ""
    return {
        "version": name,
        "url": f"/api/ota/firmware/{name}/owui-ink.bin",
        "size": image.stat().st_size,
        "sha256": _sha256(image),
        "signature": signature,
        "signed": bool(signature),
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


# ------------------------------------------------------------------ Firmware aus dem Release (firmware.py)

_bg_tasks: dict = {}   # Hintergrundschleifen (Firmware, Sicherung)
FIRMWARE_AUTO = os.environ.get("OWUI_INK_FIRMWARE_AUTO", "1").strip() != "0"
FIRMWARE_EVERY_S = 6 * 3600


def _release_headers() -> dict:
    headers = {"Accept": "application/vnd.github+json" if UPDATE_SOURCE["name"] == "GitHub" else "application/json"}
    token = _update_token()
    if token:
        headers["Authorization"] = ("Bearer " if UPDATE_SOURCE["name"] == "GitHub" else "token ") + token
    return headers


firmware = FirmwareFetcher(FIRMWARE_DIR, RELEASES_URL, _release_headers(), urlsplit(RELEASES_URL).hostname or "")


async def _firmware_fetch() -> dict:
    firmware.dir = FIRMWARE_DIR
    async with httpx.AsyncClient(timeout=httpx.Timeout(60, connect=10)) as client:
        return await firmware.fetch(client)


async def _firmware_loop():
    await asyncio.sleep(20)   # erst nach dem Start (Netz, Volumes) – und Tests mit kurzer Laufzeit holen nie
    while True:
        try:
            await _firmware_fetch()
        except Exception as e:  # Schleife darf nie sterben
            firmware.state["error"] = type(e).__name__
        await asyncio.sleep(FIRMWARE_EVERY_S)


@app.on_event("startup")
async def _start_firmware():
    if FIRMWARE_AUTO and _bg_tasks.get("firmware") is None:
        _bg_tasks["firmware"] = asyncio.create_task(_firmware_loop())


@app.get("/api/firmware")
def firmware_info(request: Request):
    """System → Firmware: was der Hub hat, woher, und welche Geräte welche Version melden (nur eigene)."""
    try:
        latest = ota_manifest()
    except HTTPException:
        latest = None
    flash = None
    try:
        flash = flash_manifest(FIRMWARE_DIR)
    except (ValueError, OSError):
        pass
    devs = []   # Admins sehen hier alle echten Geräte, aber nur Name und Version
    legacy = [d for d in _devices() if not d.get("user")]
    entries = [("", legacy[0].get("name") if legacy else "Erstes Gerät")] + [
        (d.get("id", ""), d.get("name", "")) for d in _devices() if d is not (legacy[0] if legacy else None)]
    for dev, name in entries:
        r = _read_json(_dev_file(DEVICE_REPORT_FILE, dev), None)
        if isinstance(r, dict) and r.get("at"):
            upd = (r.get("status") or {}).get("update") if isinstance(r.get("status"), dict) else None
            devs.append({"id": dev, "name": name, "at": r.get("at", 0), "version": r.get("version", ""),
                         "update": upd if isinstance(upd, dict) else {}})
    newest = latest["version"] if latest else ""
    for d in devs:
        d["current"] = bool(newest) and bool(d.get("version")) and _version_tuple(d["version"]) >= _version_tuple(newest)
    return {"auto": FIRMWARE_AUTO, "dir": str(FIRMWARE_DIR), "writable": firmware.writable(),
            "latest": latest and {k: latest[k] for k in ("version", "size", "signed", "notes")},
            "flash": bool(flash), "state": firmware.state, "devices": devs}


@app.post("/api/firmware/fetch")
async def firmware_fetch_now(request: Request):
    _require_header(request)
    return await _firmware_fetch()


@app.get("/api/flash/manifest")
def flash_manifest_api():
    """Web-Flasher: Dateien und Offsets der neuesten Firmware (mit Konten: für alle Angemeldeten)."""
    try:
        m = flash_manifest(FIRMWARE_DIR)
    except (ValueError, OSError) as e:
        raise HTTPException(500, f"Firmware unvollständig: {e}")
    if m is None:
        raise HTTPException(404, "Der Hub hat noch keine Firmware zum Flashen (System → Firmware → Jetzt holen).")
    return m


@app.get("/api/flash/{version}/{name}")
def flash_part(version: str, name: str):
    f = flash_file(FIRMWARE_DIR, version, name)
    if f is None:
        raise HTTPException(404, "Nicht gefunden")
    return FileResponse(f, media_type="application/octet-stream")


# ------------------------------------------------------------------ Virtuelles Gerät

# Nur was die Firmware braucht – der Proxy setzt den API-Schlüssel ein und soll keine Admin-Endpunkte öffnen.
DEVICE_PATHS = re.compile(
    r"^api/(models|version|chat/completions"
    r"|v1/audio/(speech|transcriptions)"
    r"|v1/chats/(new|[A-Za-z0-9-]{1,64})?"
    r"|v1/chats/[A-Za-z0-9-]{1,64}/(runs/cancel|pin)"
    r"|v1/notes/(create|search|[A-Za-z0-9-]{1,64})?"
    r"|v1/notes/[A-Za-z0-9-]{1,64}/(update|pin|delete)"
    r"|v1/system_model/follow_up/completions"
    r"|v1/files/[A-Za-z0-9-]{1,64}/content)$")
_device_client: httpx.AsyncClient | None = None


def _owui_client() -> httpx.AsyncClient:
    # Eine Verbindung für alle Anfragen: Keep-Alive spart TLS-Handshakes (Reaktionszeit).
    global _device_client
    if _device_client is None:
        _device_client = httpx.AsyncClient(timeout=httpx.Timeout(300, connect=10),
                                           limits=httpx.Limits(max_keepalive_connections=8))
    return _device_client


def _owui_key(request: Request, fallback: str = "") -> str:
    """OpenWebUI-Zugang für diese Anfrage: mit Konten der des Nutzers (bzw. seiner Anmeldung), sonst der des Hubs."""
    who = _who(request)
    if accounts is not None and who.get("user"):
        key = accounts.credential(who["user"])
        if not key and who.get("via") == "session":
            key = accounts.session_jwt(who.get("sid", ""))
        return key
    return fallback or OWUI_API_KEY


def _device_error(kind: str, detail: str, status: int = 502) -> JSONResponse:
    # X-OWUI-Ink-Error: die Seite meldet das dem Gerät als Verbindungsfehler (wie bei einer toten Instanz)
    return JSONResponse({"detail": detail}, status_code=status, headers={"X-OWUI-Ink-Error": kind})


@app.get("/api/device/config")
def device_config():
    return {"configured": bool(OWUI_URL and OWUI_API_KEY), "password_set": bool(HUB_PASSWORD),
            "public_warning": None if HUB_PASSWORD else
            "Der Hub hat kein Passwort. Ist er aus dem Internet erreichbar, kann jeder über dieses Gerät "
            "deine OpenWebUI nutzen – bitte OWUI_INK_HUB_PASSWORD im Stack setzen."}


def _clean_quick(raw) -> list[dict]:
    """Kacheln prüfen wie die Firmware (quick_actions.cc): leere überspringen, Längen begrenzen."""
    out = []
    items = raw.get("actions") if isinstance(raw, dict) else raw
    for a in items if isinstance(items, list) else []:
        if not isinstance(a, dict) or len(out) >= QUICK_MAX:
            continue
        label = str(a.get("label") or "").strip()[:QUICK_LABEL_MAX]
        prompt = str(a.get("prompt") or "").strip()[:QUICK_PROMPT_MAX]
        edit = a.get("edit") is True
        if not prompt and not edit:
            continue
        label = label or prompt[:QUICK_LABEL_MAX]
        if label:
            out.append({"label": label, "prompt": prompt, "web": a.get("web") is True, "edit": edit})
    return out


@app.get("/api/device/quick")
def get_quick():
    """Schnellstart-Kacheln; actions = null heißt: das Gerät nimmt seine Vorgaben (je Sprache)."""
    try:
        return {"actions": _clean_quick(json.loads(QUICK_FILE.read_text()))}
    except FileNotFoundError:
        return {"actions": None}
    except (OSError, ValueError):
        return {"actions": None, "error": "Gespeicherte Kacheln sind unlesbar."}


@app.put("/api/device/quick")
async def put_quick(request: Request):
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    try:
        body = await request.json()
    except ValueError:
        raise HTTPException(400, "Kein gültiges JSON")
    actions = _clean_quick(body)
    if not actions:  # nichts Gültiges oder ausdrücklich null: zurück zu den Vorgaben
        QUICK_FILE.unlink(missing_ok=True)
        return {"actions": None}
    try:
        QUICK_FILE.parent.mkdir(parents=True, exist_ok=True)
        tmp = QUICK_FILE.with_suffix(".tmp")
        tmp.write_text(json.dumps({"actions": actions}, ensure_ascii=False, indent=1))
        tmp.replace(QUICK_FILE)
    except OSError as e:
        raise HTTPException(500, f"Speichern fehlgeschlagen ({type(e).__name__}) – ist /data als Volume eingebunden?")
    return {"actions": actions}


# ------------------------------------------------------------------ Gerät aus der Ferne

def _read_json(path: Path, fallback):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return fallback


def _write_json(path: Path, data) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps(data, ensure_ascii=False, indent=1))
        tmp.replace(path)
        if path == DEVICES_FILE:
            _devices_cache["mtime"] = None   # gleiche mtime (grobe Zeitauflösung): trotzdem neu lesen
    except OSError as e:
        raise HTTPException(500, f"Speichern fehlgeschlagen ({type(e).__name__}) – ist /data als Volume eingebunden?")


def _clean_settings(raw) -> dict:
    out = {}
    if not isinstance(raw, dict):
        return out
    for key, (lo, hi) in DEVICE_SETTING_RANGES.items():
        v = raw.get(key)
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            out[key] = max(lo, min(hi, int(v)))
    for key in ("dock_light", "inbox", "deep_standby"):
        if isinstance(raw.get(key), bool):
            out[key] = raw[key]
    tz = raw.get("tz")   # POSIX-TZ wie DeviceSettings::ValidTz
    if isinstance(tz, str) and re.fullmatch(r"[A-Za-z0-9,./+\-<>:]{1,48}", tz):
        out["tz"] = tz
    model = raw.get("model")
    if isinstance(model, str) and 0 < len(model) <= 200 and model.isprintable():
        out["model"] = model  # Standard-Assistent (OpenWebUI-Modell-ID)
    return out


def _clean_status(raw) -> dict:
    """Gerätezustand aus dem Bericht (nur zur Anzeige)."""
    if not isinstance(raw, dict):
        return {}
    out = {}
    if isinstance(raw.get("queued"), bool):   # ältere Firmware: wahr/falsch
        raw = {**raw, "queued": int(raw["queued"])}
    for k, lo, hi in (("battery", -1, 100), ("wifi", 0, 4), ("queued", 0, 99)):
        v = raw.get(k)
        if isinstance(v, int) and not isinstance(v, bool):
            out[k] = max(lo, min(hi, v))
    for k in ("charging", "docked", "online"):
        if isinstance(raw.get(k), bool):
            out[k] = raw[k]
    for k in ("screen", "chat", "book"):
        v = raw.get(k)
        if isinstance(v, str):
            out[k] = "".join(c for c in v[:120] if c.isprintable())
    upd = raw.get("update")
    if isinstance(upd, dict):   # Firmware-Update: angeboten, fehlgeschlagen (mit Grund), aktualisiert von
        u = {}
        for k in ("offer", "failed", "from"):
            v = upd.get(k)
            if isinstance(v, str) and re.fullmatch(r"v?\d{1,4}(\.\d{1,4}){1,3}([-+][0-9A-Za-z.]{1,20})?", v):
                u[k] = v
        reason = upd.get("reason")
        if "failed" in u and isinstance(reason, str):
            u["reason"] = "".join(c for c in reason[:160] if c.isprintable())
        if u:
            out["update"] = u
    if raw.get("audio") in ("ready", "starting", "failed"):   # Zustand des Audio-Chips
        out["audio"] = raw["audio"]
    if raw.get("power") in POWER_MODES:   # Energiezustand
        out["power"] = raw["power"]
    for k, lo, hi in (("ma", -10000, 10000), ("mv", 0, 6000)):   # Akkustrom (negativ = Entladen), -spannung
        v = raw.get(k)
        if isinstance(v, int) and not isinstance(v, bool) and lo <= v <= hi:
            out[k] = v
    use = raw.get("usage")
    if isinstance(use, list):   # mittlerer Verbrauch je Zustand seit dem letzten Bericht
        rows = [[u[0], u[1], u[2]] for u in use[:3]
                if isinstance(u, list) and len(u) == 3 and u[0] in POWER_MODES
                and all(isinstance(v, int) and not isinstance(v, bool) for v in u[1:])
                and 0 <= u[1] <= 10000 and 10 <= u[2] <= 2 * 86400]
        if rows:
            out["usage"] = rows
    edges = raw.get("edge_touches")
    if isinstance(edges, list):   # Rahmentasten messen: Rohpunkte außerhalb des Bildschirms
        pts = [[int(p[0]), int(p[1])] for p in edges[-10:]
               if isinstance(p, list) and len(p) == 2
               and all(isinstance(v, int) and not isinstance(v, bool) and -5000 <= v <= 5000 for v in p)]
        if pts:
            out["edge_touches"] = pts
    return out


async def _json_body(request: Request):
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    try:
        return await request.json()
    except ValueError:
        raise HTTPException(400, "Kein gültiges JSON")


@app.get("/api/device/settings")
def get_device_settings(request: Request):
    """Einstellungen, die das Gerät übernehmen soll. Das Gerät übernimmt nur einen neueren rev
    (hub_sync.cc); was danach am Gerät eingestellt wird, gilt bis zur nächsten Änderung im Hub."""
    d = _read_json(_dev_file(DEVICE_SETTINGS_FILE, _device_id(request)), {})
    rev = d.get("rev") if isinstance(d.get("rev"), int) else 0
    settings = _clean_settings(d.get("settings"))
    return {"rev": rev, "settings": settings or None}


@app.put("/api/device/settings")
async def put_device_settings(request: Request):
    settings = _clean_settings(await _json_body(request))
    if not settings:
        raise HTTPException(400, "Keine gültige Einstellung")
    dev = _device_id(request)
    old = _read_json(_dev_file(DEVICE_SETTINGS_FILE, dev), {})
    rev = (old.get("rev") if isinstance(old.get("rev"), int) else 0) + 1
    # Was das Gerät zuletzt gemeldet hat, ist die Grundlage; die Änderung kommt obendrauf.
    report = _read_json(_dev_file(DEVICE_REPORT_FILE, dev), {})
    base = _clean_settings(report.get("settings")) or _clean_settings(old.get("settings"))
    merged = {**base, **settings}
    _write_json(_dev_file(DEVICE_SETTINGS_FILE, dev), {"rev": rev, "settings": merged})
    return {"rev": rev, "settings": merged}


def _clean_reminders(raw) -> list[dict]:
    out, seen = [], set()
    for it in raw if isinstance(raw, list) else []:
        if not isinstance(it, dict):
            continue
        rid, at, text = it.get("id"), it.get("at"), it.get("text", "")
        if (not isinstance(rid, str) or not re.fullmatch(r"[A-Za-z0-9_-]{1,40}", rid) or rid in seen
                or not isinstance(at, (int, float)) or isinstance(at, bool) or not 1_000_000_000 < at < 10_000_000_000
                or not isinstance(text, str)):
            continue
        seen.add(rid)
        out.append({"id": rid, "at": int(at), "text": "".join(c for c in text[:300] if c.isprintable())})
        if len(out) >= 50:
            break
    return sorted(out, key=lambda r: r["at"])


@app.get("/api/device/reminders")
def get_reminders(request: Request):
    """Erinnerungen des Geräts. Das Gerät gleicht ab (AppController::SyncReminders); im Hub lassen sie sich
    anlegen und löschen, z. B. vom Handy."""
    d = _read_json(_dev_file(REMINDERS_FILE, _device_id(request)), {})
    rev = d.get("rev") if isinstance(d.get("rev"), int) else 0
    return {"rev": rev, "items": _clean_reminders(d.get("items"))}


@app.put("/api/device/reminders")
async def put_reminders(request: Request):
    body = await _json_body(request)
    if not isinstance(body, dict) or not isinstance(body.get("items"), list):
        raise HTTPException(400, "Erwartet {items: [...]}")
    dev = _device_id(request)
    old = _read_json(_dev_file(REMINDERS_FILE, dev), {})
    rev = old.get("rev") if isinstance(old.get("rev"), int) else 0
    base = body.get("base_rev")
    if isinstance(base, int) and not isinstance(base, bool) and base != rev:
        raise HTTPException(409, "Inzwischen geändert – bitte neu laden")
    items = _clean_reminders(body["items"])
    _write_json(_dev_file(REMINDERS_FILE, dev), {"rev": rev + 1, "items": items})
    return {"rev": rev + 1, "items": items}


def _clean_words(raw) -> list[list]:
    out = []
    for item in raw if isinstance(raw, list) else []:
        if (isinstance(item, list) and len(item) == 2 and isinstance(item[0], str) and item[0]
                and isinstance(item[1], int) and len(out) < 500):
            out.append([item[0][:64], max(0, item[1])])
    return out


@app.post("/api/device/report")
async def device_report(request: Request):
    """Das Gerät meldet Version, Einstellungen und eigene Wörter. Die Antwort enthält Wörter,
    die im Hub gelöscht wurden – das Gerät vergisst sie (AppController::ForgetWords)."""
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Erwartet ein Objekt")
    dev = _device_id(request)
    old = _read_json(_dev_file(DEVICE_REPORT_FILE, dev), {})
    forget = [w for w in old.get("forget", []) if isinstance(w, str)]
    forget_all = old.get("forget_all") is True
    report = {"version": str(body.get("version") or "")[:32],
              "settings": _clean_settings(body.get("settings")),
              "words": _clean_words(body.get("words")),
              "pairs": body.get("pairs") if isinstance(body.get("pairs"), int) else 0,
              "status": _clean_status(body.get("status")),
              "at": int(time.time()), "forget": [], "forget_all": False,
              "want_snapshot": old.get("want_snapshot") is True}
    # Bis das Gerät die Löschung umgesetzt hat, die Wörter im Hub nicht wieder anzeigen.
    if forget_all:
        report["words"], report["pairs"] = [], 0
    folded = {w.casefold() for w in forget}
    report["words"] = [w for w in report["words"] if w[0].casefold() not in folded]
    _write_json(_dev_file(DEVICE_REPORT_FILE, dev), report)
    _battery_add(dev, report["status"], report["at"])
    out = {"forget": forget, "forget_all": forget_all, "snapshot": report["want_snapshot"]}
    me_dev = _who(request).get("device") or {}
    if me_dev.get("move"):   # älteres Gerät wurde einem Konto zugeordnet: auf den Hub-Zugang umstellen
        out["move"] = {"owui_path": "/api/device/owui"}
    return out


def _battery_add(dev: str, st: dict, at: int) -> None:
    """Akkuverlauf: ein Punkt je Bericht (höchstens alle 4 Minuten, außer der Wert ändert sich), 7 Tage."""
    pct = st.get("battery")
    if not isinstance(pct, int) or pct < 0:
        return
    pts = _read_json(_battery_file(dev), [])
    if st.get("usage"):   # Verbrauch je Zustand: [Zeit, Zustand, mA, Sekunden]
        use = _read_json(_usage_file(dev), [])
        use = [u for u in use if isinstance(u, list) and len(u) == 4 and u[0] > at - BATTERY_KEEP_S]
        use += [[at, *u] for u in st["usage"]]
        _write_json(_usage_file(dev), use[-3000:])
    pts = [p for p in pts if isinstance(p, list) and 3 <= len(p) <= 5 and p[0] > at - BATTERY_KEEP_S]
    if pts and at - pts[-1][0] < 240 and pts[-1][1] == pct:
        return
    pt = [at, pct, 1 if st.get("charging") or st.get("docked") else 0]
    if "ma" in st:   # neuere Firmware: Akkustrom und Zustand dazu (ältere Punkte haben drei Werte)
        pt += [st["ma"], st.get("power", "")]
    pts.append(pt)
    _write_json(_battery_file(dev), pts[-3000:])


def _battery_summary(points: list, usage: list, now: int) -> dict:
    """Verbrauch je Zustand (24 h, nach Dauer gewichtet) und geschätzte Restlaufzeit aus dem Akkuverlauf."""
    out: dict = {}
    since = now - 86400
    for mode in POWER_MODES:
        rows = [u for u in usage if u[0] > since and u[1] == mode]
        secs = sum(u[3] for u in rows)
        if secs >= 60:
            out.setdefault("usage", {})[mode] = {"ma": round(sum(u[2] * u[3] for u in rows) / secs),
                                                "hours": round(secs / 3600, 1)}
    # Restlaufzeit: Prozentverlust je Stunde über Abschnitte ohne Strom (24 h), mindestens 2 h und 3 %
    drop = hours = 0.0
    pts = [p for p in points if p[0] > since]
    for a, b in zip(pts, pts[1:]):
        if a[2] or b[2] or b[0] - a[0] > 6 * 3600 or b[1] > a[1]:
            continue
        drop += a[1] - b[1]
        hours += (b[0] - a[0]) / 3600
    if pts and not pts[-1][2] and hours >= 2 and drop >= 3:
        out["remaining_h"] = round(pts[-1][1] / (drop / hours))
        out["per_hour"] = round(drop / hours, 1)
    return out


@app.get("/api/device/battery")
def device_battery(request: Request):
    dev = _device_id(request)
    pts = [p for p in _read_json(_battery_file(dev), []) if isinstance(p, list) and 3 <= len(p) <= 5]
    use = [u for u in _read_json(_usage_file(dev), []) if isinstance(u, list) and len(u) == 4]
    return {"points": pts, **_battery_summary(pts, use, int(time.time()))}


@app.post("/api/device/snapshot/request")
def snapshot_request(request: Request):
    """Hub-Seite: beim nächsten Abgleich ein Bild des Bildschirms schicken lassen."""
    _require_header(request)
    f = _dev_file(DEVICE_REPORT_FILE, _device_id(request))
    r = _read_json(f, {})
    r["want_snapshot"] = True
    _write_json(f, r)
    return {"ok": True}


def _gray4_png(data: bytes, w: int, h: int) -> bytes:
    """Gerät: 4 Bit Graustufen, lauflängenkodiert (Paare Anzahl, Wert 0–15) → PNG."""
    px = bytearray()
    for i in range(0, len(data) - 1, 2):
        n, v = data[i], data[i + 1] & 0x0F
        px.extend(bytes([v * 17]) * n)
        if len(px) > w * h:
            break
    if len(px) < w * h:
        raise HTTPException(400, "Bild unvollständig")
    from PIL import Image  # nur hier gebraucht
    out = io.BytesIO()
    Image.frombytes("L", (w, h), bytes(px[: w * h])).save(out, "PNG", optimize=True)
    return out.getvalue()


@app.post("/api/device/snapshot")
async def snapshot_upload(request: Request):
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    dev = _device_id(request)
    rf = _dev_file(DEVICE_REPORT_FILE, dev)
    if _read_json(rf, {}).get("want_snapshot") is not True:
        raise HTTPException(409, "Kein Bild angefordert")   # Bildschirmbilder nur auf Anforderung im Hub
    data = await request.body()
    if len(data) > SNAPSHOT_MAX_BYTES:
        raise HTTPException(413, "Bild zu groß")
    ctype = request.headers.get("content-type", "")
    if ctype.startswith("image/png"):
        if not data.startswith(b"\x89PNG"):
            raise HTTPException(400, "Kein PNG")
        png = data
    elif ctype.startswith("application/x-owui-gray4"):
        try:
            w, h = int(request.headers.get("x-width", "0")), int(request.headers.get("x-height", "0"))
        except ValueError:
            raise HTTPException(400, "Breite/Höhe fehlt")
        if not (0 < w <= 2048 and 0 < h <= 2048):
            raise HTTPException(400, "Breite/Höhe ungültig")
        png = _gray4_png(data, w, h)
    else:
        raise HTTPException(415, "Erwartet PNG oder Graustufen")
    f = _snapshot_file(dev)
    f.parent.mkdir(parents=True, exist_ok=True)
    f.write_bytes(png)
    r = _read_json(rf, {})
    r["want_snapshot"] = False
    r["snapshot_at"] = int(time.time())
    _write_json(rf, r)
    return {"ok": True}


@app.get("/api/device/snapshot.png")
def snapshot_get(request: Request):
    f = _snapshot_file(_device_id(request))
    if not f.exists():
        raise HTTPException(404, "Noch kein Bild")
    return Response(f.read_bytes(), media_type="image/png", headers={"Cache-Control": "no-store"})


@app.get("/api/devices")
def devices_overview(request: Request):
    """Hub-Seite: Geräte mit letztem Bericht. Ohne Konten alle (das erste bzw. virtuelle unter der ID "").
    Mit Konten: das eigene virtuelle Gerät und die eigenen gekoppelten; Admins zusätzlich die alten ohne Konto.
    Geräte anderer Nutzer sieht niemand (Bildschirmbild, Chats)."""
    out = []
    who = _who(request)
    legacy = [d for d in _devices() if not d.get("user")]
    first_name = legacy[0].get("name") if legacy else "Virtuelles Gerät"
    legacy_entries = [("", first_name)] + [(d.get("id", ""), d.get("name", "")) for d in legacy[1:]]
    if accounts is not None and who.get("user"):
        uid = who["user"]
        entries = [(_web_device(uid), "Virtuelles Gerät")] + [
            (d.get("id", ""), d.get("name", "")) for d in _devices() if d.get("user") == uid]
        if who.get("admin") and legacy:
            entries += legacy_entries
    else:
        entries = legacy_entries
    for dev, name in entries:
        r = _read_json(_dev_file(DEVICE_REPORT_FILE, dev), None)
        if dev and not isinstance(r, dict):
            r = None
        out.append({"id": dev, "name": name, "seen": isinstance(r, dict) and bool(r.get("at")),
                    "at": r.get("at", 0) if isinstance(r, dict) else 0,
                    "version": r.get("version", "") if isinstance(r, dict) else ""})
    return {"devices": out}


@app.get("/api/device/report")
def get_device_report(request: Request):
    r = _read_json(_dev_file(DEVICE_REPORT_FILE, _device_id(request)), None)
    if not isinstance(r, dict):
        return {"seen": False}
    return {"seen": True, "version": r.get("version", ""), "settings": r.get("settings") or {},
            "words": r.get("words") or [], "pairs": r.get("pairs", 0), "at": r.get("at", 0),
            "status": r.get("status") or {},
            "want_snapshot": r.get("want_snapshot") is True, "snapshot_at": r.get("snapshot_at", 0),
            "pending": len(r.get("forget") or []) + (1 if r.get("forget_all") else 0)}


@app.post("/api/device/words/forget")
async def forget_words(request: Request):
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Erwartet ein Objekt")
    rf = _dev_file(DEVICE_REPORT_FILE, _device_id(request))
    r = _read_json(rf, {})
    if not isinstance(r, dict):
        r = {}
    if body.get("all") is True:
        r.update(words=[], pairs=0, forget=[], forget_all=True)
    else:
        words = [w[:64] for w in body.get("words", []) if isinstance(w, str) and w][:500]
        folded = {w.casefold() for w in words}
        r["words"] = [w for w in r.get("words") or [] if w[0].casefold() not in folded]
        r["forget"] = list(dict.fromkeys((r.get("forget") or []) + words))[:500]
    _write_json(rf, r)
    return {"ok": True, "pending": len(r.get("forget") or []) + (1 if r.get("forget_all") else 0)}


# ------------------------------------------------------------------ Bilder fremder Seiten

IMAGE_MAX_BYTES = 8 << 20
IMAGE_MAX_PIXELS = 40_000_000


async def _public_host(host: str) -> bool:
    """Nur öffentliche Adressen: der Bild-Abruf darf nicht ins Heimnetz greifen (SSRF)."""
    try:
        infos = await asyncio.get_running_loop().getaddrinfo(host, None, type=socket.SOCK_STREAM)
    except (socket.gaierror, UnicodeError):
        return False
    for info in infos:
        ip = ipaddress.ip_address(info[4][0])
        if not ip.is_global or ip.is_multicast:
            return False
    return bool(infos)


def _to_gray_png(data: bytes, w: int, h: int) -> bytes:
    from PIL import Image  # nur hier gebraucht
    Image.MAX_IMAGE_PIXELS = IMAGE_MAX_PIXELS
    with Image.open(io.BytesIO(data)) as im:
        im.seek(0)  # animiert: erstes Bild
        im = im.convert("RGBA")
        bg = Image.new("RGBA", im.size, (255, 255, 255, 255))  # Transparenz auf Papierweiß
        bg.alpha_composite(im)
        g = bg.convert("L")
        g.thumbnail((w, h), Image.Resampling.LANCZOS)
        out = io.BytesIO()
        g.save(out, "PNG", optimize=True)
        return out.getvalue()


@app.get("/api/device/image")
async def device_image(request: Request, url: str, w: int = 684, h: int = 1216):
    """Bild einer fremden Seite für das Gerät: holen, auf Displaygröße verkleinern, als Graustufen-PNG liefern.
    So gehen auch WebP, AVIF, GIF usw., und der Browser stößt nicht an CORS."""
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    w, h = max(16, min(w, 1216)), max(16, min(h, 1216))
    client = _owui_client()
    for _ in range(4):  # Weiterleitungen selbst verfolgen und jedes Ziel prüfen
        parts = urlsplit(url)
        if parts.scheme not in ("http", "https") or not parts.hostname or len(url) > 2048:
            raise HTTPException(400, "Ungültige Bild-Adresse")
        if not await _public_host(parts.hostname):
            raise HTTPException(403, "Nur Bilder öffentlicher Seiten")
        try:
            async with client.stream("GET", url, headers={"Accept": "image/*", "User-Agent": "owui-ink-hub"},
                                     timeout=httpx.Timeout(15, connect=5), follow_redirects=False) as r:
                if r.is_redirect and (loc := r.headers.get("location")):
                    url = urljoin(url, loc)
                    continue
                if r.status_code != 200:
                    raise HTTPException(502, f"Bild nicht abrufbar ({r.status_code})")
                data = bytearray()
                async for chunk in r.aiter_bytes():
                    data += chunk
                    if len(data) > IMAGE_MAX_BYTES:
                        raise HTTPException(413, "Bild ist zu groß")
        except httpx.HTTPError as e:
            raise HTTPException(502, f"Bild nicht abrufbar: {type(e).__name__}")
        break
    else:
        raise HTTPException(502, "Zu viele Weiterleitungen")
    try:
        png = await asyncio.to_thread(_to_gray_png, bytes(data), w, h)
    except Exception:  # Pillow kennt das Format nicht oder die Datei ist kaputt
        raise HTTPException(415, "Bildformat wird nicht unterstützt")
    return Response(png, media_type="image/png", headers={"Cache-Control": "private, max-age=3600"})


@app.api_route("/api/device/owui/{path:path}", methods=["GET", "POST", "DELETE"])
async def device_proxy(path: str, request: Request):
    """Leitet Anfragen des Geräts an die OpenWebUI weiter und streamt die Antwort durch.
    Virtuelles Gerät (Browser) und – mit Konten – auch das echte Gerät; der OpenWebUI-Zugang bleibt im Hub."""
    if _who(request).get("via") != "device" and request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")   # Browser: Schutz gegen Cross-Site
    if not DEVICE_PATHS.match(path):
        raise HTTPException(404, "Pfad ist für das Gerät nicht freigegeben")
    if request.method == "DELETE" and not re.fullmatch(
            r"api/v1/chats/[A-Za-z0-9-]{1,64}|api/v1/notes/[A-Za-z0-9-]{1,64}/delete", path):
        raise HTTPException(405, "Löschen geht nur für einzelne Chats und Notizen")
    who = _who(request)
    if (who.get("device") or {}).get("move"):
        _device_update(who["device"].get("id", ""), move=False)   # spricht jetzt über den Hub: Umzug fertig
    key = _owui_key(request)
    if accounts is not None and who.get("user") and not key:
        return JSONResponse({"detail": "Für dein Konto ist im Hub noch kein OpenWebUI-Zugang hinterlegt "
                                       "(Hub → Konto) oder er ist abgelaufen."}, status_code=401)
    if not (OWUI_URL and key):
        return _device_error("not-configured", "Im Hub ist keine OpenWebUI eingerichtet (OWUI_URL, OWUI_API_KEY).", 503)
    headers = {"Authorization": f"Bearer {key}"}
    if ct := request.headers.get("content-type"):
        headers["Content-Type"] = ct
    body = await request.body() if request.method == "POST" else None
    params = None
    if path == "api/v1/chats/" and (page := request.query_params.get("page", "")).isdigit():
        params = {"page": page}  # Chat-Liste: nur die Seitenzahl weiterreichen
    elif path == "api/v1/chats/search":
        text = request.query_params.get("text", "")[:200]
        page = request.query_params.get("page", "1")
        params = {"text": text, "page": page if page.isdigit() else "1"}
    elif path == "api/v1/notes/" and (page := request.query_params.get("page", "")).isdigit():
        params = {"page": page}
    elif path == "api/v1/notes/search":
        page = request.query_params.get("page", "1")
        params = {"query": request.query_params.get("query", "")[:200], "page": page if page.isdigit() else "1"}
    client = _owui_client()
    try:
        upstream = await client.send(client.build_request(request.method, f"{OWUI_URL}/{path}", headers=headers,
                                                          params=params, content=body), stream=True)
    except httpx.HTTPError as e:
        return _device_error("connect", f"OpenWebUI nicht erreichbar: {type(e).__name__}")
    if upstream.status_code == 401 and accounts is not None and who.get("user") \
            and key == accounts.credential(who["user"]):
        _access_bad(who["user"], "OpenWebUI hat den Zugang abgelehnt")

    async def relay():
        try:
            async for chunk in upstream.aiter_raw():
                yield chunk
        except httpx.HTTPError:
            pass  # Abbruch mitten im Stream: das Gerät sieht ein unvollständiges Ende
        finally:
            await upstream.aclose()

    out = {"Cache-Control": "no-store", "X-Accel-Buffering": "no"}  # nginx: Stream nicht puffern
    if enc := upstream.headers.get("content-encoding"):
        out["Content-Encoding"] = enc
    return StreamingResponse(relay(), status_code=upstream.status_code,
                             media_type=upstream.headers.get("content-type"), headers=out)


# ------------------------------------------------------------------ Relay: Antwort live an das Gerät

LIVE_ID = re.compile(r"[A-Za-z0-9-]{1,64}")
LIVE_POLL_S = 0.15          # so oft fragt der Hub OpenWebUI (nah dran, kein TLS zum Gerät je Abfrage)
LIVE_FOLLOWUP_WAIT_S = 15   # nach dem Ende noch auf Antwortvorschläge warten
LIVE_MAX_S = 600            # Obergrenze für einen Lauf
LIVE_MAX_EVENT = 60000      # größere Nachrichten (Bilder als data:-URL) holt das Gerät selbst


def _live_event(chat: dict, msg_id: str) -> tuple[str | None, dict | None]:
    """Nur die laufende Nachricht in der Form, die das Gerät auch beim direkten Abfragen liest."""
    msg = (((chat.get("chat") or {}).get("history") or {}).get("messages") or {}).get(msg_id)
    if not isinstance(msg, dict):
        return None, None
    slim = {"title": chat.get("title", ""), "chat": {"history": {"messages": {msg_id: msg}}}}
    return json.dumps(slim, ensure_ascii=False, separators=(",", ":")), msg


@app.get("/api/device/live")
async def device_live(request: Request, chat: str, msg: str):
    """Liest einen laufenden OpenWebUI-Lauf aus der Nähe mit und schickt dem Gerät jede Änderung als SSE.

    Das Gerät spart so die Abfrage alle 400 ms (jede mit vollem Chat, über TLS und ggf. 4G). Bricht die
    Verbindung ab, fragt das Gerät selbst weiter ab – das Relay ist nur eine Abkürzung.
    """
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    if not (LIVE_ID.fullmatch(chat) and LIVE_ID.fullmatch(msg)):
        raise HTTPException(400, "Ungültige Kennung")
    dev_key = request.headers.get("x-owui-key", "").strip()
    if not (dev_key.startswith("sk-") or dev_key.count(".") == 2):  # API-Schlüssel oder JWT, sonst Platzhalter
        dev_key = ""
    if accounts is not None and _who(request).get("user"):
        key = _owui_key(request)   # mit Konten nur der Zugang des Nutzers
    else:
        key = dev_key or DEVICE_API_KEY or OWUI_API_KEY
    if not (OWUI_URL and key):
        return _device_error("not-configured", "Im Hub ist keine OpenWebUI eingerichtet.", 503)
    client = _owui_client()
    headers = {"Authorization": f"Bearer {key}"}
    url = f"{OWUI_URL}/api/v1/chats/{chat}"

    async def fetch():
        r = await client.get(url, headers=headers, timeout=httpx.Timeout(20, connect=5))
        if r.status_code != 200:
            return r.status_code, None
        return 200, r.json()

    try:
        status, first = await fetch()
    except (httpx.HTTPError, ValueError) as e:
        return _device_error("connect", f"OpenWebUI nicht erreichbar: {type(e).__name__}")
    if status != 200:
        return JSONResponse({"detail": "Chat nicht lesbar"}, status_code=status if status in (401, 403, 404) else 502)

    async def stream():
        loop = asyncio.get_running_loop()
        start = loop.time()
        done_at = None
        last = None
        data = first
        failures = 0
        while True:
            if data is not None:
                ev, m = _live_event(data, msg)
                if ev is not None and ev != last:
                    last = ev
                    if len(ev.encode()) > LIVE_MAX_EVENT:
                        yield "event: poll\ndata: {}\n\n"   # zu groß: Gerät holt selbst
                    else:
                        yield f"data: {ev}\n\n"
                if m is not None and m.get("done") and done_at is None:
                    done_at = loop.time()
                if m is not None and m.get("followUps") and done_at is not None:
                    break
            now = loop.time()
            if done_at is not None and now - done_at > LIVE_FOLLOWUP_WAIT_S:
                break
            if now - start > LIVE_MAX_S or await request.is_disconnected():
                break
            await asyncio.sleep(LIVE_POLL_S if done_at is None else 0.5)
            try:
                st, data = await fetch()
                failures = 0 if st == 200 else failures + 1
            except (httpx.HTTPError, ValueError):
                data, failures = None, failures + 1
            if failures > 20:
                break   # Gerät übernimmt mit eigener Abfrage
        yield "event: end\ndata: {}\n\n"

    return StreamingResponse(stream(), media_type="text/event-stream",
                             headers={"Cache-Control": "no-store", "X-Accel-Buffering": "no"})


# ------------------------------------------------------------------ Bücher (EPUB → Kapitel als Markdown)

BOOKS_DIR = DATA_DIR / "books"
BOOK_ID = re.compile(r"[a-f0-9]{12}")


def _require_header(request: Request) -> None:
    # Schutz gegen Cross-Site-Requests: Browser-Formulare können diesen Header nicht setzen.
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")


def _book_dir(book_id: str) -> Path:
    if not BOOK_ID.fullmatch(book_id):
        raise HTTPException(404, "Unbekanntes Buch")
    d = BOOKS_DIR / book_id
    if not (d / "book.json").is_file():
        raise HTTPException(404, "Unbekanntes Buch")
    return d


FOLDER_SEG = re.compile(r"[^\w .,()&'+-]")
MAX_FOLDER_DEPTH = 4


def _norm_folder(raw: str | None) -> str:
    """Ordnerpfad wie „Romane/Krimis“: höchstens 4 Ebenen, keine Sonderzeichen, kein „..“."""
    segs = []
    for seg in str(raw or "").replace("\\", "/").split("/"):
        seg = re.sub(r"\s+", " ", FOLDER_SEG.sub("", seg)).strip(" .")[:60]
        if seg:
            segs.append(seg)
    if len(segs) > MAX_FOLDER_DEPTH:
        raise HTTPException(400, f"Höchstens {MAX_FOLDER_DEPTH} Ordnerebenen")
    return "/".join(segs)


def _folders_file() -> Path:
    return BOOKS_DIR / "folders.json"


def _saved_folders() -> list[str]:
    v = _read_json(_folders_file(), [])
    return [f for f in v if isinstance(f, str) and f] if isinstance(v, list) else []


def _all_folders(books: list[dict]) -> list[str]:
    """Angelegte Ordner und alle, in denen Bücher liegen – jeweils mit ihren Elternordnern."""
    out: set[str] = set()
    for f in _saved_folders() + [b["folder"] for b in books]:
        parts = f.split("/") if f else []
        for i in range(1, len(parts) + 1):
            out.add("/".join(parts[:i]))
    return sorted(out, key=lambda x: x.lower())


BOOK_MODES = ("text", "seiten", "quer")
PAGE_BOX = (684, 1160)          # Lesefläche am Gerät unter der Titelzeile (ui_reader.cc: kW × kH − kTopH)
FIG_BOX = (620, 900)            # Abbildung im Textmodus: Textbreite am Gerät


def _book_mode(meta: dict, d: Path) -> str:
    """Darstellung: „text“ (Kapitel als Text), „seiten“ (Seitenbilder) oder „quer“ (halbe Seiten, gedreht)."""
    if meta.get("format") != "pdf":
        return "text"
    mode = meta.get("mode") or "text"
    if mode != "text" and not (d / "source.pdf").is_file():
        return "text"
    if mode == "text" and meta.get("has_text") is False:
        return "seiten"
    return mode if mode in BOOK_MODES else "text"


def _book_chapters(meta: dict, d: Path) -> list[str]:
    if _book_mode(meta, d) == "text":
        return meta.get("chapters", [])
    from .pdf import view_chapters
    return [t for t, _, _ in view_chapters(int(meta.get("pages") or 0), [tuple(m) for m in meta.get("marks", [])])]


def _book_list() -> list[dict]:
    out = []
    if BOOKS_DIR.is_dir():
        for d in BOOKS_DIR.iterdir():
            meta = _read_json(d / "book.json", None)
            if isinstance(meta, dict) and BOOK_ID.fullmatch(d.name):
                pdf = meta.get("format") == "pdf"
                out.append({"id": d.name, "title": meta.get("title", ""), "author": meta.get("author", ""),
                            "chapters": _book_chapters(meta, d), "added": meta.get("added", 0),
                            "file": meta.get("file", ""), "folder": meta.get("folder", ""),
                            "format": meta.get("format", "epub"), "mode": _book_mode(meta, d),
                            # PDF: Seitenansicht nur mit gespeicherter Originaldatei (ältere Uploads: neu hochladen)
                            "pages_view": pdf and (d / "source.pdf").is_file(),
                            "has_text": meta.get("has_text", True) is not False})
    out.sort(key=lambda b: b["added"], reverse=True)
    return out


@app.get("/api/books")
def list_books():
    """Bücherliste für Gerät und Hub-Seite (Kapitelüberschriften, ohne Text) und alle Ordner."""
    books = _book_list()
    return {"books": books, "folders": _all_folders(books)}


@app.post("/api/books")
async def upload_book(request: Request):
    """EPUB oder PDF als Rohdaten, Dateiname im Header X-Filename, Zielordner in X-Folder (beide URL-kodiert)."""
    from urllib.parse import unquote as _unq
    from .epub import MAX_EPUB_BYTES, EpubError, parse_epub
    from .pdf import parse_pdf
    _require_header(request)
    folder = _norm_folder(_unq(request.headers.get("x-folder", "")))
    name = re.sub(r"[^\w .,()-]", "", _unq(request.headers.get("x-filename", "")))[:120]
    data = bytearray()
    async for chunk in request.stream():
        data += chunk
        if len(data) > MAX_EPUB_BYTES:
            raise HTTPException(413, f"Datei ist größer als {MAX_EPUB_BYTES // (1024 * 1024)} MB")
    is_pdf = bytes(data[:5]) == b"%PDF-"
    kind = "PDF" if is_pdf else "EPUB"
    pdf_info = None
    try:
        if is_pdf:
            stem = re.sub(r"\.pdf$", "", name, flags=re.I).replace("_", " ").strip()
            pdf_info = await asyncio.to_thread(parse_pdf, bytes(data), stem)
            book = pdf_info.book
        else:
            book = await asyncio.to_thread(parse_epub, bytes(data))
    except EpubError as e:
        raise HTTPException(400, f"{kind} nicht lesbar: {e}")
    except Exception as e:  # kaputte Datei: keine Details aus Bibliotheken nach außen
        raise HTTPException(400, f"{kind} nicht lesbar ({type(e).__name__})")
    book_id = hashlib.sha256(bytes(data)).hexdigest()[:12]
    d = BOOKS_DIR / book_id
    old = _read_json(d / "book.json", {}) if (d / "book.json").is_file() else {}
    try:
        for sub in ("chapters", "cache"):
            if (d / sub).is_dir():
                shutil.rmtree(d / sub)
        (d / "chapters").mkdir(parents=True, exist_ok=True)
        for i, (_, md) in enumerate(book.chapters):
            (d / "chapters" / f"{i:04d}.md").write_text(md.replace("@ID@", book_id))
        if pdf_info:
            (d / "source.pdf").write_bytes(bytes(data))   # für Seitenansicht und Abbildungen
    except OSError as e:
        raise HTTPException(500, f"Speichern fehlgeschlagen ({type(e).__name__}) – ist /data als Volume eingebunden?")
    meta = {"title": book.title[:200], "author": book.author[:200],
            "chapters": [t for t, _ in book.chapters], "added": int(time.time()), "file": name,
            "folder": folder, "format": "pdf" if is_pdf else "epub"}
    if pdf_info:
        # erneutes Hochladen: gewählte Darstellung bleibt; Scans gehen nur als Seiten
        mode = old.get("mode") if old.get("mode") in BOOK_MODES else "text"
        meta.update(pages=pdf_info.pages, marks=[list(m) for m in pdf_info.marks], has_text=pdf_info.has_text,
                    mode=mode if pdf_info.has_text or mode != "text" else "seiten")
    _write_json(d / "book.json", meta)
    return {"id": book_id, "title": book.title, "author": book.author, "chapters": len(_book_chapters(meta, d)),
            "folder": folder, "format": meta["format"], "mode": _book_mode(meta, d)}


@app.patch("/api/books/{book_id}")
async def update_book(book_id: str, request: Request):
    """Buch verschieben oder umbenennen: {"folder": "Romane/Krimis"} und/oder {"title": "…"}."""
    _require_header(request)
    d = _book_dir(book_id)
    body = await request.json()
    if not isinstance(body, dict):
        raise HTTPException(400, "JSON-Objekt erwartet")
    meta = _read_json(d / "book.json", {})
    if "folder" in body:
        meta["folder"] = _norm_folder(body.get("folder"))
    if "title" in body:
        t = str(body.get("title") or "").strip()[:200]
        if not t:
            raise HTTPException(400, "Titel fehlt")
        meta["title"] = t
    if "mode" in body:
        mode = body.get("mode")
        if mode not in BOOK_MODES:
            raise HTTPException(400, "Darstellung: text, seiten oder quer")
        if meta.get("format") != "pdf" and mode != "text":
            raise HTTPException(400, "Seitenansicht gibt es nur für PDFs")
        if mode != "text" and not (d / "source.pdf").is_file():
            raise HTTPException(409, "Für die Seitenansicht das PDF bitte neu hochladen (ältere Uploads ohne Originaldatei)")
        if mode == "text" and meta.get("has_text") is False:
            raise HTTPException(409, "Das PDF enthält keinen Text (gescannt) – nur Seitenansicht möglich")
        meta["mode"] = mode
    _write_json(d / "book.json", meta)
    return {"id": book_id, "folder": meta.get("folder", ""), "title": meta.get("title", ""),
            "mode": _book_mode(meta, d), "chapters": _book_chapters(meta, d)}


@app.post("/api/books/folders")
async def create_folder(request: Request):
    """Leeren Ordner anlegen: {"path": "Romane/Krimis"}."""
    _require_header(request)
    body = await request.json()
    path = _norm_folder((body or {}).get("path") if isinstance(body, dict) else "")
    if not path:
        raise HTTPException(400, "Ordnername fehlt")
    saved = _saved_folders()
    if path not in saved:
        BOOKS_DIR.mkdir(parents=True, exist_ok=True)
        _write_json(_folders_file(), sorted(saved + [path]))
    return {"path": path, "folders": _all_folders(_book_list())}


def _move_prefix(path: str, src: str, dst: str) -> str:
    if path == src:
        return dst
    if path.startswith(src + "/"):
        return (dst + "/" if dst else "") + path[len(src) + 1:]
    return path


@app.post("/api/books/folders/move")
async def move_folder(request: Request):
    """Ordner umbenennen oder verschieben ({"from","to"}) oder auflösen ({"from", "to": ""} mit "dissolve": true:
    Inhalt wandert in den Elternordner)."""
    _require_header(request)
    body = await request.json()
    if not isinstance(body, dict):
        raise HTTPException(400, "JSON-Objekt erwartet")
    src = _norm_folder(body.get("from"))
    if not src:
        raise HTTPException(400, "Ordner fehlt")
    if body.get("dissolve"):
        dst = src.rsplit("/", 1)[0] if "/" in src else ""
    else:
        dst = _norm_folder(body.get("to"))
        if not dst:
            raise HTTPException(400, "Neuer Name fehlt")
        if dst == src or dst.startswith(src + "/"):
            raise HTTPException(400, "Ein Ordner kann nicht in sich selbst liegen")
    if len(dst.split("/")) + max((len(f.split("/")) - len(src.split("/")) for f in _all_folders(_book_list())
                                  if f == src or f.startswith(src + "/")), default=0) > MAX_FOLDER_DEPTH and dst:
        raise HTTPException(400, f"Höchstens {MAX_FOLDER_DEPTH} Ordnerebenen")
    for b in _book_list():
        new = _move_prefix(b["folder"], src, dst)
        if new != b["folder"]:
            d = BOOKS_DIR / b["id"]
            meta = _read_json(d / "book.json", {})
            meta["folder"] = new
            _write_json(d / "book.json", meta)
    saved = {_move_prefix(f, src, dst) for f in _saved_folders()}
    if body.get("dissolve"):
        saved.discard(dst)
    _write_json(_folders_file(), sorted(f for f in saved if f))
    return {"folders": _all_folders(_book_list())}


@app.get("/api/books/{book_id}/chapter/{n}")
def get_chapter(book_id: str, n: int):
    d = _book_dir(book_id)
    meta = _read_json(d / "book.json", {})
    mode = _book_mode(meta, d)
    if mode != "text":
        from .pdf import view_chapters, view_markdown
        parts = view_chapters(int(meta.get("pages") or 0), [tuple(m) for m in meta.get("marks", [])])
        if not 0 <= n < len(parts):
            raise HTTPException(404, "Kapitel gibt es nicht")
        _, start, end = parts[n]
        return Response(view_markdown(book_id, start, end, mode == "quer"), media_type="text/markdown; charset=utf-8")
    f = d / "chapters" / f"{n:04d}.md"
    if n < 0 or not f.is_file():
        raise HTTPException(404, "Kapitel gibt es nicht")
    return Response(f.read_text(), media_type="text/markdown; charset=utf-8")


def _book_png(d: Path, key: str, make) -> Response:
    """Gerendertes Bild aus dem Zwischenspeicher des Buchs oder neu erzeugen."""
    cache = d / "cache" / f"{key}.png"
    if cache.is_file():
        return Response(cache.read_bytes(), media_type="image/png", headers={"Cache-Control": "private, max-age=86400"})
    from .pdf import PdfError
    try:
        png = make(str(d / "source.pdf"))
    except PdfError as e:
        raise HTTPException(404, str(e))
    except Exception as e:  # kaputte Seite: keine Details aus Bibliotheken nach außen
        raise HTTPException(500, f"Seite nicht darstellbar ({type(e).__name__})")
    try:
        cache.parent.mkdir(exist_ok=True)
        cache.write_bytes(png)
    except OSError:
        pass
    return Response(png, media_type="image/png", headers={"Cache-Control": "private, max-age=86400"})


def _pdf_source(book_id: str) -> Path:
    d = _book_dir(book_id)
    if not (d / "source.pdf").is_file():
        raise HTTPException(404, "Keine Originaldatei – PDF bitte neu hochladen")
    return d


@app.get("/api/books/{book_id}/page/{n}")
async def book_page(book_id: str, n: int, half: int | None = None, w: int = PAGE_BOX[0], h: int = PAGE_BOX[1]):
    """PDF-Seite n (ab 1) als Graustufen-PNG für die Seitenansicht; half=0/1: obere/untere Hälfte, gedreht."""
    from .pdf import render_page
    d = _pdf_source(book_id)
    if half not in (None, 0, 1):
        raise HTTPException(400, "half: 0 oder 1")
    w, h = max(64, min(w, 1216)), max(64, min(h, 1216))
    key = f"p{n}-{'' if half is None else half}-{w}x{h}"
    return await asyncio.to_thread(_book_png, d, key, lambda src: render_page(src, n, w, h, half))


@app.get("/api/books/{book_id}/fig/{n}")
async def book_figure(book_id: str, n: int, r: str, w: int = FIG_BOX[0], h: int = FIG_BOX[1]):
    """Abbildung im Textmodus: Ausschnitt r=l,b,r,t (PDF-Punkte) der Seite n als Graustufen-PNG."""
    from .pdf import render_region
    d = _pdf_source(book_id)
    try:
        box = tuple(float(v) for v in r.split(","))
    except ValueError:
        raise HTTPException(400, "r: vier Zahlen")
    if len(box) != 4 or not all(0 <= v <= 20000 for v in box):
        raise HTTPException(400, "r: vier Zahlen")
    w, h = max(64, min(w, 1216)), max(64, min(h, 1216))
    key = f"f{n}-" + "_".join(f"{v:.0f}" for v in box) + f"-{w}x{h}"
    return await asyncio.to_thread(_book_png, d, key, lambda src: render_region(src, n, box, w, h))


@app.delete("/api/books/{book_id}")
def delete_book(book_id: str, request: Request):
    _require_header(request)
    shutil.rmtree(_book_dir(book_id), ignore_errors=True)
    return {"deleted": book_id}


# ------------------------------------------------------------------ Foto vom Handy für die nächste Frage

PHOTO_FILE = DATA_DIR / "settings" / "photo.json"
PHOTO_MAX_BYTES = 25 * 1024 * 1024
PHOTO_TTL_S = 30 * 60  # ungenutzte Fotos verfallen


def _photo_prepare(data: bytes) -> tuple[str, str]:
    """→ (JPEG höchstens 1024 px als data:-URL für das Modell, Graustufen-PNG als Vorschau am Gerät)"""
    from PIL import Image, ImageOps
    Image.MAX_IMAGE_PIXELS = IMAGE_MAX_PIXELS
    with Image.open(io.BytesIO(data)) as im:
        im.seek(0)
        im = ImageOps.exif_transpose(im)  # Handyfotos: Drehung aus EXIF
        rgb = im.convert("RGB")
        rgb.thumbnail((1024, 1024), Image.Resampling.LANCZOS)
        out = io.BytesIO()
        rgb.save(out, "JPEG", quality=82, optimize=True)  # ohne EXIF (Ort, Gerät) weitergeben
        prev = rgb.convert("L")
        prev.thumbnail((520, 520), Image.Resampling.LANCZOS)
        pout = io.BytesIO()
        prev.save(pout, "PNG", optimize=True)
    return ("data:image/jpeg;base64," + base64.b64encode(out.getvalue()).decode(),
            "data:image/png;base64," + base64.b64encode(pout.getvalue()).decode())


def _photo_file(request: Request) -> Path:
    """Foto vom Handy: mit Konten je Nutzer (Handy angemeldet, Gerät über sein Konto), sonst eines für alle."""
    uid = _who(request).get("user") if accounts is not None else None
    return _dev_file(PHOTO_FILE, _web_device(uid)) if uid else PHOTO_FILE


@app.post("/api/device/photo")
async def put_photo(request: Request):
    """Foto vom Handy (Rohdaten, image/*). Das Gerät holt es ab und schickt es mit der nächsten Frage."""
    _require_header(request)
    data = bytearray()
    async for chunk in request.stream():
        data += chunk
        if len(data) > PHOTO_MAX_BYTES:
            raise HTTPException(413, "Foto ist größer als 25 MB")
    if not data:
        raise HTTPException(400, "Kein Foto")
    try:
        image, preview = await asyncio.to_thread(_photo_prepare, bytes(data))
    except Exception:
        raise HTTPException(415, "Bildformat wird nicht unterstützt (JPEG, PNG, WebP, HEIC nur mit Umwandlung)")
    photo_id = hashlib.sha256(bytes(data)).hexdigest()[:12] + f"-{int(time.time())}"
    _write_json(_photo_file(request), {"id": photo_id, "image": image, "preview": preview, "at": int(time.time())})
    return {"id": photo_id, "bytes": len(image)}


@app.get("/api/device/photo")
def get_photo(request: Request):
    p = _read_json(_photo_file(request), None)
    if not isinstance(p, dict) or time.time() - p.get("at", 0) > PHOTO_TTL_S:
        return {"id": None}
    return {"id": p.get("id"), "image": p.get("image"), "preview": p.get("preview"), "at": p.get("at")}


@app.delete("/api/device/photo")
def delete_photo(request: Request, id: str = ""):
    _require_header(request)
    f = _photo_file(request)
    p = _read_json(f, None)
    if isinstance(p, dict) and (not id or p.get("id") == id):
        try:
            f.unlink()
        except OSError:
            pass
    return {"deleted": True}



# ------------------------------------------------------------------ Gerät koppeln (Ersteinrichtung)
# Der Hub erzeugt einen 6-stelligen Einmalcode (10 Minuten gültig, nach 5 Fehlversuchen verworfen).
# Das Gerät schickt ihn von seiner Einrichtungsseite und bekommt die OpenWebUI-Adressen, den
# API-Schlüssel und ein eigenes Gerätetoken für den Hub (Bücher, Fotos, Einstellungen).

PAIR_FILE = DATA_DIR / "settings" / "pairing.json"   # Adressen, unter denen das Gerät OpenWebUI erreicht
DEVICES_FILE = DATA_DIR / "settings" / "devices.json"
PAIR_TTL_S = 10 * 60
PAIR_MAX_FAILS = 5
_pair = {"code": None, "expires": 0.0, "fails": 0}
_devices_cache: dict = {"mtime": None, "list": []}


def _devices() -> list[dict]:
    try:
        mtime = DEVICES_FILE.stat().st_mtime
    except OSError:
        return []
    if _devices_cache["mtime"] != mtime:
        raw = _read_json(DEVICES_FILE, [])
        _devices_cache["list"] = raw if isinstance(raw, list) else []
        _devices_cache["mtime"] = mtime
    return _devices_cache["list"]


def _device_update(device_id: str, **changes) -> dict | None:
    """Eintrag eines gekoppelten Geräts ändern (Name, Besitzer, Umzug)."""
    devices = [dict(d) for d in _devices()]
    for d in devices:
        if d.get("id") == device_id:
            d.update(changes)
            _write_json(DEVICES_FILE, devices)
            return d
    return None


def _clean_url(v) -> str:
    v = (v or "").strip().rstrip("/") if isinstance(v, str) else ""
    if not v:
        return ""
    parts = urlsplit(v if "://" in v else "http://" + v)
    if parts.scheme not in ("http", "https") or not parts.hostname or parts.username or parts.query:
        raise HTTPException(400, f"Ungültige Adresse: {v}")
    return v if "://" in v else "http://" + v


def _pair_urls() -> dict:
    saved = _read_json(PAIR_FILE, {})
    return {"url_primary": saved.get("url_primary") or OWUI_URL, "url_secondary": saved.get("url_secondary", "")}


@app.get("/api/pair")
def pair_info():
    active = bool(_pair["code"]) and time.time() < _pair["expires"]
    return {**_pair_urls(), "code_active": active,
            "expires_in": int(_pair["expires"] - time.time()) if active else 0,
            "key_set": bool(DEVICE_API_KEY or OWUI_API_KEY), "accounts": accounts is not None,
            # mit Konten nur die alten Geräte ohne Konto – die der Personen gehören ihnen (Konto → Meine Geräte)
            "devices": [{k: d.get(k) for k in ("id", "name", "created")} for d in _devices()
                        if accounts is None or not d.get("user")]}


@app.post("/api/pair/code")
async def pair_code(request: Request):
    if accounts is not None:
        raise HTTPException(409, "Mit Konten koppelt jede Person ihre Geräte selbst: im Hub unter Konto → Gerät hinzufügen.")
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Kein gültiges JSON")
    primary = _clean_url(body.get("url_primary"))
    if not primary:
        raise HTTPException(400, "Bitte die OpenWebUI-Adresse eintragen, unter der das Gerät sie erreicht.")
    secondary = _clean_url(body.get("url_secondary"))
    if not (DEVICE_API_KEY or OWUI_API_KEY):
        raise HTTPException(503, "Im Hub ist kein API-Schlüssel gesetzt (OWUI_API_KEY oder OWUI_INK_DEVICE_API_KEY).")
    _write_json(PAIR_FILE, {"url_primary": primary, "url_secondary": secondary})
    _pair.update(code=f"{secrets.randbelow(10**6):06d}", expires=time.time() + PAIR_TTL_S, fails=0)
    return {"code": _pair["code"], "expires_in": PAIR_TTL_S}


@app.post("/api/device/pair")
async def device_pair(request: Request):
    if accounts is not None:
        raise HTTPException(410, "Dieser Hub koppelt Geräte über Konten: am Gerät den Code anzeigen lassen und im Hub "
                                 "unter „Konto“ eingeben.")
    body = await _json_body(request)
    code = str(body.get("code", "")) if isinstance(body, dict) else ""
    if not _pair["code"] or time.time() >= _pair["expires"]:
        _pair["code"] = None
        raise HTTPException(410, "Kein gültiger Kopplungscode – im Hub einen neuen erzeugen.")
    if not hmac.compare_digest(code.encode(), _pair["code"].encode()):
        _pair["fails"] += 1
        if _pair["fails"] >= PAIR_MAX_FAILS:
            _pair["code"] = None
        ipblock.fail(_client_ip(request), "Kopplungscode")
        raise HTTPException(403, "Kopplungscode falsch.")
    _pair["code"] = None  # nur einmal verwendbar
    name = str(body.get("name", "")).strip()[:60] or "OWUI Ink"
    token = secrets.token_urlsafe(32)
    devices = [d for d in _devices() if d.get("name") != name]  # gleiches Gerät neu gekoppelt: altes Token weg
    devices.append({"id": secrets.token_hex(6), "name": name, "created": int(time.time()),
                    "token_sha256": hashlib.sha256(token.encode()).hexdigest()})
    _write_json(DEVICES_FILE, devices)
    return {**_pair_urls(), "api_key": DEVICE_API_KEY or OWUI_API_KEY, "hub_token": token}


@app.delete("/api/pair/devices/{device_id}")
def unpair(device_id: str, request: Request):
    _require_header(request)
    devices = _devices()
    rest = [d for d in devices if d.get("id") != device_id or accounts is not None and d.get("user")]
    if len(rest) == len(devices):
        raise HTTPException(404, "Gerät nicht gefunden")
    _write_json(DEVICES_FILE, rest)
    return {"ok": True}


# ------------------------------------------------------------------ Konten: Anmeldung, Zugang, Geräte koppeln

def _accounts_on() -> Accounts:
    if accounts is None:
        raise HTTPException(404, "Konten sind in diesem Hub nicht eingeschaltet (OWUI_INK_ACCOUNTS).")
    return accounts


def _client_ip(request: Request) -> str:
    """Echte Adresse, auch hinter dem Reverse-Proxy (X-Forwarded-For nur von vertrauenswürdigen Proxys)."""
    return ipblock.client_ip(request.client.host if request.client else "?",
                             request.headers.get("x-forwarded-for", ""))


def _known_client(request: Request) -> bool:
    """Gekoppeltes Gerät oder bestehende Sitzung: nicht ratbar, darf trotz Sperre weiter."""
    if _token_device(request.headers.get("authorization", "")) is not None:
        return True
    return accounts is not None and accounts.session(request.cookies.get(SESSION_COOKIE, "")) is not None


def _blocked_response(left: int) -> JSONResponse:
    mins = max(1, (left + 59) // 60)
    return JSONResponse({"detail": f"Zu viele Fehlanmeldungen von dieser Adresse. Gesperrt für noch {mins} Minuten.",
                         "blocked": True, "retry_after": left},
                        status_code=429, headers={"Retry-After": str(left)})


def _secure(request: Request) -> bool:
    return request.url.scheme == "https" or request.headers.get("x-forwarded-proto", "") == "https"


@app.post("/api/auth/login")
async def auth_login(request: Request):
    acc = _accounts_on()
    _require_header(request)
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Kein gültiges JSON")
    ip = _client_ip(request)
    status, data = await acc.login(_owui_client(), str(body.get("email") or ""), str(body.get("password") or ""), ip)
    if status == 401 and ipblock.fail(ip, "OpenWebUI-Anmeldung"):
        return _blocked_response(ipblock.blocked(ip))
    return _login_result(request, acc, status, data)


def _login_result(request: Request, acc: Accounts, status: int, data: dict):
    if status != 200 or data.get("mfa"):
        return JSONResponse(data, status_code=status)   # Fehler oder zweiter Schritt (Code aus der App)
    acc.refresh_token_access(data["user"]["id"], data["session"])
    acc.tag_session(data["session"], request.headers.get("user-agent", ""))
    resp = JSONResponse({"user": acc.public_user(data["user"]["id"])})
    resp.set_cookie(SESSION_COOKIE, data["session"], max_age=SESSION_TTL_S, httponly=True, samesite="strict",
                    secure=_secure(request), path="/")
    return resp


@app.post("/api/auth/mfa")
async def auth_mfa(request: Request):
    """Zweiter Schritt der Anmeldung, wenn OpenWebUI MFA verlangt."""
    acc = _accounts_on()
    _require_header(request)
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Kein gültiges JSON")
    ip = _client_ip(request)
    status, data = await acc.login_mfa(_owui_client(), str(body.get("mfa_id") or ""), str(body.get("code") or ""),
                                       bool(body.get("recovery")), ip)
    if status == 401 and ipblock.fail(ip, "MFA-Code"):
        return _blocked_response(ipblock.blocked(ip))
    return _login_result(request, acc, status, data)


@app.post("/api/auth/logout")
def auth_logout(request: Request):
    _require_header(request)
    if accounts is not None:
        accounts.logout(request.cookies.get(SESSION_COOKIE, ""))
    resp = JSONResponse({"ok": True})
    resp.delete_cookie(SESSION_COOKIE, path="/")
    return resp


@app.get("/api/me")
def me(request: Request):
    who = _who(request)
    if accounts is None or not who.get("user"):
        return {"accounts": accounts is not None, "admin": bool(who.get("admin")), "user": None, "via": who.get("via")}
    uid = who["user"]
    devs = [{"id": d.get("id"), "name": d.get("name"), "created": d.get("created")}
            for d in _devices() if d.get("user") == uid]
    return {"accounts": True, "admin": bool(who.get("admin")), "user": accounts.public_user(uid), "devices": devs,
            "web_device": _web_device(uid), "via": who.get("via")}


@app.post("/api/me/access")
async def me_access(request: Request):
    acc = _accounts_on()
    _require_header(request)
    who = _who(request)
    if who.get("via") != "session":
        raise HTTPException(403, "Nur aus der angemeldeten Hub-Seite")
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Kein gültiges JSON")
    status, data = await acc.set_access(_owui_client(), who["user"], who["sid"], str(body.get("mode") or ""),
                                        str(body.get("api_key") or ""))
    return JSONResponse(data, status_code=status)


@app.delete("/api/me/access")
def me_access_drop(request: Request):
    acc = _accounts_on()
    _require_header(request)
    who = _who(request)
    if who.get("via") != "session":
        raise HTTPException(403, "Nur aus der angemeldeten Hub-Seite")
    acc.drop_access(who["user"])
    return {"user": acc.public_user(who["user"])}


@app.post("/api/device/pair/start")
async def pair_start(request: Request):
    """Gerät beginnt die Kopplung: bekommt einen Code zum Anzeigen und ein Geheimnis zum Nachfragen."""
    acc = _accounts_on()
    body = await _json_body(request)
    name = str((body or {}).get("name") or "").strip() if isinstance(body, dict) else ""
    try:
        return acc.pair_start(name, _client_ip(request))
    except PermissionError as e:
        raise HTTPException(429, str(e))


@app.post("/api/device/pair/poll")
async def pair_poll(request: Request):
    acc = _accounts_on()
    body = await _json_body(request)
    code = str((body or {}).get("device_code") or "") if isinstance(body, dict) else ""
    state, info = acc.pair_poll(code)
    if state != "approved":
        return JSONResponse({"status": state}, status_code=410 if state == "expired" else 200)
    token = secrets.token_urlsafe(32)
    dev_id = secrets.token_hex(6)
    devices = list(_devices())
    devices.append({"id": dev_id, "name": info["name"], "created": int(time.time()), "user": info["user"],
                    "token_sha256": hashlib.sha256(token.encode()).hexdigest()})
    _write_json(DEVICES_FILE, devices)
    acc.audit("paired", user=info["user"], device=dev_id, name=info["name"])
    # Das Gerät spricht über den Hub mit OpenWebUI; sein „API-Schlüssel“ ist das eigene Hub-Token.
    return {"status": "approved", "hub_token": token, "api_key": token, "owui_path": "/api/device/owui",
            "name": info["name"]}


@app.post("/api/pair/approve")
async def pair_approve(request: Request):
    acc = _accounts_on()
    _require_header(request)
    who = _who(request)
    if who.get("via") != "session":
        raise HTTPException(403, "Bitte im Hub anmelden")
    body = await _json_body(request)
    if not isinstance(body, dict):
        raise HTTPException(400, "Kein gültiges JSON")
    status, data = acc.pair_approve(who["sid"], who["user"], str(body.get("code") or ""), str(body.get("name") or ""))
    if status == 404:
        ipblock.fail(_client_ip(request), "Kopplungscode")   # angemeldet: Sitzung läuft trotz Sperre weiter
    return JSONResponse(data, status_code=status)


@app.get("/api/security/blocked")
def security_blocked(request: Request):
    """Gesperrte Adressen (nur Admins)."""
    return {"blocked": ipblock.listing(), "your_ip": _client_ip(request), "max_fails": FAIL_MAX,
            "minutes": block_minutes()}


@app.delete("/api/security/blocked/{ip}")
def security_unblock(ip: str, request: Request):
    _require_header(request)
    if not ipblock.unblock(ip):
        raise HTTPException(404, "Diese Adresse ist nicht gesperrt")
    if accounts is not None:
        accounts.audit("ip-unblocked", ip=ip, by=_who(request).get("user") or "admin")
    return {"ok": True}


@app.delete("/api/devices/{device_id}")
def device_remove(device_id: str, request: Request):
    """Eigenes Gerät entfernen (Admins: auch alte ohne Konto). Sein Token gilt sofort nicht mehr."""
    _require_header(request)
    who = _who(request)
    devices = _devices()
    target = next((d for d in devices if d.get("id") == device_id), None)
    if target is None:
        raise HTTPException(404, "Gerät nicht gefunden")
    mine = accounts is not None and who.get("user") and target.get("user") == who["user"]
    if not mine and not (who.get("admin") and not target.get("user")) and not (accounts is None and who.get("admin")):
        raise HTTPException(403, "Nicht dein Gerät")
    _write_json(DEVICES_FILE, [d for d in devices if d.get("id") != device_id])
    if accounts is not None:
        accounts.audit("unpaired", user=who.get("user"), device=device_id)
    return {"ok": True}


@app.patch("/api/devices/{device_id}")
async def device_rename(device_id: str, request: Request):
    """Gerät umbenennen (eigene; Admins auch ältere ohne Konto)."""
    _require_header(request)
    who = _who(request)
    target = next((d for d in _devices() if d.get("id") == device_id), None)
    if target is None:
        raise HTTPException(404, "Gerät nicht gefunden")
    mine = accounts is not None and who.get("user") and target.get("user") == who["user"]
    if not mine and not (who.get("admin") and (accounts is None or not target.get("user"))):
        raise HTTPException(403, "Nicht dein Gerät")
    body = await _json_body(request)
    name = re.sub(r"[\x00-\x1f]", "", str((body or {}).get("name") or "") if isinstance(body, dict) else "").strip()[:60]
    if not name:
        raise HTTPException(400, "Bitte einen Namen eingeben")
    _device_update(device_id, name=name)
    return {"ok": True, "name": name}


@app.get("/api/accounts")
def accounts_list(request: Request):
    """Für Admins: Konten im Hub (zum Zuordnen älterer Geräte und für den Überblick)."""
    acc = _accounts_on()
    users = acc.list_users()
    count: dict[str, int] = {}
    for d in _devices():
        if d.get("user"):
            count[d["user"]] = count.get(d["user"], 0) + 1
    return {"users": [{**u, "devices": count.get(u["id"], 0)} for u in users]}


@app.delete("/api/accounts/{uid}/sessions")
def accounts_end_sessions(uid: str, request: Request):
    """Admin: alle Anmeldungen einer Person beenden."""
    acc = _accounts_on()
    _require_header(request)
    if acc.user(uid) is None:
        raise HTTPException(404, "Konto nicht gefunden")
    return {"ended": acc.end_all_sessions(uid, by=_who(request).get("user") or "admin")}


@app.delete("/api/accounts/{uid}/access")
def accounts_drop_access(uid: str, request: Request):
    """Admin: hinterlegten OpenWebUI-Zugang einer Person entfernen (ihre Geräte fragen dann nichts mehr)."""
    acc = _accounts_on()
    _require_header(request)
    if acc.user(uid) is None:
        raise HTTPException(404, "Konto nicht gefunden")
    acc.drop_access(uid, by=_who(request).get("user") or "admin")
    return {"user": acc.public_user(uid)}


@app.get("/api/audit")
def audit_log(limit: int = 100, q: str = ""):
    """Admin: Protokoll (neueste zuerst) mit Namen statt Kennungen."""
    acc = _accounts_on()
    users = acc.users()
    names = {uid: (u.get("name") or u.get("email") or uid) for uid, u in users.items()}
    devs = {d.get("id"): d.get("name") or d.get("id") for d in _devices()}
    out = []
    for e in acc.read_audit(limit, q[:100]):
        for k in ("user", "by"):
            if e.get(k) in names:
                e[k + "_name"] = names[e[k]]
        if e.get("device") in devs and "name" not in e:
            e["device_name"] = devs[e["device"]]
        out.append(e)
    return {"entries": out}


@app.post("/api/devices/{device_id}/owner")
async def device_adopt(device_id: str, request: Request):
    """Älteres Gerät (ohne Konto gekoppelt) einem Konto zuordnen. Das Gerät stellt beim nächsten Abgleich auf den
    Hub-Zugang um (Antwort auf den Bericht: "move") und vergisst den OpenWebUI-Schlüssel des Hubs."""
    acc = _accounts_on()
    _require_header(request)
    who = _who(request)
    if not who.get("admin"):
        raise HTTPException(403, "Nur für Admins")
    target = next((d for d in _devices() if d.get("id") == device_id), None)
    if target is None:
        raise HTTPException(404, "Gerät nicht gefunden")
    if target.get("user"):
        raise HTTPException(409, "Das Gerät gehört schon einem Konto")
    body = await _json_body(request)
    uid = str((body or {}).get("user") or "") if isinstance(body, dict) else ""
    if not uid or acc.user(uid) is None:
        raise HTTPException(400, "Dieses Konto kennt der Hub nicht (die Person muss sich einmal im Hub anmelden).")
    if _first_or(device_id) == "":
        # das zuerst gekoppelte Gerät nutzte die Dateien ohne Kennung: Einstellungen, Bericht, Akku mitnehmen
        for base in (DEVICE_SETTINGS_FILE, DEVICE_REPORT_FILE, DATA_DIR / "settings" / "battery.json", DATA_DIR / "settings" / "usage.json",
                     DATA_DIR / "settings" / "snapshot.png"):
            if base.is_file() and not _dev_file(base, device_id).exists():
                shutil.copy2(base, _dev_file(base, device_id))
    _device_update(device_id, user=uid, move=True)
    acc.audit("device-adopted", device=device_id, user=uid, by=who.get("user") or "admin")
    return {"ok": True}


@app.get("/api/me/sessions")
def me_sessions(request: Request):
    acc = _accounts_on()
    who = _who(request)
    if who.get("via") != "session":
        raise HTTPException(403, "Nur aus der angemeldeten Hub-Seite")
    return {"sessions": acc.list_sessions(who["user"], who["sid"])}


@app.delete("/api/me/sessions/{which}")
def me_sessions_end(which: str, request: Request):
    """Eine andere Anmeldung beenden oder alle anderen ('others')."""
    acc = _accounts_on()
    _require_header(request)
    who = _who(request)
    if who.get("via") != "session":
        raise HTTPException(403, "Nur aus der angemeldeten Hub-Seite")
    if which != "others" and not re.fullmatch(r"[0-9a-f]{16}", which):
        raise HTTPException(400, "Unbekannte Sitzung")
    n = acc.end_sessions(who["user"], who["sid"], which)
    if not n and which != "others":
        raise HTTPException(404, "Diese Anmeldung gibt es nicht mehr")
    return {"ended": n}


@app.get("/api/me/check")
async def me_check(request: Request):
    """Gilt mein hinterlegter OpenWebUI-Zugang? (Konto → Zugang prüfen)"""
    acc = _accounts_on()
    who = _who(request)
    if not who.get("user"):
        raise HTTPException(403, "Bitte anmelden")
    uid = who["user"]
    u = acc.user(uid) or {}
    if not u.get("cred_kind"):
        return {"status": "none", "user": acc.public_user(uid)}
    key = acc.credential(uid)
    if not key:
        _access_bad(uid, "Anmeldung abgelaufen")
        return {"status": "bad", "user": acc.public_user(uid)}
    if not OWUI_URL:
        return {"status": "unreachable", "user": acc.public_user(uid)}
    code = await _check_key(key)
    if code == 401:
        _access_bad(uid, "OpenWebUI hat den Zugang abgelehnt")
    status = {200: "ok", 401: "bad", 0: "unreachable"}.get(code, "error")
    return {"status": status, "code": code, "user": acc.public_user(uid)}


# ------------------------------------------------------------------ Sicherung (nur Admins)

BACKUP_DIRS = ("settings", "inbox", "books")
BACKUP_SKIP = {"settings/secret.key", "settings/sessions.json", "settings/blocked.json"}   # nicht mitsichern
BACKUP_MANIFEST = "owui-ink-backup.json"
BACKUP_MAX_BYTES = 4 << 30       # ausgepackt höchstens 4 GB
BACKUP_MAX_UPLOAD = 2 << 30
BACKUP_MAX_FILES = 50000


def _secret_check() -> str:
    """Kennung des Ablage-Schlüssels (nicht der Schlüssel selbst): passt die Sicherung zum Hub?"""
    if accounts is None:
        return ""
    return hashlib.sha256(b"owui-ink-backup:" + accounts._secret()).hexdigest()[:16]


def _backup_files(books: bool) -> list[tuple[Path, str]]:
    out = []
    for top in BACKUP_DIRS:
        if top == "books" and not books:
            continue
        base = DATA_DIR / top
        if not base.is_dir():
            continue
        for p in sorted(base.rglob("*")):
            rel = p.relative_to(DATA_DIR).as_posix()
            if p.is_file() and not p.is_symlink() and rel not in BACKUP_SKIP and not p.name.endswith(".tmp"):
                out.append((p, rel))
    return out


def _write_backup(path: Path, books: bool) -> list:
    files = _backup_files(books)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(BACKUP_MANIFEST, json.dumps({"version": VERSION, "created": int(time.time()),
                                                "books": books, "files": len(files),
                                                "secret_check": _secret_check()}, indent=1))
        for p, rel in files:
            z.write(p, rel)
    return files


# ------------------------------------------------------------------ automatische Sicherung (täglich, im Datenordner)
AUTO_BACKUP = os.environ.get("OWUI_INK_AUTO_BACKUP", "1").strip() != "0"
AUTO_BACKUP_BOOKS = os.environ.get("OWUI_INK_BACKUP_BOOKS", "0").strip() == "1"
try:
    AUTO_BACKUP_KEEP = max(1, min(int(os.environ.get("OWUI_INK_BACKUP_KEEP", "7")), 365))
except ValueError:
    AUTO_BACKUP_KEEP = 7
AUTO_BACKUP_RE = re.compile(r"^owui-ink-\d{4}-\d{2}-\d{2}\.zip$")
auto_backup_state = {"last": 0, "error": "", "file": ""}


def _auto_backup_dir() -> Path:
    return DATA_DIR / "backups"


def _auto_backups() -> list[dict]:
    d = _auto_backup_dir()
    out = [{"name": p.name, "size": p.stat().st_size, "at": int(p.stat().st_mtime)}
           for p in (d.iterdir() if d.is_dir() else []) if AUTO_BACKUP_RE.match(p.name) and p.is_file()]
    return sorted(out, key=lambda x: x["name"], reverse=True)


def auto_backup_now() -> dict:
    """Heutige Sicherung schreiben (ersetzt eine von heute), ältere über KEEP hinaus löschen."""
    st = auto_backup_state
    try:
        d = _auto_backup_dir()
        d.mkdir(parents=True, exist_ok=True)
        name = f"owui-ink-{time.strftime('%Y-%m-%d')}.zip"
        part = d / (".part-" + name)
        try:
            _write_backup(part, AUTO_BACKUP_BOOKS)
            part.replace(d / name)
        finally:
            part.unlink(missing_ok=True)
        for old in _auto_backups()[AUTO_BACKUP_KEEP:]:
            (d / old["name"]).unlink(missing_ok=True)
        st.update(last=int(time.time()), error="", file=name)
    except OSError as e:
        st.update(last=int(time.time()), error=f"{type(e).__name__}: {e.strerror or e}"[:200])
    return st


async def _auto_backup_loop():
    await asyncio.sleep(60)
    while True:
        latest = _auto_backups()
        if not latest or latest[0]["name"] != f"owui-ink-{time.strftime('%Y-%m-%d')}.zip":
            await asyncio.to_thread(auto_backup_now)
        await asyncio.sleep(3600)   # stündlich nachsehen, einmal am Tag sichern


@app.on_event("startup")
async def _start_auto_backup():
    if AUTO_BACKUP and _bg_tasks.get("backup") is None:
        _bg_tasks["backup"] = asyncio.create_task(_auto_backup_loop())


@app.get("/api/backup/auto")
def auto_backup_list():
    return {"enabled": AUTO_BACKUP, "keep": AUTO_BACKUP_KEEP, "books": AUTO_BACKUP_BOOKS,
            "state": auto_backup_state, "files": _auto_backups()}


@app.get("/api/backup/auto/{name}")
def auto_backup_get(name: str):
    f = _auto_backup_dir() / name
    if not AUTO_BACKUP_RE.match(name) or not f.is_file():
        raise HTTPException(404, "Nicht gefunden")
    return FileResponse(f, media_type="application/zip", filename=name)


@app.get("/api/backup")
def backup_download(request: Request, books: int = 1):
    """Sicherung als ZIP: Einstellungen, Konten, Geräte, Mitteilungen und (wahlweise) Bücher.
    Ohne Ablage-Schlüssel und Anmeldungen: die gespeicherten Zugänge sind verschlüsselt."""
    import tempfile
    from starlette.background import BackgroundTask
    tmp = tempfile.NamedTemporaryFile(prefix="owui-ink-backup-", suffix=".zip", delete=False)
    tmp.close()
    files = _write_backup(Path(tmp.name), bool(books))
    if accounts is not None:
        accounts.audit("backup", by=_who(request).get("user") or "admin", files=len(files))
    name = f"owui-ink-sicherung-{time.strftime('%Y-%m-%d')}.zip"
    return FileResponse(tmp.name, media_type="application/zip", filename=name,
                        background=BackgroundTask(os.unlink, tmp.name))


def _backup_name_ok(name: str) -> bool:
    parts = name.split("/")
    return (not name.startswith("/") and "\\" not in name and ".." not in parts and "" not in parts
            and parts[0] in BACKUP_DIRS and len(parts) >= 2 and name not in BACKUP_SKIP
            and not re.search(r"[\x00-\x1f:]", name))


@app.post("/api/backup")
async def backup_restore(request: Request):
    """Sicherung einspielen: vorhandene Dateien mit gleichem Namen werden ersetzt, andere bleiben."""
    import tempfile
    _require_header(request)
    tmp = tempfile.NamedTemporaryFile(prefix="owui-ink-restore-", suffix=".zip", delete=False)
    try:
        size = 0
        with tmp:
            async for chunk in request.stream():
                size += len(chunk)
                if size > BACKUP_MAX_UPLOAD:
                    raise HTTPException(413, "Die Sicherung ist zu groß")
                tmp.write(chunk)
        try:
            z = zipfile.ZipFile(tmp.name)
        except zipfile.BadZipFile:
            raise HTTPException(400, "Das ist keine ZIP-Datei")
        with z:
            try:
                manifest = json.loads(z.read(BACKUP_MANIFEST))
            except (KeyError, ValueError):
                raise HTTPException(400, "Das ist keine Sicherung dieses Hubs (owui-ink-backup.json fehlt)")
            entries = [i for i in z.infolist() if not i.is_dir() and i.filename != BACKUP_MANIFEST]
            bad = [i.filename for i in entries if not _backup_name_ok(i.filename)]
            if bad:
                raise HTTPException(400, f"Unerwartete Datei in der Sicherung: {bad[0][:80]}")
            if len(entries) > BACKUP_MAX_FILES or sum(i.file_size for i in entries) > BACKUP_MAX_BYTES:
                raise HTTPException(400, "Die Sicherung ist zu groß")
            for i in entries:
                dest = DATA_DIR / i.filename
                dest.parent.mkdir(parents=True, exist_ok=True)
                part = dest.with_name(dest.name + ".restore")
                with z.open(i) as src, open(part, "wb") as out:
                    shutil.copyfileobj(src, out)
                part.replace(dest)
    finally:
        try:
            os.unlink(tmp.name)
        except OSError:
            pass
    same = bool(manifest.get("secret_check")) and manifest.get("secret_check") == _secret_check()
    if accounts is not None:
        accounts.audit("restore", by=_who(request).get("user") or "admin", files=len(entries))
    return {"ok": True, "files": len(entries), "version": str(manifest.get("version") or ""),
            "created": int(manifest.get("created") or 0),
            "access_kept": same or not manifest.get("secret_check")}


@app.post("/api/selftest")
async def selftest(request: Request):
    """Praxistest gegen die konfigurierte OpenWebUI (Schlüssel des Hubs bzw. des Geräts)."""
    body = await _json_body(request)
    if not OWUI_URL:
        raise HTTPException(503, "OWUI_URL ist nicht gesetzt")
    ask = bool(body.get("ask")) if isinstance(body, dict) else False
    return await run_checks(OWUI_URL, DEVICE_API_KEY or OWUI_API_KEY, ask=ask)


@app.post("/api/selftest/speed")
async def selftest_speed(request: Request):
    """Zeit bis zum ersten Wort und bis zur fertigen Antwort für bis zu 4 Modelle nacheinander."""
    _require_header(request)
    body = await _json_body(request)
    if not OWUI_URL:
        raise HTTPException(503, "OWUI_URL ist nicht gesetzt")
    ids = body.get("models") if isinstance(body, dict) else None
    if not isinstance(ids, list) or not ids or not all(isinstance(i, str) and 0 < len(i) <= 200 for i in ids):
        raise HTTPException(400, "Bitte 1 bis 4 Modelle wählen")
    return {"results": await measure_speed(OWUI_URL, DEVICE_API_KEY or OWUI_API_KEY, list(dict.fromkeys(ids))[:4])}

# ------------------------------------------------------------------ Werkstatt (lokaler Coding-Agent)

# Optionaler Dienst aus dem Compose-Profil "werkstatt" (docs/werkstatt.md). Ohne WERKSTATT_URL antwortet alles mit
# 404, und das Gerät blendet den Bildschirm aus.
WERKSTATT_URL = os.environ.get("WERKSTATT_URL", "").rstrip("/")
WERKSTATT_TOKEN = os.environ.get("WERKSTATT_TOKEN", "")
VORSCHAU_DIR = Path(os.environ.get("OWUI_INK_VORSCHAU_DIR", "/data/vorschau"))
WERKSTATT_ADMIN_PATHS = ("check", "config", "config/reset", "models")
WERKSTATT_PATHS = re.compile(r"^(status|check|config|config/reset|models|tasks|tasks/\d{1,6}(/(message|approve|accept|discard|abort|events|diff))?|revert/\d{1,6})$")


@app.api_route("/api/werkstatt/{path:path}", methods=["GET", "POST"])
async def werkstatt_proxy(path: str, request: Request):
    # EventSource im Browser kann keinen Header setzen; lesende Ereignisse schützt die Same-Origin-Regel
    if not (request.method == "GET" and path.endswith("/events")):
        _require_header(request)
    if not WERKSTATT_URL:
        return JSONResponse({"configured": False, "detail": "Werkstatt ist nicht eingerichtet"}, status_code=404)
    if not WERKSTATT_PATHS.match(path):
        raise HTTPException(404, "Unbekannter Werkstatt-Pfad")
    # Modell-Verbindung und Test nur aus dem Hub, nicht vom Gerät
    if path in WERKSTATT_ADMIN_PATHS and (getattr(request.state, "who", None) or {}).get("via") == "device":
        raise HTTPException(403, "Nur im Hub")
    headers = {"Content-Type": "application/json"}
    if WERKSTATT_TOKEN:
        headers["Authorization"] = f"Bearer {WERKSTATT_TOKEN}"
    body = await request.body() if request.method == "POST" else None
    params = {k: v for k, v in request.query_params.items() if k in ("limit", "log")}
    client = _owui_client()
    try:
        upstream = await client.send(client.build_request(request.method, f"{WERKSTATT_URL}/{path}", headers=headers,
                                                          params=params, content=body or None), stream=True)
    except httpx.HTTPError as e:
        return JSONResponse({"configured": True, "detail": f"Werkstatt nicht erreichbar: {type(e).__name__}"},
                            status_code=502)

    async def relay():
        try:
            async for chunk in upstream.aiter_raw():
                yield chunk
        except httpx.HTTPError:
            pass
        finally:
            await upstream.aclose()

    return StreamingResponse(relay(), status_code=upstream.status_code,
                             media_type=upstream.headers.get("content-type"),
                             headers={"Cache-Control": "no-store", "X-Accel-Buffering": "no"})


@app.get("/vorschau")
def vorschau_root():
    return RedirectResponse("/vorschau/")


@app.get("/vorschau/{path:path}")
def vorschau(path: str):
    """Vorschau aus der Werkstatt: das virtuelle Gerät mit dem Stand der zuletzt geprüften Aufgabe."""
    base = VORSCHAU_DIR.resolve()
    target = (base / (path or "index.html")).resolve()
    if target.is_dir():
        target = target / "index.html"
    if base not in target.parents or not target.is_file():
        raise HTTPException(404, "Keine Vorschau vorhanden")
    return FileResponse(target)


# ------------------------------------------------------------------ Mitteilungen (inbox.py)

INBOX = Inbox(DATA_DIR)   # Feed des Hubs (Hub-Schlüssel): ohne Konten, Hub-Passwort und alte Geräte
INBOX_POLL_S = max(15, int(os.environ.get("OWUI_INK_INBOX_POLL_S", "60") or 60))
_inbox_state: dict = {"task": None, "key": "", "locks": {}, "users": {}}


def _inbox_key() -> str:
    # Schlüssel, mit dem das Gerät zuletzt angefragt hat (nur im Speicher), sonst der des Hubs
    return _inbox_state["key"] or DEVICE_API_KEY or OWUI_API_KEY


def _user_inbox(uid: str) -> Inbox:
    """Mit Konten: eigener Feed je Person, abgefragt mit ihrem eigenen OpenWebUI-Zugang."""
    box = _inbox_state["users"].get(uid)
    if box is None:
        box = _inbox_state["users"][uid] = Inbox(accounts.dir.parent, hashlib.sha256(("inbox:" + uid).encode()).hexdigest()[:16])
        box.me = uid   # bekannt; /api/v1/auths/ beantwortet API-Schlüssel nicht mehr
    return box


def _inbox_ctx(request: Request) -> tuple[Inbox, str, str]:
    """(Feed, OpenWebUI-Zugang, Name) für den, der fragt."""
    uid = _who(request).get("user") if accounts is not None else None
    if uid:
        return _user_inbox(uid), accounts.credential(uid), uid
    return INBOX, _inbox_key(), ""


async def _poll_box(box: Inbox, key: str, name: str) -> int:
    if not (OWUI_URL and key):
        return 0
    lock = _inbox_state["locks"].setdefault(name, asyncio.Lock())
    async with lock:
        async with httpx.AsyncClient(timeout=httpx.Timeout(20, connect=5)) as client:
            return await box.poll(client, OWUI_URL, key)


def _notify_admins(item: dict) -> None:
    """Mitteilung des Hubs an die Admins: Feed des Hubs (Hub-Passwort, ältere Geräte) und mit Konten die Admin-Konten."""
    try:
        INBOX.add_local(dict(item))
        if accounts is not None:
            for uid, u in accounts.users().items():
                if u.get("role") == "admin":
                    _user_inbox(uid).add_local(dict(item))
    except OSError as e:
        print(f"[hub] Mitteilung nicht gespeichert: {e}", flush=True)


def _access_bad(uid: str, why: str) -> None:
    """Hinterlegter OpenWebUI-Zugang gilt nicht mehr: einmal melden (Konto-Seite und Mitteilung an die Geräte)."""
    if accounts is None or not accounts.mark_access_bad(uid, why):
        return
    try:
        _user_inbox(uid).add_local({"id": f"h:access:{int(time.time())}", "title": "Zugang zu OpenWebUI",
                                    "text": f"Dein OpenWebUI-Zugang im Hub gilt nicht mehr ({why}). Deine Geräte "
                                            "erreichen OpenWebUI erst wieder, wenn du ihn im Hub unter Konto → Zugang "
                                            "neu einrichtest."})
    except OSError:
        pass


async def _check_key(key: str) -> int:
    """Gilt der Zugang? Statuscode von GET /api/models (0 = OpenWebUI nicht erreichbar)."""
    try:
        r = await _owui_client().get(f"{OWUI_URL}/api/models", headers={"Authorization": f"Bearer {key}"},
                                     timeout=httpx.Timeout(15, connect=5))
        return r.status_code
    except httpx.HTTPError:
        return 0


async def _inbox_poll() -> int:
    """Eine Runde: der Feed des Hubs und je Konto mit hinterlegtem Zugang der eigene Feed."""
    new = await _poll_box(INBOX, _inbox_key(), "")
    if accounts is not None:
        for uid, u in list(accounts.users().items()):
            key = accounts.credential(uid)
            if not key:
                if u.get("cred_kind") == "token" and u.get("cred"):
                    _access_bad(uid, "Anmeldung abgelaufen")
                continue
            box = _user_inbox(uid)
            try:
                new += await _poll_box(box, key, uid)
                if box.auth_failed and OWUI_URL and await _check_key(key) == 401:
                    _access_bad(uid, "OpenWebUI hat den Zugang abgelehnt")
            except Exception as e:  # ein Konto darf die anderen nicht aufhalten
                box.last_error = type(e).__name__
    return new


async def _inbox_loop():
    while True:
        try:
            await _inbox_poll()
        except Exception as e:  # Schleife darf nie sterben
            INBOX.last_error = type(e).__name__
        await asyncio.sleep(INBOX_POLL_S)


@app.on_event("startup")
async def _start_inbox():
    if os.environ.get("OWUI_INK_INBOX", "1") != "0" and _inbox_state["task"] is None:
        _inbox_state["task"] = asyncio.create_task(_inbox_loop())


def _remember_device_key(request: Request) -> None:
    k = request.headers.get("x-owui-key", "").strip()
    if k.startswith("sk-") or k.count(".") == 2:
        _inbox_state["key"] = k


NO_ACCESS = "Für dein Konto ist im Hub noch kein OpenWebUI-Zugang hinterlegt (Hub → Konto → Zugang)."


@app.get("/api/device/inbox")
def device_inbox(request: Request, since: int | None = None):
    """Mitteilungen für das Gerät; 304 ohne Änderung seit `since` (rev). Mit Konten: die eigenen."""
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    if accounts is None:
        _remember_device_key(request)
    box, _key, _name = _inbox_ctx(request)
    v = box.view(since)
    if v is None:
        return Response(status_code=304)
    return v


@app.post("/api/device/inbox/{item_id}/read")
async def device_inbox_read(request: Request, item_id: str):
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    box, key, _name = _inbox_ctx(request)
    item = box.mark_read(item_id)
    if item is None:
        raise HTTPException(404, "Mitteilung nicht gefunden")
    if item.get("notif_id") and OWUI_URL and key:
        try:
            async with httpx.AsyncClient(timeout=10) as client:
                await box.forward_read(client, OWUI_URL, key, item)
        except httpx.HTTPError:
            pass  # am Gerät gelesen; OpenWebUI holt das beim nächsten Öffnen nach
    return {"ok": True, "rev": box.load()["rev"]}


@app.post("/api/device/inbox/{item_id}/reply")
async def device_inbox_reply(request: Request, item_id: str):
    if request.headers.get("x-owui-ink") != "1":
        raise HTTPException(403, "Fehlender Header")
    body = await _json_body(request)
    text = str((body or {}).get("text") or "").strip()
    if not text or len(text) > 8000:
        raise HTTPException(400, "Text fehlt oder ist zu lang")
    box, key, name = _inbox_ctx(request)
    item = box.find(item_id)
    if item is None:
        raise HTTPException(404, "Mitteilung nicht gefunden")
    if not item.get("channel_id"):
        raise HTTPException(409, "Auf diese Mitteilung kann man nur im Chat antworten.")
    if not (OWUI_URL and key):
        return _device_error("not-configured", NO_ACCESS if name else "Im Hub ist keine OpenWebUI eingerichtet.", 503)
    try:
        async with httpx.AsyncClient(timeout=20) as client:
            msg = await box.reply(client, OWUI_URL, key, item, text)
    except httpx.HTTPStatusError as e:
        raise HTTPException(502, f"OpenWebUI hat die Antwort abgelehnt ({e.response.status_code})")
    except httpx.HTTPError as e:
        return _device_error("unreachable", f"OpenWebUI nicht erreichbar ({type(e).__name__})")
    box.mark_read(item_id)
    return {"ok": True, "id": msg.get("id")}


@app.get("/api/inbox")
async def inbox_admin(request: Request):
    """Hub-Seite Inhalte → Mitteilungen: Einstellungen, Kanäle zur Auswahl, letzte Einträge (mit Konten: die eigenen)."""
    box, key, name = _inbox_ctx(request)
    channels, err = [], ""
    if OWUI_URL and key:
        try:
            async with httpx.AsyncClient(timeout=10) as client:
                channels = await box.channels(client, OWUI_URL, key)
        except httpx.HTTPError as e:
            err = f"Kanäle nicht abrufbar ({type(e).__name__})"
    else:
        err = NO_ACCESS if name else "OWUI_URL oder API-Schlüssel fehlt"
    d = box.load()
    return {"settings": box.settings(), "channels": channels, "items": d["items"][:30], "rev": d["rev"],
            "last_poll": int(box.last_poll), "error": err or box.last_error, "poll_s": INBOX_POLL_S,
            "personal": bool(name)}


@app.put("/api/inbox/settings")
async def inbox_settings(request: Request):
    _require_header(request)
    box, _key, _name = _inbox_ctx(request)
    return {"settings": box.save_settings(await _json_body(request))}


@app.post("/api/inbox/poll")
async def inbox_poll_now(request: Request):
    _require_header(request)
    box, key, name = _inbox_ctx(request)
    if name and not key:
        raise HTTPException(409, NO_ACCESS)
    try:
        new = await _poll_box(box, key, name)
    except httpx.HTTPError as e:
        raise HTTPException(502, f"OpenWebUI nicht erreichbar ({type(e).__name__})")
    return {"new": new, "rev": box.load()["rev"], "error": box.last_error}


@app.delete("/api/inbox")
def inbox_clear(request: Request):
    _require_header(request)
    box, _key, _name = _inbox_ctx(request)
    box.clear()
    return {"ok": True}


@app.on_event("shutdown")
async def _close_clients():
    task = _inbox_state.get("task")
    if task is not None:
        task.cancel()
    if _device_client is not None:
        await _device_client.aclose()


if DEVICE_DIR.is_dir():
    app.mount("/device", StaticFiles(directory=DEVICE_DIR, html=True), name="device")
app.mount("/", StaticFiles(directory=STATIC_DIR, html=True), name="static")
