# Request: what a teardrop is in a rule's condition

**Answered.** The answers are in `Design Rule Checking.md` ("Teardrop type in rule conditions"), `Design Rules
File Format.md` and `PCB File Format.md`. A teardrop of either kind is `Track` to every DRC rule condition, when
filling and when checking, and a zone for everything else. The check and the filler follow this, and the 154
differences are gone, with stored fills and with refilled ones.

Thank you for the teardrop sections of `PCB File Format.md` and `Design Rule Checking.md`. Comparing our DRC with
KiCad's on a real board leaves one gap in them, which decides 154 of the differences: what a teardrop area is when
a custom rule's condition asks for an item's `Type`.

`Design Rules File Format.md` lists the values of `Type` (`Track`, `Via`, `Pad`, `Zone`, and so on) but does not
mention teardrops. `Design Rule Checking.md` says that an explicit `disallow` rule "treats a teardrop area as a
track", but not whether that holds for other constraints. `PCB File Format.md` says a teardrop's fill is cut back
by "applicable different-net copper clearances", so the answer decides how a teardrop is filled as well as how
it is checked.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right.

**Q1. What does `Type` evaluate to for a teardrop area?**
For example, does `A.Type == 'Zone'` or `A.Type == 'Track'` match a teardrop, or neither? Does it depend on the
teardrop's kind, `padvia` or `track_end`?
*Now: `Zone`, as for any other zone, for both kinds. The table gives no value for a teardrop, so this is our own
convention.*

**Q2. Does the same answer hold everywhere a condition is evaluated?**
That means: (a) choosing the clearance between a teardrop and other-net copper in the `clearance` check;
(b) choosing the clearance a teardrop's fill is cut back by when it is filled; and (c) an explicit `disallow`
rule. Is (c) the same answer as Q1, or a rule of its own for `disallow` only?
*Now: `Zone` for (a) and (b); a track for (c), as the specification says.*

**Q3. Does a teardrop take part in anything else as the type Q1 gives it?**
If a teardrop is a `Track` to conditions: (a) does it then fall under the checks of tracks, such as `track_width`,
`diff_pair_gap` or route length, or is the type only about which rules match it? (b) Are two teardrops of
different nets compared with each other as copper, as two tracks would be?
*Now: (a) no; (b) yes.*

## What the board shows

The board's custom rules include these; the HighSpeed rules are the same, for `90Ohm-Highspeed-diff`. The net
classes involved have a clearance of 0.2 mm, but the unconditional `Clearance` rule always matches, so as the
specification says, net class clearances never come into it:

```
(rule Clearance (constraint clearance (min 0.15mm)))
(rule "Superspeed trace width (outer)"
   (layer outer)
   (condition "A.NetClass == '90Ohm-Superspeed-diff' && A.Type == 'Track'")
   (constraint track_width (min 0.1636mm) (max 0.1636mm))
   (constraint clearance (min 0.2mm))
   (constraint diff_pair_gap (min 0.2mm)))
(rule "Pour clearance to 90-ohm SuperSpeed diff pair"
    (constraint clearance (min 0.2032mm))
    (condition "(A.NetClass == '90Ohm-Superspeed-diff' && B.Type == 'Zone') || (B.NetClass == '90Ohm-Superspeed-diff' && A.Type == 'Zone')"))
```

Measured against the teardrop fills stored in the file, which KiCad made, every teardrop that is nearer than
0.2032 mm to copper of another net:

| Teardrop's net | Nearest other-net copper | Pairs | Nearest | Farthest |
| --- | --- | ---: | ---: | ---: |
| a diff pair's | pad | 67 | 0.2005 mm | 0.2027 mm |
| a diff pair's | track or routed arc | 34 | 0.2005 mm | 0.2020 mm |
| a diff pair's | via | 12 | 0.2005 mm | 0.2022 mm |
| a diff pair's | teardrop | 2 | 0.2020 mm | 0.2021 mm |
| VBUS | a diff pair's pad | 35 | 0.1505 mm | 0.2027 mm |
| VBUS | a diff pair's track | 4 | 0.2006 mm | 0.2026 mm |

KiCad's DRC report of the board lists none of these 154 pairs, and it applies neither "Pour clearance" rule to
anything.

Here is what each reading predicts, with a pair's condition tried both ways round and the later matching rule
deciding:

- **`Zone`:** every pair above needs 0.2032 mm. KiCad's report would list all 154, and its fill would have kept
  them that far apart. Neither happened.
- **`Track`:** a diff-pair teardrop matches its net class's trace rule and needs 0.2 mm. A VBUS teardrop next to
  a diff pair's pad matches only `Clearance` and needs 0.15 mm. Next to a diff pair's track, the track's rule asks
  0.2 mm. These are exactly the nearest distances: 0.2005, 0.1505 and 0.2006 mm, each fill sitting about
  0.0005 mm outside its clearance.
- **Neither:** a diff-pair teardrop matches only `Clearance` and could come within 0.15 mm, but none is nearer than
  0.2005 mm.

So the board suggests `Track`, at least for clearances and filling. We cannot be sure the stored fills were made
under the present rules, though, and the board cannot answer Q3. Refilling with our own filler does not settle it
either. Our filler and our check resolve clearances the same way, so a board we refill agrees with itself on
either reading: there, all 154 differences disappear.
