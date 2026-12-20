# KiCad drill export

## Scope and inputs

The drill export produces manufacturing instructions for drilled and
routed holes in a PCB. It is independent of the ordinary layer plots
(see [Gerber Export](Gerber%20Export.md)). The public Excellon specification
defines the NC output representation. The Ucamco Gerber specification
defines the alternative Gerber drill representation. This document
specifies the export options, geometry and grouping passed to those
writers.

The editor's Generate Drill Files dialog, `kicad-cli pcb export drill`
and the `pcb_export_drill` job all use the board's actual pad and via
hole geometry. No zone refill, netlist export or DRC is required.
The destination is a directory, with filenames based on the board
basename. A job can create a missing directory; an inability to create
or write the destination is an export error. The CLI rejects an explicit
output argument that it cannot interpret as a directory.

## Settings

The interactive dialog shares `setup.pcbplotparams.outputdirectory`
and `setup.pcbplotparams.useauxorigin` with the Plot dialog. Changing
these in the drill dialog also changes the board plot preferences.
For Gerber drill output the interactive dialog uses the board's stored
`gerberprecision`. The Excellon-specific controls are separate drill
dialog preferences. Preserve their choices independently of the board
plot settings. The board does not store the Excellon zero suppression,
units or plating-file split in its `pcbplotparams`.

The drill job stores the following settings. Dotted names in this table
are literal JSON parameter keys in the job's settings object. CLI
switches may use a different spelling and default from the stored job.

| Job parameter | Fresh job default | CLI switch and default | Meaning |
| --- | --- | --- | --- |
| `format` | `excellon` | `--format excellon` | `excellon` or `gerber` |
| `drill_origin` | `abs` | `--drill-origin absolute` | `abs` (CLI `absolute`) or `plot` |
| `units` | `in` | `--excellon-units mm` (`-u`) | `mm` or `in`; Excellon only |
| `zero_format` | `decimal` | `--excellon-zeros-format decimal` | Coordinate number representation, see below |
| `excellon.mirror_y` | false | `--excellon-mirror-y` (false) | Reflect the Y coordinate in the exported drill data |
| `excellon.minimal_header` | false | `--excellon-min-header` (false) | Reduced compatibility header |
| `excellon.combine_pth_npth` | true | `--excellon-separate-th` (false) | Inverse CLI flag; separate plated from non-plated through holes |
| `excellon.oval_drill_route` | false | `--excellon-oval-format alternate` | `alternate` or `route` for oval holes |
| `gerber_precision` | 6 | `--gerber-precision 6` | Gerber drill coordinate precision, 5 or 6 |
| `generate_map` | false | `--generate-map` | Additional graphical drill maps |
| `map_format` | `pdf` | `--map-format pdf` | `pdf`, `gerberx2`, `postscript` (CLI `ps`), `dxf` or `svg` |
| `generate_tenting` | false | `--generate-tenting` | Additional via-tenting layers in Gerber mode |
| `generate_report` | false | `--generate-report` | Additional drill-tool/hit summary report |
| `report_filename` | empty | `--report-path` | Optional report output path; supplying it alone does not enable a report |

An explicitly invalid CLI enum value or a Gerber precision other than
5 or 6 is an argument error. The Gerber writer itself uses precision 5
when its setting is anything other than 6. The interactive dialog
provides the combined/separate plating control, mirror, minimal header,
units, zero formatting and alternate slot mode only for Excellon. An
ordinary Gerber drill export always separates plated and non-plated
holes. The Excellon-only choices have no effect on that export.

### Coordinate settings

All drill coordinates are absolute within the selected coordinate
frame. Absolute origin means board `(0, 0)`. Plot origin means the
stored drill/place auxiliary origin, whether or not the Gerber plot
currently uses it. Subtract that origin in board coordinates first.
In the normal export, X increases rightwards and Y upwards, so a board
point `(x, y)` relative to the origin becomes `(x, -y)`. The Excellon
mirror-Y option instead uses `(x, y)`. Apply the same transformation to
both endpoints of a routed slot. Neither the drawing sheet nor the
board bounding box determines machining coordinates. Export at 1:1.

Excellon has fixed coordinate precision choices for its two unit systems:

