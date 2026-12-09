# Checks a board's countersinks in its STEP export against OpenCASCADE's own
# cones, in FreeCAD (run with freecadcmd).  Paths and cones come from the
# environment: CUT, the board's export; UNCUT, the export of the same board
# with its countersinks taken out; CONES, each countersink as
# `face,radius,slope,deep,front,x,y` (model coordinates: the height of its
# copper face, its radius there, how much it narrows for each unit in, the
# height where it stops, 1 from the front or 0 from the back, and its axis),
# the countersinks separated by `|`.
#
# Each countersink is a cone from its face to where it stops, and a cylinder
# of its radius 0.501 mm out past its face.  Each body of UNCUT less those, a
# solid at a time, must have the volume of the same body of CUT, to 1e-7 mm³
# and a billionth of the volume.  (Not as many solids: a countersink splits
# the unfused export's prisms at its face, and UNCUT may be fused or not.
# Nor the differences between the two: OpenCASCADE's booleans of solids with
# faces bounded by B-splines are not sure enough.  checkStep.py checks that
# each solid is valid.)
#
# Prints a line for each body and ends with "RESULT pass" or "RESULT FAIL".
import os
import re
import sys

import FreeCAD
import Import
import Part


def plain(label):
    """A label less the number FreeCAD adds to keep labels apart and any
    body number of ours (as checkStep.py)."""
    label = re.sub(r' \d+$', '', label)
    return re.sub(r' \d+$', '', re.sub(r'\d{3}$', '', label))


def parts(path):
    doc = FreeCAD.newDocument()
    Import.insert(path, doc.Name)
    out = {}
    for o in doc.Objects:
        if hasattr(o, 'Shape') and o.Shape.Solids and o.TypeId == 'Part::Feature':
            names = [plain(o.Label)]
            p = o.getParentGeoFeatureGroup()
            while p is not None and p.getParentGeoFeatureGroup() is not None:
                names.insert(0, plain(p.Label))
                p = p.getParentGeoFeatureGroup()
            out.setdefault('/'.join(names), []).extend(o.Shape.Solids)
    return out


def countersink(face, radius, slope, deep, front, x, y):
    way = -1 if front else 1
    depth = abs(face - deep)
    cone = Part.makeCone(radius, max(radius - depth * slope, 0.0), depth, FreeCAD.Vector(x, y, face), FreeCAD.Vector(0, 0, way))
    past = Part.makeCylinder(radius, 0.501, FreeCAD.Vector(x, y, face), FreeCAD.Vector(0, 0, -way))
    return cone.fuse(past)


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    tool = None
    for spec in os.environ['CONES'].split('|'):
        face, radius, slope, deep, front, x, y = (float(v) for v in spec.split(','))
        made = countersink(face, radius, slope, deep, front == 1, x, y)
        tool = made if tool is None else tool.fuse(made)
    cut, uncut = parts(os.environ['CUT']), parts(os.environ['UNCUT'])
    bad = 0
    for name in sorted(set(cut) | set(uncut)):
        ours = cut.get(name, [])
        # A solid at a time: OpenCASCADE cuts a compound of them less surely.
        theirs = [piece for s in uncut.get(name, []) for piece in s.cut(tool).Solids]
        volume = sum(s.Volume for s in ours)
        expected = sum(s.Volume for s in theirs)
        ok = abs(volume - expected) <= 1e-7 + 1e-9 * expected
        print(f"{'ok ' if ok else 'BAD'} {name}: volume {volume:.10f} vs {expected:.10f}")
        bad += 0 if ok else 1
    print('RESULT', 'pass' if bad == 0 else 'FAIL')
    sys.stdout.flush()
    os._exit(0 if bad == 0 else 1)


main()
