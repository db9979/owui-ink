"""Firmware aus dem neuesten Release holen (für OTA und den Web-Flasher).

Die CI (.gitea/workflows/images.yml) hängt an jedes Release die Firmware-Dateien: das App-Image mit Signatur,
Bootloader, Partitionstabelle, otadata und flasher_args.json (Offsets). Der Hub lädt sie in sein
Firmware-Verzeichnis (<FIRMWARE_DIR>/<version>/), von dort holen Geräte ihr Update (/api/ota/manifest) und der
Web-Flasher die Dateien zum Flashen per USB (/api/flash/manifest).

Der Hub prüft Größe und Namen; die Signatur prüft das Gerät selbst (docs/updates.md).
"""
from __future__ import annotations

import json
import re
import shutil
import time
from pathlib import Path
from urllib.parse import urlsplit

import httpx

# Name → Höchstgröße. owui-ink.bin muss in die Update-Partition passen (partitions.csv: 0x500000).
ASSETS = {"owui-ink.bin": 0x500000, "owui-ink.bin.sig": 4096, "bootloader.bin": 0x10000,
          "partition-table.bin": 0x1000, "ota_data_initial.bin": 0x4000, "flasher_args.json": 0x4000}
FLASH_FILES = ("bootloader.bin", "partition-table.bin", "ota_data_initial.bin")   # neben owui-ink.bin
VERSION_RE = re.compile(r"^\d{1,4}\.\d{1,4}\.\d{1,4}$")
KEEP = 2   # so viele automatisch geholte Versionen bleiben


def version_key(v: str) -> tuple:
    return tuple(int(p) if p.isdigit() else 0 for p in v.split("."))


class FirmwareFetcher:
    def __init__(self, fw_dir: Path, releases_url: str, headers: dict, source_host: str):
        self.dir = Path(fw_dir)
        self.releases_url = releases_url
        self.headers = headers            # inkl. Token für ein privates Repo – nur an die Quelle selbst
        self.source_host = source_host
        self.state = {"last_check": 0, "error": "", "release": "", "release_has_firmware": None, "fetched": ""}

    # ---------------------------------------------------------------- Ablage
    def writable(self) -> bool:
        try:
            self.dir.mkdir(parents=True, exist_ok=True)
            probe = self.dir / ".probe"
            probe.write_text("x")
            probe.unlink()
            return True
        except OSError:
            return False

    def complete(self, version: str) -> bool:
        return (self.dir / version / "owui-ink.bin").is_file() and (self.dir / version / "meta.json").is_file()

    def prune(self) -> None:
        auto = []
        for d in self.dir.iterdir() if self.dir.is_dir() else []:
            try:
                meta = json.loads((d / "meta.json").read_text())
            except (OSError, ValueError):
                continue
            if meta.get("auto") and VERSION_RE.match(d.name):
                auto.append(d)
        auto.sort(key=lambda d: version_key(d.name), reverse=True)
        for d in auto[KEEP:]:
            shutil.rmtree(d, ignore_errors=True)

    # ---------------------------------------------------------------- Abruf
    def _headers_for(self, url: str) -> dict:
        """Token nur an die Update-Quelle; Weiterleitungen (GitHub → Objektspeicher) bekommen keinen."""
        h = {k: v for k, v in self.headers.items() if k.lower() != "accept"}
        if urlsplit(url).hostname != self.source_host:
            h.pop("Authorization", None)
        return h

    async def _download(self, client: httpx.AsyncClient, url: str, dest: Path, limit: int) -> None:
        size = 0
        async with client.stream("GET", url, headers=self._headers_for(url), follow_redirects=True) as r:
            if r.status_code != 200:
                raise ValueError(f"{dest.name}: HTTP {r.status_code}")
            with open(dest, "wb") as f:
                async for chunk in r.aiter_bytes():
                    size += len(chunk)
                    if size > limit:
                        raise ValueError(f"{dest.name} ist zu groß")
                    f.write(chunk)
        if size == 0:
            raise ValueError(f"{dest.name} ist leer")

    async def fetch(self, client: httpx.AsyncClient) -> dict:
        """Neueste Release-Firmware holen, falls noch nicht da. Gibt den Zustand zurück."""
        st = self.state
        st["last_check"] = int(time.time())
        st["error"] = ""
        try:
            r = await client.get(self.releases_url, headers=self.headers, follow_redirects=False)
            if r.status_code != 200:
                raise ValueError(f"Release-Abfrage: HTTP {r.status_code}"
                                 + (" – privates Repo? OWUI_INK_UPDATE_TOKEN setzen" if r.status_code in (401, 403) else ""))
            rel = r.json()
            version = str(rel.get("tag_name") or "").lstrip("v")
            if not VERSION_RE.match(version):
                raise ValueError(f"Unerwartete Version im Release: {version[:20]!r}")
            st["release"] = version
            assets = {a.get("name"): a for a in rel.get("assets") or [] if isinstance(a, dict)}
            st["release_has_firmware"] = "owui-ink.bin" in assets
            if not st["release_has_firmware"]:
                return st   # Release ohne Firmware (CI ohne Firmware-Build): kein Fehler
            if self.complete(version):
                return st
            if not self.writable():
                raise ValueError(f"Firmware-Verzeichnis {self.dir} ist schreibgeschützt")
            part = self.dir / (".part-" + version)   # Punkt vorn: /api/ota/manifest übersieht halbe Downloads
            shutil.rmtree(part, ignore_errors=True)
            (part / "flash").mkdir(parents=True)
            try:
                for name, limit in ASSETS.items():
                    a = assets.get(name)
                    if a is None:
                        continue
                    if int(a.get("size") or 0) > limit:
                        raise ValueError(f"{name} ist zu groß")
                    url = str(a.get("browser_download_url") or "")
                    if not url.startswith(("https://", "http://")):
                        raise ValueError(f"{name}: keine Download-Adresse")
                    dest = part / ("flash/" + name if name in FLASH_FILES or name == "flasher_args.json" else name)
                    await self._download(client, url, dest, limit)
                if (part / "flash" / "flasher_args.json").is_file():
                    json.loads((part / "flash" / "flasher_args.json").read_text())   # muss lesbar sein
                (part / "meta.json").write_text(json.dumps(
                    {"notes": str(rel.get("body") or "")[:4000], "auto": True, "fetched": int(time.time()),
                     "source": urlsplit(self.releases_url).hostname}, ensure_ascii=False))
                final = self.dir / version
                shutil.rmtree(final, ignore_errors=True)
                part.replace(final)
            finally:
                shutil.rmtree(part, ignore_errors=True)
            st["fetched"] = version
            self.prune()
        except (httpx.HTTPError, ValueError, OSError) as e:
            st["error"] = str(e) if not isinstance(e, httpx.HTTPError) else f"Quelle nicht erreichbar ({type(e).__name__})"
        return st


