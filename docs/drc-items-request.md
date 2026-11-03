# Request: questions on checking items one at a time

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them. What they leave is in
`drc-items-followup-request.md`.

We have added `track_width`, `track_segment_length`, `track_angle`, `text_height`, `text_thickness`,
`items_not_allowed`, `assertion_failure`, `via_dangling` and `connection_width`, from
`Design Rule Checking.md`, `Design Rules File Format.md`, `Project File Format.md` and
`PCB File Format.md`. The specification says much less of these than of the checks before them. Where
it is silent we chose a convention of our own, and these are what we chose.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Each question says what we do now, so "yes" is enough where that is right. Q1, Q2 and Q18 change
what real boards report the most, so please take them first; Q18 is the one we had least to go on.

## Where the documents disagree

**Q1. Do `rules.min_text_height` and `rules.min_text_thickness` require anything?**
`Project File Format.md` lists them as "Implicit DRC minimum", for "Silkscreen text height" and
"Silkscreen text stroke thickness". The resolution table in `Design Rule Checking.md` gives `text_height`
and `text_thickness` "custom rule" and "no requirement when absent". `silk_clearance` and
`min_silk_clearance` are in the same position, for a later step.
*Now: where no rule is selected the project's limit is the minimum, for text on `F.SilkS` and `B.SilkS`
only. On other layers only a rule requires anything. A selected rule replaces the limit.*

**Q2. Does `rules.min_connection` require anything, and what is "pad/local override" here?**
`Project File Format.md` has `min_connection` as "Zone connection width". The resolution table has
`thermal_relief_gap`, `thermal_spoke_width` and `connection_width` under "pad/local override; custom rule;
footprint inheritance; zone setting" and "no separate project floor". We find no pad, footprint or zone
member that is a connection width, only the thermal ones.
*Now: a selected rule's `min`, and else `min_connection`, read as "no floor" meaning that it does not sit
under a rule. Nothing from the pad, footprint or zone. A limit of 0 or less requires nothing.*

**Q3. May an assertion be evaluated from the file alone?**
"Creepage, return path, ... assertions, and unresolved variables need generated objects, expansion, or
external schematic/library context. A file-only implementation must expose these as
unsupported/context-required." Yet `Design Rules File Format.md` gives an assertion's meaning completely
for what its expression can see, and much of that is in the file.
*Now: evaluated, unless its expression calls a function this library cannot evaluate (see Q12). Such a
rule is not tested and `Report::warnings` names it. If no assertion can be tested, `Report::skipped` lists
`assertion_failure` as needing generated data.*

## Tracks

**Q4. How exactly are widths and lengths compared?**
*Now: on the nanometre grid with no epsilon, as hole sizes and annular widths are, so exactly the bound
passes. A segment's length is between its ends, and a routed arc's along its centre line. Each is tested on
the track's own layer. A track breaking both `min` and `max` reports the `min`, as `hole_size` says.*

**Q5. What is `track_width`'s marker?**
It is listed as pair-capable, but it measures one track, and it has no row among the stable roles.
*Now: the track alone, at its stored position, under a rule tested with the track as `A` and no `B`. The
same for `track_segment_length`. A routed arc's stored position we take to be its mid point, as
`copper_edge_clearance`'s marker does; please confirm, as "Stored position" lists only graphics' arcs.*

**Q6. What is the angle `track_angle` measures?**
"Angle between connected track segments." Is a straight run 180° or 0°?
*Now: the angle between the two tracks where they meet: 180° running straight on, 90° at a right-angle turn
and 0° doubling back. A `min` therefore forbids sharp corners. An arc is taken along its tangent at that end.*

**Q7. Which tracks are "connected" for `track_angle`?**
(a) Must their ends coincide exactly, or within a tolerance?
(b) Does one ending part way along another (a T) count?
(c) Three or more ending at one place?
(d) Tracks ending at a via or pad centre, where the land covers the corner?
*Now: (a) on the nanometre grid, the same layer and the same net, netless with netless; (b) no; (c) each two
of them, each its own result; (d) yes, they are compared like any others. A track of no length has no angle.*

**Q8. What is `track_angle`'s marker?**
"Scanned track or routed arc, then connected track or arc", scan order unstable.
*Now: the two UUIDs ascending, as your fallback says, at the place they meet.*

## Text

**Q9. Which items have a text size?**
"Text and text-box height", where other checks list fields and tables at length.
*Now: board text and text boxes, footprint text and fields, and table cells, on any layer. Not a dimension's
text or a barcode's. Hidden footprint text, and text that is empty or all white space once its variables
are expanded, are skipped.*

**Q10. What does `text_thickness` measure?**
*Now: the effective pen as `PCB File Format.md` defines it for dimensions: an explicit thickness, or an
eighth of the width (a fifth if bold), held to a quarter of the smaller of width and height. The model holds
a bold stroke font's rendered width, so its 1.6 is already in that. Outline faces, any but a missing face, `KiCad Font` and `Default Font`, have
no pen and are not measured. Should it instead be the stored `thickness` alone, and what is measured
when that is absent?*

**Q11. Is text in a scaled footprint measured as drawn?**
*Now: yes: height by the y scale, thickness by the mean of the two scales, as drawing does.*

## Rules: `disallow` and `assertion`

**Q12. Which functions must a `disallow` or assertion evaluate?**
`disallow` is mostly used with an area or a courtyard: `A.intersectsArea('x')`, `A.insideCourtyard('U1')`.
This library does not yet evaluate those, or the differential-pair and net-chain functions, `fromTo` or
`isStackedVia`. This is ours to do rather than a question, but please say if the specification should list
what "unsupported/context-required" covers among them.
*Now: in a condition they are false with a warning, so such a rule selects nothing. In an assertion's
expression, see Q3.*

