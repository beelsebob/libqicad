# Request: questions on checking the board's edge and physical clearance

**Answered.** The answers are in `Design Rule Checking.md` and `Design Rules File Format.md`, and
the checks follow them. What they leave is in `drc-edge-followup-request.md`.

We have added `copper_edge_clearance`, `copper_outside_board`, `invalid_outline`,
`text_on_edge_cuts` and `physical_clearance`, from `Design Rule Checking.md`,
`Design Rules File Format.md`, `Project File Format.md` and `PCB File Format.md`. Where
those are silent we chose a convention of our own, and these are what we chose.

Please answer each numbered question, and add the answers to the relevant document in
its existing style. Each question says what we do now, so "yes" is enough where that
is right. Q3, Q5 and Q12 change what real boards report the most, so please take them first.

## Copper against the edge

**Q1. What copper does `edge_clearance` compare?**
"edge_clearance compares copper and drilled/milled holes to Edge.Cuts effective geometry."
The list of effective geometry under "Run inputs and results" has no text, and `clearance`
and `hole_clearance` each say that text, text boxes, dimensions and tables do not take part.
Nothing says so of this check, though what is made of copper is as near the edge either way.
*Now: tracks, routed arcs, vias, pads, stored fills, graphics and barcodes, on the board or
in a footprint, but not text, text boxes, dimensions or tables.*

**Q2. What is "Edge.Cuts effective geometry"?**
`PCB File Format.md` says of filling that the gap is "measured from centre geometry, ignoring
the displayed stroke width". The checking document does not say that it measures the same way.
*Now: the same way, for every graphical shape on Edge.Cuts, on the board or in a footprint,
closed or not, valid outline or not. A filled shape is its outline. Nothing on `Margin` counts.*

**Q3. How do holes take part?**
(a) Which holes? "Drilled/milled holes" could mean only those with no copper, but it does not
say so. A plated hole within its land can only be nearer the edge when its land is too, so
comparing both reports one place twice over.
(b) Which shape of a hole? `hole_to_hole` takes the largest made there, and electrical hole
clearance what is there on each layer. This check is not listed under either in "Primary,
secondary/tertiary, and post-machining drills are not interchangeable".
(c) One result for a hole, or one per layer? On what layer do its rules apply?
*Now: (a) every drilled hole, plated or not, beside its land; (b) the largest made there;
(c) one result, on no layer, under the rules for the hole with no layer, so that a rule
selecting any layer the board has applies, as `hole_to_hole` does.*

**Q4. How many results does one item make?**
"A check reports the selected pair and layer" is said of clearance.
*Now: one for each Edge.Cuts shape too near, on each copper layer it has copper on, so a
through via near a corner of four separate lines on a 4-layer board makes eight, and a
`gr_rect` makes only four. The marker has no layer, so one exclusion covers those of a shape.*

**Q5. Does a requirement of 0 pass copper across the edge?**
"A required distance passes when measured distance is equal to or greater than the resolved
requirement", and copper across the edge measures 0. Yet "partial escape is edge clearance",
and it says of clearance that contact is a short whatever the requirement, which has no
counterpart here. A project with `min_copper_edge_clearance` of 0, or the legacy -0.01 with
strokes of no width, may mean that copper may run up to the edge, not over it.
*Now: it passes. With 0 or less required, nothing is reported of an item partly outside.*

**Q6. What is the marker of `copper_edge_clearance`?**
It is not in the table of stable roles.
*Now: as `clearance`: the item and the shape, UUIDs ascending, at the nearest point on the
first, or for a crossing the first point on the grid where they cross by x and then y; so
we list it as stable in its items and not its point. A shape wholly inside copper, with
no boundaries to cross, has its marker at the start of that shape's loop. An Edge.Cuts shape
with no UUID is left out, as the fallback says of any item.*

**Q7. Does the application DRC epsilon apply?**
"Native clearance checks additionally use an application DRC epsilon." Only `hole_clearance`,
`hole_to_hole` and `physical_hole_clearance` are spoken of one by one.
*Now: yes. It is what lets a fresh fill pass, cut back to exactly the clearance.*

## Copper outside the board

**Q8. What is "entirely outside"?**
(a) Is that sharing no area with the board, so that copper touching the edge from outside is
outside?
(b) Is copper inside a cutout outside, as a loop inside the outline is not board?
(c) Is copper with the whole board inside a hole of its own outside?
*Now: yes to all three. Copper over the whole board is not.*

