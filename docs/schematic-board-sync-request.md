# Request: questions on updating the board from the schematic and back

We have added both operations that [Schematic and Board Synchronization](Schematic%20and%20Board%20Synchronization.md)
describes: one updates a board from its schematic (or from a native board-transfer netlist), and
one updates the schematic from the board. Where the guide was silent we made a guess. These
questions ask whether each guess gives the files KiCad would write. As before, please do **not**
describe how KiCad's editors do any of this. We want only what the result in the files should be.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Each says what we plan to do, so "yes" is enough where that is right.

## Update PCB from Schematic

**Q1. What are the options' defaults?**
*Plan: re-link by reference off, replace footprints on, delete footprints with no symbols off,
override locks off, group footprints off, update fields on, remove extra fields off. Are those the
defaults a fresh project starts with, and are any of them stored in the project file?*

**Q2. Where does an added footprint go?**
*Plan: at the board origin, on the front, unrotated, unlocked. "Presented for placement" is the
editor's business, and the file only gets the footprint where it is. Should a footprint whose
library definition is on the back (or whose library has another default side) go there instead?
Should `placed` be absent?*

**Q3. Which `path` does a footprint of a multi-unit component get?**
*Plan: if the footprint's existing `path` belongs to any unit of the component, it is kept.
Otherwise it gets the path of the unit the netlist names last for that component (the netlist's
representative unit). Which unit's path should a new footprint get?*

**Q4. How is the netlist's `~` value handled?**
*Plan: a component whose value is `~` gives the footprint an empty Value field. Is that right, or
does the footprint get `~` literally?*

**Q5. What are `sheetname` and `sheetfile`?**
*Plan: `sheetname` is the netlist component's `sheetpath` `names` attribute as it stands (for
example `/Power/`), and `sheetfile` is the file name of the sheet the symbol is on, from the netlist's
`design` sheets (for example `power.kicad_sch`). Is `sheetfile` the bare file name or the path
relative to the project? What does a root-sheet symbol get for each?*

**Q6. What exactly is "multi-unit pin information"?**
*Plan: the footprint's `units` list is replaced with the netlist component's units, each with its
name and its pins as the netlist lists them (pad numbers, after the pin map). Are the pins pad
numbers or symbol pin numbers? Is the list written even for single-unit components? Are jumper pad
groups transferred too, or do they always come from the library footprint?*

