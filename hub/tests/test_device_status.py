"""Gerätebericht: Zustand für die Statusanzeige, Startbildschirm-Einstellungen."""
import hashlib
import io
import json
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

    def test_update_status(self):
        self.c.post("/api/device/report", headers=H, json={
            "version": "0.35.0", "settings": {}, "words": [],
            "status": {"battery": 50, "update": {"offer": "0.36.0", "failed": "0.36.0", "reason": "Signatur\x00 ungültig",
                                                 "from": "<script>", "fremd": "x"}}})
        up = self.c.get("/api/device/report", headers=H).json()["status"]["update"]
        self.assertEqual(up, {"offer": "0.36.0", "failed": "0.36.0", "reason": "Signatur ungültig"})
        fw = self.c.get("/api/firmware", headers=H).json()
        self.assertEqual(fw["devices"][0]["update"]["failed"], "0.36.0")
        # ohne Fehlschlag kein Grund; leeres update fällt weg
        self.c.post("/api/device/report", headers=H, json={
            "version": "0.36.0", "settings": {}, "words": [], "status": {"update": {"reason": "x", "from": "0.35.0"}}})
        self.assertEqual(self.c.get("/api/device/report", headers=H).json()["status"]["update"], {"from": "0.35.0"})
        self.c.post("/api/device/report", headers=H, json={
            "version": "0.36.0", "settings": {}, "words": [], "status": {"update": {}}})
        self.assertNotIn("update", self.c.get("/api/device/report", headers=H).json()["status"])

    def test_audio_and_edge_touches(self):
        edges = [[i, 1600 + i] for i in range(12)] + [["x", 1], [1, True], [1, 2, 3], [9999, 1]]
        self.c.post("/api/device/report", headers=H, json={
            "version": "0.37.0", "settings": {}, "words": [],
            "status": {"audio": "failed", "edge_touches": edges}})
        st = self.c.get("/api/device/report", headers=H).json()["status"]
        self.assertEqual(st["audio"], "failed")
        # nur die letzten 10 Einträge zählen, ungültige fallen weg
        self.assertEqual(st["edge_touches"], [[6, 1606], [7, 1607], [8, 1608], [9, 1609], [10, 1610], [11, 1611]])
        self.c.post("/api/device/report", headers=H, json={
            "version": "0.37.0", "settings": {}, "words": [], "status": {"audio": "<b>", "edge_touches": "x"}})
        st = self.c.get("/api/device/report", headers=H).json()["status"]
        self.assertNotIn("audio", st)
        self.assertNotIn("edge_touches", st)

    def test_start_settings_limited(self):
        r = self.c.put("/api/device/settings", headers=H, json={"start_recent": 9, "start_tiles": 99})
        self.assertEqual(r.status_code, 200, r.text)
        s = self.c.get("/api/device/settings", headers=H).json()["settings"]
        self.assertEqual(s["start_recent"], 4)
        self.assertEqual(s["start_tiles"], 31)

    def test_old_report_without_status(self):
        self.c.post("/api/device/report", headers=H, json={"version": "0.20.0", "settings": {}, "words": []})
        self.assertEqual(self.c.get("/api/device/report", headers=H).json()["status"], {})

    def test_timezone_setting(self):
        self.c.put("/api/device/settings", headers=H, json={"tz": "GMT0BST,M3.5.0/1,M10.5.0"})
        self.assertEqual(self.c.get("/api/device/settings", headers=H).json()["settings"]["tz"], "GMT0BST,M3.5.0/1,M10.5.0")
        self.c.put("/api/device/settings", headers=H, json={"tz": "x;rm -rf /"})
        self.assertEqual(self.c.get("/api/device/settings", headers=H).json()["settings"].get("tz"),
                         "GMT0BST,M3.5.0/1,M10.5.0")

    def test_reminders(self):
        main.REMINDERS_FILE.unlink(missing_ok=True)
        r = self.c.get("/api/device/reminders", headers=H).json()
        self.assertEqual(r, {"rev": 0, "items": []})
        items = [{"id": "r-b", "at": 1797170000, "text": "Tee\x00 kochen"},
                 {"id": "r-a", "at": 1797160000, "text": "Brot"},
                 {"id": "r-a", "at": 1797160001, "text": "doppelt"},
                 {"id": "bad id!", "at": 1797160000, "text": "x"},
                 {"id": "r-c", "at": True, "text": "bool"},
                 {"id": "r-d", "at": 5, "text": "zu früh"}]
        r = self.c.put("/api/device/reminders", headers=H, json={"items": items})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(r.json()["rev"], 1)
        got = self.c.get("/api/device/reminders", headers=H).json()
        self.assertEqual([i["id"] for i in got["items"]], ["r-a", "r-b"])  # sortiert nach Zeit
        self.assertEqual(got["items"][1]["text"], "Tee kochen")
        # veraltete base_rev: abgelehnt
        r = self.c.put("/api/device/reminders", headers=H, json={"base_rev": 0, "items": []})
        self.assertEqual(r.status_code, 409)
        r = self.c.put("/api/device/reminders", headers=H, json={"base_rev": 1, "items": []})
        self.assertEqual(r.json(), {"rev": 2, "items": []})
        self.assertEqual(self.c.put("/api/device/reminders", headers=H, json={"x": 1}).status_code, 400)
        self.assertEqual(len(main._clean_reminders([{"id": f"r{i}", "at": 1797160000 + i, "text": "t"}
                                                    for i in range(80)])), 50)


