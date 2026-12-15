"""Bücher: PDF → Kapitel und Ordner (python3 -m unittest discover -s hub/tests)."""
import os
import sys
import tempfile
import unittest
from io import BytesIO
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402
from app.epub import MAX_EPUB_BYTES  # noqa: E402
from app.pdf import (PdfError, page_to_paragraphs, parse_pdf, render_page, render_region,  # noqa: E402
                     view_chapters, view_markdown)
from pdf_sample import PARA, magazine_pdf, make_pdf, scan_pdf  # noqa: E402
from test_epub import LONG, make_epub  # noqa: E402

H = {"X-OWUI-Ink": "1"}


class PdfTest(unittest.TestCase):
    def test_paragraphs_join_lines_and_hyphens(self):
        paras = page_to_paragraphs("\n".join(PARA))
        self.assertEqual(len(paras), 3, paras)
        self.assertIn("lang wurden. Es war", paras[0])
        self.assertEqual(paras[1], "Dann kam Innstetten.")

    def test_outline_gives_chapters(self):
        pdf = make_pdf([PARA, PARA, PARA, PARA], outline=[("Erstes Kapitel", 0), ("Zweites Kapitel", 2)],
                       title="Effi Briest", author="Theodor Fontane")
        b = parse_pdf(pdf, "datei").book
        self.assertEqual((b.title, b.author), ("Effi Briest", "Theodor Fontane"))
        self.assertEqual([t for t, _ in b.chapters], ["Erstes Kapitel", "Zweites Kapitel"])
        self.assertIn("Innstetten", b.chapters[1][1])

    def test_without_outline_split_by_pages(self):
        b = parse_pdf(make_pdf([PARA] * 30), "Mein Skript").book
        self.assertEqual(b.title, "Mein Skript")
        self.assertEqual(b.chapters[0][0], "Seiten 1–12")
        self.assertEqual(b.chapters[-1][0], "Seiten 25–30")

    def test_headings_without_outline_become_chapters(self):
        b = parse_pdf(make_pdf([["!Erster Teil", ""] + PARA, PARA, ["!Zweiter Teil", ""] + PARA]), "x").book
        self.assertEqual([t for t, _ in b.chapters], ["Erster Teil", "Zweiter Teil"])
        self.assertNotIn("Erster Teil", b.chapters[0][1])
        self.assertIn("Dann kam Innstetten.\n\nEr grüßte", b.chapters[0][1])  # Leerzeile = neuer Absatz

    def test_markdown_lookalikes_are_escaped(self):
        b = parse_pdf(make_pdf([["# keine Überschrift.", "", "1. keine Liste.", ""] + PARA]), "x").book
        md = b.chapters[0][1]
        self.assertIn("\\# keine", md)
        self.assertIn("1\\. keine", md)

    def test_scan_has_no_text_but_pages(self):
        r = parse_pdf(scan_pdf(3), "Scan")
        self.assertEqual((r.has_text, r.pages, r.book.chapters), (False, 3, []))
        self.assertFalse(parse_pdf(make_pdf([[], []]), "leer").has_text)

    def test_magazine_columns_headers_figures(self):
        r = parse_pdf(magazine_pdf(3), "Heft")
        md = "\n\n".join(m for _, m in r.book.chapters)
        # Spalte für Spalte: links ganz, dann rechts – nicht zeilenweise quer
        self.assertLess(md.index("L0x11"), md.index("R0x00"))
        self.assertLess(md.index("R0x18"), md.index("L1x01"))
        # Kopfzeile und Seitenzahlen sind weg, die Überschrift bleibt
        self.assertNotIn("Physik Journal", md)
        self.assertNotRegex(md, r"(?m)^\d+$")
        self.assertIn("## Neues aus der Forschung", md)
        # Absatz läuft über die Seitengrenze weiter
        self.assertIn("auf der nächsten seite weiter und endet hier.", md)
        # Abbildung steht in der linken Spalte, nach deren Text
        fig = md.index("![Abbildung](hub:/api/books/@ID@/fig/1?r=50,456,270,576)")
        self.assertLess(md.index("L0x11"), fig)
        self.assertLess(fig, md.index("R0x00"))

    def test_view_chapters_and_markdown(self):
        self.assertEqual(view_chapters(25, []), [("Seiten 1–10", 0, 10), ("Seiten 11–20", 10, 20), ("Seiten 21–25", 20, 25)])
        self.assertEqual(view_chapters(9, [("A", 2), ("B", 5)]), [("Anfang", 0, 2), ("A", 2, 5), ("B", 5, 9)])
        md = view_markdown("abc", 3, 5, quer=True)
        self.assertEqual(md.count("![Seite"), 4)
        self.assertIn("(hub:/api/books/abc/page/4?half=0)", md)
        self.assertIn("(hub:/api/books/abc/page/5)", view_markdown("abc", 4, 5, quer=False))

    def test_render_page_halves_and_region(self):
        from PIL import Image
        d = magazine_pdf(1)
        whole = Image.open(BytesIO(render_page(d, 1, 684, 1160, None)))
        self.assertEqual(whole.mode, "L")
        self.assertTrue(whole.width <= 684 and whole.height <= 1160 and max(whole.width / 684, whole.height / 1160) > 0.97)
        half = Image.open(BytesIO(render_page(d, 1, 684, 1160, 0)))
        self.assertTrue(half.width <= 684 and half.height <= 1160)
        self.assertGreater(half.width, half.height * 0.5)          # gedreht: Seitenbreite liegt quer
        fig = Image.open(BytesIO(render_region(d, 1, (50, 456, 270, 576), 620, 900)))
        self.assertEqual(fig.width, 620)
        with self.assertRaises(PdfError):
            render_page(d, 2, 684, 1160, None)

    def test_rejects_garbage(self):
        with self.assertRaises(PdfError):
            parse_pdf(b"%PDF-1.4\nkaputt", "x")
        with self.assertRaises(PdfError):
            parse_pdf(b"PK\x03\x04", "x")


