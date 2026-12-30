# Melted solder: an investigation

This library's own investigation. Nothing here comes from KiCad's source.
KiCad's 3D export has no such feature to compare with. Can the board export
show solder as it is after reflow, rather than as flat slabs of printed
paste? Each deposit would take the shape that molten solder takes: the
surface of least energy that holds its volume, wetting and sticking to metal
and stopping where metal ends.

**Short answer: yes.** A small solver written from the physics finds these
shapes accurately and fast enough. The prototype
(`src/Detail/SolderReflow.{hpp,cpp}`) checks out against the closed-form
solutions:

- On a round pad it reproduces the spherical cap to second order in the mesh
  size.
- Round a pin it matches an independent axisymmetric Young–Laplace solution to
  0.02% in fillet height and 0.01% in pressure.
- It holds volume to 1 part in 10¹².
- It gives the contact angle asked for on a component's metal, converging at
  first order (30.3° for 30° at the finest mesh).

**Status (2026-12-09):** built into the glTF export, on by default; STEP
keeps the printed paste. §10 says what was built and how, and what it leaves
out. **(2026-12-10):** through-hole joints, behind `--solder-through-hole`,
are in §11; vias in pads, filled, or open and drawing solder down their
barrels, in §10.2.

The hard part of making it a feature is not the solver. It is two other
things:

- **Finding each joint's wettable metal in the footprints' 3D models.**
- **Deciding what STEP should hold.** No exact surface exists to keep, so the
  user's rule of "exact curves, tessellate only where the format cannot hold
  them" needs a decision here (§5).

## 1. Recommendation

1. **glTF: melt the solder.** Solve each joint with a constrained
   surface-energy relaxation on a triangle mesh (§3.2), refined until no edge's
   sagitta exceeds `maxError`. Write the mesh as it is; glTF holds nothing but
   triangles.
2. **STEP: keep the paste prisms for now, and decide later** between a faceted
   B-rep and a B-spline fit (§5). Two cases have exact surfaces that STEP can
   hold, and could be melted in STEP at once:
   - a bare round pad gives a spherical cap;
   - a round pin gives a surface of revolution.
3. **Build it in stages:**
   - lone pads and unpopulated footprints (no model needed);
   - chip terminations and through-hole pins (upright walls, as prototyped);
   - gull-wing and J leads (general contact surfaces);
   - QFN/DFN/BGA.
4. **Cache by geometry.** A joint's shape depends only on its local geometry
   and volume, and boards repeat footprints. A board of 2000 joints typically
   has tens of distinct ones, so solve each distinct joint once.

Effort to integrate into the glTF export (§8): about 5 to 8 weeks for lone
pads, chips, pins and gull-wings with tests, and 2 to 3 more for QFN/BGA and
bridging.

## 2. The physics, simplified

### 2.1 The energy

Molten solder at rest minimises, at fixed volume V,

    E = γ·A_free + Σ_s (γ_sl − γ_sv)·A_s + ρg·∫ z dV
      = γ·[A_free − Σ_s cos θ_s·A_s + (1/ℓ²)·∫ z dV]

where:

- A_free is the free (solder–flux) surface's area.
- A_s is the area wetted on each solid s.
- θ_s is the Young contact angle there (γ_sv − γ_sl = γ cos θ_s).
- ℓ = √(γ/ρg) is the capillary length.

At rest, the Lagrange multiplier for the volume is the Laplace pressure over
γ: twice the mean curvature, 2H, the same everywhere on the free surface (less
ρgz/γ with gravity). Where the contact line is free on a solid, it meets that
solid at θ_s. Where it reaches the solid's edge, it is held there (§2.4).

**Equilibrium, not dynamics.** Solder stays above liquidus for about 45 to 90
s. The shape settles much faster than that:

- viscous time μL/γ ≈ 2·10⁻³·10⁻³/0.45 ≈ 4 µs;
- inertial time √(ρL³/γ) ≈ 4 ms (L = 1 mm).

So the shape is the static minimum. Flow, freezing and cooling shrinkage
(a few percent by volume, less than the paste-volume uncertainty) are not
modelled.

### 2.2 Numbers

SAC305 under flux at about 250 °C: γ ≈ 0.40 to 0.55 N/m (lower against flux
than against nitrogen), ρ ≈ 7.0 g/cm³ liquid. So ℓ = 2.4 to 2.8 mm; the
prototype uses 2.56 mm (γ = 0.45 N/m).

**Bond number.** Bo = (a/ℓ)², where a is half the pad's width. The ratio of
hydrostatic to Laplace pressure across a shallow dome is about Bo/4. At fixed
volume, gravity reshapes the dome (flatter top, steeper rim) more than it
lowers it. The prototype measured the change in a round pad's dome height
(0.12 mm stencil, half metal):

| pad (diameter) | Bo     | Bo/4  | height, sitting | height, hanging |
|----------------|--------|-------|-----------------|-----------------|
| 0.5 mm         | 0.0095 | 0.24% | −0.03%          | +0.03%          |
| 1.0 mm         | 0.038  | 0.95% | −0.08%          | +0.10%          |
| 2.0 mm         | 0.15   | 3.8%  | −0.33%          | +0.32%          |
| 3.5 mm (SOT-223 tab) | 0.47 | 12% | −0.96%        | +0.97%          |
| 5.0 mm         | 0.95   | 24%   | −1.9%           | +2.1%           |
| 10 mm (D2PAK tab) | 3.8 | 95%   | −6.9%           | +9.0%           |

Gravity is negligible for ordinary pads: under 1 µm on a 0.12 mm dome below
about 2 mm across. It is visible only on large tabs, which are usually
window-paned anyway. It costs nothing in the solver (one term), so keep it.

Its direction is a setting. Joints on the underside of a double-sided board are
last melted upside down while the top side reflows, so they hang (`hanging`).

**Volume.**

    V = A_aperture × t_stencil × f_metal × η_transfer

- **f_metal**: SAC305 paste is about 88.5% metal by mass. With metal at 7.4
  g/cm³ and flux at about 1.0 g/cm³, that is 0.51 by volume.
- **t_stencil**: the board file does not record it. The export already uses the
  stylesheet's solder thickness (`materials.solder`, 0.12 mm by default) as the
  paste's thickness, and should use the same here.
