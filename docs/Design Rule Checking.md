# KiCad design-rule checking

This document specifies the observable board DRC contract for current KiCad
board data. It complements [Design Rules File Format](Design%20Rules%20File%20Format.md),
[Project File Format](Project%20File%20Format.md), and [PCB File
Format](PCB%20File%20Format.md). It does not specify a UI, marker rendering,
threading, or a report-file format.

All lengths are millimetres. Curves may be tessellated within the board
geometric tolerance, rules.max_error; exact curves are equivalent when their
classification is the same. A required distance passes when measured distance
is equal to or greater than the resolved requirement. Negative clearances
deliberately permit overlap.

Native clearance checks additionally use an application DRC epsilon (normally
0.0005 mm), rather than `rules.max_error`, by testing a positive requirement
slightly inside its stated distance. This is an implementation tolerance, not
a project-file setting or a general half-nanometre rule. Zone-width analysis
has further approximation allowance. A clean-room checker should expose its
chosen tolerances and must not present them as serialized board settings.

## Run inputs and results

A board-only run receives the board, resolved project settings, custom rules,
and connectivity. It must not invent a schematic, library, fabrication stack,
or generated-fill state that was not supplied. Checks requiring one of those
inputs are context-dependent and must be reported as unavailable, not guessed.

Use effective geometry: flashed per-layer padstack lands, tracks and routed
arcs, vias, copper graphics, drilled-hole shapes, and current cached zone
fills. A zone outline is not its fill. Compatibility behaviour: KiCad's
board DRC does not refill zones as part of the DRC run. It evaluates the stored
fills, including an empty or stale one, and does not emit one universal
“out-of-date fill” result. A clean-room implementation may offer a separate
refill-before-check mode, but must label its results as different from a
native cached-fill DRC run. The stored polygons are evaluated even when the
zone record says `(fill no)`; that flag does not discard already stored fill
geometry for DRC.

Each result has a stable identifier, severity, one or two implicated items,
position, optional layer, measured and required values, and rule source.
Messages are presentation text, not stable identities. An item's order in a
marker is part of the exclusion identity. Native KiCad does not define one
global item-ordering function: each check supplies its own ordered items.
Consumers must therefore use the marker identity emitted with a result, rather
than trying to reconstruct it from a generic pair of items. A multi-layer item
may correctly yield one result per offending layer.

### Result-value units

`measured` and `required` are unformatted numeric values. They are not board
internal units and never inherit the user's display-unit preference.

| Constraint or check | Unit of measured and required values |
| --- | --- |
| clearance, creepage, hole/edge/courtyard/silk/physical clearance, widths, diameters, drill sizes, annular width, solder-mask/paste absolute margin, thermal gap/spoke width, track segment length | mm |
| length, net_chain_length, stub_length, skew | mm, except when that selected custom constraint is explicitly time-domain; then ps |
| track_angle | degrees |
| via_count, microvia_stack_depth, min_resolved_spokes | whole count |
| hole_aspect_ratio | dimensionless ratio |
| solder_paste_rel_margin | dimensionless fraction, so 0.05 means five percent |

Time-domain selection is lexical and belongs to the selected constraint, not
to a tuning profile or a net by itself. Only `length`, `net_chain_length`,
`stub_length`, and `skew` accept time units. A value expressed with a time
unit makes that constraint time-domain; a distance unit makes it spatial.

For a min/max violation, `required` is the bound which failed, not an
unrelated optimum value. Checks with no meaningful scalar measurement leave
both values absent rather than assigning a fabricated zero. A user interface
may format these values in any display units, but its formatted strings must
not be used for matching or exclusions.

## Severity identifiers and defaults

board.design_settings.rule_severities maps the identifiers below to ignore,
warning, or error. Unknown identifiers are preserved. Every listed identifier
defaults to error except the entries explicitly marked warning or ignore.

When a result was produced by a selected custom rule with an explicit
`severity`, that severity wins over `rule_severities`. A selected custom rule
with no severity uses the board setting for the resulting identifier. The
generic-warning and generic-error result identifiers always retain their
respective severity. An exclusion changes presentation to exclusion after this
selection; it does not alter the custom-rule or board setting.

