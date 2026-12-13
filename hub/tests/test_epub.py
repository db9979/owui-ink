# SPDX-License-Identifier: MIT
"""EPUB → Markdown-Kapitel (python3 -m unittest discover -s hub/tests)."""
import io
import sys
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app.epub import EpubError, parse_epub, xhtml_to_markdown  # noqa: E402


def make_epub(chapters, nav=True, extra=None) -> bytes:
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z:
        z.writestr("mimetype", "application/epub+zip")
        z.writestr("META-INF/container.xml", """<?xml version="1.0"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>""")
        items = "".join(f'<item id="c{i}" href="text/c{i}.xhtml" media-type="application/xhtml+xml"/>' for i in range(len(chapters)))
        refs = "".join(f'<itemref idref="c{i}"/>' for i in range(len(chapters)))
        if nav:
            items += '<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>'
        z.writestr("OEBPS/content.opf", f"""<?xml version="1.0"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
<dc:title>Effi Briest</dc:title><dc:creator>Theodor Fontane</dc:creator></metadata>
<manifest>{items}</manifest><spine>{refs}</spine></package>""")
        if nav:
            links = "".join(f'<li><a href="text/c{i}.xhtml">Kapitel {i + 1}</a></li>' for i in range(len(chapters)))
            z.writestr("OEBPS/nav.xhtml", f'<html xmlns="http://www.w3.org/1999/xhtml"><body><nav><ol>{links}</ol></nav></body></html>')
        for i, body in enumerate(chapters):
            z.writestr(f"OEBPS/text/c{i}.xhtml", f'<html xmlns="http://www.w3.org/1999/xhtml"><head><title>x</title>'
                                                 f'<style>p{{}}</style></head><body>{body}</body></html>')
        for name, data in (extra or {}).items():
            z.writestr(name, data)
    return b.getvalue()


LONG = "<p>" + "In Front des Herrenhauses fiel heller Sonnenschein auf die Dorfstraße. " * 3 + "</p>"


class EpubTest(unittest.TestCase):
    def test_book(self):
        book = parse_epub(make_epub([
            "<p>Cover</p>",  # zu kurz: fällt weg
            "<h1>Erstes Kapitel</h1>" + LONG + "<p>Sie sagte <em>leise</em>: <strong>Ja</strong>.</p>",
            "<h2>Zweites</h2><ul><li>eins</li><li>zwei</li></ul>" + LONG,
        ]))
        self.assertEqual(book.title, "Effi Briest")
        self.assertEqual(book.author, "Theodor Fontane")
        self.assertEqual([t for t, _ in book.chapters], ["Kapitel 2", "Kapitel 3"])  # Titel aus nav
        md = book.chapters[0][1]
        self.assertTrue(md.startswith("# Erstes Kapitel\n\nIn Front"))
        self.assertIn("Sie sagte *leise*: **Ja**.", md)
        self.assertIn("- eins\n\n- zwei", book.chapters[1][1])
        self.assertNotIn("p{}", md)  # style übersprungen

    def test_titles_from_headings_without_nav(self):
        book = parse_epub(make_epub(["<h1>Anfang</h1>" + LONG], nav=False))
        self.assertEqual(book.chapters[0][0], "Anfang")

    def test_long_chapter_is_split(self):
        book = parse_epub(make_epub(["<h1>Lang</h1>" + LONG * 600], nav=False))
        self.assertGreater(len(book.chapters), 1)
        self.assertEqual(book.chapters[1][0], "Lang (2)")

    def test_rejects(self):
        with self.assertRaises(EpubError):
            parse_epub(b"kein zip")
        with self.assertRaises(EpubError):
            parse_epub(make_epub(["<p>x</p>"]))  # kein lesbarer Text
        bomb = make_epub([LONG], extra={"OEBPS/x.xml": "<!DOCTYPE x [<!ENTITY a 'b'>]><x>&a;</x>"})
        self.assertTrue(parse_epub(bomb).chapters)  # Datei wird gar nicht gelesen
        evil = io.BytesIO()
        with zipfile.ZipFile(evil, "w") as z:
            z.writestr("META-INF/container.xml", "<!DOCTYPE x [<!ENTITY a 'b'>]><container>&a;</container>")
        with self.assertRaises(EpubError):
            parse_epub(evil.getvalue())

    def test_markdown_basics(self):
        md, head = xhtml_to_markdown(b"<h3>Titel</h3><blockquote><p>Zitat</p></blockquote><hr/><p># kein Titel</p>")
        self.assertEqual(head, "Titel")
        self.assertEqual(md, "### Titel\n\n> Zitat\n\n---\n\nkein Titel")


if __name__ == "__main__":
    unittest.main()