class BooksApiTest(unittest.TestCase):
    def setUp(self):
        self.saved = (main.BOOKS_DIR, main.HUB_PASSWORD)
        main.BOOKS_DIR = Path(tempfile.mkdtemp()) / "books"
        main.HUB_PASSWORD = ""
        self.c = TestClient(main.app)

    def tearDown(self):
        main.BOOKS_DIR, main.HUB_PASSWORD = self.saved

    def upload(self, data, name, folder=""):
        r = self.c.post("/api/books", content=data, headers={**H, "X-Filename": name, "X-Folder": folder})
        self.assertEqual(r.status_code, 200, r.text)
        return r.json()

    def test_pdf_upload_and_read(self):
        b = self.upload(make_pdf([PARA] * 3), "Skript_Physik.pdf", "Uni/Physik")
        self.assertEqual((b["format"], b["folder"]), ("pdf", "Uni/Physik"))
        lst = self.c.get("/api/books").json()
        self.assertEqual(lst["books"][0]["title"], "Skript Physik")
        self.assertEqual(lst["folders"], ["Uni", "Uni/Physik"])
        ch = self.c.get(f"/api/books/{b['id']}/chapter/0")
        self.assertIn("Innstetten", ch.text)
        bad = self.c.post("/api/books", content=b"%PDF-1.4\nkaputt", headers={**H, "X-Filename": "x.pdf"})
        self.assertEqual(bad.status_code, 400)
        self.assertIn("PDF nicht lesbar", bad.json()["detail"])

    def test_pdf_modes_pages_and_figures(self):
        b = self.upload(magazine_pdf(3), "Heft.pdf")
        bid = b["id"]
        lst = self.c.get("/api/books").json()["books"][0]
        self.assertEqual((lst["mode"], lst["pages_view"], lst["has_text"]), ("text", True, True))
        ch = self.c.get(f"/api/books/{bid}/chapter/0").text
        self.assertIn(f"(hub:/api/books/{bid}/fig/1?r=50,456,270,576)", ch)
        fig = self.c.get(f"/api/books/{bid}/fig/1", params={"r": "50,456,270,576"})
        self.assertEqual((fig.status_code, fig.headers["content-type"]), (200, "image/png"))
        # Seitenansicht
        r = self.c.patch(f"/api/books/{bid}", json={"mode": "seiten"}, headers=H).json()
        self.assertEqual((r["mode"], r["chapters"]), ("seiten", ["Seiten 1–3"]))
        ch = self.c.get(f"/api/books/{bid}/chapter/0").text
        self.assertEqual(ch.count("![Seite"), 3)
        p1 = self.c.get(f"/api/books/{bid}/page/1")
        self.assertEqual((p1.status_code, p1.headers["content-type"]), (200, "image/png"))
        self.assertTrue((main.BOOKS_DIR / bid / "cache").is_dir())   # zweiter Abruf aus dem Zwischenspeicher
        self.assertEqual(self.c.get(f"/api/books/{bid}/page/1").content, p1.content)
        self.assertEqual(self.c.get(f"/api/books/{bid}/page/9").status_code, 404)
        self.assertEqual(self.c.get(f"/api/books/{bid}/page/1", params={"half": 2}).status_code, 400)
        # quer: je Seite zwei Hälften
        self.c.patch(f"/api/books/{bid}", json={"mode": "quer"}, headers=H)
        ch = self.c.get(f"/api/books/{bid}/chapter/0").text
        self.assertEqual(ch.count("?half="), 6)
        self.assertEqual(self.c.get(f"/api/books/{bid}/page/2", params={"half": 1}).status_code, 200)
        self.assertEqual(self.c.patch(f"/api/books/{bid}", json={"mode": "bunt"}, headers=H).status_code, 400)
        # erneutes Hochladen behält die Darstellung
        self.upload(magazine_pdf(3), "Heft.pdf")
        self.assertEqual(self.c.get("/api/books").json()["books"][0]["mode"], "quer")

    def test_scan_only_pages_and_old_upload_without_source(self):
        s = self.upload(scan_pdf(2), "Scan.pdf")
        self.assertEqual(s["mode"], "seiten")
        self.assertEqual(self.c.patch(f"/api/books/{s['id']}", json={"mode": "text"}, headers=H).status_code, 409)
        self.assertIn("![Seite 2]", self.c.get(f"/api/books/{s['id']}/chapter/0").text)
        # älteres PDF ohne Originaldatei: nur Text, Seitenansicht verlangt neues Hochladen
        b = self.upload(make_pdf([PARA] * 2), "alt.pdf")
        (main.BOOKS_DIR / b["id"] / "source.pdf").unlink()
        info = next(x for x in self.c.get("/api/books").json()["books"] if x["id"] == b["id"])
        self.assertEqual((info["mode"], info["pages_view"]), ("text", False))
        r = self.c.patch(f"/api/books/{b['id']}", json={"mode": "seiten"}, headers=H)
        self.assertEqual(r.status_code, 409)
        self.assertIn("neu hochladen", r.json()["detail"])
        self.assertEqual(self.c.get(f"/api/books/{b['id']}/page/1").status_code, 404)

    def test_folders_create_move_rename_dissolve(self):
        a = self.upload(make_epub([LONG]), "a.epub")
        self.assertEqual(self.c.post("/api/books/folders", json={"path": "Romane / Krimis"}, headers=H).json()["path"],
                         "Romane/Krimis")
        self.assertEqual(self.c.get("/api/books").json()["folders"], ["Romane", "Romane/Krimis"])
        r = self.c.patch(f"/api/books/{a['id']}", json={"folder": "Romane/Krimis"}, headers=H)
        self.assertEqual(r.json()["folder"], "Romane/Krimis")
        # umbenennen nimmt Bücher und Unterordner mit
        self.c.post("/api/books/folders/move", json={"from": "Romane", "to": "Belletristik"}, headers=H)
        lst = self.c.get("/api/books").json()
        self.assertEqual(lst["folders"], ["Belletristik", "Belletristik/Krimis"])
        self.assertEqual(lst["books"][0]["folder"], "Belletristik/Krimis")
        # auflösen: Inhalt wandert eine Ebene nach oben
        self.c.post("/api/books/folders/move", json={"from": "Belletristik/Krimis", "dissolve": True}, headers=H)
        lst = self.c.get("/api/books").json()
        self.assertEqual(lst["folders"], ["Belletristik"])
        self.assertEqual(lst["books"][0]["folder"], "Belletristik")

    def test_upload_limit_is_500_mb(self):
        self.assertEqual(MAX_EPUB_BYTES, 500 * 1024 * 1024)
        r = self.c.post("/api/books", content=b"%PDF-" + b"\x00" * MAX_EPUB_BYTES,
                        headers={**H, "X-Filename": "gross.pdf"})
        self.assertEqual(r.status_code, 413)
        self.assertEqual(r.json()["detail"], "Datei ist größer als 500 MB")

    def test_folder_rules(self):
        self.assertEqual(main._norm_folder("../../etc/./x"), "etc/x")
        r = self.c.post("/api/books/folders", json={"path": "a/b/c/d/e"}, headers=H)
        self.assertEqual(r.status_code, 400)
        self.c.post("/api/books/folders", json={"path": "a/b"}, headers=H)
        r = self.c.post("/api/books/folders/move", json={"from": "a", "to": "a/b/x"}, headers=H)
        self.assertEqual(r.status_code, 400)
        self.assertEqual(self.c.post("/api/books/folders", json={"path": "x"}).status_code, 403)  # ohne Header


if __name__ == "__main__":
    unittest.main()
