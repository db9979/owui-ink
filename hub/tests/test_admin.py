"""Verwaltung für Admins (Konten, Protokoll) und automatische Sicherung."""
import json
import sys
import time
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_accounts as ta  # noqa: E402
from test_accounts import H, main  # noqa: E402
from app import accounts as acc_mod  # noqa: E402


class AdminTest(ta.AccountsTest):
    def setUp(self):
        super().setUp()
        self.saved_data = main.DATA_DIR
        main.DATA_DIR = self.tmp

    def tearDown(self):
        main.DATA_DIR = self.saved_data
        super().tearDown()

    def test_accounts_admin_actions(self):
        a, a2, adm = self.login("alice@x.de"), self.login("alice@x.de"), self.login("admin@x.de")
        a.post("/api/me/access", headers=H, json={"mode": "create"})
        users = {u["id"]: u for u in adm.get("/api/accounts").json()["users"]}
        self.assertEqual(users["u-alice"]["sessions"], 2)
        self.assertTrue(users["u-alice"]["access"])
        # nur Admins
        self.assertEqual(a.delete("/api/accounts/u-admin/sessions", headers=H).status_code, 403)
        self.assertEqual(a.delete("/api/accounts/u-admin/access", headers=H).status_code, 403)
        self.assertEqual(a.get("/api/audit").status_code, 403)
        self.assertEqual(adm.delete("/api/accounts/u-alice/sessions").status_code, 403)   # ohne Header
        self.assertEqual(adm.delete("/api/accounts/u-niemand/sessions", headers=H).status_code, 404)
        r = adm.delete("/api/accounts/u-alice/sessions", headers=H)
        self.assertEqual(r.json()["ended"], 2)
        self.assertEqual(a.get("/api/me").status_code, 401)
        self.assertEqual(a2.get("/api/me").status_code, 401)
        r = adm.delete("/api/accounts/u-alice/access", headers=H)
        self.assertIsNone(r.json()["user"]["access"])
        self.assertEqual(main.accounts.credential("u-alice"), "")
        # Protokoll: neueste zuerst, mit Namen, Filter
        log = adm.get("/api/audit").json()["entries"]
        self.assertEqual(log[0]["what"], "access-removed")
        self.assertEqual(log[0]["by_name"], "Admin")
        self.assertEqual(log[1]["what"], "sessions-ended")
        self.assertEqual(log[1]["user_name"], "Alice")
        only = adm.get("/api/audit", params={"q": "sessions-ended"}).json()["entries"]
        self.assertEqual([e["what"] for e in only], ["sessions-ended"])
        self.assertEqual(len(adm.get("/api/audit", params={"limit": 1}).json()["entries"]), 1)
        self.assertNotIn("pass", json.dumps(log))

    def test_audit_rotation(self):
        acc = main.accounts
        saved = acc_mod.AUDIT_MAX_BYTES
        acc_mod.AUDIT_MAX_BYTES = 300
        self.addCleanup(setattr, acc_mod, "AUDIT_MAX_BYTES", saved)
        for i in range(20):
            acc.audit("login", user=f"u-{i}")
        rotated = self.tmp / "settings" / "audit.log.1"
        self.assertTrue(rotated.is_file())
        self.assertLess(acc.audit_file.stat().st_size, 400)
        got = acc.read_audit(500)
        self.assertEqual(got[0]["user"], "u-19")
        self.assertGreater(len(got), 5)   # beide Dateien
        self.assertEqual(acc.read_audit(3)[2]["user"], "u-17")
        (acc.audit_file).write_text("kaputt\n" + json.dumps({"at": 1, "what": "login"}) + "\n")
        self.assertEqual(acc.read_audit(1)[0]["what"], "login")

    def test_auto_backup(self):
        adm = self.login("admin@x.de")
        (self.tmp / "books").mkdir()
        (self.tmp / "books" / "a.epub").write_bytes(b"x")
        st = main.auto_backup_now()
        self.assertEqual(st["error"], "")
        files = adm.get("/api/backup/auto").json()["files"]
        self.assertEqual(len(files), 1)
        name = files[0]["name"]
        self.assertRegex(name, r"^owui-ink-\d{4}-\d{2}-\d{2}\.zip$")
        r = adm.get("/api/backup/auto/" + name)
        self.assertEqual(r.status_code, 200)
        z = zipfile.ZipFile(self.tmp / "backups" / name)
        names = z.namelist()
        self.assertIn("settings/users.json", names)
        self.assertNotIn("books/a.epub", names)            # ohne Bücher (Standard)
        self.assertNotIn("settings/secret.key", names)
        self.assertFalse(any(n.startswith("backups/") for n in names))
        # Aufräumen: nur KEEP bleiben, fremde Dateien bleiben unberührt
        for d in ("2020-01-01", "2020-01-02", "2020-01-03"):
            (self.tmp / "backups" / f"owui-ink-{d}.zip").write_bytes(b"z")
        (self.tmp / "backups" / "eigen.zip").write_bytes(b"z")
        saved = main.AUTO_BACKUP_KEEP
        main.AUTO_BACKUP_KEEP = 2
        self.addCleanup(setattr, main, "AUTO_BACKUP_KEEP", saved)
        main.auto_backup_now()
        left = sorted(p.name for p in (self.tmp / "backups").iterdir())
        self.assertEqual(left, ["eigen.zip", "owui-ink-2020-01-03.zip", name])
        # Namen streng
        for bad in ("eigen.zip", "..%2Fsettings%2Fusers.json", "owui-ink-2020-01-01.zip"):
            self.assertEqual(adm.get("/api/backup/auto/" + bad).status_code, 404, bad)
        # nur Admins
        a = self.login("alice@x.de")
        self.assertEqual(a.get("/api/backup/auto").status_code, 403)
        self.assertEqual(a.get("/api/backup/auto/" + name).status_code, 403)
        # Zustand meldet die Sicherung
        self.assertEqual(adm.get("/api/status").json()["backup"]["file"], name)

    def test_auto_backup_error(self):
        (self.tmp / "backups").write_text("keine Ordner")   # Ordner kann nicht angelegt werden
        st = main.auto_backup_now()
        self.assertTrue(st["error"])
        self.assertGreater(st["last"], time.time() - 5)
        main.auto_backup_state.update(error="", file="", last=0)


for name in [n for n in dir(ta.AccountsTest) if n.startswith("test_")]:
    setattr(AdminTest, name, None)

if __name__ == "__main__":
    unittest.main()
