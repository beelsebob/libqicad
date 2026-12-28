# Design rules checking — implementation plan

One step per session. Each step ends with tests and a commit. Later steps
build on earlier ones but most check families (steps 5–11) are independent of
each other once step 4 lands.

Already in place: `CustomRules` read/write and diagnostics, the rule
expression evaluator (`DRCExpression.cpp`), clearance resolution
(`Clearances.hpp`, `BoardClearances.cpp`), net lookup, copper geometry
(`BoardCopper.cpp`), zone filling, the jobs that derive results from a board
(`Detail/Jobs.hpp`, `Detail/BoardJobs.hpp`) and the spatial index
(`Board/SpatialIndex.hpp`).

## Where a design rule check runs

Two ways, sharing one core function that takes a `const Board&`:

- **The `DesignRules` job** checks the whole board under its standard inputs
  (`Board::setStandardInputs()`) and keeps the authoritative list of violations.
  It needs `Snapshot`, `SpatialIndex`, `Clearances` and `ZoneFill`, so its `run`
  receives all four as arguments, and it measures the fills the `ZoneFill` job
  made. Adding it takes an enumerator at the end of `board::JobKind`, a result
  struct, and a `JobTraits` in `Detail/BoardJobs.hpp`.
- **`Board::checkDesignRules()` requests** take any `RuleSet`, measure the
  board's latest fills whatever made them, store nothing, and report through
  their completion. This is the mode comparable with KiCad's own DRC.

Measuring refilled zones is a mode the specification says must be labelled, so
the `Report` says which fills it measured (see `drc-api.md`).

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

## 1. Report model and API skeleton (done)

Public `KiCad/DesignRules.hpp`: `drc::Violation` (identifier, severity,
message, the `board::ItemReference`s involved, location, layer, measured vs.
required value, the rule/source that set the requirement), `drc::Report`,
`drc::Options` (which checks, severity overrides, exclusions honoured,
refill zones first or not). `Board::checkDesignRules(const Project&,
const CustomRules*, const Environment&, Options)`. Severity resolution from
`rule_severities` and exclusions. No checks yet; tests on the plumbing.

As it came out, `drc-api.md` says: a `RuleSet` in place of `Options`, and refilling
first left to the `DesignRules` job.

## 2. Constraint resolution for every constraint type

Generalise what clearance resolution does into a resolver returning the
effective `min`/`opt`/`max` (and source) of any constraint type for one item
or an item pair on a layer: custom rules in file order with per-field
replacement, `layer` selectors, `condition`s, then net class / footprint /
pad / project fallbacks. Clearance becomes one client of it. Cache per
(rule set, item, layer) since checks will query it heavily.

Not done yet. `ClearanceResolver` does take a `RuleSet`'s fallbacks and custom rules
now, and gives a rule's severity and a net class's name, for step 4, and for step 5
the `min`, `opt` and `max` of the constraints holes are checked by, each from the last
matching rule stating it (`ruleBounds()`), for one item or a pair, on a layer or with none.

## 3. Spatial index and candidate-pair generation (done)

`board::SpatialIndex`, made by the `SpatialIndex` job: a tree per layer of the
items on it, footprint children being items of their own, with a tree of drilled
holes and one of whole items. `forEachPair(layer, distance, visit)` yields
candidates within a distance, in board order. An index is never changed: a later
revision's reuses every unchanged item's boxes and shares the trees of layers
where no box changed. See `TestSpatialIndexPerformance.cpp`.

The `ZoneFill` job this needs refills only what an edit could change, and the
`TextSubstitution` job before them both expands only text an edit could change:
see `Board.hpp`, and `TestZoneFillJob.cpp` and `TestTextJob.cpp`, which hold them
to filling the whole board and expanding all its text exactly.

A pad's box is the same on every layer it is on, around its largest land, so a
padstack's smaller lands reach further than they need to: they are ruled out by
the exact check. Vias are entered on their copper layers only, so step 10 should
take a tented via's mask opening from the via itself.

## 4. Copper clearance and shorts (done)

`clearance` between items of different nets on each copper layer (tracks,
arcs, vias, pads, zone fills, copper graphics/text), using exact geometry
and the resolver; overlapping copper of different nets as a short. This is
the first real check and the template for the rest.

As it came out, in `src/BoardDesignRules.cpp`, its conventions listed under
"checking design rules" in `Board.hpp`:

- `geo::BRep::Measure` finds how close one shape comes to another, exactly on lines
  and arcs, looking only at the edges near it, so that a plane of many holes costs
  little per item. `Tests/TestDesignRulesPerformance.cpp` holds it to that: about
  9,600 items checked against two planes in under 0.3 s on 18 cores.
- Candidates come from `SpatialIndex::forEachPair`, and for a zone from where its
  fill actually is, as the index has only its outline. All are found first, so
  that `Progress::total` is known; then a layer at a time, its copper kept only
  while it is checked, the pairs shared among the threads in batches.
