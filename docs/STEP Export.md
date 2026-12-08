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
and `?`). An empty setting leaves that category unrestricted. Component
selection, DNP and unspecified-type settings affect models and generated
bodies, while pads, holes and footprint artwork are processed separately.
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
  control the primary substrate and copper cuts independently. Pad and
  via secondary and tertiary drills can cut back to their named layers;
  STEP uses a circular cutter from the X drill dimension for these.
  Counterbore and countersink records also supply modeled machining.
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

## Component model resolution and placement

A footprint may contribute multiple visible model records. Resolve
model references against the board/project context, the footprint
library URI where available, and the normal configured model paths.
Embedded model references search the footprint's embedded files before
the board's embedded files. An empty or hidden model record contributes
nothing. STEP, compressed STEP and IGES can supply mechanical models.
With substitution enabled a resolved VRML model can be replaced by a
same-basename mechanical file. KiCad prefers STEP, then compressed
STEP, then IGES. It searches sibling files or same-basename embedded
alternatives as applicable. The substituted model uses unit scale and
keeps the footprint's model offset and rotation. If no substitution
succeeds, a VRML mesh contributes no STEP component geometry.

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
