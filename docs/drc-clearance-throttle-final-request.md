# Request: whether a via searches against tracks in KiCad 10.0

**Answered: yes.** In released KiCad 10.0 a via, free or not, tests tracks and routed arcs on every copper layer
it has. `Design Rule Checking.md` now says so. That leaves the 19 unexplained by the race. The installed KiCad is
10.0.5, and its own runs on this board differ from each other in a way that fits lower-pointer ownership, not
the race: `drc-clearance-ownership-request.md`.

Thank you for confirming that a stopped KiCad 10.0 worker claims nothing more. "Routed-item clearance
throttling" in `Design Rule Checking.md` also says that vias share the routed traversal: "a via can drive a
comparison with tracks and routed arcs". With both of those, the board's report does not add up. Read black-box,
it looks as if a via never searches a pair that has a track or routed arc in it.

Please answer the question, and add the answer to the same section in its existing style. It says what we do
now, so "yes" is enough where that is right.

**Q1. In KiCad 10.0, does a via's worker test pairs of the via with tracks and routed arcs?**
Is anything left out of a via's spatial query, or skipped in its visitor? For example: tracks and arcs, items on
inner layers, or free vias' searches. Or does something else stop a via's worker before it reaches a track,
without reporting anything? Does it differ between a free via, `(free yes)`, and an ordinary one?
*Now: a via searches tracks and arcs as any routed item does, as the section says.*

## What the board shows

There are 27 clearances and shorts that we report and KiCad does not. In 19 of them, the via's worker cannot
have stopped: the via has no other finding on that layer in KiCad's report. So KiCad should have reported the
pair if a via searches tracks. Seventeen are GND stitching vias, `(free yes)`, in rows beside long straight
tracks of other nets:

- Vias `4b1093ec-6bd6-4d4e-9ab8-8219823b460a`, `79c31521-8454-4f65-854e-e2797f37c59f`,
  `b2ded565-2a21-4d86-846a-57db9d596f5a`, `890c03f3-7e60-4ba7-a735-e498c2383078`,
  `8d17bd05-48e4-407f-b2c9-32158cedf1bc` and `e9e0f9bd-025c-4da9-80db-d235d16cfaac` sit at y ≈ 47.46 mm. The
  `~{PSU/En}` segment `e1b96114-3ca0-4e67-ac79-6b40ca994506` runs beside them on In2.Cu, and the USB2 D+
  segment `804fdcba-f68d-4843-9333-b77c0181f8b1` on B.Cu, both at y = 48.006 mm.
  - Via `4b1093ec-…` is 0.1418 mm from the In2.Cu segment, where 0.15 mm is needed, and 0.1600 mm from the B.Cu
    one, where 0.2 mm is needed.
  - KiCad reports one via for each segment: `e9e0f9bd-…` with the In2.Cu segment (0.1318 mm), and `79c31521-…`
    with the B.Cu one (0.1600 mm). It reports nothing for the other vias in the row, and four of the six appear
    nowhere in its report. Each segment's worker stopped at its one via; the other vias' workers had nothing
    else to stop them.
- Two GND vias at y = 52.07 mm beside a `Hub_SS_{Rx}+` segment on F.Cu, and two at y = 67.66 mm beside a
  `Hub_SS_{Tx}+` segment on F.Cu, behave the same way.
- One is not free: D+ via `c708c0fb-94b7-4aed-a177-db665c8ce7a0` is 0.1897 mm from D- segment
  `929f040b-9424-471b-ab2f-68f60586719b` on F.Cu, where 0.2 mm is needed. The via has no finding in KiCad's
  report, and the segment has one other on F.Cu.

We tested three rules for who searches. For each, we asked whether every one of KiCad's 138 findings, whose items
all match the board, can be given its own searching item used at most once per layer. We also counted how many
of our 27 have every searching item stopped by another finding on that layer:

| Who searches | KiCad's findings fitted | Our 27 explained |
| --- | ---: | ---: |
| every track, arc and via (the section as written) | 138 of 138 | 10 |
| tracks, arcs and vias that are not free | 138 of 138 | 26 |
| tracks and arcs, and vias only against vias and pads | 138 of 138 | 27 |

No finding in KiCad's report needs a via to have searched against a track or arc. Every such finding can be
credited to the track or arc instead.
