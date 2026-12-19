/// @file
/// A polygon with holes in the plane, as lists of points, templated on the type
/// its points' elements are stored as, like Vector.
#pragma once

#include <concepts>
#include <vector>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// One connected region with straight sides, as BRep::polygons() gives it:
    /// `outline`, less each of `holes`.  Each is its corners in order, the last
    /// joined back to the first, which is not repeated.  See Polygon for a
    /// single run of points.
    template <std::floating_point T>
    struct PolygonWithHoles {
        using value_type = T;

        std::vector<Vector<2, T>> outline;             ///< The corners of its outline.
        std::vector<std::vector<Vector<2, T>>> holes;  ///< The corners of each hole.

        friend bool operator==(const PolygonWithHoles&, const PolygonWithHoles&) = default;
    };

    /// A PolygonWithHoles of floats, in 2 dimensions.
    using PolygonWithHoles2f = PolygonWithHoles<float>;
    /// A PolygonWithHoles of doubles, in 2 dimensions.
    using PolygonWithHoles2d = PolygonWithHoles<double>;

}  // namespace qicad::geo
