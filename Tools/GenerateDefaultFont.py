#!/usr/bin/env python3
"""Build kicad_rw's default font, src/Fonts/Inductance.otf, from its BirdFont
design, src/Fonts/Inductance.bf.

The design draws each glyph as stroked paths: centre lines with one stroke
width and round caps.  The font holds them twice:

  * as CFF outlines, each glyph's strokes expanded with round caps and joins
    and their overlaps removed, which any software shows; and
  * as an OpenType SVG table of the centre lines themselves: one document per
    glyph, a group with id "glyphN" (N the glyph's index) of open (or, where
    drawn so, closed) paths with no fill and a round-capped, round-joined
    stroke of the design's width.  kicad_rw strokes these at the text's
    thickness instead of using the outlines.

The design is BirdFont XML.  Each <collection> (by `unicode="U+xx"`, or the
`.notdef` glyph by name) holds glyphs; the one its <selected id> names is used,
with the paths of its visible layers.  A path's data is a start point (B or S),
then lines (M or L, one point) and cubic curves (C, three points), with T
marking a smooth point and a final O marking an open path; a path without it
is closed.  Every path ends with the segment back to its start, which an open
path doesn't draw.  Points are "x,y" in design units, 100 to the em, y up, with x
from the glyph's `left` edge, which becomes the glyph's origin; its advance is
`right` less `left`.  A path with no stroke width is a filled outline (as in
BirdFont's own .notdef box), and a glyph with one has no centre lines.  A stroke that runs out and back along itself keeps only
its way out.  The vertical metrics are the design's top and bottom limits,
line gap and x-height.

Usage: Tools/GenerateDefaultFont.py src/Fonts/Inductance.bf src/Fonts/Inductance.otf
(requires fontTools and skia-pathops: pip install fonttools skia-pathops)
"""
import sys
import xml.etree.ElementTree as ET

import pathops
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.ttLib import newTable

DESIGN_UNITS_PER_EM = 100.0
# A fixed timestamp keeps the generated file identical from run to run.
TIMESTAMP = 0x7C259DC0


def parse_points(data):
    """BirdFont path data as (start, segments, closed): each segment a tuple
    of the points after the one before it (one for a line, three for a
    cubic)."""
    tokens = data.split()
    start = None
    segments = []
    closed = True
    i = 0

    def point(token):
        x, y = token.split(",")
        return (float(x), float(y))

    while i < len(tokens):
        command = tokens[i]
        if command in ("B", "S"):
            start = point(tokens[i + 1])
            i += 2
        elif command in ("M", "L"):
            segments.append((point(tokens[i + 1]),))
            i += 2
        elif command == "C":
            segments.append(tuple(point(t) for t in tokens[i + 1:i + 4]))
            i += 4
        elif command == "T":
            i += 1
        elif command == "O":
            closed = False
            i += 1
        else:
            raise ValueError(f"unknown BirdFont path command {command!r} in {data!r}")
    if start is None:
        raise ValueError(f"BirdFont path {data!r} has no start point")
    # BirdFont writes the segment back to the start for every path; an open
    # path's isn't drawn.
    if not closed and segments:
        segments.pop()
    return start, segments, closed


def retraced(start, segments):
    """The way out of a stroke that runs out and back along itself, or the
    segments as they are."""
    count = len(segments)
    if count == 0 or count % 2 != 0:
        return segments
    half = count // 2
    points = [start] + [s[-1] for s in segments]
    for k in range(half):
        forward = (points[k],) + segments[k]
        back = (points[count - 1 - k],) + segments[count - 1 - k]
        if forward != tuple(reversed(back)):
            return segments
    return segments[:half]


