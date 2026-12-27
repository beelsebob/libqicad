/// @file
/// One side of an outline or a path, by where it ends.
#pragma once

#include <optional>
#include <utility>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// One side of an outline or a path, from where the one before it ends: straight, or an arc, or a cubic Bézier curve.
    struct OutlineSide {
        Point2d end;                                                         ///< Where it ends.
        std::optional<Point2d> through = std::nullopt;                       ///< A point that the arc goes through, for one that is an arc.
        std::optional<std::pair<Point2d, Point2d>> controls = std::nullopt;  ///< The control points of the curve, for one that is a curve.
    };

}  // namespace qicad::geo
