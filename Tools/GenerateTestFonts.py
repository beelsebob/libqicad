#!/usr/bin/env python3
"""Generate the outline fonts in Tests/Data/fonts with fontTools.

Both faces belong to the family "KiCad RW Test": a regular and a bold face,
each with 1000 units per em, an ascender of 800, a descender of -200 and a
line gap of 200 (a line height of 1200).  They map space, A, B and V to box
glyphs with whole-number advances, and kern the pair AV by -100, so measured
widths can be checked exactly:

                  space    A     B     V     O
  Regular          250   600   700   600   700
  Bold             250   700   800   700   800

A third file, KiCadFont-Regular.ttf, is the regular face renamed to the family
"KiCadFont", standing in for an installed outline copy of KiCad's stroke font.

O is a ring of quadratic curves, for checking how curves are flattened: its
outer and inner contours each pass through the eight points at radii of 300
and 200 about (advance / 2, 350) at every eighth of a turn from 22.5 degrees,
with their control points between, outside the circle through them.

Usage: Tools/GenerateTestFonts.py Tests/Data/fonts
(requires fontTools: pip install fonttools)
"""
import math
import pathlib
import sys

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

FAMILY = "KiCad RW Test"
UNITS_PER_EM = 1000
ASCENDER = 800
DESCENDER = -200
LINE_GAP = 200
CHARACTERS = {0x20: "space", 0x41: "A", 0x42: "B", 0x4F: "O", 0x56: "V"}
GLYPH_ORDER = [".notdef", "space", "A", "B", "V", "O"]
# A fixed timestamp keeps the generated files identical from run to run.
TIMESTAMP = 0x7C259DC0

STYLES = {
    "Regular": {"advances": {"A": 600, "B": 700, "V": 600, "O": 700}, "weight": 400, "fsSelection": 0x40, "macStyle": 0},
    "Bold": {"advances": {"A": 700, "B": 800, "V": 700, "O": 800}, "weight": 700, "fsSelection": 0x20, "macStyle": 1},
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


def ring_glyph(width):
    """Two contours of eight quadratic curves each: the outer clockwise (as
    TrueType fills) and the inner counterclockwise, a hole."""
    pen = TTGlyphPen(None)
    for radius, turn in ((300, -1), (200, 1)):
        # Off-curve points only, so the on-curve points are implied midway
        # between them, at every eighth of a turn from 22.5 degrees.
        controls = []
        for k in range(8):
            angle = turn * k * math.pi / 4
            reach = radius / math.cos(math.pi / 8)
            controls.append((round(width / 2 + reach * math.cos(angle)), round(350 + reach * math.sin(angle))))
        pen.qCurveTo(*controls, None)
        pen.closePath()
    return pen.glyph()


def glyph(name, advance):
    if name == "space":
        return box_glyph(0)
    if name == "O":
        return ring_glyph(advance)
    return box_glyph(advance)


def build(style, settings, path, family=FAMILY):
    advances = {".notdef": 500, "space": 250, **settings["advances"]}
    builder = FontBuilder(UNITS_PER_EM, isTTF=True)
    builder.setupGlyphOrder(GLYPH_ORDER)
    builder.setupCharacterMap(CHARACTERS)
    builder.setupGlyf({name: glyph(name, advances[name]) for name in GLYPH_ORDER})
    glyf = builder.font["glyf"]
    builder.setupHorizontalMetrics({name: (advances[name], getattr(glyf[name], "xMin", 0)) for name in GLYPH_ORDER})
    builder.setupHorizontalHeader(ascent=ASCENDER, descent=DESCENDER, lineGap=LINE_GAP)
    builder.setupNameTable({
        "familyName": family,
        "styleName": style,
        "uniqueFontIdentifier": f"{family} {style}",
        "fullName": f"{family} {style}",
        "psName": f"{family.replace(' ', '')}-{style}",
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
    build("Regular", STYLES["Regular"], directory / "KiCadFont-Regular.ttf", "KiCadFont")


if __name__ == "__main__":
    main()
