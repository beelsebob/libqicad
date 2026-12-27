# KiCad PCB file format

This document describes the current KiCad PCB interchange format carried by a
file whose name ends in `.kicad_pcb`.  It is intended for an independent,
clean-room reader and writer.  It describes the board document itself, not the
project settings file or a footprint-library file.

Shared terminology for strict reading, lossless preservation, versions, UUIDs,
and text markup is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

No board element should be discarded merely because an implementation does not
yet render or edit it.  A reader intended to round-trip boards should retain
unrecognised forms and unrecognised members of recognised forms.

## Document model

The file is a UTF-8 S-expression document.  Parentheses delimit lists.  The
first atom in every list is its kind; following atoms and child lists are its
arguments.  Whitespace separates atoms.  Strings are quoted when required and
may contain spaces and escaped characters.  Symbol spelling is case-sensitive.

The document's outer list is `kicad_pcb`. Its `version` is an integer format
date, not a product version. It is required in current output. A compatibility
reader accepts a missing board version as the `20201115` legacy fallback. The
writer documented here emits `20260206`; its reader recognizes declared
versions through `20261217` with the KiCad 11 extensions below. A reader must reject a later date unless it
deliberately supports that version. `generator` and `generator_version`
identify the producing application and are informational.
The `transform` footprint-placement form belongs to the later `20260616`
milestone. It is recognized for forward compatibility, but a `20260206` writer
uses legacy `(at X Y [ANGLE])` placement and must not claim that it has emitted
the later format.

All board coordinates, lengths, widths, clearances, diameters, and text sizes
are decimal millimetres.  Angles are decimal degrees.  Coordinates use the
board coordinate system: X grows to the right and Y grows downward.  UUIDs are
quoted canonical UUID strings.  They identify objects and are used by groups,
constraints, net-chain terminals, linked zones, and other cross-references.