- Copper graphics and barcodes take part with or without a net, on the board or in
  a footprint. Text, text boxes, dimensions and tables are compared with fills alone,
  and reference images with nothing. A netless item against an item with a net takes
  that item's net class. A fill keeps clear of graphics and text only by a rule, so a
  fresh fill over a copper logo reports a violation unless a rule asks it to keep
  clear: the specification says so. `ClearanceResolver` now knows all of these, so such
  a rule also reaches them when filling.
- A footprint's graphic against a fill, and a track, routed arc or via on a net-tied
  net, have exceptions that hold only within certain pad lands, so what overlaps
  outside them is still reported: `CopperCheck::landsAllowing()`.
- The questions this step raised are answered in `Design Rule Checking.md`.
- The specification's 0.0005 mm tolerance left no room for a fill flattened by up to
  `rules.max_error` when written, so `geo::BRep::flattenedWithin()` keeps a written
  fill from reaching past its exact curves. `TestDesignRules.cpp` holds a fill written
  and read back to its clearances.
- Each later check family should be a class like `CopperCheck`, and report a pair of
  items through the same marker and exclusion handling. That is worth drawing out
  of it when step 5 needs it.
- Not yet: `Report::skipped` says `NotImplemented` for every other check, rather
  than why it could not run (`NeedsSchematic` and so on), which will matter as those
  checks arrive.
- The `DesignRules` job checks again only what an edit could change
  (`src/Detail/KeptRules.hpp`). A new check family whose work is a list of items or
  pairs should run it through `KeptWork`, saying when an entry stands; one that looks at
  the whole board reruns each time. `TestDesignRulesJob.cpp` holds the job, through random
  edits, to what a whole check reports. Requests (`checkDesignRules()`) always check
  everything.

## 5. Holes (done)

`hole_clearance`, `hole_to_hole`, `physical_hole_clearance`, `hole_size`
(oval minor/major), `hole_aspect_ratio`, `annular_width`, `via_diameter`,
`microvia_stack_depth`, `microvia_stack_not_filled`, `malformed_microvia_stack_span`,
`microvia_crosses_core`, `through_hole_pad_without_hole`, `padstack` and `padstack_invalid`.

As it came out, in `src/BoardHoleRules.cpp` and `src/BoardPadRules.cpp`, its conventions
listed under "checking design rules" in `Board.hpp`:

- `hole_size` reports as `drill_out_of_range`, or `microvia_drill_out_of_range` for a
  microvia, and `hole_to_hole` has `holes_co_located` beside it.
- What `CopperCheck` had that other checks need is now in `Detail/DesignRules.hpp`, as
  step 4 said it should be: measuring two shapes, making a pair's or an item's
  violation, its severity under a rule, its exclusion, what a net tie's lands permit,
  and working through a list in batches. `HoleChecks` is the second family on it. The
  layer loop in `checkBoard()` draws a layer's copper once for both, so a plane is not
  drawn and indexed twice.
- `drc-holes-request.md`, `drc-holes-followup-request.md`, `drc-holes-last-request.md` and
  `drc-holes-final-request.md` asked what the specification left open, and it now says.
  Those answers changed much of the first versions: net classes' routing values require
  nothing, the `rules.min_*` limits do; lands are measured once for each record of a
  padstack as it is stored, whatever connects to them, `start_end_only` or anything
  opening the hole up, so a plain via has one result on no layer and an inner record is
  reported as `Inner`; two holes need only one copper layer in common, unless both are
  microvias; holes are opened up by backdrills and post-machining where those reach,
  filling keeping clear of them as they then are, even on its own net; and `hole_clearance`
  excuses a net only in the pairs the specification lists: a via and routed copper of its
  net code, and a zone or a pad on a net and what is on that net, with pads of one footprint
  and one number being one pad.
- `detail::effectiveHoles()` and `holeOpenings()` are what filling and checking share of
  that, with `layerDepths()` for how far down a layer is. `ViaItem` now has typed
  post-machining, as the format now documents it, so that flipping a via swaps it and a
  drill-symbol key holds it. Its angle is in tenths of a degree in the file, as a pad's is.
- With no stored stackup the specification's default one gives depths, says what is a
  core and says what post-machining reaches. A stored one leaving out a thickness has that
  applied at its own face alone, and the report says so. Filling goes by the same, so a
  change to the stackup or thickness fills the whole board again if any hole has
  post-machining.
- `physical_hole_clearance` holds on silkscreen, mask, paste and adhesive layers too, so
  `ClearanceResolver` knows what is on those if a rule gives it, and step 6's
  `physical_clearance` will want the same.
- `Board::shapesOn()` can give a pad's land whole and not removed, for measuring a ring
  against the hole that `copperShapes()` would have cut out of it. A pad whose drill is
  wider than its land then has a ring of nothing to report, not no copper to look at.
- `padstack` and `padstack_invalid` report each condition apart, as `drc::PadProblem`, so
  `ViolationOrder` takes it in, as one pad's marker is the same for them all.
- `TestDesignRulesPerformance.cpp` holds it to the board's size: about 9,600 items
  under every hole rule in about 0.3 s on 18 cores.
