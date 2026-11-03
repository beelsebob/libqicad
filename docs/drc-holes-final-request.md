# Request: what is left on holes and pads

**Answered.** The answers are in `Design Rule Checking.md`, and the checks and zone filling
follow them.

Thank you for those answers. We have changed the checks and zone filling to follow them,
and implemented `padstack` and `padstack_invalid`, so every check on holes and pads now
runs. None of these stops anything, and each says what we do now, so "yes" is enough where
that is right. Q1 is the one that changes results the most.

**Q1. Which layer is a one-record land evaluated on?**
A normal via "is checked once, not once per copper layer it spans", but "`via_diameter` and
`annular_width` are evaluated per effective copper layer", and a rule may name a layer. If
`(layer "In1.Cu")` sets a limit on a plain through via, does it hold? And with a backdrill
on some of its layers, which ring is the one result about?
*Now: rules are tried on every layer the record covers, and the worst finding is the one
result. So that rule holds, and the ring reported is the narrowest. The same goes for the
inner record of `front_inner_back`.*

**Q2. Does `start_end_only` take away a padstack's lands?**
Padstack geometry checks "do not follow connectivity-driven land removal", and
`start_end_only` keeps the end lands "regardless of connectivity", so is not that.
*Now: a via with it has no land between its ends to check.*

**Q3. How far is a layer from the opposite face?**
Post-machining distance "starts after an external source foil and uses the centre of an
internal destination foil". For a front operation reaching B.Cu, which is external, there
is no such centre.
*Now: to its near side. And the foil at the operation's own face is at 0.*

**Q4. Is a post-machining operation on the outer layer also unplaced without a stackup?**
"Otherwise report that operation as context-required rather than assuming a layer span."
But the foil at its own face needs no stored distance.
*Now: with no stored stackup it is applied to no layer at all, and `Report::warnings` says
how many holes that left, though `hole_to_hole` still counts its size.*

**Q5. Please confirm these readings of the padstack conditions.**
(a) "A trapezoid delta larger than its land": each component against the side it changes,
as the land is built, so `DX` against the height and `DY` against the width, and equal is
not larger.
(b) The mask and paste margins are the pad's own, else its footprint's, and not the
project's `rules.solder_*`.
(c) A paste dimension is its size plus twice the margin plus twice the ratio times that
size, and is only asked of a pad with a paste layer. `PCB File Format.md` gives no formula.
(d) A custom pad is not held to the paste condition, having no one size to measure.
(e) "Leaving no copper" and "not contained" are judged on each copper land, whole, against
the primary drill, a hole only touching the land's edge being contained. A non-plated hole
with no copper land has none for its centre to be off.
(f) "An SMD pad on the wrong mask/paste side" takes a wildcard into account, so `*.Mask` on
a pad of one side is the wrong side too.
*Now: all six.*

**Q6. Does a pad with `(drill 0)` report twice?**
"A drilled pad whose drill is no larger than 0.000004 mm" and "no positive primary drill
width" both describe a `(drill 0)`.
*Now: such a pad reports both `padstack_invalid` and `through_hole_pad_without_hole`, as
"multiple structural conditions may produce multiple diagnostics".*
