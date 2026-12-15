"""IP-Sperre nach Fehlanmeldungen.

Nach FAIL_MAX Fehlversuchen (falsches Hub-Passwort, falsche OpenWebUI-Anmeldung, falscher Kopplungscode)
innerhalb von FAIL_WINDOW_S wird die Adresse für OWUI_INK_BLOCK_MINUTES gesperrt (Vorgabe 60).
Die Sperre gilt für den ganzen Hub und übersteht einen Neustart (settings/blocked.json).
Durchgelassen werden nur Anfragen mit gültigem Gerätetoken oder bestehender Sitzung,
damit gekoppelte Geräte hinter derselben Adresse (Heimnetz) weiterlaufen.

Die echte Adresse hinter einem Reverse-Proxy steht in X-Forwarded-For. Ihr wird nur geglaubt, wenn die
Verbindung von einem vertrauenswürdigen Proxy kommt (OWUI_INK_TRUSTED_PROXIES, Vorgabe: private Netze
und localhost; „none“ schaltet das ab).
"""
from __future__ import annotations

import ipaddress
import json
import os
import threading
import time
from pathlib import Path

FAIL_WINDOW_S = 15 * 60
FAIL_MAX = 5
DEFAULT_PROXIES = "127.0.0.0/8,::1/128,10.0.0.0/8,172.16.0.0/12,192.168.0.0/16,fc00::/7"


def block_minutes() -> int:
    try:
        return max(1, int(os.environ.get("OWUI_INK_BLOCK_MINUTES", "").strip() or 60))
    except ValueError:
        return 60


def _networks(spec: str) -> list:
    if spec.strip().lower() in ("none", "off", "aus"):
        return []
    nets = []
    for part in spec.split(","):
        part = part.strip()
        if part:
            try:
                nets.append(ipaddress.ip_network(part, strict=False))
            except ValueError:
                pass
    return nets


def _in(ip: str, nets: list) -> bool:
    try:
        a = ipaddress.ip_address(ip)
    except ValueError:
        return False
    return any(a.version == n.version and a in n for n in nets)


class IpBlock:
    def __init__(self, data_dir: Path):
        self.file = data_dir / "settings" / "blocked.json"
        self.fails: dict[str, list[float]] = {}
        self.lock = threading.Lock()
        self.proxies = _networks(os.environ.get("OWUI_INK_TRUSTED_PROXIES", "").strip() or DEFAULT_PROXIES)
        self.on_block = None   # Rückruf (ip, n) fürs Protokoll

    # ------------------------------------------------------------ Adresse
    def client_ip(self, peer: str, forwarded: str) -> str:
        """Von rechts nach links durch X-Forwarded-For, bis zur ersten Adresse, die kein eigener Proxy ist."""
        ip = peer or "?"
        if not forwarded or not _in(ip, self.proxies):
            return ip
        for hop in reversed([h.strip() for h in forwarded.split(",") if h.strip()]):
            try:
                ipaddress.ip_address(hop)
            except ValueError:
                break
            ip = hop
            if not _in(hop, self.proxies):
                break
        return ip

    # ------------------------------------------------------------ Sperrliste
    def _load(self) -> dict:
        try:
            d = json.loads(self.file.read_text())
            return d if isinstance(d, dict) else {}
        except (OSError, ValueError):
            return {}

    def _save(self, d: dict) -> None:
        self.file.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.file.with_suffix(".tmp")
        tmp.write_text(json.dumps(d, indent=1))
        tmp.replace(self.file)

    def blocked(self, ip: str) -> int:
        """Sekunden bis zur Freigabe, 0 = nicht gesperrt."""
        e = self._load().get(ip)
        left = int(e.get("until", 0) - time.time()) if isinstance(e, dict) else 0
        return max(0, left)

    def fail(self, ip: str, reason: str) -> bool:
        """Fehlversuch zählen; True, wenn die Adresse jetzt gesperrt ist."""
        now = time.time()
        with self.lock:
            lst = [t for t in self.fails.get(ip, []) if now - t < FAIL_WINDOW_S] + [now]
            self.fails[ip] = lst
            if len(lst) < FAIL_MAX:
                return False
            self.fails.pop(ip, None)
            d = {k: v for k, v in self._load().items() if isinstance(v, dict) and v.get("until", 0) > now}
            d[ip] = {"since": int(now), "until": int(now + block_minutes() * 60), "reason": reason[:40], "fails": len(lst)}
            self._save(d)
        if self.on_block:
            self.on_block(ip, reason)
        return True

    def listing(self) -> list[dict]:
        now = time.time()
        return sorted(({"ip": k, **v} for k, v in self._load().items()
                       if isinstance(v, dict) and v.get("until", 0) > now), key=lambda e: -e.get("since", 0))

    def unblock(self, ip: str) -> bool:
        with self.lock:
            self.fails.pop(ip, None)
            d = self._load()
            if ip not in d:
                return False
            d.pop(ip)
            self._save(d)
            return True
