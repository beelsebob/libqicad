# Request: five details of routes and net chains

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them: a topology stub result names its
tracks, arcs and vias, not its pads (Q1, the one change); the fallback measures the selected items of each member net,
with bridges from all the chain's pads (Q2); an arc pair's coupled length is the clipped negative arc's radius times the
overlap (Q3); a legacy `die_delay` is no die length (Q4); and `isCoupledDiffPair()` means the same on `A`, `B` or `AB`
(Q5). Nothing is open.

Thank you for the answers to `drc-length-last-request.md`. The checks of routes and net chains follow them, and nothing
that changes what a typical board reports is open. These five points are still conventions of ours, each touching an
edge case or the identity of a few markers. As before, each question says what we do now, so "yes" is enough where that
is right. Q1 matters most, as it decides a marker's items and so whether an exclusion matches.

**Q1. Which items does a stub result name?**
"A stub result is attached to its branch point and layer." A `net_chain_length` result names the items the rule
selected, not the trunk's edges. Does a `net_chain_stub_length` result name every item in the stub, or only those of
them the `stub_length` rule selected?
*Now: every item in the stub: its tracks, arcs and vias, and its pads.*

**Q2. What does the whole-chain fallback measure?**
"`net_chain_length` uses the aggregate of the participating member-net measurements plus those bridge contributions",
and "the legacy `stub_length` fallback considers each nonterminal member net as a whole stub." The topology is built
from all of a chain's items. Is each member net in the fallback measured from the items the rule selected, or from all
of its items? Are bridges taken from all of the chain's pads, as the topology takes them?
*Now: from the items the rule selected, with the lands of those items; bridges from all of the chain's pads.*

**Q3. What is a pair of arcs' coupled length?**
For straight tracks "the coupled length is the clipped negative member's length". For arcs, "the angular overlap is
calculated in each arc's own centre frame". Is the coupled length then the negative arc's radius times its angular
overlap, measured about its own centre? Where the centres differ a little, the overlap differs about each.
*Now: the negative arc's radius times the overlap, the overlap's offsets taken about each arc's own centre, which are
the same width.*

**Q4. Does a legacy `die_delay` count as a die length?**
Before `20250927`, a pad's `die_delay` is a length in millimetres (`Footprint File Format.md`). Is it added to spatial
route length as `die_length` is, ignored, or something else? And if a pad has both, which?
*Now: ignored; only `die_length` adds to spatial length.*

**Q5. What does `isCoupledDiffPair()` mean called on `A` or `B`?**
It is documented as a pair predicate on `AB`. In a two-item rule, is `A.isCoupledDiffPair()` or
`B.isCoupledDiffPair()` the same, false, or undefined?
*Now: the same as on `AB`: whether the two items are on a pair's two nets.*
