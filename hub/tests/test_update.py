"""Update-Prüfung gegen GitHub oder ein eigenes Gitea (python3 -m unittest discover -s hub/tests)."""
import asyncio
import os
import sys
import tempfile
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


if __name__ == "__main__":
    unittest.main()
