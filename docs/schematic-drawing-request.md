# Request: questions on schematic colours

We are giving the stylesheet a colour for each kind of schematic item (wire, bus, each label kind,
symbol body outline and fill, pin, sheet border and fill, and so on), and letting an item's stored
colour win over it. "Graphics, colours, and draw order" in `Schematic File Format.md` already tells us
that an all-zero colour is unspecified, and that a wire or bus without explicit values takes its net
class's. These questions ask which stored colour applies where. As before, please do **not** describe
how KiCad draws any of these or give its palette. We want only what a file's stored values *mean*.

Please answer each numbered question, and add the answers to the relevant document in its existing
style. Each says what we plan to do, so "yes" is enough where that is right.

**Q1. Which stored colour applies to which part of a label or sheet?**
*Plan: a label's text and its outline shape (the flag around a global or hierarchical label, or a
directive label's mark) are both drawn in the label's effects colour. A sheet's border uses its stroke
colour and its fill uses its fill colour. Its name and file-name fields use their own effects colours,
and its pins use theirs.*

**Q2. Do a library symbol's stored colours carry over to the placed symbol?**
*Plan: a placed symbol draws its library shapes' and pins' stored stroke, fill and text colours as
they are. A placed symbol's field uses its own effects colour, and that does not change the body or
pins. Can anything in the placed symbol override the library's colours?*

**Q3. Is a bus entry drawn like a wire or like a bus?**
*Plan: like a wire. Its stored stroke wins, and otherwise it takes the default wire width and the colour
of the net class of the wire it joins. Or does it take the bus's net class?*

**Q4. What does a net chain's colour colour?**
*Plan: nothing in a plot. It is used only in the editor. If it does colour something, what, and does it
come before or after the net class?*

**Q5. Which items on a net take its net class's colour?**
*Plan: only wires and buses, as the document says. Junctions, no-connect flags, labels and bus entries
keep their own colour or the stylesheet's. Also, is a junction on a bus drawn differently from one on
a wire (its default diameter or colour)?*

**Q6. Does a text box follow the same colour rules as a graphic shape?**
*Plan: its border uses its stroke colour, and its fill uses the fill type and colour as a shape's does.
Its text uses the effects colour. Table cells and table borders follow the same rules. Does a table
store colours anywhere else?*
