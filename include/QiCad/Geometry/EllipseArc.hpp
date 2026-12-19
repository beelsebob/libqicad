/// @file
/// An elliptical arc in the plane, templated on the type its centre's elements
/// and radii are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <numbers>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    namespace detail {

        /// Whether the direction `angle` lies on the sweep of `sweep` from
        /// `start`, all in radians.  A sweep of a full turn or more takes in
        /// every direction.
        template <std::floating_point T>
        [[nodiscard]] bool withinSweep(T angle, T start, T sweep) noexcept {
            constexpr T turn = 2 * std::numbers::pi_v<T>;
            if (std::abs(sweep) >= turn) {
                return true;
            }
            if (sweep < T{}) {
                start += sweep;
                sweep = -sweep;
            }
            T offset = std::fmod(angle - start, turn);
            if (offset < T{}) {
                offset += turn;
            }
            return offset <= sweep;
        }

    }  // namespace detail

    /// The part of the ellipse about `center` with radius `radii.x()` along
    /// `rotation` and `radii.y()` across it, swept from parameter `start`
    /// through `sweep`, stored as `T`.  Parameters are as Ellipse::pointAt()
    /// takes them, and a negative sweep runs the other way.
    template <std::floating_point T>
    struct EllipseArc {
        using value_type = T;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        Vector<2, T> center;  ///< The ellipse's centre.
        Vector<2, T> radii;   ///< The ellipse's radii, along `rotation` and across it.
        Angle<T> rotation;    ///< The direction of the ellipse's first radius.
        Angle<T> start;       ///< The parameter it starts at.
        Angle<T> sweep;       ///< How far round it goes, and which way.

        /// The whole ellipse the arc is part of.
        [[nodiscard]] constexpr Ellipse<T> ellipse() const noexcept { return {center, radii, rotation}; }

        /// The parameter the arc ends at, `start + sweep`.
        [[nodiscard]] constexpr Angle<T> end() const noexcept { return start + sweep; }

        /// The point at parameter `angle` (see Ellipse::pointAt()), on the arc
        /// or not.
        [[nodiscard]] Vector<2, T> pointAt(const Angle<T>& angle) const noexcept { return ellipse().pointAt(angle); }

        /// The point it starts at.
        [[nodiscard]] Vector<2, T> startPoint() const noexcept { return pointAt(start); }

        /// The point it ends at.
        [[nodiscard]] Vector<2, T> endPoint() const noexcept { return pointAt(end()); }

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
            // The parameters where x, then y, stops growing or shrinking, and
            // the ones half a turn on.
            const T c = rotation.cos();
            const T s = rotation.sin();
            const T turns[] = {std::atan2(-radii.y() * s, radii.x() * c), std::atan2(radii.y() * c, radii.x() * s)};
            const T from = start.radians();
            const T through = sweep.radians();
            for (const T turn : turns) {
                for (const T angle : {turn, turn + std::numbers::pi_v<T>}) {
                    if (detail::withinSweep(angle, from, through)) {
                        include(pointAt(Angle<T>::radians(angle)));
                    }
                }
            }
            return out;
        }

        /// Move the arc by `matrix` (see Transform.hpp).  Any affine transform
        /// takes an elliptical arc to one, so this is always the moved arc;
        /// as with Ellipse::transform() it comes out with radii.x() the larger
        /// radius and both radii positive, with the parameters moved to suit
        /// and the sweep reversed by a matrix that mirrors.  The angles keep
        /// their units.
        void transform(const Matrix<3, 3, T>& matrix) noexcept {
            const auto parts = ellipse().decompose(matrix);
            center = transformPoint(matrix, center);
            radii = {parts.first, std::abs(parts.second)};
            rotation = Angle<T>::radians(parts.outer).to(rotation.unit());
            T from = start.radians() + parts.inner;
            if (parts.second < T{}) {
                from = -from;
                sweep = -sweep;
            }
            start = Angle<T>::radians(from).to(start.unit());
        }

        /// This arc moved by `matrix`, as transform() leaves it.
        [[nodiscard]] EllipseArc transformed(const Matrix<3, 3, T>& matrix) const noexcept {
            EllipseArc out = *this;
            out.transform(matrix);
            return out;
        }

        /// The region within `thickness / 2` of the arc, its ends rounded and
        /// its sides its exact offsets (see BRep::stroke()); toBeziers() on
        /// the result fits Béziers to those.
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

        friend constexpr bool operator==(const EllipseArc&, const EllipseArc&) noexcept = default;
    };

    /// A EllipseArc of floats, in 2 dimensions.
    using EllipseArc2f = EllipseArc<float>;
    /// A EllipseArc of doubles, in 2 dimensions.
    using EllipseArc2d = EllipseArc<double>;

}  // namespace qicad::geo
