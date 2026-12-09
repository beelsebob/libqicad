// Internal: the bodies of a STEP file's shapes (StepGeometry.hpp) as triangles
// within a given distance of their faces, for formats that hold nothing else
// (glTF).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Detail/StepEvaluation.hpp"
#include "Detail/StepGeometry.hpp"

namespace kicad::detail::step {

    /// Triangles: each three corners turning counter-clockwise seen from
    /// outside the body, each corner with the way out of the face there.
    struct Triangles {
        std::vector<Vector3d> positions;
        std::vector<Vector3d> normals;
        std::vector<std::array<std::uint32_t, 3>> triangles;
        /// For each triangle, the face (in Geometry::faces) it is part of.
        std::vector<std::size_t> faces;
    };

    /// Meshes a file's faces: each face divided so that no triangle strays
    /// more than `maxError` from its surface, each edge divided once (so that
    /// it is divided alike in both faces it bounds, and the faces of a closed
    /// shell close up), each triangle turned to face out of its body.
    class Mesher {
    public:
        Mesher(const Geometry& geometry, double maxError);

        /// The faces of body `index` (in Geometry::bodies).  A face that cannot
        /// be meshed is left out, saying why in problems().
        [[nodiscard]] Triangles body(std::size_t index);

        /// What was left out and why, each once.
        [[nodiscard]] const std::vector<std::string>& problems() const noexcept { return _problems; }

    private:
        /// Points along edge `index` from its start to its end, its vertices'
        /// points at its ends; none when its curve cannot be followed.
        const std::vector<Vector3d>* edgePoints(std::size_t index);
        const Parametric& parametric(std::size_t surface);
        /// Adds face `index`'s triangles to `out`, turned over when
        /// `inReversedShell`; false (adding nothing) when it cannot be meshed.
        bool face(std::size_t index, bool inReversedShell, Triangles& out);
        /// Adds face `index`, on `sphere`, as face() does: the whole of it an
        /// icosphere fine enough for the allowed distance, part of it the
        /// icosphere's points inside its loops, joined to them by Delaunay
        /// triangles of the sphere and more points where those stray.  False
        /// (adding nothing) when its loops cannot be followed so.
        bool sphereFace(std::size_t index, const surface::Sphere& sphere, bool inReversedShell, Triangles& out);
        void problem(const std::string& text);

        const Geometry& _geometry;
        double _maxError = 0.0;
        std::vector<std::optional<std::vector<Vector3d>>> _edges;
        std::vector<bool> _edgeDone;
        std::map<std::size_t, Parametric> _surfaces;
        std::vector<std::string> _problems;
    };

}  // namespace kicad::detail::step