| Units | Fixed-point integer:fraction digits | Resolution |
| --- | --- | --- |
| Millimetres | 3:3 | 0.001 mm |
| Inches | 2:4 | 0.0001 in (0.1 mil) |

The explicit-decimal mode also rounds to the same fractional precision.
Tool diameters use these same three or four fractional digits. The
coordinate modes offered by the UI are:

| Job `zero_format` | CLI spelling | Interpretation |
| --- | --- | --- |
| `decimal` | `decimal` | Explicit decimal coordinates; unnecessary fractional zeros may be omitted |
| `surpress_leading` | `suppressleading` | Fixed-point coordinates with leading zeros omitted |
| `surpress_trailing` | `suppresstrailing` | Fixed-point coordinates with trailing zeros omitted |
| `keep_zeros` | `keep` | Fixed-point coordinates padded to the specified width |

The misspelling `surpress` is part of the job format. Interpret the public
NC specification's zero-format indicators accordingly. The minimal-header
option omits the ordinary descriptive header information, including
creation date, software identification, coordinate-format description,
file function and the explicit format-two selection. It leaves the units,
necessary numeric-mode information, tool definitions and machining data.
It is a compatibility choice for older drill readers. It also suppresses
tool-classification metadata and descriptive tool-level machining comments.
Per-hit backdrill and post-machining comments can still appear.

Free-form comment wording may vary. The normal header identifies the
producer and creation time and describes the numeric mode. Structured
metadata such as file function and tool purpose may be consumed by CAM
software. Follow the public specifications for that metadata, preserving
the plating, span and machining classification described here.

Gerber drill output always uses millimetres, four integer digits and
five or six fractional digits, with no mirror. Choose the corresponding
Gerber specification coordinate precision.

## Hole selection and geometry

Enumerate one primary operation for each via and each footprint pad
with a drill. Include free/stitching vias, DNP footprints, holes without
nets, and holes whose land is not flashed on a particular layer.
Connectivity-based copper land removal and tenting do not suppress a
machining operation. An outline, circular graphic, cutout, rule area,
zone or drill-map symbol is not itself a drill hit. Use the drill
specified by the padstack, not copper dimensions or mask aperture size.

- A via contributes a circular plated hole at its board position, with
  its effective drill diameter. If the stored primary drill width is
  positive, use it. If it is absent, zero or negative, resolve the via's
  effective net class and take `microvia_drill` for a microvia or
  `via_drill` for all other via types. Use the project's `Default`
  class when no class is assigned, and resolve missing class fields
  through `Default`. The built-in values are 0.10 mm for `microvia_drill`
  and 0.30 mm for `via_drill`. This fallback uses the preferred drill
  size, independent of the DRC minimum and the via's copper diameter.
  Use the via's actual copper span. A zero effective drill contributes
  no hit.
- A pad contributes a through-board hole at its transformed pad position
  irrespective of its copper layer list. A zero primary drill width
  contributes no hit. The copper land's offset is not a drill offset.
  Use the pad's effective orientation for an oval hole. A pad of type
  `np_thru_hole` is non-plated; other drilled pads are plated.
- A noncircular drill shape with unequal drill dimensions is a slot.
  Equal dimensions give a round hit. The tool diameter is the smaller
  dimension. For a slot of dimensions `dx`, `dy`, the cutter centre
  travels along the longer axis through a length `abs(dx - dy)`, centred
  at the hole position, then rotated by the pad's board orientation.
  For example a 0.5 × 1.5 mm oval gives a 0.5 mm cutter and 1.0 mm
  centre-line travel. This includes the two semicircular ends.

The Excellon alternate oval mode exports the standard canned slot
operation; route mode instead specifies straight cutter travel between
the two centres. Both describe the same intended machined shape. A slot
whose smaller dimension is zero is skipped by the Excellon slot pass.
The tool list is derived before that pass, so malformed hole records
can still affect its tool enumeration. A round hole remains a single
hit in either slot mode. The Gerber drill equivalent supplies the hole
or slot image, not the motion of the machine head.

### Additional machining

A via's stored secondary and tertiary drills are separate non-plated
backdrill operations. Each requires both start and end layers and at
least one positive diameter dimension. Retain the direction of each
operation (start to end), even if the reverse operation spans the same
physical layers. The backdrill centre is the via's position, with no
rotation. Its cutter diameter is the smaller positive dimension, and
an unequal noncircular size can describe a slot. A backdrill does not
replace the original plated primary via hit.

