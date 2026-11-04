# Request: follow-up questions on checking courtyards and silkscreen

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them, Q10 by way of
`drc-courtyards-last-request.md`.

Thank you for the answers to `drc-courtyards-request.md`. The checks now follow `Design Rule Checking.md` as it
stands, and these are what it leaves open. As before, each question says what we do now, so "yes" is enough where
that is right. Q1 changes what real boards report the most by far, so please take it first.

## Silkscreen against other layers

**Q1. Which copper does `silk_over_copper` compare silk with?**
"Native silk checking compares that geometry on each side against same-side silk and against geometry on the
corresponding mask, adhesive, paste, courtyard, fabrication, copper, Edge.Cuts, and Margin layers." Taken at its
word, the copper is all of it: tracks under the mask, copper text, and zone fills. Then a footprint's reference over
a ground pour is a violation, as is any silkscreen over a track. One of our own fixtures, a pad and its pour,
reports its reference for that alone, as does every footprint of our performance boards, which sit on planes.
Silkscreen over a plane under the mask is common and harmless, so we would like to be sure this is meant.
(a) Is every copper item on the side's outer layer a target, or only what is bare, such as pads?
(b) Are zone fills targets?
*Now: (a) every one: tracks, routed arcs, vias' lands, pads, copper graphics and text; (b) yes, by their stored fills.*

**Q2. Does silk crossing the board's edge report twice?**
Edge.Cuts is among the layers of `silk_over_copper`, and `silk_edge_clearance` "is separate" and "uses
`silk_clearance` against the board outline's Edge.Cuts geometry".
(a) Is silk crossing an Edge.Cuts line then both a `silk_over_copper` and a `silk_edge_clearance` violation?
(b) As a target of `silk_over_copper`, is an Edge.Cuts shape its stroke as drawn, or its centre line, as
`silk_edge_clearance` and `copper_edge_clearance` take it?
(c) Is Margin likewise drawn with its stroke?
*Now: (a) yes, one of each; (b) its stroke as drawn, as every other target is; (c) yes.*

**Q3. Are a footprint's graphics on two layers "one drawing"?**
"Compound graphics belonging to the same footprint are not compared against one another." A footprint's silkscreen
outline commonly lies a tenth of a millimetre outside its fabrication outline, so with a `min_silk_clearance` of
0.15 mm every such footprint would report against itself.
*Now: two graphics of one footprint are never compared, on one layer or two: its silkscreen with its fabrication,
courtyard and mask graphics as much as with its own silkscreen. Its text is compared with anything.*

**Q4. What is on a paste or adhesive layer, as a target?**
*Now: what is drawn there as it is: a pad listing the layer by its land, with no paste margin or ratio applied, and
graphics and text. Our plan's next step, solder mask and paste, will need the paste apertures properly; please say
how a pad's paste aperture is made if it is to be that.*

**Q5. Are two graphics on the board, in no footprint, compared?**
*Now: yes, as only one footprint's are excused. So a logo drawn on the silkscreen from lines that meet reports at
each join.*

**Q6. What is a mask aperture?**
`drc-courtyards-request.md` Q12 asked this in six parts; the answer, "effective mask geometry after the resolved
mask-expansion and local margin rules", leaves the same choices open, and the solder mask checks will need them too.
(a) In what order do a pad's own `solder_mask_margin`, its footprint's, a `solder_mask_expansion` rule, the board's
`pad_to_mask_clearance` and the project's `rules.solder_mask_clearance` decide its margin, and are any added?
(b) Which vias are open, and is a via whose tenting neither it nor the board states tented?
(c) What is a via's aperture?
(d) Are zones on a mask layer apertures?
*Now: (a) the first of those, in that order; (b) a via whose `tenting` on that side, or else the board's, is not
`yes`, so with neither stated it is open; (c) its land on that side's outer copper grown by the margin of a pad
with none of its own; (d) not yet.*

## Courtyards

**Q7. What is an "ignored constraint"?**
"A negative or ignored constraint suppresses the comparison."
(a) Is it a selected `courtyard_clearance` rule with `(severity ignore)`?
(b) Does the same hold of any other check? Elsewhere a rule of `(severity ignore)` reports its violation at ignore.
*Now: (a) yes; (b) no: courtyards alone compare nothing under such a rule.*

**Q8. When does a footprint have "no valid courtyard"?**
*Now: when its courtyard graphics close no loop on either side. A side with a loop that closes has a valid courtyard,
whatever else is wrong there, so a stray line beside a closed rectangle is `malformed_courtyard` and not
`missing_courtyard`. Graphics that close nothing are both.*

**Q9. Which drill is a pad's "primary effective drill shape"?**
*Now: its primary drill, as Board::holeShape() gives it, a disc or a slot, not what backdrills or post-machining
open it up to.*

**Q10. Is `physical_hole_clearance`'s courtyard the whole courtyard?**
"Courtyard-hole DRC compares a hole only with the effective courtyard body of another footprint on that side." The
text that made that body the first closed contour has gone.
*Now: the region all its closed loops enclose, holes and all, as the courtyard checks take it. A keepout still
takes "the first valid courtyard outline", as its section says.*

**Q11. Which wins, a legacy courtyard Boolean or the check's own key?**
*Now: the check's own key, if a project has both.*
