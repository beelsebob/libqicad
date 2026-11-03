# Request: more questions on checking items one at a time

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them. Those the first answers did
not reach went on to `drc-items-last-request.md`.

Thank you for the answers now in `Design Rule Checking.md`. We have changed the checks to follow them.
Applying them left the questions below, along with those of `drc-items-request.md` that the answers did not
reach.

Please answer each numbered question, and add the answers to the relevant document in its existing style.
Each question says what we do now, so "yes" is enough where that is right. Q1 and Q2 change what real boards
report the most, so please take them first.

## `connection_width`

**Q1. Which narrow places are necks?**
"Examines narrow regions of the resulting copper polygon", and "a neck remote from a pad". We have to say what
a narrow region is, so we have said this: a span across the copper, between two stretches of its boundary not
next to each other, that run within 20° of opposite ways. The 20° is `sliver_angle_tolerance`, borrowed from
the within-fill pass. So a corner or a track's round end is none.
(a) Is that the right idea?
(b) Is a place with nothing beyond it a neck? Under `(min 0.3mm)`, a 0.2 mm track alone on its net, a 0.2 mm
wide pad, and the tip of a thin finger of fill all report, though none of them is a connection to anything.
(c) Should it be every net, or only one with a zone? A rule with no condition reports every track narrower
than it, so it overlaps `track_width`.
(d) Is netless copper left out? "Per-net" suggests it is.
*Now: (a) as said; (b) they report; (c) every net with copper on the layer; (d) left out.*

**Q2. What is a neck made of?**
"Flashed pads, flashed vias, tracks, and routed arcs."
(a) Are a land's holes kept? Kept, every via and plated pad would have a neck of its annular ring under a rule
wider than the ring, which `annular_width` already measures.
(b) May we measure exact curves? "The polygonal span it measured" suggests what is stored. We keep arcs exact,
so we measure those, as you have said is equivalent where the classification is the same.
*Now: (a) a land's holes are filled in, though a fill's own holes are kept; (b) exact.*

**Q3. What value does the "application extra-clearance allowance" have?**
The minimum is reduced by "twice the sum of the board DRC epsilon, the board geometric maximum error, and the
application extra-clearance allowance". No document gives the last.
*Now: 0, as `RuleSet::extraClearanceAllowance`, a setting of the checker. So with the default `max_error`, a
minimum is tested 0.011 mm short.*

**Q4. What do a rule's `A` and `B` stand for?**
The constraint is pair-capable, and a neck may have any number of contributors.
*Now: an item alone is tested with no `B`. Several are tested two at a time, in either order. Of those selected
the largest `min` is required, and if no rule is selected, `min_connection`.*

**Q5. Which items contribute, and how many results?**
*Now: an item contributes if it holds a point of the span: its middle, or a tenth of the way in from either end.
Narrow places less than twice the largest minimum apart going round are one result, the narrowest of them.
So a long narrow track is one result. Marker: UUIDs ascending, the first four, at the lesser end of the span.*

## `track_angle`

**Q6. Which ray does a track have through a meeting part way along it?**
"The angle made by their rays leaving the intersection." A track an intersection lies within has two.
*Now: one, toward its further end, or if neither is further, the end it is stored as ending at. So one angle
for each two tracks.*

**Q7. What does "from the board connectivity graph" add?**
*Now: both on one layer, on one net, netless with netless, and meeting: at an end they share, however else they
lie, or where their centre lines cross, an end within a nanometre of the other's centre line being on it. Lines
running along each other with no end in common have no one meeting, so no angle. Should copper that overlaps
without its centre lines meeting count? We take "geometrically intersect" to rule it out.*

**Q8. What is "inside a pad"?**
*Now: within the land of any pad on that layer, whatever its net, its edge and its hole included, the land being
as stored, whether or not it was taken off. A via does not count.*

**Q9. The table of stable roles still lists arcs.**
It says "Scanned track or routed arc, then connected track or arc", though "not routed arcs" is now said above.
*Now: we follow the newer words. Please correct the table if that is right.*

## Text

**Q10. What is "materially", for an outline face?**
"Offsetting the rendered glyph outlines by half that minimum collapses a stroke, changes a hole, or changes
glyph area materially."
(a) In which direction is the offset? Offsetting inward always loses area, so we compare with what thickening
it again restores.
(b) What is material?
(c) Is the result one with no measured value?
(d) Does a `max` test anything?
(e) A face that cannot be found?
*Now: (a) thinned by half the minimum, its counts of outer loops and holes must be the same as before; (b) thickened
again, it must not have lost more than a tenth of its area; (c) yes, none, as there is no one width; (d) no;
(e) a warning naming the face, and not tested.*

## `disallow`, assertions and keepouts

**Q11. Is hidden text disallowed, or asserted of?**
"Locked status, visibility, and hidden layers do not exempt real board geometry", but other checks skip an
invisible field, and text sizes now do too.
*Now: both skip hidden footprint text.*

**Q12. What does an assertion do with a property an item does not have?**
`A.Via_Type == 'Through'`, unconditional, is false of a track, as any comparison with undefined is.
*Now: that is a failure, so a rule should select with its condition. What "every collected board geometry item"
takes in we read as all the kinds `disallow` names, so not rule areas, groups, reference images, points or
generators.*

**Q13. Does touching a keepout count for anything but a pour?**
"Boundary touch alone is excluded from the copper-pour keepout collision by a DRC-epsilon interior deflation."
That reads as if a track touching the outline does collide.
*Now: it does not. A track, via or pad has to share area with the outline, with no epsilon either way, and a fill
with the outline drawn in by the epsilon.*

**Q14. What are a keepout's results and marker?**
"Not a UUID-sorted one-result-per-layer contract" says what they are not, and the `disallow` paragraph's "the item
alone at its stored position" may or may not reach an implicit keepout. It decides whether `items_not_allowed` can
be called stable.
*Now: one for each item on each layer, the two UUIDs ascending, at the least grid point of the overlap, marked
stable as the rule-level result is.*

**Q15. What is a keepout's body for a via, a pad and a footprint?**
Copper pours and routing are now said; these are not.
*Now: a via or pad is its copper on the layer, or its drill if its land is taken off. A footprint is the area of
its courtyard on its own side, or with none, what it has on that copper layer, if the keepout lists that side. A
keepout in a footprint does not apply to that footprint's pads or fills, as it does not to the footprint.*

## `via_dangling`

**Q16. Must what connects be on the via's own net?**
"Connectivity is per-layer overlapping copper area" does not say so, and copper of another net that overlaps is
connected in the sense of a short.
*Now: on its own net, and netless copper connects a netless via. A `free` via is not exempt, nor anything else.*

## Positions

**Q17. Where is a routed arc's "stored position"?**
`track_width` and `track_segment_length` now mark an arc at its start. "Stored position" lists only graphics' arcs,
and a routed arc also has markers by it: `copper_outside_board`, `disallow` and assertions.
*Now: its mid point, which is how the file stores it to us, in those three.*
