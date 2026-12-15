# SPDX-License-Identifier: MIT
"""PDF → Buch für das E-Ink-Gerät, in zwei Darstellungen.

Text mit Bildern: Kapitel als Markdown (wie epub.py). Gelesen wird in der Lesereihenfolge des Layouts:
  - Spalten werden erkannt und nacheinander gelesen (Zeitschriften, Paper), seitenbreite Überschriften
    und Abbildungen trennen die Abschnitte.
  - Kopf- und Fußzeilen, die sich auf vielen Seiten wiederholen, und reine Seitenzahlen fallen weg.
  - Absätze: größerer Abstand oder Einzug; ein Absatz läuft über die Seitengrenze weiter.
  - Abbildungen (Bilder, Diagramme aus Vektorgrafik) stehen an ihrer Stelle als Bild-Verweis
    `hub:/api/books/@ID@/fig/<seite>?r=l,b,r,t` – der Hub rendert den Ausschnitt beim Abruf.
Seitenansicht: jede Seite als Graustufenbild (render_page), Ränder abgeschnitten, wahlweise in zwei
um 90° gedrehten Hälften („quer“, für größere Schrift).

Gescannte PDFs (ohne Textebene) gehen nur als Seitenansicht. Bibliotheken: pypdfium2 (Apache-2.0/BSD-3,
PDFium) für Text, Lage und Rendern; pypdf (BSD-3) für Lesezeichen und Metadaten.
"""
from __future__ import annotations

import bisect
import logging
import re
import threading
from collections import Counter
from dataclasses import dataclass, field
from io import BytesIO

from .epub import MAX_CHAPTER_CHARS, Book, EpubError, _split

MAX_PAGES = 3000
PAGES_PER_PART = 12          # ohne Lesezeichen: so viele Seiten je Kapitel (höchstens)
PAGES_PER_VIEW_PART = 10     # Seitenansicht ohne Lesezeichen
MIN_TEXT_CHARS = 200         # weniger Text im ganzen Dokument: vermutlich gescannt
ID_TOKEN = "@ID@"            # wird beim Speichern durch die Buch-ID ersetzt
MARGIN_ZONE = 0.08           # oberer/unterer Seitenanteil für Kopf- und Fußzeilen
MIN_FIG_PT = 60              # kleinere Bilder (Symbole, Linien) fallen weg

logging.getLogger("pypdf").setLevel(logging.ERROR)   # kaputte PDFs erzeugen sonst viele Warnungen
# PDFium ist nicht threadsicher: alle Aufrufe (Hochladen, Seiten rendern) nacheinander
PDFIUM_LOCK = threading.Lock()


class PdfError(EpubError):
    pass


@dataclass
class PdfBook:
    """Ergebnis von parse_pdf: Textkapitel (leer bei Scans) und die Struktur für die Seitenansicht."""
    book: Book
    pages: int
    marks: list[tuple[str, int]] = field(default_factory=list)   # Lesezeichen (Titel, Seitenindex)
    has_text: bool = True


def _clean(s: str) -> str:
    return re.sub(r"[\x00-\x08\x0b\x0c\x0e-\x1f�]", "", s)


def _md_escape(line: str) -> str:
    # Zeilen, die das Gerät sonst als Überschrift, Liste, Zitat oder Bild liest
    if re.match(r"^(#{1,6}\s|>|[-*+]\s|!\[)", line):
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
        cur = _join(cur, ln)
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


# ------------------------------------------------------------------ Lage auf der Seite

@dataclass
class _Item:
    """Textstück (eine Zeile oder ein Teil davon) oder Abbildung, in PDF-Koordinaten (y nach oben)."""
    x0: float
    y0: float      # unten
    x1: float
    y1: float      # oben
    size: float = 0.0
    text: str = ""
    fig: str = ""  # Abbildung: Bild-Verweis (Markdown-Adresse)


