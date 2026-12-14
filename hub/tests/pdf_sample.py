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
