# Request: how outline-font text is thinned in `text_thickness`

**Answered.** The answers are in `Design Rule Checking.md`. Each glyph is offset by exactly half the minimum, with
square corners. Its outlines and holes are counted straight after thinning, not after thickening again, and its
area is compared afterwards, either way. The check follows this. The deciding change was counting after thinning:
with round corners and that count, the board gives the same 37 texts. The five differences are gone, and nothing
is left unexplained against KiCad's report, with stored fills or with refilled ones.

Thank you for the outline-font paragraph of `Design Rule Checking.md` (`text_height` and `text_thickness`). It
says each glyph is offset inward by half the minimum and then outward again, and that the glyph fails if its
outer-loop or hole count changes or it loses more than ten percent of its area. We implement exactly that.

On a real board, KiCad flags 5 texts that pass that test on every glyph, and it never passes one that we flag.
So KiCad's test is stricter than the paragraph says. The paragraph does not say how the offset is made, and the
answer must lie there.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right.

**Q1. How far is each glyph offset?**
Is it exactly half the minimum, or more? For example, is an allowance such as the board's maximum approximation
error (`max_error`, 0.005 mm on this board) or a DRC epsilon added?
*Now: exactly half the minimum, in and then out.*

**Q2. How are the offset's curves and corners made?**
This matters most at a concave corner when thinning, such as the notch where two strokes of a glyph meet. Is the
corner an arc, a square cut or a miter? If curves are approximated, to what error, and on which side of the true
offset? Does the approximation depend on the glyph's size or weight, for example a fixed number of segments
per arc?
*Now: a true offset, with round corners and exact curves. We also tried square cuts at the corners, thinning
alone and both ways: the same 32 texts are flagged.*

**Q3. What exactly is compared?**
(a) A stored render-cache glyph is a single outline whose holes are joined to it by zero-width cuts. Are those cuts
resolved before offsetting and before counting loops? (b) Is the restored shape compared with the glyph as
stored, or as resolved? (c) Is there any criterion besides the outer-loop and hole counts and the ten percent
area loss?
*Now: (a) resolved first, by the winding rule; (b) as resolved; (c) none.*

**Q4. Does the text's weight or size change the test?**
The paragraph says the test does not derive a pen from `thickness`. Does anything else depend on bold, on the
text size, or on the stored `thickness`?
*Now: nothing does.*

## What the board shows

Every outline-font text on the board is on `F.SilkS`, in Lucida Grande: 53 in all. The project's
`min_text_thickness` is 0.08 mm, and no custom rule sets `text_thickness`. Each text has a stored `render_cache`.

For each glyph, we found the smallest minimum at which the test above fails, to 0.0001 mm. We ran this on the
stored render-cache polygons and on exact outlines from the face. The two gave the same verdict for every text.
Their failing minimums differ by at most 0.0024 mm for a 1 mm glyph, and 0.0053 mm for the larger bold glyphs. The
table gives each text's weakest glyph, measured on the stored polygons:

| Weakest glyph | Texts | Size | Fails from | KiCad flags | We flag |
| --- | --- | --- | ---: | --- | --- |
| k | `Clk` ×6, `PSU I^{2}C Clk` | 1 mm | 0.0042 mm | yes | yes |
| superscript 2 | `I^{2}C A`, `I^{2}C B`, `DS1 PSU I^{2}C`, `DS3 I^{2}C`, `PSU I^{2}C Data` | 1 mm | 0.0662 mm | yes | yes |
| p or b | `HS Up`, `SS Up`, `HS Suspend`, `SS Suspend`, `~{Hub Reset}` | 1 mm | 0.0725 mm | yes | yes |
| a | `Data` ×5 | 1 mm | 0.0758 mm | yes | yes |
| r | `DS1 Port IRQ`, `DS3 Port IRQ`, `DS2 Prt`, `PwrCtl`, `Over Current` | 1 mm | 0.0767 mm | yes | yes |
| 3 | `DS3 5V IRQ`, `DS3 HV IRQ`, `DS3 En`, `3` ×2 | 1 mm | 0.0783 mm | yes | yes |
| **n** | `DS1 En`, `DS2 En`, `~{PSU En}` | 1 mm | **0.0844 mm** | **yes** | no |
| **B** | `Boot` | 1 mm | **0.0882 mm** | **yes** | no |
| 2 | `DS2 5V IRQ`, `DS2 HV IRQ`, `2` ×2 | 1 mm | 0.1002 mm | no | no |
| 1 | `DS1 5V IRQ`, `DS1 HV IRQ`, `1` ×2 | 1 mm | 0.1016 mm | no | no |
| 4 | `4` ×2 | 1 mm | 0.1029 mm | no | no |
| G or Q | `GPIO IRQ`, `PSU IRQ`, `US IRQ`, `IRQ` | 1 mm | 0.1056 mm | no | no |
| **K** | `Keyboard` | 1.4 mm, bold | **0.1125 mm** | **yes** | no |
| e | `Reset` | 2 mm, bold | 0.2267 mm | no | no |
| 0 | `IO 0` | 2 mm, bold | 0.2565 mm | no | no |

All the 1 mm texts are regular weight, with a stored `thickness` of 0.15 mm. "Keyboard" stores 0.35 mm, and the
2 mm bold texts store 0.3 mm.

Just past their failing minimums, the three glyphs only KiCad flags each break a stroke where two strokes meet.
None of them loses area materially:

- **n:** splits in two where the arch leaves the stem.
- **B:** loses one of its two holes.
- **K:** splits in two where an arm meets the stem.

At 0.08 mm, none of them loses more than 1.7% of its area.

For the 1 mm regular texts, KiCad's verdicts fit a single cut-off. It flags every text whose weakest glyph fails
from 0.0882 mm or less, and none whose weakest glyph holds to 0.1002 mm or more. It behaves as if the minimum
were somewhere between those two values, not 0.08 mm. "Keyboard" does not fit that cut-off: its K holds to
0.1125 mm, yet KiCad flags it. So no single raised minimum explains all five texts, and something about the
offset must depend on the glyph's shape, size or weight.
