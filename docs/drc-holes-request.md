# Request: questions on checking holes

**Answered.** The answers are in `Design Rule Checking.md`, `Project File Format.md` and
`Design Rules File Format.md`, and the checks follow them. What they leave is in
`drc-holes-followup-request.md`.

We have added `hole_clearance`, `physical_hole_clearance`, `hole_to_hole`,
`holes_co_located`, `drill_out_of_range`, `microvia_drill_out_of_range`,
`hole_aspect_ratio`, `annular_width`, `via_diameter` and `microvia_stack_depth`, from
`Design Rule Checking.md` and `Design Rules File Format.md`. Where those are silent we
chose a convention of our own, and these are what we chose.

Please answer each numbered question, and add the answers to the relevant document in
its existing style. Each question says what we do now, so "yes" is enough where that
is right. Q1 and Q2 change what real boards report the most, so please take them first.

## What sets a requirement

**Q1. What does a net class's routing value require?**
The resolution table gives `via_diameter` and `hole_size` the fallback "applicable
net-class routing value", then "no requirement when absent". Net classes have
`via_diameter`, `via_drill`, `microvia_diameter` and `microvia_drill`. Is a value a
minimum that a via smaller than it breaks, as a board with a few locally smaller vias
would then fail? Or is it what the router aims for, an `opt`, requiring nothing?
*Now: a minimum, on vias only, for a via no custom rule holds; a net class without one
falls back on Default's. `annular_width` and `hole_aspect_ratio` have no such member, so
no such fallback. Any matching custom rule, even one stating only `max`, replaces it.*

**Q2. Which project limits are there for these checks?**
`Project File Format.md` says `rules` holds limits "whose names begin with `min_`" and
names three: `min_clearance`, `min_hole_clearance` and `min_copper_edge_clearance`. The
resolution table gives no project limit for `via_diameter`, `hole_size` or
`annular_width`, and `hole_to_hole` has no row at all. Please list every `rules.min_*`
member, what each limits, and for each whether it is a fallback beneath custom rules
or a floor under them. Please include separate limits for microvias if there are any.
*Now: we read only `min_hole_clearance`. So `hole_to_hole` holds only under a custom
rule, and a limit stored in a project under any other name does nothing.*

**Q3. What is the "local operation" in the `hole_clearance` row?**
The table gives "custom rule; local operation". Nothing else mentions one.
*Now: ignored: a custom rule, then `rules.min_hole_clearance`, then 0.25 mm.*

## Hole clearance

**Q4. What exactly does a hole keep clear of?**
"Hole clearance compares a primary drill against other-net copper." Please confirm:
(a) that copper is tracks, routed arcs, vias, pads, stored fills, graphics and barcodes,
but not text, text boxes, dimensions or tables, as for clearance;
(b) a hole with no net, such as a mounting hole, and copper with a net are compared;
(c) a hole with no net and copper with no net are not, as for clearance;
(d) two pads of one net tie's group, or a pad of one and a copper shape of its
footprint, are not compared, but nothing else about a net tie exempts a hole.
*Now: all four.*

**Q5. How far does `physical_hole_clearance` reach?**
`Design Rules File Format.md` says "from a round drilled hole", yet `PCB File Format.md`
says a fill's gap round a slotted pad drill takes it as well. It also says
`physical_clearance` includes non-copper layers, and nothing of this one.
*Now: slots are compared as well as round holes, against all copper on the copper layers
the hole goes through, whatever the nets, text included, but not the hole's own item's
land. There is no requirement without a rule, as a fallback of 0 passes anything.*

**Q6. Do backdrills, tertiary drills or post-machining take part in any of this?**
`PCB File Format.md` says they "are relevant to physical-clearance operations", and
says no more. `Design Rule Checking.md` says hole clearance compares a *primary* drill,
and hole-to-hole "physical drill shapes".
*Now: primary drills alone, in every check, and a backdrilled via's depth for its aspect
ratio is its whole span.*

## Hole to hole

**Q7. Are holes compared if they do not share a layer, or share just one?**
Coaxial stacked microvias, F.Cu to In1.Cu and In1.Cu to In2.Cu, have one centre, so
would each stack report `holes_co_located`.
*Now: two holes are compared only if they share more than one copper layer, that is,
some depth of the board. On a board of one copper layer, always.*

**Q8. What makes centres "exact", and what if `holes_co_located` is off?**
*Now: equal on the nanometre grid. A pair's marker is the shared centre, with no
measurement. If a tool asks only for `hole_to_hole`, leaving `holes_co_located` out of
what runs, such a pair reports as too close at 0 mm. At `ignore` it is still run, so does
not.*

## Rules on a hole, which is on many layers

**Q9. How does a layer-specific rule apply to something going through several layers?**
A hole has one size and one position, but `hole_size`, `hole_aspect_ratio`,
`microvia_stack_depth` and `hole_to_hole` rules may have a `layer` clause or use `L`.
*Now: the rule is evaluated on each copper layer the hole goes through (for a pair, each
they share), and the tightest bound holds. One result, with no layer. So a hole answers
to a rule on any layer it passes.*