| Identifier(s) | Default | Requirement / check |
| --- | --- | --- |
| unconnected_items, shorting_items, tracks_crossing | error | Connectivity and copper collision |
| items_not_allowed, text_on_edge_cuts | error | disallow area / Edge.Cuts content |
| clearance, hole_clearance, copper_edge_clearance, creepage | error | Matching constraint |
| copper_outside_board | warning | Copper outside valid board region |
| isolated_copper, copper_sliver | warning | Zone-fill topology |
| starved_thermal | error | min_resolved_spokes |
| via_dangling, track_dangling | warning | Connectivity |
| hole_to_hole, holes_co_located | warning | hole_to_hole / coincident drills |
| track_width, track_angle, track_segment_length | error | Matching track constraint |
| annular_width, drill_out_of_range, microvia_drill_out_of_range, via_diameter, hole_aspect_ratio | error | Pad/via geometry |
| connection_width | warning | connection_width |
| padstack | warning | Questionable pad/via construction |
| padstack_invalid, through_hole_pad_without_hole | error | Invalid pad/via construction |
| malformed_microvia_stack_span, microvia_stack_depth | error | Microvia topology |
| microvia_stack_not_filled, microvia_crosses_core | warning | Microvia manufacture |
| courtyards_overlap, malformed_courtyard, pth_inside_courtyard, npth_inside_courtyard | error | Courtyard geometry |
| missing_courtyard | ignore | Missing courtyard |
| item_on_disabled_layer, invalid_outline | error | Board validity |
| silk_overlap, silk_over_copper, silk_mask_clearance, silk_edge_clearance, text_height, text_thickness | warning | Silk/text checks |
| solder_mask_bridge, solder_mask_sliver | error | Mask apertures; the latter is the persisted-name alias of the former. |
| length_out_of_range, net_chain_stub_length, net_chain_return_path, net_chain_tuning_profiles, skew_out_of_range, too_many_vias, diff_pair_gap_out_of_range, diff_pair_uncoupled_length_too_long | error | Route length, chain, skew, via-count, or differential-pair constraint |
| mirrored_text_on_front_layer, nonmirrored_text_on_back_layer | warning | Readability |
| footprint | error | Footprint validity |
| footprint_type_mismatch | ignore | Footprint/pad-type advisory |
| footprint_scaled_with_pads | warning | Scaled footprint with pads |
| duplicate_footprints, missing_footprint, extra_footprint, net_conflict, footprint_symbol_mismatch, footprint_symbol_field_mismatch | warning | Schematic parity |
| footprint_filters_mismatch, tuning_profile_track_geometries, track_not_centered_on_via | ignore | Advisory/compatibility |
| lib_footprint_issues, lib_footprint_mismatch | warning | Library parity |
| unresolved_variable, assertion_failure, generic_warning, generic_error | error | Expansion/custom assertion |
| missing_tuning_profile | warning | Net class references missing profile |
| track_on_post_machined_layer, via_stitch_overlap | error | Manufacture/generator consistency |

hole_near_hole is a deprecated severity alias for hole_to_hole. If both occur,
hole_to_hole wins. Older courtyard booleans map to missing_courtyard and
courtyards_overlap. zones_intersect is obsolete internal material, not a
current report identifier.

`rule_severities` names report identifiers, not constraint spellings. Thus
`physical_clearance` uses the `clearance` setting and persisted
`DRCET_CLEARANCE`; `physical_hole_clearance` uses `hole_clearance` and
`DRCET_HOLE_CLEARANCE`. `silk_mask_clearance` is a real setting key and
defaults to warning. `solder_mask_sliver` is accepted as a setting alias for
the `solder_mask_bridge` report key and defaults to error. An explicit custom
rule severity still overrides whichever board setting would otherwise apply.

### Persisted DRC error identifiers

The following table is the complete mapping between the checking identifiers
in this document and the `DRCET_...` value used in a marker or exclusion.
`zones_intersect` is retained only for compatibility and is not a normal
current result. `tuning_profile_track_geometries` is the displayed checking
identifier for `DRCET_TUNING_PROFILE_IMPLICIT_RULES`. `via_stitch_overlap` has
no representable persisted error identifier in the current protocol and must
not be offered as a durable marker exclusion.

