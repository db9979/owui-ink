# SPDX-License-Identifier: MIT
"""Kleine, gültige PDFs für Tests – ohne Abhängigkeiten (nur zlib)."""
import zlib


def _esc(s: str) -> str:
    return s.replace("\\", "\\\\").replace("(", "\\(").replace(")", "\\)")


def make_pdf(pages: list[list[str]], outline: list[tuple[str, int]] | None = None, title: str = "",
             author: str = "") -> bytes:
    """Kleine, gültige PDF mit Text je Seite (Helvetica, WinAnsi) und optionalen Lesezeichen."""
    objs: list[bytes] = []

    def add(body: bytes) -> int:
        objs.append(body)
        return len(objs)

    catalog = add(b"")            # 1, später gefüllt
    pages_id = add(b"")           # 2
    font = add(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>")
    page_ids = []
    for lines in pages:
        ops = ["BT /F1 11 Tf 14 TL 50 790 Td"]
        for ln in lines:
            if ln.startswith("!"):   # Überschrift in großer Schrift
                ops.append(f"/F1 20 Tf ({_esc(ln[1:])}) Tj T* /F1 11 Tf")
            else:
                ops.append(f"({_esc(ln)}) Tj T*")
        ops.append("ET")
        raw = zlib.compress("\n".join(ops).encode("cp1252"))
        content = add(b"<< /Length %d /Filter /FlateDecode >>\nstream\n" % len(raw) + raw + b"\nendstream")
        page_ids.append(add(b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 %d 0 R >> >> "
                            b"/Contents %d 0 R >>" % (font, content)))
    objs[pages_id - 1] = b"<< /Type /Pages /Kids [%s] /Count %d >>" % (
        b" ".join(b"%d 0 R" % p for p in page_ids), len(page_ids))
    cat = b"<< /Type /Catalog /Pages 2 0 R"
    if outline:
        root = add(b"")
        items = []
        for t, _ in outline:
            items.append(add(b""))
        for i, (t, p) in enumerate(outline):
            d = b"<< /Title (%s) /Parent %d 0 R /Dest [%d 0 R /Fit]" % (_esc(t).encode("latin-1"), root, page_ids[p])
            if i > 0:
                d += b" /Prev %d 0 R" % items[i - 1]
            if i + 1 < len(items):
                d += b" /Next %d 0 R" % items[i + 1]
            objs[items[i] - 1] = d + b" >>"
        objs[root - 1] = b"<< /Type /Outlines /First %d 0 R /Last %d 0 R /Count %d >>" % (items[0], items[-1], len(items))
        cat += b" /Outlines %d 0 R" % root
    objs[catalog - 1] = cat + b" >>"
    info = add(b"<< /Title (%s) /Author (%s) >>" % (_esc(title).encode("latin-1"), _esc(author).encode("latin-1")))
    out = bytearray(b"%PDF-1.4\n")
    offs = []
    for i, body in enumerate(objs, 1):
        offs.append(len(out))
        out += b"%d 0 obj\n" % i + body + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    for o in offs:
        out += b"%010d 00000 n \n" % o
    out += b"trailer\n<< /Size %d /Root 1 0 R /Info %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, info, x)
    return bytes(out)


PARA = ["Effi Briest stand am Fenster und sah hinaus auf den Garten, wo die",
        "Sonne auf den Rasen fiel und die Schatten der Bäume lang wur-",
        "den. Es war ein stiller Nachmittag im Herbst.",
        "Dann kam Innstetten.",
        "",
        "Er grüßte freundlich und setzte sich zu ihr an den Tisch, auf dem",
        "noch die Tassen vom Frühstück standen, und begann zu erzählen."]


def make_layout_pdf(pages: list[list[tuple]]) -> bytes:
    """PDF mit frei platzierten Elementen je Seite (A4, 595 × 842 pt):
    ("t", x, y, größe, text) Text an Position (y = Grundlinie von unten),
    ("i", x, y, breite, höhe) Graustufenbild (Verlauf) an Position,
    ("r", x, y, breite, höhe) gefülltes Rechteck (Vektorgrafik, für Diagramme)."""
    objs: list[bytes] = []

    def add(body: bytes) -> int:
        objs.append(body)
        return len(objs)

    add(b"<< /Type /Catalog /Pages 2 0 R >>")
    add(b"")
    font = add(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>")
    px = bytes((x * 4 + y * 2) % 256 for y in range(48) for x in range(64))
    raw_img = zlib.compress(px)
    image = add(b"<< /Type /XObject /Subtype /Image /Width 64 /Height 48 /ColorSpace /DeviceGray "
                b"/BitsPerComponent 8 /Filter /FlateDecode /Length %d >>\nstream\n" % len(raw_img) + raw_img + b"\nendstream")
    page_ids = []
    for items in pages:
        ops = []
        for it in items:
            if it[0] == "t":
                _, x, y, size, text = it
                ops.append(f"BT /F1 {size} Tf 1 0 0 1 {x} {y} Tm ({_esc(text)}) Tj ET")
            elif it[0] == "i":
                _, x, y, w, h = it
                ops.append(f"q {w} 0 0 {h} {x} {y} cm /Im1 Do Q")
            elif it[0] == "r":
                _, x, y, w, h = it
                ops.append(f"0.5 g {x} {y} {w} {h} re f 0 g")
        raw = zlib.compress("\n".join(ops).encode("cp1252"))
        content = add(b"<< /Length %d /Filter /FlateDecode >>\nstream\n" % len(raw) + raw + b"\nendstream")
        page_ids.append(add(b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 %d 0 R >> "
                            b"/XObject << /Im1 %d 0 R >> >> /Contents %d 0 R >>" % (font, image, content)))
    objs[1] = b"<< /Type /Pages /Kids [%s] /Count %d >>" % (b" ".join(b"%d 0 R" % p for p in page_ids), len(page_ids))
    out = bytearray(b"%PDF-1.4\n")
    offs = []
    for i, body in enumerate(objs, 1):
        offs.append(len(out))
        out += b"%d 0 obj\n" % i + body + b"\nendobj\n"
    x = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    for o in offs:
        out += b"%010d 00000 n \n" % o
    out += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, x)
    return bytes(out)


# Wörter für Spaltentext: jede Zeile eindeutig, damit die Reihenfolge prüfbar ist
def column_lines(tag: str, count: int) -> list[str]:
    return [f"{tag}{i:02d} lorem ipsum dolor sit amet consectetur" for i in range(count)]


def magazine_pdf(pages: int = 3) -> bytes:
    """Zeitschrift: Kopfzeile, Seitenzahl unten, seitenbreite Überschrift, zwei Spalten, Bild in der linken Spalte.
    Der letzte Absatz der rechten Spalte läuft auf der nächsten Seite weiter."""
    out = []
    for p in range(pages):
        items: list[tuple] = [("t", 50, 810, 8, "Physik Journal - Ausgabe 12"), ("t", 290, 30, 9, str(p + 1))]
        if p == 0:
            items.append(("t", 50, 760, 18, "Neues aus der Forschung"))
        left, right = column_lines(f"L{p}x", 12), column_lines(f"R{p}x", 20)
        y = 730
        for ln in left:
            items.append(("t", 50, y, 9, ln))
            y -= 12
        items.append(("i", 50, y - 130, 220, 120))
        y = 730
        for i, ln in enumerate(right):
            text = ln if i < len(right) - 1 else "das letzte Wort steht auf der nächsten"
            items.append(("t", 310, y, 9, text))
            y -= 12
        out.append(items)
    # Fortsetzung oben in der linken Spalte jeder Folgeseite
    for p in range(1, pages):
        for it in out[p]:
            if it[0] == "t" and it[4].startswith(f"L{p}x00"):
                idx = out[p].index(it)
                out[p][idx] = ("t", it[1], it[2], it[3], "seite weiter und endet hier.")
    return make_layout_pdf(out)


def scan_pdf(pages: int = 2) -> bytes:
    """Gescannte Seiten: nur ein seitenfüllendes Bild, kein Text."""
    return make_layout_pdf([[("i", 30, 40, 535, 760)] for _ in range(pages)])
