#!/usr/bin/env python3
"""Prepara imagens PNG para os jogos do cartão: 240x64 no máximo, paleta e,
se houver até 16 cores, 4 bits por pixel. Assim o aparelho descomprime-as
com pouca memória (uma janela de 8 KB em vez de 32 KB).

    python3 tools/png_jogo.py jogos/*/*.png
"""
import sys
from PIL import Image

for f in sys.argv[1:]:
    im = Image.open(f)
    im.load()
    if im.width > 240 or im.height > 64:
        im.thumbnail((240, 64), Image.NEAREST)
    if im.mode != "P":
        im = im.convert("RGB").quantize(colors=16 if len((im.convert("RGB").getcolors(1 << 20) or [0] * 99)) <= 16 else 256)
    used = sorted(i for _, i in (im.getcolors(256) or []))
    if used and used[-1] >= len(used):
        im = im.remap_palette(used + [i for i in range(256) if i not in used])
    n = len(used)
    bits = 4 if n <= 16 else 8
    if n <= 2:
        bits = 1
    elif n <= 4:
        bits = 2
    im.save(f, optimize=True, bits=bits)
    print(f"{f}: {im.width}x{im.height}, {n} cores, {bits} bits")
