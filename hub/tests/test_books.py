"""Bücher: PDF → Kapitel und Ordner (python3 -m unittest discover -s hub/tests)."""
import os
import sys
import tempfile
import unittest
from pathlib import Path

os.environ.setdefault("OWUI_INK_DATA_DIR", tempfile.mkdtemp())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402
from app.epub import MAX_EPUB_BYTES  # noqa: E402
from app.pdf import PdfError, page_to_paragraphs, parse_pdf  # noqa: E402
from pdf_sample import PARA, make_pdf  # noqa: E402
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
        b = parse_pdf(pdf, "datei")
        self.assertEqual((b.title, b.author), ("Effi Briest", "Theodor Fontane"))
        self.assertEqual([t for t, _ in b.chapters], ["Erstes Kapitel", "Zweites Kapitel"])
        self.assertIn("Innstetten", b.chapters[1][1])

    def test_without_outline_split_by_pages(self):
        b = parse_pdf(make_pdf([PARA] * 30), "Mein Skript")
        self.assertEqual(b.title, "Mein Skript")
        self.assertEqual(b.chapters[0][0], "Seiten 1–12")
        self.assertEqual(b.chapters[-1][0], "Seiten 25–30")

    def test_headings_without_outline_become_chapters(self):
        b = parse_pdf(make_pdf([["!Erster Teil", ""] + PARA, PARA, ["!Zweiter Teil", ""] + PARA]), "x")
        self.assertEqual([t for t, _ in b.chapters], ["Erster Teil", "Zweiter Teil"])
        self.assertNotIn("Erster Teil", b.chapters[0][1])
        self.assertIn("Dann kam Innstetten.\n\nEr grüßte", b.chapters[0][1])  # Leerzeile = neuer Absatz

    def test_markdown_lookalikes_are_escaped(self):
        b = parse_pdf(make_pdf([["# keine Überschrift.", "", "1. keine Liste.", ""] + PARA]), "x")
        md = b.chapters[0][1]
        self.assertIn("\\# keine", md)
        self.assertIn("1\\. keine", md)

    def test_rejects_scans_and_garbage(self):
        with self.assertRaises(PdfError):
            parse_pdf(make_pdf([[], []]), "scan")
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
