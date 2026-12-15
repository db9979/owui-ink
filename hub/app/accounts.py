"""Konten im Hub: Anmeldung mit dem OpenWebUI-Konto, Sitzungen, Zugang je Nutzer, Gerätekopplung per Code.

Sicherheitsregeln (siehe docs/konten.md):
- Passwörter laufen nur einmal zur OpenWebUI (Anmeldung) und werden nie gespeichert oder protokolliert.
- Der OpenWebUI-Zugang je Nutzer (API-Schlüssel oder Anmelde-Token) liegt verschlüsselt im Hub (Fernet).
  Der Schlüssel dafür kommt aus OWUI_INK_SECRET_KEY / OWUI_INK_SECRET_KEY_FILE, sonst aus einer Datei mit 0600.
- Sitzungen und Gerätetokens werden nur als SHA-256 gespeichert.
- Anmeldung und Kopplung sind gegen Durchprobieren begrenzt.
- Kopplung: Das Gerät zeigt einen Code, der angemeldete Nutzer gibt ihn im Hub ein und bestätigt.
  Das Gerät bekommt danach nur ein eigenes Hub-Token, nie den OpenWebUI-Zugang.
"""
from __future__ import annotations

import base64
import hashlib
import hmac
import json
import os
import re
import secrets
import time
from pathlib import Path

import httpx
from cryptography.fernet import Fernet, InvalidToken

SESSION_COOKIE = "owui_ink_session"
SESSION_TTL_S = 30 * 86400
LOGIN_WINDOW_S = 15 * 60
LOGIN_MAX_FAILS = 5            # je E-Mail und je Adresse im Zeitfenster
PAIR_TTL_S = 10 * 60
PAIR_POLL_MIN_S = 2            # Gerät fragt höchstens so oft nach
APPROVE_MAX_FAILS = 10         # falsche Codes je Sitzung im Zeitfenster
CODE_ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"   # ohne 0/O, 1/I
REFRESH_BEFORE_S = 5 * 86400   # Anmelde-Token: so lange vor Ablauf um neue Anmeldung bitten


def _hash(s: str) -> str:
    return hashlib.sha256(s.encode()).hexdigest()


def _read(path: Path, default):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return default


