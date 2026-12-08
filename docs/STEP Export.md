# KiCad STEP export

## Scope and inputs

STEP export builds a mechanical assembly from a PCB's profile, stackup,
footprints and selected board features. The public ISO 10303 specifications
define the STEP representation. This document describes what KiCad sends
to the STEP writer. Use [PCB File Format](PCB%20File%20Format.md) for the
board model and [Footprint File Format](Footprint%20File%20Format.md) for
footprint placement and 3D model records.

Use the PCB editor's 3D export dialog, `kicad-cli pcb export step`, or a
`pcb_export_3d` job with `format` set to `step`. The usual destination is
one file, defaulting to the board basename with `.step` in the CLI. Use
`-o` / `--output` or the job's `output_path` to select a destination.
The editor also offers compressed STEP (`stpz`), as does the CLI command
`pcb export stpz` and the job format `stpz`. This uses the same assembly
and gzip-compresses the STEP stream. Current headless `stpz` export needs
an explicit output path because the default-name path does not handle
that format.

Load the board and associated project, including its model search paths
and stackup settings. Select the requested variant before deciding which
footprint models to include. The editor exports current edits by staging
a temporary copy of a modified board, alongside its project when present,
in the board directory. It requires a previously named board. The CLI
reads its input from disk. A full DRC and a new zone fill are unnecessary;
zone export uses the available fill geometry. Missing or unreadable
component models can be diagnosed and skipped while other parts still
export. An assembly with no exportable geometry or a failure to write the
file fails the export.

## Export settings

The following are the literal keys of the job's settings object. Defaults
are for a new job unless a CLI difference is specified. The common
job parameters are described in [Jobset File Format](Jobset%20File%20Format.md).

| Job parameter | Default | Dedicated STEP CLI | Effect |
| --- | --- | --- | --- |
| `format` | Unspecified | `pcb export step` or `pcb export stpz` | Select STEP or compressed STEP explicitly. `occt_format` is a secondary numeric choice saved by native jobs; the job handler selects the writer from `format`. |
| `export_board_body` | true | `--no-board-body` | Omit the board substrate. Board profile and stackup can still position or clip other exported geometry. |
| `export_components` | true | `--no-components` | Omit footprint models and generated component bodies. |
| `board_only` | false | `--board-only` | Suppress component geometry. Explicitly requested board features such as copper can still be exported. |
| `include_unspecified` | true | `--no-unspecified` | Include component models of footprints with neither the SMD nor the through-hole attribute. |
| `include_dnp` | true | `--no-dnp` | Include models of footprints marked DNP in the active variant. |
| `subst_models` | true | `--subst-models` (CLI default false) | Try a mechanical model in place of a VRML reference. |
| `component_filter` | Empty | `--component-filter` | Select footprint component geometry by reference designator. |
| `net_filter` | Empty | `--net-filter` | Select eligible copper by net name. |
| `export_tracks` | false | `--include-tracks` | Include tracks, routed arcs, via copper and eligible copper artwork. |
| `export_pads` | false | `--include-pads` | Include pad copper and applicable through-hole pad plating. |
| `export_zones` | false | `--include-zones` | Include stored zone fill geometry. |
| `export_inner_copper` | false | `--include-inner-copper` | Make inner layers eligible for the selected copper features. This does not turn on any source category by itself. |
| `export_silkscreen` | false | `--include-silkscreen` | Include both sides' silkscreen surfaces. |
| `export_soldermask` | false | `--include-soldermask` | Include both sides' solder-mask surfaces. |
| `fuse_shapes` | false | `--fuse-shapes` | Try to unite exported copper solids by net, including pads and barrels. A failed union can leave a compound of the original shapes. |
| `cut_vias_in_body` | false | `--cut-vias-in-body` | Cut primary via holes in the substrate. |
| `fill_all_vias` | false | `--fill-all-vias` | Skip the ordinary via bore cut in copper and the open-via knockout in silk. This is independent of cutting the substrate. |
| `extra_pad_thickness` | true | `--no-extra-pad-thickness` | Add 0.005 mm outward to outer pad copper, including the outer reach of through-hole pad plating. This makes the pad surface distinct for mechanical or simulation use. |
| `optimize_step` | true | `--no-optimize-step` | Write a smaller representation by omitting redundant surface-curve data. Disable for consumers that require that data. |
| `overwrite` | false | `--force` (`-f`) | The editor prompts before replacing an existing file unless overwrite is enabled. The current headless STEP writer replaces the destination on success even with this flag off. |
| `variant` | Empty | `--variant` | Use the chosen board variant. The dedicated CLI uses the first supplied variant. |
| `board_outlines_chaining_epsilon` | 0.01 mm | `--min-distance` | Outline continuity tolerance offered by the dialog; see the outline preflight below. |
| `use_drill_origin`, `use_grid_origin` | false | `--drill-origin`, `--grid-origin` | Choose a stored board origin. |
| `user_origin.x`, `user_origin.y` | 0 mm | `--user-origin`, e.g. `25x40mm` | Supply origin coordinates in the board frame. The CLI accepts a shared suffix `mm`, `in` or `inch`, with millimetres by default. |
| `use_defined_origin`, `use_pcb_center_origin`, `has_user_origin` | false | — | Saved origin-selection state. See execution precedence below. |

