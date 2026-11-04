# Request: the last of routes and net chains

**Answered.** The answers are in `Design Rule Checking.md` and `PCB File Format.md`, and the checks follow them: a via is
resolved on its declared drill start layer; a deterministic choice of nearest points on parallel tracks is allowed,
marked as not KiCad's; a tuning profile's layer entry replaces the net class's gap; chain topology joins only where
coordinates coincide, stitches a pad's layers, and is built from all of a chain's items; the last record naming a net
decides its chain; a bridge's delay comes from the first routed member net naming a profile, and a via's whole delay is
shared among its layers by height; return paths start from each track and merge what meets, on the board's own zones;
a report warning marks the aggregate fallback; and `inNetChainClass()` reads `net_chain_classes`. Nothing is open.

Thank you for the answers to `drc-length-followup-request.md`. The checks of routes follow them now, and net chains,
return paths and `missing_tuning_profile` are checked too. These are the choices that leaves. As before, each question
says what we do now, so "yes" is enough where that is right. Q1, Q4 and Q6 change what real boards report the most, so
please take them first.

We still measure exactly: arcs along their curves, the part of a track in a land where its centre line crosses the
land's edge, two arcs' gap as arcs, and a return path's uncovered copper as the exact difference of the shapes.

## Routes and pairs

**Q1. What is a via's representative layer?**
"A multi-layer item is visited once ... its current representative layer is used for rule resolution." For a pad we
take its principal layer, as `item_on_disabled_layer` defines it. For a via?
*Now: the front-most of its declared layers. Please confirm or correct this one first.*

**Q2. Where is the line across a stretch that is as near all along?**
"The intervening-copper test is made with the zero-width segment joining the clipped members' nearest points." Two
parallel straight tracks are as near all along their stretch, so which nearest points?
*Now: the first of the stretch's ends on the positive piece, then of the negative's, as found in that order.*

**Q3. Which comes first, a tuning profile's gap or the net class's?**
"The implicit net-class value supplies ... a tuning-profile layer entry supplies that gap as minimum, optimum, and
maximum." Where the net class names a profile with an entry for the layer, does the entry replace the net class's
implicit values?
*Now: yes, the entry's, and the net class's only where there is no entry.*

## Net chains

**Q4. How do route ends join pads and vias in a chain's topology?**
"Native topology builds layer-aware nodes from routed endpoints and pad centres."
(a) Does a track end join a pad only where it is at the pad's centre, within a nanometre, or anywhere in its land?
(b) Is a pad one node through all its copper layers, so that a through-hole pad joins tracks on its layers to each
other with nothing between them?
(c) Does a track end join a via where it lies in the via's land, or only at its centre?
*Now: (a) anywhere in its land; (b) yes; (c) anywhere in its land. Please confirm or correct this one first.*

**Q5. What does a chain set hold, and what of it is reported?**
(a) Are a chain's items gathered by rule, as routes are, each item to the last `net_chain_length` or `stub_length` rule
selecting it, a set for each rule and chain?
(b) A net that two chains list: is it a member of both, or of the first?
(c) Must a bridge's two pads be among the items the rule selects, and the terminal pads too, for a trunk to be found?
(d) A trunk result names which items: its tracks, arcs, vias and pads, or all the chain's?
(e) A stub is everything beyond the trunk node it leaves from, through any further branching, as one stub?
*Now: (a) yes; (b) of the first that lists it; (c) yes, both; (d) its own route and pads; (e) yes.*

**Q6. What does a stub's or trunk's time take from bridges and vias?**
(a) "Its time contribution uses the chain bridge delay per millimetre": `net_chain_bridge_prop_delay` of which
profile? The bridge's first pad's net class's, the chain's own, or another?
(b) A via on the trunk passing between two of its layers: does a `via_overrides` entry apply, and matched on what?
*Now: (a) the profile of the first pad's net's class; (b) no, `via_prop_delay` times the height between the two layers.*

**Q7. Is the aggregate fallback's result marked enough?**
"A clean-room reader ... must mark this fallback's traversal-dependent result selection as non-native-compatible."
*Now: Report::warnings says how many chains were measured as a whole, as KiCad's markers may not match them; the results
themselves carry no mark. Is a mark on each result needed, and what form should it take?*

**Q8. How are a return path's uncovered regions found?**
"It subtracts that union from each selected chain track or routed arc and reports each connected uncovered region."
(a) From each track alone, so that where two tracks' copper overlaps at a joint each reports its own region; or from the
selected tracks together, so that a region running across a joint is one result naming both?
(b) A track's copper: its full width with round ends, or its centre line?
(c) Are a footprint's zones on the layer taken, and a zone listing the layer by a wildcard (`*.Cu`, `F&B.Cu`)?
(d) A zone with no net, under a rule that gives a net pattern: does the pattern match the empty name?
*Now: (a) together, one result for each region, naming the tracks whose copper shares area with it; (b) full width,
round ends; (c) yes and yes; (d) the pattern is matched against the empty name, as conditions match it.*

**Q9. `inNetChainClass(pattern)` still has no definition.**
Which of the project's maps does it match: `net_chain_classes` (to a component class), `net_chain_netclasses` (to a net
class), or either? *Now: undefined, so false, with a warning.*
