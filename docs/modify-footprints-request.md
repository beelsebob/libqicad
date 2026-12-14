# Request: questions on changing and replacing placed footprints

We are adding a way to choose a board's placed footprints by their fields and attributes and then
change them. A change can set fields, set flags, move or flip a footprint, change its local overrides,
or replace its content with another footprint from the library tables. Replacing it with the same
library ID updates it from the library. These questions ask what the files allow and what a
replaced footprint must keep. As before, please do **not** describe how KiCad's editors do any of
this. We want only what the stored members *mean* and which combinations are valid.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Each says what we plan to do, so "yes" is enough where that is right.

**Q1. When a placed footprint's content is replaced by a library footprint, what must it keep?**
*Plan: it keeps the following:*

- *Its placement (`transform`/`at`, scale, side), `locked` and `placed`.*
- *Its own UUID, so groups and other references to it still hold.*
- *`path`, `sheetname` and `sheetfile`.*
- *Its variants.*
- *Its component classes.*
- *Every field value it had. A field takes its position, layer, effects and visibility from the new
  footprint when that footprint has a field of the same name. Otherwise it keeps its own.*

*It takes everything else from the library: graphics, pads, zones, `attr`, `descr`, `tags`,
`height`, private layers, net-tie and jumper groups, the local overrides, `units`, models and typed
bodies, embedded files and custom properties. It ignores any board-instance members the library
file happens to carry (`path`, `sheetname`, `sheetfile`, `placed`, pad `net`, `pinfunction` and
`pintype`). Is anything in the second list board state that must survive, or anything in the first
something that must come from the library?*

**Q2. How are a replaced footprint's pads matched to its old ones?**
*Plan: by pad number. A new pad whose number an old pad had keeps that pad's `net`, `pinfunction`,
`pintype` and UUID. When several pads share a number (for example jumpers, or a thermal pad split in
parts), they are matched in document order among pads of that number. A pad with an empty number
matches nothing and gets no net. A new pad with no match has no net, and an old pad with no match is
dropped. Is there any rule that a net assigned to a number must reach every pad of that number on the
board?*

**Q3. Which UUIDs must a replaced footprint's other children get?**
*Plan: every child but a matched pad gets a fresh UUID, because the same library footprint may be
placed many times on one board. Field UUIDs are kept where the field is kept. Must child UUIDs be
unique across the whole board, or only within a footprint? Does anything outside the footprint (a
group, a constraint, a generated item) refer to a footprint's child by UUID, so that it would be left
dangling?*

**Q4. Which footprint fields may be removed?**
*Plan: every field but `Reference` and `Value`. Are `Datasheet` and `Description` required
properties of a footprint, in the sense that a reader expects them or recreates them? Is a
`Description` property a separate thing from `descr` ("Library Description"), so that setting one
leaves the other alone?*

**Q5. Where does a new user field go?**
*Plan (our own convention): hidden, at the footprint's origin, unrotated, on the Fab layer of the
footprint's side, in 1 mm text with the default stroke. Does the format require a footprint field
to be on any particular layer (or to be on a layer of the footprint's side), or is any layer valid?*

**Q6. Which combinations of `attr` atoms are valid?**
*Plan: the footprint type is one of `smd`, `through_hole` or neither ("unspecified"). Setting one
removes the other. `board_only` is a separate flag, independent of the type. Is a file with both
`smd` and `through_hole` valid, and if a reader meets one, which wins? Is `board_only` really part of
the type, so that it excludes `smd` or `through_hole`?*

**Q7. How can a local override of zero be stored, and how is "no override" written?**
*Plan: `solder_mask_margin`, `solder_paste_margin`, `solder_paste_margin_ratio` and `clearance` mean
"no override" only when absent. `zone_connect` means it when absent or `-1`, and a writer omits it
then. We believe a stored paste margin of `0` is read as "no override" rather than as an override
of zero. Is that so, and for which of these members? If so, should setting an override to zero
fail, since it cannot be represented, or be written as absent with a warning?*

**Q8. What does a back-side footprint's stored rotation mean, and what does flipping do to it?**
*Plan: the stored rotation is the angle as the file holds it, counter-clockwise on screen, on either
side. Moving a footprint to the other side mirrors it about a vertical line through its origin, as
the board's existing flip does, which negates that angle (mod 360°). Is the stored angle of a
back-side footprint measured as the board is seen from the front? Does flipping change anything
else besides children's layers and positions, such as `private_layers`, `stackup`, or the models'
offsets and rotations?*

**Q9. Are the stored component classes a footprint's whole assignment?**
*Plan: `component_classes` holds the classes assigned to this footprint, a set whose order and
duplicates mean nothing. We write it sorted and without duplicates, and omit it when it is empty.
Do classes that rules assign dynamically ever get stored there? If they do, overwriting the list
would lose them.*

**Q10. Does `placed` mean anything that moving a footprint should change?**
*Plan: no. `placed` is stored as it is set and is left alone when a footprint moves, flips or is
replaced. Is it purely informational, or does moving a footprint imply a value for it?*

**Q11. Are footprint references required to be unique on a board?**
*Plan: no. A change that gives two footprints the same reference only produces a warning. Is a board
with duplicate references valid, and is a reference of `REF**` or an empty one allowed on a placed
footprint?*

**Q12. Which models are a footprint's model list?**
*Plan: only `(model PATH ...)` records, in order. A typed extruded body is not one of them. Changing
a path keeps that record's `hide`, `opacity`, `offset`, `scale` and `rotate`. Is the order of model
records significant? May a path that names an embedded file be changed to an ordinary path (or the
reverse) without changing anything else in the footprint?*

**Q13. How do variants relate to a replaced footprint?**
*Plan: a variant's field override names a field. When a replaced footprint no longer has that field,
the override is kept anyway, and a warning is reported. A variant's `dnp` and `exclude_from_*`
overrides are kept as they are. Is a variant field that names no field of the footprint valid?*
