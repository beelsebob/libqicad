#!/usr/bin/env python3
"""Generate the STEP fixtures in Tests/Data/Step/Models that show how a model's
faces came out open in the glTF export: small solids, each written the way
some files are (an edge's start and end swapped, two edges along one line, an
outline crossing itself, a sliver of face between two curves for one line, a
spline whose points between an edge's end and a knot are all but one).

Run with no argument to write them there, or with the folder to write them to.
"""
import math
import sys
from pathlib import Path


def num(x):
    if abs(x) < 1e-15:
        x = 0.0
    s = repr(float(x))
    if 'e' in s or 'E' in s:
        mantissa, exponent = s.lower().split('e')
        if '.' not in mantissa:
            mantissa += '.'
        return f"{mantissa}E{int(exponent)}"
    return s


class Step:
    def __init__(self, name):
        self.name = name
        self.lines = []
        self.n = 9  # #1-#9 are the units and contexts

    def add(self, text):
        self.n += 1
        self.lines.append(f"#{self.n} = {text};")
        return self.n

    def point(self, p):
        return self.add(f"CARTESIAN_POINT('',({','.join(num(c) for c in p)}))")

    def direction(self, d):
        length = math.sqrt(sum(c * c for c in d))
        return self.add(f"DIRECTION('',({','.join(num(c / length) for c in d)}))")

    def vertex(self, p):
        return self.add(f"VERTEX_POINT('',#{self.point(p)})")

    def placement(self, origin, z, x):
        o = self.point(origin)
        zd = self.direction(z)
        xd = self.direction(x)
        return self.add(f"AXIS2_PLACEMENT_3D('',#{o},#{zd},#{xd})")

    def line(self, start, end):
        d = [b - a for a, b in zip(start, end)]
        length = math.sqrt(sum(c * c for c in d))
        p = self.point(start)
        v = self.add(f"VECTOR('',#{self.direction(d)},{num(length)})")
        return self.add(f"LINE('',#{p},#{v})")

    def circle(self, centre, axis, x, radius):
        return self.add(f"CIRCLE('',#{self.placement(centre, axis, x)},{num(radius)})")

    def spline(self, degree, points, multiplicities, knots):
        ids = [self.point(p) for p in points]
        return self.add(
            f"B_SPLINE_CURVE_WITH_KNOTS('',{degree},({','.join(f'#{i}' for i in ids)}),.UNSPECIFIED.,.F.,.F.,"
            f"({','.join(str(m) for m in multiplicities)}),({','.join(num(k) for k in knots)}),.UNSPECIFIED.)")

    def edge(self, start, end, curve, same=True):
        return self.add(f"EDGE_CURVE('',#{start},#{end},#{curve},{'.T.' if same else '.F.'})")

    def loop(self, uses):
        oriented = [self.add(f"ORIENTED_EDGE('',*,*,#{e},{'.T.' if fwd else '.F.'})") for e, fwd in uses]
        return self.add(f"EDGE_LOOP('',({','.join(f'#{o}' for o in oriented)}))")

    def plane(self, origin, normal, x):
        return self.add(f"PLANE('',#{self.placement(origin, normal, x)})")

    def cylinder(self, origin, axis, x, radius):
        return self.add(f"CYLINDRICAL_SURFACE('',#{self.placement(origin, axis, x)},{num(radius)})")

    def face(self, loops, surface, same=True):
        """loops: [outer uses, hole uses, ...]."""
        bounds = []
        for i, uses in enumerate(loops):
            l = self.loop(uses)
            kind = 'FACE_OUTER_BOUND' if i == 0 else 'FACE_BOUND'
            bounds.append(self.add(f"{kind}('',#{l},.T.)"))
        return self.add(f"ADVANCED_FACE('',({','.join(f'#{b}' for b in bounds)}),#{surface},{'.T.' if same else '.F.'})")

    def write(self, folder, faces, description):
        shell = self.add(f"CLOSED_SHELL('',({','.join(f'#{f}' for f in faces)}))")
        solid = self.add(f"MANIFOLD_SOLID_BREP('{self.name}',#{shell})")
        product = self.add(f"PRODUCT('{self.name}','{self.name}','',(#8))")
        formation = self.add(f"PRODUCT_DEFINITION_FORMATION('','',#{product})")
        definition = self.add(f"PRODUCT_DEFINITION('design','',#{formation},#9)")
        shape = self.add(f"PRODUCT_DEFINITION_SHAPE('','',#{definition})")
        origin = self.placement((0, 0, 0), (0, 0, 1), (1, 0, 0))
        representation = self.add(f"ADVANCED_BREP_SHAPE_REPRESENTATION('{self.name}',(#{solid},#{origin}),#5)")
        self.add(f"SHAPE_DEFINITION_REPRESENTATION(#{shape},#{representation})")
        head = f"""ISO-10303-21;
HEADER;
FILE_DESCRIPTION(('libkicad_rw test fixture: {description}'),'2;1');
FILE_NAME('{self.name}.step','2026-12-10T00:00:00',(''),(''),'','','');
FILE_SCHEMA(('AUTOMOTIVE_DESIGN {{ 1 0 10303 214 1 1 1 1 }}'));
ENDSEC;
DATA;
#1 = ( LENGTH_UNIT() NAMED_UNIT(*) SI_UNIT(.MILLI.,.METRE.) );
#2 = ( NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.) );
#3 = ( NAMED_UNIT(*) SI_UNIT($,.STERADIAN.) SOLID_ANGLE_UNIT() );
#4 = UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.E-07),#1,'distance_accuracy_value','confusion accuracy');
#5 = ( GEOMETRIC_REPRESENTATION_CONTEXT(3) GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT((#4)) GLOBAL_UNIT_ASSIGNED_CONTEXT((#1,#2,#3)) REPRESENTATION_CONTEXT('Context #1','3D Context with UNIT and UNCERTAINTY') );
#6 = APPLICATION_CONTEXT('core data for automotive mechanical design processes');
#7 = APPLICATION_PROTOCOL_DEFINITION('international standard','automotive_design',2000,#6);
#8 = PRODUCT_CONTEXT('',#6,'mechanical');
#9 = PRODUCT_DEFINITION_CONTEXT('part definition',#6,'design');
"""
        Path(folder, f"{self.name}.step").write_text(head + "\n".join(self.lines) + "\nENDSEC;\nEND-ISO-10303-21;\n")


