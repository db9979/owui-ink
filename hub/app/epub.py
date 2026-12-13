# SPDX-License-Identifier: MIT
"""EPUB → Kapitel als einfaches Markdown für das E-Ink-Gerät.

Das Gerät bekommt nur Text (Überschriften, Absätze, Listen, Hervorhebungen) – das hält den Speicherbedarf
klein und nutzt dieselbe Darstellung wie die Antworten. Nur Standardbibliothek: zipfile, xml.etree, html.parser.

Ideen und Aufbau angelehnt an bestehende ESP32-Reader (atomic14 diy-esp32-epub-reader, CrossPoint Reader,
rolling_epub): container.xml → OPF (Metadaten, Manifest, Spine) → XHTML je Spine-Eintrag, Titel aus nav/NCX.
Anders als dort wird hier im Hub umgewandelt, nicht auf dem Gerät.
"""
from __future__ import annotations

import posixpath
import re
import zipfile
from dataclasses import dataclass, field
from html.parser import HTMLParser
from io import BytesIO
from urllib.parse import unquote
from xml.etree import ElementTree as ET

MAX_EPUB_BYTES = 50 * 1024 * 1024        # Upload
MAX_UNPACKED = 200 * 1024 * 1024         # Summe der entpackten Größen (Zip-Bombe)
MAX_ENTRIES = 5000
MAX_CHAPTER_CHARS = 60_000               # längere Kapitel werden geteilt (Speicher am Gerät)
MIN_CHAPTER_CHARS = 40                   # leere Seiten (Cover, Leerseite) fallen weg


class EpubError(ValueError):
    pass


@dataclass
class Book:
    title: str = ""
    author: str = ""
    chapters: list[tuple[str, str]] = field(default_factory=list)  # (Titel, Markdown)


def _xml(data: bytes) -> ET.Element:
    # Keine eigenen Entitäten (Schutz vor Entity-Expansion); EPUB braucht sie nicht
    if b"<!ENTITY" in data:
        raise EpubError("XML mit eigenen Entitäten wird nicht gelesen")
    try:
        return ET.fromstring(data)
    except ET.ParseError as e:
        raise EpubError(f"XML ungültig: {e}") from e


def _local(tag: str) -> str:
    return tag.rsplit("}", 1)[-1]


def _find_all(el: ET.Element, name: str):
    return [e for e in el.iter() if _local(e.tag) == name]


def _text(el: ET.Element | None) -> str:
    return re.sub(r"\s+", " ", "".join(el.itertext())).strip() if el is not None else ""


class _MdWriter(HTMLParser):
    """Sehr einfacher XHTML → Markdown-Umwandler (nur was auf E-Ink lesbar ist)."""

    BLOCK = {"p", "div", "section", "article", "blockquote", "li", "h1", "h2", "h3", "h4", "h5", "h6", "tr", "dd", "dt",
             "figcaption", "pre"}
    SKIP = {"script", "style", "head", "title", "svg", "math", "nav"}

    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.blocks: list[str] = []
        self.cur: list[str] = []
        self.prefix = ""
        self.skip = 0
        self.list_depth = 0
        self.quote = 0
        self.first_heading = ""

    def _flush(self) -> None:
        text = re.sub(r"[ \t\r\n]+", " ", "".join(self.cur)).strip()
        text = re.sub(r"(?<!\*)\*\*\s*\*\*(?!\*)|(?<!\*)\*\s+\*(?!\*)", "", text)  # leere Hervorhebungen
        if text:
            if not self.prefix:
                text = text.lstrip("#>- ") or text  # Text, der wie Markdown aussieht, bleibt Text
            line = self.prefix + text
            if self.quote:
                line = "> " + line
            self.blocks.append(line)
            if self.prefix.startswith("#") and not self.first_heading:
                self.first_heading = text.replace("*", "")
        self.cur = []
        self.prefix = ""

    def handle_starttag(self, tag, attrs):
        if tag in self.SKIP:
            self.skip += 1
            return
        if self.skip:
            return
        if tag in self.BLOCK or tag in ("ul", "ol", "table"):
            self._flush()
        if tag in ("h1", "h2", "h3", "h4", "h5", "h6"):
            level = min(int(tag[1]), 3)
            self.prefix = "#" * level + " "
        elif tag == "li":
            self.prefix = "  " * max(0, self.list_depth - 1) + "- "
        elif tag in ("ul", "ol"):
            self.list_depth += 1
        elif tag == "blockquote":
            self.quote += 1
        elif tag == "br":
            self.cur.append(" ")
        elif tag == "hr":
            self._flush()
            self.blocks.append("---")
        elif tag in ("em", "i", "cite"):
            self.cur.append("*")
        elif tag in ("strong", "b"):
            self.cur.append("**")
        elif tag == "img":
            alt = dict(attrs).get("alt") or ""
            if alt.strip() and len(alt) < 200:
                self._flush()
                self.blocks.append(f"*[{alt.strip()}]*")

    def handle_endtag(self, tag):
        if tag in self.SKIP:
            self.skip = max(0, self.skip - 1)
            return
        if self.skip:
            return
        if tag in ("em", "i", "cite"):
            self.cur.append("*")
        elif tag in ("strong", "b"):
            self.cur.append("**")
        elif tag in ("ul", "ol"):
            self._flush()
            self.list_depth = max(0, self.list_depth - 1)
        elif tag == "blockquote":
            self._flush()
            self.quote = max(0, self.quote - 1)
        elif tag in self.BLOCK:
            self._flush()

    def handle_data(self, data):
        if not self.skip:
            self.cur.append(data)

    def markdown(self) -> str:
        self._flush()
        return "\n\n".join(self.blocks)


