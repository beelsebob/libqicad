#!/usr/bin/env python3
"""Generate the outline fonts in Tests/Data/fonts with fontTools.

Both faces belong to the family "KiCad RW Test": a regular and a bold face,
each with 1000 units per em, an ascender of 800, a descender of -200 and a
line gap of 200 (a line height of 1200).  They map space, A, B and V to box
glyphs with whole-number advances, and kern the pair AV by -100, so measured
widths can be checked exactly:

                  space    A     B     V
  Regular          250   600   700   600
  Bold             250   700   800   700

Usage: Tools/GenerateTestFonts.py Tests/Data/fonts
(requires fontTools: pip install fonttools)
"""
import pathlib
import sys

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

FAMILY = "KiCad RW Test"
UNITS_PER_EM = 1000
ASCENDER = 800
DESCENDER = -200
LINE_GAP = 200
CHARACTERS = {0x20: "space", 0x41: "A", 0x42: "B", 0x56: "V"}
GLYPH_ORDER = [".notdef", "space", "A", "B", "V"]
# A fixed timestamp keeps the generated files identical from run to run.
TIMESTAMP = 0x7C259DC0

STYLES = {
    "Regular": {"advances": {"A": 600, "B": 700, "V": 600}, "weight": 400, "fsSelection": 0x40, "macStyle": 0},
    "Bold": {"advances": {"A": 700, "B": 800, "V": 700}, "weight": 700, "fsSelection": 0x20, "macStyle": 1},
}


def box_glyph(width):
    pen = TTGlyphPen(None)
    if width:
        pen.moveTo((50, 0))
        pen.lineTo((50, 700))
        pen.lineTo((width - 50, 700))
        pen.lineTo((width - 50, 0))
        pen.closePath()
    return pen.glyph()


def build(style, settings, path):
    advances = {".notdef": 500, "space": 250, **settings["advances"]}
    builder = FontBuilder(UNITS_PER_EM, isTTF=True)
    builder.setupGlyphOrder(GLYPH_ORDER)
    builder.setupCharacterMap(CHARACTERS)
    builder.setupGlyf({name: box_glyph(0 if name == "space" else advances[name]) for name in GLYPH_ORDER})
    builder.setupHorizontalMetrics({name: (advances[name], 0 if name == "space" else 50) for name in GLYPH_ORDER})
    builder.setupHorizontalHeader(ascent=ASCENDER, descent=DESCENDER, lineGap=LINE_GAP)
    builder.setupNameTable({
        "familyName": FAMILY,
        "styleName": style,
        "uniqueFontIdentifier": f"{FAMILY} {style}",
        "fullName": f"{FAMILY} {style}",
        "psName": f"KiCadRWTest-{style}",
        "version": "Version 1.000",
    })
    builder.setupOS2(sTypoAscender=ASCENDER, sTypoDescender=DESCENDER, sTypoLineGap=LINE_GAP,
                     usWinAscent=ASCENDER, usWinDescent=-DESCENDER, usWeightClass=settings["weight"],
                     fsSelection=settings["fsSelection"])
    builder.setupPost()
    builder.addOpenTypeFeatures("feature kern { pos A V -100; } kern;")
    head = builder.font["head"]
    head.macStyle = settings["macStyle"]
    head.created = head.modified = TIMESTAMP
    builder.font.recalcTimestamp = False
    builder.save(str(path))


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    directory = pathlib.Path(sys.argv[1])
    directory.mkdir(parents=True, exist_ok=True)
    for style, settings in STYLES.items():
        build(style, settings, directory / f"KiCadRWTest-{style}.ttf")


if __name__ == "__main__":
    main()
