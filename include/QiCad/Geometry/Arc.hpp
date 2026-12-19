/// @file
/// A circular arc in the plane, templated on the type its centre's elements and
/// radius are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <numbers>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Forward.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The part of the circle of `radius` about `center` swept from the
    /// direction `start` through `sweep`, stored as `T`.  Directions turn
    /// from the x axis toward the y axis, and a negative sweep turns the
    /// other way.
    template <std::floating_point T>
    struct Arc {
        using value_type = T;
        /// The type lengths are computed in (see Vector).
        using Real = typename Vector<2, T>::Real;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        Vector<2, T> center;  ///< The centre of its circle.
        T radius{};           ///< The radius of its circle.
        Angle<T> start;       ///< The direction from the centre it starts at.
        Angle<T> sweep;       ///< How far round it goes, and which way.

        /// The whole circle the arc is part of.
        [[nodiscard]] constexpr Circle<T> circle() const noexcept { return {center, radius}; }

        /// The direction the arc ends at, `start + sweep`.
        [[nodiscard]] constexpr Angle<T> end() const noexcept { return start + sweep; }

        /// The point at the direction `angle` from the centre, on the arc or
        /// not.
        [[nodiscard]] Vector<2, T> pointAt(const Angle<T>& angle) const noexcept { return circle().pointAt(angle); }

        /// The point it starts at.
        [[nodiscard]] Vector<2, T> startPoint() const noexcept { return pointAt(start); }

        /// The point halfway along the arc.
        [[nodiscard]] Vector<2, T> midPoint() const noexcept { return pointAt(start + sweep / T{2}); }

        /// The point it ends at.
        [[nodiscard]] Vector<2, T> endPoint() const noexcept { return pointAt(end()); }

        /// The distance along the arc.
        [[nodiscard]] Real length() const noexcept { return std::abs(sweep.radians()) * radius; }

        /// The smallest box containing the arc, with start the smaller corner
        /// and end the larger.
        [[nodiscard]] Box<2, T> boundingBox() const noexcept {
            const Vector<2, T> first = startPoint();
            Box<2, T> out{first, first};
            const auto include = [&](const Vector<2, T>& point) {
                for (std::size_t i = 0; i < 2; ++i) {
                    out.start[i] = std::min(out.start[i], point[i]);
                    out.end[i] = std::max(out.end[i], point[i]);
                }
            };
            include(endPoint());
            const T from = start.radians();
            const T through = sweep.radians();
            // The circle's extremes, at each quarter turn the arc sweeps
            // through, lie a radius from the centre along an axis.
            constexpr T along[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
            for (int quarter = 0; quarter < 4; ++quarter) {
                const T angle = static_cast<T>(quarter) * std::numbers::pi_v<T> / 2;
                if (detail::withinSweep(angle, from, through)) {
                    const auto& direction = along[quarter];
                    include(center + Vector<2, T>(direction[0], direction[1]) * radius);
                }
            }
            return out;
        }

        /// The arc as an EllipseArc, its radii both `radius`, its rotation
        /// zero, and its parameters the arc's directions.
        [[nodiscard]] constexpr EllipseArc<T> ellipseArc() const noexcept { return {center, Vector<2, T>(radius), Angle<T>::degrees(T{}), start, sweep}; }

        /// The elliptical arc this arc becomes when moved by `matrix` (see
        /// Transform.hpp), as EllipseArc::transform() leaves it.  An arc stays
        /// circular only under translations, rotations, mirrors and even
        /// scales, so there is no transform() that changes the arc in place.
        [[nodiscard]] EllipseArc<T> transformed(const Matrix<3, 3, T>& matrix) const noexcept { return ellipseArc().transformed(matrix); }

        /// The region within `thickness / 2` of the arc, its ends rounded
        /// (see BRep::stroke()).
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto strokeBrep(T thickness) const { return BRep<T>::stroke(*this, thickness); }

        /// The region within `amount` of the arc: its stroke twice that
        /// thick (see strokeBrep()).  An arc has no inside to shrink, so an
        /// amount of zero or less gives an empty shape.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto expandedBrep(T amount) const { return strokeBrep(2 * amount); }

        friend constexpr bool operator==(const Arc&, const Arc&) noexcept = default;
    };

    /// A Arc of floats, in 2 dimensions.
    using Arc2f = Arc<float>;
    /// A Arc of doubles, in 2 dimensions.
    using Arc2d = Arc<double>;

}  // namespace qicad::geo
