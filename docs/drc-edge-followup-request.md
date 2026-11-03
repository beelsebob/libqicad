# Request: what is left of checking the board's edge and physical clearance

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them. What they
leave is in `drc-edge-last-request.md`.

Thank you for the answers now in `Design Rule Checking.md` and `Design Rules File Format.md`. We
have changed the checks to follow them. Applying them left the questions below, of which Q1 to Q3
are the most pressing: Q1 is a contradiction, and Q2 and Q3 report on boards that may be fine.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Each question says what we do now, so "yes" is enough where that is right.

## What the answers leave in doubt

**Q1. Does a `text_on_edge_cuts` marker have a layer?**
"The result has that one item and the `Edge.Cuts` marker layer." But under "Each `drc_exclusions`
entry", the layer "is persisted only for `copper_sliver`, `generic_warning`, `generic_error`,
`unconnected_items`, `starved_thermal`, and a drawing-sheet `unresolved_variable` marker", and "A
marker writer must not emit ... a layer outside that set". An exclusion's identity depends on which
is right.
*Now: the result's location is on `Edge.Cuts`, and its marker has no `layer`: we take "marker layer"
to mean where the marker is displayed. If it is persisted, please add it to that list.*

**Q2. Does copper reaching the edge pass at a requirement of 0?**
"Consequently a zero requirement still reports a physical contact or crossing; it permits reaching the
edge, not crossing it." Copper whose boundary lies exactly on the edge both makes contact and reaches
it. This matters to fills: at 0 a fresh fill is clipped to the outline, so its boundary lies on the
edge wherever it reaches it, and every such zone reports.
*Now: contact reports, measuring 0, including that fill. Copper that comes any nearer than the epsilon
without touching passes, as the threshold is then 0.*

**Q3. Should a fresh fill report against `Margin`?**
Graphics on `Margin` are obstacles to this check, "intentionally broader than the Edge.Cuts-only board
region used by filling", and `PCB File Format.md` has filling keep clear only of Edge.Cuts. So a
fresh fill running up to a `Margin` graphic reports at once, and no refill can clear it.
*Now: it reports, as we read that to be intended. If not, filling should keep clear of them too.*

## Zone self-spacing

**Q4. What exactly is the internal spacing of one zone's fill?**
"It also checks the internal spacing of one zone's stored fill", with "its own epsilon-aware line-chain
test". Nothing else says what this compares.
(a) What is compared with what? Are the separate outlines of a fill compared with each other? Is one
outline compared with itself, as "line-chain" may suggest? If so, how are neighbouring stretches of one
curve told from a narrow slit, since a fill's boundary around a small hole comes close to itself
everywhere, the more so once flattened?
(b) Across what? Two places either side of a narrow neck of copper are close, as they are across a gap.
(c) Which rule applies: that for the zone with itself as both `A` and `B`?
(d) Which identifier, items, and point does it report? How many results?
(e) Is a difference of the DRC epsilon what "epsilon-aware" means?
*Now: (a) separate loops of the stored fill on a layer are compared with each other, and a loop never
with itself, so a slit or notch in one loop is not found; (b) only across a gap: if the point midway
between them is in copper, they are not compared; (c) yes; (d) `physical_clearance`, one for each two
loops too near, of the zone alone, at the nearest point on the first with a location on each; (e) yes,
the requirement less the epsilon.*

## The outline

**Q5. What of a board with no outline at all?**
"A diagnostic may name ... the board when no source item can be identified." A board record has no
UUID in the file.
*Now: no items, its marker with an empty `items` at (0, 0), and a location on `Edge.Cuts`.*

**Q6. Where are the markers the validator places itself?**
"The native marker uses the validator's supplied position, except that a two-shape overlap is marked at
the centre of their bounding-box overlap and a separated pair at the midpoint of the nearest pair of
points."
(a) Is a "separated pair" the two shapes a run that does not close ends at? Two lines forming an L do
not close, and their nearest points are where they join, so we take the pair of points to be the run's
loose ends.
(b) One shape: a lone open line, a loop crossing itself, a loop enclosing no area?
(c) Is two shapes that touch without overlapping "a two-shape overlap", so that the centre of what may
be a line or point of overlap is used?
*Now: (a) yes, the midpoint of the loose ends; (b) the lesser of its ends, the first crossing by x and
then y, and its start; (c) yes. Marker items are UUIDs ascending, as your fallback says.*

