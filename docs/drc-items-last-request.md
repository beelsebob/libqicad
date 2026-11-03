# Request: last questions on checking items one at a time

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them. What they leave is in
`drc-items-final-request.md`.

Thank you for the answers now in `Design Rule Checking.md`. We have changed the checks to follow them. Applying
them left the first six questions below. The rest are from `drc-items-followup-request.md`, which the answers did
not reach.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right. Q1 changes what real boards report the most,
so please take it first.

## `connection_width`

**Q1. Does a span between two loops of the boundary count?**
"The candidate span must divide the polygon into two substantial regions", and "final zone-fill holes remain
holes". A span from one hole to another, or from a hole to the outer edge, divides nothing on its own, as copper
still runs round the hole. So by those words these are never results:
(a) a thin web between the clearances of two vias in a plane;
(b) a thermal spoke of a pad with two or more spokes, as there is a separate hole between each two, so that the
narrowest spokes of an ordinary thermal relief report nothing;
(c) a narrow strip with a hole in it, whose two spans each side of the hole only divide it together.
`Design Rules File Format.md` still says of this constraint "Width of a pad-to-zone connection", which (b) would
hardly be. If the collector works on a polygon with its holes joined to the outline, then one loop is all there is,
and these would be results. What are a span's two sides then?
*Now: both corners must be on one loop, so none of these report.*

**Q2. What is the tolerance of the "collector's high-definition polygons"?**
Curves "must use equivalent polygonization". Whether a span is found depends on where the corners fall.
*Now: chords within `rules.max_error`, with their corners on the curves, on each net's copper once joined.*

**Q3. Which contributors come first?**
"The first two contributing objects returned by its spatial collectors" has no order in a file.
*Now: the holders by UUID ascending, then as on the board, as your fallback says of an unstable marker: an item
holds the span if it holds its middle, or a point a tenth of the way in from either end. One holding it alone is
tested with no `B`. No selected rule leaves `min_connection`, and one with no `min` requires nothing.*

**Q4. How many results does a neck make?**
Corners are all a span can start from, so a strip between two wide places has a span at each end, and two concave
curves facing each other have a span for every pair of corners along them.
*Now: each span too narrow is its own result, narrowest first, leaving out any whose middle is less than twice the
tested width from one already reported. So a track between two pads reports at both ends, and two facing curves once.*

**Q5. What are "ordinary zones" here?**
Physical clearance says "every non-rule-area zone, including teardrop and thieving zones", and this says ordinary.
*Now: every non-rule-area zone. A thieving zone's dots count as netless copper, and a teardrop on its net.*

## `track_angle`

**Q6. What is the "special native reduction"?**
"An intersection lying in the interior of either segment invokes a special native reduction for angles above 90
degrees."
*Now: such an angle is taken from 180, so a crossing or T measures the acute angle between its lines, or 90.*

**Q7. What does "KiCad's layer pad lookup" find?**
*Now: any pad with a land on that layer containing the place, whatever its net, its edge and hole included, the land
being as stored, whether or not it was taken off.*

**Q8. The table of stable roles still lists arcs.**
It says "Scanned track or routed arc, then connected track or arc", though "not routed arcs" is said above.
*Now: we follow the newer words. Please correct the table if that is right.*

## Assertions and keepouts

**Q9. What does an assertion do with a property an item does not have?**
`A.Via_Type == 'Through'`, unconditional, is false of a track, as any comparison with undefined is.
*Now: that is a failure, so a rule should select with its condition. What "every collected board geometry item"
takes in we read as all the kinds `disallow` names, so not rule areas, groups, reference images, points or
generators.*

**Q10. Does touching a keepout count for anything but a pour?**
"Boundary touch alone is excluded from the copper-pour keepout collision by a DRC-epsilon interior deflation." That
reads as if a track touching the outline does collide.
*Now: it does not. A track, via or pad has to share area with the outline, with no epsilon either way, and a fill
with the outline drawn in by the epsilon.*

**Q11. What are a keepout's results and marker?**
"Not a UUID-sorted one-result-per-layer contract" says what they are not, and the `disallow` paragraph's "the item
alone at its stored position" may or may not reach an implicit keepout. It decides whether `items_not_allowed` can
be called stable.
*Now: one for each item on each layer, the two UUIDs ascending, at the least grid point of the overlap, marked
stable as the rule-level result is.*

**Q12. What is a keepout's body for a via, a pad and a footprint?**
Copper pours and routing are now said; these are not.
*Now: a via or pad is its copper on the layer, or its drill if its land is taken off. A footprint is the area of its
courtyard on its own side, or with none, what it has on that copper layer, if the keepout lists that side. A keepout
in a footprint does not apply to that footprint's pads or fills, as it does not to the footprint.*

## `via_dangling`

**Q13. Must what connects be on the via's own net?**
"Connectivity is per-layer overlapping copper area" does not say so, and copper of another net that overlaps is
connected in the sense of a short.
*Now: on its own net, and netless copper connects a netless via. A `free` via is not exempt, nor anything else.*

## Positions

**Q14. Where is a routed arc's "stored position"?**
`track_width` and `track_segment_length` now mark an arc at its start. "Stored position" lists only graphics' arcs,
and a routed arc also has markers by it: `copper_outside_board`, `disallow` and assertions.
*Now: its mid point, which is how the file stores it to us, in those three.*
