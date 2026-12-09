# Checks a board's fused STEP export against its unfused one in FreeCAD (run
# with freecadcmd).  Paths come from the environment: FUSED and UNFUSED.
#
# Both files: every solid the file holds is read as a valid, closed solid of
# positive volume, and no edge's two vertices are closer than the file's
# uncertainty (1e-6 mm).
#
# Bodies are grouped by their folders and name, less any number (each of a
# net's `Copper 1`, `Copper 2`... is one of its copper).  Each fused group: as many solids as OpenCASCADE's own fuse of the unfused
# bodies makes, of the same volume, and occupying the same space (both
# differences empty).  Where OpenCASCADE cannot intersect a solid with an
# identical copy of itself, as it cannot some with offset or extruded
# B-spline faces, the differences tell nothing; there each fused solid's
# volume sampled by OpenCASCADE's classifier must instead agree with its
# integrated volume.
#
# Prints a line for each part and ends with "RESULT pass" or "RESULT FAIL".
import math
import os
import random
import re
import sys

import FreeCAD
import Import
import Part

UNCERTAINTY = 1e-6
SAMPLES = 1500


def plain(label):
    """A label less the number FreeCAD adds to keep labels apart (Finish003,
    Pin 005) and any body number of ours (Copper 2)."""
    label = re.sub(r' \d+$', '', label)
    return re.sub(r' \d+$', '', re.sub(r'\d{3}$', '', label))


def parts(path):
    """The solids of the file by body: its folders' names and its own, each
    less any number."""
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


def fileProblems(path, read):
    """What is wrong with the file as text and as FreeCAD reads it."""
    text = open(path).read()
    problems = []
    held = len(re.findall(r'=MANIFOLD_SOLID_BREP\(', text))
    count = sum(len(s) for s in read.values())
    if held != count:
        problems.append(f'{held} solids in the file, {count} read')
    points = dict((m.group(1), tuple(float(v) for v in m.group(2).split(',')))
                  for m in re.finditer(r"#(\d+)=CARTESIAN_POINT\('',\(([^()]*)\)\);", text))
    vertices = dict((m.group(1), points[m.group(2)]) for m in re.finditer(r"#(\d+)=VERTEX_POINT\('',#(\d+)\);", text))
    short = 0
    for m in re.finditer(r"#\d+=EDGE_CURVE\('',#(\d+),#(\d+),", text):
        if m.group(1) != m.group(2) and math.dist(vertices[m.group(1)], vertices[m.group(2)]) < UNCERTAINTY:
            short += 1
    if short:
        problems.append(f'{short} edges shorter than {UNCERTAINTY}')
    for name, solids in read.items():
        for s in solids:
            try:
                volume = s.Volume
            except Exception:
                volume = None
            if not s.isValid() or not s.isClosed() or volume is None or volume <= 0:
                b = s.BoundBox
                problems.append(f'{name}: a solid valid {s.isValid()}, closed {s.isClosed()}, volume {volume},'
                                f' at {b.XMin:.3f},{b.YMin:.3f},{b.ZMin:.4f} .. {b.XMax:.3f},{b.YMax:.3f},{b.ZMax:.4f}')
    return problems


def booleansWork(solids):
    """Whether OpenCASCADE can intersect each solid with a copy of itself
    (and does not throw trying)."""
    try:
        for s in solids:
            if abs(s.common(s.copy()).Volume - s.Volume) > 1e-6 * max(1.0, s.Volume):
                return False
    except Exception:
        return False
    return True


def sampledVolume(solid, rng):
    b = solid.BoundBox
    inside = sum(solid.isInside(FreeCAD.Vector(rng.uniform(b.XMin, b.XMax), rng.uniform(b.YMin, b.YMax), rng.uniform(b.ZMin, b.ZMax)), 1e-9, True)
                 for _ in range(SAMPLES))
    return inside / SAMPLES * b.XLength * b.YLength * b.ZLength, inside


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    fusedPath, unfusedPath = os.environ['FUSED'], os.environ['UNFUSED']
    fused, unfused = parts(fusedPath), parts(unfusedPath)
    bad = 0
    for path, read in ((fusedPath, fused), (unfusedPath, unfused)):
        for problem in fileProblems(path, read):
            print(f'BAD {os.path.basename(path)}: {problem}')
            bad += 1
    groups = {n: [n] for n in unfused}
    for name in fused:
        if name not in groups:
            print(f'BAD {name}: not in the unfused export')
            bad += 1
    rng = random.Random(1)
    for name, members in groups.items():
        if name not in fused:
            print(f'BAD {name}: missing from the fused export')
            bad += 1
            continue
        src = [s for m in members for s in unfused[m]]
        try:
            whole = src[0].fuse(src[1:]) if len(src) > 1 else src[0]
            union = whole.removeSplitter()
            # Unifying faces can spoil a valid fuse (it does a ring of land
            # between stacked vias' barrels): the fuse as it is, then.
            if whole.isValid() and not union.isValid():
                union = whole
            union.Volume
        except Exception as error:
            print(f'BAD {name}: OpenCASCADE could not fuse the unfused bodies ({error})')
            bad += 1
            continue
        got = fused[name]
        try:
            volume = sum(s.Volume for s in got)
        except Exception:
            print(f'BAD {name}: a fused solid has no volume OpenCASCADE can compute')
            bad += 1
            continue
        tolerance = 1e-6 * max(1.0, union.Volume)
        ok = len(got) == len(union.Solids) and abs(volume - union.Volume) <= tolerance
        detail = f'{len(got)} solids (OCC fuse {len(union.Solids)}), volume {volume:.9f} vs {union.Volume:.9f}'
        differences = None
        if booleansWork(got) and booleansWork(union.Solids):
            try:
                ours = Part.makeCompound(got)
                differences = ours.cut(union).Volume, union.cut(ours).Volume
            except Exception:
                pass
        if differences:
            extra, lacking = differences
            ok = ok and extra <= tolerance and lacking <= tolerance
            detail += f', differences {extra:.2e} and {lacking:.2e}'
        else:
            for s in got:
                sampled, inside = sampledVolume(s, rng)
                # Four standard deviations of the sampled fraction, and a little.
                b = s.BoundBox
                p = inside / SAMPLES
                spread = 4 * math.sqrt(max(p * (1 - p), 1 / SAMPLES) / SAMPLES) * b.XLength * b.YLength * b.ZLength + tolerance
                if abs(sampled - s.Volume) > spread:
                    ok = False
                    detail += f'; a solid sampled at {sampled:.6f}, integrated {s.Volume:.6f}'
            detail += ', differences not computable (OCC booleans fail or throw), volumes sampled'
        print(f"{'ok ' if ok else 'BAD'} {name}: {detail}")
        bad += 0 if ok else 1
    print('RESULT', 'pass' if bad == 0 else 'FAIL')
    sys.stdout.flush()
    os._exit(0 if bad == 0 else 1)


main()
