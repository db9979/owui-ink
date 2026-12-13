"""Praxistest gegen den Mock-Server (mit Schlüsselprüfung)."""
import asyncio
import socket
import subprocess
import sys
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from app.selftest import measure_speed, run_checks  # noqa: E402

MOCK = Path(__file__).resolve().parents[2] / "tools" / "mock_owui" / "mock_owui.py"


def _free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class SelftestTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.port = _free_port()
        cls.proc = subprocess.Popen([sys.executable, str(MOCK), "--host", "127.0.0.1", "--port", str(cls.port),
                                     "--key", "sk-richtig", "--token-delay", "0"], stdout=subprocess.DEVNULL)
        for _ in range(50):
            try:
                socket.create_connection(("127.0.0.1", cls.port), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)
        cls.url = f"http://127.0.0.1:{cls.port}"

    @classmethod
    def tearDownClass(cls):
        cls.proc.terminate()
        cls.proc.wait(5)

    def test_all_good(self):
        res = asyncio.run(run_checks(self.url, "sk-richtig", ask=True))
        by = {c["id"]: c for c in res["checks"]}
        self.assertTrue(res["ok"], res)
        for k in ("reachable", "key", "models", "stt", "tts", "chats", "notes", "ask"):
            self.assertTrue(by[k]["ok"], (k, by[k]))
        self.assertIn("OK", by["ask"]["detail"] + "OK")
        self.assertTrue(res["models"])

    def test_speed(self):
        models = asyncio.run(run_checks(self.url, "sk-richtig"))["models"]
        rows = asyncio.run(measure_speed(self.url, "sk-richtig", [models[0]["id"], "gibt-es-nicht"]))
        self.assertEqual(len(rows), 2)
        self.assertTrue(rows[0]["ok"], rows[0])
        self.assertIsNotNone(rows[0]["first_ms"])
        self.assertGreaterEqual(rows[0]["total_ms"], rows[0]["first_ms"])
        self.assertGreater(rows[0]["chars"], 0)
        bad = asyncio.run(measure_speed(self.url, "sk-falsch", [models[0]["id"]]))
        self.assertFalse(bad[0]["ok"])
        self.assertIn("401", bad[0]["detail"])

    def test_speed_tool_call_is_not_a_failure(self):
        import httpx
        sse = ('data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"name":"kiwix_suchen","arguments":""}}]}}]}\n\n'
               'data: [DONE]\n\n')
        client = httpx.AsyncClient(transport=httpx.MockTransport(
            lambda req: httpx.Response(200, text=sse, headers={"content-type": "text/event-stream"})))
        rows = asyncio.run(measure_speed("http://x", "sk", ["sprachassistent"], client=client))
        self.assertIsNone(rows[0]["ok"])
        self.assertIn("kiwix_suchen", rows[0]["detail"])

    def test_wrong_key(self):
        res = asyncio.run(run_checks(self.url, "sk-falsch"))
        self.assertFalse(res["ok"])
        self.assertEqual(res["checks"][-1]["id"], "key")
        self.assertFalse(res["checks"][-1]["ok"])
        self.assertNotIn("sk-falsch", str(res))

    def test_unreachable(self):
        res = asyncio.run(run_checks(f"http://127.0.0.1:{_free_port()}", "x"))
        self.assertFalse(res["ok"])
        self.assertEqual([c["id"] for c in res["checks"]], ["reachable"])


if __name__ == "__main__":
    unittest.main()
