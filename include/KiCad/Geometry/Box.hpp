// An axis-aligned box, templated on its dimensionality and the type its
// corners' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cstddef>
#include <type_traits>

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

        friend constexpr bool operator==(const Box&, const Box&) noexcept = default;
    };

    using Box2f = Box<2, float>;
    using Box2d = Box<2, double>;
    using Box3f = Box<3, float>;
    using Box3d = Box<3, double>;

}  // namespace kicad::geometry
