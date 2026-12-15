"""Mitteilungen: Automationen, Kanäle und Posteingang aus OpenWebUI (python3 -m unittest discover -s hub/tests)."""
import asyncio
import json
import os
import sys
import tempfile
import time
import unittest
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
os.environ["OWUI_INK_INBOX"] = "0"  # keine Hintergrundschleife im Test
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import httpx  # noqa: E402
from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402
from app.inbox import Inbox, in_quiet  # noqa: E402

NS = 1_000_000_000
ME = "u-me"


class FakeOwui:
    """Nachbau der OpenWebUI-0.14-Endpunkte, die der Hub abfragt."""

    def __init__(self):
        now = int(time.time())
        self.automations = [{"id": "a1", "name": "Morgen-Briefing",
                             "last_run": {"id": "r1", "chat_id": "chat-1", "status": "success",
                                          "output": None, "created_at": (now - 60) * NS}}]
        self.chats = {"chat-1": {"id": "chat-1", "chat": {"history": {"currentId": "m2", "messages": {
            "m1": {"id": "m1", "role": "user", "content": "Briefing"},
            "m2": {"id": "m2", "role": "assistant", "content": "Guten Morgen! Heute 12 Grad."}}}}}}
        self.channels = [{"id": "ch1", "name": "familie", "type": None, "last_message_at": now * NS},
                         {"id": "ch2", "name": "arbeit", "type": None, "last_message_at": now * NS}]
        self.messages = {"ch1": [], "ch2": []}
        self.inbox = []
        self.inbox_enabled = True
        self.posted = []
        self.patched = []

    def add_message(self, cid, mid, user_id, name, text, parent=None):
        t = int(time.time() * NS) + len(self.messages[cid]) + 1
        self.messages[cid].insert(0, {"id": mid, "user_id": user_id, "content": text, "created_at": t,
                                      "parent_id": parent, "user": {"id": user_id, "name": name}})
        for ch in self.channels:
            if ch["id"] == cid:
                ch["last_message_at"] = t

    def handler(self, req: httpx.Request) -> httpx.Response:
        p = req.url.path
        if req.headers.get("authorization") != "Bearer sk-test":
            return httpx.Response(401)
        if p == "/api/v1/auths/":
            return httpx.Response(200, json={"id": ME, "name": "Ich"})
        if p == "/api/v1/automations/list":
            return httpx.Response(200, json={"items": self.automations, "total": len(self.automations)})
        if p.startswith("/api/v1/chats/"):
            c = self.chats.get(p.rsplit("/", 1)[1])
            return httpx.Response(200, json=c) if c else httpx.Response(404)
        if p == "/api/v1/channels/":
            return httpx.Response(200, json=self.channels)
        if p.endswith("/messages/post"):
            cid = p.split("/")[4]
            body = json.loads(req.content)
            self.posted.append((cid, body))
            return httpx.Response(200, json={"id": "new-1", **body})
        if p.endswith("/messages"):
            cid = p.split("/")[4]
            return httpx.Response(200, json=self.messages[cid][: int(req.url.params.get("limit", 50))])
        if p == "/api/v1/notifications/inbox":
            if not self.inbox_enabled:
                return httpx.Response(404)
            return httpx.Response(200, json={"items": self.inbox, "next_cursor": None})
        if p.startswith("/api/v1/notifications/inbox/") and req.method == "PATCH":
            self.patched.append(p.rsplit("/", 1)[1])
            return httpx.Response(200, json={})
        return httpx.Response(404)