| Checking identifier | Persisted error identifier |
| --- | --- |
| unconnected_items | DRCET_UNCONNECTED_ITEMS |
| shorting_items | DRCET_SHORTING_ITEMS |
| items_not_allowed | DRCET_ALLOWED_ITEMS |
| text_on_edge_cuts | DRCET_TEXT_ON_EDGECUTS |
| clearance | DRCET_CLEARANCE |
| creepage | DRCET_CREEPAGE |
| tracks_crossing | DRCET_TRACKS_CROSSING |
| copper_edge_clearance | DRCET_EDGE_CLEARANCE |
| physical_clearance | DRCET_CLEARANCE |
| physical_hole_clearance | DRCET_HOLE_CLEARANCE |
| zones_intersect | DRCET_ZONES_INTERSECT |
| isolated_copper | DRCET_ISOLATED_COPPER |
| starved_thermal | DRCET_STARVED_THERMAL |
| via_dangling | DRCET_DANGLING_VIA |
| track_dangling | DRCET_DANGLING_TRACK |
| hole_to_hole | DRCET_DRILLED_HOLES_TOO_CLOSE |
| hole_near_hole (legacy alias) | DRCET_DRILLED_HOLES_TOO_CLOSE |
| holes_co_located | DRCET_DRILLED_HOLES_COLOCATED |
| hole_clearance | DRCET_HOLE_CLEARANCE |
| connection_width | DRCET_CONNECTION_WIDTH |
| track_width | DRCET_TRACK_WIDTH |
| track_angle | DRCET_TRACK_ANGLE |
| track_segment_length | DRCET_TRACK_SEGMENT_LENGTH |
| annular_width | DRCET_ANNULAR_WIDTH |
| drill_out_of_range | DRCET_DRILL_OUT_OF_RANGE |
| via_diameter | DRCET_VIA_DIAMETER |
| padstack | DRCET_PADSTACK |
| padstack_invalid | DRCET_PADSTACK_INVALID |
| microvia_drill_out_of_range | DRCET_MICROVIA_DRILL_OUT_OF_RANGE |
| courtyards_overlap | DRCET_OVERLAPPING_FOOTPRINTS |
| missing_courtyard | DRCET_MISSING_COURTYARD |
| malformed_courtyard | DRCET_MALFORMED_COURTYARD |
| pth_inside_courtyard | DRCET_PTH_IN_COURTYARD |
| npth_inside_courtyard | DRCET_NPTH_IN_COURTYARD |
| item_on_disabled_layer | DRCET_DISABLED_LAYER_ITEM |
| invalid_outline | DRCET_INVALID_OUTLINE |
| missing_footprint | DRCET_MISSING_FOOTPRINT |
| duplicate_footprints | DRCET_DUPLICATE_FOOTPRINT |
| net_conflict | DRCET_NET_CONFLICT |
| extra_footprint | DRCET_EXTRA_FOOTPRINT |
| footprint_symbol_mismatch | DRCET_SCHEMATIC_PARITY |
| footprint_symbol_field_mismatch | DRCET_SCHEMATIC_FIELDS_PARITY |
| footprint_filters_mismatch | DRCET_FOOTPRINT_FILTERS |
| lib_footprint_issues | DRCET_LIB_FOOTPRINT_ISSUES |
| lib_footprint_mismatch | DRCET_LIB_FOOTPRINT_MISMATCH |
| unresolved_variable | DRCET_UNRESOLVED_VARIABLE |
| assertion_failure | DRCET_ASSERTION_FAILURE |
| generic_warning | DRCET_GENERIC_WARNING |
| generic_error | DRCET_GENERIC_ERROR |
| copper_sliver | DRCET_COPPER_SLIVER |
| silk_overlap, silk_over_copper | DRCET_SILK_CLEARANCE |
| silk_mask_clearance | DRCET_SILK_MASK_CLEARANCE |
| silk_edge_clearance | DRCET_SILK_EDGE_CLEARANCE |
| solder_mask_bridge, solder_mask_sliver | DRCET_SOLDERMASK_BRIDGE |
| text_height | DRCET_TEXT_HEIGHT |
| text_thickness | DRCET_TEXT_THICKNESS |
| length_out_of_range | DRCET_LENGTH_OUT_OF_RANGE |
| skew_out_of_range | DRCET_SKEW_OUT_OF_RANGE |
| too_many_vias | DRCET_VIA_COUNT_OUT_OF_RANGE |
| diff_pair_gap_out_of_range | DRCET_DIFF_PAIR_GAP_OUT_OF_RANGE |
| diff_pair_uncoupled_length_too_long | DRCET_DIFF_PAIR_UNCOUPLED_LENGTH_TOO_LONG |
| footprint | DRCET_FOOTPRINT |
| footprint_type_mismatch | DRCET_FOOTPRINT_TYPE_MISMATCH |
| through_hole_pad_without_hole | DRCET_PAD_TH_WITH_NO_HOLE |
| mirrored_text_on_front_layer | DRCET_MIRRORED_TEXT_ON_FRONT_LAYER |
| nonmirrored_text_on_back_layer | DRCET_NONMIRRORED_TEXT_ON_BACK_LAYER |
| missing_tuning_profile | DRCET_MISSING_TUNING_PROFILE |
| tuning_profile_track_geometries (also known as tuning_profile_implicit_rules) | DRCET_TUNING_PROFILE_IMPLICIT_RULES |
| track_on_post_machined_layer | DRCET_TRACK_ON_POST_MACHINED_LAYER |
| track_not_centered_on_via | DRCET_TRACK_NOT_CENTERED_ON_VIA |
| footprint_scaled_with_pads | DRCET_FOOTPRINT_SCALED_WITH_PADS |
| via_stitch_overlap | No current DRCET value; do not serialize as an exclusion. |
| net_chain_stub_length | DRCET_NET_CHAIN_STUB_TOO_LONG |
| net_chain_return_path | DRCET_NET_CHAIN_RETURN_PATH_BREAK |
| net_chain_tuning_profiles | DRCET_NET_CHAIN_TUNING_PROFILES |
| malformed_microvia_stack_span | DRCET_MALFORMED_MICROVIA_STACK_SPAN |
| microvia_stack_not_filled | DRCET_MICROVIA_STACK_NOT_FILLED |
| microvia_stack_depth | DRCET_MICROVIA_STACK_DEPTH |
| hole_aspect_ratio | DRCET_HOLE_ASPECT_RATIO |
| microvia_crosses_core | DRCET_MICROVIA_CROSSES_CORE |
| copper_outside_board | DRCET_COPPER_OUTSIDE_BOARD |

