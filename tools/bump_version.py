#!/usr/bin/env python3
"""Version an allen Stellen setzen – nie per Hand.

  python3 tools/bump_version.py patch|minor|major|0.15.0 [--notes "Kurztext"] [--date 2026-12-13]

Ändert VERSION, PROJECT_VER in firmware/CMakeLists.txt, den Status-Kopf im README und legt im CHANGELOG
einen neuen Abschnitt an (mit --notes als Eintrag unter „Geändert“, falls es noch keinen offenen gibt).
Jede Datei wird vollständig gelesen, im Speicher geändert und danach geprüft: keine Datei darf leer werden
oder schrumpfen (Lehre aus 0.14.1, als ein Einzeiler die CMakeLists geleert hatte).
"""
import argparse
import datetime
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def next_version(cur: str, how: str) -> str:
    if re.fullmatch(r"\d+\.\d+\.\d+", how):
        return how
    major, minor, patch = (int(x) for x in cur.split("."))
    if how == "major":
        return f"{major + 1}.0.0"
    if how == "minor":
        return f"{major}.{minor + 1}.0"
    if how == "patch":
        return f"{major}.{minor}.{patch + 1}"
    sys.exit(f"Unbekannt: {how}")


def bump(root: pathlib.Path, how: str, notes: str = "", date: str = "") -> str:
    files = {n: root / n for n in ("VERSION", "firmware/CMakeLists.txt", "README.md", "CHANGELOG.md")}
    old = {n: p.read_text(encoding="utf-8") for n, p in files.items()}
    cur = old["VERSION"].strip()
    new = next_version(cur, how)
    date = date or datetime.date.today().isoformat()
    out = dict(old)
    out["VERSION"] = new + "\n"
    out["firmware/CMakeLists.txt"], n1 = re.subn(
        r'set\(PROJECT_VER "[^"]*"\)', f'set(PROJECT_VER "{new}")', old["firmware/CMakeLists.txt"])
    out["README.md"], n2 = re.subn(r"\*\*Status: [0-9.]+", f"**Status: {new}", old["README.md"], count=1)
    if n1 != 1 or n2 != 1:
        sys.exit("PROJECT_VER oder README-Status nicht gefunden – nichts geändert")
    head = "## ["
    cl = old["CHANGELOG.md"]
    i = cl.index(head)
    entry = f"## [{new}] – {date}\n\n"
    if notes:
        entry += f"### Geändert\n- {notes}\n\n"
    out["CHANGELOG.md"] = cl[:i] + entry + cl[i:]
    for n, text in out.items():
        # kürzer nur um das, was die kürzere Versionsnummer spart (0.18.17 → 0.19.0)
        if not text.strip() or (n != "VERSION" and len(text) < len(old[n]) - max(0, len(cur) - len(new))):
            sys.exit(f"Abbruch: {n} wäre leer oder kürzer – nichts geändert")
    for n, text in out.items():
        files[n].write_text(text, encoding="utf-8")
    for n, p in files.items():  # nachlesen
        assert p.read_text(encoding="utf-8") == out[n], n
    return new


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("how")
    ap.add_argument("--notes", default="")
    ap.add_argument("--date", default="")
    ap.add_argument("--root", default=str(ROOT))
    a = ap.parse_args()
    print(bump(pathlib.Path(a.root), a.how, a.notes, a.date))
