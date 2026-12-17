# Request: follow-up questions on updating the board from the schematic and back

Thank you for the answers in [Schematic and Board Synchronization](Schematic%20and%20Board%20Synchronization.md).
We have followed them, taking 10.0.7's results where the comparison gives them. These questions
are about what they leave open. As before, please do **not** describe how KiCad's editors do any
of this. We want only what the result in the files should be.

Please answer each numbered question, and add the answers to the guide in its existing style. Each
says what we now do, so "yes" is enough where that is right.

## Update PCB from Schematic

**Q1. What counts as an empty board for placing added footprints?**
*Plan: a board with no items at all (tracks, drawings, zones, footprints, groups). One with only
text or only a drawing on a user layer is not empty, so with no board edges its added footprints
go to the origin. Is that right? Do several added footprints all go to the same point, or is each
offset from the last?*

**Q2. Which way does a new footprint field face?**
*Plan: a new field is hidden on the Fab layer of the footprint's side, at its anchor, with the
board's default text size and thickness, at angle 0 in the footprint's frame (so it turns with
the footprint). Is that the "applicable orientation", or is a field's angle kept upright on the
board?*

**Q3. How is a group's board UUID made from the transferred identity?**
*Plan: a schematic group's transferred identity is its sheet's UUID prefix followed by its UUID
(`/SHEET-UUID/GROUP-UUID`). The board group takes the last part. If two uses of a sheet bring the
same group UUID, the second is left out with a warning. 10.0.7 "separates copies from repeated
uses of a sheet": what UUID does each copy's board group get? How are nested schematic groups
stored on the board (a board group whose members include another group's UUID)? When a whole
grouped sheet brings its descendants into a board group, which UUID is that group's?*

**Q4. Do netless pads stop copper from taking a net?**
*Plan: copper joined to pads takes the one net those pads now have, ignoring pads that have no
net. Copper joined to pads on two nets keeps its net. Is a joined pad with no net a conflict, or
is it ignored as we ignore it?*

**Q5. What does "a pad previously connected to its fill" mean in file terms?**
*Plan: a pad on the zone's old net whose position lies inside a stored fill polygon of the zone on
a copper layer the pad has. Pads are taken in board order, footprints in their file order. Should
it instead be pad copper touching the fill, or a thermal or solid connection? A zone with no
stored fill uses only the net rename. Is that right?*

**Q6. What does "a name starting with a present net name" cover?**
*Plan: a zone whose net is not in the netlist is left alone if its name begins with the name of a
net the netlist has (for example a zone on `/GND_1` when the netlist has `/GND`). This is checked
before any repair. Is that the test? Does it also apply to stitching vias?*

**Q7. What do the alternatives of a component in a reused sheet get?**
*Plan: each use is a separate component in the netlist, so each use gets its own set of
alternatives. Is that right?*

## Update Schematic from PCB

**Q8. Which UUIDs do the pins of a swapped unit get?**
*Plan: the guide says pin UUIDs are not reassigned by pin name. We give the new unit's pins, in
their library order, the UUIDs of the old unit's pins in the same places; extra pins get new
UUIDs. Does each pin instead keep the UUID stored for its number, or get a new one? Are pins of
other units on the same placed symbol kept?*

**Q9. Where does a pin swap's edited definition go when other symbols share it?**
*Plan: the edit changes the symbol's cached definition in its own file. If no other placed
symbol in that file uses that cache name, it is edited where it is. Otherwise the edited copy is
cached under the first free `ITEM-NAME_1`, `ITEM-NAME_2`, and so on, and that name goes in the
symbol's `lib_name`, as for replacing a symbol. Is that right? Is "shared across projects" a symbol
whose `instances` list more than one project?*

**Q10. What is a pin swap's eligibility in file terms?**
*Plan: the symbol's sheet is used once, its `instances` name one project, the two pins are of
the same body, and each pin maps to exactly one pad whose number is the pin's own. Is a
`pin_map_override` or a stacked pin a reason not to swap?*

**Q11. What happens to a connection named through a bus?**
*Plan: when the connection's name comes from a bus entry with no label on the connection, we
add a local label at the pin, as for one named by an ordinary pin. Is that right, or is it left
alone?*

**Q12. How does the resolved-driver fallback show in the files?**
*Plan: we take the strongest naming item of the whole connected piece in that sheet instance. A
power symbol driving it always gives the diagnostic. 10.0.7 can instead write the new name into
a power symbol's Value when it is "reached through the fallback". When is a power symbol reached
that way, rather than found directly: is it one not wired to the pin's own wire?*

**Q13. Are references with text variables skipped?**
*Plan: when a symbol's Reference field holds a text variable, its instance references are not
changed. Is that right, or is only the field text protected?*
