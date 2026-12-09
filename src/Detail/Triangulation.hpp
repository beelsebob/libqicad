// Internal: regions of the plane bounded by polygons, as triangles, for formats
// that hold only triangle meshes (glTF).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "KiCad/Geometry/Vector.hpp"

namespace kicad::detail {

    /// Triangles covering the region `loops` bound.  Each loop is a closed
    /// polygon, its last point not repeating its first; those turning from the
    /// x axis toward the y axis add area and those turning the other way take
    /// it away, as geo::BRep's loops do, and no two cross.  Each triangle is
    /// three indices into the loops' points counted one loop after another,
    /// turning from the x axis toward the y axis.
    ///
    /// The region is cut into pieces monotone in y by a sweep from the top
    /// down, and each piece triangulated along its two chains, in O(n log n)
    /// time but for the sweep's search of the edges it crosses.  A piece that
    /// does not come out as it should is cut into ears instead.
    [[nodiscard]] std::vector<std::array<std::uint32_t, 3>> triangulated(const std::vector<std::vector<Point2d>>& loops);

}  // namespace kicad::detail
