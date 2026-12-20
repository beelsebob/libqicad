# KiCad Footprint File Format

## Scope

A KiCad footprint-library item is a UTF-8 S-expression file whose customary
extension is `.kicad_mod`.  One file contains one `footprint` record.  The
record is also used, with additional board-instance data, inside a
`.kicad_pcb` board file.  This document specifies the library-file form and
identifies the members that are meaningful only on a board instance.

Shared terminology for strict reading, lossless preservation, versions, UUIDs,
and text markup is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

A format date identifies the file grammar. The KiCad 10 baseline writer uses `20260206`. The reviewed KiCad 11 reader and native library writer reach `20261217`. The footprint header has its own version sequence from `20261028`. Footprint bodies share the board grammar. Use the greater of the enclosing version and any explicit local version. A bare legacy standalone record without a version uses the unversioned baseline, before the `20201116` version member. The board fallback of `20201115` does not apply to that record.

A current native library save still uses one `.kicad_mod` per footprint. After any initial comments, its root is `kicad_footprint_lib`. The root carries one integer `version`, informational `generator` and `generator_version` strings, and a nested `footprint` with the ordinary positional library ID and members. The normal generator is `kicad_footprint_editor` and the generator version is the major.minor string. The nested record normally omits these three header members. The wrapper has no positional library name.

- A wrapped file requires exactly one outer version before the first footprint. A missing or repeated version, a footprint before the version, an unknown outer member or a version above the supported ceiling fails normal loading. A wrapper without a footprint gives no usable library item.
- The grammar can read several nested footprints. Ordinary library loading uses one entry, the first in library-item name order. Keep one per file for interchange. The directory lookup identity is still the file stem.
- Direct `footprint` and legacy `module` roots remain readable. Bare footprint output may still carry its own header. Board-embedded footprints remain direct children of `kicad_pcb`. Never place a library envelope inside a board.
- For a nested footprint, use the enclosing date for version-sensitive reading. An explicit local date can raise that date, never lower it. Initial comments belong before the outermost record. Board placement locking is cleared when a footprint is loaded as a library item.

From `20261025`, images can carry `rotate` and `opacity`. The `20261030` live board stackup table and `20261217` board drill tolerance profile do not appear inside footprints. See the later format changes in [PCB File Format](PCB%20File%20Format.md).

Version gates that apply to equivalent board objects also apply to objects
inside a footprint. In particular, legacy centre/start/angle arcs apply through
`20210925`; direct graphic `width` rather than `stroke` applies before
`20211229`; group `id` is the historical identity spelling from `20200811`
through `20231215`; and numeric net codes ceased to be current output at
`20251028`. Groups themselves begin at `20200811`. These dates constrain
normal output, not general compatibility intake: a reader may accept a
structurally valid group outside its historical range and must treat either
`id` or `uuid` as its identity, not discard the `id`.

All coordinates, sizes, widths, clearances, offsets, and distances are decimal
millimetres.  Angles are decimal degrees.  Local footprint X increases right
and local Y increases down.  An ordinary positive rotation is
counter-clockwise when viewed on screen: positive 90° maps a local `(x,y)` to
`(y,-x)`.  UUIDs are canonical UUID strings and identify local objects for
groups and other references.

## Lexical form

The file is a parenthesized S-expression document.  A list begins with a
keyword atom and ends at its matching right parenthesis.  Space, tab, carriage
return, and line feed separate tokens.  A comment begins with `#` only when
that is the first non-white character of a physical line; it runs to the end
of that line.

Double quote is the string delimiter. An unquoted atom cannot contain white
space or parentheses. From version `20240706`, it also cannot contain vertical
bar: `|` is its own token, even when adjacent to other text. Before that
version, vertical bar is an ordinary unquoted-atom character. A string-valued position may accept an
unquoted atom when it has no separators, but a writer should quote all names,
text, paths, layer names, pad numbers, and other user-supplied strings.

Readers decode quote, backslash, `a`, `b`, `f`, `n`, `r`, `t`, and `v`
backslash escapes, plus one-to-three-digit octal and one-to-two-digit
hexadecimal byte escapes.  There are no Unicode escapes.  A raw newline is not
allowed inside a quoted string.  Numbers may have a sign, decimal point, and
exponent; integer spelling is valid for a decimal quantity.

The normalized boolean form is `(NAME yes)` or `(NAME no)`. Presence-only
`(NAME)` is a legacy true form only for members that historically used it; it
is not a general rule for every Boolean. In footprint content this includes
footprint `locked` and `placed`; text, model, and typed-body `hide`; font
`bold` and `italic`; graphic, text-box, barcode, dimension, and pad `locked`;
pad `remove_unused_layers` and `keep_end_layers`; and legacy teardrop flags.
Readers should also accept historical `true` and `false` for those Boolean
members. A current writer uses `yes` and `no`. In particular, do not extend
the presence form to every Boolean: `fp_text` `locked` and `unlocked`, group
and zone `locked`, table `locked`, and ordinary Boolean members require an
explicit value. Generic graphics, text boxes, barcodes, dimensions, the
footprint itself, and pads retain their historical presence-form `locked`
compatibility.

