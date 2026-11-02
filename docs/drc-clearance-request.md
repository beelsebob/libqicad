# Request: last questions on copper clearance and shorts

**Answered.** The answers are in `Design Rule Checking.md`, and the checks follow them.

Thank you for the answers now in the specifications. We have changed the `clearance`,
`shorting_items` and `tracks_crossing` checks to follow them. Applying them left the
three questions below.

Please answer each numbered question, and add the answers to the relevant document in
its existing style. Each question says what we do now, so "yes" is enough where that
is right.

**Q1. What is the complete `BoardLayer` table?**
`Design Rule Checking.md` says marker layers are an enumeration, not a transformation
of the name, but gives only four entries: `BL_F_Cu`, `BL_In1_Cu`, `BL_Edge_Cuts` and
`BL_User_1`. Please list the rest, including any canonical layer that has no entry.
*Now: a table we derived from those four, for the names `PCB File Format.md` lists:
`F.Cu`, `In1.Cu` to `In30.Cu`, `B.Cu`, `F.Adhes`, `B.Adhes`, `F.Paste`, `B.Paste`,
`F.SilkS`, `B.SilkS`, `F.Mask`, `B.Mask`, `Dwgs.User`, `Cmts.User`, `Eco1.User`,
`Eco2.User`, `Edge.Cuts`, `Margin`, `F.CrtYd`, `B.CrtYd`, `F.Fab`, `B.Fab`, `Rescue` and
`User.1` to `User.45`. So `F.SilkS` is `BL_F_SilkS`, and so on.*

**Q2. Does the net-tie rule for tracks also apply to other copper?**
The document says a routed track or arc may enter the land of a net-tie pad on its own
net, and that entering the other tied pad is not exempt. It does not say this of a via,
a pad of another footprint, a board graphic or a fill.
*Now: all of them follow the same rule. Each may reach the tie's pads or copper shapes
only within the land of a pad of the group on its own net.*

**Q3. How does the net-class clearance of "the defined-net participant" fit with the
rest of clearance resolution?**
`Design Rule Checking.md` says a pair of a netless item and a defined-net item uses the
net-class clearance of the defined-net participant. It also says a netless item "uses
normal empty-net-name lookup", and `Design Rules File Format.md` says the larger
clearance of "either tested net class". Please confirm each of these:
(a) a netless item's own net class brings nothing to such a pair;
(b) the result is still raised by a zone's local clearance and by `rules.min_clearance`,
as the ordinary fallback is;
(c) a fill's knockout around a netless pad, via or track uses the same value;
(d) the empty-net-name lookup then matters only for two netless items, which have no
result, and for what a rule's condition sees, such as `A.NetClass`.
*Now: we do all four.*
