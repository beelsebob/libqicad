# Request: which routed items search for clearances, and when they stop

**Answered in part.** `Design Rule Checking.md` ("Routed-item clearance throttling") now says:

- the lower UUID searches, by byte order, which is the same as text order;
- vias search as tracks and routed arcs do;
- pads never test routed items;
- there is no other quota.

That is the rule we already follow. The examples below use UUIDs taken from the board, not the order of a
marker's items, so they still do not fit it. `drc-clearance-throttle-followup-request.md` asks about them.

Thank you for "Routed-item clearance throttling" in `Design Rule Checking.md`. It says that each track, routed
arc and via searches on each copper layer, that only the lower-UUID item of two routed items does the searching,
and that with **Report all track errors** off a search stops at its first clearance or short finding on that layer.

We checked that against KiCad's report of a real board. **Report all track errors** was off when the report was
made. The report does not fit the paragraph: many items are reported several times on one layer, whichever
item is taken to search. We use the paragraph to explain 27 clearances and shorts that we report and KiCad does
not, so we need to know what the throttle really is.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right.

**Q1. Which item of a routed pair searches?**
Is it the lower-UUID item, and if so, how are UUIDs ordered? Or do both items search, or does the item's kind
decide? The examples below rule out ordering by UUID either way, by position in the file either way, and by
kind followed by UUID.
*Now: the lower UUID, as text, which is also its numeric order.*

**Q2. Does a via search for tracks and routed arcs?**
Or are via-and-track pairs found only from the track's side?
*Now: for a via and a track, whichever has the lower UUID searches.*

**Q3. Do pads search routed items, and does anything stop their search?**
The paragraph says the option does not change pad-, graphic- or zone-driven comparisons. Does a pad search for
tracks, arcs and vias at all? If it does, does a finding stop that search?
*Now: a routed item searches pads; pads do not search routed items.*

**Q4. Is there any other limit on which findings are reported?**
For example, is a pair skipped when either item has already been found in another pair, or is there a limit per
net or per pair of nets?
*Now: none.*

## What the board shows

We matched each item in KiCad's report to the board by its description, net, layer, position and length. This
gave a UUID for every routed item in 138 of KiCad's 155 clearance, short and hole clearance findings. In each
example below, one item is reported on one layer against several others, so it searched more than once if it
is the searching item:

| Item | Layer | Findings | Its partners' UUIDs |
| --- | --- | ---: | --- |
| segment `57da488b-ddfb-445b-b5a8-5e32601be39f` (CTx1+) | F.Cu | 5 clearances | all higher |
| segment `ad5a248c-6903-4fc8-a272-02236f53ca7f` (Downstream 1 D-) | B.Cu | 5 clearances | all lower |
| via `08c55452-071e-49f5-853d-9fb04f14ba10` (GND) | B.Cu | 3 shorts, 3 clearances | all higher, all tracks or arcs |
| via `6f55bbc0-6e1d-45b1-b525-9b7e241631dc` (GND) | In2.Cu | 3 shorts, 1 clearance | all higher, all tracks or arcs |
| arc `39418733-7638-4a8f-ab88-bd9c1183bb4c` (Downstream 1 D+) | B.Cu | 4 clearances | all higher |

These are the counts of items found more than once on one layer under each rule we tried for who searches:

| Who searches | Items found more than once on a layer |
| --- | ---: |
| lower UUID (the paragraph) | 16 |
| higher UUID | 14 |
| earlier in the file | 17 |
| later in the file | 15 |
| track before via, then lower UUID | 11 |
| track before via, then higher UUID | 11 |
| via before track, then lower UUID | 19 |
| via before track, then higher UUID | 20 |

Two other rules fit all 138 findings, each giving every finding a searcher used once per layer:

- **Both items search,** each stopping at its first finding on the layer.
- **Tracks and arcs search,** both items of a track-and-track pair; a via searches only a pair with no track in
  it; pads do not search.

The second rule also accounts for 26 of the 27 findings we report and KiCad does not. In each, every item that
would search has another finding on that layer in KiCad's report. Under the first rule, and under the
paragraph's, only 8 of the 27 are accounted for. Most of the difference is 17 pairs of a GND via and a track:

- In each, the via has no other finding on that layer in KiCad's report, and the track has one.
- For example, GND via `4b1093ec-6bd6-4d4e-9ab8-8219823b460a` is 0.1418 mm from a `~{PSU/En}` segment on
  In2.Cu, where 0.15 mm is needed. On B.Cu it is 0.1600 mm from a USB2 D+ segment, where 0.2 mm is needed.
  KiCad's report has nothing for this via on any layer.
- These pairs are reported only if the via searches. So if the via does search, these are real differences
  between KiCad's check and ours.

The 27th fits no rule we tried. On F.Cu, pad 2 of C63 (`Net-(U16-SW_{1})`) is 0.1059 mm from GND via
`d080f70e-5f5c-437a-9e78-8e13001c61c2`, where 0.15 mm is needed. KiCad reports that via only against an arc of
`Net-(U16-SW_{1})`, 0.0859 mm away, and never against the pad. If pads do not search and the via stopped at the
arc, the rule would have to let a via search for arcs. That contradicts the rule that accounts for the other 26,
so Q2 and Q3 decide it.
