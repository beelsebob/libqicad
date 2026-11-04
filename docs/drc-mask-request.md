# Request: questions on checking the solder mask

**Answered.** The answers are in `Design Rule Checking.md`, `PCB File Format.md` and `Project File Format.md`, and the
check follows them. What they leave is in `drc-mask-followup-request.md`.

We have added `solder_mask_bridge`, and the slivers it also reports, from `Design Rule Checking.md`,
`Design Rules File Format.md`, `Project File Format.md`, `PCB File Format.md` and `Footprint File Format.md`.
The specification gives the mask one paragraph ("A mask aperture is effective mask geometry..."), a row of the
severity table, a row of the marker table and the constraints' one-line meanings. Where it is silent we chose a
convention of our own, and these are what we chose.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right. Q1, Q5 and Q9 change what real boards report
the most, so please take them first. Q1 decides whether any board reports a sliver at all, and Q5 whether
fine-pitch parts report a bridge for every pair of neighbouring pads.

We measure everything on exact curves: openings are lands offset by their margins with their arcs kept, and
distances between them are exact. The specification asks for no flattening here, so we have not asked about it.

## Slivers

**Q1. What requires a minimum web of mask where no rule does?**
The resolution table lists `solder_mask_sliver` as "custom rule | no requirement when absent". But the project has
`rules.solder_mask_min_width`, and the board's `setup` can carry `solder_mask_min_width`, and neither is said to do
anything.
(a) Does either give the minimum web where no `solder_mask_sliver` rule is selected? If both are present, which wins?
(b) If not, what do they do: are they plotting settings only, with no part in DRC?
*Now: neither requires anything. With no `solder_mask_sliver` rule there are no slivers, so a board with no custom
rules reports none. Please confirm or correct this one first.*

**Q2. What is "remaining mask web"?**
We take a sliver to be the web between two openings that do not meet, and measure it as the distance between
them.
(a) Is it only ever between two openings? Or is it any part of the mask narrower than the minimum, which would also
take in mask left in a concave opening, an island of mask that several openings enclose, and mask between an
opening and the board's edge or a hole?
(b) Two openings that meet leave no web. Is touching meeting, or must they overlap?
(c) A third opening can cross the gap between two that are near each other, so no mask is left where they are
nearest. Does that pair still report?
(d) Are two openings of one net, or of one footprint, compared like any others? Does `allow_soldermask_bridges`
excuse a sliver between its footprint's pads?
(e) Is mask outside the board outline compared?
*Now: (a) between two openings alone, by their nearest points; (b) touching is meeting, so it is never a sliver;
(c) it does not report if a third opening crosses the line between their nearest points, the narrowest web being
elsewhere then, between that one and each of them; (d) like any others, nets and footprints making no difference;
(e) the outline plays no part.*

**Q3. How is a sliver measured and reported?**
`solder_mask_sliver` is pair-capable, and `solder_mask_bridge` and `solder_mask_sliver` are one report key.
(a) Which items are `A` and `B` when a rule is tested, and on which layer: `F.Mask`, the outer copper, or none?
(b) Is it reported under `solder_mask_bridge`, so that `DRCET_SOLDERMASK_BRIDGE` stands for both, with only the
message telling them apart?
(c) Does a web exactly the minimum pass? Is an epsilon taken off the requirement, as for copper clearance, or none,
as for the silkscreen?
(d) The marker table says "if present, aperture first; then copper participants". What are a sliver's items: the
two openings' items, ascending? Where is its position: on the first opening, nearest the second?
(e) Its measured and required values: the web's width and the rule's `min`, in millimetres?
*Now: (a) the two openings' items, in either order, on the mask layer; (b) yes; (c) exactly the minimum passes, with
no epsilon; (d) the two items ascending by UUID, at the point on the first nearest the second, with no persisted
layer; (e) yes.*

## Openings

