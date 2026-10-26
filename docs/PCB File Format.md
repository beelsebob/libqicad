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
versions through `20261018`. A reader must reject a later date unless it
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

Positive rotation follows the stored-coordinate rotation: for a point relative
to its centre, the transformed coordinates are X times cosine minus Y times
sine, and X times sine plus Y times cosine. Because Y grows downward, a
positive angle is clockwise as seen on screen. This convention applies equally
to `at` angles, footprint `transform` rotations, and arc sweeps.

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
| via | `(via [blind or buried or micro] MEMBER ...)` with `(layers START-LAYER END-LAYER)` |
| zone boundary | `(polygon (pts OUTLINE-POINT ...))` |
| cached zone fill | `(filled_polygon [(layer LAYER)] [(island BOOL)] (pts OUTLINE-POINT ...))` |
| group | `(group NAME [locked] (uuid UUID) ... (members UUID ...))` |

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

Angles use KiCad's stored coordinate convention, with X rightward and Y
downward.  Therefore a positive angle advances clockwise as seen on the board
canvas.  The arc runs from `start_angle` to `end_angle` in increasing parametric
angle, wrapping through 360° when necessary.  A full ellipse is conventionally
represented by 0° through 360°.

`stroke` contains a `width` list with one decimal millimetre, a `type` list, and optionally a `color` list with integer red, green, blue values and decimal alpha. The exact line-type atoms are `solid`, `dash`, `dot`, `dash_dot`, `dash_dot_dot`, and `default`: they use underscores, never hyphens. `fill` is either a compatibility boolean (`yes` or `no`) or one of `hatch`, `reverse_hatch`, or `cross_hatch`. A current writer uses `yes` for solid and `no` for no fill.

Before `20211229`, graphics commonly use a direct `width` member instead of a `stroke` list. On upgrade, convert it to a stroke with the same width and type `solid`; legacy width has no dash-style information. This applies to graphic and footprint graphic shapes, not to unrelated `width` fields such as tracks, pads, or dimensions.

### Text and effects

`effects` contains one `font` list and optional `justify` and hyperlink lists. `font` contains `size` followed by height and width in millimetres, and may contain `face` followed by a quoted face name, `line_spacing`, `thickness`, `bold`, `italic`, and `color` (red, green, blue, alpha). `justify` contains zero or more of `left` or `right`, `top` or `bottom`, and `mirror`; omitting an axis means centered on that axis. `hide` is not an `effects` member: it is a sibling of `at`, `layer`, and `effects` in a footprint field or text record.

An `fp_text` record begins with role atom `reference`, `value`, or `user`, then its quoted text, followed by members including `at`, `layer`, `effects`, `uuid`, optional `hide`, `locked`, and `unlocked`. `unlocked` controls the footprint text's keep-upright behavior; it is not the inverse of object lock.

### Footprints and pads

A footprint starts with a quoted library identifier, normally in the `library:item` form. It has optional footprint-level `version`, `generator`, and `generator_version`; then members. From `20260616`, its placement is a `transform` list containing exactly `translate` (X Y), `rotate` (degrees), and `scale` (X Y) child lists. Child geometry is in the footprint coordinate system. `20260206` and earlier board output use `at` instead.

`attr` is a flat list of zero or more atoms: `smd`, `through_hole`, `board_only`, `exclude_from_pos_files`, `exclude_from_bom`, `exclude_from_sim`, `allow_missing_courtyard`, `dnp`, and `allow_soldermask_bridges`. A footprint `property` begins with quoted name and quoted value and then carries the same text members as a field: at minimum `at`, `layer`, `effects`, and `uuid`, with optional `hide` and `unlocked`. It is therefore not merely a name/value pair.

A pad begins with a pad number, one type atom, and one shape atom. The number may be quoted or an unquoted numeric token. The type atoms are `thru_hole`, `smd`, `connect`, and `np_thru_hole`. The shape atoms are `circle`, `rect`, `oval`, `trapezoid`, `roundrect`, and `custom`. Chamfered rectangles are encoded as `roundrect` plus `chamfer_ratio` and a `chamfer` list containing any of `top_left`, `top_right`, `bottom_left`, and `bottom_right`; `round-rect` and `chamfered-rect` are not format atoms.

