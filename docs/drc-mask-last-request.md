# Request: the last of the solder mask

**Answered.** The answers are in `Design Rule Checking.md`, and the check follows them: Q1 yes; Q2 no, a simple
aperture is compared with no other opening, a graphic with one pad's opening or two graphics making no bridge;
Q3 yes, touching included; Q4 and Q5 no item represents a net pair, each two items a simple aperture collects of
two nets being a result of their own, marked between them; Q6 a bridge measures nothing; Q7 partly, the
footprint attribute counting through one item of a pair, in a direction KiCad's traversal decides; Q8 (a) any
`solder_mask_expansion` rule decides every pad's and exposed copper's margin, 0 where none selects it, (b) a
pad's margin is the same on both sides. Follow-ups gave the cap of 199 results and their order (the back first, then UUIDs by bytes, then X and Y), one track kept in
a simple aperture's collection, and the layers `bridged_mask` is tested on. The conventions left ours are marked
* in `Board.hpp`: chiefly the direction of a pair, which is the first by UUID here.

Thank you for the second answers. `solder_mask_bridge` now follows them: openings compared in pairs only under
the board's `solder_mask_min_width`, meeting or nearer than it, unless both are on one net; simple apertures
joining each two named nets they reach, pads through their openings included; no persisted layer; a short no
waiver; and outer copper naming the mask in its `layers` as an opening, which the reader now keeps. These are the
choices that leaves. As before, each question says what we do now, so "yes" is enough where that is right. Q1 and
Q2 change what real boards report the most, so please take them first.

The departure on exact curves stands, as before: openings are copper offset by margins with their arcs kept, and
distances are exact, where the section says to flatten at `rules.max_error`.

**Q1. Is a pad's own opening reaching another item's copper a bridge, whatever the width?**
The report kind covers "these candidate failures" (two openings) "and a simple mask-only aperture that exposes
copper", but `solder_mask_to_copper_clearance` "makes nearby different-net copper a solder-mask-bridge candidate
even without direct overlap" when "testing an aperture against outer-layer copper", which reads as a pad's opening
too. A track of another net under a pad's expanded opening is then a bridge on a board with no least web.
*Now: yes: the opening of a pad, a via or outer copper naming the mask, reaching another item's copper, is a direct
candidate of the two, under the direct filter (one positive net skips it, no net does not), with
`solder_mask_min_width` 0 or not. Please confirm or correct this one first.*

**Q2. Are simple apertures compared with other openings in pairs too?**
"Two distinct effective openings are candidates when they intersect", and "a direct otherwise-eligible pair that
includes a non-positive net remains a candidate". A graphic on the mask has no net, so with any least web it is a
candidate with every pad's opening it meets, besides what its own collection finds; and two graphics of one drawing
on the mask, meeting where they join, are a candidate of each other.
*Now: yes, as written: with a least web, a graphic meeting a pad's opening reports with the pad, and two graphics on
the mask that meet report together, unless something exempts them.*

**Q3. What does a simple aperture reach through openings?**
"This includes a pad reached through its own expanded opening." *Now: the pads, vias and outer copper naming the mask
whose openings it meets, touching included; copper it only touches, with no clearance, it does not reach.*

**Q4. Which two items represent a net pair a simple aperture joins?**
"It then reports each distinct unordered positive-net pair", with "its two copper participants".
*Now: of the items of the two nets, the two not exempt that come nearest, by their copper, those equally near by
UUID.*

**Q5. Where is the marker of a pair with an item that has no copper?**
"The midpoint of the nearest points of the two copper participants on the corresponding outer copper layer." A
graphic on the mask, or a pad on the mask alone, has none. *Now: such an item is taken by its opening.*

**Q6. What is measured?**
*Now: two openings compared in a pair have their distance, 0 when they meet, against `solder_mask_min_width` as the
board minimum; an opening reaching copper, and a simple aperture's pair, have no measurement.*

**Q7. What does "evaluated through that footprint" take in?**
*Now: an opening reaching copper is evaluated through its own item's footprint, so what another item's opening finds
of an allowing footprint's pads still reports; two openings compared are evaluated through both, so either's
footprint allows them; and a simple aperture through its own footprint.*

**Q8. Two remaining details of margins.**
(a) "A rule selection with no `opt` supplies no margin": is that a margin of 0, or on to the item's own margin? It is
said of pads; does it hold of outer copper naming the mask too?
(b) The "per-side padstack margin" is still undocumented: the padstack's mask records have no grammar in
`PCB File Format.md`.
*Now: (a) 0, for both; (b) the pad's `solder_mask_margin`, for either side.*
