#!/usr/bin/env python3
"""Gera main/scenes.h: as imagens dos sítios da aventura (240x64, 16 cores,
comprimidas em corridas de 4 bits: cada byte = (n-1)<<4 | cor).

Uso: python3 tools/make_scenes.py [pasta-para-pré-visualizações]
Desenhos simples, com formas grandes e cores contrastadas, para se verem
num ecrã de 1,14 polegadas. Cada imagem tem uma descrição falada em
aventura.c (adv_describe_scene) que tem de dizer o mesmo que o desenho.
"""
import sys, pathlib
from PIL import Image, ImageDraw

W, H = 240, 64
PAL = [
    (0, 0, 0),        # 0 preto
    (12, 22, 64),     # 1 céu da noite
    (34, 50, 110),    # 2 céu mais claro / montes ao longe
    (250, 238, 170),  # 3 lua, luz amarela suave
    (235, 235, 235),  # 4 branco
    (128, 128, 138),  # 5 pedra cinzenta
    (70, 64, 72),     # 6 xisto escuro
    (125, 72, 32),    # 7 madeira
    (255, 196, 40),   # 8 amarelo forte (luzes, cartaz)
    (205, 40, 40),    # 9 vermelho
    (40, 120, 50),    # 10 verde
    (150, 95, 210),   # 11 lilás (alfazema, figos)
    (215, 120, 40),   # 12 cobre / laranja
    (40, 95, 180),    # 13 água azul
    (232, 180, 140),  # 14 pele
    (230, 80, 160),   # 15 rosa
]


def new(sky=True):
    im = Image.new("P", (W, H), 1 if sky else 6)
    im.putpalette([c for rgb in PAL for c in rgb] + [0] * (768 - 48))
    return im, ImageDraw.Draw(im)


def stars(d, seed=3):
    import random
    r = random.Random(seed)
    for _ in range(18):
        x, y = r.randrange(W), r.randrange(0, 22)
        d.point((x, y), fill=4)


def moon(d, x=212, y=4):
    d.ellipse([x, y, x + 14, y + 14], fill=3)


def hills(d, y=34):
    d.polygon([(0, y), (40, y - 14), (90, y - 4), (140, y - 18), (200, y - 6), (240, y - 12), (240, H), (0, H)], fill=2)


def person(d, x, y, body, h=26, hat=None, head=14, skirt=False, hair=None):
    """x = centro, y = pés."""
    d.ellipse([x - 4, y - h, x + 4, y - h + 8], fill=head)
    if hair is not None:
        d.chord([x - 5, y - h - 1, x + 5, y - h + 6], 180, 360, fill=hair)
    if hat is not None:
        d.rectangle([x - 6, y - h - 1, x + 6, y - h + 1], fill=hat)
        d.rectangle([x - 4, y - h - 4, x + 4, y - h], fill=hat)
    if skirt:
        d.polygon([(x - 4, y - h + 8), (x + 4, y - h + 8), (x + 8, y - 3), (x - 8, y - 3)], fill=body)
    else:
        d.rectangle([x - 5, y - h + 8, x + 5, y - 9], fill=body)
        d.rectangle([x - 4, y - 9, x - 1, y], fill=6)
        d.rectangle([x + 1, y - 9, x + 4, y], fill=6)
    d.line([(x - 5, y - h + 10), (x - 9, y - h + 20)], fill=body, width=2)
    d.line([(x + 5, y - h + 10), (x + 9, y - h + 20)], fill=body, width=2)


def goat(d, x, y, eating=False):
    d.ellipse([x - 14, y - 16, x + 10, y - 4], fill=4)            # corpo
    for lx in (x - 10, x - 4, x + 2, x + 7):
        d.line([(lx, y - 6), (lx, y)], fill=4, width=2)
    d.ellipse([x + 7, y - 22, x + 17, y - 12], fill=4)            # cabeça
    d.line([(x + 9, y - 22), (x + 6, y - 28)], fill=5, width=2)   # cornos
    d.line([(x + 14, y - 22), (x + 16, y - 28)], fill=5, width=2)
    d.point((x + 14, y - 18), fill=0)
    d.line([(x + 14, y - 12), (x + 14, y - 9)], fill=5)          # barbicha
    if eating:
        d.rectangle([x + 15, y - 15, x + 23, y - 9], fill=8)     # o cartaz na boca