- **A_aperture**: the paste layer's opening, grown by the stylesheet's
  `paste_margin` (`3d.paste_margin`, none by default). The layer's openings
  already follow the board's, footprints' and pads' paste margins, where a
  board says how its stencil prints. A stylesheet's margin reaches past them
  in the 3D model only (the board's plots draw the layer as it is), for every
  pad alike: an overprint gives a joint more solder, as assemblers print for
  castellated modules and the like, and pulls back onto the pad when melted
  (below). One margin for every pad gives a small pad far more for its size
  than a large one: 0.07 mm (its corners rounded) adds 57% to a 0.4 by 0.8 mm
  pad's paste, 10% to a 1.9 by 5.1 mm one's. KiCad drops a margin of 0 set on a footprint or pad (0 meaning
  none of its own), so a board could not take a stylesheet's back to 0 where
  it wants.
- **η_transfer**: printing transfers 70 to 95% of an aperture's volume,
  depending on its area ratio. Make it a setting, default 1, so as not to
  invent a loss.

Examples at 0.12 mm and f = 0.5:

- An 0603's pad (0.75 × 0.95 mm) gets 0.043 mm³.
- A 1 mm round pad gets 0.047 mm³, a cap 0.118 mm high meeting the pad at
  26.5°.

Volume goes to the wettable region it lands on, not to the paste piece:

- Window-paned apertures on one pad merge into one deposit.
- Paste printed over the mask, from a positive paste margin, pulls back onto
  the pad, because it does not wet mask.
- Paste on no wettable metal at all would ball up (a known defect); warn about
  it.
- Paste spanning two pads' metal is a bridge candidate (§2.5).

### 2.3 Contact angles

These are typical reported ranges for SAC305 with flux. They are inputs, to be
set (or defaulted) per finish and component plating, not facts this library can
know:

| surface | θ (typical) |
|---------|-------------|
| Cu with OSP | 30–45° |
| ENIG (gold over nickel) | 20–35° |
| Immersion Ag | 25–40° |
| Immersion Sn, HASL (already solder) | 10–30° |
| Sn-plated terminations and leads | 15–35° |
| Solder mask, laminate, ceramic, moulding compound | non-wetting (> 90°, often 120–150°) |

The prototype uses 30° on component metal.

Two rules follow from reactive wetting (the solder forms an intermetallic with
the metal as it wets):

- **The receding contact angle is near zero.** Once wetted, metal stays wetted,
  so a deposit covers the whole exposed metal it touches, whatever its Young
  angle there.
- **The pad's own θ matters little.** It matters only for where a contact line
  is free; on a pad it never is, because the deposit covers the pad to its
  edge.

### 2.4 Pinning: the Gibbs inequality

At an edge where a wettable face ends at a solid wedge of angle α (90° for a
square copper edge), the contact line stays on the edge while the angle θ
(measured from the wetted face) satisfies

    θ_Y(wetted face) ≤ θ ≤ θ_Y(next face) + (180° − α)

- **The lower bound does not bind.** The receding angle is near zero (§2.3).
- **The upper bound is never reached.** It is above 180° wherever the next face
  is mask or laminate (θ_Y > 90°, α = 90°).

So **solder stops at the edge of the wettable metal**:

- for a copper-defined (NSMD) pad, the copper's foot, after wetting its 35 µm
  side (a refinement the prototype leaves out);
- for a mask-defined (SMD) pad, the mask opening.

**It bulges but does not spill.** On the 0603 pad the dome meets the edge at
21° to 38°. A dome overhangs its pad only past a hemisphere's volume: for a 1
mm round pad that is 0.26 mm³, 5.6 times what a 0.12 mm stencil prints.
Ordinary deposits therefore never reach their neighbours by surface tension
alone. Bridges come from paste printed across the gap.

### 2.5 The cases

- **Bare SMD pad, no part** (unpopulated, test points, fiducials with
  paste). A dome pinned to the outline:
  - round pad: exactly a spherical cap;
  - others: numerical, steepest across the middle of the narrow side and
    flattest into the corners (21° to 38° on an 0603 roundrect).
- **Chip terminations** (resistors, capacitors, inductors). The termination
  stands about 0.05 mm off the copper (the STEP export's model stand-off,
  docs/STEP Export.md).
  - Under the termination: a film of solder.
  - Beyond it: a concave meniscus between the pad's toe and the termination's
    end face, wrapping round onto the side faces where the pad is wider. Its
    contact line is free on the termination, at θ.
  - On the 0603 prototype the fillet climbs to 0.30 mm, 55% of the
    termination's height, at 2H = −0.85 /mm. That is well over the 25% of
    height commonly asked of a chip's end fillet.
  - At the pad's toe corners the fillet thins to nothing, and the pad stops it
    (an obstacle, §4).
- **Gull-wing and J leads.**
  - Toe, heel and side fillets on a thin bent strip.
  - The contact lines run over planes and the bend's cylinders, and round the
    lead's cut end.
  - This needs contact on general surfaces, not just upright walls (§3.2).
- **QFN/DFN.**
  - Mostly a film under the bottom terminations.
  - Toe fillets only where the package has wettable flanks, a small meniscus
    up the flank's plated notch.
  - The exposed pad is window-paned paste merging into one thin deposit.
  - Mostly hidden; a gap film plus a small toe meniscus is a fair cheap model.
- **BGA.** Each ball's own solder plus the paste, between two pinned circles:
  an axisymmetric barrel, by the same ordinary differential equation (ODE) as
  a pin's fillet. Needs the ball's volume from the model.
- **Through-hole pins.**
  - The barrel fills (its volume counted apart).
  - Above the ring, a concave conical fillet climbs the pin at θ and is
    pinned to the ring's edge.
  - A round pin is axisymmetric and solved exactly by the Young–Laplace ODE
    (§3.1). A square pin needs the mesh solver, with walls of a square profile.
- **Bridges and merging.**
  - Deposits whose paste or free surfaces meet change topology.
  - Whether a bridge is stable depends on volume and gap; solving it needs a
    mesh started joined.
  - Recommend: detect (paste spanning two wettable regions of different
    nets, or free surfaces closer than a tolerance), warn as `drc` and `erc`
    do, and keep the paste prisms for those joints.

## 3. Methods and their cost

### 3.1 Closed forms and ODEs

- **Round bare pad: spherical cap.** h from V = πh(3a² + h²)/6, θ = 2 atan(h/a),
  2H = 4h/(a² + h²). Exact and free.
- **Axisymmetric fillet (round pin in a round ring), and BGA barrels.**
  Integrate the meridian r(s), z(s), φ(s):

      dr/ds = cos φ
      dz/ds = sin φ
      dφ/ds = −2H − sin φ / r

  Start from the pin at φ = θ − 90°, and shoot on 2H until the meridian ends
  on the ring holding V. This is `axisymmetricFillet()` in the prototype:
  4000 RK4 steps per shot, about 100 shots, a few milliseconds. Exact to the
  integration's tolerance. With gravity, use 2H − z/ℓ².
- **Limits.** Only these symmetric cases; nothing for rectangles, corners or
  leads.

### 3.2 Constrained surface-energy relaxation on a mesh (recommended)

This is the classical method for solder-joint shapes. The prototype's version
was written here from the energy above:

- **The mesh.** A triangle mesh of the free surface.
- **The holds:**
  - vertices on a pad's edge: fixed;
  - vertices on a component's metal: held to it (in the prototype, up and down
    upright walls);
  - free vertices: above the pad's plane.
- **The energy:**
  - area;
  - minus cos θ times the wetted area, the area under the contact line on the
    unrolled wall;
  - the gravity term, as a surface integral.
