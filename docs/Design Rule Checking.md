# KiCad design-rule checking

This document specifies the observable board DRC contract for current KiCad
board data. It complements [Design Rules File Format](Design%20Rules%20File%20Format.md),
[Project File Format](Project%20File%20Format.md), and [PCB File
Format](PCB%20File%20Format.md). It does not specify a UI, marker rendering,
or threading. The narrow `.rpt` ordering contract needed for compatible text
report generation is specified below; it is not a marker-identity rule.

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
and connectivity. It must not invent a schematic, library, or generated-fill
state that was not supplied. Where KiCad defines an effective default stackup,
the checks that explicitly use it may use that default; a clean-room
implementation must reproduce that documented default rather than invent a
fabrication stack of its own. Checks requiring other absent context are
context-dependent and must be reported as unavailable, not guessed.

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

### Rule label and bound provenance

The text report's `Rule:` line is the name of the parent rule of the resolved
constraint object selected for the item or item pair. It is not independently
the source of every number which that object contains. A constraint can carry
a minimum, optimum, and maximum from different origins; an error title names
the particular bound that failed, while `Rule:` still names the selected parent
rule. A local override has no parent rule and is reported as `Local override`.

The distinction is most visible for implicit net-class sizing rules. For a
connected item, an implicit rule for the effective class carries the board
setup's safety minimum together with the effective class's preferred (`opt`)
size. Therefore a via below the board minimum can have a title such as
`board setup constraints min diameter ...` but a `Rule:` line such as
`netclass 'Default'`. The former identifies the failed minimum; the latter
identifies the selected net-class rule that also supplies the preferred size.

This combined implicit form is used for track width, differential-pair track
width and gap, normal-via diameter and drill, and microvia diameter and drill.
The same reporting principle applies to every other rule-based check: a later
matching custom rule becomes the `Rule:` source even if it leaves the failing
minimum inherited from an earlier implicit constraint. A custom rule that
directly supplies the failed bound is normally named in both places. Checks
whose resolved constraint has only a board setup rule name that board setup
rule in `Rule:`.

Within an implicit net-class rule, its visible name is the individual class
that supplied the relevant effective class setting, not the complete composite
name. Thus a composite whose via diameter was filled from `Default` is labelled
`netclass 'Default'`, even when other constituent classes supply its other
settings. An item with no electrical net does not satisfy a net-class rule;
absent a matching custom rule it falls back to the applicable board setup
constraint. No violation is emitted when no applicable constraint supplies a
failing bound.

### Native text-report (`.rpt`) order

This section describes the current native text DRC report. It orders the
*already-created* live markers; it neither reruns checks nor derives a new
order from a violation's error identifier, message, rule, coordinates, layer,
or implicated-item UUIDs. Therefore `.rpt` order is distinct from the marker
item order used for exclusions.

The report has these fixed blocks, in this order:

1. DRC violations, including drawing-sheet markers.
2. Unconnected-pad markers.
3. Footprint/schematic-parity markers.
4. Ignored check categories.

Each of the first three blocks includes only the marker classes belonging to
that block and only severities selected for the report. Within a block, native
KiCad makes one stable severity ordering: errors first, warnings second, and
exclusions last. An excluded marker is placed in that last band even though
its rendered message uses the check's configured error or warning severity.
There is no further native sort within a band. In particular, results of the
same severity are not grouped by check kind or sorted by position, layer,
message, rule, UUID, or marker identity.

The remaining order is the board's live marker insertion order. A newly run
DRC recreates those markers as its checks emit them. That sequence may depend
on a check's collector or graph traversal, spatial-index ties, and parallel
work, none of which is a `.kicad_pcb` ordering contract. It is consequently
unsafe to use native `.rpt` order as a persistent identity or to expect an
identical order after a rerun.

One useful current special case is the connectivity pass. It visits the
board's combined track, routed-arc, and via collection in its live collection
order and emits `via_dangling` and `track_dangling` markers as it visits the
offending item. A normal file load appends those objects in their serialized
order, so two same-severity dangling-via entries commonly appear in source
order rather than coordinate, net-name, or UUID order. Later editing can
change that live collection order; it is a compatibility observation, not a
canonical board-item sort.

Do not confuse this with custom-rule precedence. For one constraint type,
implicit rules are loaded first and explicit design-rule-file records are
considered in their file order; a later matching constraint replaces an
earlier value of the same kind as described under constraint resolution.
Different violation kinds are instead emitted by separate DRC checks. In the
current native provider schedule, the disallow check runs before the copper
clearance check. Thus same-severity `items_not_allowed` markers normally
precede same-severity `clearance` markers in a freshly generated report. This
is check scheduling and marker insertion order, not an ordering of the two
rule names and not a persistent cross-version format contract.

The final ignored-check block is not a list of suppressed violations. It lists
the registered check categories whose board severity is `ignore`, in KiCad's
internal check-registry order; it follows all marker blocks even when no
violation is present. That registry order is not alphabetic and is not a
cross-version compatibility promise.

A clean-room writer which receives an existing ordered marker list should
preserve that list, after the error/warning/exclusion stable partition, to
match a native report most closely. A writer generating fresh results cannot
recover native within-band order from a board file. It should choose and
document a deterministic secondary order—for example error identifier, ordered
marker UUID array, layer, then marker `(x_nm, y_nm)`—rather than claiming
byte-for-byte native `.rpt` compatibility. The file's creation timestamp is
also inherently variable and must be normalized or omitted by any
version-control-oriented report mode.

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
| isolated_copper | warning | Zone-fill topology |
| copper_sliver | warning | Acute features in merged copper-layer geometry |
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
| silk_overlap, silk_over_copper, silk_edge_clearance, text_height | warning | Silk and text-height checks |
| text_thickness | warning | KiCad 10 text stroke check |
| line_width | warning | KiCad 11 text strokes, graphics and enabled text-box borders |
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
hole_to_hole wins. The legacy `rule_severities.legacy_no_courtyard_defined`
Boolean migrates to `missing_courtyard`, and
`rule_severities.legacy_courtyards_overlap` migrates to
`courtyards_overlap`: `true` becomes `error`, while `false` becomes `ignore`.
The legacy member is then removed. If both the legacy Boolean and destination
severity are present, migration writes the Boolean's mapped severity over the
destination value. `zones_intersect` is obsolete internal material, not a
current report identifier.

`rule_severities` names report identifiers, not constraint spellings. Thus
`physical_clearance` uses the `clearance` setting and persisted
`DRCET_CLEARANCE`; `physical_hole_clearance` uses `hole_clearance` and
`DRCET_HOLE_CLEARANCE`. `silk_over_copper` is the setting key for the native
silk-to-mask check (`DRCET_SILK_MASK_CLEARANCE`) and defaults to warning;
despite its historical name, `silk_mask_clearance` is not a setting key.
`solder_mask_sliver` is accepted as a setting alias for
the `solder_mask_bridge` report key and defaults to error. An explicit custom
rule severity ordinarily overrides whichever board setting would otherwise
apply; a check may instead define a constraint as a reporting suppression, as
`bridged_mask` does for solder-mask bridge candidates.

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
| silk_overlap | DRCET_SILK_CLEARANCE |
| silk_over_copper | DRCET_SILK_MASK_CLEARANCE |
| silk_edge_clearance | DRCET_SILK_EDGE_CLEARANCE |
| solder_mask_bridge, solder_mask_sliver | DRCET_SOLDERMASK_BRIDGE |
| text_height | DRCET_TEXT_HEIGHT |
| text_thickness (KiCad 10) | DRCET_TEXT_THICKNESS |
| line_width (KiCad 11) | DRCET_LINE_WIDTH (reads the DRCET_TEXT_THICKNESS alias) |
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

### Teardrop type in rule conditions

For every custom-rule condition evaluated by DRC, either operand which is a
teardrop area has effective `Type` **`Track`**.  This applies equally to
`padvia` and `track_end` teardrops, and applies when the matcher tries either
operand ordering.  Thus a condition testing `A.Type == 'Track'` selects a
teardrop and one testing `A.Type == 'Zone'` does not.  It is not limited to a
`disallow` rule.

The override is local to condition evaluation.  The stored object is still a
zone: it is not fed to the `track_width`, track-segment, differential-pair, or
route-length traversals merely because a rule condition sees it as a track.
Conversely, the copper-clearance provider has a dedicated teardrop path, so
two different-net teardrop areas are compared as copper even though that path
is zone-based rather than a track traversal.

Zone filling asks the same rule matcher for its physical and electrical
clearance constraints.  Consequently a clearance condition sees a teardrop as
`Track` both when DRC checks its final fill and when the filler chooses the
clearance used to cut its fill back.  A condition written for `Zone` does not
select that teardrop in either place.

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
| hole_clearance | custom rule | `rules.min_hole_clearance`, then 0.25 mm |
| physical_hole_clearance | custom rule | 0 |
| edge_clearance | custom rule | rules.min_copper_edge_clearance, then 0.5 |
| track_width | custom rule; net-class routing value as `opt` | `rules.min_track_width` |
| via_diameter | custom rule; net-class routing value as `opt` | `rules.min_via_diameter`, or `rules.min_microvia_diameter` for a microvia |
| hole_size | custom rule; net-class routing value as `opt` | `rules.min_through_hole_diameter`, or `rules.min_microvia_drill` for a microvia |
| annular_width | custom rule | `rules.min_via_annular_width` |
| hole_to_hole | custom rule | `rules.min_hole_to_hole` |
| hole_aspect_ratio | custom rule | no requirement when absent |
| diff_pair_gap, diff_pair_uncoupled | custom rule; net-class differential-pair value | no requirement when absent |
| length, skew, via_count, net_chain_length, stub_length, return_path | custom rule; matching chain/tuning profile | no requirement when absent |
| thermal_relief_gap, thermal_spoke_width | pad/local override; custom rule; footprint inheritance; zone setting | no separate project floor |
| connection_width | custom rule | `rules.min_connection`, then no positive floor |
| text_height | custom rule | `rules.min_text_height` on F.SilkS and B.SilkS only |
| text_thickness (KiCad 10) | custom rule | `rules.min_text_thickness` on F.SilkS and B.SilkS only |
| line_width (KiCad 11) | custom rule, including the old `text_thickness` spelling | `rules.min_silk_line_width`, default 0.08 mm on F.SilkS and B.SilkS only |
| courtyard_clearance | custom rule | 0 |
| silk_clearance | custom rule | `rules.min_silk_clearance` only when the target is F.SilkS or B.SilkS; otherwise no positive requirement |
| solder_mask_expansion, track_angle, track_segment_length, microvia_stack_depth | custom rule | no requirement when absent |
| solder_mask_sliver / solder_mask_bridge | board resolved solder-mask minimum width | no web check when the width is zero |

The net-class `track_width`, `via_diameter`, `via_drill`,
`microvia_diameter`, and `microvia_drill` values are **preferred (`opt`) routing
values**, not DRC minima. They select a router's nominal new track or via
size; an existing smaller via does not fail merely because it differs from
that value. The board `rules.min_*` values above are the implicit DRC minima.
An explicit custom rule replaces those implicit values; it is not raised again
by a project minimum. A rule may of course state its own `min`, `opt`, and/or
`max` clauses. Consequently, an explicit rule containing only `opt` replaces
the implicit minimum but supplies no new minimum; it is a routing preference,
not a violation threshold. A constraint form with no value clause contributes
no bound.

Net classes apply only to items with resolved electrical nets. A netless item
uses normal empty-net-name lookup; a pattern matching the empty name applies
before Default. Padstack geometry checks use each stored effective padstack
record and its own land, drill, offset, and layer applicability; they do not
follow connectivity-driven land removal.

### Unary geometry, text, and connection-width checks

`track_width` and `track_segment_length` test straight tracks and routed arcs,
using the stored width and centre-line length respectively. They evaluate the
rule on the item's own layer with the item as `A` and no `B`. Exact equality
with a bound passes; where both bounds fail, the minimum result is reported.
The marker contains the track alone. A straight track is marked at the midpoint
of its endpoints; an arc is marked at its start point.

`track_angle` is narrower in scope: it considers **two straight tracks** from
the board connectivity graph, not routed arcs. Their centreline segments must
intersect exactly; there is no separate one-nanometre endpoint tolerance. The
native angle is formed from each stored segment direction, reversed when the
intersection is its stored end. If an intersection lies in the interior of
either segment and the raw angle is above 90 degrees, KiCad subtracts 90
degrees from that raw angle. This is not the ordinary supplementary-angle
calculation. A continuous end-to-end straight run is 180 degrees, a right turn
is 90 degrees, and a
reversal is 0 degrees. A meeting for which KiCad's layer pad lookup finds a
pad is skipped; vias do not cause that skip. The lookup searches footprint pads
on the tested copper layer at the intersection, without a net filter; its
first-hit selection and detailed edge/hole behavior are not a file-format
contract. It does not model connectivity-driven land removal. The provider
scans each graph connection and does not deduplicate or sort the pair, so its
item order and
duplicate/tie behavior are not board-file-defined; its marker is at the
segment intersection.