## Document grammar

The following notation is data grammar: brackets mean optional material and an
ellipsis means repetition.  Child lists may occur in any order unless a form
below says otherwise.

`footprint-file = footprint-record | wrapped-library-item`

A wrapped library item has a `kicad_footprint_lib` root with the header and footprint described above.

`footprint-record = ( footprint LIBRARY-ID footprint-member... )`

`LIBRARY-ID` is normally the item name in a library file, such as `SOIC-8`.
When the record is embedded in a board it can be a qualified `library:item`
identifier. The first colon is the library/item separator; a colon is not valid
in the item-name portion. A permissive reader may repair an old malformed name,
but a writer must not create one. The historical root keyword is `module`;
readers should accept it at every declared version, but writers must use
`footprint`.

The usual initial members are:

| Member | Layout and meaning |
| --- | --- |
| `version` | `(version INTEGER)`. Written in the header for wrapped output. A bare legacy file can omit it. |
| `generator` | `(generator STRING)`; producer identity only. |
| `generator_version` | `(generator_version STRING)`; producer version only. |
| `layer` | `(layer LAYER-NAME)`.  A footprint is on `F.Cu` or `B.Cu`. |
| `uuid` | `(uuid UUID)`, the current identity member. |
| `tstamp` | Legacy spelling of `uuid`; read it but write `uuid`. |
| `locked`, `placed` | Boolean members. `placed` is board-instance state and is normally absent from a library. |
| `transform` | Board-instance placement transform, described below. |
| `at` | Legacy board-instance placement: `(at X Y [ANGLE])`. |
| `descr`, `tags` | `(descr STRING)` and `(tags STRING)`. |
| `constraint` | Geometric editing relationship, from `20260624`; see [Footprint-scoped geometric constraints](#footprint-scoped-geometric-constraints). |

In a library file, local child coordinates are written directly. It normally
has neither `at` nor `transform`. In a board, a footprint declaring version
`20260616` or later uses `transform` to map those local coordinates to board
coordinates:

`(transform (translate X Y) (rotate ANGLE) (scale SX SY))`

All three child lists are written by that format. `SX` and `SY` must be finite
and greater than zero. Before `20260616`, a board footprint uses `at`; its
translation and rotation correspond to `translate` and `rotate` with unit
scale. The transform rotation follows the same counter-clockwise-on-screen
convention as an `at` angle. Readers accept both placement forms for recovery, but must
use the declared version to choose the child-coordinate interpretation and any
legacy conversion. A `transform` with a non-unit scale cannot be represented
by an old `at` form. A strict conversion to a pre-`20260616` file must therefore
fail rather than discard or bake that scale; a compatibility reader may retain
the transform exactly even if the declared date is older. Changing an input
whose version is later than the writer's target is a downgrade, not an ordinary
save: require explicit downgrade authority even when every conversion is
lossless.

A placed footprint angle uses the board's front view on either side.
A side flip about the anchor across a horizontal line changes angle
`a` to `-a`. A flip across a vertical line changes it to `180° - a`.
Angles are equivalent modulo 360°. Reflect the children's geometry and
orientations and swap the paired layers of layer-bearing children, including
pad layer sets and applicable layer-specific pad data. Apply each child's
coordinate convention for the file version. Footprint points have no layer
swap. Retain the footprint's scale, `private_layers` and `stackup` lists,
and the model-space offsets, scales and rotations. The model placement
uses the footprint's side and transform.

## Footprint metadata and attributes

The following direct members are accepted.  Board-instance members should be
preserved by a library manager even when it does not use them.

| Member | Layout |
| --- | --- |
| Field/property | `(property NAME VALUE text-members...)` |
| Schematic path | `(path STRING)` |
| Sheet data | `(sheetname STRING)` and `(sheetfile STRING)` |
| Height | `(height LENGTH)` |
| Layer privacy | `(private_layers LAYER-NAME...)` |
| Net-tie groups | `(net_tie_pad_groups STRING...)` |
| Jumper setting | `(duplicate_pad_numbers_are_jumpers BOOL)` |
| Jumper groups | `(jumper_pad_groups (PAD-NUMBER...)...)`; each inner list has no head keyword. |
| Local mask margin | `(solder_mask_margin LENGTH)` |
| Local paste margin | `(solder_paste_margin LENGTH)` |
| Local paste ratio | `(solder_paste_margin_ratio NUMBER)` |
| Local clearance | `(clearance LENGTH)` |
| Local zone connection | `(zone_connect INTEGER)`; `-1` inherited, `0` none, `1` thermal, `2` solid, `3` through-hole-only thermal |
| Component classes | `(component_classes (class NAME)...)` |
| Embedded fonts | `(embedded_fonts BOOL)` |
| Embedded resources | `(embedded_files ...)`; retain opaque data if unsupported. |
| User data | `(custom_property NAME VALUE)` |

An absent `solder_mask_margin`, `solder_paste_margin`,
`solder_paste_margin_ratio` or `clearance` leaves that override inherited.
An explicit zero is representable at both footprint and pad scope in
versions after `20240201`. At or before `20240201`, a stored zero for any
of these four members means inherit. A writer targeting that older format
must report an unrepresentable zero override if dropping it would change the
effective setting. An absent `zone_connect` or an explicit `-1` means
inherit. Writers omit the inherited value. `(zone_connect 0)` explicitly
requests no zone connection.

Local clearance is a pad override inherited by pads in this footprint. A pad's
own `clearance` takes precedence when present. It is not a clearance setting
for footprint graphic copper, text, or other non-pad children. In a board, its
full interaction with custom clearance rules, net classes, zones, and the
board minimum is specified in [Design Rules File Format — Clearance
resolution](Design%20Rules%20File%20Format.md#clearance-resolution).

Within an embedded file, encoded data uses bar delimiters: `(data | BASE64-TEXT... |)`.
From the embedded-files format onward, `|` is a standalone delimiter token even
when it touches adjacent data, so `(data |abc|)` is equivalent to the spaced
form. The data itself is a sequence of atom chunks between the bars.

Each jumper-group pad number is a string token. A numeric-looking pad number
therefore must be quoted; `(jumper_pad_groups ("1" "2"))` is valid whereas
unquoted `1` is not. A non-numeric safe atom can be unquoted on input, but a
writer should quote every pad number.

`property` is a field, not merely a name/value association.  Its remaining
members use the same text layout as `fp_text`: normally `at`, `layer`,
`effects`, and `uuid`, with optional `hide` and `unlocked`.  Current files
use properties for reference, value, and user fields.  Readers must also read
the older dedicated `fp_text reference` and `fp_text value` records.
`Reference`, `Value`, `Datasheet` and `Description` are the four built-in
fields. A reader supplies the built-in fields if omitted. To clear one,
retain the field with empty text. Other fields can be removed. The
`Description` field is independent of the footprint's library metadata
`(descr ...)`.

A user field has a single valid layer name. The grammar does not require
a Fab layer or tie the field's layer to the footprint's side. A hidden field
at the origin on that side's Fab layer is one valid convention.

`attr` is a flat list:

`(attr smd through_hole board_only exclude_from_pos_files exclude_from_bom exclude_from_sim allow_missing_courtyard dnp allow_soldermask_bridges)`

Each atom is independently optional. KiCad reads and can write both `smd`
and `through_hole` together. Both flags are then set, with no precedence
assigned by the file. A tool that sets a single declared type can clear the
other flag. With neither set, the declared type is unspecified. `board_only`
is an independent flag for a footprint outside schematic association. It may
coexist with either type. The old atom `virtual` means both
`exclude_from_pos_files` and
`exclude_from_bom`. Readers accept `virtual` at every declared version for
compatibility; writers must emit its two current replacements. The
`exclude_from_sim` atom begins at `20260828`; a `20260206` writer must omit it
or refuse the requested target rather than emit it beneath that earlier version.

`stackup`, when present, contains one or more `(layer LAYER-NAME)` lists and
selects the footprint's inner-layer treatment.  `units` carries gate-swap
metadata in the form `(units (unit (name STRING) (pins PAD-NUMBER...))...)`.
Unknown extensions must be retained rather than reinterpreted.

`component_classes` stores static assignments, interpreted as a set. A
writer may sort and deduplicate them and omit the empty list. Effective
membership can also include [project assignments](Project%20File%20Format.md#component-classes-and-tuning-profiles)
evaluated for the footprint. A file save does not materialize those
dynamic classes in this member. Editing static assignments can still affect a
dynamic rule that tests the footprint's fields or other properties.

`placed` is placement-status metadata used by automatic placement. It is
independent of position, angle and side. An ordinary coordinate or side
edit does not imply any particular value.

`Reference` is text. Duplicate references, an empty reference and `REF**`
are all readable on a board. They do not provide reliable schematic
association or a unique selection key. Schematic-parity DRC can report
duplicate references. An editing tool may also warn about them.

## Text, fields, and effects

A footprint text record has this layout:

`(fp_text ROLE TEXT text-member...)`

`ROLE` is exactly `reference`, `value`, or `user`.  `TEXT` is normally quoted.
The standard text members are:

| Member | Layout |
| --- | --- |
| Position | `(at X Y [ANGLE])` |
| Layer | `(layer LAYER-NAME)` |
| Effects | `(effects (font font-member...) [(justify JUSTIFY-ATOM...)] [(hide BOOL)])` |
| Identity | `(uuid UUID)` or legacy `(tstamp UUID)` |
| Legacy/current field visibility | `(hide BOOL)` as a sibling of `effects` |
| Keep-upright control | `(unlocked BOOL)` |
| Lock | `(locked BOOL)` |

`font` contains `(size HEIGHT WIDTH)` and may contain `(face STRING)`,
`(line_spacing NUMBER)`, `(thickness LENGTH)`, `(color R G B A)`, `bold`, and
`italic`.  `justify` accepts `left` or `right`, `top` or `bottom`, and
`mirror`; omission means centred on that axis. `justify` is always a nested
list. Older text records can carry `(hide BOOL)` inside `effects`; current
field output carries it as a sibling text member. Readers must accept both
locations. If both occur, normal compatibility parsing applies them in physical
file order, so the later occurrence wins; there is no universal sibling
precedence. A strict reader may accept duplicates only when their decoded
Boolean values agree; it must reject a conflict and write one canonical sibling
member. `unlocked` is not the inverse of `locked`; it controls automatic
upright behaviour for ordinary `fp_text` and `property` fields only. Its sense
is inverted: omission and `(unlocked no)` mean keep-upright is enabled, while
`(unlocked yes)` disables it. It does not apply to `fp_text_box` or table cells.

For ordinary `fp_text` and `property` records, `X` and `Y` in `at` are
footprint-relative but the written `ANGLE` is the effective board-frame angle,
including footprint orientation. On input, obtain the library-relative text
angle by removing that orientation. With keep-upright enabled, drawing maps
the effective angle into `(-90°, 90°]`: 90° stays 90°, while angles strictly
above 90° through 270° inclusive are shifted by 180°. This drawing choice does
not alter justification, and mirror state is independent.

When an operation changes the footprint orientation, KiCad may instead apply a
mutating upright correction. For a stored angle in `[180°, 360°)`, it changes
the stored angle and reverses both horizontal and vertical justification; a
subsequent writer serializes that changed state. This must not be confused with
the non-mutating draw-time choice. Text boxes and table cells have
footprint-relative text angles and do not perform either `(unlocked)` handling
or this automatic upright normalization.

Footprint text variables—including the complete footprint/pad/net vocabulary,
variant-aware field values, `PROPERTY.NAME`, and the local variables available
to barcode, dimension, text-box, and table-cell text—are defined in the
[PCB file-format text-variable section](PCB%20File%20Format.md#footprint-context-text-variables).
They are rendered substitutions only and must not be expanded during ordinary
footprint-file parsing or lossless writing.

Text boxes use `fp_text_box`; tables use `table`; and a footprint can also
contain `barcode` and `image`.  Their geometry and text formatting use the
same coordinate, stroke, fill, and effects conventions.  Preserve unknown
members of these extensible graphical records.

## Graphic primitives

Footprint graphics use `fp_line`, `fp_rect`, `fp_circle`, `fp_arc`, `fp_poly`,
`fp_curve`, `fp_ellipse`, and `fp_ellipse_arc`.  Their points are local.

| Primitive | Geometry members |
| --- | --- |
| Line | `(start X Y)` and `(end X Y)` |
| Rectangle | `(start X Y)` and `(end X Y)`, optionally `(radius R)` |
| Circle | `(center X Y)` and `(end X Y)` |
| Circular arc | `(start X Y)`, `(mid X Y)`, `(end X Y)` |
| Polygon | `(pts (xy X Y)...)` |
| Cubic curve | `(pts (xy X Y) (xy X Y) (xy X Y) (xy X Y))` for start, two controls, end |
| Ellipse | centre, major radius, minor radius, and rotation-angle members |
| Elliptical arc | ellipse members plus start and end angle members |

The ellipse and elliptical-arc angle convention is the board's *ellipse*
exception, rather than its ordinary placement-angle convention: the two radii
are semi-axis lengths; start and end are parametric degrees in the rotated
ellipse's local frame, measured from its positive major axis; and positive
angles run clockwise on the Y-down canvas.  See [PCB File
Format — Points, graphics, stroke, and fill](PCB%20File%20Format.md#points-graphics-stroke-and-fill) for the complete endpoint
construction and sweep rule.

An `image` child uses the board reference-image layout.  Its `at` point is the
image centre. In a standalone library drawing it uses the drawing coordinates.
In a placed footprint on a saved board, both `at` and `rotate` are already in
board coordinates. Applying the parent placement again moves and turns the
picture twice. An omitted image angle is zero. A side flip mirrors the saved
raster as well as changing the angle. A left–right footprint flip reverses
the raster rows and gives 180° minus the old image angle. A left–right flip
of the image alone reverses columns and negates the angle. A top–bottom
flip of either reverses rows and negates the angle.
Its pixels run rightward and downward, and its displayed size is determined by
the decoded horizontal PPI and stored scale, with 300 PPI as the fallback.
See [PCB File Format — Reference images](PCB%20File%20Format.md#reference-images) for sizing, placement and flip examples.

Every ordinary graphic has `(layer LAYER-NAME)`, an identity member, and a
stroke; closed primitives may also have fill.  Stroke is:

`(stroke (width W) (type STYLE) [(color R G B A)])`

`STYLE` is one of `solid`, `dash`, `dot`, `dash_dot`, `dash_dot_dot`, or
`default`.  Fill is `(fill yes)`, `(fill no)`, `(fill hatch)`,
`(fill reverse_hatch)`, or `(fill cross_hatch)`.  The spellings use underscores.
Old graphic forms use direct `(width W)` in place of `stroke`; it converts to
a solid stroke of the same width.

## Pads

A pad begins with three positional values followed by child members:

`(pad NUMBER TYPE SHAPE pad-member...)`

`TYPE` is `thru_hole`, `smd`, `connect`, `np_thru_hole`, or from `20261031` also `non_component`.  `SHAPE` is
`circle`, `rect`, `oval`, `trapezoid`, `roundrect`, or `custom`.  There are no
`round-rect` or `chamfered-rect` shape atoms.  A chamfered rounded rectangle is
`roundrect` plus `roundrect_rratio`, `chamfer_ratio`, and a `chamfer` list whose
members are `top_left`, `top_right`, `bottom_left`, and `bottom_right`.
`NUMBER` may be an unquoted number token in the pad header, so `(pad 1 smd
rect ...)` is valid; the stricter quoting rule applies only inside
`jumper_pad_groups`.

Core pad members are:

| Member | Layout |
| --- | --- |
| Position | `(at X Y [ANGLE])` |
| Copper size | `(size WIDTH HEIGHT)` |
| Layer set | `(layers LAYER-NAME...)`; `*.Cu` and `*.Mask` are permitted wildcards |
| Round drill | `(drill DIAMETER [(offset X Y)])` |
| Oblong drill | `(drill oval WIDTH HEIGHT [(offset X Y)])` |
| Net on a board | `(net NET-NAME)` |
| Electrical names | `(pinfunction STRING)` and `(pintype STRING)` |
| Identity | `(uuid UUID)` |
| Generic pad property | `(property pad_prop_bga|pad_prop_fiducial_glob|pad_prop_fiducial_loc|pad_prop_testpoint|pad_prop_heatsink|pad_prop_castellated|pad_prop_mechanical|pad_prop_pressfit)` |

The position in `at` is footprint-local.  Its optional angle, however, is
the pad's absolute board angle—not a footprint-relative angle.  It is the
library-relative pad rotation plus the placed footprint's rotation; a missing
angle means absolute zero.  This rule has no version split.  A standalone
`.kicad_mod` has an identity footprint placement, so absolute and local angles
coincide numerically.

Despite its historical placement inside `drill`, the optional `offset` is the
front copper shape's offset from the pad/drill centre.  It does **not** move
the centre of either a round hole or an oblong slot.  Per-layer padstack
offsets likewise belong to their corresponding copper lands.  Their X/Y
components are expressed in the pad's own axes: footprint scaling is applied
in that frame, then the effective pad angle rotates the resulting vector.
Custom-pad primitive coordinates use the same pad-local frame and rotate with
the effective pad angle, rather than independently with just the footprint.

Further common members are `rect_delta`, `die_length`, `die_delay`,
`solder_mask_margin`, `solder_paste_margin`, `solder_paste_margin_ratio`,
`clearance`, `zone_connect`, `thermal_bridge_width`, `thermal_bridge_angle`,
`thermal_gap`, `remove_unused_layers`, `keep_end_layers`,
`zone_layer_connections`, `locked`, and `custom_property`.  Through-hole pads
may have `backdrill`, `tertiary_drill`, and post-machining forms. A custom pad
has `(options (clearance outline|convexhull) (anchor rect|circle))`, followed
by `(primitives ...)`. The anchor is the simple copper shape at the pad centre
and size to which custom primitives are added; it is part of the effective
copper and hit-test shape, not opaque metadata. It defaults to `rect` when
missing. A rectangular anchor uses the full width and height; a circular anchor
uses the stored width as its diameter. In a custom padstack, each custom
copper-layer record has its own options/anchor. Complex padstacks and custom-pad
`primitives` are extensible; preserve any member not implemented by the reader
rather than flattening it to a simple pad.

`clearance outline` makes an ordinary zone-clearance knockout use the grown
effective copper outline. `clearance convexhull` instead takes the convex hull
after growing that outline by the applicable gap. Template-vector thermals
have their own outline-based construction; their envelope is never replaced
by this convex hull.

A custom pad may put proxy thermal-template vectors in `primitives`:
`(gr_vector (start X1 Y1) (end X2 Y2))`. This form first appears in version
`20230913`. The canonical vector has only those two point children. It is not
pad copper or a graphic; it selects a thermal-spoke centre line on that
effective padstack layer. Its endpoints use the normal pad-local primitive
frame, including pad rotation, layer offset, and any footprint-scale rebake.

If an effective layer supplies one or more vectors, it uses template thermals
and does not generate the standard four spokes. If it supplies none, it uses
the standard four spokes. Padstack read-through determines the effective
primitive list; an explicitly empty layer list does not merge with another
list. The inner endpoint is `start` when it is inside the actual effective
copper polygon, otherwise `end` when that is inside; a vector with neither
endpoint inside is ignored. A usable vector is trimmed to that actual outline
grown by the resolved thermal gap, then made into a square-ended bridge at the
resolved bridge width. The vector ignores `thermal_bridge_angle`, and any
graphic-style width or stroke decoration has no effect and is omitted by
canonical output. See [PCB File Format — Zones and fills](PCB%20File%20Format.md#zones-and-fills)
for the complete endpoint, clipping, and landing rules.

The layouts omitted from the compact pad table are:

| Member | Layout and interpretation |
| --- | --- |
| Rectangle delta | `(rect_delta DX DY)` |
| Die delay | `(die_delay TIME)`. From `20250927`, the number is in picoseconds. Before that date, it is a length in millimetres. There is no lossless unit conversion between them: preserve the old tagged length or refuse a semantic current-format rewrite unless a propagation model has been supplied independently. |
| Zone connection | `(zone_connect INTEGER)` |
| Zone-layer overrides | `(zone_layer_connections LAYER-NAME...)` |
| Thermal spoke width | `(thermal_bridge_width LENGTH)`. `thermal_width` is its legacy spelling; they name the same pad setting. |
| Thermal spoke angle | `(thermal_bridge_angle ANGLE)` |
| Secondary / tertiary drill | `(backdrill (size DIAMETER) (layers START END))` and `(tertiary_drill (size DIAMETER) (layers START END))` |
| Post-machining | `(front_post_machining counterbore-or-countersink [(size LENGTH)] [(depth LENGTH)] [(angle DEGREES)])`, and equivalently `back_post_machining` |
| Custom property | `(custom_property NAME VALUE)` |

A compatibility reader may retain any integer in `zone_connect`; a strict semantic reader accepts only `-1` through `3`, with
the meanings given above. A writer emits only a known numeric value and omits
the inherited value (`-1`). `thermal_width` is accepted as a legacy alias at
any version. If both thermal-width spellings occur, the ordinary permissive
reader applies the one encountered last. A strict reader may accept the pair
only when the decoded lengths agree; it must reject a conflict and write the
canonical `thermal_bridge_width` spelling once.

#### Post-machining angles

The operation name is `counterbore` or `countersink`. The `size`, `depth`
and `angle` lists are optional. The shared pad and via reader accepts
`angle` for either operation. Its value is in decimal degrees in both
boards and standalone footprint files. KiCad rounds it to the nearest
0.1° on read and writes positive values in degrees, so `(angle 82.5)`
represents 82.5°. Omitted `angle` has a stored value of zero, and the
native writer omits nonpositive values. The same unit applies from the
first post-machining records, introduced with board version `20251101`.
The parser has no version-dependent unit conversion.

For a countersink, `angle` is the included angle across the cone. At
axial depth `d` from a face of radius `R`, the radius decreases to
`R − d × tan(angle / 2)`, with the angle interpreted in degrees. A
nondegenerate countersink has `0° < angle < 180°`. At KiCad's stored
precision that gives 0.1° through 179.9°. This is the geometric range.
The file parser accepts a real number and does not enforce that range.

Library pads normally have no `net`, `pinfunction`, or `pintype`; those are
assigned on a placed footprint in a board. Historical pads may use
`(net CODE NAME)`; the name is the usable identity when no board net table is
available. A code-only net on a zone or graphic has no resolvable meaning in a
standalone library file. A strict format reader must nevertheless accept a
version-appropriate legacy reference and retain its code-only representation;
it is valid legacy syntax with unresolved library semantics. A current-format
writer that preserves board-instance data then fails or omits it with a
diagnostic. Ordinary library serialization omits all net assignments and need
not diagnose this particular omitted reference. It must not invent a net name
from the number.

## Other child objects

A footprint may additionally contain `zone`, `group`, `point`, `dimension`,
`constraint`, `variant`, `barcode`, `table`, `model`, and typed 3D body records.
`barcode`, `table`, and `dimension` use the same layouts and rendering rules as their board-level counterparts
in [PCB File Format — Auxiliary, tabular, and construction
objects](PCB%20File%20Format.md#auxiliary-tabular-and-construction-objects)
and [PCB File Format — Dimension construction and
rendering](PCB%20File%20Format.md#dimension-construction-and-rendering),
but all of their geometry is in the footprint's local coordinate frame.
Drill charts, drill maps, targets, and grid items are board-only and are not
valid footprint children.  Zone outlines
and cached fill polygons use `(polygon (pts OUTLINE-POINT...))` and
`(filled_polygon (pts OUTLINE-POINT...))`, respectively, where an outline
point is either `(xy X Y)` or `(arc (start X Y) (mid X Y) (end X Y))`. Cached
fill polygons are non-authoritative and may be omitted after editing an
outline.  A footprint zone otherwise uses the complete zone grammar, including
`connect_pads`, `min_thickness`, `fill`, `attr`, rule-area/placement records,
per-layer properties, and `custom_property`; see [PCB File Format — Zones and
fills](PCB%20File%20Format.md#zones-and-fills).  Version-gated zone forms use
the footprint's effective version for writing.  Thus a writer requires
`20260513` or later for copper thieving and `20260831` or later for zone custom
properties.  A strict reader also rejects thieving in a footprint whose
effective version is earlier than `20260513`; a lossless reader that does not
apply semantic validation may retain it as opaque material.  Custom properties
may be recognized for compatibility in an older declared footprint, subject to
the writer rule above.

`hatch_position` is a global pattern-phase value, not a footprint-local outline
point.  A standalone library footprint has no host board yet, so its numeric
value is retained verbatim as the future board-frame phase; it is not mapped
through `at` or `transform` when the footprint is placed.  The same rule holds
when converting a legacy footprint's board-frame outline into its local frame.

An `image` child uses the board image layout and applies the
`20260623` PPI scale correction according to the footprint's effective
version (the greater of its own and enclosing board versions). A `group` has positional name,
identity, optional lock, and `(members UUID...)`, whose UUIDs are bare tokens.
An outline `pts` list may also contain an `arc` record with `start`, `mid`, and
`end` points. Apply the full inverse placement transform to every point of
either outline record. Other outline records are dropped when the zone is read,
so they never prevent that mapping.
A `point` has `(at X Y)`, `(size LENGTH)`, `(layer LAYER-NAME)`, `uuid`, and
optional custom properties. In a pre-`20260616` footprint its `at` is in board
coordinates; conversion to library-frame storage applies the full inverse
footprint transform, including scale.

### Footprint-scoped geometric constraints

A footprint may own the geometric `constraint` form introduced at version
`20260624`.  Its layout, type names, anchors, optional value, and `driving`
meaning are exactly those in [PCB File Format — Geometric
constraints](PCB%20File%20Format.md#geometric-constraints).  The constraint is
local editing metadata, not a graphic or a pad.

Its member UUIDs are resolved only against direct child items of the same
footprint.  A constraint cannot join features in different footprints or bind
to a board-level object.  The usual footprint writer places constraints after
the graphics, zones, groups, and other member objects they reference.  Preserve
a member UUID whose target has been deleted as a repairable dangling reference.
Likewise, retain a UUID that resolves outside the footprint as invalid data
when lossless reading is required; a semantic validator may report it, but a
reader must not redirect it to an item in this footprint or discard the
constraint merely to make it valid.

A conventional external 3D model is:

`(model PATH [(hide BOOL)] [(opacity NUMBER)] [(offset (xyz X Y Z))] [(scale (xyz X Y Z))] [(rotate (xyz X Y Z))])`

`offset`, `scale`, and `rotate` are optional; their omitted defaults are the
model's normal zero offset, unit scale, and zero rotation. `hide` defaults
to `no` and applies to that model across variants. A `kicad-embed://NAME`
path refers to the exact case-sensitive embedded resource name. Legacy model files
may use `(at (xyz X Y Z))` for offset, with its values in inches; current
`offset` values are in millimetres. A compatibility reader accepts the old
`at` spelling at every declared version and converts inches to millimetres. If
both `at` and `offset` occur, the one encountered last supplies the offset. A
strict reader may accept them only when their decoded millimetre vectors agree;
it must reject a conflict and write the current `offset` spelling once. Compare
the decimal values exactly after applying the exact factor 25.4 to inches; do
not use a floating-point tolerance that could merge distinct positions. Its
coordinates are otherwise decimal model-space values. Typed extrusion bodies are
newer and may include layer, material, color, dimensions, placement vectors,
visibility, and UUID.  A reader without a 3D implementation must preserve
them losslessly. See [STEP Export](STEP%20Export.md) for how the mechanical
export resolves and places footprint models. All `model` records are
independent entries in the ordered model list. There is no format-level
precedence based on list position. Keep order for a lossless edit. Typed
bodies are separate records. A model path edit can switch between a
regular path and `kicad-embed://NAME` while retaining the model's other
members. An embedded path requires its matching resource, which may be
shared with other records. Changing a path does not itself delete an
embedded resource.

`variant` has `(name STRING)` followed by optional boolean overrides `dnp`,
`exclude_from_bom`, `exclude_from_sim`, and `exclude_from_pos_files`, plus zero
or more fields of the form `(field (name STRING) (value STRING))`. The precise
form of the simulation override is `(exclude_from_sim yes)` or
`(exclude_from_sim no)`; omitted means inherit the footprint's base attribute.
Readers also accept the historical value-less presence form as `yes`.
There is no variant member for selecting or hiding a 3D model. Preserve
the override as semantic variant data, not extension material. A field
override is valid even when the footprint has no base field of that name.
A variant-aware value lookup can return it. The override does not create
a drawable field with a position or a layer. Retain it on replacement
even if the base field disappears. A tool may warn about the missing base
field. Attribute overrides remain independent of the base fields.

## Replacing a placed footprint

The file stores the resulting footprint. A library update or change does
not carry a separate directive for merging old and new data. For an edit
that replaces the library content while retaining the board instance,
keep the footprint UUID, placement and side, lock and placement status,
schematic path and sheet metadata, static component classes and variants.
Retain the board instance’s schematic footprint filters, stored as the
special `(property "ki_fp_filters" STRING)` member when present.
The footprint identifier names the selected library item. Copy the
replacement's geometry and definition metadata, including any embedded
resources required by that content. Source-library instance data does not
supply the board's schematic link, placement status, pad nets or
schematic pin metadata. A copied copper child, such as a graphic or zone,
also needs a net valid in the destination board.

Field values, field presentation, fabrication and assembly flags, local
overrides and models can each be kept or reset by the editing operation.
The file does not prescribe the choice. In particular, replacing an
`attr` list or a local override can change instance behavior. A retained
field keeps its identity. If its presentation is taken from a library
field, place it in the retained footprint's coordinate frame and side.

Each pad stores its own net and schematic pin metadata. A tool can use
an exact, nonempty pad-number match within the footprint to transfer
these values to a replacement pad. The format supplies no correspondence
or tie-break for repeated numbers. Choosing document order for duplicates
and treating empty numbers as unmatched are editing conventions. In a
schematic-driven assignment, eligible pads sharing a number receive the
same schematic pin's net. In the board file, the net is per pad and is
never inferred or copied merely because another pad has the same number.
Give an unmatched replacement pad no inherited net. A replacement pad
without copper receives no carried-over copper net.

Allocate a UUID unique across the board for every new identified child.
A child that the edit identifies as the same object may keep its old UUID.
A reusable library item's UUIDs are not allocations for a new instance.
Preserve or remap references to retained children. For example, rewrite
a copied footprint group's member UUIDs and the endpoints of any copied
footprint-scoped geometric constraint to their new UUIDs. Such constraints
cannot cross the footprint boundary. DRC exclusion records can name
individual children from outside the footprint. If the child is deleted
or receives an unrelated UUID, the old exclusion does not apply to the
new child.

## Reader and writer requirements

A reader must reject unbalanced lists, malformed quoted strings, an unknown
root record, missing positional pad fields, invalid core pad type or shape, and
malformed coordinate or boolean values.  It should accept both `footprint` and
legacy `module`, `uuid` and legacy `tstamp`, legacy direct graphic widths, and
presence-only legacy booleans.

An unknown value in a closed enumeration, such as a pad `property` atom or
stroke `type`, is not semantically valid current syntax. A strict reader must
reject it. A lossless reader may retain the complete unmodified containing
record as opaque material, but must not treat the value as a known equivalent.

A library writer should produce a single `footprint` root, a current version,
a quoted `generator`, normalized booleans, quoted user-provided strings, and
local child coordinates. The standard library serialization omits root and
child UUIDs, placement (`at` or `transform`), the schematic `path`, and all
pad/zone/graphic net assignments, including pad `pinfunction` and `pintype`.
When a footprint is written as part of a board, its own `version` member is
omitted; the enclosing board version governs it. A standalone library writer
emits the current footprint version.

A group cannot remain meaningful after its member UUIDs are omitted. A clean
library writer must therefore either omit the group, or retain the UUID of the
group and of every object named by its `members` list. It must not emit a group
with dangling member identifiers. UUIDs inside an otherwise opaque, verbatim
future form must be retained verbatim, since changing such a form is not a
lossless operation.

There is no current standalone-library representation for a code-only legacy
net reference such as `(net 3)`: in current syntax `(net 3)` denotes the name
`"3"`, not code 3. A rewrite that retains board-instance data must fail or
omit that datum with a diagnostic; ordinary library serialization drops it with
the other net assignments. It must never reinterpret the code as a net name.

“Verbatim footprint” means retaining the whole footprint expression unchanged;
do not call it verbatim after selectively rewriting children. When converting a
known legacy footprint in the same `at` frame, frame-independent changes are
safe only for fully typed material: legacy arc geometry to start/mid/end,
direct graphic width to a solid stroke, and group identity `id` to `uuid`.
Code-only nets require a board net table; without one they are not safe to
rewrite. Vertical-bar tokenization is not a geometric conversion: only rewrite
it where the current grammar is known, and quote or preserve unknown atoms that
would otherwise be split. Board embedding omits the footprint's own version.

A reusable library file has no board placement. If a legacy child such as a
text box remains in a non-identity placement frame and cannot be mapped into
the library frame, a library writer must refuse the write rather than omit the
placement and move the child. A source-preserving board-instance export may
retain the footprint and its placement verbatim.

Before `20240706`, an unquoted atom may contain vertical bar. In a known
string-valued current field, quote that value on rewrite. In an unknown form,
quoting changes the atom category and is not a lossless repair: preserve the
raw form with its original version, or refuse a current-format rewrite.
It also writes the unqualified library item name rather than a `library:item`
identifier. `placed`, `sheetname`, and `sheetfile` are not automatically
stripped by KiCad's library writer, although they are board-instance metadata
and a clean reusable-library writer should normally omit them. A round-trip
implementation must retain comments and unknown future members as opaque data.

### KiCad 11 compatibility details

The independent library header starts at `20261028` and the reviewed writer reaches `20261217`. The current library write uses the wrapper, while direct footprint records remain valid input and direct standalone output retains its own version. The fields and corrections shared with embedded footprints are listed in the [board format](PCB%20File%20Format.md#later-format-changes-through-20261217) and the [implementation checklist](KiCad%2011%20Format%20Changes.md).