def _runs(tp, raw) -> list[_Item]:
    """Zeichen der Seite → Textstücke: gleiche Grundlinie, ohne großen Abstand dazwischen."""
    import ctypes
    out: list[_Item] = []
    cur: _Item | None = None
    l, b, r, t = (ctypes.c_double() for _ in range(4))
    rect = raw.FS_RECTF()
    n = raw.FPDFText_CountChars(tp)
    for i in range(n):
        u = raw.FPDFText_GetUnicode(tp, i)
        if u in (10, 13) or u == 0:
            cur = None
            continue
        ch = "-" if u in (2, 0xAD) else chr(u)
        size = raw.FPDFText_GetFontSize(tp, i) or 10.0
        if raw.FPDFText_GetLooseCharBox(tp, i, ctypes.byref(rect)):
            x0, x1, y0, y1 = rect.left, rect.right, rect.bottom, rect.top
        elif raw.FPDFText_GetCharBox(tp, i, ctypes.byref(l), ctypes.byref(r), ctypes.byref(b), ctypes.byref(t)):
            x0, x1, y0, y1 = l.value, r.value, b.value, t.value
        else:
            continue
        if ch.isspace():
            if cur is not None and not cur.text.endswith(" "):
                cur.text += " "
                cur.x1 = max(cur.x1, x1)
            continue
        h = max(size, y1 - y0, 1.0)
        if (cur is None or abs(y0 - cur.y0) > 0.4 * h or x0 < cur.x1 - 0.5 * h
                or x0 - cur.x1 > max(1.2 * h, 8.0)):
            cur = _Item(x0, y0, x1, y1, size, ch)
            out.append(cur)
            continue
        cur.text += ch
        cur.x1, cur.y0, cur.y1, cur.size = max(cur.x1, x1), min(cur.y0, y0), max(cur.y1, y1), max(cur.size, size)
    for it in out:
        it.text = _clean(it.text).strip()
    return [it for it in out if it.text]


def _figures(page, raw, n_page: int, pw: float, ph: float, text_chars: int) -> list[_Item]:
    """Bilder und Diagramme (viel Vektorgrafik) der Seite als Abbildungen."""
    figs: list[_Item] = []
    def bounds(o):
        return o.get_bounds() if hasattr(o, "get_bounds") else o.get_pos()   # pypdfium2 5.x bzw. 4.x
    try:
        imgs = [bounds(o) for o in page.get_objects(filter=(raw.FPDF_PAGEOBJ_IMAGE,), max_depth=3)]
        paths = [bounds(o) for o in page.get_objects(filter=(raw.FPDF_PAGEOBJ_PATH,), max_depth=3)]
    except Exception:  # noqa: BLE001 – kaputte Objekte: Seite ohne Abbildungen
        logging.getLogger(__name__).warning("PDF-Seite %d: Abbildungen nicht lesbar", n_page + 1, exc_info=True)
        return []
    area = pw * ph
    for (l, b, r, t) in imgs:
        l, b, r, t = max(l, 0), max(b, 0), min(r, pw), min(t, ph)
        if r - l < MIN_FIG_PT or t - b < MIN_FIG_PT:
            continue
        if (r - l) * (t - b) > 0.7 * area and text_chars > 200:
            continue   # Seitenhintergrund oder Scan mit Textebene: der Text reicht
        figs.append(_Item(l, b, r, t, fig=_fig_url(n_page, (l, b, r, t))))
    # Diagramme: viele flächige Pfade (dünne Linien wie Tabellenrahmen zählen nicht)
    solid = [(l, b, r, t) for (l, b, r, t) in paths if r - l > 2 and t - b > 2 and (r - l) * (t - b) < 0.9 * area]
    if len(solid) >= 8:
        l = min(p[0] for p in solid); b = min(p[1] for p in solid)
        r = max(p[2] for p in solid); t = max(p[3] for p in solid)
        big = (r - l) * (t - b)
        if big >= 0.06 * area and (big <= 0.6 * area or text_chars < 400) and r - l >= MIN_FIG_PT and t - b >= MIN_FIG_PT:
            if not any(_overlap(f, l, b, r, t) > 0.8 for f in figs):
                figs.append(_Item(l, b, r, t, fig=_fig_url(n_page, (l, b, r, t))))
    return figs


def _overlap(f: _Item, l: float, b: float, r: float, t: float) -> float:
    w = max(0.0, min(f.x1, r) - max(f.x0, l))
    h = max(0.0, min(f.y1, t) - max(f.y0, b))
    a = (r - l) * (t - b)
    return w * h / a if a > 0 else 0.0