def turnedEdge(folder):
    """A cylinder (radius 2, height 5) whose ends are each two half circles and
    whose side is two half cylinders; the file has one half circle's start and
    end the wrong way round, so that neither loop it is in follows on."""
    s = Step('turned_edge')
    b0, b1 = s.vertex((2, 0, 0)), s.vertex((-2, 0, 0))
    t0, t1 = s.vertex((2, 0, 5)), s.vertex((-2, 0, 5))
    cb = s.circle((0, 0, 0), (0, 0, 1), (1, 0, 0), 2)
    ct = s.circle((0, 0, 5), (0, 0, 1), (1, 0, 0), 2)
    bUpper = s.edge(b0, b1, cb)
    bLower = s.edge(b0, b1, cb)  # should run from b1 to b0
    tUpper = s.edge(t0, t1, ct)
    tLower = s.edge(t1, t0, ct)
    seam0 = s.edge(b0, t0, s.line((2, 0, 0), (2, 0, 5)))
    seam1 = s.edge(b1, t1, s.line((-2, 0, 0), (-2, 0, 5)))
    side = s.cylinder((0, 0, 0), (0, 0, 1), (1, 0, 0), 2)
    faces = [
        s.face([[(bUpper, True), (seam1, True), (tUpper, False), (seam0, False)]], side),
        s.face([[(bLower, True), (seam0, True), (tLower, False), (seam1, False)]], side),
        s.face([[(bUpper, False), (bLower, False)]], s.plane((0, 0, 0), (0, 0, -1), (1, 0, 0))),
        s.face([[(tUpper, True), (tLower, True)]], s.plane((0, 0, 5), (0, 0, 1), (1, 0, 0))),
    ]
    s.write(folder, faces, 'a half circle with its start and end swapped')


def twinEdges(folder):
    """A cylinder (radius 2, height 5) whose side is two faces, on surfaces
    turned 10 degrees from each other, meeting across a ring of no width at
    z = 2.5 between two circles along the same line: each its own vertex, at
    the same point, and turning the other way."""
    s = Step('twin_edges')
    vb, vm1, vm2, vt = s.vertex((2, 0, 0)), s.vertex((2, 0, 2.5)), s.vertex((2, 0, 2.5)), s.vertex((2, 0, 5))
    cb = s.edge(vb, vb, s.circle((0, 0, 0), (0, 0, 1), (1, 0, 0), 2))
    cm1 = s.edge(vm1, vm1, s.circle((0, 0, 2.5), (0, 0, 1), (1, 0, 0), 2))
    cm2 = s.edge(vm2, vm2, s.circle((0, 0, 2.5), (0, 0, -1), (1, 0, 0), 2))
    ct = s.edge(vt, vt, s.circle((0, 0, 5), (0, 0, 1), (1, 0, 0), 2))
    seamLow = s.edge(vb, vm1, s.line((2, 0, 0), (2, 0, 2.5)))
    seamHigh = s.edge(vm2, vt, s.line((2, 0, 2.5), (2, 0, 5)))
    turned = (math.cos(math.radians(10)), math.sin(math.radians(10)), 0)
    faces = [
        s.face([[(cb, False)]], s.plane((0, 0, 0), (0, 0, -1), (1, 0, 0))),
        s.face([[(cb, True), (seamLow, True), (cm1, False), (seamLow, False)]], s.cylinder((0, 0, 0), (0, 0, 1), (1, 0, 0), 2)),
        s.face([[(cm1, True)], [(cm2, True)]], s.plane((0, 0, 2.5), (0, 0, 1), (1, 0, 0))),
        s.face([[(cm2, False), (seamHigh, True), (ct, False), (seamHigh, False)]], s.cylinder((0, 0, 0), (0, 0, 1), turned, 2)),
        s.face([[(ct, True)]], s.plane((0, 0, 5), (0, 0, 1), (1, 0, 0))),
    ]
    s.write(folder, faces, 'two circles along the same line, either side of a ring of no width')


