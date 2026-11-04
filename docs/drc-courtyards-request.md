# Request: questions on checking courtyards and silkscreen

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them. What they leave is in
`drc-courtyards-followup-request.md`.

We have added `courtyards_overlap`, `malformed_courtyard`, `missing_courtyard`,
`pth_inside_courtyard`, `npth_inside_courtyard`, `silk_overlap`, `silk_over_copper`,
`silk_mask_clearance` and `silk_edge_clearance`, from `Design Rule Checking.md`,
`Design Rules File Format.md`, `Project File Format.md`, `PCB File Format.md` and
`Footprint File Format.md`. The specification says much less of these than of any checks
before them: for the silkscreen, one paragraph of four sentences. Where it is silent we chose
a convention of our own, and these are what we chose.

Please answer each numbered question, and add the answers to the relevant document in its
existing style. Each question says what we do now, so "yes" is enough where that is right.
Q1, Q8 and Q11 change what real boards report the most, so please take them first; Q11 is the
one we had least to go on.

## Courtyards

**Q1. Is a hole compared with its own footprint's courtyard?**
"PTH/NPTH courtyard checks compare drill geometry to the applicable courtyard, including that of
the drill's own footprint." Read as it stands, every through-hole footprint reports each of its own
pads, as its courtyard encloses them, and both checks default to error. The same words are said of
`physical_hole_clearance`, where a rule must ask for it; here nothing need.
*Now: only other footprints' courtyards. The hole's own footprint is passed over. Please confirm
or correct this one first: it decides whether a board of through-hole parts reports at all.*

**Q2. Which holes do `pth_inside_courtyard` and `npth_inside_courtyard` take, and what is "inside"?**
(a) Pads alone, by type (`thru_hole` and `np_thru_hole`), or vias too, which are plated holes?
(b) The primary drill, or the hole as backdrills and post-machining open it up?
(c) Is a hole inside when it shares any area with the courtyard, when it touches it, or only when it
is wholly within it?
(d) A hole goes through both sides. Is it compared with front and back courtyards both, and is it then
one result for a pad and a footprint, or one for each side?
(e) Where is the marker? Its roles are "pad, then footprint owning the courtyard".
*Now: (a) pads alone: a `thru_hole` pad is PTH and an `np_thru_hole` pad NPTH, and vias are not
compared; (b) the primary drill; (c) sharing area, so touching passes, as for overlap; (d) both sides,
one result for a pad and footprint, on the front's courtyard layer if both; (e) pad then footprint, at
the least point on the nanometre grid of where hole and courtyard overlap, the fallback for an overlap.*

**Q3. What is a footprint's courtyard for `courtyards_overlap`?**
For the hole checks it is "the footprint's cached first closed courtyard polygon". Nothing says
whether overlap takes that polygon too, or all of the courtyard.
(a) A footprint with two separate closed loops on `F.CrtYd`: is the second part of its courtyard?
(b) One loop inside another: a courtyard with a hole in it, two courtyards, or malformed?
(c) Which graphics: lines, arcs, circles, rectangles, polygons and curves, filled or not? Is a stroke's
width ever part of it?
(d) Graphics drawn on a courtyard layer at board level, not in any footprint: are they anyone's courtyard?
*Now: (a) yes: the region all its closed loops on that layer enclose; (b) nested loops alternate, as the
board's outline does, so an inner loop cuts out; (c) every graphic kind, by its outline or centre line,
fill and stroke width playing no part, the ends of open ones joined within 0.01 mm as an outline's are;
(d) no: they are passed over. The hole checks keep to the first closed loop, as `physical_hole_clearance`
and keepouts take it.*

**Q4. What makes a courtyard malformed?**
"Missing, non-closed, or non-polygonizable courtyards report their respective identifiers."
(a) How near must ends be to join? The outline's chaining tolerance, 0.01 mm?
(b) Is a courtyard malformed when a loop crosses itself, when two loops cross, or when one loop is drawn
twice? These are what make the board's outline invalid.
(c) One result for each thing wrong, as `invalid_outline` gives, or one for a footprint and side?
(d) What does the marker name, and where is it: the footprint alone at its position, or at the fault, or
the graphics at fault?
(e) Does a malformed courtyard still take part in `courtyards_overlap` and the hole checks, with what of it
does close?
*Now: (a) 0.01 mm; (b) all three, as for the outline; (c) one for each fault; (d) the footprint alone, at the
fault: a run's two loose ends, the place shapes first cross by x then y, as `invalid_outline` places one, on
the courtyard layer; (e) not in `courtyards_overlap`, whose region would be a guess; the hole checks take its
first closed loop if it has one, as `physical_hole_clearance` already does.*