def _fig_url(n_page: int, box: tuple[float, float, float, float]) -> str:
    return f"hub:/api/books/{ID_TOKEN}/fig/{n_page + 1}?r=" + ",".join(f"{v:.0f}" for v in box)


def _norm_margin(text: str) -> str:
    return re.sub(r"\d+", "#", text.lower()).strip()


def _is_page_number(text: str) -> bool:
    return bool(re.fullmatch(r"[-–—\s]*(\d{1,4}|[ivxlcdm]{1,6})[-–—\s]*|(seite|page|s\.)\s*\d+(\s*(von|/|of)\s*\d+)?",
                             text.strip().lower()))


# ------------------------------------------------------------------ Lesereihenfolge

def _gutter(items: list[_Item]) -> float | None:
    """Senkrechte Lücke zwischen zwei Textspalten (x der Lückenmitte) oder None."""
    texts = [it for it in items if not it.fig]
    if len(texts) < 6:
        return None
    lo, hi = min(it.x0 for it in items), max(it.x1 for it in items)
    width = hi - lo
    if width <= 0:
        return None
    sizes = sorted(it.size for it in texts)
    gap = max(6.0, 0.8 * sizes[len(sizes) // 2])
    x0s = sorted(it.x0 for it in items)
    x1s = sorted(it.x1 for it in items)
    best = None
    for cand in sorted({it.x1 for it in texts}):
        a, b = cand + 0.5, cand + gap
        if not (lo + 0.2 * width <= (a + b) / 2 <= lo + 0.8 * width):
            continue
        left = bisect.bisect_right(x1s, a)                   # ganz links der Lücke
        right = len(x0s) - bisect.bisect_left(x0s, b)        # ganz rechts der Lücke
        crossing = len(items) - left - right
        if crossing < 0 or crossing > 0.15 * len(items):
            continue
        if left < 3 or right < 3 or min(left, right) < 0.2 * len(items):
            continue
        score = (crossing, -min(left, right))
        if best is None or score < best[0]:
            best = (score, (a + b) / 2)
    if best is None:
        return None
    g = best[1]
    # Tabelle statt Spalten: Zellen sind kurz. Echte Spalten haben breite Zeilen.
    left = [it for it in texts if it.x1 <= g]
    right = [it for it in texts if it.x0 >= g]
    for side in (left, right):
        if not side:
            return None
        sw = max(it.x1 for it in side) - min(it.x0 for it in side)
        widths = sorted(it.x1 - it.x0 for it in side)
        if sw <= 0 or widths[len(widths) // 2] < 0.55 * sw:
            return None
    return g


def _order(items: list[_Item], depth: int = 0) -> list[list[_Item]]:
    """Items → Abschnitte in Lesereihenfolge (je Abschnitt eine Spalte oder ein seitenbreites Stück)."""
    g = _gutter(items) if depth < 3 else None
    if g is None:
        return [sorted(items, key=lambda it: (-round(it.y0 if not it.fig else it.y1, 0), it.x0))] if items else []
    def side(it: _Item) -> int:   # -1 links, 1 rechts, 0 seitenbreit (ragt nur wenig über die Lücke: zählt zur Spalte)
        w = max(it.x1 - it.x0, 1.0)
        if it.x1 <= g or ((it.x0 + it.x1) / 2 < g and it.x1 - g < 0.25 * w):
            return -1
        if it.x0 >= g or ((it.x0 + it.x1) / 2 > g and g - it.x0 < 0.25 * w):
            return 1
        return 0
    left = [it for it in items if side(it) == -1]
    right = [it for it in items if side(it) == 1]
    full = sorted((it for it in items if side(it) == 0), key=lambda it: -it.y1)
    out: list[list[_Item]] = []
    for f in full + [None]:
        cut = f.y1 if f is not None else float("-inf")
        seg_l = [it for it in left if (it.y0 + it.y1) / 2 > cut]
        seg_r = [it for it in right if (it.y0 + it.y1) / 2 > cut]
        left = [it for it in left if it not in seg_l]
        right = [it for it in right if it not in seg_r]
        out += _order(seg_l, depth + 1) + _order(seg_r, depth + 1)
        if f is not None:
            out.append([f])
    return [seg for seg in out if seg]


def _lines(seg: list[_Item]) -> list[_Item]:
    """Stücke eines Abschnitts (schon von oben nach unten sortiert) zu Zeilen zusammenfügen."""
    lines: list[_Item] = []
    for it in seg:
        if it.fig:
            lines.append(it)
            continue
        last = lines[-1] if lines else None
        if last is not None and not last.fig and abs(last.y0 - it.y0) < 0.5 * max(it.size, 1.0) and it.x0 >= last.x1 - 1:
            sep = "" if last.text.endswith(" ") else " "
            last.text = f"{last.text}{sep}{it.text}"
            last.x1, last.y1, last.size = max(last.x1, it.x1), max(last.y1, it.y1), max(last.size, it.size)
        else:
            lines.append(_Item(it.x0, it.y0, it.x1, it.y1, it.size, it.text))
    return lines


def _blocks(lines: list[_Item], body: float) -> list[tuple[str, str, float]]:
    """Zeilen eines Abschnitts → Blöcke (Art, Text, Größe); Art p = Absatz, h = Überschrift, f = Abbildung."""
    texts = [ln for ln in lines if not ln.fig]
    gaps = sorted(texts[i].y0 - texts[i + 1].y0 for i in range(len(texts) - 1) if texts[i].y0 > texts[i + 1].y0)
    step = gaps[len(gaps) // 3] if gaps else body * 1.2       # üblicher Zeilenabstand (unteres Drittel)
    left = min((ln.x0 for ln in texts), default=0.0)
    right = max((ln.x1 for ln in texts), default=0.0)
    blocks: list[tuple[str, str, float]] = []
    kind, cur, cur_size, prev = "", "", 0.0, None
    for ln in lines:
        if ln.fig:
            if cur:
                blocks.append((kind, cur, cur_size))
            blocks.append(("f", ln.fig, 0.0))
            kind, cur, prev = "", "", None
            continue
        k = "h" if ln.size >= body * 1.2 and len(ln.text) < 160 else "p"
        indent = ln.x0 > left + max(0.8 * ln.size, 6) and ln.x1 > left + 0.5 * (right - left)
        short_prev = prev is not None and prev.x1 < right - 0.15 * (right - left) and re.search(r"[.!?:»«\"“”)]$", prev.text)
        new = (prev is None or k != kind or (prev.y0 - ln.y0) > step * 1.35 or (k == "p" and (indent or short_prev))
               or (k == "h" and abs(ln.size - cur_size) > 0.5))
        if new and cur:
            blocks.append((kind, cur, cur_size))
            cur = ""
        cur = _join(cur, ln.text) if k == "p" else (f"{cur} {ln.text}" if cur else ln.text)
        kind, cur_size, prev = k, ln.size, ln
    if cur:
        blocks.append((kind, cur, cur_size))
    return [(k, re.sub(r"\s{2,}", " ", t) if k != "f" else t, s) for k, t, s in blocks]


def _blocks_md(blocks: list[tuple[str, str, float]]) -> str:
    out = []
    for k, t, _ in blocks:
        if k == "h":
            out.append("## " + t)
        elif k == "f":
            out.append(f"![Abbildung]({t})")
        else:
            out.append(_md_escape(t))
    return "\n\n".join(out)


def _continues(prev: tuple[str, str, float], nxt: tuple[str, str, float]) -> bool:
    """Läuft der Absatz am Seitenende auf der nächsten Seite weiter?"""
    if prev[0] != "p" or nxt[0] != "p":
        return False
    if re.search(r"[.!?:»«\"“”)]$", prev[1]):
        return False
    return prev[1].endswith("-") or nxt[1][:1].islower() or nxt[1][:1] in ",;"


# ------------------------------------------------------------------ Lesen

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


def _open(data: bytes):
    try:
        import pypdfium2 as pdfium
    except ImportError as e:  # pragma: no cover
        raise PdfError("pypdfium2 fehlt im Hub") from e
    try:
        return pdfium.PdfDocument(data)
    except Exception as e:  # noqa: BLE001 – PdfiumError u. a.
        raise PdfError("Datei beschädigt") from e


def _scan_pages(data: bytes, n: int) -> tuple[list[list[_Item]], list[float], int, int]:
    """1. Durchgang (unter PDFIUM_LOCK): Textstücke und Abbildungen je Seite, Seitenhöhen, Zeichenzahl."""
    import pypdfium2.raw as raw
    doc = _open(data)
    try:
        n = min(n, len(doc))
        pages_items: list[list[_Item]] = []
        heights: list[float] = []
        total_chars = 0
        for i in range(n):
            page = doc[i]
            pw, ph = page.get_size()
            tp = page.get_textpage()
            runs = _runs(tp, raw)
            chars = sum(len(r.text) for r in runs)
            total_chars += chars
            figs = _figures(page, raw, i, pw, ph, chars)
            # Text innerhalb einer Abbildung (Beschriftung im Diagramm) steckt im Bild
            runs = [r for r in runs if not any(f.x0 <= (r.x0 + r.x1) / 2 <= f.x1 and f.y0 <= (r.y0 + r.y1) / 2 <= f.y1
                                               for f in figs)]
            pages_items.append(runs + figs)
            heights.append(ph)
            tp.close()
            page.close()
        return pages_items, heights, total_chars, n
    finally:
        doc.close()


def parse_pdf(data: bytes, fallback_title: str = "") -> PdfBook:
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
    with PDFIUM_LOCK:
        pages_items, heights, total_chars, n = _scan_pages(data, n)
    meta = reader.metadata or {}
    title = _clean(str(meta.get("/Title") or "")).strip() or fallback_title or "PDF"
    author = _clean(str(meta.get("/Author") or "")).strip()
    marks = _outline(reader)
    result = PdfBook(Book(title=title, author=author), pages=n, marks=marks)
    if total_chars < MIN_TEXT_CHARS:
        result.has_text = False      # Scan: nur Seitenansicht
        return result

    # Kopf- und Fußzeilen: wiederkehrende Zeilen im Randbereich vieler Seiten, und reine Seitenzahlen
    def margin_lines(items: list[_Item], ph: float):
        """Oberste bzw. unterste Zeile im Randbereich, deutlich abgesetzt vom übrigen Text."""
        texts = [it for it in items if not it.fig]
        if len(texts) < 2:
            return
        for top in (True, False):
            edge = max(texts, key=lambda it: it.y0) if top else min(texts, key=lambda it: it.y0)
            if not (edge.y0 > ph * (1 - MARGIN_ZONE) if top else edge.y1 < ph * MARGIN_ZONE):
                continue
            same = [it for it in texts if abs(it.y0 - edge.y0) < 0.5 * max(edge.size, 1)]
            rest = [it.y0 for it in texts if abs(it.y0 - edge.y0) >= 0.5 * max(edge.size, 1)]
            if not rest:
                continue
            gap = (edge.y0 - max(rest)) if top else (min(rest) - edge.y0)
            if gap >= 1.5 * max(edge.size, 1) + max(edge.size, 1) * 0.9 or sum(len(it.text) for it in same) <= 6:
                yield from same
    seen: Counter = Counter()
    for items, ph in zip(pages_items, heights):
        seen.update({_norm_margin(it.text) for it in margin_lines(items, ph)})
    repeated = {k for k, c in seen.items() if n >= 3 and c >= max(3, 0.3 * n)}
    for idx, (items, ph) in enumerate(zip(pages_items, heights)):
        drop = {id(it) for it in margin_lines(items, ph) if _norm_margin(it.text) in repeated or _is_page_number(it.text)}
        pages_items[idx] = [it for it in items if id(it) not in drop]

    # 2. Durchgang: Lesereihenfolge, Zeilen, Blöcke
    sizes = Counter(round(it.size) for items in pages_items for it in items if not it.fig for _ in range(len(it.text)))
    body = float(sizes.most_common(1)[0][0]) if sizes else 10.0
    page_bl: list[list[tuple[str, str, float]]] = []
    for items in pages_items:
        bl: list[tuple[str, str, float]] = []
        for seg in _order(items):
            bl += _blocks(_lines(seg), body)
        page_bl.append(bl)

    def collect(start: int, end: int) -> list[tuple[str, str, float]]:
        out: list[tuple[str, str, float]] = []
        for pb in page_bl[start:end]:
            if out and pb and _continues(out[-1], pb[0]):
                out[-1] = ("p", _join(out[-1][1], pb[0][1]), out[-1][2])
                out += pb[1:]
            else:
                out += pb
        return out

    book = result.book

    def add(t: str, blocks: list) -> None:
        md = _blocks_md(blocks)
        if md.strip():
            book.chapters.extend(_split(t[:120], md))

    if len(marks) >= 2:
        ms = list(marks)
        if ms[0][1] > 0:
            ms.insert(0, ("Anfang", 0))
        for i, (t, start) in enumerate(ms):
            end = ms[i + 1][1] if i + 1 < len(ms) else n
            add(t or f"Seite {start + 1}", collect(start, end))
        return _done(result)

    # Ohne Lesezeichen: an den größten Überschriften teilen, wenn es davon mehrere gibt
    all_blocks = collect(0, n)
    heads = [b[2] for b in all_blocks if b[0] == "h"]
    top = max(heads) if heads else 0
    top_count = sum(1 for x in heads if abs(x - top) < 0.5)
    if 2 <= top_count <= 400:
        t, cur = "Anfang", []
        for b in all_blocks:
            if b[0] == "h" and abs(b[2] - top) < 0.5:
                if cur:
                    add(t, cur)
                t, cur = b[1], []
                continue
            cur.append(b)
        if cur:
            add(t, cur)
        if not book.chapters:   # nur Überschriften ohne Text
            add(t, [("p", t, 0.0)])
        return _done(result)

    start = 0
    while start < n:
        end, size = start, 0
        while end < n and end - start < PAGES_PER_PART and (size < MAX_CHAPTER_CHARS // 2 or end == start):
            size += sum(len(b[1]) for b in page_bl[end])
            end += 1
        label = f"Seite {start + 1}" if end - start == 1 else f"Seiten {start + 1}–{end}"
        add(label, collect(start, end))
        start = end
    return _done(result)


def _done(result: PdfBook) -> PdfBook:
    if not result.book.chapters:
        raise PdfError("kein lesbarer Text")
    return result


# ------------------------------------------------------------------ Seitenansicht

def view_chapters(pages: int, marks: list[tuple[str, int]]) -> list[tuple[str, int, int]]:
    """Kapitel der Seitenansicht: (Titel, erste Seite, Ende exklusiv) – aus Lesezeichen oder je 10 Seiten."""
    if len(marks) >= 2:
        ms = [(t, p) for t, p in marks if 0 <= p < pages]
        if ms and ms[0][1] > 0:
            ms.insert(0, ("Anfang", 0))
        out = []
        for i, (t, start) in enumerate(ms):
            end = ms[i + 1][1] if i + 1 < len(ms) else pages
            if end > start:
                out.append(((t or f"Seite {start + 1}")[:120], start, end))
        if out:
            return out
    out = []
    for start in range(0, pages, PAGES_PER_VIEW_PART):
        end = min(pages, start + PAGES_PER_VIEW_PART)
        out.append((f"Seite {start + 1}" if end - start == 1 else f"Seiten {start + 1}–{end}", start, end))
    return out


def view_markdown(book_id: str, start: int, end: int, quer: bool) -> str:
    """Kapitel der Seitenansicht als Bildliste (je Seite ein Bild, quer: je Seite zwei Hälften)."""
    out = []
    for p in range(start, end):
        if quer:
            out += [f"![Seite {p + 1} oben](hub:/api/books/{book_id}/page/{p + 1}?half=0)",
                    f"![Seite {p + 1} unten](hub:/api/books/{book_id}/page/{p + 1}?half=1)"]
        else:
            out.append(f"![Seite {p + 1}](hub:/api/books/{book_id}/page/{p + 1})")
    return "\n\n".join(out)


def _content_box(img, thresh: int = 235):
    """Begrenzung des Inhalts (nicht-weiße Pixel) mit etwas Rand – oder None bei leerer Seite."""
    from PIL import ImageOps
    mask = ImageOps.invert(img).point(lambda v: 255 if v > 255 - thresh else 0)
    box = mask.getbbox()
    if not box:
        return None
    pad = max(4, int(0.012 * max(img.size)))
    return (max(0, box[0] - pad), max(0, box[1] - pad), min(img.width, box[2] + pad), min(img.height, box[3] + pad))


def _split_row(img) -> int:
    """Zeile nahe der Mitte, an der möglichst lange nur Weiß ist (dort wird die Seite geteilt)."""
    h = img.height
    lo, hi = int(h * 0.38), int(h * 0.62)
    band = img.crop((0, lo, img.width, hi))
    px = band.load()
    best, run, best_mid, start = 0, 0, h // 2, lo
    for y in range(band.height):
        white = all(px[x, y] > 235 for x in range(0, band.width, 3))
        if white:
            if run == 0:
                start = lo + y
            run += 1
            if run > best:
                best, best_mid = run, start + run // 2
        else:
            run = 0
    return best_mid


def _gray16(img: Image.Image) -> Image.Image:
    """Auf die 16 Graustufen des Displays runden: das Gerät rastert nicht mehr, das PNG wird kleiner."""
    return img.convert("L").point(lambda v: (v + 8) // 17 * 17)


def render_page(data_or_path, n: int, w: int, h: int, half: int | None) -> bytes:
    """Seite n (ab 1) als Graustufen-PNG, das in w×h passt; Ränder abgeschnitten.

    half=0/1: obere bzw. untere Hälfte, um 90° gedreht (Gerät quer halten, Schrift etwa 1,8× größer)."""
    from PIL import Image
    with PDFIUM_LOCK:
        doc = _open(data_or_path)
        try:
            if not 1 <= n <= len(doc):
                raise PdfError("Seite gibt es nicht")
            page = doc[n - 1]
            pw, ph = page.get_size()
            if page.get_rotation() in (90, 270):
                pw, ph = ph, pw
            if half is None:
                fit = min(w / pw, h / ph)
            else:   # eine Hälfte (pw × ph/2), gedreht: Seitenbreite liegt entlang h
                fit = min(h / pw, w / (ph / 2))
            scale = min(4.0, fit * 1.6)
            img = page.render(scale=scale, grayscale=True).to_pil().convert("L")
            page.close()
        finally:
            doc.close()
    box = _content_box(img)
    if box:
        img = img.crop(box)
    if half is not None:
        cut = _split_row(img)
        over = int(img.height * 0.015)
        img = img.crop((0, 0, img.width, min(img.height, cut + over))) if half == 0 else \
            img.crop((0, max(0, cut - over), img.width, img.height))
        img = img.rotate(-90, expand=True)     # Seitenkopf zeigt nach rechts: Gerät nach links (gegen den Uhrzeigersinn) drehen
    img.thumbnail((w, h), Image.Resampling.LANCZOS)
    out = BytesIO()
    _gray16(img).save(out, "PNG", optimize=True)
    return out.getvalue()


def render_region(data_or_path, n: int, box: tuple[float, float, float, float], w: int, h: int) -> bytes:
    """Ausschnitt (PDF-Koordinaten l, b, r, t) der Seite n als Graustufen-PNG höchstens w×h."""
    from PIL import Image
    with PDFIUM_LOCK:
        doc = _open(data_or_path)
        try:
            if not 1 <= n <= len(doc):
                raise PdfError("Seite gibt es nicht")
            page = doc[n - 1]
            pw, ph = page.get_size()
            l, b, r, t = max(0.0, box[0]), max(0.0, box[1]), min(pw, box[2]), min(ph, box[3])
            if r - l < 4 or t - b < 4:
                raise PdfError("Ausschnitt zu klein")
            scale = min(4.0, max(0.5, min(w / (r - l), h / (t - b)) * 1.3))
            img = page.render(scale=scale, grayscale=True, crop=(l, b, pw - r, ph - t)).to_pil().convert("L")
            page.close()
        finally:
            doc.close()
    img.thumbnail((w, h), Image.Resampling.LANCZOS)
    out = BytesIO()
    _gray16(img).save(out, "PNG", optimize=True)
    return out.getvalue()