In KiCad 10, `text_height` and `text_thickness` apply to fields, ordinary text,
text boxes, table cells, and dimensions. They skip items whose effective text is
hidden and do not separately exclude an empty or whitespace-only shown string.
In the reviewed KiCad 11 revision, the text checks skip empty shown strings and
still use the same effective text dimensions. See [line width in KiCad 11](#line-width-in-kicad-11)
for the additional graphic receivers. Height
is the stored text-height component. For a stroke font, thickness is the text
engine's effective pen width, including its defaulting and clamping behavior;
it is not merely the literal `thickness` member. Outline-font text has no
single pen width: a positive minimum is checked by whether offsetting the
rendered glyph outlines by half that minimum collapses a stroke, changes a
hole, or changes glyph area materially. The distance is exactly half the
required minimum for both the deflation and reinflation; KiCad adds neither a
DRC epsilon nor `rules.max_error`.

This is a polygon operation, not a true round offset. For both passes KiCad
uses its `CHAMFER_ALL_CORNERS` strategy (the geometry engine's square/chamfer
join), followed by its ordinary polygon Boolean processing. The offset's fixed
arc-approximation tolerance is 0.02 mm (`ARC_LOW_DEF`), independent of the
board's `max_error`, text size, font weight, and requested minimum. This is
especially significant at concave joins in a glyph: a geometrically round
offset is not equivalent to the native test.

For each outline glyph, KiCad records the original polygon's outline count,
hole count, and area *before* it changes the polygon. It clones the rendered
glyph while dropping only its cached triangulation; it does not first replace
the glyph by a separately winding-resolved form. After the deflation it calls
the polygon simplifier and compares that simplified result's outline and hole
counts with the original stored counts. A difference fails immediately. It
then reinflates the simplified result, this time asking the offset operation to
simplify its result, and compares its area with the original glyph area. A
relative difference strictly greater than ten percent fails. There is no
additional count, topology, or area criterion.

This test is made separately for every outline glyph; it does not use an
average or aggregate area for the string. Therefore a changed outer or hole
count in one glyph fails even when the sum of all glyph-area losses is small.
The glyphs are those returned by the item's render cache for its shown canvas
text. For a usable persisted board `render_cache`, they are the stored
polygons, including their stored bold-face appearance. Non-outline render-cache
glyphs, such as an outline-font overbar represented as a stroke glyph, are not
tested by this outline pass. The check does not derive a test pen from the
`thickness` member. Font size, face, bold choice, markup layout, and other
text settings nevertheless affect the rendered glyph geometry that is tested;
they are not separately folded into the required minimum.

There is no single measured-thickness value for this result, and a maximum
thickness does not test outline-font glyphs. An unavailable requested outline
face leaves the text untested and is a contextual font-resolution warning. The
tests use stored text dimensions, not a further footprint-scale adjustment at
check time. The item alone is the marker, at its stored position and layer. The
project silk minima are implicit rules on F.SilkS and B.SilkS; an explicit
matching rule replaces them.

`connection_width` is a per-net, per-copper-layer **copper neck** check. It
unions the final cached fills of every non-rule-area zone with flashed pads,
flashed vias, tracks, and routed arcs of that net on that layer, then examines
narrow regions of the resulting copper polygon. It is not restricted to
pad-to-zone joins,
and it may find a neck remote from a pad. The marker holds every copper item
contributing at the neck, with a two-point span across it; contributor order,
selection, and multiple-neck ordering are internal collector behavior and are
not stable marker order. To avoid false findings from approximated zone fills,
KiCad tests at the requested minimum reduced by twice the sum of the board DRC
epsilon, the board geometric maximum error, and the application extra-clearance
allowance. The reported actual span remains the polygonal span it measured.
`rules.min_connection` supplies the implicit minimum; a matching explicit rule
replaces it. There is no pad, footprint, or zone connection-width override.

A neck is not every narrow copper feature. KiCad's polygon collector starts at
concave boundary vertices and seeks a non-adjacent, nearby concave vertex. The
candidate must leave substantial boundary travel in both directions: each route
round the processed boundary must extend farther than the tested width in both
board axes. Consequently an isolated narrow track, a small pad, or a free thin
finger is not necessarily a connection-width result.

Before the vertex test, KiCad fractures a polygon with holes into bridged
outline chains. A candidate's two sides are the two boundary routes between its
endpoints on that fractured chain, not necessarily two routes on the original
outer contour. Therefore a thin web from a hole to an outer edge, between two
holes, or between thermal-relief gaps can be a connection-width result when it
satisfies the substantial-region test. The test includes net code zero as its
own net and therefore does not omit netless copper. Lands contribute their
copper land, not their drills; final zone-fill holes participate through this
fractured representation.

Curves are polygonized with KiCad's fixed high-definition tolerance of
0.005 mm before this analysis. This is independent of `rules.max_error`; an
exact-curve implementation must reproduce that tessellation, including its
integer-grid vertices, for KiCad-compatible classification.

The application extra-clearance allowance defaults to 0.0005 mm; it is an
advanced application preference, not a board or project-file setting. Thus,
with the normal 0.0005 mm DRC epsilon and 0.005 mm maximum geometric error,
the collector reduces a requested minimum by 0.012 mm. KiCad runs the neck
search separately for every distinct positive `connection_width` minimum in
the resolved rule set, including the implicit `rules.min_connection` minimum.
For that pass it hit-tests the span midpoint with *that pass's* minimum as
radius, then uses the first two returned objects as `A` and `B` for rule
evaluation. It does not first choose the largest possible rule minimum, probe
the span endpoints, evaluate every contributor pair, or define an item-order
tie break in board-file terms. A candidate is reported only by the pass whose
resolved `A`/`B` rule has that exact minimum.

The candidate test is based on concavity, local-inside tests at the endpoints,
distance, and substantial boundary travel; it does not separately require that
the midpoint or both ends lie in copper. This matters for bridged hole
boundaries and slits. Each retained concave-vertex pair is reported
independently. The native traversal follows the processed boundary order, not
lexicographic coordinate order; for each eligible vertex it retains its nearest
eligible partner. After accepting a pair it suppresses those two vertices and
their immediate boundary neighbours. A rejected candidate suppresses nothing.
There is no general midpoint-distance coalescing, “narrowest first”, or
one-result-per-neck rule, and emitted-pair order is collector-dependent.

### Holes, lands, and stacks

`hole_size` is unary and is evaluated without a layer. For a pad with an oval
drill, the minimum uses its minor drill dimension and the maximum uses its
major dimension. A single result is emitted when both fail; the minimum
failure is the reported detail. For a via, the drill is round. The marker has
the item alone and uses its stored position (the pad origin, not a separately
offset drill centre); the rendered marker geometry may extend toward the
measured drill edge.

`via_diameter` is evaluated once for every distinct via-padstack layer record,
excluding ghost layers. The record selector is `ALL_LAYERS` for a normal
padstack, `F.Cu`, `Inner`, or `B.Cu` for a front/inner/back padstack, and the
stored layer name for a custom padstack. Thus a normal via is checked once,
not once per copper layer it spans; its one result is not a worst finding
merged from its physical layers. A front/inner/back padstack has three logical
records, and a custom padstack is checked once for each stored layer record,
including a record outside the via's drilled span.

For the `ALL_LAYERS` and `Inner` record selectors, a rule's layer selector is
not matched against each physical layer of the via. It is eligible when the
rule selects at least one enabled board layer. Consequently an `In1.Cu` rule
can constrain the single normal-via record when `In1.Cu` is enabled, but it
does not produce an In1-specific result. A custom-record selector is a real
layer and is tested normally. Backdrilling and post-machining do not alter the
land diameter or annular-width measurement for these two checks.

`annular_width` likewise evaluates the effective via or pad land on each
distinct padstack layer. The annular check includes vias and drilled
plated-through-hole pads; ghost via layers are skipped. Its
measurement is the narrowest copper ring around the effective hole; a hole
that reaches or lies wholly outside an edge has zero annulus. The same measured
narrowest width is compared with both `min` and `max`; `max` is not a
separate widest-ring measurement. It is not a substitute for padstack validity
checking. Connectivity-driven unused-layer removal does not suppress the
padstack geometry check; only a layer for which the padstack has no applicable
land is absent from it. In particular, a via's `start_end_only` setting changes
the flashed board copper but does not remove an otherwise stored padstack
record from `via_diameter` or `annular_width`.

These per-layer geometry findings each retain their own diagnostic result and
measured geometry. Their persisted DRC marker has the item UUID but no layer
member, so an exclusion for that marker identity suppresses equivalent results
on all of the item's failing layers.

For a front/inner/back padstack failure on its aggregate inner record, the
live DRC result's layer is the pseudo-layer `Inner`. It identifies the shared
inner-record geometry, not one physical inner copper layer. A UI or JSON result
may display `Inner`, but it must not turn it into a physical `InN.Cu` layer or
use it as a persisted physical-layer exclusion key.

Here “ghost layer” has a narrow padstack meaning. For a blind, buried, or
microvia using a front/inner/back padstack, F.Cu is ghost unless the drill
starts on F.Cu, B.Cu is ghost unless it ends on B.Cu, and the aggregate inner
layer is ghost on a two-copper-layer board. It does not mean every layer outside
the via span, nor a layer omitted by connectivity-based land removal.

`hole_clearance` is the electrical drill-to-copper test. It considers the
effective hole shape, including a slot, against tracks, routed arcs, vias,
pads, stored zone fill, copper graphic shapes, and copper barcodes on a common
applicable layer. Ordinary text, text boxes, dimensions, and tables are not
direct drill-clearance participants. It does not impose a clearance on a
hole's own land. It is a clearance to *unassociated* copper, with these
comparison-specific waivers:

- A routed track, routed arc, or via is not compared with another routed item
  bearing the same net code. This includes an unconnected code.
- A zone with a defined net is not compared with an item on that same defined
  net. A netless zone has no such waiver.
- A pad has no hole-clearance test against any other connected item bearing its
  same nonzero net. This covers a same-net track ending at a through-hole pad
  centre and a same-net via-in-pad. Equivalent pads also have no such test.
  Two otherwise-unconnected pads do not acquire the defined-net waiver merely
  because both codes are zero.

Thus a track may overlap or stop anywhere on a defined-net pad's land, may end
at a same-net via centre, a defined-net plane may cover its same-net stitching
via, and same-net stacked microvia hops do not report `hole_clearance`.
Differently-netted stack hops may still be compared. An **equivalent pad** is
one in the same parent footprint with the same nonempty pad number; this
historical representation lets several overlapping pad records describe one
logical pad. A custom `hole_clearance` rule is the only local override; there
is no separate pad or footprint “local operation” setting. Otherwise the
implicit project value is `rules.min_hole_clearance` (default 0.25 mm). Normal
net-tie exclusion applies at a qualifying tie-pad land, but it is not a general
exemption for every item associated with a tie.

`physical_hole_clearance` is a distinct, rule-only check. It is applied when
at least one physical participant has a hole, irrespective of net, and has no
implicit nonzero fallback. It uses the physical-layer scope of the ordinary
physical-clearance check, including non-copper physical layers where those
items exist; unlike electrical hole clearance, that participant set includes
text, text boxes, dimensions, tables, and the table's individual cells. Both round drills and slots
participate. A no-rule value of zero does not report a separation failure.

`hole_to_hole` compares manufacturing hole shapes, including slots. Its
implicit minimum is `rules.min_hole_to_hole`. Via-to-via comparison is skipped
when the two vias have no copper layer in common; it does not require two
shared layers. Microvias are indexed as possible neighbours but are not
themselves queried. Consequently, two microvia hops do not create
`holes_co_located` or `hole_to_hole` merely by forming a stack, while a
non-microvia or drilled-pad query can still compare a nearby microvia.

### Co-located drilled holes

`holes_co_located` is a companion diagnostic of the native hole-to-hole
collector, rather than a design-rule constraint. It considers every pair that
collector reaches: drilled or milled pads, plus vias as described above. It
does not distinguish plating, net, drill shape, drill diameter, or slot
orientation.

The two effective drill **centres** are compared before any edge-to-edge
clearance calculation. If their Euclidean separation is strictly less than the
board DRC epsilon, the pair produces `holes_co_located`. Equality with the
epsilon is not co-location. This is intentionally a tolerance test, not an
integer-coordinate equality test. The result has neither a measured nor a
required value, no selected custom `hole_to_hole` rule, and no layer.

A co-located pair is classified before `hole_to_hole`: while this result is
enabled, it replaces the ordinary near-hole result even if the latter's
minimum is zero, negative, or no pair-specific rule would select it. If the
co-location result has reached its report limit or is not being collected, the
same pair may instead continue to the normal `hole_to_hole` comparison. The
collector itself requires a strictly positive effective `hole_to_hole` minimum
somewhere on the board in order to run; a board whose applicable minima are
all zero or negative produces neither diagnostic.

Its two marker items are sorted by UUID, but its marker point is the centre of
the hole which encountered the pair during native traversal. It therefore need
not be the centre belonging to the first marker item. The traversal visits
non-microvia vias before drilled pads and otherwise follows KiCad's in-memory
item order, which is not a board-file canonical order. A lossless reader must
retain a persisted marker verbatim; a clean-room checker should describe this
point selection as non-compatible unless it reproduces that traversal.

Layer selection is not uniform across the hole checks. `via_diameter` and
`annular_width` use the distinct padstack records described above, not every
flashed physical copper layer. `hole_size`, `hole_aspect_ratio`, and
`hole_to_hole` are evaluated without a layer; a layer-restricted custom rule
therefore cannot set a separate drill limit for each layer. Such a rule remains
eligible whenever its selected layer set has at least one enabled board layer:
its layer restriction is not tested against an undefined check layer.
`microvia_stack_depth` is evaluated on the top member of the derived stack at
that member's layer.

Primary, secondary/tertiary, and post-machining drills are not interchangeable
in these tests. Hole-to-hole uses the largest applicable manufacturing hole.
Electrical hole clearance and **physical-hole** clearance use an enlarged hole
on a layer affected by backdrilling or post-machining. Ordinary
`physical_clearance` compares the items' ordinary effective bodies; it does
not separately compare their drills. `annular_width`, drill-size, and
aspect-ratio checks use the primary drill. Zone filling uses that same
layer-effective enlarged hole when it builds a drill clearance; a freshly
refilled zone must not be allowed to collide with a backdrill or post-machined
opening. This applies even to a same-net zone connection: its ordinary primary
drill remains in the cached connected fill and is removed by the actual drilling
operation, but the larger affected-layer opening is knocked out. A matching
`physical_hole_clearance` rule can add further gap.

A post-machining operation applies only on copper layers whose stackup
distance from its front or back face is strictly less than its effective depth.
A counterbore has its stated diameter throughout that depth. A countersink
with an angle tapers linearly from its stated face diameter with depth; when
its depth is omitted, the angle and face diameter determine it. A loaded board
without an explicit stackup uses KiCad's documented default stackup for this
calculation. A padstack can carry front and back post-machining data for both
pads and vias. The countersink angle is the full cone angle. A counterbore with
no depth affects no copper layer, although its stated size still counts when
calculating the largest manufacturing hole for hole-to-hole clearance.

The distance is zero at the operation's own outer copper layer. Starting from
an outer layer, it includes the complete source foil, every intervening
dielectric, and half the thickness of every internal copper foil encountered,
including the destination when it is internal. Between the two outer layers it
includes both outer foils, all intervening dielectrics, and half of every
intermediate internal foil. The opposite outer layer is therefore at the
opposite outer face, not its near side. Mask, paste, and silkscreen do not
contribute. A genuinely unavailable stackup context can still evaluate the
operation on its own outer layer when its effective depth is positive; it
cannot infer the affected inner layers.

For physical-hole clearance, the physical board layers are all copper layers
plus F/B.SilkS, F/B.Mask, F/B.Paste, and F/B.Adhes. A hole reaching F.Cu or
B.Cu is also present on the corresponding side's technical layers and on that
side's courtyard interaction. Courtyard-hole DRC compares a hole only with the
effective courtyard body of another footprint on that side; it never compares a
pad against its own footprint courtyard. For physical-hole clearance, that body
is the complete generated courtyard region on the applicable side: all closed
contours contribute, nested contours form holes, and it is not reduced to the
first valid contour. Edge.Cuts, drawing, fabrication, user, and margin layers
are not physical board layers. The test compares the hole against the
other item's effective physical shape; it is not a separate hole-to-hole test.
Mechanical hole-to-hole clearance remains the test for two drill shapes. On
technical physical layers, the other shape is a graphic, barcode, text, text
box, dimension, table, or table cell actually placed on that layer. Pad
mask/paste apertures and zones do not become physical material for this
comparison. The table and table-cell effective bodies used here are the same
ones used by physical clearance: the table's full rectangle plus its enabled
grid strokes, and each cell's own effective text (plus noncanonical cell
stroke material when present). They are separate physical-hole participants.