**Q5. What makes a courtyard missing?**
(a) No courtyard on either side, or none on the side the footprint is placed on?
(b) `allow_missing_courtyard` exempts a footprint. Does anything else: `board_only`, a footprint with no pads,
such as a logo, or `exclude_from_bom`?
(c) A footprint with graphics on its courtyard layer that close nothing: missing, malformed, or both?
(d) Its marker and layer?
*Now: (a) none on either; (b) only `allow_missing_courtyard`; (c) malformed alone; (d) the footprint alone at its
position, on no layer. The check defaults to ignore, so this reports nothing unless asked.*

**Q6. What does `courtyards_overlap` measure, and when does it report?**
"Courtyard overlap is positive-area overlap on the applicable front/back side; boundary touch passes."
`courtyard_clearance` is "Clearance between footprint courtyards", from a rule alone.
(a) With no rule: is any shared area an overlap, or is there a least area, as rounding along a shared edge
leaves a sliver?
(b) Does a rule's positive `min` report a gap smaller than it, and is touching then a failure? Is that compared
exactly, as `physical_clearance` is, or with the DRC epsilon, as `clearance` is?
(c) Does a negative `min` permit overlap, as for `clearance`?
(d) Which layer is a rule tested on, and which items are `A` and `B`?
(e) Are measured and required values given where no rule applies?
(f) Where is the marker? "Overlap point is not specified."
*Now: (a) area of at least 1e-8 mm², what rounding along a shared edge leaves being less; (b) yes, and touching
fails, compared exactly on the nanometre grid; (c) yes; (d) the courtyard layer, `F.CrtYd` or `B.CrtYd`, with the
two footprints as `A` and `B` in either order; (e) only when a rule applies; (f) the footprints' UUIDs ascending,
at the least point on the nanometre grid of their overlap, or for a gap the nearest point on the first.*

**Q7. Which footprints are compared?**
*Now: every footprint with a courtyard on that layer, front with front and back with back, DNP and excluded ones
too, as the specification keeps them as board geometry. A footprint is not compared with itself, so its own front
and back courtyards never meet.*

## Silkscreen

**Q8. Does `rules.min_silk_clearance` require anything?**
`Project File Format.md` lists it as an implicit DRC minimum, "Silkscreen clearance", and says those are implicit
constraints a rule replaces. The resolution table gives `silk_clearance` "custom rule" and "no requirement when
absent". `drc-items-request.md` asked the same of the text minima, and the answer made them implicit rules on
`F.SilkS` and `B.SilkS`.
*Now: as for text: where no rule is selected, the project's limit is the requirement of every silkscreen check,
and a selected rule replaces it. Without either, 0.*

**Q9. What is silk?**
"Silk includes board and footprint graphics/text on the same side."
(a) Which items: graphics, barcodes, text, text boxes, fields, dimensions, tables and their cells? A pad that lists
`F.SilkS`? A zone on it?
(b) Hidden fields? Text with a knockout?
(c) Is the body what is drawn, strokes and glyphs, as `physical_clearance` takes it?
*Now: (a) all of those on `F.SilkS` or `B.SilkS`, on the board or in a footprint, a table and each cell apart, as for
`physical_clearance`; not pads or zones; (b) hidden fields are skipped, and text with a knockout is what drawing it makes;
(c) yes.*

**Q10. Which two silk items does `silk_overlap` compare?**
Taken at its word, every two lines of a footprint's outline meet where they join, and so overlap.
(a) Two graphics, of one footprint or not?
(b) Text and a graphic of one footprint, such as a reference over its own outline?
(c) Two texts of one footprint, such as the reference and value?
(d) A table and its own cells?
*Now: (a) never, as a drawing's lines meet where they join; (b) and (c) yes, any pair one of which is text, a text
box, a field, a dimension or a table; (d) no, though two cells of a table are.*

**Q11. What are `silk_over_copper` and `silk_mask_clearance`?**
The specification says silk "is checked against other silk, mask apertures, and the board edge": three things,
for four identifiers. `silk_over_copper` shares `DRCET_SILK_CLEARANCE` with `silk_overlap`, and
`silk_mask_clearance` has a marker type of its own.
(a) What does `silk_over_copper` compare silk with: mask apertures, a pad's copper, or all copper on that side's
outer layer, under the mask or not?
(b) And `silk_mask_clearance`? Which constraint sets its distance: `silk_clearance`, or a mask setting such as
`solder_mask_to_copper_clearance`?
(c) Is one the contact and the other the near miss, as `shorting_items` and `clearance` divide copper?
*Now: both compare silk with the mask apertures of its side, under `silk_clearance` (Q8). Silk sharing area with an
aperture is `silk_over_copper`, as it would be printed on what the aperture leaves bare; silk nearer an aperture than
that, touching included, is `silk_mask_clearance`. When `silk_over_copper` is not run, an overlap is
`silk_mask_clearance` at 0, as an overlap of copper is `clearance` when shorts are not run.*

