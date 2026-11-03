# Request: last questions on holes

**Answered.** The answers are in `Design Rule Checking.md`, `PCB File Format.md` and
`Footprint File Format.md`, and the checks and zone filling follow them. What they leave is
in `drc-holes-final-request.md`.

Thank you for the answers to the follow-up. We have changed the checks and zone filling to
follow them. Applying them left the questions below.

Please answer each numbered question, and add the answers to the relevant document in
its existing style. Each question says what we do now, so "yes" is enough where that
is right. Q1 and Q2 stop us finishing something, so please take them first.

**Q1. What exactly is the default stackup?**
"KiCad constructs its default from the enabled copper-layer count and board thickness:
enabled copper foils separated by equal dielectrics, with alternating core and prepreg
classifications", and a clean-room implementation "must reproduce that documented default".
To do that we need:
(a) how thick each foil is, as without it the dielectrics' thickness cannot be worked out;
(b) whether the first dielectric from the front is core or prepreg, as without it we
cannot say which microvias cross a core;
(c) what thickness to use when the board has no `general.thickness`.
*Now: with no stored stackup, a hole through the whole stack takes `general.thickness`. A
via between other layers has no depth, and `microvia_crosses_core` cannot be run, so both
are reported as needing a stackup.*

**Q2. What are the limits in `padstack` and `padstack_invalid`?**
The conditions are now listed, thank you, and we will implement them once these say when
they fire. Please give, for each, the number or the test:
(a) a drilled pad "whose drill is too small to construct";
(b) "an excessive chamfer";
(c) "ineffective negative local clearance": is that any negative `clearance` on a pad?
(d) "an excessively negative mask or paste margin";
(e) "an excessive round-rectangle radius";
(f) which of the fiducial, test-point, heatsink, castellated, BGA, mechanical and press-fit
properties are incompatible with which plating and attribute.
*Now: neither check is implemented, and both are reported as not run.*

**Q3. Is a via's post-machining angle really in tenths of a degree?**
`PCB File Format.md` gives a via `(angle TENTHS-DEGREES)`, and `Footprint File Format.md`
gives a pad `(angle ANGLE)`, which elsewhere means decimal degrees.
*Now: each as written, so a 90 degree countersink is `(angle 900)` on a via and `(angle 90)`
on a pad.*

**Q4. Please confirm how post-machining is measured.**
(a) Is a countersink's angle the whole angle of the cone, so that 90 degrees narrows it by
twice its depth?
(b) Is a layer's distance from a face taken to its nearer side, through copper and
dielectric only, so that mask does not count and the outer copper is at 0?
(c) A counterbore that states no depth has an effective depth of 0, so reaches no layer,
though `hole_to_hole` still counts its size as the largest hole made there?
*Now: all three.*

**Q5. Does a connected same-net fill keep clear of an enlarged hole?**
Filling uses the enlarged hole "when it builds a drill clearance", and "a freshly refilled
zone must not be allowed to collide with a backdrill or post-machined opening". But a
connected same-net via or pad builds no drill clearance, as its drill "does not create a
hole in the cached zone fill".
*Now: it stays whole, as a connected drill does, unless a `physical_hole_clearance` rule
asks otherwise of a via. So a same-net fill can run across a backdrill, and no check
reports it, as `hole_clearance` is between nets.*

**Q6. Does a microvia near another kind of hole take part in hole-to-hole?**
"Microvias are not themselves queried by this mechanical hole-to-hole pass." That could
mean they are never compared, or only that the pass does not start from one, so that a
through via can still find one nearby.
*Now: never compared, with any hole.*

**Q7. What is a pad's or zone's "effective physical shape" on a technical layer?**
`physical_hole_clearance` compares a hole "against the other item's effective physical
shape" on mask, paste and the like.
*Now: graphics, barcodes, text, text boxes, dimensions and tables on those layers, but not
pads' mask or paste apertures, which are openings rather than material, or zones.*

**Q8. Which layer is a via with no padstack evaluated on?**
`via_diameter` is "evaluated once for every distinct flashed via-padstack layer", and also
"per effective copper layer". A via with no padstack has one padstack layer but many
copper layers, and a rule may name one of them.
*Now: every layer it spans. Results of one measure against one bound merge, so it reports
once, naming a layer only if a rule or a backdrill sets that layer apart.*

**Q9. Are a `custom` padstack's layers outside the via's span really measured?**
Ghost layers are defined only for `front_inner_back`, and the text says a ghost "does not
mean every layer outside the via span". So we measure every layer of a `custom` padstack,
including F.Cu by the top-level size, even on a layer the via does not reach, where it has
no copper to show.
*Now: yes, as that reads.*

**Q10. Please confirm these smaller choices.**
(a) At a fork in a stack, as the native choice is not defined, we take the continuation of
the lowest UUID, then the earliest on the board, so that our results are at least
repeatable. It need not match KiCad's.
(b) A via's "starting" foil is the first of its `layers`, whichever way up that is.
(c) `malformed_microvia_stack_span` treats a `start_layer` equal to its `end_layer` as an
invalid endpoint.
*Now: all three.*

**Q11. Should these older sentences change?**
- "Padstack checks use the effective layer's actual land, drill, offset, and flash state",
  against connectivity-driven removal not suppressing them.
- "Post-machining ... must expose these as unsupported/context-required", against now
  using it to enlarge holes.