- **The volume.** Found by the divergence theorem over the free surface, closed
  by vertical curtains from the contact line down to the pad (exact for the
  polygonal mesh); the gap's volume is constant.
- **Each step:**
  - Project the energy and volume gradients onto each vertex's hold. A free
    vertex moves only along the surface's normal where it stood when the
    relaxation began: sliding within the surface hardly changes the energy, so
    a mesh left free to slide creeps on without settling.
  - Take the force as the energy's gradient less λ times the volume's, with λ
    from their projection.
  - Set aside the vertices that force presses against a limit (the pad's
    plane, a wall's top or bottom) and find λ again without them. Left in,
    their blocked force makes every step look better than it is, and the line
    search shrinks its steps to almost nothing.
  - Where a triangle has collapsed (a vertex pressed onto a point of the pad's
    edge), count the area that raising the vertex would make: the energy turns
    sharply there.
  - Step along a limited-memory BFGS direction (the last 6 steps remembered),
    backtracking, restoring the volume along its gradient after each trial.
  - Average vertices along the surface between relaxations.
- **Stopping.** Each relaxation stops at the first of:
  - the residual force falling below its target;
  - *(convention)* the energy falling by under 10⁻⁶ of itself over the last 50
    steps, as where a wall's corner leaves forces that steps hardly take away.
    Against 10⁻⁹, this moves the climb at a castellation or round a pin by less
    than 0.4 µm, and takes as little as half the time;
  - the step limit.
- **Refinement.** Split each triangle in four, with midpoints inheriting their
  edge's hold, until no edge's sagitta (its length × the turn of the normals
  along it / 8) exceeds `maxError`.

| | |
|---|---|
| Robustness | Good once the mesh topology is right and the contact line is a height over its wall. Volume is exact. Singular corners (a pinned 90° pad corner, a wall corner) converge slowly but stay bounded. Changes of topology (bridging) are not found, only kept. |
| Geometry needed | The pad's wettable outline; each component's wettable faces near the pad as surfaces vertices can be projected onto; the stand-off; the paste volume. |
| Run time (this prototype, one core of an M5 Max) | At 5 µm: 7 ms (0603 lone pad), 36 ms (0603 end), 120 ms (pin). At 2 µm: 41 ms, 0.5 s, 0.12 s. At 1 µm: 0.3 s, 5.9 s (65 536 triangles: uniform refinement chasing the corners), 0.36 s. |
| Production speed-ups | Refine adaptively, only where the sagitta exceeds the tolerance (the chip at 1 µm needs fine triangles only at its corners). Take Newton steps with the sparse Hessian (a few dozen steps per level instead of thousands). Cache identical joints. Solve joints in parallel on the existing thread pool. Expected 1 µm budget: well under 0.1 s per distinct joint, so a few seconds a board. |

### 3.3 Level sets and phase fields

The solder is a signed-distance field (or a diffuse order parameter) on a
voxel grid, evolved by mean-curvature flow with a volume constraint; contact
angles become boundary conditions on the solid's own distance field.

- **Strengths.** Topology changes come free: bridging, merging and splitting.
- **Weaknesses:**
  - Contact angles on arbitrary solids are awkward and inaccurate within a
    cell or two of the wall.
  - Volume drifts unless corrected.
  - Accuracy is a fraction of a cell, so 1 µm on a 1 mm joint needs about
    1000³ cells, or adaptive octrees.
  - The result still has to be meshed (marching cubes) and smoothed.
- **Run time.** Seconds to minutes per joint at useful accuracy.
- **Geometry needed.** The same, voxelised.

Worth it only for a bridging study, not for an export.

### 3.4 External code

None is needed: the solver is about 1000 lines. Considered and not used:

| | Licence | Verdict |
|---|---|---|
| Eigen (sparse matrices for Newton steps) | MPL-2.0 | Would fit (file-level copyleft, links into anything), but a small CG solver does the job. |
| libigl (mesh utilities) | MPL-2.0 | Same, and not needed. |
| OpenVDB (level sets) | MPL-2.0 or Apache-2.0, by release | Only for §3.3, which is not recommended. |
| CGAL (meshing, booleans) | GPL/LGPL by package | Its GPL parts would not fit a library others link; not needed. |
| Surface Evolver (K. Brakke) | Distributed freely, terms not verified here | A program, not a library: the classic tool for this problem, used in solder-joint papers since the 1990s. Nothing was taken from it. |

These were judged for a library meant to be linked freely. qicad is now under
the GPL, version 3 or later, which CGAL's GPL parts would fit. Nothing comes from KiCad's source.

## 4. The prototype

**Files:**

- `src/Detail/SolderReflow.{hpp,cpp}`:
  - `dome()` solves a lone pad.
  - `fillet()` joins a pad's edge to a component's upright wall. A polyline
    profile gives a chip's terminations; a circle gives a round pin.
  - `axisymmetricFillet()` is the Young–Laplace shooting check.
  - `capHeight()` gives the spherical cap.
- `Tests/TestSolderReflow.cpp`: unit tests in `qicad_tests`.
- `Tests/SolderReflowDemo.cpp` builds `qicad_solder_reflow [out.glb]`. It
  solves a lone 0603 pad, a round test point, both ends of an 0603 chip
  resistor and a pin. It prints the checks and writes a glTF scene with the
  board, pads and parts.
- `Tools/RenderSolderReflow.py` renders that scene in Blender with back-face
  culling on:

      Blender -b --python Tools/RenderSolderReflow.py -- scene.glb outDir

  No faces show through, so every triangle faces out.

**Results** (maxError 1 µm unless said; volumes hold to ≤ 10⁻¹² relative in
every case):

| case | check | mesh | reference |
|------|-------|------|-----------|
| Round pad, 1 mm, 0.047 mm³, levels 1→5 | height | 0.1378 → 0.1233 → 0.1194 → 0.1183 → 0.11797 mm | cap 0.11782 mm |
| | 2H | 1.957 → 1.826 → 1.796 → 1.788 → 1.7866 /mm | 1.7859 /mm |
| | rim angle | 26.1 → 26.4° | 26.52° |
| Round pin 0.6 mm in a 1.7 mm ring, 0.12 mm³, θ = 30°, levels 1→5 | climb up the pin | 0.2490 → 0.2554 → 0.2572 → 0.2576 → 0.25771 mm | ODE 0.25775 mm |
| | 2H | −0.5691 → −0.56038 /mm | −0.56035 /mm |
| | angle on the pin | 39.1 → 34.4 → 32.2 → 31.1 → 30.5° | 30° |
| | angle at the ring | 7.3 → 5.8° | 5.58° |
| 0603 end, 0.0308 mm³ above the 0.012 mm³ gap film, levels 2→4 | climb at the end face's middle | 0.2979 → 0.2994 → 0.2996 mm | (no closed form) |
| | angle on the termination | 32.7 → 31.1 → 30.5° | 30° |
| | 2H | −0.85 /mm (concave) | |
| Rectangular pad, 0.8 × 0.5 mm | rim angle | varies by more than 5° either side of the mean | (steeper mid-side, flatter into corners) |
| Gravity (§2.2) | heights | lower sitting, higher hanging | |

Shapes converge at second order in the mesh size (errors fall about 4× per
level). Angles measured off the mesh converge at first order: a triangle's
normal stands for a point a third of an edge in, and the edge extrapolation
helps only partly.

**Simplifications to lift for a feature:**

- **Walls are upright**, standing straight up from the pad's plane, with the
  contact line a height along them. True of chip end and side faces, QFN
  flanks and pins; not of gull-wing feet or J-lead bends.
- **The pad's inner edge is aligned with the termination's inner edge**, so the
  solder ends in a plane there, pinned along both. Real pads reach a little
  under the body.
- **The mesh is a structured strip or fan**, its topology fixed from the start.
  Bridging is out of reach.
- **Nothing stops the free surface passing through a component's non-wetting
  body.** No case here comes near one.
- **Where the solder thins to nothing on the pad**, at a fillet's toe corners,
  it lies on the pad's top. The two faces are coplanar and viewers z-fight
  there. That is the shape, not something to cut away.

## 5. Representation

**glTF** holds the meshes directly. Add a mesh solid to `step::Part` (or
alongside it) that `gltf::write()` appends as it is. Normals come from the
mesh, or better from the solver's vertex normals.

**STEP** is the conflict. The rule is "keep curves exact; tessellate only where
the format cannot hold them". A melted joint has no exact surface: it exists
only as a numerical approximation to a tolerance, so whatever STEP holds
approximates it. The options:

| option | what STEP gets | for | against |
|--------|----------------|-----|---------|
| **A. Prisms in STEP, melted glTF** | Today's exact paste prisms | No change; STEP stays all exact surfaces; mechanical users (clearances, mass) see the paste volume as before | The two exports disagree on the solder's shape |
| **B. Faceted B-rep** | A closed shell of planar triangles, as the glTF mesh, to `maxError` (or a coarser STEP tolerance) | Same shape in both; simple to write; exact to the tolerance it was solved to | Many faces (tens of thousands a board even after caching, since STEP must copy each instance unless joints become components); looks faceted in CAD; some viewers slow |
| **C. B-spline surface fit** | Each free surface as one or a few bicubic B-spline faces fitted to the mesh within a tolerance, trimmed by the pad's edge and the contact line | Smooth in CAD, compact (hundreds of control points a joint), still to a stated tolerance | Fitting with exact trimming (boundaries on the pad and lead) is real work; the fit's error adds to the solver's; joints with corners need several patches |
| **D. Exact where it exists** | Spherical caps (SPHERICAL_SURFACE) on bare round pads; pin fillets as a SURFACE_OF_REVOLUTION of a B-spline meridian (fitted to the ODE solution); else as A, B or C | Keeps the rule wherever it can | Only some joints |

**Decision needed.** My suggestion: A now, D as a cheap addition, and C or B
only if users ask for melted solder in STEP. A STEP joint as a component (one
product per distinct joint, placed per instance) would make B or C affordable
in file size.

## 6. Contact with components

What the solver needs from each footprint's 3D model:

- **Which faces are metal.**
  - STEP models name no materials. The glTF export's colour estimation
    (`Detail/ModelMaterials.hpp`, `--estimate-materials`) maps KiCad's
    library's script-made colours to tin, gold, copper, brass, nickel and
    steel; any other colour is plastic.
  - Treat tin, gold and copper faces as wettable (nickel and steel only
    weakly).
  - Third-party models with a single colour, or none, give no wettable faces
    (see below).
- **Where they are.** The placement the export already computes (rotation,
  offset, scale, back-side mirroring) gives each face in board coordinates.
- **Which faces belong to which pad.** Metal faces of that footprint's model
  within the pad's outline grown by the fillet's reach (about the termination
  height), below a height cap. One lead touching two pads' paste is a bridge
  candidate.
- **Their surfaces.**
  - Planes and cylinders cover chips, QFNs, pins and most gull-wing leads.
  - The parsed STEP geometry (`StepGeometry`, `StepEvaluation`) can give an
    exact closest point. Alternatively, project onto the faces' own mesh from
    `StepMeshing`: simpler, and accurate to `maxError`.
  - The solver needs contact on such general surfaces (beyond the prototype's
    upright walls), with the contact line free over faces and edges.
- **The stand-off.** Models stand 0.05 mm off the copper (docs/STEP Export.md),
  so the gap under a termination is 0.05 mm less the finish's thickness.
  - The gap film's volume comes out of the paste first. If that leaves
    nothing, the joint is starved: a film and no fillet, with a warning.
  - A finish thicker than 0.05 mm (thick HASL) would put metal into metal:
    warn and treat the gap as zero.
- **Missing or unusable model** (no file, failed to load, no metal faces
  found). Treat the pads as lone pads: domes of their paste. That is what an
  unpopulated pad looks like, it needs nothing from the model, and the export
  should warn once per footprint, as for missing models.
- **The component does not move.** In reality chips self-align (and tombstone)
  on molten solder; the export keeps the placed position.

## 7. Open decisions for the user

1. **STEP** (§5): prisms (A), faceted (B), fitted B-splines (C), with exact
   caps and fillets (D) where they exist.
2. **Default and switch.** On by default in glTF, or opt-in, for example
   `--reflow` / `GltfOptions::reflow`, with `--no-solder` as today? Reflowed
   solder replaces the paste parts rather than adding to them.
3. **Parameters and where they live.** For example stylesheet `materials.solder`
   gains:
   - surface tension, liquid density;
   - metal fraction (0.5);
   - transfer efficiency (1.0);
   - contact angle per finish and for component metal (30°).
4. **Stand-off.** Is the 0.05 mm model stand-off the solder gap (less finish)?
   What happens when the finish is thicker?
5. **Missing models.** Domes (recommended), or keep the prisms?
6. **Underside joints.** Hang them (as melted last, upside down), or always
   sit?
7. **Bridges.** Warn and keep the paste prisms (recommended), or attempt the
   merged shape?
8. **Tolerance.** Solve solder to the glTF `maxError` (1 µm default: slower,
   §3.2), or to its own coarser default (5 µm looks identical at normal zoom)?
9. **Pictures.** The demo's renders are not in the repository (no images live
   in `docs/`). Add some?

