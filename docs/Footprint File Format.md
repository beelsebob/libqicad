# KiCad Footprint File Format

## Scope

A KiCad footprint-library item is a UTF-8 S-expression file whose customary
extension is `.kicad_mod`.  One file contains one `footprint` record.  The
record is also used, with additional board-instance data, inside a
`.kicad_pcb` board file.  This document specifies the library-file form and
identifies the members that are meaningful only on a board instance.

The current writer uses format version `20260206`.  The version is a format
date, not a KiCad release number.  A reader should retain an older declared
version and read its compatible forms; a writer should emit the current
spelling and current version unless explicitly writing a historical format.

All coordinates, sizes, widths, clearances, offsets, and distances are decimal
millimetres.  Angles are decimal degrees.  Local footprint X increases right
and local Y increases down.  A positive rotation is clockwise when viewed on
screen.  UUIDs are canonical UUID strings and identify local objects for
groups and other references.

## Lexical form

The file is a parenthesized S-expression document.  A list begins with a
keyword atom and ends at its matching right parenthesis.  Space, tab, carriage
return, and line feed separate tokens.  A comment begins with `#` only when
that is the first non-white character of a physical line; it runs to the end
of that line.

Double quote is the string delimiter.  An unquoted atom cannot contain white
space, parentheses, or vertical bar.  A string-valued position may accept an
unquoted atom when it has no separators, but a writer should quote all names,
text, paths, layer names, pad numbers, and other user-supplied strings.

Readers decode quote, backslash, `a`, `b`, `f`, `n`, `r`, `t`, and `v`
backslash escapes, plus one-to-three-digit octal and one-to-two-digit
hexadecimal byte escapes.  There are no Unicode escapes.  A raw newline is not
allowed inside a quoted string.  Numbers may have a sign, decimal point, and
exponent; integer spelling is valid for a decimal quantity.

The normalized boolean form is `(NAME yes)` or `(NAME no)`.  Old files may use
the presence form `(NAME)` for true.  A compatibility reader should also
accept the historical `true` and `false` spellings where a boolean is expected.
A current writer uses `yes` and `no`.

## Document grammar

The following notation is data grammar: brackets mean optional material and an
ellipsis means repetition.  Child lists may occur in any order unless a form
below says otherwise.

`footprint-file = footprint-record`

`footprint-record = ( footprint LIBRARY-ID footprint-member... )`

`LIBRARY-ID` is normally the item name in a library file, such as `SOIC-8`.
When the record is embedded in a board it can be a qualified `library:item`
identifier.  The historical root keyword is `module`; readers should accept it
but writers must use `footprint`.

The usual initial members are:

| Member | Layout and meaning |
| --- | --- |
| `version` | `(version INTEGER)`.  Required in current output. |
| `generator` | `(generator STRING)`; producer identity only. |
| `generator_version` | `(generator_version STRING)`; producer version only. |
| `layer` | `(layer LAYER-NAME)`.  A footprint is on `F.Cu` or `B.Cu`. |
| `uuid` | `(uuid UUID)`, the current identity member. |
| `tstamp` | Legacy spelling of `uuid`; read it but write `uuid`. |
| `locked`, `placed` | Boolean members. `placed` is board-instance state and is normally absent from a library. |
| `transform` | Board-instance placement transform, described below. |
| `at` | Legacy board-instance placement: `(at X Y [ANGLE])`. |
| `descr`, `tags` | `(descr STRING)` and `(tags STRING)`. |

In a library file, local child coordinates are written directly.  It normally
has neither `at` nor `transform`.  In a board, `transform` maps those local
coordinates to board coordinates:

`(transform (translate X Y) (rotate ANGLE) (scale SX SY))`

All three child lists are written by the current format.  `SX` and `SY` must
be finite and greater than zero.  A legacy board footprint uses `at`; its
translation and rotation correspond to `translate` and `rotate` with unit
scale.  The transform rotation follows the same clockwise-on-screen convention
as an `at` angle.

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
| Jumper groups | `(jumper_pad_groups (PAD-NUMBER...)...)` |
| Local mask margin | `(solder_mask_margin LENGTH)` |
| Local paste margin | `(solder_paste_margin LENGTH)` |
| Local paste ratio | `(solder_paste_margin_ratio NUMBER)` |
| Local clearance | `(clearance LENGTH)` |
| Local zone connection | `(zone_connect INTEGER)` |
| Component classes | `(component_classes (class NAME)...)` |
| Embedded fonts | `(embedded_fonts BOOL)` |
| Embedded resources | `(embedded_files ...)`; retain opaque data if unsupported. |
| User data | `(custom_property NAME VALUE)` |

`property` is a field, not merely a name/value association.  Its remaining
members use the same text layout as `fp_text`: normally `at`, `layer`,
`effects`, and `uuid`, with optional `hide` and `unlocked`.  Current files
use properties for reference, value, and user fields.  Readers must also read
the older dedicated `fp_text reference` and `fp_text value` records.

`attr` is a flat list:

`(attr smd through_hole board_only exclude_from_pos_files exclude_from_bom exclude_from_sim allow_missing_courtyard dnp allow_soldermask_bridges)`

Each atom is independently optional.  `smd`, `through_hole`, and `board_only`
describe the footprint type; the others modify manufacture, reporting, or DRC
behaviour.  The old atom `virtual` means both `exclude_from_pos_files` and
`exclude_from_bom`.

`stackup`, when present, contains one or more `(layer LAYER-NAME)` lists and
selects the footprint's inner-layer treatment.  `units` carries gate-swap
metadata in the form `(units (unit (name STRING) (pins PAD-NUMBER...))...)`.
Unknown extensions must be retained rather than reinterpreted.

## Text, fields, and effects

A footprint text record has this layout:

`(fp_text ROLE TEXT text-member...)`

`ROLE` is exactly `reference`, `value`, or `user`.  `TEXT` is normally quoted.
The standard text members are:

| Member | Layout |
| --- | --- |
| Position | `(at X Y [ANGLE])` |
| Layer | `(layer LAYER-NAME)` |
| Effects | `(effects (font font-member...) [justify JUSTIFY-ATOM...] [hide BOOL])` |
| Identity | `(uuid UUID)` or legacy `(tstamp UUID)` |
| Visibility | `(hide BOOL)` as a sibling of `effects` |
| Keep-upright control | `(unlocked BOOL)` |
| Lock | `(locked BOOL)` |

`font` contains `(size HEIGHT WIDTH)` and may contain `(face STRING)`,
`(line_spacing NUMBER)`, `(thickness LENGTH)`, `(color R G B A)`, `bold`, and
`italic`.  `justify` accepts `left` or `right`, `top` or `bottom`, and
`mirror`; omission means centred on that axis.  `hide` is a sibling text
member, not a `font` or `justify` member.  `unlocked` controls the text's
automatic upright behaviour; it is not the inverse of `locked`.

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

`TYPE` is `thru_hole`, `smd`, `connect`, or `np_thru_hole`.  `SHAPE` is
`circle`, `rect`, `oval`, `trapezoid`, `roundrect`, or `custom`.  There are no
`round-rect` or `chamfered-rect` shape atoms.  A chamfered rounded rectangle is
`roundrect` plus `roundrect_rratio`, `chamfer_ratio`, and a `chamfer` list whose
members are `top_left`, `top_right`, `bottom_left`, and `bottom_right`.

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

Further common members are `rect_delta`, `die_length`, `die_delay`,
`solder_mask_margin`, `solder_paste_margin`, `solder_paste_margin_ratio`,
`clearance`, `zone_connect`, `thermal_bridge_width`, `thermal_bridge_angle`,
`thermal_gap`, `remove_unused_layers`, `keep_end_layers`,
`zone_layer_connections`, `locked`, and `custom_property`.  Through-hole pads
may have `backdrill`, `tertiary_drill`, and post-machining forms.  Complex
padstacks and custom-pad `primitives` are extensible; preserve any member not
implemented by the reader rather than flattening it to a simple pad.

Library pads normally have no `net`, `pinfunction`, or `pintype`; those are
assigned on a placed footprint in a board.  Historical pads may use
`(net CODE NAME)`; a library reader should retain it as board-instance data,
not treat the numeric code as the net name.

## Other child objects

A footprint may additionally contain `zone`, `group`, `point`, `dimension`,
`constraint`, `variant`, `model`, and typed 3D body records.  Zone outlines
use `(polygon (pts (xy X Y)...))`; cached fill polygons are non-authoritative
and may be omitted after editing an outline.  A `group` has positional name,
identity, optional lock, and `(members UUID...)`, whose UUIDs are bare tokens.

A conventional external 3D model is:

`(model PATH [(hide BOOL)] [(opacity NUMBER)] (offset (xyz X Y Z)) (scale (xyz X Y Z)) (rotate (xyz X Y Z)))`

Its coordinates are decimal model-space values.  Typed extrusion bodies are
newer and may include layer, material, color, dimensions, placement vectors,
visibility, and UUID.  A reader without a 3D implementation must preserve
them losslessly.

`variant` has `(name STRING)` followed by optional boolean overrides `dnp`,
`exclude_from_bom`, and `exclude_from_pos_files`, plus zero or more fields of
the form `(field (name STRING) (value STRING))`.

## Reader and writer requirements

A reader must reject unbalanced lists, malformed quoted strings, an unknown
root record, missing positional pad fields, invalid core pad type or shape, and
malformed coordinate or boolean values.  It should accept both `footprint` and
legacy `module`, `uuid` and legacy `tstamp`, legacy direct graphic widths, and
presence-only legacy booleans.

A writer should produce a single `footprint` root, `(version 20260206)`, a
quoted `generator`, current UUID spelling, normalized booleans, quoted
user-provided strings, and local child coordinates.  It must not emit board
net assignments, board path data, or a placement transform into a reusable
library footprint unless those board-instance values are intentionally being
serialized.  A round-trip implementation must retain comments and unknown
future members as opaque data.
