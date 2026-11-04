# Request: questions on checking footprints, text and layers

**Answered.** The answers are in `Design Rule Checking.md` and `PCB File Format.md`, and the checks follow them:
Q1 against what we did, `rules.min_silk_clearance` holding of silk against silk alone; Q2, Q4 and Q5 as we did, with
the special pads that say nothing of a footprint's type named; Q3 a violation for each number; and Q6 as we did, but
for ends joining within 0.02 mm.

Thank you for specifying `footprint`, `footprint_type_mismatch`, `footprint_scaled_with_pads`,
`mirrored_text_on_front_layer`, `nonmirrored_text_on_back_layer` and `item_on_disabled_layer`, and for the last
answers on courtyards and the silkscreen. Those checks now run, from "Standalone footprint and text checks" in
`Design Rule Checking.md`, and these are the choices it leaves. As before, each question says what we do now, so
"yes" is enough where that is right. Q1 changes what real boards report the most, so please take it first.

## Silkscreen

**Q1. Where does `rules.min_silk_clearance` hold, now that a rule is tested on the target's layer?**
"The rule layer is the target layer, so a copper-, mask-, or silk-layer selector matches the layer of the other
geometry." The implicit rule is "`rules.min_silk_clearance` on F.SilkS and B.SilkS". If that is a rule selecting
those two layers like any other, then silk against copper is tested on F.Cu, where it does not apply, and silk is
held to it only against other silk: against a pad, its mask opening or the board's edge, only contact would report.
If "on F.SilkS and B.SilkS" means silk on those layers, it holds of every comparison.
(a) Which is it?
(b) For `silk_edge_clearance`, is the target's layer Edge.Cuts?
*Now: (a) the second: where no rule is selected, the project's limit holds of every comparison silk takes part in;
(b) yes, so a rule selecting Edge.Cuts reaches it.*

## Footprints

**Q2. What type do a footprint's pads imply?**
"`footprint_type_mismatch` examines a footprint's declared SMD or through-hole attribute against the type implied
by its pads."
(a) Is it through-hole if any pad is plated through-hole, whatever surface pads it has too?
(b) What do connector pads and non-plated holes imply?
(c) A footprint declaring both `smd` and `through_hole`?
*Now: (a) yes, and else surface-mount if any pad is a surface pad; (b) nothing; (c) no declared type, so nothing to
compare.*

**Q3. How many results does a malformed net tie give?**
"`footprint` reports malformed net-tie declarations: an unknown pad number or a duplicate pad number within a
declared net-tie group. It names the footprint alone at its position." Each result for one footprint would have
the same marker.
*Now: one for a footprint, however many unknown or repeated numbers its groups have. A group with no numbers in it is
not malformed.*

## Text

**Q4. Which layers are "hidden"?**
"Disabled or hidden layers and invisible text are skipped." A board's file says which layers it has, but not which
are shown: that is the board's local state (`.kicad_prl`), which a check of the board alone does not have.
*Now: a layer the board does not have is skipped; no layer is taken as hidden.*

## Layers

**Q5. Which items does `item_on_disabled_layer` take?**
"It reports a graphical or routed item placed on a disabled copper layer; an SMD or connector pad whose principal
layer is disabled; and a via whose top or bottom layer is disabled. Through-hole pads and footprint zones are not
reported by this check."
(a) Is text, a text box, a dimension, a table or a barcode a "graphical" item?
(b) "Footprint zones are not reported": is a zone on the board, in no footprint, reported if one of its layers is
disabled?
(c) What is a pad's "principal layer": the first copper layer its `layers` lists?
(d) What is a disabled copper layer: one of `F.Cu`, `B.Cu` and `In1.Cu` to `In30.Cu` that the board's layer table
does not list?
*Now: (a) yes, all of them; (b) no; (c) yes, a wildcard never naming a disabled one; (d) yes.*

## Courtyards

**Q6. What makes a courtyard malformed?**
This is Q4(b) of `drc-courtyards-request.md`, which the answers did not reach: "Courtyard cache creation chains the
footprint's courtyard graphics and reports malformed construction faults individually."
*Now: what would make the board's outline invalid: a run that does not close, its ends joined within 0.01 mm; a loop
crossing itself; two loops crossing; and one loop drawn twice. Loops that only touch are no fault.*
