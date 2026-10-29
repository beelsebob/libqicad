// A boundary representation of a shape in the plane: closed loops of lines,
// circular arcs, elliptical arcs and cubic Béziers, templated on the type their
// points' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <type_traits>
#include <utility>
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

            /// This loop run the other way round: its edges in the opposite
            /// order, each from its end to its start, so signedArea() changes
            /// sign.
            [[nodiscard]] Loop reversed() const {
                Loop out;
                for (auto edge = edges.rbegin(); edge != edges.rend(); ++edge) {
                    out.edges.push_back(BRep::reversed(*edge));
                }
                return out;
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

        /// The union of this shape and `other`: the region inside either,
        /// with every edge of the result a piece of an edge of one or the
        /// other, so curves stay curves.  Each shape's inside is where its
        /// loops wind round a point a nonzero number of times, so both should
        /// be closed() and neither should cross itself.  Points closer than
        /// `tolerance` count as the same, and a tolerance of zero picks one in
        /// proportion to the shapes' size.  The loops of the result turn the
        /// way those of the inputs do, outer loops from the x axis toward the
        /// y axis when the inputs' do.
        [[nodiscard]] BRep united(const BRep& other, T tolerance = T{}) const { return combined(other, Operation::Union, tolerance); }

        /// The intersection of this shape and `other`: the region inside
        /// both, taken as united() takes the union.
        [[nodiscard]] BRep intersected(const BRep& other, T tolerance = T{}) const { return combined(other, Operation::Intersection, tolerance); }

        /// This shape with `other` taken away: the region inside this shape
        /// and outside `other`, taken as united() takes the union.  Edges of
        /// `other` that bound the result run the other way round from theirs
        /// in `other`, so the result's loops turn as this shape's do.
        [[nodiscard]] BRep subtracted(const BRep& other, T tolerance = T{}) const { return combined(other, Operation::Difference, tolerance); }

        /// The region within `distance` of this shape (a distance of zero or
        /// less gives the shape unchanged): each edge moved `distance`
        /// outward, convex corners joined by circular arcs of radius
        /// `distance` and concave corners left sharp.  Lines and circular
        /// arcs stay exact; elliptical arcs and Béziers become Béziers close
        /// to the true offset, as stroke() makes them.  Outer loops should
        /// turn from the x axis toward the y axis and holes the other way, as
        /// simplified() leaves them, and no loop should cross another or
        /// itself.  Points closer than `tolerance` count as the same, as
        /// united() takes it.
        [[nodiscard]] BRep inflated(T distance, T tolerance = T{}) const {
            if (!(distance > T{})) {
                return *this;
            }
            return offset(distance, tolerance);
        }

        /// The region of this shape farther than `distance` from outside it
        /// (a distance of zero or less gives the shape unchanged): each edge
        /// moved `distance` inward, concave corners becoming circular arcs of
        /// radius `distance` and convex corners staying sharp, so parts
        /// narrower than `2 * distance` vanish.  The shape should be as for
        /// inflated().
        [[nodiscard]] BRep deflated(T distance, T tolerance = T{}) const {
            if (!(distance > T{})) {
                return *this;
            }
            return offset(-distance, tolerance);
        }

        /// This shape deflated and then inflated by `distance`: the parts of
        /// it a disc of that radius can reach while staying inside, so
        /// necks narrower than `2 * distance` are cut, slivers vanish, and
        /// convex corners become circular arcs of radius `distance`.
        [[nodiscard]] BRep opened(T distance, T tolerance = T{}) const { return deflated(distance, tolerance).inflated(distance, tolerance); }

        /// This shape with its loops' crossings resolved: the region where
        /// the loops wind round a point a nonzero number of times, bounded by
        /// loops that don't cross themselves or each other, so that it can
        /// be given to united().  Every edge of the result is a piece of an
        /// edge of this shape, so curves stay curves.  Outer loops turn from
        /// the x axis toward the y axis and holes the other way, whichever
        /// way this shape's loops turn.  Points closer than `tolerance` count
        /// as the same, as united() takes it.
        [[nodiscard]] BRep simplified(T tolerance = T{}) const { return resolved(false, tolerance); }

        /// `edge` run from its end to its start.
        [[nodiscard]] static Edge reversed(const Edge& edge) noexcept {
            return std::visit(
                [](const auto& e) -> Edge {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return Line<2, T>{e.end, e.start};
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return Bezier<2, T>{e.end, e.control2, e.control1, e.start};
                    } else {
                        E out = e;
                        out.start = e.end();
                        out.sweep = -e.sweep;
                        return out;
                    }
                },
                edge);
        }

        /// The region within `thickness / 2` of `edge`: the shape a pen of
        /// that width draws along it, with round ends.  Its loops turn from
        /// the x axis toward the y axis, holes the other way.  Lines and
        /// circular arcs give exact outlines of lines and arcs.  Elliptical
        /// arcs and Béziers have offsets no edge here can follow exactly, so
        /// their sides are Béziers close to the true offset.  Where the edge
        /// bends tighter than `thickness / 2` the offset folds over itself,
        /// and simplified() trims the folds away.  A
        /// thickness of zero or less gives an empty shape.
        [[nodiscard]] static BRep stroke(const Edge& edge, T thickness) {
            const T h = thickness / 2;
            if (!(h > T{})) {
                return {};
            }
            return std::visit(
                [&](const auto& e) -> BRep {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return strokeLine(e, h);
                    } else if constexpr (std::same_as<E, Arc<T>>) {
                        return strokeArc(e, h);
                    } else if constexpr (std::same_as<E, EllipseArc<T>>) {
                        const T sweep = e.sweep.radians();
                        const auto pieces = std::max<std::size_t>(4, static_cast<std::size_t>(std::ceil(std::abs(sweep) * 16 / std::numbers::pi_v<T>)));
                        const auto jet = [&](T s) {
                            return ellipseJet(e, s);
                        };
                        if (std::abs(sweep) >= 2 * std::numbers::pi_v<T>) {
                            return strokeClosedCurve(jet, pieces, h).simplified();
                        }
                        return strokeOpenCurve(jet, pieces, h).simplified();
                    } else {
                        return strokeOpenCurve([&](T t) { return bezierJet(e, t); }, 16, h).simplified();
                    }
                },
                edge);
        }

        /// The region within `thickness / 2` of any edge of this shape, as
        /// stroke() gives it for each edge, joined into one: the outline a pen
        /// of that width draws along every loop, with rounded corners.  Points
        /// closer than `tolerance` count as the same, as united() takes it.
        [[nodiscard]] BRep stroked(T thickness, T tolerance = T{}) const {
            BRep out;
            for (const auto& loop : loops) {
                for (const auto& edge : loop.edges) {
                    out = out.united(stroke(edge, thickness), tolerance);
                }
            }
            return out;
        }

        friend bool operator==(const BRep&, const BRep&) = default;

    private:
        enum class Operation {
            Union,
            Intersection,
            Difference
        };

        // The boolean `operation` of this shape and `other`: each edge is split
        // where it meets the other shape, and each piece kept or dropped by
        // which side of the other shape it lies on.
        [[nodiscard]] BRep combined(const BRep& other, Operation operation, T tolerance) const {
            if (tolerance <= T{}) {
                tolerance = std::max(defaultTolerance(), other.defaultTolerance());
            }

            // Where each edge must be split: where it crosses an edge of the
            // other shape, and where an end of the other's edges touches it.
            const auto splitsA = splitParameters(*this, other, tolerance);
            const auto splitsB = splitParameters(other, *this, tolerance);

            std::vector<Edge> kept;
            const auto keep = [&](const BRep& shape, const auto& splits, const BRep& against, bool first) {
                // Pieces of the subtracted shape bound the result the other way round.
                const bool reverse = operation == Operation::Difference && !first;
                for (std::size_t l = 0; l < shape.loops.size(); ++l) {
                    for (std::size_t e = 0; e < shape.loops[l].edges.size(); ++e) {
                        const Edge& edge = shape.loops[l].edges[e];
                        const auto& at = splits[l][e];
                        for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                            const T mid = (at[i] + at[i + 1]) / 2;
                            const Vector<2, T> point = pointAt(edge, mid);
                            bool wanted = false;
                            if (const auto direction = boundaryDirection(against, point, tolerance)) {
                                // A piece running along the other's boundary
                                // is kept at most once, from the first shape.
                                // Running the same way, the shapes lie on the
                                // same side of it: it bounds their union and
                                // their intersection, not their difference.
                                // Running apart, it bounds only the difference.
                                const bool same = derivativeAt(edge, mid).dot(*direction) > T{};
                                wanted = first && (operation == Operation::Difference ? !same : same);
                            } else {
                                const bool inside = against.winding(point) != 0;
                                wanted = operation == Operation::Union ? !inside : operation == Operation::Intersection ? inside : first != inside;
                            }
                            if (wanted) {
                                const Edge part = piece(edge, at[i], at[i + 1]);
                                kept.push_back(reverse ? reversed(part) : part);
                            }
                        }
                    }
                }
            };
            keep(*this, splitsA, other, true);
            keep(other, splitsB, *this, false);
            return stitch(std::move(kept), tolerance);
        }

        // This shape's region (where the winding is positive, or with
        // `positive` false nonzero) bounded by loops that don't cross: see
        // simplified().
        [[nodiscard]] BRep resolved(bool positive, T tolerance) const {
            if (tolerance <= T{}) {
                tolerance = defaultTolerance();
            }
            const auto inside = [positive](int w) { return positive ? w > 0 : w != 0; };
            const auto splits = splitParameters(*this, *this, tolerance);
            // Each piece is kept where the winding is zero on one side of it
            // and not on the other, turned so the inside is on its left.
            // Pieces running along each other are kept once, as the first.
            const T reach = tolerance * 8;
            std::vector<Edge> kept;
            BRep keptSoFar;
            for (std::size_t l = 0; l < loops.size(); ++l) {
                for (std::size_t e = 0; e < loops[l].edges.size(); ++e) {
                    const Edge& edge = loops[l].edges[e];
                    const auto& at = splits[l][e];
                    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                        const T mid = (at[i] + at[i + 1]) / 2;
                        const Vector<2, T> point = pointAt(edge, mid);
                        const Vector<2, T> side = leftOf(derivativeAt(edge, mid)) * reach;
                        const bool left = inside(winding(point + side));
                        const bool right = inside(winding(point - side));
                        if (left == right || boundaryDirection(keptSoFar, point, tolerance)) {
                            continue;
                        }
                        const Edge part = piece(edge, at[i], at[i + 1]);
                        kept.push_back(left ? part : reversed(part));
                        keptSoFar.loops.push_back(Loop{{kept.back()}});
                    }
                }
            }
            return stitch(std::move(kept), tolerance);
        }


        // This shape with each edge moved `distance` to its right (outward,
        // for loops turning as inflated() takes them; inward for a negative
        // distance), corners joined by an arc round the corner where the
        // offsets part and through the corner where they overlap, and the
        // overlaps then trimmed away: the result is where the moved loops
        // wind positively.
        [[nodiscard]] BRep offset(T distance, T tolerance) const {
            if (tolerance <= T{}) {
                tolerance = defaultTolerance();
            }
            BRep raw;
            for (const auto& loop : loops) {
                const std::size_t n = loop.edges.size();
                if (n == 0) {
                    continue;
                }
                Loop moved;
                const auto join = [&](const Vector<2, T>& from, const Vector<2, T>& to) {
                    if ((to - from).magnitude() > tolerance) {
                        moved.edges.push_back(Line<2, T>{from, to});
                    }
                };
                for (std::size_t e = 0; e < n; ++e) {
                    const Edge& edge = loop.edges[e];
                    const Edge& next = loop.edges[(e + 1) % n];
                    for (auto& part : offsetEdge(edge, distance)) {
                        if (!moved.edges.empty()) {
                            join(endPoint(moved.edges.back()), startPoint(part));
                        }
                        moved.edges.push_back(std::move(part));
                    }
                    // The corner where this edge meets the next.
                    const Vector<2, T> corner = endPoint(edge);
                    const Vector<2, T> into = unit(derivativeAt(edge, T{1}));
                    const Vector<2, T> outOf = unit(derivativeAt(next, T{}));
                    const T turn = std::atan2(cross(into, outOf), into.dot(outOf));
                    const Vector<2, T> from = corner - leftOf(into) * distance;
                    const Vector<2, T> to = corner - leftOf(outOf) * distance;
                    if (!moved.edges.empty()) {
                        join(endPoint(moved.edges.back()), from);
                    }
                    if (turn * distance > T{} && std::abs(turn) * std::abs(distance) > tolerance) {
                        moved.edges.push_back(Arc<T>{corner, std::abs(distance), direction(from - corner), Angle<T>::radians(turn)});
                    } else {
                        join(from, corner);
                        join(corner, to);
                    }
                }
                if (!moved.edges.empty()) {
                    join(endPoint(moved.edges.back()), startPoint(moved.edges.front()));
                    raw.loops.push_back(std::move(moved));
                }
            }
            return raw.resolved(true, tolerance);
        }

        // `edge` moved `distance` to its right, as one or more edges; none
        // when it shrinks to nothing.
        [[nodiscard]] static std::vector<Edge> offsetEdge(const Edge& edge, T distance) {
            return std::visit(
                [&](const auto& e) -> std::vector<Edge> {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        const Vector<2, T> shift = leftOf(e.direction()) * -distance;
                        return {Line<2, T>{e.start + shift, e.end + shift}};
                    } else if constexpr (std::same_as<E, Arc<T>>) {
                        // Turning left, the centre is on the left.
                        const T radius = e.sweep.radians() > T{} ? e.radius + distance : e.radius - distance;
                        if (!(radius > T{})) {
                            return {};
                        }
                        E out = e;
                        out.radius = radius;
                        return {out};
                    } else if constexpr (std::same_as<E, EllipseArc<T>>) {
                        const auto pieces = std::max<std::size_t>(4, static_cast<std::size_t>(std::ceil(std::abs(e.sweep.radians()) * 16 / std::numbers::pi_v<T>)));
                        return offsetCurve([&](T s) { return ellipseJet(e, s); }, pieces, -distance);
                    } else {
                        return offsetCurve([&](T t) { return bezierJet(e, t); }, 16, -distance);
                    }
                },
                edge);
        }

        // A tolerance in proportion to the shape's size.
        [[nodiscard]] T defaultTolerance() const noexcept {
            const Box<2, T> box = boundingBox();
            T extent{};
            for (std::size_t i = 0; i < 2; ++i) {
                extent = std::max({extent, std::abs(box.start[i]), std::abs(box.end[i])});
            }
            return std::max(extent, T{1}) * std::sqrt(std::numeric_limits<T>::epsilon()) / 16;
        }

        // A curve's point and its first and second derivatives at a
        // parameter.
        struct Jet {
            Vector<2, T> point;
            Vector<2, T> first;
            Vector<2, T> second;
        };

        [[nodiscard]] static Jet ellipseJet(const EllipseArc<T>& arc, T s) noexcept {
            const T angle = theta(arc, s);
            const T w = arc.sweep.radians();
            const Vector<2, T> u = axisU(arc);
            const Vector<2, T> v = axisV(arc);
            const T c = std::cos(angle);
            const T n = std::sin(angle);
            return {arc.center + u * c + v * n, (v * c - u * n) * w, (u * c + v * n) * (-w * w)};
        }

        [[nodiscard]] static Jet bezierJet(const Bezier<2, T>& curve, T t) noexcept {
            const Vector<2, T> second =
                ((curve.control2 - curve.control1 * T{2} + curve.start) * (1 - t) + (curve.end - curve.control2 * T{2} + curve.control1) * t) * T{6};
            return {curve.pointAt(t), derivativeAt(curve, t), second};
        }

        [[nodiscard]] static Vector<2, T> unit(const Vector<2, T>& v) noexcept {
            const T length = static_cast<T>(v.magnitude());
            return length > T{} ? v * (T{1} / length) : Vector<2, T>{};
        }

        // The unit vector a quarter turn from the x axis toward the y axis
        // from the direction of `v`.
        [[nodiscard]] static Vector<2, T> leftOf(const Vector<2, T>& v) noexcept {
            const Vector<2, T> d = unit(v);
            return {-d.y(), d.x()};
        }

        [[nodiscard]] static Angle<T> direction(const Vector<2, T>& v) noexcept { return Angle<T>::radians(std::atan2(v.y(), v.x())); }

        // The half turn of radius `h` about `center` from the side `from`
        // points to, turning from the x axis toward the y axis.
        [[nodiscard]] static Arc<T> cap(const Vector<2, T>& center, const Vector<2, T>& from, T h) noexcept {
            return {center, h, direction(from), Angle<T>::degrees(T{180})};
        }

        [[nodiscard]] static BRep disk(const Vector<2, T>& center, T radius) {
            return {{Loop{{Arc<T>{center, radius, Angle<T>::degrees(T{}), Angle<T>::degrees(T{360})}}}}};
        }

        // A capsule: the right side forward, round the end, the left side
        // back and round the start.
        [[nodiscard]] static BRep strokeLine(const Line<2, T>& line, T h) {
            if (line.start == line.end) {
                return disk(line.start, h);
            }
            const Vector<2, T> left = leftOf(line.direction()) * h;
            Loop loop;
            loop.edges.emplace_back(Line<2, T>{line.start - left, line.end - left});
            loop.edges.emplace_back(cap(line.end, left * T{-1}, h));
            loop.edges.emplace_back(Line<2, T>{line.end + left, line.start + left});
            loop.edges.emplace_back(cap(line.start, left, h));
            return {{std::move(loop)}};
        }

        [[nodiscard]] static BRep strokeArc(Arc<T> arc, T h) {
            if (arc.sweep.radians() < T{}) {
                arc = std::get<Arc<T>>(reversed(arc));
            }
            const T r = std::abs(arc.radius);
            const T pi = std::numbers::pi_v<T>;
            const T sweep = arc.sweep.radians();
            const Angle<T> from = arc.start;
            const Angle<T> to = arc.end();
            if (r == T{} || sweep == T{}) {
                return disk(arc.startPoint(), h);
            }
            if (sweep >= 2 * pi) {
                BRep out = disk(arc.center, r + h);
                if (r > h) {
                    out.loops.push_back(disk(arc.center, r - h).loops.front().reversed());
                }
                return out;
            }
            if (r <= h) {
                // The whole sector out to r + h is within reach, as is
                // everything beyond the ends within h of them, and nothing
                // else.
                const Arc<T> outer{arc.center, r + h, from, arc.sweep};
                Loop loop;
                loop.edges.emplace_back(Line<2, T>{arc.center, outer.startPoint()});
                loop.edges.emplace_back(outer);
                loop.edges.emplace_back(Line<2, T>{outer.endPoint(), arc.center});
                return BRep{{std::move(loop)}}.united(disk(arc.startPoint(), h)).united(disk(arc.endPoint(), h));
            }
            // The caps reach asin(h / r) beyond each end; past a full turn
            // they overlap.  Their circles cross at two points on the line
            // through the middle of the gap, both nearer the centre than
            // r + h and further than r - h (as r > h): the outer one turns
            // the outline from one cap to the other, and the inner one
            // closes a hole bounded by the inner arc and the caps.  (Uniting
            // two half strokes instead meets the caps' tangent contacts with
            // the inner circle, which cannot be found to full precision.)
            if (sweep + 2 * std::asin(h / r) > 2 * pi) {
                const T gap = 2 * pi - sweep;
                const Vector<2, T> a = arc.startPoint();
                const Vector<2, T> b = arc.endPoint();
                const Vector<2, T> m{std::cos(to.radians() + gap / 2), std::sin(to.radians() + gap / 2)};
                const T along = r * std::cos(gap / 2);
                const T across = std::sqrt(std::max(T{}, h * h - r * r * std::sin(gap / 2) * std::sin(gap / 2)));
                const Vector<2, T> far = arc.center + m * (along + across);
                const Vector<2, T> near = arc.center + m * (along - across);
                // The anticlockwise turn from `start` to `end`, in [0, 2 pi).
                const auto turn = [&](Angle<T> start, Angle<T> end) {
                    T t = std::fmod(end.radians() - start.radians(), 2 * pi);
                    return Angle<T>::radians(t < T{} ? t + 2 * pi : t);
                };
                const Angle<T> half = Angle<T>::degrees(T{180});
                Loop outline;
                outline.edges.emplace_back(Arc<T>{arc.center, r + h, from, arc.sweep});
                outline.edges.emplace_back(Arc<T>{b, h, to, turn(to, direction(far - b))});
                outline.edges.emplace_back(Arc<T>{a, h, direction(far - a), turn(direction(far - a), from)});
                Loop hole;
                hole.edges.emplace_back(Arc<T>{arc.center, r - h, to, -arc.sweep});
                hole.edges.emplace_back(Arc<T>{a, h, from + half, turn(from + half, direction(near - a))});
                hole.edges.emplace_back(Arc<T>{b, h, direction(near - b), turn(direction(near - b), to + half)});
                return {{std::move(outline), std::move(hole)}};
            }
            Loop loop;
            const Arc<T> outer{arc.center, r + h, from, arc.sweep};
            const Arc<T> inner{arc.center, r - h, to, -arc.sweep};
            loop.edges.emplace_back(outer);
            loop.edges.emplace_back(Arc<T>{arc.endPoint(), h, to, Angle<T>::degrees(T{180})});
            loop.edges.emplace_back(inner);
            loop.edges.emplace_back(Arc<T>{arc.startPoint(), h, from + Angle<T>::degrees(T{180}), Angle<T>::degrees(T{180})});
            return {{std::move(loop)}};
        }

        // The curve `jet` describes over [0, 1], moved `h` to its left, as
        // `pieces` Béziers matching the offset's points and directions at
        // their ends.  Moving a point along the left normal by h scales the
        // derivative by 1 - hκ, κ the curvature.
        template <class F>
        [[nodiscard]] static std::vector<Edge> offsetCurve(const F& jet, std::size_t pieces, T h) {
            const auto at = [&](T s) {
                const Jet j = jet(s);
                const T speed = static_cast<T>(j.first.magnitude());
                const Vector<2, T> normal = leftOf(speed > T{} ? j.first : j.second);
                const T scale = speed > T{} ? 1 - h * cross(j.first, j.second) / (speed * speed * speed) : T{};
                return std::pair{j.point + normal * h, j.first * scale};
            };
            std::vector<Edge> out;
            const T step = T{1} / static_cast<T>(pieces);
            auto [p0, d0] = at(T{});
            for (std::size_t i = 1; i <= pieces; ++i) {
                const auto [p1, d1] = at(i == pieces ? T{1} : static_cast<T>(i) * step);
                out.emplace_back(Bezier<2, T>{p0, p0 + d0 * (step / 3), p1 - d1 * (step / 3), p1});
                p0 = p1;
                d0 = d1;
            }
            return out;
        }

        template <class F>
        [[nodiscard]] static BRep strokeOpenCurve(const F& jet, std::size_t pieces, T h) {
            const Jet first = jet(T{});
            const Jet last = jet(T{1});
            const auto tangent = [](const Jet& j) {
                return j.first == Vector<2, T>{} ? j.second : j.first;
            };
            Loop loop;
            loop.edges = offsetCurve(jet, pieces, -h);
            loop.edges.emplace_back(cap(last.point, leftOf(tangent(last)) * T{-1}, h));
            const Loop left{offsetCurve(jet, pieces, h)};
            for (const auto& edge : left.reversed().edges) {
                loop.edges.push_back(edge);
            }
            loop.edges.emplace_back(cap(first.point, leftOf(tangent(first)), h));
            // Close the small gaps between the offsets and the caps.
            for (std::size_t i = 0; i < loop.edges.size(); ++i) {
                if (auto* curve = std::get_if<Bezier<2, T>>(&loop.edges[i])) {
                    curve->start = endPoint(loop.edges[(i + loop.edges.size() - 1) % loop.edges.size()]);
                }
            }
            return {{std::move(loop)}};
        }

        // A closed curve's offsets either side, the outer turning from the x
        // axis toward the y axis and the inner, if the curve is wider than
        // the stroke, the other way.
        template <class F>
        [[nodiscard]] static BRep strokeClosedCurve(const F& jet, std::size_t pieces, T h) {
            Loop right{offsetCurve(jet, pieces, -h)};
            Loop left{offsetCurve(jet, pieces, h)};
            Loop centre{offsetCurve(jet, pieces, T{})};
            if (centre.signedArea() < T{}) {
                std::swap(left, right);
                left = left.reversed();
                right = right.reversed();
            }
            // Turning the right way, the outer loop is on the right.  The
            // inner loop vanishes once it would turn the wrong way; where it
            // only folds in places, simplified() trims the folds.
            BRep out{{std::move(right)}};
            if (left.signedArea() > T{}) {
                out.loops.push_back(left.reversed());
            }
            return out;
        }

        using Splits = std::vector<std::vector<std::vector<T>>>;

        // Each edge is followed by a parameter s from 0 at its start to 1 at
        // its end: along the line, through the sweep, or Bezier t.

        [[nodiscard]] static T theta(const EllipseArc<T>& arc, T s) noexcept { return arc.start.radians() + arc.sweep.radians() * s; }

        // An ellipse arc's point at angle θ is c + u cos θ + v sin θ.
        [[nodiscard]] static Vector<2, T> axisU(const EllipseArc<T>& arc) noexcept { return arc.pointAt(Angle<T>::radians(T{})) - arc.center; }

        [[nodiscard]] static Vector<2, T> axisV(const EllipseArc<T>& arc) noexcept {
            return arc.pointAt(Angle<T>::radians(std::numbers::pi_v<T> / 2)) - arc.center;
        }

        [[nodiscard]] static Vector<2, T> pointAt(const Edge& edge, T s) noexcept {
            return std::visit(
                [&](const auto& e) -> Vector<2, T> {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return e.start + e.direction() * s;
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return e.pointAt(s);
                    } else {
                        return e.pointAt(e.start + e.sweep * s);
                    }
                },
                edge);
        }

        [[nodiscard]] static Vector<2, T> derivativeAt(const Bezier<2, T>& curve, T t) noexcept {
            const T u = 1 - t;
            return ((curve.control1 - curve.start) * (u * u) + (curve.control2 - curve.control1) * (2 * u * t) + (curve.end - curve.control2) * (t * t)) * T{3};
        }

        [[nodiscard]] static Vector<2, T> derivativeAt(const Edge& edge, T s) noexcept {
            return std::visit(
                [&](const auto& e) -> Vector<2, T> {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return e.direction();
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return derivativeAt(e, s);
                    } else {
                        EllipseArc<T> arc;
                        if constexpr (std::same_as<E, Arc<T>>) {
                            arc = e.ellipseArc();
                        } else {
                            arc = e;
                        }
                        const T angle = theta(arc, s);
                        return (axisV(arc) * std::cos(angle) - axisU(arc) * std::sin(angle)) * arc.sweep.radians();
                    }
                },
                edge);
        }

        // The part of `edge` from s0 to s1, as the same kind of edge.
        [[nodiscard]] static Edge piece(const Edge& edge, T s0, T s1) noexcept {
            return std::visit(
                [&](const auto& e) -> Edge {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return Line<2, T>{e.start + e.direction() * s0, e.start + e.direction() * s1};
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        // The blossom of the curve at (a, b, c).
                        const auto blossom = [&](T a, T b, T c) {
                            const auto lerp = [](const Vector<2, T>& p, const Vector<2, T>& q, T t) {
                                return p + (q - p) * t;
                            };
                            const auto p01 = lerp(e.start, e.control1, a), p12 = lerp(e.control1, e.control2, a), p23 = lerp(e.control2, e.end, a);
                            return lerp(lerp(p01, p12, b), lerp(p12, p23, b), c);
                        };
                        return Bezier<2, T>{blossom(s0, s0, s0), blossom(s0, s0, s1), blossom(s0, s1, s1), blossom(s1, s1, s1)};
                    } else {
                        E out = e;
                        out.start = e.start + e.sweep * s0;
                        out.sweep = e.sweep * (s1 - s0);
                        return out;
                    }
                },
                edge);
        }

        // Parameters dividing `edge` into a polyline close enough to start
        // Newton's method from.
        [[nodiscard]] static std::vector<T> samples(const Edge& edge) {
            std::size_t count = std::visit(
                [](const auto& e) -> std::size_t {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return 1;
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return 32;
                    } else {
                        return std::max<std::size_t>(4, static_cast<std::size_t>(std::ceil(std::abs(e.sweep.radians()) * 32 / std::numbers::pi_v<T>)));
                    }
                },
                edge);
            std::vector<T> out(count + 1);
            for (std::size_t i = 0; i <= count; ++i) {
                out[i] = static_cast<T>(i) / static_cast<T>(count);
            }
            return out;
        }

        [[nodiscard]] static Box<2, T> edgeBox(const Edge& edge) noexcept {
            const Box<2, T> box = std::visit([](const auto& e) { return Box<2, T>{e.boundingBox()}; }, edge);
            return {box.min(), box.max()};
        }

        [[nodiscard]] static bool overlap(const Box<2, T>& a, const Box<2, T>& b, T slack) noexcept {
            for (std::size_t i = 0; i < 2; ++i) {
                if (a.start[i] > b.end[i] + slack || b.start[i] > a.end[i] + slack) {
                    return false;
                }
            }
            return true;
        }

        // The parameter on `edge` nearest `point`, and its distance.
        [[nodiscard]] static std::pair<T, T> nearest(const Edge& edge, const Vector<2, T>& point) {
            const auto at = samples(edge);
            T best{};
            T bestDistance = std::numeric_limits<T>::infinity();
            for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                const Vector<2, T> a = pointAt(edge, at[i]);
                const Vector<2, T> d = pointAt(edge, at[i + 1]) - a;
                const T length = d.dot(d);
                const T t = length > T{} ? std::clamp((point - a).dot(d) / length, T{}, T{1}) : T{};
                const T distance = static_cast<T>((a + d * t - point).magnitude());
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = at[i] + (at[i + 1] - at[i]) * t;
                }
            }
            for (int i = 0; i < 16; ++i) {
                const Vector<2, T> d = derivativeAt(edge, best);
                const T length = d.dot(d);
                if (length == T{}) {
                    break;
                }
                best = std::clamp(best - (pointAt(edge, best) - point).dot(d) / length, T{}, T{1});
            }
            return {best, static_cast<T>((pointAt(edge, best) - point).magnitude())};
        }

        // Where edges `a` and `b` cross, as pairs of parameters.
        [[nodiscard]] static std::vector<std::pair<T, T>> crossings(const Edge& a, const Edge& b, T tolerance) {
            std::vector<std::pair<T, T>> out;
            const auto atA = samples(a);
            const auto atB = samples(b);
            std::vector<Vector<2, T>> pointsB;
            for (const T s : atB) {
                pointsB.push_back(pointAt(b, s));
            }
            for (std::size_t i = 0; i + 1 < atA.size(); ++i) {
                const Vector<2, T> p = pointAt(a, atA[i]);
                const Vector<2, T> r = pointAt(a, atA[i + 1]) - p;
                for (std::size_t j = 0; j + 1 < atB.size(); ++j) {
                    const Vector<2, T> q = pointsB[j];
                    const Vector<2, T> d = pointsB[j + 1] - q;
                    const T denominator = cross(r, d);
                    if (denominator == T{}) {
                        continue;
                    }
                    const T u = cross(q - p, d) / denominator;
                    const T v = cross(q - p, r) / denominator;
                    const T slack = T{1} / 64;
                    if (u < -slack || u > 1 + slack || v < -slack || v > 1 + slack) {
                        continue;
                    }
                    // Newton's method on a(s) = b(t), from where the
                    // polylines cross.
                    T s = std::clamp(atA[i] + (atA[i + 1] - atA[i]) * u, T{}, T{1});
                    T t = std::clamp(atB[j] + (atB[j + 1] - atB[j]) * v, T{}, T{1});
                    for (int k = 0; k < 16; ++k) {
                        const Vector<2, T> f = pointAt(a, s) - pointAt(b, t);
                        const Vector<2, T> da = derivativeAt(a, s);
                        const Vector<2, T> db = derivativeAt(b, t);
                        const T determinant = cross(db, da);
                        if (determinant == T{}) {
                            break;
                        }
                        s = std::clamp(s - cross(db, f) / determinant, T{}, T{1});
                        t = std::clamp(t - cross(da, f) / determinant, T{}, T{1});
                    }
                    if ((pointAt(a, s) - pointAt(b, t)).magnitude() <= tolerance) {
                        out.emplace_back(s, t);
                    }
                }
            }
            return out;
        }

        // For each edge of `shape`, the sorted parameters it's split at,
        // from 0 to 1, where it meets `other`.
        [[nodiscard]] static Splits splitParameters(const BRep& shape, const BRep& other, T tolerance) {
            Splits out;
            for (const auto& loop : shape.loops) {
                auto& edges = out.emplace_back();
                for (const auto& edge : loop.edges) {
                    std::vector<T> at{T{}, T{1}};
                    const Box<2, T> box = edgeBox(edge);
                    for (const auto& otherLoop : other.loops) {
                        for (const auto& otherEdge : otherLoop.edges) {
                            if (!overlap(box, edgeBox(otherEdge), tolerance)) {
                                continue;
                            }
                            // An edge's crossings with itself are everywhere.
                            if (&edge == &otherEdge) {
                                continue;
                            }
                            for (const auto& [s, t] : crossings(edge, otherEdge, tolerance)) {
                                at.push_back(s);
                            }
                            for (const auto& end : {startPoint(otherEdge), endPoint(otherEdge)}) {
                                if (const auto [s, distance] = nearest(edge, end); distance <= tolerance) {
                                    at.push_back(s);
                                }
                            }
                        }
                    }
                    std::ranges::sort(at);
                    // Drop splits too close to the one before, keeping the
                    // ends.
                    std::vector<T> kept{T{}};
                    for (std::size_t i = 1; i < at.size(); ++i) {
                        const bool last = i + 1 == at.size();
                        if ((pointAt(edge, at[i]) - pointAt(edge, kept.back())).magnitude() <= tolerance) {
                            if (last) {
                                kept.back() = T{1};
                            }
                            continue;
                        }
                        if (!last && (pointAt(edge, at[i]) - endPoint(edge)).magnitude() <= tolerance) {
                            continue;
                        }
                        kept.push_back(at[i]);
                    }
                    if (kept.size() == 1) {
                        kept.push_back(T{1});
                    }
                    kept.front() = T{};
                    edges.push_back(std::move(kept));
                }
            }
            return out;
        }

        // The direction of the edge of `shape` passing within `tolerance` of
        // `point`, if one does.
        [[nodiscard]] static std::optional<Vector<2, T>> boundaryDirection(const BRep& shape, const Vector<2, T>& point, T tolerance) {
            const Box<2, T> box{point, point};
            for (const auto& loop : shape.loops) {
                for (const auto& edge : loop.edges) {
                    if (!overlap(box, edgeBox(edge), tolerance)) {
                        continue;
                    }
                    if (const auto [s, distance] = nearest(edge, point); distance <= tolerance) {
                        return derivativeAt(edge, s);
                    }
                }
            }
            return std::nullopt;
        }

        // How many times the loops wind round `point`, counted where they
        // cross the ray from it toward +x.
        [[nodiscard]] int winding(const Vector<2, T>& point) const {
            int out = 0;
            for (const auto& loop : loops) {
                for (const auto& edge : loop.edges) {
                    const Box<2, T> box = edgeBox(edge);
                    if (box.end.x() < point.x() || box.start.y() > point.y() || box.end.y() < point.y()) {
                        continue;
                    }
                    // Split the edge where it turns in y, then count each
                    // piece by its ends, as a polygon's edges are counted.
                    const auto at = yTurns(edge);
                    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                        T lo = at[i];
                        T hi = at[i + 1];
                        const T y0 = pointAt(edge, lo).y() - point.y();
                        const T y1 = pointAt(edge, hi).y() - point.y();
                        if ((y0 <= T{}) == (y1 <= T{})) {
                            continue;
                        }
                        for (int k = 0; k < 64; ++k) {
                            const T mid = (lo + hi) / 2;
                            if ((pointAt(edge, mid).y() - point.y() <= T{}) == (y0 <= T{})) {
                                lo = mid;
                            } else {
                                hi = mid;
                            }
                        }
                        if (pointAt(edge, (lo + hi) / 2).x() > point.x()) {
                            out += y1 > y0 ? 1 : -1;
                        }
                    }
                }
            }
            return out;
        }

        // The parameters, from 0 to 1, between which `edge` runs only one
        // way in y.
        [[nodiscard]] static std::vector<T> yTurns(const Edge& edge) {
            std::vector<T> out{T{}};
            std::visit(
                [&](const auto& e) {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Bezier<2, T>>) {
                        const T a = -e.start.y() + 3 * e.control1.y() - 3 * e.control2.y() + e.end.y();
                        const T b = 2 * (e.start.y() - 2 * e.control1.y() + e.control2.y());
                        const T c = e.control1.y() - e.start.y();
                        if (a == T{}) {
                            if (b != T{}) {
                                out.push_back(-c / b);
                            }
                        } else if (const T discriminant = b * b - 4 * a * c; discriminant >= T{}) {
                            out.push_back((-b + std::sqrt(discriminant)) / (2 * a));
                            out.push_back((-b - std::sqrt(discriminant)) / (2 * a));
                        }
                    } else if constexpr (!std::same_as<E, Line<2, T>>) {
                        EllipseArc<T> arc;
                        if constexpr (std::same_as<E, Arc<T>>) {
                            arc = e.ellipseArc();
                        } else {
                            arc = e;
                        }
                        // y turns where -u.y sin θ + v.y cos θ is zero.
                        const T sweep = arc.sweep.radians();
                        if (sweep == T{}) {
                            return;
                        }
                        const T pi = std::numbers::pi_v<T>;
                        const T first = std::atan2(axisV(arc).y(), axisU(arc).y());
                        const T from = arc.start.radians();
                        // Every θ = first + kπ within the sweep.
                        const T lo = std::min(from, from + sweep);
                        const T hi = std::max(from, from + sweep);
                        for (T angle = first + std::ceil((lo - first) / pi) * pi; angle <= hi; angle += pi) {
                            out.push_back((angle - from) / sweep);
                        }
                    }
                },
                edge);
            out.push_back(T{1});
            std::erase_if(out, [](T s) { return !(s >= T{} && s <= T{1}); });
            std::ranges::sort(out);
            return out;
        }

        // Join `edges` end to start into loops.
        [[nodiscard]] static BRep stitch(std::vector<Edge> edges, T tolerance) {
            BRep out;
            std::vector<bool> used(edges.size());
            for (std::size_t first = 0; first < edges.size(); ++first) {
                if (used[first]) {
                    continue;
                }
                used[first] = true;
                Loop loop{{edges[first]}};
                const Vector<2, T> origin = startPoint(edges[first]);
                while ((endPoint(loop.edges.back()) - origin).magnitude() > tolerance) {
                    const Vector<2, T> end = endPoint(loop.edges.back());
                    std::size_t next = edges.size();
                    T best = std::numeric_limits<T>::infinity();
                    for (std::size_t i = 0; i < edges.size(); ++i) {
                        const T gap = static_cast<T>((startPoint(edges[i]) - end).magnitude());
                        if (!used[i] && gap < best) {
                            best = gap;
                            next = i;
                        }
                    }
                    if (next == edges.size() || best > tolerance) {
                        break;
                    }
                    used[next] = true;
                    loop.edges.push_back(edges[next]);
                }
                // Close the small gaps left where pieces meet, so that lines
                // and curves start exactly where the edge before them ends.
                const bool closed = (endPoint(loop.edges.back()) - origin).magnitude() <= tolerance;
                for (std::size_t i = closed ? 0 : 1; i < loop.edges.size(); ++i) {
                    const Vector<2, T> end = endPoint(loop.edges[(i + loop.edges.size() - 1) % loop.edges.size()]);
                    if (auto* line = std::get_if<Line<2, T>>(&loop.edges[i])) {
                        line->start = end;
                    } else if (auto* curve = std::get_if<Bezier<2, T>>(&loop.edges[i])) {
                        curve->start = end;
                    }
                }
                out.loops.push_back(std::move(loop));
            }
            return out;
        }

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
            const T offset = std::sqrt(T{15}) / 10;
            const T nodes[] = {T{0.5} - offset, T{0.5}, T{0.5} + offset};
            const T weights[] = {T{5} / 18, T{8} / 18, T{5} / 18};
            T out{};
            for (std::size_t i = 0; i < 3; ++i) {
                out += weights[i] * cross(curve.pointAt(nodes[i]), derivativeAt(curve, nodes[i]));
            }
            return out;
        }
    };

    using BRep2f = BRep<float>;
    using BRep2d = BRep<double>;

}  // namespace kicad::geometry
