/// @file
/// An axis-aligned box with rounded corners, templated on its dimensionality
/// and the type its corners' elements are stored as, like Box.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <numbers>
#include <type_traits>
#include <utility>

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// The `N`-dimensional axis-aligned `box` with its corners, and in three
    /// or more dimensions its edges, rounded off to `radius`, its elements
    /// stored as `T`.  It is every point within the rounding radius of the
    /// box shrunk by that radius on every side, so a radius of zero leaves the
    /// box as it is.  The rounding radius is `radius` limited to half the
    /// box's smallest extent, so a radius too large for the box makes its
    /// narrowest sides fully round.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    struct RoundBox {
        using value_type = T;
        /// The type areas are computed in (see Vector).
        using Real = typename Vector<N, T>::Real;

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        Box<N, T> box;  ///< The box, its corners square.
        T radius{};     ///< The radius of its corners.

        /// The radius the corners are rounded to: `radius`, at least zero and
        /// at most half the box's smallest extent.
        [[nodiscard]] constexpr T roundingRadius() const noexcept {
            const Vector<N, T> extent = box.size();
            T out = std::max(radius, T{});
            for (std::size_t i = 0; i < N; ++i) {
                out = std::min(out, static_cast<T>(extent[i] / 2));
            }
            return out;
        }

        /// The box shrunk by roundingRadius() on every side, whose points the
        /// rounded corners are centred on, with start the smaller corner and
        /// end the larger.
        [[nodiscard]] constexpr Box<N, T> innerBox() const noexcept {
            const T r = roundingRadius();
            return {box.min() + Vector<N, T>(r), box.max() - Vector<N, T>(r)};
        }

        /// The smallest box containing this one: the box itself, corners as
        /// given.
        [[nodiscard]] constexpr Box<N, T> boundingBox() const noexcept { return box; }

        /// Whether `point` lies inside the rounded box or on its boundary.
        [[nodiscard]] bool contains(const Vector<N, T>& point) const noexcept {
            const Box<N, T> inner = innerBox();
            Real distance{};
            for (std::size_t i = 0; i < N; ++i) {
                const Real outside = std::max(
                    {static_cast<Real>(inner.start[i]) - static_cast<Real>(point[i]), static_cast<Real>(point[i]) - static_cast<Real>(inner.end[i]), Real{}});
                distance += outside * outside;
            }
            const Real r = roundingRadius();
            return distance <= r * r;
        }

        /// The area enclosed: the box's, less the parts of each corner the
        /// rounding cuts away.
        [[nodiscard]] Real area() const noexcept
            requires(N == 2)
        {
            const Vector<2, T> extent = box.size();
            const Real r = roundingRadius();
            return static_cast<Real>(extent.x()) * static_cast<Real>(extent.y()) - (4 - std::numbers::pi_v<Real>)*r * r;
        }

        /// The outline as a single loop turning from the x axis toward the y
        /// axis, starting along the side at the smallest y: sides as lines and
        /// corners as quarter arcs, leaving out any of either with no length.
        /// Transform the result to move the rounded box in ways that don't
        /// keep it axis-aligned.
        [[nodiscard]] BRep<T> brep() const
            requires(N == 2 && std::floating_point<T>)
        {
            const T r = roundingRadius();
            const Box<2, T> inner = innerBox();
            const Vector<2, T> low = box.min();
            const Vector<2, T> high = box.max();
            typename BRep<T>::Loop loop;
            const auto side = [&](const Vector<2, T>& from, const Vector<2, T>& to) {
                if (from != to) {
                    loop.edges.emplace_back(Line<2, T>{from, to});
                }
            };
            const auto corner = [&](const Vector<2, T>& center, T startDegrees) {
                if (r > T{}) {
                    loop.edges.emplace_back(Arc<T>{center, r, Angle<T>::degrees(startDegrees), Angle<T>::degrees(T{90})});
                }
            };
            side({inner.start.x(), low.y()}, {inner.end.x(), low.y()});
            corner({inner.end.x(), inner.start.y()}, T{-90});
            side({high.x(), inner.start.y()}, {high.x(), inner.end.y()});
            corner({inner.end.x(), inner.end.y()}, T{0});
            side({inner.end.x(), high.y()}, {inner.start.x(), high.y()});
            corner({inner.start.x(), inner.end.y()}, T{90});
            side({low.x(), inner.end.y()}, {low.x(), inner.start.y()});
            corner({inner.start.x(), inner.start.y()}, T{180});
            return {{std::move(loop)}};
        }

        /// The frame within `thickness / 2` of the outline, exactly: outside,
        /// the box grown by that much with its corners rounded that much
        /// more, and inside, if the box is wider than the stroke, the box
        /// shrunk by that much with its corners rounded that much less, down
        /// to square, turning the other way.  A thickness of zero or less
        /// gives an empty shape.
        [[nodiscard]] BRep<T> strokeBrep(T thickness) const
            requires(N == 2 && std::floating_point<T>)
        {
            const T h = thickness / 2;
            if (!(h > T{})) {
                return {};
            }
            const T r = roundingRadius();
            const Vector<2, T> low = box.min();
            const Vector<2, T> high = box.max();
            BRep<T> out = RoundBox{{low - Vector<2, T>(h), high + Vector<2, T>(h)}, r + h}.brep();
            if (high.x() - low.x() > 2 * h && high.y() - low.y() > 2 * h) {
                out.loops.push_back(RoundBox{{low + Vector<2, T>(h), high - Vector<2, T>(h)}, std::max(r - h, T{})}.brep().loops.front().reversed());
            }
            return out;
        }

        /// The rounded box grown by `amount`, exactly: its sides moved out
        /// that much and its corners rounded that much more.  A negative
        /// `amount` shrinks it instead, its sides moved in by `-amount` and
        /// its corners rounded that much less, down to square.  Shrinking it
        /// until a side vanishes gives an empty shape.
        [[nodiscard]] BRep<T> expandedBrep(T amount) const
            requires(N == 2 && std::floating_point<T>)
        {
            const Vector<2, T> low = box.min() - Vector<2, T>(amount);
            const Vector<2, T> high = box.max() + Vector<2, T>(amount);
            if (!(high.x() > low.x() && high.y() > low.y())) {
                return {};
            }
            return RoundBox{{low, high}, std::max(roundingRadius() + amount, T{})}.brep();
        }

        friend constexpr bool operator==(const RoundBox&, const RoundBox&) noexcept = default;
    };

    /// A RoundBox of floats, in 2 dimensions.
    using RoundBox2f = RoundBox<2, float>;
    /// A RoundBox of doubles, in 2 dimensions.
    using RoundBox2d = RoundBox<2, double>;
    /// A RoundBox of floats, in 3 dimensions.
    using RoundBox3f = RoundBox<3, float>;
    /// A RoundBox of doubles, in 3 dimensions.
    using RoundBox3d = RoundBox<3, double>;

}  // namespace qicad::geo
