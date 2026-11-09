#!/usr/bin/env python3
"""Compare two whole design rule reports written in the form KiCad writes them
to a file: ours (from libkicad_rw) and theirs (from KiCad), and list the
differences nobody has explained yet.

Two violations are the same violation when they have the same type
("[clearance]") and the same items, compared by each item's description
("Pad 1 [GND] of R1 on F.Cu"). Lengths and other millimetre values in a
description must agree to within --epsilon, so two track segments of the same
net that differ only in length stay apart. A track, arc or via is the same
item only at the same position, to within --epsilon too: a report gives each
at a point of its own, a track or arc at its start and a via at its centre,
and many of one net are described alike. Other items may be up to --tolerance
apart. Each violation is matched at most once, nearest first. A matched pair whose item positions all agree to within
--epsilon, and whose message and rule agree, is common and is not listed.

Every other difference is either explained, by one of the rules below, or
unexplained. Only the unexplained are listed, unless --explained is given;
the explained are counted by reason. The rules are differences this library
makes on purpose, or ones KiCad's documented behaviour accounts for:

  stretch        KiCad reports a clearance per pair of items it happens to
                 test; we report one per stretch along which a run of track
                 is too close (drc::ClearanceStretches), naming its closest
                 approach. A clearance of theirs is covered by one of ours
                 between the same nets, the track on the same layer, any other
                 item the same item, and ours at least as close. The covering
                 violation of ours is explained too, if it is ours alone, and
                 so is one matched whose measurement alone differs, ours the
                 closer.
  first-hit      KiCad stops searching from a track, arc or via at the first
                 clearance, short or hole clearance it finds. A clearance or
                 short of ours alone is explained where one of its tracks,
                 arcs or vias has another such finding in their report.
  repeats        We drop a hole clearance where the same two items have a
                 short or clearance (DesignRuleRepeats.cpp). A hole clearance
                 of theirs alone is explained where ours has one of those
                 between the same items.
  arcs           KiCad flattens arcs; we measure them exactly. A diff pair gap
                 of ours alone between arcs only, short of its minimum by no
                 more than --arc-error, is explained.
  fills          Given --refilled, as ours was made with --refill-zones: a
                 copper sliver of theirs alone is explained. KiCad's fill can
                 leave one zone's fill lying a nanometre outside another's
                 edge, and reports the point of copper beside the notch
                 between; ours leaves no such part.
  ratsnest       Which items KiCad names for a missing connection is internal
                 to it. A missing connection of ours alone is explained by one
                 of theirs alone on the same net, each once.
  known          Listed in a --known file (below), for what the report cannot
                 show.

A --known file lists one difference per line, blank lines and lines starting
"#" ignored, fields separated by " | ":

  ours|theirs | type | x | y | reason

which explains a violation of that side and type alone, one of whose items is
at (x, y) to within --epsilon.

The reports' blocks are compared too: whether both have each block ("Found
400 DRC violations"), whether each count is of what is listed under it, which
block each matched violation is in, and the checks each lists as ignored.

Usage: Tools/DiffDesignRuleReports.py OURS THEIRS [--known FILE] [--explained]
           [--refilled] [--tolerance MM] [--epsilon MM] [--arc-error MM]
"""
import argparse
import itertools
import math
import re
import sys

HEADER = re.compile(r"^\[(\w+)\]: (.*)$")
ITEM = re.compile(r"^    @\((-?\d+(?:\.\d+)?) mm, (-?\d+(?:\.\d+)?) mm\): (.*)$")
DETAIL = re.compile(r"^    (\S.*)$")
BLOCK = re.compile(r"^\*\* Found (\d+) (.*?) \*\*$")
IGNORED = re.compile(r"^    - (.*)$")
MILLIMETRES = re.compile(r"(-?\d+(?:\.\d+)?) mm")
# "Track (arc) [GND] on F.Cu, length 1.0000 mm", "Pad 1 [GND] of R1 on F.Cu",
# "Via [GND] on F.Cu - B.Cu": the kind, the net and the layer.
NAMED = re.compile(r"^(?P<kind>.*?) \[(?P<net>.*)\](?: of \S+)? on (?P<layer>[^,]*)")
BOUNDS = re.compile(r"(-?\d+(?:\.\d+)?) mm; actual (-?\d+(?:\.\d+)?) mm")

ROUTED_FINDINGS = {"clearance", "shorting_items", "hole_clearance"}


