# Request: placed symbols with `(hide yes)`

Thank you for the label and sheet-pin visibility section. A placed `symbol` in a schematic can also
carry `(hide yes)` (we understand that KiCad accepts it and draws the symbol anyway), but neither
`Schematic File Format.md` nor `Symbol File Format.md` lists the member. These are the places where
we have had to choose. Each question says what we do now, so "yes" is enough where that is right.

As before, please describe only what files mean and what is drawn or reported, not how KiCad's source
does it. Please add the answers to `Schematic File Format.md` in its existing style.

## The member

**Q1. Is `(hide yes|no)` a valid member of a placed `symbol`, and in which versions?** *Now: we
accept it at every version.*

**Q2. Where does it go among the placed symbol's members?** *Now: we write it after `dnp`, and read
it anywhere.*

**Q3. Is the historical bare `hide` accepted there?** *Now: no; only `(hide yes)` and `(hide no)`.*

**Q4. Does a native save keep it, drop it, or write `(hide no)` instead?** *Now: we write it exactly
as it was read, and nothing when it was absent.*

**Q5. Can any version of KiCad set it, and if so where?** *Now: we assume only by hand.*

## What it changes

**Q6. Does it change anything KiCad draws or plots?** Examples are the body, pins, fields, the DNP
cross, the editor's display, and printing. *Now (our default, and deliberately not KiCad's): a hidden
symbol draws nothing. With a stylesheet quirk we draw it in full, as we understand KiCad does.*

**Q7. Does it change what a PDF offers?** This covers the `Symbols` outline group and property
popups. *Now: with nothing drawn, it is in neither.*

**Q8. Does it change connectivity, netlists, the BOM, position files, the board update,
simulation, annotation or ERC?** *Now: no; a hidden symbol is listed, connected and checked like any
other.*

**Q9. Does a rule area reach a hidden symbol?** *Now: by its anchor point only, since it has no
drawn extent.*