def paragem(cartaz):
    im, d = new()
    stars(d); moon(d); hills(d)
    d.rectangle([0, 50, W, H], fill=5)                           # estrada
    for x in range(10, W, 40):
        d.rectangle([x, 56, x + 18, 57], fill=4)
    for x in (150, 175, 198):                                    # casas de xisto ao longe
        d.rectangle([x, 30, x + 18, 46], fill=6)
        d.polygon([(x - 2, 30), (x + 9, 23), (x + 20, 30)], fill=9)
        d.rectangle([x + 7, 36, x + 11, 40], fill=8)
    d.rectangle([40, 8, 43, 50], fill=5)                         # poste
    d.rectangle([28, 4, 56, 15], fill=4)                         # placa
    d.text((33, 4), "BUS", fill=0)
    if cartaz:
        d.rectangle([45, 20, 62, 38], fill=8)
        d.line([(48, 25), (59, 25)], fill=9, width=2)
        d.line([(48, 30), (59, 30)], fill=9)
        d.line([(48, 33), (56, 33)], fill=9)
    d.rectangle([80, 40, 120, 44], fill=5)                       # banco
    d.rectangle([84, 44, 88, 50], fill=6)
    d.rectangle([112, 44, 116, 50], fill=6)
    return im


def largo():
    im, d = new()
    stars(d); moon(d)
    d.rectangle([0, 48, W, H], fill=5)
    d.rectangle([100, 14, 140, 48], fill=4)                      # igreja
    d.polygon([(96, 14), (120, 2), (144, 14)], fill=6)
    d.rectangle([113, 30, 127, 48], fill=7)                      # porta
    d.rectangle([116, 17, 124, 24], fill=8)                      # sino
    d.line([(120, 0), (120, 4)], fill=8)
    for x in (10, 52, 172, 208):
        d.rectangle([x, 26, x + 30, 48], fill=6)
        d.polygon([(x - 2, 26), (x + 15, 18), (x + 32, 26)], fill=9)
        d.rectangle([x + 12, 34, x + 18, 40], fill=8)
    d.ellipse([60, 50, 96, 62], fill=5)                          # fonte
    d.ellipse([64, 52, 92, 60], fill=13)
    d.point([(70, 55), (78, 57), (85, 54)], fill=8)
    d.line([(78, 44), (78, 52)], fill=13, width=2)
    d.rectangle([150, 52, 186, 55], fill=7)                      # banco
    person(d, 168, 58, body=6, h=22, hat=0)                      # Ti Zé de boina
    return im


def cafe():
    im, d = new(sky=False)
    d.rectangle([0, 0, W, H], fill=7)
    d.rectangle([0, 0, W, 20], fill=6)
    for x in range(8, 120, 12):                                  # garrafas
        d.rectangle([x, 6, x + 5, 18], fill=10 if x % 24 else 12)
        d.rectangle([x + 1, 3, x + 4, 6], fill=10 if x % 24 else 12)
    d.rectangle([0, 40, 140, 46], fill=6)                        # balcão
    d.rectangle([0, 46, 140, H], fill=7)
    person(d, 60, 40, body=4, h=22, hair=0)                      # Bicas
    d.line([(56, 26), (64, 26)], fill=0, width=2)                # bigode
    person(d, 110, 62, body=9, h=26, skirt=True, hair=5)         # Dona Odete
    d.rounded_rectangle([160, 16, 196, 62], radius=10, fill=9)   # jukebox
    d.rounded_rectangle([166, 22, 190, 40], radius=6, fill=8)
    for i, c in enumerate((15, 13, 10, 8)):
        d.rectangle([166 + i * 6, 46, 170 + i * 6, 56], fill=c)
    d.rectangle([210, 10, 234, 62], fill=6)                      # porta da casa de banho
    d.ellipse([226, 36, 230, 40], fill=8)
    return im


def wc():
    im, d = new(sky=False)
    d.rectangle([0, 0, W, H], fill=4)
    for x in range(0, W, 12):
        d.line([(x, 0), (x, H)], fill=5)
    for y in range(0, H, 12):
        d.line([(0, y), (W, y)], fill=5)
    d.rectangle([20, 6, 70, 40], fill=13)                        # espelho
    d.rectangle([20, 6, 70, 40], outline=5, width=2)
    d.line([(30, 8), (50, 24), (44, 38)], fill=4, width=1)       # racha
    d.rectangle([24, 44, 66, 50], fill=4)                        # lavatório
    d.rectangle([24, 44, 66, 50], outline=5)
    d.rectangle([42, 50, 48, 62], fill=5)
    d.ellipse([44, 52, 47, 56], fill=13)                         # pinga
    for i, y in enumerate((10, 22, 34, 46)):                     # recados
        d.line([(110 + i * 6, y), (180 - i * 10, y + 2)], fill=[9, 0, 11, 13][i], width=2)
    d.rectangle([196, 30, 230, 62], fill=4)                      # sanita
    d.rectangle([196, 30, 230, 62], outline=5)
    return im