def _write(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
    os.replace(tmp, path)


def _jwt_exp(token: str) -> int:
    """Ablauf eines JWT (ohne Prüfung der Signatur – nur zur Anzeige und Erinnerung)."""
    try:
        part = token.split(".")[1]
        part += "=" * (-len(part) % 4)
        return int(json.loads(base64.urlsafe_b64decode(part)).get("exp") or 0)
    except (IndexError, ValueError, TypeError):
        return 0


class Limiter:
    """Fehlversuche je Schlüssel in einem Zeitfenster."""

    def __init__(self, window: int, max_fails: int):
        self.window, self.max = window, max_fails
        self.fails: dict[str, list[float]] = {}

    def blocked(self, key: str) -> bool:
        now = time.time()
        lst = [t for t in self.fails.get(key, []) if now - t < self.window]
        self.fails[key] = lst
        return len(lst) >= self.max

    def fail(self, key: str) -> None:
        self.fails.setdefault(key, []).append(time.time())

    def reset(self, key: str) -> None:
        self.fails.pop(key, None)


class Accounts:
    def __init__(self, data_dir: Path, owui_url: str):
        self.dir = data_dir / "settings"
        self.users_file = self.dir / "users.json"
        self.sessions_file = self.dir / "sessions.json"
        self.audit_file = self.dir / "audit.log"
        self.owui_url = owui_url.rstrip("/")
        self.fernet = Fernet(self._secret())
        self.login_limit = Limiter(LOGIN_WINDOW_S, LOGIN_MAX_FAILS)
        self.approve_limit = Limiter(LOGIN_WINDOW_S, APPROVE_MAX_FAILS)
        self.pending: dict[str, dict] = {}   # Kopplungen: Hash des Gerätecodes → Eintrag

    # ------------------------------------------------------------ Geheimnis für die Ablage
    def _secret(self) -> bytes:
        env = os.environ.get("OWUI_INK_SECRET_KEY", "").strip()
        f = os.environ.get("OWUI_INK_SECRET_KEY_FILE", "").strip()
        if f:
            try:
                env = Path(f).read_text().strip()
            except OSError:
                env = ""
        if env:
            # beliebiger Text → 32 Byte; ein echter Fernet-Schlüssel bleibt, wie er ist
            try:
                if len(base64.urlsafe_b64decode(env.encode())) == 32:
                    return env.encode()
            except ValueError:
                pass
            return base64.urlsafe_b64encode(hashlib.sha256(env.encode()).digest())
        path = self.dir / "secret.key"
        try:
            return path.read_bytes().strip()
        except OSError:
            key = Fernet.generate_key()
            self.dir.mkdir(parents=True, exist_ok=True)
            fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            with os.fdopen(fd, "wb") as fh:
                fh.write(key)
            return key

    def seal(self, s: str) -> str:
        return self.fernet.encrypt(s.encode()).decode()

    def unseal(self, s: str) -> str:
        try:
            return self.fernet.decrypt(s.encode()).decode()
        except (InvalidToken, ValueError):
            return ""

    def audit(self, what: str, **kw) -> None:
        """Protokoll: wer hat wann gekoppelt, entkoppelt, sich angemeldet (ohne Geheimnisse)."""
        line = json.dumps({"at": int(time.time()), "what": what, **kw}, ensure_ascii=False)
        self.dir.mkdir(parents=True, exist_ok=True)
        with open(self.audit_file, "a") as f:
            f.write(line + "\n")

    # ------------------------------------------------------------ Nutzer
    def users(self) -> dict:
        u = _read(self.users_file, {})
        return u if isinstance(u, dict) else {}

    def user(self, uid: str) -> dict | None:
        return self.users().get(uid)

    def _save_user(self, uid: str, data: dict) -> None:
        users = self.users()
        users[uid] = {**users.get(uid, {}), **data}
        _write(self.users_file, users)

    def public_user(self, uid: str) -> dict:
        u = self.user(uid) or {}
        exp = int(u.get("cred_exp") or 0)
        return {"id": uid, "name": u.get("name", ""), "email": u.get("email", ""), "role": u.get("role", "user"),
                "access": u.get("cred_kind") or None, "access_expires": exp or None,
                "access_renew": bool(exp and exp - time.time() < REFRESH_BEFORE_S)}

    def credential(self, uid: str) -> str:
        """OpenWebUI-Zugang des Nutzers (entschlüsselt) oder leer, wenn keiner oder abgelaufen."""
        u = self.user(uid) or {}
        exp = int(u.get("cred_exp") or 0)
        if exp and exp < time.time():
            return ""
        return self.unseal(u.get("cred", "")) if u.get("cred") else ""

    # ------------------------------------------------------------ Anmeldung
    async def login(self, client: httpx.AsyncClient, email: str, password: str, ip: str) -> tuple[int, dict]:
        email = email.strip().lower()[:200]
        if not email or not password or len(password) > 1024:
            return 400, {"detail": "E-Mail und Passwort eingeben."}
        if self.login_limit.blocked("e:" + email) or self.login_limit.blocked("ip:" + ip):
            return 429, {"detail": "Zu viele Fehlversuche. Bitte in 15 Minuten noch einmal."}
        try:
            r = await client.post(f"{self.owui_url}/api/v1/auths/signin", json={"email": email, "password": password},
                                  timeout=httpx.Timeout(20, connect=5))
        except httpx.HTTPError:
            return 502, {"detail": "OpenWebUI ist nicht erreichbar."}
        if r.status_code != 200:
            self.login_limit.fail("e:" + email)
            self.login_limit.fail("ip:" + ip)
            self.audit("login-failed", email=email, ip=ip)
            return 401, {"detail": "Anmeldung fehlgeschlagen. E-Mail oder Passwort stimmen nicht."}
        try:
            d = r.json()
        except ValueError:
            return 502, {"detail": "Unerwartete Antwort von OpenWebUI."}
        uid, role, token = str(d.get("id") or ""), d.get("role"), d.get("token") or ""
        if not uid or not token:
            return 502, {"detail": "Unerwartete Antwort von OpenWebUI."}
        if role not in ("admin", "user"):
            self.audit("login-refused", user=uid, role=str(role))
            return 403, {"detail": "Dein OpenWebUI-Konto ist noch nicht freigeschaltet."}
        self.login_limit.reset("e:" + email)
        self.login_limit.reset("ip:" + ip)
        self._save_user(uid, {"name": str(d.get("name") or "")[:80], "email": email, "role": role,
                              "last_login": int(time.time())})
        sid = secrets.token_urlsafe(32)
        sessions = self._sessions()
        sessions[_hash(sid)] = {"user": uid, "exp": int(time.time()) + SESSION_TTL_S, "jwt": self.seal(token)}
        _write(self.sessions_file, sessions)
        self.audit("login", user=uid, ip=ip)
        return 200, {"session": sid, "user": self.public_user(uid)}

    def _sessions(self) -> dict:
        s = _read(self.sessions_file, {})
        now = time.time()
        return {k: v for k, v in (s.items() if isinstance(s, dict) else []) if v.get("exp", 0) > now}

    def session(self, sid: str) -> dict | None:
        if not sid or len(sid) > 200:
            return None
        e = self._sessions().get(_hash(sid))
        if not e or not self.user(e.get("user", "")):
            return None
        return e

    def session_jwt(self, sid: str) -> str:
        e = self._sessions().get(_hash(sid)) or {}
        return self.unseal(e.get("jwt", "")) if e.get("jwt") else ""

    def logout(self, sid: str) -> None:
        s = self._sessions()
        if s.pop(_hash(sid), None) is not None:
            _write(self.sessions_file, s)

    # ------------------------------------------------------------ Zugang zu OpenWebUI für die Geräte
    async def set_access(self, client: httpx.AsyncClient, uid: str, sid: str, mode: str, api_key: str = "") -> tuple[int, dict]:
        """mode: 'create' (neuen API-Schlüssel erzeugen, ersetzt den alten), 'paste' (eigenen Schlüssel eintragen),
        'token' (Anmelde-Token dieser Sitzung, läuft ab)."""
        e = self._sessions().get(_hash(sid)) or {}
        jwt = self.unseal(e.get("jwt", ""))
        if mode == "create":
            if not jwt:
                return 401, {"detail": "Bitte neu anmelden."}
            try:
                r = await client.post(f"{self.owui_url}/api/v1/auths/api_key", headers={"Authorization": f"Bearer {jwt}"},
                                      timeout=15)
            except httpx.HTTPError:
                return 502, {"detail": "OpenWebUI ist nicht erreichbar."}
            if r.status_code in (401, 403):
                return 403, {"detail": "API-Schlüssel sind in OpenWebUI für dein Konto nicht erlaubt. "
                                       "Nimm stattdessen den Anmelde-Zugang oder bitte den Admin, sie freizugeben."}
            key = (r.json() if r.headers.get("content-type", "").startswith("application/json") else {}).get("api_key", "")
            if r.status_code != 200 or not key:
                return 502, {"detail": "OpenWebUI hat keinen Schlüssel erzeugt."}
            self._save_user(uid, {"cred": self.seal(key), "cred_kind": "api_key", "cred_exp": 0})
        elif mode == "paste":
            key = api_key.strip()
            if not re.fullmatch(r"sk-[A-Za-z0-9_-]{8,200}", key):
                return 400, {"detail": "Das sieht nicht wie ein OpenWebUI-API-Schlüssel aus (sk-…)."}
            try:
                r = await client.get(f"{self.owui_url}/api/v1/auths/", headers={"Authorization": f"Bearer {key}"}, timeout=15)
            except httpx.HTTPError:
                return 502, {"detail": "OpenWebUI ist nicht erreichbar."}
            if r.status_code != 200 or str((r.json() or {}).get("id")) != uid:
                return 400, {"detail": "Der Schlüssel gehört nicht zu deinem Konto oder ist ungültig."}
            self._save_user(uid, {"cred": self.seal(key), "cred_kind": "api_key", "cred_exp": 0})
        elif mode == "token":
            if not jwt:
                return 401, {"detail": "Bitte neu anmelden."}
            self._save_user(uid, {"cred": self.seal(jwt), "cred_kind": "token", "cred_exp": _jwt_exp(jwt)})
        else:
            return 400, {"detail": "Unbekannte Art"}
        self.audit("access-set", user=uid, kind=mode)
        return 200, {"user": self.public_user(uid)}

    def refresh_token_access(self, uid: str, sid: str) -> None:
        """Nach neuer Anmeldung: läuft der Zugang über das Anmelde-Token, das neue Token übernehmen."""
        u = self.user(uid) or {}
        if u.get("cred_kind") != "token":
            return
        e = self._sessions().get(_hash(sid)) or {}
        jwt = self.unseal(e.get("jwt", ""))
        if jwt:
            self._save_user(uid, {"cred": self.seal(jwt), "cred_exp": _jwt_exp(jwt)})

    def drop_access(self, uid: str) -> None:
        self._save_user(uid, {"cred": "", "cred_kind": None, "cred_exp": 0})
        self.audit("access-removed", user=uid)

    # ------------------------------------------------------------ Kopplung per Code (Gerät zeigt, Nutzer bestätigt)
    def pair_start(self, name: str, ip: str) -> dict:
        now = time.time()
        self.pending = {k: v for k, v in self.pending.items() if v["exp"] > now}
        if sum(1 for v in self.pending.values() if v["ip"] == ip) >= 5:
            raise PermissionError("Zu viele offene Kopplungen")
        device_code = secrets.token_urlsafe(32)
        user_code = "".join(secrets.choice(CODE_ALPHABET) for _ in range(8))
        self.pending[_hash(device_code)] = {"user_code": user_code, "name": name[:60] or "OWUI Ink", "ip": ip,
                                            "exp": now + PAIR_TTL_S, "approved": None, "last_poll": 0.0}
        return {"device_code": device_code, "user_code": user_code[:4] + "-" + user_code[4:],
                "expires_in": PAIR_TTL_S, "interval": PAIR_POLL_MIN_S + 1}

    def pair_find(self, user_code: str) -> tuple[str, dict] | None:
        code = re.sub(r"[^A-Z0-9]", "", user_code.upper())
        now = time.time()
        for k, v in self.pending.items():
            if v["exp"] > now and v["approved"] is None and hmac.compare_digest(v["user_code"], code):
                return k, v
        return None

    def pair_approve(self, sid: str, uid: str, user_code: str, name: str) -> tuple[int, dict]:
        key = "s:" + _hash(sid)
        if self.approve_limit.blocked(key):
            return 429, {"detail": "Zu viele falsche Codes. Bitte in 15 Minuten noch einmal."}
        hit = self.pair_find(user_code)
        if not hit:
            self.approve_limit.fail(key)
            return 404, {"detail": "Code unbekannt oder abgelaufen. Am Gerät steht ein neuer, wenn du neu startest."}
        k, v = hit
        v["approved"] = {"user": uid, "name": (name.strip()[:60] or v["name"])}
        return 200, {"name": v["approved"]["name"]}

    def pair_poll(self, device_code: str) -> tuple[str, dict | None]:
        """'pending' | 'slow' | 'expired' | 'approved' (mit Nutzer und Name)."""
        k = _hash(device_code)
        v = self.pending.get(k)
        now = time.time()
        if not v or v["exp"] < now:
            self.pending.pop(k, None)
            return "expired", None
        if now - v["last_poll"] < PAIR_POLL_MIN_S:
            return "slow", None
        v["last_poll"] = now
        if v["approved"] is None:
            return "pending", None
        self.pending.pop(k, None)   # nur einmal abholbar
        return "approved", v["approved"]
