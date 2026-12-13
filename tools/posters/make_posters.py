#!/usr/bin/env python3
"""Standby- und Aus-Bild für plus_hal (Metalio E-Ink4 Plus) erzeugen.

plus_hal zeigt diese Bilder selbst an (Bereitschaft per Power-Taste, Tiefschlaf). Format laut
firmware/components/plus_hal/include/asset_contract.h: natives Querformat 1216×684,
Bereitschaft als Gray4 (gerades x im unteren Halbbyte, 15 = weiß), Aus als Mono1 (1 = schwarz).
Gezeichnet wird im Hochformat 684×1216 wie die Oberfläche: logisch (x, y) → physisch (y, 683 − x).

    python3 tools/posters/make_posters.py      # schreibt nach firmware/components/plus_hal/assets
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
FONTS = ROOT / "firmware/components/ui/assets/fonts"
OUT = ROOT / "firmware/components/plus_hal/assets"
GEN = ROOT / "firmware/components/plus_hal/generated"
W, H = 684, 1216


def poster(lines) -> Image.Image:
    im = Image.new("L", (W, H), 255)
    d = ImageDraw.Draw(im)
    y = 470
    for text, size, bold, gray in lines:
        f = ImageFont.truetype(str(FONTS / ("Inter-SemiBold.ttf" if bold else "Inter-Regular.ttf")), size)
        w = d.textlength(text, font=f)
        d.text(((W - w) / 2, y), text, font=f, fill=gray)
        y += int(size * 1.6)
    d.rounded_rectangle((W // 2 - 48, 330, W // 2 + 48, 426), radius=48, outline=17, width=6)
    d.line((W // 2, 312, W // 2, 370), fill=17, width=6)
    return im


def to_native(im: Image.Image) -> Image.Image:
    return im.rotate(90, expand=True)  # (x, y) → (y, 683 − x)


def gray4(im: Image.Image) -> bytes:
    n = to_native(im)
    px = n.load()
    out = bytearray(1216 * 684 // 2)
    for y in range(684):
        for x in range(0, 1216, 2):
            a, b = px[x, y] >> 4, px[x + 1, y] >> 4
            out[(y * 1216 + x) // 2] = a | (b << 4)
    return bytes(out)


def mono1(im: Image.Image) -> bytes:
    n = to_native(im)
    px = n.load()
    out = bytearray(1216 * 684 // 8)
    for y in range(684):
        for x in range(1216):
            if px[x, y] < 128:
                i = y * 1216 + x
                out[i // 8] |= 0x80 >> (i & 7)
    return bytes(out)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    GEN.mkdir(parents=True, exist_ok=True)
    lock = gray4(poster([("OWUI Ink", 64, True, 17), ("Bereitschaft", 40, False, 26),
                         ("Power-Taste kurz drücken", 30, False, 120), ("Press power to wake", 26, False, 140)]))
    deep = mono1(poster([("OWUI Ink", 64, True, 0), ("Ausgeschaltet", 40, False, 0),
                         ("Power-Taste 5 s halten", 30, False, 0), ("Hold power for 5 s", 26, False, 0)]))
    (OUT / "app_lockscreen.bin").write_bytes(lock)
    (OUT / "app_deep_sleep.bin").write_bytes(deep)
    (GEN / "app_assets.h").write_text(
        "// Erzeugt von tools/posters/make_posters.py\n#pragma once\n#include \"asset_contract.h\"\nnamespace app_assets {\n"
        f"constexpr plus_assets::Descriptor Lock{{plus_assets::Format::Gray4,1216,684,{len(lock)}}};\n"
        f"constexpr plus_assets::Descriptor Deep{{plus_assets::Format::Mono1,1216,684,{len(deep)}}};\n}}\n", "ascii")
    print("Bilder geschrieben:", len(lock), len(deep))


if __name__ == "__main__":
    main()
