# KiCad Worksheet File Format

Use the version-control-friendly writing policy in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Scope

A KiCad worksheet is a UTF-8 S-expression document normally stored with the
extension .kicad_wks. It defines the printable border, title-block graphics,
text, logos, and other page decoration used by schematic and PCB documents.
It is a reusable drawing-sheet definition, not a board or schematic, and does
not define the paper size. The consuming document supplies the paper size and
title-block values.

All distances, coordinates, text sizes, margins, and line widths are decimal
millimetres. Angles are decimal degrees. The worksheet coordinate system has X
increasing to the right and Y increasing downward.

This document describes the current worksheet writer, which emits format
version 20231118.

## Lexical form

The file is one parenthesized S-expression document. Whitespace is space, tab,
carriage return, or line feed. A list has an unquoted keyword as its first
token. Strings use double quotes; a canonical writer quotes every text,
name, comment, font face, generator, and generator-version value.

Within a quoted string, backslash quote represents a quote and double
backslash represents one backslash. A raw physical line break inside a quoted
string is invalid; a writer must use the newline escape. Readers support the
ordinary KiCad S-expression escapes for quote, backslash, control-character
mnemonics, octal bytes, and hexadecimal bytes.

A lexical comment begins with # as the first non-whitespace character of a
physical line and ends at that line's end. It is discarded when read and a
writer must not create it. The comment record described below is ordinary
worksheet metadata, not lexical commentary.

Numbers accept the normal KiCad decimal spelling: optional sign, fractional
part, and exponent. An integer spelling is valid wherever a decimal is
expected.

Grammar keywords and enumeration symbols are unquoted atoms. This includes
the four anchors, page1only, notonpage1, justification words, bold, and
italic. A quoted spelling is a string value, not the corresponding keyword,
and is invalid in those positions.

## Versions and root records

The modern root is:

    (kicad_wks (version VERSION) (generator NAME)
      (generator_version VERSION-TEXT)
      (setup ...)
      ITEM...)

The version record must immediately follow kicad_wks. Generator and
generator_version are producer metadata; they do not change geometry or
grammar. KiCad's worksheet editor writes generator pl_editor. Another writer
must identify its own producer and version; it must not claim to be pl_editor.
Generator version was added in version 20231118.

The known version milestones are:

| Version | Change |
| --- | --- |
| 20210606 | Initial versioned kicad_wks form; current overbar text notation. |
| 20220228 | Named font-face support. |
| 20230607 | Current bitmap data encoding. |
| 20231118 | generator_version and format cleanup. |

A reader must reject a future version unless it has explicitly opted into
forward compatibility. The dates govern canonical output, not strict
compatibility intake: a reader may accept a face or generator_version that
appears before its introduction date. A writer must emit 20231118 when it
emits the modern form.

Two historical roots are useful compatibility input:

| Root | Meaning |
| --- | --- |
| page_layout | Unversioned legacy worksheet. Treat as version 0. |
| drawing_sheet | Legacy versioned spelling. It has the same header placement as kicad_wks. |

A writer must use kicad_wks, not a legacy root. Older text in a version below
20210606 may use the historical percent substitutions described under Text;
and old paired-tilde overbars described under Text; convert them when
normalizing the file.

## Document structure

After the header, the root contains setup records and drawing items in drawing
order:

    worksheet = header { setup | line | rect | polygon | bitmap | tbtext }

Current output has one setup record before every item and preserves item order.
Readers accept setup at any root position and accept more than one setup:
settings are applied in source order, so the last occurrence of an individual
setting wins. Unknown root children and unknown members of a typed item are
not safe opaque extensions: a strict reader rejects them, while a lossless
reader may retain them only if it does not claim to render or rewrite that
item canonically.

## Setup

The setup record supplies defaults and the page margins:

    (setup
      (textsize WIDTH HEIGHT)
      (linewidth WIDTH)
      (textlinewidth WIDTH)
      (left_margin DISTANCE)
      (right_margin DISTANCE)
      (top_margin DISTANCE)
      (bottom_margin DISTANCE))