def mercearia(colonia):
    im, d = new(sky=False)
    d.rectangle([0, 0, W, H], fill=7)
    for y in (12, 30):                                           # prateleiras
        d.rectangle([0, y, 150, y + 3], fill=6)
    for x in range(6, 140, 14):
        d.rectangle([x, 2, x + 8, 12], fill=[9, 8, 10, 12][x // 14 % 4])
        d.rectangle([x, 20, x + 8, 30], fill=[4, 13, 9, 8][x // 14 % 4])
    if colonia:
        d.rectangle([120, 18, 128, 30], fill=11)                 # Água de Alfazema
        d.rectangle([122, 15, 126, 18], fill=4)
    for x in range(170, 236, 12):                                # chouriços pendurados
        d.line([(x, 0), (x, 4)], fill=4)
        d.ellipse([x - 3, 4, x + 3, 22], fill=9)
    d.rectangle([0, 46, W, H], fill=6)                           # balcão
    person(d, 80, 46, body=13, h=24, skirt=True, hair=5)         # Dona Albertina
    d.ellipse([74, 18, 86, 26], fill=4)                          # permanente
    return im


def igreja():
    im, d = new(sky=False)
    d.rectangle([0, 0, W, H], fill=4)
    d.rectangle([0, 52, W, H], fill=5)
    d.rectangle([100, 26, 140, 52], fill=7)                      # altar
    d.rectangle([118, 4, 122, 24], fill=8)                       # cruz
    d.rectangle([111, 10, 129, 14], fill=8)
    for x in (104, 136):
        d.rectangle([x, 16, x + 2, 26], fill=4)
        d.ellipse([x - 1, 12, x + 3, 16], fill=8)                # velas
    for x in (10, 40, 170, 200):                                 # bancos
        d.rectangle([x, 44, x + 26, 48], fill=7)
        d.rectangle([x, 36, x + 3, 52], fill=7)
    d.line([(228, 0), (228, 50)], fill=7, width=3)               # corda do sino
    d.ellipse([224, 48, 232, 56], fill=7)
    d.rectangle([70, 40, 84, 52], fill=7)                        # caixa das esmolas
    d.rectangle([74, 41, 80, 42], fill=0)
    person(d, 160, 60, body=0, h=28)                             # Prior
    d.rectangle([158, 36, 162, 38], fill=4)                      # colarinho
    return im


def horta(cana, comendo):
    im, d = new()
    stars(d); moon(d, x=20, y=4)
    d.rectangle([0, 46, W, H], fill=10)
    d.rectangle([0, 34, W, 46], fill=5)                          # muro de pedra
    for x in range(0, W, 14):
        d.line([(x, 34), (x, 46)], fill=6)
    d.line([(0, 40), (W, 40)], fill=6)
    d.rectangle([150, 22, 158, 50], fill=7)                      # figueira
    d.ellipse([120, 0, 196, 32], fill=10)
    for (x, y) in ((132, 12), (146, 20), (160, 8), (174, 18), (184, 10), (140, 4)):
        d.ellipse([x, y, x + 5, y + 6], fill=11)
    if cana:
        d.line([(210, 50), (236, 6)], fill=7, width=2)           # cana de pesca
        d.line([(236, 6), (236, 18)], fill=4)
    goat(d, 70, 60, eating=comendo)
    return im


def ribeira(brilho):
    im, d = new()
    stars(d); moon(d, x=120, y=2)
    d.rectangle([0, 20, W, 30], fill=10)                         # margem
    d.rectangle([0, 30, W, H], fill=13)                          # água
    for y in range(34, H, 6):
        for x in range((y * 7) % 20, W, 26):
            d.line([(x, y), (x + 8, y)], fill=2)
    d.line([(124, 34), (132, 34)], fill=3)                       # a lua na água
    d.line([(122, 40), (134, 40)], fill=3)
    for x in (10, 18, 26, 200, 210, 222):                        # juncos
        d.line([(x, 34), (x - 2, 14)], fill=10, width=2)
    if brilho:
        d.ellipse([60, 52, 72, 58], fill=4)                      # a dentadura no fundo
        d.point((68, 54), fill=8)
        d.line([(66, 48), (66, 50)], fill=8)
        d.line([(58, 55), (56, 55)], fill=8)
    return im


def alambique():
    im, d = new(sky=False)
    d.rectangle([0, 0, W, H], fill=6)
    d.rectangle([0, 54, W, H], fill=7)
    d.ellipse([80, 14, 130, 54], fill=12)                        # caldeirão de cobre
    d.rectangle([100, 6, 110, 16], fill=12)
    d.line([(110, 10), (170, 26)], fill=12, width=3)             # tubo
    d.ellipse([166, 22, 190, 48], fill=12)
    d.polygon([(90, 54), (98, 44), (104, 54), (112, 42), (120, 54)], fill=8)   # lume
    d.polygon([(96, 54), (104, 48), (110, 54)], fill=9)
    for x in (10, 34):                                           # pipas
        d.ellipse([x, 30, x + 22, 54], fill=7)
        d.line([(x + 2, 36), (x + 20, 36)], fill=6)
        d.line([(x + 2, 48), (x + 20, 48)], fill=6)
    person(d, 214, 58, body=0, h=24, skirt=True, hair=4)         # Ti Glória
    d.point((214, 41), fill=9)                                   # batom
    d.point((215, 41), fill=9)
    return im


def arraial(vira):
    im, d = new()
    stars(d)
    for i, x in enumerate(range(0, W, 10)):                      # fio de luzes
        y = 6 + int(4 * abs(((x % 80) - 40) / 40))
        d.ellipse([x, y, x + 4, y + 4], fill=[8, 9, 13, 10, 15][i % 5])
    d.rectangle([140, 26, W, 40], fill=7)                        # palco
    person(d, 160, 26, body=9, h=20)                             # banda
    d.rectangle([150, 14, 158, 20], fill=4)                      # acordeão
    person(d, 190, 26, body=13, h=20)
    d.ellipse([200, 16, 212, 26], fill=5)                        # bombo
    person(d, 224, 26, body=10, h=20)
    if vira:
        for (x, y) in ((168, 2), (198, 6), (230, 2)):            # notas de música
            d.ellipse([x, y + 6, x + 4, y + 10], fill=8)
            d.line([(x + 4, y), (x + 4, y + 8)], fill=8)
    d.rectangle([0, 50, W, H], fill=5)
    d.rectangle([6, 24, 62, 50], fill=4)                         # barraca das farturas
    d.polygon([(2, 24), (34, 12), (66, 24)], fill=9)
    d.text((10, 30), "FARTURAS", fill=9)
    person(d, 84, 60, body=15, h=30, hair=0)                     # Ari, de cabelo solto
    d.polygon([(81, 39), (87, 39), (84, 45)], fill=14)           # camisa aberta
    person(d, 112, 60, body=6, h=24)                             # gente a olhar
    person(d, 128, 60, body=11, h=24, skirt=True, hair=7)
    return im


def rle(im):
    px = list(im.tobytes())
    out, i = [], 0
    while i < len(px):
        c, n = px[i], 1
        while i + n < len(px) and px[i + n] == c and n < 16:
            n += 1
        out.append(((n - 1) << 4) | c)
        i += n
    return out


# sala -> variantes (o índice é a variante pedida pelo jogo)
SCENES = [
    ("paragem", [paragem(False), paragem(True)]),
    ("largo", [largo()]),
    ("cafe", [cafe()]),
    ("wc", [wc()]),
    ("mercearia", [mercearia(False), mercearia(True)]),
    ("igreja", [igreja()]),
    ("horta", [horta(False, False), horta(True, False), horta(False, True), horta(True, True)]),
    ("ribeira", [ribeira(False), ribeira(True)]),
    ("alambique", [alambique()]),
    ("arraial", [arraial(False), arraial(True)]),
]


def rgb565(c):
    r, g, b = c
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def main():
    root = pathlib.Path(__file__).resolve().parent.parent
    prev = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else None
    lines = ["/* Gerado por tools/make_scenes.py: não editar à mão. */", "#pragma once", "#include <stdint.h>", "",
             f"#define SCENE_W {W}", f"#define SCENE_H {H}", "",
             "static const uint16_t SCENE_PAL[16] = {" + ", ".join(f"0x{rgb565(c):04x}" for c in PAL) + "};", ""]
    table, total = [], 0
    for name, variants in SCENES:
        refs = []
        for v, im in enumerate(variants):
            data = rle(im)
            total += len(data)
            sym = f"SC_{name.upper()}_{v}"
            lines.append(f"static const uint8_t {sym}[{len(data)}] = {{")
            for k in range(0, len(data), 24):
                lines.append("\t" + ", ".join(str(b) for b in data[k:k + 24]) + ",")
            lines.append("};")
            refs.append(sym)
            if prev:
                prev.mkdir(parents=True, exist_ok=True)
                im.convert("RGB").resize((W * 3, H * 3), Image.NEAREST).save(prev / f"{name}_{v}.png")
        table.append(refs)
    lines.append("")
    lines.append("/* [sala][variante]; NULL = variante 0 */")
    lines.append("static const uint8_t *const SCENES[10][4] = {")
    for refs in table:
        lines.append("\t{ " + ", ".join(refs + ["NULL"] * (4 - len(refs))) + " },")
    lines.append("};")
    (root / "main" / "scenes.h").write_text("\n".join(lines) + "\n")
    print(f"scenes.h: {total} bytes de imagem")


main()
