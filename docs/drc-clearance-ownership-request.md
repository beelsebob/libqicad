# Request: which routed-pair ownership KiCad 10.0.5 uses

Thank you for confirming that a KiCad 10.0 via tests tracks and routed arcs, free or not, and that a stopped
worker claims nothing more. "Routed-item clearance throttling" in `Design Rule Checking.md` gives three
ownership rules: the 10.0 race, the lower in-memory pointer from 2026-03-24 to 2026-07-31, and the lower UUID
since. The KiCad that made our report is **10.0.5**, built on 2026-07-21. Its own runs fit the lower pointer,
not the race.

Please answer each numbered question, and add the answers to the same section in its existing style. Each
question says what we do now, so "yes" is enough where that is right.

**Q1. Which ownership does KiCad 10.0.5 use?**
Is it the lower in-memory pointer? Which 10.0.x releases use the race, the lower pointer and the lower UUID?
*Now: we take 10.0.x to be the race, as the section says of "the released 10.0 implementation".*

**Q2. Under lower-pointer ownership, does the item with the higher address skip the pair altogether?**
That is, is the pair tested only from the lower item's search, so that it goes unreported whenever that item
stops first, even if the other item's search never stops?
*Now: we assume so.*

## What the board shows

We ran `kicad-cli pcb drc` from 10.0.5 twenty times on one unchanged copy of the board: thirteen runs on its
stored fills and seven with `--refill-zones`. **Report all track errors** was off. Apart from clearances and
shorts, every run reports exactly the same findings. Each run has between 140 and 153 clearances and shorts,
and two runs of the same kind can share as few as 120 of them.

The runs fall into two groups:

- **Thirteen runs report all ten clearances between six free GND vias and two long segments.** The vias sit at
  y ≈ 47.46 mm. The segments are `~{PSU/En}` `e1b96114-3ca0-4e67-ac79-6b40ca994506` on In2.Cu and USB2 D+
  `804fdcba-f68d-4843-9333-b77c0181f8b1` on B.Cu.
- **Six runs report only two of them, one per segment.** The other vias, such as
  `4b1093ec-6bd6-4d4e-9ab8-8219823b460a`, have no finding anywhere in those runs. Under the race their own
  searches never stopped, so they should have reported the pairs.
- **The same six runs, and only they, differ on one more pair.** In them, PGood segment
  `bbd0e44d-be9b-4760-9a4e-fb64a03e7ebd` (In2.Cu) reports a short against the GND via at (159.5838, 43.7431).
  In the thirteen, GND via `ab885107-944f-456c-98e8-e4e25c91bd43` reports a clearance against a `~{PSU/En}`
  track instead.
- **Run 8 has both patterns.** It reports five of the ten via clearances.
- **One overlap is never reported.** The PGood segment runs 0.152 mm from the centre of via `ab885107-…`, which
  is 0.6 mm across, so they overlap. No run reports that short. In 19 of the 20 runs only one of the two items
  has another finding on In2.Cu, so the race says the other should have found it.

That is what lower-pointer ownership would give if, in some runs, every via is allocated above every track and
in others below.

We also tested both rules against each run. We compared our report with each run, and took each clearance or
short we report that the run does not.

- **The race fits 10 to 15 of each run's 22 to 30 such pairs.** A pair fits only if both its items stopped on
  another finding on that layer.
- **One fixed order fits every run in full.** In it, the lower item drives each pair and only it searches.
  Every finding the run reports has a driver that drives no other finding on that layer. Every pair it omits
  has a driver that stopped on another finding there.

We took each item's UUID from the board, matching each report's description, net, layer, position and length
to exactly one item.
