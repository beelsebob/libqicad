#!/usr/bin/env python3
"""Compare two design rule reports written in the form KiCad writes them to a
file: ours (from libkicad_rw) and theirs (from KiCad).

Two violations are the same violation when they have the same type
("[clearance]") and the same items, compared by each item's description
("Pad 1 [GND] of R1 on F.Cu"). Lengths and other millimetre values in a
description must agree to within --epsilon, so two track segments of the same
net that differ only in length stay apart. Each violation is matched at most
once, nearest first.

A matched pair whose item positions all agree to within --epsilon is common
and is not listed. The rest are listed in three groups:

  * matched, but at least one item is up to --tolerance (3 mm) away,
  * in their report but not ours,
  * in our report but not theirs.

A matched pair whose positions agree but whose message or rule differs (an
"actual" value, say) is listed in a fourth group, only when there is one.

Usage: Tools/DiffDesignRuleReports.py OURS THEIRS [--tolerance MM] [--epsilon MM]
"""
import argparse
import itertools
import math
import re
import sys

HEADER = re.compile(r"^\[(\w+)\]: (.*)$")
ITEM = re.compile(r"^    @\((-?\d+(?:\.\d+)?) mm, (-?\d+(?:\.\d+)?) mm\): (.*)$")
DETAIL = re.compile(r"^    (\S.*)$")
MILLIMETRES = re.compile(r"(-?\d+(?:\.\d+)?) mm")


class Item:
    def __init__(self, x, y, description, line):
        self.x = x
        self.y = y
        self.description = description
        self.line = line
        self.shape = MILLIMETRES.sub("# mm", description)
        self.values = [float(v) for v in MILLIMETRES.findall(description)]


class Violation:
    def __init__(self, type, message, line, number):
        self.type = type
        self.message = message
        self.details = []
        self.items = []
        self.lines = [line]
        self.number = number

    def key(self):
        return (self.type, tuple(sorted(item.shape for item in self.items)))

    def text(self):
        return "\n".join(self.lines)


def parse(path):
    violations = []
    current = None
    with open(path, encoding="utf-8") as file:
        for number, line in enumerate(file, 1):
            line = line.rstrip("\n")
            header = HEADER.match(line)
            if header:
                current = Violation(header.group(1), header.group(2), line, number)
                violations.append(current)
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
            # Blank lines and "** Found N DRC violations **" section headers
            # end the current violation.
            current = None
    return violations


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
    items that agree in description with the smallest worst distance, or None."""
    best = None
    for order in itertools.permutations(theirs.items):
        pairs = list(zip(ours.items, order))
        if not all(o.shape == t.shape and values_agree(o.values, t.values, epsilon) for o, t in pairs):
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
    print("== %s (%d) ==" % (title, len(entries)), file=out)
    for entry in entries:
        print(entry, file=out)
    print(file=out)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("ours", help="our report")
    parser.add_argument("theirs", help="their (KiCad's) report")
    parser.add_argument("--tolerance", type=float, default=3.0,
                        help="how far apart, in mm, a matched item may be (default 3)")
    parser.add_argument("--epsilon", type=float, default=0.001,
                        help="differences up to this many mm count as rounding (default 0.001)")
    arguments = parser.parse_args()

    ours = parse(arguments.ours)
    theirs = parse(arguments.theirs)
    matched, theirs_only, ours_only = match(ours, theirs, arguments.tolerance, arguments.epsilon)

    moved = [m for m in matched if m[0] > arguments.epsilon]
    still = [m for m in matched if m[0] <= arguments.epsilon]
    reworded = [m for m in still if not details_agree(m[1], m[2], arguments.epsilon)]
    common = len(still) - len(reworded)

    out = sys.stdout
    print("Ours:   %s (%d violations)" % (arguments.ours, len(ours)), file=out)
    print("Theirs: %s (%d violations)" % (arguments.theirs, len(theirs)), file=out)
    print("Common, ignored: %d" % common, file=out)
    print("Positions differ by up to %g mm: %d" % (arguments.tolerance, len(moved)), file=out)
    print("Theirs only: %d" % len(theirs_only), file=out)
    print("Ours only: %d" % len(ours_only), file=out)
    if reworded:
        print("Same positions, different message or rule: %d" % len(reworded), file=out)
    print(file=out)

    section("Common, but positions differ by up to %g mm" % arguments.tolerance,
            [format_pair(o, t, pairs, arguments.epsilon) for _, o, t, pairs in moved], out)
    section("Theirs only", [v.text() for v in theirs_only], out)
    section("Ours only", [v.text() for v in ours_only], out)
    if reworded:
        section("Same positions, different message or rule",
                [format_pair(o, t, pairs, arguments.epsilon) for _, o, t, pairs in reworded], out)


if __name__ == "__main__":
    main()