- "Disallowed via types per layer stack", as this step first had it, turned out to be
  `microvia_crosses_core`.
- `isStackedVia()` in a condition is still undefined, so false, with a warning, though
  the stacks `microvia_stack_depth` finds could now answer it.
- `Report::skipped` now gives one other reason, `NeedsStackup`, for a `hole_aspect_ratio`
  no hole's depth could be told for, as a stored stackup can leave one out.

## 6. Board edge and physical clearance

`edge_clearance` against the Edge.Cuts outline (and milled/oval holes),
including the legacy stroke-based fallback; `physical_clearance` across all
layers irrespective of net; items outside the board outline; malformed
outline.

As it came out, in `src/BoardEdgeRules.cpp` and `src/BoardPhysicalRules.cpp`, its conventions
listed under "checking design rules" in `Board.hpp`:

- `edge_clearance` reports as `copper_edge_clearance`, items outside the outline as
  `copper_outside_board`, and a malformed outline as `invalid_outline`. `text_on_edge_cuts`,
  which no step had, is here too, as the other thing the specification says of what is on
  Edge.Cuts.
- `drc-edge-request.md`, `drc-edge-followup-request.md` and `drc-edge-last-request.md` asked what
  the specification left open, and it now says. Those answers changed much of the first
  versions: the edge makes no test of holes, but a land taken
  off leaves its drill as what is measured; it takes in all copper, text too, against what is
  drawn on `Margin` as well as Edge.Cuts, under rules tested with no layer; a requirement of 0
  still reports contact; each item finds one obstacle, marked obstacle first and not by UUID;
  `copper_outside_board` is one result an item, takes no zones and stands in for nothing; a board
  with no outline is invalid, at the middle of the board; a table and each of its cells are items
  of their own, a table's being the whole of its rectangle; hidden footprint text is skipped,
  whatever its role; and `physical_clearance` compares no two zones and allows no epsilon or
  rounding, but looks within one zone's fill, with an epsilon, by how the sides of a hole turn.
- A board with no Edge.Cuts shapes now fails with an error, so every test board and fixture
  run under the whole rule set has an outline, `TestDesignRules.cpp`'s a far one, last, to leave
  items where they were.
- `EdgeChecks` and `PhysicalChecks` are the third and fourth families. They take the same
  shape as `HoleChecks`, so the layer loop in `checkBoard()` still draws a layer's copper
  once for all. `Requirement`, `separationOf()` and `holeItem()` moved to
  `Detail/DesignRules.hpp` for them. An edge finding can repeat on another layer, so those are
  gathered as the layers go and reported at the end, of the layer they come nearest.
- `board::ItemReference` has a `cell` now, as a table cell is an item with no place on the
  board's list. `ClearanceResolver` knows cells for rules to ask about, but they are no copper
  items, so filling and clearance do not see them. `detail::tableBodiesOn()` draws a table's
  parts, by drawing the table without the rest, so that the checks that take it apart have them
  and the others still have it whole. Its outer rectangle comes from drawing a hairline border
  round it, so that a turned or scaled table's needs nothing of its own.
- `detail::boardOutline()` is `boardRegion()` keeping what it found wrong, and which shapes
  each edge came from. Filling goes by the same outline (`detail::clippingRegion()`), so a fault
  in it means no clipping and a report saying why; the exports take what its sound loops enclose. There is no test of touching apart from that: loops that touch are
  valid if it can make a region of them. A loop drawn twice, which it could not, is a fault.
- Candidates are found along each obstacle's edges, as a shape's own box can span the board, or
  by its box if all it encloses counts, and what comes near none of them has one point tested
  for being outside. A circular board has every item a candidate: `TestDesignRulesPerformance.cpp`
  holds that, with an unconditional `physical_clearance` rule, to about 0.5 s for 9,600 items on
  18 cores.
- `ClearanceResolver::ruleBounds()` now answers for `edge_clearance` and `physical_clearance`,
  and knows what is on `Margin`, and on the non-copper physical layers if a rule gives either
  physical clearance.
- Within a fill `physical_clearance` departs from the specification on purpose, as `connection_width`
  does: it says to make the polygons a fill would be written as first, but this library keeps curves
  exact, so `HoleBoundary` works on the BRep's own edges. What a side's neighbours are is what the
  specification's segments would come to as they got shorter: a place's, not a side's, so that along a
  curve they change from place to place. Besides where two edges come nearest, that leaves the place
  a neighbour stops being one, where nothing need be square, which is all there is to a round hole: it
  measures its diameter times sin(80°). A long straight side still reports the narrowest it finds, but a
  curve each place it comes nearest, so no report for each side a polygon of it would have had. A fill
  read from a file is the lines it was read as, so can say a little differently of the same copper.
- `physical_clearance` and `physical_hole_clearance` measure with no rounding, as lengths stored
  on the grid can be compared exactly but for what arithmetic alone does: `arithmeticNoise`, a
  ten-thousandth of a nanometre. A fresh fill still passes at exactly its distance, written and
  read back.
