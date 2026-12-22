# Request: labels and sheet pins whose effects say `hide yes`

`Schematic File Format.md` says that `hide` "may occur in effects for graphic text", but does not say
whether a label or sheet pin may carry `(effects ... (hide yes))`, or what it means if it does. We
read the flag on every kind of label and on sheet pins. These are the places where we have had to
choose. Each question says what we do now, so "yes" is enough where that is right.

As before, please describe only what files mean and what is drawn or reported, not how KiCad's source
does it. Please add the answers to `Schematic File Format.md` in its existing style.

## Validity

**Q1. Is `hide` valid in the effects of a `label`, `global_label`, `hierarchical_label`,
`directive_label`, or sheet `pin`?** *Now: we accept it on all five, and write it back as we read it.*
If it is not valid on some of these, should a reader drop it, keep it, or reject the file?

**Q2. Can any version of KiCad set it on these items, or does it only reach them by hand-editing?**
*Now: we assume only by hand.*

## Drawing and plotting

**Q3. What does a hidden global label draw?** *Now: the frame (the outline around the text), but not
the text.* Is the frame drawn, and is it still as wide as the hidden text would need?

**Q4. What does a hidden hierarchical label draw?** *Now: its flag, but not its text.*

**Q5. What does a hidden sheet pin draw on the parent page?** *Now: its flag, but not its text.*

**Q6. What does a hidden local label draw?** *Now: nothing.*

**Q7. Is a directive label (net-class flag) with `hide yes` in its effects drawn differently?** It
has no text of its own. *Now: its stem and mark are drawn, and its fields as each field's own `hide`
says.*

**Q8. Are a hidden label's fields still drawn?** This covers a global label's `Intersheetrefs` field
and any other field on a label. *Now: each field follows its own `hide`, and `Intersheetrefs` follows
the project's show-intersheet-references setting, whatever the label's `hide` says.*

**Q9. Does hiding apply the same way in the editor, in plots (PDF, SVG and the others), and in
printing?** *Now: we draw the same thing in all of them.*

## Everything else

**Q10. Does a hidden label or sheet pin still connect?** *Now: yes, exactly as if it were shown, in
connectivity, netlists, ERC and the board update.*

**Q11. Does a hidden label still count in what is listed or linked from text?** This covers the PDF
outline's `Hierarchical Labels` group, a hierarchical label's link to its parent page, intersheet
references to and from the pages that have the global label, and label hyperlinks. *Now: it counts
just like a shown one, and its clickable area is what we draw of it (the bare anchor point for a
local label).*

**Q12. Do any electrical rules treat a hidden label differently?** Examples are a dangling or
single-pin label, two labels of different text on one net, or the similar-labels check. *Now: no.*
