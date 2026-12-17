# Request: last questions on updating the board from the schematic and back

Thank you for the follow-up answers in
[Schematic and Board Synchronization](Schematic%20and%20Board%20Synchronization.md#synchronization-follow-up).
We now follow them, with 10.0.7 as the baseline. These few questions are about what those answers
leave open. As before, please do **not** describe how KiCad's editors do any of this. We want only
what the result in the files should be.

Please answer each numbered question, and add the answers to the guide in its existing style. Each
says what we now do, so "yes" is enough where that is right.

## Update PCB from Schematic

**Q1. Which pads are "marked free"?**
*Plan: the board format has no `free` flag on pads, only on vias. We take a pad whose `pintype` is
`free` (from a schematic pin of electrical type `free`) as marked free, so it does not vote. Is that
right? Does a via marked `free` keep its own net instead of taking its run's net?*

**Q2. In a run with no controlling pad, do items on another net change too?**
*Plan: every track and via of the run takes the first positive net in the board's item order,
including items that already had a different positive net. Or does only copper with no net take
it?*

**Q3. Which pads qualify for zone repair?**
*Plan: any pad whose new net is not empty, whether or not its net changed, taken in board order
(footprints in file order, pads in footprint order). A pad that the update leaves with no net is
skipped. Is that right?*

**Q4. What are the Fab text defaults when the project gives none?**
*Plan: a new field is 1.0 mm high and wide and 0.15 mm thick, upright, not italic. These apply when
the project file has no `fab_text_*` settings or there is no project file. Are those KiCad's
defaults?*

## Update Schematic from PCB

**Q5. Which pins count as power pins for a pin swap?**
*Plan: pins of electrical type `power_in` or `power_out` are not swapped, nor are `no_connect` pins
(not connectable). Is `power_out` a power pin here?*

**Q6. Is a hidden power-input pin on an ordinary symbol a power pin driver?**
*Plan: when such a pin is the initial driver of the pin's piece of wire, we give the power-pin
diagnostic. When the resolved fallback finds one, we add a local label rather than change that
symbol's Value. Only a power symbol's Value is changed. Is that right?*

**Q7. How is the sharing test applied with no project file?**
*Plan: with no current project name, a symbol is shared when its instances name more than one
nonempty project or more than one sheet path. One named project is taken as the current one. Is
that right?*
