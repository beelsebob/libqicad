/// @file
/// A circle in the plane, templated on the type its centre's elements and
/// radius are stored as, like Vector.
#pragma once

#include <concepts>
#include <cstddef>
#include <numbers>
#include <utility>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/Forward.hpp"
#include "QiCad/Geometry/Inline.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The circle of `radius` about `center`, stored as `T`.
    template <std::floating_point T>
    struct Circle {
        using value_type = T;
        /// The type lengths are computed in (see Vector).
        using Real = typename Vector<2, T>::Real;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        Vector<2, T> center;  ///< Its centre.
        T radius{};           ///< Its radius.

        /// The point at `angle` around the circle from the x axis, turning
        /// toward the y axis.
        QICAD_INLINE [[nodiscard]] Vector<2, T> pointAt(const Angle<T>& angle) const noexcept { return center + Vector<2, T>(angle.cos(), angle.sin()) * radius; }

        /// The distance around the circle.
        [[nodiscard]] constexpr Real circumference() const noexcept { return 2 * std::numbers::pi_v<Real> * radius; }

        /// The area enclosed.
        [[nodiscard]] constexpr Real area() const noexcept { return std::numbers::pi_v<Real> * radius * radius; }

        /// The smallest box containing the circle, with start the smaller
        /// corner and end the larger.
        [[nodiscard]] constexpr Box<2, T> boundingBox() const noexcept {
            const Vector<2, T> extent(radius);
            return {center - extent, center + extent};
        }

        /// The circle as an Ellipse, its radii both `radius` and its rotation
        /// zero.
        [[nodiscard]] constexpr Ellipse<T> ellipse() const noexcept { return {center, Vector<2, T>(radius), Angle<T>::degrees(T{})}; }

        /// Move the circle by `transform`, which keeps it round: the centre
        /// turns about the origin and moves, and the radius is unchanged.
        void transform(const RigidTransform& transform) noexcept { center = Vector<2, T>(transformPoint(transform.matrix(), Vector<2, double>(center))); }

        /// This circle moved by `transform`, as transform() leaves it.
        [[nodiscard]] Circle transformed(const RigidTransform& transform) const noexcept {
            Circle out = *this;
            out.transform(transform);
            return out;
        }

        /// The ellipse this circle becomes when moved by `matrix` (see
        /// Transform.hpp).  A circle stays round only under translations,
        /// rotations, mirrors and even scales; transform() moves the circle in
        /// place by a RigidTransform, which keeps it round.
        [[nodiscard]] Ellipse<T> transformed(const Matrix<3, 3, T>& matrix) const noexcept { return ellipse().transformed(matrix); }

        /// The outline as a single loop of one arc, a full turn from the x axis
        /// toward the y axis.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto brep() const {
            typename BRep<T>::Loop loop;
            loop.edges.emplace_back(Arc<T>{center, radius, Angle<T>::degrees(T{}), Angle<T>::degrees(T{360})});
            return BRep<T>{{std::move(loop)}};
        }

        /// The ring within `thickness / 2` of the circle: an outer circle and,
        /// if the circle is wider than the stroke, an inner one turning the
        /// other way (see BRep::stroke()).
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto strokeBrep(T thickness) const {
            return BRep<T>::stroke(Arc<T>{center, radius, Angle<T>::degrees(T{}), Angle<T>::degrees(T{360})}, thickness);
        }

        /// The disc grown by `amount`, or shrunk by `-amount` when that's
        /// negative, exactly: a circle `amount` larger in radius.  Shrinking
        /// it to nothing gives an empty shape.
        ///
        /// BRep includes this header, so include KiCad/Geometry/BRep.hpp to
        /// call this.
        [[nodiscard]] auto expandedBrep(T amount) const {
            if (!(radius + amount > T{})) {
                return BRep<T>{};
            }
            return Circle{center, radius + amount}.brep();
        }

        friend constexpr bool operator==(const Circle&, const Circle&) noexcept = default;
    };

    /// A Circle of floats, in 2 dimensions.
    using Circle2f = Circle<float>;
    /// A Circle of doubles, in 2 dimensions.
    using Circle2d = Circle<double>;

}  // namespace qicad::geo
