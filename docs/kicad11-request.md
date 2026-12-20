# Request: questions left by the KiCad 11 format changes

Thank you for `KiCad 11 Format Changes.md` and the updated specifications. We have implemented the
changes for boards and footprints at `20261217`, schematics and symbols at `20261130`, and board
design settings at schema 4. These are the places where the documents left us to choose. Each
question says what we do now, so "yes" is enough where that is right.

As before, please describe only what files mean and what is reported, not how KiCad's source does
it. Please add the answers to the relevant document in its existing style.

## Rule areas

**Q1. Which symbols does a rule area's flag cover, and what wins when several sources disagree?**
The documents give the flags' names and how they are stored, not what they do, so this is also a
question about the base flags KiCad 10 has. *Now: we keep the flags of both kinds, and can say which
apply on a sheet instance in a variant, but **no area's flag yet affects a BOM, netlist, simulation,
board update or drawing**. We plan that an area covers each symbol, and each sheet with all it holds,
whose bounding box (body, pins and visible fields) its polygon touches, as for component classes. A
symbol would then be DNP, or left out of the BOM, the board or simulation, if it, its sheet or any
area over it says so.* Can an area's flag, or its variant's, clear one that the symbol sets?

**Q2. Where is the `instances` member in a rule area's record?**
*Now: after the base flags and before the outline, and we read it anywhere.*

## Sheet reference suffixes

**Q3. What does `reused_sheet_suffixes` change when references are assigned?**
*Now: with it, two symbols may have the same number if their suffixes differ, so two uses of one
sheet get R1_A and R1_B. Without it, every number is used once for a prefix, as if there were no
suffixes, so they get R1_A and R2_B.* Does it change anything else, such as keeping the same numbers
in every use of a sheet?

**Q4. What becomes of a reference that does not end in its sheet's suffix?**
*Now: annotation that keeps existing references keeps its number, and puts the sheet's suffix in
place of whatever follows it, so on a sheet with the suffix `_A` both R7 and R7_B become R7_A.
Anything that only reads the schematic shows the reference as it is stored.*

**Q5. Do references that begin with `#`, as power symbols' do, get a suffix?** *Now: no.*

**Q6. May a suffix begin with a digit?** R1 with the suffix `2` is R12, which cannot be told from the
twelfth resistor. *Now: we accept such a suffix, and take it off whenever a number is left before it.*

## Electrical rules

**Q7. What exactly do `duplicate_sheet_suffix` and `ref_suffix_mismatch` report?** Neither is in
`Electrical Rule Checking.md`.

- *`duplicate_sheet_suffix` now: two uses of one schematic file whose whole suffixes, with those of
  the sheets above, are equal and not empty. Each is reported with the one before it.* Does it
  compare two uses that both have no suffix, or different files that share one?
- *`ref_suffix_mismatch` now: a symbol on a sheet with a suffix whose annotated reference is not a
  number followed by that suffix. Power symbols are left out.*

**Q8. What are the three new checks called elsewhere?** We need their marker types in
`erc_exclusions`, their titles and messages in a report, and their items and positions. *Now:
`ERCET_DUPLICATE_SHEET_SUFFIX`, `ERCET_REF_SUFFIX_MISMATCH` and `ERCET_LIB_PART_NOT_RELEASED`.*

**Q9. What does `lib_part_not_released` need?** *Now: we never run it, and report that it needs the
workspace.* Can any file tell us that a part is not released?

## Stacked pins

**Q10. What do the count and the icon look like?** *Now: the count is written `1 x3`. The icon is two
overlapping squares, the front one half the text's height across, both together three quarters of it,
and it follows the text by 0.35 of its height.* Please give the count's text, the icon's shape and
size, and the gap between them.

**Q11. Does `lib_symbol_mismatch` compare `number_display`, `stack_icon_on_name` and shapes' line
endings?** *Now: it compares all of them, and a line ending by its style and sizes.*

## Line endings

**Q12. Which way does an ending face on an arc, an elliptical arc or a curve?** *Now: along the
curve's tangent at that end, with a default length of 1.2 mm and a width of 0.6 of its length.* What length and width has an ending in a schematic that stores neither?

## Line widths in design rules

**Q13. Was the marker type renamed with the check?** `Design Rule Checking.md` still names only
`text_thickness` and `DRCET_TEXT_THICKNESS`, and its tables of checks, limits and report titles need
`line_width`. *Now: exclusions keep `DRCET_TEXT_THICKNESS`, we read
`DRCET_LINE_WIDTH` as the same, and the report's title is "Line width out of range".*

**Q14. What is a graphic stored with no width, or a width of 0, tested as?** *Now: one stored as 0 is
tested as 0, so it fails any minimum. One stored without a width is not tested.*

**Q15. Does the minimum of 0.08 mm apply when a project does not store `min_silk_line_width`?** *Now:
no minimum applies.*

**Q16. Is a text box whose text and border are both too thin reported twice?** *Now: yes, unless both
widths are the same, when it is reported once.* Is a filled shape's outline tested when its fill is
hatched rather than solid? *Now: yes.*

## Simulation

**Q17. Where does the `.options` line go?** *Now: after the models and before anything saved and the
schematic's own directives.* Is it in an exported SPICE netlist too, or only in one KiCad simulates?
*Now: it is in both, but not in an exported subcircuit.*

## Settings

**Q18. Does local state's migration from version 3 to 4 change `visible_layers`?** The document says
`active_layer` is remapped by "the same legacy-ID mapping as the visible layers". *Now: we remap
both.*

**Q19. What are the "historical concatenated spellings" of severity keys?** Please list them. *Now:
we remove only `hole_near_hole`.*

## Boards

**Q20. Does a board updated from its schematic change the net of a `non_component` pad?** *Now: it
keeps its net, whatever its number.* Can such a pad be in a net-tie or jumper pad group? *Now: we do
not check.*

**Q21. What does Excellon write for a hole of no known function?** The document says it is "the
attribute deletion record". *Now: `; #@! TD`.*

## Jobsets

**Q22. Did KiCad 10 register the former comparison and inspection jobs?** These are `fp_diff`,
`gerber_diff`, `gerber_export_png`, `gerber_info`, `pcb_diff`, `sch_diff` and `sym_diff`. *Now: when
a jobset is converted for KiCad 10 we keep them, and say that we could not verify them.*
