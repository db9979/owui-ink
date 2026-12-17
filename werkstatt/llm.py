"""Modell-Verbindung der Werkstatt: OpenWebUI-Adresse, Modell und Schlüssel.

Werte aus dem Hub (Datei llm.json im Datenordner, nur für den Dienst lesbar) gehen vor den Stack-Variablen
WERKSTATT_LLM_URL / WERKSTATT_MODEL / WERKSTATT_LLM_KEY(_FILE). Der Agent (opencode) bekommt die wirksamen Werte beim
Start; entrypoint.sh startet ihn neu, sobald sich die Datei ändert.

Aufruf als Skript (entrypoint.sh, als root): gibt Adresse, Modell und Schlüssel NUL-getrennt aus.
"""
from __future__ import annotations

import json
import os
import sys
import time
from pathlib import Path
from urllib.parse import urlparse

DATA = Path(os.environ.get("WERKSTATT_DATA", "/data/werkstatt"))
FIELDS = ("url", "model", "key")


def path() -> Path:
    return DATA / "llm.json"


def _env_key() -> str:
    f = os.environ.get("WERKSTATT_LLM_KEY_FILE", "")
    if f:
        try:
            k = Path(f).read_text().strip()
            if k:
                return k
        except OSError:
            pass
    return os.environ.get("WERKSTATT_LLM_KEY", "").strip()


def stack() -> dict:
    return {"url": os.environ.get("WERKSTATT_LLM_URL", "").strip(), "model": os.environ.get("WERKSTATT_MODEL", "").strip(),
            "key": _env_key()}


def saved() -> dict:
    try:
        d = json.loads(path().read_text())
        return {k: str(d.get(k) or "").strip() for k in FIELDS}
    except (OSError, ValueError):
        return {k: "" for k in FIELDS}


def effective() -> dict:
    s, w = stack(), saved()
    out = {k: w[k] or s[k] for k in FIELDS}
    out["source"] = {k: ("hub" if w[k] else "stack" if s[k] else "") for k in FIELDS}
    return out


def norm_url(url: str) -> str:
    return url.strip().rstrip("/")


def check_url(url: str) -> str | None:
    u = urlparse(url)
    if u.scheme not in ("http", "https") or not u.netloc:
        return "Adresse muss mit http:// oder https:// beginnen"
    if any(c.isspace() for c in url):
        return "Adresse enthält Leerzeichen"
    return None


def same_host(a: str, b: str) -> bool:
    pa, pb = urlparse(a), urlparse(b)
    return (pa.scheme, pa.netloc.lower()) == (pb.scheme, pb.netloc.lower())


def save(values: dict) -> None:
    """values: url/model/key; leer = Wert aus dem Stack. Datei nur für den Dienst lesbar."""
    d = {k: str(values.get(k) or "").strip() for k in FIELDS}
    d["updated"] = int(time.time())
    p = path()
    tmp = p.with_suffix(".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(d, f)
    os.chmod(tmp, 0o600)
    os.replace(tmp, p)


def reset() -> None:
    try:
        path().unlink()
    except FileNotFoundError:
        pass


if __name__ == "__main__":
    e = effective()
    sys.stdout.write("\0".join([e["url"], e["model"], e["key"]]) + "\0")