All seven child records are required in current output. Their defaults for
compatibility input are textsize 1.5 by 1.5, every margin 10, and zero for
linewidth and textlinewidth. A zero default width leaves pen-width selection
to the consuming application; portable writers should use explicit positive
widths.

linewidth is the default for lines and rectangles. textlinewidth is the
default stroke width for text. Polygon outlines do not inherit linewidth: an
absent polygon linewidth is zero. An item-local linewidth overrides the
applicable default.

Repeated scalar members throughout this format are compatibility input and are
applied in source order: the last value wins. This applies to header members,
setup children, coordinates, font scalar members, and ordinary item members.
Repeated bold or italic flags remain true. A canonical writer emits at most one
of each member and one setup record.

For a page whose physical size is W by H, the worksheet's usable rectangle is:

    left = left_margin, top = top_margin
    right = W - right_margin, bottom = H - bottom_margin

## Coordinates and anchors

### Standard built-in worksheet

When no external layout is specified, KiCad's standard worksheet uses
10 mm margins on all four sides, 1.5 mm square ordinary text and 0.15 mm
line and text widths. Its geometry, in the worksheet anchor convention
below, is as follows. The outer frame follows the usable rectangle and
the inner frame is inset 2 mm from it on all sides. A 2 mm coordinate band
lies between them. Draw ticks across the band every 50 mm from the
left or top margin, on both opposing sides, with up to 30 ticks.
Place 1.3 mm square coordinate labels at 25 mm then every 50 mm,
up to 100 copies: the horizontal labels count 1, 2, … and the
vertical labels count A, B, … (centred horizontally). Clip repeated
items using the normal worksheet repeat rules.

The title block is at the bottom-right, in coordinates relative to
the usable rectangle's right-bottom corner (positive X left, positive
Y up). It is bounded by the rectangle from (110,34) to (2,2).
Horizontal rules span X=110 to X=2 at Y=5.5, 8.5, 12.5 and 18.5.
Vertical rules run at X=90 between Y=5.5 and 8.5, and at X=26
between Y=2 and 8.5. The text uses ordinary left and vertical-centre
justification. Its positions are:

| Text | X | Y | Special font |
| --- | ---: | ---: | --- |
| `Date: ${ISSUE_DATE}` | 87 | 6.9 | |
| `${KICAD_VERSION}` | 109 | 4.1 | |
| `Rev: ${REVISION}` | 24 | 6.9 | bold |
| `Size: ${PAPER}` | 109 | 6.9 | |
| `Id: ${#}/${##}` | 24 | 4.1 | |
| `Title: ${TITLE}` | 109 | 10.7 | 2 mm square, bold italic |
| `File: ${FILENAME}` | 109 | 14.3 | |
| `Sheet: ${SHEETPATH}` | 109 | 17 | |
| `${COMPANY}` | 109 | 20 | bold |
| `${COMMENT1}` through `${COMMENT4}` | 109 | 23, 26, 29, 32 | |

This is the built-in layout only; a selected custom worksheet supplies
its own geometry and fields.

A coordinate record has this layout:

    (KIND X Y [ANCHOR])

KIND is start, end, or pos. ANCHOR is one of ltcorner, lbcorner, rtcorner, or
rbcorner. The default anchor is rbcorner.

The two numbers are a distance from the named page-margin corner toward the
opposite corner. Let L,T,R,B be the usable rectangle above. The resolved
coordinate is:

| Anchor | Resolved coordinate |
| --- | --- |
| ltcorner | (L + X, T + Y) |
| rtcorner | (R - X, T + Y) |
| lbcorner | (L + X, B - Y) |
| rbcorner or absent | (R - X, B - Y) |

This means a positive local X always points horizontally toward the opposite
side, and a positive local Y vertically toward the opposite side.

## Shared item members

Each item kind accepts the members listed for it below. Members may appear in
any order. The following members recur:

