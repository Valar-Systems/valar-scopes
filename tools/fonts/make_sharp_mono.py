"""Generate include/SharpMonoFont.h: the sharp layer's smooth monospace text (VLW, 8-bit alpha) for the big screens.

    python -X utf8 -I tools/fonts/make_sharp_mono.py <DejaVuSansMono[-Bold].ttf> include/SharpMonoFont.h

WHY FIXED CELLS. Every radar string today is LovyanGFX's Font0: a 6 x 8 px cell, advance 6, height 8, caps on rows
0..6. The layout code measures with textWidth/fontHeight and offsets by design constants. So each glyph here is drawn
on a cell of exactly 6S x 8S pixels (S = 2 at 480, 3 at 720), with xAdvance 6S, the cap top at the cell's top row
and the baseline at row 7S; ink is kept inside the cell's width and may overhang it above and below. textWidth is then 6S per character and fontHeight 8S, exactly S times Font0, and every box,
centring and collision count the radar computes scales with it -- the 1.28's layout, drawn at the panel's own pixels.

The VLW header's size field is 21S because LovyanGFX takes the space width as size * 2 / 7 (lgfx_fonts.cpp,
VLWfont::loadFont), which makes the space 6S as well. ascent 7S, descent S: yAdvance = 8S.

CAP FONTS (REG-SHARP-CAPS, 2026-12-08). The owner picks the big screens' cap height in mm, so a font can also be made
for a cap of c px that is not 7S: its cell is round(6c/7) x round(8c/7), the same proportions as Font0's, with the cap
top at the cell's top row and the baseline at row c. The S fonts are exactly the c = 7S case (cells 6S x 8S), and are
made by the same function with the same numbers, so their bytes do not change. The size field is (7 * cell width + 1)
// 2, the smallest whose size * 2 / 7 is the cell width (21S for the S fonts). include/UiScale.h derives the same cell
from ui::kCapPx (the text-size step's cap on the panel, or the host-render override SHARP_CAP_PX).

The font: DejaVu Sans Mono (Bitstream Vera licence; DejaVu changes public domain), rasterised by Pillow/FreeType with
its own anti-aliasing. The output is a derivative and is named SharpMono, as the licence asks of modified versions.
The generator prints counts only; the header records the TTF's sha256 and the Pillow/FreeType versions it was made with.
"""
import hashlib
import struct
import sys

from PIL import Image, ImageDraw, ImageFont, features
import PIL

FIRST, LAST = 0x21, 0x7E          # printable ASCII; the space is LovyanGFX's own (spaceWidth)
SCALES = (2, 3)
# Cap fonts beyond the S fonts' 14 and 21: 13 px is the 2.8's cap at the owner's 2.0 mm (REG-SHARP-STEP1), 18 px was
# the 2.5 mm picture at 720 (REG-SHARP-CAPS). 20 and 26 px are the STALE line's caps at the owner's 3.0 mm exception
# (the 2.8 and the 2.1; the 4-inch's 21 is the S = 3 font) -- REG-STALE-CAP, include/UiScale.h's kStaleCapPx.
CAPS = (13, 18, 20, 26)


def cell_for(cap):
    """Font0's proportions at a cap of cap px: round(6c/7) x round(8c/7). Must match include/UiScale.h."""
    return (6 * cap + 3) // 7, (8 * cap + 3) // 7


def cap_height(font):
    left, top, right, bottom = font.getbbox("H", anchor="ls")
    return -top


def font_for(ttf, cap):
    """The largest em (in 1/8 px steps) whose 'H' is no taller than cap px."""
    em = cap * 1.0
    best = None
    while em < cap * 2.5:
        f = ImageFont.truetype(ttf, size=em)
        if cap_height(f) <= cap:
            best = (em, f)
        em += 0.125
    return best