`hole_aspect_ratio` applies to plated through-hole pads and vias. It uses the
minor dimension of a slot. Via depth starts at the outer face of its starting
copper foil, includes intervening enabled copper and dielectric thicknesses,
and ends at the near face of its destination foil; a through via additionally
includes the far foil. A through-hole pad uses the whole copper-and-dielectric
stack. Mask, paste, and silkscreen do not contribute. When no stackup is
stored, KiCad constructs its default from the enabled copper-layer count and
the board `general.thickness` value (1.6 mm when that setting is absent).
Every copper foil is 0.035 mm, each enabled mask layer is 0.01 mm, and the
remaining thickness is divided equally between the intervening dielectrics.
From the front, the first dielectric is `core`, then `prepreg`, alternating at
each subsequent dielectric. It is a maximum-only check and is evaluated
without a layer.

Microvia-stack checks derive stacks from microvias whose holes touch or overlap
at a shared landing layer; no `via_stack` generator is required. The lower
endpoint of one hop must be the upper endpoint of the next. A singleton is not
a stack. At a fork, KiCad chooses the first eligible continuation encountered
by its landing-layer spatial traversal. Here an **eligible microvia** is every
board microvia whose endpoints are two different existing copper layers;
membership of a generated stack is irrelevant. The bucket size is the greatest
primary drill diameter of all eligible microvias (at least one internal unit),
and its grid is anchored at board coordinate `(0, 0)` using floor division. On the
landing layer it visits the containing and eight neighbouring buckets in
increasing X offset and then increasing Y offset; candidates inside a bucket
retain board track-list order. It is neither UUID order nor a longest-path
rule. A clean-room reader preserving board track order can reproduce that
choice; an implementation without that order must state its deterministic
fallback as non-native. The starting member is the physically uppermost hop in
the board stackup, not merely the first name in a via's `(layers ...)` list.
The maximum-depth rule is evaluated on the top microvia of the derived column
and reports that item at its position. Each member of a derived stack is
separately checked for filling, using its explicit drill filling flag or the
board default when absent. A generated `via_stack` is separately validated:
its microvia hops must tile its declared copper-layer span with adjacent,
non-duplicated hops. `microvia_crosses_core` reports a microvia that crosses a
stackup dielectric classified as a core, including one from the effective
default stackup.

`microvia_stack_not_filled` and `microvia_crosses_core` each name the offending
microvia alone and use its position. `malformed_microvia_stack_span` names the
generated `via_stack` record alone and uses its stored origin. It reports an
invalid declared endpoint layer or a collection of microvia members that does
not tile the declared span; non-microvia members do not count as hops. A
generated stack containing no microvia members produces no span diagnostic. A
declared span whose start and end layer are the same is invalid.

Padstack diagnostics are structural, not custom-rule constraints. The complete
current classification is:

- `padstack_invalid`: a non-positive land dimension; a pad with a *positive*
  primary drill whose width or height is no larger than 0.000004 mm and is
  therefore too small to construct; an SMD/connector pad with a drill; a negative
  round-rectangle or chamfer setting; a chamfer ratio greater than 50 percent;
  a trapezoid delta larger than its land; or custom primitives that do not
  resolve to one polygon.
- `through_hole_pad_without_hole`: a PTH or NPTH pad has no positive primary
  drill width, or an oblong drill has no positive second dimension.
- `padstack`: no outer copper for a drilled plated pad; a plated-hole drill
  leaving no copper; a non-plated drill centre outside its land; any negative
  pad-local clearance (which has no effect); a negative pad-local mask margin
  whose magnitude exceeds either pad dimension, or a custom primitive's
  bounding-box dimension; a pad-local paste margin/ratio combination yielding
  a non-positive paste dimension; a round-rectangle radius greater than 50
  percent; an SMD
  pad on both outer sides, on the wrong mask/paste side, or only on inner
  layers; a connector pad with paste; or a fiducial, test-point, heatsink,
  castellated, BGA, mechanical, or press-fit property incompatible with the
  pad's plating/attribute. Fiducials, test points, and heatsinks reject NPTH;
  castellated and mechanical pads require PTH; BGAs require SMD; and press-fit
  pads require PTH with a round drilled hole. These structural local-margin
  tests do not inherit a footprint override or the project's solder-mask/paste
  settings. For each checked padstack record, the paste test uses its effective
  width or height plus the pad-local absolute margin plus that dimension times
  the pad-local ratio, rounded to the internal grid; it is not doubled and is
  not conditional on a paste layer. A custom pad is tested using its bounding
  dimensions. A trapezoid rejects only a delta whose absolute X component is
  greater than its height or whose absolute Y component is greater than its
  width; equality passes. A mask wildcard expands to both sides, so it can put
  an SMD pad on the wrong side.

For this board-level check, the primary drill is compared with each checked
padstack land. A PTH finding requires subtraction of that drill to leave no
copper; complete drill containment is not a separate board-level structural
finding. An NPTH finding instead tests whether the drill centre lies in the
nominal copper land. A pad with no copper layer has no NPTH centre-in-land
test: mask/paste-only land does not substitute for copper, and no stored shape
is tested independently of its layers. These are geometric tests on the stored
land records, not on connectivity-pruned flashed copper.

These markers name the affected pad at its position. Multiple structural
conditions may produce multiple diagnostics; they are not collapsed into one
generic padstack result. A `(drill 0)` PTH or NPTH pad produces
`through_hole_pad_without_hole`; it does not also produce the positive-drill
construction-size `padstack_invalid` finding. An oval drill whose primary
width is positive but whose required second dimension is zero, such as
`(drill oval 1 0)`, produces both findings: it is a positive drill too small
to construct and an oblong through-hole drill with no positive second
dimension.

The electrical `hole_clearance` and `hole_to_hole` comparisons relax a
positive required distance by the application DRC epsilon. The physical-hole
comparison does not make that electrical-epsilon adjustment. Drill diameters,
annular widths, and aspect ratios compare their stored/calculated values
directly; aspect ratio has no separate serialized tolerance.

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
boundary-only touch. The same zero-clearance contact joins same-net copper in
the connectivity graph; it must not be confused with a clearance allowance.

There is no cross-provider rule that coalesces every collision between one
item pair into a single result. In particular, fills are tested through their
stored collision geometry and may yield more than one report. Result limits,
collector traversal, and geometry decomposition are therefore part of the
unstable-marker limitation described below.

#### Routed-item clearance throttling

The normal copper-clearance pass deliberately does **not** report every
too-close pair involving routed tracks, routed arcs, or vias. It processes
each such item as a driving item on each applicable copper layer. With
**Report all track errors** off (the normal setting), the first
electrical-clearance or shorting collision returned by that driving item's
spatial search ends its search on that layer. It does not continue to find the
closest collision or every collision. This throttle belongs to the executable,
not to the board file's `version` date.

The ownership of a routed-item pair has changed during KiCad 10 development:

- In the released 10.0 implementation, the worker which first reaches a pair
  claims it in a shared table keyed by the two in-memory item addresses and
  the layer. The item vector is processed in parallel, so this is neither UUID
  order nor board-file order and is not a stable observable traversal order.
  The successful worker's item is the driver; it then stops after its first
  clearance or short. The other member may be the driver for other pairs.
  Thus one item can occur in many one-layer markers, including against partners
  whose UUIDs are all greater, without having driven any of those searches.
  The claim filter runs immediately before that candidate's exact shape test,
  but a reported finding returns `false` from the visitor directly to the
  R-tree traversal. The traversal then stops: it does not prefetch, filter, or
  claim any later candidate. Thus an otherwise eligible missing pair can be
  lost to this throttle only when **both** of its workers have already stopped
  before reaching it; a stopped worker cannot reserve it for the other one.
  Separately, once that exact item pair has reported on any layer, the 10.0
  pair table suppresses it on later layers as well. That cross-layer pair
  suppression is independent of either worker stopping on the later layer.
- From the 2026-03-24 implementation change until 2026-07-31, the lower
  in-memory pointer drove every routed pair. This made ownership deterministic
  only for one loaded board instance, not portable across runs.
- Current KiCad uses the lower UUID. UUID comparison is lexicographic over the
  stored 16 UUID bytes; canonical lowercase hexadecimal UUID strings have the
  same order. File order, item kind, net, and position do not participate.

Here “routed item” means a straight track, routed arc, or via. They share the
same traversal: a via can drive a comparison with tracks and routed arcs, and
a track or arc can drive one with vias. A marker does not record the driver;
its two items are normalized to UUID order before the marker is stored. For one
layer and one actual routed driving item, the normal pass emits at most one
electrical-clearance or shorting result while full track reporting is off.
There is one spatial query per such item/layer; rules, track pieces, and query
batches do not restart it.

In the released 10.0 implementation this includes a via marked `(free yes)`.
The pass walks the board's routed-item collection, dispatches every
`PCB_VIA_T` entry, and queries every copper layer in that via's effective layer
set.  The copper spatial cache likewise admits vias without testing their
`free` state.  There is no free-via exception for outer or inner layers, or
for track and routed-arc candidates.  The only free-item special case in this
pass concerns a *free pad* used as a collision candidate; it is not a rule for
vias.

Accordingly, after a via reaches an other-net track or routed arc on an
applicable layer, the normal exact clearance/short test runs.  Before that
test, the shared 10.0 pair table can skip a pair already visited on that layer
or one which already produced an error on another layer, and same-net copper
is skipped.  Apart from cancellation and the ordinary first-error throttle,
there is no type-specific path that silently ends a via's search before a
track or routed arc is tested.  A report that omits such a pair therefore
cannot be explained by `(free yes)` or by an exclusion of vias from the
routed-item traversal.

Pads have their own pass, but it deliberately disables its electrical
clearance and shorting tests whenever the other candidate is a track, routed
arc, or via.  Thus a routed-item/pad electrical pair is found only from the
routed-item pass; a pad does not provide a second route-driven result or a
second throttling point.  The pad pass may still perform the distinct
hole-clearance tests where a drilled item is involved.

Consequently, a short segment can have no `clearance` marker even though it is
too close to another net: the item which owns each eligible pair may already
have stopped on a different offending neighbour. Conversely, a long segment
can occur in many results when it is the first returned offending neighbour of
several distinct driving items. Candidate order is spatial-index traversal
order, not distance, coordinate, net-name, board-file, or UUID order. Parallel
processing also makes the order in which the retained markers are inserted
non-portable. These facts explain why the surviving actual clearance need not
be the smallest one in a local cluster.

Enabling **Report all track errors** continues that routed-item spatial search
after electrical-clearance and shorting findings. Subject to ordinary
eligibility, pair de-duplication, exclusions, and the result cap, this emits
each such routed-item candidate instead of one first candidate per driving
item/layer. The option's name is historical: it affects vias in this pass as
well as tracks and routed arcs. It does not select a “worst” result, increase
the result cap, or change pad-, graphic-, or zone-driven copper comparisons.

This is not a universal DRC policy. A `hole_clearance` finding in the same
routed-item walk stops that candidate search even when full track reporting is
enabled. Edge clearance has its own rule: full track reporting continues past
additional Edge.Cuts collisions for tracks and routed arcs, but not for vias
or other item kinds. Courtyard checking does not use this option. Each DRC
error identifier also has a per-run cap: `clearance` and
`unconnected_items` retain at most 499 results, while ordinary enabled error
identifiers retain at most 199. The cap is applied to emitted results and does
not make the surviving set a smallest-clearance selection.

There is no additional one-per-net, one-per-net-pair, or one-per-item-pair
clearance quota. Apart from eligibility, same-net and net-tie waivers, the
routed-pair ownership rule for the executable, the per-driving-item stop rule,
exclusions, and the per-error-identifier cap, each qualifying candidate is
available to its provider.

One separate provider can also create a `clearance` marker for a pair of routed
items: the physical-clearance provider runs when some positive
`physical_clearance` constraint exists. It uses that constraint, not ordinary
`clearance`, and is not governed by **Report all track errors**. It checks each
physical pair once and can therefore report several routed-item pairs that the
normal routed pass would throttle. Its marker names the selected
`physical_clearance` rule. An ordinary `clearance`-only rule, such as a trace
width-rule companion clearance, cannot be the source of such a marker.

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

Hole clearance compares a layer-effective drill against unassociated copper;
same-net routed-item, defined-net-zone, and pad-pair waivers are stated in
“Holes, lands, and stacks” above. A drill is not compared with its own land.
Round drills are discs; oval drills are true round-ended slots. Drill offset
does not move the hole. A backdrill, tertiary operation, or post-machining
operation enlarges that drill on affected layers.
Hole-to-hole compares physical drill shapes regardless of net or plating.
Centres closer than the DRC epsilon classify as `holes_co_located` before the
ordinary near-hole comparison, subject to that diagnostic being collected.

### Native connectivity, dangling copper, islands, and thermal spokes

Connectivity keeps separate physical-adjacency and declared-net relations.
Tracks, routed arcs, flashed vias, flashed pad lands, final zone-fill copper,
and **board-level** copper graphic shapes make a direct physical adjacency when
their effective copper makes zero-clearance geometric contact. An edge-only or
point-only contact is sufficient. The native graph does not add footprint
drawing graphics, copper text, text boxes, tables, dimensions, or barcodes as
connectivity items. A thermal spoke joins only when its final copper reaches
the final fill. A land removed from a pad or via on a layer does not connect on
that layer.