| Member | Layout and meaning |
| --- | --- |
| name | (name TEXT). Editor-only object name; empty text is valid. |
| comment | (comment TEXT). Editor-only annotation; it is not displayed. |
| option | (option page1only) or (option notonpage1). The default is all pages. |
| repeat | (repeat COUNT), with COUNT from 1 through 100. Default 1. |
| incrx | (incrx DISTANCE). |
| incry | (incry DISTANCE). |
| linewidth | (linewidth WIDTH). |

An omitted name is the empty string. An omitted position or endpoint uses
(0 0 rbcorner), except that a canonical writer must emit every coordinate
required by the item's layout.

repeat creates COUNT copies. Copy zero uses the stored coordinates; copy i
first adds i times incrx and i times incry to every anchored coordinate, then
resolves its anchor. Copies after the first that lie outside the usable page
are not drawn. A repeat value outside 1 through 100 is clamped to that range
by compatible readers; a strict writer must reject it.

Only one page option has effect. If both appear, the last option record wins.

## Lines and rectangles

    (line
      (name TEXT)
      (start X Y [ANCHOR])
      (end X Y [ANCHOR])
      [shared members...])

    (rect
      (name TEXT)
      (start X Y [ANCHOR])
      (end X Y [ANCHOR])
      [shared members...])

A line draws one segment between its resolved start and end. A rect draws the
axis-aligned rectangle whose opposite corners are start and end. Both use their
local linewidth when present, otherwise setup linewidth. Current writers emit
name, start, and end. For compatibility input, a missing name is the empty
string and a missing coordinate is (0 0 rbcorner). A strict writer must require
name, start, and end.

## Text

The text value is positional:

    (tbtext TEXT
      (name TEXT)
      (pos X Y [ANCHOR])
      [(font FONT-MEMBER...)]
      [(justify JUSTIFICATION...)]
      [(rotate ANGLE)]
      [(maxlen DISTANCE)]
      [(maxheight DISTANCE)]
      [(repeat COUNT)]
      [(incrx DISTANCE)]
      [(incry DISTANCE)]
      [(incrlabel INTEGER)]
      [(option ...)]
      [(comment TEXT)])

The defaults are left horizontal justification, vertically centred text, zero
rotation, no bounding constraint, no local size or width override, and
incrlabel 1. A missing pos is (0 0 rbcorner). The displayed page uses X
rightward and Y downward, so positive rotation is counter-clockwise on screen:
positive 90° maps `(x,y)` to `(y,-x)`.

The font list is:

    (font
      [(face TEXT)]
      [(size WIDTH HEIGHT)]
      [(linewidth WIDTH)]
      [bold]
      [italic]
      [(color RED GREEN BLUE ALPHA)])

RED, GREEN, and BLUE are integers from 0 through 255. ALPHA is a decimal
opacity from 0 through 1. Bold and italic are presence flags, not yes/no
booleans. A named face is supported from 20220228. Without a local size, text
uses setup textsize; without a local linewidth, it uses setup textlinewidth.
linewidth is valid only inside font for text; a sibling linewidth on tbtext is
not a text stroke-width record.

Justification contains zero or more of left, center, right, top, and bottom.
left, center, and right select horizontal alignment; top and bottom select
vertical alignment. center sets both axes to centered alignment. A current
writer emits only the members that differ from the defaults.

maxlen and maxheight constrain the rendered complete text. If the natural
rendered width or height exceeds a nonzero limit, the text is reduced to fit;
otherwise its requested size is retained.

incrlabel changes the final number or letter in the displayed text for each
repeat after the first. It adds the supplied increment for each repeat. It has
no effect when the text has no incrementable final label.

At display time, current text expands title-block and page variables supplied
by the consuming schematic or board. Common variables are ISSUE_DATE,
REVISION, KICAD_VERSION, PAPER, #, ##, FILENAME, LAYER, SHEETPATH, COMPANY,
TITLE, and COMMENT1 through COMMENT9. The worksheet stores their braced
variable form as text and does not store a value for them.