- `physical_hole_clearance` also compares a hole with what a footprint's courtyard encloses:
  `detail::footprintCourtyard()`, the first closed loop of its graphics, joined by what joins an
  outline, which step 9's courtyard checks can build on. So `ClearanceResolver::ruleBounds()` takes
  a footprint as one of a pair, and a violation can name one. With several closed loops KiCad's
  order is not portable, as the specification says, so this takes the one with the earliest
  graphic, and may measure a different one.
- A `table_cell` holding a `stroke`, which KiCad's own writer does not write, keeps it among what
  it did not read, and `detail::tableBodiesOn()` takes the frame from there.
- `Tests/Data/drc.kicad_pcb`'s rectangle was only there to set how wide positions show, and
  now encloses all of it; `drc_clean` and `drc_holes` have one. The new fixtures are
  `drc_edges.kicad_pcb`, with its rules, and `drc_outline.kicad_pcb`.

## 7. Per-item dimensional checks

`track_width`, `track_segment_length`, `track_angle`, `text_height`,
`text_thickness`, `disallow` (keep-out zones and rule-level disallow),
`assertion`, `via_dangling`, `connection_width`.

As it came out, in `src/BoardItemRules.cpp`, its conventions listed under "checking design rules" in
`Board.hpp`:

- `disallow` reports as `items_not_allowed`, keepouts too, and `assertion` as `assertion_failure`.
- `drc-items-request.md`, `drc-items-followup-request.md`, `drc-items-last-request.md` and `drc-items-final-request.md`
  asked what the specification left open, and it now says. Those answers changed much of the first versions: `connection_width` is a search for necks
  in all a net's copper, netless copper among the nets, not a measure of pads' joins, starting from what is concave, so
  that a spoke or a web between holes can be one, but a lone narrow track or a free finger is not, with a pass for each
  distinct minimum, each reporting only what a rule of that minimum holds; a straight track is marked at its middle and an arc at its start; `track_angle` takes only straight
  tracks, meeting exactly, takes 90 off an angle above that where the place is inside one, and skips a meeting inside a pad;
  text sizes take in dimensions and blank text, go by what is stored in a scaled footprint, and test outline faces by
  thinning their glyphs and thickening them again; an item and its hole are decided apart by a rule's `disallow`, a
  teardrop being a track, and hidden fields are as much subjects of it and of assertions, as rule areas are of
  assertions; a keepout's marker names the item alone, touching it counts but for a fill, which is compared with its outline
  drawn in by the epsilon, it has no `hole` of its own, it reports a footprint once however many layers match, and it does not
  spare what its footprint holds, only the footprint; a free via with no net is
  exempt from `via_dangling`; and a routed arc's stored position is its centre.
- `ItemChecks` is the fifth family, of the same shape. `via_dangling`, keepouts and `connection_width` look
  at copper on each layer, and the rest in `checkRest()`. A via's count of connected layers is kept in an
  atomic as the layers go, and it is reported at the end.
- `ClearanceResolver::ruleBounds()` now answers for the constraints with bounds here, `track_angle` being a
  plain number. It also takes a footprint as an item alone. `disallowing()`, `ruleSelecting()` and
  `brokenAssertions()` answer for those with none. A rule giving `text_height`, `text_thickness`, `disallow`
  or `assertion` makes it know every item on every layer, which costs laying out all text.
- `connection_width` departs from the specification on purpose: it says to make polygons at 0.005 mm first, as a concave
  corner has no meaning on a curve, but this library keeps curves exact, so the search works on the BRep's own edges. An edge
  curving away from copper is a place a span can start, at its exact nearest point, as well as a concave corner. A stored fill
  read from a file is the lines it was read as. Nor are holes bridged into a chain as it says, as no file gives where KiCad's
  bridges go, and any others made whether a span reported depend on where one fell: so a span between two loops has each of
  them whole for its sides. Nor does it take the specification's allowance off a minimum for approximated fills: with curves
  exact a span is what it is, compared on the nanometre grid. A fill read from a file is still approximate, so may report a
  little under a minimum its true curves would meet, and refilling first settles that. So results should match KiCad's
  classification but near the requirement or a bridge of KiCad's.
- Still undefined, so false with a warning: conditions' `intersectsArea`, `enclosedByArea`,
  `intersectsKeepout` and the courtyard functions. So a `disallow` rule by area selects nothing yet, which is
  what such a rule is mostly for. They read geometry, and the `ZoneFill` job refills only what an edit could
  change, and depends on knowing what a rule's condition reads. So they are worth a step of their own.
- `ViolationOrder` takes in an assertion's expression, as two rules' assertions failing on one item have
  one marker, as it does a pad's condition.
- The new fixture is `drc_items.kicad_pcb`, with its rules. The grid board's vias in
  `TestDesignRulesPerformance.cpp` connect to nothing, so now report as dangling, which its tests allow.
  Its new test holds these checks, the search for necks in a plane among them, to about 1 s for 12,800 items.

## 8. Connectivity