class Item:
    def __init__(self, x, y, description, line):
        self.x = x
        self.y = y
        self.description = description
        self.line = line
        self.shape = MILLIMETRES.sub("# mm", description)
        self.values = [float(v) for v in MILLIMETRES.findall(description)]
        named = NAMED.match(description)
        self.kind = named.group("kind") if named else description
        self.net = named.group("net") if named else None
        self.layer = named.group("layer") if named else None

    def track(self):
        return self.kind in ("Track", "Track (arc)")

    def arc(self):
        return self.kind == "Track (arc)"

    def routed(self):
        return self.track() or self.kind == "Via"

    def same(self, other, epsilon):
        return self.description == other.description and distance(self, other) <= epsilon


class Violation:
    def __init__(self, type, message, line, number, block):
        self.type = type
        self.message = message
        self.details = []
        self.items = []
        self.lines = [line]
        self.number = number
        self.block = block
        bounds = BOUNDS.search(message)
        self.limit = float(bounds.group(1)) if bounds else None
        self.actual = float(bounds.group(2)) if bounds else None

    def key(self):
        return (self.type, tuple(sorted(item.shape for item in self.items)))

    def nets(self):
        return sorted(item.net or "" for item in self.items)

    def text(self):
        return "\n".join(self.lines)


class Report:
    def __init__(self, path):
        self.path = path
        self.violations = []
        self.blocks = {}  # block title -> the count it states
        self.ignored = []
        self.parse()

    def parse(self):
        current = None
        block = None
        with open(self.path, encoding="utf-8") as file:
            for number, line in enumerate(file, 1):
                line = line.rstrip("\n")
                found = BLOCK.match(line)
                if found:
                    block = found.group(2)
                    self.blocks[block] = int(found.group(1))
                    current = None
                    continue
                if line == "** Ignored checks **":
                    block = "ignored"
                    current = None
                    continue
                if block == "ignored":
                    ignored = IGNORED.match(line)
                    if ignored:
                        self.ignored.append(ignored.group(1))
                    continue
                header = HEADER.match(line)
                if header:
                    current = Violation(header.group(1), header.group(2), line, number, block)
                    self.violations.append(current)
                    continue
                if current is None:
                    continue
                item = ITEM.match(line)
                if item:
                    current.items.append(Item(float(item.group(1)), float(item.group(2)), item.group(3), line))
                    current.lines.append(line)
                    continue
                detail = DETAIL.match(line)
                if detail:
                    current.details.append(detail.group(1))
                    current.lines.append(line)
                    continue
                # A blank line ends the current violation.
                current = None


def values_agree(a, b, epsilon):
    return len(a) == len(b) and all(abs(x - y) <= epsilon for x, y in zip(a, b))


def text_agrees(a, b, epsilon):
    return (MILLIMETRES.sub("# mm", a) == MILLIMETRES.sub("# mm", b)
            and values_agree([float(v) for v in MILLIMETRES.findall(a)],
                             [float(v) for v in MILLIMETRES.findall(b)], epsilon))


def distance(a, b):
    return math.hypot(a.x - b.x, a.y - b.y)


def pair_items(ours, theirs, epsilon):
    """Return (worst distance, [(our item, their item)]) for the pairing of
    items that agree in description, and routed items in position, with the
    smallest worst distance, or None."""
    best = None
    for order in itertools.permutations(theirs.items):
        pairs = list(zip(ours.items, order))
        if not all(o.shape == t.shape and values_agree(o.values, t.values, epsilon)
                   and (not o.routed() or distance(o, t) <= epsilon) for o, t in pairs):
            continue
        worst = max((distance(o, t) for o, t in pairs), default=0.0)
        if best is None or worst < best[0]:
            best = (worst, pairs)
    return best


def details_agree(ours, theirs, epsilon):
    return (text_agrees(ours.message, theirs.message, epsilon)
            and len(ours.details) == len(theirs.details)
            and all(text_agrees(a, b, epsilon) for a, b in zip(ours.details, theirs.details)))


