# Request: questions on drawing schematics

**Answered.** The answers are in "Plotting and page semantics" in `Schematic File Format.md`, and the
`sch_export_plot_pdf` settings are in `Jobset File Format.md`. They correct five of our plans:

- Pages are ordered by hierarchical page number, not by a plain depth-first walk.
- A sub-sheet's title block does not fall back to the root's.
- `~` is an empty pin name or number only before `20250318`.
- Plot order is by item type and layer, not file order.
- Text boxes and cells keep explicit line breaks but do not wrap or clip.

The answers leave these to conventions of our own, which we should flag where we implement them:

- How a field's drawn orientation and justification follow the symbol's rotation and mirror.
- The order of the type and layer passes.
- What "overplotting" a symbol involved in an overlap means.
- How hop-overs are drawn.

We are about to draw schematics to PDF, as `Board::pdfData` draws boards. We will design every glyph and
outline ourselves: pin decorations, label and sheet-pin outlines, junction dots, no-connect marks, DNP
marks and so on. So please do **not** describe how KiCad draws any of these, or give their sizes or
proportions. These questions ask only what a file *means*: which items are drawn, which of their stored
values change the drawing, and in what order and on which pages they appear.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Most questions say what we plan to do, so "yes" is enough where that is right. Q1 to Q4 decide the
shape of the whole output, so please take them first.

## Pages

**Q1. Which pages does a schematic's PDF have, and in what order?**
*Plan: one page for each sheet instance (a sheet used twice gives two pages), root first, then depth-first
in the order `Schematic::hierarchy()` gives. Each page shows that instance's references, field values and
page number.*

**Q2. How is each page's size chosen?**
`Schematic File Format.md` gives each sheet file a `paper` entry.
*Plan: each page takes its own sheet file's paper size and orientation, including `User` sizes. If a file
has none, it is A4 landscape.*

**Q3. Which worksheet is drawn on each page, and with which variable values?**
*Plan: the project's drawing sheet file if it names one, and otherwise the stylesheet's. `${#}`, `${##}`,
`${SHEETNAME}`, `${SHEETPATH}` and `${FILENAME}` are each taken from that page's instance. Title-block
values come from that sheet file's `title_block`, with the root's used for anything a sub-sheet leaves out.
Is that last rule right, or does each sheet use only its own?*

**Q4. What do the `sch_export_plot_pdf` job settings mean?**
Please describe each setting in `Jobset File Format.md`: what it turns on or off and what its values
mean. We are most interested in the colour theme, black-and-white, background colour, drawing sheet on or
off, which pages are included, and hierarchical links or bookmarks.
*Plan: we read the theme name only as a reference to a stylesheet. Our own stylesheet supplies the
colours.*

## Symbols

**Q5. Which parts of a library symbol does a placed symbol draw?**
*Plan: the items with unit 0 (common to all units) plus those of the symbol's `unit`, and among those the
items with body style 0 plus those of its `body_style` (De Morgan). Any other unit's items are left out.*

**Q6. How is a placed symbol transformed?**
*Plan: library coordinates have y up. The symbol is mirrored by `mirror`, then rotated by its angle, then
moved to `at`. We need to know whether mirroring comes before or after rotation, and which axis `mirror x`
reflects across.*

**Q7. Where do a symbol's fields go, and does the symbol's transform apply to them?**
Field `at` positions are stored in schematic coordinates. Is a field's stored angle and justification
final as stored, or adjusted by the symbol's rotation or mirroring?

**Q8. Which fields and pins are drawn?**
*Plan:*
- *Fields with `hide` are not drawn.*
- *Pins with `hide` are not drawn.*
- *`pin_names hide` and `pin_numbers hide` (or their newer forms) hide every pin's name or number.*
- *A pin name of `~` is not drawn.*

*Is anything else hidden, such as power symbols' value or `#`-prefixed references?*

**Q9. Where are a pin's name and number placed?**
We will choose our own spacing and type, so we only need to know the layout:
- When are names placed inside the body rather than along the pin?
- What does `pin_names offset` change?
- Which side of the pin is the number on?

**Q10. Which alternate does a placed pin use?**
*Plan: an instance pin's `alternate` replaces the library pin's name and electrical type, and also its
graphic style if the alternate has one.*

**Q11. What do a shape's fill types mean?**
*Plan: `none` is not filled. `outline` is filled in the stroke's colour. `background` is filled in the
stylesheet's body background colour. `color` is filled in the stored colour.*
*Do `hatch`, `reverse_hatch` and `cross_hatch` exist in schematics? If so, what are their line pitch and
direction, and do they follow the symbol's transform?*

**Q12. Which per-symbol flags change the drawing?**
*Plan:*
- *`dnp` gets a mark of our own design over the symbol, and its fields are drawn dimmed.*
- *`exclude_from_sim`, `in_bom` and `on_board` change nothing.*

*Is there anything else, such as a variant overriding `dnp`?*

## Stroke widths, colours and order

**Q13. What does a stored width or colour of 0 mean?**
*Plan: a width of 0 means the stylesheet's default width for that kind of item. A colour of all zeros
(including alpha) means the stylesheet's colour for that kind of item. Any other stored value replaces it.
Does a net class's wire or bus width or colour come in between the two? If so, how is a wire's net class
found?*

**Q14. What do the stroke types mean?**
We will choose our own dash and gap lengths. Please give the list of `type` values and which are
equivalent, such as `default` and `solid`.

**Q15. In what order are items drawn?**
*Plan: file order, except that all wires and buses come before symbols, and junctions are drawn last of
all. Is there a defined order, or is it unspecified?*

## Connectivity marks

**Q16. Where is a junction implied but not stored?**
*Plan: we draw only stored `junction` items. Their `diameter`, if not 0, is used, and otherwise a size of our
own choosing.*

**Q17. Which items have a dangling end marked?**
Some programs mark unconnected wire ends and label anchors. Is this ever part of a plotted schematic, or is
it editor-only?
*Plan: never marked.*

## Labels and sheets

**Q18. What do a label's stored values mean?**
We will design the outlines ourselves.
- Which way does each label kind point at each angle?
- Which way does each `shape` value point?
- Which end is the anchor?
- What does `fields_autoplaced` change?

*Plan: a global label's intersheet references field is drawn only when it has a stored value.*

**Q19. What is drawn for a sheet symbol?**
*Plan: its rectangle, with stroke and fill as stored. Its name and file fields, unless hidden. Its pins, at
their stored edge and position, pointing as their `shape` says.*

**Q20. Do directive labels, rule areas, net class flags or bus aliases draw anything special?**
*Plan: directive labels and rule areas are drawn as their stored shapes. Bus aliases draw nothing.*

## Text

**Q21. Which text variables can schematic text use, and what is their scope?**
*Plan:*
- *Symbol fields may use `${REFERENCE}`, `${VALUE}`, `${FOOTPRINT}`, any field name of their own symbol,
  and `${UNIT}`.*
- *Any text may use the sheet's and project's variables.*
- *`${REF:FIELD}` cross-references any symbol in the schematic.*

*What does a reference look like on a multi-unit symbol: is the unit letter appended, and in which form?*

**Q22. Which markup does schematic text use?**
*Plan: the same overbar, subscript and superscript markup as board text, through the same font code. Are
there schematic-only forms, such as `~` in pin names meaning overbar in older files?*

**Q23. What is a text box's or table cell's text clipped or wrapped to?**
*Plan: wrapped at word boundaries to the box less its margins, and never clipped.*