**Q9. Of what, and how many results?**
(a) What takes part?
(b) A fill's stored polygons may be some inside and some outside. Is each its own item here,
so that a stale island is reported?
(c) How many results for an item on several layers?
(d) "Copper entirely outside valid outline reports copper_outside_board; partial escape is edge
clearance." Is copper close by outside, within the clearance of the edge, reported as both, or
is this one in place of the other?
(e) Which items and point does its marker have?
(f) A hole outside the board with no copper is reported by nothing: is that right?
(g) With an invalid outline, or none, "do not clip against a partial outline". Should
`Report::skipped` say this check could not run? It has no such reason at present.
*Now: (a) as Q1; (b) no, all of a zone's fill on the layer counts as one, so a stale island
only reports if it is near an edge; (c) one per layer, one marker; (d) in place of it, unless
`copper_outside_board` is not being run or is at `ignore`, as `holes_co_located` does for
`hole_to_hole`; (e) the item alone, at the position of a via, pad or track, or for a graphic or
fill at its least point on the nanometre grid; (f) yes; (g) no: it runs and finds nothing.*

## Outline

**Q10. What does `invalid_outline` report, exactly?**
"Open, self-crossing, overlapping, or non-polygonizable loops report invalid_outline." The
marker table says "the two outline items selected by the outline check", unstable.
(a) Is a board with no Edge.Cuts shapes at all invalid? This is usual of a board being started.
(b) One result for the board, or one for each fault?
(c) An open run: which items, where? The shapes at its ends may be one shape, or two.
(d) A single shape with a fault: the marker has one item?
(e) Loops touching at a point or along an edge, without crossing: `PCB File Format.md` says
"non-self-intersecting and mutually non-intersecting". Is touching intersecting?
(f) One loop drawn twice?
*Now: (a) no result; (b) one for each: each run that does not close, each loop crossing itself
or enclosing no area, and each two loops that cross; (c) the shapes at its two ends, with a
location at each end, and the marker at the lesser; (d) yes; (e) not a fault; (f) a fault, as
its second drawing would otherwise cut away its first. Marker items are UUIDs ascending. Where
shapes cross, the point is the first where they meet by x and then y; one that encloses no
area and crosses nothing has its start.*

**Q11. What does `text_on_edge_cuts` report?**
It has only a row in the severity table, "disallow area / Edge.Cuts content", and a persisted
identifier. It is in no step of our plan, but says no more of what it covers than the name.
*Now: board text, text boxes, and footprint text and fields, on Edge.Cuts and not hidden; not
dimensions or tables. The item alone, at its position.*

## Physical clearance

**Q12. Is anything excused from `physical_clearance`?**
"Physical separation between items, irrespective of net." `PCB File Format.md` has a matching
rule break even a same-net connection, for a track, routed arc or via, so we take the words as
they stand. But it says that "a same-net pad connected solidly or thermally is not knocked back
by `physical_clearance`", so a fresh fill under a rule matching such a pad and its zone is always
reported, at 0.
Should any of these be excused?
(a) a pad and a fill connected to it;
(b) two segments of a track, or a track and the pad or via it ends on;
(c) a net tie's items, which clearance excuses;
(d) pads of one footprint with one number, which `hole_clearance` treats as one pad;
(e) two items of one footprint, such as its silkscreen.
*Now: none are, so a rule with no condition reports every connection on the board, at 0.*

**Q13. What takes part, and where?**
We have this only by way of `physical_hole_clearance`, which "uses the physical-layer scope of
the ordinary physical-clearance check", and whose participants include text.
(a) On copper, is that every copper-layer item: tracks, routed arcs, vias, pads, stored fills,
graphics, barcodes, text, text boxes, dimensions and tables?
(b) On silkscreen, mask, paste and adhesive, is it the graphics, barcodes, text, text boxes,
dimensions and tables placed there, and not pad apertures or zones, as that paragraph says of a
hole's other participant?
(c) Is a fill compared with another zone's fill, and with text?
*Now: yes to all three.*

**Q14. Does it compare holes?**
"Electrical hole clearance and physical clearance use an enlarged hole on a layer affected by
backdrilling or post-machining", and `PCB File Format.md` has drill diameters "relevant to
physical-clearance operations".
*Now: we take these to mean `physical_hole_clearance`, and `physical_clearance` compares only
what is listed under Q13, not holes.*

**Q15. Does the application DRC epsilon apply to it?**
"The physical-hole comparison does not make that electrical-epsilon adjustment", of
`physical_hole_clearance`. Nothing says so of this one, which reports as `clearance` does and
which zone filling also keeps. A fresh fill cut back to exactly the distance has to be able to
pass.
*Now: it applies, as to `clearance`, though not to `physical_hole_clearance`.*
