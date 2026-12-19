/// @file
/// A straight line segment, templated on its dimensionality and the type its
/// points' elements are stored as, like Vector.
#pragma once

#include <concepts>
#include <cstddef>
#include <type_traits>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Forward.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The `N`-dimensional segment from `start` to `end`, its points' elements
    /// stored as `T`.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct Line {
        using value_type = T;
        /// The type lengths are computed in (see Vector).
        using Real = typename Vector<N, T>::Real;

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        Vector<N, T> start;  ///< The point it starts at.
        Vector<N, T> end;    ///< The point it ends at.

        /// `end - start`.
        [[nodiscard]] constexpr Vector<N, T> direction() const noexcept { return end - start; }

        /// The distance from start to end.
        [[nodiscard]] Real length() const noexcept { return direction().magnitude(); }

        /// The smallest box containing the segment, with start and end as
        /// its corners.
        [[nodiscard]] constexpr Box<N, T> boundingBox() const noexcept { return {start, end}; }

        /// Move both ends by `matrix` (see Transform.hpp).
        constexpr void transform(const Matrix<N + 1, N + 1, T>& matrix) noexcept {
            start = transformPoint(matrix, start);
            end = transformPoint(matrix, end);
        }

        /// This segment with both ends moved by `matrix`.
        [[nodiscard]] constexpr Line transformed(const Matrix<N + 1, N + 1, T>& matrix) const noexcept {
            Line out = *this;
            out.transform(matrix);
            return out;
        }

        /// The region within `thickness / 2` of the segment: a capsule, its
        /// ends rounded (see BRep::stroke()).
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto strokeBrep(T thickness) const
            requires(N == 2 && std::floating_point<T>)
        {
            return BRep<T>::stroke(*this, thickness);
        }

        /// The region within `amount` of the segment: its stroke twice that
        /// thick (see strokeBrep()).  A segment has no inside to shrink, so an
        /// amount of zero or less gives an empty shape.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto expandedBrep(T amount) const
            requires(N == 2 && std::floating_point<T>)
        {
            return strokeBrep(2 * amount);
        }

        friend constexpr bool operator==(const Line&, const Line&) noexcept = default;
    };

    /// A Line of floats, in 2 dimensions.
    using Line2f = Line<2, float>;
    /// A Line of doubles, in 2 dimensions.
    using Line2d = Line<2, double>;
    /// A Line of floats, in 3 dimensions.
    using Line3f = Line<3, float>;
    /// A Line of doubles, in 3 dimensions.
    using Line3d = Line<3, double>;

}  // namespace qicad::geo
