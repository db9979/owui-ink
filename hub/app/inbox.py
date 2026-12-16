"""Mitteilungen aus OpenWebUI für das Gerät: Automationen (z. B. Morgen-Briefing), Kanäle, Posteingang.

Der Hub fragt OpenWebUI regelmäßig ab (nur REST mit API-Schlüssel, kein Socket.IO) und führt einen
gemeinsamen Feed. Das Gerät holt nur diesen Feed (`GET /api/device/inbox?since=<rev>`, 304 ohne Änderung)
und spart so Akku und Anfragen. Siehe docs/bedienung.md („Mitteilungen“) und docs/api-compat.md.

Quellen (OpenWebUI 0.14):
- `GET /api/v1/automations/list` → je Automation `last_run` {id, chat_id, status, output, created_at (ns)}.
  Ein neuer erfolgreicher Lauf wird zur Mitteilung; der Text ist die letzte Antwort im Chat des Laufs
  (`GET /api/v1/chats/{chat_id}`) bzw. `output` bei Läufen, die in einen Kanal schreiben.
- `GET /api/v1/channels/` (mit `last_message_at`, ns) und `GET /api/v1/channels/{id}/messages?limit=`:
  neue Nachrichten anderer Nutzer in den im Hub gewählten Kanälen.
- `GET /api/v1/notifications/inbox?limit=`: ungelesene Einträge (Erwähnungen, Antworten, Termine,
  fehlgeschlagene Automationen, Ankündigungen). 404, wenn Benachrichtigungen ausgeschaltet sind.
"""
from __future__ import annotations

import datetime
import json
import logging
import re
import time
from pathlib import Path

import httpx

log = logging.getLogger("owui_ink.inbox")

MAX_ITEMS = 100
MAX_AGE_S = 14 * 86400
TEXT_MAX = 8000
FIRST_RUN_MAX_AGE_S = 24 * 3600   # beim ersten Blick auf eine Automation: letzten Lauf nur zeigen, wenn jung
CHANNEL_FETCH = 20
INBOX_FETCH = 30
DEFAULT_SETTINGS = {"automations": True, "channels": True, "inbox": True, "channel_ids": [],
                    "quiet_from": "", "quiet_to": ""}
EVENT_LABELS = {
    "comment.created": "Neuer Kommentar",
    "comment.replied": "Antwort auf deinen Kommentar",
    "comment.mentioned": "Erwähnung in einem Kommentar",
    "channel.mentioned": "Erwähnung im Kanal",
    "channel.replied": "Antwort im Kanal",
    "chat.mentioned": "Erwähnung im Chat",
    "calendar.alert_triggered": "Termin",
    "automation.run_failed": "Automation fehlgeschlagen",
    "task.assigned": "Aufgabe zugewiesen",
    "system.announcement": "Ankündigung",
}
HHMM = re.compile(r"^([01]\d|2[0-3]):[0-5]\d$")


def _ns_to_s(v) -> int:
    try:
        n = int(v)
    except (TypeError, ValueError):
        return int(time.time())
    return n // 1_000_000_000 if n > 10**12 else n


def _clip(text: str) -> str:
    text = (text or "").strip()
    return text if len(text) <= TEXT_MAX else text[:TEXT_MAX].rstrip() + " …"


def clean_settings(raw) -> dict:
    out = dict(DEFAULT_SETTINGS)
    if not isinstance(raw, dict):
        return out
    for k in ("automations", "channels", "inbox"):
        if k in raw:
            out[k] = bool(raw[k])
    ids = raw.get("channel_ids", out["channel_ids"])
    if isinstance(ids, list):
        out["channel_ids"] = [str(i)[:80] for i in ids if isinstance(i, str) and i][:50]
    for k in ("quiet_from", "quiet_to"):
        v = str(raw.get(k, out[k]) or "").strip()
        out[k] = v if HHMM.match(v) else ""
    return out


def in_quiet(settings: dict, now: datetime.datetime | None = None) -> bool:
    a, b = settings.get("quiet_from", ""), settings.get("quiet_to", "")
    if not (a and b) or a == b:
        return False
    t = (now or datetime.datetime.now()).strftime("%H:%M")
    return a <= t < b if a < b else (t >= a or t < b)  # über Mitternacht


