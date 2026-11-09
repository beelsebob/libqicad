# Request: whether a worker that has stopped still claims pairs

**Answered: the first.** A stopped KiCad 10.0 worker claims nothing more, so a pair is missed only if both its
workers have stopped. `Design Rule Checking.md` also now says that a pair reported on one layer is suppressed on
later layers. That leaves 19 of the 27 unexplained, and they suggest vias do not search against tracks:
`drc-clearance-throttle-final-request.md`.

Thank you for documenting KiCad 10.0's race for routed pairs in "Routed-item clearance throttling". It explains
every repeated item in the report of the board we compared. One detail of it now decides whether 19 of our
findings are differences.

Please answer the question, and add the answer to the same section in its existing style. It says what each
answer would mean, so "the first" or "the second" is enough.

**Q1. In KiCad 10.0, can a worker claim a pair it does not test?**
A worker stops at its first clearance or short on a layer. After that, does it still claim the pairs it reaches
in the rest of that spatial query, without testing them? For example, does the query claim each candidate as it
visits it and only skip testing after the stop? If it does, another worker that reaches the pair later finds it
claimed and skips it, and the pair is never tested.

- **If it does not:** a too-close pair goes unreported only when *both* its items' workers stopped on other
  findings on that layer before reaching it.
- **If it does:** a pair goes unreported when *either* item's worker stopped before reaching it.

*Now: our comparison of reports assumes either item suffices.*

## What the board shows

We report 27 clearances and shorts on a KiCad 10 board that KiCad's report does not have.

- **Either item:** all 27 are accounted for. For each pair, one item has another finding on that layer in
  KiCad's report. We can also give every one of KiCad's 138 routed findings, whose items all match the board,
  its own searching item, used at most once per layer. That holds while also giving each of our 27 pairs an item
  that searched and stopped on another of those findings.
- **Both items:** only 8 of the 27 are accounted for.
- **The other 19:** in 17 of them, a GND via is too close to a track of another net. The via has no other
  finding on that layer, but the track has one. For example, through via
  `4b1093ec-6bd6-4d4e-9ab8-8219823b460a` is 0.1418 mm from a `~{PSU/En}` segment on In2.Cu, where 0.15 mm is
  needed. KiCad's report has nothing for this via on any layer.
- **These are ordinary through vias.** Each is 0.6 mm across, from F.Cu to B.Cu, with no `remove_unused_layers`.
  The project has no DRC exclusions. So unless the track's worker claimed the pair without testing it, the via's
  worker should have found it.