The declared-net clusters used by the ratsnest are net-aware: a direct contact
does not join two different named nets into one ratsnest component. The raw
direct-adjacency list is broader. An ordinary routed track, routed arc,
board-level graphic, or non-free via is allowed to be net-mutable while the
graph is built, so a physical contact with it is retained even where the other
item has another named net. Pads and zone layers are not net-mutable. This
distinction is deliberate native connectivity state, not an excuse from the
separate short or clearance DRC checks.

`unconnected_items` reports unresolved edges of the declared-net connectivity
(ratsnest) graph. Every connected component of a defined net which has one or
more connectivity anchors participates: it need not contain a pad. Pads, vias,
tracks, routed arcs, board-level copper graphics, and filled-zone outlines
contribute their normal anchors. A component with no pad can therefore bridge
other components and can itself receive an unconnected edge. Netless components
do not participate. The dangling-track, dangling-via, and isolated-copper
checks still independently diagnose their narrower conditions.

For a native graph edge, the result names the source anchor's parent first and
the target anchor's parent second, uses the source-anchor position, and has no
persisted layer. The graph selects a minimum-length tree after already-made
connections are treated as zero-length links. The DRC collector visits net
codes in ascending numeric order and, within a net, stable-sorts the retained
ratsnest edges by source X, source Y, integer edge weight, then visibility.
That sort does **not** orient an edge: its source/target direction is inherited
from Delaunay/MST construction and any zone-end optimisation. Equal sort keys
retain that construction order. Its detailed anchor choice, source/target
direction, and equal-length tie breaking are therefore internal behaviour, not
a board-file contract.

An item's normal anchors are its native connectivity anchors, not an assumed
set of outline starts. A track or routed arc has start then end. A via has its
position. A pad contributes one anchor for every distinct declared copper-land
centre of its padstack layers; a pad with no declared copper land contributes
none. Conditional unused-layer removal, a backdrill, or a drill covering the
nominal land does not remove that ratsnest anchor. A filled-zone outline
contributes its first outer-contour vertex to ratsnest construction; holes do
not add ratsnest anchors. This includes a teardrop area: it is inserted as a
normal filled zone layer, remains a physical-connectivity member, and gives its
first filled-outline vertex to the ratsnest. Its other outline vertices can be
used by the zone's physical-contact machinery, but are not additional ratsnest
nodes.

For this purpose a graphic is filled only by a solid fill; `hatch`,
`reverse_hatch`, and `cross_hatch` remain outline graphics. A solid-filled
closed graphic contributes its centre: the stored centre for a circle, arc,
ellipse, or elliptical arc, and the bounding-box centre for a rectangle or
polygon. A line or Bezier always uses its endpoints. An outline graphic
contributes the following points in its native shape order. A circle uses
`(0,+r)`, `(+r,0)`, `(0,-r)`, then `(-r,0)` from its
centre in board coordinates. An ellipse uses its positive major extreme,
negative major extreme, positive minor extreme, then negative minor extreme.
An arc uses start, end, then midpoint; a line or Bezier uses its endpoints; a
polygon uses its vertices; a rectangle uses its corners; and an elliptical arc
uses start, end, then midpoint. This anchor set also governs whether eligible
same-net board graphics, zones, pads, tracks, arcs, and vias participate in the
connectivity graph used by `unconnected_items`, `track_dangling`,
`via_dangling`, and zone-island analysis. It does **not** limit how two
participating items join: that remains any zero-clearance contact of their
effective copper, including an overlap or crossing at which neither item has an
anchor. Anchors select ratsnest endpoints and exclude an item with none, such
as a pad with no declared copper land. A netless board graphic can join other
netless non-zone copper in that graph, but a zero-net graphic does not make a zero-net
zone fill connected for zone-island analysis.

When native graph state is unavailable, a clean-room implementation must report
a deterministic substitute rather than omit the check. Build the defined-net
connectivity components from file geometry, retaining only same-net links for
that component calculation, retain their eligible anchors, and choose a
minimum-total-length tree between components. For that fallback, sort
equal-length candidate links by the pair of endpoint keys `(item UUID, x, y,
anchor ordinal)`, after putting the lower key first; use the same lower key as
the marker source. Emit selected links in that order. This normally produces
one fewer link than the number of components, but is a clean-room result only:
it must be identified as non-native for exclusion compatibility and must not be
claimed to reproduce KiCad's marker items, direction, or ties.

All file coordinates are already integer nanometres. The fallback compares
candidate lengths by their exact squared nanometre distance; no second rounding
step occurs. Its anchor ordinal is the zero-based position in the preceding
anchor enumeration, after distinct pad centres are ordered by `(x, y)`.

Footprint jumpers add explicit internal graph links. A
`jumper_pad_groups` entry joins every pad of that footprint whose pad number is
named by the group; `duplicate_pad_numbers_are_jumpers` joins every same-number
pad group of that footprint. These are logical jumper links, not an inference
from pad geometry, and are made even when the listed pads have different stored
nets. Repeated pad numbers without that attribute do not themselves join pads.

`track_dangling` tests a routed track or routed arc's two ends. An end is joined
when its end-cap region contacts a connected track, arc, via, pad, eligible
board-level copper graphic, or final fill; the cap region is a disc centred at
the endpoint with radius half the tested track's width. A zero-width track uses
its endpoint itself. A crossing along the middle of a track does not repair
either free end. The test considers only items present in the native
connectivity entry's direct connected-item list; it does not independently
search every same-net copper shape that happens to overlap the cap. It does
not filter that direct list by net: a retained direct contact with another net
also credits the end, even though the short is separately reported and the two
nets remain separate ratsnest components.

There is a deliberate short-route exception. When the **same** connected item
hits both endpoint discs, it does not normally certify both ends. A final fill
does certify both. A direct connected pad or via which hits **both endpoint
discs** also terminates the DRC test as non-dangling. This is an endpoint-disc
test, not a containment test of the route's complete stroked shape: the rounded
end of a track may extend beyond the pad or via land. It applies identically to
a straight routed track and a routed arc. Otherwise KiCad credits the ordinary
other item to just one end: for a track or routed arc, the endpoint nearer
either endpoint of the other route; for another item kind, the endpoint nearer
the other item's stored position. An exact tie credits the tested route's end.
A wholly covered short
track can therefore be `track_dangling` even though both of its endpoint discs
overlap the same wider or collinear same-net route. This is not an anchor-only
rule: the disc contact is still the test; the single item is merely prevented
from supplying both required connections.

The native check emits at most one result for a track or arc. It records which
end has no credited connected item and places the marker there; if both have no
credit it marks the stored start. Consequently a result at the endpoint that
visibly meets another route means that the native pass credited the other end
(or found neither), not that a cap contact at an interior point is generally
ignored. The precise outcome may also depend on the live connectivity item's
set and traversal order, rather than only on the two visible tracks.

`via_dangling` concerns a via joined on zero or one layer. It counts the layers
of all retained **direct** connectivity neighbours, without a same-net filter.
Thus a direct short to other-net copper on a second layer prevents a dangling
via result; a same-net track which is shorted elsewhere does not, because that
foreign contact is not transitive in the via's direct-neighbour list. A free
netless via is exempt; a free via with a defined net is dangling. It is
evaluated for every via by the connectivity pass; an applicable `via_dangling`
constraint controls its severity or can set it to ignore, rather than enabling
the pass. The marker names the via at its position. An eligible same-net copper
graphic is a normal connectivity participant for this purpose, as it is for
zone-island analysis.

`isolated_copper` is derived from the rebuilt zone-connectivity map, not from
a stored `island` flag. It is reported per zone layer for final filled outlines
which that map identifies as isolated. A wholly unconnected ordinary pour is
therefore reportable; it is not silently excused because it was intentionally
left unconnected during filling. An ordinary netless zone is eligible by the
same test; only the connectivity result decides whether one of its outlines is
isolated. Rule areas, copper-thieving zones, and teardrop areas do not produce
this result. The result names the zone alone and uses the first vertex of the
identified current final-fill outline as its marker location on that layer; a
marker does not persist a separate fill-part identity. A reader must use the
decoded current fill geometry, not assume that a particular serialized `pts`
record or its source ordering survives a refill.

### Copper slivers

`copper_sliver` is a geometry-quality scan of the **merged copper geometry of
one board layer**, not a zone rule, a net rule, or an individual-zone check.
For each enabled copper layer, KiCad polygonizes the ordinary board and
footprint copper items on that layer—including tracks, routed arcs, vias,
pads, board and footprint graphic copper, and other polygonizable copper
artwork—and appends every non-rule-area zone's stored fill. It then simplifies
the combined polygon set. Nets are deliberately ignored: touching or
overlapping copper of different nets is one input shape for this scan. Rule
areas are absent, but copper-thieving and teardrop zones are ordinary non-rule
areas here and contribute their stored fills when present. An unfilled or empty
zone contributes nothing; the scan still includes the other copper on its
layer.

The scan examines every sufficiently complex simplified outer contour for an
acute local feature. It skips contours with five or fewer vertices and skips
near-zero adjacent pieces. At a remaining vertex, its two usable adjacent arms
must point into the locally filled side, form an acute angle, and satisfy the
native cosine test

`abs((opposite² − arm1² − arm2²) / (|arm1| × |arm2|)) > 2 × cos(angle_tolerance)`.

The opposite chord must also be longer than the width tolerance. Thus this is
not a general minimum-neck-width, area, or spike-length measurement; it is a
specific test for a sufficiently long, very acute polygon vertex after union
and simplification. The active application-level defaults are a width tolerance
of 0.08 mm, an angle tolerance of 20°, and a minimum adjacent-piece scale of
0.0008 mm. These are advanced application settings, not board-file fields or
custom constraints; their configurable ranges are respectively 0.01–0.25 mm,
1–90°, and 0.000001–10 mm.

Zone fills arrive as their stored polygonal geometry. Other input shapes are
converted to polygons with KiCad's low-definition arc approximation, whose
maximum radial error is 0.02 mm, then the entire layer is simplified. Therefore
curve flattening, polygonization, and union can create, remove, or move a
candidate. An accurate curve representation is permissible for a clean-room
implementation only when it produces the same post-simplification decision;
the native result itself is polygon-based.

Each qualifying vertex creates one `DRCET_COPPER_SLIVER` result, subject to the
ordinary 199-result cap. It has no implicated board items and no selected
custom rule. Its live marker is at that polygon vertex and carries the scanned
copper layer, which is also persisted in its exclusion marker; the text report
uses that layer as its detail, for example `Copper sliver (In2.Cu)`. A report's
`Local override` rule label means that this provider attached no design rule;
it is not evidence of a matching custom constraint. Severity comes solely from
`rule_severities.copper_sliver` (default `warning`).

The provider runs independently of the zone refill, clearance, and other DRC
providers. It immediately does no work when `copper_sliver` is ignored or its
result cap is exhausted. Otherwise it runs even if zones are unfilled, using
whatever cached zone fill exists together with the other current copper.

`starved_thermal` evaluates pads, not vias. On each applicable zone layer, the
pad must have a positive net matching the zone, flash copper on that layer, and
resolve to a thermal zone connection. Candidate pads are first limited to the
zone's bounding region; a candidate with neither a final-fill intersection nor
a qualifying single-connection island produces no result. The check counts the
final intersections of the zone-fill boundary with the pad outline offset by
half the resolved thermal gap, after filling and width pruning. Each distinct
entry/exit pair is one spoke. A fill stub which never reaches that offset
outline is not a spoke. A qualifying single-connection island is a final-fill
outline which the connectivity map finds joined to exactly one other item; its
spokes are provisionally ignored so that the check can identify a pad connected
only to an otherwise isolated island. If those are the only spokes, they are
used for the final count and the marker remains at the pad position. If ordinary
and ignored-island spokes both exist and the count still fails, the native
marker may instead use the representative ignored-spoke position. The
single-connection count is the count of distinct graph items touching that
filled outline on its layer, including eligible graphics and other fill parts.

The check also considers a routed track or arc already connected to the pad:
one of its endpoints must be strictly inside the offset pad outline and its
other endpoint must collide with final zone fill. For a connected copper
graphic, one of its normal connection points must be strictly inside that
outline and another must collide with final fill. Collision with final fill
includes a boundary contact. Each qualifying track, arc, or graphic contributes
at most one manual spoke. It does not count arbitrary nearby copper, netless
graphics, or generic overlapping stretches; a closed graphic is considered
through its defined connection points rather than being rejected merely because
it has no open ends.

A solidly connected pad has no thermal gap and is not starved. A custom-pad
thermal template's required count is the number of its effective segment
template primitives on that layer, including a primitive which ultimately fails
to form a landing spoke. Otherwise the selected `min_resolved_spokes` rule
supplies the count, falling back to `rules.min_resolved_spokes` (built-in value
2). The selected constraint also supplies the severity. A result names zone
then pad and normally marks the pad position on the affected layer; the native
isolated-island fallback may use the representative ignored-spoke position
instead.

## Outline, edge, courtyard, silk, and mask

The board region is closed Edge.Cuts graphical-shape loops. Nested loops
alternate material/cutout by parity. Open, self-crossing, overlapping, or
non-polygonizable loops report invalid_outline; do not clip against a partial
outline. Edge.Cuts text, zones, images, and every other non-graphic item are
not outline geometry. A board with no usable Edge.Cuts geometry reports
`invalid_outline`; it is not treated as a valid unbounded board.

For this no-outline diagnostic, the validator names the board internally. A
board has no file-persisted UUID, so the exclusion marker has no `items` entry;
its live marker is at the board bounding-box centre (the origin for an empty
board) on `Edge.Cuts`. The display layer is not persisted for
`invalid_outline`.

`invalid_outline` is emitted for the independent diagnostics returned while
validating and chaining the outline, so a malformed board can have several
results. A diagnostic may name two source graphics, one source graphic, or the
board when no source item can be identified. The native marker uses the
validator's supplied position, except that a two-shape overlap with positive
width and height is marked at the centre of the bounding-box overlap and a
non-overlapping pair at the midpoint of its nearest points. A boundary-only
touch has no positive-area box overlap and therefore uses the latter case. A
single shape retains the validator's supplied position. It preserves the
validator's item order; it does not UUID-sort the pair. Outline collection,
open-run endpoint selection, and geometric ties remain unstable for exclusion
compatibility. Thus two joined shapes at the loose ends of otherwise open runs
can be marked at their join: the marker represents their nearest-point pair,
not the loose endpoints. Where several pairs are equally nearest, KiCad does
not specify a lexicographically least pair.

