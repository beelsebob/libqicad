# KiCad Gerber export

## Scope and inputs

Gerber is a derived manufacturing export of a PCB. The Ucamco Gerber
specification (including its job-file specification) defines the output
representations. This document specifies KiCad's export choices and the
board geometry and metadata supplied to a Gerber writer. Use
[PCB File Format](PCB%20File%20Format.md) for board coordinates, effective
layer membership, padstacks, graphics, text, zones and fabrication settings.

There are two export modes:

| Command | Output |
| --- | --- |
| `pcb export gerbers` | A directory containing one plot per selected base layer, optionally accompanied by a Gerber job file |
| `pcb export gerber` | One Gerber file containing the requested layers together |

The PCB editor's Plot dialog in Gerber mode and the `pcb_export_gerbers`
jobset job use the multiple-file mode. The single-file command is useful
for a composite drawing. It does not create a Gerber job file. Drill
export (see [Drill Export](Drill%20Export.md)) and component placement
export are separate operations, even when
Gerber is selected as their output format. A normal copper plot does not
substitute for a drill file.

Read the board with its associated project and design rules; apply the
selected board variant and export text-variable overrides. Rebuild any
generated board tables before plotting. By default a plot uses the zone
fills available on the loaded board. The optional zone check requests
zone verification/refilling once before the export, not once per layer.
A full DRC is not a prerequisite for plotting. A missing board or failed
plot is an export error. Multiple-file export creates its output directory
if necessary.

## Export settings

The board's `(setup (pcbplotparams ...))` stores the Plot dialog's
preferences. The job has its own parameters (see
[Jobset File Format](Jobset%20File%20Format.md)). Command-line options
normally supply their own values. `pcb export gerbers --board-plot-params`
explicitly selects the board's stored plot preferences, instead of the
job's plot preferences; output location, variant and zone checking remain
job choices. Defaults therefore depend on the entry point.

The following names are board members, job settings and CLI switches.
Each board Boolean uses the board format's Boolean spelling. Job
Booleans are JSON booleans. The defaults in parentheses in the two left
columns are those of a freshly initialized board and Gerber job,
respectively.

| Board member (default) | Job parameter (default) | CLI option | Effect |
| --- | --- | --- | --- |
| `usegerberextensions` (false) | `use_protel_file_extension` (true) | `--no-protel-ext` | Select legacy layer-dependent extensions instead of `.gbr`. The CLI defaults to legacy extensions. |
| `usegerberattributes` (true) | `use_x2_format` (true) | `--no-x2` | Use X2 metadata facilities; X1 compatibility mode carries the applicable metadata as comments. |
| `usegerberadvancedattributes` (true) | `include_netlist_attributes` (true) | `--no-netlist` | Include electrical and aperture metadata used by CAM tools for connectivity and component/pad identification. Independent of the X2 setting. |
| `disableapertmacros` (false) | `disable_aperture_macros` (false) | `--disable-aperture-macros` | Use macro-free representations of the same intended geometry for older CAM readers. |
| `creategerberjobfile` (true) | `create_gerber_job_file` (true) | — | Generate the companion job file in multiple-file mode. |
| `gerberprecision` (6) | `precision` (5) | `--precision` (6) | Decimal coordinate precision in millimetres; 5 or 6, corresponding to 10 nm or 1 nm. |
| `subtractmaskfromsilk` (false) | `subtract_solder_mask_from_silk` (false) | `--subtract-soldermask` | Remove the corresponding side's mask apertures from the legend image. |
| `useauxorigin` (false) | `use_drill_origin` (false) | `--use-drill-file-origin` | Use the board's drill/place auxiliary origin. |
| `plotframeref` (false) | `plot_drawing_sheet` (see effect) | `--include-border-title` (`--ibt`) | Include the worksheet and title block. The Gerber job initially sets this false; the shared plot-job schema registers a true default for an omitted member. CLI omission means false. |
| — | `plot_ref_des` (true) | `--exclude-refdes` (`--erd`) | Include reference-designator text unless disabled. |
| — | `plot_footprint_values` (true) | `--exclude-value` (`--ev`) | Include footprint value text unless disabled. |
| `sketchpadsonfab` (false) | `sketch_pads_on_fab_layers` (false) | `--sketch-pads-on-fab-layers` (`--sp`) | Add outlines of the corresponding copper pads on fabrication drawing layers. |
| `plotpadnumbers` (false) | `plot_pad_numbers` (false) | `--sketch-pad-numbers` (`--spn`) | Add pad numbers to those outlines. This requires pad sketching. |
| `hidednponfab` (false) | `hide_dnp_footprints_on_fab_layers` (false) | `--hide-DNP-footprints-on-fab-layers` (`--hdnp`) | Hide DNP footprint artwork on the corresponding fabrication layer. |
| `sketchdnponfab` (true) | `sketch_dnp_footprints_on_fab_layers` (true) | `--sketch-DNP-footprints-on-fab-layers` (`--sdnp`) | Sketch DNP artwork on fabrication layers. |
| `crossoutdnponfab` (true) | `crossout_dnp_footprints_on_fab_layers` (true) | `--crossout-DNP-footprints-on-fab-layers` (`--cdnp`) | Cross out DNP footprints on fabrication layers. |
| — | `check_zones` (false) | `--check-zones` | Check/refill zones before plotting. |
| — | `drawing_sheet` (empty) | `--drawing-sheet` | Override the worksheet file, where a worksheet is included. |
| — | `variant` (empty) | `--variant` | Select a board variant for variant-dependent plotting. The CLI uses the first selected variant. |

