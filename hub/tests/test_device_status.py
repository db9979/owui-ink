"""Gerätebericht: Zustand für die Statusanzeige, Startbildschirm-Einstellungen."""
import os
import sys
import tempfile
import unittest
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402

H = {"X-OWUI-Ink": "1"}


class DeviceStatusTest(unittest.TestCase):
    def setUp(self):
        self.saved = main.HUB_PASSWORD
        main.HUB_PASSWORD = ""
        self.c = TestClient(main.app)

    def tearDown(self):
        main.HUB_PASSWORD = self.saved

    def test_status_is_cleaned_and_shown(self):
        r = self.c.post("/api/device/report", headers=H, json={
            "version": "0.25.0", "settings": {"light": 40, "start_recent": 2, "start_tiles": 6},
            "words": [], "pairs": 0,
            "status": {"battery": 140, "charging": True, "docked": "ja", "wifi": 3, "online": True,
                       "screen": "reader", "chat": "Frauenkirche\x00 Dresden", "book": "x" * 300, "fremd": 1}})
        self.assertEqual(r.status_code, 200, r.text)
        rep = self.c.get("/api/device/report", headers=H).json()
        st = rep["status"]
        self.assertEqual(st["battery"], 100)
        self.assertTrue(st["charging"])
        self.assertNotIn("docked", st)  # kein bool
        self.assertEqual(st["chat"], "Frauenkirche Dresden")
        self.assertEqual(len(st["book"]), 120)
        self.assertNotIn("fremd", st)
        self.assertEqual(rep["settings"]["start_recent"], 2)
        self.assertEqual(rep["settings"]["start_tiles"], 6)

    def test_start_settings_limited(self):
        r = self.c.put("/api/device/settings", headers=H, json={"start_recent": 9, "start_tiles": 99})
        self.assertEqual(r.status_code, 200, r.text)
        s = self.c.get("/api/device/settings", headers=H).json()["settings"]
        self.assertEqual(s["start_recent"], 4)
        self.assertEqual(s["start_tiles"], 31)

    def test_old_report_without_status(self):
        self.c.post("/api/device/report", headers=H, json={"version": "0.20.0", "settings": {}, "words": []})
        self.assertEqual(self.c.get("/api/device/report", headers=H).json()["status"], {})


if __name__ == "__main__":
    unittest.main()