**Q10. How many results does one via's wrong diameter make?**
"A multi-layer item may correctly yield one result per offending layer", but a plain
through via with one diameter would then report once for each layer of the board.
*Now: one result for each distinct measurement against each distinct bound on an item,
whose locations name layers only if some of its flashed lands are not at fault. The
marker holds no layer either way, so one exclusion covers them.*

**Q11. If one hole breaks both bounds, how many results?**
An oval's minor diameter may be under `min` and its major over `max`. Both would have
the same marker, so as we read it the same identity.
*Now: one, for the `min`.*

## Lands

**Q12. What does `annular_width` measure, and of what?**
`Design Rules File Format.md` says "Via annular-ring width", but the severity table has
it under "Pad/via geometry".
*Now: vias and plated through-hole pads, on each layer the land is flashed, but not
non-plated or SMD pads. A via's is half its diameter less its drill's. A pad's is the
narrowest distance from its hole to the edge of its land there, counting any gap inside a
custom land as an edge; a `max` tests the same narrowest distance. A hole reaching the
edge, or off the land, or a drill as wide as the land, measures 0.*

**Q13. Is a removed land exempt?**
"Padstack checks use the effective layer's actual land, drill, offset, and flash state."
*Now: `via_diameter` and `annular_width` skip a layer where layer removal took the land,
by the same test `copperShapes()` uses. Hole checks do not, as the hole is still there.*

## Aspect ratio

**Q14. How deep is a plated hole, and how wide?**
"Plated-hole depth divided by drill diameter."
(a) Is depth the stackup's thickness, or `general.thickness`, where they differ?
(b) Does it run from the outer face of each end layer's copper, or to the near face of
the far one, as a blind via's plating does?
(c) For an oval, which diameter?
(d) With neither stackup nor thickness, is the check unavailable, as we read "must not
invent a fabrication stack"?
*Now: (a) the stackup first, and `general.thickness` only for a hole through the whole
stack; (b) everything the stackup lists from the start copper to the end copper, both
included; (c) the minor; (d) yes: `Report::skipped` says it needs a stackup if no hole's
depth could be told, and `Report::warnings` counts them if only some could.*

## Microvias

**Q15. What is a stack, for `microvia_stack_depth`?**
"Number of stacked microvias", and `isStackedVia()` is "the corresponding via
classification". A `generated` `via_stack` record owns `stacked` or `staggered` hops.
(a) Are stacked vias those on one axis whose spans meet, whether or not a `via_stack`
owns them?
(b) Do only `micro` vias count, and not blind ones?
(c) Does a staggered stack count? We would think not, as it is not stacked.
(d) Is a lone microvia a stack of 1, so that `(max 1)` forbids stacking?
(e) Is one result for the stack right, all its vias its items, or one per via? Which
items and point should its marker have?
(f) Which vias does `isStackedVia()` say yes of, and does a through via on the same axis
make one stacked?
*Now: (a) yes, equal on the nanometre grid, and spans meeting or overlapping, the record
unread; (b) yes; (c) no; (d) yes; (e) one, its items in ascending UUID order, the marker
keeping the first four, at the shared centre. A rule on any member holds for the stack,
the tightest `max`. (f) `isStackedVia()` is not evaluated, and a rule using it is warned
of.*

**Q16. What do these report?**
Each has only a row in the severity table, so we have not implemented them, and they
stay in `Report::skipped`. Please say, for each, what is compared, when it fires, and
which items and point its marker has:
- `malformed_microvia_stack_span`: of a `via_stack` record against its members? Of any
  microvia spanning more than one adjacent pair of layers, or of spans that overlap?
- `microvia_stack_not_filled`: which microvia must be filled, and is it the via's
  `filling` (with its board default) or the record's `filled`?
- `microvia_crosses_core`: is it a microvia spanning a stackup dielectric of `type`
  `core`? What with no stackup?
- `padstack` ("Questionable pad/via construction"), `padstack_invalid` ("Invalid pad/via
  construction") and `through_hole_pad_without_hole`: what makes each?

## Tolerances and markers

**Q17. Do these tolerances match what you intend?**
"Native clearance checks" use the DRC epsilon of 0.0005 mm.
*Now: `hole_clearance`, `physical_hole_clearance` and `hole_to_hole` do. Sizes, diameters
and rings do not, but compare on the nanometre grid, so that rounding alone (half of 0.6
less 0.3) does not fail a value that meets its bound. Ratios have a tolerance of 1e-9.*

**Q18. Where is the marker of a violation of one hole or land?**
"Unary geometry checks normally use the affected item's location."
*Now: the hole's centre, which for a pad is its position whatever its drill's offset,
and the item's own UUID alone.*