The endpoint-chaining tolerance is an application-only board setting. KiCad
initializes it to 0.01 mm, and neither the board nor project file persists a
member that changes it. A file-only implementation must therefore use 0.01 mm
unless its own API deliberately exposes an equivalent non-file setting. It
joins sufficiently close candidate endpoints; it is not a universal “contours
within N nm are invalid” rule.
Touching, duplicate, zero-area, or otherwise non-polygonizable contours are
invalid only when the outline builder rejects their assembled geometry. Do not
invent a separate 5 nm touch test or silently turn rejected material into an
overlapping pair of valid regions.

`text_on_edge_cuts` is independent of outline construction. It reports each
board or footprint field, text, text box, table/table cell, barcode, or
dimension whose assigned layer is `Edge.Cuts`, at that item's position. It
does not depend on visibility. Reference images are deliberately excluded.
The result has that one item and the `Edge.Cuts` marker layer. A table and
each of its cells are individual items for this purpose, not one aggregated
table result.

`edge_clearance` tests the effective copper geometry of every geometry item
that is on a copper layer: tracks, routed arcs, vias, ordinary pads, cached
zone fill, copper shapes, barcodes, fields/text, text boxes, tables/table
cells, and dimensions. In a file, `fp_text reference` and `fp_text value` are
fields; a hidden `fp_text user` is likewise normalized to a hidden field.
Those invisible footprint fields are skipped. A visible `fp_text user` is
ordinary text and is tested. Board text has no corresponding file-level `hide`
member. It skips rule areas, connector pads, and castellated pads. It does
**not** make a separate hole test: a plated or
non-plated drill, slot, backdrill, or post-machining opening is represented
only insofar as it is already part of the item's tested effective body. The
separate `hole_clearance`, `physical_hole_clearance`, and `hole_to_hole`
checks govern drill geometry.

The obstacle tree contains board and footprint graphical shapes on both
`Edge.Cuts` and `Margin`. `Edge.Cuts` uses centre geometry with its displayed
stroke width forced to zero. `Margin` retains its effective graphical stroke.
Neither layer's text, text box, zone, or image is an edge obstacle. An
unfilled **or hatched** rectangle or polygon is split into its boundary edges.
A solid-filled rectangle or polygon is tested as an area. Other graphic kinds
use their general effective-shape conversion: an open arc remains a stroked
curve, while a closed hatched circle or ellipse can be represented as its
contained effective region rather than as individual displayed hatch marks.
Thus "filled" is not a uniform DRC expansion of every visual fill style. This
obstacle definition is intentionally broader than the Edge.Cuts-only board
region used by filling.

