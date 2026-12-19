/// @file
/// A cubic Bézier curve, templated on its dimensionality and the type its
/// points' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Forward.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The `N`-dimensional cubic Bézier curve from `start` to `end`, pulled
    /// toward `control1` and then `control2`, its points' elements stored as
    /// `T`.
    template <std::size_t N, std::floating_point T>
        requires(N >= 1)
    struct Bezier {
        using value_type = T;

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        Vector<N, T> start;     ///< The point it starts at.
        Vector<N, T> control1;  ///< Its first control point.
        Vector<N, T> control2;  ///< Its second control point.
        Vector<N, T> end;       ///< The point it ends at.

        /// The point at `t` along the curve: start at 0 and end at 1.
        [[nodiscard]] constexpr Vector<N, T> pointAt(T t) const noexcept {
            const T u = 1 - t;
            return start * (u * u * u) + control1 * (3 * u * u * t) + control2 * (3 * u * t * t) + end * (t * t * t);
        }

        /// The stretch of the curve from `t0` to `t1` along it, as a curve of
        /// its own, exactly: its points the curve's blossoms there, so that it
        /// runs from the point at `t0` to the point at `t1`, backward if `t1`
        /// is less, and its own parameter is the curve's mapped from 0 to 1.
        [[nodiscard]] constexpr Bezier piece(T t0, T t1) const noexcept {
            // The blossom of the curve at (a, b, c).
            const auto blossom = [&](T a, T b, T c) {
                const auto lerp = [](const Vector<N, T>& p, const Vector<N, T>& q, T t) { return p + (q - p) * t; };
                const Vector<N, T> p01 = lerp(start, control1, a);
                const Vector<N, T> p12 = lerp(control1, control2, a);
                const Vector<N, T> p23 = lerp(control2, end, a);
                return lerp(lerp(p01, p12, b), lerp(p12, p23, b), c);
            };
            return Bezier{blossom(t0, t0, t0), blossom(t0, t0, t1), blossom(t0, t1, t1), blossom(t1, t1, t1)};
        }

        /// The smallest box containing the curve, with start the smaller
        /// corner and end the larger.  This is usually smaller than the box
        /// around the four points, which the curve need not reach.
        [[nodiscard]] Box<N, T> boundingBox() const noexcept {
            Box<N, T> out{start, start};
            const auto include = [&](const Vector<N, T>& point) {
                for (std::size_t i = 0; i < N; ++i) {
                    out.start[i] = std::min(out.start[i], point[i]);
                    out.end[i] = std::max(out.end[i], point[i]);
                }
            };
            include(end);
            // Along each axis the curve turns back where its derivative,
            // 3(a t^2 + b t + c), is zero.
            const auto includeAt = [&](T t) {
                if (t > T{} && t < T{1}) {
                    include(pointAt(t));
                }
            };
            for (std::size_t i = 0; i < N; ++i) {
                const T a = -start[i] + 3 * control1[i] - 3 * control2[i] + end[i];
                const T b = 2 * (start[i] - 2 * control1[i] + control2[i]);
                const T c = control1[i] - start[i];
                if (a == T{}) {
                    if (b != T{}) {
                        includeAt(-c / b);
                    }
                    continue;
                }
                const T discriminant = b * b - 4 * a * c;
                if (discriminant < T{}) {
                    continue;
                }
                // The roots as q / a and c / q, rather than the textbook
                // (-b ± root) / 2a, which subtracts nearly equal numbers for
                // one of them when a is next to nothing, as rounding leaves
                // it for a curve that's a quadratic along this axis.
                const T q = -(b + std::copysign(std::sqrt(discriminant), b)) / 2;
                if (q != T{}) {
                    includeAt(q / a);
                    includeAt(c / q);
                }
            }
            return out;
        }

        /// Move all four points by `matrix` (see Transform.hpp), which moves
        /// the whole curve exactly.
        constexpr void transform(const Matrix<N + 1, N + 1, T>& matrix) noexcept {
            start = transformPoint(matrix, start);
            control1 = transformPoint(matrix, control1);
            control2 = transformPoint(matrix, control2);
            end = transformPoint(matrix, end);
        }

        /// This curve with all four points moved by `matrix`.
        [[nodiscard]] constexpr Bezier transformed(const Matrix<N + 1, N + 1, T>& matrix) const noexcept {
            Bezier out = *this;
            out.transform(matrix);
            return out;
        }

        /// The region within `thickness / 2` of the curve, its ends rounded
        /// and its sides its exact offsets (see BRep::stroke()); toBeziers()
        /// on the result fits Béziers to those.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto strokeBrep(T thickness) const
            requires(N == 2)
        {
            return BRep<T>::stroke(*this, thickness);
        }

        /// The region within `amount` of the curve: its stroke twice that
        /// thick (see strokeBrep()).  A curve has no inside to shrink, so an
        /// amount of zero or less gives an empty shape.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto expandedBrep(T amount) const
            requires(N == 2)
        {
            return strokeBrep(2 * amount);
        }

        friend constexpr bool operator==(const Bezier&, const Bezier&) noexcept = default;
    };

    /// A Bezier of floats, in 2 dimensions.
    using Bezier2f = Bezier<2, float>;
    /// A Bezier of doubles, in 2 dimensions.
    using Bezier2d = Bezier<2, double>;
    /// A Bezier of floats, in 3 dimensions.
    using Bezier3f = Bezier<3, float>;
    /// A Bezier of doubles, in 3 dimensions.
    using Bezier3d = Bezier<3, double>;

}  // namespace qicad::geo