Build the connectivity graph (copper touching per layer, vias, through
pads, filled zones, net ties). Report unconnected items within a net,
copper connected to the wrong net, dangling tracks, isolated copper, and
`min_resolved_spokes` / starved thermals.

As it came out, in `src/BoardConnectivityRules.cpp`, its conventions listed under "checking design rules"
in `Board.hpp`:

- Copper connected to the wrong net is step 4's `shorting_items`; this step has `unconnected_items`,
  `track_dangling`, `isolated_copper` and `starved_thermal`.
- `drc-connectivity-request.md` asked what the specification left open, five times, and `Design Rule
  Checking.md` and `PCB File Format.md` now answer all of it. Copper of one net connects where it
  touches at all, an edge or a point being enough, and that holds for `via_dangling` too.
- `ConnectivityChecks` is the sixth family. The graph's nodes are tracks, routed arcs, vias, pads, copper
  graphics of a net and each stored `filled_polygon` of a zone; a union-find joins them as the layers find
  what touches. A land is whole across its hole, as `PCB File Format.md` says ordinary connectivity takes
  it. Jumper groups join their pads, whatever their nets. A netless zone connects nothing, and a thieving
  zone is no conductor. Graphics join as tracks do, for `via_dangling` and filling's own island analysis
  too, which `PartKind::graphic` lets them do there without changing how they are cleared.
- `unconnected_items` joins every connected component of a named net, a stub, pour or island included.
  KiCad's graph is in no file, so it follows the specification's clean-room fallback: the tree of least
  length between the components' anchors (pads' land centres, vias' positions, tracks' ends, graphics'
  points as their shapes say, and fills' first vertices), exact in square nanometres, ties going by the
  ends' keys `(UUID, x, y, ordinal)`. `detail::padLandCentres()` and `detail::graphicAnchors()`, in
  `BoardCopper.cpp`, place them as the copper is drawn.
  It is found Borůvka's way through a box tree of the anchors, the largest component not looking, which
  under that strict order is the tree Kruskal's would take. The nets are shared among the threads, and
  nothing is drawn for them.
- `track_dangling` gives a track one violation, at its first free end; `isolated_copper` follows filling's
  island analysis layer by layer, but reports a pour none of whose parts reach anything too, at the first
  point of each part's stored outline; a fresh fill's kept islands are among what it reports, which
  `TestDesignRuleConnectivity.cpp` holds it to.
- `starved_thermal` decides which pads have thermals as filling does: `padConnection()`, `padThermalGap()`
  and `thermalVectors()` are in `Detail/ZoneSettings.hpp`, with `ZoneSettings`, for both. Spokes are counted
  exactly, as the stretches of the fill crossing the middle of the gap, the land grown by half of it with
  its curves, so a stored fill needs nothing known of how it was made; spokes to a part joined to nothing
  else count only alone. Each track or graphic of the net run by hand from the pad into the fill is one
  more. A pad the fill does not cross the gap to is not judged. A custom pad's template asks for as many
  spokes as it has vectors. A test refills a board whose clearances prune three of four spokes and finds
  one.
- A stored fill read from a file is open loops, with its holes bridged in: `detail::filledPart()` closes
  and cleans a `filled_polygon` as drawing copper does, and `partAt()` now uses it too, as it tested which
  part held a point against the open loops.
- A layer can have work with no item's copper needed, as parts of fills come from the fills:
  `ConnectivityChecks::worksOn()` keeps `checkBoard()` from passing it over. A part that is its zone's only
  one on a layer is taken from the copper drawn for every check, rather than made again.
- `ClearanceResolver::ruleBounds()` answers for `min_resolved_spokes`, a count, as its `min`.
- The fixtures' lone tracks are dangling, once each, and apart from the rest of their nets, and their pours
  with nothing of their net isolated, which the tool's tests count; `drc_clean.kicad_pcb` has a via joining its track to its pour, and
  `drc_connectivity.kicad_pcb` is new, its fill stored as KiCad writes one, bridged holes and all. The
  plumbing tests in `TestDesignRules.cpp` set connectivity's findings aside. `TestDesignRulesPerformance.cpp`'s
  grid has every item of its own nets apart and its planes reaching nothing, at about the time of the
  copper checks without connectivity (0.35 s against 0.32 s for 9,600 items), and its single-items board
  1,600 thermal pads, none starved.

## 9. Footprints, courtyards and silkscreen

`courtyard_clearance` and courtyard overlap, missing/malformed courtyards,
`silk_clearance` (silk to silk, silk to mask openings/pads), silk over board
edge, footprint vs. library mismatches if the spec asks for it.

As it came out, in `src/BoardCourtyardRules.cpp` and `src/BoardSilkscreenRules.cpp`, its conventions
listed under "checking design rules" in `Board.hpp`:

- Courtyards are `courtyards_overlap`, `malformed_courtyard`, `missing_courtyard`, `pth_inside_courtyard`
  and `npth_inside_courtyard`; the silkscreen `silk_overlap`, `silk_over_copper`, `silk_mask_clearance` and
  `silk_edge_clearance`; and footprints, text and layers an item at a time `footprint`, `footprint_type_mismatch`,
  `footprint_scaled_with_pads`, `mirrored_text_on_front_layer`, `nonmirrored_text_on_back_layer` and
  `item_on_disabled_layer`, which the specification came to define as this step went. Library mismatches need
  libraries, so they are not here.
