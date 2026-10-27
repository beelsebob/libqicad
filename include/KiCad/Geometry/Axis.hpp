// An infinite straight line in the plane, as an axis to mirror across.
#pragma once

#include <cmath>

#include "KiCad/Geometry/Angle.hpp"
#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad::geometry {

    /// The infinite line through `point` along `direction`, which need not be
    /// of length 1.  A zero direction makes no line: reflection() is then the
    /// identity.
    struct Axis {
        Point2d point;
        Vector2d direction{0.0, 1.0};

        /// The x axis and the y axis, through the origin.
        static const Axis X;
        static const Axis Y;

        /// The line parallel to the x axis through `point`.
        [[nodiscard]] static constexpr Axis horizontal(const Point2d& point) noexcept { return {point, Vector2d{1.0, 0.0}}; }

        /// The line parallel to the y axis through `point`.
        [[nodiscard]] static constexpr Axis vertical(const Point2d& point) noexcept { return {point, Vector2d{0.0, 1.0}}; }

        /// The angle of `direction`, turning from the x axis toward the y axis.
        [[nodiscard]] Angled angle() const noexcept { return Angled::radians(std::atan2(direction.y(), direction.x())); }

        /// The transform that reflects across the line.
        [[nodiscard]] constexpr Matrix3x3d reflection() const noexcept {
            return aboutPoint(reflectionMatrix(Vector2d{-direction.y(), direction.x()}), point);
        }

        friend constexpr bool operator==(const Axis&, const Axis&) noexcept = default;
    };

    inline constexpr Axis Axis::X{Point2d{}, Vector2d{1.0, 0.0}};
    inline constexpr Axis Axis::Y{Point2d{}, Vector2d{0.0, 1.0}};

}  // namespace kicad::geometry

namespace kicad {

    using geometry::Axis;

}  // namespace kicad
