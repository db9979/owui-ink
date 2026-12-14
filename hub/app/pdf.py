# SPDX-License-Identifier: MIT
"""PDF → Kapitel als einfaches Markdown für das E-Ink-Gerät (wie epub.py).

Das Gerät bekommt nur Text. Kapitel kommen aus den Lesezeichen der PDF (oberste Ebene); fehlen sie, wird
nach Seiten geteilt („Seiten 1–12“). Zeilenumbrüche innerhalb eines Absatzes werden zusammengeführt,
Silbentrennung am Zeilenende aufgehoben. Gescannte PDFs ohne Textebene werden abgelehnt (kein OCR).
Bibliothek: pypdf (BSD-3-Clause), reines Python.
"""
from __future__ import annotations

import logging
import re
from io import BytesIO

from .epub import MAX_CHAPTER_CHARS, Book, EpubError, _split

MAX_PAGES = 3000
PAGES_PER_PART = 12          # ohne Lesezeichen: so viele Seiten je Kapitel (höchstens)
MIN_TEXT_CHARS = 200         # weniger Text im ganzen Dokument: vermutlich gescannt

logging.getLogger("pypdf").setLevel(logging.ERROR)   # kaputte PDFs erzeugen sonst viele Warnungen


class PdfError(EpubError):
    pass


def _clean(s: str) -> str:
    return re.sub(r"[\x00-\x08\x0b\x0c\x0e-\x1f�]", "", s)


def _md_escape(line: str) -> str:
    # Zeilen, die das Gerät sonst als Überschrift, Liste oder Zitat liest
    if re.match(r"^(#{1,6}\s|>|[-*+]\s)", line):
        return "\\" + line
    m = re.match(r"^(\d+)([.)]\s)", line)   # „1. “ → „1\. “, sonst Aufzählung
    return f"{m.group(1)}\\{line[len(m.group(1)):]}" if m else line


def page_to_paragraphs(text: str) -> list[str]:
    """Rohtext einer Seite → Absätze. Kurze Zeilen und Satzenden vor Großbuchstaben beenden einen Absatz."""
    lines = [ln.strip() for ln in _clean(text).replace("\r", "\n").split("\n")]
    lengths = sorted(len(ln) for ln in lines if ln)
    if not lengths:
        return []
    typical = lengths[int(len(lengths) * 0.75)] if len(lengths) >= 4 else max(lengths)
    paras, cur = [], ""
    for ln in lines:
        if not ln:
            if cur:
                paras.append(cur)
            cur = ""
            continue
        if cur.endswith("-") and len(cur) > 1 and cur[-2].isalpha() and ln[:1].islower():
            cur = cur[:-1] + ln          # Silbentrennung
        elif cur:
            cur += " " + ln
        else:
            cur = ln
        if len(ln) < typical * 0.75 and re.search(r"[.!?:»«\"“”)]$", ln):
            paras.append(cur)
            cur = ""
    if cur:
        paras.append(cur)
    return [re.sub(r"\s{2,}", " ", p) for p in paras]


def _join(cur: str, ln: str) -> str:
    if cur.endswith("-") and len(cur) > 1 and cur[-2].isalpha() and ln[:1].islower():
        return cur[:-1] + ln             # Silbentrennung
    return f"{cur} {ln}" if cur else ln