Pad `at` is X, Y, and optional degrees; `size` is width then height. `drill` contains one diameter for a round hole, or begins with `oval` followed by width and height for an oblong hole; it can also contain an `offset` X/Y child list. The pad's `layers` list follows its layer names. Other standard siblings are `net`, `pinfunction`, `pintype`, `property`, `roundrect_rratio`, `solder_mask_margin`, `solder_paste_margin`, `clearance`, `zone_connect`, `thermal_gap`, `primitives`, `padstack`, and `uuid`.

### Nets, tracks, and vias

A board net definition has integer code then a quoted net name. In current objects, a net reference is a `net` list containing the quoted net name only. For legacy tracks, vias, zones, and graphics, the valid reference is code-only: `(net CODE)`. For legacy pads, the valid reference is code followed by name: `(net CODE NAME)`. A reader must resolve a code-only reference through the board net table; it must not interpret the digits as a name. Do not write either legacy object form in a current file.

A via has a bare `blind`, `buried`, or `micro` atom when that is its type. Through vias have no type atom; `free` is an independent flag, not a via type. Its required practical members are `at` (X Y), `size` (diameter), `drill` (diameter), and `layers` (exactly two layer names, start then end), with optional `net`, `uuid`, and padstack/protection members. Quoted layer names are the portable writer form.

### Zones and groups

A zone's core members are `net`, `layer` or `layers`, `uuid`, `hatch`, `priority`, `connect_pads`, `min_thickness`, `fill`, and one or more `polygon` records. `hatch` contains `none`, `edge`, or `full`, then its pitch. A `connect_pads` list contains `yes`, `no`, or `thru_hole_only`, plus an optional `clearance` child. `fill` may contain `yes`, a `mode` of `segment`, `polygon`, `hatch`, or (in current versions) `thieving`, followed by fill tuning members. A keepout is a rule-area zone with a `keepout` list containing `tracks`, `vias`, `copperpour`, `pads`, and/or `footprints`; each carries `allowed` or `not_allowed`.

Each `polygon` contains one `pts` list of outline-point records. Each cached `filled_polygon` contains the same `pts` grammar and may first identify its `layer` and `island` flag. An outline point is either `(xy X Y)` or `(arc (start X Y) (mid X Y) (end X Y))`; therefore readers must accept arc records in cached fills as well as in authoritative boundaries. Filled polygons are cached fill results, not the authoritative boundary; they may be omitted when the zone must be refilled.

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
| `gr_*` | A board-level graphic, text, table, or image. |
| `segment`, `arc`, `via` | Routed copper. |
| `zone` | Copper, keepout, or rule-area zone. |
| `target`, `point`, `grid_item` | Board construction objects. |
| `group` | Named collection of object UUIDs. |
| `generated` | Generator identity, settings, and the generated object UUIDs. |
| `constraint` | Geometric placement constraint. |
| `embedded_fonts`, `embedded_files` | Embedded-font flag and binary resources. |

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

`setup` groups board fabrication preferences.  Important direct members are
`pad_to_mask_clearance`, `allow_soldermask_bridges_in_footprints`, `tenting`,
`covering`, `plugging`, `capping`, `filling`, `drill_symbol_profile`, and
`pcbplotparams`.  `tenting`, `covering`, and `plugging` have `front` and `back`
booleans.  The plot parameter group is output-dialog state; preserve it even if
not implemented.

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

`net_chains` contains `net_chain` entries.  A chain has a string `name`, a
`members` group containing net-name entries, and zero, one, or two
`terminal_pad` UUID references.  It is relationship data, rather than copper
geometry.  Resolve it after footprints and pads have been read.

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

Other board graphics are `gr_text`, `gr_text_box`, `image`, `barcode`,
`table`, `drill_chart`, and `drill_map`.  Text boxes add a start/end box,
stroke, fill, text effects, margins, and optional cached rendering state.
Images reference embedded or external data and include placement and scale.
Tables consist of table geometry plus cells, columns, and rows; cells have
their own text and formatting.  Generated tables and maps have generator
settings that should be retained even if the implementation cannot regenerate
them.

## Footprints

A `footprint` begins with its library identifier and contains its board layer,
UUID, placement transform or legacy `at`, optional descriptive strings, and
local objects.  Descriptive forms include `descr`, `tags`, `path`, `sheetname`,
`sheetfile`, `height`, `attr`, `property`, and `private_layers`.

`attr` carries footprint attributes such as `smd`, `through_hole`, `board_only`,
`exclude_from_pos_files`, `exclude_from_bom`, `dnp`, and
`exclude_from_sim`.  Variant forms may override the attributes, selected
properties, and model visibility.  Preserve unknown attributes.