def vlw(ttf, cap, cw, ch):
    base = cap
    em, font = font_for(ttf, cap)
    glyphs = []       # (codepoint, width, height, dY, dX, bitmap)
    hclipped = 0
    for cp in range(FIRST, LAST + 1):
        c = chr(cp)
        adv = font.getlength(c)
        # Draw on a canvas three cells wide and tall, the cell in the middle, so no ink is lost to the canvas edge.
        big = Image.new("L", (cw * 3, ch * 3), 0)
        ImageDraw.Draw(big).text((cw + (cw - adv) / 2.0, ch + base), c, font=font, fill=255, anchor="ls")
        bbox = big.getbbox()
        if bbox is None:
            continue
        left, top, right, bottom = bbox
        # Horizontally the ink is kept inside the cell [cw, 2cw): LovyanGFX's textWidth takes max(advance,
        # dX + width) per glyph, so ink past the advance would make a string wider than 6S per character.
        if left < cw or right > 2 * cw:
            hclipped += 1
        left, right = max(left, cw), min(right, 2 * cw)
        # Vertically nothing is clipped: ascenders and descenders overhang the cell, as any font's do. The line metrics
        # (yAdvance 8S, ascent 7S) are pinned to the cell after loading (include/UiScale.h, SharpFont).
        bmp = big.crop((left, top, right, bottom))
        glyphs.append((cp, right - left, bottom - top, (ch + base) - top, left - cw, bmp.tobytes()))
    glyphs.insert(0, (0x20, 0, 0, 0, 0, b""))   # the space: advance cw, no ink (textWidth reads its advance)
    out = bytearray()
    out += struct.pack(">6i", len(glyphs), 11, (7 * cw + 1) // 2, 0, cap, ch - cap)
    for cp, w, h, dy, dx, _ in glyphs:
        # unicode, height, width, xAdvance, dY (bitmap top above the baseline), dX, padding
        out += struct.pack(">7i", cp, h, w, cw, dy, dx, 0)
    for *_, bmp in glyphs:
        out += bmp
    return bytes(out), em, hclipped, len(glyphs)


def main():
    if len(sys.argv) != 3:
        print("usage: make_sharp_mono.py <ttf> <out.h>")
        return 2
    ttf, out = sys.argv[1], sys.argv[2]
    digest = hashlib.sha256(open(ttf, "rb").read()).hexdigest()
    ft = features.version("freetype2")
    lines = [
        "#pragma once",
        "// GENERATED by tools/fonts/make_sharp_mono.py -- do not edit. The sharp layer's smooth monospace text: VLW",
        "// (8-bit alpha) in fixed 6S x 8S cells, S = 2 (480 px) and 3 (720 px). See the generator for why fixed cells.",
        "// Plus cap fonts, kSharpMonoCap<c>, on cells of Font0's proportions; include/UiScale.h picks one by ui::kCapPx.",
        "//",
        "// SharpMono is a derivative of DejaVu Sans Mono: Copyright (c) 2003 by Bitstream, Inc. All Rights Reserved.",
        "// Bitstream Vera is a trademark of Bitstream, Inc. DejaVu changes are in public domain. Licence (Bitstream",
        "// Vera): include/fonts/LICENSE-SharpMono.txt.",
        "//",
        f"// source TTF sha256 {digest}; Pillow {PIL.__version__}, FreeType {ft}.",
        "// Compiled only where ui::kSharpText is on (include/UiScale.h): never in the 1.28 image.",
        "#include <cstdint>",
        "",
        "namespace ui {",
    ]
    def emit(name, data):
        lines.append(f"alignas(4) inline constexpr uint8_t {name}[{len(data)}] = {{")
        for i in range(0, len(data), 24):
            lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 24]) + ",")
        lines.append("};")
        lines.append("")

    for s in SCALES:
        data, em, hclipped, n = vlw(ttf, 7 * s, 6 * s, 8 * s)
        print(f"S={s}: {n} glyphs, cell {6 * s}x{8 * s}, em {em:.3f} px, {len(data)} bytes, ink cut at the cell side {hclipped}")
        lines.append(f"// S = {s}: {n} glyphs, cell {6 * s} x {8 * s} px, em {em:.3f} px, {len(data)} bytes.")
        emit(f"kSharpMono{s}", data)
    for cap in CAPS:
        cw, ch = cell_for(cap)
        data, em, hclipped, n = vlw(ttf, cap, cw, ch)
        print(f"cap={cap}: {n} glyphs, cell {cw}x{ch}, em {em:.3f} px, {len(data)} bytes, ink cut at the cell side {hclipped}")
        lines.append(f"// cap {cap} px: {n} glyphs, cell {cw} x {ch} px, em {em:.3f} px, {len(data)} bytes.")
        emit(f"kSharpMonoCap{cap}", data)
    lines.append("}  // namespace ui")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
