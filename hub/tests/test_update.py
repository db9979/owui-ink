"""Update-Prüfung gegen GitHub oder ein eigenes Gitea (python3 -m unittest discover -s hub/tests)."""
import asyncio
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import httpx  # noqa: E402

from app import main  # noqa: E402


class UpdateSourceTest(unittest.TestCase):
    def test_github_and_gitea_urls(self):
        gh = main._update_source("https://github.com/db9979/owui-ink", "main")
        self.assertEqual(gh["releases"], "https://api.github.com/repos/db9979/owui-ink/releases/latest")
        self.assertEqual(gh["version"], "https://raw.githubusercontent.com/db9979/owui-ink/main/VERSION")
        gt = main._update_source("https://git.example.lan/ich/owui-ink.git", "main")
        self.assertEqual(gt["name"], "Gitea")
        self.assertEqual(gt["releases"], "https://git.example.lan/api/v1/repos/ich/owui-ink/releases/latest")
        self.assertEqual(gt["version"], "https://git.example.lan/ich/owui-ink/raw/branch/main/VERSION")
        self.assertEqual(gt["changelog"], "https://git.example.lan/ich/owui-ink/src/branch/main/CHANGELOG.md")

    def _run(self, handler, token=""):
        src = main._update_source("https://git.example.lan/ich/owui-ink", "main")
        saved = (main.UPDATE_SOURCE, main.RELEASES_URL, main.VERSION_FILE_URL, main.VERSION, httpx.AsyncClient)
        seen = []

        def h(req):
            seen.append(req)
            return handler(req)
        real = httpx.AsyncClient
        main.UPDATE_SOURCE, main.RELEASES_URL, main.VERSION_FILE_URL, main.VERSION = src, src["releases"], src["version"], "0.16.0"
        httpx.AsyncClient = lambda **kw: real(transport=httpx.MockTransport(h), **kw)
        os.environ["OWUI_INK_UPDATE_TOKEN"] = token
        try:
            return asyncio.run(main.update_check()), seen
        finally:
            main.UPDATE_SOURCE, main.RELEASES_URL, main.VERSION_FILE_URL, main.VERSION, httpx.AsyncClient = saved
            os.environ.pop("OWUI_INK_UPDATE_TOKEN", None)

    def test_gitea_release_with_token(self):
        res, seen = self._run(lambda r: httpx.Response(200, json={"tag_name": "v0.17.0", "body": "Neu", "html_url": "u"}),
                              token="geheim")
        self.assertEqual((res["latest"], res["update_available"], res["source"]), ("0.17.0", True, "Gitea"))
        self.assertEqual(seen[0].headers["authorization"], "token geheim")

    def test_source_info_and_ahead(self):
        res, _ = self._run(lambda r: httpx.Response(200, json={"tag_name": "v0.15.0", "body": "", "html_url": "u"}))
        self.assertTrue(res["ahead"])
        self.assertFalse(res["update_available"])
        self.assertEqual(res["source_default"], not os.environ.get("OWUI_INK_UPDATE_REPO"))
        self.assertTrue(res["source_url"])
        res, _ = self._run(lambda r: httpx.Response(200, json={"tag_name": "v0.16.0", "body": "", "html_url": "u"}))
        self.assertFalse(res["ahead"])

    def test_gitea_without_release_falls_back_to_version_file(self):
        def h(r):
            return httpx.Response(404) if "/api/v1/" in r.url.path else httpx.Response(200, text="0.16.0\n")
        res, seen = self._run(h)
        self.assertEqual((res["latest"], res["update_available"]), ("0.16.0", False))
        self.assertNotIn("authorization", seen[0].headers)
        self.assertTrue(res["url"].endswith("/src/branch/main/CHANGELOG.md"))

    def test_private_repo_hint(self):
        res, _ = self._run(lambda r: httpx.Response(401))
        self.assertIn("OWUI_INK_UPDATE_TOKEN_FILE", res["error"])