def page_blocks(page) -> list[tuple[str, str, float]]:
    """Seite → Blöcke (Art, Text, Schriftgröße) aus Position und Größe der Textstücke.

    Art „p“ = Absatz, „h“ = Überschrift (deutlich größere Schrift als der Fließtext der Seite). Ein Absatz
    endet bei einem größeren senkrechten Abstand als üblich. Liefert [] wenn die Seite keine Lagedaten hat.
    """
    frags: list[tuple[float, float, float, str]] = []

    def visit(text, cm, tm, font, size):
        if not text or not text.strip():
            return
        scale = abs(tm[3] * cm[3]) or abs(cm[3]) or 1.0
        y = tm[4] * cm[1] + tm[5] * cm[3] + cm[5]
        x = tm[4] * cm[0] + tm[5] * cm[2] + cm[4]
        frags.append((round(y, 1), x, float(size or 0) * scale, _clean(text)))

    try:
        page.extract_text(visitor_text=visit)
    except Exception:  # noqa: BLE001
        return []
    if not frags:
        return []
    # Zeilen: Stücke mit (fast) gleicher Höhe, von oben nach unten, links nach rechts
    frags.sort(key=lambda f: (-f[0], f[1]))
    lines: list[list] = []          # [y, size, text]
    for y, _x, size, text in frags:
        if lines and abs(lines[-1][0] - y) < max(2.0, size * 0.3):
            last = lines[-1]
            last[2] = last[2] + ("" if last[2].endswith(" ") or text.startswith(" ") else " ") + text
            last[1] = max(last[1], size)
        else:
            lines.append([y, size, text])
    for ln in lines:
        ln[2] = re.sub(r"\s+", " ", ln[2]).strip()
    lines = [ln for ln in lines if ln[2]]
    if not lines:
        return []
    sizes = sorted(ln[1] for ln in lines)
    body = sizes[len(sizes) // 2] or 1.0
    gaps = sorted(lines[i][0] - lines[i + 1][0] for i in range(len(lines) - 1) if lines[i][0] > lines[i + 1][0])
    step = gaps[len(gaps) // 3] if gaps else body * 1.2   # üblicher Zeilenabstand (unteres Drittel)
    blocks: list[tuple[str, str, float]] = []
    kind, cur, cur_size, prev_y = "", "", 0.0, None
    for y, size, text in lines:
        k = "h" if size >= body * 1.2 and len(text) < 160 else "p"
        new_block = (prev_y is None or k != kind or (prev_y - y) > step * 1.35 or k == "h" and abs(size - cur_size) > 0.5)
        if new_block and cur:
            blocks.append((kind, cur, cur_size))
            cur = ""
        cur = _join(cur, text) if k == "p" else (f"{cur} {text}" if cur else text)
        kind, cur_size, prev_y = k, size, y
    if cur:
        blocks.append((kind, cur, cur_size))
    return blocks


def _blocks_md(blocks: list[tuple[str, str, float]]) -> str:
    return "\n\n".join(("## " + t) if k == "h" else _md_escape(t) for k, t, _ in blocks)


def _outline(reader) -> list[tuple[str, int]]:
    """Lesezeichen der obersten Ebene als (Titel, Seitenindex), sortiert, ohne doppelte Seiten."""
    out: list[tuple[str, int]] = []
    try:
        for item in reader.outline or []:
            if isinstance(item, list):   # Unterebene
                continue
            try:
                page = reader.get_destination_page_number(item)
            except Exception:  # noqa: BLE001 – kaputtes Ziel überspringen
                continue
            title = _clean(str(getattr(item, "title", "") or "")).strip()
            if page is not None and page >= 0:
                out.append((title[:120], page))
    except Exception:  # noqa: BLE001
        return []
    out.sort(key=lambda x: x[1])
    dedup: list[tuple[str, int]] = []
    for t, p in out:
        if dedup and dedup[-1][1] == p:
            continue
        dedup.append((t, p))
    return dedup


def parse_pdf(data: bytes, fallback_title: str = "") -> Book:
    try:
        from pypdf import PdfReader
        from pypdf.errors import PdfReadError
    except ImportError as e:  # pragma: no cover
        raise PdfError("pypdf fehlt im Hub") from e
    if not data.startswith(b"%PDF-"):
        raise PdfError("keine PDF-Datei")
    try:
        reader = PdfReader(BytesIO(data), strict=False)
        if reader.is_encrypted and not reader.decrypt(""):
            raise PdfError("PDF ist passwortgeschützt")
        n = len(reader.pages)
    except PdfError:
        raise
    except (PdfReadError, ValueError, KeyError, TypeError) as e:
        raise PdfError("Datei beschädigt") from e
    if n == 0:
        raise PdfError("PDF hat keine Seiten")
    if n > MAX_PAGES:
        raise PdfError(f"mehr als {MAX_PAGES} Seiten")

    pages: list[str] = []
    page_bl: list[list[tuple[str, str, float]]] = []
    for p in reader.pages:
        bl = page_blocks(p)
        if bl:
            page_bl.append(bl)
            pages.append("\n".join(t for _, t, _ in bl))
            continue
        try:
            text = p.extract_text() or ""
        except Exception:  # noqa: BLE001 – eine kaputte Seite soll nicht das ganze Buch kosten
            text = ""
        pages.append(text)
        page_bl.append([("p", t, 0.0) for t in page_to_paragraphs(text)])
    if sum(len(t.strip()) for t in pages) < MIN_TEXT_CHARS:
        raise PdfError("PDF enthält keinen Text (gescannt? Texterkennung gibt es nicht)")

    meta = reader.metadata or {}
    book = Book(title=_clean(str(meta.get("/Title") or "")).strip() or fallback_title or "PDF",
                author=_clean(str(meta.get("/Author") or "")).strip())

    def add(title: str, blocks: list) -> None:
        md = _blocks_md(blocks)
        if md.strip():
            book.chapters.extend(_split(title[:120], md))

    marks = _outline(reader)
    if len(marks) >= 2:
        if marks[0][1] > 0:
            marks.insert(0, ("Anfang", 0))
        for i, (title, start) in enumerate(marks):
            end = marks[i + 1][1] if i + 1 < len(marks) else n
            add(title or f"Seite {start + 1}", [b for pb in page_bl[start:end] for b in pb])
        return _done(book)

    # Ohne Lesezeichen: an den größten Überschriften teilen, wenn es davon mehrere gibt
    heads = [b[2] for pb in page_bl for b in pb if b[0] == "h"]
    top = max(heads) if heads else 0
    top_count = sum(1 for x in heads if abs(x - top) < 0.5)
    if 2 <= top_count <= 400:
        title, cur = "Anfang", []
        for pb in page_bl:
            for b in pb:
                if b[0] == "h" and abs(b[2] - top) < 0.5:
                    if cur:
                        add(title, cur)
                    title, cur = b[1], []
                    continue
                cur.append(b)
        if cur:
            add(title, cur)
        if not book.chapters:   # nur Überschriften ohne Text
            add(title, [("p", title, 0.0)])
        return _done(book)

    start = 0
    while start < n:
        end, size = start, 0
        while end < n and end - start < PAGES_PER_PART and (size < MAX_CHAPTER_CHARS // 2 or end == start):
            size += len(pages[end])
            end += 1
        label = f"Seite {start + 1}" if end - start == 1 else f"Seiten {start + 1}–{end}"
        add(label, [b for pb in page_bl[start:end] for b in pb])
        start = end
    return _done(book)


def _done(book: Book) -> Book:
    if not book.chapters:
        raise PdfError("kein lesbarer Text")
    return book
