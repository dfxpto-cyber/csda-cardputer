#!/usr/bin/env python3
"""Gera main/pdf_glyphs.h: nomes de glifos PostScript -> Unicode (as letras
latinas com acentos, pontuação, ligaduras) e as tabelas das codificações
StandardEncoding e MacRomanEncoding, para o conversor de PDF."""
import unicodedata, pathlib

names = {}
# letras com diacríticos (Latin-1 e Latin Extended-A), à maneira da Adobe
ACC = {"ACUTE": "acute", "GRAVE": "grave", "CIRCUMFLEX": "circumflex", "DIAERESIS": "dieresis",
       "TILDE": "tilde", "RING ABOVE": "ring", "CEDILLA": "cedilla", "CARON": "caron", "MACRON": "macron",
       "BREVE": "breve", "OGONEK": "ogonek", "DOT ABOVE": "dotaccent", "DOUBLE ACUTE": "hungarumlaut",
       "STROKE": "slash"}
for cp in list(range(0xC0, 0x180)) + list(range(0x1CD, 0x1DD)) + list(range(0x218, 0x21C)):
    try:
        n = unicodedata.name(chr(cp))
    except ValueError:
        continue
    for case in ("SMALL", "CAPITAL"):
        pre = "LATIN %s LETTER " % case
        if not n.startswith(pre) or " WITH " not in n:
            continue
        base, acc = n[len(pre):].split(" WITH ", 1)
        if len(base) != 1 or acc not in ACC:
            continue
        b = base.lower() if case == "SMALL" else base
        names.setdefault(b + ACC[acc], cp)
for c in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ":
    names[c] = ord(c)
D = "zero one two three four five six seven eight nine".split()
for i, d in enumerate(D):
    names[d] = 0x30 + i
EXTRA = {
    "space": 0x20, "exclam": 0x21, "quotedbl": 0x22, "numbersign": 0x23, "dollar": 0x24, "percent": 0x25,
    "ampersand": 0x26, "quotesingle": 0x27, "parenleft": 0x28, "parenright": 0x29, "asterisk": 0x2A,
    "plus": 0x2B, "comma": 0x2C, "hyphen": 0x2D, "period": 0x2E, "slash": 0x2F, "colon": 0x3A,
    "semicolon": 0x3B, "less": 0x3C, "equal": 0x3D, "greater": 0x3E, "question": 0x3F, "at": 0x40,
    "bracketleft": 0x5B, "backslash": 0x5C, "bracketright": 0x5D, "asciicircum": 0x5E, "underscore": 0x5F,
    "grave": 0x60, "braceleft": 0x7B, "bar": 0x7C, "braceright": 0x7D, "asciitilde": 0x7E,
    "exclamdown": 0xA1, "cent": 0xA2, "sterling": 0xA3, "currency": 0xA4, "yen": 0xA5, "brokenbar": 0xA6,
    "section": 0xA7, "dieresis": 0xA8, "copyright": 0xA9, "ordfeminine": 0xAA, "guillemotleft": 0xAB,
    "guillemetleft": 0xAB, "logicalnot": 0xAC, "registered": 0xAE, "macron": 0xAF, "degree": 0xB0,
    "plusminus": 0xB1, "twosuperior": 0xB2, "threesuperior": 0xB3, "acute": 0xB4, "mu": 0xB5,
    "paragraph": 0xB6, "periodcentered": 0xB7, "cedilla": 0xB8, "onesuperior": 0xB9, "ordmasculine": 0xBA,
    "guillemotright": 0xBB, "guillemetright": 0xBB, "onequarter": 0xBC, "onehalf": 0xBD,
    "threequarters": 0xBE, "questiondown": 0xBF, "AE": 0xC6, "Eth": 0xD0, "multiply": 0xD7, "Oslash": 0xD8,
    "Thorn": 0xDE, "germandbls": 0xDF, "ae": 0xE6, "eth": 0xF0, "divide": 0xF7, "oslash": 0xF8,
    "thorn": 0xFE, "dotlessi": 0x131, "Lslash": 0x141, "lslash": 0x142, "OE": 0x152, "oe": 0x153,
    "florin": 0x192, "circumflex": 0x2C6, "caron": 0x2C7, "breve": 0x2D8, "dotaccent": 0x2D9, "ring": 0x2DA,
    "ogonek": 0x2DB, "tilde": 0x2DC, "hungarumlaut": 0x2DD, "endash": 0x2013, "emdash": 0x2014,
    "quoteleft": 0x2018, "quoteright": 0x2019, "quotesinglbase": 0x201A, "quotedblleft": 0x201C,
    "quotedblright": 0x201D, "quotedblbase": 0x201E, "dagger": 0x2020, "daggerdbl": 0x2021, "bullet": 0x2022,
    "ellipsis": 0x2026, "perthousand": 0x2030, "guilsinglleft": 0x2039, "guilsinglright": 0x203A,
    "fraction": 0x2044, "Euro": 0x20AC, "trademark": 0x2122, "minus": 0x2212, "ff": 0xFB00, "fi": 0xFB01,
    "fl": 0xFB02, "ffi": 0xFB03, "ffl": 0xFB04, "nbspace": 0xA0, "nonbreakingspace": 0xA0,
    "sfthyphen": 0xAD, "softhyphen": 0xAD, "dcroat": 0x111, "Dcroat": 0x110, "visiblespace": 0x2423,
    "arrowright": 0x2192, "arrowleft": 0x2190, "infinity": 0x221E, "lessequal": 0x2264,
    "greaterequal": 0x2265, "notequal": 0x2260, "approxequal": 0x2248, "summation": 0x2211,
    "product": 0x220F, "radical": 0x221A, "partialdiff": 0x2202, "integral": 0x222B, "Delta": 0x394,
    "Omega": 0x3A9, "pi": 0x3C0, "alpha": 0x3B1, "beta": 0x3B2, "gamma": 0x3B3, "delta": 0x3B4,
    "lozenge": 0x25CA, "emspace": 0x2003, "enspace": 0x2002, "figuredash": 0x2012,
    "quotereversed": 0x201B, "numero": 0x2116, "estimated": 0x212E, "copyrightserif": 0xA9,
    "registerserif": 0xAE, "trademarkserif": 0x2122,
}
names.update(EXTRA)
items = sorted(names.items())