The editor offers all, selected, or filtered components. Selected
components are passed by reference. A component filter splits on commas
or whitespace; a net filter splits on commas and trims each entry. Both
match if any case-sensitive whole-string wildcard pattern matches (`*`
and `?`). An empty setting leaves that category unrestricted. A component
pattern is matched against the stored text of the footprint's Reference
field. Text variables are left as written and a variant's field override
does not supply a replacement reference for this comparison.

The export's `board_only` setting and `export_components = false`
both omit external models and generated component bodies. The footprint's
own `board_only` and `exclude_from_bom` attributes, including a variant's
BOM exclusion, do not exclude it from STEP. Component selection, DNP and
unspecified-type settings affect models and generated bodies. Pads, holes
and footprint artwork are processed separately.
The net filter is applied to eligible copper by board net name, without
excluding substrate holes or component models. Mask processing can depend
on copper options, as described below.

## Origins and the board outline

The executed STEP origin is the drill/place auxiliary origin if requested,
otherwise the grid origin if requested, otherwise the explicit coordinates
(default `(0, 0)`). The job's origin-selection flags for user and centre
modes do not change that precedence. The editor's Board Center choice
uses the centre of the drawn Edge.Cuts bounds, including footprint
Edge.Cuts shapes. When configuring a job, it stores that point in `user_origin.x` and `user_origin.y`; the
headless writer does not recalculate it on each run. From a board point
`(x, y)` and selected origin `(ox, oy)`, use `(x − ox, oy − y)` in STEP
millimetres. The front side faces positive Z. A choice of XY origin does
not move the Z planes.

Build the physical profile from the centre lines of Edge.Cuts geometry,
including eligible footprint edges. Preserve closed exterior profiles and
cutouts. Multiple disjoint outlines can produce separate board solids.
The editor first checks for a closed profile with its selected tolerance
(0.001, 0.01, or 0.1 mm) and stops if that check fails. In the current
headless builder the outline is built with the board's own outline
chaining tolerance (normally 0.01 mm) and the board's geometric error.
The CLI parses `--min-distance` and the job stores its counterpart, but
neither currently replaces the board's chaining tolerance in that
builder. This tolerance is separate from the CAD operation tolerance.

The headless builder can infer a rectangular profile if it cannot obtain
one from the edges. It uses the Edge.Cuts bounds, then the overall board
item bounds for a degenerate Edge.Cuts rectangle. If still degenerate,
it expands the bounds by 1 mm on each side. An invalid outline can issue
a warning and still yield a file. This fallback is also relevant to a
headless export with body display disabled because the outline can clip
other features.

## Board solids and layer geometry

Use the stored stackup, or a default stackup built for the board's copper
layer count and design settings. The substrate is one extrusion of each
profile between the inside faces of the outer copper foils. Set Z = 0
at the substrate's back surface; back copper extends into negative Z.
Start the layer walk at the back, accumulating all dielectric sublayer
thicknesses. For an inner foil following prepreg during the upward walk,
KiCad places the foil on the downward side of its recorded layer plane.
Outer foil thickness comes from the stackup. If the substrate thickness is below 0.01 mm, the exporter tries the sum
of enabled dielectric and inner-copper thicknesses. If that sum is also
below 0.01 mm, it uses 1.6 mm. It warns when using this fallback.

