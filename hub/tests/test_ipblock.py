"""IP-Sperre nach 5 Fehlanmeldungen und echte Adresse hinter dem Reverse-Proxy."""
import base64
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())

from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402
from app.ipblock import IpBlock  # noqa: E402


def basic(pw: str) -> dict:
    return {"Authorization": "Basic " + base64.b64encode(f"admin:{pw}".encode()).decode(), "X-OWUI-Ink": "1"}


def via_proxy(app, peer="172.18.0.4"):
    """Anfragen kommen wie hinter Nginx Proxy Manager aus dem Docker-Netz."""
    async def wrapped(scope, receive, send):
        if scope["type"] == "http":
            scope = dict(scope, client=(peer, 40000))
        await app(scope, receive, send)
    return wrapped


class ClientIpTest(unittest.TestCase):
    def setUp(self):
        self.b = IpBlock(Path(tempfile.mkdtemp()))

    def test_direct(self):
        self.assertEqual(self.b.client_ip("203.0.113.5", ""), "203.0.113.5")
        # Fremde dürfen sich keine Adresse ausdenken
        self.assertEqual(self.b.client_ip("203.0.113.5", "1.2.3.4"), "203.0.113.5")

    def test_behind_proxy(self):
        # Nginx Proxy Manager im Docker-Netz hängt die echte Adresse an
        self.assertEqual(self.b.client_ip("172.18.0.4", "198.51.100.7"), "198.51.100.7")
        # vorgetäuschter Eintrag links davon zählt nicht
        self.assertEqual(self.b.client_ip("172.18.0.4", "1.2.3.4, 198.51.100.7"), "198.51.100.7")
        # Heimnetz-Rechner über den Proxy: die LAN-Adresse
        self.assertEqual(self.b.client_ip("172.18.0.4", "192.168.1.20"), "192.168.1.20")
        self.assertEqual(self.b.client_ip("172.18.0.4", "kaputt"), "172.18.0.4")

    def test_proxies_off(self):
        os.environ["OWUI_INK_TRUSTED_PROXIES"] = "none"
        try:
            b = IpBlock(Path(tempfile.mkdtemp()))
            self.assertEqual(b.client_ip("172.18.0.4", "198.51.100.7"), "172.18.0.4")
        finally:
            del os.environ["OWUI_INK_TRUSTED_PROXIES"]

    def test_empty_setting_means_default(self):
        os.environ["OWUI_INK_TRUSTED_PROXIES"] = ""   # so setzt es der Portainer-Stack ohne Eintrag
        try:
            b = IpBlock(Path(tempfile.mkdtemp()))
            self.assertEqual(b.client_ip("172.18.0.4", "198.51.100.7"), "198.51.100.7")
        finally:
            del os.environ["OWUI_INK_TRUSTED_PROXIES"]

    def test_block_persists(self):
        d = Path(tempfile.mkdtemp())
        b = IpBlock(d)
        for i in range(4):
            self.assertFalse(b.fail("198.51.100.7", "test"))
        self.assertTrue(b.fail("198.51.100.7", "test"))
        self.assertGreater(IpBlock(d).blocked("198.51.100.7"), 55 * 60)   # übersteht einen Neustart
        self.assertEqual(IpBlock(d).blocked("198.51.100.8"), 0)


class FlagTest(unittest.TestCase):
    def test_accounts_flag(self):
        for v in ("on", " on ", '"on"', "'ON'", "true", "1", "ja"):
            self.assertTrue(main._flag_on(v), v)
        for v in (None, "", "off", "0", "nein"):
            self.assertFalse(main._flag_on(v), v)


class HubPasswordBlockTest(unittest.TestCase):
    def setUp(self):
        self.saved = (main.HUB_PASSWORD, main.accounts, main.ipblock)
        main.HUB_PASSWORD, main.accounts = "geheim", None
        main.ipblock = IpBlock(Path(tempfile.mkdtemp()))
        self.c = TestClient(via_proxy(main.app))

    def tearDown(self):
        main.HUB_PASSWORD, main.accounts, main.ipblock = self.saved

    def test_five_wrong_passwords_block(self):
        fwd = {"X-Forwarded-For": "198.51.100.7"}
        for _ in range(4):
            self.assertEqual(self.c.get("/api/books", headers={**basic("falsch"), **fwd}).status_code, 401)
        r = self.c.get("/api/books", headers={**basic("falsch"), **fwd})
        self.assertEqual(r.status_code, 429)
        self.assertIn("Gesperrt", r.json()["detail"])
        # auch mit richtigem Passwort gesperrt – sonst ginge das Raten weiter
        self.assertEqual(self.c.get("/api/books", headers={**basic("geheim"), **fwd}).status_code, 429)
        self.assertEqual(self.c.get("/health", headers=fwd).status_code, 200)
        # andere Adressen sind nicht betroffen; ein Admin sieht und löst die Sperre
        lst = self.c.get("/api/security/blocked", headers=basic("geheim"))
        self.assertEqual(lst.status_code, 200)
        self.assertEqual([e["ip"] for e in lst.json()["blocked"]], ["198.51.100.7"])
        self.assertEqual(lst.json()["blocked"][0]["reason"], "Hub-Passwort")
        self.assertEqual(self.c.delete("/api/security/blocked/198.51.100.7", headers=basic("geheim")).status_code, 200)
        self.assertEqual(self.c.get("/api/books", headers={**basic("geheim"), **fwd}).status_code, 200)

    def test_browser_prompt_is_no_failure(self):
        # ohne Zugangsdaten (Browser fragt erst nach) zählt nichts
        for _ in range(8):
            self.assertEqual(self.c.get("/api/books").status_code, 401)
        self.assertEqual(self.c.get("/api/books", headers=basic("geheim")).status_code, 200)


if __name__ == "__main__":
    unittest.main()
