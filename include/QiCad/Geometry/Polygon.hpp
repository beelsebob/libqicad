/// @file
/// A closed polygon in the plane, templated on the type its points' elements
/// are stored as, like Vector.
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// A closed outline in the plane: `points` in order, the last joined back
    /// to the first, their elements stored as `T`.
    template <class T>
        requires(std::is_arithmetic_v<T>)
    struct Polygon {
        using value_type = T;
        /// The type areas are computed in (see Vector).
        using Real = typename Vector<2, T>::Real;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        std::vector<Vector<2, T>> points;  ///< Its corners, the last joined to the first.

        /// The area enclosed, positive when the points turn from the x axis
        /// toward the y axis (clockwise as displayed, where y grows downward)
        /// and negative the other way.  Fewer than three points enclose none.
        [[nodiscard]] Real signedArea() const noexcept {
            Real twice{};
            for (std::size_t i = 0; i < points.size(); ++i) {
                const auto& a = points[i];
                const auto& b = points[(i + 1) % points.size()];
                twice += static_cast<Real>(a.x()) * static_cast<Real>(b.y()) - static_cast<Real>(b.x()) * static_cast<Real>(a.y());
            }
            return twice / 2;
        }

        /// The smallest box containing every point, with start the smaller
        /// corner and end the larger.  A polygon with no points gives the
        /// empty box at the origin.
        [[nodiscard]] Box<2, T> boundingBox() const noexcept {
            if (points.empty()) {
                return {};
            }
            Box<2, T> out{points.front(), points.front()};
            for (const auto& point : points) {
                for (std::size_t i = 0; i < 2; ++i) {
                    out.start[i] = std::min(out.start[i], point[i]);
                    out.end[i] = std::max(out.end[i], point[i]);
                }
            }
            return out;
        }

        /// Move every point by `matrix` (see Transform.hpp).  A transform
        /// that mirrors reverses the turn of the points, and so the sign of
        /// signedArea().
        void transform(const Matrix<3, 3, T>& matrix) noexcept {
            for (auto& point : points) {
                point = transformPoint(matrix, point);
            }
        }

        /// This polygon with every point moved by `matrix`.
        [[nodiscard]] Polygon transformed(const Matrix<3, 3, T>& matrix) const {
            Polygon out = *this;
            out.transform(matrix);
            return out;
        }

        /// The outline as a single loop of lines from each point to the next,
        /// the last back to the first, turning as the points do.
        [[nodiscard]] auto brep() const
            requires(std::floating_point<T>)
        {
            typename BRep<T>::Loop loop;
            for (std::size_t i = 0; i < points.size(); ++i) {
                loop.edges.emplace_back(Line<2, T>{points[i], points[(i + 1) % points.size()]});
            }
            return BRep<T>{{std::move(loop)}};
        }

        /// The region within `thickness / 2` of the outline, its corners
        /// rounded: the union of a capsule along each side (see
        /// BRep::stroked()).  A single point gives a disc.
        [[nodiscard]] auto strokeBrep(T thickness) const
            requires(std::floating_point<T>)
        {
            return brep().stroked(thickness);
        }

        /// The region within `amount` of the polygon, its corners rounded,
        /// or with the points within `-amount` of its outline taken away
        /// when that's negative (see BRep::expanded()).  The points may turn
        /// either way; the result's outer loops turn from the x axis toward
        /// the y axis.
        [[nodiscard]] auto expandedBrep(T amount) const
            requires(std::floating_point<T>)
        {
            return brep().expanded(amount);
        }

        friend bool operator==(const Polygon&, const Polygon&) = default;
    };

    /// A Polygon of floats, in 2 dimensions.
    using Polygon2f = Polygon<float>;
    /// A Polygon of doubles, in 2 dimensions.
    using Polygon2d = Polygon<double>;

}  // namespace qicad::geo