Current NC drill export includes via backdrills but does not enumerate
pad secondary and tertiary machining as separate hits. The padstack
records remain meaningful and may be used by other fabrication outputs
and board drill charts. Via counterbores and countersinks attached to
the primary drill are descriptive post-machining information, including
side, diameter, depth and, for a countersink, the specified angle.
They are not additional NC cutter paths in this export.

#### Backdrill depth annotation

The Excellon tool commentary can include a stackup-derived length, called
`stub` in the commentary. It is descriptive and is not the depth of the
[STEP cutter](STEP%20Export.md#backdrills). For a tool used by several
backdrills, KiCad annotates the minimum and maximum of their values, or
one value if they are equal. The minimal-header option suppresses this
commentary.

Compute the length from the stored stackup list using the canonical
numeric layer IDs (`F.Cu` = 0, `B.Cu` = 2, `In1.Cu` = 4, and so on).
If END's ID is greater than START's, walk the list as stored, normally
front to back. Otherwise walk it in reverse. Start counting at the first
copper or dielectric record visited, even when START names an inner
layer. Skip named non-copper layers such as mask and silkscreen. Sum the
full thickness of every visited record through END's copper foil,
including END. Then include half the thickness of the very next counted
record, if present, and stop. If END is absent, the walk sums the entire
list. For each record with sublayers, do the calculation per sublayer
using integer nanometres and truncate each halving toward zero. A copper
record with no thickness sublayer contributes the default copper foil
thickness (0.035 mm) even in the half-thickness step. The exporter uses
the stored stackup descriptor, without synthesizing a default stackup
for this annotation. An empty list totals zero.

For example, for F.Cu to In1.Cu on a conventional stack, add the front
foil, the intervening dielectric, all of In1.Cu, and half of the next
dielectric. Where two inner layers are named, the walk can start at an
outer face unrelated to START. Preserve the ordered START and END in
machining file grouping even when their STEP cylinders coincide.

## File selection and names

Let `B` be the input board filename without its extension. Through
holes use the span F.Cu to B.Cu. Each distinct partial plated span
has its own file, including blind, buried and microvia holes. Microvias
and ordinary vias of the same span can share a file. A partial plated
span is never merged into the through-hole file. In filenames the
standard copper names are `front`, `back`, `in1`, `in2`, etc., even if
the board renames the layer. The normal pair name is the top endpoint
followed by the bottom endpoint, joined by a hyphen.

| Excellon group | Filename |
| --- | --- |
| Combined plated/non-plated through holes | `B.drl` |
| Plated through holes, separate mode | `B-PTH.drl` |
| Non-plated through holes, separate mode | `B-NPTH.drl` |
| Partial plated span, e.g. F.Cu–In1.Cu | `B-front-in1.drl` |
| Directional backdrill | `B_Backdrills_Drill_START_END.drl` |
| Additional compatibility copy of a nonempty backdrill | `B-PAIR-backdrill.drl` |

`START` and `END` are one-based physical copper stack positions, from
front to back. They are layer positions, not board-file numeric layer
IDs. The backdrill compatibility copy uses the ordered top/bottom pair
name and carries an additional backdrill identification at each hit.
These two files describe the same operation; they are not two cuts to
perform in succession. If opposite-direction spans share a pair,
their directional names remain distinct but their compatibility name
can coincide.

Excellon always writes the primary through-hole file, even if empty.
In separate mode it also always writes the NPTH file, including when
no such holes exist. A partial span normally needs at least one hit
to create a file. In Gerber drill mode the equivalent base filenames
use `-drl.gbr` in place of `.drl`, e.g. `B-PTH-drl.gbr` and
`B-front-in1-drl.gbr`. Gerber drill images omit empty hole groups.
Gerber protection files are separate, as described below. The output
directory is not automatically purged of older or now-unused names.

### Tool assignment and hit order

Within each file group, compare drilling operations in this order:

1. Plated before non-plated.
2. Increasing cutter diameter in board units, before output rounding.
3. Hole classification in order: through via, partial via, via
   backdrill, ordinary plated pad, castellated pad, press-fit pad,
   non-plated mechanical pad, pad backdrill (where applicable).
4. Increasing board X, then increasing board Y, before output
   coordinate transformation.

The classification distinguishes machining purposes, even when two
operations have the same nominal tool diameter. Allocate tool numbers
from 1, starting a new tool whenever plating, exact cutter diameter
or classification changes. Round and slot operations of the same
classification and cutter diameter can share a tool. Equal operations
are not deduplicated. The Excellon file writes all round hits in the
above order, then all slots in the same order, changing the selected
tool as necessary. Equal sorting keys have no guaranteed tie order.

## Optional Gerber via protection files

Gerber drill export can also carry via protection information according
to IPC-4761. Resolve the via's own padstack protection flags first,
then the board's defaults as defined in the PCB format. Generate only
nonempty protection groups. Filled and capped holes are grouped by
span, using `B-filling-PAIR.gbr` and `B-capping-PAIR.gbr`. Covering,
plugging and tenting side files combine the relevant vias across the
primary plated spans and use `B-covering-front.gbr`,
`B-plugging-front.gbr`, `B-tenting-front.gbr` and their `back`
counterparts. Tenting files additionally require `generate_tenting`.
The other protection types do not require that switch.

Filled, capped and plugged images use the applicable drill diameter;
covering and tenting use the applicable via land diameter at the
relevant end of the span. These images are centred on the via. The
ordinary primary hole remains in the drill output. A backdrill does
not inherit the primary via's protection flags; filling/capping of a
backdrill may be specified independently.

## Maps and reports

A generated drill map is a drawing of the corresponding hole group,
with board outline, hole marks and a tool legend containing sizes and
counts (including slots). It is a separate human-readable/checking
output. Its basename is the normal drill-group basename followed by
`-drl_map`, with the selected map extension (`.pdf`, `.ps`, `.gbr`,
`.dxf`, `.svg`). For example the plated through-hole map may be
`B-PTH-drl_map.pdf`. The maps follow the through-hole split selection
and the same span grouping as the Excellon export, including empty
through-hole groups. No additional map is needed for the duplicate
backdrill compatibility filename. Maps are not affected by Excellon
mirror or zero-suppression settings. The Gerber map is drawn at full
scale using the selected origin, with five fractional digits; PDF,
PostScript and SVG maps can scale and position the board on the page
with room for the legend. The standalone map is separate from any
stored board drill-map or drill-chart item.

The optional drill report is a text summary, normally `B-drill.rpt`.
It identifies the board and creation date, lists the physical copper
stack with one-based layer positions and names, and summarizes the
plated through holes, each partial plated span, backdrills and
non-plated through holes. Each section lists the tool sizes (metric
and imperial), counts and slot counts, with totals. Even when plated
and non-plated holes share a machining file the report distinguishes
their counts and retains the shared file's tool numbers. Each tool line
reports the diameter to three decimal places in millimetres and four
in inches, and gives the total operations for that tool with the slot
count as a subset. Castellated and press-fit tools are labelled. Use the
same order of hole groups and tools as the export. The report is intended
for readers, so headings, whitespace and other prose can use the
exporter's own wording. A supplied report path overrides its default
destination. The report and maps are supplementary files.

## KiCad 11 output changes

The drill file format revisions are unchanged. The reviewed KiCad 11 writer groups backdrills into one output per backdrill layer span for both Excellon and Gerber drill, including pad backdrills. Keep the original operation’s span and plating in the file classification.

In Excellon, the full header uses the tool `TA.AperFunction` spellings `ViaDrill`, `BackDrill`, `ComponentDrill`, `MechanicalDrill`, `CastellatedDrill`, or `ComponentDrill,PressFit` according to the hole kind. Plating is carried by the file function. An unknown tool function emits the exact line `; #@! TD` followed by a newline. A minimal header omits the tool attributes, including this deletion line. Gerber drill gives pad backdrills the `BackDrill` aperture function. See the [version and implementation checklist](KiCad%2011%20Format%20Changes.md).

The board’s `20261217` tolerance profile supplies hole and slot deviations to IPC-2581 and ODB++ output where supported. IPC-2581 writes nonnegative `plusTol` and `minusTol` magnitudes in its output units, using `0.0` for an unspecified tolerance. A backdrill has no tolerance assigned by that profile. See [PCB File Format](PCB%20File%20Format.md#20261217--drill-tolerances).
