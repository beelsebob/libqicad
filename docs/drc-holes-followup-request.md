# Request: what the answers on holes leave open

**Answered.** The answers are in `Design Rule Checking.md` and `PCB File Format.md`, and the
checks follow them. What they leave is in `drc-holes-last-request.md`.

Thank you for the answers on holes. We have changed the checks to follow them, and added
`microvia_stack_not_filled`, `malformed_microvia_stack_span`, `microvia_crosses_core` and
`through_hole_pad_without_hole`. Applying them left the questions below.

Please answer each numbered question, and add the answers to the relevant document in
its existing style. Each question says what we do now, so "yes" is enough where that
is right. Q1 to Q3 change what real boards report the most, so please take them first.

## What changes results on real boards

**Q1. Do stacked microvias really report `holes_co_located`?**
Hole-to-hole "is skipped when the two vias have no copper layer in common; it does not
require two shared layers", and coincident centres are co-located. So the two hops of
any coaxial stack, sharing the layer one lands on, report `holes_co_located`, and could
report `hole_to_hole` too. Every `stacked` `via_stack` would warn, on a design the format
provides for.
*Now: as written. A stack of three gives two such warnings.*

**Q2. Does a rule with a `layer` apply to a check tested without a layer?**
`hole_size`, `hole_aspect_ratio` and `hole_to_hole` "are evaluated without a layer; a
layer-restricted custom rule is therefore not a way to set a separate drill limit for each
layer." That fits two readings: the rule never applies, or it applies whatever its
`layer` says.
*Now: it never applies, as no layer is under test for its selector to take, and
`Report::warnings` names it, so that a limit silently not holding can be seen.*

**Q3. Does a fill keep clear of a hole's enlarged shape?**
Hole clearance now uses "an enlarged hole on a layer affected by backdrilling or
post-machining". `PCB File Format.md` describes a fill's gap from a drill, and does not
mention this. If a fill keeps clear of the primary drill alone, then a fresh fill can break
`hole_clearance` at a backdrilled via.
*Now: fills are unchanged, so it can.*

## Words we had to read

**Q4. What is a "ghost" via layer?**
`via_diameter` excludes "ghost layers", and "ghost via layers are skipped" for
`annular_width`. Nothing else in these documents uses the word.
*Now: a layer outside the via's span (a `custom` padstack can have records for those),
or between the ends of a `start_end_only` via, as neither has "an applicable land".*

**Q5. Which layers are "non-copper physical layers", and what is compared on them?**
*Now: layers named `*.SilkS`, `*.Mask`, `*.Paste` and `*.Adhes`, not `*.Fab`, `*.CrtYd`,
`Edge.Cuts` or user layers. On them we compare graphics, barcodes, text, text boxes,
dimensions and tables, but not pads (whose mask and paste shapes are no separate physical
item) or zones. A hole reaches a side's layers if it goes through the outer copper layer
on that side. It takes its shape on that copper layer.*

**Q6. Is that one question of a hole against another item's hole?**
`physical_hole_clearance` applies "when at least one physical participant has a hole".
*Now: a hole is compared with the other item's copper. Two vias with no land where they
pass are compared by `hole_to_hole` alone.*

## Post-machining

**Q7. Which layers does post-machining affect, and how wide is it there?**
`PCB File Format.md` gives `size`, `depth` and `angle`, and says nothing of how they reach
the copper layers. The same document says post-machining needs a stackup, and that an
implementation without one must expose it as unsupported.
(a) Is a layer affected if `depth` passes its top, measured from the outer copper's top?
(b) Is a countersink's width on a deeper layer its `size` less the taper, or its `size`?
(c) With no `depth`, or no stackup, is only the outer layer affected?
*Now: (a) yes, (b) its `size`, (c) yes, without a warning.*

**Q8. Do vias have post-machining?**
The canonical via-member order lists "backdrill/post-machining records", and
`track_on_post_machined_layer` speaks of a post-machined via, but the via record's own
description gives only `backdrill` and `tertiary_drill`.
*Now: we read them from a via as from a pad.*

## Aspect ratio

**Q9. How deep is a via, exactly?**
"The stackup thickness between the via's endpoint copper layers", and for a through-hole
pad "the full stackup thickness". Please confirm:
(a) between means without the two end layers' copper, so that a through via and a
through-hole pad of one drill have different ratios;
(b) "full" takes in mask and silk where the stackup gives them a thickness, and a layer
that gives none counts for nothing, except that copper or a dielectric with none means
the depth is unknown.
*Now: both.*

**Q10. What is the "default" stackup?**
"The board's effective stackup, including its default when no explicit stackup is stored,
supplies that depth." No document describes one, and `Design Rule Checking.md` also says a
run "must not invent a ... fabrication stack".
*Now: a hole through the whole stack takes `general.thickness`. A via between other layers
has no depth, which `Report::warnings` counts, or `Report::skipped` says `needs_stackup` if
no hole had one. Please give the default's layers and thicknesses if we should use it, and
what it is with no `general.thickness`.*

## Stacks

**Q11. What exactly is stacked?**
"Microvias whose holes overlap at a shared landing layer", and "the top microvia of the
derived column".
(a) Is overlap positive area, so that holes only touching are not stacked?
(b) Must one's lower end be the other's upper end, so that two microvias over the same
span, or both landing on one layer from one side, are not stacked?
(c) Where a stack forks, is its depth the longest way down, reported on each top?
(d) Is `microvia_crosses_core` unavailable with no stored stackup, or does it fall to Q10?
*Now: (a) yes, (b) yes, (c) yes, (d) unavailable, if the board has a microvia.*

**Q12. What are the markers of the new microvia checks?**
None is in the marker table.
*Now: `microvia_stack_not_filled` and `microvia_crosses_core` have the microvia alone, at
its position. `malformed_microvia_stack_span` has the generated record's UUID alone, at its
`origin`, and also reports a record whose `start_layer` or `end_layer` is not on the
board, or that has no hops. A member that is not a microvia is no hop.*

## Padstacks

**Q13. What is the whole of `padstack` and `padstack_invalid`?**
You give them as "for example" and "such as", so two implementations cannot agree from
that. Please list every condition each reports, or say that those lists are complete.
*Now: neither is implemented, and both stay in `Report::skipped`. Please also say what
makes a drill "valid" for `through_hole_pad_without_hole`: we report a plated pad with no
`drill`, or one with no size.*

## The rest

**Q14. How many results does a padstack make?**
`via_diameter` "is evaluated once for every distinct flashed via-padstack layer".
*Now: one for each distinct measurement against each distinct bound, naming layers only if
some of its lands are not at fault. So `front_inner_back` lands all one size, all too narrow,
make one result, not three. The marker holds no layer either way, so one exclusion covers
them.*

**Q15. Does a rule stating only `opt` replace a project limit?**
"A selected explicit custom rule replaces the corresponding implicit rule."
*Now: yes, so `(constraint via_diameter (opt 0.5mm))` leaves no minimum. A rule stating no
value at all selects nothing.*

**Q16. Should older text go?**
These still stand beside the new section, and read differently. We follow the new one.
- "Hole clearance compares a primary drill against other-net copper", against the enlarged
  hole.
- "Exact coincident drill centres report holes_co_located", against nearer than the
  epsilon.
- "Padstack checks use the effective layer's actual land, drill, offset, and flash state",
  against connectivity-driven removal not suppressing them.
- "Post-machining ... must expose these as unsupported", against using it to enlarge holes.
