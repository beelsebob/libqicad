// A straight line segment, templated on its dimensionality and the type its
// points' elements are stored as, like Vector.
#pragma once

#include <cstddef>
#include <type_traits>

#include "KiCad/Geometry/Vector.hpp"

namespace kicad::geometry {

    /// The `N`-dimensional segment from `start` to `end`, its points' elements
    /// stored as `T`.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct Line {
        using value_type = T;
        /// The type lengths are computed in (see Vector).
        using Real = typename Vector<N, T>::Real;

        static constexpr std::size_t dimensions = N;

        Vector<N, T> start;
        Vector<N, T> end;

        /// `end - start`.
        [[nodiscard]] constexpr Vector<N, T> direction() const noexcept { return end - start; }

        /// The distance from start to end.
        [[nodiscard]] Real length() const noexcept { return direction().magnitude(); }

        friend constexpr bool operator==(const Line&, const Line&) noexcept = default;
    };

    using Line2f = Line<2, float>;
    using Line2d = Line<2, double>;
    using Line3f = Line<3, float>;
    using Line3d = Line<3, double>;

}  // namespace kicad::geometry
