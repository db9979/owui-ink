#!/usr/bin/env python3
"""Neue UI-Texte (StrIds) anlegen: hängt sie vor `Count` an, deutsch und englisch.

  python3 tools/addstr.py WsTitle "Werkstatt" "Workshop" [ID "de" "en" ...]

Liest i18n.h und i18n.cc vollständig ein, ändert im Speicher und schreibt erst, wenn alles passt.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
H = ROOT / "firmware/components/core/include/owui/i18n.h"
C = ROOT / "firmware/components/core/src/i18n.cc"


def main(args):
    if not args or len(args) % 3:
        sys.exit(__doc__)
    s, t = H.read_text(), C.read_text()
    de_end = t.index("};\n\nconstexpr const char* kEn")
    en_end = t.index("};\n\nstd::atomic")
    ids, des, ens = args[0::3], args[1::3], args[2::3]
    for i in ids:
        if not i.isidentifier():
            sys.exit(f"Ungültiger Name: {i}")
        if f"    {i},\n" in s:
            sys.exit(f"Gibt es schon: {i}")
    esc = lambda x: x.replace("\\", "\\\\").replace('"', '\\"')
    marker = "    Count  //"
    assert s.count(marker) == 1, "Count-Marke in i18n.h nicht gefunden"
    s2 = s.replace(marker, "".join(f"    {i},\n" for i in ids) + marker)
    t2 = t[:en_end] + "".join(f'    "{esc(x)}",\n' for x in ens) + t[en_end:]
    de_end = t2.index("};\n\nconstexpr const char* kEn")
    t2 = t2[:de_end] + "".join(f'    "{esc(x)}",\n' for x in des) + t2[de_end:]
    assert len(s2) > len(s) and len(t2) > len(t)
    H.write_text(s2)
    C.write_text(t2)
    print(f"{len(ids)} Texte angelegt")


if __name__ == "__main__":
    main(sys.argv[1:])