The exclusion switches are false when omitted, so references and values
are included. The CLI's three DNP switches are independently false when
omitted, even though the board and job initialize sketching and crossing
out to true. The CLI rejects precision values other than 5 and 6; the
Gerber plot setting resolves other numeric precision values to 6. The
board writer omits `gerberprecision` when it equals 6. Older boards
may carry `plotreference`, `plotvalue` and `plotinvisibletext` preferences;
these are not current persisted reference/value controls.

Gerber fabrication plots are full scale, in millimetres. Mirroring,
print scaling, page fitting, track-width correction, colour themes and
physical drill-mark size are not normal Gerber controls. The shared job
and board settings may retain these parameters for other plot formats.
The Gerber dialog disables mirroring, scaling, negative print and drill
mark controls. The Gerber writer uses unit scale and no mirror. The
coordinate origin is the board origin by default; when `use_drill_origin`
is set, subtract the board's stored auxiliary origin before expressing
coordinates in the Gerber coordinate system. The editor's grid origin
and board outline do not determine the plot origin. Render the back
layers in the same board frame as the front layers.

The optional worksheet uses the board's paper and title-block settings
and the worksheet file's semantics (see [Worksheet File Format](Worksheet%20File%20Format.md)).
The job can override text variables, including `LAYER`, `SHEETNAME` and
`SHEETPATH`. A layer-name override for text does not rename the plot file
or change its fabrication-layer classification.

## Selecting layers and naming files

`layers` and `layers_to_include_on_all_layers` are lists of layer names
in a plot job. The CLI provides `--layers` and `--common-layers`, each a
comma-separated list. Trim each CLI list entry and resolve it first as a
board layer display name, then as a canonical board-file layer name, and then
as a standard UI layer name. The recognized groups are `*`, `*.Cu`,
`*In.Cu`, `F&B.Cu`, `*.Adhes`, `*.Paste`, `*.Mask`, `*.SilkS`,
`*.Fab`, `*.CrtYd`, and their UI aliases `*.Adhesive`, `*.Silkscreen`,
`*.Courtyard`. Expand groups in ascending canonical ID order. An
unrecognized entry is diagnosed and omitted. The board stores both selections as hexadecimal
layer bitsets, in `layerselection` and `plot_on_all_layers_selection`.
Bit N denotes the canonical layer ID N in the applicable file-version
numbering (see the PCB layer table). Before version 20240819, interpret
these bitsets using the legacy layer IDs; the selected layer identities
are retained when migrating the board. The older decimal
`layerselection` encoding is read with all copper and both legend
layers selected. A newly initialized board selects all copper, both
mask, paste and legend layers, and Edge.Cuts. Its common-layer list is
empty. The saved bitsets may include copper layers that are currently
absent from the stackup.

Multiple-file export with no layer list selects all enabled board
layers. An explicitly supplied selection that resolves to no layers
does not trigger this fallback. Intersect the base selection with the
board's enabled layers. Write the base files in UI layer order. Select
from the following sequence by layer identity:

1. `F.Cu`, enabled inner copper layers in numeric order, then `B.Cu`.
2. `F.Adhes`, `B.Adhes`, `F.Paste`, `B.Paste`, `F.SilkS`, `B.SilkS`,
   `F.Mask`, `B.Mask`.
3. `Dwgs.User`, `Cmts.User`, `Eco1.User`, `Eco2.User`, `Edge.Cuts`,
   `Margin`, `F.CrtYd`, `B.CrtYd`, `F.Fab`, `B.Fab`.
4. Numbered `User.N` layers in increasing `N` order.

Board layer-table row order and renamed layer labels do not affect this
sequence. For
`--board-plot-params`, the base selection is the saved non-copper
selection plus all enabled copper layers. The common layers come from
the board's stored common-layer selection. The editor Plot dialog uses
the user's selected base layers.

