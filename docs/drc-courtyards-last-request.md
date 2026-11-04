# Request: last questions on checking courtyards and silkscreen

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them: Q1 and Q3 as they were,
and Q2 the other way, a barcode being compared with anything.

Thank you for the answers to `drc-courtyards-followup-request.md`. The checks now follow `Design Rule Checking.md`
as it stands, and these three things are all it leaves. As before, each question says what we do now, so "yes" is
enough where that is right.

**Q1. Does the same-parent graphic suppression hold of `silk_edge_clearance`?**
"The same-parent graphic suppression applies whenever both collision participants are graphics and their parent
footprints are equal, including two board graphics (whose parent is absent) and graphics on different target
layers." `silk_edge_clearance` "is separate". If the suppression holds of it, a silkscreen line drawn on the board,
in no footprint, is never compared with the board's own Edge.Cuts outline, which is most of what crosses an edge.
*Now: it does not. `silk_edge_clearance` compares every silk item with every Edge.Cuts shape, whoever's each is.
The suppression holds of `silk_overlap`, `silk_over_copper` and `silk_mask_clearance`, so a board's silk line
crossing its own edge reports `silk_edge_clearance` alone.*

**Q2. Is a barcode a graphic for that suppression?**
*Now: yes, as it is for copper clearance: graphic shapes and barcodes are graphics; text, text boxes, fields,
dimensions and tables are not.*

**Q3. Is `physical_hole_clearance`'s courtyard the whole courtyard?**
This is the follow-up request's Q10, which the update did not reach. "Courtyard-hole DRC compares a hole only with
the effective courtyard body of another footprint on that side." The text that made that body the first closed
contour has gone.
*Now: the region all its closed loops enclose, holes and all, whatever else is wrong there, as
`pth_inside_courtyard` and `npth_inside_courtyard` take it. A keepout still takes "the first valid courtyard
outline", as its section says.*
