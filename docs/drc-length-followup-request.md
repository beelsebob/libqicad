# Request: what the answers on routes leave open

**Answered.** The answers are in `Design Rule Checking.md` and `PCB File Format.md`, and the checks follow them: an item
goes to the last rule selecting it on its representative layer; a via spans the layers where selected track ends lie in
its land or a coincident pad holds it, else it is a stub; heights are measured as post-machining depths are; no Default
profile; skew ties by net name; a straight stretch is the clipped negative's length, and what parts two pieces is copper
on the line joining their nearest points; focus positions are a track's middle and an arc's stored middle; working sets
come from each member's own rules, bounds from the pair; and net chains, their bridges, the return path's results and
`missing_tuning_profile` are now defined, and checked. What they leave is in `drc-length-last-request.md`.

Thank you for the answers to `drc-length-request.md`. The five checks now follow them: a rule's selected route set,
pads and their die lengths included and track in lands taken off; via heights on by default, between the layers tracks
join; time-domain lengths from the net class's tuning profile; skew against the longest route; pair names past trailing
digits and underscores; native coupling, with no angle or reach limit but nothing between; gap bounds raised to the
clearance; and uncoupled length from the longer net's tracks, hiding its set's gaps when it passes. These are the
choices that leaves. As before, each question says what we do now, so "yes" is enough where that is right. Q1, Q2 and
Q6 change what real boards report the most, so please take them first: Q2 because every via now adds its height by
default.

We still measure exactly: arcs along their curves, the part of a track in a land where its centre line crosses the
land's edge, and the gap between two arcs as arcs.

## Routes

**Q1. Which rule does an item go to?**
"For each constraint type, every matching item contributes to the selected set owned by that rule."
(a) Does an item go only to the last rule giving the constraint whose condition holds of it, as constraint
resolution has it elsewhere, or to every rule whose condition holds?
(b) Is a via or pad, on several layers, tested on each and taken if any selects it?
*Now: (a) the last rule only, so a later rule takes what it selects from an earlier one; (b) yes. Please confirm or
correct this one first.*

**Q2. Where does a via start and end, and how far is that?**
"The via's electrical start and end layers are inferred from connected tracks and arcs."
(a) Connected how: a track or arc whose copper touches the via's land on a layer, or one with an end at the via's
centre? Of the via's net only, and any of them, or only those in the same selected set?
(b) "The native stackup-distance convention is implementation data." We take the distance between the layers as
post-machining depths are documented: an outer layer at its outer face and an inner one at the middle of its foil, so
a through via joined at both faces adds the whole thickness. Is that close enough to report with, or must every result
that includes a via's height be labelled as not matching KiCad's? If the convention can be given, please give it:
foil middles, outer faces, or dielectric alone.
*Now: (a) any track or arc of its net, within its span, whose copper touches its land on that layer; (b) as described,
with nothing labelled.*

**Q3. Which lands take track off a route?**
"Removes the part of a track lying inside a selected pad or via land."
(a) The land whole across its hole, or with the hole taken out?
(b) A land that `remove_unused_layers` takes off a layer: does it still take track off there?
(c) Only lands of pads and vias in the same selected set, or any of the net?
*Now: (a) whole; (b) no, as there is no land there; (c) the same set only.*

**Q4. A few details of time-domain lengths.**
(a) A net class with no `tuning_profile`: does it take Default's?
(b) A `via_overrides` entry matches on "signal-start, signal-end, via-start, and via-end layers". Which of a via's
layers is its start: the one nearer the front, or as the via's `layers` store them? The same for the signal layers?
(c) Is an override's `delay` the via's whole delay, and `via_prop_delay` picoseconds per millimetre of height?
(d) A pad's legacy `die_delay`, a length in files before 20250927: is it a die length in space?
*Now: (a) yes; (b) the one nearer the front, for both; (c) yes; (d) it is not used.*

**Q5. Skew's reference and order.**
(a) Two routes equally the longest: which is the reference, so not tested?
(b) Is the `min` tested before the `max`, as for length?
*Now: (a) the first by net name; (b) yes.*

