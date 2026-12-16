"""Konten: Anmeldung mit dem OpenWebUI-Konto, Zugang je Nutzer, Kopplung per Code, Trennung der Geräte."""
import base64
import json
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import httpx  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

from app import accounts as acc_mod  # noqa: E402
from app import main  # noqa: E402
from app.ipblock import IpBlock  # noqa: E402

H = {"X-OWUI-Ink": "1"}


def fake_jwt(uid: str, days: int = 28) -> str:
    enc = lambda d: base64.urlsafe_b64encode(json.dumps(d).encode()).decode().rstrip("=")  # noqa: E731
    return enc({"alg": "HS256"}) + "." + enc({"id": uid, "exp": int(time.time()) + days * 86400}) + ".sig"


USERS = {"alice@x.de": ("a-pass", "u-alice", "user", "Alice"),
         "bob@x.de": ("b-pass", "u-bob", "user", "Bob"),
         "carol@x.de": ("c-pass", "u-carol", "pending", "Carol"),
         "admin@x.de": ("ad-pass", "u-admin", "admin", "Admin"),
         "dora@x.de": ("d-pass", "u-dora", "user", "Dora"),      # mit MFA
         "eve@x.de": ("e-pass", "u-eve", "user", "Eve")}         # MFA verlangt, aber nicht eingerichtet
MFA_CODES = {"u-dora": "654321"}
# je Konto genau ein API-Schlüssel (wie OpenWebUI); Bob hat seinen selbst angelegt, darf aber keinen neuen erzeugen
KEY_OF = {"u-alice": "sk-" + "a1" * 16, "u-bob": "sk-" + "b2" * 16, "u-admin": "sk-" + "c3" * 16}
KEYS = {v: k for k, v in KEY_OF.items()}
seen = []


def owui(request: httpx.Request) -> httpx.Response:
    auth = request.headers.get("authorization", "")
    path = request.url.path
    if path == "/api/v1/auths/signin":
        d = json.loads(request.content)
        u = USERS.get(d.get("email"))
        if not u or u[0] != d.get("password"):
            return httpx.Response(400, json={"detail": "falsch"})
        if u[1] == "u-dora":
            return httpx.Response(200, json={"next_step": "verify", "challenge_token": "u-dora." + "x" * 30,
                                             "expires_in": 300})
        if u[1] == "u-eve":
            return httpx.Response(200, json={"next_step": "enroll", "challenge_token": "u-eve." + "x" * 30,
                                             "expires_in": 300})
        return httpx.Response(200, json={"id": u[1], "role": u[2], "name": u[3], "email": d["email"],
                                         "token": fake_jwt(u[1])})
    if path == "/api/v1/auths/mfa/verify":
        d = json.loads(request.content)
        uid = d["challenge_token"].split(".")[0]
        if d.get("code") != MFA_CODES.get(uid):
            return httpx.Response(400, json={"detail": "Invalid authentication code."})
        return httpx.Response(200, json={"id": uid, "role": "user", "name": "Dora", "email": "dora@x.de",
                                         "token": fake_jwt(uid), "token_type": "Bearer"})
    if path == "/api/v1/auths/api_key" and request.method == "POST":
        uid = json.loads(base64.urlsafe_b64decode(auth.split(".")[1] + "==")).get("id")
        if uid == "u-bob":
            return httpx.Response(403, json={"detail": "API keys disabled"})
        return httpx.Response(200, json={"api_key": KEY_OF[uid]})
    if path == "/api/v1/auths/api_key" and request.method == "GET":   # nur der Hinweis, nie der Schlüssel
        if auth.startswith("Bearer sk-"):
            return httpx.Response(403)
        uid = json.loads(base64.urlsafe_b64decode(auth.split(".")[1] + "==")).get("id")
        k = KEY_OF.get(uid)
        return httpx.Response(200, json={"api_key": f"{k[:3]}…{k[-4:]}" if k else None})
    if path == "/api/v1/auths/":   # wie OpenWebUI: nur Sitzungen, keine API-Schlüssel
        if auth.startswith("Bearer sk-") or not auth:
            return httpx.Response(403, json={"detail": "A human session is required."})
        uid = json.loads(base64.urlsafe_b64decode(auth.split(".")[1] + "==")).get("id")
        return httpx.Response(200, json={"id": uid})
    if path == "/api/v1/notifications/inbox":
        uid = KEYS.get(auth[7:])
        if not uid:
            return httpx.Response(401)
        name = uid.split("-")[1].capitalize()
        return httpx.Response(200, json={"items": [{
            "id": "n-" + uid, "event_type": "system.announcement", "created_at": str(time.time_ns()), "read_at": None,
            "title": "", "preview": "Nur für " + name, "actor": None, "data": {}, "resource_type": None,
            "object_type": None}]})
    if path.startswith("/api/v1/notifications/inbox/") and request.method == "PATCH":
        seen.append(("read", path, auth))
        return httpx.Response(200, json={})
    if path == "/api/models":
        if auth.startswith("Bearer sk-") and auth[7:] not in KEYS:
            return httpx.Response(401, headers={"content-type": "application/json"},
                                  stream=httpx.ByteStream(b'{"detail": "Not authenticated"}'))
        seen.append(auth)
        body = json.dumps({"data": []}).encode()   # wie ein echter Server: als Strom (der Hub reicht ihn durch)
        return httpx.Response(200, headers={"content-type": "application/json"}, stream=httpx.ByteStream(body))
    return httpx.Response(404)


class AccountsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.saved = (main.accounts, main.HUB_PASSWORD, main.OWUI_URL, main._owui_client, main.DEVICES_FILE)
        main.OWUI_URL = "http://owui.test"
        main.HUB_PASSWORD = ""
        main.accounts = acc_mod.Accounts(self.tmp, "http://owui.test")
        self.saved_block = main.ipblock
        main.ipblock = IpBlock(self.tmp)
        main._inbox_state["users"].clear()
        client = httpx.AsyncClient(transport=httpx.MockTransport(owui))
        main._owui_client = lambda: client
        main.DEVICES_FILE = self.tmp / "settings" / "devices.json"
        main._devices_cache["mtime"] = None
        acc_mod.PAIR_POLL_MIN_S = 0
        seen.clear()
        self.c = TestClient(main.app)

    def tearDown(self):
        main.accounts, main.HUB_PASSWORD, main.OWUI_URL, main._owui_client, main.DEVICES_FILE = self.saved
        main._devices_cache["mtime"] = None
        acc_mod.PAIR_POLL_MIN_S = 2
        main.ipblock = self.saved_block

    def login(self, email):
        c = TestClient(main.app)
        r = c.post("/api/auth/login", headers=H, json={"email": email, "password": USERS[email][0]})
        self.assertEqual(r.status_code, 200, r.text)
        return c

    def pair(self, user_client, name="Küche"):
        dev = TestClient(main.app)
        s = dev.post("/api/device/pair/start", headers=H, json={"name": "OWUI Ink 4F2A"}).json()
        self.assertRegex(s["user_code"], r"^[A-Z2-9]{4}-[A-Z2-9]{4}$")
        self.assertEqual(dev.post("/api/device/pair/poll", headers=H, json={"device_code": s["device_code"]}).json()["status"], "pending")
        r = user_client.post("/api/pair/approve", headers=H, json={"code": s["user_code"].lower(), "name": name})
        self.assertEqual(r.status_code, 200, r.text)
        p = dev.post("/api/device/pair/poll", headers=H, json={"device_code": s["device_code"]})
        self.assertEqual(p.json()["status"], "approved")
        again = dev.post("/api/device/pair/poll", headers=H, json={"device_code": s["device_code"]})
        self.assertEqual(again.status_code, 410)   # nur einmal abholbar
        tok = p.json()["hub_token"]
        self.assertFalse(tok.startswith("sk-"))    # das Gerät bekommt nie den OpenWebUI-Zugang
        dev_id = next(d["id"] for d in user_client.get("/api/me").json()["devices"] if d["name"] == name)
        return tok, dev_id

    def test_requires_login(self):
        self.assertEqual(self.c.get("/api/devices").status_code, 401)
        self.assertEqual(self.c.get("/api/me").status_code, 401)
        self.assertEqual(self.c.get("/api/device/owui/api/models", headers=H).status_code, 401)
        self.assertEqual(self.c.get("/health").status_code, 200)

    def test_login_failures_and_pending(self):
        r = self.c.post("/api/auth/login", headers=H, json={"email": "carol@x.de", "password": "c-pass"})
        self.assertEqual(r.status_code, 403)   # in OpenWebUI noch nicht freigeschaltet
        r = self.c.post("/api/auth/login", json={"email": "bob@x.de", "password": "b-pass"})
        self.assertEqual(r.status_code, 403)   # ohne Header (Cross-Site) keine Anmeldung
        r = self.c.post("/api/auth/login", headers=H, json={"email": "alice@x.de", "password": "nein"})
        self.assertEqual(r.status_code, 401)
        self.assertNotIn("set-cookie", r.headers)
        for _ in range(5):
            self.c.post("/api/auth/login", headers=H, json={"email": "alice@x.de", "password": "nein"})
        r = self.c.post("/api/auth/login", headers=H, json={"email": "alice@x.de", "password": "a-pass"})
        self.assertEqual(r.status_code, 429)   # gesperrt, auch mit richtigem Passwort
        r = self.c.post("/api/auth/login", headers=H, json={"email": "bob@x.de", "password": "b-pass"})
        self.assertEqual(r.status_code, 429)   # dieselbe Adresse probiert durch: auch andere Konten warten

    def test_cookie_and_storage(self):
        c = TestClient(main.app)
        r = c.post("/api/auth/login", headers=H, json={"email": "alice@x.de", "password": "a-pass"})
        ck = r.headers["set-cookie"].lower()
        self.assertIn("httponly", ck)
        self.assertIn("samesite=strict", ck)
        sid = c.cookies.get(acc_mod.SESSION_COOKIE)
        c.post("/api/me/access", headers=H, json={"mode": "create"})
        raw = (self.tmp / "settings" / "users.json").read_text() + (self.tmp / "settings" / "sessions.json").read_text()
        self.assertNotIn(KEY_OF["u-alice"], raw)   # verschlüsselt
        self.assertNotIn("a-pass", raw)           # Passwort nie gespeichert
        self.assertNotIn(sid, raw)                # Sitzung nur als Hash
        self.assertNotIn("a-pass", (self.tmp / "settings" / "audit.log").read_text())
        c.post("/api/auth/logout", headers=H)
        c.cookies.set(acc_mod.SESSION_COOKIE, sid)
        self.assertEqual(c.get("/api/me").status_code, 401)

    def test_roles(self):
        a = self.login("alice@x.de")
        me = a.get("/api/me").json()
        self.assertEqual(me["user"]["name"], "Alice")
        self.assertFalse(me["admin"])
        self.assertEqual(a.get("/api/pair").status_code, 403)
        self.assertEqual(a.post("/api/werkstatt/tasks", headers=H, json={}).status_code, 403)
        self.assertEqual(a.put("/api/device/quick", headers=H, json={"actions": []}).status_code, 403)
        self.assertEqual(a.delete("/api/books/abcdefabcdef", headers=H).status_code, 403)
        self.assertEqual(a.get("/api/books").status_code, 200)
        self.assertEqual(a.get("/api/device/inbox", headers=H).json()["items"], [])   # noch kein Zugang: leer
        ad = self.login("admin@x.de")
        self.assertTrue(ad.get("/api/me").json()["admin"])
        self.assertEqual(ad.get("/api/pair").status_code, 200)

    def test_pairing_and_proxy_uses_users_key(self):
        a = self.login("alice@x.de")
        tok, dev_id = self.pair(a)
        dev = {**H, "Authorization": "Bearer " + tok}
        # noch kein Zugang hinterlegt: das Gerät bekommt 401 mit Hinweis
        r = self.c.get("/api/device/owui/api/models", headers={"Authorization": "Bearer " + tok})
        self.assertEqual(r.status_code, 401)
        self.assertIn("Zugang", r.json()["detail"])
        r = a.post("/api/me/access", headers=H, json={"mode": "create"})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(r.json()["user"]["access"], "api_key")
        # Gerät ohne X-OWUI-Ink (kein Browser) geht über den Hub mit Alices Schlüssel
        r = self.c.get("/api/device/owui/api/models", headers={"Authorization": "Bearer " + tok})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(seen[-1], "Bearer " + KEY_OF["u-alice"])
        # Hub-Seite (Sitzung) ohne Header: abgelehnt (Cross-Site)
        self.assertEqual(a.get("/api/device/owui/api/models").status_code, 403)
        # Bericht des Geräts landet bei Alice, nicht im alten gemeinsamen Bereich
        self.c.post("/api/device/report", headers=dev, json={"version": "0.27.0", "settings": {}, "words": [],
                                                              "status": {"battery": 55}})
        rep = a.get(f"/api/device/report?device={dev_id}").json()
        self.assertEqual(rep["status"]["battery"], 55)
        # Gerät darf keine Verwaltung
        self.assertEqual(self.c.get("/api/me", headers=dev).status_code, 403)
        # Gerät entfernen: Token gilt sofort nicht mehr
        self.assertEqual(a.delete(f"/api/devices/{dev_id}", headers=H).status_code, 200)
        self.assertEqual(self.c.get("/api/device/owui/api/models", headers={"Authorization": "Bearer " + tok}).status_code, 401)

    def test_users_are_separated(self):
        a = self.login("alice@x.de")
        b = self.login("bob@x.de")
        tok, dev_id = self.pair(a)
        ids_b = [d["id"] for d in b.get("/api/devices").json()["devices"]]
        self.assertNotIn(dev_id, ids_b)
        self.assertEqual(b.get(f"/api/device/report?device={dev_id}").status_code, 403)
        self.assertEqual(b.get(f"/api/device/snapshot.png?device={dev_id}").status_code, 403)
        self.assertEqual(b.post(f"/api/device/snapshot/request?device={dev_id}", headers=H).status_code, 403)
        self.assertEqual(b.delete(f"/api/devices/{dev_id}", headers=H).status_code, 403)
        # Foto vom Handy: nur für die eigenen Geräte
        b.post("/api/device/photo", headers={**H, "Content-Type": "image/png"}, content=_png())
        self.assertIsNone(self.c.get("/api/device/photo", headers={"Authorization": "Bearer " + tok}).json()["id"])
        self.assertIsNotNone(b.get("/api/device/photo").json()["id"])

    def test_access_variants(self):
        b = self.login("bob@x.de")
        r = b.post("/api/me/access", headers=H, json={"mode": "create"})
        self.assertEqual(r.status_code, 403)          # in OpenWebUI für Bob abgeschaltet
        r = b.post("/api/me/access", headers=H, json={"mode": "paste", "api_key": KEY_OF["u-alice"]})
        self.assertEqual(r.status_code, 400)          # fremder (gültiger) Schlüssel
        self.assertIn("nicht der aktuelle API-Schlüssel", r.json()["detail"])
        r = b.post("/api/me/access", headers=H, json={"mode": "paste", "api_key": "sk-kurz"})
        self.assertEqual(r.status_code, 400)
        forged = "sk-" + "00" * 14 + KEY_OF["u-bob"][-4:]   # passt zum Hinweis, OpenWebUI lehnt ihn ab
        r = b.post("/api/me/access", headers=H, json={"mode": "paste", "api_key": forged})
        self.assertIn("nimmt den Schlüssel nicht an", r.json()["detail"])
        r = b.post("/api/me/access", headers=H, json={"mode": "paste", "api_key": " " + KEY_OF["u-bob"] + "\n"})
        self.assertEqual(r.status_code, 200, r.text)  # Leerzeichen vom Kopieren stören nicht
        self.assertEqual(b.get("/api/me").json()["user"]["access"], "api_key")
        r = b.post("/api/me/access", headers=H, json={"mode": "token"})
        u = r.json()["user"]
        self.assertEqual(u["access"], "token")
        self.assertGreater(u["access_expires"], time.time() + 20 * 86400)
        self.assertEqual(b.delete("/api/me/access", headers=H).json()["user"]["access"], None)

    def test_pair_code_guessing_limited(self):
        a = self.login("alice@x.de")
        for _ in range(10):
            a.post("/api/pair/approve", headers=H, json={"code": "AAAA-AAAA"})
        r = a.post("/api/pair/approve", headers=H, json={"code": "AAAA-AAAA"})
        self.assertEqual(r.status_code, 429)
        # die Adresse ist nach 5 falschen Codes gesperrt – die eigene Sitzung läuft weiter
        self.assertEqual(self.c.post("/api/device/pair", headers=H, json={"code": "123456"}).status_code, 429)
        self.assertEqual(a.get("/api/me").status_code, 200)
        main.ipblock.unblock("testclient")
        self.assertEqual(self.c.post("/api/device/pair", headers=H, json={"code": "123456"}).status_code, 410)  # alter Weg aus

    def test_inbox_per_user(self):
        a, b = self.login("alice@x.de"), self.login("bob@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        r = a.get("/api/inbox")
        self.assertEqual(r.status_code, 200)   # Mitteilungen gibt es jetzt für alle, nicht nur Admins
        self.assertTrue(r.json()["personal"])
        self.assertIn("kein OpenWebUI-Zugang", b.get("/api/inbox").json()["error"])
        self.assertEqual(b.post("/api/inbox/poll", headers=H).status_code, 409)
        self.assertEqual(b.post("/api/me/access", headers=H, json={"mode": "paste", "api_key": KEY_OF["u-bob"]}).status_code, 200)
        import asyncio
        real = httpx.AsyncClient
        httpx.AsyncClient = lambda *a, **k: real(transport=httpx.MockTransport(owui))
        self.addCleanup(setattr, httpx, "AsyncClient", real)
        asyncio.run(main._inbox_poll())      # Hintergrundrunde: jedes Konto mit seinem eigenen Zugang
        ia = a.get("/api/device/inbox", headers=H).json()["items"]
        ib = b.get("/api/device/inbox", headers=H).json()["items"]
        self.assertEqual([i["text"] for i in ia], ["Nur für Alice"])
        self.assertEqual([i["text"] for i in ib], ["Nur für Bob"])
        # Gerät von Alice sieht Alices Mitteilungen; gelesen wird mit Alices Schlüssel
        token, _dev = self.pair(a)
        dev = {**H, "Authorization": "Bearer " + token}
        d = TestClient(main.app)
        self.assertEqual([i["text"] for i in d.get("/api/device/inbox", headers=dev).json()["items"]], ["Nur für Alice"])
        self.assertEqual(d.post("/api/device/inbox/n:n-u-bob/read", headers=dev).status_code, 404)   # nicht ihre
        self.assertEqual(d.post("/api/device/inbox/n:n-u-alice/read", headers=dev).status_code, 200)
        self.assertIn(("read", "/api/v1/notifications/inbox/n-u-alice", "Bearer " + KEY_OF["u-alice"]), seen)
        self.assertFalse(b.get("/api/device/inbox", headers=H).json()["items"][0]["read"])
        # Einstellungen sind je Person
        a.put("/api/inbox/settings", headers=H, json={"automations": False, "channels": True, "inbox": True})
        self.assertFalse(a.get("/api/inbox").json()["settings"]["automations"])
        self.assertTrue(b.get("/api/inbox").json()["settings"]["automations"])
        self.assertEqual(main._user_inbox("u-alice").me, "u-alice")   # eigene Kanal-Nachrichten erkennt der Hub

    def test_old_pairing_page_with_accounts(self):
        a = self.login("alice@x.de")
        self.pair(a)
        ad = self.login("admin@x.de")
        info = ad.get("/api/pair").json()
        self.assertTrue(info["accounts"])
        self.assertEqual(info["devices"], [])   # Alices Gerät gehört ihr, nicht der Verwaltung
        r = ad.post("/api/pair/code", headers=H, json={"url_primary": "http://192.168.1.10:3000"})
        self.assertEqual(r.status_code, 409)
        self.assertIn("Konto", r.json()["detail"])
        dev_id = a.get("/api/me").json()["devices"][0]["id"]
        self.assertEqual(ad.delete(f"/api/pair/devices/{dev_id}", headers=H).status_code, 404)

    def test_login_with_mfa(self):
        c = TestClient(main.app)
        r = c.post("/api/auth/login", headers=H, json={"email": "dora@x.de", "password": "d-pass"})
        self.assertEqual(r.status_code, 200)
        step = r.json()
        self.assertEqual(step["mfa"], "verify")
        self.assertNotIn("challenge_token", step)            # die Challenge von OpenWebUI bleibt im Hub
        self.assertNotIn("set-cookie", r.headers)              # noch keine Sitzung
        self.assertEqual(c.get("/api/me").status_code, 401)
        r = c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "000000"})
        self.assertEqual(r.status_code, 401)
        r = c.post("/api/auth/mfa", json={"mfa_id": step["mfa_id"], "code": "654321"})
        self.assertEqual(r.status_code, 403)                   # ohne Header (Cross-Site) nicht
        r = c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "654 321"})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertIn("httponly", r.headers["set-cookie"].lower())
        self.assertEqual(c.get("/api/me").json()["user"]["name"], "Dora")
        # nur einmal verwendbar
        r = c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "654321"})
        self.assertEqual(r.status_code, 410)
        # MFA nicht eingerichtet: klarer Hinweis
        r = c.post("/api/auth/login", headers=H, json={"email": "eve@x.de", "password": "e-pass"})
        self.assertEqual(r.status_code, 403)
        self.assertIn("Authenticator-App einrichten", r.json()["detail"])

    def test_mfa_wrong_codes(self):
        c = TestClient(main.app)
        step = c.post("/api/auth/login", headers=H, json={"email": "dora@x.de", "password": "d-pass"}).json()
        for _ in range(2):
            self.assertEqual(c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "1"}).status_code, 401)
        r = c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "1"})
        self.assertTrue(r.json().get("restart"))               # nach 3 falschen Codes von vorn
        self.assertEqual(c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "654321"}).status_code, 410)
        # Fehlversuche zählen für die IP-Sperre: zwei weitere sperren die Adresse
        step = c.post("/api/auth/login", headers=H, json={"email": "dora@x.de", "password": "d-pass"}).json()
        self.assertEqual(c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "1"}).status_code, 401)
        self.assertEqual(c.post("/api/auth/mfa", headers=H, json={"mfa_id": step["mfa_id"], "code": "1"}).status_code, 429)


def _png() -> bytes:
    import io

    from PIL import Image
    b = io.BytesIO()
    Image.new("RGB", (8, 8), (0, 0, 0)).save(b, "PNG")
    return b.getvalue()


if __name__ == "__main__":
    unittest.main()