def flash_manifest(fw_dir: Path) -> dict | None:
    """Neueste Version mit allen Dateien zum Flashen per USB (Offsets aus flasher_args.json)."""
    best = None
    for d in Path(fw_dir).iterdir() if Path(fw_dir).is_dir() else []:
        if VERSION_RE.match(d.name) and (d / "owui-ink.bin").is_file() and (d / "flash" / "flasher_args.json").is_file():
            if best is None or version_key(d.name) > version_key(best.name):
                best = d
    if best is None:
        return None
    args = json.loads((best / "flash" / "flasher_args.json").read_text())
    parts = []
    for off, path in (args.get("flash_files") or {}).items():
        name = Path(str(path)).name
        f = best / "owui-ink.bin" if name == "owui-ink.bin" else best / "flash" / name
        if name not in ASSETS or not f.is_file():
            raise ValueError(f"Datei fehlt: {name}")
        parts.append({"offset": int(str(off), 16) if str(off).startswith("0x") else int(off), "name": name,
                      "size": f.stat().st_size, "url": f"/api/flash/{best.name}/{name}"})
    parts.sort(key=lambda p: p["offset"])
    fs = args.get("flash_settings") or {}
    sig = best / "owui-ink.bin.sig"
    return {"version": best.name, "chip": (args.get("extra_esptool_args") or {}).get("chip", ""),
            "flash_mode": fs.get("flash_mode", "keep"), "flash_freq": fs.get("flash_freq", "keep"),
            "flash_size": fs.get("flash_size", "keep"), "signed": sig.is_file(), "parts": parts}


def flash_file(fw_dir: Path, version: str, name: str) -> Path | None:
    if not VERSION_RE.match(version) or name not in ASSETS or name == "owui-ink.bin.sig":
        return None
    f = Path(fw_dir) / version / (name if name == "owui-ink.bin" else "flash/" + name)
    return f if f.is_file() else None
