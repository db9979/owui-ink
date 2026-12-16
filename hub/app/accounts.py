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
SESSION_SEEN_EVERY_S = 300    # „zuletzt aktiv“ höchstens so oft speichern
LOGIN_WINDOW_S = 15 * 60
LOGIN_MAX_FAILS = 5            # je E-Mail im Zeitfenster (die Adresse sperrt ipblock.py)
PAIR_TTL_S = 10 * 60
PAIR_POLL_MIN_S = 2            # Gerät fragt höchstens so oft nach
APPROVE_MAX_FAILS = 10         # falsche Codes je Sitzung im Zeitfenster
CODE_ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"   # ohne 0/O, 1/I
REFRESH_BEFORE_S = 5 * 86400   # Anmelde-Token: so lange vor Ablauf um neue Anmeldung bitten
AUDIT_MAX_BYTES = 5 * 1024 * 1024   # audit.log rotiert nach audit.log.1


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


def _short_ua(ua: str) -> str:
    """Grob: Browser und System, ohne Versionsnummern (genug zum Wiedererkennen)."""
    ua = ua or ""
    browser = next((n for k, n in (("Edg/", "Edge"), ("Firefox/", "Firefox"), ("Chrome/", "Chrome"),
                                   ("Safari/", "Safari")) if k in ua), "")
    system = next((n for k, n in (("iPhone", "iPhone"), ("iPad", "iPad"), ("Android", "Android"),
                                  ("Windows", "Windows"), ("Mac OS", "macOS"), ("Linux", "Linux")) if k in ua), "")
    return " · ".join(x for x in (browser, system) if x) or ua[:40]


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
        self.mfa_pending: dict[str, dict] = {}   # zweiter Schritt der Anmeldung (nur im Speicher)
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
        try:
            if self.audit_file.stat().st_size > AUDIT_MAX_BYTES:   # rotieren: eine alte Datei bleibt
                self.audit_file.replace(self.audit_file.with_name("audit.log.1"))
        except OSError:
            pass
        with open(self.audit_file, "a") as f:
            f.write(line + "\n")

    def read_audit(self, limit: int = 100, q: str = "") -> list[dict]:
        """Neueste Einträge zuerst (aktuelle und rotierte Datei), höchstens 500; q filtert im Rohtext."""
        limit = max(1, min(int(limit), 500))
        q = q.strip().lower()
        out: list[dict] = []
        for f in (self.audit_file, self.audit_file.with_name("audit.log.1")):
            try:
                lines = f.read_text(errors="replace").splitlines()
            except OSError:
                continue
            for line in reversed(lines):
                if q and q not in line.lower():
                    continue
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if isinstance(e, dict):
                    out.append(e)
                    if len(out) >= limit:
                        return out
        return out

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
                "access_renew": bool(exp and exp - time.time() < REFRESH_BEFORE_S),
                "access_bad": bool(u.get("cred_kind") and (u.get("cred_bad") or exp and exp < time.time())),
                "access_bad_why": u.get("cred_bad_why") or ("abgelaufen" if exp and exp < time.time() else "")}

    def list_users(self) -> list[dict]:
        """Für Admins: alle Konten, die sich schon einmal im Hub angemeldet haben (ohne Geheimnisse)."""
        sess: dict[str, int] = {}
        for v in self._sessions().values():
            sess[v.get("user", "")] = sess.get(v.get("user", ""), 0) + 1
        out = [{**self.public_user(uid), "last_login": int(u.get("last_login") or 0), "sessions": sess.get(uid, 0)}
               for uid, u in self.users().items()]
        return sorted(out, key=lambda x: (x["name"] or x["email"]).lower())

    def mark_access_bad(self, uid: str, why: str) -> bool:
        """OpenWebUI hat den hinterlegten Zugang abgelehnt. True, wenn das neu ist (dann einmal melden)."""
        u = self.user(uid) or {}
        if not u.get("cred_kind") or u.get("cred_bad"):
            return False
        self._save_user(uid, {"cred_bad": int(time.time()), "cred_bad_why": why[:120]})
        self.audit("access-invalid", user=uid, why=why[:120])
        return True

    def credential(self, uid: str) -> str:
        """OpenWebUI-Zugang des Nutzers (entschlüsselt) oder leer, wenn keiner oder abgelaufen."""
        u = self.user(uid) or {}
        exp = int(u.get("cred_exp") or 0)
        if exp and exp < time.time():
            return ""
        return self.unseal(u.get("cred", "")) if u.get("cred") else ""

    # ------------------------------------------------------------ Anmeldung
    async def login(self, client: httpx.AsyncClient, email: str, password: str, ip: str) -> tuple[int, dict]:
        """Schritt 1: E-Mail und Passwort. Verlangt OpenWebUI MFA, kommt {"mfa": "verify", "mfa_id": …} zurück."""
        email = email.strip().lower()[:200]
        if not email or not password or len(password) > 1024:
            return 400, {"detail": "E-Mail und Passwort eingeben."}
        if self.login_limit.blocked("e:" + email):
            return 429, {"detail": "Zu viele Fehlversuche. Bitte in 15 Minuten noch einmal."}
        try:
            r = await client.post(f"{self.owui_url}/api/v1/auths/signin", json={"email": email, "password": password},
                                  timeout=httpx.Timeout(20, connect=5))
        except httpx.HTTPError:
            return 502, {"detail": "OpenWebUI ist nicht erreichbar."}
        if r.status_code == 429:
            return 429, {"detail": "OpenWebUI lässt gerade keine Anmeldung zu (zu viele Versuche). Bitte später noch einmal."}
        if r.status_code != 200:
            self.login_limit.fail("e:" + email)
            self.audit("login-failed", email=email, ip=ip)
            return 401, {"detail": "Anmeldung fehlgeschlagen. E-Mail oder Passwort stimmen nicht."}
        try:
            d = r.json()
        except ValueError:
            return 502, {"detail": "Unerwartete Antwort von OpenWebUI."}
        step = d.get("next_step") if isinstance(d, dict) else None
        if step:
            return self._mfa_step(step, d, email, ip)
        return self._finish(d, email, ip)

    def _mfa_step(self, step: str, d: dict, email: str, ip: str) -> tuple[int, dict]:
        """OpenWebUI verlangt einen zweiten Faktor (OpenWebUI-MFA, TOTP)."""
        if step == "pending":
            return 403, {"detail": "Dein OpenWebUI-Konto ist noch nicht freigeschaltet."}
        if step == "enroll":
            return 403, {"detail": "OpenWebUI verlangt für dein Konto eine Zwei-Faktor-Anmeldung, die noch nicht "
                                   "eingerichtet ist. Bitte zuerst in OpenWebUI anmelden und die Authenticator-App einrichten."}
        if step == "recover":
            return 403, {"detail": "Deine Zwei-Faktor-Anmeldung wurde zurückgesetzt. Bitte zuerst in OpenWebUI anmelden "
                                   "und sie neu einrichten."}
        token = str(d.get("challenge_token") or "")
        if step != "verify" or not token:
            return 502, {"detail": "Unerwartete Antwort von OpenWebUI."}
        now = time.time()
        self.mfa_pending = {k: v for k, v in self.mfa_pending.items() if v["exp"] > now}
        mid = secrets.token_urlsafe(24)   # die Challenge von OpenWebUI bleibt im Hub
        ttl = min(int(d.get("expires_in") or 300), 600)
        self.mfa_pending[_hash(mid)] = {"challenge": token, "email": email, "ip": ip, "exp": now + ttl, "tries": 0}
        return 200, {"mfa": "verify", "mfa_id": mid, "expires_in": ttl}

    async def login_mfa(self, client: httpx.AsyncClient, mid: str, code: str, recovery: bool, ip: str) -> tuple[int, dict]:
        """Schritt 2: Code aus der Authenticator-App (oder ein Wiederherstellungscode)."""
        e = self.mfa_pending.get(_hash(mid or ""))
        if not e or e["exp"] < time.time():
            self.mfa_pending.pop(_hash(mid or ""), None)
            return 410, {"detail": "Die Anmeldung ist abgelaufen. Bitte noch einmal mit E-Mail und Passwort beginnen."}
        code = re.sub(r"\s+", "", code or "")
        if not code or len(code) > 64:
            return 400, {"detail": "Code eingeben."}
        if self.login_limit.blocked("e:" + e["email"]):
            return 429, {"detail": "Zu viele Fehlversuche. Bitte in 15 Minuten noch einmal."}
        try:
            r = await client.post(f"{self.owui_url}/api/v1/auths/mfa/verify",
                                  json={"challenge_token": e["challenge"], "code": code, "recovery": bool(recovery)},
                                  timeout=httpx.Timeout(20, connect=5))
        except httpx.HTTPError:
            return 502, {"detail": "OpenWebUI ist nicht erreichbar."}
        if r.status_code == 429:
            return 429, {"detail": "OpenWebUI lässt gerade keine Anmeldung zu (zu viele Versuche). Bitte später noch einmal."}
        if r.status_code != 200:
            e["tries"] += 1
            self.login_limit.fail("e:" + e["email"])
            self.audit("mfa-failed", email=e["email"], ip=ip)
            if e["tries"] >= 3 or r.status_code == 401 and "expired" in r.text.lower():
                self.mfa_pending.pop(_hash(mid), None)
                return 401, {"detail": "Code falsch. Bitte noch einmal mit E-Mail und Passwort beginnen.", "restart": True}
            return 401, {"detail": "Code falsch oder abgelaufen. Bitte den aktuellen Code eingeben."}
        self.mfa_pending.pop(_hash(mid), None)
        try:
            d = r.json()
        except ValueError:
            return 502, {"detail": "Unerwartete Antwort von OpenWebUI."}
        return self._finish(d, e["email"], ip, mfa=True)

    def _finish(self, d: dict, email: str, ip: str, mfa: bool = False) -> tuple[int, dict]:
        uid, role, token = str(d.get("id") or ""), d.get("role"), d.get("token") or ""
        if not uid or not token:
            return 502, {"detail": "Unerwartete Antwort von OpenWebUI."}
        if role not in ("admin", "user"):
            self.audit("login-refused", user=uid, role=str(role))
            return 403, {"detail": "Dein OpenWebUI-Konto ist noch nicht freigeschaltet."}
        self.login_limit.reset("e:" + email)
        self._save_user(uid, {"name": str(d.get("name") or "")[:80], "email": email, "role": role,
                              "last_login": int(time.time())})
        sid = secrets.token_urlsafe(32)
        sessions = self._sessions()
        now = int(time.time())
        sessions[_hash(sid)] = {"user": uid, "exp": now + SESSION_TTL_S, "jwt": self.seal(token),
                                "created": now, "seen": now, "ip": ip[:64], "ua": ""}
        _write(self.sessions_file, sessions)
        self.audit("login", user=uid, ip=ip, mfa=mfa)
        return 200, {"session": sid, "user": self.public_user(uid)}

    def _sessions(self) -> dict:
        s = _read(self.sessions_file, {})
        now = time.time()
        return {k: v for k, v in (s.items() if isinstance(s, dict) else []) if v.get("exp", 0) > now}

    def session(self, sid: str) -> dict | None:
        if not sid or len(sid) > 200:
            return None
        sessions = self._sessions()
        e = sessions.get(_hash(sid))
        if not e or not self.user(e.get("user", "")):
            return None
        now = int(time.time())
        if now - int(e.get("seen") or 0) > SESSION_SEEN_EVERY_S:   # „zuletzt aktiv“, ohne bei jeder Anfrage zu schreiben
            e["seen"] = now
            _write(self.sessions_file, sessions)
        return e

    def tag_session(self, sid: str, ua: str) -> None:
        """Gerät/Browser der Sitzung zum Wiedererkennen (Konto → Angemeldet)."""
        s = self._sessions()
        e = s.get(_hash(sid))
        if e is not None:
            e["ua"] = _short_ua(ua)
            _write(self.sessions_file, s)

    def list_sessions(self, uid: str, current_sid: str) -> list[dict]:
        cur = _hash(current_sid)
        out = [{"id": k[:16], "created": int(v.get("created") or 0), "seen": int(v.get("seen") or 0),
                "ip": v.get("ip", ""), "ua": v.get("ua", ""), "current": k == cur}
               for k, v in self._sessions().items() if v.get("user") == uid]
        return sorted(out, key=lambda x: (not x["current"], -x["seen"]))

    def end_sessions(self, uid: str, current_sid: str, which: str) -> int:
        """which: Kennung einer Sitzung (erste 16 Zeichen) oder 'others' = alle außer dieser."""
        cur = _hash(current_sid)
        s = self._sessions()
        drop = [k for k, v in s.items() if v.get("user") == uid and k != cur and (which == "others" or k[:16] == which)]
        for k in drop:
            s.pop(k)
        if drop:
            _write(self.sessions_file, s)
            self.audit("sessions-ended", user=uid, count=len(drop))
        return len(drop)

    def end_all_sessions(self, uid: str, by: str) -> int:
        """Admin: alle Anmeldungen einer Person beenden (z. B. verlorenes Telefon)."""
        s = self._sessions()
        drop = [k for k, v in s.items() if v.get("user") == uid]
        for k in drop:
            s.pop(k)
        if drop:
            _write(self.sessions_file, s)
        self.audit("sessions-ended", user=uid, count=len(drop), by=by)
        return len(drop)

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
            key = re.sub(r"\s+", "", api_key or "")
            if not re.fullmatch(r"sk-[A-Za-z0-9_-]{20,200}", key):
                return 400, {"detail": "Das sieht nicht wie ein OpenWebUI-API-Schlüssel aus (sk-…)."}
            if not jwt:
                return 401, {"detail": "Bitte neu anmelden."}
            try:
                # Wem gehört der Schlüssel? /api/v1/auths/ nimmt keine API-Schlüssel mehr an (nur Sitzungen).
                # OpenWebUI kennt je Konto genau einen Schlüssel und zeigt davon einen Hinweis (sk-…abcd).
                h = await client.get(f"{self.owui_url}/api/v1/auths/api_key",
                                     headers={"Authorization": f"Bearer {jwt}"}, timeout=15)
                if h.status_code == 401:
                    return 401, {"detail": "Bitte neu anmelden."}
                if h.status_code == 403:
                    return 403, {"detail": "API-Schlüssel sind in OpenWebUI für dein Konto nicht erlaubt. "
                                           "Nimm stattdessen „Anmeldung nutzen“ oder bitte den Admin, sie freizugeben."}
                hint = str(((h.json() if h.status_code == 200 else {}) or {}).get("api_key") or "")
                if not hint:
                    return 400, {"detail": "Für dein Konto ist in OpenWebUI kein API-Schlüssel angelegt. "
                                           "Hier „Schlüssel anlegen“ wählen oder ihn in OpenWebUI erzeugen."}
                if not hmac.compare_digest(hint.encode(), f"{key[:3]}…{key[-4:]}".encode()):
                    return 400, {"detail": "Das ist nicht der aktuelle API-Schlüssel deines Kontos. In OpenWebUI unter "
                                           "Einstellungen → Konto nachsehen oder hier „Schlüssel anlegen“ wählen."}
                m = await client.get(f"{self.owui_url}/api/models", headers={"Authorization": f"Bearer {key}"}, timeout=15)
            except (httpx.HTTPError, ValueError):
                return 502, {"detail": "OpenWebUI ist nicht erreichbar."}
            if m.status_code in (401, 403):
                return 400, {"detail": "OpenWebUI nimmt den Schlüssel nicht an (API-Schlüssel ausgeschaltet oder "
                                       "auf bestimmte Endpunkte beschränkt)."}
            if m.status_code != 200:
                return 502, {"detail": f"OpenWebUI hat den Schlüssel nicht bestätigt ({m.status_code})."}
            self._save_user(uid, {"cred": self.seal(key), "cred_kind": "api_key", "cred_exp": 0})
        elif mode == "token":
            if not jwt:
                return 401, {"detail": "Bitte neu anmelden."}
            self._save_user(uid, {"cred": self.seal(jwt), "cred_kind": "token", "cred_exp": _jwt_exp(jwt)})
        else:
            return 400, {"detail": "Unbekannte Art"}
        self._save_user(uid, {"cred_bad": 0, "cred_bad_why": ""})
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
            self._save_user(uid, {"cred": self.seal(jwt), "cred_exp": _jwt_exp(jwt), "cred_bad": 0, "cred_bad_why": ""})

    def drop_access(self, uid: str, by: str = "") -> None:
        self._save_user(uid, {"cred": "", "cred_kind": None, "cred_exp": 0, "cred_bad": 0, "cred_bad_why": ""})
        self.audit("access-removed", user=uid, **({"by": by} if by else {}))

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