**Q7. Which flags are transferred?**
*Plan: `dnp`, `exclude_from_bom` and `exclude_from_pos_files` each set when the netlist component
has the property and cleared when it does not. `exclude_from_sim` and `exclude_from_board` are not
transferred (the latter's components never reach the netlist). Is `exclude_from_pos_files` derived
from something on the schematic side, or does a schematic symbol never set it (so the update always
clears it)? Is it ever left alone?*

**Q8. Which fields are transferred, and how?**
*Plan: with "update fields" on, every netlist field other than Footprint (which is the library ID,
not a field) is set by name. An existing field keeps its placement and style. A new field is hidden
on the Fab layer of the footprint's side, at the footprint origin, in the library's default text
size. A field whose schematic value is empty is **not** added if the footprint does not have it;
if the footprint has it, it is set empty. Datasheet and Description are updated like any other
field. Is the empty-field rule right, and do Datasheet and Description follow "update fields" or
are they updated always, like Reference and Value?*

**Q9. Which fields does "Remove footprint fields not found in symbols" protect?**
*Plan: Reference, Value, Datasheet, Description and any field whose name starts with `ki_`. Every
other field the netlist component lacks is removed. Is that the built-in set?*

**Q10. How is `ki_fp_filters` stored on the footprint?**
*Plan: as a hidden field of that name, set to the netlist component's `ki_fp_filters` library
property, removed when there is none. Is that the stored form?*

**Q11. How are variant alternatives matched and kept?**
*Plan: a component needs one footprint for its base library ID and one for each distinct `Footprint`
field among its variants. Existing linked footprints are matched to those IDs by library ID; a
matched one is kept, an unmatched one is replaced with an unmatched wanted ID (if replacement is
allowed) or else deleted (if replacement or deletion is allowed). With replacement disabled and a
single wanted ID, a footprint with another ID stays as it is; with more than one wanted ID, the
missing ones are added. Every alternative gets the same `path` and the same field and pad updates.
Does each alternative's `variants` list carry the netlist's variant records unchanged, or should an
alternative be marked DNP in the variants it is not for? Does the base footprint get anything for
the variants that use an alternative?*

**Q12. What happens to an unmatched footprint that is kept?**
*Plan: when "delete footprints with no symbols" is off, an unmatched footprint that is not
`board_only` and has a nonempty `path` keeps everything but its `path`, which is cleared. Are
`sheetname` and `sheetfile` cleared too? Is the path cleared in every case, or only in some?*

**Q13. How is the board's variant registry written?**
*Plan: it is replaced with the netlist's root `variants` list, placed before the first footprint.
When the schematic has no variants, the registry is removed. Is that right, and where in the board
file does it belong?*

**Q14. How are groups matched?**
*Plan: with "group footprints" on, a schematic group is matched to a board group of the same name.
A footprint in a schematic group is moved into its board group (out of any other group). A missing
board group is made, with a new UUID and the schematic group's library link. A footprint whose
symbol is in no group is left in whatever board group it is in. Should groups match by UUID instead
of name? Is the library link stored on the board group? Are empty board groups removed? What
happens to nested groups?*

**Q15. Which tracks and vias follow a pad's net change?**
*Plan: segments, arcs and vias are joined end to end when they share a net and a layer (vias on every
layer they span). A run of joined copper touching a pad whose net changed takes the pad's new net, if
every changed pad it touches agrees; otherwise it keeps its net and a warning is given. Copper that
touches no changed pad is left alone. Is "touching" decided by end points, or by overlapping copper?
Does a track that touched the old net but now reaches no pad keep its old net, or become unconnected?*

**Q16. How are zone and stitching-via nets updated?**
*Plan: an old net that no pad has any more is an "obsolete net". If every pad that had it now has one
same new net, that is its name change: zones and unconnected vias on it take the new net. Otherwise
a zone on an obsolete net takes the one new net of the pads its outline encloses that used to have
the old net, if there is one; failing that it keeps its net and a warning is given. Is that the rule?
Is a rule area (keepout) updated likewise?*

**Q17. Does a pad with no copper get the netlist's net?**
*Plan: no. A pad without copper (for example a paste-only or mask-only pad), or a pad with an empty
number, gets no net and no pin function or type, whatever the netlist says. Is that right? Does a
non-plated hole count as having no copper?*

**Q18. How is an ambiguous reference handled when re-linking?**
*Plan: when two or more components share a reference, or two or more footprints do, none of them is
re-linked: a warning names the reference, and they are treated as unmatched. Is that what an
ambiguous reference should do, or does the first match win?*

## Update Schematic from PCB

**Q19. What are the options' defaults?**
*Plan: re-link off, reference designators off, values on, footprint assignments on, attributes on,
other fields off, net names off, unit swaps off, pin swaps off. Are those the defaults?*

**Q20. How is a reference written to a multi-unit symbol or a reused sheet?**
*Plan: every unit's instance on the sheet path the footprint is linked to gets the new reference.
The symbol's own Reference field text is changed too only when the sheet is used once. Is that right,
or is the Reference field text never touched?*

**Q21. Which board fields count as "other fields"?**
*Plan: every footprint field but Reference, Value, Footprint and `ki_`-prefixed fields. Datasheet
and Description are included. A symbol field is removed if it is not mandatory (Reference, Value,
Footprint, Datasheet, Description), does not start with `ki_`, and the footprint lacks it. Is that
the set?*

**Q22. How far does text-variable protection reach?**
*Plan: a symbol field whose text contains `${` is never changed or removed by the update, and a
warning says so. Does the protection apply to Value and Footprint as well as other fields, and to
removal?*

**Q23. Where is a new symbol field put?**
*Plan: hidden, at the symbol's anchor point, unrotated, with the default 1.27 mm text size and no
justification. Is that right?*

**Q24. Which attributes does the board give?**
*Plan: the footprint's `dnp` sets the symbol instance's DNP, and `exclude_from_bom` clears or sets
`in_bom`. Nothing else (`exclude_from_pos_files`, `board_only`) is written back. Is DNP written to
the symbol, to its instance, or to both?*

**Q25. Which names are compared for a net-name change?**
*Plan: the board pad's net name after its last `/` is compared with the local name of the schematic
connection at the matching pin in that sheet instance, both as stored (escaped). Every nonempty board
net name counts, including the names KiCad generates for unnamed nets (`Net-(…)`,
`unconnected-(…)`). Are escaped characters (`{slash}` and so on) compared escaped or unescaped?
Should generated names be skipped rather than written to the schematic as labels?*

**Q26. Which item is renamed when a net's name changes?**
*Plan: the item that drives the connection's name is changed: a local, global or hierarchical
label has its text changed, and a sheet pin is renamed (its matching hierarchical label in the
child sheet is not). A connection named by a pin of an ordinary symbol, or not named at all, gets a
new local label at the pin's end. A connection named by a power pin produces a diagnostic. If two
pads ask for different names for one connection, nothing is changed and a diagnostic is given. A
connection named by a bus member cannot be renamed and gives a diagnostic too. When a sheet pin is renamed, should the matching hierarchical label in the child sheet be renamed too
(which renames it in every use of that sheet)? Is a label in a sheet used more than once edited,
given that it changes every use?*

**Q27. What does a new local label look like?**
*Plan: at the pin's connection point, 1.27 mm text, oriented away from the symbol (the pin's own
direction), with no fields. Is that the shape and size?*

