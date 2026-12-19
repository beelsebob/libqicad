/// @file
/// Internal: the bodies of a STEP file's shapes (StepGeometry.hpp) as triangles
/// within a given distance of their faces, for formats that hold nothing else
/// (glTF).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "Detail/StepEvaluation.hpp"
#include "Detail/StepGeometry.hpp"

namespace qicad::detail::step {

    /// Triangles: each three corners turning counter-clockwise seen from
    /// outside the body, each corner with the way out of the face there.
    struct Triangles {
        std::vector<Vector3d> positions;
        std::vector<Vector3d> normals;
        std::vector<std::array<std::uint32_t, 3>> triangles;
        /// For each triangle, the face (in Geometry::faces) it is part of.
        std::vector<std::size_t> faces;
    };

    /// Lines across a surface that bends one way only (a cylinder, a cone, a
    /// surface of linear extrusion, a B-spline straight one way…), along the
    /// way it is straight: so close together that a flat triangle with its
    /// corners on the surface between two neighbouring lines strays no more
    /// than the allowed distance from it.
    struct Lattice {
        /// 0: lines of constant u (the surface bending along u, straight along
        /// v); 1: of constant v.
        std::size_t axis = 0;
        /// Where the lines are, rising; with `period`, those in one period
        /// from the first, repeating by it.
        std::vector<double> lines;
        std::optional<double> period;
        /// Parameters this close (by rounding) are the same.
        double tolerance = 0.0;

        /// Thrown by between() for a span no face can have: not finite, or
        /// round the period more times than any real face goes (parameters
        /// gone wrong upstream), rather than counting lines without end.
        struct Runaway : std::runtime_error {
            using std::runtime_error::runtime_error;
        };

        /// The lines strictly between `a` and `b` (not within the tolerance of
        /// either), in order from `a` to `b`.  Throws Runaway (see there).
        [[nodiscard]] std::vector<double> between(double a, double b) const;
        /// The line within the tolerance of `at`, if any.
        [[nodiscard]] std::optional<double> near(double at) const;
    };

    /// Meshes a file's faces: each face divided so that no triangle strays
    /// more than `maxError` from its surface, each edge divided once (so that
    /// it is divided alike in both faces it bounds, and the faces of a closed
    /// shell close up), each triangle turned to face out of its body.
    class Mesher {
    public:
        /// A mesher of `geometry` whose triangles stray at most `maxError` from it.
        Mesher(const Geometry& geometry, double maxError);

        /// The faces of body `index` (in Geometry::bodies).  A face that cannot
        /// be meshed is left out, saying why in problems().
        [[nodiscard]] Triangles body(std::size_t index);

        /// What was left out and why, each once.
        [[nodiscard]] const std::vector<std::string>& problems() const noexcept { return _problems; }

        /// How many faces bending one way only have been meshed by a sweep
        /// between their lattices' lines (the rest of them as faces that bend
        /// both ways are).
        [[nodiscard]] std::size_t sweptFaces() const noexcept { return _sweptFaces; }