**Q7. Are all touching contours invalid?**
"Touching, duplicate, zero-area, or otherwise non-polygonizable contours are invalid whenever the
outline builder rejects them." Our builder must decide when that is.
*Now: any two loops whose edges come within 5 nm, at a point or along an edge, nested or side by side,
are invalid, as `PCB File Format.md` has contours "mutually non-intersecting". Filling then does not
clip, as for any invalid outline.*

## Edge clearance

**Q8. What is a "work unit", and which obstacle does one report?**
"For most item kinds it stops after the first obstacle collision in a work unit; tracks and routed arcs
may continue only when the application enables reporting all track errors." First found is spatial-index
order, which we cannot reproduce.
*Now: a work unit is one item on one copper layer. It reports the obstacle it comes nearest of those it
is too near, the earliest on the board of those equally near. Tracks do the same: we offer no setting
to report all of a track's errors. All of a zone's fill on a layer is one item.*

**Q9. Which layer does a result name, and which measure?**
It is "evaluated with no physical layer argument", and duplicates of one item, obstacle and position are
suppressed. Lands of different sizes on one centre come nearest at one point of the edge, so are
duplicates of each other, though they measure differently.
*Now: the one finding has the measure of the layer it comes nearest, and names that layer in its
location, the first in the stack of those equally near. Its marker has no layer. The marker's point is
on the obstacle, the first of its two items.*

**Q10. Does a land's absence leave a hole as its body?**
Holes are tested "only insofar as [they are] already part of the item's tested effective body".
`PCB File Format.md` has a removable via or pad use "the primary drill hole as its non-flashed connection
shape", for connectivity.
*Now: that does not count here. A via or pad with no land on a layer has no copper there to test.*

**Q11. What counts as filled?**
"A filled graphic is tested as its filled effective shape." Graphics can be hatched, as well as solid.
*Now: only `solid`. A hatched shape on Edge.Cuts is its centre line, and on `Margin` what is drawn of it.
An Edge.Cuts shape that does not close has no inside to fill, such as a filled arc.*

## Positions and tables

**Q12. What is an item's "stored position"?**
`copper_outside_board` and `text_on_edge_cuts` are at it, but not all records store one.
*Now: a graphic's start, or a circle's or ellipse's centre; a dimension's first point; a table's first
cell's start; and for anything in a footprint, that on the board.*

**Q13. How does a table count?**
"Table/table cell" comes in the lists for `text_on_edge_cuts`, `edge_clearance` and `physical_clearance`.
Our items do not reach as far as cells.
*Now: a table is one item, reported once by `text_on_edge_cuts` if it or any cell is on Edge.Cuts, and
measured as one body by the others.*

## Physical clearance

**Q14. Which layers, exactly?**
`physical_clearance` holds on "silkscreen, mask, paste, adhesive, courtyard, and other physical layers".
For `physical_hole_clearance`, the list has no courtyards, though a hole "is considered for the
corresponding courtyard interaction". Which are the "other physical layers"?
*Now: `physical_clearance` adds `F.CrtYd` and `B.CrtYd` to that list and nothing else.
`physical_hole_clearance` holds on the list as it stands, and not on courtyards.*

**Q15. What is an "ordinary" zone?**
"It separately compares those items against cached fills of ordinary zones." Teardrop and thieving zones
have fills, and rule areas do not.
*Now: every zone but a rule area, here and for `edge_clearance`.*

**Q16. How exact is "exactly"?**
"A body or hole at exactly the positive required distance passes, and any smaller measured distance
reports." Curved copper is not on the nanometre grid, and the difference of two grid positions is not
exact in floating point.
*Now: anything within 1e-7 mm of it passes, for rounding alone, for both `physical_clearance` and
`physical_hole_clearance`. Our tests hold a fresh fill, written and read back, to pass at that.*
