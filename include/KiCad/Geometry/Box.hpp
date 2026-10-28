// An axis-aligned box, templated on its dimensionality and the type its
// corners' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

#include "KiCad/Geometry/Forward.hpp"
#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad::geometry {

    /// The `N`-dimensional axis-aligned box with opposite corners `start` and
    /// `end`, its corners' elements stored as `T`.  The corners are kept as
    /// given, in either order; min() and max() order them.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct Box {
        using value_type = T;

        static constexpr std::size_t dimensions = N;

        Vector<N, T> start;
        Vector<N, T> end;

        /// The corner with the smaller of each element of start and end.
        [[nodiscard]] constexpr Vector<N, T> min() const noexcept {
            Vector<N, T> out;
            for (std::size_t i = 0; i < N; ++i) {
                out[i] = std::min(start[i], end[i]);
            }
            return out;
        }

        /// The corner with the larger of each element of start and end.
        [[nodiscard]] constexpr Vector<N, T> max() const noexcept {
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

        /// Replace the box with the smallest one containing it moved by
        /// `matrix` (see Transform.hpp), with start the smaller corner and
        /// end the larger.  This is the box exactly when `matrix` keeps the
        /// axes aligned, as translations, scales, mirrors and quarter turns do;
        /// otherwise it also takes in some space the box does not reach.
        constexpr void transform(const Matrix<N + 1, N + 1, T>& matrix) noexcept {
            Vector<N, T> low = transformPoint(matrix, start);
            Vector<N, T> high = low;
            for (std::size_t corner = 1; corner < (std::size_t{1} << N); ++corner) {
                Vector<N, T> point;
                for (std::size_t i = 0; i < N; ++i) {
                    point[i] = ((corner >> i) & 1) != 0 ? end[i] : start[i];
                }
                point = transformPoint(matrix, point);
                for (std::size_t i = 0; i < N; ++i) {
                    low[i] = std::min(low[i], point[i]);
                    high[i] = std::max(high[i], point[i]);
                }
            }
            start = low;
            end = high;
        }

        /// The smallest box containing this one moved by `matrix`, as
        /// transform() leaves it.
        [[nodiscard]] constexpr Box transformed(const Matrix<N + 1, N + 1, T>& matrix) const noexcept {
            Box out = *this;
            out.transform(matrix);
            return out;
        }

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

        friend constexpr bool operator==(const Box&, const Box&) noexcept = default;
    };

    using Box2f = Box<2, float>;
    using Box2d = Box<2, double>;
    using Box3f = Box<3, float>;
    using Box3d = Box<3, double>;

}  // namespace kicad::geometry