def crossedLoops(folder):
    """A prism 1 high on a square 4 wide whose corners are cut the wrong way:
    each side runs on 0.2 past the next, and back across the corner, so that
    the outline crosses itself at each corner, going round a small triangle
    there the other way."""
    s = Step('crossed_loops')
    L, c, h = 2.0, 0.2, 1.0
    outline = [(L + c, L), (-(L + c), L), (-L, L + c), (-L, -(L + c)), (-(L + c), -L), (L + c, -L), (L, -(L + c)), (L, L + c)]
    n = len(outline)
    bottom = [s.vertex((x, y, 0)) for x, y in outline]
    top = [s.vertex((x, y, h)) for x, y in outline]
    bot = [s.edge(bottom[i], bottom[(i + 1) % n], s.line(outline[i] + (0,), outline[(i + 1) % n] + (0,))) for i in range(n)]
    tp = [s.edge(top[i], top[(i + 1) % n], s.line(outline[i] + (h,), outline[(i + 1) % n] + (h,))) for i in range(n)]
    up = [s.edge(bottom[i], top[i], s.line(outline[i] + (0,), outline[i] + (h,))) for i in range(n)]
    faces = [
        s.face([[(e, True) for e in tp]], s.plane((0, 0, h), (0, 0, 1), (1, 0, 0))),
        s.face([[(e, False) for e in reversed(bot)]], s.plane((0, 0, 0), (0, 0, -1), (1, 0, 0))),
    ]
    for i in range(n):
        (x0, y0), (x1, y1) = outline[i], outline[(i + 1) % n]
        normal = (y1 - y0, -(x1 - x0), 0)
        along = (x1 - x0, y1 - y0, 0)
        faces.append(s.face([[(bot[i], True), (up[(i + 1) % n], True), (tp[i], False), (up[i], False)]],
                            s.plane((x0, y0, 0), normal, along)))
    s.write(folder, faces, 'an outline crossing itself at each corner')


def sliver(folder):
    """A quarter of a disc 1 in radius, 1 high, whose curved side's top edge is
    a cubic Bezier curve along the quarter circle (at most 0.00027 outside
    it), and whose top is cut from that side by a sliver of plane between the
    two: the way a file has two curves for one line, and a face between."""
    s = Step('sliver')
    k = 4.0 / 3.0 * math.tan(math.pi / 8.0)
    o0, a0, b0 = s.vertex((0, 0, 0)), s.vertex((1, 0, 0)), s.vertex((0, 1, 0))
    o1, a1, b1 = s.vertex((0, 0, 1)), s.vertex((1, 0, 1)), s.vertex((0, 1, 1))
    bOA = s.edge(o0, a0, s.line((0, 0, 0), (1, 0, 0)))
    bArc = s.edge(a0, b0, s.circle((0, 0, 0), (0, 0, 1), (1, 0, 0), 1))
    bBO = s.edge(b0, o0, s.line((0, 1, 0), (0, 0, 0)))
    tOA = s.edge(o1, a1, s.line((0, 0, 1), (1, 0, 1)))
    tArc = s.edge(a1, b1, s.circle((0, 0, 1), (0, 0, 1), (1, 0, 0), 1))
    tBO = s.edge(b1, o1, s.line((0, 1, 1), (0, 0, 1)))
    tSpline = s.edge(a1, b1, s.spline(3, [(1, 0, 1), (1, k, 1), (k, 1, 1), (0, 1, 1)], [4, 4], [0.0, 1.0]))
    vO = s.edge(o0, o1, s.line((0, 0, 0), (0, 0, 1)))
    vA = s.edge(a0, a1, s.line((1, 0, 0), (1, 0, 1)))
    vB = s.edge(b0, b1, s.line((0, 1, 0), (0, 1, 1)))
    faces = [
        s.face([[(bBO, False), (bArc, False), (bOA, False)]], s.plane((0, 0, 0), (0, 0, -1), (1, 0, 0))),
        s.face([[(tOA, True), (tArc, True), (tBO, True)]], s.plane((0, 0, 1), (0, 0, 1), (1, 0, 0))),
        s.face([[(tSpline, True), (tArc, False)]], s.plane((0, 0, 1), (0, 0, 1), (1, 0, 0))),
        s.face([[(bOA, True), (vA, True), (tOA, False), (vO, False)]], s.plane((0, 0, 0), (0, -1, 0), (1, 0, 0))),
        s.face([[(bBO, True), (vO, True), (tBO, False), (vB, False)]], s.plane((0, 0, 0), (-1, 0, 0), (0, -1, 0))),
        s.face([[(bArc, True), (vB, True), (tSpline, False), (vA, False)]], s.cylinder((0, 0, 0), (0, 0, 1), (1, 0, 0), 1)),
    ]
    s.write(folder, faces, 'a sliver of plane between two curves for one line')


