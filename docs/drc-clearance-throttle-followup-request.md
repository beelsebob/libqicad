# Request: a routed item reported against six others on one layer

**Answered.** `Design Rule Checking.md` ("Routed-item clearance throttling") now says that in KiCad 10.0 the
first worker to reach a routed pair claims and searches it. This is a race between parallel workers, not UUID
order, so `57da…`'s higher-UUID partners may each have searched. It also gives the later pointer-order and
current UUID-order implementations. One question about the race is left: `drc-clearance-throttle-last-request.md`.

Thank you for the additions to "Routed-item clearance throttling" in `Design Rule Checking.md`. They confirm the
rule we follow: the lower-UUID item of two routed items searches, and with **Report all track errors** off it
stops at its first clearance or short finding on each layer.

You noted that a marker sorts its two items by UUID, so a report cannot show which item searched. Our earlier
examples did not depend on that. We took each item's UUID from the board file, matching the report's
description, net, layer, position and length to exactly one item. We still find items that, by the rule, must
have searched several times on one layer.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right.

**Q1. What else can report several clearances for one routed item on one layer?**
Your text names another provider, another layer, or a run whose markers did not come from this pass. Which
providers report `clearance` between two tracks of different nets on one copper layer besides the routed-item
pass? For example, is there one for the members of a differential pair, or for a track against a routed arc?
*Now: only the routed-item pass.*

**Q2. Does anything restart a search, or start more than one, for one item on one layer?**
For example, one search per rule or constraint that applies to the item, per piece of a track, or per spatial
query batch.
*Now: one search per item and layer.*

**Q3. Do any settings or versions change this?**
For example, a release of KiCad 10 without the throttle, or a setting other than **Report all track errors** that
turns it off. The report was made by KiCad 10 with that option off, and the board was last saved by pcbnew 10.0,
in file format version 20260206.
*Now: we follow the specification as written.*

## The clearest case

Segment `57da488b-ddfb-445b-b5a8-5e32601be39f` (`/MCU/USB/Downstream 3/Port/CTx1+`) is on F.Cu. It starts at
(163.564210, 32.202704) and is 0.0622 mm long, and only one item in the file fits that description. KiCad's
report has it in seven clearance findings on F.Cu, each under the rule `Superspeed trace width (outer)` with a
0.2 mm minimum. Its partners, each again the only item in the file to fit, are:

| Partner (`CTx1-`, F.Cu) | At, as reported | Length | Actual | Partner's UUID is |
| --- | --- | ---: | ---: | --- |
| arc `944b08cf-e67e-4f4c-89b9-69dbd4d3e1e5` | (163.0150, 31.6869) | 0.3369 mm | 0.1654 mm | higher |
| segment `e32810dc-1ae0-4537-b1e0-7d54f4b9da05` | (163.227731, 32.086152) | 0.0951 mm | 0.1624 mm | higher |
| segment `b960b7dd-a737-4f3e-804c-303f94d3b21e` | (163.294960, 32.018923) | 0.0049 mm | 0.1624 mm | higher |
| segment `d0fbef01-8aa3-4bfa-a9b2-5e007c157087` | (163.223482, 32.100622) | 0.0047 mm | 0.1921 mm | higher |
| segment `a730802f-e444-49fa-ba10-762f56d926dc` | (163.169889, 32.165926) | 0.0845 mm | 0.1921 mm | higher |
| segment `6e2dddb5-9dab-4970-ab04-7b4b18aacbfe` | (163.295156, 32.014046) | 0.0333 mm | 0.1614 mm | higher |
| segment `448f8f34-d641-49c7-adc2-f0a4df34959e` | (163.223708, 32.095893) | 0.0105 mm | 0.1925 mm | lower |

By the rule, `57da488b-…` searches for the six pairs whose partners have higher UUIDs, so it produced six
findings on F.Cu. The rule allows it one.

There are other cases like it. With UUIDs taken from the board in the same way, 16 routed items each search,
by the rule, for two or more of KiCad's findings on one layer. For example, GND via
`08c55452-071e-49f5-853d-9fb04f14ba10` has six findings on B.Cu, all against tracks and arcs with higher UUIDs.

## Why it matters

We report 27 clearances and shorts that KiCad does not. Under the rule as written, only 8 of them are explained
by the throttle. In each of the other 19, the item that searches has no other finding on that layer in KiCad's
report in which it is the item searching. So its search did not stop early, and KiCad should have reported the
pair. Some examples:

- GND via `4b1093ec-6bd6-4d4e-9ab8-8219823b460a` is 0.1418 mm from a `~{PSU/En}` segment on In2.Cu, where
  0.15 mm is needed, and 0.1600 mm from a USB2 D+ segment on B.Cu, where 0.2 mm is needed. It has the lower
  UUID in both pairs. KiCad's report has nothing for this via.
- GND via `d080f70e-5f5c-437a-9e78-8e13001c61c2` is 0.1059 mm from pad 2 of C63 on F.Cu, where 0.15 mm is
  needed. KiCad reports the via only against an arc whose UUID is lower, so the via's own search did not stop
  there.

If KiCad's report did come from the routed-item pass as described, these 19 are differences we cannot yet
explain.
