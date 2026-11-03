# Request: final questions on checking items one at a time

**Answered, Q3 to Q7.** The answers are in `Design Rule Checking.md`, and the checks follow them. Q1 and Q2 were not
put: they ask only whether the specification should describe where `connection_width` departs from it on purpose, by
keeping curves exact, bridging no holes and holding nothing back from a minimum, which `drc-plan.md` records.

Thank you for the answers now in `Design Rule Checking.md`. We have changed the checks to follow them. Applying
them left only the questions below, none of which is urgent: each is a place where the answers depend on something
native that a file does not give us, so results may differ from KiCad's only at the margins.

Please answer each numbered question, and add the answers to the relevant document in its existing style. Each
question says what we do now, so "yes" is enough where that is right, and "not specified" is fine where it cannot be
said in board-file terms.

## `connection_width`

**Q1. May the sides of a span be told without KiCad's bridges?**
"KiCad fractures a polygon with holes into bridged outline chains", and a candidate's two sides are its routes round that
chain. No file says where those bridges go, so any we chose would be arbitrary, and a span that happens to lie near ours has
one route with next to nothing on it, and so is not reported. That is what we found when we tried.
*Now: there are no bridges. Between two places on one loop, the sides are each way round it. Between two loops, they are
each of those loops whole, which is what bridging along the span itself would give. So a span KiCad rejects, because its bridge
falls beside it, we may report. Is that an acceptable way to describe it?*

**Q2. What should a checker measuring exact curves be held to?**
"An exact-curve implementation must reproduce that tessellation, including its integer-grid vertices." We deliberately do
not: this library keeps curves exact throughout, and measures necks on them, so a concave curve is a place a span can start
from, at its exact nearest point. Where curves meet, this should find what polygons find or a little narrower, as they stand
in for the same corners, but not always the same corners. This is no question about what KiCad does, only of whether you would
add this to the specification as a permitted way of doing it, with the classification differences it allows.
*Now: a span's ends are concave corners, or on an edge curving away from copper, where the span leaves it square.*

We also take nothing off the requested minimum, though "KiCad tests at the requested minimum reduced by twice the sum of the
board DRC epsilon, the board geometric maximum error, and the application extra-clearance allowance", as with exact curves
that has nothing to allow for. It is compared on the nanometre grid, so exactly the minimum passes. A fill read from a file is
still polygons, so can report a little under a minimum that its true curves would meet, where KiCad would not report.

**Q3. What is the "requested minimum" before a rule has been chosen?**
"It collects contributors by hit-testing the span midpoint with the requested minimum as radius, then uses the first
two returned objects as `A` and `B`." Those two are what select the rule that gives the minimum.
*Now: the largest minimum that any rule gives, or `rules.min_connection` if that is larger.*

**Q4. Must a span lie across copper?**
Nothing says so, but a slit's two inner corners are concave and near each other.
*Now: its middle must be in copper, and it must leave both its ends into copper, not across what their edges leave clear.*

**Q5. What is it to select a pair?**
"Native processing suppresses a vertex and its immediate neighbours after selecting a pair."
*Now: once a pair is reported, those two and what is next to them are set aside. A pair found too wide, or dividing nothing,
sets aside nothing. They are taken in order of x and then y, each trying the others after it, nearest first.*

## Keepouts

**Q6. Does a keepout have a `hole` evaluation?**
"The separate `hole` disallow evaluation still applies to every drilled pad or via", in the paragraph on implicit
keepouts, but a keepout's list has no `hole`, and we cannot tell which of its policies would stand for one.
*Now: only a rule's `disallow hole` evaluates holes. A keepout reports a via under `vias` and a pad under `pads`, and no
second result for its hole.*

**Q7. Which layers is a footprint tested on?**
"Its pads plus graphic shapes and barcodes on the tested layer; on a courtyard layer it is the first valid courtyard
outline instead."
*Now: every copper layer the keepout lists, and any other layer it names that the board has, so a keepout must name a
courtyard layer for a courtyard to be compared. A footprint is reported once for each such layer.*