**Q12. What is a mask aperture, for the silkscreen?**
"A mask aperture is effective copper/mask geometry expanded by resolved solder_mask_expansion and local margin."
The resolution table gives `solder_mask_expansion` "custom rule; no requirement when absent", but a pad, its
footprint, the board's `pad_to_mask_clearance` and the project's `rules.solder_mask_clearance` can each give a margin.
Our plan's next step, solder mask, will need all of this; for now:
(a) In what order do those decide a pad's margin? Are a rule and a local margin added, as "expanded by ... and" could
mean, or does one replace the other?
(b) Which of a padstack's records shapes a pad on a mask layer?
(c) Which vias have an aperture? With neither the via nor the board's setup saying whether it is tented, is it? As we
read it now, every via of such a board is open, so silkscreen over any via reports.
(d) What is a via's aperture: its land on that side's outer copper, grown by the board's margin?
(e) Are graphics, text and zones placed on `F.Mask` apertures, as drawn?
(f) A negative margin shrinks the aperture?
*Now: (a) the first of: the pad's own `solder_mask_margin`, its footprint's, the last `solder_mask_expansion` rule's
`opt` selecting the pad on the mask layer, the board's `pad_to_mask_clearance`, the project's
`rules.solder_mask_clearance`, and 0; (b) its side's outer copper record, as drawing a pad on a technical layer already
takes it; (c) a via reaching that side whose `tenting` there, or else the board's, is not `yes`: with neither, it is not
tented, as the drill symbols' protection flags already take an unstated one; (d) yes, from the rule, else the board, else the
project, as for a pad with no margin of its own; (e) graphics and text yes, as drawn, with no margin; zones are not
yet taken; (f) yes, round-cornered either way.*

**Q13. What is `silk_edge_clearance`?**
(a) Which constraint and fallback: `silk_clearance` and `min_silk_clearance`, or `edge_clearance` and
`min_copper_edge_clearance`?
(b) What is the edge: Edge.Cuts alone, or `Margin` too, as for copper? Centre lines?
(c) Is silk wholly outside the board, touching no edge, a violation?
(d) One result for a silk item, of the nearest edge, as `copper_edge_clearance` gives, or one for each edge it comes near?
(e) Does silk touching or crossing the edge report with nothing required, as copper's does? Is the DRC epsilon taken off?
(f) What are its marker's roles: the edge then the silk, as for copper, or ascending?
*Now: (a) `silk_clearance` for the silk item and the edge's shape, on the silk layer, else `min_silk_clearance`, else 0;
(b) Edge.Cuts alone, by its centre lines, a filled closed shape being the area it fills, board or footprint shapes, valid
outline or not; (c) no; (d) one, of the nearest, equally near ones by the least point and then UUID; (e) contact always
reports, but for a negative requirement, compared exactly with no epsilon; (f) the two UUIDs ascending, at the nearest
point on the first.*

**Q14. How are the silkscreen's distances compared, and on what layer are rules tested?**
*Now: exactly, on the nanometre grid with no epsilon, as `physical_clearance` is. A positive requirement reports anything
nearer, touching included; 0 reports only shared area, so touching passes (but see Q13(e)); a negative one permits
anything. A rule is tested on the silk layer, the silk item and the other being `A` and `B` in either order: another silk
item, the pad, via or graphic whose aperture it is, or the Edge.Cuts shape.*

**Q15. What are the silkscreen checks' markers?**
None is in the compatibility table.
*Now: the two items' UUIDs ascending, the fallback, at the least point on the nanometre grid of their overlap, or for a gap
the nearest point on the first; one violation for each pair on each silk layer, its location on that layer.*

## Elsewhere

**Q16. Which are the "older courtyard booleans"?**
"Older courtyard booleans map to missing_courtyard and courtyards_overlap." Which project or board keys are they, and
how does each value map: `true` to the default severity and `false` to ignore?
*Now: not read.*

**Q17. What do the other footprint checks test?**
`footprint`, `footprint_type_mismatch`, `footprint_scaled_with_pads`, `mirrored_text_on_front_layer`,
`nonmirrored_text_on_back_layer` and `item_on_disabled_layer` have identifiers, severities and marker types, and nothing
more. They need no schematic or library, so for a later step: what does each test, of which items, and what are their
markers?
*Now: not checked; `Report::skipped` lists them as not implemented. `lib_footprint_issues` and `lib_footprint_mismatch`
are likewise listed, though they need libraries.*