class AutoUpdateTest(unittest.TestCase):
    """Nachts automatisch aktualisieren: Zeitfenster, Werkstatt, einmal je Nacht, Meldung nach dem Neustart."""
    NIGHT = time.strptime("2026-12-26 03:30", "%Y-%m-%d %H:%M")
    DAY = time.strptime("2026-12-26 14:00", "%Y-%m-%d %H:%M")

    def setUp(self):
        self.saved = (main.update_check, main._update_method, main._update_start, main._werkstatt_busy,
                      main.VERSION, main.AUTO_UPDATE_ENV, main.accounts)
        main._auto_update_file().unlink(missing_ok=True)
        self.started, self.busy, self.latest = [], "", "9.9.9"

        async def check():
            return {"latest": self.latest, "update_available": self.latest != main.VERSION}

        async def start():
            self.started.append(main.VERSION)

        async def busy():
            return self.busy
        main.update_check, main._update_start, main._werkstatt_busy = check, start, busy
        main._update_method = lambda: "api"
        main.VERSION, main.AUTO_UPDATE_ENV, main.accounts = "1.0.0", "", None

    def tearDown(self):
        (main.update_check, main._update_method, main._update_start, main._werkstatt_busy,
         main.VERSION, main.AUTO_UPDATE_ENV, main.accounts) = self.saved
        main._auto_update_file().unlink(missing_ok=True)

    def tick(self, now):
        return asyncio.run(main.auto_update_tick(now))

    def test_only_at_night_and_when_werkstatt_idle(self):
        self.assertEqual(self.tick(self.DAY), "außerhalb des Zeitfensters")
        self.busy = "Werkstatt bearbeitet einen Auftrag"
        self.assertIn("wartet", self.tick(self.NIGHT))
        self.assertEqual(self.started, [])
        self.busy = ""
        self.assertIn("gestartet", self.tick(self.NIGHT))
        self.assertEqual(self.started, ["1.0.0"])
        # dieselbe Nacht nicht noch einmal (falls Portainer nicht neu startet)
        self.assertIn("schon versucht", self.tick(self.NIGHT))
        self.assertEqual(len(self.started), 1)
        self.assertEqual(main.auto_update_get()["last_check"]["result"], "9.9.9 heute Nacht schon versucht")

    def test_off_unconfigured_or_current(self):
        main._update_method = lambda: None
        self.assertEqual(self.tick(self.NIGHT), "aus")
        main._update_method = lambda: "api"
        self.latest = "1.0.0"
        self.assertEqual(self.tick(self.NIGHT), "aktuell")
        self.latest = "9.9.9"
        main._auto_update_save({"enabled": False})
        self.assertEqual(self.tick(self.NIGHT), "aus")
        main._auto_update_save({})
        main.AUTO_UPDATE_ENV = "0"
        self.assertEqual(self.tick(self.NIGHT), "aus")
        self.assertTrue(main.auto_update_get()["locked"])
        self.assertEqual(self.started, [])

    def test_notice_after_restart(self):
        self.tick(self.NIGHT)
        notes = []
        saved = main._notify_admins
        main._notify_admins = notes.append
        try:
            main._auto_update_after_restart()          # noch alte Version: nichts
            self.assertEqual(notes, [])
            main.VERSION = "9.9.9"
            main._auto_update_after_restart()
        finally:
            main._notify_admins = saved
        self.assertIn("1.0.0 auf 9.9.9", notes[0]["text"])
        st = main.auto_update_get()
        self.assertEqual((st["last_applied"]["from"], st["last_applied"]["to"], st["pending_to"]), ("1.0.0", "9.9.9", ""))

    def test_restart_that_never_came_is_reported(self):
        self.tick(self.NIGHT)
        st = main._auto_update_state()
        st["pending_at"] -= main.AUTO_UPDATE_PENDING_S + 1
        main._auto_update_save(st)
        self.tick(self.DAY)
        st = main.auto_update_get()
        self.assertIn("nicht neu gestartet", st["last_error"])
        self.assertEqual(st["pending_to"], "")

    def test_werkstatt_busy_from_status(self):
        busy = self.saved[3]
        saved = (main.WERKSTATT_URL, httpx.AsyncClient)
        real = httpx.AsyncClient
        answers = iter([{"busy": "w7", "queue": 0}, {"busy": None, "queue": 2}, {"busy": None, "queue": 0}])
        httpx.AsyncClient = lambda **kw: real(transport=httpx.MockTransport(
            lambda r: httpx.Response(200, json=next(answers))), **kw)
        try:
            main.WERKSTATT_URL = ""
            self.assertEqual(asyncio.run(busy()), "")             # keine Werkstatt
            main.WERKSTATT_URL = "http://werkstatt:8090"
            self.assertTrue(asyncio.run(busy()))
            self.assertTrue(asyncio.run(busy()))
            self.assertEqual(asyncio.run(busy()), "")
        finally:
            main.WERKSTATT_URL, httpx.AsyncClient = saved

    def test_setting_endpoint(self):
        from fastapi.testclient import TestClient
        saved = main.HUB_PASSWORD
        main.HUB_PASSWORD = ""
        try:
            c = TestClient(main.app)
            self.assertTrue(c.get("/api/update/auto").json()["enabled"])
            self.assertEqual(c.put("/api/update/auto", json={"enabled": False}).status_code, 403)   # ohne Header
            r = c.put("/api/update/auto", json={"enabled": False}, headers={"x-owui-ink": "1"})
            self.assertFalse(r.json()["enabled"])
            self.assertEqual(c.put("/api/update/auto", json={"enabled": "ja"}, headers={"x-owui-ink": "1"}).status_code, 400)
        finally:
            main.HUB_PASSWORD = saved


if __name__ == "__main__":
    unittest.main()