The constraint is evaluated with no physical layer argument. Thus a
layer-restricted rule is eligible whenever its selector names at least one
enabled board layer, as for an otherwise layerless hole check. The collision
threshold is `max(0, required - drc_epsilon)`. Consequently a zero requirement
still reports a physical contact or crossing, including a fill boundary exactly
on an obstacle. It permits approaching the edge without contact, not touching
or crossing it. Once the threshold has clamped to zero, a non-contact gap less
than the DRC epsilon is not itself a violation. A negative resolved requirement
suppresses this report. The legacy project value -0.01 mm uses one board-wide
clearance equal to half the
greatest graphical Edge.Cuts stroke width; see [Project File
Format](Project%20File%20Format.md#board-settings).

Refilling clips a zone to the board's Edge.Cuts region, not to `Margin`.
Because the DRC obstacle set also includes `Margin`, a freshly refilled zone
can therefore report `copper_edge_clearance` against a Margin graphic. This is
native behavior; DRC does not silently exempt cached fill from Margin.

For a pad or via with several distinct padstack records, the checker may visit
several effective shapes, but duplicate `(item, obstacle, position)` findings
are suppressed. A work unit is one such prepared effective shape: one per
distinct padstack record for a pad or via, one per zone layer, and one
otherwise layer-agnostic unit for an ordinary track, graphic, text-like item,
or barcode. If connectivity removal means a through-hole pad or via does not
flash copper on that record's layer, its effective shape is its drill rather
than no shape. Consequently a `start_end_only` via's unflashed inner record
can still produce an edge-clearance result; land removal does not discard the
work unit. For most item kinds the native checker stops after the first
obstacle collision in that work unit; tracks and routed arcs may continue only
when the application enables reporting all track errors. It neither searches
for the nearest violating obstacle nor uses board-file order to break ties.
The native count is consequently not simply one result per copper layer or per
nearby edge.

Tables use these same effective bodies in the edge checker: one work unit for
the table's full body and one for each cell's body. This applies equally to
`edge_clearance`, `copper_outside_board`, and physical-hole clearance; it is
not limited to pairwise physical clearance.

A live result carries the selected work unit's shape layer and the collision
operation's actual separation, but its persisted marker has no layer. If
parallel work units find the same item, obstacle, and position with different
separations, the first emission wins; that selection is not portable. A result
stores the obstacle UUID first and the tested item UUID second, in that role
order, not UUID-sorted order. The selected obstacle and collision point are
spatial-index and geometry-operation results, so marker reproduction is
unstable. A deterministic clean-room implementation that cannot retain native
working-set order should choose the smallest actual separation, then the
lexicographically least collision point `(x, y)`, then the least obstacle UUID;
for duplicate work-unit findings retain the smaller actual separation and its
layer. Such a marker is deterministic but not KiCad-marker-compatible.

`copper_outside_board` is a separate, item-level test. It runs only with a
valid, nonempty board region and considers non-zone copper items collected by
the edge check; zones are omitted because their cached fill is expected to
have been clipped already. An item passes as soon as **any** of its tested
effective shapes intersects the board region. It reports exactly one result
only when none does, irrespective of how many copper layers or padstack
records the item has. A table and each of its cells are independent items for
this purpose, so a table wholly outside can yield one result for the table and
one for every cell whose effective body has no board intersection. Boundary
contact is an intersection and therefore does not count as wholly outside.
Copper lying only in an even-odd cutout has no
intersection with board material and is outside; a copper shape surrounding
the whole board without touching it is likewise outside. This check does not
suppress `edge_clearance`: an item can produce both results. Its marker names
only the item and is placed at that item's stored position. A hole with no
tested copper body produces neither result. With an invalid or absent board
outline, the check emits no outside-board result and has no separate skipped
status.

“Stored position” means the board item's own position accessor, in board
coordinates; it is not a nearest point of its geometry. A circle's stored
start is its centre. A board-graphic arc, routed arc, ellipse, or elliptical
arc uses its centre; a
rounded rectangle uses its stored start corner; a curve uses its first stored
point; and a polygon uses its first vertex. A zone uses its first outline corner; a dimension uses its start;
a table uses its first cell's position; and a barcode uses its stored position.
The normal parent transform is already included for an item inside a footprint.
An empty zone or table has position `(0, 0)`.

### Physical-clearance scope

`physical_clearance` is a positive, explicit-rule test: no positive resolved
value means no result. It compares ordinary effective item bodies irrespective
of net and has **no** same-net, routed-connection, pad/land, net-tie,
equivalent-pad, or same-footprint exemption. A broad rule can therefore report
an electrically normal track-to-pad or pad-to-zone connection at zero actual
distance. This is distinct from zone filling, whose pad-connection policy may
leave a same-net pad unknocked-back.

On copper, its participants are tracks, routed arcs, vias, pads, copper
graphics, fields/text, text boxes, tables/table cells, dimensions, and
barcodes. A table and each of its cells are separate participants. The table
body is its full outer rectangular area together with its border and separator
strokes. A canonical `table_cell` body is its text alone: cell frames have no
canonical table-cell member, while the table's `border` and `separators` supply
the grid. A reader may encounter a noncanonical cell carrying text-box-style
`stroke` material; its nonnegative stroke width contributes a frame to KiCad's
effective geometry, but KiCad's current writer does not serialize that cell
frame. A cell is not compared with its parent table, but cells of the same
table can be compared with one another. The custom-rule item type for a cell
is `Table Cell`. The check separately compares these items against cached
fills of every non-rule-area zone, including teardrop and thieving zones. It
does not perform a zone-to-zone physical-clearance comparison.

The ordinary physical layer set is the copper layers plus F/B.SilkS, F/B.Mask,
F/B.Paste, and F/B.Adhes—there are no unspecified additional physical layers.
Courtyard comparison is a special footprint case, rather than a member of that
ordinary set. On the ordinary technical layers, the body is the actual
effective graphic or text-like body present there; pad mask/paste apertures
and zones are not physical material for this ordinary body test. As for edge
clearance, hidden footprint reference/value/user text is represented as an
invisible field and is skipped; visible `fp_text user` is ordinary text and is
tested.

The check also makes two within-item passes. For one stored zone fill layer it
compares each outer filled outline against later outer filled outlines, then
tests portions of each hole boundary for a narrow internal gap. For the latter
pass, KiCad works on the boundary's segments. From a segment it skips contiguous
segments in either direction while their direction differs by less than
`180° − sliver_angle_tolerance`; the application default for that advanced
setting is 20°. It compares the remaining segment candidates. This is not an
arc-length ratio, an “only the hole lies between” test, or a one-result-per-hole
algorithm; flattening and traversal order can affect the candidate set. Nearby
collision candidates are coalesced in traversal order when their collision
midpoints are strictly less than **twice the unadjusted required clearance**
apart, retaining the smaller actual separation. Thus a long copper finger into
a hole can make findings at both ends. Distinct narrow places can likewise
produce more than one result. It does not generally compare an outer outline
with itself, so a narrow neck of copper is not the same condition as a narrow
gap. The applicable rule is evaluated with the zone as `A` and no second item;
`B` is unavailable. Each finding is the ordinary persisted `clearance` result,
names that one zone, and uses the detected geometry point. These internal
comparisons use `required − drc_epsilon`, plus the tested item's line width
where it has one. A stored zone-fill outline has zero line width, so its
hole-boundary comparison uses exactly `required − drc_epsilon`, unlike the
pairwise physical comparison. The pass uses the cached filled-polygon vertices
as supplied and simplifies that polygonal material; it does not re-flatten
arcs at `rules.max_error`. A clean-room representation with exact curves must
first make the same cached polygonal fill that it would persist.

Drills and slots are not part of `physical_clearance`'s ordinary body shape.
`physical_hole_clearance`, run separately, compares their layer-effective
hole geometry against the other body's effective shape. A hole reaching an
outer copper face is also represented for the corresponding courtyard
interaction, so physical-hole clearance is not limited to the ordinary
physical-layer set above. For a pairwise physical-clearance or
physical-hole-clearance test, neither comparison subtracts the board DRC
epsilon: a body or hole at exactly the positive required distance passes, and
any smaller measured distance reports. All stored coordinates and resolved
lengths are quantized to integer board units (one nanometre) before the
geometry operation. KiCad does not round a calculated curve-to-curve distance
to the nearest nanometre before comparison, and adds no separate `1e-7 mm`
floating-point grace interval. Curve approximation follows the geometry
operation's own tolerance, not a universal clearance tolerance.

Courtyard overlap uses each footprint's generated front and back courtyard
regions independently. It compares distinct footprints only; a pad hole is
never tested against the courtyard of its own footprint. A negative or ignored
constraint suppresses the comparison. The selected rule is evaluated on the
relevant front or back courtyard side with the two footprints as its operands.

Before either comparison, KiCad converts the courtyard graphics to a polygonal
cache with a maximum curve-approximation error of 0.005 mm, then deflates that
cache by 0.005 mm. Acute inset corners are chamfered. The
`courtyard_clearance` distance is tested between those *deflated* caches;
equality still passes. This is not an area test or a separate DRC comparison
tolerance. For two parallel straight raw courtyard edges, the two deflations
produce a 0.010 mm dead band: at the default zero clearance, an overlap must
be greater than 0.010 mm before it reports. With a positive clearance, the
same preprocessing reduces the raw-edge gap required for a report by 0.010 mm
in that simple case. Corners and curved outlines follow the polygonal inset,
so they must not be approximated by a universal overlap-depth formula.

PTH/NPTH courtyard checks consider pads only, not vias. A `thru_hole` pad is
PTH and an `np_thru_hole` pad is NPTH; the primary effective drill shape is
compared with each courtyard side of every *other* footprint. The same
deflated courtyard cache is used here, so a simple hole may enter the raw
courtyard by up to 0.005 mm before it reaches the tested cache. Any collision,
including a boundary contact with that cache, reports one result, preferring
the front side when both sides collide. The result names pad then
courtyard-owning footprint, is placed at the pad position, and has the selected
`F.CrtYd` or `B.CrtYd` layer.

The primary effective drill is the pad's primary round or slot drill.
Backdrills, tertiary operations, and post-machining enlargement do not replace
it for this check. A selected `courtyard_clearance` rule with severity `ignore`
suppresses that courtyard comparison altogether. This is a courtyard-specific
short circuit, not a general rule-engine guarantee for every DRC provider.

The region used by courtyard overlap is the complete generated courtyard cache
on that side, including its valid closed contours and their holes. Board-level
courtyard graphics are not any footprint's courtyard. Courtyard cache creation
chains the footprint's courtyard graphics and reports malformed construction
faults individually. A malformed-courtyard result names the footprint alone at
the reported fault location and has no persisted layer. A footprint with no
valid courtyard on either side instead produces `missing_courtyard`, unless
its `allow_missing_courtyard` attribute is set; that result names the footprint
at its position and has no persisted layer. A malformed cache is not used for
footprint-overlap checks, while an available closed contour may still be used
for the other-footprint pad-hole test. Malformed material takes precedence over
missing material: a footprint with malformed courtyard graphics receives the
malformed result, not an additional missing result, even if no closed contour
can be formed. A closed contour plus unrelated malformed graphics is likewise
malformed rather than missing.

Only graphical-shape items on a footprint courtyard layer enter this cache;
text is ignored. Chaining accepts endpoint gaps through 0.02 mm. An open run,
self-crossing loop, crossing loops, or duplicate loop is malformed; loops that
only touch are valid. These tests are applied independently to the front and
back courtyard material.

Silk is the effective drawn geometry of eligible board and footprint items on
`F.SilkS` or `B.SilkS`; hidden text is omitted. The implicit board silk rule
selects `F.SilkS` and `B.SilkS` as its *target* layers, so
`rules.min_silk_clearance` applies without a custom rule only to silk-versus-
silk comparisons. A matching custom `silk_clearance` rule replaces it. Other
target layers, including copper, mask, and Edge.Cuts, have no positive fallback
requirement and therefore need a matching custom rule to require a gap. Listing
an item as a native target does not itself create a zero-clearance test: for a
non-mask target with no matching rule, the comparison is skipped entirely. A
zero-distance collision is tested only when a selected rule actually resolves a
zero requirement. Mask targets are the exception: their aperture check has a
zero floor.
Compound graphics belonging to the same footprint are not compared against one
another, avoiding reports at the joins of a footprint outline. Other silk/text
pairs remain eligible. Tables are decomposed into their table body and atomic
cells; a cell is not compared with its owning table, while separate cells and
other eligible items remain comparable.

Native silk checking compares that geometry on each side against same-side
silk and against geometry on the corresponding mask, adhesive, paste,
courtyard, fabrication, copper, Edge.Cuts, and Margin layers. A mask target
uses the report identifier `silk_over_copper`, title **Silkscreen clipped by
solder mask**, and internal check type `DRCET_SILK_MASK_CLEARANCE`. Every other
target uses `silk_overlap` and `DRCET_SILK_CLEARANCE`. Both use the resolved
`silk_clearance` distance. The mask result's rule line names the selected
`silk_clearance` rule; it can therefore say **Local override**. Its severity is
controlled by `rule_severities.silk_over_copper`, not by a
`silk_mask_clearance` setting. Geometries are compared at the resolved distance;
the marker contains the two participating items and the geometry operation's
representative location. The rule layer is the target layer, so a copper-,
mask-, or silk-layer selector matches the layer of the other geometry. No DRC
epsilon is subtracted from a positive silk or courtyard requirement. At a zero
requirement, native collision geometry treats an actual contact as a collision;
an error detail with measured and required values is emitted only for a positive
requirement.

`silk_edge_clearance` is separate. It uses `silk_clearance` against the board
outline's Edge.Cuts geometry. It reports silk that crosses the board edge; silk
wholly outside the board is not by itself an error. Its marker names the
selected edge graphic and silk item and is placed at the edge-contact location.
Same-parent graphic suppression does not apply to this edge-specific pass: any
silk item can be compared with any Edge.Cuts graphic, including two board-level
items. A crossing may therefore produce `silk_edge_clearance` alone when the
ordinary silk target pass suppresses the same-parent graphic pair.

Consequently, a silk feature crossing Edge.Cuts can produce both the ordinary
non-mask silk-clearance result for the Edge.Cuts graphic and the separate
`silk_edge_clearance` result. In the ordinary target comparison, Edge.Cuts and
Margin use their effective drawn shape; the edge-specific check uses the board
outline. Outer-layer copper targets include pads, flashed via lands, tracks,
routed arcs, copper graphics and text, and stored final zone fills. Copper
under a mask is still a target. This is deliberate DRC geometry rather than a
fabrication assertion that every silk-over-plane feature is exposed.

The same-parent graphic suppression applies only when both collision
participants are graphical-shape items and their parent footprints are equal,
including two board graphics (whose parent is absent) and shapes on different
target layers. It is not an own-footprint exclusion: a footprint field, text,
text box, barcode, table cell, or graphic is still compared with a pad or other
non-shape item owned by that footprint. It does not suppress a graphic/text
pair, two text-like items, or other mixed item kinds. In the aggregate-mask
path used when a positive board solder-mask minimum web is active, there is no
per-opening parent comparison at all. Pads on paste or adhesive are represented by their effective
land geometry on that layer; paste aperture expansion is not part of this silk
provider's target geometry.

### Solder-mask openings, webs, and bridges

Mask checking uses polygonal mask geometry, flattened at the board's
`rules.max_error`; it is not an exact-curve calculation. The effective
minimum web is the board's resolved `solder_mask_min_width`. A legacy project
`rules.solder_mask_min_width` is migrated into that setting while the legacy
project is imported; it is not a live fallback for a board reader. The board
setup value is the effective value thereafter. A missing board member is zero,
deliberately disabling the minimum-web pass. A
`solder_mask_sliver` custom constraint does not replace or refine this width.

A mask aperture is the effective mask geometry after the item's resolved
mask-expansion or local-margin rule. For a pad with any copper layer, an
available `solder_mask_expansion` rule system is authoritative: its selected
`opt` value supplies the margin and a rule selection with no `opt` supplies no
margin. Otherwise the per-side padstack margin, then the footprint's local
margin, then board `pad_to_mask_clearance`, then zero supplies it. These are
alternatives, not additions. A pad defined only on technical layers uses its
stored mask shape without an expansion. The generated opening is the item's
effective shape offset by that margin, subject to normal polygon
approximation; a negative margin cannot reduce a non-solid stroke below zero
width. Padstack copper remains relevant even when connectivity-driven layer
removal would omit that land.

For an individual silk-to-mask comparison, this is the pad opening: its
effective mask-side land grown (or shrunk) by that resolved solder-mask
margin, with the effective hole also included where the pad's physical
post-machining geometry requires it. It is not a text bounding box or merely
the nominal rectangular pad size. When the board has a positive minimum mask
web, native silk checking instead tests against the side's combined mask
geometry after the web operation; nearby openings may therefore have merged
or changed shape before the silk comparison.

An open outer-layer via uses the board mask expansion around its outer-layer
land. Tenting determines whether that opening exists; plugging or covering
does not substitute for tenting in this check. Outer-copper tracks and graphic
shapes that explicitly name the matching mask layer also contribute their
drawn mask geometry, using a matching `solder_mask_expansion` rule where
available, otherwise their local margin and then the board margin. Text,
fields, text boxes, dimensions,
tables, barcodes, and mask-layer graphics contribute their own drawn geometry;
an unfilled outline opens only its stroke. A stored filled zone on a mask layer
also contributes its stored fill to the aggregate mask geometry. Rule areas do
not contribute. A drill by itself creates no mask opening.

The native minimum-web pass does not construct and report independent mask
remnants. It makes pairwise candidate tests instead. Two distinct effective
openings are candidates when they intersect or their separation is strictly
less than `solder_mask_min_width`; equality alone passes. Thus two openings
that touch or overlap do not leave a web, but they can still form a bridge
candidate when their associated copper has different positive nets. Pairs on
the same positive net are skipped. The test does not separately enumerate
concave remnants, mask islands, board-edge webs, or hole-to-opening webs, and
does not clip candidates to the board outline. Because it works from the
participating items, a clean-room implementation must not replace it with a
nearest-point-only test after unioning all openings: intersecting or merging
aperture geometry changes the candidate set.

`solder_mask_bridge` (`DRCET_SOLDERMASK_BRIDGE`) is the sole report kind for
these candidate failures and for a simple mask-only aperture that exposes
copper on distinct positive nets. A simple aperture collects every outer-layer
copper item or stored copper-zone fill that its effective geometry reaches;
this includes a pad reached through its own expanded opening. It then reports
each distinct unordered positive-net pair, subject to the ordinary report cap
and track-error throttling. The ordinary cap is 199
`DRCET_SOLDERMASK_BRIDGE` results for one DRC run, unless that report kind is
disabled; it is a DRC-engine limit, not board or project-file data. Candidate
bridges are retained in ascending fixed KiCad layer-ID order, so `B.Mask`
precedes `F.Mask` regardless of the board's layer-list order. The next key is
a fixed three-UUID array sorted lexicographically by UUID bytes (a two-item
candidate has a nil third UUID), followed by board-coordinate X and then Y.
Only the first 199 survive. A candidate
suppressed by `bridged_mask ignore` is discarded before that cap; a persisted
DRC exclusion is applied to the resulting report and does not alter candidate
selection. The native checker emits no additional warning for candidates
dropped by the cap. When full-track reporting is disabled, the
simple-aperture pairing retains at most one track participant for a collision
pass; entries are visited in ascending UUID order. A non-positive net does not establish a bridge
through a simple aperture. Every collected physical copper item remains a
participant: the native pass does not choose one nearest representative for a
net pair. Two mask-only apertures, or a mask-only aperture and one pad opening,
do not by themselves make a direct bridge result; the former has no exposed
copper participant, and the latter has only one. They can, however, contribute
to the simple aperture's collection when they meet the effective opening
geometry. Contact is sufficient for that collection.

Direct item-pair candidates are a separate path. They test an outer-copper
item's generated mask opening against another item on the matching outer
copper layer, using `solder_mask_to_copper_clearance`, independently of the
minimum-web width. Thus a pad, via, or explicitly mask-exposing outer-copper
track or graphic can report a bridge when its opening reaches another item's
copper even when `solder_mask_min_width` is zero. Their filter skips only a
pair with the same positive net; a direct otherwise-eligible pair that
includes a non-positive net remains a candidate. A clean-room implementation
must retain this distinction rather than treating every zero-net pair as one
same-net pair.

For pads, tracks, and graphics alike, the presence of **any**
`solder_mask_expansion` rule anywhere in the board's active rule set is
authoritative for every such item. A selected `opt` value is the margin; an
item for which no rule yields `opt` has a zero margin and does not fall through
to its local margin. Local margin lookup is used only when the board has no
mask-expansion rules at all.

The live marker layer is `F.Mask` or `B.Mask`. Its position is the midpoint of
the nearest points of the two copper participants on the corresponding outer
copper layer. The mask layer is a display location only: it is deliberately
omitted from the persisted marker and from a legacy pipe exclusion. The
synthetic violating rule is the effective board minimum-mask-width setting,
not a custom sliver rule; a bridge has no separately persisted
`solder_mask_sliver` form. An existing electrical short is not a waiver: a
pair may produce both its electrical result and this solder-mask result. A
reported bridge stores no `measured` or `required` value; the collision
distance used to select a candidate is not marker payload. For a mask-only
aperture, those two marker participants are the particular two collected
items of the emitted pair; they are not reselected as the nearest items of
their two nets.

`bridged_mask` is a presence constraint used only to suppress bridge reporting.
It is evaluated independently for the two candidate items on their tested
layers: mask/mask for two opening forms, and outer-copper/mask for an
opening-to-copper test. A severity of `ignore` on a simple mask aperture
suppresses that aperture's bridge candidates; for a direct two-item candidate,
both items must resolve to `ignore`. It does not provide a width, select a
different report severity, or alter generated mask geometry. The same candidate-local
exemptions apply whether the candidate arose from too-close openings or from
an aperture exposing copper; there is no independent web result to exempt.

Net-tie pads in the same declared tie group, and pads representing the same
logical pad, may share an aperture without a bridge result. The board
`allow_soldermask_bridges_in_footprints` option suppresses candidates whose
two items have the same parent footprint. A footprint's
`allow_soldermask_bridges` attribute also suppresses candidates evaluated
through that footprint, including a simple aperture owned by it. These are
reporting exemptions, not changes to mask geometry; a clean-room
implementation must preserve this candidate-local behavior rather than treating
the option as a symmetric two-footprint permission or as a general net or
geometry permission. In a direct candidate, the footprint attribute is tested
on the candidate item selected by the native pair traversal; an attribute on
the other footprint is not an independent symmetric waiver. A candidate that
is excluded before bridge collection has no item entry in that result. That
candidate direction follows native board-item and spatial-query traversal,
which is not defined by UUID order or by the board-file grammar; a clean-room
implementation must either reproduce its own documented traversal order or
report that the footprint-attribute outcome is non-native-order-compatible.
The
independent board
`solder_mask_to_copper_clearance` is the distance used when testing an aperture
against outer-layer copper and stored copper-zone fills; it makes nearby
different-net copper a solder-mask-bridge candidate even without direct
overlap. A copper item exactly at that distance does not collide; the native
comparison is strict.

No DRC result measures a generated solder-paste opening. Paste absolute and
relative margins remain fabrication geometry and input to padstack validity
checks, but are not an aperture-pair, web, or bridge check.

### Standalone footprint and text checks

`footprint_type_mismatch` examines a footprint's declared SMD or through-hole
attribute against the type implied by its pads. It reports only when both are
present and disagree. A plated through-hole pad takes precedence; otherwise an
SMD pad on copper implies SMD. Connector pads, NPTH pads, and ignored mechanical,
fiducial, heatsink, or castellated pads do not determine the type. BGA,
test-point, and press-fit pad properties remain ordinary pads for this
inference. A footprint declaring both SMD and through-hole has no single
declared type for this check. `footprint_scaled_with_pads` reports a footprint with one
or more pads whose placement transform has a non-unit scale. Each result names
the footprint alone, at its position on its placement layer.

`footprint` reports malformed net-tie declarations: an unknown pad number or a
duplicate pad number within a declared net-tie group. It names the footprint
alone at its position and placement layer. Each unknown or duplicate number
produces its own result; an empty group does not. It is unrelated to schematic
or library parity checks.

`mirrored_text_on_front_layer` reports visible mirrored fields, ordinary text,
text boxes, table cells, and dimensions on F.Cu, F.SilkS, F.Mask, or F.Fab.
`nonmirrored_text_on_back_layer` reports the same visible item kinds when they
are not mirrored on B.Cu, B.SilkS, B.Mask, or B.Fab. Disabled or hidden layers
and invisible text are skipped. Visibility is runtime board state; a
board-file-only reader must treat every existing enabled layer as visible except
where the board layer-table record carries its legacy `hide` suffix, which is
persisted hidden state. Each result names the text-owning item alone at its
position and layer.

`item_on_disabled_layer` checks copper layers only. It reports a graphical or
routed item placed on a disabled copper layer; an SMD or connector pad whose
principal layer is disabled; and a via whose top or bottom layer is disabled.
Through-hole pads and footprint zones are not reported by this check. It names
the item alone at its position; the disabled-layer name is diagnostic detail,
not a persisted marker layer. Text, text boxes, dimensions, tables, table
cells, and barcodes are graphical items for this purpose; board zones are also
not reported. A pad has no independently serialized principal-layer member.
Its representative principal layer is maintained from its resolved pad layer
set: when its current representative is absent, it becomes the first layer in
KiCad's canonical numeric layer-ID sequence, considering all resolved layers
including technical layers. The sequence is defined in [PCB File Format —
Footprints and pads](PCB%20File%20Format.md#footprints-and-pads); it begins
`F.Cu`, `F.Mask`, `B.Cu`, `B.Mask`, `In1.Cu`, and is not physical copper-stack
order. SMD and connector pads use that representative; another pad uses the
first enabled copper layer in its resolved layer set.
Disabled copper means one of the named
outer or inner copper layers absent from the board's enabled-layer set.

## Length, pairs, chains, and unsupported context

### Native route measurement

`length`, `skew`, and `via_count` are evaluated from a native *selected route
set*, not from a pad-to-pad path chosen by the checker and not from every
object carrying the same net.  The checker visits tracks, routed arcs, vias,
and pads on enabled copper layers.  Normal rule resolution selects one
effective constraint for an item: a later matching rule supersedes an earlier
one.  The selected item enters the set owned by that effective rule, which is
then partitioned by net.  Consequently a rule condition can select only part
of a net.  A multi-layer item is visited once, not once per layer; its current
representative layer is used for rule resolution.  A layer condition therefore
selects whether the item enters the set; it does not ask for a per-layer
partial measurement of an otherwise selected route.

A via's representative layer for this rule-resolution pass is its declared
drill start layer.  It is not the first enabled layer it spans, nor a separate
evaluation on every land layer.

For one selected net, native measurement accepts tracks, routed arcs, vias,
and pads.  It first merges contiguous route pieces and removes the part of a
track lying inside a selected pad or via land.  It then adds the remaining
track and arc centre-line length, each selected pad's explicit pad-to-die
length, and, when enabled, each selected via's vertical length.  It does not
include zones, teardrops, graphic copper, or a generator as such; generator
output counts only insofar as it is stored as ordinary tracks or routed arcs.
Disconnected branches and duplicate or otherwise redundant selected route
material are inputs to this calculation; this is not a shortest path between
two pads.

`rules.use_height_for_length_calcs` defaults to `yes`.  When it is `no`, a via
adds neither vertical distance nor a via count.  When it is `yes`, the route
calculation derives the via span from selected track/arc ends which lie in a
via land, plus a coincident connected pad where present.  It does not use an
arbitrary same-net route outside the selected set.  With no derived transition
the via is a zero-height stub for this calculation.

Its contribution is the stackup distance between those derived layers.  This
uses the stored stackup when present and KiCad's effective default stackup
otherwise; backdrill, tertiary drill, and post-machining do not shorten it.
The distance includes full outer copper foils, half of either endpoint's
internal foil, and every intervening dielectric and copper foil.  Thus it is
the distance between outer faces for outer layers and between foil middles for
internal layers, rather than dielectric thickness alone.

Pad-to-die data is not profile-generated data.  A pad's optional `die_length`
is added to spatial length, and its optional `die_delay` is added to delay,
whenever that pad is among the selected items.  These are package-internal
connection values, not a length from the board pad edge or centre to a die
chosen by the checker.

An old-format `die_delay` that was stored in a length field does not become a
spatial pad-to-die length during DRC measurement.  Spatial measurement uses
only `die_length`; when both members are present they contribute independently
to their respective spatial and time-domain totals.

The checker groups selected items by their parent rule and net.  Thus distinct
rules can produce distinct measurements and results for the same net.  A net
with selected pads but no route pieces is still measurable through its
pad-to-die values; a completely empty selected set has no entry.  Pair-only
condition syntax is rejected for these unary constraints, except that
`isCoupledDiffPair()` may identify a pair from `A` alone for `length`,
`net_chain_length`, and `skew`.  It does not turn `AB` into a second route
item or permit arbitrary pair-member access.

For `length` and `via_count`, native testing checks minimum first and maximum
second; a contradictory range therefore reports the minimum failure.  Bounds
are strict: equality passes.  `opt` is descriptive and is not a limit.  A
minimum via-count failure and a maximum via-count failure both use the
`too_many_vias` persisted result kind.

### Time-domain route measurement

A time unit in a selected `length`, `net_chain_length`, `stub_length`, or
`skew` constraint selects time-domain measurement.  The effective net class
names a tuning profile.  There is no second fallback from a named net class to
the Default net class's profile.  For each routed piece, that profile's entry
for the piece's signal layer supplies an integer propagation delay in
picoseconds per millimetre; a missing profile or layer entry contributes zero
rather than making the route unavailable.  Track delay does not require the profile's
`enable_time_domain_tuning` flag.  That flag controls via delay: when enabled,
an exact `via_overrides` match on signal-start, signal-end, via-start, and
via-end layers wins; otherwise the profile's `via_prop_delay` is multiplied by
the via's stackup distance.  These four lookup layers are normalized to
KiCad's copper-stack ordering; they are not chosen from the source spelling's
`from`/`to` order.  The override is the whole via delay, while
`via_prop_delay` is picoseconds per millimetre.  When the flag is off, a via
contributes zero delay.  The height setting also gates this via contribution.

Pad `die_delay` contributes directly in the same time unit.  A bridge delay
belongs only to net-chain calculation, not to an ordinary net `length` or
`skew` result.  A constraint cannot mix distance and time bounds; the selected
constraint's value domain governs the complete test.

### Skew and recognized differential pairs

For an ordinary `skew` rule, all matching nets under that parent rule form one
comparison group.  The first maximum encountered in native net-name order is
the reference when routes tie for longest.  Every other route is
tested by its absolute difference from that longest route; the reference is
not tested against a positive minimum.  A group containing fewer than two
nets therefore produces no skew result.  With `within_diff_pairs`, only two
members which are both present in the selected group and are recognized as a
pair are compared; unmatched members are ignored.  A result names the shorter
member's selected route items.  Its item order and representative position
remain native traversal details.

Native pair recognition is lexical and case-sensitive.  Scan backward past
trailing digits and underscores, then recognize `+`/`-` or `P`/`N`; preserve
the skipped trailing suffix when forming the complement.  For example,
`DATA_P1` pairs with `DATA_N1`, and `USB+` pairs with `USB-`.  The base used by
`inDiffPair(PATTERN)` is the prefix before that polarity character, including
any separating underscore and hierarchy text.  Both exact stored net names
must exist.  No net-class, schematic, or routing-presence test qualifies the
pair.

`inDiffPair()` identifies a net by that rule.  `isCoupledDiffPair()` is a
pair predicate: for a genuine two-item rule evaluation it is true only when
the items are on the two complementary nets; for the unary length-family
exception it may identify the pair from `A`'s net.  It is therefore not a
general assertion that arbitrary items on similarly named nets are presently
running beside one another.

### Differential-pair gap and uncoupled length

The native coupling pass considers only tracks with tracks and routed arcs
with routed arcs, on one common copper layer.  It does not couple a line to an
arc and does not couple vias.  A straight-track candidate is stricter than a
finite-segment non-crossing test: its two *supporting lines* must not
intersect.  The test is performed in integer internal coordinates.  Exactly
parallel, non-collinear lines have no intersection and are eligible; collinear
lines do intersect and are rejected.  For non-parallel lines, KiCad calculates
the infinite-line intersection and treats it as absent if either resulting
coordinate cannot fit its signed 32-bit internal-coordinate range (about
plus or minus 2.147 m at nanometre units).  Thus a pair of nearly parallel
diagonals can be collected when its mathematical intersection lies far outside
that range, even though its direction vectors differ by a nanometre.  A small
turn whose intersection remains representable is not collected.  The
orthogonal projected intervals must also overlap by a positive amount.  There
is no practical minimum coupled length beyond rejecting geometry of
approximately one internal unit or less on either side, and no maximum gap
used to collect a candidate.

For arcs, the collector requires overlapping angular sweeps, centre separation
no greater than half the larger radius, and radii which differ by no more than
half the larger radius.  It additionally requires the centres to be closer
than the positive member's stroke width.  The angular overlap must exceed the
advanced `MinParallelAngle` setting (0.001 degrees by default), and each
resulting clipped arc must be longer than one internal unit.  A candidate is
then rejected when the intervening-copper test finds an object on the joining
segment.  There is no separate net-class "reach" distance: the candidate's
edge-to-edge gap is measured after coupling geometry has been found.

The intervening-material test has deliberately narrow, shape-specific
exclusions. For a straight-track pair, the two parent tracks are ignored by
identity. Any other routed track, routed arc, or via is ignored only when its
effective copper hits at least one endpoint of either **clipped** member. This
is a geometric endpoint test, not a connectivity or net test: it does not
require that the route share a net with either member. A pad is ignored only
when exactly one endpoint of either original, unclipped parent track lies in
the pad land; this is what “the member exits a pad” means. A pad holding both
ends, or neither end, remains an intervening obstacle. A via is not coupled as
a pair member, but is in the route category: it is ignored by the clipped-end
test when it covers one of those ends, and otherwise blocks the span.

For an arc pair the native exception differs: every other routed track, routed
arc, or via on either differential-pair net is ignored, whether or not it
touches the tested interval. Pads still use the original-arc-end exclusive
inside test. This difference is existing native working-set behaviour, not a
general statement that same-net copper never blocks a coupled span.

The obstruction query contains copper-layer tracks, routed arcs, vias, pads,
graphic and text-like copper items, dimensions, tables, and barcodes. It does
not query final zone fills. Apart from the exclusions above, an item of any
net—including one of the pair's own nets—can block the interval. The query is
a zero-clearance collision test, so a geometric touch of the joining segment
is sufficient; an item need not cross through to the other side.  Thus this is
not merely a test for a third route that visibly crosses from one member to the
other: a pad, text-like copper item, barcode, or graphic which touches the
joining segment also vetoes collection.

The coupling collector is native working-set geometry, not a disjoint
partition of either route.  In particular, a piece that has more than one
eligible opposite member can contribute more than one collected span.  A
clean-room implementation must not silently replace it with a one-to-one
nearest-neighbour pairing and claim marker-compatible uncoupled lengths.
Generated tuning-pattern members are excluded from both this collector and
the uncoupled-length totals.

For a straight candidate, the negative segment is projected onto the positive
segment's line and both members are clipped to the common projected interval.
The coupled length is the clipped negative member's length, not an average or
the positive member's length.  For arcs, the angular overlap is calculated in
each arc's own centre frame.  The intervening-copper test is made with the
zero-width segment joining the clipped members' nearest points. For an arc
pair, it instead tests the segment joining the two clipped arc midpoints.

When two parallel straight spans have infinitely many equally nearest point
pairs, native geometry chooses the start of the clipped positive member and
the projection of that point onto the clipped negative member. Thus it is the
end first in the positive member's stored direction, not the midpoint or an
arbitrary nearest point. The result depends on each original track's stored
direction and is not a board-file sorting rule.

For an arc pair, the coupled length is the clipped negative arc's own radius
multiplied by the common angular overlap.  Each clipped arc is constructed
about its own centre, even when the two centres are merely near rather than
identical.

For each collected span, the gap is the nearest centre-line separation less
half the sum of the two route widths.  A pair-gap constraint is first resolved
for an individual member and then again for the actual positive/negative item
pair at the span.  Its minimum is also raised to any applicable clearance.
The implicit net-class value supplies a minimum equal to board minimum
clearance and an optimum equal to the net-class differential-pair gap; a
tuning-profile layer entry supplies that gap as minimum, optimum, and maximum
(with its minimum no lower than board minimum clearance).  The native pass
uses the board DRC epsilon when testing those limits.  It emits one
`diff_pair_gap_out_of_range` result for each failing collected span, positive
member followed by negative member, at the positive member's focus position.
If one span is outside both a contradictory minimum and maximum, its diagnostic
is the minimum failure.  Native scheduling also gives an uncoupled-length
constraint precedence over per-span gap reporting: when that constraint is
present and passes, this provider does not emit its otherwise collected
pair-gap failures.

The epsilon is an application setting, not a file-format value; its default is
0.0005 mm.  A displayed gap is rounded for presentation, so it is not by
itself enough to determine whether a span passed the epsilon comparison.  Once
a span survives collection and is a gap failure, this provider does not apply a
separate nearest-neighbour choice or duplicate-marker coalescing: it reports
that span, subject only to the uncoupled-length precedence just described and
the ordinary DRC exclusion/severity handling.

The tuning-profile layer rule is an ordinary later implicit rule and therefore
replaces the applicable net-class gap rule on that layer.  The net-class gap
applies where no such layer rule selects the member.  The board minimum
clearance used by the implicit rule is its effective design-setting value,
including KiCad's built-in default when the project omits the member.

The initial per-member resolution forms a working set; final pair resolution
is then performed on the positive and negative members at the span's layer.
The latter supplies the actual bounds, but native result attribution follows
the original working-set rule.  A positive member's focus position is its
centreline midpoint for a straight track and its stored midpoint for a routed
arc.  These are diagnostic positions, not the location at which the gap is
smallest or largest.

For `diff_pair_uncoupled`, native total route length is the larger of the two
members' collected track/arc totals.  Vias do not enter either this total or
the coupled total.  Coupled spans that satisfy the pair-gap constraint are
subtracted; the remainder is the uncoupled length.  Thus fan-out material
before or after a coupled stretch is uncoupled.  Only a maximum is enforced.
There is at most one result per native `(pair, resolved constraint)` working
set, not one result per span.  It contains an implementation-selected positive
item then negative item followed by additional items of each polarity; this
order, its live layer, and its position are not board-file-defined.

The uncoupled constraint is resolved for individual route items on their
representative layers.  Stretches whose members resolve to different working
sets are not coupled with one another.  A present uncoupled constraint without
a maximum also passes and therefore suppresses gap output for its set.  These
totals use whole stored track and arc centre lines; they do not apply the
ordinary route-length clipping inside pad or via lands.

### Net chains

`net_chain_length` and `stub_length` are native board-topology checks, not
schematic-only checks.  A named chain gathers its member nets' routed tracks,
routed arcs, vias, and pads.  Its optional two `terminal_pad` references name
the ends of the trunk.  Native topology builds layer-aware nodes from routed
endpoints and pad centres, adds vertical via links and declared series-bridge
links, and splits a straight route where a T-junction ends on it.  When both
terminal pads are reachable through one acyclic topology, the terminal-to-
terminal path is the trunk and every off-trunk branch is a stub.  The trunk
uses the same spatial/time contributions as route measurement; a stub result
is attached to its branch point and layer.

The native topology joins a route end to a pad or via node only when their
stored coordinates coincide on the relevant layer.  It does not use the
extent of the land for that join.  A multi-layer pad is then stitched with
zero-length links between all of its copper-layer centre nodes.  This makes a
through-hole pad a layer transition in the topology without adding a vertical
length.

Rule selection determines which chain names are tested, but successful native
topology is assembled from every track, arc, via, and pad on the board whose
net belongs to that chain.  Terminal pads and series-bridge pads therefore do
not need to have been selected by the rule.  A net has one current chain
assignment: if multiple parsed records name it, the last record wins.  A
`net_chain_length` marker still names the rule-selected route items associated
with the aggregate, rather than reconstructing a portable ordered list of the
topology's trunk edges.  A stub is one complete non-trunk connected component
which touches exactly one trunk node.

A topology-derived `net_chain_stub_length` result names the routed source
items in that stub component: tracks, routed arcs, and vias.  It does not name
pad anchor nodes or synthetic pad/bridge links.  This is deliberately broader
than the selected items which caused the `stub_length` constraint to be
considered.  By contrast, the legacy fallback reports the selected member
net's items.  Its aggregate length is likewise the selected member-net route
measurement, while bridge contributions always enumerate every qualifying
pair of pads in the chain.

No separate file member declares a series bridge.  Every footprint having two
or more pads on different nets of the same chain supplies a bridge edge for
each such pad pair.  Its spatial contribution is the centre-to-centre pad
distance; its time contribution uses the chain bridge delay per millimetre
from the first routed chain net whose effective net class names a profile.
Via delay is first resolved for the complete via, including a matching
`via_overrides` entry, and is then apportioned across its adjacent-layer graph
edges by their stackup heights.
When topology fallback is required, `net_chain_length` uses the aggregate of
the participating member-net measurements plus those bridge contributions.
The legacy `stub_length` fallback considers each nonterminal member net as a
whole stub.  Endpoints which meet the interior of a straight track coalesce at
one internal coordinate unit; arcs are not split at mid-segment junctions.

If terminals are absent, disconnected, or the topology contains a cycle,
native code falls back to aggregate legacy measurement rather than defining a
portable tree traversal.  A clean-room reader may support the documented
topology above, but must report a warning that this fallback's
traversal-dependent result selection is non-native-compatible.  Native result
objects carry no separate compatibility flag; the warning need not alter their
persisted marker identity.  `net_chain_length` uses the ordinary
`length_out_of_range` result kind; a `stub_length` failure uses
`net_chain_stub_length`.

A native `return_path` check takes the union of stored fills on the constraint's
reference layer whose zone nets match its optional net pattern.  An unfilled
zone contributes its outline as a fallback.  It subtracts that union from
each selected chain track or routed arc and reports each connected uncovered
region as `net_chain_return_path`.  The selected routes are the chain members
which the `return_path` rule selected.  A result names their contributing
tracks/arcs, is positioned at the uncovered region's bounding-box centre, and
uses the first contributing route's live layer.  It is still context-required for a reader
which does not implement filled-zone geometry.  Creepage and tuning-profile
geometry validation require further analysis context and remain
context-required for a file-only implementation.

The return-path pass begins with each selected track or arc separately, using
its full stroked copper outline.  It coalesces uncovered outlines which meet
within the native geometric tolerance, so one final result can name routes
from more than one original item.  Its reference union uses board-level zones;
footprint zones are not added.  Normal resolved layer sets make wildcard zone
layer spellings effective.  If the rule gives a net pattern, that pattern is
also compared with a zone's empty net name.

`missing_tuning_profile` is a project consistency result: it identifies a net
class whose named tuning profile is absent.  Its normal severity key is
`missing_tuning_profile` (default warning), but it is a DRC violation rather
than a report warning.  It has no board-item marker identity and uses no board
location.  Represent it as a project/settings diagnostic rather than
fabricate a footprint, pad, or location; it has no durable item-based
exclusion identity.

`inNetChainClass(PATTERN)` is a normal board-data predicate.  It obtains the
chain's class from `net_settings.net_chain_classes`, not
`net_chain_netclasses`, and wildcard-matches that class name against `PATTERN`.
It is false for an item with no connected net, a net outside a chain, or a
chain with no class mapping.

`isCoupledDiffPair()` obtains its result from the current rule-evaluation
pair, not from whether the syntax named `A`, `B`, or `AB`.  In a normal
two-item evaluation, all three spellings therefore mean that item `A` has a
recognized complementary net and item `B` is on it.  In the documented unary
length-family exception, it instead identifies the complementary net from
`A` alone.

Assertions are per-item expressions and can be evaluated from board data when
the condition-expression vocabulary and every referenced function are
available. The assertion traversal contains tracks, vias, routed arcs, board
and footprint drawings, fields, pads, text-like items, tables and cells,
barcodes, board and footprint zones (including rule areas), and footprints.
It does not traverse groups, reference images, points, or generators. A missing
property evaluates as undefined; an unconditional comparison that needs that
property is false and therefore fails the assertion. Rules that are meaningful
only for one item type must select that type in their condition. Failed matching
assertions create separate one-item markers at that item's position. Visibility
is not an assertion or disallow exemption: hidden footprint fields remain
subjects of both checks. An unavailable generated-context function makes that
assertion context-required rather than false. A clean-room implementation must
report the skipped assertion and function, not silently convert it to a passing
or failing predicate.

Creepage, schematic parity, library parity, via stitching, and unresolved
variables need generated objects, expansion, or external schematic/library
context. A file-only implementation must expose these as
unsupported/context-required; it must not substitute Euclidean clearance or
inferred data. Post-machining geometry uses the explicit stackup or the
documented effective default stackup; only a caller that has neither context
should report the unknown inner-layer span as context-required.

## Zones, keepouts, exclusions, and skips

Keepouts apply their disallow policy to copper, routing, and placement as
specified by the area; they are not electrical connections. Locked status,
visibility, and hidden layers do not exempt real board geometry. DNP/excluded
footprints remain board geometry unless an explicitly external export/parity
operation filters them.

An explicit `disallow` rule is evaluated once for an item's ordinary kind and,
for a drilled pad or via, once again as `hole`. Its kinds map to tracks/routed
arcs, the four via kinds, pads, holes, graphic shapes and barcodes, text-like
items, non-rule-area zones, and footprints. A teardrop area is treated as a
track for this dispatch as well. This repeats the condition-time `Type`
mapping above; it does not turn the stored zone into a routed-track item. For
any one applicable kind, the last matching constraint decides; a
later constraint that names a different kind does not lift an earlier
prohibition. The resulting marker names the item alone at its stored position.

A rule-area keepout has no `hole` policy. Its `tracks`, `vias`, `pads`, zone
fill, and footprint settings create only those corresponding implicit
prohibitions. Thus a drilled via is checked once as its via kind and a drilled
pad once as a pad; neither receives a second keepout result for its hole. This
does not limit a separate explicit `disallow hole` rule.

For an implicit rule-area keepout, copper-pour checking uses the stored filled
zone copper. Before the generic `intersectsKeepout` predicate tests a pad, via,
graphic, text-like item, ordinary zone, or other normal-shape item, KiCad
deflates the keepout's board-frame outline by the board DRC epsilon (0.0005 mm
by default). Collision itself still includes contact, but a body lying only on
the *stored* keepout boundary is outside this deflated outline. Consequently a
flashed pad or via land which merely shares an edge with a keepout does not
give `items_not_allowed`; it must enter the original keepout by more than the
epsilon, subject to the offset geometry. This is an inset of the keepout, not a
shrink of the pad or via, and is not merely a strict-overlap test. An unflashed
plated pad or via contributes its drill for that layer. The separate `hole`
evaluation of an explicit `disallow` rule still applies to every drilled pad or
via.

Tracks and routed arcs take a distinct routing-keepout path. It compares their
effective body with the undeformed keepout outline in order to report each
crossing, so their boundary contact is a collision. Copper-pour cache building
also deflates the keepout to avoid a fill's deliberately boundary-touching
exclusion edge becoming a violation. Thus a shared boundary is intentionally
handled differently for routed items and for pads/vias or other generic
keepout candidates.

The native `footprint` keepout predicate is a special case: it tests the
applicable front or back courtyard contour against that same deflated keepout
outline, rather than treating its children as one ordinary copper body. A
footprint is eligible only where its own layer set overlaps the keepout's layer
set. A non-empty front or back courtyard additionally makes it eligible on the
corresponding side's layer family. This is a layer-match gate, not a promise of
one result for every matching layer. A footprint's own rule-area does not apply
to the footprint object itself, but that exemption does not extend to its child
pads or zones.

Every native implicit-keepout result identifies the offending item alone. Its
position is normally that item's stored position; where a keepout collision
point is available, that point is used instead. Tracks and routed arcs are
handled by the routing-keepout pass, which can emit repeated results for their
separate crossings. Result count, layer selection, collision-point choice, and
traversal order are provider behavior, not a UUID-sorted one-result-per-layer
contract. A keepout UUID is not included in the marker.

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
`generic_error`, `starved_thermal`, and a drawing-sheet `unresolved_variable`
marker. Omit it for every other result, even if the displayed marker happens
to sit on a layer. In particular, `unconnected_items` uses an undefined live
layer and has no persisted `layer` member. For example, a clearance marker has
no `layer` member:

`text_on_edge_cuts` is one such result. Its live marker is displayed at
`Edge.Cuts`, but that display layer is not part of its persisted exclusion
identity and writers must omit `layer` from its marker object.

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
| copper_edge_clearance | Edge.Cuts or Margin obstacle, then tested item. | **Unstable:** obstacle-tree traversal and collision-point selection are not defined by board-file order. |
| copper_outside_board | The one wholly outside tested item. | Fixed item role; its stored item position is the marker. |
| hole_clearance, physical_hole_clearance, hole_to_hole | The two physical participants in ascending UUID order. | Stable item order; geometric point may still be implementation-dependent. |
| holes_co_located | The two physical participants in ascending UUID order. | The point is the native collector's querying hole centre, not necessarily the first item's centre; **unstable** without native traversal order. |
| courtyards_overlap | The two footprints in ascending footprint UUID order. | Stable item order; overlap point is not specified. |
| pth_inside_courtyard, npth_inside_courtyard | Pad, then footprint owning the courtyard. | Fixed roles. |
| silk_overlap, silk_over_copper, silk_mask_clearance | Native collision participants. | Same-silk pairs are UUID-ordered; cross-layer target order and geometric marker point are unstable. |
| silk_edge_clearance | Selected Edge.Cuts graphic, then silk item. | Edge selection and contact point are unstable. |
| starved_thermal | Zone, then pad. | Fixed roles. |
| isolated_copper | Zone alone. | Live marker is the first point of the isolated filled outline; fill-outline ordering is unstable. It has no persisted layer. |
| track_dangling | Track or routed arc alone. | The native endpoint-test order selects one free end; its live marker is on the item's layer, but that layer is not persisted. |
| track_angle | Scanned straight track, then connected straight track. | Scan order is unstable. |
| track_on_post_machined_layer | Track or routed arc, then post-machined pad or via. | Fixed roles. |
| track_not_centered_on_via | Track or routed arc, then via. | Fixed roles. |
| unconnected_items | Native connectivity-edge source parent, then target parent. | **Unstable:** graph construction does not define source, target, edge selection, or tie breaking in board-file terms. Its marker has no persisted layer. |
| shorting_items | Native reports two connectivity participants. | **Unstable:** collision and graph traversal select and order them. |
| solder_mask_bridge or solder_mask_sliver | A simple mask-only aperture first, then its two copper participants in ascending UUID order; otherwise the two item participants in ascending UUID order. | Fixed role/order. Its live mask layer is omitted from persisted marker identity. |
| creepage | Start then end of the selected creepage path. | Path selection and its representative point are unstable. |
| diff_pair_gap_out_of_range | Positive-net member, then negative-net member. | Fixed roles; nearest-point tie is unspecified. |
| diff_pair_uncoupled_length_too_long | Native starts with one positive and one negative member, then further positive and negative members. | **Unstable:** member selection and within-polarity order are internal working-set order, not routed-connection order defined by the file. |
| connection_width | Contributing copper items. | **Unstable:** collector membership order and emission order are not board-file-defined. |
| length_out_of_range, skew_out_of_range, too_many_vias, net_chain_stub_length, net_chain_return_path, net_chain_tuning_profiles | Affected route or net-chain items. | **Unstable:** route/chain branch traversal and equal-length ties are not specified. |
| duplicate_footprints | Footprint being visited, then a prior footprint with the same reference. | **Unstable:** visit order is not a board-file contract. |
| invalid_outline | The validator-selected outline item(s), or the board when none is available. | **Unstable:** outline collection, fault selection, and geometric ties are not specified. |
| via_stitch_overlap | Generated via-stitch areas. | **Unstable** and has no serializable DRC error identifier, so it cannot form a durable exclusion. |

`items` has a maximum of four UUIDs. A check with a larger internal set keeps
only four selected items. The native selection for an unstable check is not
portable; the clean-room fallback above sorts the complete selected set and
then retains its first four members. This truncation is part of the persisted
marker compatibility boundary.

## Line width in KiCad 11

The severity and JSON report type are `line_width`. The title is **Line width out of range**. The current structured exclusion writes `DRCET_LINE_WIDTH` in its marker `error_type`. Both enum spellings represent value 53, so the current reader also accepts `DRCET_TEXT_THICKNESS`. Use the old spelling for a KiCad 10 marker. For graphic and border findings, the detailed message has the form `(RULE min width LIMIT; actual WIDTH)` or the corresponding `max width` form. The corresponding numeric text-stroke message uses `min thickness` or `max thickness`. The outline-font test retains the insufficient-stroke-weight diagnostic. Each result has the tested item as its sole item, with the marker at that item's position and on its layer. A detailed message can replace the generic title in report output.

With no applicable custom rule, both silkscreen layers get the Board Setup minimum. If the project omits `min_silk_line_width` and no migrated value supplies it, the minimum is 0.08 mm. Explicit zero is a different setting. The implicit minimum imposes no line-width requirement on other layers. A custom rule can limit widths on other layers.

Check an ordinary graphic against the width it has **after file loading**. With no fill, an absent width or a nonpositive width is normalised to the PCB graphic default, 0.10 mm. Omitted fill can have legacy meaning. A zero-width circle or rectangle, including a `gr_rect` or `fp_rect` with rounded corners, becomes solid filled. A polygon outside Edge.Cuts also defaults to solid with omitted fill. Solid-filled outlines are skipped. For an explicitly unfilled rounded rectangle with zero width, the 0.10 mm loaded width is tested. Hatched, reverse-hatched and cross-hatched outlines participate, and a zero stored width in a hatched shape remains zero for the check. An enabled text-box border is tested with the loaded border width. Its text is tested separately when eligible. Both failures are reported even if the two widths are equal, subject to the ordinary check limits, severity and exclusions. A disabled border has no border test.
