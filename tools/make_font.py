#!/usr/bin/env python3
"""Gera main/font8x16.h (Latin-1: 0x20-0x7E e 0xA0-0xFF) a partir de
DejaVu Sans Mono Bold (licença Bitstream Vera / DejaVu, livre)."""
import sys
from PIL import Image, ImageDraw, ImageFont

ttf = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
out = sys.argv[2] if len(sys.argv) > 2 else "main/font8x16.h"
W, H = 8, 16
font = ImageFont.truetype(ttf, 13)
codes = list(range(0x20, 0x7F)) + list(range(0xA0, 0x100))
asc, desc = font.getmetrics()
lines = ["/* Gerado por tools/make_font.py a partir de DejaVu Sans Mono Bold. */",
         "#pragma once", "#include <stdint.h>",
         f"#define FONT_W {W}", f"#define FONT_H {H}",
         "/* índice: 0x20-0x7E -> 0..94, 0xA0-0xFF -> 95..190 */",
         f"static const uint8_t font8x16[{len(codes)}][{H}] = {{"]
for c in codes:
    img = Image.new("1", (W, H), 0)
    d = ImageDraw.Draw(img)
    d.text((0, H - asc - desc + (asc + desc - 15)//2 + 0), chr(c), font=font, fill=1)
    rows = []
    for y in range(H):
        b = 0
        for x in range(W):
            if img.getpixel((x, y)):
                b |= 0x80 >> x
        rows.append(f"0x{b:02x}")
    lines.append("    {" + ",".join(rows) + f"}}, /* U+{c:04X} */")
lines.append("};")
open(out, "w").write("\n".join(lines) + "\n")
print(out, len(codes), "glifos")