- The specification gave the silkscreen four sentences and courtyards not many more, so `drc-courtyards-request.md`
  asked about almost all of it, and `Design Rule Checking.md` now answers. Those answers changed much of the first
  versions: a hole is never compared with its own footprint's courtyard, for `physical_hole_clearance` either, and
  touching one is enough, marked at the pad; a malformed courtyard is that and never missing as well; a courtyard
  rule of `(severity ignore)` compares nothing; only two graphic shapes of one parent, a footprint or the board, are
  excused from the silkscreen's comparisons, on one layer or two, but not from `silk_edge_clearance`, and a barcode
  never is; silk is compared with everything on its side's
  copper, adhesive, paste, courtyard and fabrication layers and on Edge.Cuts and Margin (`silk_over_copper`), a
  copper pour and tracks under the mask included, which `drc-courtyards-followup-request.md` made sure of, though
  only under a rule (see the last point), and with its mask's openings (`silk_mask_clearance`), each at
  `silk_clearance`; the edge's marker is the edge then the
  silk; and the legacy courtyard Booleans in a project's `rule_severities` migrate to their checks as it is read,
  over the checks' own keys, as the reader refused them before. `drc-courtyards-followup-request.md` and
  `drc-courtyards-last-request.md` asked what the first answers left. Later answers made a `silk_clearance` rule
  tested on the layer of what silk is compared with, `rules.min_silk_clearance` holding of silk against silk alone,
  any contact a violation where nothing is required but silk against what is not silk or mask compared only under
  a rule, and a courtyard's graphics joined within 0.02 mm, where an
  outline's join within 0.01 mm: `boardOutline()` takes the gap. `drc-footprints-request.md` asked the last of it,
  and nothing is open now.
- `StandaloneChecks`, in `src/BoardStandaloneRules.cpp`, is the ninth family: the footprint, text and layer checks,
  which look at each item alone and need no geometry. `detail::textOf()` and `detail::soleLayerOf()`, which the
  text-size checks had, are shared for them. `footprint` reports each pad number a net tie is wrong to name, so
  `drc::NetTieFault` keeps them apart in `ViolationOrder`, as `drc::PadProblem` does a pad's conditions, and the JSON
  and the tool say what it is. A pad's principal layer, which no file stores, is the first of all its layers, wildcards resolved,
  by KiCad's canonical numeric layer IDs, which interleave copper and technical layers and which
  `drc-principal-layer-request.md` had `PCB File Format.md` list. The mirroring checks skip a layer the
  board's layer table marks `hide`, the one hidden state a file keeps.
- `CourtyardChecks` and `SilkscreenChecks` are the seventh and eighth families. Neither needs copper from the
  layer loop, so each has only `total()` and `checkRest()`: the silkscreen draws what it compares with on each
  layer it needs, and a via's opening in the mask is a circle.
- A courtyard is made as the board's outline is: `detail::courtyardCuts()` gives `boardOutline()` a footprint's
  graphics on the layer, so what makes an outline invalid makes a courtyard malformed, at the same places.
  `BoardOutline::region` keeps what the sound loops enclose whatever is wrong with the rest, which the hole checks
  compare with (`detail::courtyardRegion()`). `footprintCourtyard()`, the first closed loop, is now only a keepout's.
- Mask openings are made here for now, from pads' lands grown by the first margin that applies, graphics and text
  on the mask, and vias not tented, an unstated tenting being open, as the specification now says; zones on the mask
  make none. Step 10 should take them over.
- `ClearanceResolver::ruleBounds()` now answers for `courtyard_clearance`, `silk_clearance` and
  `solder_mask_expansion` (an `opt`), and knows what is on the silkscreen and mask if a rule gives
  `silk_clearance`.
- What courtyards and the silkscreen find is nothing to do with nets, so `drc::groupViolations()` groups it by
  none, as it does text; the tool, which named an item's net by its place among its group's, now names it alone
  when the group has none, as a pad's under silkscreen.
- `missing_courtyard` defaults to ignore, but is counted, so the tool's fixtures each gain an ignored result or
  two, and the plumbing tests set it aside with connectivity's findings, as their footprints have no courtyards.
  The new fixture is `drc_footprints.kicad_pcb`. `TestDesignRulesPerformance.cpp` holds these checks to about
  0.1 s for 1,600 footprints, each compared with its neighbour, its outline and its pads.
- Silk is compared with copper and the other layers that are not silkscreen or mask only under a `silk_clearance`
  rule matching that layer: with none, they are not compared, not held to touching, so silk crossing a track or a
  pour reports nothing by default. The first reading of the answers compared them at 0, which flagged every such
  crossing on real boards. A board with no such rule does not even look for them.

## 10. Solder mask and paste