class Stroke:
    """One centre line, placed in font units with y up."""

    def __init__(self, start, segments, closed):
        self.start = start
        self.segments = segments
        self.closed = closed

    def svg(self):
        def fmt(p):
            return f"{p[0]:.6g} {-p[1]:.6g}"  # SVG has y down

        parts = [f"M{fmt(self.start)}"]
        for segment in self.segments:
            parts.append(("L" if len(segment) == 1 else "C") + " ".join(fmt(p) for p in segment))
        if not self.segments:
            parts.append(f"L{fmt(self.start)}")  # a dot: a stroke of no length
        if self.closed:
            parts.append("Z")
        return "".join(parts)

    def draw(self, pen):
        pen.moveTo(self.start)
        for segment in self.segments:
            if len(segment) == 1:
                pen.lineTo(segment[0])
            else:
                pen.curveTo(*segment)
        if not self.segments:
            pen.lineTo(self.start)
        if self.closed:
            pen.closePath()
        else:
            pen.endPath()


def outline(strokes, width, filled):
    """The strokes expanded with round caps and joins, with the filled
    outlines, overlaps removed."""
    result = pathops.Path()
    for shape in filled:
        path = pathops.Path()
        shape.draw(path.getPen())
        result = pathops.op(result, path, pathops.PathOp.UNION)
    for stroke in strokes:
        path = pathops.Path()
        stroke.draw(path.getPen())
        path.stroke(width, pathops.LineCap.ROUND_CAP, pathops.LineJoin.ROUND_JOIN, 4)
        path.convertConicsToQuads(0.1)  # round ends and joins, within a tenth of a unit
        result = pathops.op(result, path, pathops.PathOp.UNION)
    return result