    private:
        /// An edge's curve and the parameters it runs over it from its start
        /// to its end.
        struct Run {
            const Curve* curve = nullptr;
            double from = 0.0;
            double to = 0.0;
        };
        /// Edge `index`'s run; none when its curve cannot be followed or runs
        /// for ever (then it is straight from its start to its end).
        std::optional<Run> run(std::size_t index) const;
        /// Points along edge `index` from its start to its end, its vertices'
        /// points at its ends; none when its curve cannot be followed.  Where
        /// each face it bounds is flat or its surface has a lattice, one at
        /// each line of those lattices it crosses too, so that both faces it
        /// bounds have them.
        const std::vector<Vector3d>* edgePoints(std::size_t index);
        /// Edge `index`'s points as its twin's (_twins), its ends its own
        /// vertices' points.
        const std::vector<Vector3d>& twinPoints(std::size_t index);
        /// Where the sides of face `index`'s loops cross (on a plane, where a
        /// file's loop runs over itself or another), a point added to both
        /// their edges, and where a corner of one lies on another's side, to
        /// that side's edge: so that the faces beside it have them too.  The
        /// face is then noted (in _crossed) to be triangulated by how many
        /// times its loops go round each region.
        void crossLoops(std::size_t index);
        /// Where face `index` (on a plane) is a sliver no wider than a tenth
        /// of the allowed distance, its loop running out along some edges and
        /// back along one beside them (a file's two curves for the same
        /// line, a hair apart): that edge given their points (made more where
        /// it needs them), so that its sides run back over theirs and it
        /// bounds nothing, the faces either side meeting across it.
        void sliverFace(std::size_t index);
        /// Sets edge `index`'s points (its twin's, if it is one, and so every
        /// twin's of that).
        void setPoints(std::size_t index, std::vector<Vector3d> points);
        /// The surface at `surface`, ready to be evaluated; made once.
        const Parametric& parametric(std::size_t surface);
        /// The lattice of surface `index` for the allowed distance (over all
        /// the faces on it); none for a surface that bends both ways, or not
        /// at all.
        const Lattice* lattice(std::size_t surface);
        /// The parameters along `run` where it crosses the lines of
        /// `lattice`, on `surface` (or meets one, at a point of its own).
        std::vector<double> crossings(const Run& run, const Lattice& lattice, const Parametric& surface) const;
        /// Triangles for `polygons` (laid on `surface`'s parameters, outlines
        /// counter-clockwise, holes clockwise, each crossing of a line of
        /// `lattice` a corner) by a sweep along the way the surface bends, each
        /// between two neighbouring lines; numbered as the polygons' corners
        /// are, one after another.  None where they do not come out so (or
        /// stray), when the face is meshed as the rest are instead.
        /// `su` and `sv` are about how long a unit of u and of v is on the surface.
        std::optional<std::vector<std::array<std::uint32_t, 3>>> sweptOnLattice(const std::vector<std::vector<Point2d>>& polygons, const Lattice& lattice,
                                                                                const Parametric& surface, const std::vector<Vector3d>& places, double su,
                                                                                double sv) const;
        /// Adds face `index`'s triangles to `out`, turned over when
        /// `inReversedShell`; false (adding nothing) when it cannot be meshed.
        bool face(std::size_t index, bool inReversedShell, Triangles& out);
        /// Adds face `index`, on `sphere`, as face() does: the whole of it an
        /// icosphere fine enough for the allowed distance, part of it the
        /// icosphere's points inside its loops, joined to them by Delaunay
        /// triangles of the sphere and more points where those stray.  False
        /// (adding nothing) when its loops cannot be followed so.
        bool sphereFace(std::size_t index, const surface::Sphere& sphere, bool inReversedShell, Triangles& out);
        /// Records `text` as something that could not be meshed.
        void problem(const std::string& text);

        const Geometry& _geometry;
        double _maxError = 0.0;
        std::vector<std::optional<std::vector<Vector3d>>> _edges;
        std::vector<bool> _edgeDone;
        std::map<std::size_t, Parametric> _surfaces;
        std::map<std::size_t, std::optional<Lattice>> _lattices;
        /// For each edge, the faces whose loops take it; for each surface, the
        /// faces on it.
        std::vector<std::vector<std::size_t>> _edgeFaces;
        std::vector<std::vector<std::size_t>> _surfaceFaces;
        /// An edge along the same curve as one before it, between the same
        /// vertices (where a file has two, one for each face beside a face of
        /// no width between them): that edge, whose points it takes, and
        /// whether it runs the other way along them.
        struct Twin {
            std::size_t edge = 0;
            bool reversed = false;
        };
        std::vector<std::optional<Twin>> _twins;
        /// For each face, whether crossLoops() has looked at it, and whether
        /// it found its loops crossing.
        std::vector<bool> _crossChecked;
        std::vector<bool> _crossed;
        std::vector<std::string> _problems;
        std::size_t _sweptFaces = 0;
    };

}  // namespace qicad::detail::step
