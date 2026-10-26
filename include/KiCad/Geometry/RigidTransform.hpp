// A rigid transformation of the plane: a rotation followed by a translation,
// as KiCad files place things with `(at X Y [ANGLE])`.
#pragma once

#include <optional>

#include "KiCad/Geometry/Angle.hpp"
#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad::geometry {

    /// `(at X Y [ANGLE])`: a rotation by `angle` about the origin, then a move
    /// to `position`.  The angle is held in the unit the file stores it in
    /// (degrees, or tenths of a degree for symbol-library text), and is absent
    /// when the file leaves it out.  A positive angle turns the x axis toward
    /// the y axis, which is clockwise on screen since y grows downward.
    struct RigidTransform {
        Point2d position;
        std::optional<Angled> angle;

        /// The transform as a homogeneous matrix (see Transform.hpp), taking a
        /// missing angle as zero.
        [[nodiscard]] Matrix3x3d matrix() const noexcept {
            const Matrix3x3d move = translationMatrix(position);
            return angle ? move * rotationMatrix(*angle) : move;
        }

        friend bool operator==(const RigidTransform&, const RigidTransform&) = default;
    };

}  // namespace kicad::geometry