**Q13. Which items does a rule's `disallow` name?**
(a) `text`: we take in text boxes, footprint text, fields, tables, table cells and dimensions, but not hidden
footprint text.
(b) `graphic`: shapes and barcodes.
(c) `hole`: the drill of any via or pad, plated or not.
(d) `zone`: copper zones, not rule areas.
(e) One item listed by several kinds, such as a via by `via` and `hole`?
*Now: as listed, and (e) one result, by its narrowest kind: `through_via` before `via` before `hole`.*

**Q14. Does a later matching `disallow` replace an earlier one?**
"Each later matching rule replaces the corresponding value." With `disallow` the kinds are the value, so one
reading is that a later rule listing `track` lifts an earlier rule's ban on `via`.
*Now: no. A rule that does not list a kind says nothing of it. Of those that do, the last matching one
decides the severity.*

**Q15. How many results for one item, and on what layer?**
*Now: one, whichever of its layers the rule selects it on, so a rule on `via` reports each via once. It is
tested on each copper layer it is on, or else the one layer it is placed on. The location names that layer
for an item on one layer, and none for a via, pad or zone. The marker is the item alone at its stored
position: a footprint's its own, and a zone's its first outline corner.*

**Q16. How are assertions applied?**
(a) Which items?
(b) Is a property the item does not have a failure? `A.Via_Type == 'Through'`, unconditional, is false of a
track, as any comparison with undefined is.
(c) Do several matching rules' assertions all apply?
(d) Which results and markers?
*Now: (a) those of Q13, kinds aside, so not rule areas, hidden footprint text, groups, reference images,
points or generators, which we have no subject for; (b) yes: a rule should select with its condition;
(c) yes, each its own result, once for an item, failing on any layer it is selected on; (d) the item alone at
its stored position. `FailedAssertion` holds the expression. An empty expression holds of anything.*

## Keepouts

**Q17. What exactly does a keepout's policy compare?**
"Keepouts apply their disallow policy to copper, routing, and placement as specified by the area."
(a) What is the item's body? Is a track its width, or its centre line?
(b) Is the area's boundary in it? A rule area "has no implicit clearance" and is "at its exact outline", but
nothing says whether touching it counts.
(c) On which layers? `(layers "*.Cu")` and `F&B.Cu` we expand. Layers not copper we ignore.
(d) A via with its land taken off on a layer of the keepout?
(e) `copperpour`: is that a stored fill, as filling leaves none there, or a zone's outline?
(f) `footprints`: is that its courtyard, its pads, or anything of it? On what sides?
(g) A keepout held in a footprint: does it apply to that footprint's own items?
(h) Results, roles and marker?
*Now: (a) its copper as on the layer, width included; (b) no: sharing area is what counts, so a body touching
the outline passes; (c) as said; (d) its drill stands for it, as for `copper_edge_clearance`; (e) its stored
fill, not its outline; (f) the area of its courtyard on its own side, or with none, what it has on that copper
layer, if the keepout lists that side; (g) no: its pads, fill and the footprint itself are exempt, not what
comes from outside; (h) one for each item on each layer, the two UUIDs ascending as the fallback says, at the
least grid point of the overlap. `DisallowedKind` says which policy, with `zone` for `copperpour`.*

## Connections

**Q18. What is `connection_width`?**
"Width of a pad-to-zone connection." The marker table has "Contributing copper items" and "narrow-width
collectors", and "Zone-width analysis has further approximation allowance". That suggests something broader
than we can derive, such as narrow places anywhere in a net's copper. We would much rather be told.
(a) Which items, and is it only pads?
(b) What is measured: where the copper meets the pad, or the narrowest neck on the way?
(c) A pad with several spokes: each spoke, or their sum?
(d) How many results, and what is the "approximation allowance"?
*Now: (a) each pad on a net, with each stored fill of that net overlapping its box, on each copper layer; no
vias or tracks. (b) Each stretch of the land's outer edge that the fill reaches is one connection, as wide as
that stretch is long along the edge, found just outside the land. A spoke meeting a side square-on measures its
width. One crossing a curve or corner measures a little more, as we follow the edge. A land in the fill all round
is one long connection, so passes. No neck further away is looked for. (c) Each; the narrowest is what counts.
(d) One for a pad, fill and layer, the two UUIDs ascending, at the least grid point of the narrowest; and a pad
passing at `required - drc_epsilon`.*

## Vias

**Q19. What connects a via for `via_dangling`?**
"A via connected on zero or one layer", and "Connectivity is per-layer overlapping copper area. Tracks, arcs,
flashed vias, flashed pad lands, and final filled zones can connect."
(a) Must that copper be on the via's own net? The paragraph does not say so, and copper of another net that
overlaps is connected in the sense of a short.
(b) A netless via and netless copper?
(c) Are vias with `free` exempt, as stitching often is?
*Now: (a) yes; (b) they connect, as both have the empty net; (c) no, nothing is exempt. Copper graphics do
not connect, not being listed. The marker is the via alone at its position, on no layer.*

**Q20. What does a `(constraint via_dangling)` rule do?**
It is a "presence constraint", and the check also has a `rule_severities` key that defaults to warning.
*Now: the check runs whether or not a rule gives it. The last rule giving it that selects a via decides the
severity of that via's result, and otherwise does nothing.*