std = {0x27: 0x2019, 0x60: 0x2018}
STD_HI = {0xA1: 0xA1, 0xA2: 0xA2, 0xA3: 0xA3, 0xA4: 0x2044, 0xA5: 0xA5, 0xA6: 0x192, 0xA7: 0xA7, 0xA8: 0xA4,
          0xA9: 0x27, 0xAA: 0x201C, 0xAB: 0xAB, 0xAC: 0x2039, 0xAD: 0x203A, 0xAE: 0xFB01, 0xAF: 0xFB02,
          0xB1: 0x2013, 0xB2: 0x2020, 0xB3: 0x2021, 0xB4: 0xB7, 0xB6: 0xB6, 0xB7: 0x2022, 0xB8: 0x201A,
          0xB9: 0x201E, 0xBA: 0x201D, 0xBB: 0xBB, 0xBC: 0x2026, 0xBD: 0x2030, 0xBF: 0xBF, 0xC1: 0x60,
          0xC2: 0xB4, 0xC3: 0x2C6, 0xC4: 0x2DC, 0xC5: 0xAF, 0xC6: 0x2D8, 0xC7: 0x2D9, 0xC8: 0xA8, 0xCA: 0x2DA,
          0xCB: 0xB8, 0xCD: 0x2DD, 0xCE: 0x2DB, 0xCF: 0x2C7, 0xD0: 0x2014, 0xE1: 0xC6, 0xE3: 0xAA, 0xE8: 0x141,
          0xE9: 0xD8, 0xEA: 0x152, 0xEB: 0xBA, 0xF1: 0xE6, 0xF5: 0x131, 0xF8: 0x142, 0xF9: 0xF8, 0xFA: 0x153,
          0xFB: 0xDF}
std.update(STD_HI)
std_tab = [std.get(i, 0) for i in range(0x80, 0x100)]
mac_tab = [ord(bytes([i]).decode("mac_roman")) for i in range(0x80, 0x100)]

out = ["/* Gerado por tools/make_pdf_glyphs.py: não editar à mão. */", "#pragma once", "#include <stdint.h>", "",
       "typedef struct { const char *name; uint16_t cp; } pdf_glyph_t;",
       "static const pdf_glyph_t PDF_GLYPHS[] = {"]
for n, cp in items:
    out.append('\t{ "%s", 0x%04X },' % (n, cp))
out.append("};")
out.append("/* StandardEncoding de 0x80 a 0xFF (0 = sem carácter); 0x27 e 0x60 são aspas. */")
out.append("static const uint16_t PDF_STD_HI[128] = { " + ", ".join("0x%04X" % v for v in std_tab) + " };")
out.append("static const uint16_t PDF_MAC_HI[128] = { " + ", ".join("0x%04X" % v for v in mac_tab) + " };")
p = pathlib.Path(__file__).resolve().parent.parent / "main" / "pdf_glyphs.h"
p.write_text("\n".join(out) + "\n")
print(p, len(items), "nomes")