class MultiDeviceTest(unittest.TestCase):
    def setUp(self):
        self.saved = main.HUB_PASSWORD
        main.HUB_PASSWORD = ""
        self.c = TestClient(main.app)
        devs = [{"id": "aaaaaaaaaaaa", "name": "Erstes", "created": 1,
                 "token_sha256": hashlib.sha256(b"tok-a").hexdigest()},
                {"id": "bbbbbbbbbbbb", "name": "Zweites", "created": 2,
                 "token_sha256": hashlib.sha256(b"tok-b").hexdigest()}]
        main.DEVICES_FILE.parent.mkdir(parents=True, exist_ok=True)
        main.DEVICES_FILE.write_text(json.dumps(devs))
        main._devices_cache["mtime"] = None

    def tearDown(self):
        main.HUB_PASSWORD = self.saved
        main.DEVICES_FILE.unlink(missing_ok=True)
        main._devices_cache["mtime"] = None

    def report(self, tok, pct, version="0.26.0"):
        return self.c.post("/api/device/report", headers={**H, "Authorization": "Bearer " + tok},
                           json={"version": version, "settings": {}, "words": [], "status": {"battery": pct}})

    def test_separate_reports_and_settings(self):
        self.report("tok-a", 80, "0.26.0")
        self.report("tok-b", 40, "0.25.0")
        first = self.c.get("/api/device/report", headers=H).json()  # erstes Gerät: bisherige Dateien
        second = self.c.get("/api/device/report?device=bbbbbbbbbbbb", headers=H).json()
        self.assertEqual(first["status"]["battery"], 80)
        self.assertEqual(second["status"]["battery"], 40)
        self.c.put("/api/device/settings?device=bbbbbbbbbbbb", headers=H, json={"light": 10})
        b = self.c.get("/api/device/settings", headers={**H, "Authorization": "Bearer tok-b"}).json()
        a = self.c.get("/api/device/settings", headers={**H, "Authorization": "Bearer tok-a"}).json()
        self.assertEqual(b["settings"]["light"], 10)
        self.assertNotEqual((a.get("settings") or {}).get("light"), 10)
        self.c.put("/api/device/reminders?device=bbbbbbbbbbbb", headers=H,
                   json={"items": [{"id": "r-1", "at": 1797160000, "text": "Zweites"}]})
        rb = self.c.get("/api/device/reminders", headers={**H, "Authorization": "Bearer tok-b"}).json()
        ra = self.c.get("/api/device/reminders", headers={**H, "Authorization": "Bearer tok-a"}).json()
        self.assertEqual([i["text"] for i in rb["items"]], ["Zweites"])
        self.assertNotIn("Zweites", [i["text"] for i in ra["items"]])
        names = [d["name"] for d in self.c.get("/api/devices", headers=H).json()["devices"]]
        self.assertEqual(names, ["Erstes", "Zweites"])

    def test_battery_history(self):
        main._battery_file("bbbbbbbbbbbb").unlink(missing_ok=True)
        self.report("tok-b", 50)
        self.report("tok-b", 50)  # gleich und kurz danach: kein neuer Punkt
        self.report("tok-b", 49)
        pts = self.c.get("/api/device/battery?device=bbbbbbbbbbbb", headers=H).json()["points"]
        self.assertEqual([p[1] for p in pts], [50, 49])

    def test_deep_standby_setting(self):
        self.c.put("/api/device/settings?device=bbbbbbbbbbbb", headers=H, json={"deep_standby": True, "inbox": "x"})
        got = self.c.get("/api/device/settings", headers={**H, "Authorization": "Bearer tok-b"}).json()["settings"]
        self.assertIs(got["deep_standby"], True)
        self.assertNotIn("inbox", got)

    def test_power_usage_and_runtime(self):
        dev = "bbbbbbbbbbbb"
        main._battery_file(dev).unlink(missing_ok=True)
        main._usage_file(dev).unlink(missing_ok=True)
        r = self.c.post("/api/device/report", headers={**H, "Authorization": "Bearer tok-b"}, json={
            "version": "0.38.0", "settings": {}, "words": [],
            "status": {"battery": 80, "ma": -95, "mv": 3912, "power": "idle",
                       "usage": [["active", 140, 600], ["standby", 4, 1800], ["fremd", 1, 100], ["idle", -3, 60],
                                 ["idle", 30, 5]]}})
        self.assertEqual(r.status_code, 200, r.text)
        st = self.c.get(f"/api/device/report?device={dev}", headers=H).json()["status"]
        self.assertEqual((st["ma"], st["mv"], st["power"]), (-95, 3912, "idle"))
        self.assertEqual(st["usage"], [["active", 140, 600], ["standby", 4, 1800]])
        b = self.c.get(f"/api/device/battery?device={dev}", headers=H).json()
        self.assertEqual(b["points"][-1][3:], [-95, "idle"])
        self.assertEqual(b["usage"]["active"], {"ma": 140, "hours": 0.2})
        self.assertEqual(b["usage"]["standby"]["ma"], 4)
        self.assertNotIn("remaining_h", b)   # zu wenige Messwerte
        # Restlaufzeit: 10 % in 4 h ohne Strom, Ladephase zählt nicht; alte Punkte mit drei Werten bleiben gültig
        now = int(main.time.time())
        pts = [[now - 6 * 3600, 90, 1], [now - 5 * 3600, 95, 1], [now - 4 * 3600, 60, 0], [now - 2 * 3600, 55, 0, -80, "idle"],
               [now, 50, 0, -80, "standby"]]
        summary = main._battery_summary(pts, [], now)
        self.assertEqual(summary["per_hour"], 2.5)
        self.assertEqual(summary["remaining_h"], 20)
        self.assertNotIn("remaining_h", main._battery_summary(pts[:-1] + [[now, 50, 1]], [], now))  # lädt gerade

    def test_snapshot_roundtrip(self):
        self.assertEqual(self.c.post("/api/device/snapshot/request?device=bbbbbbbbbbbb", headers=H).status_code, 200)
        r = self.report("tok-b", 70)
        self.assertTrue(r.json()["snapshot"])
        # 4×2 Pixel: 6× weiß (15), 2× schwarz (0)
        body = bytes([6, 15, 2, 0])
        up = self.c.post("/api/device/snapshot", content=body,
                         headers={**H, "Authorization": "Bearer tok-b", "Content-Type": "application/x-owui-gray4",
                                  "X-Width": "4", "X-Height": "2"})
        self.assertEqual(up.status_code, 200, up.text)
        png = self.c.get("/api/device/snapshot.png?device=bbbbbbbbbbbb", headers=H)
        self.assertEqual(png.status_code, 200)
        from PIL import Image
        im = Image.open(io.BytesIO(png.content))
        self.assertEqual(im.size, (4, 2))
        self.assertEqual(im.getpixel((0, 0)), 255)
        self.assertEqual(im.getpixel((3, 1)), 0)
        self.assertFalse(self.report("tok-b", 70).json()["snapshot"])
        bad = self.c.post("/api/device/snapshot", content=b"xx",
                          headers={**H, "Authorization": "Bearer tok-b", "Content-Type": "image/png"})
        self.assertEqual(bad.status_code, 409)   # ohne Anforderung nimmt der Hub kein Bild an
        self.c.post("/api/device/snapshot/request?device=bbbbbbbbbbbb", headers=H)
        bad = self.c.post("/api/device/snapshot", content=b"xx",
                          headers={**H, "Authorization": "Bearer tok-b", "Content-Type": "image/png"})
        self.assertEqual(bad.status_code, 400)
        # anderes Gerät kann nichts in fremde Ablage schreiben: sein eigener Bericht hat keine Anforderung
        other = self.c.post("/api/device/snapshot", content=body,
                            headers={**H, "Authorization": "Bearer tok-a", "Content-Type": "application/x-owui-gray4",
                                     "X-Width": "4", "X-Height": "2"})
        self.assertEqual(other.status_code, 409)


if __name__ == "__main__":
    unittest.main()