## 8. Effort

Rough, for one developer:

| piece | days |
|-------|------|
| Joints from the board: paste pieces to wettable regions (the finish's exposed copper), volumes, nets, bridge detection, warnings | 3–4 |
| glTF integration (mesh parts), options, stylesheet parameters | 2–3 |
| Lone pads in production form: general outlines (holes, non-star-shaped custom pads via `ConstrainedTriangulation`), adaptive refinement | 3–4 |
| General solver: contact on arbitrary surfaces (projection onto model faces), obstacle handling against bodies, Newton steps, robustness on bad input | 10–15 |
| Wettable faces from models: selection per pad, stand-off, fallbacks | 5–8 |
| Caching and threading | 2 |
| STEP option D (caps, revolved fillets) | 2–3 |
| STEP option C (B-spline fits) | +8–12, only if chosen |
| Fixtures (boards in `Tests/Data/`), tests, docs | 5 |
| QFN, BGA, bridges | +10–15 |

That makes about 5 to 8 weeks for the core, and 2 to 3 more for QFN, BGA and
bridges.

## 9. Risks

- **Models.**
  - The biggest risk is finding wettable metal in arbitrary STEP models.
    Colours are a heuristic: it works for KiCad's own library and is unknown
    for vendors' models.
  - Leads that sink into pads, open shells and odd units all reach the
    solver as bad constraint surfaces.
  - Mitigation: validate, fall back to domes and warn.
- **Contact lines on general surfaces.** Wrapping round a lead's cut end or a
  gull-wing's bend is where mesh solvers tangle. The prototype needed two
  rules here:
  - a contact line as a height along its wall;
  - a vertex fixed on each wall corner.

  A general version needs a remeshing step (edge flips, splits) and more
  testing than anything else.
- **Speed at the default 1 µm.** Uniform refinement is too slow at singular
  corners (6 s for an 0603 end). Adaptive refinement and caching are not
  optional.
- **Physics as an input.** Contact angles, paste transfer, voids and
  self-alignment are uncertain or ignored. Shapes will be plausible, not
  predictive; the documentation should say so.
- **Viewers.** Solder that thins onto a pad is coplanar with it (§4) and will
  z-fight in some viewers. The faces are kept, per the rules.
- **STEP file size** if B is chosen without making joints components.

## 10. What was built

### 10.1 Decisions

The user's answers to §7:

1. **STEP** keeps today's paste prisms (A). `--melt-solder` for STEP may
   come later.
2. **glTF** melts the paste by default: `GltfOptions::meltSolder`, and
   `--no-melt-solder` for `exportGltf` to leave it as printed.
3. **Parameters** live in the stylesheet, `3d.reflow` (`SolderReflow`):
   `metal_fraction` (0.51), `transfer` (1.0), `surface_tension` (0.45 N/m),
   `liquid_density` (7.0 g/cm³) and `contact_angle` (30°). The stencil's
   thickness is still `3d.solder`'s.
4. **The gap** beneath a termination is the 0.05 mm model stand-off less
   the finish (and the extra pad thickness, where on). Nothing computes it:
   it is where the model's metal is found to start.
5. **Missing models** give domes.
6. **Underside joints** melt as the top side's do: each is solved in its own
   frame with its pad below it and gravity pulling it onto the pad. This
   reads "melt them just like the others" as "sitting, not hanging" (§2.2).
   It makes no visible difference below about 2 mm pads.
7. **Bridges** are warned of and keep their prisms. A `--dont-bridge` that
   has different nets' solder repel is a possible later addition.
8. **Tolerance:** the solder has its own, `GltfOptions::solderMaxError`
   (0.005 mm), `--solder-max-error`.

### 10.2 How it works

1. **Deposits** (`Builder::addDeposits`, `BoardStep.cpp`). The exposed metal
   on each outer face is copper ∩ mask opening ∩ outline − holes, as for the
   finish. Each paste piece is matched with the pieces of exposed metal it
   overlaps. Pieces that share metal are merged, so window panes become one
   deposit. Then:
   - Paste on one piece of metal makes one deposit. Its volume is the paste's
     area × stencil × metal fraction × transfer. Its region is the whole
     piece of metal, so paste printed over the mask pulls back.
   - Paste joining several pieces of metal stays as printed. The warning
     names the nets it would bridge, if they differ.
   - **Vias in the pad.** A via in a pad is a plated through-hole pad of a
     footprint not marked through-hole, numbered as one of its surface-mount
     pads is: thermal vias in an exposed pad. A pad has no fill or cap
     setting of its own in the file, so **(convention)** it takes the
     board's `filling`, or `fillAllVias` (`--fill-all-vias`, the tool's
     default), as a via does. Filled, it is plated over like a filled via:
     the copper, finish and paste run on over it, and the solder covers it.
   - **Open vias draw solder down their barrels.** Each open via in a
     deposit's metal (a via in a pad, or a board via, neither filled nor
     capped there) is a barrel from the solder's face to the copper's far
     face. The deposit's region is its metal with those holes filled.
     Capillary pull in a barrel 0.2–0.3 mm across would lift solder far
     higher than a board is thick, so only the supply limits it. Fabricators
     leave such holes open unless filling and capping are ordered, and
     assemblers know the solder lost down them as wicking.
   - Paste on no metal stays as printed, with a warning.
