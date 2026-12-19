/// @file
/// A similarity-like transformation of the plane: a scale on each axis, then a
/// rotation, then a translation, as a footprint's `(transform (translate X Y)
/// (rotate DEGREES) (scale SX SY))` places it.
#pragma once

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {
    /// A scale, then a rotation about the origin, then a move: what places a footprint.
    struct SimilarityTransform {
        SimilarityTransform()
        : position()
        , angle()
        , scale(1.0, 1.0)
        {}
        /// A scale by `s`, a rotation by `a`, then a move to `p`.
        SimilarityTransform(const Point2d& p, const Angled& a = Angled(0.0, AngleUnit::Degrees), const Vector2d& s = {1.0, 1.0})
        : position(p)
        , angle(a)
        , scale(s)
        {}
        
        SimilarityTransform(const SimilarityTransform& other) = default;
        SimilarityTransform(SimilarityTransform&& other) = default;
        
        SimilarityTransform& operator=(const SimilarityTransform& other) = default;
        SimilarityTransform& operator=(SimilarityTransform&& other) = default;
        
        Point2d position;  ///< Where the origin goes.
        Angled angle;      ///< How far it turns.
        Vector2d scale;    ///< How much it stretches, along x and along y.

        /// The transform as a homogeneous matrix (see Transform.hpp).
        [[nodiscard]] Matrix3x3d matrix() const noexcept {
            const Matrix3x3d translate = translationMatrix(position);
            const Matrix3x3d translateRotate = translate * placementRotationMatrix(angle);
            return translateRotate * scaleMatrix(scale);
        }
        
        /// The inverse of matrix().
        [[nodiscard]] Matrix3x3d inverseMatrix() const noexcept {
            const Matrix3x3d translate = translationMatrix(-position);
            const Matrix3x3d translateRotate = placementRotationMatrix(-angle) * translate;
            return scaleMatrix(1.0 / scale) * translateRotate;
        }
        
        friend bool operator==(const SimilarityTransform&, const SimilarityTransform&) = default;
    };

}  // namespace qicad::geo