def match(ours, theirs, tolerance, epsilon):
    groups = {}
    for violation in theirs:
        groups.setdefault(violation.key(), []).append(violation)

    candidates = []
    for o in ours:
        for t in groups.get(o.key(), []):
            paired = pair_items(o, t, epsilon)
            if paired is not None and paired[0] <= tolerance:
                agree = details_agree(o, t, epsilon)
                candidates.append((paired[0], not agree, o.number, t.number, o, t, paired[1]))
    candidates.sort(key=lambda c: c[:4])

    matched = []
    used_ours = set()
    used_theirs = set()
    for worst, _, _, _, o, t, pairs in candidates:
        if id(o) in used_ours or id(t) in used_theirs:
            continue
        used_ours.add(id(o))
        used_theirs.add(id(t))
        matched.append((worst, o, t, pairs))
    matched.sort(key=lambda m: m[1].number)

    ours_only = [v for v in ours if id(v) not in used_ours]
    theirs_only = [v for v in theirs if id(v) not in used_theirs]
    return matched, theirs_only, ours_only


# --- explanations -------------------------------------------------------------------


def covers(stretch, pair, epsilon, slack):
    """Whether our clearance `stretch` covers the clearance `pair` of theirs:
    between the same nets, each track of theirs matched by a track of ours of
    its net on its layer, anything else by the same item, and ours at least
    as close."""
    if stretch.type != "clearance" or pair.type != "clearance":
        return False
    if len(stretch.items) != 2 or len(pair.items) != 2 or stretch.nets() != pair.nets():
        return False
    if stretch.actual is None or pair.actual is None or stretch.actual > pair.actual + slack:
        return False
    for order in itertools.permutations(stretch.items):
        if all((t.track() and o.track() and o.net == t.net and o.layer == t.layer)
               or (not t.track() and o.same(t, epsilon))
               for o, t in zip(order, pair.items)):
            return True
    return False


def slack_for(*violations, epsilon, arc_error):
    """How much closer than theirs ours may be: rounding, and KiCad's flattening
    where an arc is among the items."""
    arcs = any(item.arc() for v in violations for item in v.items)
    return epsilon + (arc_error if arcs else 0.0)


