# Request: DRC traversal orders and marker points

Thank you for the marker item-order table in `Design Rule Checking.md`. It
settles the collision checks (UUID order) and the fixed-role checks (pad then
footprint, zone then pad, positive net then negative). Exclusions made in
KiCad will match ours for those.

Several rows order items by a traversal or a collector, and those orders are
not yet specified. Two independent implementations would walk the same graph
in different orders, emit different `items` lists, and so fail to match each
other's `drc_exclusions`. Marker points have the same problem where they
depend on which point a geometry operation returns. Please add the following
to the same document, in the same style.

## 1. Traversal and collector orders

For each check below, please give the starting item, the order neighbours
are visited, and how ties are broken. Ties include several items at one
point, several connections from one item, and equal lengths. If KiCad's
order depends on item storage order, say so and give that order in terms of
the board file (for example, the order items appear in `Board::items`, with
footprint children after their footprint).

- **unconnected_items:** what the connectivity edge is: between which two
  items of a disconnected net. If there are several candidate edges, which
  one is reported (the shortest? the first found?). Which end is the source
  and which the target.
- **shorting_items:** which two participants are reported when more than two
  items of different nets touch, and in what order.
- **connection_width:** how the narrow-span collector gathers items, and in
  what order.
- **length_out_of_range, skew_out_of_range, too_many_vias:** the traversal
  order of the matched route: which pad or end it starts from, and how
  branches are visited.
- **net_chain_stub_length, net_chain_return_path, net_chain_tuning_profiles:**
  the same, for a net chain.
- **diff_pair_uncoupled_length_too_long:** "routed-connection traversal order"
  for the positive and negative members.
- **Malformed Edge.Cuts pairs:** "outline-check traversal order": the order
  outline shapes are visited, and which of the two is first.

## 2. Marker points

The document says the marker is "the collision point returned by the
geometry operation" for collisions and distance violations. Please define
that point for each case so it can be computed independently:

- Two shapes overlapping (a short, a negative-clearance overlap): which point
  of the overlap.
- Two shapes closer than required: which of the nearest points (on the first
  item, the second, or another point), and how ties are broken when several
  pairs of points are equally near (parallel edges, concentric arcs).
- The "check-specific representative location" for the topology and
  aggregate checks: unconnected items, dangling tracks and vias, isolated
  copper, starved thermals, route-length and net-chain checks, and courtyard
  overlaps.
- How a point on an exact curve, which may not lie on the nanometre grid, is
  brought onto the grid.

## Format notes

As before: millimetres for lengths except where nanometre integers are the
point, the names of the PCB and project specifications, and compatibility
behaviour marked as such. Where KiCad's result depends on something not
stable (hash order, thread scheduling), please say so. We will then define
our own deterministic order for that check and flag it as not matching
KiCad's.
