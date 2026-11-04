# Request: questions on checking routes' lengths and differential pairs

**Answered.** The answers are in `Design Rule Checking.md` and `PCB File Format.md`, and the checks follow them: a
rule's selected route set, pads and their die lengths included, track in lands taken off; via heights on by default,
between the layers tracks join; time-domain lengths from the net class's tuning profile; skew against the longest,
which is not tested; pair names past trailing digits and underscores; native coupling, with no angle or reach limit
but nothing between; gap bounds raised to the clearance; and uncoupled length from the longer net's tracks, which
hides its set's gaps when it passes. Net chains are now said to be board topology, but their grammar and bridges are
still to come. What the answers leave is in `drc-length-followup-request.md`.

We have added `length_out_of_range`, `too_many_vias`, `skew_out_of_range`, `diff_pair_gap_out_of_range` and
`diff_pair_uncoupled_length_too_long`, from `Design Rule Checking.md`, `Design Rules File Format.md`,
`Project File Format.md` and `PCB File Format.md`. The specification gives them one paragraph ("Route length
includes tracks, routed arcs, and vias..."), rows of the severity, unit, resolution and marker tables, and the
constraints' one-line meanings. Nearly everything else is a convention of our own, and these are what we chose.
`net_chain_stub_length`, `net_chain_return_path`, `net_chain_tuning_profiles` and `creepage` are reported as
needing generated data, as the paragraph on unsupported context says.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right. Q1, Q4, Q8 and Q10 change what real boards
report the most, so please take them first: Q1 and Q4 decide what every length is and which rule applies to it,
Q8 which nets are pairs at all, and Q10 how much of a pair counts as running together.

We measure exactly: a routed arc's length is along its curve, and where two arcs of a pair run together, the gap
and the stretch along each are those of the arcs themselves. The specification allows curves to be flattened
within `rules.max_error`, and asks for nothing that needs it here, so we have not asked about it.

## Routes and their length

**Q1. What is a net's route length?**
"Total routed length for a net" and "Route length includes tracks, routed arcs, and vias."
(a) Is it the sum of every track, routed arc and via of the net, branches, stubs, duplicated tracks and copper
that connects to nothing included? Or the length of a path between two pads, and if so which two?
(b) A track that runs into a pad's land: is it counted whole, or only up to the land's edge, or to the pad's
centre?
(c) Do teardrops, copper graphics on the net, or tracks of a tuning pattern (a generator's meander) take part,
and are the last stored as ordinary tracks and arcs?
(d) Are tracks on a layer the board does not have counted?
*Now: (a) the sum of all of them, whatever they connect to; (b) whole; (c) graphics and teardrops no, a tuning
pattern's tracks as whatever tracks and arcs the file stores; (d) yes. Please confirm or correct this one first.*

**Q2. What does a via add with `rules.use_height_for_length_calcs`?**
"With rules.use_height_for_length_calcs, a via contributes stack height."
(a) What is the setting's value when the project leaves it out?
(b) From where to where: the via's whole span, from its start layer to its end layer, or only between the
outermost layers where the net's routing meets it (a through via joining `F.Cu` to `In1.Cu` adds only that)?
(c) Measured how through the stackup: between the foils' outer faces, their middles, or their near faces? The
stored stackup, or the effective default where none is stored?
(d) A stored stackup that leaves out a thickness: what then?
(e) Does a backdrill, tertiary drill or post-machining shorten it?
(f) Without the setting, does a via add exactly nothing?
*Now: (a) false; (b) the whole span; (c) as post-machining depths are measured, an outer layer at its outer face
and an inner one at the middle of its foil, by the stored stackup or else the default, so a through via adds the
whole thickness; (d) its net is not measured, and a warning says how many; (e) no; (f) yes.*

**Q3. What is "pad-to-die data", and when does a profile model it?**
"Pad-to-die data participates only where a selected profile explicitly models it." What in the board file is it
(a pad's die length or delay?), and what in a tuning profile says it is modelled?
*Now: never added.*

**Q4. How does a `length`, `via_count` or `skew` rule select a net?**
These are single-item constraints, so `A` is one item, but what they measure belongs to a net.
(a) Which items are tested as `A`: each track, routed arc and via of the net? Its pads too? Is a net with no
tracks, arcs or vias tested at all (a `via_count (min 1)` on a net of pads only)?
(b) On which layer: none, as for `hole_size`, or each item's own? Does `(layer "In1.Cu")` on a `length` rule
measure only the part of the route on that layer, or select nets by their routing there?
(c) Where a condition selects some items of a net and not others (`A.Layer == 'In1.Cu'`), or two rules select
different items, is the net tested under each, under the last rule selecting any of them, or otherwise?
(d) `AB` is allowed in `length`, `net_chain_length` and `skew`, but not `B`. What is `AB` bound to there? What
does `AB.isCoupledDiffPair()` mean in a single-item test, and which other functions may be called on `AB`?
(e) The resolution table's fallback is "matching chain/tuning profile". What does a tuning profile contribute to
`length`, `skew` or `via_count`: bounds of its own, or only delays for time-domain values?
*Now: (a) each track, routed arc and via, pads not, and a net with none of them is not tested; (b) none; (c) each
distinct set of bounds its items are under is tested, a violation for each; (d) `AB.isCoupledDiffPair()` holds of
an item on either net of a pair, and any other function called on `AB` is undefined; (e) nothing. Please confirm
or correct this one first.*

**Q5. How are the bounds tested?**
(a) A length below its `min` and above its `max` (a `min` larger than the `max`): which is reported?
(b) Too few vias, under a `via_count` `min`: is that `too_many_vias` too, there being no other identifier?
(c) Exactly the bound passes. Are lengths compared exactly, on the nanometre grid, or with an epsilon?
(d) Is an `opt` ever tested, for `length` or `skew`?
*Now: (a) the `min`; (b) yes; (c) on the nanometre grid, with no epsilon; (d) no.*

## Lengths in time

**Q6. How is a length given in `ps` or `fs` measured?**
"Time-domain selection is lexical and belongs to the selected constraint."
(a) Which tuning profile applies to a net: its net class's `tuning_profile`? What if the profile's
`enable_time_domain_tuning` is false?
(b) A profile's `layer_entries` give `delay` as an integer number of picoseconds. Per what length: a millimetre,
an inch, a metre? Is a track on a layer the profile has no entry for an error, unmeasured, or measured somehow?
(c) A via: `via_prop_delay`, and `via_overrides` matched by which of their four layer names against what? Does
`use_height_for_length_calcs` play any part in time?
(d) What does `net_chain_bridge_prop_delay` add, and where?
(e) A net with no profile under a time-domain rule: skipped, reported as unavailable, or a violation?
(f) A rule giving its `min` as a length and its `max` as a time?
*Now: a constraint given as a time is skipped with a warning naming its rule, as no delay can be told.*

## Skew

**Q7. What is skew, and which nets are compared?**
"Length skew across matching nets; with `within_diff_pairs`, evaluate each differential pair separately."
(a) Against what is a net's skew measured: the longest of the nets, the shortest, their average, or the rule's
`opt`?
(b) Which nets form one set: all nets one rule selects? What if their `min` and `max` come from different
rules?
(c) A set of one net: is it tested, its skew 0? What does a `min` mean?
(d) Under `(within_diff_pairs)`: is a pair's skew the difference of its two nets' lengths? A net the rule
selects that is in no pair, or a pair of which the rule selects one net only?
(e) Which nets report: each one outside the bound, only the shorter of a pair, or one result for the whole set?
(f) Its measured value: the difference in millimetres?
*Now: (a) the longest, each net's skew being how much shorter it is; (b) nets under equal bounds, the same values
from the same rules with the same severity; (c) sets of fewer than two are not tested, and a `min` is tested as a
`max` is, so the longest net breaks a positive `min`; (d) yes, each pair its own set, and a net in no pair is
not tested; (e) each net outside the bound, separately; (f) yes.*

## Differential pairs

**Q8. Which nets are a differential pair?**
"Differential pairs use recognized paired net names."
(a) Which endings are recognised: `+` and `-`, `P` and `N`, lower-case `p` and `n`, `_P` and `_N`, `_DP` and
`_DN`, others? Is the match case-sensitive?
(b) What is the base name that `inDiffPair(pattern)` matches: the name less that ending, with or without a
separating `_`? Is a hierarchical name matched whole, path and all?
(c) Must the board have both nets? Must both have routing?
(d) Is a name matched as the board stores it (`{slash}` and the like left in) or decoded?
(e) Does anything else decide it, such as a net class or the schematic? Two power rails named `/VP` and `/VN`
would otherwise be a pair.
*Now: (a) `+` for `-`, and upper-case `P` for `N`, case-sensitive, the first of each the positive net; (b) the
name less its last character, the pattern matched against that as stored, path and all, so `_` stays in it; (c)
both on the board, routing or not; (d) as stored; (e) nothing else. Please confirm or correct this one first.*

**Q9. Where may `isCoupledDiffPair()` be called, and what does it mean?**
(a) Only on `AB`, or on `A` or `B` too? In any pair test, `clearance` and `track_width` included?
(b) Now that both functions are evaluated, clearance rules that use them select what they say, where before they
were false with a warning. Is that right?
*Now: (a) on `AB`, `A` or `B` alike, in any pair test, holding of two items on a pair's two nets; (b) yes.*

**Q10. Where does a pair run together?**
"Coupled length is parallel same-layer route and uncoupled length is its remainder."
(a) What makes two pieces parallel: exactly parallel on the nanometre grid, within an angle, or a gap that
changes by no more than some tolerance? Two routed arcs: concentric within what? Can a straight track run
together with an arc?
(b) How far apart may they be and still run together? With no limit, two parallel stretches of a pair on
opposite sides of the board are coupled. Is the limit the `diff_pair_gap` rule's `max`, the net class's
`diff_pair_gap`, some multiple of one, or something else, such as nothing lying between them?
(c) Must they face each other, the part of one that projects onto the other being what runs together?
(d) A piece of one net beside two pieces of the other, or two of one net beside each other: is each stretch of a
piece counted once?
(e) Do a pair's vias run together, side by side? Are they part of the uncoupled length, or left out of both?
*Now: (a) straight tracks whose distance apart changes by no more than a micrometre along the stretch, not
crossing; arcs whose centres are within half a micrometre; a straight track and an arc never; (b)
`RuleSet::differentialPairReach` (2) times the gap the pair is to keep: the rule's `max`, else its `opt`, else its
`min`, else the net class's `diff_pair_gap`, else the wider track's width; (c) yes; (d) once; (e) vias never run
together, and count as uncoupled where they add length. Please confirm or correct this one first.*

**Q11. How is `diff_pair_gap_out_of_range` tested and reported?**
(a) Which items are `A` and `B`, and on which layer?
(b) The resolution table gives "custom rule; net-class differential-pair value". Is the net class's
`diff_pair_gap` a requirement where no rule applies, and if so a `min`, a `max` or both? Or a routing value, as
a net class's track width is?
(c) Is the gap from copper edge to copper edge, each piece's own width taken off the distance between centre
lines?
(d) "Results are per net/pair, not per segment", but the marker names a positive member then a negative one.
Is there one result for a pair (its worst place), one for each stretch, one for each layer, or one for each rule?
(e) Where is the marker, on a stretch that is as narrow all along?
(f) Is it compared exactly, or with the clearance epsilon?
(g) A stretch that is both narrower than the `min` at one end and wider than the `max` at the other?
*Now: (a) the positive net's piece and the negative net's, in either order, on their layer; (b) a routing value,
requiring nothing; (c) yes; (d) one for each stretch outside the bounds; (e) on the positive piece, at the first
place on the nanometre grid by x then y where it is narrowest or widest; (f) exactly, on the nanometre grid; (g)
the `min`.*

**Q12. How is `diff_pair_uncoupled_length_too_long` measured and reported?**
(a) Which items are `A` and `B`, and on which layer? It is a pair constraint, but what it measures belongs to a
pair of nets.
(b) Is the pair's uncoupled length the larger of its two nets', their sum, or each net's tested apart?
(c) Is the fan-out between a pad and where the pair first runs together uncoupled?
(d) "Native starts with one positive and one negative member, then further positive and negative members." Which
members, and how many?
*Now: (a) a piece of each net, in every combination, with no layer, each distinct set of bounds tested once; (b)
the larger; (c) yes, all of a net's route that does not run with the other's; (d) all of both nets' pieces: the
first of each by UUID, then the rest of the positive net's, then the rest of the negative's, the marker their
first four UUIDs ascending at the first one's position.*

## Net chains, return paths and creepage

**Q13. Can net chains be checked from the board file?**
"Creepage, return path, net-chain trunk/stub topology, tuning profiles ... need generated objects ... A file-only
implementation must expose these as unsupported." But `PCB File Format.md` has `net_chains`, each with a name,
`members` and up to two `terminal_pad`s.
(a) Which generated objects do chains need that the file lacks? Could a chain's trunk be found from its terminal
pads through its members' routes and the parts bridging one member to the next?
(b) If it can, please define the trunk, a stub, a bridge (through which pads of which footprints), and what
`net_chain_length` and `stub_length` measure.
(c) Which identifier reports a `net_chain_length` violation: `length_out_of_range`, or another?
(d) `inNetChain`, `hasNetChain` and `inNetChainClass`: do they need more than the file's `net_chains` and the
project's maps? Which map does `inNetChainClass` match, `net_chain_classes` or `net_chain_netclasses`?
(e) The grammar of `net_chains` (`members` and `terminal_pad`) is one sentence: please give it in full.
*Now: `net_chain_stub_length`, `net_chain_return_path` and `net_chain_tuning_profiles` are skipped as needing
generated data; a `net_chain_length` or `stub_length` rule is warned of and not tested; the three functions are
undefined, so false, with a warning.*

**Q14. What do `return_path` and `creepage` need?**
(a) `(constraint return_path (layer L) [(net N)])` reports `net_chain_return_path`. What is tested: that every
piece of the route lies over a fill of a qualifying zone on L, that the fill is continuous under it, something
else? Why does it need generated objects?
(b) Creepage "must not substitute Euclidean clearance". What does it need that no file holds?
*Now: both skipped as needing generated data.*

**Q15. Can `missing_tuning_profile` be checked from the project alone?**
"Net class references missing profile": a net class's `tuning_profile` naming no profile in
`tuning_profiles`. A net class is no board item, so what are its marker's items and position? And what does
`tuning_profile_track_geometries` report?
*Now: neither is implemented yet.*

## Results

**Q16. What does a result of a whole route name?**
The marker table gives "Affected route or net-chain items" for `length_out_of_range`, `skew_out_of_range` and
`too_many_vias`.
(a) All of the net's tracks, routed arcs and vias, or some of them? For `too_many_vias`, only its vias?
(b) Its position: the specification's fallback, the first ordered item's?
(c) Its live layer, if any?
*Now: (a) all of them; (b) yes, the first four UUIDs ascending, at the first one's stored position; (c) none.*
