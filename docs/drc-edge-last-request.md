# Request: last questions on the board's edge and physical clearance

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them.

Thank you for the answers now in `Design Rule Checking.md`. We have changed the checks to follow
them. Applying them left the questions below, none of which is urgent; Q1 and Q2 are the ones where
we had the least to go on.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Each question says what we do now, so "yes" is enough where that is right.

**Q1. What makes two portions of a hole's boundary "non-neighbouring"?**
"Tests non-neighbouring portions of each hole boundary for a narrow internal gap." On a boundary every
point has neighbours as near as you like, so this needs a test, and flattening a round hole into short
sides must not change the answer.
*Now: two places face each other if going round the boundary is at least 1.5 times as far as going across,
both ways round, with only the hole between them. So a right-angled corner's two sides do not (the square
root of 2), a slit's sides do, and so do a circle's opposite points (pi/2): a round hole narrower than the
rule reports, measuring its diameter. One result for each hole, where it is narrowest, though you allow
several: a hole with two necks reports only the narrower.*

**Q2. What is the "line-width adjustment" of these internal comparisons?**
"These internal comparisons use `required - drc_epsilon` (with the line-width adjustment where
applicable)." A stored fill's outline has no width.
*Now: none. We test the requirement less the epsilon against the distance between the outlines.*

**Q3. What is a table's body, as against its cells'?**
"A table and each of its cells are separate participants", with "their separate effective bodies".
(a) Is a table's own body its border and separators, and a cell's the text in it, with no frame?
(b) Are two cells of one table compared? You say only that a cell is never compared with its parent.
(c) To a rule, is a cell `Table Cell`, as `Design Rules File Format.md` lists?
(d) Does `physical_hole_clearance` take them apart too? `hole_clearance` has nothing to do with tables.
*Now: (a) yes; (b) yes; (c) yes; (d) no: it has a table whole, as it did.*

**Q4. Which hidden text is measured?**
"Invisible footprint fields are skipped; ordinary text and the other listed types are not omitted merely
because their rendering is hidden." Only footprint records have a `hide`.
(a) Is `fp_text` of `reference` or `value` a field, and of `user` ordinary text?
(b) Is hidden ordinary text measured just as it would be drawn if it showed?
(c) Does this hold of `physical_hole_clearance` and of copper `clearance` against fills, which say nothing
of it? We have left those as they were.
*Now: (a) yes; (b) yes, for `edge_clearance`, `copper_outside_board` and `physical_clearance`; (c) no.*

**Q5. Where is the outline-chaining epsilon kept?**
"The default endpoint-chaining tolerance is 0.01 mm, configurable as the board's outline-chaining epsilon."
No file format lists such a member.
*Now: always 0.01 mm. If a board or project can set it, please say under what name.*

**Q6. Is our choice of obstacle a sound fallback?**
Native "neither searches for the nearest violating obstacle nor uses board-file order to break ties", and
its first collision is spatial-index order, so we cannot reproduce it, and your fallback does not say how
to choose an obstacle.
*Now: the nearest of those too near, then the least point on it by x and then y, then the least UUID. Where
two layers find one item, obstacle and position, the nearer's measure and layer are kept, not the first
emitted. Both depend only on the board's geometry and UUIDs.*

**Q7. Does a padstack record with no flashed land there count?**
"A work unit is one such prepared effective shape: one per distinct padstack record for a pad or via." The
holes section says of `via_diameter` and `annular_width` that land removal does not suppress a record. Is
that so here, for a `start_end_only` via whose inner record is larger than its outer ones?
*Now: it does not count. We look at the copper actually on each layer, so a land removed there has no
effect on the result.*

**Q8. What is a separated pair of an open run?**
"A non-overlapping pair [is marked] at the midpoint of its nearest points", and we name a run by the two
shapes at its loose ends. So two lines forming an L are marked where they join, the one place nothing is
wrong, with the loose ends only as locations.
*Now: as you say, the midpoint of the two shapes' nearest points, the least such pair if there are several.*

**Q9. What is the courtyard interaction of `physical_hole_clearance`?**
"A hole reaching an outer copper face is also represented for the corresponding courtyard interaction."
(a) Is that a comparison with what is drawn on the courtyard layer of that side?
(b) Does that take in the courtyard of the hole's own footprint? A rule with no condition would then report
nearly every pad in a footprint.
*Now: (a) yes, graphics and text, as on silkscreen; (b) yes.*

**Q10. Is comparing on the grid what "quantized" means?**
"All stored coordinates and resolved lengths are quantized to integer board units", and "any smaller measured
distance reports". A distance between curves is not itself on the grid.
*Now: for `physical_clearance` and `physical_hole_clearance` the measured distance is rounded to the
nanometre and compared with the requirement so rounded: a gap 0.4 nm short passes, and 0.6 nm short reports.*

**Q11. Where is a circle's stored position?**
"A shape uses its start except that arcs and ellipses use their centre." A circle's record has a `center` and
an `end`, and a curve's has only points.
*Now: a circle's centre, a rounded rectangle's `start` corner, and a curve's first point.*

## What those answers leave

These are small, and each is what we do now rather than anything we expect to be wrong.

**Q12. How near is "nearby" in coalescing a hole's collisions?**
"Nearby collision candidates are coalesced in traversal order, retaining the smaller actual separation."
*Now: going round the hole, a finding whose point on the boundary is within the rule's requirement of the
last is one with it. So a finger of copper into a hole, longer than that, reports at both ends.*

**Q13. How flat are exact curves for that pass?**
"Flattening and traversal order can affect the candidate set." A fill we have just made has true arcs, and a
stored one has what was written.
*Now: flattened to `rules.max_error`, within 0.001 to 1 mm, as filling takes it, 0.005 mm without one, so that
one fill answers alike made or read back.*

**Q14. What can enable a cell's frame?**
"A cell body is its own text and, where enabled, its own frame." `PCB File Format.md` calls a `table_cell`
"text-box-like", but lists no `border` or `stroke` for one, and a table's own `border` and `separators` are the
table's body.
*Now: a cell's body is its text alone. If a cell can have a frame, please say by what member.*

**Q15. Is a courtyard body a polygon, or what is drawn?**
"A hole is compared with the effective body of the footprint courtyard on that side." Elsewhere a courtyard
is a closed outline that can be missing or malformed. If this means the enclosed area, a hole within its own
footprint's courtyard measures 0, not its distance to the outline. It also decides what the marker's second item
is, the footprint or one of its lines.
*Now: each graphic on a footprint's `F.CrtYd` or `B.CrtYd`, as drawn, its stroke and all, its own UUID in the
marker. So a hole inside a courtyard measures its distance to the nearest line. We expect to revisit this
with the courtyard checks of our plan's step 9.*
