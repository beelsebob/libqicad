// A boundary representation of a shape in the plane: closed loops of lines,
// circular arcs, elliptical arcs and cubic Béziers, templated on the type their
// points' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <variant>
#include <vector>

#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad::geometry {

    /// A shape in the plane bounded by `loops`, its points' elements stored as
    /// `T`.  Each loop is a run of edges, each starting where the one before
    /// it ends and the last ending where the first starts.  Loops turning from
    /// the x axis toward the y axis add area and loops turning the other way
    /// take it away, so an outline with holes is an outer loop one way round
    /// and its holes the other.
    template <std::floating_point T>
    struct BRep {
        using value_type = T;

        static constexpr std::size_t dimensions = 2;

        /// One piece of a loop's boundary.
        using Edge = std::variant<Line<2, T>, Arc<T>, EllipseArc<T>, Bezier<2, T>>;

        /// A closed run of edges.
        struct Loop {
            std::vector<Edge> edges;

            /// The area enclosed, positive when the loop turns from the x axis
            /// toward the y axis and negative the other way, as
            /// Polygon::signedArea() gives it.  This is exact for every kind of
            /// edge, but means little for a loop that isn't closed().
            [[nodiscard]] T signedArea() const noexcept {
                T twice{};
                for (const auto& edge : edges) {
                    twice += std::visit([](const auto& e) { return BRep::twiceSweptArea(e); }, edge);
                }
                return twice / 2;
            }

            /// Whether each edge starts within `tolerance` of where the one
            /// before it ends, the first following on from the last.  A loop
            /// with no edges is closed.
            [[nodiscard]] bool closed(T tolerance = T{}) const noexcept {
                for (std::size_t i = 0; i < edges.size(); ++i) {
                    const auto gap = startPoint(edges[i]) - endPoint(edges[(i + edges.size() - 1) % edges.size()]);
                    if (gap.magnitude() > tolerance) {
                        return false;
                    }
                }
                return true;
            }

            friend bool operator==(const Loop&, const Loop&) = default;
        };

        std::vector<Loop> loops;

        /// Where `edge` starts.
        [[nodiscard]] static Vector<2, T> startPoint(const Edge& edge) noexcept {
            return std::visit(
                [](const auto& e) -> Vector<2, T> {
                    if constexpr (requires { e.startPoint(); }) {
                        return e.startPoint();
                    } else {
                        return e.start;
                    }
                },
                edge);
        }

        /// Where `edge` ends.
        [[nodiscard]] static Vector<2, T> endPoint(const Edge& edge) noexcept {
            return std::visit(
                [](const auto& e) -> Vector<2, T> {
                    if constexpr (requires { e.endPoint(); }) {
                        return e.endPoint();
                    } else {
                        return e.end;
                    }
                },
                edge);
        }

        /// The area enclosed by every loop together, each counted with its
        /// sign (see Loop::signedArea()).
        [[nodiscard]] T signedArea() const noexcept {
            T out{};
            for (const auto& loop : loops) {
                out += loop.signedArea();
            }
            return out;
        }

        /// Whether every loop is closed (see Loop::closed()).
        [[nodiscard]] bool closed(T tolerance = T{}) const noexcept {
            return std::ranges::all_of(loops, [&](const Loop& loop) { return loop.closed(tolerance); });
        }

        /// The smallest box containing every edge, with start the smaller
        /// corner and end the larger.  A shape with no edges gives the empty
        /// box at the origin.
        [[nodiscard]] Box<2, T> boundingBox() const noexcept {
            Box<2, T> out{};
            bool first = true;
            for (const auto& loop : loops) {
                for (const auto& edge : loop.edges) {
                    const Box<2, T> box = std::visit([](const auto& e) { return Box<2, T>{e.boundingBox()}; }, edge);
                    if (first) {
                        out = {box.min(), box.max()};
                        first = false;
                        continue;
                    }
                    for (std::size_t i = 0; i < 2; ++i) {
                        out.start[i] = std::min(out.start[i], box.min()[i]);
                        out.end[i] = std::max(out.end[i], box.max()[i]);
                    }
                }
            }
            return out;
        }

        /// Move every edge by `matrix` (see Transform.hpp).  Circular arcs
        /// become elliptical arcs, as Arc::transformed() gives them, since
        /// most transforms don't keep them circular.  A transform that
        /// mirrors reverses the turn of every loop, and so the sign of
        /// signedArea().
        void transform(const Matrix<3, 3, T>& matrix) noexcept {
            for (auto& loop : loops) {
                for (auto& edge : loop.edges) {
                    edge = std::visit([&](const auto& e) -> Edge { return e.transformed(matrix); }, edge);
                }
            }
        }

        /// This shape with every edge moved by `matrix`, as transform()
        /// leaves it.
        [[nodiscard]] BRep transformed(const Matrix<3, 3, T>& matrix) const {
            BRep out = *this;
            out.transform(matrix);
            return out;
        }

        friend bool operator==(const BRep&, const BRep&) = default;

    private:
        [[nodiscard]] static T cross(const Vector<2, T>& a, const Vector<2, T>& b) noexcept { return a.x() * b.y() - b.x() * a.y(); }

        // Twice the area swept from the origin along each edge: the integral
        // of x dy - y dx, which summed round a closed loop is twice the area
        // it encloses.

        [[nodiscard]] static T twiceSweptArea(const Line<2, T>& line) noexcept { return cross(line.start, line.end); }

        [[nodiscard]] static T twiceSweptArea(const Arc<T>& arc) noexcept { return twiceSweptArea(arc.ellipseArc()); }

        // With the point at q(θ) about the centre c, p × p' = c × q' + q × q',
        // and q × q' is the constant product of the radii.
        [[nodiscard]] static T twiceSweptArea(const EllipseArc<T>& arc) noexcept {
            return cross(arc.center, arc.endPoint() - arc.startPoint()) + arc.radii.x() * arc.radii.y() * arc.sweep.radians();
        }

        // p × p' is a polynomial of degree five in t, which three-point
        // Gauss–Legendre quadrature integrates exactly.
        [[nodiscard]] static T twiceSweptArea(const Bezier<2, T>& curve) noexcept {
            const auto derivative = [&](T t) {
                const T u = 1 - t;
                return ((curve.control1 - curve.start) * (u * u) + (curve.control2 - curve.control1) * (2 * u * t) + (curve.end - curve.control2) * (t * t)) * T{3};
            };
            const T offset = std::sqrt(T{15}) / 10;
            const T nodes[] = {T{0.5} - offset, T{0.5}, T{0.5} + offset};
            const T weights[] = {T{5} / 18, T{8} / 18, T{5} / 18};
            T out{};
            for (std::size_t i = 0; i < 3; ++i) {
                out += weights[i] * cross(curve.pointAt(nodes[i]), derivative(nodes[i]));
            }
            return out;
        }
    };

    using BRep2f = BRep<float>;
    using BRep2d = BRep<double>;

}  // namespace kicad::geometry