2. **Metal** (`metalNear`, `Gltf.cpp`). Each component's file is meshed once
   (as it already was). Its faces whose colour suggests a metal (metallic ≥
   0.5, as `--estimate-materials` takes them) are placed as the glTF nodes
   place them. A file with no metal colours counts all of its faces. Its
   sheet metal counts either way: a light colour the table does not know,
   of which some closed body of the file is folded sheet (walls 0.4 mm thick
   or less, its box more than three walls deep; `sheetMetal()`,
   `ModelMaterials.hpp`), as a module's shield or a jack's shell is. A grid
   (`Neighbourhoods`) keeps the triangles that come within 0.05 mm of a
   deposit, from 0.2 mm under its face to 1 mm above.
   - **Pieces of metal.** Each placed file's metal faces are joined where
     their corners meet (to 1 nm): a lead, a case, a shield, each a piece.
     The mesher divides each edge alike in both faces it bounds, so a solid's
     faces meet at the same points. Each piece knows its footprint, how low
     and high it reaches, and its area facing the board within 0.1 mm of its
     nearest point (from below on the front, from above on the back).
   - **(convention) Which pieces may be leads.** A piece is taken over a pad
     only if it comes down there to within 0.1 mm of the lowest its
     footprint's metal comes over any of its pads (pins into holes aside).
     A case or shield standing higher than the leads beside it is not. On
     OSSM2 the pieces over pads came down level with their footprint's
     lowest, within 0.04 mm of it, or 0.3 mm and more above it. The middle
     group holds exposed pads and tabs as well as Y1's lid, so height alone
     cannot tell them apart; the coverage below does.
