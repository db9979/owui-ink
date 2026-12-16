"""Konten, Teil 2: ältere Geräte übernehmen, ungültiger Zugang, Anmeldungen, Umbenennen, Sperr-Mitteilung, Sicherung."""
import asyncio
import hashlib
import io
import json
import sys
import time
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import httpx  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

import test_accounts as ta  # noqa: E402
from test_accounts import H, KEY_OF, KEYS, main  # noqa: E402


class AccountsMoreTest(ta.AccountsTest):
    def setUp(self):
        super().setUp()
        self.saved_data = (main.DATA_DIR, main.DEVICE_SETTINGS_FILE, main.DEVICE_REPORT_FILE)
        main.DATA_DIR = self.tmp
        main.DEVICE_SETTINGS_FILE = self.tmp / "settings" / "device.json"
        main.DEVICE_REPORT_FILE = self.tmp / "settings" / "report.json"
        self.saved_keys = dict(KEYS)
        real = httpx.AsyncClient
        httpx.AsyncClient = lambda *a, **k: real(transport=httpx.MockTransport(ta.owui))
        self.addCleanup(setattr, httpx, "AsyncClient", real)

    def tearDown(self):
        main.DATA_DIR, main.DEVICE_SETTINGS_FILE, main.DEVICE_REPORT_FILE = self.saved_data
        KEYS.clear()
        KEYS.update(self.saved_keys)
        super().tearDown()

    def legacy_device(self, name="Altes Gerät") -> tuple[str, str]:
        tok = "legacy-token-" + hashlib.sha256(name.encode()).hexdigest()[:12]
        devs = json.loads(main.DEVICES_FILE.read_text()) if main.DEVICES_FILE.exists() else []
        dev_id = "%012x" % (len(devs) + 0xabc)
        devs.append({"id": dev_id, "name": name, "created": 1,
                     "token_sha256": hashlib.sha256(tok.encode()).hexdigest()})
        main.DEVICES_FILE.parent.mkdir(parents=True, exist_ok=True)
        main.DEVICES_FILE.write_text(json.dumps(devs))
        main._devices_cache["mtime"] = None
        return tok, dev_id

    # ------------------------------------------------------------------ 1. ältere Geräte übernehmen
    def test_adopt_legacy_device(self):
        tok, dev_id = self.legacy_device()
        dev = {**H, "Authorization": "Bearer " + tok}
        a, adm = self.login("alice@x.de"), self.login("admin@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        # erstes altes Gerät: seine Einstellungen liegen in den Dateien ohne Kennung
        (self.tmp / "settings" / "device.json").write_text(json.dumps({"rev": 3, "settings": {"light": 42}}))
        self.assertEqual(a.get("/api/accounts").status_code, 403)
        users = adm.get("/api/accounts").json()["users"]
        self.assertIn("u-alice", [u["id"] for u in users])
        self.assertNotIn("cred", json.dumps(users))
        self.assertEqual(a.post(f"/api/devices/{dev_id}/owner", headers=H, json={"user": "u-alice"}).status_code, 403)
        r = adm.post(f"/api/devices/{dev_id}/owner", headers=H, json={"user": "u-nobody"})
        self.assertEqual(r.status_code, 400)
        r = adm.post(f"/api/devices/{dev_id}/owner", headers=H, json={"user": "u-alice"})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(adm.post(f"/api/devices/{dev_id}/owner", headers=H, json={"user": "u-bob"}).status_code, 409)
        # Bericht: Umzug anstoßen; Einstellungen sind mitgekommen
        r = self.c.post("/api/device/report", headers=dev, json={"version": "0.30.0", "settings": {}, "words": []})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(r.json()["move"], {"owui_path": "/api/device/owui"})
        self.assertEqual(self.c.get("/api/device/settings", headers=dev).json()["settings"]["light"], 42)
        self.assertIn(dev_id, [d["id"] for d in a.get("/api/me").json()["devices"]])
        # erste Anfrage über den Hub: Umzug fertig, Alices Schlüssel
        r = self.c.get("/api/device/owui/api/models", headers=dev)
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(ta.seen[-1], "Bearer " + KEY_OF["u-alice"])
        r = self.c.post("/api/device/report", headers=dev, json={"version": "0.31.0", "settings": {}, "words": []})
        self.assertNotIn("move", r.json())
        # nicht mehr unter „Ältere Geräte“
        self.assertNotIn(dev_id, [d["id"] for d in adm.get("/api/pair").json()["devices"]])

    # ------------------------------------------------------------------ 2. ungültiger Zugang
    def test_invalid_access_is_reported(self):
        a = self.login("alice@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        tok, _dev = self.pair(a)
        self.assertEqual(a.get("/api/me/check").json()["status"], "ok")
        KEYS.pop(KEY_OF["u-alice"])      # in OpenWebUI ersetzt oder gelöscht
        r = self.c.get("/api/device/owui/api/models", headers={"Authorization": "Bearer " + tok})
        self.assertEqual(r.status_code, 401)
        u = a.get("/api/me").json()["user"]
        self.assertTrue(u["access_bad"])
        items = a.get("/api/device/inbox", headers=H).json()["items"]
        self.assertEqual([i["kind"] for i in items], ["hub"])
        self.assertIn("gilt nicht mehr", items[0]["text"])
        # nur einmal melden
        self.c.get("/api/device/owui/api/models", headers={"Authorization": "Bearer " + tok})
        self.assertEqual(len(a.get("/api/device/inbox", headers=H).json()["items"]), 1)
        self.assertEqual(a.get("/api/me/check").json()["status"], "bad")
        # neu eingerichtet: Warnung weg
        KEYS[KEY_OF["u-alice"]] = "u-alice"
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        self.assertFalse(a.get("/api/me").json()["user"]["access_bad"])

    def test_invalid_access_found_by_inbox_poll(self):
        b = self.login("bob@x.de")
        b.post("/api/me/access", headers=H, json={"mode": "paste", "api_key": KEY_OF["u-bob"]})
        KEYS.pop(KEY_OF["u-bob"])
        asyncio.run(main._inbox_poll())
        self.assertTrue(b.get("/api/me").json()["user"]["access_bad"])
        self.assertIn("u-bob", "".join(main.accounts.audit_file.read_text().splitlines()[-1:]))

    def test_expired_token_access_is_reported(self):
        a = self.login("alice@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "token"})
        main.accounts._save_user("u-alice", {"cred_exp": int(time.time()) - 10})
        self.assertTrue(a.get("/api/me").json()["user"]["access_bad"])
        asyncio.run(main._inbox_poll())
        self.assertIn("abgelaufen", a.get("/api/device/inbox", headers=H).json()["items"][0]["text"])

    # ------------------------------------------------------------------ 3. Anmeldungen und Geräte
    def test_sessions_list_and_end(self):
        a1 = self.login("alice@x.de")
        a2 = self.login("alice@x.de")
        b = self.login("bob@x.de")
        s = a1.get("/api/me/sessions").json()["sessions"]
        self.assertEqual(len(s), 2)
        self.assertTrue(s[0]["current"])
        self.assertEqual(a1.delete("/api/me/sessions/zzz", headers=H).status_code, 400)
        self.assertEqual(a1.delete(f"/api/me/sessions/{s[0]['id']}", headers=H).status_code, 404)   # nicht die eigene
        self.assertEqual(a1.delete("/api/me/sessions/others", headers=H).json()["ended"], 1)
        self.assertEqual(a2.get("/api/me/sessions").status_code, 401)
        self.assertEqual(a1.get("/api/me/sessions").status_code, 200)
        self.assertEqual(b.get("/api/me/sessions").status_code, 200)   # andere Personen bleiben angemeldet

    def test_rename_device(self):
        a, b = self.login("alice@x.de"), self.login("bob@x.de")
        _tok, dev_id = self.pair(a)
        self.assertEqual(b.patch(f"/api/devices/{dev_id}", headers=H, json={"name": "Meins"}).status_code, 403)
        self.assertEqual(a.patch(f"/api/devices/{dev_id}", headers=H, json={"name": "  "}).status_code, 400)
        self.assertEqual(a.patch(f"/api/devices/{dev_id}", json={"name": "x"}).status_code, 403)   # ohne Header
        r = a.patch(f"/api/devices/{dev_id}", headers=H, json={"name": "Wohnzimmer\n"})
        self.assertEqual(r.json()["name"], "Wohnzimmer")
        self.assertEqual(a.get("/api/me").json()["devices"][0]["name"], "Wohnzimmer")

    # ------------------------------------------------------------------ 4. Sperre → Mitteilung an Admins
    def test_block_notifies_admins(self):
        adm, a = self.login("admin@x.de"), self.login("alice@x.de")
        main.ipblock.on_block = main._block_log
        for _ in range(5):
            main.ipblock.fail("203.0.113.9", "Test")
        items = adm.get("/api/device/inbox", headers=H).json()["items"]
        self.assertEqual(items[0]["title"], "Adresse gesperrt")
        self.assertIn("203.0.113.9", items[0]["text"])
        self.assertEqual(a.get("/api/device/inbox", headers=H).json()["items"], [])

    # ------------------------------------------------------------------ 5. Sicherung
    def test_backup_roundtrip(self):
        adm, a = self.login("admin@x.de"), self.login("alice@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        (self.tmp / "books" / "abc").mkdir(parents=True)
        (self.tmp / "books" / "abc" / "meta.json").write_text('{"title": "Buch"}')
        self.assertEqual(a.get("/api/backup").status_code, 403)
        r = adm.get("/api/backup")
        self.assertEqual(r.status_code, 200)
        z = zipfile.ZipFile(io.BytesIO(r.content))
        names = z.namelist()
        self.assertIn("owui-ink-backup.json", names)
        self.assertIn("settings/users.json", names)
        self.assertIn("books/abc/meta.json", names)
        self.assertNotIn("settings/secret.key", names)
        self.assertNotIn("settings/sessions.json", names)
        self.assertNotIn("books/abc/meta.json", zipfile.ZipFile(io.BytesIO(adm.get("/api/backup?books=0").content)).namelist())
        # Konto weg, Sicherung zurück: Alices Zugang ist wieder da (gleicher Ablage-Schlüssel)
        main.accounts._save_user("u-alice", {"cred": "", "cred_kind": None})
        self.assertIsNone(a.get("/api/me").json()["user"]["access"])
        self.assertEqual(adm.post("/api/backup", content=r.content).status_code, 403)   # ohne Header
        res = adm.post("/api/backup", headers=H, content=r.content)
        self.assertEqual(res.status_code, 200, res.text)
        self.assertTrue(res.json()["access_kept"])
        self.assertEqual(a.get("/api/me").json()["user"]["access"], "api_key")
        self.assertEqual(main.accounts.credential("u-alice"), KEY_OF["u-alice"])

    def test_backup_rejects_bad_archives(self):
        adm = self.login("admin@x.de")

        def zipped(files: dict) -> bytes:
            buf = io.BytesIO()
            with zipfile.ZipFile(buf, "w") as z:
                for n, c in files.items():
                    z.writestr(n, c)
            return buf.getvalue()
        man = {"owui-ink-backup.json": "{}"}
        self.assertEqual(adm.post("/api/backup", headers=H, content=b"kein zip").status_code, 400)
        self.assertEqual(adm.post("/api/backup", headers=H, content=zipped({"settings/x.json": "{}"})).status_code, 400)
        for bad in ("../evil.txt", "settings/../../evil.txt", "/etc/passwd", "app/main.py", "settings/secret.key",
                    "settings/sessions.json"):
            r = adm.post("/api/backup", headers=H, content=zipped({**man, bad: "x"}))
            self.assertEqual(r.status_code, 400, bad)
        self.assertFalse((self.tmp.parent / "evil.txt").exists())
        r = adm.post("/api/backup", headers=H, content=zipped({**man, "settings/quick.json": "[]"}))
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual((self.tmp / "settings" / "quick.json").read_text(), "[]")

    # ------------------------------------------------------------------ 6. Verbindungsstatus
    def test_status_shows_accounts(self):
        adm, a = self.login("admin@x.de"), self.login("alice@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        main.accounts.mark_access_bad("u-alice", "Test")
        st = adm.get("/api/status").json()
        self.assertEqual(st["accounts"]["with_access"], 1)
        self.assertEqual(st["accounts"]["access_bad"], ["Alice"])
        self.assertEqual(a.get("/api/status").status_code, 403)

# die Tests der Basisklasse laufen schon in test_accounts.py
for _n in dir(ta.AccountsTest):
    if _n.startswith("test_") and _n not in AccountsMoreTest.__dict__:
        setattr(AccountsMoreTest, _n, None)


if __name__ == "__main__":
    unittest.main()