**Q4. What shape is a pad's opening?**
"A mask aperture is effective mask geometry after the resolved mask-expansion and local margin rules."
(a) A rectangular pad grown by a margin: is its opening the land offset by the margin, with corners rounded to the
margin, or the same shape with its size grown by twice the margin, keeping its sharp corners? The same for a
rounded rectangle (its radius grown, or kept), a trapezoid, a chamfered rectangle and a custom pad.
(b) A negative margin: the land offset inwards? A margin that leaves no land: no opening?
(c) Which land: the front's padstack record for `F.Mask` and the back's for `B.Mask`? A land that
`remove_unused_layers` takes off the outer layer: is its opening still there?
(d) `PCB File Format.md` says newer pads can carry "per-layer copper or mask shapes" in their `padstack`. What is
the grammar of a padstack's mask record, and what does it override: the shape, the margin, or both?
*Now: (a) the land offset by the margin, its corners round, exactly; (b) yes and yes; (c) the record for the side's
outer copper, as stored, whatever connectivity removes; (d) a padstack's undocumented members are kept as they are
and play no part.*

**Q5. Which margin applies, and to what?**
For a pad: its own margin, its footprint's, a matching `solder_mask_expansion` rule, the board's
`pad_to_mask_clearance`, the project's `rules.solder_mask_clearance`, then 0.
(a) When a `solder_mask_expansion` rule is tested, is the pad `A`, and on which layer: the mask, or the outer copper?
(b) A via's opening is "offset by the applicable fallback margin". Is that the same list less the pad's and
footprint's, a `solder_mask_expansion` rule with the via as `A` included?
(c) A via with a padstack of per-layer diameters: is its opening grown from the outer layer's?
*Now: (a) the pad, on the mask layer; (b) yes; (c) yes.*

**Q6. What else opens the mask?**
(a) Graphics and text on the mask "contribute their drawn geometry": an unfilled rectangle or circle is a ring,
its stroke alone, leaving mask inside it? Do barcodes, tables, text boxes and dimensions on the mask open it too?
(b) `solder_mask_expansion` is "Mask expansion for pads, shapes, and tracks". How do a track and a copper shape get
an opening, by which file member, and which margin grows it?
(c) A pad listing the mask with no copper on that side, such as a non-plated hole with `*.Mask`: an opening of its
own, as a graphic is?
(d) Does a drilled hole open the mask where nothing else does: a non-plated hole not listing the mask, or a tented
via's hole?
(e) Does a via's `covering` or `plugging`, or the board's, have any part in whether it is open?
(f) "Mask-layer zones do not create mask apertures." Do they take part in anything here: as mask, or as an
opening for the silkscreen?
*Now: (a) as they are drawn, so an unfilled shape opens only its stroke, and all text-like items open the mask;
(b) nothing opens the mask for a track or a copper shape, as no member says so; (c) yes; (d) no; (e) no, tenting
alone; (f) no part at all.*

## Bridges

**Q7. What is "one aperture joining different nets"?**
(a) Which copper does an opening join: all copper on the side's outer layer that it leaves bare, that is pads, vias,
tracks, routed arcs, graphics, barcodes, text and stored fills? Or only some of them?
(b) Does an opening leave copper bare if they share any area, or if they only touch? Is copper a little outside an
opening ever counted?
(c) Do two openings that meet make one aperture, so that each pad is joined to what the other's opening shows?
Does that carry on through a third, so that a row of pads whose openings meet in turn is one aperture joining every
net in the row?
(d) How many results: one for each pair of items joined, one for each pair of nets in an aperture, or one for
each aperture?
*Now: (a) all of them; (b) sharing area, touching alone being nothing; (c) a pad's or via's own opening joins it to
what it shows and to the pads and vias whose openings it meets, but no further: a row of pads reports each pair of
neighbours, not every pair in the row; an opening of its own (a graphic, text, or a pad with no copper on that side)
is one aperture with those of its kind it meets, joining all it shows and the pads and vias whose openings it meets;
(d) for a pad's or via's opening, one for each pair of items; for an opening of its own, one for the aperture.*

