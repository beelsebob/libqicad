// Affine transforms as matrices, and applying them to points and directions.
// The functions are also available in the kicad namespace.
//
// An `N`-dimensional transform is an `N + 1`-square homogeneous Matrix whose
// last row is (0, ..., 0, 1): its first `N` columns are where the axes go and
// its last column is where the origin goes.  Transforms therefore compose by
// multiplication, with the rightmost applied first, so `translation * rotation`
// rotates and then translates.  Rotations take an Angle in any unit.
#pragma once

#include <concepts>
#include <cstddef>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    // --- building transforms ----------------------------------------------------

    /// The transform that applies `linear` and then moves by `translation`.
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Matrix<N + 1, N + 1, T> affineMatrix(const Matrix<N, N, T>& linear, const Vector<N, T>& translation = {}) noexcept {
        Matrix<N + 1, N + 1, T> out;
        for (std::size_t x = 0; x < N; ++x) {
            out[x] = Vector<N + 1, T>(linear[x]);
        }
        out[N] = Vector<N + 1, T>(translation, T{1});
        return out;
    }

    /// The transform that moves every point by `offset`.
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Matrix<N + 1, N + 1, T> translationMatrix(const Vector<N, T>& offset) noexcept {
        return affineMatrix(Matrix<N, N, T>::identity(), offset);
    }

    /// The transform that scales each axis by the matching element of
    /// `factors`, about the origin.  A factor of -1 mirrors that axis.
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Matrix<N + 1, N + 1, T> scaleMatrix(const Vector<N, T>& factors) noexcept {
        Matrix<N, N, T> linear;
        for (std::size_t i = 0; i < N; ++i) {
            linear[i, i] = factors[i];
        }
        return affineMatrix(linear);
    }

    /// The `N`-dimensional transform that scales every axis by `factor`, about
    /// the origin: `scaleMatrix<2>(2.0)`.
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Matrix<N + 1, N + 1, T> scaleMatrix(T factor) noexcept {
        return scaleMatrix(Vector<N, T>(factor));
    }

    /// The two-dimensional transform that rotates by `angle` about the origin,
    /// turning the x axis toward the y axis: anticlockwise where y grows
    /// upward, and clockwise as KiCad displays it, where y grows downward.
    template <std::floating_point T>
    [[nodiscard]] Matrix<3, 3, T> rotationMatrix(const Angle<T>& angle) noexcept {
        const T c = angle.cos();
        const T s = angle.sin();
        return affineMatrix(Matrix<2, 2, T>{{c, s}, {-s, c}});
    }

    /// The two-dimensional transform that turns by a KiCad angle about the
    /// origin: anticlockwise as KiCad displays it, where y grows downward, so
    /// the x axis turns away from the y axis.  The files' ordinary rotations
    /// (`at` angles and the like) turn this way.
    template <std::floating_point T>
    [[nodiscard]] Matrix<3, 3, T> placementRotationMatrix(const Angle<T>& angle) noexcept {
        return rotationMatrix(-angle);
    }

    /// The three-dimensional transform that rotates by `angle` about `axis`
    /// through the origin, anticlockwise when looking back along `axis` (the
    /// right-hand rule): about z, x turns toward y.  `axis` need not be of
    /// length 1; a zero axis gives the identity.
    template <std::floating_point T>
    [[nodiscard]] Matrix<4, 4, T> rotationMatrix(const Vector<3, T>& axis, const Angle<T>& angle) noexcept {
        const Vector<3, T> u = axis.normalised();
        if (u == Vector<3, T>()) {
            return Matrix<4, 4, T>::identity();
        }
        const T c = angle.cos();
        const T s = angle.sin();
        const T t = T{1} - c;
        const T x = u.x();
        const T y = u.y();
        const T z = u.z();
        return affineMatrix(Matrix<3, 3, T>{
            {t * x * x + c, t * x * y + s * z, t * x * z - s * y},
            {t * x * y - s * z, t * y * y + c, t * y * z + s * x},
            {t * x * z + s * y, t * y * z - s * x, t * z * z + c},
        });
    }

    /// The transform that reflects across the line (in two dimensions) or plane
    /// (in three) through the origin perpendicular to `normal`, which need not
    /// be of length 1.  A zero normal gives the identity.
    template <std::size_t N, std::floating_point T>
    [[nodiscard]] constexpr Matrix<N + 1, N + 1, T> reflectionMatrix(const Vector<N, T>& normal) noexcept {
        const T lengthSquared = normal.dot(normal);
        Matrix<N, N, T> linear = Matrix<N, N, T>::identity();
        if (lengthSquared != T{}) {
            for (std::size_t x = 0; x < N; ++x) {
                linear[x] -= normal * (T{2} * normal[x] / lengthSquared);
            }
        }
        return affineMatrix(linear);
    }

    /// `transform` carried out about `point` instead of the origin, so
    /// `aboutPoint(rotationMatrix(angle), centre)` rotates about `centre`
    /// and leaves it where it is.
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Matrix<N + 1, N + 1, T> aboutPoint(const Matrix<N + 1, N + 1, T>& transform, const Vector<N, T>& point) noexcept {
        return translationMatrix(point) * transform * translationMatrix(point * T{-1});
    }

    // --- applying transforms ----------------------------------------------------

    /// `point` moved by `transform`, translation included.  The last row of
    /// `transform` is taken to be (0, ..., 0, 1).
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Vector<N, T> transformPoint(const Matrix<N + 1, N + 1, T>& transform, const Vector<N, T>& point) noexcept {
        return (transform * Vector<N + 1, T>(point, T{1})).template first<N>();
    }

    /// `direction` turned and scaled by `transform`, which does not move it:
    /// for offsets and other differences between points.
    template <std::size_t N, class T>
    [[nodiscard]] constexpr Vector<N, T> transformDirection(const Matrix<N + 1, N + 1, T>& transform, const Vector<N, T>& direction) noexcept {
        return (transform * Vector<N + 1, T>(direction, T{})).template first<N>();
    }

}  // namespace qicad::geo

namespace qicad {

    using geo::aboutPoint;
    using geo::affineMatrix;
    using geo::reflectionMatrix;
    using geo::rotationMatrix;
    using geo::placementRotationMatrix;
    using geo::scaleMatrix;
    using geo::transformDirection;
    using geo::transformPoint;
    using geo::translationMatrix;

}  // namespace qicad