Mask openings from pads/shapes with `solder_mask_expansion` and project
margins, `solder_mask_sliver`, `bridged_mask` (mask openings bridging
different nets), paste margins.

As it came out, in `src/BoardMaskRules.cpp`, its conventions listed under "checking design rules" in
`Board.hpp`:

- There is one check, `solder_mask_bridge`, as the specification has `solder_mask_sliver` only as another
  name for it, and every finding is a bridge of two items: no web of mask is reported apart. Bridges are
  grouped by their nets, and their markers keep no layer.
- `drc-mask-request.md`, `drc-mask-followup-request.md` and `drc-mask-last-request.md` asked what the
  specification's one paragraph left open, and `Design Rule Checking.md`, `PCB File Format.md` and
  `Project File Format.md` now answer it. Those answers changed the first three versions throughout. A pad's,
  via's or outer copper's opening reaching another item's copper is a bridge whatever the width. Two such
  openings are compared only under the board's `solder_mask_min_width`: meeting, or nearer than it, unless both
  are on one net, an item with no net sharing none; a `solder_mask_sliver` rule is not consulted, and a legacy
  project's settings are no fallback. A simple aperture of the mask alone is compared with no other opening, but
  joins each two items of two named nets it reaches, pads through their openings included. A bridge measures nothing. `bridged_mask` only suppresses. Any `solder_mask_expansion` rule decides every
  pad's and exposed copper's margin, 0 where none selects it, a via takes the board's alone, and a zone's stored fill on the mask is an opening,
  for `silk_mask_clearance` too. A short is no waiver. `bridged_mask` is tested on the mask for an opening and
  on the outer copper for copper reached, a footprint's allowance counts only through one item of a pair, a
  simple aperture keeps one track of what it collects and reports each two items of two nets it joins, and a
  run reports at most 199 bridges, the back's first, then by UUIDs and position, saying nothing of the rest. `ClearanceResolver::ruleSelecting()` takes a layer for this.
- Outer copper can show through the mask: a track, routed arc or graphic whose `layers` are its copper layer and
  its side's mask, with an optional `solder_mask_margin`, as `PCB File Format.md` now documents. The reader kept
  that form verbatim before, leaving the item on no layer at all, so on no copper either; `SegmentItem`,
  `TrackArcItem` and `ShapeItem` now have `maskLayer` and `solderMaskMargin`, read, written and flipped with
  their side, and an inner layer or the other side's mask is refused. Their openings are grown from their copper,
  so the spatial index and the other checks of mask layers do not take them for material there.
- The board's `setup` has `solder_mask_to_copper_clearance` now, which the format documents, read and written.
- `MaskChecks` is the tenth family. It draws its own openings and outer copper in `checkRest()`, as the silkscreen
  does, since it needs a mask layer and a copper layer together. What makes the openings moved from
  `SilkscreenChecks` to `Detail/DesignRules.hpp` (`maskOpenings()`, `viaOpenings()`, `maskMargin()`,
  `boardMaskMargin()`, `widestMaskMargin()`, `tented()`, `opensMask()`, `exposedMaskOf()`), as step 9 said it
  should, and both families use it.
- It departs from the specification on purpose, as `connection_width` and `physical_clearance` do: it says to
  flatten the mask at `rules.max_error`, but this library keeps curves exact, so openings are copper offset by
  margins as BReps, their arcs kept, and what is measured between them is exact. A test holds two round openings
  on a 3-4-5 diagonal to 1e-9 mm of their true distance.
- `ClearanceResolver` knows `bridged_mask` rules, and what is on the mask if a rule gives one.
- Paste margins take part in no check, as the specification now says, so nothing here makes paste openings.
- The new fixture is `drc_mask.kicad_pcb`: openings meeting, and openings nearer than the board's least web.
  `TestDesignRulesPerformance.cpp` holds the check to about 0.4 s for 1,600 cells of four pads, a via not tented and
  two tracks on a filled plane, every pair of neighbouring openings measured. `TestDesignRules.cpp`'s example of a
  check not implemented is now `length_out_of_range`, where it was `solder_mask_bridge`.

## 11. Routing-length checks

`length`, `skew` (incl. `within_diff_pairs`), `via_count`, `diff_pair_gap`,
`diff_pair_uncoupled`, `net_chain_length`, `stub_length`, honouring
`use_height_for_length_calcs`. Creepage and `return_path` here or as a
follow-up if they prove large.

As it came out, in `src/BoardLengthRules.cpp`, its conventions listed under "checking design rules" in
`Board.hpp`:

- `length` and `net_chain_length` report as `length_out_of_range`, `via_count` as `too_many_vias`, `skew` as
  `skew_out_of_range`, `diff_pair_gap` as `diff_pair_gap_out_of_range`, `diff_pair_uncoupled` as
  `diff_pair_uncoupled_length_too_long`, `stub_length` as `net_chain_stub_length` and `return_path` as
  `net_chain_return_path`; and `missing_tuning_profile` is checked too.