def deBoor(degree, points, knots, u):
    """The point at `u` of the B-spline with these control points and (full)
    knot vector."""
    n = len(points) - 1
    k = degree
    while k < n and not (knots[k] <= u < knots[k + 1]):
        k += 1
    d = [list(points[j + k - degree]) for j in range(degree + 1)]
    for r in range(1, degree + 1):
        for j in range(degree, r - 1, -1):
            i = j + k - degree
            alpha = (u - knots[i]) / (knots[i + 1 + degree - r] - knots[i])
            d[j] = [(1 - alpha) * a + alpha * b for a, b in zip(d[j - 1], d[j])]
    return tuple(d[degree])


def straightSpline(folder, short=4e-9, name='straight_spline', degree=5):
    """A box 1 wide and 1 high whose edge where its top meets its front runs
    along a straight B-spline, from a point `short` (in its parameter) before
    a knot of it to its end: the spline's points between there and the knot
    all but one."""
    s = Step(name)
    count = degree + 4
    control = [(2.0 * i / (count - 1), 0.0, 1.0) for i in range(count)]
    inner = count - degree - 1
    knots = [0.0] + [(i + 1) / (inner + 1) for i in range(inner)] + [1.0]
    mults = [degree + 1] + [1] * inner + [degree + 1]
    full = [0.0] * (degree + 1) + knots[1:-1] + [1.0] * (degree + 1)
    start = deBoor(degree, control, full, knots[1] - short)
    xs, xe = start[0], control[-1][0]
    corner = {}
    for ix, x in enumerate((xs, xe)):
        for iy in (0, 1):
            for iz in (0, 1):
                corner[(ix, iy, iz)] = s.vertex((x, iy, iz))
    position = lambda c: ((xs, xe)[c[0]], c[1], c[2])
    edges = {}
    spline = ((0, 0, 1), (1, 0, 1))
    def use(a, b):
        key = (min(a, b), max(a, b))
        if key not in edges:
            if key == spline:
                curve = s.spline(degree, control, mults, knots)
            else:
                curve = s.line(position(key[0]), position(key[1]))
            edges[key] = s.edge(corner[key[0]], corner[key[1]], curve)
        return (edges[key], key == (a, b))
    sides = [
        ([(0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1)], (0, 0, 1), (1, 0, 0)),
        ([(0, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 0)], (0, 0, -1), (1, 0, 0)),
        ([(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)], (0, -1, 0), (1, 0, 0)),
        ([(0, 1, 0), (0, 1, 1), (1, 1, 1), (1, 1, 0)], (0, 1, 0), (1, 0, 0)),
        ([(0, 0, 0), (0, 0, 1), (0, 1, 1), (0, 1, 0)], (-1, 0, 0), (0, 1, 0)),
        ([(1, 0, 0), (1, 1, 0), (1, 1, 1), (1, 0, 1)], (1, 0, 0), (0, 1, 0)),
    ]
    faces = []
    for ring, normal, x in sides:
        loop = [use(ring[i], ring[(i + 1) % 4]) for i in range(4)]
        faces.append(s.face([loop], s.plane(position(ring[0]), normal, x)))
    s.write(folder, faces, 'a box one of whose edges is a straight spline starting a hair before a knot')


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else str(Path(__file__).resolve().parent.parent / 'Tests' / 'Data' / 'Step' / 'Models')
    for make in (turnedEdge, twinEdges, crossedLoops, sliver, straightSpline):
        make(out)
