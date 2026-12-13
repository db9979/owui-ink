# SPDX-License-Identifier: MIT
"""Kleines Beispiel-EPUB (gemeinfreier Text) auf stdout – für den End-to-End-Test des virtuellen Geräts."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_epub import make_epub  # noqa: E402

P = ("<p>In Front des schon seit Kurfürst Georg Wilhelm von der Familie von Briest bewohnten Herrenhauses zu "
     "Hohen-Cremmen fiel heller Sonnenschein auf die mittagsstille Dorfstraße.</p>")
sys.stdout.buffer.write(make_epub(["<h1>Erstes Kapitel</h1>" + P * 30, "<h1>Zweites Kapitel</h1>" + P * 4]))
