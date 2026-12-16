"""Firmware aus dem Release holen (firmware.py), Flash-Manifest und die Hub-Endpunkte dazu."""
import asyncio
import json
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import httpx  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

from app import firmware as fwm  # noqa: E402
from app import main  # noqa: E402

FLASHER_ARGS = {
    "flash_settings": {"flash_mode": "dio", "flash_freq": "80m", "flash_size": "16MB"},
    "flash_files": {"0x2000": "bootloader/bootloader.bin", "0x8000": "partition_table/partition-table.bin",
                    "0xf000": "ota_data_initial.bin", "0x20000": "owui-ink.bin"},
    "extra_esptool_args": {"chip": "esp32s31", "stub": False},
}
FILES = {"owui-ink.bin": b"\xe9" + b"A" * 3000, "owui-ink.bin.sig": b"S" * 64, "bootloader.bin": b"B" * 100,
         "partition-table.bin": b"P" * 100, "ota_data_initial.bin": b"\xff" * 64,
         "flasher_args.json": json.dumps(FLASHER_ARGS).encode()}


class FakeSource:
    """Nachgebaute Release-API (Gitea-Form) mit Download-Adressen auf einem zweiten Host."""

    def __init__(self, version="0.40.1", files=None, sizes=None):
        self.version, self.files, self.sizes = version, dict(FILES if files is None else files), sizes or {}
        self.seen = []

    def __call__(self, req: httpx.Request) -> httpx.Response:
        self.seen.append((req.url.host, req.url.path, req.headers.get("authorization")))
        if req.url.path.endswith("/releases/latest"):
            return httpx.Response(200, json={"tag_name": "v" + self.version, "body": "Neu: alles",
                                             "assets": [{"name": n, "size": self.sizes.get(n, len(b)),
                                                         "browser_download_url": "https://dl.example/" + n}
                                                        for n, b in self.files.items()]})
        name = req.url.path.rsplit("/", 1)[-1]
        if req.url.host == "dl.example" and name in self.files:
            return httpx.Response(200, content=self.files[name])
        return httpx.Response(404)


def run_fetch(fetcher, source):
    async def go():
        async with httpx.AsyncClient(transport=httpx.MockTransport(source)) as c:
            return await fetcher.fetch(c)
    return asyncio.run(go())


class FirmwareFetchTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.fw = fwm.FirmwareFetcher(self.tmp / "fw", "https://git.example/api/v1/repos/a/b/releases/latest",
                                      {"Accept": "application/json", "Authorization": "token geheim"}, "git.example")

    def test_fetch_and_manifest(self):
        src = FakeSource()
        st = run_fetch(self.fw, src)
        self.assertEqual(st["error"], "")
        self.assertEqual(st["fetched"], "0.40.1")
        d = self.tmp / "fw" / "0.40.1"
        self.assertEqual((d / "owui-ink.bin").read_bytes(), FILES["owui-ink.bin"])
        self.assertTrue((d / "owui-ink.bin.sig").is_file())
        self.assertTrue((d / "flash" / "bootloader.bin").is_file())
        self.assertEqual(json.loads((d / "meta.json").read_text())["notes"], "Neu: alles")
        # Token nur an die Quelle, nie an den Download-Host
        for host, _, auth in src.seen:
            self.assertEqual(auth, "token geheim" if host == "git.example" else None)
        m = fwm.flash_manifest(self.tmp / "fw")
        self.assertEqual(m["version"], "0.40.1")
        self.assertEqual(m["chip"], "esp32s31")
        self.assertEqual([p["offset"] for p in m["parts"]], [0x2000, 0x8000, 0xF000, 0x20000])
        self.assertEqual(m["parts"][-1]["url"], "/api/flash/0.40.1/owui-ink.bin")
        self.assertTrue(m["signed"])
        self.assertEqual(fwm.flash_file(self.tmp / "fw", "0.40.1", "bootloader.bin"), d / "flash" / "bootloader.bin")
        self.assertIsNone(fwm.flash_file(self.tmp / "fw", "../x", "bootloader.bin"))
        self.assertIsNone(fwm.flash_file(self.tmp / "fw", "0.40.1", "meta.json"))
        # zweiter Abruf: nichts Neues
        n = len(src.seen)
        st = run_fetch(self.fw, src)
        self.assertEqual(len(src.seen), n + 1)

    def test_release_without_firmware(self):
        st = run_fetch(self.fw, FakeSource(files={}))
        self.assertEqual(st["error"], "")
        self.assertFalse(st["release_has_firmware"])
        self.assertIsNone(fwm.flash_manifest(self.tmp / "fw"))

    def test_too_big_and_broken(self):
        st = run_fetch(self.fw, FakeSource(sizes={"owui-ink.bin": 0x600000}))
        self.assertIn("zu groß", st["error"])
        files = dict(FILES, **{"flasher_args.json": b"{kaputt"})
        st = run_fetch(self.fw, FakeSource(files=files))
        self.assertTrue(st["error"])
        self.assertEqual([p.name for p in (self.tmp / "fw").iterdir() if not p.name.startswith(".probe")], [])
        st = run_fetch(self.fw, FakeSource(version="1.0; rm"))
        self.assertIn("Version", st["error"])

    def test_source_errors(self):
        st = run_fetch(self.fw, lambda req: httpx.Response(401))
        self.assertIn("401", st["error"])

        def boom(req):
            raise httpx.ConnectError("weg")
        st = run_fetch(self.fw, boom)
        self.assertIn("nicht erreichbar", st["error"])

    @unittest.skipIf(os.geteuid() == 0, "root darf überall schreiben")
    def test_read_only(self):
        (self.tmp / "fw").mkdir()
        os.chmod(self.tmp / "fw", stat.S_IRUSR | stat.S_IXUSR)
        self.addCleanup(os.chmod, self.tmp / "fw", stat.S_IRWXU)
        st = run_fetch(self.fw, FakeSource())
        self.assertIn("schreibgeschützt", st["error"])

    def test_prune_keeps_two_and_manual(self):
        for v in ("0.38.0", "0.39.0"):
            run_fetch(self.fw, FakeSource(version=v))
        manual = self.tmp / "fw" / "0.10.0"
        manual.mkdir()
        (manual / "owui-ink.bin").write_bytes(b"x")
        run_fetch(self.fw, FakeSource(version="0.40.1"))
        self.assertEqual(sorted(p.name for p in (self.tmp / "fw").iterdir()), ["0.10.0", "0.39.0", "0.40.1"])


class FirmwareApiTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.saved = (main.FIRMWARE_DIR, main.firmware.dir, main.DEVICE_REPORT_FILE, main.DEVICES_FILE)
        main.FIRMWARE_DIR = self.tmp / "fw"
        main.firmware.dir = main.FIRMWARE_DIR
        main.DEVICE_REPORT_FILE = self.tmp / "report.json"
        main.DEVICES_FILE = self.tmp / "devices.json"
        main._devices_cache["mtime"] = None
        self.c = TestClient(main.app)

    def tearDown(self):
        main.FIRMWARE_DIR, main.firmware.dir, main.DEVICE_REPORT_FILE, main.DEVICES_FILE = self.saved
        main._devices_cache["mtime"] = None

    def test_endpoints(self):
        H = {"X-OWUI-Ink": "1"}
        self.assertEqual(self.c.get("/api/flash/manifest").status_code, 404)
        self.assertIsNone(self.c.get("/api/firmware").json()["latest"])
        # Abruf über den Hub-Endpunkt (Quelle nachgebaut)
        src = FakeSource()
        real = httpx.AsyncClient
        httpx.AsyncClient = lambda *a, **k: real(transport=httpx.MockTransport(src))
        try:
            self.assertEqual(self.c.post("/api/firmware/fetch").status_code, 403)   # ohne Header
            st = self.c.post("/api/firmware/fetch", headers=H).json()
        finally:
            httpx.AsyncClient = real
        self.assertEqual(st["fetched"], "0.40.1", st)
        self.assertEqual(self.c.get("/api/ota/manifest").json()["version"], "0.40.1")
        m = self.c.get("/api/flash/manifest").json()
        self.assertEqual(len(m["parts"]), 4)
        r = self.c.get(m["parts"][0]["url"])
        self.assertEqual(r.content, FILES["bootloader.bin"])
        self.assertEqual(self.c.get("/api/flash/0.40.1/owui-ink.bin.sig").status_code, 404)
        # Gerät meldet eine ältere Version
        main.DEVICE_REPORT_FILE.write_text(json.dumps({"at": 5, "version": "0.39.0"}))
        info = self.c.get("/api/firmware").json()
        self.assertEqual(info["latest"]["version"], "0.40.1")
        self.assertTrue(info["flash"])
        self.assertEqual([(d["version"], d["current"]) for d in info["devices"]], [("0.39.0", False)])


if __name__ == "__main__":
    unittest.main()
