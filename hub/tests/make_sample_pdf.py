# SPDX-License-Identifier: MIT
"""Kleines Beispiel-PDF mit zwei Überschriften auf stdout – für den Browser-Test der Hub-Oberfläche."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pdf_sample import PARA, make_pdf  # noqa: E402

sys.stdout.buffer.write(make_pdf([["!Einleitung", ""] + PARA, PARA, ["!Hauptteil", ""] + PARA],
                                 title="Physik-Skript", author="Prof. Muster"))
