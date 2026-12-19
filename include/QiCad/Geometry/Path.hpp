/// @file
/// An open run of edges in the plane: the lines, circular arcs, elliptical
/// arcs and cubic Béziers a BRep's loops are made of, but with ends of its own
/// rather than bounding a region, for drawing as a stroke.
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/StrokeStyle.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// A run of `edges`, each starting where the one before it ends, from the
    /// first edge's start to the last edge's end, its points' elements stored
    /// as `T`.  Unlike a BRep's loop it encloses nothing: stroked, it has two
    /// ends, even when the last edge ends where the first starts.
    template <std::floating_point T>
    struct Path {
        using value_type = T;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        /// One piece of the run, of the kinds a BRep's loop has.
        using Edge = typename BRep<T>::Edge;

        std::vector<Edge> edges;  ///< Its edges, each starting where the one before ends.

        Path() = default;
        /// The path along `edges_`.
        explicit Path(std::vector<Edge> edges_) : edges(std::move(edges_)) {}

        /// The run of `points` in order, as lines: no edges for fewer than two.
        [[nodiscard]] static Path polyline(const std::vector<Vector<2, T>>& points) {
            Path out;
            for (std::size_t i = 1; i < points.size(); ++i) {
                out.edges.emplace_back(Line<2, T>{points[i - 1], points[i]});
            }
            return out;
        }

        /// Whether it has no edges.
        [[nodiscard]] bool empty() const noexcept {
            return edges.empty();
        }

        /// Where the run starts: the origin when it has no edges.
        [[nodiscard]] Vector<2, T> startPoint() const noexcept {
            return edges.empty() ? Vector<2, T>{} : BRep<T>::startPoint(edges.front());
        }

        /// Where the run ends: the origin when it has no edges.
        [[nodiscard]] Vector<2, T> endPoint() const noexcept {
            return edges.empty() ? Vector<2, T>{} : BRep<T>::endPoint(edges.back());
        }

        /// Whether each edge starts within `tolerance` of where the one
        /// before it ends.  The last edge need not end where the first starts.
        [[nodiscard]] bool connected(T tolerance = T{}) const noexcept {
            for (std::size_t i = 1; i < edges.size(); ++i) {
                if ((BRep<T>::startPoint(edges[i]) - BRep<T>::endPoint(edges[i - 1])).magnitude() > tolerance) {
                    return false;
                }
            }
            return true;
        }

        /// The smallest box containing every edge (its centre line, not its
        /// stroke), with start the smaller corner and end the larger.  A run
        /// with no edges gives the empty box at the origin.
        [[nodiscard]] Box<2, T> boundingBox() const noexcept {
            return typename BRep<T>::Loop{edges}.boundingBox();
        }

        /// This run the other way round: its edges in the opposite order, each
        /// from its end to its start.
        [[nodiscard]] Path reversed() const {
            Path out;
            out.edges.reserve(edges.size());
            for (auto edge = edges.rbegin(); edge != edges.rend(); ++edge) {
                out.edges.push_back(BRep<T>::reversed(*edge));
            }
            return out;
        }

        /// Move every edge by `matrix` (see Transform.hpp), circular arcs
        /// becoming elliptical ones as BRep::transform() leaves them.
        void transform(const Matrix<3, 3, T>& matrix) noexcept {
            for (auto& edge : edges) {
                edge = std::visit([&](const auto& e) -> Edge { return e.transformed(matrix); }, edge);
            }
        }

        /// This run with every edge moved by `matrix`, as transform() leaves it.
        [[nodiscard]] Path transformed(const Matrix<3, 3, T>& matrix) const {
            Path out = *this;
            out.transform(matrix);
            return out;
        }

        /// The region a pen `thickness` wide covers drawn along the run with
        /// round ends and corners, as BRep::stroked() strokes a loop.
        [[nodiscard]] BRep<T> stroked(T thickness, T tolerance = T{}) const {
            StrokeStyle<T> style;
            style.cap = StrokeStyle<T>::Cap::round;
            style.join = StrokeStyle<T>::Join::round;
            return stroked(thickness, style, tolerance);
        }

        /// The region a pen `thickness` wide covers drawn along the run as
        /// `style` says, as BRep::strokedRun() strokes an open run.
        [[nodiscard]] BRep<T> stroked(T thickness, const StrokeStyle<T>& style, T tolerance = T{}) const {
            return BRep<T>::strokedRun(edges, false, thickness, style, tolerance);
        }

        /// The pieces making up the region stroked(thickness, style,
        /// tolerance) gives, not united, as BRep::strokedRunParts() gives
        /// them for an open run, for the same use.
        [[nodiscard]] std::vector<BRep<T>> strokedParts(T thickness, const StrokeStyle<T>& style, T tolerance = T{}) const {
            return BRep<T>::strokedRunParts(edges, false, thickness, style, tolerance);
        }

        friend bool operator==(const Path&, const Path&) = default;
    };

    /// A Path of floats, in 2 dimensions.
    using Path2f = Path<float>;
    /// A Path of doubles, in 2 dimensions.
    using Path2d = Path<double>;

}  // namespace qicad::geo