Ordinary positive rotation is counter-clockwise on screen.  For a point
relative to its centre, the transformed coordinates are X times cosine plus Y
times sine, and negative X times sine plus Y times cosine.  Thus positive 90°
maps `(X,Y)` to `(Y,-X)`.  This convention applies to ordinary `at` angles,
footprint `transform` rotations, text, dimensions, barcodes, tables, reference
images, targets, grid items, and similar board placement/orientation fields.
It does not define ellipse parametric angles or an explicitly stated shape
traversal; see below and [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md#coordinates-and-ordinary-rotation).

`yes` and `no` are the normalized boolean symbols.  Readers should also accept
the older presence-only form for legacy boolean fields when supporting older
boards.  Optional forms have their documented default meaning when absent.

## Lexical grammar and conformance rules

This section is normative for a reader and writer.

| Term | Accepted form |
| --- | --- |
| list | left parenthesis, a head atom, zero or more atoms or lists, right parenthesis |
| quoted string | double quote, UTF-8 text and escapes, double quote |
| atom | a nonempty run of bytes other than ASCII space, tab, carriage return, line feed, left parenthesis, right parenthesis, or (from format `20240706`) vertical bar |
| number | optional `+` or `-`; decimal digits with an optional decimal point; optional exponent introduced by `e` or `E` and an optional sign |

Double quote is the only string delimiter. A quoted string may contain raw UTF-8 characters but may not contain a raw line break. Readers must decode these escapes: quote, backslash, `a`, `b`, `f`, `n`, `r`, `t`, and `v`; a backslash followed by one to three octal digits; and `x` followed by one or two hexadecimal digits. There are no Unicode `u` or `U` escapes. Writers should use UTF-8 directly and escape only quote, backslash, line feed, and carriage return. They must not emit a raw newline inside a string.

Atoms are not intrinsically symbols or strings: the receiving field determines their meaning. A reader should accept either an atom or a quoted string for a string-valued field where the form permits a symbol; this includes layer names, net names, library identifiers, and UUID text. A writer should quote every user-provided or arbitrary string, including names that happen to be safe atoms. Reserved keywords and enumeration values should be emitted as atoms.

Numbers such as `1`, `+1`, `-.5`, `.5`, `1.`, and `1e-3` are valid. Integer syntax is valid for a decimal quantity. Infinity and NaN are not numbers. There is no required precision or fixed number of fractional digits. Writers should emit finite decimal values that preserve the value they store; they need not add trailing zeroes.

ASCII space, tab, carriage return, and line feed are interchangeable token separators. Indentation and list layout have no semantics. A comment is a line whose first non-white character is `#`; it extends to the line end. A writer may emit such whole-line comments, but must not emit a trailing comment after another token. A `#` elsewhere is part of an atom.

Normalized booleans use a one-member list containing `yes` or `no`. For the old compatibility fields listed below, a bare keyword inside its parent and an empty list containing only the keyword both mean true; an explicit list may also use `true` or `false` when reading legacy data. Writers must use the normalized `yes` or `no` form. This legacy tolerance applies to the applicable `hide`, footprint/graphic/pad/via `locked`, `placed`, text `bold` and `italic`, pad/via `remove_unused_layers` and `keep_end_layers`, via `start_end_only` and `free`, and the legacy teardrop and dimension-presence flags. It is not a general permission to treat every omitted value as true. In particular, a board-level zone `locked` and a nested group `locked` require an explicit Boolean value. A group alone also has a distinct historical positional bare `locked` flag immediately after its name.

## Concrete form grammar

Child forms may appear in any order unless this section says otherwise. A clean-room writer should use the shown current layout and omit optional forms whose value is the default.

The following compact layouts use uppercase placeholders, square brackets for an optional part, and an ellipsis for a repeatable sequence. They are data-format grammar, not program source.

| Form | Current layout |
| --- | --- |
| layer entry | `(ID NAME TYPE [hide or DISPLAY-NAME])` |
| point | `(start X Y)`, `(end X Y)`, `(center X Y)`, `(mid X Y)`, or `(xy X Y)` |
| point collection | `(pts (xy X Y) ...)` |
| stroke | `(stroke (width W) (type STYLE) [(color R G B A)])` |
| fill | `(fill yes)`, `(fill no)`, `(fill hatch)`, `(fill reverse_hatch)`, or `(fill cross_hatch)` |
| footprint transform, from `20260616` | `(transform (translate X Y) (rotate DEGREES) (scale SX SY))` |
| footprint attribute list | `(attr ATTRIBUTE ...)` |
| footprint text | `(fp_text ROLE TEXT MEMBER ...)` |
| footprint property | `(property NAME VALUE TEXT-MEMBER ...)` |
| pad header | `(pad NUMBER TYPE SHAPE MEMBER ...)` |
| pad size and drill | `(size WIDTH HEIGHT)`; `(drill DIAMETER)`; or `(drill oval WIDTH HEIGHT [(offset X Y)])` |
| current object net | `(net NAME)` |
| legacy non-pad object net | `(net CODE)` |
| legacy pad net | `(net CODE NAME)` |
| board net definition | `(net CODE NAME)` |
| via | `(via [blind or buried or micro] MEMBER ...)` with `(layers START-LAYER END-LAYER)`, optional per-layer-diameter `(padstack ...)`, and optional `(backdrill (size DIAMETER) (layers START-LAYER END-LAYER))` |
| zone boundary | `(polygon (pts OUTLINE-POINT ...))` |
| cached zone fill | `(filled_polygon [(layer LAYER)] [(island BOOL)] (pts OUTLINE-POINT ...))` |
| group | `(group NAME [locked] (uuid UUID) ... (members UUID ...))` |
| geometric constraint, from `20260624` | `(constraint (type TYPE) (uuid UUID) (members (member ITEM-UUID ANCHOR [VERTEX-INDEX])...) [(value NUMBER)] [(driving yes|no)] ...)` |

### Header, layers, and identity

The outer record contains `version` with an integer, `generator` with a quoted string, and `generator_version` with a quoted string. `paper` takes a quoted standard paper name such as `A4`, or `User` followed by width and height, then an optional bare `portrait` atom. `title_block` contains any of `title`, `date`, `rev`, and `company`, each followed by one quoted string. A title-block comment is headed by `comment`, followed by its integer index and one quoted string.

`layers` contains entries whose first element is deliberately a numeric layer ID, rather than a list kind. Its exact layout is: integer ID; layer-name atom or quoted string; type atom; then optionally either `hide` or one quoted display name. The valid type atoms are `signal`, `power`, `mixed`, `jumper`, `auxiliary`, `front`, and `back`. The canonical layer name is the identity; numeric ID and display name are not stable substitutes for it.

Every UUID or legacy `tstamp` value is a string token. `uuid` is the current spelling and `tstamp` is the historical spelling. If a malformed file gives both on one object, process them in encounter order: the last one determines the semantic identity. A writer must emit only `uuid` and must not create both.

### Points, graphics, stroke, and fill

A two-dimensional point is a list headed by one of `start`, `end`, `center`, `mid`, or `xy`, followed by X and Y decimal millimetres. `xy` is used inside a `pts` list. Current geometric layouts are: line (`start`, `end`); rectangle (`start`, `end`, optional `radius`); circle (`center`, `end`); circular arc (`start`, `mid`, `end`); polygon (`pts` containing repeated `xy` points); cubic curve (`pts` containing exactly four `xy` points: start, two controls, end); ellipse (`center`, `major_radius`, `minor_radius`, `rotation_angle`); and elliptical arc (ellipse members plus `start_angle` and `end_angle`).

For an ellipse or elliptical arc, `major_radius` and `minor_radius` are the
semi-axis lengths.  `rotation_angle` is the direction of the local major axis
relative to the board X axis.  `start_angle` and `end_angle` are **parametric
ellipse angles**, not polar angles measured from the centre in board axes.  They
are decimal degrees in the ellipse's local frame: 0° is the positive local major
axis, 90° is the positive local minor axis, 180° is the negative major axis, and
270° is the negative minor axis.  First construct the unrotated ellipse point
using the major radius multiplied by cosine of the angle and the minor radius
multiplied by sine of the angle; then rotate that point by `rotation_angle` and
translate it by `center`.

These ellipse fields are an exception to ordinary board rotation.  They use the
display-coordinate parametric construction stated above: a positive
`rotation_angle` turns the local major axis clockwise on the board canvas, and
increasing `start_angle` or `end_angle` advances clockwise.  The arc runs from
`start_angle` to `end_angle` in increasing parametric angle, wrapping through
360° when necessary.  A full ellipse is conventionally represented by 0°
through 360°.

`stroke` contains a `width` list with one decimal millimetre, a `type` list, and optionally a `color` list with integer red, green, blue values and decimal alpha. The exact line-type atoms are `solid`, `dash`, `dot`, `dash_dot`, `dash_dot_dot`, and `default`: they use underscores, never hyphens. `fill` is either a compatibility boolean (`yes` or `no`) or one of `hatch`, `reverse_hatch`, or `cross_hatch`. A current writer uses `yes` for solid and `no` for no fill.

Before `20211229`, graphics commonly use a direct `width` member instead of a `stroke` list. On upgrade, convert it to a stroke with the same width and type `solid`; legacy width has no dash-style information. This applies to graphic and footprint graphic shapes, not to unrelated `width` fields such as tracks, pads, or dimensions.

With no explicit `fill` and a loaded stroke width of zero, KiCad reads a circle or rectangle as solid filled. A `gr_rect` or `fp_rect` with a positive `radius` is still a rectangle for this rule. An explicit unfilled value prevents that inference. An unfilled graphic with an absent, zero or negative stroke width uses the 0.10 mm PCB graphic default after loading. See [Design Rule Checking](Design%20Rule%20Checking.md#line-width-in-kicad-11) for which outlines are tested.

#### Graphic stroke and hatch rendering

This subsection describes the visual construction of a graphic `stroke` and
`fill`; it is unrelated to a copper zone's `(mode hatch)` fill settings. The
file stores the style and width, but its dash ratios are board plot settings,
not children of the graphic. They occur in `setup`'s `pcbplotparams` as
`(dashed_line_dash_ratio R)` and `(dashed_line_gap_ratio R)`, whose defaults
are 12 and 3.

For the native board canvas and Gerber plotting, let `W` be the effective
rendered stroke width. The default dash centreline pattern has dash length
`11W`, dot length `0.2W`, and gap length `4W`. More generally, the dash length is
`max(Rdash - 1, 1) × W`, the dot length is `0.2 × W`, and the gap is
`max(Rgap + 1, 1) × W`. The sequences are:

| Style | Centreline sequence |
| --- | --- |
| `dash` | dash, gap |
| `dot` | dot, gap |
| `dash_dot` | dash, gap, dot, gap |
| `dash_dot_dot` | dash, gap, dot, gap, dot, gap |

The displayed pattern begins at the start of each independently stroked edge
and is never stretched to fit. A rectangle and an ordinary polygon restart it
on each edge; a line and a circular or elliptical arc start it at their stored
start. A circle begins at its stored `end` radius point (the circle record does
retain that point); a full ellipse begins at parametric angle 0°. A rectangle's
first edge begins at its stored `start`, then proceeds through `(end.x,
start.y)`, `end`, and `(start.x, end.y)`. A curve carries the pattern across
the segments used to approximate that one curve. The ellipse arclength lookup
uses 1,024 intervals. A Bézier is adaptively flattened to the normal geometric
error tolerance; it does not have a fixed 256-sample rule. The board setting
`rules.max_error` controls that tolerance: its default is 0.005 mm and its
accepted range is 0.001 mm through 1 mm. A dot is a short,
non-zero centreline mark, not a specified disc. Mark and gap lengths are
centreline distances and do not include cap extension. When the stored width
is zero, the native board canvas substitutes its display-outline width before
constructing dashes; the file supplies no physical dash length for zero width.
`default` resolves to `solid` for board graphics.

The circle and full-ellipse walks use increasing KiCad angle. In the board's
Y-down coordinate system this is clockwise on screen: the first dash begins at
the circle's stored radius point or the ellipse's 0° point and proceeds
clockwise until it returns there.

#### Footprint-transform metric rules

For a graphic in a footprint with `(transform ... (scale SX SY))`, coordinate
geometry is transformed by the two scale factors. Its stored stroke width is
converted to a board-space width by the scalar
`(SX + SY) / 2`, rounded to the internal nanometre. Consequently an uneven
transform does not make the stroke, its caps, or its dashes directionally
elliptical: it uses one circular board-space width. Dash and gap lengths are
then computed from that board-space width along the transformed board-space
path. Hatch width, its `10W` coefficient increment, and its phase are likewise
board-space values computed after this conversion.

`SX` and `SY` must both be finite and strictly positive.  They are scales, not
mirror flags: a negative or zero value is malformed and native recovery treats
that individual value as `1`.  Canonical output must use positive values.
Mirroring a footprint uses the footprint's normal side/flip operation, not a
negative transform scale.  Thus no signed-average-width rule or reversed dash,
circle, or text traversal exists; all width calculations use positive scales.

`start_shape` and `end_shape` numeric dimensions are different: their stored
`length`, `width`, and optional stroke width are used unchanged by the
footprint scale. Their attachment points and tangents move with the footprint,
but their dimensions are already board-space sizes. A clean-room reader must
preserve this deliberate mixed metric behavior.

These rules are specific to ordinary footprint graphics. A custom-pad
primitive is rebaked through the pad's coordinate scale, so its centreline
geometry is transformed, but its stored stroke width is *not* multiplied by
either footprint scale. Its stroke remains a circular, unchanged board-space
width, and its line-ending dimensions follow that unchanged width. The
special custom-pad dash and hatch rules below still apply. In particular, an
uneven footprint scale must not turn a primitive's stroke or ending into an
unevenly stretched shape.

Other footprint children use item-specific rules rather than one universal
transform rule:

- Plain text and text-box text scale glyph width by `SX` and glyph height by
  `SY`. Thus the glyph design itself stretches under an uneven footprint scale.
  An explicit, non-zero `thickness` is converted to a circular board-space pen
  by the rounded average `(SX + SY) / 2`.  An omitted or zero `thickness` is
  different: KiCad retains automatic pen selection, deriving its stroke from
  the already X-scaled effective text width (and its bold setting), then
  clamping it against the scaled text size.  A writer or renderer must not
  replace that automatic case with an explicit mean-scaled pen.  It can
  therefore differ from the pen chosen for the same text before uneven
  scaling.
- A text box's border follows the ordinary graphic average-width rule. Table
  cells are text boxes and follow both of those text-box rules. A table's own
  external border and row/column separator widths are not rescaled.  The four
  stored text-box or cell margins are also not rescaled: they are subtracted
  as raw board-space lengths after the footprint transform.
- A rectangular text box is deliberately not subjected to a general affine
  transform.  KiCad transforms its centre, scales its local horizontal and
  vertical half-extents by `SX` and `SY`, constructs an axis-aligned board
  rectangle from those extents, and then rotates that rectangle by the
  effective box/text angle.  Thus a box rotated within an unevenly scaled
  footprint remains a rotated rectangle, not a parallelogram.  Its text is
  laid out against that same rotated rectangle; tables apply the same rule to
  every cell.  Clean-room copper generation should follow this compatibility
  rule rather than applying an exact affine transform to the frame while
  using an unrelated rectangular frame for its text.
- Pads have a separate, pad-frame metric rule.  Let `θ` be the pad's rotation
  relative to its footprint and let `X = abs(SX)` and `Y = abs(SY)`.  For a
  non-circular pad or non-circular drill, its local width and height factors
  are respectively `X cos²θ + Y sin²θ` and `X sin²θ + Y cos²θ`; apply those
  factors to every padstack layer's `size`, to an oval drill's two dimensions,
  and to its local offset.  The resulting pad is then rotated normally; it is
  not a sheared parallelogram.  A circular pad or circular drill instead uses
  the one uniform factor `(X + Y) / 2`, and remains circular.  A custom pad's
  stored anchor size follows the non-circular pad-frame rule even when the
  selected anchor shape is `circle`; after that size is derived, the anchor
  geometry is constructed from it.  Custom primitives have the distinct rule
  stated above.  In detail, their primitive coordinates are rebaked with the
  same two pad-frame factors, then rotated by the pad normally.  They are not
  stretched by the footprint's full affine transform, so a turned pad's
  primitives do not acquire shear.
- Pad corner and chamfer metadata is not a general affine transform either.
  The round-rectangle radius is calculated from the stored local pad size and
  its stored radius ratio, so that physical radius is not rescaled.  A chamfer
  ratio remains dimensionless and is applied when constructing the resulting
  effective pad shape.  This deliberate mixture means a scaled roundrect need
  not retain the same apparent corner-radius ratio on the board.
- `rect_delta` is another deliberate exception.  KiCad uses its stored
  two-component trapezoid delta directly when constructing the effective pad;
  it does not scale either component with the pad size or the footprint.  Do
  not apply the size factors to this member.
- Drill scaling controls the physical drill and hole-aware operations, not the
  ordinary flashed copper land.  A flashed plated pad remains its effective
  copper shape across the drill.  The unconnected-layer flashing decision does
  not depend on normal plated-drill size, and ordinary same-layer copper
  connectivity uses that land rather than subtracting its drill.  The derived
  drill does affect drill manufacture, hole-to-hole and physical-clearance
  tests, zone-clearance handling, and the hole geometry used when a plated pad
  is not flashed on a removable layer.

  For every board, not just a scaled footprint, an NPTH pad is not flashed as
  copper on a copper layer only in either of these exact cases: its land shape
  is `circle`, its drill shape is circular, its layer-local offset is zero, and
  `drill diameter >= that layer's pad size X`; or its land is `oval`, its drill
  is oblong, its offset is zero, and both drill dimensions are at least the
  corresponding layer-local pad dimensions.  Equality counts as covering.  No
  such automatic suppression applies to rectangular, trapezoidal, roundrect,
  chamfered, or custom lands.  This is the ordinary `FlashLayer` decision used
  by the board's normal rendering and output paths, rather than an optional
  plotting optimization.
- A footprint zone's `polygon` outlines are local geometry and undergo the
  footprint transform, including uneven scale.  Its `filled_polygon` records
  are cached board-frame fill geometry: do not transform them again.  When the
  footprint transform changes, KiCad discards those cached fills and requires
  a refill rather than stretching them.  Zone widths and distances—including
  `min_thickness`, clearance, thermal gap and spoke width, hatch thickness and
  gap, and corner radius—remain stored board-space values; they are not scaled
  by `SX`, `SY`, or their average.
- A dimension transforms its feature points with the footprint. Its dimension
  text follows the text rule above, but stored line thickness, arrow length,
  extension offset, and other dimension-line lengths remain unscaled.
- A barcode transforms its centre and rotation only. Its symbol width, height,
  and knockout margins remain unscaled. Its human-readable text follows the
  text rule above.

Fabrication output is not fully renderer-independent. Gerber uses the same
dash construction and emits each resulting mark with the round circular-aperture
geometry used for a thick segment; its dash ends are consequently round. ODB++
currently emits a graphic stroke as an ordinary solid line feature, ignoring
`dash`, `dot`, `dash_dot`, and `dash_dot_dot`. Its line feature likewise uses
a circular symbol, so its thick-line ends are round. A clean-room fabrication
implementation that needs KiCad-compatible copper should therefore use
round-ended marks for Gerber-style dashed geometry, but must not claim that a
dash pattern is portable ODB++ output.

For a rounded rectangle, first normalize the two stored corners into its
axis-aligned bounding box. The outline starts at the top side, one corner
radius to the right of its upper-left corner, proceeds right, then clockwise
in the board's Y-down coordinates around the upper-right, lower-right,
lower-left, and upper-left corners. Each straight side and each corner arc is
an independent stroke and therefore restarts a dash pattern. The start is thus
not the sharp stored `start` corner unless the radius is zero.

A solid `fill` remains solid when the outline style is dashed: only the border
is patterned. A graphic hatch has no additional file members. Its line width
is `W`; the coefficient increment in its line equation is `10W`. Therefore the
perpendicular centreline separation of either 45° family is `10W / sqrt(2)`,
not `10W`. A zero-width graphic produces no hatch marks. In the board
coordinate system (`X` right, `Y` down), the hatch lines are:

| Fill atom | Hatch centreline equations |
| --- | --- |
| `hatch` | `Y = -X + K` |
| `reverse_hatch` | `Y = X + K` |
| `cross_hatch` | both of the preceding families |

`K` advances in `10W` steps from board-coordinate zero. The hatch phase is
consequently board-coordinate based, not derived from the graphic's bounding
box or local origin; a footprint graphic is transformed into that board frame,
so the hatch does not acquire a separate footprint-local angle.
Each hatch centreline is clipped to the unexpanded closed interior. The outline
is rendered separately, before the hatch marks, so an implementation must not
assume that the outline is painted over the hatch. Rectangle, circle, closed
polygon, and full ellipse graphics support this hatch construction. Circular
arcs, elliptical arcs, line segments, and Bézier curves do not: a hatch fill
on one of those records produces no hatch marks and does not hatch an
arc-and-chord region.

A rounded rectangle is a rectangle for this purpose. Its hatch lines are
clipped by the rounded outline, including its corner arcs.

Gerber and ODB++ obtain hatch geometry from this same construction, including
its `10W` coefficient increment and coordinate-origin phase. Each single-hatch
mark is a round-ended width-`W` capsule clipped to the interior, not a
square-ended stroke. `cross_hatch` is exported as the equivalent generated
grid geometry. This is distinct from the backend-dependent display treatment
of a hairline.

Every closed `gr_poly` outline has an implied last-to-first closing edge; it
is stroked and hence dashed just like the explicit edges. An `(arc ...)` point
record is a single outline edge from its stated start through its midpoint to
its end. It is separately stroked and restarts the pattern; the following edge
also restarts it. For a self-crossing closed polygon, determine the filled
interior and hatch clipping with the non-zero winding rule, not the even-odd
rule.

#### Graphic line endings

`start_shape` and `end_shape` are additional physical artwork on an open
graphic, including a graphic on a copper layer. They apply to segments,
circular arcs, elliptical arcs, and Bézier curves; they do not alter a closed
shape such as a rectangle, circle, polygon, or filled region. The style is one
of `arrow`, `arrow_open`, `circle`, `square`, or `none`. Let `T` be the parent
graphic's renderer-effective stroke width. If neither explicit `length` nor
`width` is present, both dimensions are `5T`. If exactly one is present, it
supplies both dimensions; if both are present, they are independent.

An `arrow` is a filled isosceles triangle with its tip at the line endpoint,
its base `length` behind the tip along the endpoint tangent, and base width
`width`. `arrow_open` is the two unfilled sides of the same triangle. A
`circle` is centred on the endpoint and has the specified length and width as
its tangent-axis and normal-axis diameters: unequal values therefore make an
ellipse. A `square` is likewise centred there, rotated with the tangent, with
those dimensions as its tangent-axis and normal-axis extents. A closed arrow,
circle, or square is filled. An optional ending `stroke` adds its solid outline
to a closed ending, or supplies the stroke for an open arrow; without it, a
closed ending has no outline and an open arrow uses the parent stroke width.

The main line is shortened at a closed-arrow tip by its length, and at a
circle or square by half its length. When an explicit ending stroke is present,
subtract half that stroke width from this shortening, never going below zero.
An open arrow does not shorten the line. For an arc or Bézier this is a
centreline distance along the curve. Circular and elliptical-arc endings use
the tangent at the original endpoint; Bézier endings are oriented from the
shortened visible curve. This shortening applies before the dashed line is
constructed. The ending is then emitted independently as continuous,
non-dashed artwork: an arrow, circle, or square consequently adds copper in
Gerber output; an open arrow adds its two stroke segments. `none` adds
nothing. If the two shortening depths consume the whole body, the body is not
drawn but the endings are still drawn at their source endpoints.

A zero-length segment still has usable source endpoints: both endings are
drawn at that one point with the default zero-degree tangent. A Bézier uses its
endpoint-control direction, then its flattened endpoint segment, as fallbacks
for a degenerate tangent; if it has no usable flattened endpoint pair at all,
it receives no ending.

For canvas display, a zero stored parent width uses the canvas outline width as
`T`. In physical plotting, including Gerber and ODB++, the stored zero remains
zero: omitted ending dimensions consequently produce a zero-size ending, while
explicit ending dimensions still apply. This is a display-versus-fabrication
difference, not a file-level default.

The canvas draws an explicit ending outline according to its graphics backend;
there is no file-level rule requiring round joins at an ending's polygon
corners. Gerber exports a closed ending as its filled polygon, but does not
separately emit the optional outline in that filled-polygon path. It exports an
open arrow as an ordinary round-aperture stroke. The current ODB++ board
exporter does not emit line endings at all. Therefore a clean-room copper
generator must not add a universal round-corner outline to closed endings or
assume they are portable ODB++ copper.

### Text and effects

`effects` contains one `font` list and optional `justify` and hyperlink lists. `font` contains `size` followed by height and width in millimetres, and may contain `face` followed by a quoted face name, `line_spacing`, `thickness`, `bold`, `italic`, and `color` (red, green, blue, alpha). `justify` contains zero or more of `left` or `right`, `top` or `bottom`, and `mirror`; omitting an axis means centered on that axis. `hide` is not an `effects` member: it is a sibling of `at`, `layer`, and `effects` in a footprint field or text record.

For an outline (TrueType/OpenType) face, `size H W` is a requested KiCad text
size, not a cap height, ascender, line height, or literal font-em dimension.
KiCad maps the face's em-coordinate outlines to `1.4 * H` vertically and
`1.4 * W` horizontally.  The glyph's actual cap height, ascenders, descenders,
and advance therefore remain properties of the selected face; a capital in a
`(size 1 1)` text need not be 1 mm high.  The factor is the same in board,
footprint, schematic, and drawing-sheet text because they use the shared
outline-text renderer.  It is applied independently to height and width, so
non-square `size` values intentionally stretch outline glyphs.  `thickness`
does not synthetically embolden an outline face: outline weight comes from the
selected bold face (or its native fallback).  This differs from the KiCad
stroke font, for which the stored size and pen width directly describe the
stroke construction.

#### Outline-text vertical placement

For ordinary board and footprint text with an outline face, KiCad positions
the glyph origin as a **baseline**. It does not centre the face's `hhea`
ascender/descender interval, cap height, or actual rendered-ink box. Work in
the text's unrotated local frame, with positive Y down. Let `A` be the stored
`at` anchor, `H` the requested height, `L` the `line_spacing` (default `1`),
and `N` the number of lines. In internal units, let

```
P = truncate(1.68 * H * L)       # baseline-to-baseline pitch
T = truncate(1.17 * H) + (N - 1) * P
```

The first baseline is:

```
top:       A + (0, H)
centred:   A + (0, H - truncate(T / 2))
bottom:    A + (0, H - T)
```

Baseline `i` is the first baseline plus `(0, i * P)`. KiCad then rotates these
local positions around `A` by the text angle. Thus multiline centring is of
the whole legacy placement block `T`, not of the union of the lines'
face-specific glyph bounds. For one centred line the baseline is `0.415 H`
below the anchor (subject to internal-unit truncation); `top` puts it `H`
below and `bottom` puts it `0.17 H` above. The actual ink can extend very
differently above and below that baseline according to the selected face and
the characters. In particular, the `DS2 En` Lucida Grande cached polygons
must not be expected to centre their visible bounds, or the face's hhea box,
on the anchor.

For a board text item with a `render_cache`, the cache holds the already
scaled, positioned glyph polygons used to preserve the board's rendered
appearance when the original face is unavailable or resolves differently.
It is consequently not safe to infer the cache's size from the current
face's cap-height metrics, nor to replace it solely because a locally installed
font has different metrics.

The markup forms and renderer metrics in [Text markup and
overbars](KiCad%20File-Format%20Conventions.md#text-markup-and-overbars) apply
to board `gr_text`, ordinary footprint `fp_text`, footprint `property` fields,
`gr_text_box` and footprint text boxes, table-cell text, and the stored
`gr_text` of every dimension.  Thus the member's visible string, including a
dimension's regenerated or overridden displayed string, is markup-bearing;
the markup is not restricted to the built-in stroke face.  A text-bearing
member not listed here should remain literal unless its own format section
explicitly opts it in.

An `fp_text` record begins with role atom `reference`, `value`, or `user`, then its quoted text, followed by members including `at`, `layer`, `effects`, `uuid`, optional `hide`, `locked`, and `unlocked`. `unlocked` is an unfortunately named keep-upright control, not the inverse of object lock: for ordinary footprint `fp_text` and footprint `property` fields, an absent member means keep-upright is on, `(unlocked no)` also leaves it on, and `(unlocked yes)` turns it off. It does not apply to `fp_text_box` or table cells.

For ordinary footprint `fp_text` and `property` fields, the coordinates in
`(at X Y ANGLE)` are footprint-relative but the written angle is the effective
board-frame angle: the text's library-relative angle plus the footprint
rotation. A reader must derive the library-relative angle accordingly. At draw
time, keep-upright maps that effective angle into `(-90°, 90°]`: 90° remains
90°, and every angle strictly above 90° through 270° inclusive is shifted by
180° (so 270° draws as 90°). This draw-time operation neither changes the
stored angle nor swaps justification; mirror state is handled independently.

KiCad also has a mutating keep-upright operation used while changing footprint
orientation. When it corrects a stored angle in `[180°, 360°)`, it changes the
stored angle and reverses both horizontal and vertical justification. A later
write serializes that changed state. This is distinct from the non-mutating
draw-time normalization above. `fp_text_box` and table-cell text do not have
this feature: their text angle is footprint-relative and their rendering does
not perform this upright normalization.

#### Footprint-context text variables

The following table defines the text-variable vocabulary supplied by a
footprint.  Names are case-sensitive.  These are rendered-text substitutions:
they do not alter the string stored in the file, and an unknown token remains
visible as `${TOKEN}`.

| Token | Expansion |
| --- | --- |
| `REFERENCE` | The shown value of the footprint's reference field. |
| `VALUE` | The shown value of the footprint's value field. |
| `LAYER` | The footprint layer name when resolved directly in footprint scope. |
| `FOOTPRINT_LIBRARY` | The library nickname portion of the footprint identifier. |
| `FOOTPRINT_NAME` | The item-name portion of the footprint identifier. |
| `SHORT_NET_NAME(PAD-NUMBER)` | The named pad's short net name: the portion of its full net name after its final `/`, or the full name when it contains no `/`. |
| `NET_NAME(PAD-NUMBER)` | The named pad's full net name. |
| `NET_CLASS(PAD-NUMBER)` | The named pad's effective net-class name: one class name, or contributing names joined by commas in priority order. |
| `PIN_NAME(PAD-NUMBER)` | The named pad's pin-function string. |
| `EXCLUDE_FROM_BOM` | `Excluded from BOM` when the footprint is excluded for the selected variant; otherwise an empty string. |
| `EXCLUDE_FROM_POS_FILES` | `Excluded from position files` when selected; otherwise an empty string. |
| `EXCLUDE_FROM_SIM` | `Excluded from simulation` when selected; otherwise an empty string. |
| `EXCLUDE_FROM_BOARD` | Always an empty string: a board footprint is never excluded from its own board. |
| `DNP` | `DNP` when the footprint is not fitted for the selected variant; otherwise an empty string. |

`PAD-NUMBER` is the exact stored pad-number string.  `NET_CLASS` is only this
parenthesized pad form in footprint context; bare `${NET_CLASS}` is not a
footprint token.  An absent pad or unknown
one of these function forms is unresolved, not an empty value.  A matched pad
with no net expands both `NET_NAME` and `SHORT_NET_NAME` to an empty string. A
matched pad with no pin-function also expands `PIN_NAME` to an empty string.
The selected variant supplies any field and attribute override before the
associated token is expanded.  Any footprint field name is also a token and
expands to that field's shown, variant-aware value; field-name matching is
exact.  `REFERENCE` and `VALUE` are the corresponding special fields, not
separate stored copies.

For a footprint identifier without `:`, `FOOTPRINT_LIBRARY` is empty and
`FOOTPRINT_NAME` is the complete identifier. For example, identifier
`LegacyName` yields the empty string and `LegacyName`; it is not an error.

`PROPERTY.NAME` is a separate dynamic form. The `PROPERTY.` prefix is
uppercase. Replace underscores in `NAME` with spaces and match the resulting
property display name without regard to case. It may address the following
built-in English display names, subject to their normal availability on the
footprint: `Position X`, `Position Y`, `Layer`, `Locked`, `Orientation`,
`Scale X`, `Scale Y`, `Reference`, `Library Link`, `Library Description`,
`Keywords`, `Height`, `Component Class`, `Footprint Type`, `Not in Schematic`,
`Exclude From Position Files`, `Exclude From Bill of Materials`, `Exclude From
Simulation`, `Do not Populate`, `Exempt From Courtyard Requirement`,
`Clearance Override`, `Solderpaste Margin Override`, `Solderpaste Margin Ratio
Override`, and `Zone Connection Style`. Thus `PROPERTY.Zone_Connection_Style`
is valid, for example. Every non-private footprint field, including an ordinary
`property` record, and every custom property is also exposed under its field
name unless a built-in property with that name takes precedence.

`Position X` and `Position Y` are the footprint's raw stored board-coordinate
position, measured from the board file coordinate origin. They do not apply a
user auxiliary origin, display-origin preference, or coordinate transform.
`Component Class` is the effective class set: it combines the footprint's
stored `component_classes` membership with any project assignment-rule classes;
see [Project File Format — Component classes and tuning
profiles](Project%20File%20Format.md#component-classes-and-tuning-profiles).
No class expands to the empty string; one class expands to its name; and several
classes expand to their constituent names in ascending lexical order, joined by
commas with no spaces (for example, `Analog,Power`).

The footprint file format has no private-field marker. A field read from a
footprint file is therefore non-private. Private fields are transient
application data and must not be invented from any file member; all file-backed
fields remain eligible for `PROPERTY.NAME` and direct field-name lookup.

This is a display-property interface. For a field it returns the stored string
or selected variant override, whereas the direct field-name token returns the
field's fully shown value. Strings are otherwise returned unchanged; Booleans
are `true` or `false`; and bare numeric values use general decimal formatting
with six significant digits. `Orientation` uses exactly one fractional decimal
digit followed by `°`, after the footprint transform has been normalized to
`[-180°, 180°)`. Coordinate and size values use millimetres, up to ten
fractional decimal places with redundant trailing zeroes removed, followed by
` mm`. `Footprint Type` displays `Through hole`, `SMD`, or `Unspecified`; `Zone
Connection Style` displays `Inherited`, `None`, `Thermal reliefs`, `Solid`, or
`Thermal reliefs for PTH`; and `Layer` displays the standard layer name. An
unset optional property, a hidden property, or one unavailable for the current
footprint is unresolved. Implementations should regard this display formatting
as native-UI compatibility behavior, not use it for machine-readable output.

Text-bearing board items resolve local values before footprint scope.  For
ordinary text, fields, text boxes, and barcode text, local `LAYER` is the
item's own layer, so it shadows the footprint-level `LAYER`. This includes a
board-level table cell: its `LAYER` is its inherited table layer. Table cells
also provide `ROW` and `COL` as one-based decimal indices and `ADDR` before all
footprint values. `ADDR` is **not** a spreadsheet rollover name: its column is
one uppercase ASCII letter, `A` through `Z`, calculated modulo 26, followed by
the one-based decimal row. Consequently columns 1–26 are `A`–`Z`, column 27 is
`A` again, and the first cell is `A1`. Barcode text and
dimension text are substitution-aware: barcode data is generated from the
shown text, and dimensions inherit the ordinary board-text resolver.  This is
also true of text-box and table-cell text; it is not limited to `fp_text` or
fields.

After local and footprint scope fail, continue with the board resolver and the
project/title-block lookup order in the shared conventions document.  In the
native standalone-footprint-editor holder context, the footprint resolver is
disabled; a host must not silently substitute a project or board scope that is
not present there.

#### Board-context text variables and cross-references

The board supplies the following names after item-local and footprint-local
lookup. They are case-sensitive. There are no implicit board-page or
schematic-sheet title variables in this resolver: use the title-block names or
a footprint's sheet functions where applicable.

| Token | Expansion |
| --- | --- |
| `FILENAME` | Board file's final filename, including its extension. |
| `FILEPATH` | Board file's full path. |
| `PROJECTNAME` | Active project's name; unresolved when the board has no project. |
| `VARIANT` | Selected board variant name, or empty when none is selected. |
| `VARIANT_DESC` | Description of the selected variant, or empty when it has none. |
| `DRILL_OPERATIONS` | Decimal count of distinct drill operations in the current drill-symbol calculation. |
| `DRILL_SITES` | Decimal count of drilled locations in that calculation. |
| `DRILL_GROUPS` | Decimal count of drill-symbol groups in that calculation. |
| `ISSUE_DATE`, `REVISION`, `TITLE`, `COMPANY`, `COMMENT1` … `COMMENT9` | Corresponding title-block value. |
| `CURRENT_DATE` | Current local date in ISO `YYYY-MM-DD` form. |
| `CURRENT_TIME_HH_MM_SS` | Current local time in `HHhMMmSSs` form. |
| `CURRENT_TIME_LOCALE` | Current local time in the host locale's ordinary time format. |
| `VCSHASH` | Current Git commit hash for the project file; `no hash` when that project path has no usable repository head. It is not resolved from the process working directory when no active project/file path exists. |
| `VCSSHORTHASH` | First eight characters of `VCSHASH` (and therefore also `no hash` when no hash exists). |

The active project `text_variables` map follows those built-ins. A board's
cached legacy properties are only a final fallback. `LAYER` is normally an
item-local value: it is the item's layer for board text and the inherited table
layer for a table cell. It is not a board-wide default-layer token. In
particular, the native name is `VARIANT`, not `VARIANTNAME`.

The board-root variant descriptions use this layout:

```text
(variants
  (variant (name "VARIANT-NAME") [(description "DESCRIPTION")])
  ...)
```

`name` is required and non-empty; `description` is optional and defaults to
the empty string. A board stores and finds names without regard to case, while
preserving the existing spelling. The default or empty variant has no
description, so `VARIANT_DESC` is empty for it. This board-level list is
separate from each footprint's `(variant ...)` override records.

`DRILL_OPERATIONS`, `DRILL_SITES`, and `DRILL_GROUPS` are board-wide: every
rendered board text context that reaches the board resolver may use them, not
only text contained by a `drill_chart` or `drill_map`. They read the board's
current drill-symbol cache, using the active drill-symbol profile and current
board holes. They respectively display the count of distinct drill operations,
hole sites, and resulting symbol groups as decimal integers. Outside a chart
or map they retain exactly the same values; they are not empty or contextually
suppressed. A renderer must rebuild or invalidate the cache when the board,
profile, or grouping assignments change.

More precisely, an **operation** is one enumerated drilling action after the
chart's span/filter selection; `DRILL_OPERATIONS` is the count of those raw
actions and does **not** deduplicate equal drill keys. `DRILL_GROUPS` is the
number of distinct keys after the active drill-symbol profile's `group_by`
selection has combined operations. `DRILL_SITES` is the number of distinct
board-coordinate hole locations across all selected groups, so coincident
operations count as one site. Thus operations, sites, and groups answer three
different questions; operations is not the count of distinct full pre-profile
keys.

A board cross-reference has the form `${TARGET:MEMBER}`. `TARGET` is either a
footprint UUID or a reference designator. The split is at the first colon, so
the remaining text is passed unchanged as `MEMBER` to that footprint's normal
resolver; it may be any direct field name, `REFERENCE`, `VALUE`,
`PROPERTY.NAME`, a pad/net function, or another supported footprint token.
UUID lookup is attempted first. If it finds no board item, KiCad searches
footprints in board order for the first reference whose spelling matches
`TARGET` without regard to case. Duplicate references are consequently
ambiguous but deterministic: the first board footprint wins. A UUID naming a
non-footprint is not a reference alias. A missing target or unavailable member
displays a visible `<Unresolved: …>` marker, rather than an empty string. This
syntax resolves only board footprints; it does not address schematic symbols,
arbitrary board objects, or a pad as a top-level target.

For cross-references specifically, that marker replaces the entire original
`${TARGET:MEMBER}` occurrence. Its exact text is `<Unresolved: TARGET:MEMBER>`.
When UUID lookup found a footprint, `TARGET` in the marker is that footprint's
current reference designator; when lookup fell back to a reference designator,
or found no target, it is the target spelling from the original token. `MEMBER`
is the unmodified text after the first colon. This marker is deliberately
visible display output, not a new file syntax; a raw/lossless writer preserves
the original `${...}` string.

Dimensions use the same rendered-text expansion after their displayed string
has been assembled. KiCad selects the measured or override numeric value,
applies the units suffix, then prepends `format.prefix` and appends
`format.suffix`; only then does it resolve `${...}` and `@{...}`. A reference
may therefore span the stored prefix/value/suffix boundary, and values
introduced by expansion follow the normal bounded-recursion rule.

Bounding boxes, hit tests, and rendered copper for text use the **shown**
(expanded) string, not the raw file string. This applies to ordinary text and
to a dimension's embedded text. An implementation must therefore resolve the
same context before calculating glyph extents or text hit geometry; caching
must be invalidated when a relevant variable, variant, board property, or
time-dependent built-in changes.

For plain copper-layer text with `knockout yes`, KiCad does not use a
zero-margin text bounding box. It constructs the actual glyph outlines,
temporarily unrotates them into the text's local frame, takes their axis-aligned
bounding rectangle, and expands it by
`max(round(EFFECTIVE-PEN-WIDTH / 2), round(TEXT-HEIGHT / 9))` on all sides.
It then rotates that square-cornered rectangle back and subtracts the glyph
outlines. `round` is to the nearest internal unit, one nanometre (1e-6 mm).
The resulting surrounding-and-cut-out artwork is the knockout geometry.
The local frame uses the text's actual draw rotation: it includes footprint
orientation and any keep-upright 180° adjustment. Mirroring affects the glyph
outlines before their local bounding rectangle is measured.

This glyph-margin rule applies to plain text only. A knocked-out text box, and
therefore a knocked-out table cell, uses its own shaped box and border geometry
as the surrounding boundary and subtracts the glyph outlines from it; it adds
no plain-text glyph margin. A barcode uses its separately documented barcode
margin and minimum-margin rule, not this text rule.

### Footprints and pads

A footprint starts with a quoted library identifier, normally in the `library:item` form. It has optional footprint-level `version`, `generator`, and `generator_version`; then members. From `20260616`, its placement is a `transform` list containing exactly `translate` (X Y), `rotate` (degrees), and `scale` (X Y) child lists. Child geometry is in the footprint coordinate system. `20260206` and earlier board output use `at` instead.

`attr` is a flat list of zero or more atoms: `smd`, `through_hole`, `board_only`, `exclude_from_pos_files`, `exclude_from_bom`, `exclude_from_sim`, `allow_missing_courtyard`, `dnp`, and `allow_soldermask_bridges`. A footprint `property` begins with quoted name and quoted value and then carries the same text members as a field: at minimum `at`, `layer`, `effects`, and `uuid`, with optional `hide` and `unlocked`. It is therefore not merely a name/value pair.

A footprint's direct `(clearance LENGTH)` is the historical pad-clearance
override. It is inherited by its pads unless a pad has its own `clearance`;
it does not set a clearance for footprint graphics, copper text, or any other
non-pad child. The precedence and interaction with net classes, zones,
custom rules, and the board minimum are defined in [Design Rules File Format
— Clearance resolution](Design%20Rules%20File%20Format.md#clearance-resolution).

A pad begins with a pad number, one type atom, and one shape atom. The number may be quoted or an unquoted numeric token. The type atoms are `thru_hole`, `smd`, `connect`, `np_thru_hole`, and from `20261031` also `non_component`. The shape atoms are `circle`, `rect`, `oval`, `trapezoid`, `roundrect`, and `custom`. Chamfered rectangles are encoded as `roundrect` plus `chamfer_ratio` and a `chamfer` list containing any of `top_left`, `top_right`, `bottom_left`, and `bottom_right`; `round-rect` and `chamfered-rect` are not format atoms.

Pad `at` is X, Y, and optional degrees; `size` is width then height.  X/Y use
the footprint-local frame, but the optional pad angle is the **absolute board
angle**, not an angle relative to its footprint.  Equivalently, it is the
pad's library-relative rotation plus the footprint's board rotation.  When the
angle is omitted, it is absolute zero, so it does not inherit a rotated
footprint's orientation.  This is the historical pad rule and has no
format-version gate; it is distinct from the legacy/current changes to
footprint text placement.

`drill` contains one diameter for a round hole, or begins with `oval` followed
by width and height for an oblong hole; it can also contain an `offset` X/Y
child list. Despite its historical placement in `drill`, that `offset` belongs
to the front copper shape, not to the hole: it never moves the drill centre.
Every padstack layer offset is likewise a vector in the pad's local axes.  It
is transformed with the footprint scale and then rotated with the pad's
effective board angle to position that layer's copper land.

Custom-pad primitive coordinates are also pad-local.  Their completed copper
geometry rotates with that same effective pad angle, then translates to the
corresponding copper-land position; it does not use a separate footprint-only
rotation.  The pad's `layers` list follows its layer names. Other standard
siblings are `net`, `pinfunction`, `pintype`, `property`, `roundrect_rratio`,
`solder_mask_margin`, `solder_paste_margin`, `clearance`, `zone_connect`,
`thermal_gap`, `thermal_bridge_width`, `thermal_bridge_angle`, `primitives`,
`padstack`, and `uuid`. `thermal_bridge_angle` is a decimal-degree pad or
padstack-layer override for the standard four-spoke thermal base angle; it
first appears in version `20211227`.

The standard serialized pad `(solder_mask_margin LENGTH)` is a local override
for both outer mask sides. It initializes the front and back padstack
solder-mask margins equally; it is not a separate front-only record. A reader
that exposes richer per-side padstack state must preserve that distinction in
memory, but a conventional pad writer has only this common member.

There is no separately serialized pad “principal layer”. KiCad maintains one
representative layer from the resolved `layers` set for operations that require
a single layer. If the current representative is absent from that set, it is
replaced by the first layer in KiCad's canonical numeric layer-ID sequence.
The choice considers the complete resolved set, including technical layers; it
is not filtered to copper first. These IDs, unlike the numeric values in a
board file's `layers` table, are the canonical ordering:

| Canonical ID | Layer |
| ---: | --- |
| 0–15 | `F.Cu`, `F.Mask`, `B.Cu`, `B.Mask`, `In1.Cu`, `F.SilkS`, `In2.Cu`, `B.SilkS`, `In3.Cu`, `F.Adhes`, `In4.Cu`, `B.Adhes`, `In5.Cu`, `F.Paste`, `In6.Cu`, `B.Paste` |
| 16–37 | Alternating `In7.Cu` through `In17.Cu` at the even IDs, with `Dwgs.User`, `Cmts.User`, `Eco1.User`, `Eco2.User`, `Edge.Cuts`, `Margin`, `B.CrtYd`, `F.CrtYd`, `B.Fab`, `F.Fab`, and `Rescue` at the odd IDs in that order |
| 38 onward | `In18.Cu` through `In30.Cu` remain at their even IDs; `User.1` through `User.45` occupy the odd IDs 39 through 127 in numeric order. |

Thus `F.Mask` precedes `B.Cu`, and a pad naming `F.Mask` and a disabled
`In1.Cu` has `F.Mask` as its representative layer. Readers must not infer a
separate field from the textual order of names in `(layers ...)`.

### Nets, tracks, and vias

A board net definition has integer code then a quoted net name. In current objects, a net reference is a `net` list containing the quoted net name only. For legacy tracks, vias, zones, and graphics, the valid reference is code-only: `(net CODE)`. For legacy pads, the valid reference is code followed by name: `(net CODE NAME)`. A reader must resolve a code-only reference through the board net table; it must not interpret the digits as a name. Do not write either legacy object form in a current file.

An outer-copper track, routed arc, or graphic can deliberately expose that
copper through solder mask. Its `layers` list then contains its one copper
layer and the matching side's mask layer, for example `(layers "F.Cu"
"F.Mask")`; an inner-layer copper item cannot name a mask layer. The optional
`(solder_mask_margin LENGTH)` is that item's local mask-expansion override.
For a graphic, the same layer-list form sets its mask-exposure state. A writer
must not invent this second layer merely because the item is on outer copper.
The normal one-layer spelling remains `(layer "F.Cu")` (or the appropriate
single layer) and does not open mask.

A via has a bare `blind`, `buried`, or `micro` atom when that is its type. Through vias have no type atom; `free` is an independent flag, not a via type. Its required practical members are `at` (X Y), `size` (diameter), `drill` (diameter), and `layers` (exactly two layer names, start then end), with optional `net`, `uuid`, copper-padstack, and protection members. A tolerant reader defaults an omitted `layers` pair to `F.Cu`/`B.Cu`; current output must write the pair. A via uses the same secondary-drill syntax as a pad: `(backdrill (size DIAMETER) (layers START-LAYER END-LAYER))`; it is a direct via child, normally after `drill` and before its primary `layers` record. `tertiary_drill` has the same layout for the tertiary operation. A via may also carry `(front_post_machining counterbore|countersink (size DIAMETER) [(depth LENGTH)] [(angle DEGREES)])` and the analogous `back_post_machining` record. Quoted layer names are the portable writer form.

Both post-machining records use the same [angle rules as footprint pads](Footprint%20File%20Format.md#post-machining-angles).
The value is in decimal degrees. For example, `(angle 82.5)` is an 82.5°
included countersink angle. This unit dates to the post-machining records'
introduction in board version `20251101`. The native reader applies the same
unit if it encounters the records under an older version stamp.

#### Via copper padstacks

The via `padstack` record introduced with complex padstacks at `20240929` is a
direct child of `via`.  It is **not** the general pad `padstack` grammar.  It
changes only the circular copper diameter on each copper layer; a via cannot
use it to select a shape, an offset, a rectangle delta, custom primitives,
mask or paste margins, thermal settings, clearance, or a zone-connection
override.  Each via copper land remains a circle.

The exact grammar is:

```text
(padstack (mode front_inner_back)
          [(layer "F.Cu" (size DIAMETER))]
          [(layer "Inner" (size DIAMETER))]
          [(layer "B.Cu" (size DIAMETER))])

(padstack (mode custom)
          (layer LAYER-NAME (size DIAMETER)) ...)
```

`normal` is not a `mode` spelling in this record: a normal via omits
`padstack`.  `size` has exactly one decimal-millimetre diameter, never a
width/height pair.  `front_inner_back` has three effective definitions.  The
top-level `(size D)` is the front-copper definition; the `Inner` record applies
to every inner copper layer in the via's span; and the `B.Cu` record is the
back-copper definition.  `custom` likewise uses the top-level `size` for
`F.Cu`; every other record supplies the diameter for the named layer.  A
reader accepts an explicit `F.Cu` record in either mode; it overrides the
top-level front value.  The current canonical writer represents that value
only with the top-level `size`, writes `Inner` and `B.Cu` in
`front_inner_back` mode, and emits a custom record for every enabled copper
layer other than `F.Cu`, including layers outside the via span.  A reader that
sees a missing custom-layer record uses the front definition as the fallback.

The canonical via-member order is: top-level `at`, `size`, `drill`, optional
backdrill/post-machining records, `layers`, layer-removal flags, `locked`,
`free`, `zone_layer_connections`, protection records, then `padstack`.
Order does not change meaning.  A strict typed reader must reject another
member within a via-padstack layer record rather than importing the broader
pad-layer grammar; lossless readers may retain unfamiliar material separately.

#### Via layer removal

The three flags control whether a via's circular land is flashed on copper
layers in its span; they do not change the drilled barrel or the stated layer
pair.  They were introduced with `remove_unused_layers` at `20200809`.

| Form | Meaning |
| --- | --- |
| absent | Keep a land on every copper layer in the via span. |
| `(remove_unused_layers yes)` with `(keep_end_layers no)` | Remove a non-connected land on every layer, including the start and end layers. |
| `(remove_unused_layers yes)` with `(keep_end_layers yes)` | Remove a non-connected land only on intermediate layers; always retain start and end lands. |
| `(start_end_only yes)` | Retain only the start and end lands, regardless of connectivity. |

`remove_unused_layers no`, `keep_end_layers no` on its own, and
`start_end_only no` do not request removal.  A canonical writer omits all of
them for the first state, writes the paired `remove_unused_layers` and
`keep_end_layers` records for either connectivity-dependent state, and writes
only `start_end_only yes` for the last state.

For either connectivity-dependent state, “connected” means a **same-net**
track, routed arc, via, or pad on that same copper layer whose effective
connection-test shapes have positive-area overlap. Touching only at a point or
along a boundary is not a connection. The unconnected net (including a missing
net assignment or the empty net name) participates as the ordinary shared
unconnected-net code: two touching unconnected items therefore count as
connected. Zones do not by themselves satisfy this test.

The test is per layer, not per item. A non-conditional layer contributes its
full land. A layer is conditional for `remove_unused_layers` on every layer,
and for `keep_end_layers` or `start_end_only` on every layer except the via's
drill start and end layers. A conditional via or plated-through-hole pad
instead contributes its unflashed primary drilled-hole shape, not its annular
land. Thus an intermediate layer of a `start_end_only` via contributes the
hole shape—not no shape—to this dependency test. This special hole shape is
only a connectivity-test representation; it does not mean that an annular land
is present on that layer. Consequently, conditional lands cannot justify one
another and resolving the result needs no iteration. SMD, connector, and
non-plated pads have no conditional-land behaviour; these flags do not remove
their copper.

A via with layer removal may carry `(zone_layer_connections LAYER-NAME...)`.
When present, this record explicitly disables zone connection on every copper
layer in the via span except those named in the list; each named copper layer
is explicitly flashed for a zone connection. It follows `locked` and `free`
when either is present, and precedes via-protection records in canonical output.
It does not override the `start_end_only` rule for intermediate layers, nor
does it make that layer non-conditional for a direct item-to-item connectivity
test. This decision depends on the containing board's connectivity, so a
standalone item geometry routine must either receive that connectivity context
or expose the conditional lands rather than silently treating them as absent.

Via protection overrides are also direct children. Their forms are `(tenting
[(front yes|no)] [(back yes|no)])`, `(covering [(front yes|no)] [(back yes|no)])`,
`(plugging [(front yes|no)] [(back yes|no)])`, `(filling yes|no)`, and
`(capping yes|no)`. Each present value overrides the corresponding board-level
default; an absent value inherits it. In files earlier than `20250228`, absent
covering, plugging, filling, and capping mean `no`, rather than inheritance.
The `backdrill` and `tertiary_drill` forms have no protection members: their
serialized operations have all eight drill-symbol protection flags clear.

#### Pad layer removal and conditional connectivity

`remove_unused_layers` and `keep_end_layers` have the same file spelling for a
plated-through-hole pad as for a via, but their pad meaning is more specific.
They apply only to copper layers named by the pad's own `layers` record: they
never create a land on another copper layer. With removal enabled,
`keep_end_layers yes` retains the pad's declared `F.Cu` and `B.Cu` lands;
every declared inner-layer land is retained only when connected. It does not
mean the outermost two layers in an arbitrary layer list. Backdrill and
tertiary-drill spans do not alter this choice. A pad with no declared front or
back land has no such land to retain.

The optional `(zone_layer_connections LAYER-NAME...)` has the same semantics
on a pad as on a via. Its presence disables zone connection on every copper
layer declared by the pad, except for layers named in the list, which are
explicitly flashed for a zone connection. A listed layer on which the pad has
no land cannot create one. Current output writes this record for a board
plated-through-hole pad only when connection-dependent removal is enabled;
standalone footprint-library output has no board zone context and omits it.

The shared connectivity rule is deliberately narrow. Only tracks, routed arcs,
vias, and pads are candidate connections; net-bearing copper graphics,
footprint graphics, and copper text are not. A pad's effective shape includes
its custom-pad anchor and primitives, so they do participate as part of that
pad. For a conditionally removable via or plated-through-hole pad, use the
primary drill hole as its non-flashed connection shape: a round drill is a
disc centred at the item position, and an oval drill is a round-ended slot of
the stated width and height, rotated with the pad. The hole is not displaced by
the historical drill `offset`. Backdrill, tertiary-drill, and post-machining
diameters are relevant to physical-clearance operations, but do not enlarge
this connectivity-test hole.

Layer membership and flashing are separate facts. A query such as “has a pad
on this layer” describes the padstack's declared layer membership and must not
be changed by connection-dependent removal. A separate effective-copper or
flashed-on-layer query is required when the caller needs to know whether the
land survives on that board.

### Zones and fills

A zone's authoritative boundary is one or more `polygon` records. The first
`polygon` is the outer contour. Every later `polygon` is a cutout inside that
contour; it neither creates a second disjoint pour nor adds copper back. Use
separate zones for disjoint copper areas. Its fill is derived from that
boundary, its net/keepout state, and the zone settings in this section;
`filled_polygon` records are disposable cached results. The
principal zone children are `net`, `layer` or `layers`, `uuid`, `hatch`,
`priority`, `connect_pads`, `min_thickness`, `fill`, and `polygon`.

A reader accepts a self-crossing zone contour. When geometry must be resolved,
KiCad uses the non-zero winding rule, so contour direction can affect which
lobes are filled; it is not an even-odd construction. Writers should avoid
creating self-crossing authoritative boundaries because they are difficult to
edit and because the first-contour/remaining-cutouts model is unambiguous only
for ordinary simple contours.

For byte-stable canonical output, write the ordinary zone header in this
order: `net`, `locked`, `layer`/`layers`, `uuid`, `name`, `hatch`, `priority`,
then `attr`, followed by `connect_pads`, `min_thickness`, rule-area or
placement records, `fill`, per-layer `property` records, boundary and cached
fill geometry, and custom properties.  `attr` therefore follows `priority`,
not `name`.  Omit any inapplicable optional member without disturbing the
relative order of those that remain.

All keywords and enum values below are unquoted atoms.  Numeric lengths are
millimetres, angles are degrees, and areas are square millimetres.  A quoted
enum is a string, not the enum value.  When a setting is absent, its effective
value is the project file's `board.design_settings.defaults.zones` value (or
the application's built-in new-zone default where that object is absent).
This is important: absence does **not** mean zero.  A reader must retain the
distinction between an inherited setting and an explicitly stored value when a
lossless round trip is required.

`hatch` is a display-style record, separate from hatch *filling*:

```
(hatch none|edge|full PITCH)
```

`none`, `edge`, and `full` select no outline hatching, an edge hatch, and a
full-zone hatch, respectively; `PITCH` is a non-negative length.  A zero pitch
is meaningful with `none` and is tolerated for the other styles (where it
suppresses the displayed hatch).  A current writer emits it before
`connect_pads`.

`connect_pads` is a zone child, not a child of `fill`:

```
(connect_pads [yes|no|thru_hole_only] (clearance LENGTH))
```

The omitted first atom means thermal connection, `yes` means solid connection,
`no` means no connection, and `thru_hole_only` means thermal connections only
for plated through-hole pads. A non-plated-hole pad is not a through-hole pad
for this choice and connects solidly. A via is likewise not a plated
through-hole pad for this choice and connects solidly. `clearance` is a
non-negative length. Missing `connect_pads`, its mode, or its clearance
inherits the corresponding zone
defaults (`pad_connection` and `min_clearance`).  A fully resolved canonical
writer emits `clearance`; a board-only or lossless writer that cannot resolve
the project default must preserve its absence rather than manufacture a
built-in value.  Thus an empty `(connect_pads)` is accepted and means thermal
connection with inherited clearance.  A lossless writer may retain that empty
form; a fully resolved canonical writer writes its `clearance` child.  There
is no numeric or quoted spelling of these modes.

`min_thickness` is likewise a direct zone child:

```
(min_thickness LENGTH)
```

It is the minimum permitted copper width for the zone and is a non-negative
length.  It has not moved into `fill`; a missing value inherits
`defaults.zones.min_thickness`.

#### Board boundary, clearance fallbacks, and minimum width

When the board has a valid closed Edge.Cuts outline, zone filling is clipped to
that board polygon.  It is not clipped to an inferred bounding box.  KiCad
forms the polygon from board and footprint graphical Edge.Cuts items, joining
open endpoints whose separation is at most 0.01 mm; it accepts lines, arcs,
circles, rectangles, polygons, and curves that can form a closed contour.
Contour nesting uses even-odd parity: a closed loop inside an enclosing loop
is a hole, a loop inside that hole is board material again, and so on. The
written direction of a valid nested loop does not change that result. Separate
non-overlapping outer loops are separate board regions. Every contour must
close, and contours must be non-self-intersecting and mutually
non-intersecting. If any Edge.Cuts contour is open, crossing, or otherwise
cannot form this valid hierarchy, the entire board outline is invalid and
filling proceeds without *any* board-boundary clipping; it does not use only
the closed subset.

Independently, graphical Edge.Cuts items are clearance obstacles. Their gap
is measured from centre geometry, ignoring the displayed stroke width, and is
the resolved `edge_clearance` constraint, whose project fallback is
`rules.min_copper_edge_clearance`. Edge.Cuts text, text boxes, images, zones,
and other non-shape items neither define the board region nor act as these
obstacles. The legacy value `-0.01 mm` for the project fallback selects the
board-wide half-of-widest-Edge.Cuts-stroke compatibility calculation. KiCad
also accepts a value strictly between `-0.01 mm` and zero. It is an ordinary
negative clearance, not another sentinel: unless a matching rule raises it,
it suppresses the Edge.Cuts knockout rather than being clamped to zero. A
value below `-0.01 mm` is invalid.

For a pad hole, the copper-to-hole gap is the larger applicable
`hole_clearance` and `physical_hole_clearance` result, together with any
applicable copper clearance for a plated land.  In the absence of a matching
rule, `rules.min_hole_clearance` supplies the former; it is 0.25 mm by
default. This applies to an other-net hole as well as a no-net hole. A slotted
pad drill is a hole for this purpose, not an Edge.Cuts board edge; its rounded
slot receives hole clearance. A same-net pad that is electrically connected to
the zone is different: its drill does not create a hole in the cached zone
fill. The later board drill
operation removes that copper. The same is normally true of a connected via,
although a matching `physical_hole_clearance` rule can explicitly require a
via-hole knockout. A same-net pad or via that is explicitly disconnected from
the zone uses the ordinary non-connection hole knockout.

There is deliberately no universal **zone-fill** fallback clearance for
arbitrary copper graphics. A graphic, copper text, dimension, or similar item
receives a fill knockout only from a matching `physical_clearance` or
`clearance` rule. This does not suppress board DRC: after filling, a
copper-layer item and a stored zone fill can still be checked using the
net-class clearance of its net-bearing participant.
For a track, routed arc, or via, a matching `physical_clearance` is applied
even when it has the zone's net: the pour is knocked back and a positive value
therefore deliberately breaks the direct same-net connection. For an
other-net copper item its result is combined with electrical `clearance` by
taking the larger value. For a same-net graphic, only its physical clearance
applies.

Pads differ: a same-net pad connected solidly or thermally is not knocked back
by `physical_clearance`. Physical clearance is considered for an other-net pad
and for a same-net pad forced to `zone_connect none`. In the latter case its
knockout uses the greater of the zone's local `connect_pads/clearance` value
and the resolved `physical_clearance`, with the hole rules still applied to
its drill. The built-in barcode visual-separation rule is 1 mm. Zone filling
uses two rotated rectangular bounding hulls—one for the generated barcode
symbol and one for its visible human-readable text—not the individual modules
and not the knockout margin. It can therefore exclude copper from empty space
between modules. This rule applies regardless of whether the zone has a net
and can be superseded by a matching rule. The replacement rule value expands
those same two rectangles; it does not revert to individual barcode modules or
another copper-only shape. Other such item kinds have no built-in
physical-clearance value.

A negative matching clearance does not make a zone grow through another net's
copper. After resolving the applicable electrical and physical clearances,
KiCad creates a knockout only when the resulting gap is non-negative. Thus a
negative value can suppress a knockout (or be superseded by a larger matching
clearance), but it does not shrink the obstacle and create intentional copper
overlap.

#### Zone-fill constraint bindings

For an `edge_clearance` evaluation, the pair is the filling zone and the
Edge.Cuts graphical shape. The shape reports the ordinary rule-item type
`Graphic`, with its layer `Edge.Cuts`; it has no special `EdgeCuts` type.
For `hole_clearance` and `physical_hole_clearance`, the pair is the zone and
the drilled pad or via. A `Hole_Size` condition consequently describes that
pad or via's drill, not a property of the zone. For a clearance to a graphic,
the pair is the zone and that graphic; where both `physical_clearance` and
`clearance` match, use the larger result.

For `zone_connection`, `thermal_relief_gap`, and `thermal_spoke_width`, the
semantic pair is the candidate pad or via and the zone. The evaluation is
layer-specific, so a condition involving layer membership is tested on each
copper layer independently. Pair-rule matching is orientation-independent:
the rule engine may test the condition with the two items exchanged, so a
rule author must not rely on a fixed textual A/B order to make a zone rule
apply.

Minimum thickness is a web filter, not an instruction to grow every boundary
by that amount. KiCad first deflates the clearance-processed fill by
`(min_thickness / 2) - 0.001 mm` using a square join at every corner. For a
corner, the square join is a straight cut perpendicular to the offset
direction's angle bisector, passing through the point one deflation distance
from the original vertex along that bisector. It is **not** the chord joining
the two independently offset edge ends. In particular, at an inward-pointing
corner the cut remains one deflation distance from the vertex along the
bisector; it does not lie closer to the vertex as an endpoint chord would.

KiCad discards a residual blob whose largest extent in its
board-axis-aligned bounding box is below `min_thickness`, then reinflates the
survivors by the same amount with round joins. The result is clipped back to
the permitted pre-filter region, so reinflation cannot restore copper inside
a clearance or keepout. Thus narrow necks and small residual blobs disappear;
outer convex corners that pass this filter return as rounded corners of
approximately the reinflation radius, not sharp original corners. Outlines
are not simply offset once. Thermal spokes are proposed after clearance knockouts
but before this final filter. Their endpoints are tested against a
minimum-width-filtered copy of the available fill, then all clearance holes
are subtracted again and the final filter runs. A retained spoke therefore
does not cut into another pad's thermal gap or another clearance hole, and it
has no immunity from later width pruning.

The native refill path performs these operations on its polygonal working
boundary. Curved zone edges and curved clearance boundaries are tessellated to
the board's geometric-error tolerance before the square deflation, so the
square construction applies to the resulting short edges and vertices,
including vertices around a round clearance hole. An implementation may use
an exact curved offset instead, provided that its resulting boundary and
topology remain within that same error tolerance; it need not reproduce every
intermediate tessellation vertex.

#### Zone precedence and same-net overlap

Zone priority is an unsigned integer. Higher priority takes the overlapping
area from lower priority. If two otherwise ordinary zones have the same
priority, the UUID provides the deterministic tie-break: the lexicographically
later UUID has higher priority. A teardrop area outranks an ordinary zone
regardless of their numeric priorities.

Same-net zones remain separate file objects; a writer must not coalesce their
records. Their effective copper nevertheless joins where their fills overlap.
The higher-priority same-net zone owns an overlap; the lower-priority zone
removes that region from its own cached fill, without clearance between the
two pours.  It is therefore incorrect to leave the overlap with the
lower-priority zone. A higher-priority different-net zone instead removes
lower-priority fill with the applicable clearance. Consequently a same-net
pour can remain around an object where a higher-priority different-net zone
has no actual filled copper.

Island connectivity is based on the final filled geometry, not the temporary
fill order or any old cached polygons. KiCad's zone-to-zone connectivity test
is a zero-clearance geometric collision test, so two same-net final fills that
abut along a shared edge or at a common point count as connected. This is
distinct from the connection-dependent pad/via layer-removal test, whose
purpose is deciding whether to flash a land rather than joining final copper
regions.

A teardrop area is identified outside `fill` by:

```
(attr (teardrop (type padvia|track_end)))
```

`padvia` identifies a pad/via teardrop and `track_end` a track-end teardrop.
This marker is why a writer omits the ordinary zone thermal-gap and
thermal-bridge-width children for such an area.  It was introduced in version
`20220609`.  `attr` is an extensible container: retain unknown children of
`attr` or its `teardrop` child as opaque material in a lossless reader.  A
canonical writer emits only the documented `teardrop/type` form.

A teardrop is not merely pre-drawn copper. After its generator has made the
teardrop outline, the normal zone-fill pipeline fills that outline. It
therefore participates in board clipping, different-net clearance, and the
minimum-width filter. It differs from an ordinary pour in these respects:

- It outranks ordinary zones, regardless of numeric priority.
- Its connection to an overlapping pad or via is always solid; thermal and
  no-connect settings do not apply to that connection.
- It receives no ordinary corner smoothing and no ordinary island-removal
  pass.
- A rule-area copper-pour keepout does not carve it. Other applicable
  different-net copper clearances still do.

For a custom design-rule condition used to select one of those clearances,
KiCad presents either kind of teardrop as `Type == 'Track'`, not `Zone`.
This is a rule-matching override only: the serialized object remains a zone,
and its generated copper is still handled by the zone and teardrop fill paths.
The same rule-condition interpretation is used while filling and while DRC
checks the finished copper. See [Design Rules File
Format](Design%20Rules%20File%20Format.md#item-properties) and [Design Rule
Checking](Design%20Rule%20Checking.md#teardrop-type-in-rule-conditions).

It affects no pad outside the area it overlaps; those pads follow their
ordinary zone-connection rules. A clean-room implementation must therefore
run the shared fill stages after generation, with these teardrop-specific
exceptions, rather than either treating the raw generator outline as finished
copper or applying every ordinary-zone policy unchanged.

#### `fill` layout

The fill record contains a bare `yes` atom when cached filling is enabled and
then zero or more child lists.  Canonical current output has no bare `no`:
absence of `yes` means the zone is not filled.  A compatibility reader may
accept legacy bare `no` and normalize it to that absent state.  The following
is the canonical current layout; square brackets mean optional material, not
literal syntax.

This flag records whether cached fill geometry was present when the file was
saved; it is not an instruction to exclude the zone from a full refill. The
absence of the entire `fill` record has the same fill settings as an empty
record: solid polygon mode and no corner smoothing. It does **not** inherit
`defaults.zones.fill_mode` or `defaults.zones.corner_smoothing` at read time;
those project values are new-zone creation defaults, not implicit per-zone
file values. A full refill processes every non-rule-area zone with an authoritative boundary,
including a zone lacking `fill yes`, and marks successfully regenerated cached
fill as enabled.

An incremental refill may instead name only selected zones. Zones outside that
selection retain their cached fills. Those retained fills still participate as
zone-clearance obstacles and in the connectivity graph while the selected
zones are refilled. Island classification is then recomputed for the selected
zones against this combined board state; it does not discard unselected cached
fills merely because they are old.

At zone level, `(locked no)` is accepted but a current writer omits it; it
emits `(locked yes)` only for a locked zone.  Similarly, a cached
`filled_polygon` may carry `(island yes|no)`, but canonical output emits the
`island` child only when its value is `yes`.

```
(fill [yes]
  [(mode hatch|thieving)]
  [(thermal_gap LENGTH)]
  [(thermal_bridge_width LENGTH)]
  [(smoothing chamfer|fillet) [(radius LENGTH)]]
  (island_removal_mode 0|1|2)
  [(island_area_min AREA)]
  [HATCH-SETTINGS | THIEVING-SETTINGS])
```

Omitting `mode` means solid polygon filling.  `(mode polygon)` is the
equivalent explicit spelling; a current writer omits it.  `(mode hatch)`
selects a grid-pattern fill.  `(mode thieving)` selects netless, single-layer
plating-balance copper and first appears in format version `20260513`; a strict
reader rejects it when the declared version is earlier.
`(mode segment)` is a legacy spelling for ordinary polygon fill and must be
normalized to polygon mode on current output.  Modes are never quoted and do
not have integer codes.

The ordinary-fill members are as follows, in the order a current writer emits
them.

| Child | Value and meaning | Presence and validation |
| --- | --- | --- |
| bare `yes` | Enables stored/cached fill. | Optional; absent is false. |
| `mode` | `polygon` (solid), `hatch` (grid), or `thieving` (plating-balance stamps). | Optional; missing is `polygon`.  `thieving` requires `20260513` or later. |
| `thermal_gap` | Non-negative length from a thermally connected pad to the surrounding copper. | Optional; inherits `thermal_relief_gap`.  Current output writes it for ordinary zones, but not teardrop areas. |
| `thermal_bridge_width` | Non-negative width of a thermal spoke. | Optional; inherits `thermal_relief_spoke_width`.  Current output writes it for ordinary zones, but not teardrop areas.  A zone has no per-zone spoke-count or spoke-angle member; see "Zone data held in an embedded file". |
| `smoothing` | `chamfer` replaces corners with straight cuts; `fillet` replaces corners with circular arcs. | Optional; its absence is no smoothing. It applies to ordinary copper fill, not a rule area. |
| `radius` | Non-negative chamfer distance or fillet radius. | Meaningful only with `smoothing`; missing or zero gives zero radius. |
| `island_removal_mode` | Integer: `0` always remove disconnected islands, `1` never remove them, `2` remove islands below `island_area_min`. | A fully resolved canonical writer writes it.  A lossless writer may preserve absence when it cannot establish the inherited value.  The only valid codes are 0, 1, and 2; they are historical integer codes, not quoted names. |
| `island_area_min` | Area threshold used by mode `2`. | Meaningful only with removal mode `2`; it is optional otherwise.  A non-negative area is portable.  Historical negative thresholds mean that every island is removed and should be preserved rather than silently clamped. |

`smoothing` has no `none` spelling in a current `fill`: omit the child for
none.  A reader may accept a legacy `(smoothing none)` and normalize it by
omission.  Settings that are not applicable to the selected fill mode should
not be emitted by a canonical writer.  A lossless reader may retain such
material, rather than discard it, so that an old or extension-bearing file can
be written back unchanged. KiCad tessellates circular fill portions, including
fillets, within the board geometric-error tolerance. This is an implementation
method, not a required representation: a clean-room implementation may retain
and operate on exact curves instead. It need only produce equivalent filled
geometry, and must apply the board tolerance if it later converts those curves
to polygons for a consumer that requires polygons.

Corner smoothing is geometric, not restricted to authored straight-line
joins. KiCad first converts curved outline portions—including circular and
elliptical arcs and Béziers—to its polygonal working geometry and then applies
the requested chamfer or fillet to eligible vertices of that contour, subject
to the requested radius and available adjacent length. A clean-room exact-curve
implementation may obtain the same result without that intermediate
tessellation.

The same smoothing operation applies to the first contour and every later
cutout contour. Therefore both an outer boundary corner and a cutout corner
are chamfered or filleted under the same local-radius rule.

At a polygonal corner, a chamfer's distance along either adjoining edge is the
smaller of the requested distance and one half of that edge's length. For a
fillet, let `θ` be the angle between the two rays from the corner towards its
neighbours. Its effective radius is the smaller of the requested radius and
`0.5 × L × sqrt(2 / (1 + cos θ) − 1)` for each adjoining edge length `L`.
Thus a short side reduces the local chamfer or fillet instead of imposing a
global half-of-shorter-side radius. Parallel or degenerate adjacent edges do
not produce a smoothing feature.

The fill pipeline first derives the zone boundary, applies ordinary corner
smoothing and overlap/clearance knockouts, then enforces `min_thickness`.
Island analysis is last. An island is one resulting filled-outline component
on one layer that has no conductive connection to its zone net in the board
connectivity graph. Contact with a same-net pad, via, track, routed arc,
eligible copper graphic, or another same-net zone fill makes a component
connected. A resolved thermal spoke is copper in that graph and therefore also
makes its component connected. Its threshold area is the area of that final
component, after smoothing, clearances, minimum-width processing, and
clipping—not the area of the stored `polygon` outline. A layer whose entire pour is initially
isolated is retained as an intentionally unconnected pour; the island-removal
setting does not erase that whole layer merely because it has no net
attachment. It is detected as fully isolated during fill analysis, but KiCad
does not mark its cached outlines as removable `island` records; this is how
an intentionally unconnected pour remains distinguishable from an isolated
fragment of an otherwise connected zone.

These connectivity tests are zero-clearance geometric contact tests. A
same-net pad, via, track, or routed arc that merely meets the fill at an edge
or point therefore counts as connected; overlapping area is not required.
The same is true of same-net fills, but there is no one-nanometre growth or
near-contact tolerance: their quantized final geometries must actually touch.

A zone whose net code is zero is not considered electrically the same net as a
zero-net pad, via, track, or graphic. Such objects do not make its fill
connected for island analysis and do not receive a same-net zone connection.

An item of the zone's net that has no flashed land on the layer—for example
because unused-layer removal selected that layer—is treated as not connected
on that layer. Its drill receives the ordinary hole knockout and it cannot
provide a same-net island connection there.

For a thermal connection, first subtract the effective land grown outward by
`thermal_gap`. This is an offset of the land's actual geometry, not a generic
rounded rectangle: ordinary pad shapes retain their shape-specific outline,
and a custom pad's merged copper outline is offset with rounded corners.
KiCad tessellates the circular portions to the board geometric-error tolerance;
an exact-curve implementation may instead preserve them analytically. The
offset and all subsequent spoke construction rotate with the pad; consequently
a rotated rectangular pad's thermal envelope and default spoke axes rotate
with it.

Every positive zone-clearance offset in this path uses round joins. Thus a
rectangular, trapezoidal, chamfered, or custom pad first contributes its own
nominal shape, then its clearance or thermal-gap boundary has circular corner
arcs of the offset radius. The same round-join rule applies when a
higher-priority zone's filled copper is grown to make a different-net zone
knockout. “Retain their shape-specific outline” identifies the shape being
offset; it does not request sharp offset corners.

For a custom pad, `(options (clearance convexhull) ...)` changes an ordinary
zone-clearance knockout: first grow the effective pad outline by the applicable
gap, then replace that grown shape with its convex hull. `outline` uses the
grown effective outline itself. This option does **not** change the
template-vector thermal construction below: that construction always uses the
effective copper outline itself, not its bounding box or convex hull.

For an ordinary pad thermal, KiCad constructs four square-ended spokes at base
directions `ANGLE`, `ANGLE + 90`, `ANGLE + 180`, and `ANGLE + 270` degrees.
Each begins inside the land and reaches the bounding envelope of the land
expanded by `thermal_gap` and half the effective zone web width, then is
clipped to the available surrounding fill. The default base angle is 45
degrees for a circular pad (including a circular custom-pad anchor), and 90
degrees for every other ordinary pad shape. A pad or padstack-layer
`(thermal_bridge_angle ANGLE)` overrides that base angle; it first appeared
in version `20211227`.

A custom pad selects an explicit thermal template with one or more proxy
vectors in its `primitives` group:

```
(gr_vector (start X1 Y1) (end X2 Y2))
```

This form was introduced in format version `20230913`. Its canonical grammar
is exactly the two listed point children, in that order. A vector is a proxy
annotation: it contributes no pad copper and is neither an ordinary graphic
nor a drawn vector. A compatibility reader may accept ordinary shape
decoration such as `width`, `stroke`, `layer`, or `locked` on the record, but
none of it changes the template; a canonical writer omits it. In particular,
a vector width never overrides the resolved thermal-bridge width.

Thermals are resolved separately for each copper layer. The vector list for
the effective padstack layer supplies that layer's template. Normal,
front/inner/back, and custom padstacks use their normal read-through rules:
when a layer has no independent property record, it sees the primitive list of
the property record from which that layer inherits. It therefore does not
combine an explicitly empty layer list with an unrelated top-level list. If
the effective list contains at least one `gr_vector`, it selects template
mode for that layer and suppresses the standard four-spoke generator. If it
contains none, the layer uses the standard generator. A malformed or
unusable vector does not re-enable the four standard spokes.

The vector endpoints are pad-local primitive coordinates. They receive the
same pad-local scale, pad rotation, and per-layer copper-land translation as
other custom primitives. `(thermal_bridge_angle ...)` has no effect once
template mode is selected.

For each vector, KiCad first asks which endpoint lies in the layer's actual
effective copper polygon (anchor plus non-proxy primitives). If `start` is
inside, it is the inner end. Otherwise, if `end` is inside, the direction is
reversed and `end` is the inner end. If neither is inside, that vector is
ignored. When both are inside, `start` is retained as the inner end; KiCad
does not select the endpoint nearer a centre. A zero-length vector, or any
vector that cannot cross both the actual pad outline and the thermal envelope,
produces no spoke.

All these tests use KiCad's one-nanometre integer coordinate grid. Endpoint
containment uses a zero-tolerance integer point-in-polygon parity test. It
does not grant an explicit “on the edge is inside” tolerance: an endpoint
exactly on an edge follows that parity calculation, so a portable template
must place its intended inner endpoint strictly inside the land rather than
relying on edge behaviour.

Let `E` be the board geometric tolerance, `rules.max_error` (default
0.005 mm). The template's effective land outline is constructed
conservatively outward by `E`. The thermal outline used for template trimming
is constructed from the raw custom-pad copper grown by `thermal_gap + 2E`.
Consequently its separation from the effective-land outline is
`thermal_gap + E`. The first `E` is deliberately included in the requested
thermal expansion; the second is the normal outward allowance used while
tessellating/offsetting that expansion. `E` also bounds the polygonal
approximation of its curved portions. It is not a separate file member or a
fixed constant.

The outer centre-line endpoint is the nearest intersection, measured forward
from the selected inner endpoint along the finite stored vector, with that
thermal outline. It is therefore the first exit for a vector beginning inside
the land; it is neither the last crossing nor the crossing nearest the stored
outer endpoint. A concave outline can have several crossings, but this
nearest-crossing rule applies. The stored vector must be long enough to cross
both the actual pad outline and that thermal outline. KiCad does not extend a
too-short vector to find an edge; it produces no spoke.

The construction is deliberately not a rectangular bar merely extended past a
single trim point. KiCad forms each long edge from a line initially extended
by half the resolved bridge width at **both** ends, then independently trims
each edge at its nearest thermal-outline intersection. The two final edge
tips can consequently be slanted or uneven against a curved or angled
boundary. Both edge trims are mandatory: if either lengthened edge has no
thermal-outline crossing, KiCad drops the entire spoke. It does not leave that
edge at the end of its lengthened line or level it with the central cut.
Separately, the central trimmed endpoint and each independently trimmed edge
tip are advanced in the vector direction by the zone `min_thickness`. The
central advanced point is the landing-test point; its distance is measured
from the central thermal intersection, not from an
edge's half-width extension. Derived coordinates are rounded to the nearest
nanometre before the strict available-fill test. Thus an endpoint at the gap
boundary is not itself relied on as a successful landing point.

The inner bar end is not trimmed against the pad outline. It remains the
square end formed half a bridge width behind the selected inner template
endpoint. It is normally covered by the pad's own copper; template validation
does not require a further inner-end clipping operation.

The “scale rebake” above is the runtime application of a placed footprint's
`(transform ... (scale SX SY))` scale, introduced at version `20260616`, to
the pad's stored library-frame primitive coordinates. Use the pad-frame
factors defined in [Footprint-transform metric rules](#footprint-transform-metric-rules);
it is performed when a primitive is read into a scaled placed footprint and
again if that footprint's scale changes. A standalone library footprint has
identity scale. This rebakes vector endpoints only: resolved `thermal_gap`,
resolved bridge width, and zone `min_thickness` are board-space distances and
are not scaled.

The same board-space-distance rule applies to standard four-spoke thermals in
a scaled footprint. First derive the effective land and its board-frame
bounding box using the pad's scale rule. Then grow that already-scaled box by
the unscaled resolved thermal gap and half the unscaled zone web width. The
bridge width and the final `min_thickness` landing extension likewise remain
unscaled board-space lengths.

A malformed `gr_vector`—one lacking either required point or otherwise
unparseable—is not a vector for semantic purposes. A strict reader rejects
it; a lenient lossless reader may retain it as raw material, but it must not
switch its layer into template mode. This is different from a successfully
parsed vector which subsequently has no usable crossing: the latter *does*
select template mode and merely yields no spoke.

A bare `locked` atom immediately after `gr_vector` is accepted and ignored.
The generic graphic children `(width ...)`, `(stroke ...)`, `(layer ...)` or
`(layers ...)`, `(locked ...)`, `(uuid ...)` or `(tstamp ...)`, `(fill ...)`,
and `(net ...)` are also accepted for compatibility but have no vector
semantics and are omitted by canonical output. Repeating a recognised
decoration is also accepted; it has no template effect, so a strict reader
must not reject the vector solely for that repetition. Unknown children are not
standard vector syntax; strict reading rejects them, while a lossless reader
may retain them as opaque decoration without giving them thermal meaning.
Other primitive kinds do not designate a thermal spoke. Spoke count is not a
zone-fill member.

A writer targeting a version earlier than `20230913` must refuse to write an
effective vector template. Dropping it or replacing it with the standard four
spokes changes the intended copper geometry and is not a valid automatic
downgrade.
For the standard construction, the spoke centre lines begin at the centre of
the effective land's bounding box (including its pad offset), not at the
drill centre. The rectangular spoke body extends on both sides of that
centreline within the land before it reaches out through the thermal gap.
The outer endpoint is retained only when it is strictly inside the
minimum-width-filtered available fill; a point on its boundary is not a
successful landing point. The test uses the endpoint as constructed on
KiCad's one-nanometre internal coordinate grid; it does not shift it inward by
an arbitrary sub-nanometre margin. Geometric calculations that produce an
off-grid endpoint are rounded to the nearest internal coordinate, not
truncated, before this test.

“Available fill” at this stage already excludes all thermal gaps, including
the gaps of other thermal pads, as well as ordinary item clearances, keepouts,
and relevant higher-priority-zone clearances. A spoke ending in another pad's
thermal gap consequently fails the test.

A pad is classified as thermal before its candidate spokes are pruned. That
classification prevents its drill from becoming a zone-fill knockout, even if
none of the candidate spokes survives. The final fill nevertheless has no
copper connection through that pad when all its spokes are pruned, so normal
island analysis treats the separated fill accordingly.

The resolved thermal settings have this precedence, independently for each
setting: a direct local override on the pad wins; otherwise a matching custom
rule constraint (`zone_connection`, `thermal_relief_gap`, or
`thermal_spoke_width`) wins; otherwise an inherited pad value may come from
its footprint; finally the zone's `connect_pads`, `thermal_gap`, or
`thermal_bridge_width` supplies the fallback. A direct pad spoke-width
override is nevertheless raised to at least the zone `min_thickness`.
The footprint-level fallback applies only where that setting is present. A via
has no pad-local or footprint-inherited connection setting. In a hatch zone,
resolve `zone_connection` for a same-net via on each layer; with no matching
rule, use the zone's `connect_pads` value. Thus the ordinary omitted-mode
default, thermal, makes a same-net via thermal in a hatch zone. `thermal` with
a positive resolved `thermal_relief_gap` makes a thermal knockout and spokes;
`none` uses the ordinary non-connection clearance; and `full` keeps the via
solidly connected to the hatch web, suppressing any hatch hole that would
enclose its copper disc. `thru_hole_only` resolves to `full` for a via,
not to thermal. A thermal via has the standard four spokes at board-frame
angles 0°, 90°, 180°, and 270°; it has no via-specific bridge-angle member.
The standard solid-zone spoke generator does not make thermal spokes for vias.
A teardrop area always treats a pad connection as solid, regardless of the
ordinary zone or pad connection setting.

For `(mode hatch)`, append these children after the island settings, in this
order:

```
(hatch_thickness LENGTH)
(hatch_gap LENGTH)
(hatch_orientation DEGREES)
[(hatch_smoothing_level INTEGER) (hatch_smoothing_value RATIO)]
(hatch_border_algorithm hatch_thickness|min_thickness)
(hatch_min_hole_area RATIO)
```

`hatch_thickness` is the non-negative bar width; `hatch_gap` is the
non-negative clear spacing; and `hatch_orientation` is the grid angle. It
uses the ordinary board-angle convention: a positive angle turns the hole grid
counter-clockwise as seen on screen. The hatch bars are never thinner than
`min_thickness + 0.001 mm`. The smoothing
level is a non-negative integer: zero means no hole smoothing; one chamfers
grid-hole corners; two makes filleted grid-hole corners; and any value above
two uses the same fillet geometry with a tighter curve approximation. Let
`S = round(hatch_gap * hatch_smoothing_value / 2)` to the nearest nanometre. If
`S <= 0.02 mm`, no smoothing is applied. If `0.02 mm < S < 0.04 mm`, a
requested level above one falls back to the level-one chamfer; at `S >= 0.04
mm` it uses the selected fillet form. The construction subsequently adds half
`min_thickness` to `S`, clamped to at most half `hatch_gap`.
`hatch_smoothing_value` is a dimensionless ratio controlling the smoothing
size relative to the gap.

`hatch_border_algorithm` is a persisted compatibility selector:
`hatch_thickness` and `min_thickness` are its two values. Current native hatch
refilling does not consult this selector. Instead, it creates the perimeter by
clipping each hatch hole to the clearance-processed fill after a square-join
deflation, and separately to the authoritative stored zone polygon after a
square-join deflation. For this second clip, the authoritative polygon is in
board coordinates (including a footprint zone's placement transform), before
corner smoothing and before clipping to Edge.Cuts. Its curved records are
tessellated first. The resulting solid web therefore follows both the zone
boundary and every prior clearance or keepout boundary; it is not a rounded
inset of only the zone outline. Preserve the selector but do not infer a
geometry difference from it. `hatch_min_hole_area` is, despite its name, a
dimensionless hole-size ratio below which holes are discarded: a clipped hole
is discarded when its area is less than
`hatch_min_hole_area * (hatch_gap + min_thickness)^2`. The two ratios
are normally in the interval 0 through 1, but the file grammar accepts any
finite real and must preserve an out-of-range value. A canonical writer omits
the smoothing level and value when the level is zero; a lossless writer may
retain an explicitly stored zero and its accompanying value, because that
spelling records an explicit local value rather than inheritance.  The other
hatch children are written for every hatch fill.  Hatch-grid settings were
introduced with the advanced hatch-zone settings in version `20200807`.

For a new board with no saved defaults, KiCad starts a hatch zone with a
1 mm bar, 1.5 mm gap, 0° orientation, smoothing level 0, smoothing value 0.1,
the `hatch_thickness` border algorithm, and a minimum-hole ratio of 0.15.
The project zone defaults may replace the first five values when creating a
new zone. An omitted `hatch_border_algorithm` or `hatch_min_hole_area` uses
the latter two built-in values.

For the native construction, the clearance-processed fill first undergoes its
ordinary minimum-width deflation of `min_thickness / 2 - 0.001 mm`. Hatch
construction operates on that already-deflated intermediate fill, not on the
pre-filter fill. Make the square hole, smooth its corners when requested,
rotate it, and apply its phase offset. Next intersect it with that intermediate
fill after an additional square-join deflation of
`max(hatch_thickness - min_thickness, 2 * max_error)`, and with the
authoritative stored zone polygon (before smoothing and Edge.Cuts clipping)
deflated by `min_thickness` using square joins. Tessellate curved outline
records before that second deflation. Only then compare its clipped area with
`hatch_min_hole_area * (hatch_gap + min_thickness)^2`. This is the required
order; a small clipped remnant is discarded only after both clips.

After subtracting hatch holes, the existing minimum-width pass reinflates the
surviving copper by the same `min_thickness / 2 - 0.001 mm` distance. There is
no second deflate/prune cycle after the hatch holes are subtracted. The earlier
web filter and the hatch-hole clipping establish the intended bar and
perimeter widths, but a narrow residual sliver at an interaction with a
clearance may remain.

Hatch-hole protection is deliberately limited. A candidate hole is discarded
when its *interior completely contains* a thermal connection ring, or a copper
disc for a solidly connected via. In other words, the ring or disc lies wholly
inside the area that the candidate hole would remove; this is not merely a
hole boundary surrounding the ring while leaving the ring copper intact. A
partially overlapping or merely touching hole is retained. The protected
solid-via disc uses the effective copper diameter for the layer currently
being filled: a per-layer via padstack land therefore supplies that layer's
radius, while a layer without an override uses the via's ordinary diameter.
It is clipped to the working smoothed zone outline, after its Edge.Cuts clip;
it is *not* clipped to the unsmoothed stored polygon used by the second
hatch-hole clip. It has no additional clearance growth. Solidly connected
pads and thermal spokes are not separately protected, so a hole may cut them.

For a thermal pad or via, the protected ring is an annulus lying immediately
outside the thermal gap. Its inner edge is the effective land outline offset
by the resolved `thermal_relief_gap`; its radial or normal width is the
resolved thermal spoke width. Thus, for a circular land of radius `R`, it
occupies radii `R + gap` through `R + gap + spoke_width`. For another land
shape, it is the region between the corresponding two offsets of that shape.
No protective ring is made when the resolved spoke width is below the zone
`min_thickness`.

Build this ring, then clip it to the working smoothed outline (including the
Edge.Cuts clip), before testing hatch-hole containment. The containment test
therefore uses the resulting clipped ring, not the unbounded annulus. It tests
that ring against the final candidate hole: after the hole has been smoothed,
rotated, phase-shifted, clipped by both deflated regions, and retained by its
minimum-area test. It does not test the original un-clipped grid square. The
same final candidate-hole geometry is used for the solid-via disc. A hole that
completely contains one such resulting ring or disc is discarded; one that
intersects or touches it is retained. The ring is only a hatch-hole protection
shape: it does not turn the entire pad or via land into a protected region.

In the native sequence, however, a well-formed thermal ring cannot satisfy
that containment condition. The ring is added to the working fill and is
deflated with it before the candidate hole is clipped to that fill; the
candidate therefore remains inset from the ring's inner, gap-side edge. The
thermal-ring branch consequently does not cause a candidate hole to be
discarded. Retain this behaviour rather than moving the test to the un-clipped
grid square or redefining the ring as its enclosed area. The separately
constructed solid-via disc is not a gap-side fill boundary and can still
cause a final candidate hole to be discarded.

Zero is syntactically valid for both hatch lengths. A zero `hatch_thickness`
still produces the effective minimum bar width
`min_thickness + 0.001 mm`. A zero `hatch_gap` is not a solid-fill shortcut:
the normal grid construction still runs, using its zero-gap dimensions.
Negative hatch lengths are invalid; a strict reader must reject them rather
than attempt a refill with a non-positive grid pitch.

For `(mode thieving)`, append exactly one `thieving` record after the island
settings:

```
(thieving
  (type dots|squares|hatch)
  (size LENGTH)
  (gap LENGTH)
  (width LENGTH)
  (stagger yes|no)
  (orientation DEGREES))
```

`dots` stamps circles of diameter `size`; `squares` stamps squares of side
`size`; and `hatch` makes cross-hatch lines.  `gap` is edge-to-edge stamp
spacing, or spacing between cross-hatch lines; `width` is the line width (it
is retained for every pattern, though only hatch uses it visibly); `stagger`
offsets alternating rows by half a stride; and `orientation` rotates the
pattern.  `size`, `gap`, and `width` must be positive lengths.  `stagger` is
an explicit `yes`/`no` Boolean, never a presence-only atom.  All six children
are required in canonical thieving output, occur in the displayed order, and
were introduced together in `20260513`.

A compatibility reader may accept an omitted `thieving` record or omitted
children and use the native new-zone defaults: `dots`, 0.5 mm `size`, 1 mm
`gap`, `width = max(min_thickness, 0.3 mm)`, `stagger no`, and 0° orientation.
Refilling uses those values; it does not retain the old cached fill merely
because this record is absent. A non-positive required active length gives no
thieving fill: `gap` is active for every pattern, `size` for dots and squares,
and `width` for hatch. Canonical output always supplies all six children.

Thieving is a non-electrical, netless, single-layer fill. It has no thermal
connections. A thieving zone and copper carrying a real net are a different-net
pair for clearance evaluation: apply the ordinary paired electrical and
physical-clearance rules, with the thieving zone presented as a netless zone
item. Its `connect_pads` clearance does not create an electrical connection or
replace that rule evaluation. Copper-pour keepouts and edge-clearance handling
likewise apply normally. Corner smoothing is applied to the zone outline in
the normal pre-pattern outline stage. Island removal does not run for thieving
zones: disconnected dot and square stamps are intended output, not removable
islands, and their cached `filled_polygon` records carry no `island yes`
marker. A canonical thieving zone names one
copper layer. A strict semantic reader reports one error on a multi-layer
thieving zone, identifying its complete layer set, and refuses canonical
output until it has one layer. A compatibility reader reports one warning and
reduces the set to the first copper layer in KiCad UI layer order, discarding
the others; it must not fill every listed layer. That order is `F.Cu`, then
`In1.Cu` through the enabled inner layers, then `B.Cu`. Apply ordinary layer
wildcard expansion before this check, so a wildcard or `F&B.Cu` likewise
reduces to `F.Cu`.

The `net` and `net_name` records are semantically inapplicable to a thieving
zone. A compatibility reader accepts them but normalizes the zone to the
unconnected net, retaining the original record only as lossless input
material; it must not let that record create an electrical connection during
refill. A strict semantic reader reports the contradictory net assignment, but
the native recovery result is still netless. A canonical writer omits both
records for thieving.

Zone-to-zone same-net classification compares net codes and is not restricted
to thieving zones. Thus a thieving zone, an ordinary netless zone, and another
thieving zone all compare as same-net (unconnected) to one another. Such a
pair does not receive a different-net clearance; the normal same-net priority
and outline-ownership rules decide any overlap instead. This differs from a
thieving zone beside a zone or copper item with a real net, which is a
different-net pair.

In custom-rule evaluation a thieving zone's net name is the empty string and
its net code is the unconnected code. Net-class resolution is the normal
net-name lookup using that empty name: explicit or pattern assignments that
match the empty string apply, including a broad pattern such as `*`. Only when
no assignment matches does it fall back to the board's Default net class. This
same rule applies to every netless copper connected item—an unconnected pad,
track, via, ordinary zone, or thieving zone—not just thieving. Consequently
`NetName` is empty, `Net` is `0`, and `NetClass`/`Net_Class` report the
result of that normal empty-name lookup. It is nevertheless a copper zone item
for item-type predicates.

The one-layer and netless invariants apply equally to a board zone, a
footprint zone in a board, and a zone in a standalone footprint file. Flipping
the footprint moves that one selected copper layer to its normal opposite-side
layer. The only wildcard layer forms accepted for zone-layer expansion are
`*.Cu` and `F&B.Cu`; `In*.Cu` is not a wildcard spelling.

The hatch grid uses the same effective per-layer `hatch_position` lookup as
thieving (the zone property overrides the board default), but its phase
calculation differs. Define the effective bar width as
`W = max(hatch_thickness, min_thickness + 0.001 mm)` and the pitch as
`P = W + hatch_gap`. The construction hole is a square of side
`H = hatch_gap + min_thickness`. With zero orientation and an effective
`hatch_position` of `(0,0)`, its minimum-`X`, minimum-`Y` corner lies at each
board point `(iP,jP)` for integers `i` and `j`. In particular, the construction
hole at the origin has edges `X = 0`, `X = H`, `Y = 0`, and `Y = H`.

This construction corner—not the centre of a bar or the finally rendered
opening—is the grid phase anchor. The minimum-width pass subsequently expands
the surrounding copper into every construction hole. For an ordinary
unclipped hole, its visible edges are inset by approximately
`min_thickness / 2 - 0.001 mm` from those construction edges. For example,
with a 1 mm bar, 1.5 mm gap, and 0.25 mm minimum thickness, `P` is 2.5 mm,
`H` is 1.75 mm, and the rendered hole begins approximately 0.124 mm after
each 2.5 mm grid coordinate. This accounts for an observed approximately
0.13 mm edge offset without any stored phase adjustment. Other fill clipping
can further alter an individual visible hole.

KiCad lays out that unrotated periodic construction-hole grid in board
coordinates, rotates every hole about the board origin by
`hatch_orientation`, then adds `hatch_position` in the board frame. Each
offset coordinate is reduced by the pitch before that final translation; the
offset is not counter-rotated. Thus `hatch_position` changes global phase; it
is not an outline-local point and it does not move when the zone or its
footprint moves or rotates. The zone outline and its bounding box determine
only which grid cells need be generated; they do not set phase. Neither the
editor grid, auxiliary origin, nor a project-file setting participates. Unlike
thieving, the hatch offset is not counter-rotated before that final
translation.

For dots and squares, let `S = size + gap`. The grid point is the centre of
the stamp, not a corner. In the unrotated pattern frame, zero phase places
centres at `(iS,jS)` for integers `i` and `j`. The final pattern is rotated by
the positive `orientation` about the board origin. For example, at zero phase,
the local point `(2,0)` with orientation 45° lands at
`(sqrt(2), -sqrt(2))` mm in board coordinates. Internally KiCad
counter-rotates the available region and the phase offset before laying out
the axis-aligned grid, then rotates the stamps forward; the resulting
board-frame effect is exactly that positive rotation followed by the ordinary
board-frame phase translation.

The effective per-layer `hatch_position` is that translation. It is not
reduced modulo `S`: adding a whole stride changes only which candidate cells
are enumerated, not the repeated result. Board defaults provide the offset
unless the zone supplies a per-layer override. With `stagger yes`, the first
generated row has no displacement and the second, fourth, and every other
even-numbered generated row is displaced by `+S/2` along the pattern frame's
positive X axis before rotation. The parity is consequently relative to the
first row generated for that fill region, not to an absolute board-origin row.
That first row is the smallest pattern-frame Y row (the visually topmost row,
because board Y increases down). It is selected from the bounding box of the
rotated, already minimum-width-deflated fill *before* the additional
stamp-containment inset is applied. That pre-inset, clearance-processed fill
box—not the original zone-outline box or the later shrunken containment
region—therefore determines the stagger parity.

Dots and squares are placed only after normal clearance processing and the
ordinary minimum-width deflation. Before testing a candidate centre, the
available region is additionally inset by the stamp's half extent plus one
internal coordinate unit (1 nm), using chamfered joins. A tangent stamp is
therefore rejected. This is a centre test, not a Boolean test of the full
square: it uses one half of the square's construction side. A square can
therefore be clipped by the later final-outline trim near a diagonal boundary;
the filler does not reject it merely because a corner would extend past that
boundary. There is no separate stamp-to-stamp clearance or minimum-area
filter; `gap` controls their nominal separation, subject to those containment
and minimum-width steps.

The construction diameter of a dot is
`max(size - min_thickness, 2 nm)` and the construction side of a square is
`max(size - min_thickness, 1 nm)`. After stamps are made, the ordinary
minimum-width reinflation grows them by `min_thickness / 2 - 0.001 mm`, then
the result is clipped to the normal smoothed and board-clipped maximum zone
extent and all clearance holes are subtracted. Thus a requested stamp below
`min_thickness` is not simply emitted unchanged: it survives, when it fits,
as an approximately minimum-thickness feature. The default thieving `width`
uses this same effective zone `min_thickness`—the zone value after ordinary
project/default resolution—not an independent board constant.
That reinflation uses round joins. Thus, in particular, a square stamp's
construction corners are rounded by approximately the reinflation distance
before the final trim.

For thieving `hatch`, `size` and `stagger` have no geometric effect. Let
`S = width + gap`. In the pattern frame, square construction voids have
centres at `(iS + S/2, jS + S/2)` after the phase translation; equivalently,
the remaining horizontal and vertical copper bars are centred on multiples of
`S`. The void construction side is `gap + min_thickness`, so the ordinary
reinflation leaves the requested gap. All voids are clipped to an interior
region made by deflating the already minimum-width-deflated fill by `width`.
That deflation uses chamfered joins. The later ordinary reinflation and final
outline trim still apply: the trim is to the normal smoothed, board-clipped
maximum zone extent, not to the raw stored outline deflated by
`min_thickness`. The visible border is therefore not specified as a single
independent round, square, or mitred stroke. The ordinary hatched-zone
`hatch_smoothing_level`, `hatch_smoothing_value`, and
`hatch_min_hole_area` settings do not affect thieving voids. Clipped void
remnants have no hatch-hole-area threshold and are retained. There is no
extra, independently stored thieving-clearance value: ordinary clearance
processing defines the available region before the pattern is applied.

Thieving participates in ordinary zone priority ordering; it is not forced to
run after electrical zones. On the normal iterative refill path, a lower
priority different-net zone clears around the higher-priority thieving zone's
finished fill geometry, grown by the larger applicable electrical or physical
clearance. In the compatibility non-iterative path, the initial clearance is
instead based on the higher zone's full outline; a later iterative refill
replaces that approximation with the finished geometry.

Flipping a zone mirrors its boundary and cached fill geometry and moves its
per-layer properties to the corresponding opposite layers.  It does **not**
mirror `hatch_orientation`, `thieving.orientation`, or a `hatch_position`
coordinate; those stored values are unchanged.  The same is true when moving
or rotating a zone, or moving or rotating its parent footprint.

#### Zone, polygon, via and track data held in an embedded file

*A convention of this library, not of KiCad.* A zone here may have Bézier
curves in its outline, and two settings, that the format has no place for; and a
`gr_poly` may have such curves too. A board's file holds them in a file embedded in the board (see "Embedded
resources"), named `qicad_metadata.json` and of type `other`. KiCad keeps it
when it saves the board, though it replaces the board's properties with its
project's text variables where it has a project. It holds:

```
{
  "zone_curves": {
    "ZONE-UUID": [
      {
        "side_index": 1,
        "point_0_x": 0.0, "point_0_y": 10.0,
        "point_1_x": 3.3, "point_1_y": 14.1,
        "point_2_x": 7.0, "point_2_y": 6.0,
        "point_3_x": 10.0, "point_3_y": 10.0
      }
    ]
  },
  "zone_settings": {
    "ZONE-UUID": {
      "thermal_spoke_count": 3,
      "further_hatch_gaps": [2.0, 0.75]
    }
  },
  "polygon_curves": {
    "GR-POLY-UUID": [ ... ]
  },
  "via_arrays": {
    "GROUP-UUID": {
      "pattern": "rectangular",
      "first": [10.5, 20.5], "offset": [1.2, 1.2], "rotation": 0.0,
      "type": "through", "size": 0.6, "drill": 0.3,
      "layers": ["F.Cu", "B.Cu"], "net": "GND",
      "outline": [ [ {"line": [10.0, 20.0, 15.0, 20.0]}, ... ] ],
      "vias": { "VIA-UUID": [10.5, 20.5] }
    }
  },
  "traces": [
    ["SEGMENT-UUID", "ARC-UUID", "SEGMENT-UUID"]
  ],
  "trace_groups": {
    "GROUP-UUID": {
      "within": 0.5, "least_separation": 0.8, "most_separation": 1.5,
      "meanders": { "furthest": 4.0, "longest": 5.0, "shortest": 0.0, "sides": "both", "style": "square_round", "mode": "interleaved" }
    }
  },
  "trace_lengths": {
    "SEGMENT-UUID": { "length": 50.0, "within": 0.1 }
  }
}
```

Each member is there only when a zone or polygon has something for it. What is of
one with no UUID, or in a footprint, is not written. `polygon_curves` holds the
curves of each `gr_poly` just as `zone_curves` does those of a zone with one
`polygon` record.

`via_arrays` holds what lays out the vias of an array. To KiCad an array is a
`group` whose members are its vias, each an ordinary `via` record. `pattern` is
`rectangular` or `hexagonal`, starting from the point `first`, with its vias
`offset` apart: in x and y; or in x alone, the same between all neighbours.
`rotation` turns the pattern about `first`, in degrees. `type`, `size`, `drill`, `layers` and `net`
are those of every via. `outline` is a list of closed loops of edges, each
`{"line": [x0, y0, x1, y1]}`, `{"arc": [centre x, centre y, radius, start,
sweep]}`, its angles in degrees, or `{"bezier": [...]}`, the four points' x and
y. The vias are the places of the pattern within the outline, less those where
one would break the board's rules, and `vias` says where each was as the file
was written. When they are read all moved alike, the array moves with them, and
takes any other setting they have all been given; when their number, settings or
places otherwise differ, the group is left as an ordinary one.

`traces` lists the traces of more than one track: the `segment` and `arc` records
that are edited as one polyline, by UUID, in the order they run on from each
other, whichever way round each is written. The records themselves are as KiCad
has them, and a track in no list is one by itself. A list applies only if every
track in it is there, in no earlier list, on the one layer and net, and each has
an end within 0.01 mm of the last one's; otherwise it is dropped, and which
tracks make a trace is for the reader to find (`board::stitchTraces()`).

`trace_groups` holds how the traces of groups are matched. To KiCad such a group
is a `group` whose members are the `segment` and `arc` records of traces, all of
each, and other such groups. A bus is one. `within` is how much longer than the
shortest of all the traces in it, those of the groups in it too, the longest can
be, in millimetres; without it, they are as long as they are. Those of a group in
it can have a smaller `within` of their own. `least_separation` and
`most_separation` are how far apart, from edge to edge, those next to each other
in it can be where they run side by side, but for their meanders and where they
go apart at the ends; two in the same group in it are as that says. A group whose
members are only tracks, vias and such groups is one of traces without being
here, with none of these said. A trace is in the group that the first of its
tracks to be in any is in, and one with fewer than two traces or groups in it is
not one of traces.

`trace_lengths` holds how long traces are to be by themselves, by the UUID of any
one of the trace's tracks: `length`, give or take `within`.

`meanders`, of either, is what the meanders that make traces longer are to be
like. They go no more than `furthest` from the line of the trace,
and each no more than `longest` along it, in millimetres. Each goes no less than
`shortest` along it, and nor does the trace itself between one and the next unless
it crosses straight over; nought is as short as its width has them. They go to
its `left` or `right`, to `either`, the same all along a trace, or to `both`; and
turn by 45°, `slanted`, or 90°, `square`, on arcs if `_round`. `mode` is where
along the trace they go: `at_error`, near where each trace gets shorter than the
longest; `from_start` or `from_end` of the group, as its first trace's tracks go
in order; `centred` on the middle of each trace; or `interleaved`, those of
traces next to each other in turn. What is missing or can't be is as above. The
meanders themselves are ordinary tracks. Those that a group gives a group in it
go along all of its traces together, side by side, where there is room.

Files written before buses were groups have `buses` instead, a list of them each
as a list of the UUID of a track of each trace, and `bus_meanders`, the
`meanders` of each by the first UUID in its list. They are read as groups, and
not written.

`thermal_spoke_count` is how many spokes a thermal relief of the zone has,
evenly round it from the pad's spoke angle: a positive integer, four when
absent. It does not apply to a custom pad whose `gr_vector`s place its spokes.
`further_hatch_gaps` lists the gaps, in millimetres, that follow `hatch_gap` in
turn between a hatched fill's lines, in both directions, before `hatch_gap`
comes again; `hatch_gap` alone is used when it is absent. One that cannot be
what it should is taken as absent. Other programs see the zone's stored fill as
it was made, but would fill it again with four spokes and `hatch_gap` alone.

An outline's `pts` hold only points and arcs, so a cubic Bézier in one is
written there as lines through points on it, and itself in `zone_curves`.
Points 0 to 3 are the curve's start, first control point, second control point
and end, in millimetres, in the frame of the zone's `pts`. `side_index` is the
side of the outline, as written, that is the first of the curve's lines. Sides
are counted from 0 through the zone's `polygon` records in turn: each line and
each arc is one, and so is the one that closes a polygon, whether or not a last
point repeats its first.

A curve of *n* lines has its vertices at the parameters 1/*n*, 2/*n*, and so on,
each rounded to the nanometre, and *n* is at least two. A reader looks for an
*n* for which every vertex from the start to the end is within 2 nm of its
place. If there is one, the curve replaces the lines. If not, the outline has
been edited since: the curve is dropped and the lines are the outline. Curves
are checked one by one, and one that lacks a member is dropped too.

`zone_curves`, `zone_settings` and `polygon_curves` are taken out of the file once read, and the
file is then no embedded file of the board unless it holds other members, which
are kept. The Zstandard frame this library writes holds the text in
raw blocks, uncompressed, so that the same data always make the same file.
The text ends with spaces that make it a multiple of 16 bytes long. The current
checksum and the one with the tail-alignment error are then the same: KiCad
10.0.5 accepts only the latter, and drops a file whose checksum it does not
accept.

#### Per-layer settings and legacy zone material

A multilayer zone can carry a per-layer hatch-origin adjustment.  It is a
direct `zone` child, after `fill` and before the outline/cache data:

```
(property (layer "LAYER") (hatch_position (xy X Y)))
```

Both child lists are required.  `X` and `Y` are millimetres in the board frame:
they specify a global phase offset, not a point in the zone outline's local
frame.  This remains true for a zone inside a footprint; legacy footprint
outline conversion therefore does not inverse-transform `hatch_position`.
This adjustment was introduced in `20250302`; it is the only per-layer fill
setting.  Do not confuse this `property` record with a board or footprint
name/value property.

A canonical zone has at most one such record for a layer.  Compatibility
reading accepts records for layers outside the zone layer set and duplicate
records for a layer; KiCad's semantic map retains the first duplicate.  A
lossless reader should preserve later duplicates as extra material, while a
canonical writer emits no more than one record per layer.  Extra material is
opaque: a geometric operation such as a zone flip transforms only the typed
property record.  It does not alter a duplicate record retained verbatim in
extra, including its layer name or `hatch_position` coordinates.

Older zones may contain `(filled_areas_thickness yes|no)` directly on the
zone.  It is compatibility metadata for the historical cached-fill algorithm,
not a current fill control; preserve it when preserving old material and omit
it from current canonical output.  The obsolete `arc_segments` integer may
occur inside `fill`; it is ignored by current geometry and is likewise omitted
on current output.  Very old cached results may be represented by a direct
`fill_segments` record containing one or more `(pts (xy X Y) (xy X Y))`
segments.  It is cached, non-authoritative fill data: retain it losslessly or
rebuild ordinary cached filled polygons from the authoritative boundary, but
never treat it as an additional boundary polygon.  A writer that always emits
the current format may drop `filled_areas_thickness` and `arc_segments`, and
must rebuild or drop `fill_segments`; it must not emit `fill_segments` as
current canonical material.

A reader must retain an unknown list or atom in `fill`, `thieving`, a
zone-layer `property`, `placement`, `link`, `attr`, or `teardrop` as opaque
extension data in a lossless representation.  A strict semantic writer must
not invent a meaning for it; it either retains it
in a lossless rewrite or rejects canonical output.  The same rule applies to
known settings used outside their applicable mode.  Reject malformed arity,
non-finite numbers, unknown enum atoms, and negative lengths where this
section requires a non-negative or positive value.  Readers may recognize
hatch settings and `hatch_position` before their introduction dates for
compatibility; a writer targeting an earlier version must omit or refuse them.

A keepout is a rule-area zone with a `keepout` list containing `tracks`,
`vias`, `copperpour`, `pads`, and/or `footprints`; each carries the unquoted
atom `allowed` or `not_allowed`.  Rule-area and placement-zone records are not
fill tuning: they may have a `fill` record for compatibility, but a renderer
must not interpret ordinary copper-fill controls as making a rule area
electrically filled.

A rule area that disallows copper pours is subtracted at its exact outline:
it has no implicit clearance or outline-stroke expansion. A clearance rule
does not turn that keepout boundary into a clearance boundary.

The companion `placement` record makes the zone a placement rule area and has
this current layout:

```
(placement
  (enabled yes|no)
  [(sheetname STRING) | (component_class STRING) | (group STRING)]
  [(link UUID
     (placement yes|no)
     (routing yes|no)
     (connected_routing yes|no)
     (other_items yes|no)
     (group_items yes|no)
     (locked_items yes|no)
     [(anchor UUID)])])
```

`enabled` controls the rule area.  The optional selector names a schematic
sheet, component class, or placement group.  `link` identifies a linked
placement area and specifies which classes of objects are repeated; `anchor`
is optional.  A compatibility reader accepts a missing `enabled` as `no`.
Within `link`, omitted flags default to: `placement yes`, `routing yes`,
`connected_routing no`, `other_items yes`, `group_items no`, and
`locked_items yes`.  A current canonical writer emits `enabled` and, when a
`link` is present, all six flags in the displayed order.  A zone may have both
`keepout` and `placement`; it is one rule area, and canonical output writes
`keepout` before `placement`.  Placement-rule areas were revised in
`20241009`; `group` selection dates from `20250401`; and `link`,
`connected_routing`, `other_items`, `group_items`, and `locked_items` date
from `20261018`.  Readers may accept recognized earlier spellings, but a
writer targeting an earlier version must omit or refuse the unavailable data.

`custom_property` is a typed zone child from version `20260831`:

```
(custom_property "NAME" "VALUE")
```

Both values are strings; current writers quote them and place all custom
properties after geometry and cached-fill records.  Property names are unique
case-insensitively.  On a duplicate, the last value is the semantic value, but
the first record's spelling of the name is retained; canonical output emits
that spelling once with the last value.  ASCII `A` through `Z` fold to `a`
through `z`.  The format does not define a portable non-ASCII case-folding
table, so a clean-room reader must not reject or merge non-ASCII-only spelling
differences on the basis of an assumed Unicode or locale-specific equivalence.
A reader may accept the form at an earlier declared version for compatibility,
but a writer targeting a version before `20260831` must retain it losslessly or
refuse output.  They are not opaque unknown material in a current-format zone.

Each `polygon` contains one `pts` list of outline-point records.  Each cached
`filled_polygon` contains the same `pts` grammar and may first identify its
`layer` and `island` flag.  An outline point is either `(xy X Y)` or
`(arc (start X Y) (mid X Y) (end X Y))`; therefore readers must accept arc
records in cached fills as well as in authoritative boundaries.  Filled
polygons are cached fill results, not the authoritative boundary; they may be
omitted when the zone must be refilled.

### Groups

A group starts with its quoted name as a positional argument; legacy bare `locked` may follow immediately. Its members are `uuid`, optional `locked`, optional `lib_id`, zero or more custom properties, and `members`. The `members` list contains bare UUID strings, not nested member lists. A bare `locked` in any other position is not an extension: a strict reader rejects the group. A lossless reader may retain the entire malformed group as opaque material, but must not silently treat that stray atom as an unknown child or as a lock.

## Top-level contents

The table lists the top-level list kinds written by the current format.  Order
is not semantically significant, although a normal writer places descriptive
data before objects, then objects, then relationship data.

| Kind | Meaning |
| --- | --- |
| `general` | Board-wide physical properties. |
| `paper` | Drawing-sheet size and orientation.  `page` is the legacy name. |
| `title_block` | Title, date, revision, company, and numbered comments. |
| `layers` | Enabled board layers and user-visible layer names. |
| `setup` | Fabrication defaults, stackup, plotting, and manufacturing settings. |
| `property` | Board property name/value pair. |
| `variants` | PCB variant definitions and their overrides. |
| `net` | Numbered net definition. |
| `net_chains` | Optional named net-chain grouping and terminal-pad links. |
| `footprint` | A placed footprint and all of its local content.  `module` is legacy. |
| `gr_*` | A board-level line, rectangle, circle, arc, polygon, curve, ellipse, text, or text box. |
| `image`, `barcode`, `table`, `drill_chart`, `drill_map` | Reference image, encoded mark, ordinary table, generated drill table, and generated drill-symbol map, respectively. |
| `segment`, `arc`, `via` | Routed copper. |
| `zone` | Copper, keepout, or rule-area zone. |
| `target`, `point`, `grid_item` | Board construction objects. |
| `group` | Named collection of object UUIDs. |
| `generated` | Generator identity, settings, and the generated object UUIDs. |
| `constraint` | Geometric placement constraint. |
| `embedded_fonts`, `embedded_files` | Embedded-font flag and binary resources. |

DRC markers, ratsnest lines, selection state, render caches other than the
format-declared text cache, and other editor diagnostics are runtime state, not
persisted board item types.  They are deliberately absent from this grammar.
Footprint reference/value fields are serialized as footprint `property`
records, not as independent top-level board items.

## Header and descriptive forms

`general` currently holds `thickness`, the finished board thickness, and
`legacy_teardrops`, a compatibility boolean.  Other old members may occur and
should be retained.

`paper` has a standard paper-name string or `User`, followed by width and
height in millimetres for a user sheet.  The optional `portrait` symbol changes
orientation.  `title_block` contains string-valued `title`, `date`, `rev`, and
`company` forms, plus `comment` forms with an index from 1 through 9 and a
string value.

A board `property` has two strings: its name and value.  Treat names as opaque
UTF-8 keys.  `property` values are frequently used as text variables by other
objects.

## Layers

`layers` is a sequence of layer definitions.  Each definition supplies a
numeric layer ID, canonical layer name, and type.  The optional final string is
the user-facing name.  A legacy `hide` suffix marks a hidden layer.

Copper layers use canonical names `F.Cu`, `In1.Cu` through `In30.Cu`, and
`B.Cu`; their type is `signal`.  Standard non-copper names include `F.Adhes`,
`B.Adhes`, `F.Paste`, `B.Paste`, `F.SilkS`, `B.SilkS`, `F.Mask`, `B.Mask`,
`Dwgs.User`, `Cmts.User`, `Eco1.User`, `Eco2.User`, `Edge.Cuts`, `Margin`,
`F.CrtYd`, `B.CrtYd`, `F.Fab`, `B.Fab`, and `User.1` through `User.45`.
Their usual type is `user`.  Implementations should use the canonical name,
not the numeric ID or display name, as the stable layer identity.  They should
preserve private and future layer definitions they do not recognize.

An item that occupies one layer uses `layer` followed by that layer name.  An
item with several layers uses `layers` followed by a list of names.  `*.Cu`
and `*.Mask` are wildcards used chiefly by pads; they mean all enabled copper
or mask layers respectively.

## Setup and stackup

The board stores its own fabrication settings in `setup`. For the separate
project rules, item defaults and per-user visibility settings, see
[Where board and schematic settings are stored](Project%20File%20Format.md#where-board-and-schematic-settings-are-stored).

`setup` groups board fabrication preferences.  Important direct members are
`pad_to_mask_clearance`, `solder_mask_min_width`,
`solder_mask_to_copper_clearance`, `allow_soldermask_bridges_in_footprints`,
`tenting`, `covering`, `plugging`, `capping`, `filling`,
`drill_symbol_profile`, and `pcbplotparams`. `pad_to_mask_clearance` is the
default expansion of a generated mask opening. `solder_mask_min_width` is the
minimum remaining web used by solder-mask DRC and by mask healing; when absent
from a board it is zero, not the application default. `solder_mask_to_copper_clearance`
is the aperture-to-outer-copper distance used by the solder-mask bridge check.
`tenting`, `covering`, and `plugging` have `front` and `back` booleans. The
plot parameter group is output-dialog state; preserve it even if not
implemented. See [Gerber Export](Gerber%20Export.md) for the Gerber
plot settings, output choices and their effects on the exported geometry.
See [Drill Export](Drill%20Export.md) for Excellon and Gerber drill
options, drill operation selection and companion maps and reports.
See [STEP Export](STEP%20Export.md) for mechanical assembly export,
including origins, stackup and model selection.

`setup` may also contain a board-wide per-copper-layer hatch phase map:

    (zone_defaults
      (property (layer "LAYER") (hatch_position (xy X Y)))
      ...)

This supplies the effective `hatch_position` where the corresponding zone has
no local per-layer property. `X` and `Y` are millimetres in the board frame.
Absent board and local properties mean `(0, 0)`. The map is independent of
the project file's new-zone defaults and must be retained by a board reader
that refills hatch zones.

`drill_symbol_profile` supplies the symbols used by every drill map and drill
chart; a map does not store its own marker shape.  Its current form is
`(drill_symbol_profile [(name STRING)] (group_by KEY...) (default_marks
POLICY) (size LENGTH) (width LENGTH) (freeze_assignments yes|no)
[(tolerance ...)] (assignment (key STRING) (mark shape INDEX|letter STRING|size_text)
[(descr STRING)])...)`.  `KEY` is one of `size`, `slot`, `plating`, `span`,
`operation`, `hole_function`, `protection`, or `post_machining`; `POLICY` is
`shapes`, `letters`, `shapes_then_letters`, or `size_text`.  The normal default
profile groups by `size`, `slot`, `plating`, `span`, `operation`, and
`post_machining`, prefers shapes then letters, uses a 1.5 mm mark and a 0.15 mm
stroke, and freezes assignments.  An explicit assignment is authoritative when
`freeze_assignments` is `yes`; otherwise it is retained data but does not
control regenerated mark choice.
For shape assignments, indexes 0–11 mean, in order: X, circle, plus, square,
diamond, X+circle, X+plus, circle+plus, circle+square, circle+diamond,
plus+square, and X+circle+plus.  A letter assignment draws its letter; a
`size_text` assignment draws the hole diameter in millimetres with two decimal
places.  Both text forms use the default KiCad stroke font and the profile
stroke width.  A profile or assignment unknown to an implementation must be
retained; exact regenerated symbols then require the profile-aware renderer.
For a shape mark, let `r = size / 2`. A circle has radius `r`; an X is the two
diagonals between opposite corners of the `2r` square; a plus is its horizontal
and vertical centre lines; a diamond joins `(0,+r)`, `(+r,0)`, `(0,-r)`, and
`(-r,0)`; and a square is inscribed in the circle, with half-side
`round-to-nearest-nanometre(r / 1.4142)`. A composite mark is the union of its
named primitives. All parts are centred on the hole and stroked at profile
`width`.

The `(key STRING)` of an assignment is a stable group identity, not a user
label.  Begin it with `v1`, then append one component for every enabled
`group_by` key in this order: `size`, `slot`, `plating`, `span`, `operation`,
`hole_function`, `protection`, `post_machining`.  Components are:
`|dN` for minimum drill diameter `N` in nm; `|sWxH` for a slot's stored X/Y
dimensions in nm or `|s-` for a round hole; `|p0` or `|p1` for non-plated or
plated; `|LT-B` for top/bottom copper ordinals (`F.Cu` is 0, `In1.Cu` is 1,
and `B.Cu` is 31); `|k0`, `|k1`, or `|k2` for primary, secondary, or tertiary
drilling; and `|a0` through `|a8` for unknown, through via, buried/blind/micro
via, via backdrill, ordinary pad, castellated pad, press-fit pad, mechanical
hole, or pad backdrill.  An NPTH pad is a mechanical hole (`|a7`), regardless
of its pad property.  Every backdrill is non-plated (`|p0`), including a via
backdrill; its host via's plating does not carry into the removed barrel.
Protection is `|r` followed by eight `0`/`1` flags in
this order: filled, capped, top covered, bottom covered, top plugged, bottom
plugged, top tented, bottom tented. These are **effective** flags: a normal via
uses its own setting where present and otherwise the board's applicable
via-protection default. A via backdrill has all eight flags clear; the file
format gives its `backdrill` record no filled or capped member.
Post-machining has **two** side tuples, encoded as `|mFM:FS:FD:FA/BM:BS:BD:BA`: front,
then back.  In each tuple, the values are mode (`0` unknown, `1` none, `2`
counterbore, `3` countersink), size nm, depth nm, and angle in tenths of a
degree. This drill-symbol key encodes the quantized angle as an integer
(`825` for 82.5°). If `freeze_assignments` is `yes`, matching stored assignments reserve
their shapes/letters before new ones are allocated.

Assignments are resolved from the complete board-wide drill-operation pool,
not separately for each placed chart or map: every normal drill span and every
via-backdrill span participates before an individual drawing filters the result.
The remaining groups are ordered plated before non-plated, then ascending
diameter, then lexicographic key.  `shapes_then_letters` uses the twelve listed
shapes in that order, then `A` through `Z`, then every two-letter combination
from `AA` through `ZZ` in lexicographic order.  If all 702 letters are already
in use, the next letter is `?`; it does not restart at `A`.  `shapes` instead
reuses shape 0 once those twelve are exhausted.

`stackup` is inside `setup`.  Its `layer` entries identify the canonical layer
or a dielectric and can contain `type`, `thickness`, `material`, `epsilon_r`,
`loss_tangent`, `spec_frequency`, `dielectric_model`, and `color`.
`spec_frequency` and `dielectric_model` both begin at `20260511`; a `20260206`
writer must not emit either one. A dielectric may use one or more `addsublayer`
sections. Recognized dielectric models are `constant` and
`djordjevic_sarkar`. Board-level stackup options include
`copper_finish`, `edge_plating`, `dielectric_constraints`, and `edge_connector`.
The latter can be `no`, `yes`, or `bevelled`.  Because fabrication stackups are
extensible, preserve unknown members and their order.

## Nets and net chains

Each `net` gives an integer net code and a net-name string. Code zero is the
unconnected net. Current object records refer to the net name directly. Older
tracks, vias, zones, and graphics use only a net code; older pads use code and
name. Net codes need only be unique within the file; a writer may renumber
them consistently.

`net_chains` contains `net_chain` entries.  Its current layout is:

    (net_chains
      (net_chain
        (name "CHAIN-NAME")
        (members (net "NET-NAME") ...)
        (terminal_pad "PAD-UUID")
        (terminal_pad "PAD-UUID")))

`name` is a string; `members` contains zero or more direct `net` children
whose strings are exact board net names; and there may be zero, one, or two
`terminal_pad` UUID references.  A reader also accepts legacy numeric net
codes and the older `(member (net CODE))` wrapper.  A terminal UUID identifies
the placed pad directly, not a footprint or a pad number.  The section is
relationship data, rather than copper geometry, so resolve it after nets,
footprints, and pads have been read.

## Common object members

Most drawable or placeable objects support these forms.

| Member | Meaning |
| --- | --- |
| `uuid` | Stable object identity. |
| `locked` | Boolean lock state. |
| `layer` or `layers` | Object layer membership. |
| `at` | Position and optional rotation. |
| `net` | Current net-name reference; legacy forms use a code only, except legacy pads, which use code and name. |
| `property` | Object-level custom property. |
| `group` | A group reference on an object where supported. |
| `tstamp` | Legacy name for `uuid`; retain it when reading old boards. |

An `at` position carries X and Y, optionally followed by a rotation. From
`20260616`, a footprint can instead use `transform`, which contains a
translation, rotation, and scale. Its child geometry is expressed in the
footprint's library coordinate system and the transform maps it to the board.

Text effects occur on text, fields, and dimensions.  `effects` contains `font`
with `size`, optional `face`, optional `thickness`, and styling flags such as
`bold`, `italic`, and `keep_upright`.  It may also contain justification
choices, hide state, and rendering options.  Text is UTF-8 and may contain
variable references; expansion is a presentation operation, not a change to
the stored string.

## Board graphics

Board graphics use these outer kinds: `gr_line`, `gr_rect`, `gr_circle`,
`gr_arc`, `gr_poly`, `gr_curve`, `gr_ellipse`, and `gr_ellipse_arc`.  Lines use
start and end points; rectangles use start and end corners; circles use center
and end points; arcs use start, midpoint, and end points; and polygons and
curves use a `pts` sequence of XY points.  A graphic has a layer, a `stroke`,
and normally a `fill`.

`stroke` has a width and a type such as solid, dash, dot, dash_dot, or
dash_dot_dot. `fill` uses the boolean `yes`/`no` form for solid/none, or a
hatch style. Newer graphics may
use `fill` settings and line-ending forms; preserve unfamiliar style members.
The same graphic primitives appear inside footprints with names beginning
`fp_`.

The non-shape board graphics are `gr_text` and `gr_text_box`.  Text boxes add
a start/end box, stroke, fill, text effects, margins, and optional cached
rendering state.  Images, barcodes, tables, drill charts, and drill maps are
separate item kinds documented below; they are not `gr_*` records.

### Auxiliary, tabular, and construction objects

The following persisted items are not `gr_*` shapes, despite being visual
board content.  They are board-level forms unless explicitly stated otherwise.
All have a UUID and may carry custom properties where the owning version
permits them.

| Item | Canonical layout and meaning |
| --- | --- |
| Construction point | `(point (at X Y) (size LENGTH) (layer LAYER) (uuid UUID) ...)`. A footprint may contain the same form in its local frame. |
| Target | `(target x|plus (at X Y) (size LENGTH) [(width LENGTH)] (layer LAYER) (uuid UUID) ...)`. It is a drawing/construction target, not a pad or a net endpoint. |
| Grid item, from `20260728` | `(grid_item xy|polar (at X Y) (extent ...) (spacing ...) [(angle DEGREES)] (priority INTEGER) (tick_interval INTEGER) (affects (cursor yes|no) (routing yes|no) (placement yes|no)) [(locked yes|no)] (uuid UUID) ...)`. Cartesian `extent` and `spacing` each hold two lengths. Polar forms each hold a radial length followed by an angular degree value. |
| Barcode | `(barcode [(locked yes|no)] (at X Y ANGLE) (layer LAYER) (size WIDTH HEIGHT) (text STRING) (text_height LENGTH) (type code39|code128|datamatrix|qr|microqr) [(ecc_level L|M|Q|H)] (hide yes|no) (knockout yes|no) [(margins X Y)] (uuid UUID) ...)`. Error correction is meaningful only for QR and Micro QR codes. A footprint may contain this same form in its local frame. |
| Ordinary table | `(table (uuid UUID) [(locked yes|no)] (layer LAYER) TABLE-DATA...)`. `TABLE-DATA` has `column_count`, `column_widths`, `row_heights`, `border`, `separators`, and `cells`. `cells` contains `table_cell` records, each carrying text-box text/effects, `start`/`end` or `pts` geometry, `(span COLUMN-COUNT ROW-COUNT)`, layer, UUID, and formatting. A footprint may contain an ordinary table in its local frame. |
| Drill chart, from `20260901` | `(drill_chart (uuid UUID) [(locked yes|no)] (layer DOCUMENTATION-LAYER) ... TABLE-DATA...)`. It is a generated table and additionally has optional `units`, `precision`, repeated `column` definitions, `row_keys`, `filter`, `totals`, and `row_shapes`. |
| Drill map, from `20260901` | `(drill_map (uuid UUID) [(locked yes|no)] (layer DOCUMENTATION-LAYER) (offset X Y) (size LENGTH) (span all|START-LAYER END-LAYER [backdrill] [npth]) (outline_slots yes|no) (guide_cross yes|no) ...)`. |

`border` contains Boolean `external` and `header` plus a `stroke`; `separators`
similarly contains Boolean `rows` and `cols` plus its `stroke`.  Each ordinary
table-cell record is a text-box-like `table_cell` form.  Its `knockout` member
begins at `20260603`.  KiCad requires drill charts and maps to use a
documentation layer when it loads the native board format.  The accepted set
is `F.Fab`, `B.Fab`, `Dwgs.User`, `Cmts.User`, `Eco1.User`, `Eco2.User`, and
`User.1` through `User.45`.  It excludes every copper, paste, mask, adhesive,
silkscreen, courtyard, `Edge.Cuts`, `Margin`, and `Rescue` layer.  A lossless
reader may retain a nonconforming record, but must report it as semantically
invalid; it must neither move it to a documentation layer nor discard it
merely to make the file valid.  Treat generated-table data as authoritative
saved editing state, not as content that can be regenerated identically
without the record.

### Ordinary table rendering

An ordinary table is one rectangular grid, not a collection of independently
positioned boxes.  `column_count`, `column_widths`, and `row_heights` define
the grid.  Cells are listed in row-major order and normally contain exactly
one entry for every grid location.  On load, KiCad normalizes each cell's
`start`/`end` or `pts` geometry to the rectangle implied by that grid, retaining
the table's common rotation.  A writer must therefore preserve the grid data;
the geometry in a cell is not an alternative source of column or row sizes.

The grid is anchored by the centre of cell zero (row 0, column 0), not by a
literal `start` token.  Before the common rotation is reapplied, its local
grid origin is that centre minus half the width and height covered by cell
zero's own span (the first column/row width in the ordinary unmerged case).
For an ordinary unrotated, unmerged first cell this is
`min(start.x,end.x), min(start.y,end.y)`; a reversed or rotated first-cell
record must therefore not be interpreted as making its raw `start` point the
origin.

A cell whose `(span C R)` has positive values is the upper-left, visible cell
of a merged `C`-by-`R` rectangle.  Its generated box covers the combined widths
and heights.  The covered grid locations remain represented by positional
`table_cell` records, but use a zero span in at least one direction.  They have
no visible text or cell body.  This placeholder rule is important: removing
them shifts subsequent row-major addresses and changes the table.  A reader
should retain their text-box data even though it is not rendered.

The `external` border is the four straight sides of the normalized grid's
outer rectangle.  Its corners are square, including when the table is
rotated.  `header yes` adds the boundary after the first row using the border
stroke.  It also causes vertical boundaries within the first row to use the
border stroke; it is therefore not merely an isolated horizontal rule.
`rows yes` and `cols yes` draw the remaining horizontal and vertical internal
boundaries with the separator stroke.  A boundary is omitted where the
originating visible cell spans across it, so separators do not pass through a
merged cell.  If both a header rule and a separator select a first-row
boundary, the border stroke takes precedence.

The table's `layer` is authoritative.  Native loading assigns that layer to
every cell, even if a cell record supplied another layer; an implementation
should normalize children the same way rather than treating a cell as a
multi-layer item.  Table borders, separators, and all visible cell text are
drawn on that layer.

Each cell is text-box-like for text layout: its four margins reduce the usable
text rectangle, its `effects` select font, size, justification and rotation,
and text wraps to the usable width.  More precisely, resolve text variables,
retain explicit newline boundaries, then measure words using the selected font
at the selected size, boldness, italic state, and effective text-pen width.
Add words separated by spaces to a line until the next word would exceed the
usable width less one pen width.  At that point, insert a newline and discard
the pending leading spaces.  A single word wider than the usable width is not
split: it remains and overflows.  For horizontal text the usable width is the
cell width less its left and right margins; for vertical text it is the
corresponding cell edge less its top and bottom margins.  Thus a renderer that
does not implement compatible font metrics must regard its cell layout as an
approximation, rather than letting all long text silently remain unwrapped.

Cell justification and margins are applied in the cell's rotated local axes.
Choose the relevant corner, edge midpoint, or centre of the rotated cell from
the horizontal and vertical justification; then offset it inward by the
corresponding left/right and top/bottom margins, after rotating that margin
vector by the cell/table angle.  The resulting point is the text anchor.  The
glyphs are then rendered at the cell's text angle.  Thus a quarter-turned cell
does not lay text out in an unrotated cell and rotate the finished result: its
left/right and top/bottom semantics turn with the cell.

Table cells have no individual drawn box border; their visible frame comes
solely from the table's border and separator rules.  A cell's `knockout`
applies to its text/glyph rendering only.  It does not erase its whole
rectangular cell or create a gap in an external border or separator.

When a table is created or an old/incomplete record omits a stroke, the native
default border and separator stroke is a solid 0.1 mm line.  All four Boolean
controls (`external`, `header`, `rows`, and `cols`) default to `yes`.  A stroke
width of zero is different: it selects the active renderer's outline width,
not the table's 0.1 mm default and not “draw nothing”.  KiCad's native render
settings initialize that outline width to one internal unit (1 nm), although a
renderer may configure it as a display setting.  A geometry implementation
that needs a stable, non-UI value should use 1 nm for this zero-width case. To
suppress a class of lines, use the corresponding Boolean `no`, not a
zero-width stroke.

For exact board/copper geometry, table border and separator strokes are
round-capped: each is the Minkowski sum of its centre segment and a radius
half-width circle.  They are independent strokes and are not clipped to the
grid rectangle.  Therefore, with `external no`, a separator may extend by half
its width beyond the nominal first or last cell edge.  A screen renderer may
draw one-pixel hairlines with backend-specific butt caps, but that is a display
optimization and not the persisted item's geometric outline.

### Rendering and selection geometry

The following rules describe KiCad's rendering semantics as well as the stored
form.  They let an implementation reproduce the visible placement and
selection geometry of these otherwise unusual item kinds.

- A barcode's `(at X Y ANGLE)` is the centre of its requested `(size WIDTH
  HEIGHT)` symbol rectangle before the specified screen-counter-clockwise
  rotation.
  `(hide yes)` hides only the human-readable text; it does not hide the encoded
  symbol.  When visible, that text uses the ordinary KiCad stroke-text default:
  both nominal dimensions equal `text_height` and its nominal pen width is
  `round-to-nearest-nanometre(text_height / 8)`. Board coordinates are stored
  at a 1 nm internal quantum, so this is not an unrestricted real-number
  division. Its rendered outline is horizontally centred under
  the unrotated symbol bounding box, with its top edge exactly 1 mm below that
  box's bottom edge; the assembled symbol and text are then rotated together.
  Consequently, its actual glyph outline contributes to the overall bounds and
  hit geometry.  With `knockout yes`, first form that combined outline and
  expand its box in each axis by `max(MARGIN-AXIS,
  ceil-to-0.1-mm(0.10 * min(WIDTH, HEIGHT)))`; that expanded rectangle, with
  the combined outline removed, is the knockout artwork.  Hit testing first
  rejects outside the assembled bounding box and then tests the generated
  artwork, not merely the requested symbol rectangle.  A reader that does not
  implement barcode encoding or text outlines may expose only a conservative
  bounds result, clearly marked as approximate; it must not call that result
  KiCad-exact hit testing.  The barcode record does not serialize font glyph
  outlines or advance widths. Exact text bounds therefore require a compatible
  implementation of KiCad's built-in stroke font; they cannot be recovered
  from this board file alone.
- A Cartesian grid item's `at` is the centre/origin of its rotated rectangle:
  its local bounds are `[-extent.x,+extent.x] × [-extent.y,+extent.y]`.
  `(angle A)` rotates that local geometry by the normal KiCad positive
  screen-counter-clockwise angle about `at`.  Its visible grid dots, crosses, or lines
  are generated at the stated spacing inside that region.  A polar grid item's
  `at` is the apex/centre of its radial sector; `extent` supplies maximum radius
  and angular sweep, while `spacing` supplies radial and angular pitch.  Its
  sector begins at local angle zero and sweeps positively through the stated
  angular extent, then is rotated by `angle`.  Grid hit testing uses the
  rotated rectangle or sector, not its axis-aligned bounding box.
- A drill map has no independent `at`: its `offset` translates every generated
  drill mark and the board-outline artwork together.  The marks are derived
  from the board's qualifying holes, filtered by `span`; their glyph is chosen
  by the board's `drill_symbol_profile`, its diameter is `size`, and its stroke
  width is the profile's `width`.  `guide_cross yes` adds horizontal and
  vertical strokes centred on each mark, each running from `-size` to `+size`
  (total length `2 * size`).  `outline_slots yes` also draws each selected slot
  as a stroked oval with that hole's true dimensions and orientation.  The
  rendered outline is the current board outline translated by the same offset.
  That outline is built from `Edge.Cuts` shape primitives only, including
  eligible footprint shapes; `Edge.Cuts` text, text boxes, zones, images, and
  other non-shape items do not contribute. The map strokes both board outlines
  and slot ovals with the profile `width`, not the original Edge.Cuts graphic
  width. A selected slot therefore has both its ordinary assigned marker and,
  when `outline_slots` is enabled, its oval outline. Its
  bounding box consequently depends on the current board outline and holes;
  it is not a fixed file value.  Point hit testing succeeds on a qualifying
  mark or on the translated outline, rather than everywhere inside that large
  bounding box.  Therefore expose exact bounds and hit testing as board-context
  operations (for example, a board query for a selected drill-map UUID), not as
  an item-only operation that receives no board.  An item-only API may return
  “board context required”; it must not substitute the zero-size or
  offset-only box.

`(span all)` selects every generated drill span: the normal `F.Cu`–`B.Cu`
span (including plated and non-plated pad holes), every blind, buried, or
microvia layer pair present on the board, and each via backdrill span. It does
not add pad backdrills. A specific span is an exact four-part selector: start layer,
end layer, `backdrill` flag, and `npth` flag. Thus `backdrill` is significant,
not ignored. Primary map entries combine plated and non-plated holes and have
the `npth` flag clear; consequently a current file that selects only an
otherwise-identical `npth` span has no matching generated primary entries.

## Footprints

See [Schematic and Board Synchronization](Schematic%20and%20Board%20Synchronization.md) for how forward
annotation matches footprints and updates their schematic associations.

A `footprint` begins with its library identifier and contains its board layer,
UUID, placement transform or legacy `at`, optional descriptive strings, and
local objects.  Descriptive forms include `descr`, `tags`, `path`, `sheetname`,
`sheetfile`, `height`, `attr`, `property`, and `private_layers`.

`attr` carries footprint attributes such as `smd`, `through_hole`, `board_only`,
`exclude_from_pos_files`, `exclude_from_bom`, `dnp`, and
`exclude_from_sim`.  Footprint variants can override `dnp`,
`exclude_from_bom`, `exclude_from_sim`, `exclude_from_pos_files` and
selected field values.  Model visibility is stored on the individual
`model` record and applies across variants. Preserve unknown attributes.

Footprint children include `fp_text`, `fp_text_box`, `fp_line`, `fp_rect`,
`fp_circle`, `fp_arc`, `fp_poly`, `fp_curve`, `fp_ellipse`, `fp_ellipse_arc`,
`image`, `pad`, `zone`, `group`, `dimension`, `barcode`, `table`,
`constraint`, and 3D `model` forms.  `fp_text` has a role of reference, value,
or user text.
Properties supersede the older dedicated reference/value text model but both
must be read.

A 3D `model` carries a path string and optional `offset`, `scale`, `rotate`,
and visibility controls.  Its three-vector values use decimal numbers.

## Pads and padstacks

A `pad` begins with pad number, pad type, and shape. Typical pad types are
`smd`, `thru_hole`, `connect`, and `np_thru_hole`; shapes are `circle`, `rect`,
`oval`, `trapezoid`, `roundrect`, and `custom`. A chamfered rectangle uses the
`roundrect` shape plus chamfer members. It then carries
its local placement, size, layer set, and, where applicable, drill geometry.

Drill data is either one diameter or an oval drill with width and height.
`net` associates a pad with a board net.  Other important pad members include
`property`, `pinfunction`, `pintype`, `die_length`, `die_delay`, `clearance`,
`solder_mask_margin`, `solder_paste_margin`, `solder_paste_margin_ratio`,
`zone_connect`, `thermal_width`, `thermal_gap`, `remove_unused_layers`,
`keep_end_layers`, and `locked`.

`(die_length LENGTH)` is a board length for the pad's package-internal
connection; `(die_delay TIME)` is its package-internal propagation delay.
They are independent optional scalar members, not geometry inferred from the
pad outline.  Native route-length DRC adds either one when that pad is
selected for spatial or time-domain route measurement, respectively.

Custom pads have an `options` group followed by a `primitives` group containing
graphic primitives. Its portable layout is `(options (clearance
outline|convexhull) (anchor rect|circle))`. `anchor` selects the simple copper
shape centred at the pad's layer position before the primitives are added; it
is not extension data. The default when it is absent is `rect`.

The anchor uses that layer's stored pad size: `rect` is the rotated `WIDTH` by
`HEIGHT` rectangle, while `circle` is centred there with diameter `WIDTH`
(`HEIGHT` does not affect a circular anchor). The effective copper and normal
hit-test region are the union of this anchor and the non-proxy custom
primitives, after their local geometry is rotated and translated with the pad.
Thus a circular anchor must not be hit-tested as the rectangular size box.

Custom-pad primitives use graphic *syntax*, but not graphic rendering
semantics. They are input geometry for the copper region. A filled primitive
adds its interior to that region; `hatch`, `reverse_hatch`, and `cross_hatch`
are all treated as a solid filled interior, rather than as visible hatch marks.
An unfilled primitive contributes its continuous stroked outline, at its
stored width. Its graphic dash style is not a copper dash pattern: `dash`,
`dot`, `dash_dot`, and `dash_dot_dot` all contribute the same continuous
outline. Consequently an implementation constructing pad copper or doing a
pad hit test must not apply the graphic dash ratios or the graphic hatch rules
in this section. A primitive may nevertheless carry `start_shape` or
`end_shape`; those ending forms are parsed and their non-proxy ending geometry
is unioned into the pad copper. The anchor and all non-proxy primitive regions
are then unioned; proxy primitives are annotations only and contribute no
copper.

For a simple pad the options apply to its front-copper custom shape; in a
custom padstack, each custom copper-layer record has its own `options` and
anchor. `clearance` chooses whether zone clearance is derived from the exact
outline or its convex hull. Newer pads can carry `padstack` details: per-layer
copper or mask shapes, drill and backdrill properties, post-machining, and
electrical simulation data. These forms are deliberately extensible; a
non-fabricating implementation should retain unimplemented members verbatim
rather than reduce them to a single outline.

## Copper routing

`segment` is a straight routed track with start/end points, width, layer, net,
and UUID.  `arc` is a routed arc with start, midpoint, end, width, layer, net,
and UUID.  It must not be replaced with a straight chord.

`via` has an optional bare type atom (`blind`, `buried`, or `micro`); through
is represented by omission, and `free` is a separate flag. It has position,
one top-level circular diameter, drill, layer pair, net, and UUID. It can carry
the constrained per-layer-diameter `padstack` described above and the
layer-removal flags. A `via_stack` is not a child of a via: it is a separate
`generated` record that owns ordinary microvias. A through via spans the outer
copper layers unless an explicit legal span is given. Blind and microvia layer
order determines their span.

## Zones and rule areas

A `zone` is a filled copper region, keepout, or rule area.  It may belong to a
net and has one or more layers, a hatch or fill style, an outline, and optional
saved fill polygons.  Its common members include net code/name, layer set,
name, hatch, priority, connect-pads, min-thickness, fill, keepout, locked,
UUID, and `polygon` or `filled_polygon` geometry.

Zone outlines use `polygon` with a `pts` list.  Filled results may be held in
`filled_polygon` and related cache forms; legacy files may use `fill_segments`.
A writer that changes an outline should either recompute fill data or omit
stale cached fill data.  Keepout zones specify which object classes are
permitted; rule areas have no copper net and constrain objects by their layer
and area geometry.

`fill` can express solid, hatch, and smoothing choices, thermal-relief
settings, island removal, and similar fill controls.  As these options expand
between versions, retain unknown members.  Zone UUIDs and linked-zone metadata
must remain stable when copying or editing a related set of zones.

## Dimensions, groups, constraints, and generated objects

`dimension` contains its type, geometry, layer, text/effects, and UUID.
Supported types include aligned, orthogonal, radial, leader, and center
dimensions.  Dimension formatting specifies units, precision, suppression of
zeroes, prefix/suffix text, and placement.  Preserve types and format members
you do not implement.

### Dimension construction and rendering

Dimensions are generated drawing objects: the `pts`, `height`, `leader_length`,
and style records describe the construction, rather than storing every visible
line.  All lengths below are millimetres in the file coordinate system.  The
dimension's `style (thickness T)` is the pen width for every generated line,
including extension lines, crossbars, arrows, leader lines, frames, and centre
marks.  It is independent of the thickness in the embedded text's `effects`.

The portable current layout is:

`(dimension (type aligned|orthogonal|radial|leader|center) [(locked yes|no)] (layer LAYER) (uuid UUID) (pts (xy X1 Y1) (xy X2 Y2)) [(height H)] [(leader_length L)] [(orientation 0|1)] [(format ...)] (style (thickness T) (arrow_length A) (text_position_mode 0|1|2) [(arrow_direction inward|outward)] [(extension_height E)] [(extension_offset O)] [(text_frame 0|1|2|3)] [(keep_text_aligned yes)]) [(gr_text ...)] ...)`

`height` belongs to aligned and orthogonal dimensions; `leader_length` belongs
to radial dimensions; `orientation` belongs to orthogonal dimensions; and
`text_frame` belongs to leaders.  Numeric text-position values are `0`
(outside), `1` (inline), and `2` (manual).  A writer emits the embedded
`gr_text` after `style`, because its visible position and angle depend on the
style.

#### Linear dimensions

Let the two stored points be `P` and `Q`, and let `d = Q - P`.  For an aligned
dimension, let `n` be the unit vector `(-d.y, d.x) / |d|`, using the file's
X-right, Y-down coordinates.  The crossbar runs from
`P + n × |height|` to `Q + n × |height|` when `height` is positive, and on the
opposite side when it is negative.  Equivalently, a positive height uses the
left normal `(-d.y, d.x)` in the stored coordinate plane; a negative height
uses the right normal.  This explicit vector rule avoids an ambiguous
screen-clockwise versus mathematical-counter-clockwise interpretation.

For an orthogonal dimension, `orientation 0` is horizontal and measures
`abs(Q.x - P.x)`; `orientation 1` is vertical and measures
`abs(Q.y - P.y)`.  With orientation 0, the crossbar begins at
`(P.x, P.y + height)` and ends at `(Q.x, P.y + height)`.  With orientation 1,
it begins at `(P.x + height, P.y)` and ends at `(P.x + height, Q.y)`.  Thus its
placement is referenced to the first point, even when the two feature points
are not aligned on the other axis.

For either linear type, an extension line starts at its feature point moved
toward the crossbar by `extension_offset`.  It then extends in that same
direction for
`abs(height) - extension_offset + extension_height`.  Consequently,
`extension_offset` leaves a gap at the measured point, and
`extension_height` is the amount by which the line passes the crossbar.  The
second orthogonal extension line uses the corresponding direction from the
crossbar toward `Q`; this gives the same gap and overshoot at `Q` even if its
other coordinate differs from `P`'s.  Zero and negative resulting lengths are
not a special omission in the stored construction: KiCad still creates the
degenerate/reversed segment, so a compatible renderer should apply its normal
zero-length-stroke behaviour rather than silently deleting the record.

`text_position_mode inline` puts the text **anchor** at the crossbar midpoint.
The constructed coordinate is always the `gr_text` anchor, not the centre of
its visible glyph bounds.  A dimension normally writes centred justification,
but if an accepted file supplies another `justify` choice, the normal text
justification rules move the glyphs relative to that same constructed anchor.
The crossbar is split wherever it intersects the rotated text exclusion rectangle,
so it is visibly broken around the text.  “Inflate” values in this paragraph
are **per side**, not a total addition: for an aligned dimension KiCad adds
half the text width to both left and right sides and historically *insets* the
top and bottom by one effective text-pen width.  For an orthogonal or radial
dimension it adds half the text width to both horizontal sides and one
effective text-pen width to both vertical sides.  The gap is therefore derived
from the actual text metrics and pen, not a separate stored clearance.

`outside` puts the aligned-dimension text one text-height plus one effective
text-pen-width beyond the crossbar by this exact construction.  Let
`c = (Q - P) / 2`; choose rotation `r` as +90 degrees when `c.x > 0`, -90
degrees when `c.x < 0`, and `90 × sign(-c.y)` when `c.x = 0`.  In the stored
X-right, Y-down coordinates, the text centre is
`crossbar_start + c + unit(rotate(c, r)) × (text_height + effective_text_pen_width)`.
Here `rotate((x, y), +90°) = (y, -x)`: a positive quarter turn takes screen
right toward screen up.  Thus a left-to-right aligned dimension places its
outside text above the crossbar, agreeing with the horizontal orthogonal rule.
Thus the outside side follows the measured-point direction, not the sign of
`height`.  For an orthogonal dimension it is negative Y for a horizontal
crossbar and negative X for a vertical crossbar.  The orthogonal constructed
anchor is its crossbar midpoint plus `(0, -(text_height + effective_text_pen_width))`
for a horizontal crossbar, or plus
`(-(text_height + effective_text_pen_width), 0)` for a vertical crossbar.  Its
midpoint is half the **crossbar** vector, not `(Q - P) / 2` when the measured
points differ on their unmeasured axis.  `manual` retains the text position
stored in `gr_text`.

When `keep_text_aligned` is true for an aligned dimension, let `a` be the
stored-coordinate angle of `c`.  Set the text angle to `normalize(360° - a)`;
if that result is greater than 90 degrees and at most 270 degrees, subtract
180 degrees.  This is the exact upright rule.  Orthogonal dimensions instead
choose horizontal text when `abs(c.x) > abs(c.y)`, and vertical text otherwise.

#### Arrows and defaults

Every arrowhead is open: two `thickness`-wide strokes start at the tip, each
has length `arrow_length`, and their directions differ by 55 degrees (27.5
degrees on either side of the arrow's rearward direction).  It is neither a
filled triangle nor a separate polygon.  For a linear dimension, `outward`
places the two tips facing away from one another and adds no shafts.  `inward`
places them facing one another and adds a `2 × arrow_length` shaft extending
outboard from each tip; the normal crossbar is otherwise unchanged.  Thus the
inward shaft is what makes the drawing run past the extension-line
intersections.

Every generated dimension segment uses round-cap geometric strokes: its exact
filled outline is the segment swept by a circle of radius `thickness / 2`.
This applies to extension lines, crossbars, arrow legs and shafts, leaders,
and centre marks.  As with table strokes, a thin screen-hairline renderer may
show a backend-specific cap, but copper, hit, clearance, and polygon geometry
must use the round-capped outline.

If a style member is absent while reading, KiCad's construction defaults are:

| Member | Default |
| --- | --- |
| `thickness` | 0.2 mm |
| `arrow_length` | 50 mil = 1.27 mm |
| `extension_offset` | 0 mm |
| `extension_height`, aligned or orthogonal | `50 mil × sin(27.5°)`, about 0.586 mm |
| `arrow_direction` | `outward` |
| `text_position_mode` | `outside` |
| `keep_text_aligned` | `yes` |
| `precision` | `4` (four fixed decimal places) |

The extension-height default is the historical value calculated from the
default 50-mil arrow.  It is not automatically recomputed if a file supplies a
different arrow length but omits `extension_height`.

#### Leaders, radial dimensions, and centre marks

For a leader, the first `pts` point is the arrow tip and the second is the
knee.  The first leader segment begins after `extension_offset` along the
tip-to-knee direction, then ends at the knee unless it meets the text frame
first.  When it reaches the knee, a second segment runs toward the text and
ends at the first intersection with the text frame—not at the text origin.
“Toward the text” means toward the stored text anchor, not the centre of the
glyph bounds or of a text frame.  This distinction remains effective for a
non-centred `justify` value.
The arrow tip is at the start of the first segment.  It uses the same open
two-stroke head, with no added shaft.

`text_frame` is an integer: `0` none, `1` rectangle, `2` circle, and `3`
rounded rectangle.  A rectangular frame is the rotated text bounding rectangle
enlarged **on each side** by half the text width horizontally and twice the
effective text-pen width vertically; its four sides use the dimension line
thickness.  A circle
is centred on that rectangle and has radius half its width minus half the text
pen width.  Those are also the shapes used to stop leader segments.  Current
KiCad draws no rounded-rectangle outline for value `3`, although it retains
the value and uses the rectangular boundary for leader intersection.  Preserve
that value; do not substitute an invented corner radius.  Value `0` likewise
uses the rectangular boundary for both leader-segment intersection tests, but
draws no frame.  Thus an unframed leader still stops at the invisible expanded
text rectangle rather than running to its anchor.

For a radial dimension, the first point is the circle centre and the second is
the selected point on its circumference.  Its measurement is their distance.
A centre cross is drawn at the first point with horizontal and vertical strokes
whose endpoints are one `arrow_length` on either side of the centre.  The
radial leader starts at the circumference point, continues directly away from
the centre for `leader_length`, and then runs from that derived knee toward the
text.  Both segments are broken by the rotated text exclusion rectangle.  The
single arrowhead is at the circumference point and points toward the centre.
Its text position is not automatically recomputed from `outside` or `inline`:
the stored `gr_text` anchor is used.  The second segment aims at that anchor,
not at the text-box or glyph centre.  When `keep_text_aligned` is true, let
`a` be the stored-coordinate angle of `text_anchor - knee`; set the text angle
to `normalize(360° - a)`, subtract 180 degrees if the result is greater than
90 degrees and at most 270 degrees, then round to the nearest whole degree.
When it is false, retain the stored text angle.  Radial dimensions have no
implicit `R` prefix; add `R` only through the stored `format.prefix`.

A centre dimension stores its centre as the first point and one arm endpoint
as the second.  Let `v = Q - P`.  It draws one stroke from `P - v` to `P + v`
and a second from `P - rotate90(v)` to `P + rotate90(v)`.  The two full strokes
therefore form a four-armed, equal-length centre mark.  It has no displayed
dimension text.

#### Embedded dimension text

The `gr_text` nested in a dimension carries the text effects, font, position,
angle, and cached text presentation data.  It is not an independent graphic.
For an ordinary measured dimension its string is regenerated from the measured
value and `format` (or `override_value`) before drawing; a reader must not
assume that the stored literal is the final displayed measurement.

A leader has no measured value.  Its displayed text is regenerated from its
`override_value` through the same prefix, suffix, and units-format pipeline;
when no override is stored, its native default value is `Leader`.  The nested
`gr_text` literal is therefore not authoritative for a leader either, although
it still supplies effects, anchor, and angle.

For a non-override measurement, first convert the integer-nanometre measured
length into the selected units and round it to fixed decimal precision.  Codes
`0` through `5` mean respectively zero through five digits after the decimal
point.  Codes `6` through `9` are the unit-dependent sets below:

| Precision code | Inches | Mils | Millimetres |
| --- | ---: | ---: | ---: |
| `6` | 2 | 0 | 1 |
| `7` | 3 | 1 | 2 |
| `8` | 4 | 2 | 3 |
| `9` | 5 | 3 | 4 |

Use the application's current decimal separator.  If `suppress_zeroes` is
true, remove trailing fractional zeroes and then remove the decimal separator
if it becomes final.  `units_format 0` appends no unit string; `1` appends the
ordinary unit suffix—exactly ` in`, ` mils`, or ` mm` for inches, mils, or
millimetres respectively—and `2` appends that suffix without its leading
space, enclosed after one space in parentheses: ` (in)`, ` (mils)`, or
` (mm)`.  Finally prepend `prefix` and append `suffix`.  `override_value`
replaces only the formatted numeric value; the selected unit-format suffix,
prefix, and suffix are still applied.  With automatic units, use the board's
current user/display units at the time the dimension is refreshed; an off-board
object defaults to millimetres.

A context-free file library, which has neither application locale nor display
settings, should use a full stop as its decimal separator and millimetres for
automatic units, and expose both choices as presentation settings rather than
silently modifying stored dimension data.

The effective text pen width used by every dimension construction calculation
is determined by ordinary text effects.  An explicit `font.thickness` greater
than one internal unit is used as the base width.  If it is absent, zero, or
one internal unit, use `round(text_width / 8)` for ordinary text and
`round(text_width / 5)` for bold text.  For an explicit thickness on a bold
stroke-font face, multiply that explicit base width by 1.6 and round to the
nearest internal unit; bold outline-font faces do not receive that multiplier.
Finally clamp the result to no more than one quarter of the smaller absolute
text width or height.  These rules mean that bold normally changes the
effective pen, and that the barcode's normal-text eighth-width shortcut is not
the complete general dimension rule.

For aligned and orthogonal dimensions, its position is meaningful for `manual`
placement and is otherwise recomputed by the construction rules above.  Radial
and leader text positions follow their own rules above.  Dimension text uses
ordinary text effects and has no `knockout` member; `knockout` is a
text-box/cell feature, not a dimension-text feature.

`group` has a name, UUID, optional locked state, and a `members` list of UUIDs.
Groups are resolved only after all possible members are available.  Unknown or
missing referenced UUIDs should not make the rest of a board unreadable.

### Geometric constraints

`constraint` is a non-geometrical editing record introduced at version
`20260624`.  It establishes a geometric relationship between features of other
items; it has no layer, net, position, plotted shape, or copper of its own.
It is nevertheless a persisted, UUID-addressable object.  A viewer or editor
that does not solve constraints must preserve it, because discarding it loses
parametric editability.

The canonical form is:

`(constraint (type TYPE) (uuid UUID) (members (member ITEM-UUID ANCHOR [VERTEX-INDEX])...) [(value NUMBER)] [(driving yes|no)] [(custom_property NAME VALUE)]...)`

`TYPE` is one of `coincident`, `horizontal`, `vertical`, `parallel`,
`perpendicular`, `collinear`, `symmetric`, `equal_length`, `equal_radius`,
`point_on_line`, `midpoint`, `fixed_position`, `fixed_length`, `concentric`,
`fixed_radius`, `angular_dimension`, `tangent`, or `arc_angle`.  `undefined`
is a compatibility token for an unresolved type; a writer must not create it
for a new constraint.

Every `member` identifies an existing item by its UUID and then selects one
feature of that item.  `ANCHOR` is `whole`, `start`, `end`, `mid`, `center`,
`radius`, or `vertex`.  Only `vertex` may have the optional integer
`VERTEX-INDEX`, which selects a rectangle corner or polygon-outline vertex;
it is zero-based in the stored record.  Other anchors must have exactly the
two positional values.  Member order is semantic to constraints that use
ordered roles, so a writer must retain it.

`value` is optional.  For `fixed_length` and `fixed_radius` it is a millimetre
length.  For `angular_dimension` and `arc_angle` it is decimal degrees.  The
other relationship types normally carry no value.  `driving` defaults to
`yes`: a driving constraint enforces its value, while `no` makes a valued
constraint a reference/measurement constraint.  `custom_property` follows the
ordinary object-property layout and is available from its own `20260831`
milestone.

Board-level constraints resolve member UUIDs against the board item namespace.
They are emitted after the items that they reference.  A missing board member
is retained as a dangling UUID so that a later repair can restore the
relationship; do not silently erase the entire constraint.  A reference to an
item outside the constraint's owning footprint is invalid for a
footprint-scoped constraint.  Diagnose it if semantic validation is requested,
but retain the record as invalid data and never rebind it across footprint
boundaries.

`generated` records the generator type, settings, generated-object UUIDs, and
its own UUID.  Both generated records and constraints are semantic editing
data and should be preserved even by a viewer.

`target`, `point`, and `grid_item` are construction aids.  They have placement,
layer, optional lock state, and UUID.  Do not treat them as electrically
connected copper merely because they share a layer with copper objects.

## Embedded resources

`embedded_fonts` is a boolean board preference.  `embedded_files` contains
named binary resources, most commonly models and fonts.  The resource encoding
and compression container must be retained byte-for-byte when unsupported.
External resource paths remain strings. For STEP model export, see
[Model paths](STEP%20Export.md#model-paths) for the ordered filesystem
lookup and exact-name `kicad-embed://NAME` references.

### Reference images

A board or footprint reference image is `(image (at X Y) (layer LAYER)
[(rotate DEGREES)] [(scale NUMBER)] [(opacity NUMBER)] (data BASE64-CHUNK...) (uuid U) ...)`.  The `at` point is the
**centre** of the rendered image, never its upper-left corner.  The displayed
rectangle is centred on that point.  With displayed width `W` and height `H`,
its unrotated board-space corners are `(X−W/2, Y−H/2)` and `(X+W/2, Y+H/2)`.

The board coordinate system has X increasing rightward and Y increasing
downward.  Image pixel X likewise runs left-to-right, and image pixel Y runs
top-to-bottom before rotation. From `20261025`, rotation is about the centre and opacity defaults to one. See the later format changes below.

Let `px_w` and `px_h` be decoded pixel dimensions, `P` the selected horizontal
pixels-per-inch value, and `S` the stored scale (default 1).  The displayed
size is `px_w × 25.4 × S / P` millimetres by `px_h × 25.4 × S / P`
millimetres.  Resolution is taken from the decoder's *horizontal* resolution
metadata only; vertical resolution is ignored.  If its horizontal resolution
is absent, invalid, or no greater than 1, KiCad uses **300 PPI**.  A decoder
value marked pixels per centimetre is converted to PPI by multiplying by 2.54
and rounding to the nearest integer; a value already in pixels per inch is
rounded to the nearest integer.  A PNG `pHYs` record with unit 0 is aspect-ratio
information rather than physical resolution and therefore uses the 300-PPI
default.

The decoded image bytes determine the PPI; the S-expression does not record it
separately.  A reader unable to decode the image must retain its bytes and
stored scale verbatim rather than invent dimensions.

#### Image position and rotation

**In a saved board, an image inside a placed footprint has a board-space centre and a board-space angle.** The child keyword is `image`. The same image layout applies at board level and inside a footprint.

In normal board output the footprint placement precedes its images. Read the image’s `at` as the final centre in millimetres and `rotate` as the final counter-clockwise angle in degrees, with zero for an omitted angle. Do not add the parent angle or transform the centre again. The image has its own scale. The footprint’s scale is not an extra image multiplier.

A standalone library footprint normally faces front at zero rotation. Its image coordinates and angle describe that library drawing. **Placing or editing** a footprint changes the image along with it. Moving the footprint translates the image centre by the same displacement. Turning the footprint rotates the centre around the pivot and adds the turn to the image angle. The next board save already includes both changes.

**Example.** A front library footprint anchored at the origin contains an image centred at (3, 1) mm with a 20° angle. Place the anchor at (100, 50) mm and turn the footprint +90° at unit scale. The offset becomes (1, −3) mm. The board image records (101, 47) mm and 110°. Reopening that board leaves both values unchanged. If the same board record instead omits `rotate`, the image is at 0° even though the footprint is at 90°.

#### Flipping a reference image to the other side

**A flip reflects the centre, mirrors the actual raster and changes the angle.** A paired layer changes to its opposite, for example from front fabrication to back fabrication. Image scale and opacity are unchanged. The mirrored pixels are saved in `data`. There is no additional image mirror flag to apply on read. A back-side layer alone does not request another reflection.

Let θ be the image’s current board angle. The raster columns in the table describe the decoded, unrotated picture. The rotation applies to that picture. Reduce image angles to the interval from 0° inclusive to 360° exclusive. A zero result normally omits `rotate`.

| Object flipped | Direction | Change to decoded raster | Saved image angle |
|---|---|---|---|
| Image alone | Top–bottom | Reverse row order | −θ |
| Image alone | Left–right | Reverse column order | −θ |
| Whole footprint | Top–bottom | Reverse row order | −θ |
| Whole footprint | Left–right | Reverse row order | 180° − θ |

For a flip about a point (a, b), a centre (x, y) becomes (x, 2b − y) for top–bottom, or (2a − x, y) for left–right. The whole-footprint formulas use the same pivot as the footprint. Its own angle φ becomes −φ or 180° − φ respectively, modulo a full turn.

A left–right flip has two equivalent visual representations. Reversing the rows and adding a half-turn gives the same displayed reflection as reversing the columns. This explains why flipping the whole footprint and flipping only its image can produce different saved angles and raster data for the same visible result.

#### Reference image conformance cases

Start each case with a front-side image at (103, 51) mm and 30°, and use (100, 50) mm as pivot. For the footprint cases, put the footprint anchor at that pivot. Use a lossless picture with a distinctive mark in the upper-left corner. Inspect the decoded raster before applying its saved rotation.

| Operation | Saved centre (mm) | Saved angle | Mark in decoded raster |
|---|---|---|---|
| Flip image top–bottom | (103, 49) | 330° | Lower left |
| Flip image left–right | (97, 51) | 330° | Upper right |
| Flip footprint top–bottom | (103, 49) | 330° | Lower left |
| Flip footprint left–right | (97, 51) | 150° | Lower left |

Repeating the same flip restores the original geometry, layer and pixel orientation. Encoded bytes may differ after re-encoding. Changing only the viewing side leaves the stored image unchanged.

#### Reference image version boundary

The image `rotate` and `opacity` members begin at `20261025`. KiCad 10.0.9 has no stored arbitrary image angle. Its side flips also mirror the bitmap. For a KiCad 10 file, inspect the decoded picture itself rather than expecting a rotation member.

##### KiCad 10.0.9 — turning a placed footprint

A footprint containing an image can be turned by 45° and saved. The image centre follows the full turn about the pivot. The picture itself turns only in quarter turns, applied at edit time. Each edit uses the **change** in footprint orientation, independently of earlier turns. Express that change as a counter-clockwise angle from 0° inclusive to 360° exclusive. At an exact halfway angle the smaller adjacent quarter turn wins in that range.

| Change in footprint angle | Change in picture orientation |
|---|---|
| 0° through 45° inclusive | None |
| Above 45° through 135° inclusive | 90° counter-clockwise |
| Above 135° through 225° inclusive | 180° |
| Above 225° through 315° inclusive | 90° clockwise |
| Above 315° and below 360° | One full turn, visually unchanged |

For example, start with a 60 × 40 pixel image whose centre is 2 mm to the right of the footprint anchor. Rotate about that anchor. Offsets below are in millimetres, with positive Y down.

| Edit | Final centre offset | Final raster |
|---|---|---|
| One +90° turn | (0, −2) | 40 × 60, turned 90° counter-clockwise |
| One +45° turn | (1.414214, −1.414214) | 60 × 40, unchanged |
| One −45° turn | (1.414214, 1.414214) | 40 × 60, turned 90° clockwise |
| Two successive +45° turns | Approximately (0, −2) | 60 × 40, unchanged |

A board save records the resulting centre and embedded picture without an image angle. On reload, use them as stored. The final footprint angle alone cannot recover the picture orientation. A non-quarter-turn footprint angle is valid in KiCad 10. This rule describes native edits and does not guarantee lossless conversion of a KiCad 11 image carrying its own arbitrary angle.

## Later format changes through 20261217

The latest supported date in KiCad 11 revision `5bb7fb329` is **20261217** for both board and footprint-library files. See [the patch review](KiCad%2011%20Format%20Changes.md). The sequences diverge briefly. Check the root keyword as well as the date.

| Date | Board | Standalone footprint library file |
|---|---|---|
| `20261025` | Reference image rotation and opacity | Same image changes inside a footprint |
| `20261028` | No board revision. Board date remains `20261025`. | New `kicad_footprint_lib` envelope |
| `20261030` | Live stackup tables and hidden generated-table columns | Header advances. No live stackup tables inside footprints. |
| `20261031` | Non-component pads inside footprints | Same pad type |
| `20261217` | Drill tolerance defaults, diameter overrides and drill chart column | Header advances. No footprint-level tolerance profile. |

These are introduction dates for output. The reader can recognise individual features in files with earlier stamps. Keep the existing KiCad 10 writer target separate from the maximum readable date. A reader can stop treating these revisions as future formats once it supports the corresponding forms. Retain the future-version safeguard above that ceiling.

### 20261025 — reference images

In a board or footprint `image`, optional `rotate` carries one decimal angle in degrees. It is separate from `at`, which remains the centre. Zero is the default. A positive quarter turn moves the right-hand side upwards in the Y-down drawing frame. Apply rotation about the centre to the scaled image. The original pixel payload and its resolution remain unchanged.

Optional `opacity` carries one number clamped to 0–1, from transparent to opaque. Absence means 1. Normal output omits zero rotation, unit scale and full opacity. The usual order is `at`, `layer`, `rotate`, `scale`, `opacity`, `locked`, `data`, `uuid`, omitting defaults. These fields belong to the image itself, independently of 3D model opacity and footprint placement.

### 20261028 — footprint library header

A current native library save still uses one `.kicad_mod` per footprint. After any initial comments, its root is `kicad_footprint_lib`. The root carries one integer `version`, informational `generator` and `generator_version` strings, and a nested `footprint` with the ordinary positional library ID and members. The normal generator is `kicad_footprint_editor` and the generator version is the major.minor string. The nested record normally omits these three header members. The wrapper has no positional library name.

- A wrapped file requires exactly one outer version before the first footprint. A missing or repeated version, a footprint before the version, an unknown outer member or a version above the supported ceiling fails normal loading. A wrapper without a footprint gives no usable library item.
- The grammar can read several nested footprints. Ordinary library loading uses one entry, the first in library-item name order. Keep one per file for interchange. The directory lookup identity is still the file stem.
- Direct `footprint` and legacy `module` roots remain readable. Bare footprint output may still carry its own header. Board-embedded footprints remain direct children of `kicad_pcb`. Never place a library envelope inside a board.
- For a nested footprint, use the enclosing date for version-sensitive reading. An explicit local date can raise that date, never lower it. Initial comments belong before the outermost record. Board placement locking is cleared when a footprint is loaded as a library item.

### 20261030 — live stackup tables

A top-level board `stackup_table` is a generated table. It is distinct from the physical stackup under board setup and from a footprint’s custom stackup. Its saved cells and formatting are part of the document. A reader can display the saved table without rebuilding it.

| Member | Meaning |
|---|---|
| `uuid`, optional `locked`, `layer` | Ordinary table identity, Boolean lock and documentation layer. Use the same layer restrictions as for drill charts. |
| `units`, `precision` | Units are `mm`, `inch` or `mils`. Default is `mm`. Decimal precision defaults to 3 and is clamped to 0–6. These govern displayed lengths. Stored geometry remains in mm. |
| Repeated `column` | In display order, each begins with `id`. Optional `name` is the heading string, `justify` is `left`, `center` or `right`, `width` is a length and `hide` is Boolean. Missing width or zero means automatic. Missing hide means visible. Write the ID before overrides, since a recognised ID supplies the default heading and alignment. |
| Optional `row_keys` | Repeated `key` entries each hold an integer row index and a string identity. Row zero is the heading. Keys associate saved formatting with data rows across regeneration. A repeated index takes the last value. |
| Ordinary table body | Preserve `column_count`, `column_widths`, `row_heights`, `border`, `separators` and `cells` including geometry, text and styles. Drill-specific filters, totals and symbol shapes are outside the stackup table. |

The default stackup columns, in order, are `layer`, `type`, `material`, `thickness`, `color`, `epsilon_r` and `loss_tangent`. All seven are visible. Thickness, relative permittivity and loss tangent are right-aligned. The others are left-aligned. Omit default units and precision on write. Hidden columns retain their position and settings even though they occupy no displayed cell column. The `hide` member also applies to drill chart columns from this date.

With no column records the schema defaults apply. An explicit list replaces the defaults. Keep the first occurrence of each recognised ID and discard unknown IDs for display. Clamp each width to 0–1,000 mm. Reject a total above 10,000 mm after clamping, an empty surviving set, no visible columns, a body column count below one or a non-documentation layer. For example, `F.Fab` is valid and `F.Cu` is invalid.

On refresh, the rows follow the board stackup, including one row per dielectric sublayer. Ordinary layer keys use `L:` followed by the canonical layer name, such as `L:F.Cu`. Dielectric keys use `D:`, the canonical copper layer immediately above, another colon and the zero-based sublayer index, such as `D:F.Cu:0`. Display names may change without changing these keys. An unspecified thickness differs from a measured zero.

### 20261031 — non-component pads

The positional type between pad number and shape is `non_component`. The number slot is still present, including when empty. The same spelling applies in both file contexts. The record retains the usual pad shape, dimensions and layers. Its ordinary drill is zero on load. An inner-only pad is supported with a custom footprint stackup. The pad can appear by number in a net-tie or jumper group under the ordinary group rules. When updating an associated footprint from schematic, its pad type does not protect its existing net. A copper pad with a matching incoming pin takes that net and a pad without a usable incoming net is disconnected. The checker’s mask, paste, layer and drill diagnostics are documented in the footprint checker specification. KiCad 10 has no corresponding native type.

### 20261217 — drill tolerances

Under board `setup`, the existing `drill_symbol_profile` gains an optional `tolerance` list after `freeze_assignments` and before assignments in normal output. Each child has positional values in millimetres.

| Child | Values in order | Scope |
|---|---|---|
| `plated` | Plus, minus | Default for plated drills |
| `non_plated` | Plus, minus | Default for non-plated drills |
| `drill` | Bare `plated` or `non_plated`, diameter, plus, minus | Exact diameter override within that class |

Both deviations are magnitudes. Input signs are ignored for these two values. The permitted interval is nominal diameter minus the second magnitude through nominal diameter plus the first. A later entry for the same class or override key replaces the earlier one. An exact class-and-diameter override replaces both default deviations. Without a matching override use only the corresponding class default. With neither, tolerance is unspecified. Explicit zero is meaningful. Backdrills have no tolerance from this profile. Omit the tolerance list when there are no defaults or overrides.

The new drill chart column ID is `tolerance`. It is right-aligned and absent from the default visible set. A stated symmetric tolerance uses ±, an asymmetric tolerance displays the positive and negative deviations separately, and an unstated tolerance displays `UNSPECIFIED`. A group with differing values, including a mixture of stated and unstated, displays `VARIES`. The chart uses its own display units and precision.

**Example.** Give plated holes a default of 0.08 mm above and 0.04 mm below nominal. Override the plated 0.8 mm diameter with 0.03 mm in both directions. That drill spans 0.77–0.83 mm. A plated 1 mm drill spans 0.96–1.08 mm. A non-plated 0.8 mm hole remains unspecified.

### Other compatibility details

The reviewed writer also retains a true `locked` on footprint property fields. Keep it independent of text `unlocked`, which controls upright orientation. Secondary and tertiary drill records on pads and vias are emitted only with positive diameter and a defined start layer. These writer corrections have no separate board version date. For a custom footprint property, an explicit effects record preserves the stored style, including automatic thickness. A record without effects may use the board’s style defaults when a board is available. Preserve original footprint-local polygon points when their transform matches the placed geometry to prevent drift on save. A collinear modern three-point PCB arc loads as a segment with the same start, end and UUID, in routing or graphic geometry as applicable. Legacy pad nets can have names that lex like numbers. Resolve each `net` form independently and apply the existing net-code/name precedence to that occurrence.

A dielectric sublayer can carry `epsilon_r`, `loss_tangent`, `spec_frequency` and `dielectric_model` independently of a material name. The writer preserves effective non-default values with unspecified material and writes the unspecified-material value explicitly when omission would restore a default material. Keep each frequency with its own sublayer. These fixes do not change the original version of the stackup grammar.

## Compatibility and writer policy

A production reader should read an older declared version when it understands
the forms actually present, rather than requiring the current date-version.
It must reject or preserve-with-warning a version later than its supported
maximum.

### Required writer behavior

Saving a board is an upgrade to the writer's target format. The default and
safe policy is conversion: write the current format version and current
spellings, even if the input declared an older version. Do not preserve an old
version number while writing fields or geometry introduced later; that creates
a self-contradictory document. Do not attempt a historical spelling-only
rewrite either: version-specific export is a true downgrade operation and
requires conversion or removal of every unsupported construct.

Consequently, a minimal clean-room writer supports one target, declares that
target's version, and converts successfully decoded older data into it. A
writer offering a user-selected old target must be an explicit downgrade
feature. It must reject the request, or preserve a lossless original, whenever
the board has a construct it cannot faithfully represent in that target.

The following version transitions are useful for a dedicated downgrade writer,
but are not a license to retain an old header with new data:

Except where a date changes the interpretation or grammar of a form, readers
should accept recognized, structurally valid forms even if a hand-edited file
declares an earlier date. The date then controls output eligibility. Important
exceptions are the legacy/current arc interpretation, version-selected lexical
rules, and constructs whose parser explicitly requires their introduction date,
such as thieving zone fill. Do not reject an ellipse, footprint height, group,
or `module` solely because its declared date is earlier than the usual writer
milestone.

| Version range or historical spelling | Required reader behavior |
| --- | --- |
| before `20200512` | Use `page`; `paper` begins at `20200512`. |
| before `20201115` | Writers use `module`; `footprint` begins at `20201115`. Readers accept both root spellings for compatibility, including an unversioned board. |
| through `20210925` | Interpret a circular arc using center/start-point/angle legacy geometry rather than current start/mid/end geometry. |
| before `20251028` | Non-pad connected objects use code-only net references; pads use code plus name. Name-only object net references begin at `20251028`. |
| before `20230924` | Presence-style booleans are the historical form; normalized `yes`/`no` begins at `20230924`. |
| `tstamp` | Accept as the former name of `uuid`. |
| group files from `20200811` through before `20231215` | Accept `id` as the former group UUID member. |
| legacy graphic fill | Accept boolean fill; retain historical cached fill and segment data. |
| older footprints | Accept `at` placement and their pre-transform child coordinate frame. Current affine `transform` placement begins at `20260616`. |

The reader's additional forward-compatible milestones are: `20260410`
(extruded 3D bodies), `20260508` (ellipses), `20260511` (frequency-dependent
stackup dielectric models), `20260512` (net chains), `20260513` (copper
thieving), `20260521` (pad simulation type), `20260603` (table-cell knockout),
`20260623` (reference-image scale correction), `20260624` (geometric
constraints), `20260728` (grid items), `20260816` (via stitching and
guarding), `20260818` (line endings), `20260826` (font bold/thickness
semantics), `20260828` (exclude-from-simulation), `20260830` (via stacks),
`20260831` (custom user properties), `20260901` (drill charts and maps),
`20260930` (extruded-body UUID), `20261017` (footprint height), and `20261018`
(linked placement-rule areas). A reader claiming support through `20261018`
must recognize or losslessly retain each of these forms.

### Later-milestone forms

The following layouts complete the later milestone list. A `20260206` writer
must not emit them. It must either perform the stated lossless conversion or
refuse the write; retaining the newer syntax beneath an older header is not
valid output.

| Milestone | Form and handling |
| --- | --- |
| `20260410` | A footprint typed 3D body begins with a `model` whose first child is exactly `type extruded`, not a model path followed by that child. Its members are `hide`, `overall_height`, `body_pcb_gap`, `layer` (`auto`, `pad_bbox`, or a layer name), `material` (`plastic`, `matte`, `metal`, or `copper`), `color` (`unspecified` or RGBA), and `offset`, `scale`, and `rotate`, each carrying an `xyz` triple. Its identity `uuid` begins at `20260930`. A target before `20260410` cannot represent the body. A lossless reader must retain a `model` whose first child is an unrecognized `type` verbatim; a semantic strict mode may additionally report the type as unsupported. |
| `20260511` | A dielectric stackup sublayer may carry `dielectric_model constant` or `dielectric_model djordjevic_sarkar`, plus numeric `spec_frequency`. Earlier targets cannot represent either member. |
| `20260521` | A pad may carry `sim_electrical_type source` or `sim_electrical_type sink`. |
| `20260603` | A `table_cell` may carry Boolean `knockout`. This is the ordinary text-box knockout member, scoped to a table cell. |
| `20260623` | This is a scale interpretation change, not a new image syntax. An image has `at`, `layer`, optional numeric `scale`, optional `locked`, embedded base64 `data`, `uuid`, and optional custom properties. Missing scale means 1. On reading an older image, multiply stored scale by corrected PPI divided by legacy PPI; when downgrading, apply the reciprocal. The decoder supplies horizontal resolution and its unit: current PPI is the nearest integer after converting pixels/cm by 2.54, or the nearest integer horizontal pixels/inch. Legacy PPI first converts that decoder-supplied horizontal resolution to an integer: it therefore truncates both pixels/cm and pixels/inch, and only then converts and rounds the pixels/cm value. If no usable horizontal physical-resolution value is supplied, both are 300 PPI. This covers PNG pHYs and any JPEG/BMP metadata exposed through the image decoder; the format itself does not separately parse JFIF or EXIF. A BMP follows the pixels/cm branch when the active decoder reports pixels/cm; this is decoder metadata, not a BMP-specific file-format rule. Write a finite scale with enough significant decimal digits to round-trip its binary value; shortest round-trip decimal is recommended, and no coarser fixed precision is required. |
| `20260816` | Via stitching/guarding is a `generated` record with type `via_stitch`, normal generator identity, name, layer, templates, and members. Its settings are `pitch`, numeric `layout` (`0` plain, `1` staggered, `2` Poisson), numeric `mode` (`0` stitch, `1` guard), `seed`, origin offsets, net names, excluded cells or positions, and outline. A target without the generator drops only editability if an explicit lossy downgrade policy permits it; generated copper remains ordinary board content. |
| `20260818` | A graphic may carry `start_shape` or `end_shape`, followed by `arrow`, `circle`, `square`, `arrow_open`, or `none`, and optional `length`, `width`, and `stroke`. Earlier output must lower the ending to ordinary graphic geometry or refuse. |
| `20260826` | No new text syntax. For a bold stroke font, old `thickness` stores the rendered bold width; new `thickness` stores the base width and bold multiplies it by 1.6. The rounding is in internal board units (one million per millimetre): a 0.15 mm base becomes 0.24 mm. A writer targeting an earlier version must write that rounded rendered width. A missing face is a stroke font; explicit `KiCad Font` and `Default Font` are also stroke fonts. Other resolved faces are outline fonts and do not use this conversion. |
| `20260828` | The footprint `attr` atom `exclude_from_sim`, and its variant Boolean override, are introduced here. |
| `20260830` | A microvia stack is a separate `generated` record, not a via padstack: `(generated (uuid UUID) (type via_stack) (name STRING) (layer LAYER) (origin (xy X Y)) (start_layer STRING) (end_layer STRING) (style "stacked"|"staggered") (filled yes|no) (capped yes|no) (use_netclass yes|no) (preset STRING) (pitch LENGTH) (via_size LENGTH) (via_drill LENGTH) [(hops (pts (xy X Y)...))] (members UUID...))`. `origin` and the displayed settings are canonical output; a tolerant reader may default an absent origin to `(0,0)`. It owns the listed ordinary vias and, for a staggered stack, its short connecting tracks. The record supplies editability and regeneration settings; the member objects supply the board copper. A regenerated stack uses one microvia for each adjacent copper-layer pair from `start_layer` through `end_layer`; `stacked` makes those hops coaxial, while `staggered` places them at the hop points and joins successive hops. |
| `20260831` | `custom_property` is an object member with name and value, including on footprints and pads. |
| `20261018` | A placement-rule area may carry `link` with a link UUID and Boolean `placement`, `routing`, `connected_routing`, `other_items`, `group_items`, and `locked_items`, plus optional anchor UUID. `link` is a child of that zone's `placement` member; it is not valid directly on an ordinary zone. |

For a newer unknown or unsupported typed form, lossless retention is suitable
for an editor that does not claim a `20260206` rewrite. It is not permission to
emit that form in `20260206` output.

The `uuid` spelling was introduced incrementally for different object families,
so a downgrade writer must use the exact target-version capability table for
the object it writes rather than applying one board-wide "uuid introduction"
date. A normal current writer always emits `uuid`; its reader accepts both
`uuid` and `tstamp`.

A PCB reference point has `at` (X/Y), `size`, `layer`, `uuid`, and optional
custom properties. In a legacy footprint, its `at` coordinates are in board
space; convert them with the full inverse footprint transform, including scale,
when changing to library-frame storage. A point whose placement/frame cannot be
resolved must remain opaque or block conversion.

### Conversion of old arcs and footprints

For a board whose declared version is through `20210925`, a graphic or
footprint arc has the legacy layout `(start CX CY) (end SX SY) (angle A)`.
`start` is the centre C, `end` is the start point S, and A is the signed sweep
in degrees. Convert it to the current representation by keeping S as the
current start point, rotating S around C by the legacy clockwise sweep A
divided by two to obtain the current midpoint, and rotating S around C by the
legacy clockwise sweep A to obtain the current end point. This historical
`angle` is a sweep parameter, not an ordinary placement rotation: positive A
is clockwise on screen. Retain its sign and do not take an absolute value of A.

Before `20260616`, the footprint placement is `(at TX TY [R])` and normally has
unit scale. Its common child geometry and pads are footprint-relative: retain
their local coordinates, use translate TX/TY, rotate R, and write scale 1/1 in
the current transform. A malformed-but-recoverable legacy `transform` with a
non-unit scale must be retained as a transform; it cannot be represented by
`at`. For its old board-frame zone outlines, apply the full inverse transform,
including scale. There are two important exceptions. Legacy footprint text
has a footprint-relative position but an absolute board-frame angle. Convert
its angle to the current footprint-frame value by subtracting R, the footprint
rotation, while retaining its local position: do not scale that position. This
applies both to `fp_text` and to footprint `property` fields. Legacy footprint
points are also stored in board coordinates and require the full inverse
transform. A converter that cannot distinguish these cases must retain the
affected record verbatim or refuse conversion rather than guessing.

The `20260206` footprint form still uses this legacy `at` coordinate frame.
Consequently, a legacy child whose frame cannot be resolved may remain unchanged
when writing `20260206`. That is not a licence to call a partly rewritten
footprint verbatim: normalize another child only when that child's conversion
is independently known to preserve its geometry and meaning. An `at` angle of
zero may be omitted, including for a footprint child under rotated placement;
omission means zero.

Older files can contain presence-only booleans, old arc syntax, old net-code
references, and deprecated zone fill caches at the same time. A reader should
select these interpretations from the declared version, not merely from which
fields happen to be present.

For a minimal interoperable board writer, create the header, layer list, nets,
footprints/pads, graphics, tracks, vias, and zones that the application owns.
Emit decimal millimetre values and normalized `yes`/`no` booleans.  Assign a
unique UUID to every persisted object and keep it stable across ordinary edits.

For a lossless editor, parse the whole expression tree, bind known forms to its
internal objects, and retain every unknown form at its original parent.  Do not
drop unsupported stackup, padstack, zone-fill, variant, generator, constraint,
or embedded-resource data. A source-preserving mode retains the declared
format version. A canonical writer deliberately chooses a target, migrates or
downgrades as required, and must not claim a version whose required constructs
it cannot emit correctly.