Footprint children include `fp_text`, `fp_text_box`, `fp_line`, `fp_rect`,
`fp_circle`, `fp_arc`, `fp_poly`, `fp_curve`, `fp_ellipse`, `fp_ellipse_arc`,
`fp_image`, `fp_text_box`, `pad`, `zone`, `group`, `dimension`, `barcode`, and
3D `model` forms.  `fp_text` has a role of reference, value, or user text.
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
`property`, `pinfunction`, `pintype`, `die_length`, `clearance`,
`solder_mask_margin`, `solder_paste_margin`, `solder_paste_margin_ratio`,
`zone_connect`, `thermal_width`, `thermal_gap`, `remove_unused_layers`,
`keep_end_layers`, and `locked`.

Custom pads use a `primitives` group containing graphic primitives.  Newer
pads can carry `padstack` details: per-layer copper or mask shapes, drill and
backdrill properties, post-machining, and electrical simulation data.  These
forms are deliberately extensible; a non-fabricating implementation should
retain them verbatim rather than reduce them to a single outline.

## Copper routing

`segment` is a straight routed track with start/end points, width, layer, net,
and UUID.  `arc` is a routed arc with start, midpoint, end, width, layer, net,
and UUID.  It must not be replaced with a straight chord.

`via` has an optional bare type atom (`blind`, `buried`, or `micro`); through
is represented by omission, and `free` is a separate flag. It has position, size,
drill, layer pair, net, and UUID. It can also carry `remove_unused_layers`,
`keep_end_layers`, `locked`, and a `via_stack` generator description.  A
through via spans the outer copper layers unless an explicit legal span is
given.  Blind and microvia layer order determines their span.

## Zones and rule areas

A `zone` is a filled copper region, keepout, or rule area.  It may belong to a
net and has one or more layers, a hatch or fill style, an outline, and optional
saved fill polygons.  Its common members include net code/name, layer set,
name, hatch, priority, connect-pads, min-thickness, fill, keepout, locked,
UUID, and `polygon` or `filled_polygon` geometry.

Zone outlines use `polygon` with a `pts` list.  Filled results may be held in
`filled_polygon`, `fill_segments`, and related cache forms.  A writer that
changes an outline should either recompute fill data or omit stale cached fill
data.  Keepout zones specify which object classes are permitted; rule areas
have no copper net and constrain objects by their layer and area geometry.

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

`group` has a name, UUID, optional locked state, and a `members` list of UUIDs.
Groups are resolved only after all possible members are available.  Unknown or
missing referenced UUIDs should not make the rest of a board unreadable.

`constraint` is a placement relationship between object UUIDs.  It contains a
constraint type, the referenced objects, optional geometry, and a UUID.
`generated` records the generator type, settings, generated-object UUIDs, and
its own UUID.  Both are semantic editing data and should be preserved even by a
viewer.

`target`, `point`, and `grid_item` are construction aids.  They have placement,
layer, optional lock state, and UUID.  Do not treat them as electrically
connected copper merely because they share a layer with copper objects.

## Embedded resources

`embedded_fonts` is a boolean board preference.  `embedded_files` contains
named binary resources, most commonly models and fonts.  The resource encoding
and compression container must be retained byte-for-byte when unsupported.
External resource paths remain strings and are resolved relative to the board
or through the application's configured search paths.

### Reference images

A board or footprint reference image is `(image (at X Y) (layer LAYER)
[(scale NUMBER)] (data BASE64-CHUNK...) (uuid U) ...)`.  The `at` point is the
**centre** of the rendered image, never its upper-left corner.  The displayed
rectangle is centred on that point.  With displayed width `W` and height `H`,
its board-space corners are `(X−W/2, Y−H/2)` and `(X+W/2, Y+H/2)`.

The board coordinate system has X increasing rightward and Y increasing
downward.  Image pixel X likewise runs left-to-right, and image pixel Y runs
top-to-bottom: the image's top-left pixel is the displayed rectangle's
top-left corner.  The image format has no stored rotation or corner anchor.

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
| `20260830` | A microvia-stack `generated` record has type `via_stack`. Its settings are start and end layer names, style `stacked` or `staggered`, Booleans `filled`, `capped`, and `use_netclass`, a preset name, pitch, via size, via drill, and optional hop points. |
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
current start point, rotating S around C by positive A divided by two to obtain
the current midpoint, and rotating S around C by positive A to obtain the
current end point. Positive is clockwise on screen; retain the sign and do not
take an absolute value of A.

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