class InboxTest(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.inbox = Inbox(self.dir)
        self.owui = FakeOwui()

    def poll(self):
        async def run():
            async with httpx.AsyncClient(transport=httpx.MockTransport(self.owui.handler)) as c:
                return await self.inbox.poll(c, "http://owui", "sk-test")
        return asyncio.run(run())

    def test_automation_run_becomes_item_once(self):
        self.assertEqual(self.poll(), 1)
        items = self.inbox.view()["items"]
        self.assertEqual(items[0]["kind"], "automation")
        self.assertEqual(items[0]["title"], "Morgen-Briefing")
        self.assertIn("12 Grad", items[0]["text"])
        self.assertEqual(items[0]["chat_id"], "chat-1")
        self.assertEqual(self.poll(), 0)  # nichts doppelt
        # neuer Lauf am nächsten Morgen
        self.owui.automations[0]["last_run"] = {"id": "r2", "chat_id": "chat-1", "status": "success",
                                                "created_at": int(time.time()) * NS}
        self.assertEqual(self.poll(), 1)
        self.assertEqual(len(self.inbox.view()["items"]), 2)

    def test_old_or_failed_runs_are_skipped(self):
        self.owui.automations[0]["last_run"]["created_at"] = (int(time.time()) - 3 * 86400) * NS
        self.assertEqual(self.poll(), 0)  # beim ersten Blick zu alt
        self.owui.automations[0]["last_run"] = {"id": "r9", "status": "error", "created_at": int(time.time()) * NS}
        self.assertEqual(self.poll(), 0)  # Fehler kommen über den Posteingang

    def test_channels_only_selected_and_not_own(self):
        self.inbox.save_settings({"automations": False, "channel_ids": ["ch1"]})
        self.assertEqual(self.poll(), 0)  # neu gewählt: nichts nachholen
        self.owui.add_message("ch1", "m1", "u-anna", "Anna", "Essen um sieben?")
        self.owui.add_message("ch1", "m2", ME, "Ich", "Ja!")
        self.owui.add_message("ch2", "m3", "u-bob", "Bob", "Meeting verschoben")
        self.assertEqual(self.poll(), 1)
        item = self.inbox.view()["items"][0]
        self.assertEqual((item["title"], item["from"], item["text"]), ("#familie", "Anna", "Essen um sieben?"))
        self.assertEqual(item["msg_id"], "m1")
        self.assertEqual(self.poll(), 0)

    def test_inbox_items_and_disabled(self):
        self.inbox.save_settings({"automations": False})
        self.owui.inbox = [{"id": "n1", "event_type": "calendar.alert_triggered", "created_at": str(time.time_ns()),
                            "read_at": None, "title": "Zahnarzt", "preview": "", "actor": None,
                            "data": {"start_at": 1}, "resource_type": None, "object_type": None}]
        self.assertEqual(self.poll(), 1)
        self.assertEqual(self.inbox.view()["items"][0]["title"], "Termin: Zahnarzt")
        self.assertEqual(self.poll(), 0)
        self.owui.inbox_enabled = False
        self.assertEqual(self.poll(), 0)
        self.assertEqual(self.inbox.last_error, "")

    def test_rev_and_read(self):
        self.poll()
        v = self.inbox.view()
        self.assertEqual(v["unread"], 1)
        self.assertIsNone(self.inbox.view(v["rev"]))
        self.inbox.mark_read(v["items"][0]["id"])
        v2 = self.inbox.view(v["rev"])
        self.assertEqual(v2["unread"], 0)

    def test_quiet_hours(self):
        import datetime
        s = {"quiet_from": "22:00", "quiet_to": "07:00"}
        self.assertTrue(in_quiet(s, datetime.datetime(2026, 1, 1, 23, 30)))
        self.assertTrue(in_quiet(s, datetime.datetime(2026, 1, 1, 6, 59)))
        self.assertFalse(in_quiet(s, datetime.datetime(2026, 1, 1, 7, 0)))
        self.assertFalse(in_quiet({}, datetime.datetime(2026, 1, 1, 23, 0)))


class InboxApiTest(unittest.TestCase):
    def setUp(self):
        self.owui = FakeOwui()
        self.saved = (main.OWUI_URL, main.DEVICE_API_KEY, main.OWUI_API_KEY, httpx.AsyncClient, main.INBOX)
        real = httpx.AsyncClient
        main.OWUI_URL, main.DEVICE_API_KEY, main.OWUI_API_KEY = "http://owui", "", "sk-test"
        main.INBOX = Inbox(Path(tempfile.mkdtemp()))
        main._inbox_state["key"] = ""
        main._inbox_state["lock"] = None
        httpx.AsyncClient = lambda **kw: real(transport=httpx.MockTransport(self.owui.handler), **kw)
        self.c = TestClient(main.app)
        self.h = {"X-OWUI-Ink": "1"}

    def tearDown(self):
        main.OWUI_URL, main.DEVICE_API_KEY, main.OWUI_API_KEY, httpx.AsyncClient, main.INBOX = self.saved
        main._inbox_state["key"] = ""

    def test_device_flow_read_and_reply(self):
        self.c.put("/api/inbox/settings", headers=self.h, json={"channel_ids": ["ch1"]})
        self.assertEqual(self.c.post("/api/inbox/poll", headers=self.h).json()["new"], 1)  # Briefing
        self.owui.add_message("ch1", "m1", "u-anna", "Anna", "Kommst du?")
        self.owui.inbox = [{"id": "n7", "event_type": "system.announcement", "created_at": str(time.time_ns()),
                            "read_at": None, "title": "", "preview": "", "actor": None,
                            "data": {"message": "Wartung heute Nacht"}, "resource_type": None, "object_type": None}]
        self.assertEqual(self.c.post("/api/inbox/poll", headers=self.h).json()["new"], 2)
        r = self.c.get("/api/device/inbox", headers=self.h)
        self.assertEqual(r.status_code, 200)
        v = r.json()
        self.assertEqual(v["unread"], 3)
        self.assertEqual(self.c.get(f"/api/device/inbox?since={v['rev']}", headers=self.h).status_code, 304)
        self.assertEqual(self.c.get("/api/device/inbox").status_code, 403)
        # gelesen: Posteingang wird in OpenWebUI mitmarkiert
        self.assertEqual(self.c.post("/api/device/inbox/n:n7/read", headers=self.h).status_code, 200)
        self.assertEqual(self.owui.patched, ["n7"])
        # Antwort im Kanal landet im Thread der Nachricht
        r = self.c.post("/api/device/inbox/c:m1/reply", headers=self.h, json={"text": "Bin unterwegs"})
        self.assertEqual(r.status_code, 200, r.text)
        self.assertEqual(self.owui.posted, [("ch1", {"content": "Bin unterwegs", "parent_id": "m1"})])
        # Briefing: Antwort nur im Chat
        self.assertEqual(self.c.post("/api/device/inbox/a:r1/reply", headers=self.h, json={"text": "x"}).status_code, 409)
        self.assertEqual(self.c.get(f"/api/device/inbox?since={v['rev']}", headers=self.h).json()["unread"], 1)

    def test_admin_lists_channels(self):
        d = self.c.get("/api/inbox").json()
        self.assertEqual([c["name"] for c in d["channels"]], ["familie", "arbeit"])
        self.assertTrue(d["settings"]["automations"])

    def test_device_key_is_used_for_polling(self):
        self.c.get("/api/device/inbox", headers={**self.h, "X-OWUI-Key": "sk-other"})
        self.assertEqual(main._inbox_key(), "sk-other")


if __name__ == "__main__":
    unittest.main()