**Q28. When are two units "compatible" for a unit swap?**
*Plan: two units of one symbol are compatible when they have the same set of pin names. A unit swap
is applied when exchanging the units of two (or more) placed instances explains every requested net
change on their pins. The instance's unit is changed, and its pins are rebuilt for the new unit,
keeping the old pins' UUIDs matched by pin name. Is compatibility decided by pin name, by pin type
too, or by something stored in the symbol? Is the change only to the instance's unit?*

**Q29. What does a pin swap write?**
*Plan: when two pads of one symbol ask for each other's nets, the symbol's pin-to-pad map is changed
to exchange those two pad numbers, with `pin_map_override`, if the sheet is used once, each pin has
a single pad and the symbol's pin map is not the identity map or a delegated one. Is a pin swap
written as a pin-map override? Where is the "unconstrained pin swaps" setting stored, and what does
"the placement can be edited independently" mean in file terms: the sheet is used once, the symbol
is not from a shared design block, or something else?*

**Q30. How do the re-link steps go together?**
*Plan: with re-link on, the board is first updated from the schematic by reference, with replacement,
deletion and groups off and every other board option at its default, so that its footprints get the
schematic's paths. The schematic is then updated from the board by path, with reference designators
off. Are the board's field updates and pad nets also applied in that first step, or only the links?*

**Q31. What is the duplicate association diagnostic?**
*Plan: when two footprints match one symbol, neither is applied to it and a warning names the
reference. Is that what happens, or is the first applied and the second reported?*

**Q32. Where does the update apply in the hierarchy?**
*Plan: values, footprint assignments, fields and attributes are written to the symbol itself, so a
sheet used more than once has every use changed. When two uses ask for different values, the last
one in hierarchy order wins without a warning. References are written per instance. Is that right,
and should differing uses give a diagnostic or leave the symbol alone?*