def read_known(path):
    known = []
    with open(path, encoding="utf-8") as file:
        for number, line in enumerate(file, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            fields = [field.strip() for field in line.split(" | ")]
            if len(fields) != 5 or fields[0] not in ("ours", "theirs"):
                sys.exit("%s:%d: expected 'ours|theirs | type | x | y | reason'" % (path, number))
            known.append((fields[0], fields[1], float(fields[2]), float(fields[3]), fields[4]))
    return known


def explain(ours, theirs, matched, theirs_only, ours_only, known, epsilon, arc_error, refilled):
    """Return {id(violation): reason} for each difference explained, and the
    matched pairs whose different measurement is explained."""
    reasons = {}
    reworded = set()

    # stretch: a pair of theirs covered by a stretch of ours, which is then explained too.
    ours_alone = {id(v) for v in ours_only}
    for t in theirs_only:
        for o in ours:
            if covers(o, t, epsilon, slack_for(o, t, epsilon=epsilon, arc_error=arc_error)):
                reasons[id(t)] = "stretch"
                if id(o) in ours_alone:
                    reasons.setdefault(id(o), "stretch")
                break
    for _, o, t, _ in matched:
        if (o.type == "clearance" and o.actual is not None and t.actual is not None
                and o.actual <= t.actual + slack_for(o, t, epsilon=epsilon, arc_error=arc_error)
                and text_agrees(MILLIMETRES.sub("", o.message), MILLIMETRES.sub("", t.message), epsilon)
                and len(o.details) == len(t.details)
                and all(text_agrees(a, b, epsilon) for a, b in zip(o.details, t.details))):
            reworded.add(id(o))

    # first-hit: a routed item of ours already found by KiCad with something else.
    found = [item for v in theirs if v.type in ROUTED_FINDINGS for item in v.items if item.routed()]
    for o in ours_only:
        if id(o) in reasons or o.type not in ("clearance", "shorting_items"):
            continue
        if any(item.routed() and any(item.same(f, epsilon) for f in found) for item in o.items):
            reasons[id(o)] = "first-hit"

    # repeats: a hole clearance of theirs whose items have a short or clearance of ours.
    for t in theirs_only:
        if id(t) in reasons or t.type != "hole_clearance":
            continue
        for o in ours:
            if o.type in ("shorting_items", "clearance") and len(o.items) == len(t.items) and all(
                    any(oi.same(ti, epsilon) or (oi.track() and ti.track() and oi.net == ti.net and oi.layer == ti.layer)
                        for oi in o.items) for ti in t.items):
                reasons[id(t)] = "repeats"
                break

    # arcs: diff pair gaps between arcs a little short.
    for o in ours_only:
        if (id(o) not in reasons and o.type == "diff_pair_gap_out_of_range" and o.items
                and all(item.arc() for item in o.items) and o.limit is not None and o.actual is not None
                and 0.0 <= o.limit - o.actual <= arc_error):
            reasons[id(o)] = "arcs"

    # fills: KiCad's slivers, beside parts of its fills that ours, refilled, does not leave.
    if refilled:
        for t in theirs_only:
            if id(t) not in reasons and t.type == "copper_sliver":
                reasons[id(t)] = "fills"

    # ratsnest: missing connections on one net in both, naming other items.
    spare = [t for t in theirs_only if t.type == "unconnected_items" and id(t) not in reasons]
    for o in ours_only:
        if o.type != "unconnected_items" or id(o) in reasons:
            continue
        for t in spare:
            if set(o.nets()) == set(t.nets()):
                reasons[id(o)] = reasons[id(t)] = "ratsnest"
                spare.remove(t)
                break

    # known: listed by hand.
    for side, violations in (("ours", ours_only), ("theirs", theirs_only)):
        for v in violations:
            if id(v) in reasons:
                continue
            for k_side, k_type, x, y, reason in known:
                if k_side == side and k_type == v.type and any(
                        math.hypot(item.x - x, item.y - y) <= epsilon for item in v.items):
                    reasons[id(v)] = "known: " + reason
                    break
    return reasons, reworded


# --- output -------------------------------------------------------------------------


def format_pair(o, t, pairs, epsilon):
    lines = [o.lines[0]]
    if not text_agrees(o.message, t.message, epsilon):
        lines.append("  theirs: " + t.lines[0])
    for i, detail in enumerate(o.details):
        lines.append("    " + detail)
        theirs_detail = t.details[i] if i < len(t.details) else ""
        if not text_agrees(detail, theirs_detail, epsilon):
            lines.append("  theirs:   " + theirs_detail)
    for extra in t.details[len(o.details):]:
        lines.append("  theirs:   " + extra)
    for our_item, their_item in pairs:
        lines.append(our_item.line)
        away = distance(our_item, their_item)
        if away <= epsilon:
            lines.append("        theirs: same position")
        else:
            lines.append("        theirs: @(%.4f mm, %.4f mm), %.4f mm away (dx %+.4f, dy %+.4f)"
                         % (their_item.x, their_item.y, away,
                            their_item.x - our_item.x, their_item.y - our_item.y))
        if our_item.description != their_item.description:
            lines.append("        theirs: " + their_item.description)
    return "\n".join(lines)


def section(title, entries, out):
    if not entries:
        return
    print("== %s (%d) ==" % (title, len(entries)), file=out)
    for entry in entries:
        print(entry, file=out)
    print(file=out)


def blocks_differ(ours, theirs, matched):
    """The differences in the reports' blocks: their stated counts, where each
    matched violation is, and the checks ignored."""
    lines = []
    # A count differing only as the violations listed do is no difference of its own.
    for block in sorted(set(ours.blocks) | set(theirs.blocks)):
        for side, report, other in (("ours", ours, theirs), ("theirs", theirs, ours)):
            if block not in report.blocks:
                lines.append("\"Found N %s\": only theirs has the block" % block if side == "ours"
                             else "\"Found N %s\": only ours has the block" % block)
                break
            listed = sum(1 for v in report.violations if v.block == block)
            if report.blocks[block] != listed:
                lines.append("\"Found N %s\": %s says %d, but lists %d" % (block, side, report.blocks[block], listed))
    moved = {}
    for _, o, t, _ in matched:
        if o.block != t.block:
            moved.setdefault((o.type, o.block, t.block), 0)
            moved[(o.type, o.block, t.block)] += 1
    for (type, o_block, t_block), count in sorted(moved.items()):
        lines.append("[%s] x%d: ours under \"%s\", theirs under \"%s\"" % (type, count, o_block, t_block))
    if ours.ignored != theirs.ignored:
        for check in theirs.ignored:
            if check not in ours.ignored:
                lines.append("Ignored by theirs only: " + check)
        for check in ours.ignored:
            if check not in theirs.ignored:
                lines.append("Ignored by ours only: " + check)
        if sorted(ours.ignored) == sorted(theirs.ignored):
            lines.append("Ignored checks listed in another order")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("ours", help="our report")
    parser.add_argument("theirs", help="their (KiCad's) report")
    parser.add_argument("--known", help="a file of differences explained by hand")
    parser.add_argument("--explained", action="store_true", help="list the explained differences too")
    parser.add_argument("--refilled", action="store_true", help="ours was made with --refill-zones")
    parser.add_argument("--tolerance", type=float, default=3.0,
                        help="how far apart, in mm, a matched item other than a track, arc or via may be (default 3)")
    parser.add_argument("--epsilon", type=float, default=0.001,
                        help="differences up to this many mm count as rounding (default 0.001)")
    parser.add_argument("--arc-error", type=float, default=0.005,
                        help="how far, in mm, KiCad's flattening of an arc may move it (default 0.005)")
    arguments = parser.parse_args()
    epsilon = arguments.epsilon

    ours = Report(arguments.ours)
    theirs = Report(arguments.theirs)
    known = read_known(arguments.known) if arguments.known else []
    matched, theirs_only, ours_only = match(ours.violations, theirs.violations, arguments.tolerance, epsilon)
    reasons, reworded_explained = explain(ours.violations, theirs.violations, matched, theirs_only, ours_only,
                                          known, epsilon, arguments.arc_error, arguments.refilled)

    moved = [m for m in matched if m[0] > epsilon]
    still = [m for m in matched if m[0] <= epsilon]
    reworded = [m for m in still if not details_agree(m[1], m[2], epsilon)]
    common = len(still) - len(reworded)
    reworded_open = [m for m in reworded if id(m[1]) not in reworded_explained]
    theirs_open = [v for v in theirs_only if id(v) not in reasons]
    ours_open = [v for v in ours_only if id(v) not in reasons]
    structure = blocks_differ(ours, theirs, matched)

    counts = {}
    for v in theirs_only + ours_only:
        if id(v) in reasons:
            side = "theirs" if v in theirs_only else "ours"
            key = (reasons[id(v)].split(":")[0], side, v.type)
            counts[key] = counts.get(key, 0) + 1
    if reworded_explained:
        for _, o, _, _ in reworded:
            if id(o) in reworded_explained:
                key = ("stretch", "measured", o.type)
                counts[key] = counts.get(key, 0) + 1

    out = sys.stdout
    print("Ours:   %s (%d violations)" % (arguments.ours, len(ours.violations)), file=out)
    print("Theirs: %s (%d violations)" % (arguments.theirs, len(theirs.violations)), file=out)
    print("Common: %d" % common, file=out)
    print("Explained: %d" % sum(counts.values()), file=out)
    for (reason, side, type), count in sorted(counts.items()):
        print("    %-10s %-8s [%s] x%d" % (reason, side, type, count), file=out)
    unexplained = len(moved) + len(reworded_open) + len(theirs_open) + len(ours_open) + len(structure)
    print("Unexplained: %d" % unexplained, file=out)
    for title, entries in (("report blocks", structure), ("positions differ", moved),
                           ("measurement or wording differs", reworded_open),
                           ("theirs only", theirs_open), ("ours only", ours_open)):
        if entries:
            per_type = {}
            for entry in entries:
                type = entry[1].type if isinstance(entry, tuple) else entry.type if isinstance(entry, Violation) else None
                if type:
                    per_type[type] = per_type.get(type, 0) + 1
            print("    %-31s %d%s" % (title, len(entries), "  (" + ", ".join(
                "%s %d" % kv for kv in sorted(per_type.items())) + ")" if per_type else ""), file=out)
    print(file=out)

    section("Report blocks", structure, out)
    section("Positions differ by up to %g mm" % arguments.tolerance,
            [format_pair(o, t, pairs, epsilon) for _, o, t, pairs in moved], out)
    section("Same positions, measurement or wording differs",
            [format_pair(o, t, pairs, epsilon) for _, o, t, pairs in reworded_open], out)
    section("Theirs only", [v.text() for v in theirs_open], out)
    section("Ours only", [v.text() for v in ours_open], out)
    if arguments.explained:
        section("Explained, theirs only",
                ["(%s)\n%s" % (reasons[id(v)], v.text()) for v in theirs_only if id(v) in reasons], out)
        section("Explained, ours only",
                ["(%s)\n%s" % (reasons[id(v)], v.text()) for v in ours_only if id(v) in reasons], out)
        section("Explained, ours closer along a stretch",
                [format_pair(o, t, pairs, epsilon) for _, o, t, pairs in reworded if id(o) in reworded_explained], out)


if __name__ == "__main__":
    main()
