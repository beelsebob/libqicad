/// @file
/// An ellipse in the plane, templated on the type its centre's elements and
/// radii are stored as, like Vector.
#pragma once

#include <cmath>
#include <concepts>
#include <cstddef>
#include <numbers>
#include <utility>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Forward.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    namespace detail {

        /// The 2 by 2 matrix (`xx xy` over `yx yy`, row by row) written as a
        /// rotation by `outer`, then a scale by `first` along x and `second`
        /// along y, then a rotation by `inner`, applied right to left.  `first`
        /// is never negative and never smaller than the size of `second`, and
        /// `second` is negative when the matrix mirrors.  Angles are radians.
        template <std::floating_point T>
        struct RotateScaleRotate {
            T outer;
            T first;
            T second;
            T inner;
        };

        template <std::floating_point T>
        [[nodiscard]] RotateScaleRotate<T> decompose(T xx, T xy, T yx, T yy) noexcept {
            const T e = (xx + yy) / 2;
            const T f = (xx - yy) / 2;
            const T g = (yx + xy) / 2;
            const T h = (yx - xy) / 2;
            const T q = std::hypot(e, h);
            const T r = std::hypot(f, g);
            const T a1 = std::atan2(g, f);
            const T a2 = std::atan2(h, e);
            return {(a2 + a1) / 2, q + r, q - r, (a2 - a1) / 2};
        }

    }  // namespace detail

    /// The ellipse about `center` with radius `radii.x()` along the direction
    /// `rotation` and `radii.y()` across it, stored as `T`.  Directions turn
    /// from the x axis toward the y axis.
    template <std::floating_point T>
    struct Ellipse {
        using value_type = T;
        /// The type lengths are computed in (see Vector).
        using Real = typename Vector<2, T>::Real;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        Vector<2, T> center;  ///< Its centre.
        Vector<2, T> radii;   ///< Its radii, along `rotation` and across it.
        Angle<T> rotation;    ///< The direction of its first radius.

        /// The point at parameter `angle`: the point at that direction on the
        /// unit circle, scaled by the radii, turned by the rotation and moved
        /// to the centre.  Only on a circle is this the direction from the
        /// centre to the point.
        [[nodiscard]] Vector<2, T> pointAt(const Angle<T>& angle) const noexcept {
            const T along = radii.x() * angle.cos();
            const T across = radii.y() * angle.sin();
            const T c = rotation.cos();
            const T s = rotation.sin();
            return center + Vector<2, T>(along * c - across * s, along * s + across * c);
        }

        /// The area enclosed.
        [[nodiscard]] Real area() const noexcept { return std::numbers::pi_v<Real> * std::abs(radii.x() * radii.y()); }

        /// The smallest box containing the ellipse, with start the smaller
        /// corner and end the larger.
        [[nodiscard]] Box<2, T> boundingBox() const noexcept {
            const T c = rotation.cos();
            const T s = rotation.sin();
            const Vector<2, T> extent(std::hypot(radii.x() * c, radii.y() * s), std::hypot(radii.x() * s, radii.y() * c));
            return {center - extent, center + extent};
        }

        /// Move the ellipse by `matrix` (see Transform.hpp).  Any affine
        /// transform takes an ellipse to an ellipse, so this is always the
        /// moved ellipse; it comes out with radii.x() the larger radius, both
        /// radii positive, and the rotation in its original unit.
        void transform(const Matrix<3, 3, T>& matrix) noexcept {
            const auto parts = decompose(matrix);
            center = transformPoint(matrix, center);
            radii = {parts.first, std::abs(parts.second)};
            rotation = Angle<T>::radians(parts.outer).to(rotation.unit());
        }

        /// This ellipse moved by `matrix`, as transform() leaves it.
        [[nodiscard]] Ellipse transformed(const Matrix<3, 3, T>& matrix) const noexcept {
            Ellipse out = *this;
            out.transform(matrix);
            return out;
        }

        /// The linear part of `matrix` applied after this ellipse's own
        /// scale and rotation, decomposed (see detail::decompose).  Its inner
        /// rotation is what parameters move by when the ellipse is transformed.
        [[nodiscard]] detail::RotateScaleRotate<T> decompose(const Matrix<3, 3, T>& matrix) const noexcept {
            const T c = rotation.cos();
            const T s = rotation.sin();
            // The ellipse's own linear part, rotation times diag(radii).
            const T mxx = c * radii.x(), mxy = -s * radii.y();
            const T myx = s * radii.x(), myy = c * radii.y();
            const T lxx = matrix[0, 0], lxy = matrix[1, 0];
            const T lyx = matrix[0, 1], lyy = matrix[1, 1];
            return detail::decompose(lxx * mxx + lxy * myx, lxx * mxy + lxy * myy, lyx * mxx + lyy * myx, lyx * mxy + lyy * myy);
        }

        /// The outline as a single loop of one elliptical arc, a full turn of
        /// the parameter from zero.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto brep() const {
            typename BRep<T>::Loop loop;
            loop.edges.emplace_back(EllipseArc<T>{center, radii, rotation, Angle<T>::degrees(T{}), Angle<T>::degrees(T{360})});
            return BRep<T>{{std::move(loop)}};
        }

        /// The ring within `thickness / 2` of the ellipse, its sides its
        /// exact offsets (see BRep::stroke()); toBeziers() on the result fits
        /// Béziers to those.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto strokeBrep(T thickness) const {
            return BRep<T>::stroke(EllipseArc<T>{center, radii, rotation, Angle<T>::degrees(T{}), Angle<T>::degrees(T{360})}, thickness);
        }

        /// The region within `amount` of the ellipse, or with the points
        /// within `-amount` of its outline taken away when that's negative,
        /// its sides its exact offsets (see BRep::expanded()); toBeziers() on
        /// the result fits Béziers to those.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto expandedBrep(T amount) const { return brep().expanded(amount); }

        friend constexpr bool operator==(const Ellipse&, const Ellipse&) noexcept = default;
    };

    /// A Ellipse of floats, in 2 dimensions.
    using Ellipse2f = Ellipse<float>;
    /// A Ellipse of doubles, in 2 dimensions.
    using Ellipse2d = Ellipse<double>;

}  // namespace qicad::geo