For text in a version before 20210606, normalize the old overbar notation
first. A single tilde toggles an overbar. Two consecutive tildes mean one
literal tilde. While an overbar is open, a space, right brace, or right
parenthesis ends it before that character. Convert every open run to the
current tilde-brace form and close an unclosed run at the text end. The
one-character text consisting only of one tilde is preserved. If a string
already contains a tilde immediately followed by an opening brace, preserve
the entire text without conversion to avoid applying the conversion twice.

Then normalize these historical percent forms:

| Legacy text | Current variable |
| --- | --- |
| %% | percent sign |
| %D | ISSUE_DATE |
| %R | REVISION |
| %K | KICAD_VERSION |
| %Z | PAPER |
| %S | # |
| %N | ## |
| %F | FILENAME |
| %L | LAYER |
| %P | SHEETPATH |
| %Y | COMPANY |
| %T | TITLE |
| %C0 through %C8 | COMMENT1 through COMMENT9 |

The current variable notation is a dollar sign, an opening brace, the variable
name, and a closing brace. A writer should preserve current variable text
rather than expanding it. The historical conversion consumes an otherwise
unrecognized percent sequence; it does not preserve it as literal text. A
final lone percent is dropped. A percent-C sequence consumes its following
character whether or not that character is a digit; only digits 0 through 8
produce a comment variable. Thus percent-C9, and percent-C followed by a
non-digit, are both removed with their following character.

## Polygons

    (polygon
      (name TEXT)
      (pos X Y [ANCHOR])
      [(rotate ANGLE)]
      [(linewidth WIDTH)]
      [(pts (xy X Y) ...)]
      [shared members...])

A polygon may contain several pts records. Each pts record is one closed
contour. Its xy points are local coordinates relative to pos; rotate rotates
each local point about pos before placement. The geometry is rendered as a
filled multi-contour polygon with an optional outline of linewidth. Current
writers emit one or more pts records, each with at least three xy points. A
strict reader rejects an empty contour or a contour with fewer than three
points. For compatibility input, a missing pos is (0 0 rbcorner). A repeat
shifts pos; it does not modify the local xy coordinates.

## Bitmaps

    (bitmap
      (name TEXT)
      (pos X Y [ANCHOR])
      (scale FACTOR)
      IMAGE-DATA
      [shared members except rotate...])

scale is an image scale factor and is required in current output. The current
IMAGE-DATA layout is:

    (data BASE64-CHUNK...)

Concatenate the chunks without inserted characters, base64-decode the result,
and fully decode the resulting image before accepting it. PNG and JPEG are
portable compatible input; an application may additionally accept image types
registered with its image decoder. The data record carries encoded image bytes
and does not identify an image type. A canonical writer preserves accepted
encoded image bytes rather than silently transcoding them, using quoted base64
chunks of at most 76 characters. It must reject image data that cannot be
decoded and must not emit an empty bitmap.

For compatibility input, missing pos is (0 0 rbcorner) and missing scale is
1. A bitmap with no decodable image data has no renderable bitmap and must not
be written canonically. A bitmap-level linewidth is accepted as historical
input but has no rendering effect and must be omitted by a canonical writer.

Bitmap compatibility input at any version may use:

    (pngdata (data HEX-BYTE-TEXT) ...)

Each data string is hexadecimal byte text, normally pairs of hexadecimal
digits separated by spaces. Concatenate the decoded bytes from the data
records to recover the PNG file. A normalizing writer must emit the current
base64 data record rather than pngdata.

## Read and write rules

A strict reader rejects an invalid root, a missing required modern header
version, an unknown typed member, malformed numeric input, an invalid anchor,
an invalid page option, a repeat count outside its permitted range, an empty
or underspecified polygon contour, malformed or missing bitmap image data, and
a future version not explicitly enabled.

A compatibility reader accepts page_layout and drawing_sheet roots, legacy
percent substitutions, and legacy pngdata. It must retain editor-only names
and comments even though they do not affect the plotted page.

A canonical writer emits kicad_wks version 20231118; quoted user text; one
setup record with all defaults and margins; generator and generator_version;
and the current data record for images. It emits items in their stored drawing
order and must not silently discard invalid bitmap bytes, unrepresentable
unknown records, or geometry.