- `drc-length-request.md` and `drc-length-followup-request.md` asked what the specification's one paragraph left open,
  and `Design Rule Checking.md` and `PCB File Format.md` now answer most of it. Those answers changed almost all of the
  first versions: a rule measures the route it selects, each item going to the last rule selecting it on its
  representative layer, pads included with their `die_length`, the part of a track in a land taken off; vias add their
  height by default, between the layers selected tracks end in their lands, a stub adding nothing; skew is against
  the longest route, which is not tested; pair names are read past trailing digits and underscores; coupling has no
  angle or reach limit, a stretch being the clipped negative piece and parted by copper on the line joining the
  nearest points; a gap's minimum is raised to the clearance the two keep, so a pair too close reports here as well as
  for clearance; working sets come from each member's own rules; and the uncoupled length is the longer net's tracks
  less what runs together within its gap, hiding its set's gap results when it passes. `drc-length-last-request.md`
  asked what that left, and its answers settled the rest: a via's declared start layer, chain topology joined only
  where coordinates coincide and made of all a chain's items, the last record deciding a net's chain, bridge and via
  delays, return paths merged from each track's, and `inNetChainClass()`. `drc-length-details-request.md` settled the
  last five details, of which only one changed anything: a stub result names its route, not its pads. Nothing is open.
- Lengths in time are measured, from the tuning profile the net class names: `Fallbacks` now carries the project's
  `tuning_profiles`. `ClearanceResolver` keeps a `length`, `skew`, `net_chain_length` or `stub_length` given in `ps`
  or `fs`, refusing one that mixes them, keeps `return_path`'s layer and net, and `selectedRule()` gives the one rule
  selecting an item on a layer, with its index, as routes are grouped by it.
- Lengths are exact: arcs along their curves, and the part of a centre line in a land where it crosses the land's edge,
  which `BRep::stretchesInside()` now finds, exactly for lines and arcs. Two arcs' gap is that of the arcs.
- Net chains are read from the `net_chains` form the board keeps verbatim (`detail::netChainsOf()`), as the format's
  model has not typed it yet; conditions' `inNetChain()` and `hasNetChain()` are evaluated from it. A chain's trunk and
  stubs come from its topology: track ends, split at T-junctions, pads, vias' layers and bridges through two-net
  footprints, a union-find of what meets and a tree between the terminal pads. Where there is no tree, the chain is
  measured as a whole, and a warning says so. `net_chain_return_path` subtracts the board's reference zones' stored
  fills, or outlines where unfilled, from each selected track's copper exactly, then merges what meets.
  `inNetChainClass()` is evaluated from the project's `net_chain_classes`.
- `missing_tuning_profile` is a violation of the project alone, with no item, location or marker, which
  `drc::MissingProfile` names; `Violation::locations` may now be empty for such a result, and `ViolationOrder`, the
  JSON, the report file and the tool allow for it.
- `LengthChecks` is the eleventh family. It joins the layer loop, as it needs the copper of lands, of pads that may hold
  vias, and of what may lie across two pieces of a pair, and does the rest in `checkRest()`. `sourceOf()` for a
  clearance moved to `Detail/DesignRules.hpp` for it, and `principalLayer()` from the standalone checks.
- `ClearanceResolver` now evaluates `inDiffPair()` and `isCoupledDiffPair()`, the latter of `AB` too, so clearance rules
  using them now select what they say.
- `net_chain_tuning_profiles` and creepage need generated data.
- `Tests/Data/drc.kicad_pcb`'s USB pair, 0.1 mm apart under a 0.2 mm clearance, now also reports its gap, twice. The new
  fixture is `drc_lengths.kicad_pcb`, with its rules: a pair whose negative net fans out early, so that its far stretch
  faces the other net 2.2 mm off and is still tested, and a net through four vias. `TestDesignRulesPerformance.cpp`
  holds these checks to about 0.07 s for 1,600 pairs of straights and concentric arcs, where pieces further apart have
  the other net between, and `TestDesignRuleLengths.cpp` a chain's trunk, T-junction stub, bridge, fallback and return
  path.

## 12. Tool integration and output (done, but for the overlay)

`qicad check` with text and JSON reports and a non-zero exit on
errors; optional overlay of violations in the PNG/PDF/SVG renderers;
README section and an end-to-end test on a sample board.

As it came out: `drc::encode()` makes the JSON and `drc::totals()` the counts, so that
other programs report alike. Its exit status tells errors (1) from a board that could
not be checked (2). `--refill-zones` asks the `DesignRules` job, whose report is
labelled as having filled first, and a run without it measures the stored fills, as
KiCad's own check does. Its summary says how many checks ran, so that no errors is not
mistaken for a board passing everything. Violations of one check between the same
nets are grouped (`drc::groupViolations()`), even just the one, sorted by layer in the
board's order and then by x and y, and nets are named in full once, less the path they
share, and by their last component after that. On a terminal, labels are coloured, and
net and layer names bold, on their colours where they have them. The fixtures are
`Tests/Data/drc.kicad_pcb`,
with its project and rules, and `drc_clean.kicad_pcb`. Violations are not drawn yet.
