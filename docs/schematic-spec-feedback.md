# Feedback on `Schematic File Format.md` (second round)

The updated spec answers most of the first round. Everything with a layout is now
typed and validated in kicad_rw. The items below are what's still open. Each says
what kicad_rw does today.

## 1. Conversions that are required but not defined

kicad_rw reads these files losslessly, but refuses to save them in the current
format (`ConversionRefused`) until a rule is given. In practice this blocks saving
any file older than 20221126.

1. **Overbar notation (20210606–20210621).** What is the old notation, and how is
   it converted? *Files before 20210621 are blocked.*
2. **Historical instance-data locations (20200828–20201110, 20220404–20221126).**
   Please give the old layouts and how each maps to the current per-symbol and
   per-sheet `instances`. *Files before 20221126 are blocked.*
3. **`symbol_instances` → per-symbol `instances`.** The legacy entries have no
   project name, and their path includes the symbol UUID. Please give the mapping:
   - which project name to use;
   - how the path is split;
   - what happens to `value` and `footprint`.

   *Blocked whenever the file is older than current.*
4. **Image scale (20230121 and 20260623).** Please give the formula that preserves
   the displayed size. *Images in files before 20260623 are blocked.*
5. **Variant lists (20251012–20260326).** What did the older variant layout look
   like, and how is it rewritten? *Files before 20260326 that contain variants are
   blocked.*
6. **20210126 pin UUIDs.** "Regenerate/bind them from the cached pin definition"
   is unclear. Does a placed pin's UUID equal the library pin's UUID (it "binds …
   to the library pin UUID"), or is it the pin's own identity? *New UUIDs are
   allocated.*
7. **Text box upgrade (20220328).** "Retain text angle where available": where is
   the angle in the old form? *The angle is set to 0.*

## 2. Contradictions and gaps

8. **Library pin UUIDs.** The validation section says current files require UUIDs
   on library pins, but the library-pin layout has no `uuid`. *Accepted but not
   required.*
9. **Body names.** `LIBRARY-ID_UNIT_STYLE`: is `LIBRARY-ID` the full `lib:item`
   identifier (as implemented) or just the item name?
10. **Unbracketed members.** Layouts show members such as `effects`, `stroke`,
    `fill` and `exclude_from_sim` (on text) without brackets. Are they required?
    *Only `at`, `shape` and `uuid`, plus the documented current-output members on
    placed symbols, are required.*
11. **`fields_autoplaced` before normalization.** Was there an old presence form,
    such as `(fields_autoplaced)`? *Explicit yes/no only.*
12. **Label shapes.** The first version listed `no_connect` as a shape; it no longer
    does. Please confirm it was removed. *Rejected.*
13. **Labels: lock and custom properties.** The layouts include neither `locked` nor
    `custom_property` on text or labels. Please confirm. *Kept as unknown members.*
14. **Junction, no-connect and bus entry:** no `locked` or `custom_property` in
    their layouts. Please confirm. *Kept as unknown.*
15. **Field `id` on files from 20220929 onwards:** keep it, or drop it? *Dropped
    only for older files.*
16. **The first format's sheet fields.** Does the rename apply only to 20200310, or
    to every version before 20200506? *20200310 only.*
17. **20260722–20261015 "polyline closing behavior" and "font defaults".** Does an
    older file need a conversion when either of these changed? *None is applied.*
18. **Cardinal angles.** Readers are told to retain angles, and writers must use
    0/90/180/270. What should a writer do with a non-cardinal angle it read:
    reject it, or round it? *Strict writing rejects it; lenient writing keeps it.*
19. **`embedded_files`** is still opaque. A layout would allow typing.

---

Tested against hand-written fixtures in `tests/data/full.kicad_sch` and the cases in
`tests/test_schematic.cpp`; not yet against real KiCad schematics.
