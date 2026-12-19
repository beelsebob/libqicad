/// @file
/// A box moved by a transform, keeping its orientation, templated like Box.
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <type_traits>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The `N`-dimensional axis-aligned `box` placed by `matrix` (see
    /// Transform.hpp): a box turned, scaled or mirrored any way, or under a
    /// shear the parallelogram (or parallelepiped) it becomes.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct OrientedBox {
        using value_type = T;

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        Box<N, T> box;                                                         ///< The box, before it is placed.
        Matrix<N + 1, N + 1, T> matrix = Matrix<N + 1, N + 1, T>::identity();  ///< What places it.

        /// The corner of `box` taking, for each axis `i`, `box.end[i]` when bit
        /// `i` of `index` is set and `box.start[i]` otherwise, as placed.
        [[nodiscard]] constexpr Vector<N, T> corner(std::size_t index) const noexcept {
            Vector<N, T> point;
            for (std::size_t i = 0; i < N; ++i) {
                point[i] = ((index >> i) & 1) != 0 ? box.end[i] : box.start[i];
            }
            return transformPoint(matrix, point);
        }

        /// The number of corners, 2 to the `N`.
        static constexpr std::size_t cornerCount = std::size_t{1} << N;

        /// The smallest axis-aligned box containing this one, with start the
        /// smaller corner and end the larger.  This is the box exactly when
        /// `matrix` keeps the axes aligned, as translations, scales, mirrors
        /// and quarter turns do; otherwise it also takes in some space this
        /// one does not reach.
        [[nodiscard]] constexpr Box<N, T> boundingBox() const noexcept {
            Vector<N, T> low = corner(0);
            Vector<N, T> high = low;
            for (std::size_t index = 1; index < cornerCount; ++index) {
                const Vector<N, T> point = corner(index);
                for (std::size_t i = 0; i < N; ++i) {
                    low[i] = std::min(low[i], point[i]);
                    high[i] = std::max(high[i], point[i]);
                }
            }
            return {low, high};
        }

        /// Whether `point` lies inside the box or on its boundary; never when
        /// `matrix` flattens the box and has no inverse.
        [[nodiscard]] constexpr bool contains(const Vector<N, T>& point) const noexcept
            requires std::floating_point<T>
        {
            const auto inverse = matrix.inverse();
            return inverse && box.contains(transformPoint(*inverse, point));
        }

        /// Move the box by `matrix` (see Transform.hpp), after its own.
        constexpr void transform(const Matrix<N + 1, N + 1, T>& by) noexcept { matrix = by * matrix; }

        /// The box moved by `matrix`, as transform() leaves it.
        [[nodiscard]] constexpr OrientedBox transformed(const Matrix<N + 1, N + 1, T>& by) const noexcept {
            OrientedBox out = *this;
            out.transform(by);
            return out;
        }

        friend constexpr bool operator==(const OrientedBox&, const OrientedBox&) noexcept = default;
    };

    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    constexpr OrientedBox<N, T> Box<N, T>::transformed(const Matrix<N + 1, N + 1, T>& matrix) const noexcept {
        return {*this, matrix};
    }

    /// A OrientedBox of floats, in 2 dimensions.
    using OrientedBox2f = OrientedBox<2, float>;
    /// A OrientedBox of doubles, in 2 dimensions.
    using OrientedBox2d = OrientedBox<2, double>;
    /// A OrientedBox of floats, in 3 dimensions.
    using OrientedBox3f = OrientedBox<3, float>;
    /// A OrientedBox of doubles, in 3 dimensions.
    using OrientedBox3d = OrientedBox<3, double>;

}  // namespace qicad::geo
