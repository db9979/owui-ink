"""Kopplung: Einmalcode, Gerätetoken, Zugriff mit Hub-Passwort."""
import base64
import os
import sys
import tempfile
import unittest
from pathlib import Path

_tmp = tempfile.mkdtemp()
os.environ.update(OWUI_INK_DATA_DIR=_tmp, OWUI_INK_HUB_PASSWORD="geheim", OWUI_URL="http://open-webui:8080",
                  OWUI_API_KEY="sk-test")
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402
from app.ipblock import IpBlock  # noqa: E402

ADMIN = {"Authorization": "Basic " + base64.b64encode(b"admin:geheim").decode(), "X-OWUI-Ink": "1"}
DEV = {"X-OWUI-Ink": "1"}


class PairingTest(unittest.TestCase):
    def setUp(self):
        # andere Testdateien können main schon mit anderer Umgebung geladen haben
        self.saved = (main.HUB_PASSWORD, main.OWUI_URL, main.OWUI_API_KEY)
        main.HUB_PASSWORD, main.OWUI_URL, main.OWUI_API_KEY = "geheim", "http://open-webui:8080", "sk-test"
        self.c = TestClient(main.app)
        main._pair.update(code=None, expires=0, fails=0)
        main.ipblock = IpBlock(Path(tempfile.mkdtemp()))   # frische Sperrliste je Test

    def tearDown(self):
        main.HUB_PASSWORD, main.OWUI_URL, main.OWUI_API_KEY = self.saved

    def code(self):
        r = self.c.post("/api/pair/code", headers=ADMIN,
                        json={"url_primary": "192.168.1.10:3000", "url_secondary": "https://owui.example.org/"})
        self.assertEqual(r.status_code, 200, r.text)
        return r.json()["code"]

    def test_requires_login_and_header(self):
        self.assertEqual(self.c.post("/api/pair/code", json={}).status_code, 401)
        r = self.c.post("/api/pair/code", headers={"Authorization": ADMIN["Authorization"]}, json={"url_primary": "x.lan"})
        self.assertEqual(r.status_code, 403)
        r = self.c.post("/api/pair/code", headers=ADMIN, json={"url_primary": "ftp://x"})
        self.assertEqual(r.status_code, 400)

    def test_pair_flow(self):
        code = self.code()
        self.assertRegex(code, r"^\d{6}$")
        info = self.c.get("/api/pair", headers=ADMIN).json()
        self.assertEqual(info["url_primary"], "http://192.168.1.10:3000")
        self.assertTrue(info["code_active"])
        r = self.c.post("/api/device/pair", headers=DEV, json={"code": code, "name": "OWUI Ink 4F2A"})
        self.assertEqual(r.status_code, 200, r.text)
        d = r.json()
        self.assertEqual(d["url_primary"], "http://192.168.1.10:3000")
        self.assertEqual(d["url_secondary"], "https://owui.example.org")
        self.assertEqual(d["api_key"], "sk-test")
        token = d["hub_token"]
        # nur einmal verwendbar
        self.assertEqual(self.c.post("/api/device/pair", headers=DEV, json={"code": code}).status_code, 410)
        # Gerätetoken öffnet Gerätepfade, aber nicht die Verwaltung
        bearer = {"Authorization": "Bearer " + token}
        self.assertEqual(self.c.get("/api/books", headers=bearer).status_code, 200)
        self.assertEqual(self.c.get("/api/device/settings", headers=bearer).status_code, 200)
        self.assertEqual(self.c.get("/api/pair", headers=bearer).status_code, 401)
        self.assertEqual(self.c.get("/api/books", headers={"Authorization": "Bearer falsch"}).status_code, 401)
        # entfernen sperrt das Token
        dev_id = self.c.get("/api/pair", headers=ADMIN).json()["devices"][-1]["id"]
        self.assertEqual(self.c.delete("/api/pair/devices/" + dev_id, headers=ADMIN).status_code, 200)
        self.assertEqual(self.c.get("/api/books", headers=bearer).status_code, 401)

    def test_wrong_code_limit(self):
        code = self.code()
        wrong = "000000" if code != "000000" else "111111"
        for _ in range(main.PAIR_MAX_FAILS):
            self.assertEqual(self.c.post("/api/device/pair", headers=DEV, json={"code": wrong}).status_code, 403)
        # nach 5 Fehlversuchen ist die Adresse gesperrt …
        r = self.c.post("/api/device/pair", headers=DEV, json={"code": code})
        self.assertEqual(r.status_code, 429)
        self.assertIn("Retry-After", r.headers)
        self.assertEqual(self.c.get("/health").status_code, 200)   # Gesundheitsprüfung bleibt erreichbar
        # … ein Admin hebt die Sperre auf; der Code ist trotzdem verbraucht
        self.assertTrue(main.ipblock.unblock("testclient"))
        self.assertEqual(self.c.post("/api/device/pair", headers=DEV, json={"code": code}).status_code, 410)

    def test_expired(self):
        code = self.code()
        main._pair["expires"] = 0
        self.assertEqual(self.c.post("/api/device/pair", headers=DEV, json={"code": code}).status_code, 410)

    def test_repair_replaces_token(self):
        t1 = self.c.post("/api/device/pair", headers=DEV, json={"code": self.code(), "name": "Ink X"}).json()["hub_token"]
        t2 = self.c.post("/api/device/pair", headers=DEV, json={"code": self.code(), "name": "Ink X"}).json()["hub_token"]
        self.assertEqual(self.c.get("/api/books", headers={"Authorization": "Bearer " + t1}).status_code, 401)
        self.assertEqual(self.c.get("/api/books", headers={"Authorization": "Bearer " + t2}).status_code, 200)


if __name__ == "__main__":
    unittest.main()
