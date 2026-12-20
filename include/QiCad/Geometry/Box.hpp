/// @file
/// An axis-aligned box, templated on its dimensionality and the type its
/// corners' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

#include "QiCad/Geometry/Forward.hpp"
#include "QiCad/Geometry/Inline.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The `N`-dimensional axis-aligned box with opposite corners `start` and
    /// `end`, its corners' elements stored as `T`.  The corners are kept as
    /// given, in either order; min() and max() order them.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct Box {
        using value_type = T;

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        Vector<N, T> start;  ///< One corner.
        Vector<N, T> end;    ///< The corner opposite `start`.

        /// The corner with the smaller of each element of start and end.
        QICAD_INLINE [[nodiscard]] constexpr Vector<N, T> min() const noexcept {
            Vector<N, T> out;
            for (std::size_t i = 0; i < N; ++i) {
                out[i] = std::min(start[i], end[i]);
            }
            return out;
        }

        /// The corner with the larger of each element of start and end.
        QICAD_INLINE [[nodiscard]] constexpr Vector<N, T> max() const noexcept {
            Vector<N, T> out;
            for (std::size_t i = 0; i < N; ++i) {
                out[i] = std::max(start[i], end[i]);
            }
            return out;
        }

        /// The extent along each axis, `max() - min()`.
        [[nodiscard]] constexpr Vector<N, T> size() const noexcept { return max() - min(); }

        /// The smallest box containing this one: the box itself, corners as
        /// given.
        [[nodiscard]] constexpr Box boundingBox() const noexcept { return *this; }

        /// Whether `point` lies inside the box or on its boundary.
        [[nodiscard]] constexpr bool contains(const Vector<N, T>& point) const noexcept {
            const auto low = min();
            const auto high = max();
            for (std::size_t i = 0; i < N; ++i) {
                if (point[i] < low[i] || point[i] > high[i]) {
                    return false;
                }
            }
            return true;
        }

        /// The box moved by `matrix` (see Transform.hpp), keeping its
        /// orientation; its boundingBox() is the smallest axis-aligned box
        /// around it.
        ///
        /// OrientedBox includes this header, so include
        /// KiCad/Geometry/OrientedBox.hpp to call this.
        [[nodiscard]] constexpr OrientedBox<N, T> transformed(const Matrix<N + 1, N + 1, T>& matrix) const noexcept;

        /// The outline as a single loop of four lines turning from the x axis
        /// toward the y axis, starting at min().
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto brep() const
            requires(N == 2 && std::floating_point<T>)
        {
            const Vector<2, T> low = min();
            const Vector<2, T> high = max();
            const Vector<2, T> corners[] = {low, {high.x(), low.y()}, high, {low.x(), high.y()}};
            typename BRep<T>::Loop loop;
            for (std::size_t i = 0; i < 4; ++i) {
                loop.edges.emplace_back(Line<2, T>{corners[i], corners[(i + 1) % 4]});
            }
            return BRep<T>{{std::move(loop)}};
        }

        /// The frame within `thickness / 2` of the outline: outside, the box
        /// grown by that much with its corners rounded to it, and inside, if
        /// the box is wider than the stroke, the box shrunk by that much,
        /// turning the other way.
        ///
        /// BRep includes this header, so include KiCad/Geometry/RoundBox.hpp
        /// to call this.
        [[nodiscard]] auto strokeBrep(T thickness) const
            requires(N == 2 && std::floating_point<T>)
        {
            return RoundBox<2, T>{*this, T{}}.strokeBrep(thickness);
        }

        /// The box grown by `amount`, its corners rounded to that radius, or
        /// shrunk by `-amount` when that's negative, its corners staying
        /// square.  Shrinking it until a side vanishes gives an empty shape.
        ///
        /// BRep includes this header, so include KiCad/Geometry/RoundBox.hpp
        /// to call this.
        [[nodiscard]] auto expandedBrep(T amount) const
            requires(N == 2 && std::floating_point<T>)
        {
            return RoundBox<2, T>{*this, T{}}.expandedBrep(amount);
        }

        friend constexpr bool operator==(const Box&, const Box&) noexcept = default;
    };

    /// A Box of floats, in 2 dimensions.
    using Box2f = Box<2, float>;
    /// A Box of doubles, in 2 dimensions.
    using Box2d = Box<2, double>;
    /// A Box of floats, in 3 dimensions.
    using Box3f = Box<3, float>;
    /// A Box of doubles, in 3 dimensions.
    using Box3d = Box<3, double>;

}  // namespace qicad::geo