- **Holes and extra machining.** Pad drill geometry cuts the substrate
  irrespective of pad copper export. Use the placed drill shape and
  orientation, including oval slots and NPTH. The via barrel spans the
  via's actual layer pair. Where modeled, primary plating uses a nominal
  0.025 mm radial thickness. The via-body-cut and fill-all-vias switches
  control the primary substrate and copper cuts independently.
  [Backdrills](#backdrills) use the named machining span. Counterbore
  and countersink records also supply modeled machining.
- **Copper.** Use effective pad and via shapes, track widths and arcs,
  and stored zone polygons for enabled source categories. Use the
  layer-specific flash state for pad lands. Copper artwork may be
  included with tracks: a footprint graphic touching eligible pad
  copper can be grouped under that pad's net. Without a net filter,
  remaining footprint copper graphics can be included as unassigned
  copper. The exporter combines polygons within a layer and net,
  subtracts hole outlines, and clips the polygon layers to the board
  outline. Castellated pad geometry is clipped to the outline.
- **Silkscreen.** Export the chosen sides' artwork and text as surfaces
  0.040 mm beyond the outer copper faces. Pad drills and open via
  openings interrupt the surface. A filled or capped via is not treated
  as open for this purpose. This is a 3D export path with its own
  geometry rules, independent of the Gerber legend clipping switch.
- **Solder mask.** Export remaining mask material as a surface 0.015 mm
  beyond the outer copper face. Begin with the board profile and subtract
  openings from the applicable mask geometry, including exposed tracks,
  graphics, filled mask zones and drill openings. Pad land expansions
  are added when pad export is enabled and that pad passes the net
  filter. Mask zones fill in mask-opening geometry even when copper-zone
  export is off. The STEP mask construction does not run the Gerber
  minimum-web healing pass. Paste and fabrication drawing layers are
  outside these STEP layer selections.

The assembly keeps component instances and can name them by reference
designator. Board body, copper, pads, vias, silkscreen and mask are
represented as distinguishable groups where present. Stackup colours
supply mask and silkscreen colour, and the board body can take the
front mask colour when separate mask surfaces are omitted. Native
STEP output preserves imported model colours. Its product name is
based on the destination basename.

### Backdrills

The same construction applies to `backdrill` and `tertiary_drill` on a
via, or on a pad with a primary hole. The cutter is circular, with the
positive X dimension of that machining record as its diameter. For board
files this is the record's own `(size DIAMETER)`. Centre it at the placed
pad or via position, which is also the midpoint of an oval primary hole.
The footprint's scale affects the placement of the pad centre. The
backdrill diameter stays at its stored board-space size. A pad land or
legacy drill `offset` does not move the cutter.

Use the same copper-foil Z intervals as for the assembly. Let `zlow` be
the lowest face and `zhigh` the highest face of the two named endpoint
foils taken together. The flat-ended cylinder spans
`[zlow − 0.001 mm − B, zhigh + 0.001 mm + F]`, where `B` is 0.5 mm
if either endpoint is B.Cu and zero otherwise, and `F` is 0.5 mm if
either endpoint is F.Cu and zero otherwise. The 0.001 mm allowance is
applied at both ends. The 0.5 mm allowance is outward past an outer foil
and clears any extra pad thickness. For the usual outer-to-inner case,
the cut therefore passes through the entire terminating foil and extends
0.001 mm beyond its far face. This is independent of the
[drill file's depth annotation](Drill%20Export.md#backdrill-depth-annotation).

STEP uses the geometric interval between the endpoints, regardless of
their order. `In1.Cu`–`B.Cu` opens the back surface just like
`B.Cu`–`In1.Cu`. Two inner endpoints produce an internal cut and open
neither outer mask or silk surface. The three-dimensional cylinder runs
the full named depth even when the host blind via spans fewer layers.

Subtract the cylinder from the substrate and from the exported pad and
barrel solids it intersects, including copper from other nets. Existing
material outside the cylinder is retained. For example, a smaller
cutter can leave an annulus of plating outside the bore. There is no
separate STEP via-fill solid in this path. `fill_all_vias` omits the
ordinary primary copper bore and leaves the primary barrel solid when
exported. The backdrill still subtracts from that solid. Neither
`cut_vias_in_body` nor `fill_all_vias` disables a backdrill.

There is also a two-dimensional subtraction before extruding track,
zone and other polygon copper. Subtract the cutter circle on copper
layers that are both in the named span, including its endpoints, and
in the host's copper layer set. The track or zone's net is immaterial.
For a blind via this planar subtraction does not extend past the host
via's layer set, even where the three-dimensional cutter reaches farther.
The cutter and these polygon knockouts are collected before applying
pad or via copper selection and the net filter. A filtered pad can
therefore still cut the substrate and the exported track or zone copper
on those layers.

On each outer side whose copper layer lies in the named span, subtract
an opening from exported mask and silkscreen. The opening has the cutter
diameter, polygonized to the board geometric tolerance. It receives no
mask expansion of its own. Independently generated apertures can make
the combined opening larger. The backdrill opening applies even if the
via is tented, capped or filled, and with `fill_all_vias` enabled. STEP
has no separate surface-finish coating or solder-paste geometry to open.
An outer copper land is cut as copper, as described above.

## Component model resolution and placement

A footprint may contribute multiple visible model records. Each model's
`(hide yes)` hides that record for every variant. Omitting `hide` or
setting it to `no` leaves the record visible. The footprint variant
record has no per-model visibility member. A variant can change the
footprint's DNP state. When `include_dnp` is false, that state determines
whether STEP skips the footprint's component geometry as a whole. It
cannot make an individually hidden model visible. An empty path contributes
nothing. STEP, compressed STEP and IGES can supply mechanical models.

### Model paths

The embedded URI is `kicad-embed://NAME`. The scheme and the entire name
after `://` are case-sensitive. Use `NAME` as the exact stored resource
key, including its extension, without decoding percent escapes or taking
only its basename. The footprint's embedded files are tried first,
followed by the board's. If neither provides the resource, the URI fails.

Expand the normal environment and project path variables for filesystem
references. For an ordinary relative path with no variable or alias,
use the first existing file in this order:

1. The relative path as written, from the exporter process's working
   directory.
2. The same path under the active project's directory, when available.
3. The same path under the resolved URI of the footprint's library,
   when that library-table row is available. No individual footprint
   filename is appended to the library URI.
4. The same path under the versioned 3D model directory, for example
   `${KICAD10_3DMODEL_DIR}` in KiCad 10.

The lookup is for that one path at each location. It does not recursively
search model directories. A leading variable which fails to resolve can
also be treated as a legacy configured alias; an ordinary relative path
is not tried against every configured alias directory.

### VRML substitution

First resolve the original VRML reference. A missing original file is
reported before substitution, even if a matching STEP file exists.
For an external model, keep the directory and exact basename spelling
of the resolved VRML file, and try these extensions in order:

```text
stp step STP STEP Stp Step stpz stpZ STPZ step.gz stp.gz iges IGES igs IGS
```

There is no separate case-insensitive sibling scan. Spelling variants
which are not in the list can match only if the filesystem itself
ignores the case difference. The first candidate imported successfully
wins.

For an embedded reference, collect alternatives from the footprint and
then the board. The resource key with its final extension removed must
match the original basename exactly, including case. For each extension
in the same preference list, try the first collected resource whose
extracted file has that exact final extension. This means compound
`step.gz` and `stp.gz` suffixes are usable for sibling files but do not
match as embedded alternatives. If no embedded alternatives were
collected, the normal sibling lookup is applied beside the extracted
VRML file. The substituted model uses unit scale and the same stored
model offset and rotation. A VRML mesh itself contributes no STEP
component geometry.

### Model transforms

Apply the following transforms to a point in an imported model:

1. Apply the model's axis scale, then the stored rotations about local
   X, Y, and Z in that order, each with the negative of its stored angle
   in a right-handed mechanical frame.
2. Translate by the model's local offset in millimetres. Also add
   0.05 mm of outward standoff. The base mounting plane is the outside
   face of the corresponding copper foil. For front placement add the
   front plane's Z to the local offset. For back placement subtract the
   back plane's Z at this step, then rotate 180° about X. The X rotation
   turns the local outward offset toward the back of the board.
3. Rotate about Z by the footprint's stored angle with the positive
   sign in the mechanical frame. Translate by the footprint anchor
   relative to the chosen origin, with board Y inverted.

For example, with no model offset or rotation and no footprint rotation,
model origin Z is the front copper outer plane plus 0.05 mm on a front
footprint, and the back copper outer plane minus 0.05 mm on a back
footprint. This placement uses the copper planes even when copper
geometry is omitted from the output.

A visible footprint extrusion body can also be generated from its
selected footprint outline, applying its own placement and size
settings. It uses its material's default colour when a custom colour is
absent. A positive stored standoff can also generate metallic pins from
the footprint's through-hole pads. Generated bodies follow the same
component selection as external models and can coexist with them.