**Q8. Which nets does a bridge join?**
(a) An item with a net and one with none: a bridge?
(b) Two items with no net: a bridge?
(c) A net tie's pads, whose nets differ by design?
(d) Two items whose copper already meets, which is a short or a clearance violation: a bridge as well?
*Now: (a) yes; (b) no, as clearance does not compare them either; (c) no; (d) no.*

**Q9. What do `allow_soldermask_bridges` and `allow_soldermask_bridges_in_footprints` allow?**
(a) The footprint attribute: bridges between two of its own pads alone, or any bridge one of its pads takes part in,
a track of another footprint's net included? Its graphics too?
(b) The board's setting: the same as the attribute on every footprint, or something else?
(c) Is an allowed bridge not reported at all, or reported at a lower severity?
*Now: (a) two items of that footprint, pads or graphics; any bridge with something outside it still reports;
(b) the attribute on every footprint; (c) not reported.*

**Q10. What does a `bridged_mask` rule do?**
It is a presence constraint and single-item, but nothing says what it means.
(a) Does a rule giving it permit a bridge, so that it is not reported, or set its severity, as an applicable
`via_dangling` does?
(b) Which item is `A`: the aperture, either copper item, or each in turn? On which layer is it tested?
*Now: like `via_dangling`: a `bridged_mask` rule selecting any of a bridge's items, each tested alone on the layers it
is on, gives the bridge its severity, the last such rule in the file winning; `(severity ignore)` lets it be, and a
rule with no severity changes nothing.*

**Q11. What does `rules.solder_mask_to_copper_clearance` do?**
It is listed among the project's `rules` with no meaning.
(a) Is it a DRC requirement: copper of another net, or any copper not in an opening, must keep this far from the
opening?
(b) If so, is coming nearer a `solder_mask_bridge`, or another result? Is it measured with an epsilon?
*Now: copper of another net nearer an opening than this counts as shown through it, so is bridged as if the opening
reached it. With 0, as KiCad writes by default, it changes nothing. Please correct this if it is not a DRC setting.*

**Q12. How is a bridge reported?**
"If present, aperture first; then copper participants in ascending UUID order. Otherwise the two copper
participants in ascending UUID order."
(a) Is a pad's own opening "present" as an aperture, apart from the pad as copper, or only an opening of its own,
such as a graphic?
(b) With an aperture, are the copper participants two, or every item it joins, the marker keeping the first four?
(c) Where is the marker: the least grid point of the other's copper the opening shows, of where two openings meet,
or somewhere else?
(d) Its live layer: the mask, or the outer copper? It persists none, as the marker table says.
*Now: (a) only an opening of its own; (b) every item it joins, the marker the first aperture by UUID and then the
items, up to four; (c) the least grid point of what of the other item's copper shows, or of where two openings meet,
and for an aperture the least of those points; (d) the mask.*

## Paste

**Q13. Do paste margins take part in any check?**
The plan for this step named paste margins, but no check we can find uses a paste opening: `silk_over_copper` takes
a pad on paste as its land, and `physical_clearance` says pad paste apertures are no material. `padstack` uses a pad's
own paste margin and ratio alone.
(a) Is there any DRC result that measures a paste opening?
(b) If there is, how is a pad's paste opening made: which of the pad's `solder_paste_margin` and
`solder_paste_margin_ratio`, its footprint's, a `solder_paste_abs_margin` or `solder_paste_rel_margin` rule, the
board's `pad_to_paste_clearance` and `pad_to_paste_clearance_ratio` and the project's `solder_paste_clearance` and
`solder_paste_margin_ratio` apply, in what order, and how do a margin and a ratio combine?
*Now: no check uses paste openings, so none are made.*