## Constraint resolution

Custom rules use the normal later-matching-rule override defined in [Design
Rules File Format](Design%20Rules%20File%20Format.md#rule-application-and-severity).
An explicit selected custom constraint replaces the relevant net-class or
project default unless explicitly stated otherwise. A project minimum is not
an additional floor under an explicit custom rule.

Clearance has a special legacy resolution path, which takes precedence over
the abbreviated table below. First, a declared net tie within one footprint
requires zero clearance. Next, a tested pad's own legacy `clearance`, or the
inherited legacy `clearance` of its footprint, wins over custom rules and net
classes; if both pads supply one, use the larger value. This legacy footprint
setting applies only to its pads, not to its tracks, graphics, text, or other
copper. If neither pad has that override, use the last matching explicit
custom `clearance` rule. Otherwise use the larger relevant net-class
clearance, raised (never replaced) by a zone-local clearance when larger.
`rules.min_clearance` is a floor only for the legacy override and this
no-explicit-rule fallback. It is not applied after an explicit custom rule,
so a negative custom clearance remains meaningful.

| Constraint family | Resolution, highest precedence first | Fallback |
| --- | --- | --- |
| clearance | See the preceding legacy-clearance rule. | `rules.min_clearance`, then 0, only where that rule says it applies. |
| physical_clearance | custom rule | no implicit electrical fallback |
| hole_clearance | custom rule; local operation | rules.min_hole_clearance, then 0.25 |
| physical_hole_clearance | custom rule | 0 |
| edge_clearance | custom rule | rules.min_copper_edge_clearance, then 0.5 |
| track_width, via_diameter, hole_size, annular_width, hole_aspect_ratio | custom rule; applicable net-class routing value | no requirement when absent |
| diff_pair_gap, diff_pair_uncoupled | custom rule; net-class differential-pair value | no requirement when absent |
| length, skew, via_count, net_chain_length, stub_length, return_path | custom rule; matching chain/tuning profile | no requirement when absent |
| thermal_relief_gap, thermal_spoke_width, connection_width | pad/local override; custom rule; footprint inheritance; zone setting | no separate project floor |
| courtyard_clearance, silk_clearance, solder_mask_expansion, solder_mask_sliver, text_height, text_thickness, track_angle, track_segment_length, microvia_stack_depth | custom rule | no requirement when absent |

Net classes apply only to items with resolved electrical nets. A netless item
uses normal empty-net-name lookup; a pattern matching the empty name applies
before Default. Padstack checks use the effective layer's actual land, drill,
offset, and flash state.

## Geometry and pair rules

Electrical clearance compares different real nets on common copper layers.
Tracks, arcs, flashed vias, flashed pads, final zone fills, and board or
footprint graphic shapes (`gr_*` and `fp_*`) participate. A copper graphic does not need a net assignment:
it is compared with net-bearing copper as a netless object. Board and
footprint text, fields, text boxes, dimensions, and tables
are checked against zone fills on a copper layer, but are not generally
checked as copper-to-copper clearance participants. Reference images are
excluded from these checks. Copper barcodes are
ordinary graphic participants. A custom pad is its anchor plus all non-proxy
primitives. Same defined-net pairs do not make clearance violations; two
netless items likewise have no electrical-clearance or short result, whereas
a netless item and a defined-net item can have an electrical-clearance result.
For an ordinary copper-layer pair without an explicit clearance rule, that
result uses the applicable net-class clearance of the defined-net participant.
This DRC rule is distinct from the zone-fill knockout rule in [PCB File
Format](PCB%20File%20Format.md#zones-and-fills). In this no-explicit-rule
case, the zone's local clearance can raise that net-class value and
`rules.min_clearance` is then a floor. A matching explicit custom clearance
returns before either fallback is applied. Zone filling uses the same resolved
clearance when it constructs its electrical copper knockouts.

An exact contact between distinct defined nets is a shorting_items result,
not an additional clearance result. A track-pair tracks_crossing result is
reserved for an intersection of their centre lines; any other copper overlap
uses the shorting path. A check reports the selected pair and layer, rather
than aggregating all contacts between a pair of nets. A negative clearance
does not impose an overlap-depth limit: it disables the positive-clearance
test and permits any overlap. Contact for this purpose includes a
boundary-only touch; it is not, however, electrical connectivity. The latter
continues to require overlapping copper area.

There is no cross-provider rule that coalesces every collision between one
item pair into a single result. In particular, fills are tested through their
stored collision geometry and may yield more than one report. Result limits,
collector traversal, and geometry decomposition are therefore part of the
unstable-marker limitation described below.

Declared net ties suppress only the local tie relationship inside the net-tie
footprint: pads in the same declared group and copper entering the declared
tie-pad region. They do not create a board-wide relationship between the tied
nets.

For a routed track, routed arc, or via, the permitted entry region is the
copper land of a net-tie pad on that item's own net; entering only the other
pad of the tied pair is not exempt. This is not a general same-net rule for
all copper: it does not waive a collision involving an external-footprint pad,
a board graphic, or a zone fill. For a footprint graphic tested against a
zone, a separate special case permits overlap with a pad on the zone net or a
pad declared tied to it, but only where the graphic actually overlaps that pad
land. A near miss outside those lands is an ordinary violation.

Hole clearance compares a primary drill against other-net copper. Round drills
are discs; oval drills are true round-ended slots. Drill offset does not move
the hole. Hole-to-hole compares physical drill shapes regardless of net or
plating. Exact coincident drill centres report holes_co_located rather than a
second near-hole report.

Connectivity is per-layer overlapping copper area. Tracks, arcs, flashed vias,
flashed pad lands, and final filled zones can connect. Boundary-only contact
does not establish a connection. A thermal spoke counts only when its final
copper reaches final zone fill. Removed pad/via lands do not connect on that
layer. unconnected_items concerns declared pad-pin connectivity; track_dangling
concerns an unconnected track/arc end; via_dangling is a via connected on zero
or one layer. isolated_copper is disconnected final fill. starved_thermal
counts final landing spokes after clearance and width pruning against
rules.min_resolved_spokes.

## Outline, edge, courtyard, silk, and mask

The board region is closed Edge.Cuts graphical-shape loops. Nested loops
alternate material/cutout by parity. Open, self-crossing, overlapping, or
non-polygonizable loops report invalid_outline; do not clip against a partial
outline. Edge.Cuts text, zones, and images are not outline geometry.

edge_clearance compares copper and drilled/milled holes to Edge.Cuts effective
geometry. A slotted hole participates. The legacy project value -0.01 mm uses
one board-wide clearance equal to half the greatest graphical Edge.Cuts stroke
width; see [Project File Format](Project%20File%20Format.md#board-settings).
Copper entirely outside valid outline reports copper_outside_board; partial
escape is edge clearance. Silk uses silk_edge_clearance separately.

Courtyard overlap is positive-area overlap on the applicable front/back side;
boundary touch passes. Missing, non-closed, or non-polygonizable courtyards
report their respective identifiers. PTH/NPTH courtyard checks compare drill
geometry to another footprint's applicable courtyard.

Silk includes board and footprint graphics/text on the same side. It is checked
against other silk, mask apertures, and the board edge. A mask aperture is
effective copper/mask geometry expanded by resolved solder_mask_expansion and
local margin. solder_mask_sliver is remaining mask web; solder_mask_bridge is
one aperture joining different nets. Same-net aperture merging is not that
violation.

## Length, pairs, chains, and unsupported context

Route length includes tracks, routed arcs, and vias. With
rules.use_height_for_length_calcs, a via contributes stack height. Pad-to-die
data participates only where a selected profile explicitly models it. Pads and
zone area otherwise add no route length. Differential pairs use recognized
paired net names; coupled length is parallel same-layer route and uncoupled
length is its remainder. Results are per net/pair, not per segment.

Creepage, return path, net-chain trunk/stub topology, tuning profiles,
schematic parity, library parity, via stitching, post-machining, assertions,
and unresolved variables need stackup, generated objects, expansion, or
external schematic/library context. A file-only implementation must expose
these as unsupported/context-required; it must not substitute Euclidean
clearance or inferred data.

## Zones, keepouts, exclusions, and skips

Keepouts apply their disallow policy to copper, routing, and placement as
specified by the area; they are not electrical connections. Locked status,
visibility, and hidden layers do not exempt real board geometry. DNP/excluded
footprints remain board geometry unless an explicitly external export/parity
operation filters them.

Each `drc_exclusions` entry is a JSON object with an optional human `comment`
and a `marker` object. The marker object has exactly these identity-bearing
members when applicable:

| Member | Representation |
| --- | --- |
| `error_type` | The symbolic DRC error identifier, such as `DRCET_CLEARANCE`. |
| `position` | Object containing decimal-string integer `x_nm` and `y_nm` coordinates in nanometres. |
| `items` | Ordered array of objects, each containing UUID string `value`. There may be up to four items. |
| `layer` | Optional API board-layer enum name, for example `BL_F_Cu`; this is not the `.kicad_pcb` spelling `F.Cu`. |

JSON uses the protocol field spelling above. It omits an absent optional
member; in particular, 64-bit coordinates remain decimal strings rather than
JSON numbers. Nil or unavailable item UUIDs are omitted from `items`; they
are never represented by an empty string. `comment` is not part of matching
and may be freely changed.

The layer is persisted only for `copper_sliver`, `generic_warning`,
`generic_error`, `unconnected_items`, `starved_thermal`, and a drawing-sheet
`unresolved_variable` marker. Omit it for every other result, even if the
displayed marker happens to sit on a layer. For example, a clearance marker
has no `layer` member:

```json
{
  "marker": {
    "error_type": "DRCET_CLEARANCE",
    "position": { "x_nm": "12000000", "y_nm": "34000000" },
    "items": [ { "value": "01234567-89ab-cdef-0123-456789abcdef" } ]
  },
  "comment": "optional note"
}
```

To add an exclusion from a `Violation`, create a marker from the violation's
error identifier, exact marker position, ordered implicated-item UUID list,
and layer; then attach an optional comment. Do not use the English message,
rule name, measured value, required value, or severity as identity. Matching
is bytewise protocol-marker identity, so item order is significant. The
compatibility exception is `DRCET_UNCONNECTED_ITEMS`: omit its layer from the
matching key, so one exclusion applies to equivalent reports on several
layers.

Legacy material is decodable. A legacy string is a pipe-separated marker:
`CHECKING-ID|X-NM|Y-NM|ITEM-UUID|AUXILIARY-UUID`, with an optional trailing
layer in canonical board-file spelling, such as `F.Cu`, where that historical
checking ID used one. API names such as `BL_F_Cu` are not accepted legacy
layer spellings. A legacy array's first
string is that marker and its optional second string is the comment. A reader
must convert a syntactically valid legacy entry to the object form above,
preserving the comment. It must retain an invalid legacy string or array
verbatim and issue a warning rather than manufacture a marker identity.

The current object-form `layer` is an API enum, not a mechanically normalized
board-layer string. Writers and strict readers must use the named `BoardLayer`
mapping: for example `F.Cu` maps to `BL_F_Cu`, `In1.Cu` to `BL_In1_Cu`,
`Edge.Cuts` to `BL_Edge_Cuts`, and `User.1` to `BL_User_1`. Treat this as an
enumeration mapping rather than accepting an arbitrary `BL_`-prefixed string.
The complete current vocabulary is:

- `BL_UNKNOWN`, `BL_UNDEFINED`, and `BL_UNSELECTED` for API sentinel states.
- `BL_F_Cu`, `BL_In1_Cu` through `BL_In30_Cu`, and `BL_B_Cu` for copper.
- `BL_B_Adhes`, `BL_F_Adhes`, `BL_B_Paste`, `BL_F_Paste`, `BL_B_SilkS`,
  `BL_F_SilkS`, `BL_B_Mask`, `BL_F_Mask`, `BL_Dwgs_User`, `BL_Cmts_User`,
  `BL_Eco1_User`, `BL_Eco2_User`, `BL_Edge_Cuts`, `BL_Margin`, `BL_B_CrtYd`,
  `BL_F_CrtYd`, `BL_B_Fab`, `BL_F_Fab`, and `BL_Rescue` for the named
  technical layers.
- `BL_User_1` through `BL_User_45` for the numbered user layers.

Only the selected error types listed above serialize a marker layer. A marker
writer must not emit a sentinel or a layer outside that set merely because a
board item happens to have one.

#### Marker positions and item order

A marker position is already an integer point on KiCad's one-nanometre board
grid. It is written unchanged as `x_nm` and `y_nm`. There is no separate
marker-rounding rule or a universal “centre of violation” calculation.

For an ordinary geometric collision, the marker is the collision point returned
by the geometry operation. For a distance violation it is likewise the
checker's collision/nearest-point result, rather than the midpoint of the two
nearest points. Unary geometry checks normally use the affected item's
location or the detected invalid feature. Topology and aggregate checks use a
check-specific representative location, such as an offending endpoint, branch,
or first affected routing item. The marker's visual leader/path, if any, is
not part of exclusion identity.

Accordingly, a DRC API must expose the marker point and ordered marker-item
UUID list alongside a human-facing violation. It is insufficient to expose
only an unordered set of implicated objects. Existing exclusion data must be
matched with its stored marker fields verbatim.

#### Compatibility limit: graph, collector, and geometry ties

The following is an important limit on byte-for-byte compatibility. KiCad does
not publish a board-file ordering contract for its connectivity graph, route
walks, narrow-width collectors, outline collector, or geometric tie breaking.
Their result can depend on internal insertion order, address-ordered working
sets, spatial-index traversal, or concurrent collection. None of those is
recoverable from a `.kicad_pcb` file. A reader therefore cannot reconstruct a
native marker, and hence cannot predict whether a newly calculated result
matches a KiCad-created exclusion, for the checks marked **unstable** below.

This is not merely an output-order issue: `items` and `position` form the
exclusion identity. An implementation which imports an existing exclusion
must retain and compare its marker verbatim. It must not attempt to replace an
unstable native marker with a reconstructed one.

For results created by a clean-room checker, use this deterministic fallback:

- Compare canonical UUID text bytewise and place UUIDs in ascending order,
  after any explicitly fixed roles below have been assigned.
- Retain at most the first four UUIDs after that ordering.
- For an ambiguous geometric point, quantize each candidate coordinate to the
  nearest nanometre, with an exact half rounded away from zero. Choose the
  lexicographically smallest `(x_nm, y_nm)` candidate. For an equally-near
  pair, compare the two ordered endpoint pairs lexicographically and use the
  first point of the winning pair as the marker.
- For an overlap with no finite, unique candidate point, choose the
  lexicographically smallest point on the one-nanometre grid that belongs to
  the closed intersection. For a topology or aggregate result, use the
  position of the first ordered item.

These fallback choices are deliberately deterministic, but are **not
KiCad-marker-compatible** for an unstable check. Report that fact with the
result if exclusion interoperability is requested.

The stable roles and the compatibility status of current check families are:

| Check family | Marker items | Status |
| --- | --- | --- |
| clearance, physical_clearance, tracks_crossing | The two collision participants in ascending UUID order. | Stable item order; geometric point may still be implementation-dependent. |
| hole_clearance, physical_hole_clearance, hole_to_hole, holes_co_located | The two physical participants in ascending UUID order. | Stable item order; geometric point may still be implementation-dependent. |
| courtyards_overlap | The two footprints in ascending footprint UUID order. | Stable item order; overlap point is not specified. |
| pth_inside_courtyard, npth_inside_courtyard | Pad, then footprint owning the courtyard. | Fixed roles. |
| starved_thermal | Zone, then pad. | Fixed roles. |
| track_angle | Scanned track or routed arc, then connected track or arc. | Scan order is unstable. |
| track_on_post_machined_layer | Track or routed arc, then post-machined pad or via. | Fixed roles. |
| track_not_centered_on_via | Track or routed arc, then via. | Fixed roles. |
| unconnected_items | Native uses connectivity-edge source then target; the layer is ignored while matching the exclusion. | **Unstable:** graph construction does not define source, target, edge selection, or tie breaking in board-file terms. |
| shorting_items | Native reports two connectivity participants. | **Unstable:** collision and graph traversal select and order them. |
| solder_mask_bridge or solder_mask_sliver | If present, aperture first; then copper participants in ascending UUID order. Otherwise the two copper participants in ascending UUID order. | Fixed aperture role and stable copper order. |
| creepage | Start then end of the selected creepage path. | Path selection and its representative point are unstable. |
| diff_pair_gap_out_of_range | Positive-net member, then negative-net member. | Fixed roles; nearest-point tie is unspecified. |
| diff_pair_uncoupled_length_too_long | Native starts with one positive and one negative member, then further positive and negative members. | **Unstable:** member selection and within-polarity order are internal working-set order, not routed-connection order defined by the file. |
| connection_width | Contributing copper items. | **Unstable:** collector membership order and emission order are not board-file-defined. |
| length_out_of_range, skew_out_of_range, too_many_vias, net_chain_stub_length, net_chain_return_path, net_chain_tuning_profiles | Affected route or net-chain items. | **Unstable:** route/chain branch traversal and equal-length ties are not specified. |
| duplicate_footprints | Footprint being visited, then a prior footprint with the same reference. | **Unstable:** visit order is not a board-file contract. |
| malformed Edge.Cuts pair | The two outline items selected by the outline check. | **Unstable:** outline collection, pair selection, and equal-distance ties are not specified. |
| via_stitch_overlap | Generated via-stitch areas. | **Unstable** and has no serializable DRC error identifier, so it cannot form a durable exclusion. |

`items` has a maximum of four UUIDs. A check with a larger internal set keeps
only four selected items. The native selection for an unstable check is not
portable; the clean-room fallback above sorts the complete selected set and
then retains its first four members.

