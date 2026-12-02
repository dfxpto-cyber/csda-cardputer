#!/usr/bin/env python3
"""Gera main/icons.h: ícones das aplicações, 64x64 a 1 bit.

Uso: python3 tools/make_icons.py [pré-visualização.png]
Os ícones são desenhados com formas simples e traço grosso, para se
verem bem num ecrã de 1,14" e por quem tem pouca visão.
"""
import math
import sys
from PIL import Image, ImageDraw

S = 64
W = 5  # espessura do traço


def new():
    im = Image.new("1", (S, S), 0)
    return im, ImageDraw.Draw(im)


def documentos():
    im, d = new()
    d.polygon([(12, 4), (40, 4), (52, 16), (52, 60), (12, 60)], outline=1, width=W)
    d.line([(38, 4), (38, 18), (52, 18)], fill=1, width=W - 1)
    for y in (28, 38, 48):
        d.line([(20, y), (44, y)], fill=1, width=4)
    return im


def musica():
    im, d = new()
    d.ellipse([6, 40, 26, 58], fill=1)
    d.ellipse([36, 34, 56, 52], fill=1)
    d.line([(23, 48), (23, 10)], fill=1, width=W)
    d.line([(53, 42), (53, 4)], fill=1, width=W)
    d.polygon([(21, 6), (55, 0), (55, 12), (21, 18)], fill=1)
    return im


def radio():
    im, d = new()
    d.line([(14, 24), (46, 4)], fill=1, width=4)
    d.rounded_rectangle([4, 22, 60, 60], radius=7, outline=1, width=W)
    d.ellipse([12, 30, 34, 52], outline=1, width=W)
    d.ellipse([20, 38, 26, 44], fill=1)
    for y in (32, 41, 50):
        d.line([(40, y), (52, y)], fill=1, width=4)
    return im


def calculadora():
    im, d = new()
    d.rounded_rectangle([10, 2, 54, 62], radius=6, outline=1, width=W)
    d.rectangle([17, 9, 47, 21], fill=1)
    for r in range(3):
        for c in range(3):
            x, y = 17 + c * 11, 28 + r * 11
            d.rectangle([x, y, x + 7, y + 7], fill=1)
    return im


def notas_texto():
    im, d = new()
    d.rectangle([6, 8, 44, 60], outline=1, width=W)
    for y in (22, 32, 42):
        d.line([(13, y), (30, y)], fill=1, width=4)
    # lápis inclinado
    d.line([(30, 50), (56, 10)], fill=1, width=9)
    d.polygon([(26, 58), (27, 47), (34, 52)], fill=1)
    return im


def notas_audio():
    im, d = new()
    d.rounded_rectangle([22, 2, 42, 38], radius=10, fill=1)
    d.arc([12, 14, 52, 48], start=0, end=180, fill=1, width=W)
    d.line([(32, 48), (32, 58)], fill=1, width=W)
    d.line([(20, 60), (44, 60)], fill=1, width=W)
    return im


def definicoes():
    im, d = new()
    cx = cy = 32
    pts = []
    teeth = 8
    for i in range(teeth * 4):
        a = 2 * math.pi * i / (teeth * 4)
        r = 29 if (i % 4) in (1, 2) else 21
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    d.polygon(pts, fill=1)
    d.ellipse([cx - 9, cy - 9, cx + 9, cy + 9], fill=0)
    return im


def beacons():
    im, d = new()
    # torre com ondas de rádio dos dois lados
    d.polygon([(32, 26), (22, 62), (42, 62)], outline=1, width=W)
    d.ellipse([27, 21, 37, 31], fill=1)
    for r in (13, 23):
        d.arc([32 - r, 26 - r, 32 + r, 26 + r], start=140, end=220, fill=1, width=W - 1)
        d.arc([32 - r, 26 - r, 32 + r, 26 + r], start=-40, end=40, fill=1, width=W - 1)
    return im


def comando():
    im, d = new()
    # comando de televisão, com ondas a sair da ponta
    d.rounded_rectangle([20, 18, 44, 62], radius=6, outline=1, width=W)
    d.ellipse([28, 25, 36, 33], fill=1)
    for y in (40, 48):
        d.rectangle([26, y, 30, y + 4], fill=1)
        d.rectangle([34, y, 38, y + 4], fill=1)
    for r in (8, 15):
        d.arc([32 - r, 12 - r, 32 + r, 12 + r], start=220, end=320, fill=1, width=W - 1)
    return im


def transferencia():
    im, d = new()
    # duas setas, uma para cima e outra para baixo, sobre uma onda de Wi-Fi
    d.line([(20, 58), (20, 18)], fill=1, width=W + 1)
    d.polygon([(8, 24), (20, 6), (32, 24)], fill=1)
    d.line([(44, 6), (44, 46)], fill=1, width=W + 1)
    d.polygon([(32, 40), (44, 58), (56, 40)], fill=1)
    return im


def jogos():
    im, d = new()
    d.rounded_rectangle([2, 16, 62, 52], radius=14, outline=1, width=W)
    # cruz direccional
    d.rectangle([12, 31, 26, 37], fill=1)
    d.rectangle([16, 27, 22, 41], fill=1)
    # botões
    d.ellipse([38, 26, 46, 34], fill=1)
    d.ellipse([46, 34, 54, 42], fill=1)
    return im


ICONS = [
    ("ICON_DOCUMENTOS", documentos),
    ("ICON_MUSICA", musica),
    ("ICON_CALCULADORA", calculadora),
    ("ICON_NOTAS_TEXTO", notas_texto),
    ("ICON_NOTAS_AUDIO", notas_audio),
    ("ICON_BEACONS", beacons),
    ("ICON_COMANDO", comando),
    ("ICON_TRANSFER", transferencia),
    ("ICON_JOGOS", jogos),
    ("ICON_DEFINICOES", definicoes),
]


def to_bytes(im):
    out = []
    px = im.load()
    for y in range(S):
        for xb in range(S // 8):
            b = 0
            for i in range(8):
                if px[xb * 8 + i, y]:
                    b |= 0x80 >> i
            out.append(b)
    return out


def main():
    imgs = [(n, f()) for n, f in ICONS]
    lines = [
        "/* Gerado por tools/make_icons.py: não editar à mão. */",
        "#pragma once",
        "#include <stdint.h>",
        "",
        f"#define ICON_SIZE {S}",
        "",
    ]
    for n, im in imgs:
        b = to_bytes(im)
        lines.append(f"static const uint8_t {n}[{len(b)}] = {{")
        for i in range(0, len(b), 16):
            lines.append("\t" + ", ".join(f"0x{v:02x}" for v in b[i:i + 16]) + ",")
        lines.append("};")
        lines.append("")
    open("main/icons.h", "w").write("\n".join(lines))
    if len(sys.argv) > 1:
        sheet = Image.new("RGB", (S * len(imgs) * 2 + 16 * len(imgs), S * 2 + 16), (0, 0, 0))
        for i, (_, im) in enumerate(imgs):
            big = im.resize((S * 2, S * 2), Image.NEAREST).convert("RGB")
            sheet.paste(big, (i * (S * 2 + 16) + 8, 8))
        sheet.save(sys.argv[1])


if __name__ == "__main__":
    main()