## Differential pairs

**Q6. Which stretches run together?**
(a) For straight tracks, "noncrossing segments whose orthogonal projections overlap". Which is projected onto which:
the negative onto the positive's line? And the stretch of the negative is the part projecting onto the positive's
stretch?
(b) A stretch's length, which is subtracted from the uncoupled total: along the positive piece, the negative, or
something else? The two differ for arcs of different radii and for tracks at an angle.
(c) "Other copper lies between the two projected members": between their centre lines, or their copper edges? Does
touching count, or must it share area? Which copper: zone fills, text, graphics, and the pair's own other pieces?
(d) "Directly connected route material and pads which either member exits": route of the member's net touching it,
and a pad holding one of its ends? Or a track sharing an end point exactly?
(e) Arcs: are the sweeps compared by each arc's angles about its own centre?
*Now: (a) yes and yes; (b) along the positive piece; (c) the region bounded by the two stretches' centre lines and the
lines joining their ends, other copper sharing area with it, touching not counting, every kind of copper on the
layer; (d) yes, a track, arc or via of either member's net whose copper touches that member, and a pad of any net whose
land holds an end of either; (e) yes. Please confirm or correct this one first.*

**Q7. How are a stretch's gap bounds resolved?**
"A pair-gap constraint is first resolved for an individual member and then again for the actual positive/negative item
pair at the span."
(a) Which wins: the pair's, falling back on the member's? Which member: the positive one, or either?
(b) Does a tuning profile's layer entry come before the net class's implicit values, or after?
(c) The implicit minimum is the board's minimum clearance. Where the project gives none, is it nothing, then raised to
the clearance the two keep?
(d) A minimum raised to a clearance from a rule: does that rule's severity apply?
*Now: (a) the pair's on the span's layer, else the positive member's alone there; (b) before; (c) yes; (d) yes.*

**Q8. What is a member's "focus position"?**
"At the positive member's focus position." *Now: a straight track's middle and an arc's start, as track checks mark
them.*

**Q9. How is an uncoupled-length working set made?**
"At most one result per native `(pair, resolved constraint)` working set."
(a) Is `diff_pair_uncoupled` resolved for each member alone, or for each positive and negative member together? On
which layer?
(b) Do stretches between members of different working sets count in either?
(c) A selected rule that gives no `max` "passes", so hides its set's gaps?
(d) Do the totals take off track in lands, as route length does?
*Now: (a) each track and arc alone, on any of its layers; (b) no; (c) yes; (d) no, whole centre lines.*

## Net chains and the rest

**Q10. What does reading net chains need?**
`PCB File Format.md` still gives `net_chains` one sentence.
(a) Please give its grammar: how `members` lists net names, and how `terminal_pad` refers to a pad.
(b) "Declared series-bridge links": where are they declared? A footprint attribute, a pad property, the net chain?
(c) "Aggregate legacy measurement", when terminals are absent, disconnected, or the topology has a cycle: what is
measured then, for `net_chain_length` and for `stub_length`?
(d) "Splits a straight route where a T-junction ends on it": within what distance does an end land on a track?
(e) A stub result "is attached to its branch point and layer": which items name it, and is the layer persisted?
*Now: `net_chains` is kept as it is read, `net_chain_stub_length` is not implemented, and a `net_chain_length` or
`stub_length` rule is warned of.*

**Q11. What does a return-path result name?**
"Reports each connected uncovered region as `net_chain_return_path`."
(a) "Each selected chain track or routed arc": selected by the `return_path` rule among the chain's members' routes?
(b) Its items and position: the track, at the region's first point or centre? Its layer?
(c) Is the track's copper taken whole, as a stroke of its width, or its centre line?
*Now: not implemented, as it needs chain membership.*

**Q12. How is `missing_tuning_profile` reported without a board item?**
It "has no board-item marker identity". Has it a severity key, and is it subject to exclusions at all? It is otherwise
a project diagnostic, which we would report among a report's warnings rather than its violations.
*Now: not implemented.*
