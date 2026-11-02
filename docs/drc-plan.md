# Design rules checking — implementation plan

One step per session. Each step ends with tests and a commit. Later steps
build on earlier ones but most check families (steps 5–11) are independent of
each other once step 4 lands.

Already in place: `CustomRules` read/write and diagnostics, the rule
expression evaluator (`DRCExpression.cpp`), clearance resolution
(`Clearances.hpp`, `BoardClearances.cpp`), net lookup, copper geometry
(`BoardCopper.cpp`) and zone filling.

## 0. Spec gap (documenter, before step 1)

`docs/` defines the rule language and constraint meanings but not the check
catalogue itself. Ask the documenter for a DRC section covering:

- the stable violation identifiers used as `board.design_settings.rule_severities`
  keys, and each one's default severity;
- which `rules.min_*` project limits each check falls back to when no custom
  rule applies, and how project net classes feed in;
- for each check, what items/layers it compares and what it measures
  (e.g. edge clearance against Edge.Cuts outline vs. stroke, courtyard
  overlap semantics, solder-mask sliver/bridge definitions);
- how `drc_exclusions` entries are keyed (to suppress matching violations);
- the "unconnected items" / connectivity definition (which items connect,
  zone fills, net ties).

Steps below that depend on missing parts must flag any convention they
invent until the spec arrives.

## 1. Report model and API skeleton

Public `KiCad/DesignRules.hpp`: `drc::Violation` (identifier, severity,
message, the `board::ItemReference`s involved, location, layer, measured vs.
required value, the rule/source that set the requirement), `drc::Report`,
`drc::Options` (which checks, severity overrides, exclusions honoured,
refill zones first or not). `Board::checkDesignRules(const Project&,
const CustomRules*, const Environment&, Options)`. Severity resolution from
`rule_severities` and exclusions. No checks yet; tests on the plumbing.

## 2. Constraint resolution for every constraint type

Generalise what clearance resolution does into a resolver returning the
effective `min`/`opt`/`max` (and source) of any constraint type for one item
or an item pair on a layer: custom rules in file order with per-field
replacement, `layer` selectors, `condition`s, then net class / footprint /
pad / project fallbacks. Clearance becomes one client of it. Cache per
(rule set, item, layer) since checks will query it heavily.

## 3. Spatial index and candidate-pair generation

A layer-aware spatial index over board items (with footprint children and
padstack layers expanded), plus a pair enumerator that yields candidates
within a maximum relevant distance. Measure on the existing performance
boards (see `TestClearancePerformance.cpp`) — every pairwise check depends on
this being fast.

## 4. Copper clearance and shorts

`clearance` between items of different nets on each copper layer (tracks,
arcs, vias, pads, zone fills, copper graphics/text), using exact geometry
and the resolver; overlapping copper of different nets as a short. This is
the first real check and the template for the rest.

## 5. Holes

`hole_clearance`, `hole_to_hole`, `physical_hole_clearance`, `hole_size`
(oval minor/major), `hole_aspect_ratio`, `annular_width`, `via_diameter`,
`microvia_stack_depth`, plus disallowed via types per layer stack.

## 6. Board edge and physical clearance

`edge_clearance` against the Edge.Cuts outline (and milled/oval holes),
including the legacy stroke-based fallback; `physical_clearance` across all
layers irrespective of net; items outside the board outline; malformed
outline.

## 7. Per-item dimensional checks

`track_width`, `track_segment_length`, `track_angle`, `text_height`,
`text_thickness`, `disallow` (keep-out zones and rule-level disallow),
`assertion`, `via_dangling`, `connection_width`.

## 8. Connectivity

Build the connectivity graph (copper touching per layer, vias, through
pads, filled zones, net ties). Report unconnected items within a net,
copper connected to the wrong net, dangling tracks, isolated copper, and
`min_resolved_spokes` / starved thermals.

## 9. Footprints, courtyards and silkscreen

`courtyard_clearance` and courtyard overlap, missing/malformed courtyards,
`silk_clearance` (silk to silk, silk to mask openings/pads), silk over board
edge, footprint vs. library mismatches if the spec asks for it.

## 10. Solder mask and paste

Mask openings from pads/shapes with `solder_mask_expansion` and project
margins, `solder_mask_sliver`, `bridged_mask` (mask openings bridging
different nets), paste margins.

## 11. Routing-length checks

`length`, `skew` (incl. `within_diff_pairs`), `via_count`, `diff_pair_gap`,
`diff_pair_uncoupled`, `net_chain_length`, `stub_length`, honouring
`use_height_for_length_calcs`. Creepage and `return_path` here or as a
follow-up if they prove large.

## 12. Tool integration and output

`kicad_rw_tool drc` with text and JSON reports and a non-zero exit on
errors; optional overlay of violations in the PNG/PDF/SVG renderers;
README section and an end-to-end test on a sample board.
