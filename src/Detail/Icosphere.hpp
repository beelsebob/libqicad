/// @file
/// Internal: geodesic spheres made from an icosahedron, for meshing spheres
/// with triangles of about one size everywhere (StepMeshing.hpp).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail {

    /// A sphere of radius 1 about the origin: each face of an icosahedron cut
    /// into `frequency`² triangles, their corners pushed out onto the sphere.
    struct Icosphere {
        int frequency = 1;
        std::vector<Vector3d> points;
        /// Each turning counter-clockwise seen from outside.
        std::vector<std::array<std::uint32_t, 3>> triangles;
        /// How far inside the sphere any triangle comes at most (no less than
        /// it does).
        double deviation = 0.0;
        /// The longest side of any triangle.
        double longestSide = 0.0;
    };

    /// The icosphere of `frequency` (from 1 to mostFrequency), made once and
    /// then shared, safe from any thread.
    [[nodiscard]] const Icosphere& icosphere(int frequency);

    /// The icosphere with the fewest triangles that, scaled to `radius`,
    /// strays no more than `maxError` from it (the finest there is when none
    /// does).
    [[nodiscard]] const Icosphere& icosphereWithin(double radius, double maxError);

    /// The finest icosphere there is, of 20 · mostFrequency² triangles.
    constexpr int mostFrequency = 512;

}  // namespace qicad::detail