For each file plot the base layer first; then plot the common layers
in the common list's order, omitting any layer already in that file.
When read from the board bitset, common layers have the board
stackup plotting order; the bitset does not preserve an arbitrary
user-supplied list order.
Common layers are optional and can be used, for example, to include
Edge.Cuts in every exported image. Edge.Cuts is not automatically
added to every plot. The base layer determines the file's identity,
name, extension and file-function metadata even when more than one
layer supplies its geometry.

Single-file export requires a nonempty layer selection. It uses the
first requested layer as the primary layer and plots the requested
layer sequence together. Its default output name is the board basename
with `.gbr`; the requested output path can name the file directly.
Unlike the multiple-file mode, the combined sequence is not reduced
to the enabled-layer set after resolving the CLI list.
Current single-file CLI export accepts the common-layer option but does
not add that list to the plot sequence.

In multiple-file export, use `BASENAME-LAYER.EXT`, where `BASENAME` is the
input board's filename without its extension and `LAYER` is the board's
layer display name, including a user-defined name where present. Trim
surrounding whitespace in the suffix and replace filename-forbidden
characters (Windows filename rules), percent signs and periods in the
suffix with underscores. Omit the hyphen and suffix if the trimmed
suffix is empty.
The normal extension is `gbr`. If Protel extensions are enabled, use:

| Base layer | Extension |
| --- | --- |
| F.Cu / B.Cu | `gtl` / `gbl` |
| Inner copper | `g` followed by its copper-layer ordinal (e.g. `g1` for In1.Cu) |
| F.Adhes / B.Adhes | `gta` / `gba` |
| F.Paste / B.Paste | `gtp` / `gbp` |
| F.SilkS / B.SilkS | `gto` / `gbo` |
| F.Mask / B.Mask | `gts` / `gbs` |
| Edge.Cuts | `gm1` |
| Other layers | `gbr` |

The Plot dialog stores its destination as `outputdirectory` in
`pcbplotparams`; relative destinations are interpreted in the board's
location. The job and CLI have their separate output-path setting.
The native export does not require the directory name to match the
board name.

## Geometry supplied to the writer

Plot the actual board geometry in board coordinates with the footprint
placements, pad and via layer-specific shapes, text expansion, stroke
styles, fills and graphical transformations described in the PCB format.
The page's viewport, visibility of editor objects and PCB theme colours
do not define physical layer membership. Plot board graphics and
visible footprint fields and graphics on their own layers, followed by
pads, vias, routed tracks and arcs and filled zones. Rule areas are
constraints and supply no plotted fill. Plot cached copper of ordinary
zones, thieving zones and teardrops on their respective layers; do not
plot the editable zone outline in place of a fill. A missing fill supplies
no copper. The board's `dashed_line_dash_ratio` and
`dashed_line_gap_ratio` plot parameters govern dashed graphics, as
described in the PCB format.

Reference and value switches also apply to footprint text using the
corresponding `${REFERENCE}` or `${VALUE}` substitution. Invisible
footprint fields are not plotted. They remain part of the board model.
DNP does not remove the footprint's manufacturing copper, mask or paste
from a normal plot. The DNP rendering switches govern fabrication
drawings, including the selected variant's DNP state. If the hide
option is enabled it takes precedence over crossing out. To construct
the cross, express the footprint's courtyard in axes aligned with the
footprint and take its bounding rectangle. Use the footprint's effective
body if it has no courtyard. Transform the four corners back to board
coordinates and draw the two diagonals. The cross therefore rotates with
the footprint. Its stroke is the project's `board.design_settings.defaults.fab_line_width`,
whose built-in default is 0.10 mm.

Fabrication pad sketches show the outer copper lands of the corresponding
side, including pads that do not explicitly list a fabrication layer. Pad
sketch outlines and DNP graphic outlines share a sketch stroke width.
The interactive Plot command uses the project's fabrication line width
for it. The Gerber CLI and jobset plot use 0.10 mm for the sketch strokes,
including when the CLI reads board plot parameters. Ordinary fab graphics
retain their own effective widths. Pad-number lettering has its own
text sizing.

### Copper, holes and technical layers

On copper layers plot flashed pad and via lands for that layer, including
connectivity-dependent land removal. Use the effective land shape and
size, including the padstack record for that layer. Copper plotting
suppresses a circular or oval non-plated pad whose land dimensions equal
its drill dimensions. A non-plated pad with a genuine copper land can
still contribute its land. Standard Gerber plots do not cut the drill
shape out of each plotted copper land, including for plated vias and
slots; holes and machining are supplied by the separate drill export.
An explicitly plotted board drill-symbol map may nevertheless contribute
its graphic symbols on the selected map layer.

