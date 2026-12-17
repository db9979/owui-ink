"""Werkstatt-Proxy: das Gerät erreicht den Werkstatt-Dienst nur über freigegebene Pfade, mit dem Token des Hubs."""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import httpx  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402
from app.ipblock import IpBlock  # noqa: E402

H = {"X-OWUI-Ink": "1"}


class WerkstattProxyTest(unittest.TestCase):
    def setUp(self):
        self.saved = (main.WERKSTATT_URL, main.WERKSTATT_TOKEN, main.HUB_PASSWORD, main._device_client)
        main.WERKSTATT_URL, main.WERKSTATT_TOKEN, main.HUB_PASSWORD = "http://werkstatt.test", "wt", ""
        self.seen = []
        main.ipblock = IpBlock(Path(tempfile.mkdtemp()))   # frische Sperrliste je Test

        def handler(req: httpx.Request):
            self.seen.append((req.method, req.url.path, dict(req.url.params), req.headers.get("authorization"),
                              req.content))
            if req.url.path == "/tasks/3/events":
                return httpx.Response(200, headers={"content-type": "text/event-stream"},
                                      stream=httpx.ByteStream(b'event: task\ndata: {"id":"3","state":"bereit"}\n\n'))
            body = json.dumps({"ok": True, "path": req.url.path}).encode()
            return httpx.Response(200, headers={"content-type": "application/json"}, stream=httpx.ByteStream(body))

        main._device_client = httpx.AsyncClient(transport=httpx.MockTransport(handler))
        self.c = TestClient(main.app)

    def tearDown(self):
        main.WERKSTATT_URL, main.WERKSTATT_TOKEN, main.HUB_PASSWORD, main._device_client = self.saved

    def test_forwards_allowed_paths_with_token(self):
        r = self.c.post("/api/werkstatt/tasks", headers=H, json={"text": "Mach was"})
        self.assertEqual(r.status_code, 200)
        method, path, params, auth, body = self.seen[-1]
        self.assertEqual((method, path, auth), ("POST", "/tasks", "Bearer wt"))
        self.assertEqual(json.loads(body), {"text": "Mach was"})
        self.c.get("/api/werkstatt/tasks/12?log=20&evil=1", headers=H)
        self.assertEqual(self.seen[-1][2], {"log": "20"})
        for p in ("status", "check", "tasks/3/accept", "tasks/3/diff", "revert/3"):
            self.assertEqual(self.c.request("POST" if "accept" in p or "revert" in p or p == "check" else "GET",
                                            f"/api/werkstatt/{p}", headers=H).status_code, 200, p)

    def test_model_settings_not_for_devices(self):
        orig = main._identify
        main._identify = lambda req: {"admin": True, "user": None, "device": {"id": "d"}, "via": "device"}
        try:
            for p in ("config", "config/reset", "models", "check"):
                self.assertEqual(self.c.post(f"/api/werkstatt/{p}", headers=H, json={}).status_code, 403, p)
            self.assertEqual(self.c.get("/api/werkstatt/status", headers=H).status_code, 200)
        finally:
            main._identify = orig
        self.assertEqual(self.c.post("/api/werkstatt/config", headers=H, json={"model": "m"}).status_code, 200)
        self.assertEqual(self.seen[-1][1], "/config")

    def test_streams_events(self):
        r = self.c.get("/api/werkstatt/tasks/3/events")  # EventSource schickt keinen eigenen Header
        self.assertTrue(r.headers["content-type"].startswith("text/event-stream"))
        self.assertIn('"state":"bereit"', r.text)

    def test_rejects_unknown_paths_and_missing_header(self):
        self.assertEqual(self.c.get("/api/werkstatt/tasks/3/../../etc", headers=H).status_code, 404)
        self.assertEqual(self.c.get("/api/werkstatt/admin", headers=H).status_code, 404)
        self.assertEqual(self.c.get("/api/werkstatt/status").status_code, 403)
        self.assertEqual(self.seen, [])

    def test_not_configured(self):
        main.WERKSTATT_URL = ""
        r = self.c.get("/api/werkstatt/status", headers=H)
        self.assertEqual(r.status_code, 404)
        self.assertFalse(r.json()["configured"])

    def test_device_token_may_use_werkstatt(self):
        self.assertTrue(main._device_token_ok("Bearer x", "/api/werkstatt/tasks") or
                        "/api/werkstatt/".startswith(main.DEVICE_TOKEN_PREFIXES))

    def test_preview(self):
        saved = main.VORSCHAU_DIR
        try:
            main.VORSCHAU_DIR = Path(tempfile.mkdtemp()) / "fehlt"
            self.assertEqual(self.c.get("/vorschau/").status_code, 404)
            main.VORSCHAU_DIR.mkdir()
            (main.VORSCHAU_DIR / "index.html").write_text("<p>Vorschau</p>")
            (main.VORSCHAU_DIR.parent / "geheim.txt").write_text("nein")
            r = self.c.get("/vorschau/")
            self.assertIn("Vorschau", r.text)
            self.assertEqual(r.headers["cache-control"], "no-cache")
            self.assertEqual(self.c.get("/vorschau/%2e%2e/geheim.txt").status_code, 404)
        finally:
            main.VORSCHAU_DIR = saved


if __name__ == "__main__":
    unittest.main()
