/// @file
/// A rigid transformation of the plane: a rotation followed by a translation,
/// as KiCad files place things with `(at X Y [ANGLE])`.
#pragma once

#include <optional>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// `(at X Y [ANGLE])`: a rotation by `angle` about the origin, then a move
    /// to `position`.  The angle is held in the unit the file stores it in
    /// (degrees, or tenths of a degree for symbol-library text); a file that
    /// leaves it out gives zero degrees.  A positive angle turns the x axis
    /// away from the y axis, which is anticlockwise on screen since y grows
    /// downward (see placementRotationMatrix()).
    struct RigidTransform {
        RigidTransform()
        : position()
        , angle()
        {}
        /// A rotation by `a`, then a move to `p`.
        RigidTransform(const Point2d& p, const Angled& a = Angled(0.0, AngleUnit::Degrees))
        : position(p)
        , angle(a)
        {}
        
        RigidTransform(const RigidTransform& other) = default;
        RigidTransform(RigidTransform&& other) = default;
        
        RigidTransform& operator=(const RigidTransform& other) = default;
        RigidTransform& operator=(RigidTransform&& other) = default;
        
        Point2d position;  ///< Where the origin goes.
        Angled angle;      ///< How far it turns.

        /// The transform as a homogeneous matrix (see Transform.hpp).
        [[nodiscard]] Matrix3x3d matrix() const noexcept {
            const Matrix3x3d move = translationMatrix(position);
            return move * placementRotationMatrix(angle);
        }
        
        /// The inverse of matrix(): the move back, then the turn back.
        [[nodiscard]] Matrix3x3d inverseMatrix() const noexcept {
            const Matrix3x3d move = translationMatrix(-position);
            return placementRotationMatrix(-angle) * move;
        }
        
        friend bool operator==(const RigidTransform&, const RigidTransform&) = default;
    };

}  // namespace qicad::geo