def xhtml_to_markdown(data: bytes) -> tuple[str, str]:
    """→ (Markdown, erste Überschrift)"""
    text = data.decode("utf-8", errors="replace")
    w = _MdWriter()
    w.feed(text)
    w.close()
    return w.markdown(), w.first_heading


def _split(title: str, md: str) -> list[tuple[str, str]]:
    if len(md) <= MAX_CHAPTER_CHARS:
        return [(title, md)]
    parts, cur, size = [], [], 0
    for block in md.split("\n\n"):
        if size + len(block) > MAX_CHAPTER_CHARS and cur:
            parts.append("\n\n".join(cur))
            cur, size = [], 0
        cur.append(block)
        size += len(block) + 2
    if cur:
        parts.append("\n\n".join(cur))
    return [(title if i == 0 else f"{title} ({i + 1})", p) for i, p in enumerate(parts)]


def parse_epub(data: bytes) -> Book:
    if len(data) > MAX_EPUB_BYTES:
        raise EpubError("Datei zu groß")
    try:
        z = zipfile.ZipFile(BytesIO(data))
    except zipfile.BadZipFile as e:
        raise EpubError("Keine EPUB-Datei (kein ZIP)") from e
    infos = z.infolist()
    if len(infos) > MAX_ENTRIES or sum(i.file_size for i in infos) > MAX_UNPACKED:
        raise EpubError("EPUB zu groß entpackt")
    names = {i.filename for i in infos}

    def read(name: str) -> bytes:
        if name not in names:
            raise EpubError(f"Fehlt im EPUB: {name}")
        return z.read(name)

    container = _xml(read("META-INF/container.xml"))
    roots = [e.get("full-path") for e in _find_all(container, "rootfile") if e.get("full-path")]
    if not roots:
        raise EpubError("container.xml ohne rootfile")
    opf_path = roots[0]
    opf_dir = posixpath.dirname(opf_path)
    opf = _xml(read(opf_path))

    def resolve(href: str) -> str:
        href = unquote(href.split("#", 1)[0])
        return posixpath.normpath(posixpath.join(opf_dir, href)) if opf_dir else posixpath.normpath(href)

    book = Book()
    meta = next(iter(_find_all(opf, "metadata")), None)
    if meta is not None:
        book.title = _text(next(iter(_find_all(meta, "title")), None))
        book.author = ", ".join(t for t in (_text(c) for c in _find_all(meta, "creator")) if t)

    manifest: dict[str, tuple[str, str, str]] = {}
    for item in _find_all(opf, "item"):
        if item.get("id") and item.get("href"):
            manifest[item.get("id")] = (resolve(item.get("href")), item.get("media-type", ""), item.get("properties", ""))

    # Kapiteltitel aus dem Inhaltsverzeichnis: EPUB 3 nav, sonst EPUB 2 NCX
    toc: dict[str, str] = {}
    nav = next((m for m in manifest.values() if "nav" in m[2].split()), None)
    try:
        if nav and nav[0] in names:
            nav_dir = posixpath.dirname(nav[0])
            for a in _find_all(_xml(read(nav[0])), "a"):
                href, label = a.get("href"), _text(a)
                if href and label:
                    toc.setdefault(posixpath.normpath(posixpath.join(nav_dir, unquote(href.split("#", 1)[0]))), label)
        spine_el = next(iter(_find_all(opf, "spine")), None)
        ncx_id = spine_el.get("toc") if spine_el is not None else None
        if not toc and ncx_id and ncx_id in manifest and manifest[ncx_id][0] in names:
            ncx_path = manifest[ncx_id][0]
            ncx_dir = posixpath.dirname(ncx_path)
            for point in _find_all(_xml(read(ncx_path)), "navPoint"):
                label = _text(next(iter(_find_all(point, "text")), None))
                content = next(iter(_find_all(point, "content")), None)
                if label and content is not None and content.get("src"):
                    src = unquote(content.get("src").split("#", 1)[0])
                    toc.setdefault(posixpath.normpath(posixpath.join(ncx_dir, src)), label)
    except EpubError:
        toc = {}  # kaputtes Inhaltsverzeichnis: Titel aus den Überschriften

    for ref in _find_all(opf, "itemref"):
        if ref.get("linear") == "no":
            continue
        item = manifest.get(ref.get("idref", ""))
        if not item or item[0] not in names or "html" not in item[1]:
            continue
        md, heading = xhtml_to_markdown(read(item[0]))
        if len(md.replace("#", "").strip()) < MIN_CHAPTER_CHARS:
            continue
        title = toc.get(item[0]) or heading or f"Kapitel {len(book.chapters) + 1}"
        book.chapters.extend(_split(title[:120], md))
    if not book.chapters:
        raise EpubError("Kein lesbarer Text im EPUB")
    if not book.title:
        book.title = book.chapters[0][0]
    return book