def _last_answer(chat: dict) -> str:
    """Letzte Antwort im Chat (wie die Weboberfläche: history.currentId, sonst letzte Assistenten-Nachricht)."""
    c = chat.get("chat") if isinstance(chat.get("chat"), dict) else chat
    hist = c.get("history") or {}
    msgs = hist.get("messages") or {}
    m = msgs.get(hist.get("currentId") or "")
    if isinstance(m, dict) and m.get("role") == "assistant" and m.get("content"):
        return m["content"]
    for m in reversed(c.get("messages") or list(msgs.values())):
        if isinstance(m, dict) and m.get("role") == "assistant" and m.get("content"):
            return m["content"]
    return ""


class Inbox:
    """Feed auf der Platte (`inbox/feed.json`) plus Einstellungen (`settings/inbox.json`)."""

    def __init__(self, data_dir: Path, user_key: str = ""):
        """Ohne user_key: der Feed des Hubs (Hub-Schlüssel). Mit Konten: je Nutzer ein eigener Feed unter
        inbox/users/<user_key>/ – abgefragt mit dem OpenWebUI-Zugang dieser Person."""
        if user_key:
            base = Path(data_dir) / "inbox" / "users" / user_key
            self.feed_file, self.settings_file = base / "feed.json", base / "settings.json"
        else:
            self.feed_file = Path(data_dir) / "inbox" / "feed.json"
            self.settings_file = Path(data_dir) / "settings" / "inbox.json"
        self.last_poll = 0.0
        self.last_error = ""
        self.me = ""
        self.auth_failed = False   # letzte Runde: OpenWebUI hat den Zugang abgelehnt (401)

    # ---------------------------------------------------------------- Speicher
    def load(self) -> dict:
        try:
            d = json.loads(self.feed_file.read_text())
        except (OSError, ValueError):
            d = {}
        if not isinstance(d, dict):
            d = {}
        d.setdefault("rev", 0)
        d.setdefault("items", [])
        d.setdefault("cursor", {})
        for k, v in (("auto", {}), ("chan", {}), ("inbox_after", 0)):
            d["cursor"].setdefault(k, v)
        return d

    def save(self, d: dict) -> None:
        self.feed_file.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.feed_file.with_suffix(".tmp")
        tmp.write_text(json.dumps(d, ensure_ascii=False, indent=1))
        tmp.replace(self.feed_file)

    def settings(self) -> dict:
        try:
            return clean_settings(json.loads(self.settings_file.read_text()))
        except (OSError, ValueError):
            return dict(DEFAULT_SETTINGS)

    def save_settings(self, raw) -> dict:
        s = clean_settings(raw)
        self.settings_file.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.settings_file.with_suffix(".tmp")
        tmp.write_text(json.dumps(s, ensure_ascii=False, indent=1))
        tmp.replace(self.settings_file)
        return s

    # ---------------------------------------------------------------- Feed
    def _add(self, d: dict, item: dict) -> bool:
        if any(i["id"] == item["id"] for i in d["items"]):
            return False
        item.setdefault("read", False)
        d["items"].append(item)
        return True

    def _trim(self, d: dict) -> None:
        cutoff = time.time() - MAX_AGE_S
        items = [i for i in d["items"] if i.get("at", 0) >= cutoff]
        items.sort(key=lambda i: i.get("at", 0), reverse=True)
        d["items"] = items[:MAX_ITEMS]

    def view(self, since: int | None = None) -> dict | None:
        """Für das Gerät; None = unverändert seit `since`."""
        d = self.load()
        if since is not None and since == d["rev"]:
            return None
        s = self.settings()
        return {"rev": d["rev"], "unread": sum(1 for i in d["items"] if not i.get("read")),
                "quiet": in_quiet(s), "items": d["items"]}

    def mark_read(self, item_id: str) -> dict | None:
        d = self.load()
        for i in d["items"]:
            if i["id"] == item_id:
                if not i.get("read"):
                    i["read"] = True
                    d["rev"] += 1
                    self.save(d)
                return i
        return None

    def add_local(self, item: dict) -> bool:
        """Mitteilung des Hubs selbst (z. B. Zugang ungültig, Adresse gesperrt)."""
        d = self.load()
        item = {"kind": "hub", "from": "Hub", "at": int(time.time()), **item}
        item["text"] = _clip(item.get("text", ""))
        if not self._add(d, item):
            return False
        d["rev"] += 1
        self._trim(d)
        self.save(d)
        return True

    def find(self, item_id: str) -> dict | None:
        return next((i for i in self.load()["items"] if i["id"] == item_id), None)

    def clear(self) -> None:
        d = self.load()
        d["items"] = []
        d["rev"] += 1
        self.save(d)

    # ---------------------------------------------------------------- Abfrage
    async def poll(self, client: httpx.AsyncClient, base: str, key: str) -> int:
        """Eine Runde gegen OpenWebUI; gibt die Zahl neuer Mitteilungen zurück."""
        self.last_poll = time.time()
        self.auth_failed = False
        s = self.settings()
        d = self.load()
        h = {"Authorization": f"Bearer {key}"}
        new = 0
        errors = []
        if not self.me:
            try:
                r = await client.get(f"{base}/api/v1/auths/", headers=h)
                if r.status_code == 200:
                    self.me = str(r.json().get("id") or "")
            except (httpx.HTTPError, ValueError):
                pass
        for name, fn in (("automations", self._poll_automations), ("channels", self._poll_channels),
                         ("inbox", self._poll_inbox)):
            if not s.get(name):
                continue
            try:
                new += await fn(client, base, h, d, s)
            except (httpx.HTTPError, ValueError, KeyError, TypeError, AttributeError) as e:
                errors.append(f"{name}: {type(e).__name__}")
                log.warning("Mitteilungen %s: %s", name, e)
        self.last_error = ", ".join(errors)
        if new:
            d["rev"] += 1
        self._trim(d)
        self.save(d)
        return new

    async def _poll_automations(self, client, base, h, d, s) -> int:
        r = await client.get(f"{base}/api/v1/automations/list", headers=h)
        self.auth_failed |= r.status_code == 401
        if r.status_code in (401, 403, 404):
            return 0  # Automationen aus oder nicht erlaubt
        r.raise_for_status()
        cur = d["cursor"]["auto"]
        new = 0
        for a in (r.json() or {}).get("items") or []:
            run = a.get("last_run") or {}
            aid, rid = a.get("id"), run.get("id")
            if not (aid and rid) or cur.get(aid) == rid:
                continue
            first = aid not in cur
            cur[aid] = rid
            if run.get("status") != "success":
                continue  # Fehler meldet der Posteingang (automation.run_failed)
            at = _ns_to_s(run.get("created_at"))
            if first and time.time() - at > FIRST_RUN_MAX_AGE_S:
                continue
            chat_id = run.get("chat_id") or ""
            text = run.get("output") or ""
            if chat_id and not chat_id.startswith("channel:"):
                try:
                    c = await client.get(f"{base}/api/v1/chats/{chat_id}", headers=h)
                    if c.status_code == 200:
                        text = _last_answer(c.json()) or text
                except (httpx.HTTPError, ValueError):
                    pass
            item = {"id": f"a:{rid}", "kind": "automation", "title": a.get("name") or "Automation",
                    "text": _clip(text), "from": "", "at": at}
            if chat_id.startswith("channel:"):
                item["channel_id"] = chat_id.removeprefix("channel:")
            elif chat_id:
                item["chat_id"] = chat_id
            new += self._add(d, item)
        return new

    async def _poll_channels(self, client, base, h, d, s) -> int:
        wanted = set(s.get("channel_ids") or [])
        if not wanted:
            return 0
        r = await client.get(f"{base}/api/v1/channels/", headers=h)
        self.auth_failed |= r.status_code == 401
        if r.status_code in (401, 403, 404):
            return 0
        r.raise_for_status()
        cur = d["cursor"]["chan"]
        new = 0
        for ch in r.json() or []:
            cid = ch.get("id")
            if cid not in wanted:
                continue
            last = int(ch.get("last_message_at") or 0)
            seen = int(cur.get(cid, -1))
            if seen < 0:  # neu gewählt: ab jetzt, nichts nachholen
                cur[cid] = last
                continue
            if last <= seen:
                continue
            m = await client.get(f"{base}/api/v1/channels/{cid}/messages", headers=h,
                                 params={"limit": CHANNEL_FETCH})
            m.raise_for_status()
            msgs = sorted((x for x in m.json() or [] if int(x.get("created_at") or 0) > seen),
                          key=lambda x: int(x.get("created_at") or 0))
            name = ch.get("name") or "Kanal"
            if ch.get("type") == "dm":
                others = [u.get("name") for u in ch.get("users") or [] if u.get("id") != self.me]
                name = ", ".join(n for n in others if n) or name
            for msg in msgs:
                cur[cid] = max(int(cur[cid]), int(msg.get("created_at") or 0))
                if self.me and msg.get("user_id") == self.me:
                    continue
                if not (msg.get("content") or "").strip():
                    continue
                who = ((msg.get("user") or {}).get("name") or (msg.get("meta") or {}).get("model_name") or "")
                new += self._add(d, {"id": f"c:{msg['id']}", "kind": "channel",
                                     "title": ("Direktnachricht" if ch.get("type") == "dm" else "#" + name),
                                     "text": _clip(msg.get("content", "")), "from": who,
                                     "at": _ns_to_s(msg.get("created_at")), "channel_id": cid,
                                     "msg_id": msg["id"], "parent_id": msg.get("parent_id") or ""})
            cur[cid] = max(int(cur[cid]), last)
        return new

    async def _poll_inbox(self, client, base, h, d, s) -> int:
        r = await client.get(f"{base}/api/v1/notifications/inbox", headers=h, params={"limit": INBOX_FETCH})
        self.auth_failed |= r.status_code == 401
        if r.status_code in (401, 403, 404):
            return 0  # Benachrichtigungen in OpenWebUI aus
        r.raise_for_status()
        after = int(d["cursor"].get("inbox_after") or 0)
        newest = after
        new = 0
        known = {i["id"] for i in d["items"]}
        for n in (r.json() or {}).get("items") or []:
            created = int(n.get("created_at") or 0)
            newest = max(newest, created)
            if created <= after or n.get("read_at"):
                continue
            data = n.get("data") or {}
            if n.get("object_type") == "message" and f"c:{n.get('object_id')}" in known:
                continue  # dieselbe Kanalnachricht steht schon da
            label = EVENT_LABELS.get(n.get("event_type", ""), "Mitteilung")
            title = n.get("title") or ""
            if n.get("resource_type") == "channel" and title:
                title = "#" + title
            item = {"id": f"n:{n['id']}", "kind": "inbox", "title": f"{label}: {title}" if title else label,
                    "text": _clip(n.get("preview") or data.get("message") or ""),
                    "from": (n.get("actor") or {}).get("name") or "", "at": _ns_to_s(created),
                    "notif_id": n["id"]}
            if n.get("resource_type") == "channel":
                item["channel_id"] = n.get("resource_id") or ""
                if n.get("object_type") == "message":
                    item["msg_id"] = n.get("object_id") or ""
                    item["parent_id"] = data.get("parent_id") or ""
            if n.get("resource_type") == "chat":
                item["chat_id"] = n.get("resource_id") or ""
            new += self._add(d, item)
        d["cursor"]["inbox_after"] = newest
        return new

    # ---------------------------------------------------------------- Rückweg zu OpenWebUI
    async def forward_read(self, client, base: str, key: str, item: dict) -> None:
        if item.get("notif_id"):
            await client.patch(f"{base}/api/v1/notifications/inbox/{item['notif_id']}",
                               headers={"Authorization": f"Bearer {key}"})

    async def reply(self, client, base: str, key: str, item: dict, text: str) -> dict:
        cid = item.get("channel_id")
        if not cid:
            raise ValueError("Auf diese Mitteilung kann man nicht im Kanal antworten.")
        body = {"content": text}
        thread = item.get("parent_id") or item.get("msg_id")
        if thread:
            body["parent_id"] = thread
        r = await client.post(f"{base}/api/v1/channels/{cid}/messages/post",
                              headers={"Authorization": f"Bearer {key}"}, json=body)
        r.raise_for_status()
        return r.json() or {}

    async def channels(self, client, base: str, key: str) -> list[dict]:
        r = await client.get(f"{base}/api/v1/channels/", headers={"Authorization": f"Bearer {key}"})
        self.auth_failed |= r.status_code == 401
        if r.status_code in (401, 403, 404):
            return []
        r.raise_for_status()
        out = []
        for ch in r.json() or []:
            name = ch.get("name") or ""
            if ch.get("type") == "dm":
                name = ", ".join(u.get("name", "") for u in ch.get("users") or [] if u.get("id") != self.me) or name
            out.append({"id": ch.get("id"), "name": name, "type": ch.get("type") or "channel"})
        return out