3. **The leads** (`leadsOn`, `SolderJoints.cpp`). In the deposit's frame
   (its face at z = 0, turned over on the back), vertical rays are cast up
   through the metal on a grid of up to 120 cells across the pad and its
   margin. Each ray records where it first passes through metal above the
   pad, bottom and top, and which piece that is. Then:
   - The cells whose metal comes down to within 0.1 mm of the lowest are
     where leads stand. Each group of them joined side to side is a lead,
     but for groups wholly off the pad and its margin. There may be more
     than one, as a module's ground lands sharing one pad. Each lead's median
     bottom is its gap.
   - **(convention) Metal little of which lies over the pad.** Where two or
     more pieces stand on a pad, each less than half of whose face toward the
     board lies over the pad is told of. It may not be metal (a model
     coloured wrongly), it may be a short, or the pad may be the wrong shape.
     Y1, a crystal on OSSM2, has a metal lid overhanging its base; seen from
     the pad, a sliver of it lies beside the lead: `the solder on pad 1
     touches a piece of metal only 28% of whose face toward the board lies
     over the pad: it may not be metal, it may be a short, or the pad may be
     the wrong shape`. The joint is solved all the same, against it too. A
     piece of a file with no metal colours (all of it taken for metal) is
     not told of.
   - **The wall** is their outline, followed closely: between each cell
     standing and each beside it that does not, more rays halve the distance
     to where the metal ends (eight times). The points found are thinned to
     within a quarter of a cell. So the wall is not convex where the metal is
     not: a castellation's half-hole stays open, notched into the land.
   - **Each side of the wall rises** as high as the metal does just inside
     it: where the ray there leaves the metal (at most 1 mm), the median of
     the side's points. A castellation's plating rises the module's height;
     the land beside it, its own thickness. **(convention)** Where a ray
     enters metal it never leaves (a lead's model running into its body
     with no top, as in some QFN and diode models), the side rises to the
     highest metal within 1.5 cells of it instead. **(convention)** A side
     is broken where the height along it steps by more than 0.05 mm, the
     step holding for two points either side. So a lead's side running on
     from over the pad to over a taller body behind it (U17, a QFN on OSSM2
     whose model has no metal colours, its body taken for metal) rises as
     the lead does where it faces the solder.
   - If a wall cannot be followed (too few points, or it crosses itself),
     or the joint will not solve on the walls, the convex hull of each lead's
     cells is its wall, rising to their median top (at most 1 mm), as before.
   - Metal out of the solder's reach (higher than its dome) is ignored: a
     dome.
   - Metal in one of the pad's holes is a pin through it, and that paste
     stays as printed.
   - A ray leaving metal it never entered (an unclosed lead, as in some
     library QFPs where the lead runs into the body) is ignored.
