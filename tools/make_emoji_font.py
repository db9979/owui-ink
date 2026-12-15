#!/usr/bin/env python3
"""Emoji-Schrift für das Gerät erzeugen: Noto Emoji (einfarbig, SIL OFL 1.1) als statische Regular-Schrift.

  pip install fonttools
  python3 tools/make_emoji_font.py [--src NotoEmoji[wght].ttf]

Ohne --src wird die Schrift von github.com/google/fonts geladen. Ergebnis:
  firmware/components/ui/assets/fonts/NotoEmoji-Subset.ttf  Rückfallschrift (LVGL font->fallback)
  firmware/components/core/src/emoji_set.inc                Codepoints, die das Gerät zeichnen kann
                                                            (Inter oder Noto Emoji) – für CleanGlyphs()
Aufgenommen wird alles, was Noto Emoji ab U+2000 hat und Inter nicht schon kann. Variantenzeichen,
Verbinder (ZWJ), Hauttöne und Tag-Zeichen fehlen absichtlich: CleanGlyphs() entfernt sie aus dem Text.
"""
import argparse
import io
import pathlib
import sys
import urllib.request

try:
    from fontTools import subset
    from fontTools.ttLib import TTFont
    from fontTools.varLib import instancer
except ImportError:
    sys.exit("fontTools fehlt: pip install fonttools")

ROOT = pathlib.Path(__file__).resolve().parent.parent
FONTS = ROOT / "firmware/components/ui/assets/fonts"
INC = ROOT / "firmware/components/core/src/emoji_set.inc"
URL = "https://raw.githubusercontent.com/google/fonts/main/ofl/notoemoji/NotoEmoji%5Bwght%5D.ttf"

SKIP = {0x200D, 0x20E3, 0xFE0E, 0xFE0F}


def skip(cp):
    return cp in SKIP or 0x1F3FB <= cp <= 0x1F3FF or 0xE0000 <= cp <= 0xE007F or cp >= 0xF0000


# Muss zu InEmojiRange() in glyphs.cc passen: nur in diesen Bereichen entfernt CleanGlyphs Unbekanntes
def in_range(cp):
    return 0x2190 <= cp <= 0x2BFF or 0x1F000 <= cp <= 0x1FAFF or 0x3030 <= cp <= 0x303D or 0x3297 <= cp <= 0x3299


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", help="NotoEmoji[wght].ttf (sonst Download)")
    a = ap.parse_args()
    data = pathlib.Path(a.src).read_bytes() if a.src else urllib.request.urlopen(URL, timeout=60).read()
    var = TTFont(io.BytesIO(data))
    font = instancer.instantiateVariableFont(var, {"wght": 400}) if "fvar" in var else var
    buf = io.BytesIO()
    font.save(buf)

    inter = set(TTFont(FONTS / "Inter-Regular.ttf").getBestCmap()) & set(TTFont(FONTS / "Inter-SemiBold.ttf").getBestCmap())
    emoji = [cp for cp in TTFont(io.BytesIO(buf.getvalue())).getBestCmap() if cp >= 0x2000 and cp not in inter and not skip(cp)]

    opt = subset.Options()
    opt.layout_features = []  # keine Ligaturen: LVGL zeichnet Zeichen für Zeichen
    opt.hinting = False
    opt.name_IDs = ["*"]
    opt.notdef_outline = True
    sub = subset.Subsetter(opt)
    out = TTFont(io.BytesIO(buf.getvalue()))
    sub.populate(unicodes=emoji)
    sub.subset(out)
    dst = FONTS / "NotoEmoji-Subset.ttf"
    out.save(dst)

    drawable = sorted(cp for cp in set(emoji) | inter if in_range(cp))
    lines = [", ".join(f"0x{cp:X}" for cp in drawable[i:i + 10]) + "," for i in range(0, len(drawable), 10)]
    INC.write_text("// Erzeugt von tools/make_emoji_font.py – nicht von Hand ändern.\n"
                   "// Codepoints in Emoji-Bereichen, die Inter oder Noto Emoji zeichnen können (sortiert).\n"
                   + "\n".join(lines) + "\n")
    print(f"{dst.relative_to(ROOT)}: {len(emoji)} Zeichen, {dst.stat().st_size // 1024} KB; "
          f"{INC.relative_to(ROOT)}: {len(drawable)} Codepoints")


if __name__ == "__main__":
    main()