def read_design(path):
    root = ET.parse(path).getroot()

    def text(tag, default=""):
        element = root.find(tag)
        return element.text if element is not None and element.text is not None else default

    horizontal = root.find("horizontal")

    def metric(tag):
        return float(horizontal.find(tag).text)

    design = {
        "family": text("name"),
        "style": text("subfamily", "Regular"),
        "psName": text("postscript_name"),
        "version": text("version", "Version 1.0"),
        "copyright": text("copyright"),
        "license": text("license"),
        "licenseURL": text("license_url"),
        "designer": text("designer"),
        "unitsPerEm": int(text("units_per_em", "1000")),
        "ascent": metric("top_limit"),
        "descent": metric("bottom_limit"),
        "lineGap": metric("line_gap"),
        "xHeight": metric("x-height"),
        "capHeight": metric("top_position"),
        "glyphs": [],
    }
    for collection in root.iter("collection"):
        unicode = collection.get("unicode", "")
        name = collection.get("name")
        if unicode.startswith("U+"):
            code = int(unicode[2:], 16)
        elif name == ".notdef":
            code = None
        else:
            continue
        selected = collection.find("selected")
        wanted = selected.get("id") if selected is not None else None
        glyphs = [g for g in collection.iter("glyph") if wanted is None or g.get("id") == wanted]
        if not glyphs:
            continue
        glyph = glyphs[0]
        left = float(glyph.get("left", "0"))
        paths = []
        for layer in glyph.iter("layer"):
            if layer.get("visible", "true") != "true":
                continue
            for element in layer.iter("path"):
                if element.get("cap", "round") != "round":
                    raise ValueError(f"{unicode or name}: only round caps are supported")
                start, segments, closed = parse_points(element.get("data", ""))
                if not closed:
                    segments = retraced(start, segments)
                paths.append((float(element.get("stroke", "0")), start, segments, closed))
        design["glyphs"].append({
            "code": code,
            "left": left,
            "advance": float(glyph.get("right", "0")) - left,
            "paths": paths,
        })
    return design


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    source, output = sys.argv[1:]
    design = read_design(source)
    scale = design["unitsPerEm"] / DESIGN_UNITS_PER_EM

    order = [".notdef"]
    cmap = {}
    for glyph in design["glyphs"]:
        if glyph["code"] is not None:
            name = "space" if glyph["code"] == 0x20 else f"uni{glyph['code']:04X}"
            order.append(name)
            cmap[glyph["code"]] = name
            glyph["name"] = name
        else:
            glyph["name"] = ".notdef"

    charstrings = {}
    metrics = {}
    documents = []
    for glyph in design["glyphs"]:
        name = glyph["name"]
        gid = order.index(name)
        advance = round(glyph["advance"] * scale)

        def place(p, left=glyph["left"]):
            return ((p[0] - left) * scale, p[1] * scale)

        strokes = []
        filled = []
        widths = set()
        for width, start, segments, closed in glyph["paths"]:
            path = Stroke(place(start), [tuple(place(p) for p in s) for s in segments], True if width == 0.0 else closed)
            if width == 0.0:
                filled.append(path)
            else:
                widths.add(width)
                strokes.append(path)
        if len(widths) > 1:
            raise ValueError(f"{name}: its strokes need one width, not {sorted(widths)}")
        width = widths.pop() * scale if strokes else 0.0

        pen = T2CharStringPen(advance, None)
        if strokes or filled:
            outline(strokes, width, filled).draw(pen)
        if strokes and not filled:
            body = "".join(f'<path d="{stroke.svg()}"/>' for stroke in strokes)
            documents.append((gid, '<svg xmlns="http://www.w3.org/2000/svg" version="1.1">'
                                   f'<g id="glyph{gid}" fill="none" stroke="black" stroke-width="{width:.6g}" '
                                   f'stroke-linecap="round" stroke-linejoin="round">{body}</g></svg>'))
        charstrings[name] = pen.getCharString()
        metrics[name] = advance
    if ".notdef" not in charstrings:
        charstrings[".notdef"] = T2CharStringPen(round(DESIGN_UNITS_PER_EM / 2 * scale), None).getCharString()
        metrics[".notdef"] = round(DESIGN_UNITS_PER_EM / 2 * scale)

    builder = FontBuilder(design["unitsPerEm"], isTTF=False)
    builder.setupGlyphOrder(order)
    builder.setupCharacterMap(cmap)
    names = {
        "familyName": design["family"],
        "styleName": design["style"],
        "uniqueFontIdentifier": design["psName"],
        "fullName": design["psName"],
        "psName": design["psName"],
        "version": design["version"],
        "copyright": design["copyright"],
        "designer": design["designer"],
        "licenseDescription": design["license"],
        "licenseInfoURL": design["licenseURL"],
    }
    builder.setupCFF(design["psName"], {"FullName": design["psName"]}, charstrings, {})
    lsb = {}
    for name, charstring in charstrings.items():
        bounds = charstring.calcBounds(None)
        lsb[name] = round(bounds[0]) if bounds else 0
    builder.setupHorizontalMetrics({name: (metrics[name], lsb[name]) for name in order})
    ascent = round(design["ascent"] * scale)
    descent = round(design["descent"] * scale)
    line_gap = round(design["lineGap"] * scale)
    builder.setupHorizontalHeader(ascent=ascent, descent=descent, lineGap=line_gap)
    builder.setupNameTable(names)
    builder.setupOS2(sTypoAscender=ascent, sTypoDescender=descent, sTypoLineGap=line_gap,
                     usWinAscent=ascent, usWinDescent=-descent, sxHeight=round(design["xHeight"] * scale),
                     sCapHeight=round(design["capHeight"] * scale), usWeightClass=400, fsSelection=0x40)
    builder.setupPost(isFixedPitch=int(len({metrics[n] for n in order if n != ".notdef"}) == 1))
    head = builder.font["head"]
    head.created = head.modified = TIMESTAMP
    builder.font.recalcTimestamp = False

    documents.sort()
    table = newTable("SVG ")
    from fontTools.ttLib.tables.S_V_G_ import SVGDocument
    table.docList = [SVGDocument(doc, gid, gid, False) for gid, doc in documents]
    builder.font["SVG "] = table
    builder.save(output)
    print(f"{len(order)} glyphs, {len(documents)} with centre lines, written to {output}")


if __name__ == "__main__":
    main()
