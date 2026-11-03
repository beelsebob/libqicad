# Request: one reading left in connectivity

**Answered.** The answer is in `Design Rule Checking.md`: anchors decide only what takes part and where
links run, and contact of effective copper decides what joins, as the checks already had it. Nothing about
connectivity is left open.

Thank you for the fourth set of answers, in `Design Rule Checking.md` and `PCB File Format.md`. The
checks and refilling now follow them:

- Graphics connect islands when refilling, as they do in `isolated_copper`.
- Only a solid fill makes a graphic filled.
- A circle's cardinal points follow the board's axes, and an ellipse's major extremes come first.
- A pad keeps its anchors when a land is taken off or a drill covers it.
- A manual spoke's inner end must be strictly inside.
- A single-connection island counts its graph items, graphics and fill parts included.

Of the last request, nothing is left but this.

Please answer the question, and add the answer to the relevant document in its existing style. It says
what we do now, so "yes" is enough if that is right.

**Q1. Do anchors decide whether items join, or only what takes part?**
The section's first paragraph says copper joins "when their effective copper makes zero-clearance
geometric contact", an edge or a point being enough. The anchor paragraph ends: "This anchor set also
governs whether eligible same-net graphics, zones, pads, tracks, arcs, and vias join in the connectivity
graph". Read literally, that could make joining a test at anchors: an anchor of one item lying in or on
the copper of another. Under that reading, two tracks crossing in an X, or two pads overlapping without
either's centre in the other, would not join.
*Now: items join by any contact of their copper, as the first paragraph says. Anchors decide only what
takes part (a pad with no declared land, and so no anchor, takes none) and where `unconnected_items`
links run. `track_dangling` still tests the disc of a track's width round each end, as its own paragraph
says.*
