#!/usr/bin/env python3
"""Erzeugt firmware/components/core/src/word_lists.inc aus de.txt und en.txt.

Die Listen sind grob nach Häufigkeit sortiert (früher = wichtiger);
Doppelte (ohne Groß-/Kleinschreibung) fallen weg.
Aufruf: python3 tools/wordlists/gen.py
"""
import pathlib

here = pathlib.Path(__file__).resolve().parent
target = here.parents[1] / "firmware/components/core/src/word_lists.inc"
out = ["// SPDX-License-Identifier: MIT",
       "// Eingebaute Wortlisten für Wortvorschläge (selbst zusammengestellt, grob nach Häufigkeit).",
       "// Erzeugt aus tools/wordlists/{de,en}.txt – bitte dort ändern.", ""]
for lang, var in (("de", "kWordsDe"), ("en", "kWordsEn")):
    seen, words = set(), []
    for w in (here / f"{lang}.txt").read_text(encoding="utf-8").split():
        k = w.lower()
        if k in seen or (len(w) < 2 and w != "I"):
            continue
        seen.add(k)
        words.append(w)
    out.append(f"constexpr const char* {var}[] = {{")
    line = "   "
    for w in words:
        t = f' "{w}",'
        if len(line) + len(t) > 110:
            out.append(line)
            line = "   "
        line += t
    out += [line, "};", ""]
target.write_text("\n".join(out), encoding="utf-8")
print(target, "geschrieben")