4. **The joint** (`joint()`, `SolderReflow.cpp`), solved on the pad less the
   walls:
   - The gap film beneath each wall comes out of the volume first, each a
     prism as thick as its gap. Short of solder, the films are as thick as it
     allows, alike beneath each lead but no thicker than its gap.
   - **(convention)** Then the open vias' barrels take what they hold, each
     filled from the pad to the same depth until it is full. A gap of
     0.05 mm pulls harder than a barrel 0.3 mm across (capillary pressure
     goes as one over the gap or the radius), and both harder than the
     fillet's free surface. The joint gets what is left. If that is under
     2% of the volume, the joint is the film and the barrels alone. Where
     the barrels drew at least 2% of it (rather than the film taking it
     nearly all), a warning says so, as for the vias test's U1: `the solder on pad 1 runs
     down its 4 open vias, which would hold 0.450 mm³: they draw 0.221 of its
     0.221 mm³, starving its joint`.
   - Each wall point may climb only to its side's height; where two sides
     meet, to the higher.
   - If the wall covers the pad, or that leaves under 2% of the volume, the
     joint is the film alone (starved, or a BGA ball's pad).
   - **A lead lying across its pad** leaves the bare metal in more than one
     piece: a QFN terminal crossing a narrow pad, bare at its toe and heel; a
     terminal filling all but a rim of its pad and reaching the edge; a pad
     bitten by an open via beside a module's land. Pieces under 1% of the
     bare metal are slivers where the lead's outline meets the pad's edge,
     and get none. The others are one liquid, joined through the film
     beneath the lead, and are solved together with what the film and vias
     leave: one volume, so one pressure, each piece holding what that
     pressure leaves it. A strip 0.05 mm wide between the pad's edge and a
     lead holds little more than the slope from its pinned edge up the lead
     (in L1 on OSSM2, shared by area, such a strip once stood in a sheet
     1.1 mm tall).
   - **Where the solder meets a wall:** all of a hole round it, or runs of
     the region's edge along it, each from where the edge crosses onto the
     wall to where it leaves. There may be more than one run, as where an
     open via's hole breaks into the pad at the lead's edge and leaves pad
     edge between two stretches of wall. At each crossing the solder's edge
     rises straight up from the pad to the wall. One run takes that stretch
     of wall alone. More take the whole wall, started away from them all.
     With several leads, the solder meets each wall so; no two may touch.
   - **Slits of no width** are taken out of the region first. Where a lead's
     side lies on the pad's edge, cutting the one from the other can leave
     the region running out along the shared line and straight back, which
     would otherwise count as more wall met.
   - Otherwise a constrained Delaunay mesh of the region (holes allowed)
     relaxes as in §3.2. Interior points move only up and down (a height
     field over the pad), which converges in tens to hundreds of steps. Wall
     points move up and down the wall between the gap and its top. Pad-edge
     points are pinned.
   - The mesh is refined until 99% of its edges are within the tolerance
     (wall corners, where the contact line truly dips, would never satisfy
     all of them).
   - The surface is closed with a flat bottom and strips down the wall, and
     given smooth normals. Triangles that have collapsed, two of their corners
     at one point, are left out; it closes as well without them.
5. **Caching and threads.** Each deposit is turned (quarter turns) and moved
   into a frame chosen from its pad's shape alone. It is keyed to 10 nm by
   pad, volume and lead. Distinct joints are solved once, on the thread pool,
   and placed back.
6. **Output.** In its paste part's mesh, each melted deposit's prisms give
   way to its surface and films. A deposit that fails (the solver does not
   settle, the leads leave nothing but slivers bare) keeps its prisms, with
   a warning.

### 10.3 Checks

- **Solver tests** (`Tests/TestSolderReflow.cpp`):
  - the spherical cap;
  - the pin against the axisymmetric fillet: climb within 2 µm, pressure
    within 1%, angle within 4°;
  - a chip termination standing inside its pad and crossing its edge;
  - the termination crossing its pad's edge with the pad bitten beside its
    end face: up the face either side of the bite, the two sides alike to
    0.01 mm;
  - a slit of no width in the region: the same joint as without it;
  - two leads standing on one pad, each from its own gap: the two sides
    climbing alike, and a lead raised higher wetted no lower than its gap;
  - a lead across a pad leaving a strip 0.05 wide at one end and a piece 0.8
    wide at the other: the strip holding under half its share by area and
    no higher than the lead, the wide piece solved alone with what it holds
    coming back at the joint's pressure within 2%;
  - a notched pad with a via hole;
  - a starved joint pressed onto its pad;
  - a castellation: up its plating past 0.3 mm, no higher than the land
    beside it on the land's sides, and no higher than the land with the
    whole wall that height.

  Every surface is closed and encloses its volume to 10⁻⁹ mm³.
- **Board test** (`Tests/TestGltf.cpp`, fixture `Tests/Data/Step/solder.kicad_pcb`):
  - chips on both sides: volume, closure, and climbing to the termination's
    top, the back mirrored;
  - a lone pad's cap;
  - window panes merged;
  - the three warnings (bridge, off-metal paste, pin in paste);
  - leaner paste;
  - `meltSolder` off;
  - a bad tolerance.
- **Board test, vias in pads** (`Tests/Data/Step/viasInPads.kicad_pcb`):
  two 2 mm exposed pads, one with four 0.3 mm vias and one with a 0.2 mm
  via. Filled: the via fill there, the solder over the vias, all of the
  paste's volume. Open: the four barrels take all of the solder, each to
  the depth that volume gives, with the warning; the one barrel fills to the
  far face and the rest domes on the pad. Every surface closed.
- **Board test, leads** (`Tests/Data/Step/leads.kicad_pcb`, models
  `castellation.step` and `openTermination.step`): solder in a castellation's
  half-hole, up its plating and no higher than the land on the module's edge
  beside it; up an open-topped termination to its top and no further; and a
  termination lying across a pad 0.3 wide, the solder's volume, the film
  beneath it and half the rest at each end (the ends alike, so at one
  pressure), measured by integrating the surface's height.
- **Board test, pieces of metal** (`Tests/Data/Step/pieces.kicad_pcb`, model
  `tinnedBox.step`): two lands on one pad, a film beneath each and the
  solder up both alike; a case raised 0.03 overhanging a pad's corner,
  told of, the film beneath its corner rising to it; the same case raised
  0.3, not a lead and not told of.
- **By hand, with KiCad's installed model library** (renders not in the
  repository): a scratch board with 0603, 0805, SOIC-8, QFN-32 (window-paned
  EP), LQFP-48 and an underside 0603, 97 deposits.
  - All melted, in about 0.3 s for the whole export.
  - Fillets: chips 0.30–0.32 mm (to the terminations' tops), SOIC 0.24 mm up
    the feet, LQFP 0.19 mm.
  - QFN joints bulge to 0.34 mm, pinned at the flank's top edge.
  - Back-face-culled renders show no holes.

### 10.4 Limits

- **Leads are upright prisms:** the outline of where they stand, each side
  rising as high as the metal just inside it. Chip terminations, QFN flanks,
  castellations and gull-wing feet fit. A steep gull-wing leg (as SOT-23's)
  is wetted up its heel; a J-lead's bend, or a leg leaning far from upright,
  is not wetted above the foot.
- **Leads are told from other metal by colour, height and coverage alone.**
  A case down level with the leads and lying mostly over a pad is taken
  for a lead, without warning. Metal of a footprint coming down below its
  leads over one of its pads (a standoff coloured as metal) would leave out
  leads more than 0.1 mm above it.
- **A lead that covers its pad** (a BGA ball, a bottom-only termination on a
  pad no larger than it) gets the film the gap holds. The rest of the solder
  is taken to have joined the lead and is not shown.
- **Nothing stops the surface entering a component's body**, where a body
  overhangs the pad beyond its lead (a chip's body over the inner end of its
  pad). Joints may bulge there.
- **Through-hole pins** keep the paste printed round them (with a warning),
  unless `--solder-through-hole` is given: then paste on the side away from
  the component joins that pad's joint (§11). Paste on the component's side
  of a through-hole pad still stays as printed.
- **Barrels fill flat**, from the pad down: no meniscus at the solder's lower
  end, no voids, and none pushed out of the far side, the solder stopping
  flush with the copper's far face even when the barrels would take more.
  Paste on both ends of one barrel would each fill it.
- **Components do not self-align or tombstone.**
- **The off-metal paste warning names no footprint**, as that paste lies on
  no pad.
- **Solder thinning onto a pad z-fights** with the finish beneath it in some
  renderers (§9). The faces are kept.


## 11. Through-hole joints

`StepOptions::solderThroughHole`, `--solder-through-hole` for `exportStep`
and `exportGltf`. Off by default; with it off, nothing in §10 changes.
Everything in this section not said to come from §10 is this library's own
convention, chosen here, and marked **(convention)** where it is a choice
rather than a consequence.

### 11.1 Which pads, and which side

- **Pads:** the plated through-hole pads (`thru_hole`) of a footprint whose
  models the options select (the component filter, `includeUnspecified`,
  `includeDnp` and the variant, as for models). **(convention)** Which of
  them, by the footprint's attribute:
  - `through_hole`: every one.
  - `smd`: each sharing its number with none of the footprint's
    surface-mount pads. Libraries mark some through-hole parts
    surface-mount: connectors with a few surface-mount tabs, or whose
    author picked the type that way, their pins still passing through the
    board. A plated hole sharing a surface-mount pad's number is a via in
    that pad, as thermal vias are in an exposed pad, filled or not by the
    reflow of the paste on it, which is §10's business.
  - Neither: none. A mounting hole's plated pad has no pin to solder.

  Non-plated holes get none.
- **Side:** the side of the board opposite the component, where a wave,
  selective or hand-soldered joint forms. **(convention)** The solder that
  rises through the barrel to the component's side (the top fillet) is not
  modelled.

### 11.2 In STEP: a washer

Each pad's exposed metal on the far side (copper ∩ mask opening ∩ outline −
holes, as for the finish, §10.2), cut to that pad's own land, is extruded out
from the finish as thick as the stencil (`3d.solder`), into a part
`<reference>/Solder/Pin <number>`.

**(convention)** It marks where the joint is, not how much solder it holds.
STEP keeps the printed forms (§10.1, decision 1), and a through-hole joint
has no printed form: its solder comes from a wave or a wire, and how much
depends on the pin in the hole, which only the glTF export's metal meshes
find. The washer is also what a joint that cannot be melted keeps (§11.5).

A pad with no exposed metal on that side gets none, with a warning (`pad 1
has no exposed metal on the back for its solder`).

### 11.3 How much solder (convention)

No stencil sets a hand- or wave-soldered joint's volume. This library takes

    V = V_barrel + V_fillet + V_paste

- **V_barrel = (A_bore − A_pin) · d.** The barrel full: the finished bore
  (inside the plating) less the pin's section, from the far side's solder
  face to the near side's (the outer faces of the finish, or of the copper
  where there is no finish). Real joints may fill less; this is the ideal.
- **V_fillet**, the fillet a quarter circle would make: a concave quarter
  circle of radius w, meeting the pad at its edge and the pin at height w.
  Its section is the spandrel between a w × w square and the quarter circle,
  of area (1 − π/4) w². Its centroid lies c·w from the pin, with

      c = (10 − 3π) / (12 − 3π) ≈ 0.2234

  (the square's moment w³/2 less the quarter disc's, πw³/4 − w³/3, over
  the area). By Pappus's theorem the volume is the section times the
  centroid's path round the pin. For a convex pin of perimeter P_pin, the
  path at a distance c·w is P_pin + 2πc·w (Steiner's formula; 2π(r + c·w)
  for a round pin). So

      V_fillet = (1 − π/4) · w² · (P_pin + 2πc·w)

  (`reflow::filletVolume`). w is the pad's mean width round the pin,
  w = 2A / (P_pad + P_pin), with A the pad's exposed area (the hole filled)
  less the pin's section. For a round pad of radius R round a round pin of
  radius r, w = R − r exactly. With no pin, P_pin = 0 and w = 2A/P_pad, the
  radius of a round pad: V_fillet = 2πc(1 − π/4)R³ ≈ 0.301 R³, a low dome.
- **V_paste:** paste printed on the pad on that side (a footprint with paste
  on both sides), area × stencil × metal fraction × transfer, as §10.2.

The convention sets only the volume. The solver then finds the shape with
the contact angle θ (`3d.reflow`), so the fillet climbs less than w and is
not a quarter circle. For example, take a 1.7 mm round pad, a 1.0 mm hole, a
0.6 mm pin and a 1.6 mm barrel (the test fixture's J1):
- w = 0.55 mm and V_fillet = 0.1725 mm³;
- V_barrel = 0.804 mm³;
- at θ = 30° the fillet climbs 0.30 mm up the pin.

### 11.4 Finding the pin

This is done in the deposit's frame (§10.2, step 3), with the face at z = 0
and the board beneath it. The metal near the pad (`Neighbourhoods`) is
gathered from the barrel's far end to 3 mm past the face.

1. **Section.** The metal is sliced at z = 0.01 mm, just past the face and
   clear of any model face lying level with it. The cuts inside the bore
   (within 0.02 mm of it) make up the pin's section: their convex hull. A cut
   crossing the bore's edge ("its pin crosses the edge of its hole") means a
   pin wider than its hole, a misplaced model, or a pin that bends where it
   leaves the hole, and the joint keeps its washer.
2. **No section.** If there is no section, a slice halfway down the barrel
   looks for a pin that stops short ("its pin ends inside its hole": the
   washer stays). With no metal there either, there is no pin: the barrel
   fills and the rest domes over the pad.
3. **Round or not.** **(convention)** A pin is round if every corner of the
   hull, and the middle of every side, lies within max(2 µm, 5%) of the same
   distance from the hull's centroid. Corners alone would pass a square. A
   round pin is a circular wall (the solver's round wall), and its section
   in the barrel an exact circle. Any other pin is a wall of its hull's
   profile, such as a square pin.
4. **Top.** 9 × 9 rays go up through the section. The pin's top is the
   median height at which they first leave metal, capped at 3 mm
   **(convention)**: the solder never climbs that far.
5. **Clearance.** The pin's foot must lie inside the pad, at least 5 µm
   from its edge; otherwise the warning is "its pin runs off its pad".

### 11.5 Solving and output

- **The fillet.** The region is the pad's exposed metal with the hole filled
  (the plating's end is copper too), less the pin's section. `joint()`
  (§10.2, step 4) solves it, with the pin as a closed wall from the face to
  its top, holding V_fillet + V_paste. With no pin there is no wall: a dome.
- **The barrel:** prisms of the bore less the pin's section, from the far
  solder face to the near one.
- **Caching:** as for other deposits. The key is the region with the pin's
  hole in it, the volume, and the pin's top and radius, marked apart from
  paste's keys.
- **Output:** in the `Pin <number>` part, the washer gives way to the fillet
  and the barrel. Far-side paste on the pad joins the deposit: its volume is
  added, and its prisms give way too.
- **Gravity:** the joint sits on its pad in its own frame, like every other
  deposit (§10.1, decision 6), though a wave-soldered joint on the
  underside hangs.
- **Left as printed, with a warning:** a pin that ends inside its hole,
  crosses its edge, or runs off its pad; a pad whose metal joins another pad's,
  or holds two holes (`the solder on pad 1 is left as printed: its metal
  joins that of pad 2`); and a joint the solver cannot settle. Each keeps its
  washer.
- **A fix found here** (`triangulated()`, `Triangulation.cpp`). Where a long
  pad side was divided and three of its points lay on a line, the quick
  triangulation could turn the sliver between them over, its area being only a
  rounding error, and leave the surface open. Its triangles are now faced by
  the sides of the region they came from, not by their areas. It could affect
  any pad.

### 11.6 Checks

- **Solver test:** `filletVolume` against the spandrel computed
  independently.
- **Board test** (`Tests/TestGltf.cpp`, fixture
  `Tests/Data/Step/throughHole.kicad_pcb`, pins `Models/pin.step`, 0.6 mm
  round, and `Models/squarePin.step`, 0.64 mm square):
  - J1, round pins on the front: closed, volume within 1%, the fillet's
    lowest point on the pin, and the climb.
  - J2, square pins on the back, square and oblong pads: closed and
    climbing.
  - J3, no model: the barrel plug and dome.
  - J4, a pin ending in its hole: the warning, and the washer kept.
  - J5, far-side paste merged into the joint.
  - U1, a surface-mount footprint's thermal via: no solder.
  - J6, a footprint marked surface-mount with a pin through a plated pad
    and a surface-mount tab: the pin's joint melts like J1's; the tab and
    a via in it get none.
  - H1, a plated mounting hole marked neither: no solder.
  - With `meltSolder` off: washers. With the option off: nothing.
- **STEP test** (`Tests/TestStep.cpp`): a washer in each `Pin` part, as
  thick as the stencil, and none for U1 or without the option.
- **Tool test:** `qicad_export_gltf_through_hole`.
- **By hand, on a real board** with KiCad's installed models and makers'
  models (renders not in the repository): 45 through-hole pads on 9
  connectors and a radial capacitor, all solder on the underside.
  - 39 melted, every surface closed: JST PHD and the middle pins of JST PH
    (0.5 mm square pins), Molex Mini-Fit (square), XT30 (hollow round, the
    tube's outside wetted) and a radial capacitor (round). 20 of them are on
    three connectors their library marks surface-mount: a second Mini-Fit,
    an RJ45 jack's signal and shield pins, and a USB-C receptacle's slotted
    shield tabs. The board's 239 thermal vias, in 18 surface-mount
    footprints' exposed pads, got none.
  - 6 kept their washers with the pin-crossing warning. 4 were JST PH end
    pins, which KiCad's models jog under the board. 2 were a maker's model
    drawing its pins as 1.6 × 1.8 mm blocks in 1.7 mm holes.
  - The export took no measurably longer (about 1¼ minutes either way,
    mostly the models' triangulation).
  - Renders, from below, show fillets climbing round and square pins.
    Where a pinned 90° pad corner thins the solder to nothing, its surface
    lies on the finish and z-fights (§10.4).

### 11.7 Limits

- **The barrel is always full**, with no voids, and no fillet forms on the
  component's side.
- **Pins are upright prisms** where they leave the hole, standing to their
  top as wide as their section there. A pointed tip is taken to be as wide
  as the pin, and a pin that bends or jogs where it leaves the hole is not
  melted onto (KiCad's JST PH models jog their end pins under the board).
- **The fillet's volume is a convention** (§11.3), not a measure of any
  soldering process.
- **Underside joints sit** rather than hang (§11.5).
- **STEP has only the washers.** Melted joints are glTF's alone, as for
  paste (§10.1, decision 1).
