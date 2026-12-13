"""Relay: der Hub liest einen laufenden OpenWebUI-Lauf mit und schickt dem Gerät jede Änderung als SSE."""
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


def chat(content, done=False, extra=None):
    msg = {"id": "m1", "role": "assistant", "content": content, "done": done, **(extra or {})}
    other = {"id": "u1", "role": "user", "content": "x" * 5000}  # Verlauf geht nicht ans Gerät
    return {"id": "c1", "title": "Himmel", "chat": {"history": {"messages": {"u1": other, "m1": msg}}}}


class LiveTest(unittest.TestCase):
    def setUp(self):
        self.saved = (main.OWUI_URL, main.OWUI_API_KEY, main.HUB_PASSWORD, main._device_client,
                      main.LIVE_POLL_S, main.LIVE_FOLLOWUP_WAIT_S)
        main.OWUI_URL, main.OWUI_API_KEY, main.HUB_PASSWORD = "http://owui.test", "sk-hub", ""
        main.LIVE_POLL_S, main.LIVE_FOLLOWUP_WAIT_S = 0.0, 0.2
        self.seen_keys = []
        self.states = [chat("Wegen"), chat("Wegen"), chat("Wegen der Streuung."),
                       chat("Wegen der Streuung.", True), chat("Wegen der Streuung.", True, {"followUps": ["Und abends?"]})]

        def handler(req: httpx.Request):
            self.seen_keys.append(req.headers.get("authorization"))
            if not req.url.path.endswith("/api/v1/chats/c1"):
                return httpx.Response(404, json={"detail": "nope"})
            state = self.states.pop(0) if len(self.states) > 1 else self.states[0]
            return httpx.Response(200, json=state)

        main._device_client = httpx.AsyncClient(transport=httpx.MockTransport(handler))
        self.c = TestClient(main.app)

    def tearDown(self):
        (main.OWUI_URL, main.OWUI_API_KEY, main.HUB_PASSWORD, main._device_client,
         main.LIVE_POLL_S, main.LIVE_FOLLOWUP_WAIT_S) = self.saved

    def events(self, text):
        out = []
        for block in text.strip().split("\n\n"):
            ev, data = "", ""
            for line in block.split("\n"):
                if line.startswith("event: "):
                    ev = line[7:]
                elif line.startswith("data: "):
                    data = line[6:]
            out.append((ev, json.loads(data)))
        return out

    def test_streams_changes_until_follow_ups(self):
        r = self.c.get("/api/device/live?chat=c1&msg=m1", headers={"X-OWUI-Ink": "1", "X-OWUI-Key": "sk-dev"})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertTrue(r.headers["content-type"].startswith("text/event-stream"))
        evs = self.events(r.text)
        contents = [d["chat"]["history"]["messages"]["m1"]["content"] for e, d in evs if not e]
        self.assertEqual(contents, ["Wegen", "Wegen der Streuung.", "Wegen der Streuung.", "Wegen der Streuung."])
        self.assertEqual(evs[-1][0], "end")
        last = [d for e, d in evs if not e][-1]
        self.assertEqual(last["chat"]["history"]["messages"]["m1"]["followUps"], ["Und abends?"])
        self.assertNotIn("u1", last["chat"]["history"]["messages"])  # nur die laufende Nachricht
        self.assertEqual(last["title"], "Himmel")
        self.assertEqual(set(self.seen_keys), {"Bearer sk-dev"})  # Schlüssel des Geräts, nicht des Hubs

    def test_done_without_follow_ups_ends_after_wait(self):
        self.states = [chat("Fertig.", True)]
        r = self.c.get("/api/device/live?chat=c1&msg=m1", headers={"X-OWUI-Ink": "1", "X-OWUI-Key": "hub"})
        evs = self.events(r.text)
        self.assertEqual([e for e, _ in evs], ["", "end"])
        self.assertEqual(set(self.seen_keys), {"Bearer sk-hub"})

    def test_rejects_bad_input(self):
        self.assertEqual(self.c.get("/api/device/live?chat=c1&msg=m1").status_code, 403)
        self.assertEqual(self.c.get("/api/device/live?chat=../x&msg=m1", headers={"X-OWUI-Ink": "1"}).status_code, 400)
        self.assertEqual(self.c.get("/api/device/live?chat=zz&msg=m1", headers={"X-OWUI-Ink": "1"}).status_code, 404)

    def test_big_message_asks_device_to_fetch(self):
        self.states = [chat("x" * 70000, True, {"followUps": ["a"]})]
        r = self.c.get("/api/device/live?chat=c1&msg=m1", headers={"X-OWUI-Ink": "1"})
        self.assertEqual([e for e, _ in self.events(r.text)], ["poll", "end"])


if __name__ == "__main__":
    unittest.main()