Mask and paste layers use apertures (openings) as their plotted geometry.
Resolve per-pad, footprint, board/project and applicable custom-rule
margins using the rules documented for the PCB and design rules. For
mask, grow or shrink the land by its effective mask expansion; respect
mask-layer membership and via tenting for each side. Include explicitly
placed mask graphics, text, mask-layer filled zones and tracks or routed
arcs that expose the mask. The latter use their effective mask opening
with expansion. A disabled paste layer or a non-custom pad aperture
with nonpositive dimensions contributes no aperture. Custom pad apertures
follow the actual shape, including its internal voids. Mask-only or
paste-only pads can contribute openings independently of copper.

For paste, resolve the absolute margin `A` and the fractional ratio `r`
independently on the relevant paste layer. For `F.Paste`, take `W` and
`H` from the pad's `F.Cu` size, and use `B.Cu` for `B.Paste`. Compute the
per-side margins in pad-local axes as `mx = A + round(W × r)` and
`my = A + round(H × r)`, rounding the ratio contributions to the nearest
nanometre (halves away from zero). For a non-custom pad, clamp each
margin to at least minus half its corresponding copper size, using
integer division in nanometres. A pad naming no copper layer uses zero
margins. For the size-based plot shapes, add `2 × mx` and `2 × my` to
the respective dimensions of the paste-layer shape. For example, a
1 × 2 mm rectangular land with the same nominal paste size, zero
absolute margin and a −10% ratio gives a 0.8 × 1.6 mm opening.

The shape construction is specific to the pad type. A rectangle with a
positive X margin gets rounded corners using that margin as the radius.
A rounded rectangle with equal margins changes its radius by that margin,
clamped at zero. With unequal margins it keeps its original radius ratio
on the resized shape. A trapezoid or custom polygon takes a uniform
polygon offset from `mx`, including at internal voids. A chamfered
rectangle with positive and equal margins uses a rounded polygon offset;
with unequal margins it uses resized dimensions. These shape conventions
do not substitute the smaller side for the two axis calculations.

### Minimum solder-mask web

The board's `solder_mask_min_width` affects exported mask geometry, not
merely the bridge check. If it is zero, plot the ordinary apertures
without web healing. For a nonzero value build the aperture polygons of
that side, merge nearby openings by expanding them by half the minimum
web minus one internal unit (1 nm), uniting the expanded shapes and
shrinking by the same amount. Construct the expanded shapes as polygons
using their own aperture and stroke geometry and the board's geometric
approximation error. Where the opening is a filled zone polygon, its
expansion uses chamfered joins. After union, use a polygonal shrink with
chamfered joins for the entire result, including at concave corners.
An exact round morphological closing can give different geometry at
corners. Union the result
with the original aperture polygons so that approximation and offset
operations cannot remove originally open areas. This joins openings
with insufficient intervening mask web; openings separated by exactly
the minimum are meant to remain separate. The operation uses effective
mask geometry, independent of the nets and of DRC bridge waivers.

### Legend clipping

When `subtract_solder_mask_from_silk` is enabled, remove the aperture
image of the corresponding F.Mask or B.Mask layer from the F.SilkS or
B.SilkS ink image, including any web healing. The mask need not be
selected as an exported file. The rule does not add a separate clearance
around the mask; it simply removes what would be printed inside the
mask openings. It works with exposed pad and via openings and explicitly
specified mask geometry. A masked track does not of itself remove legend.

For a primary legend layer this subtraction occurs before any common
layers are added. If legend is a secondary/common layer, clip its own
image before adding it to the other plotted geometry. Thus the clipping
option does not remove unrelated copper or outline geometry from a
composite plot. This can change the representational choice for legend
objects compared with an unclipped output, without changing the intended
clipped image.

## Companion Gerber job file

The optional `BASENAME-job.gbrjob` accompanies multiple-file exports.
It identifies the generated files by relative filename and their base
layer functions, and supplies board-level fabrication information such
as board size, copper layer count, thickness, material stackup and
available design-rule minima. Its representation and field definitions
come from the Gerber job-file specification. It is useful even when
legacy filename extensions or X1 compatibility mode are selected. The
Plot dialog and jobset have independent switches for generating it.
The current multiple-file CLI generates it by default, including when
`--board-plot-params` is used; that switch selects the layer plot
preferences but does not override the CLI job-file generation flag.

## Non-component pads in KiCad 11

| Context | Value |
|---|---|
| Board or footprint pad type atom | `non_component` |
| Custom rule property `Pad_Type` | `Non-component` with a capital N and a hyphen |
| Gerber aperture function on outer or inner copper, ordinary pad with no special fabrication property | `Conductor` |

The rule value is nonempty. The Gerber default is correct for both copper layer classes when aperture attributes are enabled. Explicit fabrication properties can override it. Global and local fiducials, heatsink and castellated properties select their corresponding functions. BGA and test-point overrides apply on outer copper only. The ordinary copper function does not imply that a non-copper plot emits the same attribute.
