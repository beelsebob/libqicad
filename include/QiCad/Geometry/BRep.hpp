/// @file
/// A boundary representation of a shape in the plane: closed loops of lines,
/// circular arcs, elliptical arcs, cubic Béziers and offsets of the last two,
/// templated on the type their points' elements are stored as, like Vector.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/OffsetCurve.hpp"
#include "QiCad/Geometry/Parallel.hpp"
#include "QiCad/Geometry/PolygonWithHoles.hpp"
#include "QiCad/Geometry/StrokeStyle.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// A shape in the plane bounded by `loops`, its points' elements stored as
    /// `T`.  Each loop is a run of edges, each starting where the one before
    /// it ends and the last ending where the first starts.  Loops turning from
    /// the x axis toward the y axis add area and loops turning the other way
    /// take it away, so an outline with holes is an outer loop one way round
    /// and its holes the other.
    template <std::floating_point T>
    struct BRep {
        using value_type = T;

        static constexpr std::size_t dimensions = 2;  ///< How many dimensions it has.

        /// One piece of a loop's boundary.  Offsets of elliptical arcs and
        /// Béziers, which no other kind of edge can follow exactly, are the
        /// sides of strokes along those curves, and of shapes made from
        /// them grown or shrunk.
        using Edge = std::variant<Line<2, T>, Arc<T>, EllipseArc<T>, Bezier<2, T>, OffsetCurve<T>>;

        /// A closed run of edges.
        struct Loop {
            std::vector<Edge> edges;  ///< Its edges, each starting where the one before ends.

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

            /// The smallest box containing every edge, with start the smaller
            /// corner and end the larger.  A loop with no edges gives the empty box
            /// at the origin.
            [[nodiscard]] Box<2, T> boundingBox() const noexcept {
                std::optional<Box<2, T>> out;
                include(out, *this);
                return out.value_or(Box<2, T>{});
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

        std::vector<Loop> loops;  ///< Its loops: outer boundaries, and the holes in them.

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

        /// This shape with every offset edge followed instead by Béziers end
        /// to end within `maxError` of it, as OffsetCurve::toBezier() fits
        /// them, for whatever can hold Béziers but not offsets; every other
        /// edge is left as it is.  A `maxError` of zero or less takes each
        /// offset's own default (see OffsetCurve::toBezier()).
        [[nodiscard]] BRep toBeziers(T maxError = T{}) const {
            BRep out;
            out.loops.reserve(loops.size());
            for (const auto& loop : loops) {
                Loop& fitted = out.loops.emplace_back();
                fitted.edges.reserve(loop.edges.size());
                for (const auto& edge : loop.edges) {
                    if (const auto* offset = std::get_if<OffsetCurve<T>>(&edge)) {
                        for (const auto& piece : offset->toBezier(maxError)) {
                            fitted.edges.emplace_back(piece);
                        }
                    } else {
                        fitted.edges.push_back(edge);
                    }
                }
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
            std::optional<Box<2, T>> out;
            for (const auto& loop : loops) {
                include(out, loop);
            }
            return out.value_or(Box<2, T>{});
        }

        /// Move every edge by `matrix` (see Transform.hpp).  Circular arcs
        /// become elliptical arcs, as Arc::transformed() gives them, since
        /// most transforms don't keep them circular.  A transform that
        /// mirrors reverses the turn of every loop, and so the sign of
        /// signedArea().
        ///
        /// An offset edge stays one under a transform that keeps shapes as
        /// they are (see OffsetCurve::similarity()), its distance scaled
        /// with it.  Any other transform takes it to a curve that's no
        /// offset of anything, which is followed instead by Béziers within
        /// a millionth of its distance of the true curve (see
        /// OffsetCurve::toBezier()).
        void transform(const Matrix<3, 3, T>& matrix) {
            const bool similar = OffsetCurve<T>::similarity(matrix);
            for (auto& loop : loops) {
                std::vector<Edge> moved;
                moved.reserve(loop.edges.size());
                for (const auto& edge : loop.edges) {
                    if (const auto* offset = std::get_if<OffsetCurve<T>>(&edge); offset && !similar) {
                        for (const auto& piece : offset->toBezier(std::abs(offset->distance) / 1000000)) {
                            moved.emplace_back(piece.transformed(matrix));
                        }
                        continue;
                    }
                    moved.push_back(std::visit([&](const auto& e) -> Edge { return e.transformed(matrix); }, edge));
                }
                loop.edges = std::move(moved);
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
        /// other, so curves stay curves, and pieces of the same line, circle
        /// or offset meeting end to end joined into one.  Each shape's inside is
        /// where its loops wind round a point a nonzero number of times, so
        /// both should be closed() and neither should cross itself.  Points
        /// closer than `tolerance` count as the same, and a tolerance of zero
        /// picks one in proportion to the shapes' size.  The loops of the
        /// result turn the way those of the inputs do, outer loops from the x
        /// axis toward the y axis when the inputs' do.
        [[nodiscard]] BRep united(const BRep& other, T tolerance = T{}) const { return combined(other, Operation::unite, tolerance); }

        /// The intersection of this shape and `other`: the region inside
        /// both, taking each shape's inside, and `tolerance`, as united()
        /// does.  Every edge of the result is a piece of an edge of one or
        /// the other, so curves stay curves, and its loops turn the way those
        /// of the inputs do.  Shapes that only touch, along an edge or at a
        /// point, give an empty shape.
        [[nodiscard]] BRep intersected(const BRep& other, T tolerance = T{}) const { return combined(other, Operation::intersect, tolerance); }

        /// This shape with `other` taken away: the region inside this shape
        /// and not inside `other`, taking each shape's inside, and
        /// `tolerance`, as united() does.  Every edge of the result is a
        /// piece of an edge of one or the other, so curves stay curves.
        /// Pieces of this shape's edges turn the way they did, and pieces of
        /// the other's turn the opposite way, so where both inputs' outer
        /// loops turn the same way, an `other` wholly inside this shape
        /// becomes a hole turning the other way.
        [[nodiscard]] BRep subtracted(const BRep& other, T tolerance = T{}) const { return combined(other, Operation::subtract, tolerance); }

        /// The union of every one of `shapes`: the region inside any of
        /// them, found in one pass over all their edges together, so that it
        /// takes about as long as uniting two shapes with as many edges
        /// between them, rather than growing with the square of how many
        /// there are as uniting them one at a time does.  Each shape's inside
        /// is taken as united() takes it, so each should be closed() and
        /// not cross itself, though they may overlap one another however
        /// they like.  A shape whose outer loops turn from the y axis toward
        /// the x axis is turned round first, and the result's outer loops
        /// turn from the x axis toward the y axis, its holes the other way.
        /// Every edge of the result is a piece of an edge of one of the
        /// shapes, and pieces of the same line, circle or offset meeting end
        /// to end are joined into one, but they're split where they meet the other
        /// shapes all at once, so their ends may differ in the last places
        /// from those of uniting the shapes one at a time.  Points closer
        /// than `tolerance` count as the same, and a tolerance of zero picks
        /// one in proportion to the shapes' size.  Where `grid` is positive,
        /// every place edges meet is rounded to a multiple of it.
        [[nodiscard]] static BRep united(std::span<const BRep> shapes, T tolerance = T{}, T grid = T{}) {
            BRep all;
            for (const BRep& shape : shapes) {
                const bool backward = shape.signedArea() < T{};
                for (const auto& loop : shape.loops) {
                    all.loops.push_back(backward ? loop.reversed() : loop);
                }
            }
            return all.simplified(tolerance, grid);
        }

        /// This shape with every one of `shapes` taken away: their union,
        /// found in one pass as united() finds it, taken away at once, as
        /// subtracted() takes away one shape.  So it takes about as long as
        /// taking away one shape with all their edges, and the result's ends
        /// may differ in the last places from those of taking them away one
        /// at a time.  A tolerance of zero picks one in proportion to the
        /// size of this shape and the largest of `shapes`.
        [[nodiscard]] BRep subtracted(std::span<const BRep> shapes, T tolerance = T{}) const {
            if (tolerance <= T{}) {
                tolerance = defaultTolerance();
                for (const BRep& shape : shapes) {
                    tolerance = std::max(tolerance, shape.defaultTolerance());
                }
            }
            return subtracted(united(shapes, tolerance), tolerance);
        }

        /// The region within `amount` of this shape when `amount` is
        /// positive: the shape grown outward by that much, its convex
        /// corners rounded to that radius and its holes shrunk.  A negative
        /// `amount` shrinks the shape instead, leaving the points further
        /// than `-amount` inside its boundary, so its concave corners are
        /// rounded, its holes grow and parts narrower than twice that vanish.
        /// An amount of zero leaves the shape as it is.  This is the shape
        /// united with, or with taken away, the stroke of its boundary twice
        /// `amount` thick (see stroked()), so lines and circular arcs stay
        /// exact and elliptical arcs and Béziers are followed by their exact
        /// offsets (see toBeziers() to fit Béziers to those).  The shape
        /// should be closed() and not cross itself, with its outer loops
        /// turning one way and its holes the other; should its outer loops
        /// turn from the y axis toward the x axis, every loop is reversed
        /// first, so the result's outer loops always turn from the x axis
        /// toward the y axis.  Points closer than `tolerance` count as the
        /// same, as united() takes it.
        [[nodiscard]] BRep expanded(T amount, T tolerance = T{}) const {
            if (amount == T{}) {
                return *this;
            }
            BRep shape = *this;
            if (shape.signedArea() < T{}) {
                for (auto& loop : shape.loops) {
                    loop = loop.reversed();
                }
            }
            if (amount > T{}) {
                return shape.united(shape.stroked(2 * amount, tolerance), tolerance);
            }
            // Shrunk by half its box's narrower side or more, nothing is left:
            // every point is that near the side of its box it is nearer, so
            // its boundary.  A stroke far wider than the shape need not cover
            // it, so this is not left to the stroke (and is quicker).
            if (const Box<2, T> box = shape.boundingBox(); 2 * -amount >= std::min(box.size().x(), box.size().y())) {
                return {};
            }
            return shape.subtracted(shape.stroked(-2 * amount, tolerance), tolerance);
        }

        /// How expanded() joins the offset edges at a corner where they part
        /// (a convex corner when growing, a concave one when shrinking).
        enum class Join {
            /// An arc about the corner, as a true offset has.
            round,
            /// A straight cut square to the bisector of the two edges' offset
            /// directions, through the point `amount` from the corner along
            /// it: the arc's tangent there, so taking in a little more than
            /// the arc.
            square,
        };

        /// As expanded(amount, tolerance), with the corners where the offset
        /// edges part joined by `join`.  A square join is cut at each corner
        /// from the edges' directions there, offset edges that are curved
        /// taken as their tangents at the corner.  A corner whose cut would
        /// span no more than four times the tolerance is left round, the
        /// cut standing beyond the arc there by no more than that span
        /// times an eighth of the turn.
        [[nodiscard]] BRep expanded(T amount, Join join, T tolerance = T{}) const {
            BRep out = expanded(amount, tolerance);
            if (join == Join::round || amount == T{}) {
                return out;
            }
            const bool grow = amount > T{};
            const T distance = std::abs(amount);
            const bool upright = signedArea() >= T{};
            // The narrowest cut kept: a piece no wider is a needle whose
            // sides uniting it, or taking it away, joins as one (see
            // combined()), leaving the loops round it open.
            const T narrowest = 4 * (tolerance > T{} ? tolerance : defaultTolerance());
            std::vector<BRep> corners;
            for (const auto& given : loops) {
                const Loop loop = upright ? given : given.reversed();
                const std::size_t n = loop.edges.size();
                for (std::size_t i = 0; i < n; ++i) {
                    const Edge& arriving = loop.edges[(i + n - 1) % n];
                    const Edge& leaving = loop.edges[i];
                    const Vector<2, T> vertex = startPoint(leaving);
                    const Vector<2, T> along = unit(derivativeAt(arriving, T{1}));
                    const Vector<2, T> onward = unit(derivativeAt(leaving, T{}));
                    // The region lies to the left of each edge; offsets go
                    // out of it when growing and into it when shrinking.
                    const T turn = cross(along, onward);
                    if (grow ? turn <= T{} : turn >= T{}) {
                        continue;
                    }
                    const T side = grow ? T{-1} : T{1};
                    const Vector<2, T> first = leftOf(along) * side;
                    const Vector<2, T> second = leftOf(onward) * side;
                    if (static_cast<T>((second - first).magnitude()) * distance <= narrowest) {
                        continue;
                    }
                    Vector<2, T> bisector = first + second;
                    bisector = bisector.magnitude() > std::sqrt(std::numeric_limits<T>::epsilon()) ? unit(bisector) : (grow ? onward * T{-1} : along);
                    const Vector<2, T> tip = vertex + bisector * distance;
                    // Each offset edge, along its tangent, to the cut.
                    const auto reach = [&](const Vector<2, T>& normal, const Vector<2, T>& direction) {
                        const Vector<2, T> from = vertex + normal * distance;
                        const T rate = direction.x() * bisector.x() + direction.y() * bisector.y();
                        if (std::abs(rate) < std::numeric_limits<T>::epsilon()) {
                            return from;
                        }
                        const Vector<2, T> gap = tip - from;
                        return from + direction * ((gap.x() * bisector.x() + gap.y() * bisector.y()) / rate);
                    };
                    const std::vector<Vector<2, T>> points = {vertex, vertex + first * distance, reach(first, along), reach(second, onward),
                                                              vertex + second * distance};
                    Loop piece;
                    for (std::size_t k = 0; k < points.size(); ++k) {
                        if ((points[(k + 1) % points.size()] - points[k]).magnitude() > T{}) {
                            piece.edges.emplace_back(Line<2, T>{points[k], points[(k + 1) % points.size()]});
                        }
                    }
                    if (piece.edges.size() >= 3) {
                        BRep part{{std::move(piece)}};
                        if (part.signedArea() < T{}) {
                            part.loops.front() = part.loops.front().reversed();
                        }
                        corners.push_back(std::move(part));
                    }
                }
            }
            if (corners.empty()) {
                return out;
            }
            const BRep cut = united(corners, tolerance);
            return grow ? out.united(cut, tolerance) : out.subtracted(cut, tolerance);
        }

        /// This shape with its loops' crossings resolved: the region where
        /// the loops wind round a point a nonzero number of times, bounded by
        /// loops that don't cross themselves or each other, so that it can
        /// be given to united().  Every edge of the result is a piece of an
        /// edge of this shape, so curves stay curves, and pieces of the same
        /// line, circle or offset meeting end to end are joined into one.  Outer loops
        /// turn from the x axis toward the y axis and holes the other way,
        /// whichever way this shape's loops turn.  Points closer than
        /// `tolerance` count as the same, as united() takes it, and where
        /// `grid` is positive, every place edges meet is rounded to a
        /// multiple of it.
        [[nodiscard]] BRep simplified(T tolerance = T{}, T grid = T{}) const {
            if (tolerance <= T{}) {
                tolerance = defaultTolerance();
            }
            const BRep* const operands[] = {this};
            return arranged(operands, Rule{1, Operation::unite}, tolerance, grid);
        }

        /// The point at the place `s` along `edge`, from 0 at its start to 1 at its end.
        [[nodiscard]] static Vector<2, T> pointAlong(const Edge& edge, T s) noexcept { return pointAt(edge, s); }

        /// The way `edge` runs at the place `s` along it, its length how fast `s` moves along it.
        [[nodiscard]] static Vector<2, T> runningAt(const Edge& edge, T s) noexcept { return derivativeAt(edge, s); }

        /// The place along `edge` nearest `point`.
        [[nodiscard]] static T placeNearest(const Edge& edge, const Vector<2, T>& point) { return nearest(prepare(edge), point).first; }

        /// The stretch of `edge` between the places `from` and `to` along it.
        [[nodiscard]] static Edge part(const Edge& edge, T from, T to) { return piece(edge, from, to); }

        /// How many even steps an offset needs, lines through which stray from
        /// it by no more than `maxError`: a line through n even steps strays
        /// at most max|p''| / (8 n²), the largest second derivative taken from
        /// many samples, with a margin.
        [[nodiscard]] static std::size_t flatteningSteps(const OffsetCurve<T>& curve, T maxError) {
            const std::size_t samples = 4 * curve.steps();
            T bend{};
            for (std::size_t k = 0; k <= samples; ++k) {
                bend = std::max(bend, static_cast<T>(curve.secondAt(static_cast<T>(k) / static_cast<T>(samples)).magnitude()));
            }
            return std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(T{1.5} * bend / (T{8} * maxError)))));
        }

        /// The stretches of `edge` inside this shape, in order along it, as places from 0 at its
        /// start to 1 at its end: it is cut where the boundary crosses or touches it, and each
        /// piece whose middle the loops wind round is inside, those meeting being one.  Exact for a
        /// line or circular arc against lines and circular arcs, but for where they cross, which is
        /// found within defaultTolerance().
        [[nodiscard]] std::vector<std::pair<T, T>> stretchesInside(const Edge& edge) const {
            const T tolerance = defaultTolerance();
            std::vector<T> at{T{}, T{1}};
            const Box<2, T> box = edgeBox(edge);
            const Prepared mine = prepare(edge);
            for (const auto& loop : loops) {
                for (const auto& other : loop.edges) {
                    if (!overlap(box, edgeBox(other), tolerance)) {
                        continue;
                    }
                    for (const auto& crossing : crossings(mine, prepare(other), tolerance)) {
                        if (crossing.first > T{} && crossing.first < T{1}) {
                            at.push_back(crossing.first);
                        }
                    }
                }
            }
            std::ranges::sort(at);
            at.erase(std::ranges::unique(at).begin(), at.end());
            std::vector<std::pair<T, T>> out;
            for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                if (windingAt(pointAt(edge, (at[i] + at[i + 1]) / 2)) == 0) {
                    continue;
                }
                if (!out.empty() && out.back().second == at[i]) {
                    out.back().second = at[i + 1];
                } else {
                    out.emplace_back(at[i], at[i + 1]);
                }
            }
            return out;
        }

        /// `edge` run from its end to its start.
        [[nodiscard]] static Edge reversed(const Edge& edge) noexcept {
            return std::visit(
                [](const auto& e) -> Edge {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return Line<2, T>{e.end, e.start};
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return Bezier<2, T>{e.end, e.control2, e.control1, e.start};
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        return e.reversed();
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
        /// circular arcs give exact outlines of lines and arcs, as does a
        /// Bézier whose points all lie along a line, the capsule round the
        /// stretch of it the curve covers.  Elliptical arcs, other Béziers and
        /// offsets of either have sides that are their exact offsets, edges
        /// of their own kind (see OffsetCurve).  Where the edge bends tighter
        /// than `thickness / 2` an offset folds over itself between two
        /// cusps, and the outline trims the fold away where the offset
        /// crosses itself either side of it, or where it enters a cap's
        /// circle, so that no cusp is left in it.  A Bézier that stops and
        /// turns back is stroked in pieces either side of where it does.  A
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
                        if (std::abs(e.sweep.radians()) >= 2 * std::numbers::pi_v<T>) {
                            return strokeClosed(asOffset(e), h);
                        }
                        return strokeCurve(asOffset(e), h);
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        if (const auto line = straightened(e)) {
                            return strokeLine(*line, h);
                        }
                        std::vector<BRep> parts;
                        for (const Offset& piece : unstopped(e)) {
                            parts.push_back(strokeCurve(piece, h));
                        }
                        return parts.size() == 1 ? std::move(parts.front()) : united(std::span<const BRep>(parts));
                    } else {
                        if (wholeLoop(e)) {
                            return strokeClosed(e, h);
                        }
                        return strokeCurve(e, h);
                    }
                },
                edge);
        }

        /// The region a pen `thickness` wide covers drawn along every loop
        /// as `style` says: its ends, corners and dashes.  A loop that ends
        /// where it starts is stroked closed, joined there and with no ends;
        /// any other is an open run, as strokedRun() strokes it.  Round ends
        /// and corners without dashes give stroked(thickness, tolerance).
        [[nodiscard]] BRep stroked(T thickness, const StrokeStyle<T>& style, T tolerance = T{}) const {
            using Style = StrokeStyle<T>;
            if (style.cap == Style::Cap::round && style.join == Style::Join::round && !style.dashed()) {
                return stroked(thickness, tolerance);
            }
            std::vector<BRep> parts;
            for (const auto& loop : loops) {
                parts.push_back(strokedRun(loop.edges, loop.closed(), thickness, style, tolerance));
            }
            return parts.size() == 1 ? std::move(parts.front()) : united(std::span<const BRep>(parts), tolerance);
        }

        /// The region a pen `thickness` wide covers drawn along the run of
        /// `edges`, each starting where the one before it ends, as `style`
        /// says: the union of
        ///
        /// - each edge's body, swept by a line `thickness` long square across
        ///   it and centred on it;
        /// - at each corner, the join filling the gap the bodies leave on the
        ///   outside of the turn, found from the edges' directions there: a
        ///   wedge of a circle about the corner, a triangle cutting it off,
        ///   or the mitre carrying the outer sides on until they meet, a
        ///   triangle when that is longer than `mitreLimit` thicknesses;
        /// - at each end (of the run, and of each dash), a half circle about
        ///   it, a half square beyond it, or nothing.
        ///
        /// When `closed`, the last edge is joined to the first and the run
        /// has no ends, unless it is dashed, when it is dashed as an open
        /// run from the first edge's start.  Dashes are cut at exact lengths
        /// along lines and circular arcs, and along elliptical arcs and
        /// Béziers at lengths found numerically, far within `tolerance`.  A
        /// dash of no length, and a run whose edges all have none, is its
        /// caps alone: a circle when round, a square turned along the run (or
        /// along the x axis, when that has no direction) when square.  A
        /// dash that would start just where the run ends is not drawn.
        ///
        /// Every outline is exact.  An elliptical arc's, Bézier's or offset's
        /// body has its true offsets for sides, their folds trimmed as
        /// stroke() trims them; where it bends tighter than `thickness / 2`
        /// up to an end, the part of its body swept past the centres of
        /// curvature there is left out (it lies within any round cap or join
        /// there anyway).  Points
        /// closer than `tolerance` count as the same, as united() takes it,
        /// and corners turning by less than that over half the thickness
        /// are left unjoined.  A thickness of zero or less gives an empty
        /// shape.
        [[nodiscard]] static BRep strokedRun(std::span<const Edge> edges, bool closed, T thickness, const StrokeStyle<T>& style, T tolerance = T{}) {
            using Style = StrokeStyle<T>;
            const T h = thickness / 2;
            if (!(h > T{}) || edges.empty()) {
                return {};
            }
            std::vector<Edge> run;
            for (const Edge& edge : edges) {
                if (!pointLike(edge)) {
                    run.push_back(edge);
                }
            }
            const bool round = style.cap == Style::Cap::round && style.join == Style::Join::round;
            std::vector<BRep> parts;
            // An open run of edges, one dash or the whole run.
            const auto openRun = [&](std::vector<Edge> pieces) {
                if (round) {
                    parts.push_back(BRep{{Loop{std::move(pieces)}}}.stroked(thickness, tolerance));
                } else {
                    runParts(pieces, false, h, style, tolerance, parts);
                }
            };
            if (!style.dashed()) {
                if (run.empty()) {
                    parts.push_back(dot(startPoint(edges.front()), Vector<2, T>(T{1}, T{}), h, style.cap));
                } else if (closed && round) {
                    parts.push_back(BRep{{Loop{run}}}.stroked(thickness, tolerance));
                } else if (closed) {
                    runParts(run, true, h, style, tolerance, parts);
                } else {
                    openRun(std::move(run));
                }
                return parts.size() == 1 ? std::move(parts.front()) : united(std::span<const BRep>(parts), tolerance);
            }
            for (Dash& dash : dashesOf(run, run.empty() ? startPoint(edges.front()) : startPoint(run.front()), style)) {
                if (dash.edges.empty()) {
                    parts.push_back(dot(dash.point, dash.direction, h, style.cap));
                } else {
                    openRun(std::move(dash.edges));
                }
            }
            return united(std::span<const BRep>(parts), tolerance);
        }

        /// The pieces making up the region strokedRun() gives, not united:
        /// each edge's body, each corner's join and each end's cap, for the
        /// whole run or each dash, as strokedRun() finds them, but for round
        /// ends and corners together a disk about every end and corner in
        /// their place.  The pieces overlap, and each may wind either way
        /// round (its signed area says which), so they are for a consumer
        /// that fills each by the non-zero winding rule, turned to wind
        /// positively, and paints where any is filled: their union, without
        /// the cost of uniting them, as a rasteriser does.  Arguments are as
        /// strokedRun() takes them.
        [[nodiscard]] static std::vector<BRep> strokedRunParts(std::span<const Edge> edges, bool closed, T thickness, const StrokeStyle<T>& style,
                                                               T tolerance = T{}) {
            using Style = StrokeStyle<T>;
            const T h = thickness / 2;
            if (!(h > T{}) || edges.empty()) {
                return {};
            }
            std::vector<Edge> run;
            for (const Edge& edge : edges) {
                if (!pointLike(edge)) {
                    run.push_back(edge);
                }
            }
            const bool round = style.cap == Style::Cap::round && style.join == Style::Join::round;
            std::vector<BRep> parts;
            const auto pieces = [&](const std::vector<Edge>& piece, bool loop) {
                if (round) {
                    roundParts(piece, loop, h, parts);
                } else {
                    runParts(piece, loop, h, style, tolerance, parts);
                }
            };
            if (!style.dashed()) {
                if (run.empty()) {
                    parts.push_back(dot(startPoint(edges.front()), Vector<2, T>(T{1}, T{}), h, style.cap));
                } else {
                    pieces(run, closed);
                }
                return parts;
            }
            for (Dash& dash : dashesOf(run, run.empty() ? startPoint(edges.front()) : startPoint(run.front()), style)) {
                if (dash.edges.empty()) {
                    parts.push_back(dot(dash.point, dash.direction, h, style.cap));
                } else {
                    pieces(dash.edges, false);
                }
            }
            return parts;
        }

        /// The pieces making up the region stroked(thickness, style,
        /// tolerance) gives, not united: strokedRunParts() of every loop,
        /// for the same use.
        [[nodiscard]] std::vector<BRep> strokedParts(T thickness, const StrokeStyle<T>& style, T tolerance = T{}) const {
            std::vector<BRep> parts;
            for (const auto& loop : loops) {
                for (BRep& part : strokedRunParts(loop.edges, loop.closed(), thickness, style, tolerance)) {
                    parts.push_back(std::move(part));
                }
            }
            return parts;
        }

        /// The region within `thickness / 2` of any edge of this shape, as
        /// stroke() gives it for each edge, joined into one: the outline a pen
        /// of that width draws along every loop, with rounded corners, its
        /// sides exact offsets of the edges.
        /// An edge that stays within four times the tolerance of its start,
        /// in a loop with one that doesn't, is left out: the strokes either
        /// side of it end in round caps covering it to within that, where a
        /// stroke so small could come apart from them as they are united.
        /// Points closer than `tolerance` count as the same, as united()
        /// takes it.
        [[nodiscard]] BRep stroked(T thickness, T tolerance = T{}) const {
            const T h = thickness / 2;
            if (!(h > T{})) {
                return {};
            }
            // How far apart the ends of pieces may be that uniting the
            // strokes still joins (see combined()), and whether an edge
            // stays that close to its start.
            const T reach = 4 * (tolerance > T{} ? tolerance : defaultTolerance());
            const auto tiny = [&](const Edge& edge) {
                const Box<2, T> box = std::visit([](const auto& e) { return Box<2, T>{e.boundingBox()}; }, edge);
                return (box.max() - box.min()).magnitude() <= reach;
            };
            // Lines and Béziers joined end to end are outlined in one piece:
            // along the right of the run, round its end, back along its left
            // and round its start, joined at each joint by an arc about it
            // on the outside of the turn and a chord on the inside.  That
            // sums the edges' strokes but for their caps at each joint, and
            // trading those two half turns for an arc and a chord turning as
            // far one way as the other winds once less round the points
            // within h of the joint, which both strokes wind round, and once
            // more round the sliver between the chord and the arc it stands
            // in for.  So the outline winds round just the points the
            // strokes cover, and simplified() trims away where it folds over
            // itself on the inside of a turn.  (An arc on the inside would
            // double back along the sides it joins, touching them, which
            // cannot be split to full precision.)  Runs are cut, round at
            // both ends, where they turn nearly back on themselves, since
            // their sides there run along each other, and every few edges,
            // so that each outline is trimmed apart from the far side of the
            // shape.  Every other edge is stroked on its own.
            constexpr std::size_t longest = 8;
            std::vector<BRep> parts;
            const auto meets = [&](const Vector<2, T>& a, const Vector<2, T>& b) { return (a - b).magnitude() <= tolerance; };
            // A Bézier that bends tighter than h has an offset that folds
            // back on itself in cusps, whose sides touch where they meet, so
            // one bending tighter than 2h anywhere is stroked on its own.
            const auto chained = [&](const Edge& edge) {
                if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                    return line->start != line->end;
                }
                const auto* curve = std::get_if<Bezier<2, T>>(&edge);
                if (!curve || !stops(*curve).empty()) {
                    return false;
                }
                for (int k = 0; k <= 32; ++k) {
                    const Jet j = bezierJet(*curve, static_cast<T>(k) / 32);
                    const T speed = static_cast<T>(j.first.magnitude());
                    if (!(speed > T{}) || 2 * h * std::abs(cross(j.first, j.second)) >= speed * speed * speed) {
                        return false;
                    }
                }
                return true;
            };
            // A Bézier along a line, running one way from its start to its
            // end, as the default font draws straight strokes, is taken as
            // that line, as stroke() takes it.  Its sides are then lines too:
            // another stroke's cap ending on its middle touches them at the
            // cap's own middle, where uniting the two finds the touch, which
            // it can miss on curves.
            const auto straight = [](const Edge& edge) -> Edge {
                const auto* curve = std::get_if<Bezier<2, T>>(&edge);
                if (!curve || !straightened(*curve)) {
                    return edge;
                }
                const Vector<2, T> along = curve->end - curve->start;
                if (along == Vector<2, T>{} || (curve->control1 - curve->start).dot(along) < T{} || (curve->control2 - curve->control1).dot(along) < T{} ||
                    (curve->end - curve->control2).dot(along) < T{}) {
                    return edge;
                }
                return Line<2, T>{curve->start, curve->end};
            };
            // Which way an edge runs at its start and at its end.
            const auto tangents = [](const Edge& edge) {
                if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                    return std::pair{line->direction(), line->direction()};
                }
                const auto& curve = std::get<Bezier<2, T>>(edge);
                return std::pair{heading(bezierJet(curve, T{}), false), heading(bezierJet(curve, T{1}), true)};
            };
            // The edge moved `offset` to its left.
            const auto side = [&](const Edge& edge, T offset, std::vector<Edge>& out) {
                if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                    const Vector<2, T> normal = leftOf(line->direction()) * offset;
                    out.emplace_back(Line<2, T>{line->start + normal, line->end + normal});
                    return;
                }
                out.emplace_back(Offset{std::get<Bezier<2, T>>(edge), offset, T{}, T{1}});
            };
            // Whether `next` turns nearly back along `edge`.
            const auto reverses = [&](const Edge& edge, const Edge& next) {
                const Vector<2, T> from = tangents(edge).second;
                const Vector<2, T> to = tangents(next).first;
                return from.dot(to) < T{-0.9} * from.magnitude() * to.magnitude();
            };
            // On the inside of a turn between lines, the sides are cut where
            // they cross instead, when they do, so the outline doesn't fold
            // there: a fold barely turning is a sliver narrower than
            // simplified() can tell from a line.  `pending` says the last of
            // `out` waits to be cut against the side that follows it, here
            // its first (`at`) or the last.
            const auto cut = [&](std::vector<Edge>& out, std::size_t first, std::size_t second, const Line<2, T>& chord) {
                auto& a = std::get<Line<2, T>>(out[first]);
                auto& b = std::get<Line<2, T>>(out[second]);
                const Vector<2, T> r = a.direction();
                const Vector<2, T> d = b.direction();
                const T denominator = cross(r, d);
                if (denominator != T{}) {
                    const T u = cross(b.start - a.start, d) / denominator;
                    const T v = cross(b.start - a.start, r) / denominator;
                    if (u > T{} && u < T{1} && v > T{} && v < T{1}) {
                        const Vector<2, T> point = a.start + r * u;
                        a.end = point;
                        b.start = point;
                        return;
                    }
                }
                out.insert(out.begin() + static_cast<std::ptrdiff_t>(second), Edge{chord});
            };
            const auto outline = [&](std::span<const Edge> run, bool closed) {
                Loop right;
                std::vector<Edge> left;
                std::optional<Line<2, T>> pendingRight;
                std::optional<Line<2, T>> pendingLeft;
                for (std::size_t k = 0; k < run.size(); ++k) {
                    side(run[k], -h, right.edges);
                    side(run[k], h, left);
                    if (pendingRight) {
                        cut(right.edges, right.edges.size() - 2, right.edges.size() - 1, *pendingRight);
                        pendingRight.reset();
                    }
                    if (pendingLeft) {
                        cut(left, left.size() - 2, left.size() - 1, *pendingLeft);
                        pendingLeft.reset();
                    }
                    if (k + 1 < run.size() || closed) {
                        const Edge& next = run[(k + 1) % run.size()];
                        const Vector<2, T> from = tangents(run[k]).second;
                        const Vector<2, T> to = tangents(next).first;
                        const T turn = std::atan2(cross(from, to), from.dot(to));
                        // A chord stands in for the arc on the outside too
                        // where the run barely turns, short of it by at most
                        // h turn^2 / 8.
                        const Vector<2, T> at = endPoint(run[k]);
                        const bool round = std::abs(turn) > T{1} / 1024;
                        const bool lines = std::holds_alternative<Line<2, T>>(run[k]) && std::holds_alternative<Line<2, T>>(next);
                        const auto join = [&](T offset, bool outside, std::vector<Edge>& out, std::optional<Line<2, T>>& pending) {
                            const Line<2, T> chord{at + leftOf(from) * (offset * h), at + leftOf(to) * (offset * h)};
                            if (outside && round) {
                                out.emplace_back(Arc<T>{at, h, direction(leftOf(from) * offset), Angle<T>::radians(turn)});
                            } else if (!outside && lines) {
                                pending = chord;
                            } else {
                                out.emplace_back(chord);
                            }
                        };
                        if (turn != T{}) {
                            join(T{-1}, turn > T{}, right.edges, pendingRight);
                            join(T{1}, turn < T{}, left, pendingLeft);
                        }
                    }
                }
                // A closed run's last joint, cut against its first sides.
                if (pendingRight) {
                    right.edges.insert(right.edges.begin(), right.edges.back());
                    right.edges.pop_back();
                    cut(right.edges, 0, 1, *pendingRight);
                }
                if (pendingLeft) {
                    left.insert(left.begin(), left.back());
                    left.pop_back();
                    cut(left, 0, 1, *pendingLeft);
                }
                // The left side runs back.
                Loop back;
                for (auto it = left.rbegin(); it != left.rend(); ++it) {
                    back.edges.push_back(reversed(*it));
                }
                if (closed) {
                    parts.push_back(BRep{{std::move(right), std::move(back)}}.simplified(tolerance));
                    return;
                }
                right.edges.emplace_back(cap(endPoint(run.back()), leftOf(tangents(run.back()).second) * T{-1}, h));
                right.edges.insert(right.edges.end(), back.edges.begin(), back.edges.end());
                right.edges.emplace_back(cap(startPoint(run.front()), leftOf(tangents(run.front()).first), h));
                parts.push_back(BRep{{std::move(right)}}.simplified(tolerance));
            };
            for (const auto& loop : loops) {
                std::vector<Edge> run;
                bool wholeLoop = true;
                const auto finish = [&](bool closed) {
                    if (!run.empty()) {
                        outline(run, closed);
                        run.clear();
                    }
                };
                const bool skipTiny = !std::ranges::all_of(loop.edges, tiny);
                for (const auto& given : loop.edges) {
                    // The run stops either side of a tiny edge left out, so
                    // its strokes end in caps there.
                    if (skipTiny && tiny(given)) {
                        wholeLoop = false;
                        finish(false);
                        continue;
                    }
                    const Edge edge = straight(given);
                    if (!chained(edge)) {
                        wholeLoop = false;
                        finish(false);
                        if (BRep part = stroke(edge, thickness); !part.loops.empty()) {
                            parts.push_back(std::move(part));
                        }
                        continue;
                    }
                    if (!run.empty() && (run.size() == longest || !meets(endPoint(run.back()), startPoint(edge)) || reverses(run.back(), edge))) {
                        wholeLoop = false;
                        finish(false);
                    }
                    run.push_back(edge);
                }
                finish(wholeLoop && run.size() > 1 && meets(endPoint(run.back()), startPoint(run.front())) && !reverses(run.back(), run.front()));
            }
            if (parts.empty()) {
                return {};
            }
            if (parts.size() == 1) {
                return std::move(parts.front());
            }
            // All joined in one pass, so every edge is cut and sorted once.
            return united(std::span<const BRep>(parts), tolerance);
        }

        /// How many times the loops wind round `point`, each turning from the
        /// x axis toward the y axis counting one and each turning the other
        /// way minus one: nonzero inside a shape whose loops turn as
        /// simplified() leaves them, zero outside.  A point on the boundary
        /// may count either way.
        [[nodiscard]] int windingAt(const Vector<2, T>& point) const {
            const T tolerance = defaultTolerance();
            int out = 0;
            for (const auto& loop : loops) {
                for (std::size_t k = 0; k < loop.edges.size(); ++k) {
                    out += windingOfEdge(loop, k, point, tolerance);
                }
            }
            return out;
        }

        /// How far `point` is from the nearest edge.
        [[nodiscard]] T distanceTo(const Vector<2, T>& point) const {
            T best = std::numeric_limits<T>::max();
            for (const auto& loop : loops) {
                for (const auto& edge : loop.edges) {
                    const auto outside = [&](const Box<2, T>& box) {
                        T out{};
                        for (std::size_t k = 0; k < 2; ++k) {
                            out = std::max({out, box.start[k] - point[k], point[k] - box.end[k]});
                        }
                        return out;
                    };
                    if (const auto circle = circleBox(edge); circle && outside(*circle) >= best) {
                        continue;
                    }
                    if (outside(edgeBox(edge)) < best) {
                        best = std::min(best, nearest(prepare(edge), point).second);
                    }
                }
            }
            return best;
        }

        /// How many times the loops wind round each of `points`, as
        /// windingAt() counts it, found for them all together: the edges
        /// prepared once, with a tree of their boxes, and those wholly to the
        /// right of the points counted in one sweep (see windings()).
        [[nodiscard]] std::vector<int> windingsAt(std::span<const Vector<2, T>> points) const {
            const std::vector<Vector<2, T>> all(points.begin(), points.end());
            return windings(indexed(*this, all.size(), defaultTolerance()), all);
        }

        /// Whether each of `points` is further than `distance` from every
        /// edge, as distanceTo() measures it, found for them all together:
        /// only the edges whose boxes come within `distance` of a point,
        /// found through a tree of them, are measured from it.
        [[nodiscard]] std::vector<bool> beyond(std::span<const Vector<2, T>> points, T distance) const {
            const Indexed shape = indexed(*this, points.size(), defaultTolerance());
            std::vector<bool> out(points.size(), true);
            for (std::size_t i = 0; i < points.size(); ++i) {
                const Vector<2, T>& point = points[i];
                visitNear(shape, grown({point, point}, distance), [&](std::size_t k) {
                    if (out[i] && nearest(shape.edges[k], point).second <= distance) {
                        out[i] = false;
                    }
                });
            }
            return out;
        }

        /// Whether this shape and `other` meet: share some area, or touch
        /// along an edge or at a point, with no gap between them.  Points
        /// closer than `tolerance` count as the same, as united() takes
        /// them; by default only rounding separates them.
        [[nodiscard]] bool meets(const BRep& other, T tolerance = T{}) const {
            if (loops.empty() || other.loops.empty()) {
                return false;
            }
            if (tolerance <= T{}) {
                tolerance = std::max(defaultTolerance(), other.defaultTolerance());
            }
            const Box<2, T> box = boundingBox();
            const Box<2, T> otherBox = other.boundingBox();
            if (!overlap(box, otherBox, tolerance)) {
                return false;
            }
            // Boundaries that meet: a pair of edges near each other that
            // cross, or whose closest approach is no gap.  That approach is
            // found along the first edge, from evenly spaced points, by
            // closing in on each nearest of them: near a touch the distance
            // falls toward it one way and rises the other, even where the
            // edges only graze.  Only an edge whose box reaches the other
            // shape's can be near one of its edges, so only those are
            // prepared.
            const auto isNear = [&](const BRep& shape, const Box<2, T>& reach) {
                std::vector<Prepared> out;
                for (const auto& loop : shape.loops) {
                    for (const auto& edge : loop.edges) {
                        if (overlap(edgeBox(edge), reach, tolerance)) {
                            out.push_back(prepare(edge));
                        }
                    }
                }
                return out;
            };
            const std::vector<Prepared> mine = isNear(*this, otherBox);
            const std::vector<Prepared> theirs = isNear(other, box);
            for (const Prepared& a : mine) {
                for (const Prepared& b : theirs) {
                    if (!overlap(a.box, b.box, tolerance)) {
                        continue;
                    }
                    if (!crossings(a, b, tolerance).empty()) {
                        return true;
                    }
                    if (const auto least = closestApproach(a, b)) {
                        if (*least <= tolerance) {
                            return true;
                        }
                        continue;
                    }
                    const auto apart = [&](T s) { return nearest(b, pointAt(a.edge, s)).second; };
                    const std::size_t pieces = std::max<std::size_t>(a.pieces, 8);
                    std::vector<T> gaps(pieces + 1);
                    for (std::size_t k = 0; k <= pieces; ++k) {
                        gaps[k] = apart(static_cast<T>(k) / static_cast<T>(pieces));
                        if (gaps[k] <= tolerance) {
                            return true;
                        }
                    }
                    for (std::size_t k = 0; k <= pieces; ++k) {
                        if ((k > 0 && gaps[k - 1] < gaps[k]) || (k < pieces && gaps[k + 1] < gaps[k])) {
                            continue;
                        }
                        T lo = static_cast<T>(k == 0 ? 0 : k - 1) / static_cast<T>(pieces);
                        T hi = static_cast<T>(std::min(k + 1, pieces)) / static_cast<T>(pieces);
                        for (int n = 0; n < 100 && hi - lo > std::numeric_limits<T>::epsilon(); ++n) {
                            const T left = lo + (hi - lo) / 3;
                            const T right = hi - (hi - lo) / 3;
                            const T atLeft = apart(left);
                            const T atRight = apart(right);
                            if (std::min(atLeft, atRight) <= tolerance) {
                                return true;
                            }
                            if (atLeft < atRight) {
                                hi = right;
                            } else {
                                lo = left;
                            }
                        }
                    }
                }
            }
            // Boundaries apart: one wholly inside the other, or apart.
            return other.windingAt(startPoint(loops.front().edges.front())) != 0 || windingAt(startPoint(other.loops.front().edges.front())) != 0;
        }

        /// A point on the boundary of each of two shapes, and how far apart they are.
        struct Approach {
            Vector<2, T> here;   ///< The point on this shape.
            Vector<2, T> there;  ///< The point on the other.
            T distance{};        ///< The distance between them.
        };

        /// A shape made ready to measure others against, finding the edges near
        /// what is measured through a tree of their boxes rather than by looking
        /// through them all, as a shape of many edges needs when many others are
        /// measured against it.  The shape must outlive this, unchanged.  May be
        /// used from several threads at once.
        class Measure {
        public:
            /// `shape`, made ready.
            explicit Measure(const BRep& shape) : _shape(&shape), _tolerance(shape.defaultTolerance()) {
                std::vector<Box<2, T>> boxes;
                boxes.reserve(edgeCount(shape));
                _places.reserve(boxes.capacity());
                const Vector<2, T> height{T{}, 2 * _tolerance};
                for (std::size_t l = 0; l < shape.loops.size(); ++l) {
                    const auto& edges = shape.loops[l].edges;
                    for (std::size_t k = 0; k < edges.size(); ++k) {
                        const Box<2, T> box = edgeBox(edges[k]);
                        // As high as windingOfEdge() looks, so that a ray finds it.
                        boxes.push_back({box.start - height, box.end + height});
                        _places.push_back({l, k});
                    }
                }
                if (boxes.size() > treeWorthwhile) {
                    _tree.emplace(boxes);
                } else {
                    _boxes = std::move(boxes);
                }
            }

            /// Measures `shape` from now on: the shape it was made of, copied or
            /// moved to another place.
            void setShape(const BRep& shape) noexcept { _shape = &shape; }

            /// How many times the loops wind round `point`, as BRep::windingAt() counts it.
            [[nodiscard]] int windingAt(const Vector<2, T>& point) const {
                int out = 0;
                visitNear({point, {std::numeric_limits<T>::max(), point.y()}}, [&](std::size_t i) {
                    out += windingOfEdge(_shape->loops[_places[i].loop], _places[i].edge, point, _tolerance);
                });
                return out;
            }

            /// Calls `visit` with an Approach for each place an edge of `other` and
            /// an edge of the shape come closest, of the edges coming within
            /// `within` of each other (and perhaps a few further apart): where they
            /// cross, at their ends, and where the line between them is square to
            /// both.  So the least distance visited is how close the boundaries
            /// come, if that is within `within`.  In no particular order.
            template <class Visit>
            void forEachApproach(const BRep& other, T within, Visit&& visit) const {
                for (const auto& loop : other.loops) {
                    for (const auto& edge : loop.edges) {
                        std::optional<Prepared> theirs;
                        visitNear(grown(edgeBox(edge), within), [&](std::size_t i) {
                            if (!theirs) {
                                theirs = prepare(edge);
                            }
                            approaches(prepare(_shape->loops[_places[i].loop].edges[_places[i].edge]), *theirs, _tolerance, visit);
                        });
                    }
                }
            }

        private:
            /// Fewer edges than this are as quickly looked through one by one.
            static constexpr std::size_t treeWorthwhile = 16;

            struct Place {
                std::size_t loop = 0;
                std::size_t edge = 0;
            };

            template <class F>
            void visitNear(const Box<2, T>& region, F&& visit) const {
                if (_tree) {
                    (void)_tree->anyOverlapping(region, [&](std::size_t i) {
                        visit(i);
                        return false;
                    });
                    return;
                }
                for (std::size_t i = 0; i < _boxes.size(); ++i) {
                    if (overlap(_boxes[i], region, T{})) {
                        visit(i);
                    }
                }
            }

            const BRep* _shape;
            T _tolerance;
            std::vector<Place> _places;
            std::optional<BoxTree<2, T>> _tree;
            std::vector<Box<2, T>> _boxes;
        };

        /// The point of the region (its boundary included) least by x and then
        /// by y among those whose coordinates are whole multiples of `spacing`;
        /// none when it is too thin to hold one in its first `columns` multiples
        /// of x.  Coordinates within a thousandth of `spacing` of a multiple
        /// count as on it, so rounding does not move the result off it.
        [[nodiscard]] std::optional<Vector<2, T>> leastGridPoint(T spacing, std::size_t columns = 4096) const {
            if (loops.empty()) {
                return std::nullopt;
            }
            const Box<2, T> box = boundingBox();
            const T tolerance = defaultTolerance();
            const T slack = spacing / 1000;
            const Measure measure(*this);
            std::vector<Prepared> edges;
            edges.reserve(edgeCount(*this));
            for (const auto& loop : loops) {
                for (const auto& edge : loop.edges) {
                    edges.push_back(prepare(edge));
                }
            }
            const auto onGrid = [&](T value) { return std::round(value / spacing) * spacing; };
            std::vector<T> heights;
            T x = std::ceil((box.start.x() - slack) / spacing);
            for (std::size_t column = 0; column < columns && x * spacing <= box.end.x() + slack; ++column, x += 1) {
                const T at = x * spacing;
                // Where the column meets the boundary, from the lowest up.
                const Prepared line = prepare(Edge{Line<2, T>{{at, box.start.y() - 1}, {at, box.end.y() + 1}}});
                heights.clear();
                for (const Prepared& edge : edges) {
                    if (edge.box.start.x() > at + slack || edge.box.end.x() < at - slack) {
                        continue;
                    }
                    for (const auto& [s, t] : crossings(line, edge, tolerance)) {
                        heights.push_back(pointAt(edge.edge, t).y());
                    }
                    for (const auto& end : {edge.first, edge.last}) {
                        if (std::abs(end.x() - at) <= slack) {
                            heights.push_back(end.y());
                        }
                    }
                }
                std::ranges::sort(heights);
                for (std::size_t i = 0; i < heights.size(); ++i) {
                    const T low = heights[i];
                    if (std::abs(onGrid(low) - low) <= slack) {
                        return Vector<2, T>{at, onGrid(low)};
                    }
                    if (i + 1 == heights.size()) {
                        break;
                    }
                    const T high = heights[i + 1];
                    const T next = std::ceil(low / spacing) * spacing;
                    if (next > high + slack) {
                        continue;
                    }
                    // In the region if it lies to one side or the other of the
                    // column there, as it may along a boundary running up it.
                    const T middle = (low + high) / 2;
                    if (measure.windingAt({at + spacing / 16, middle}) != 0 || measure.windingAt({at - spacing / 16, middle}) != 0) {
                        return Vector<2, T>{at, next};
                    }
                }
            }
            return std::nullopt;
        }

        /// The shape's separate parts: each outer loop (one with positive
        /// signedArea()) with the holes directly inside it, those turning the
        /// other way.  The loops should not cross, as simplified() leaves
        /// them; a hole inside no outer loop is dropped.
        [[nodiscard]] std::vector<BRep> components() const {
            std::vector<BRep> out;
            std::vector<T> areas;
            std::vector<const Loop*> holes;
            for (const auto& loop : loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                if (const T area = loop.signedArea(); area > T{}) {
                    out.push_back(BRep{{loop}});
                    areas.push_back(area);
                } else {
                    holes.push_back(&loop);
                }
            }
            // Each hole goes in the outer loop of least area (the first of
            // those) that winds round the middle of its first edge.  The
            // outer loops are tried smallest first, each prepared once and
            // asked about every hole not yet placed that its box reaches,
            // all together (see windings()): no edge's ray crosses a loop
            // from a point beyond its box's right or above or below it.
            std::vector<Vector<2, T>> points;
            points.reserve(holes.size());
            for (const Loop* hole : holes) {
                points.push_back(pointAt(hole->edges.front(), T{1} / 2));
            }
            std::vector<std::size_t> order(out.size());
            for (std::size_t i = 0; i < order.size(); ++i) {
                order[i] = i;
            }
            std::ranges::stable_sort(order, {}, [&](std::size_t i) { return areas[i]; });
            std::vector<std::optional<std::size_t>> owners(holes.size());
            std::vector<std::size_t> waiting(holes.size());
            for (std::size_t j = 0; j < waiting.size(); ++j) {
                waiting[j] = j;
            }
            for (const std::size_t i : order) {
                if (waiting.empty()) {
                    break;
                }
                const Box<2, T> box = out[i].boundingBox();
                std::vector<std::size_t> reached;
                std::vector<Vector<2, T>> at;
                for (const std::size_t j : waiting) {
                    const Vector<2, T>& point = points[j];
                    if (!(point.x() > box.end.x() || point.y() < box.start.y() || point.y() > box.end.y())) {
                        reached.push_back(j);
                        at.push_back(point);
                    }
                }
                if (reached.empty()) {
                    continue;
                }
                const std::vector<int> counts = windings(indexed(out[i], at.size(), out[i].defaultTolerance()), at);
                for (std::size_t r = 0; r < reached.size(); ++r) {
                    if (counts[r] != 0) {
                        owners[reached[r]] = i;
                    }
                }
                std::erase_if(waiting, [&](std::size_t j) { return owners[j].has_value(); });
            }
            for (std::size_t j = 0; j < holes.size(); ++j) {
                if (owners[j]) {
                    out[*owners[j]].loops.push_back(*holes[j]);
                }
            }
            return out;
        }

        /// The shape with each outer loop and the holes inside it (see
        /// components()) joined into one loop, as formats holding a region
        /// as a single outline need it: each hole, from its point furthest
        /// toward +x, is bridged along +x to the nearest boundary beyond, by
        /// a line there and the same line back.  The bridges have no width,
        /// so the region is unchanged; every other edge is a piece of an
        /// edge of this shape, so curves stay curves.  Holes are bridged
        /// furthest toward +x first, so no bridge crosses a hole.
        [[nodiscard]] BRep fractured() const {
            const T tolerance = defaultTolerance();
            const auto empty = [&](const Edge& edge) { return (pointAt(edge, T{1} / 2) - startPoint(edge)).magnitude() <= tolerance; };
            const auto add = [&](std::vector<Edge>& edges, const Edge& edge) {
                if (!empty(edge)) {
                    edges.push_back(edge);
                }
            };
            BRep out;
            for (BRep part : components()) {
                std::vector<Edge> merged = std::move(part.loops.front().edges);
                std::vector<Loop> holes(std::make_move_iterator(part.loops.begin() + 1), std::make_move_iterator(part.loops.end()));
                const auto right = [](const Loop& loop) { return BRep{{loop}}.boundingBox().end.x(); };
                std::ranges::sort(holes, [&](const Loop& a, const Loop& b) { return right(a) > right(b); });
                for (const Loop& hole : holes) {
                    // The hole's point furthest toward +x: the end of a line,
                    // or a curve's, closed in on from its nearest sample.
                    std::size_t k = 0;
                    T s{};
                    T x = std::numeric_limits<T>::lowest();
                    for (std::size_t i = 0; i < hole.edges.size(); ++i) {
                        const Edge& edge = hole.edges[i];
                        if (edgeBox(edge).end.x() < x) {
                            continue;
                        }
                        const std::size_t count = std::holds_alternative<Line<2, T>>(edge) ? 1 : 64;
                        for (std::size_t j = 0; j <= count; ++j) {
                            const T at = static_cast<T>(j) / static_cast<T>(count);
                            if (const T here = pointAt(edge, at).x(); here > x) {
                                x = here;
                                k = i;
                                s = at;
                            }
                        }
                    }
                    if (!std::holds_alternative<Line<2, T>>(hole.edges[k])) {
                        T lo = std::max(T{}, s - T{1} / 64);
                        T hi = std::min(T{1}, s + T{1} / 64);
                        for (int n = 0; n < 80; ++n) {
                            const T a = lo + (hi - lo) / 3;
                            const T b = hi - (hi - lo) / 3;
                            if (pointAt(hole.edges[k], a).x() < pointAt(hole.edges[k], b).x()) {
                                lo = a;
                            } else {
                                hi = b;
                            }
                        }
                        s = (lo + hi) / 2;
                    }
                    // The hole, run from that point round to it again.
                    std::vector<Edge> around;
                    add(around, piece(hole.edges[k], s, T{1}));
                    for (std::size_t i = 1; i < hole.edges.size(); ++i) {
                        add(around, hole.edges[(k + i) % hole.edges.size()]);
                    }
                    add(around, piece(hole.edges[k], T{}, s));
                    if (around.empty()) {
                        continue;
                    }
                    const Vector<2, T> from = startPoint(around.front());
                    // The nearest crossing of the ray from it toward +x.
                    std::optional<std::pair<std::size_t, T>> hit;
                    T nearest = std::numeric_limits<T>::max();
                    for (std::size_t i = 0; i < merged.size(); ++i) {
                        const Edge& edge = merged[i];
                        const Box<2, T> box = edgeBox(edge);
                        if (box.end.x() < from.x() - tolerance || box.start.y() > from.y() || box.end.y() < from.y()) {
                            continue;
                        }
                        const Turns turns = yTurns(edge);
                        for (std::size_t j = 0; j + 1 < turns.size(); ++j) {
                            T lo = turns[j];
                            T hi = turns[j + 1];
                            const T y0 = pointAt(edge, lo).y() - from.y();
                            const T y1 = pointAt(edge, hi).y() - from.y();
                            if ((y0 > T{} && y1 > T{}) || (y0 < T{} && y1 < T{}) || y0 == y1) {
                                continue;
                            }
                            for (int n = 0; n < 80; ++n) {
                                const T mid = (lo + hi) / 2;
                                ((pointAt(edge, mid).y() - from.y() <= T{}) == (y0 <= T{}) ? lo : hi) = mid;
                            }
                            const T at = (lo + hi) / 2;
                            if (const T crossing = pointAt(edge, at).x(); crossing >= from.x() - tolerance && crossing < nearest) {
                                nearest = crossing;
                                hit = std::pair{i, at};
                            }
                        }
                    }
                    if (!hit) {
                        out.loops.push_back(Loop{std::move(around)});
                        continue;
                    }
                    const auto [i, at] = *hit;
                    std::vector<Edge> next(merged.begin(), merged.begin() + static_cast<std::ptrdiff_t>(i));
                    const Edge before = piece(merged[i], T{}, at);
                    add(next, before);
                    const Vector<2, T> to = endPoint(before);
                    add(next, Line<2, T>{to, from});
                    next.insert(next.end(), around.begin(), around.end());
                    add(next, Line<2, T>{from, to});
                    add(next, piece(merged[i], at, T{1}));
                    next.insert(next.end(), merged.begin() + static_cast<std::ptrdiff_t>(i) + 1, merged.end());
                    merged = std::move(next);
                }
                out.loops.push_back(Loop{std::move(merged)});
            }
            return out;
        }

        /// This shape with each curve replaced by lines through points on it,
        /// close enough together that no line strays more than `tolerance`
        /// from the curve, for formats and consumers that hold only straight
        /// edges.  A circular arc is divided evenly by angle, the angle set by
        /// how far a chord sags below its arc; an elliptical arc likewise, as
        /// a circular arc of its larger radius; a Bézier evenly by its
        /// parameter, as many pieces as the bound on its second derivative
        /// needs.  A full turn has at least three pieces, so no loop
        /// collapses.  Lines are kept as they are, and a tolerance of zero or
        /// less leaves the shape as it is.
        [[nodiscard]] BRep flattened(T tolerance) const { return flattenedBy(tolerance, false); }

        /// As flattened(), but keeping circular arcs from adding to the shape.  A
        /// chord of an arc bulging into the shape, as round a hole, reaches past the
        /// arc into what the shape leaves clear, so such an arc is replaced by lines
        /// tangent to it instead, no further from it than `tolerance`.  So a shape
        /// made to keep clear of something still does when written as lines.  Other
        /// curves are as flattened() leaves them, as nothing here needs better.
        [[nodiscard]] BRep flattenedWithin(T tolerance) const { return flattenedBy(tolerance, true); }

        /// The shape as lists of points, for renderers, meshers and other
        /// geometry libraries: a polygon for each outer loop, in the order of
        /// `loops`, with the holes directly inside it (see components()), so
        /// an island in a hole is a polygon of its own.  Curves are replaced by
        /// lines within `tolerance` of them, as flattened() replaces them; call
        /// flattenedWithin() first for lines that add nothing to the shape.  A
        /// tolerance of zero or less picks a ten-thousandth of the shape's
        /// larger side.
        ///
        /// Each corner is given once: a loop's first point is not repeated at
        /// its end, whether the edge closing the loop is there or left out.
        /// Outlines have a positive signed area (see Polygon::signedArea()),
        /// turning from the x axis toward the y axis, and holes a negative one;
        /// a shape whose loops enclose a negative area together is turned
        /// round first, as united() turns it.  Loops of fewer than three
        /// distinct points, or enclosing no area, are left out.
        ///
        /// The loops should not cross, and should turn one way for outlines
        /// and the other for holes: a hole inside no outline is dropped.  Call
        /// simplified() first for a shape that may not be so.
        [[nodiscard]] std::vector<PolygonWithHoles<T>> polygons(T tolerance) const {
            if (!(tolerance > T{})) {
                const Box<2, T> box = boundingBox();
                tolerance = std::max(box.end.x() - box.start.x(), box.end.y() - box.start.y()) / 10000;
            }
            // Points this close are one, parted only by rounding.
            const T same = defaultTolerance();
            // Closed first, as areas and windings mean little for open loops.
            BRep whole;
            whole.loops.reserve(loops.size());
            for (const auto& loop : loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                Loop& closing = whole.loops.emplace_back(loop);
                const Vector<2, T> from = endPoint(loop.edges.back());
                const Vector<2, T> to = startPoint(loop.edges.front());
                if ((to - from).magnitude() > same) {
                    closing.edges.emplace_back(Line<2, T>{from, to});
                }
            }
            if (whole.signedArea() < T{}) {
                for (auto& loop : whole.loops) {
                    loop = loop.reversed();
                }
            }
            // The corners of a loop of lines, turning the way asked; none if it encloses nothing.
            const auto corners = [&](const Loop& loop, bool hole) {
                std::vector<Vector<2, T>> out;
                const auto add = [&](const Vector<2, T>& point) {
                    if (out.empty() || (point - out.back()).magnitude() > same) {
                        out.push_back(point);
                    }
                };
                for (const auto& edge : loop.edges) {
                    add(startPoint(edge));
                    add(endPoint(edge));
                }
                while (out.size() > 1 && (out.back() - out.front()).magnitude() <= same) {
                    out.pop_back();
                }
                // Measured from a corner, so that rounding does not grow with
                // the distance from the origin.
                T twice{};
                T around{};
                for (std::size_t i = 0; i < out.size(); ++i) {
                    const Vector<2, T>& next = out[(i + 1) % out.size()];
                    twice += cross(out[i] - out.front(), next - out.front());
                    around += (next - out[i]).magnitude();
                }
                if (out.size() < 3 || std::abs(twice) / 2 <= same * around) {
                    out.clear();
                } else if ((twice < T{}) != hole) {
                    // Only a loop thinner than the tolerance turns over when flattened.
                    std::ranges::reverse(out);
                }
                return out;
            };
            std::vector<PolygonWithHoles<T>> out;
            for (const BRep& part : whole.components()) {
                const BRep flat = part.flattened(tolerance);
                PolygonWithHoles<T> polygon{corners(flat.loops.front(), false), {}};
                if (polygon.outline.empty()) {
                    continue;
                }
                for (std::size_t i = 1; i < flat.loops.size(); ++i) {
                    if (auto hole = corners(flat.loops[i], true); !hole.empty()) {
                        polygon.holes.push_back(std::move(hole));
                    }
                }
                out.push_back(std::move(polygon));
            }
            return out;
        }

        friend bool operator==(const BRep&, const BRep&) = default;

    private:
        [[nodiscard]] BRep flattenedBy(T tolerance, bool within) const {
            if (!(tolerance > T{})) {
                return *this;
            }
            // Loops turning from x toward y hold the shape on their left.
            const bool insideOnLeft = signedArea() >= T{};
            const T pi = std::numbers::pi_v<T>;
            // The pieces an arc of `radius` sweeping `sweep` needs.
            const auto arcPieces = [&](T radius, T sweep) {
                T step = radius > tolerance ? 2 * std::acos(1 - tolerance / radius) : pi;
                step = std::min(step, 2 * pi / 3);
                return std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::abs(sweep) / step)));
            };
            BRep out;
            out.loops.reserve(loops.size());
            for (const auto& loop : loops) {
                Loop& flat = out.loops.emplace_back();
                for (const auto& edge : loop.edges) {
                    const std::size_t pieces = std::visit(
                        [&](const auto& e) -> std::size_t {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::same_as<E, Line<2, T>>) {
                                return 0;
                            } else if constexpr (std::same_as<E, Arc<T>>) {
                                return arcPieces(e.radius, e.sweep.radians());
                            } else if constexpr (std::same_as<E, EllipseArc<T>>) {
                                return arcPieces(std::max(std::abs(e.radii.x()), std::abs(e.radii.y())), e.sweep.radians());
                            } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                                return flatteningSteps(e, tolerance);
                            } else {
                                // A line through n even steps strays at most
                                // max|B''| / (8 n²), and |B''| is at most six
                                // times the larger second difference of the
                                // control points.
                                const T bend = std::max((e.start - e.control1 * T{2} + e.control2).magnitude(),
                                                        (e.control1 - e.control2 * T{2} + e.end).magnitude());
                                return std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(T{3} * bend / (T{4} * tolerance)))));
                            }
                        },
                        edge);
                    if (pieces == 0) {
                        flat.edges.push_back(edge);
                        continue;
                    }
                    Vector<2, T> from = startPoint(edge);
                    if (const auto* arc = std::get_if<Arc<T>>(&edge); within && arc != nullptr && (arc->sweep.radians() < T{}) == insideOnLeft) {
                        // Lines tangent to the arc, meeting beyond it, each touching
                        // it halfway along its piece and straying from it where they meet.
                        const T step = 2 * std::acos(arc->radius / (arc->radius + tolerance));
                        const T limit = std::min(step, 2 * pi / 3);
                        const auto count = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::abs(arc->sweep.radians()) / limit)));
                        const T each = arc->sweep.radians() / static_cast<T>(count);
                        const T reach = arc->radius / std::cos(each / 2);
                        for (std::size_t k = 0; k < count; ++k) {
                            const T angle = arc->start.radians() + each * (static_cast<T>(k) + T{1} / 2);
                            const Vector<2, T> to = arc->center + Vector<2, T>{std::cos(angle), std::sin(angle)} * reach;
                            flat.edges.push_back(Line<2, T>{from, to});
                            from = to;
                        }
                        flat.edges.push_back(Line<2, T>{from, endPoint(edge)});
                        continue;
                    }
                    for (std::size_t k = 1; k <= pieces; ++k) {
                        const Vector<2, T> to = k == pieces ? endPoint(edge) : pointAt(edge, static_cast<T>(k) / static_cast<T>(pieces));
                        flat.edges.push_back(Line<2, T>{from, to});
                        from = to;
                    }
                }
            }
            return out;
        }

        /// A tolerance in proportion to the shape's size.
        [[nodiscard]] T defaultTolerance() const noexcept {
            const Box<2, T> box = boundingBox();
            T extent{};
            for (std::size_t i = 0; i < 2; ++i) {
                extent = std::max({extent, std::abs(box.start[i]), std::abs(box.end[i])});
            }
            return std::max(extent, T{1}) * std::sqrt(std::numeric_limits<T>::epsilon()) / 16;
        }

    private:

        /// Whether `edge` stays at one point.
        [[nodiscard]] static bool pointLike(const Edge& edge) noexcept {
            const Box<2, T> box = std::visit([](const auto& e) { return Box<2, T>{e.boundingBox()}; }, edge);
            return box.min() == box.max();
        }

        /// Which way `edge` runs, as a unit vector, at `s` along it, or
        /// `arriving` at its end there (see heading()).
        [[nodiscard]] static Vector<2, T> headingAt(const Edge& edge, T s, bool arriving) noexcept {
            return unit(heading(jetOf(edge, s), arriving));
        }

        /// A loop through `points` in order, back to the first, as lines.
        [[nodiscard]] static BRep polygon(std::initializer_list<Vector<2, T>> points) {
            const std::vector<Vector<2, T>> at(points);
            Loop loop;
            for (std::size_t i = 0; i < at.size(); ++i) {
                loop.edges.emplace_back(Line<2, T>{at[i], at[(i + 1) % at.size()]});
            }
            return {{std::move(loop)}};
        }

        /// The region the line 2h long square across `edge`, centred on it,
        /// sweeps along it, added to `parts`: a rectangle about a line, a
        /// piece of an annulus about a circular arc (or sectors, where it
        /// reaches the centre), and for other edges the region between
        /// their offsets either side (see curveBody()).
        static void bodyOf(const Edge& edge, T h, std::vector<BRep>& parts) {
            const T pi = std::numbers::pi_v<T>;
            const auto line = [&](const Line<2, T>& l) {
                const Vector<2, T> n = leftOf(l.direction()) * h;
                parts.push_back(polygon({l.start - n, l.end - n, l.end + n, l.start + n}));
            };
            std::visit(
                [&](const auto& e) {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        line(e);
                    } else if constexpr (std::same_as<E, Arc<T>>) {
                        Arc<T> arc = e;
                        if (arc.radius < T{}) {
                            arc = Arc<T>{arc.center, -arc.radius, arc.start + Angle<T>::degrees(T{180}), arc.sweep};
                        }
                        if (arc.sweep.radians() < T{}) {
                            arc = std::get<Arc<T>>(reversed(arc));
                        }
                        const T r = arc.radius;
                        const Vector<2, T> c = arc.center;
                        if (arc.sweep.radians() >= 2 * pi) {
                            BRep out = disk(c, r + h);
                            if (r > h) {
                                out.loops.push_back(disk(c, r - h).loops.front().reversed());
                            }
                            parts.push_back(std::move(out));
                            return;
                        }
                        const Arc<T> outer{c, r + h, arc.start, arc.sweep};
                        if (r > h) {
                            const Arc<T> inner{c, r - h, arc.end(), -arc.sweep};
                            parts.push_back({{Loop{{outer, Line<2, T>{outer.endPoint(), inner.startPoint()}, inner,
                                                    Line<2, T>{inner.endPoint(), outer.startPoint()}}}}});
                            return;
                        }
                        // The line reaches past the centre: the sector out
                        // to r + h, and on the far side the one out to h - r.
                        parts.push_back({{Loop{{Line<2, T>{c, outer.startPoint()}, outer, Line<2, T>{outer.endPoint(), c}}}}});
                        if (r < h) {
                            const Arc<T> farSide{c, h - r, arc.start + Angle<T>::degrees(T{180}), arc.sweep};
                            parts.push_back({{Loop{{Line<2, T>{c, farSide.startPoint()}, farSide, Line<2, T>{farSide.endPoint(), c}}}}});
                        }
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        // A Bézier along a line, running one way, is that line.
                        if (straightened(e)) {
                            const Vector<2, T> along = e.end - e.start;
                            if (along != Vector<2, T>{} && (e.control1 - e.start).dot(along) >= T{} && (e.control2 - e.control1).dot(along) >= T{} &&
                                (e.end - e.control2).dot(along) >= T{}) {
                                line(Line<2, T>{e.start, e.end});
                                return;
                            }
                        }
                        for (const Offset& piece : unstopped(e)) {
                            curveBody(piece, h, parts);
                        }
                    } else if constexpr (std::same_as<E, EllipseArc<T>>) {
                        curveBody(asOffset(e), h, parts);
                    } else {
                        curveBody(e, h, parts);
                    }
                },
                edge);
        }

        /// The join at `corner`, arriving heading `in` and leaving heading
        /// `out` (unit vectors), on the outside of the turn, added to `parts`
        /// (see strokedRun()).
        static void joinOf(const Vector<2, T>& corner, const Vector<2, T>& in, const Vector<2, T>& out, T h, const StrokeStyle<T>& style, T tolerance,
                           std::vector<BRep>& parts) {
            using Style = StrokeStyle<T>;
            const T turn = std::atan2(cross(in, out), in.dot(out));
            if (std::abs(turn) * h <= tolerance || turn == T{}) {
                return;
            }
            // Turning left, the outside is on the right.
            const T side = turn > T{} ? -h : h;
            const Vector<2, T> a = corner + leftOf(in) * side;
            const Vector<2, T> b = corner + leftOf(out) * side;
            const T half = std::abs(turn) / 2;
            if (style.join == Style::Join::round) {
                parts.push_back({{Loop{{Line<2, T>{corner, a}, Arc<T>{corner, h, direction(a - corner), Angle<T>::radians(turn)}, Line<2, T>{b, corner}}}}});
            } else if (style.join == Style::Join::mitre && T{1} / std::cos(half) <= std::max(style.mitreLimit, T{1})) {
                const Vector<2, T> tip = corner + unit((a - corner) + (b - corner)) * (h / std::cos(half));
                parts.push_back(polygon({corner, a, tip, b}));
            } else if (std::abs(cross(a - corner, b - corner)) > tolerance * h) {
                parts.push_back(polygon({corner, a, b}));
            }
        }

        /// The cap at `end` of a run heading `outward` (a unit vector) away
        /// from it, added to `parts`.
        static void capOf(const Vector<2, T>& end, const Vector<2, T>& outward, T h, typename StrokeStyle<T>::Cap kind, std::vector<BRep>& parts) {
            using Cap = typename StrokeStyle<T>::Cap;
            const Vector<2, T> n = leftOf(outward) * h;
            if (kind == Cap::round) {
                parts.push_back({{Loop{{cap(end, n * T{-1}, h), Line<2, T>{end + n, end - n}}}}});
            } else if (kind == Cap::square) {
                const Vector<2, T> o = outward * h;
                parts.push_back(polygon({end - n, end - n + o, end + n + o, end + n}));
            }
        }

        /// A dash of no length at `point`, heading `heading`: its two caps.
        [[nodiscard]] static BRep dot(const Vector<2, T>& point, const Vector<2, T>& heading, T h, typename StrokeStyle<T>::Cap kind) {
            using Cap = typename StrokeStyle<T>::Cap;
            if (kind == Cap::round) {
                return disk(point, h);
            }
            if (kind == Cap::square) {
                const Vector<2, T> o = unit(heading) * h;
                const Vector<2, T> n = leftOf(heading) * h;
                return polygon({point - o - n, point + o - n, point + o + n, point - o + n});
            }
            return {};
        }

        /// The bodies of the run of `edges`, none of which stays at one point,
        /// and a disk of radius `h` about each of its ends and corners, added
        /// to `parts`: with the bodies, its round joins and (unless `closed`)
        /// caps.
        static void roundParts(const std::vector<Edge>& edges, bool closed, T h, std::vector<BRep>& parts) {
            for (const Edge& edge : edges) {
                bodyOf(edge, h, parts);
                parts.push_back(disk(endPoint(edge), h));
            }
            if (!closed) {
                parts.push_back(disk(startPoint(edges.front()), h));
            }
        }

        /// The bodies, joins and (unless `closed`) caps of the run of
        /// `edges`, none of which stays at one point, added to `parts`.
        static void runParts(const std::vector<Edge>& edges, bool closed, T h, const StrokeStyle<T>& style, T tolerance, std::vector<BRep>& parts) {
            for (const Edge& edge : edges) {
                bodyOf(edge, h, parts);
            }
            const std::size_t corners = closed ? edges.size() : edges.size() - 1;
            for (std::size_t i = 0; i < corners; ++i) {
                const Edge& next = edges[(i + 1) % edges.size()];
                joinOf(startPoint(next), headingAt(edges[i], T{1}, true), headingAt(next, T{}, false), h, style, tolerance, parts);
            }
            if (!closed) {
                capOf(startPoint(edges.front()), headingAt(edges.front(), T{}, false) * T{-1}, h, style.cap, parts);
                capOf(endPoint(edges.back()), headingAt(edges.back(), T{1}, true), h, style.cap, parts);
            }
        }

        /// How long `edge` is from its start to `s` along it: exactly for a
        /// line or circular arc, and otherwise by Gauss-Legendre quadrature
        /// over 32 pieces, far closer than any tolerance a shape is taken to.
        [[nodiscard]] static T lengthTo(const Edge& edge, T s) noexcept {
            if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                return static_cast<T>(line->direction().magnitude()) * s;
            }
            if (const auto* arc = std::get_if<Arc<T>>(&edge)) {
                return std::abs(arc->radius * arc->sweep.radians()) * s;
            }
            // Five-point Gauss-Legendre nodes and weights on [-1, 1].
            static constexpr T nodes[] = {T{0}, T(0.5384693101056831), T(-0.5384693101056831), T(0.9061798459386640), T(-0.9061798459386640)};
            static constexpr T weights[] = {T(0.5688888888888889), T(0.4786286704993665), T(0.4786286704993665), T(0.2369268850561891),
                                            T(0.2369268850561891)};
            constexpr int pieces = 32;
            T out{};
            const T step = s / pieces;
            for (int k = 0; k < pieces; ++k) {
                const T middle = step * (static_cast<T>(k) + T{0.5});
                for (int i = 0; i < 5; ++i) {
                    out += weights[i] * static_cast<T>(derivativeAt(edge, middle + nodes[i] * step / 2).magnitude());
                }
            }
            return out * step / 2;
        }

        /// Where along `edge`, `whole` long, it is `length` from its start.
        [[nodiscard]] static T placeAtLength(const Edge& edge, T length, T whole) noexcept {
            if (std::holds_alternative<Line<2, T>>(edge) || std::holds_alternative<Arc<T>>(edge)) {
                return std::clamp(length / whole, T{}, T{1});
            }
            T lo{};
            T hi{1};
            for (T mid = (lo + hi) / 2; mid != lo && mid != hi; mid = (lo + hi) / 2) {
                (lengthTo(edge, mid) < length ? lo : hi) = mid;
            }
            return (lo + hi) / 2;
        }

        /// One dash: its edges, or where it is and which way the run heads
        /// there when it has no length.
        struct Dash {
            std::vector<Edge> edges;
            Vector<2, T> point;
            Vector<2, T> direction;
        };

        /// The dashes `style` breaks the run of `edges` into, none of which
        /// stays at one point, starting at `start`.
        [[nodiscard]] static std::vector<Dash> dashesOf(const std::vector<Edge>& edges, const Vector<2, T>& start, const StrokeStyle<T>& style) {
            std::vector<T> pattern;
            for (const T d : style.dashes) {
                pattern.push_back(std::max(d, T{}));
            }
            if (pattern.size() % 2 == 1) {
                pattern.insert(pattern.end(), pattern.begin(), pattern.end());
            }
            T period{};
            for (const T d : pattern) {
                period += d;
            }
            // Skip into the pattern as far as its offset.
            T into = std::fmod(style.dashOffset, period);
            if (into < T{}) {
                into += period;
            }
            std::size_t k = 0;
            while (into > T{} && into >= pattern[k]) {
                into -= pattern[k];
                k = (k + 1) % pattern.size();
            }
            T left = pattern[k] - into;
            bool on = k % 2 == 0;
            std::vector<Dash> out;
            Dash current{{}, start, edges.empty() ? Vector<2, T>(T{1}, T{}) : headingAt(edges.front(), T{}, false)};
            for (const Edge& edge : edges) {
                const T whole = lengthTo(edge, T{1});
                T at{};
                T from{};
                while (whole - at > left) {
                    at += left;
                    const T s = placeAtLength(edge, at, whole);
                    if (on) {
                        if (s > from) {
                            current.edges.push_back(piece(edge, from, s));
                        }
                        out.push_back(std::move(current));
                    }
                    current = Dash{{}, pointAt(edge, s), headingAt(edge, s, false)};
                    from = s;
                    k = (k + 1) % pattern.size();
                    left = pattern[k];
                    on = !on;
                }
                if (on && from < T{1}) {
                    current.edges.push_back(piece(edge, from, T{1}));
                }
                left -= whole - at;
            }
            if (on) {
                out.push_back(std::move(current));
            }
            return out;
        }

        /// What two shapes are put together by.
        enum class Operation {
            unite,      ///< What is in either.
            intersect,  ///< What is in both.
            subtract    ///< What is in the first alone.
        };

        /// Each shape split where it meets the other, keeping the pieces of
        /// its boundary that bound the result.
        [[nodiscard]] BRep combined(const BRep& other, Operation operation, T tolerance) const {
            if (tolerance <= T{}) {
                tolerance = std::max(defaultTolerance(), other.defaultTolerance());
            }

            // Shapes whose boxes are more than `tolerance` apart neither
            // cross nor touch: their union keeps every edge of both, as the
            // split and windings below would find.
            if (operation == Operation::unite && this != &other && !loops.empty() && !other.loops.empty()) {
                const Box<2, T> a = boundingBox();
                const Box<2, T> b = other.boundingBox();
                bool apart = false;
                for (std::size_t i = 0; i < 2; ++i) {
                    apart = apart || a.start[i] > b.end[i] + tolerance || b.start[i] > a.end[i] + tolerance;
                }
                if (apart) {
                    std::vector<Edge> kept;
                    for (const BRep* shape : {this, &other}) {
                        for (const auto& loop : shape->loops) {
                            kept.insert(kept.end(), loop.edges.begin(), loop.edges.end());
                        }
                    }
                    return stitch(std::move(kept), tolerance);
                }
            }

            if (this == &other) {
                const BRep* const operands[] = {this, &other};
                return arranged(operands, Rule{2, operation}, tolerance, T{});
            }
            // A loop whose box is more than `tolerance` from the other shape's neither crosses
            // nor touches it, nor winds round any of it: no loop of the other lies inside its
            // box.  So it is left out of splitting the rest: kept as it is where its shape's
            // inside outside the other's is kept (turned as the result's loops turn), and
            // dropped where it isn't.  A small shape cut from a large one, or a large one
            // clipped to it, then splits only the large one's loops near it.
            const auto isNear = [&](const Loop& loop, const Box<2, T>& box) {
                const Box<2, T> mine = loop.boundingBox();
                for (std::size_t i = 0; i < 2; ++i) {
                    if (mine.start[i] > box.end[i] + tolerance || box.start[i] > mine.end[i] + tolerance) {
                        return false;
                    }
                }
                return true;
            };
            BRep nearThis;
            BRep nearOther;
            BRep passed;
            // The part of `shape` near `against`: all of it, as it is, where every loop is.
            const auto sort = [&](const BRep& shape, const BRep& against, BRep& kept, bool keepsFar) -> const BRep* {
                const Box<2, T> box = against.boundingBox();
                if (std::ranges::all_of(shape.loops, [&](const Loop& loop) { return isNear(loop, box); })) {
                    return &shape;
                }
                const bool backward = keepsFar && shape.signedArea() < T{};
                for (const auto& loop : shape.loops) {
                    if (isNear(loop, box)) {
                        kept.loops.push_back(loop);
                    } else if (keepsFar) {
                        passed.loops.push_back(backward ? loop.reversed() : loop);
                    }
                }
                return &kept;
            };
            const BRep* const operands[] = {sort(*this, other, nearThis, operation != Operation::intersect),
                                            sort(other, *this, nearOther, operation == Operation::unite)};
            BRep out = arranged(operands, Rule{2, operation}, tolerance, T{});
            out.loops.insert(out.loops.end(), std::make_move_iterator(passed.loops.begin()), std::make_move_iterator(passed.loops.end()));
            return out;
        }

        /// A curve's point and its first, second and third derivatives at a
        /// parameter.
        struct Jet {
            Vector<2, T> point;
            Vector<2, T> first;
            Vector<2, T> second;
            Vector<2, T> third;
        };

        [[nodiscard]] static Jet ellipseJet(const EllipseArc<T>& arc, T s) noexcept {
            const T angle = theta(arc, s);
            const T w = arc.sweep.radians();
            const Vector<2, T> u = axisU(arc);
            const Vector<2, T> v = axisV(arc);
            const T c = std::cos(angle);
            const T n = std::sin(angle);
            const Vector<2, T> first = (v * c - u * n) * w;
            return {arc.center + u * c + v * n, first, (u * c + v * n) * (-w * w), first * (-w * w)};
        }

        [[nodiscard]] static Jet bezierJet(const Bezier<2, T>& curve, T t) noexcept {
            const Vector<2, T> second =
                ((curve.control2 - curve.control1 * T{2} + curve.start) * (1 - t) + (curve.end - curve.control2 * T{2} + curve.control1) * t) * T{6};
            const Vector<2, T> third = (curve.end - curve.control2 * T{3} + curve.control1 * T{3} - curve.start) * T{6};
            return {curve.pointAt(t), derivativeAt(curve, t), second, third};
        }

        /// Which way the curve a jet describes is heading: along its first
        /// derivative, or where that vanishes, along the first that doesn't.
        /// Where the curve stops with its second derivative not vanishing,
        /// that's the way it sets off again, so a curve `arriving` at its end
        /// there is heading the other way.
        [[nodiscard]] static Vector<2, T> heading(const Jet& j, bool arriving) noexcept {
            if (j.first != Vector<2, T>{}) {
                return j.first;
            }
            if (j.second != Vector<2, T>{}) {
                return arriving ? j.second * T{-1} : j.second;
            }
            return j.third;
        }

        [[nodiscard]] static Vector<2, T> unit(const Vector<2, T>& v) noexcept {
            const T length = static_cast<T>(v.magnitude());
            return length > T{} ? v * (T{1} / length) : Vector<2, T>{};
        }

        /// The unit vector a quarter turn from the x axis toward the y axis
        /// from the direction of `v`.
        [[nodiscard]] static Vector<2, T> leftOf(const Vector<2, T>& v) noexcept {
            const Vector<2, T> d = unit(v);
            return {-d.y(), d.x()};
        }

        [[nodiscard]] static Angle<T> direction(const Vector<2, T>& v) noexcept { return Angle<T>::radians(std::atan2(v.y(), v.x())); }

        /// The half turn of radius `h` about `center` from the side `from`
        /// points to, turning from the x axis toward the y axis.
        [[nodiscard]] static Arc<T> cap(const Vector<2, T>& center, const Vector<2, T>& from, T h) noexcept {
            return {center, h, direction(from), Angle<T>::degrees(T{180})};
        }

        [[nodiscard]] static BRep disk(const Vector<2, T>& center, T radius) {
            return {{Loop{{Arc<T>{center, radius, Angle<T>::degrees(T{}), Angle<T>::degrees(T{360})}}}}};
        }

        /// The stretch of line a Bézier whose points all lie along one covers,
        /// if they do to within rounding: from as far as the curve goes one
        /// way along it to as far as it goes the other.  Such a curve can stop
        /// and turn back, which way its offsets turn there lost to rounding,
        /// as where the default font draws a dot back and forth.
        [[nodiscard]] static std::optional<Line<2, T>> straightened(const Bezier<2, T>& curve) noexcept {
            const std::array points{curve.start, curve.control1, curve.control2, curve.end};
            // The line through the two points furthest apart.
            Vector<2, T> from = curve.start;
            Vector<2, T> along;
            T longest{};
            T scale{};
            for (std::size_t i = 0; i < points.size(); ++i) {
                scale = std::max({scale, std::abs(points[i].x()), std::abs(points[i].y())});
                for (std::size_t j = i + 1; j < points.size(); ++j) {
                    if (const T length = static_cast<T>((points[j] - points[i]).magnitude()); length > longest) {
                        longest = length;
                        from = points[i];
                        along = (points[j] - points[i]) * (T{1} / length);
                    }
                }
            }
            if (!(longest > T{})) {
                return Line<2, T>{from, from};
            }
            for (const auto& point : points) {
                if (std::abs(cross(along, point - from)) > scale * 64 * std::numeric_limits<T>::epsilon()) {
                    return std::nullopt;
                }
            }
            const auto onto = [&](const Vector<2, T>& point) {
                return Vector<2, T>{(point - from).dot(along), T{}};
            };
            const Box<2, T> reach = Bezier<2, T>{onto(curve.start), onto(curve.control1), onto(curve.control2), onto(curve.end)}.boundingBox();
            return Line<2, T>{from + along * reach.start.x(), from + along * reach.end.x()};
        }

        /// A capsule: the right side forward, round the end, the left side
        /// back and round the start.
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
                const Vector<2, T> farSide = arc.center + m * (along + across);
                const Vector<2, T> isNear = arc.center + m * (along - across);
                // The anticlockwise turn from `start` to `end`, in [0, 2 pi).
                const auto turn = [&](Angle<T> start, Angle<T> end) {
                    T t = std::fmod(end.radians() - start.radians(), 2 * pi);
                    return Angle<T>::radians(t < T{} ? t + 2 * pi : t);
                };
                const Angle<T> half = Angle<T>::degrees(T{180});
                Loop outline;
                outline.edges.emplace_back(Arc<T>{arc.center, r + h, from, arc.sweep});
                outline.edges.emplace_back(Arc<T>{b, h, to, turn(to, direction(farSide - b))});
                outline.edges.emplace_back(Arc<T>{a, h, direction(farSide - a), turn(direction(farSide - a), from)});
                Loop hole;
                hole.edges.emplace_back(Arc<T>{arc.center, r - h, to, -arc.sweep});
                hole.edges.emplace_back(Arc<T>{a, h, from + half, turn(from + half, direction(isNear - a))});
                hole.edges.emplace_back(Arc<T>{b, h, direction(isNear - b), turn(direction(isNear - b), to + half)});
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

        // ---- Strokes of elliptical arcs, Béziers and their offsets ----
        //
        // Every such curve is taken as an offset (by nothing, for an arc or a
        // Bézier), and a stroke's sides are offsets of the same base by the
        // centre's distance plus or minus half the width, exact.  Moving a
        // point along the normal by d scales the derivative by 1 - dκ, κ the
        // curvature, so where dκ > 1 a side runs backward between two cusps,
        // folding over itself in a swallowtail.  The points of the fold are
        // inside the stroke (each is nearer than h to the curve just beside
        // the point it was moved from), and the side is the stroke's edge
        // only up to where it crosses itself either side of the fold, so the
        // fold is trimmed away there: no cusp is left in an outline, where
        // the boolean operations would meet tangent contacts they cannot
        // split to full precision.  Where a fold runs right up to an end of
        // the curve, the side meets the cap's circle on its way to the cusp,
        // and is trimmed where it enters the circle instead.

        using Offset = OffsetCurve<T>;

        [[nodiscard]] static Offset asOffset(const EllipseArc<T>& e) noexcept { return {e, T{}, T{}, T{1}}; }

        [[nodiscard]] static Offset asOffset(const Bezier<2, T>& e) noexcept { return {e, T{}, T{}, T{1}}; }

        /// Which side of its base the left of `curve`, as it runs, is: 1 for
        /// the base's left, where it runs the way its base does and is not
        /// folded back, and -1 otherwise.  `curve` should have no cusps.
        [[nodiscard]] static T orientation(const Offset& curve) noexcept {
            for (const T s : {T{0.5}, T{0.25}, T{0.75}, T{0.125}, T{0.875}, T{}, T{1}}) {
                const T dot = curve.derivativeAt(s).dot(curve.baseJet(curve.baseParameter(s)).first);
                if (dot != T{}) {
                    return dot > T{} ? T{1} : T{-1};
                }
            }
            return curve.to >= curve.from ? T{1} : T{-1};
        }

        /// `curve`, which has no cusps between its ends, moved `h` to its
        /// left as it runs: another offset of the same base.
        [[nodiscard]] static Offset beside(const Offset& curve, T h) noexcept {
            return {curve.base, curve.distance + orientation(curve) * h, curve.from, curve.to};
        }

        /// Whether `curve` is a whole ellipse moved along its normal, a loop.
        [[nodiscard]] static bool wholeLoop(const Offset& curve) noexcept {
            const auto* arc = std::get_if<EllipseArc<T>>(&curve.base);
            return arc != nullptr && std::abs(arc->sweep.radians() * (curve.to - curve.from)) >= 2 * std::numbers::pi_v<T> * (1 - T{1} / 1048576);
        }

        /// How far `curve` turns from its start to its end, summed along it.
        [[nodiscard]] static T turning(const Offset& curve) noexcept {
            const std::size_t count = std::max<std::size_t>(16, curve.steps());
            T out{};
            Vector<2, T> before = curve.derivativeAt(T{});
            for (std::size_t i = 1; i <= count; ++i) {
                const Vector<2, T> here = curve.derivativeAt(static_cast<T>(i) / static_cast<T>(count));
                if (before != Vector<2, T>{} && here != Vector<2, T>{}) {
                    out += std::abs(std::atan2(cross(before, here), before.dot(here)));
                }
                if (here != Vector<2, T>{}) {
                    before = here;
                }
            }
            return out;
        }

        /// Where `curve` between `lo1` and `hi1` crosses itself between `lo2`
        /// and `hi2` (lo1 < hi1 <= lo2 < hi2), the crossing nearest `hi1`
        /// when there's more than one: where polylines through the two
        /// stretches cross, settled by Newton's method to full precision.
        [[nodiscard]] static std::optional<std::pair<T, T>> selfCrossing(const Offset& curve, T lo1, T hi1, T lo2, T hi2) {
            if (!(hi1 > lo1) || !(hi2 > lo2)) {
                return std::nullopt;
            }
            const T steps = static_cast<T>(curve.steps());
            const auto count = [&](T lo, T hi) { return std::max<std::size_t>(16, static_cast<std::size_t>(std::ceil((hi - lo) * steps * 4))); };
            const std::size_t n1 = count(lo1, hi1);
            const std::size_t n2 = count(lo2, hi2);
            const auto place = [](T lo, T hi, std::size_t i, std::size_t n) { return lo + (hi - lo) * static_cast<T>(i) / static_cast<T>(n); };
            std::vector<Vector<2, T>> first(n1 + 1);
            std::vector<Vector<2, T>> second(n2 + 1);
            T scale = std::abs(curve.distance);
            for (std::size_t i = 0; i <= n1; ++i) {
                first[i] = curve.pointAt(place(lo1, hi1, i, n1));
                scale = std::max({scale, std::abs(first[i].x()), std::abs(first[i].y())});
            }
            for (std::size_t j = 0; j <= n2; ++j) {
                second[j] = curve.pointAt(place(lo2, hi2, j, n2));
            }
            const T close = std::max(scale, T{1}) * T{1e-10};
            std::optional<std::pair<T, T>> best;
            for (std::size_t i = 0; i < n1; ++i) {
                const Vector<2, T> p = first[i];
                const Vector<2, T> r = first[i + 1] - p;
                for (std::size_t j = 0; j < n2; ++j) {
                    const Vector<2, T> q = second[j];
                    const Vector<2, T> d = second[j + 1] - q;
                    const T denominator = cross(r, d);
                    if (denominator == T{}) {
                        continue;
                    }
                    const T u = cross(q - p, d) / denominator;
                    const T v = cross(q - p, r) / denominator;
                    const T slack = T{1} / 16;
                    if (u < -slack || u > 1 + slack || v < -slack || v > 1 + slack) {
                        continue;
                    }
                    T s = std::clamp(place(lo1, hi1, i, n1) + (hi1 - lo1) / static_cast<T>(n1) * u, lo1, hi1);
                    T t = std::clamp(place(lo2, hi2, j, n2) + (hi2 - lo2) / static_cast<T>(n2) * v, lo2, hi2);
                    for (int k = 0; k < 32; ++k) {
                        const Vector<2, T> f = curve.pointAt(s) - curve.pointAt(t);
                        const Vector<2, T> da = curve.derivativeAt(s);
                        const Vector<2, T> db = curve.derivativeAt(t);
                        const T determinant = cross(db, da);
                        if (determinant == T{}) {
                            break;
                        }
                        const T nextS = std::clamp(s - cross(db, f) / determinant, lo1, hi1);
                        const T nextT = std::clamp(t - cross(da, f) / determinant, lo2, hi2);
                        if (nextS == s && nextT == t) {
                            break;
                        }
                        s = nextS;
                        t = nextT;
                    }
                    if ((curve.pointAt(s) - curve.pointAt(t)).magnitude() <= close && s < hi1 && t > lo2 && (!best || s > best->first)) {
                        best = std::pair{s, t};
                    }
                }
            }
            return best;
        }

        /// A side of a stroke or a body: the stretches of it kept once its
        /// folds are trimmed, in order, and where it runs backward up to its
        /// start or end, the cusp that fold begins at (to which the stretch
        /// beside it is kept).  `whole` when it runs backward all along.
        struct Trim {
            std::vector<std::pair<T, T>> keep;
            std::optional<T> startFold;
            std::optional<T> endFold;
            bool whole = false;
        };

        /// The stretches of `side`, an offset beside `centre`, kept once each
        /// fold is trimmed: wherever it runs backward against `centre`, it's
        /// kept only up to where it crosses itself before the fold and from
        /// where it crosses back after it.  None if such a crossing isn't
        /// found, as where two folds run into each other.
        [[nodiscard]] static std::optional<Trim> trimmed(const Offset& side, const Offset& centre) {
            std::vector<T> cuts{T{}};
            for (const T s : side.cusps()) {
                cuts.push_back(s);
            }
            cuts.push_back(T{1});
            const std::size_t runs = cuts.size() - 1;
            std::vector<char> back(runs);
            for (std::size_t i = 0; i < runs; ++i) {
                const T middle = (cuts[i] + cuts[i + 1]) / 2;
                back[i] = side.derivativeAt(middle).dot(centre.derivativeAt(middle)) < T{} ? 1 : 0;
            }
            Trim out;
            if (std::ranges::all_of(back, [](char b) { return b != 0; })) {
                out.whole = true;
                return out;
            }
            std::size_t i = 0;
            T start{};
            if (back[0]) {
                out.startFold = cuts[1];
                start = cuts[1];
                i = 1;
            }
            for (; i < runs; ++i) {
                if (!back[i]) {
                    continue;
                }
                if (i + 1 == runs) {
                    out.keep.emplace_back(start, cuts[i]);
                    out.endFold = cuts[i];
                    return out;
                }
                const auto crossing = selfCrossing(side, start, cuts[i], cuts[i + 1], cuts[i + 2]);
                if (!crossing) {
                    return std::nullopt;
                }
                out.keep.emplace_back(start, crossing->first);
                start = crossing->second;
            }
            out.keep.emplace_back(start, T{1});
            return out;
        }

        /// Where `side`, going from `from` toward `toward`, first leaves the
        /// circle of radius `r` about `center`: `from` itself if it starts
        /// outside, and none if it never leaves.  Found among even steps and
        /// narrowed by bisection.
        [[nodiscard]] static std::optional<T> leavingCircle(const Offset& side, T from, T toward, const Vector<2, T>& center, T r) {
            const auto outside = [&](T s) { return (side.pointAt(s) - center).magnitude() > r; };
            if (outside(from)) {
                return from;
            }
            const auto count = std::max<std::size_t>(16, static_cast<std::size_t>(std::ceil(std::abs(toward - from) * static_cast<T>(side.steps()) * 4)));
            T inside = from;
            for (std::size_t i = 1; i <= count; ++i) {
                const T s = i == count ? toward : from + (toward - from) * static_cast<T>(i) / static_cast<T>(count);
                if (outside(s)) {
                    T out = s;
                    for (T mid = (inside + out) / 2; mid != inside && mid != out; mid = (inside + out) / 2) {
                        (outside(mid) ? out : inside) = mid;
                    }
                    return (inside + out) / 2;
                }
                inside = s;
            }
            return std::nullopt;
        }

        /// The edges round `center` from `from` to `to`, turning from the x
        /// axis toward the y axis, at radius `r`: an arc, with lines to and
        /// from it where either point isn't on its circle.
        static void capEdges(const Vector<2, T>& center, const Vector<2, T>& from, const Vector<2, T>& to, T r, std::vector<Edge>& out) {
            const T pi = std::numbers::pi_v<T>;
            const Vector<2, T> a = center + unit(from - center) * r;
            const Vector<2, T> b = center + unit(to - center) * r;
            const T hair = r * T{1e-9};
            if ((a - from).magnitude() > hair) {
                out.emplace_back(Line<2, T>{from, a});
            }
            const T start = std::atan2(a.y() - center.y(), a.x() - center.x());
            T sweep = std::fmod(std::atan2(b.y() - center.y(), b.x() - center.x()) - start, 2 * pi);
            if (sweep <= T{}) {
                sweep += 2 * pi;
            }
            out.emplace_back(Arc<T>{center, r, Angle<T>::radians(start), Angle<T>::radians(sweep)});
            if ((b - to).magnitude() > hair) {
                out.emplace_back(Line<2, T>{b, to});
            }
        }

        /// The region between `centre` and `side`, an offset beside it, either
        /// to its right (`right`) or to its left, joined by lines across its
        /// ends, turning from the x axis toward the y axis.
        [[nodiscard]] static BRep halfBody(const Offset& centre, const Offset& side, bool right) {
            Loop loop;
            if (right) {
                loop.edges.emplace_back(side);
                loop.edges.emplace_back(Line<2, T>{side.endPoint(), centre.endPoint()});
                loop.edges.emplace_back(centre.reversed());
                loop.edges.emplace_back(Line<2, T>{centre.startPoint(), side.startPoint()});
            } else {
                loop.edges.emplace_back(centre);
                loop.edges.emplace_back(Line<2, T>{centre.endPoint(), side.endPoint()});
                loop.edges.emplace_back(side.reversed());
                loop.edges.emplace_back(Line<2, T>{side.startPoint(), centre.startPoint()});
            }
            return {{std::move(loop)}};
        }

        /// The pieces of `curve` between its cusps, each with none.
        [[nodiscard]] static std::vector<Offset> cuspFree(const Offset& curve) {
            std::vector<Offset> out;
            T from{};
            for (const T s : curve.cusps()) {
                out.push_back(curve.piece(from, s));
                from = s;
            }
            out.push_back(curve.piece(from, T{1}));
            return out;
        }

        /// How deep stroking and bodies halve a curve whose folds they can't
        /// trim, before they leave the folds in.
        static constexpr int halvings = 6;

        /// The region within `h` of `curve`, an open curve: its right side
        /// forward, a cap round its end, its left side back and a cap round
        /// its start, the sides' folds trimmed (see above).  A curve with
        /// cusps is stroked between them.  Where folds can't be trimmed, the
        /// curve is halved and its halves stroked, so that each fold runs up
        /// to an end; where a side runs backward all along, the stroke is
        /// the half body on the other side and the circles about its ends,
        /// which, the curve bending tighter than `h` toward that side and
        /// turning no more than a quarter turn, cover the rest.
        [[nodiscard]] static BRep strokeCurve(const Offset& curve, T h, int depth = 0) {
            const std::vector<Offset> pieces = cuspFree(curve);
            if (pieces.size() > 1) {
                std::vector<BRep> parts;
                for (const Offset& piece : pieces) {
                    parts.push_back(strokeCurve(piece, h, depth));
                }
                return united(std::span<const BRep>(parts));
            }
            const auto halves = [&] {
                const BRep parts[] = {strokeCurve(curve.piece(T{}, T{0.5}), h, depth + 1), strokeCurve(curve.piece(T{0.5}, T{1}), h, depth + 1)};
                return united(std::span<const BRep>(parts));
            };
            const Vector<2, T> first = curve.startPoint();
            const Vector<2, T> last = curve.endPoint();
            const Offset right = beside(curve, -h);
            const Offset left = beside(curve, h);
            auto r = trimmed(right, curve);
            auto l = trimmed(left, curve);
            if ((r && r->whole) || (l && l->whole)) {
                if (depth < halvings + 2 && turning(curve) > std::numbers::pi_v<T> / 2) {
                    return halves();
                }
                const bool rightWhole = r && r->whole;
                const BRep parts[] = {halfBody(curve, rightWhole ? left : right, !rightWhole), disk(first, h), disk(last, h)};
                return united(std::span<const BRep>(parts));
            }
            // Folds up to an end are trimmed where the side enters the cap's circle.
            const auto ends = [&](const Offset& side, Trim& trim) {
                if (trim.endFold) {
                    const auto s = leavingCircle(side, *trim.endFold, trim.keep.back().first, last, h);
                    if (!s || !(*s > trim.keep.back().first)) {
                        return false;
                    }
                    trim.keep.back().second = *s;
                }
                if (trim.startFold) {
                    const auto s = leavingCircle(side, *trim.startFold, trim.keep.front().second, first, h);
                    if (!s || !(*s < trim.keep.front().second)) {
                        return false;
                    }
                    trim.keep.front().first = *s;
                }
                return true;
            };
            if (!r || !l || !ends(right, *r) || !ends(left, *l)) {
                if (depth < halvings) {
                    return halves();
                }
                // Left in, folds and all.
                r = Trim{{{T{}, T{1}}}, std::nullopt, std::nullopt, false};
                l = r;
            }
            Loop loop;
            for (const auto& [a, b] : r->keep) {
                loop.edges.emplace_back(right.piece(a, b));
            }
            capEdges(last, right.pointAt(r->keep.back().second), left.pointAt(l->keep.back().second), h, loop.edges);
            for (auto it = l->keep.rbegin(); it != l->keep.rend(); ++it) {
                loop.edges.emplace_back(left.piece(it->second, it->first));
            }
            capEdges(first, left.pointAt(l->keep.front().first), right.pointAt(r->keep.front().first), h, loop.edges);
            return BRep{{std::move(loop)}}.simplified();
        }

        /// The region within `h` of `curve`, a whole ellipse or an offset of
        /// one: its sides as two loops, the outer turning from the x axis
        /// toward the y axis and the inner, its folds trimmed, the other way,
        /// or none once the folds meet, or it would turn the wrong way.  The
        /// ellipse is taken from where it bends least, so that its folds are
        /// between its ends.
        [[nodiscard]] static BRep strokeClosed(const Offset& curve, T h) {
            EllipseArc<T> arc = std::get<EllipseArc<T>>(curve.base);
            const T pi = std::numbers::pi_v<T>;
            // The same ellipse, running the same way, so offset the same way.
            arc.start = Angle<T>::radians(std::abs(arc.radii.x()) >= std::abs(arc.radii.y()) ? pi / 2 : T{});
            arc.sweep = Angle<T>::radians(arc.sweep.radians() >= T{} ? 2 * pi : -2 * pi);
            const Offset centre{arc, curve.distance, T{}, T{1}};
            const auto loopOf = [&](const Offset& side) -> std::optional<Loop> {
                const auto trim = trimmed(side, centre);
                if (!trim || trim->whole || trim->startFold || trim->endFold) {
                    return std::nullopt;
                }
                Loop out;
                for (const auto& [a, b] : trim->keep) {
                    out.edges.emplace_back(side.piece(a, b));
                }
                return out;
            };
            const Offset rightSide = beside(centre, -h);
            const Offset leftSide = beside(centre, h);
            auto right = loopOf(rightSide);
            auto left = loopOf(leftSide);
            if (Loop{{centre}}.signedArea() < T{}) {
                std::swap(left, right);
                if (left) {
                    *left = left->reversed();
                }
                if (right) {
                    *right = right->reversed();
                }
            }
            // The outer side can't fold the way the curve turns; were it to,
            // it's left as it is.
            if (!right) {
                right = Loop{{Loop{{rightSide}}.signedArea() >= T{} ? Edge{rightSide} : Edge{leftSide}}};
                if (right->signedArea() < T{}) {
                    *right = right->reversed();
                }
            }
            BRep out{{std::move(*right)}};
            if (left && left->signedArea() > T{}) {
                out.loops.push_back(left->reversed());
            }
            return out.simplified();
        }

        /// The region the line 2h long square across `curve` (an open curve)
        /// sweeps along it, its sides' folds trimmed as strokeCurve() trims
        /// them, added to `parts`.  Where a fold runs up to an end, the side
        /// is kept up to its cusp, and joined to the curve's end there by a
        /// line: the part of the body swept past the centres of curvature
        /// is left out, as it lies within any cap or join there.
        static void curveBody(const Offset& curve, T h, std::vector<BRep>& parts, int depth = 0) {
            const std::vector<Offset> pieces = cuspFree(curve);
            if (pieces.size() > 1) {
                for (const Offset& piece : pieces) {
                    curveBody(piece, h, parts, depth);
                }
                return;
            }
            const Offset right = beside(curve, -h);
            const Offset left = beside(curve, h);
            auto r = trimmed(right, curve);
            auto l = trimmed(left, curve);
            if (r && l && (r->whole || l->whole)) {
                if (!(r->whole && l->whole)) {
                    parts.push_back(halfBody(curve, r->whole ? left : right, !r->whole));
                }
                return;
            }
            if (!r || !l || r->whole || l->whole) {
                if (depth < halvings) {
                    curveBody(curve.piece(T{}, T{0.5}), h, parts, depth + 1);
                    curveBody(curve.piece(T{0.5}, T{1}), h, parts, depth + 1);
                    return;
                }
                if (!r || r->whole) {
                    r = Trim{{{T{}, T{1}}}, std::nullopt, std::nullopt, false};
                }
                if (!l || l->whole) {
                    l = Trim{{{T{}, T{1}}}, std::nullopt, std::nullopt, false};
                }
            }
            Loop loop;
            const auto to = [&](const Vector<2, T>& point) {
                const Vector<2, T> from = endPoint(loop.edges.back());
                if (from != point) {
                    loop.edges.emplace_back(Line<2, T>{from, point});
                }
            };
            for (const auto& [a, b] : r->keep) {
                loop.edges.emplace_back(right.piece(a, b));
            }
            if (r->endFold || l->endFold) {
                to(curve.endPoint());
            }
            to(left.pointAt(l->keep.back().second));
            for (auto it = l->keep.rbegin(); it != l->keep.rend(); ++it) {
                loop.edges.emplace_back(left.piece(it->second, it->first));
            }
            if (r->startFold || l->startFold) {
                to(curve.startPoint());
            }
            to(right.pointAt(r->keep.front().first));
            parts.push_back({{std::move(loop)}});
        }

        /// Where `curve` stops between its ends, its derivative vanishing, as
        /// it does where it comes to a point and turns back: there its
        /// offsets jump from one side to the other, so it's stroked in pieces
        /// either side.
        [[nodiscard]] static std::vector<T> stops(const Bezier<2, T>& curve) {
            const Vector<2, T> a = curve.control1 - curve.start;
            const Vector<2, T> b = curve.control2 - curve.control1;
            const Vector<2, T> c = curve.end - curve.control2;
            const T scale = std::max({a.magnitude(), b.magnitude(), c.magnitude()});
            std::vector<T> out;
            if (!(scale > T{})) {
                return out;
            }
            // The derivative over 3 is a(1-t)² + 2b(1-t)t + ct²: a quadratic
            // A t² + B t + C in each coordinate.
            const auto roots = [&](std::size_t axis) {
                std::vector<T> found;
                const T qa = a[axis] - 2 * b[axis] + c[axis];
                const T qb = 2 * (b[axis] - a[axis]);
                const T qc = a[axis];
                if (std::abs(qa) <= scale * std::numeric_limits<T>::epsilon()) {
                    if (qb != T{}) {
                        found.push_back(-qc / qb);
                    }
                } else if (const T discriminant = qb * qb - 4 * qa * qc; discriminant >= -scale * scale * T{1e-12}) {
                    const T root = std::sqrt(std::max(discriminant, T{}));
                    found.push_back((-qb - root) / (2 * qa));
                    found.push_back((-qb + root) / (2 * qa));
                }
                return found;
            };
            for (const std::size_t axis : {std::size_t{0}, std::size_t{1}}) {
                for (const T t : roots(axis)) {
                    if (t > T{1} / 4096 && t < 1 - T{1} / 4096 && derivativeAt(curve, t).magnitude() <= 3 * scale * T{1e-7} &&
                        std::ranges::none_of(out, [&](T s) { return std::abs(s - t) < T{1} / 4096; })) {
                        out.push_back(t);
                    }
                }
            }
            std::ranges::sort(out);
            return out;
        }

        /// `curve` as pieces between where it stops (see stops()).
        [[nodiscard]] static std::vector<Offset> unstopped(const Bezier<2, T>& curve) {
            std::vector<Offset> out;
            T from{};
            for (const T t : stops(curve)) {
                out.push_back({curve, T{}, from, t});
                from = t;
            }
            out.push_back({curve, T{}, from, T{1}});
            return out;
        }

        /// The polyline sampleCount() divides an edge into, evenly in its parameter, with each
        /// segment's box grown to take in the slack crossings() allows and a box round all of
        /// those.
        struct Polyline {
            std::vector<Vector<2, T>> points;
            std::vector<Box<2, T>> segments;
            Box<2, T> reach;
        };

        /// The parameters, from 0 to 1 in order, between which an edge runs only one way in y or x:
        /// a handful for any edge but an arc sweeping round many times, so held in place.
        class Turns {
        public:
            void push_back(T s) {
                if (_many.empty() && _count < _few.size()) {
                    _few[_count++] = s;
                    return;
                }
                if (_many.empty()) {
                    _many.assign(_few.begin(), _few.begin() + static_cast<std::ptrdiff_t>(_count));
                }
                _many.push_back(s);
            }
            [[nodiscard]] T* begin() noexcept { return _many.empty() ? _few.data() : _many.data(); }
            [[nodiscard]] T* end() noexcept { return begin() + size(); }
            [[nodiscard]] const T* begin() const noexcept { return _many.empty() ? _few.data() : _many.data(); }
            [[nodiscard]] const T* end() const noexcept { return begin() + size(); }
            [[nodiscard]] std::size_t size() const noexcept { return _many.empty() ? _count : _many.size(); }
            [[nodiscard]] T operator[](std::size_t i) const noexcept { return begin()[i]; }
            /// Keeps those `keep` passes.
            template <class F>
            void retain(F&& keep) {
                if (_many.empty()) {
                    _count = static_cast<std::size_t>(std::remove_if(_few.begin(), _few.begin() + static_cast<std::ptrdiff_t>(_count), [&](T s) { return !keep(s); }) - _few.begin());
                } else {
                    std::erase_if(_many, [&](T s) { return !keep(s); });
                }
            }

        private:
            std::array<T, 8> _few{};
            std::size_t _count = 0;
            std::vector<T> _many;
        };

        /// An edge with what splitting it and sorting its pieces look up
        /// again and again: its ends and box, how many pieces sampleCount()
        /// divides it into, and their polyline for a curve other than a line
        /// or circular arc (whose crossings and nearest points are found
        /// exactly), the parameters between which it runs only one way in y,
        /// the most x moves for a unit of parameter along it, and the height
        /// its start is counted at
        /// when counting how its loop winds round a point.  That's the height
        /// the edge before it in its loop ends at, where they meet within the
        /// tolerance, so that a ray level with where they meet sees the two
        /// at the same height, as it must to count them once between them,
        /// even where rounding leaves their ends a hair apart.
        struct Prepared {
            Edge edge;
            Vector<2, T> first;
            Vector<2, T> last;
            Box<2, T> box;
            std::size_t pieces;
            Polyline polyline;
            Turns turns;
            /// The most x moves for a unit of parameter along the edge (see
            /// xSpeedOf()), or less than nothing until it is needed.
            mutable T xSpeed;
            T startHeight;
        };

        [[nodiscard]] static Prepared prepare(const Edge& edge) {
            const Vector<2, T> first = startPoint(edge);
            const std::size_t pieces = sampleCount(edge);
            // An offset's is found by sampling, so only once it is needed.
            const T speed = std::holds_alternative<OffsetCurve<T>>(edge) ? T{-1} : xSpeed(edge);
            Prepared out{edge, first, endPoint(edge), edgeBox(edge), pieces, {}, yTurns(edge), speed, first.y()};
            if (!lineOrArc(edge)) {
                out.polyline = polylineOf(edge, pieces);
            }
            return out;
        }

        /// The polyline `edge` is divided into, in `pieces` evenly in its parameter.
        [[nodiscard]] static Polyline polylineOf(const Edge& edge, std::size_t pieces) {
            Polyline out;
            out.points.reserve(pieces + 1);
            if (const auto* arc = std::get_if<Arc<T>>(&edge); arc != nullptr && pieces > 1) {
                // A circular arc's samples are evenly spaced round it, so
                // each is the one before turned by the same step, from its
                // start to its end.
                const T step = arc->sweep.radians() / static_cast<T>(pieces);
                const T c = std::cos(step);
                const T s = std::sin(step);
                const Vector<2, T> first = startPoint(edge);
                Vector<2, T> offset = first - arc->center;
                out.points.push_back(first);
                for (std::size_t i = 1; i < pieces; ++i) {
                    offset = Vector<2, T>{offset.x() * c - offset.y() * s, offset.x() * s + offset.y() * c};
                    out.points.push_back(arc->center + offset);
                }
                out.points.push_back(endPoint(edge));
            } else {
                for (std::size_t i = 0; i <= pieces; ++i) {
                    out.points.push_back(pointAt(edge, static_cast<T>(i) / static_cast<T>(pieces)));
                }
            }
            // Polylines crossing within 1/64 of a segment's length past its
            // ends count; twice that keeps rounding from losing any.
            out.segments.reserve(pieces);
            out.reach = {out.points.front(), out.points.front()};
            for (std::size_t i = 0; i < pieces; ++i) {
                const Vector<2, T>& a = out.points[i];
                const Vector<2, T>& b = out.points[i + 1];
                Box<2, T> segment;
                for (std::size_t k = 0; k < 2; ++k) {
                    const T slack = std::abs(b[k] - a[k]) / 32;
                    segment.start[k] = std::min(a[k], b[k]) - slack;
                    segment.end[k] = std::max(a[k], b[k]) + slack;
                    out.reach.start[k] = std::min(out.reach.start[k], segment.start[k]);
                    out.reach.end[k] = std::max(out.reach.end[k], segment.end[k]);
                }
                out.segments.push_back(segment);
            }
            return out;
        }

        /// The polyline of `prepared`, as prepare() keeps it, or made in `scratch` for a line or
        /// circular arc.
        [[nodiscard]] static const Polyline& polylineOf(const Prepared& prepared, Polyline& scratch) {
            if (!prepared.polyline.points.empty()) {
                return prepared.polyline;
            }
            scratch = polylineOf(prepared.edge, prepared.pieces);
            return scratch;
        }

        [[nodiscard]] static std::size_t edgeCount(const BRep& shape) noexcept {
            std::size_t out = 0;
            for (const auto& loop : shape.loops) {
                out += loop.edges.size();
            }
            return out;
        }

        /// Every edge of `shape` prepared, loop by loop, each counted as
        /// starting at the height the edge before it ends where they meet
        /// within `tolerance`.
        [[nodiscard]] static std::vector<Prepared> prepare(const BRep& shape, T tolerance) {
            std::vector<Prepared> out;
            out.reserve(edgeCount(shape));
            for (const auto& loop : shape.loops) {
                const std::size_t begin = out.size();
                for (const auto& edge : loop.edges) {
                    out.push_back(prepare(edge));
                }
                for (std::size_t k = begin; k < out.size(); ++k) {
                    const Prepared& before = out[k == begin ? out.size() - 1 : k - 1];
                    if ((out[k].first - before.last).magnitude() <= tolerance) {
                        out[k].startHeight = before.last.y();
                    }
                }
            }
            return out;
        }

        /// The box round `edge` and the height its start is counted at.
        [[nodiscard]] static Box<2, T> countedBox(const Prepared& edge) noexcept {
            Box<2, T> out = edge.box;
            out.start[1] = std::min(out.start[1], edge.startHeight);
            out.end[1] = std::max(out.end[1], edge.startHeight);
            return out;
        }

        /// A shape's edges, prepared, and perhaps a tree of their boxes, each
        /// taking in the height its start is counted at (see countedBox())
        /// and grown by `tolerance`, so that those near a point or another
        /// edge are found without looking at the rest.  Regions looked for
        /// near a point or edge are grown by the tolerance too, so that
        /// between them they take in every edge the exact test of the boxes
        /// passes, however the sums round, and a few more for that test to
        /// turn away.
        struct Indexed {
            std::vector<Prepared> edges;
            T tolerance{};
            std::optional<BoxTree<2, T>> tree;
        };

        /// The edges of `shape`, prepared, with a tree of their boxes where it
        /// saves more time than it takes to build: where there are more edges
        /// than fill one of its leaves, and more than a few edges of the other
        /// shape, `others`, to look for near them.  A pad's clearance taken
        /// from a zone is quicker looked through edge by edge, and so is the
        /// zone, for the clearance's few edges.
        [[nodiscard]] static Indexed indexed(const BRep& shape, std::size_t others, T tolerance) {
            return indexed(prepare(shape, tolerance), others, tolerance);
        }

        [[nodiscard]] static Indexed indexed(std::vector<Prepared> edges, std::size_t others, T tolerance) {
            Indexed out{std::move(edges), tolerance, std::nullopt};
            if (out.edges.size() <= 8 || others <= 32) {
                return out;
            }
            std::vector<Box<2, T>> boxes;
            boxes.reserve(out.edges.size());
            for (const Prepared& edge : out.edges) {
                boxes.push_back(grown(countedBox(edge), tolerance));
            }
            out.tree.emplace(boxes);
            return out;
        }

        /// Calls `visit` with the index of each edge of `shape` whose
        /// countedBox(), grown by its tolerance, overlaps `region`, in no
        /// particular order.
        template <class F>
        static void visitNear(const Indexed& shape, const Box<2, T>& region, F&& visit) {
            if (!shape.tree) {
                for (std::size_t i = 0; i < shape.edges.size(); ++i) {
                    if (overlap(countedBox(shape.edges[i]), region, shape.tolerance)) {
                        visit(i);
                    }
                }
                return;
            }
            (void)shape.tree->anyOverlapping(region, [&](std::size_t i) {
                visit(i);
                return false;
            });
        }

        /// The ordered `box` grown by `amount` on every side.
        [[nodiscard]] static Box<2, T> grown(const Box<2, T>& box, T amount) noexcept { return {box.start - amount, box.end + amount}; }

        // Each edge is followed by a parameter s from 0 at its start to 1 at
        // its end: along the line, through the sweep, or Bezier t.

        [[nodiscard]] static T theta(const EllipseArc<T>& arc, T s) noexcept { return arc.start.radians() + arc.sweep.radians() * s; }

        /// An ellipse arc's point at angle θ is c + u cos θ + v sin θ.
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
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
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
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        return e.derivativeAt(s);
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

        /// The most x moves for a unit of parameter along the edge `prepared`,
        /// found the first time it is asked for.
        [[nodiscard]] static T xSpeedOf(const Prepared& prepared) noexcept {
            if (prepared.xSpeed < T{}) {
                prepared.xSpeed = xSpeed(prepared.edge);
            }
            return prepared.xSpeed;
        }

        /// The most x moves for a unit of parameter along `edge`.
        [[nodiscard]] static T xSpeed(const Edge& edge) noexcept {
            return std::visit(
                [](const auto& e) -> T {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return std::abs(e.direction().x());
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        // The derivative blends the control polygon's sides,
                        // three times over.
                        return 3 *
                               std::max(
                                   {std::abs(e.control1.x() - e.start.x()), std::abs(e.control2.x() - e.control1.x()), std::abs(e.end.x() - e.control2.x())});
                    } else if constexpr (std::same_as<E, Arc<T>>) {
                        return std::abs(e.sweep.radians() * e.radius);
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        return e.xSpeed();
                    } else {
                        return std::abs(e.sweep.radians()) * std::max(std::abs(e.radii.x()), std::abs(e.radii.y()));
                    }
                },
                edge);
        }

        /// The part of `edge` from s0 to s1, as the same kind of edge.
        [[nodiscard]] static Edge piece(const Edge& edge, T s0, T s1) noexcept {
            return std::visit(
                [&](const auto& e) -> Edge {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return Line<2, T>{e.start + e.direction() * s0, e.start + e.direction() * s1};
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return e.piece(s0, s1);
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        return e.piece(s0, s1);
                    } else {
                        E out = e;
                        out.start = e.start + e.sweep * s0;
                        out.sweep = e.sweep * (s1 - s0);
                        return out;
                    }
                },
                edge);
        }

        /// Parameters dividing `edge` into a polyline close enough to start
        /// Newton's method from.
        [[nodiscard]] static std::size_t sampleCount(const Edge& edge) {
            return std::visit(
                [](const auto& e) -> std::size_t {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return 1;
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return 32;
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        // More than a Bézier's: an offset bends tighter
                        // than its base on the inside of its turns.
                        return std::min<std::size_t>(256, std::max<std::size_t>(16, e.steps() / 2));
                    } else {
                        return std::max<std::size_t>(4, static_cast<std::size_t>(std::ceil(std::abs(e.sweep.radians()) * 32 / std::numbers::pi_v<T>)));
                    }
                },
                edge);
        }

        /// For an arc, the box of its whole circle, which holds edgeBox() of it
        /// whatever the rounding and needs no trigonometry: what the circle's box
        /// is enough to settle needs no more.  None for any other edge.
        [[nodiscard]] static std::optional<Box<2, T>> circleBox(const Edge& edge) noexcept {
            const auto* arc = std::get_if<Arc<T>>(&edge);
            if (arc == nullptr) {
                return std::nullopt;
            }
            const T radius = std::abs(arc->radius);
            return Box<2, T>{{arc->center.x() - radius, arc->center.y() - radius}, {arc->center.x() + radius, arc->center.y() + radius}};
        }

        /// Grows `box`, the box of what has been included so far, to hold `loop` too.
        static void include(std::optional<Box<2, T>>& box, const Loop& loop) noexcept {
            for (const Edge& edge : loop.edges) {
                if (box) {
                    const auto circle = circleBox(edge);
                    if (circle && circle->start.x() >= box->start.x() && circle->start.y() >= box->start.y() && circle->end.x() <= box->end.x() &&
                        circle->end.y() <= box->end.y()) {
                        continue;
                    }
                }
                const Box<2, T> own = edgeBox(edge);
                if (!box) {
                    box = own;
                    continue;
                }
                for (std::size_t i = 0; i < 2; ++i) {
                    box->start[i] = std::min(box->start[i], own.start[i]);
                    box->end[i] = std::max(box->end[i], own.end[i]);
                }
            }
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

        /// The parameter on the edge `prepared` nearest `point`, and its
        /// distance: found directly on a line or circular arc, and on other
        /// curves by Newton's method from the nearest point of the polyline
        /// sampleCount() divides them into.
        [[nodiscard]] static std::pair<T, T> nearest(const Prepared& prepared, const Vector<2, T>& point) {
            if (lineOrArc(prepared.edge)) {
                return nearestOnLineOrArc(prepared, point);
            }
            const auto [s, distance, jet] = nearestOnCurve(prepared, point);
            return {s, distance};
        }

        /// nearest() on a line or circular arc.
        [[nodiscard]] static std::pair<T, T> nearestOnLineOrArc(const Prepared& prepared, const Vector<2, T>& point) {
            const Edge& edge = prepared.edge;
            if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                const Vector<2, T> d = line->direction();
                const T length = d.dot(d);
                const T s = length > T{} ? std::clamp((point - line->start).dot(d) / length, T{}, T{1}) : T{};
                return {s, static_cast<T>((line->start + d * s - point).magnitude())};
            }
            // The point of a circle nearest `point` is the one toward it from
            // the centre, and the further round the circle from there, the
            // further away, so off the arc the end it is nearer round to is
            // nearest.
            if (const auto* arc = std::get_if<Arc<T>>(&edge); arc != nullptr && arc->radius > T{} && arc->sweep.radians() != T{}) {
                const T s = parameterOf(edge, point);
                if (s < T{}) {
                    return {T{}, static_cast<T>((prepared.first - point).magnitude())};
                }
                if (s > T{1}) {
                    return {T{1}, static_cast<T>((prepared.last - point).magnitude())};
                }
                return {s, std::abs(static_cast<T>((point - arc->center).magnitude()) - arc->radius)};
            }
            const auto [s, distance, jet] = nearestOnCurve(prepared, point);
            return {s, distance};
        }

        /// The parameter on the curve `prepared` nearest `point`, its distance
        /// and the curve's jet there.
        struct Nearest {
            T s;
            T distance;
            Jet jet;
        };

        /// nearest() on any edge, with the jet there: from the nearest point
        /// of its polyline, by Newton's method on the square of the distance,
        /// stepping by its first two derivatives where it curves upward and
        /// by the first alone where it doesn't, until the step is within
        /// rounding of nothing.
        [[nodiscard]] static Nearest nearestOnCurve(const Prepared& prepared, const Vector<2, T>& point) {
            const Edge& edge = prepared.edge;
            Polyline scratch;
            const Polyline& polyline = polylineOf(prepared, scratch);
            const T pieces = static_cast<T>(prepared.pieces);
            T best{};
            T bestSquared = std::numeric_limits<T>::max();
            for (std::size_t i = 0; i < prepared.pieces; ++i) {
                const Vector<2, T> a = polyline.points[i];
                const Vector<2, T> d = polyline.points[i + 1] - a;
                const T length = d.dot(d);
                const T t = length > T{} ? std::clamp((point - a).dot(d) / length, T{}, T{1}) : T{};
                const Vector<2, T> off = a + d * t - point;
                if (const T squared = off.dot(off); squared < bestSquared) {
                    bestSquared = squared;
                    const T from = static_cast<T>(i) / pieces;
                    best = from + (static_cast<T>(i + 1) / pieces - from) * t;
                }
            }
            Jet jet = jetOf(edge, best);
            for (int i = 0; i < 16; ++i) {
                const Vector<2, T> off = jet.point - point;
                const T speed = jet.first.dot(jet.first);
                const T bend = speed + off.dot(jet.second);
                const T curving = bend > T{} ? bend : speed;
                if (!(curving > T{})) {
                    break;
                }
                const T next = std::clamp(best - off.dot(jet.first) / curving, T{}, T{1});
                if (next == best) {
                    break;
                }
                const bool settled = std::abs(next - best) <= 4 * std::numeric_limits<T>::epsilon();
                best = next;
                jet = jetOf(edge, best);
                if (settled) {
                    break;
                }
            }
            return {best, static_cast<T>((jet.point - point).magnitude()), jet};
        }

        /// The parameter on the line or circular arc `edge` nearest to
        /// `point`, which lies on its line or circle: beyond an end when the
        /// point is off the edge, past whichever end is nearer.
        [[nodiscard]] static T parameterOf(const Edge& edge, const Vector<2, T>& point) noexcept {
            if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                const Vector<2, T> d = line->direction();
                return (point - line->start).dot(d) / d.dot(d);
            }
            const auto& arc = std::get<Arc<T>>(edge);
            const T turn = 2 * std::numbers::pi_v<T>;
            const T sweep = arc.sweep.radians();
            T from = std::fmod(std::atan2(point.y() - arc.center.y(), point.x() - arc.center.x()) - arc.start.radians(), turn);
            if (sweep > T{} && from < T{}) {
                from += turn;
            } else if (sweep < T{} && from > T{}) {
                from -= turn;
            }
            const T s = from / sweep;
            const T before = s - turn / std::abs(sweep);
            return s - 1 <= -before ? s : before;
        }

        /// Where the edges `a` and `b` cross, as pairs of parameters, found
        /// exactly when both are lines or circular arcs: where their lines
        /// and circles meet, or where they pass within `tolerance` of
        /// meeting; none if either is another kind of curve.
        [[nodiscard]] static std::optional<std::vector<std::pair<T, T>>> exactCrossings(const Edge& a, const Edge& b, T tolerance) {
            const auto simple = [](const Edge& e) { return std::holds_alternative<Line<2, T>>(e) || std::holds_alternative<Arc<T>>(e); };
            if (!simple(a) || !simple(b)) {
                return std::nullopt;
            }
            // At most two: kept here rather than on the heap, as this is asked of every pair of
            // edges near each other.
            std::array<Vector<2, T>, 2> points;
            std::size_t found = 0;
            // Where the line through `start` along `d` meets the circle of
            // `radius` about `center`.
            const auto lineCircle = [&](const Vector<2, T>& start, const Vector<2, T>& d, const Vector<2, T>& center, T radius) {
                const Vector<2, T> along = unit(d);
                const Vector<2, T> foot = start + along * (center - start).dot(along);
                const T off = static_cast<T>((center - foot).magnitude());
                if (off > radius + tolerance) {
                    return;
                }
                const T half = off < radius ? std::sqrt(radius * radius - off * off) : T{};
                points[found++] = foot - along * half;
                if (half > T{}) {
                    points[found++] = foot + along * half;
                }
            };
            const auto* lineA = std::get_if<Line<2, T>>(&a);
            const auto* lineB = std::get_if<Line<2, T>>(&b);
            if (lineA && lineB) {
                const Vector<2, T> r = lineA->direction();
                const Vector<2, T> d = lineB->direction();
                if (const T denominator = cross(r, d); denominator != T{}) {
                    points[found++] = lineA->start + r * (cross(lineB->start - lineA->start, d) / denominator);
                }
            } else if (lineA || lineB) {
                const Line<2, T>& line = lineA ? *lineA : *lineB;
                const Arc<T>& arc = std::get<Arc<T>>(lineA ? b : a);
                lineCircle(line.start, line.direction(), arc.center, arc.radius);
            } else {
                const Arc<T>& first = std::get<Arc<T>>(a);
                const Arc<T>& second = std::get<Arc<T>>(b);
                const Vector<2, T> between = second.center - first.center;
                const T d = static_cast<T>(between.magnitude());
                // Circles about the same centre meet everywhere or nowhere;
                // where their edges' ends touch is found apart.
                if (d > tolerance && d <= first.radius + second.radius + tolerance && d >= std::abs(first.radius - second.radius) - tolerance) {
                    const Vector<2, T> e = between * (T{1} / d);
                    const T along = (d * d + first.radius * first.radius - second.radius * second.radius) / (2 * d);
                    const T across = std::sqrt(std::max(T{}, first.radius * first.radius - along * along));
                    const Vector<2, T> foot = first.center + e * along;
                    points[found++] = foot + leftOf(e) * across;
                    if (across > T{}) {
                        points[found++] = foot - leftOf(e) * across;
                    }
                }
            }
            std::vector<std::pair<T, T>> out;
            for (const auto& point : std::span(points).first(found)) {
                const T s = std::clamp(parameterOf(a, point), T{}, T{1});
                const T t = std::clamp(parameterOf(b, point), T{}, T{1});
                if ((pointAt(a, s) - pointAt(b, t)).magnitude() <= tolerance) {
                    out.emplace_back(s, t);
                }
            }
            return out;
        }

        /// Where the edges `a` and `b` cross, as pairs of parameters.
        /// How close the edges `a` and `b` come, when each is a line or a
        /// circular arc; none if either is another kind of curve.  Where two
        /// such edges don't cross, they come closest at an end of one, or
        /// between points on both where the line joining them is square to
        /// both: along the line through two arcs' centres, or for a line and
        /// an arc, from the foot of the centre on the line out along the
        /// radius through it.  (Concentric arcs keep the difference of their
        /// radii apart wherever both run.)
        [[nodiscard]] static std::optional<T> closestApproach(const Prepared& a, const Prepared& b) {
            if (!lineOrArc(a.edge) || !lineOrArc(b.edge)) {
                return std::nullopt;
            }
            T best = std::min({nearest(b, a.first).second, nearest(b, a.last).second, nearest(a, b.first).second, nearest(a, b.last).second});
            squareApproaches(a, b, [&](const Vector<2, T>& onA, const Vector<2, T>& onB) { best = std::min(best, static_cast<T>((onA - onB).magnitude())); });
            return best;
        }

        /// Whether `edge` is a line or a true circular arc, for which how close it
        /// comes is found directly.
        [[nodiscard]] static bool lineOrArc(const Edge& edge) noexcept {
            const auto* arc = std::get_if<Arc<T>>(&edge);
            return std::holds_alternative<Line<2, T>>(edge) || (arc != nullptr && arc->radius > T{} && arc->sweep.radians() != T{});
        }

        /// Calls `visit` with the points on the lines or arcs `a` and `b` where the
        /// line joining them is square to both: see closestApproach().
        template <class Visit>
        static void squareApproaches(const Prepared& a, const Prepared& b, Visit&& visit) {
            // The point of `arc` the unit `direction` from its centre, if it
            // runs through it.
            const auto onArc = [](const Arc<T>& arc, const Vector<2, T>& direction) -> std::optional<Vector<2, T>> {
                const Vector<2, T> point = arc.center + direction * arc.radius;
                const T s = parameterOf(Edge{arc}, point);
                return s >= T{} && s <= T{1} ? std::optional(point) : std::nullopt;
            };
            // Calls `found` with the foot on `line` and the point of `arc` square to it.
            const auto lineAndArc = [&](const Line<2, T>& line, const Arc<T>& arc, auto&& found) {
                const Vector<2, T> d = line.direction();
                const T length = d.dot(d);
                if (!(length > T{})) {
                    return;
                }
                const T t = (arc.center - line.start).dot(d) / length;
                if (t < T{} || t > T{1}) {
                    return;
                }
                const Vector<2, T> foot = line.start + d * t;
                const Vector<2, T> out = foot - arc.center;
                const T reach = static_cast<T>(out.magnitude());
                const Vector<2, T> direction = reach > T{} ? out * (1 / reach) : unit(leftOf(d));
                for (const T side : {T{1}, T{-1}}) {
                    if (const auto point = onArc(arc, direction * side)) {
                        found(foot, *point);
                    }
                }
            };
            const auto* lineA = std::get_if<Line<2, T>>(&a.edge);
            const auto* lineB = std::get_if<Line<2, T>>(&b.edge);
            const auto* arcA = std::get_if<Arc<T>>(&a.edge);
            const auto* arcB = std::get_if<Arc<T>>(&b.edge);
            if (lineA && arcB) {
                lineAndArc(*lineA, *arcB, [&](const Vector<2, T>& foot, const Vector<2, T>& point) { visit(foot, point); });
            } else if (arcA && lineB) {
                lineAndArc(*lineB, *arcA, [&](const Vector<2, T>& foot, const Vector<2, T>& point) { visit(point, foot); });
            } else if (arcA && arcB) {
                const Vector<2, T> between = arcB->center - arcA->center;
                const T apart = static_cast<T>(between.magnitude());
                if (apart > T{}) {
                    const Vector<2, T> direction = between * (1 / apart);
                    for (const T sideA : {T{1}, T{-1}}) {
                        if (const auto pointA = onArc(*arcA, direction * sideA)) {
                            for (const T sideB : {T{1}, T{-1}}) {
                                if (const auto pointB = onArc(*arcB, direction * sideB)) {
                                    visit(*pointA, *pointB);
                                }
                            }
                        }
                    }
                } else if (const auto pointA = onArc(*arcA, unit(b.first - arcB->center))) {
                    visit(*pointA, b.first);
                } else if (const auto pointB = onArc(*arcB, unit(a.first - arcA->center))) {
                    visit(a.first, *pointB);
                }
            }
        }

        /// Calls `visit` with an Approach for each place the edges `a` and `b` come
        /// closest: where they cross, from each end of either to its nearest point
        /// on the other, where the line between them is square to both, and, on
        /// other curves, at each least distance found along `a` as meets() finds it.
        template <class Visit>
        static void approaches(const Prepared& a, const Prepared& b, T tolerance, Visit&& visit) {
            const auto found = [&](const Vector<2, T>& onA, const Vector<2, T>& onB) { visit(Approach{onA, onB, static_cast<T>((onA - onB).magnitude())}); };
            for (const auto& [s, t] : crossings(a, b, tolerance)) {
                found(pointAt(a.edge, s), pointAt(b.edge, t));
            }
            for (const auto& end : {a.first, a.last}) {
                found(end, pointAt(b.edge, nearest(b, end).first));
            }
            for (const auto& end : {b.first, b.last}) {
                found(pointAt(a.edge, nearest(a, end).first), end);
            }
            if (lineOrArc(a.edge) && lineOrArc(b.edge)) {
                squareApproaches(a, b, found);
                return;
            }
            const auto apart = [&](T s) { return nearest(b, pointAt(a.edge, s)).second; };
            const std::size_t pieces = std::max<std::size_t>(a.pieces, 8);
            std::vector<T> gaps(pieces + 1);
            for (std::size_t k = 0; k <= pieces; ++k) {
                gaps[k] = apart(static_cast<T>(k) / static_cast<T>(pieces));
            }
            for (std::size_t k = 0; k <= pieces; ++k) {
                if ((k > 0 && gaps[k - 1] < gaps[k]) || (k < pieces && gaps[k + 1] < gaps[k])) {
                    continue;
                }
                T lo = static_cast<T>(k == 0 ? 0 : k - 1) / static_cast<T>(pieces);
                T hi = static_cast<T>(std::min(k + 1, pieces)) / static_cast<T>(pieces);
                for (int n = 0; n < 100 && hi - lo > std::numeric_limits<T>::epsilon(); ++n) {
                    const T left = lo + (hi - lo) / 3;
                    const T right = hi - (hi - lo) / 3;
                    if (apart(left) < apart(right)) {
                        hi = right;
                    } else {
                        lo = left;
                    }
                }
                const Vector<2, T> onA = pointAt(a.edge, (lo + hi) / 2);
                found(onA, pointAt(b.edge, nearest(b, onA).first));
            }
        }

        /// How the edge `k` of `loop` adds to how the loops wind round `point`.
        /// As winding() counts it over every edge prepared, but preparing the edge
        /// only when its box reaches the ray from the point: an edge whose box,
        /// taking in the height its start is counted at (see countedBox()), ends
        /// left of the point, or lies wholly above or below it, cannot cross the
        /// ray.  That height is within the tolerance of the edge's start, so the
        /// box alone, grown by twice that, turns most edges away first.
        [[nodiscard]] static int windingOfEdge(const Loop& loop, std::size_t k, const Vector<2, T>& point, T tolerance) {
            const Edge& edge = loop.edges[k];
            const auto misses = [&](const Box<2, T>& box) {
                return box.end.x() < point.x() || box.start.y() - 2 * tolerance > point.y() || box.end.y() + 2 * tolerance < point.y();
            };
            if (const auto circle = circleBox(edge); circle && misses(*circle)) {
                return 0;
            }
            const Box<2, T> box = edgeBox(edge);
            if (misses(box)) {
                return 0;
            }
            // The height its start is counted at, as prepare() finds it.
            const Vector<2, T> first = startPoint(edge);
            const Vector<2, T> before = endPoint(loop.edges[k == 0 ? loop.edges.size() - 1 : k - 1]);
            const T height = (first - before).magnitude() <= tolerance ? before.y() : first.y();
            if (std::min(box.start.y(), height) > point.y() || std::max(box.end.y(), height) < point.y()) {
                return 0;
            }
            Prepared prepared = prepare(edge);
            prepared.startHeight = height;
            return rayCrossings(prepared, point);
        }

        /// Where the edges `a` and `b` cross, as pairs of parameters.  Where
        /// they lie along each other (see alongside()), they meet at the ends
        /// of that stretch and nowhere within it.  The polylines of two such
        /// curves meet at every corner, and how far one lies to the left of
        /// the other changes sign wherever rounding takes it, so the searches
        /// below would find crossings all along it, cutting both into pieces
        /// that a later boolean cuts again where its own polylines meet.
        [[nodiscard]] static std::vector<std::pair<T, T>> crossings(const Prepared& a, const Prepared& b, T tolerance) {
            if (auto exact = exactCrossings(a.edge, b.edge, tolerance)) {
                return std::move(*exact);
            }
            const std::vector<Alongside> along = alongside(a, b, tolerance);
            std::vector<std::pair<T, T>> out;
            // One lying wholly along the other crosses it nowhere else.
            if (!std::ranges::any_of(along, [](const Alongside& stretch) { return stretch.wholly; })) {
                out = polylineCrossings(a, b, tolerance);
                shallowCrossings(a, b, tolerance, out);
                std::erase_if(out, [&](const std::pair<T, T>& crossing) {
                    return std::ranges::any_of(along, [&](const Alongside& stretch) {
                        const auto [s, t] = crossing;
                        return s > stretch.s0 && s < stretch.s1 && t > std::min(stretch.t0, stretch.t1) && t < std::max(stretch.t0, stretch.t1) &&
                               lengthBetween(a.edge, stretch.s0, s) > tolerance && lengthBetween(a.edge, s, stretch.s1) > tolerance;
                    });
                });
                std::erase_if(out, [&](const std::pair<T, T>& crossing) { return touchingEnd(a, b, crossing.first, tolerance) || touchingEnd(b, a, crossing.second, tolerance); });
            }
            for (const Alongside& stretch : along) {
                for (const auto& [s, t] : {std::pair{stretch.s0, stretch.t0}, std::pair{stretch.s1, stretch.t1}}) {
                    const Vector<2, T> point = pointAt(a.edge, s);
                    if (std::ranges::none_of(out, [&](const std::pair<T, T>& c) { return (pointAt(a.edge, c.first) - point).magnitude() <= tolerance; })) {
                        out.emplace_back(s, t);
                    }
                }
            }
            return out;
        }

        /// Where the curve of `edge` crosses itself, each as the parameters of its two passes
        /// there, the smaller first.  A line or an arc doesn't, nor does a curve whose polyline
        /// turns through less than a right angle all along, as it can't come back across its own
        /// path.  Any other is cut where its polyline has turned through a right angle since the
        /// last cut, into stretches that can't cross themselves either, and those are crossed
        /// with each other as different edges are, leaving out where one runs into the next.
        [[nodiscard]] static std::vector<std::pair<T, T>> selfCrossings(const Prepared& edge, T tolerance) {
            if (!std::holds_alternative<Bezier<2, T>>(edge.edge) && !std::holds_alternative<OffsetCurve<T>>(edge.edge)) {
                return {};
            }
            const auto& points = edge.polyline.points;
            if (points.size() < 4) {
                return {};
            }
            const T quarter = std::numbers::pi_v<T> / 2;
            std::vector<std::size_t> cuts{0};
            T turned{};
            std::optional<Vector<2, T>> before;
            for (std::size_t k = 0; k + 1 < points.size(); ++k) {
                const Vector<2, T> after = points[k + 1] - points[k];
                if (after == Vector<2, T>{}) {
                    continue;
                }
                if (before) {
                    const T angle = std::abs(std::atan2(cross(*before, after), before->dot(after)));
                    if (turned + angle > quarter) {
                        cuts.push_back(k);
                        turned = T{};
                    } else {
                        turned += angle;
                    }
                }
                before = after;
            }
            if (cuts.size() == 1) {
                return {};
            }
            cuts.push_back(points.size() - 1);
            const T steps = static_cast<T>(points.size() - 1);
            std::vector<std::pair<T, T>> ranges;
            std::vector<Prepared> stretches;
            for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
                const T s0 = static_cast<T>(cuts[i]) / steps;
                const T s1 = static_cast<T>(cuts[i + 1]) / steps;
                ranges.emplace_back(s0, s1);
                stretches.push_back(prepare(piece(edge.edge, s0, s1)));
            }
            std::vector<std::pair<T, T>> out;
            for (std::size_t a = 0; a < stretches.size(); ++a) {
                for (std::size_t b = a + 1; b < stretches.size(); ++b) {
                    if (!overlap(stretches[a].box, stretches[b].box, tolerance)) {
                        continue;
                    }
                    for (const auto& [s, t] : crossings(stretches[a], stretches[b], tolerance)) {
                        const T u = ranges[a].first + (ranges[a].second - ranges[a].first) * s;
                        const T v = ranges[b].first + (ranges[b].second - ranges[b].first) * t;
                        // Not where one stretch runs into the next, nor found twice where
                        // stretches meet.
                        if (lengthBetween(edge.edge, u, v) <= 2 * tolerance) {
                            continue;
                        }
                        const Vector<2, T> p = pointAt(edge.edge, u);
                        const Vector<2, T> q = pointAt(edge.edge, v);
                        if (std::ranges::any_of(out, [&](const std::pair<T, T>& c) {
                                return (pointAt(edge.edge, c.first) - p).magnitude() <= tolerance && (pointAt(edge.edge, c.second) - q).magnitude() <= tolerance;
                            })) {
                            continue;
                        }
                        out.emplace_back(u, v);
                    }
                }
            }
            return out;
        }

        /// Whether `a` at `s` is where it crosses `b` only as far as the tolerance can tell: an end
        /// of `a` lies on `b`, and from `s` to that end `a` stays within the tolerance of `b`.  So
        /// two curves that touch where one ends, leaving it tangent, are split there and not a
        /// little way off, where finding where they meet settles slowly and stops short, though
        /// they are no further apart there than rounding.  A crossing at an angle stays within
        /// the tolerance of the other no further than the tolerance from it, where it's taken to
        /// be at the end anyway.
        [[nodiscard]] static bool touchingEnd(const Prepared& a, const Prepared& b, T s, T tolerance) {
            for (const T end : {T{}, T{1}}) {
                if (s == end || !passing(b, end == T{} ? a.first : a.last, tolerance)) {
                    continue;
                }
                constexpr int samples = 8;
                bool within = true;
                for (int k = 1; k < samples && within; ++k) {
                    within = nearest(b, pointAt(a.edge, s + (end - s) * static_cast<T>(k) / samples)).second <= tolerance;
                }
                if (within) {
                    return true;
                }
            }
            return false;
        }

        /// A stretch of `a`, from `s0` to `s1` along it, that lies along `b`
        /// from `t0` to `t1` (either way round), and whether it is all of
        /// either.
        struct Alongside {
            T s0;
            T s1;
            T t0;
            T t1;
            bool wholly;
        };

        /// The stretches where the curves `a` and `b` lie along each other,
        /// within `tolerance`: the same curve, or pieces of one, as where a
        /// shape is combined with one that shares its boundary.  Two pieces of
        /// one curve part only where one of them ends, so each such stretch
        /// runs between ends of `a` and places where `b`'s ends lie on `a`; it
        /// is taken to lie along `b` where `a` passes within the tolerance of
        /// `b` at evenly spaced places through it.  Stretches no longer than
        /// twice the tolerance (the shortest piece a boolean keeps) are left
        /// out, as are their places: an end of `a` and `b`'s end beside it.
        [[nodiscard]] static std::vector<Alongside> alongside(const Prepared& a, const Prepared& b, T tolerance) {
            std::vector<T> places;
            if (passing(b, a.first, tolerance)) {
                places.push_back(T{});
            }
            if (passing(b, a.last, tolerance)) {
                places.push_back(T{1});
            }
            for (const auto& end : {b.first, b.last}) {
                if (const auto s = passing(a, end, tolerance)) {
                    places.push_back(*s);
                }
            }
            if (places.size() < 2) {
                return {};
            }
            const T shortest = 2 * tolerance;
            std::ranges::sort(places);
            std::vector<T> kept;
            for (const T s : places) {
                if (!kept.empty() && lengthBetween(a.edge, kept.back(), s) <= shortest) {
                    // An end of `a` stays where it is.
                    if (s == T{1}) {
                        kept.back() = s;
                    }
                    continue;
                }
                kept.push_back(s);
            }
            constexpr std::size_t samples = 8;
            std::vector<Alongside> out;
            for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
                const T s0 = kept[i];
                const T s1 = kept[i + 1];
                bool lies = true;
                for (std::size_t k = 1; k < samples && lies; ++k) {
                    lies = nearest(b, pointAt(a.edge, s0 + (s1 - s0) * static_cast<T>(k) / static_cast<T>(samples))).second <= tolerance;
                }
                if (!lies) {
                    continue;
                }
                const T t0 = nearest(b, pointAt(a.edge, s0)).first;
                const T t1 = nearest(b, pointAt(a.edge, s1)).first;
                if (!out.empty() && out.back().s1 == s0) {
                    out.back().s1 = s1;
                    out.back().t1 = t1;
                } else {
                    out.push_back({s0, s1, t0, t1, false});
                }
            }
            for (Alongside& stretch : out) {
                const T low = std::min(stretch.t0, stretch.t1);
                const T high = std::max(stretch.t0, stretch.t1);
                stretch.wholly = (stretch.s0 == T{} && stretch.s1 == T{1}) ||
                                 (lengthBetween(b.edge, T{}, low) <= shortest && lengthBetween(b.edge, high, T{1}) <= shortest);
            }
            return out;
        }

        /// Where `a` crosses `b` at so shallow an angle that their polylines may not: where how far
        /// `a` is to the left of `b` changes sign along `a`, between samples, or within a dip
        /// toward `b` that turns back before the next sample.  Each is found by bisection and
        /// added to `out` unless a crossing already there is within `tolerance` of it.
        static void shallowCrossings(const Prepared& a, const Prepared& b, T tolerance, std::vector<std::pair<T, T>>& out) {
            // How far left of `b` the point of `a` at `s` lies, and where on `b`; none past its ends.
            const auto side = [&](T s) -> std::optional<std::pair<T, T>> {
                const Vector<2, T> point = pointAt(a.edge, s);
                if (lineOrArc(b.edge)) {
                    const auto [t, distance] = nearestOnLineOrArc(b, point);
                    if (!(t > T{}) || !(t < T{1})) {
                        return std::nullopt;
                    }
                    const T sign = cross(derivativeAt(b.edge, t), point - pointAt(b.edge, t)) >= T{} ? T{1} : T{-1};
                    return std::pair{sign * distance, t};
                }
                const auto [t, distance, jet] = nearestOnCurve(b, point);
                if (!(t > T{}) || !(t < T{1})) {
                    return std::nullopt;
                }
                const T sign = cross(jet.first, point - jet.point) >= T{} ? T{1} : T{-1};
                return std::pair{sign * distance, t};
            };
            const auto add = [&](T lo, T hi) {
                auto low = side(lo);
                if (!low) {
                    return;
                }
                for (int n = 0; n < 64 && hi - lo > std::numeric_limits<T>::epsilon(); ++n) {
                    const T middle = (lo + hi) / 2;
                    const auto at = side(middle);
                    if (!at) {
                        return;
                    }
                    if ((at->first > T{}) == (low->first > T{})) {
                        lo = middle;
                        low = at;
                    } else {
                        hi = middle;
                    }
                }
                const T s = (lo + hi) / 2;
                const Vector<2, T> point = pointAt(a.edge, s);
                const auto [t, distance] = nearest(b, point);
                if (distance > tolerance) {
                    return;
                }
                for (const auto& [s0, t0] : out) {
                    if ((pointAt(a.edge, s0) - point).magnitude() <= tolerance) {
                        return;
                    }
                }
                out.emplace_back(s, t);
            };
            const std::size_t pieces = std::max<std::size_t>(a.pieces, 32);
            // Only stretches of `a` that come within the tolerance of `b`'s box can hold a crossing
            // add() keeps: anything it finds further off is too far from `b`.  A Bézier stretch lies
            // within its control points, so their box, doubly grown for rounding, is taken for it,
            // and an offset's stretch within its distance of its base's.
            const auto hull = [](const Bezier<2, T>& curve) {
                Box<2, T> box{curve.start, curve.start};
                for (const Vector<2, T>& point : {curve.control1, curve.control2, curve.end}) {
                    box.start = {std::min(box.start.x(), point.x()), std::min(box.start.y(), point.y())};
                    box.end = {std::max(box.end.x(), point.x()), std::max(box.end.y(), point.y())};
                }
                return box;
            };
            std::vector<char> isNear(pieces, 1);
            for (std::size_t k = 0; k < pieces; ++k) {
                const Edge stretch = piece(a.edge, static_cast<T>(k) / static_cast<T>(pieces), static_cast<T>(k + 1) / static_cast<T>(pieces));
                Box<2, T> box;
                if (const auto* curve = std::get_if<Bezier<2, T>>(&stretch)) {
                    box = hull(*curve);
                } else if (const auto* offset = std::get_if<OffsetCurve<T>>(&stretch)) {
                    const T low = std::min(offset->from, offset->to);
                    const T high = std::max(offset->from, offset->to);
                    if (const auto* bezier = std::get_if<Bezier<2, T>>(&offset->base)) {
                        box = hull(bezier->piece(low, high));
                    } else {
                        box = edgeBox(piece(Edge{std::get<EllipseArc<T>>(offset->base)}, low, high));
                    }
                    const T reach = std::abs(offset->distance);
                    box = {box.min() - Vector<2, T>{reach, reach}, box.max() + Vector<2, T>{reach, reach}};
                } else {
                    box = edgeBox(stretch);
                }
                isNear[k] = overlap(box, b.box, 2 * tolerance) ? 1 : 0;
            }
            std::vector<std::optional<std::pair<T, T>>> sides(pieces + 1);
            for (std::size_t k = 0; k <= pieces; ++k) {
                if ((k > 0 && isNear[k - 1]) || (k < pieces && isNear[k])) {
                    sides[k] = side(static_cast<T>(k) / static_cast<T>(pieces));
                }
            }
            for (std::size_t k = 0; k < pieces; ++k) {
                if (!isNear[k]) {
                    continue;
                }
                const auto& here = sides[k];
                const auto& there = sides[k + 1];
                const T lo = static_cast<T>(k) / static_cast<T>(pieces);
                const T hi = static_cast<T>(k + 1) / static_cast<T>(pieces);
                if (here && there && (here->first > T{}) != (there->first > T{})) {
                    add(lo, hi);
                    continue;
                }
                // Both on one side, or one past `b`'s ends: the deepest dip toward `b` between them,
                // and if it reaches past `b`, a crossing either side of it.
                // Only where it comes near enough `b` for a dip between the samples to reach it:
                // within a quarter of the stretch's chord.
                const auto* known = here && there ? (std::abs(here->first) < std::abs(there->first) ? &*here : &*there) : here ? &*here : there ? &*there : nullptr;
                const T chord = static_cast<T>((pointAt(a.edge, hi) - pointAt(a.edge, lo)).magnitude());
                if (!known || std::abs(known->first) > chord / 4 + tolerance) {
                    continue;
                }
                const T sign = known->first > T{} ? T{1} : T{-1};
                const auto toward = [&](T s) {
                    const auto at = side(s);
                    return at ? sign * at->first : std::numeric_limits<T>::max();
                };
                // A golden-section search, keeping one of its two points from step to step: an
                // evaluation a step, narrowing to as little of the stretch (0.618^41, about 4e-9)
                // as 48 steps of thirds did with two.
                const T ratio = (std::sqrt(T{5}) - 1) / 2;
                T left = lo;
                T right = hi;
                T first = right - ratio * (right - left);
                T second = left + ratio * (right - left);
                T atFirst = toward(first);
                T atSecond = toward(second);
                for (int n = 0; n < 41 && right - left > std::numeric_limits<T>::epsilon(); ++n) {
                    if (atFirst < atSecond) {
                        right = second;
                        second = first;
                        atSecond = atFirst;
                        first = right - ratio * (right - left);
                        atFirst = toward(first);
                    } else {
                        left = first;
                        first = second;
                        atFirst = atSecond;
                        second = left + ratio * (right - left);
                        atSecond = toward(second);
                    }
                }
                const T deepest = (left + right) / 2;
                if (toward(deepest) < T{}) {
                    if (here) {
                        add(lo, deepest);
                    }
                    if (there) {
                        add(deepest, hi);
                    }
                }
            }
        }

        /// Where the polylines of `a` and `b` cross, each crossing settled onto the curves by
        /// Newton's method.
        [[nodiscard]] static std::vector<std::pair<T, T>> polylineCrossings(const Prepared& a, const Prepared& b, T tolerance) {
            std::vector<std::pair<T, T>> out;
            Polyline scratchA;
            Polyline scratchB;
            const Polyline& polylineA = polylineOf(a, scratchA);
            const Polyline& polylineB = polylineOf(b, scratchB);
            const T piecesA = static_cast<T>(a.pieces);
            const T piecesB = static_cast<T>(b.pieces);
            const auto atA = [&](std::size_t i) { return static_cast<T>(i) / piecesA; };
            const auto atB = [&](std::size_t j) { return static_cast<T>(j) / piecesB; };
            for (std::size_t i = 0; i < a.pieces; ++i) {
                // Segments whose grown boxes miss can't cross.
                if (!overlap(polylineA.segments[i], polylineB.reach, T{})) {
                    continue;
                }
                const Vector<2, T> p = polylineA.points[i];
                const Vector<2, T> r = polylineA.points[i + 1] - p;
                for (std::size_t j = 0; j < b.pieces; ++j) {
                    if (!overlap(polylineA.segments[i], polylineB.segments[j], T{})) {
                        continue;
                    }
                    const Vector<2, T> q = polylineB.points[j];
                    const Vector<2, T> d = polylineB.points[j + 1] - q;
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
                    // polylines cross, until it settles.
                    T s = std::clamp(atA(i) + (atA(i + 1) - atA(i)) * u, T{}, T{1});
                    T t = std::clamp(atB(j) + (atB(j + 1) - atB(j)) * v, T{}, T{1});
                    for (int k = 0; k < 16; ++k) {
                        const Vector<2, T> f = pointAt(a.edge, s) - pointAt(b.edge, t);
                        const Vector<2, T> da = derivativeAt(a.edge, s);
                        const Vector<2, T> db = derivativeAt(b.edge, t);
                        const T determinant = cross(db, da);
                        if (determinant == T{}) {
                            break;
                        }
                        const T nextS = std::clamp(s - cross(db, f) / determinant, T{}, T{1});
                        const T nextT = std::clamp(t - cross(da, f) / determinant, T{}, T{1});
                        if (nextS == s && nextT == t) {
                            break;
                        }
                        s = nextS;
                        t = nextT;
                    }
                    if ((pointAt(a.edge, s) - pointAt(b.edge, t)).magnitude() <= tolerance) {
                        out.emplace_back(s, t);
                    }
                }
            }
            return out;
        }

        /// The parameter at which `edge` passes within `tolerance` of
        /// `point`, if it does.
        [[nodiscard]] static std::optional<T> passing(const Prepared& edge, const Vector<2, T>& point, T tolerance) {
            if (!overlap(Box<2, T>{point, point}, edge.box, tolerance) || clearOf(edge.edge, point, tolerance)) {
                return std::nullopt;
            }
            if (const auto [s, distance] = nearest(edge, point); distance <= tolerance) {
                return s;
            }
            return std::nullopt;
        }

        /// Whether `edge` is a line so far from `point`, across it, that
        /// nearest() can't find it within `tolerance`.  Lines' boxes overlap
        /// where the lines don't, so many reach a point that only one passes.
        [[nodiscard]] static bool clearOf(const Edge& edge, const Vector<2, T>& point, T tolerance) noexcept {
            const auto* line = std::get_if<Line<2, T>>(&edge);
            return line != nullptr && across(*line, point, tolerance);
        }

        /// How far `point` is to the left of `line`, turning from its
        /// direction toward the x axis's quarter turn, times the line's
        /// length, if it's further either way than `slack` by more than
        /// rounding here or there could account for: a few units in the last
        /// place of the largest coordinate.
        [[nodiscard]] static std::optional<T> across(const Line<2, T>& line, const Vector<2, T>& point, T slack) noexcept {
            const Vector<2, T> d = line.direction();
            const T length = static_cast<T>(d.magnitude());
            T scale{};
            for (std::size_t i = 0; i < 2; ++i) {
                scale = std::max({scale, std::abs(point[i]), std::abs(line.start[i]), std::abs(line.end[i])});
            }
            const T out = cross(d, point - line.start);
            if (!(length > T{}) || !(std::abs(out) > (slack + scale * 64 * std::numeric_limits<T>::epsilon()) * length)) {
                return std::nullopt;
            }
            return out;
        }

        /// How many times the loops of `shape` wind round `point`, counted
        /// where they cross the ray from it toward +x: over the edges whose
        /// boxes reach the ray, in no particular order since only the total
        /// counts.
        [[nodiscard]] static int winding(const Indexed& shape, const Vector<2, T>& point) {
            return winding(shape, point, [](std::size_t) { return true; });
        }

        /// As winding(), counting only the edges `counted` says to.
        template <class Counted>
        [[nodiscard]] static int winding(const Indexed& shape, const Vector<2, T>& point, const Counted& counted) {
            int out = 0;
            const Box<2, T> ray{point, {std::numeric_limits<T>::max(), point.y()}};
            visitNear(shape, ray, [&](std::size_t i) {
                if (counted(i)) {
                    out += rayCrossings(shape.edges[i], point);
                }
            });
            return out;
        }

        /// How many times the loops of `shape` wind round each of `points`,
        /// as winding() counts it, found for them all together.  An edge
        /// wholly to the right of a point crosses its ray or not by height
        /// alone, so those edges are counted for every point in one sweep
        /// from right to left, and only the edges whose boxes reach a point
        /// are looked at for it alone.  Without a tree the shape is small
        /// enough to look through for each point, as it is too when a
        /// coordinate isn't a number, so can't be sorted.
        [[nodiscard]] static std::vector<int> windings(const Indexed& shape, const std::vector<Vector<2, T>>& points) {
            return windings(shape, points, [](std::size_t) { return true; });
        }

        /// As windings(), counting only the edges `counted` says to.
        template <class Counted>
        [[nodiscard]] static std::vector<int> windings(const Indexed& shape, const std::vector<Vector<2, T>>& points, const Counted& counted) {
            std::vector<int> out(points.size());
            const auto eachAlone = [&] {
                for (std::size_t i = 0; i < points.size(); ++i) {
                    out[i] = winding(shape, points[i], counted);
                }
            };
            if (!shape.tree) {
                eachAlone();
                return out;
            }
            std::vector<T> heights;
            heights.reserve(points.size());
            for (const auto& point : points) {
                if (std::isnan(point.x()) || std::isnan(point.y())) {
                    eachAlone();
                    return out;
                }
                heights.push_back(point.y());
            }
            std::ranges::sort(heights);
            heights.erase(std::ranges::unique(heights).begin(), heights.end());

            // An edge wholly to the right of a point, as rayCrossings() counts
            // it, crosses the point's ray once more upward than downward if
            // its end is above the point and its start isn't, once more
            // downward if the other way round, and as often each way
            // otherwise: each piece between its turns counts where one end is
            // above the point and the other isn't, so all but the edge's own
            // ends cancel.  It's counted only within its box, too.  So each
            // edge counts `step` for the points left of `x`, where its box
            // starts, at heights from `bottom` up to `top`, taking in `top`
            // only when `topIn`: from its lower end, taken in, to its higher,
            // left out, and from its box's bottom to its top, both taken in.
            // Comparing heights here comes to the same as rayCrossings()
            // comparing their differences with zero.
            struct Span {
                T x;
                T bottom;
                T top;
                bool topIn;
                int step;
            };

            std::vector<Span> spans;
            spans.reserve(shape.edges.size());
            for (std::size_t k = 0; k < shape.edges.size(); ++k) {
                if (!counted(k)) {
                    continue;
                }
                const Prepared& edge = shape.edges[k];
                const Box<2, T> box = countedBox(edge);
                const T y0 = edge.startHeight;
                const T y1 = edge.last.y();
                if (std::isnan(box.start.x()) || std::isnan(box.start.y()) || std::isnan(box.end.y()) || std::isnan(y0) || std::isnan(y1)) {
                    eachAlone();
                    return out;
                }
                const T top = std::max(y0, y1);
                const bool topIn = top > box.end.y();
                spans.push_back({box.start.x(), std::max(std::min(y0, y1), box.start.y()), topIn ? box.end.y() : top, topIn, y1 > y0 ? 1 : -1});
            }
            std::ranges::sort(spans, std::ranges::greater{}, &Span::x);

            // The count at each height of the spans swept so far, as a
            // Fenwick tree of the steps between heights: adding a span and
            // totalling a height each take time growing as the logarithm of
            // how many heights there are.
            std::vector<int> steps(heights.size() + 1);
            const auto add = [&](std::size_t place, int step) {
                for (++place; place < steps.size(); place += place & (~place + 1)) {
                    steps[place] += step;
                }
            };
            const auto countAt = [&](std::size_t place) {
                int count = 0;
                for (++place; place > 0; place -= place & (~place + 1)) {
                    count += steps[place];
                }
                return count;
            };
            const auto index = [&](auto found) {
                return static_cast<std::size_t>(found - heights.begin());
            };

            std::vector<std::size_t> order(points.size());
            for (std::size_t i = 0; i < order.size(); ++i) {
                order[i] = i;
            }
            std::ranges::sort(order, std::ranges::greater{}, [&](std::size_t i) { return points[i].x(); });
            std::size_t swept = 0;
            for (const std::size_t i : order) {
                const Vector<2, T>& point = points[i];
                for (; swept < spans.size() && spans[swept].x > point.x(); ++swept) {
                    const Span& span = spans[swept];
                    const auto from = std::ranges::lower_bound(heights, span.bottom);
                    const auto to = span.topIn ? std::ranges::upper_bound(heights, span.top) : std::ranges::lower_bound(heights, span.top);
                    if (from < to) {
                        add(index(from), span.step);
                        add(index(to), -span.step);
                    }
                }
                int count = countAt(index(std::ranges::lower_bound(heights, point.y())));
                visitNear(shape, {point, point}, [&](std::size_t k) {
                    const Prepared& edge = shape.edges[k];
                    if (counted(k) && !(edge.box.start.x() > point.x())) {
                        count += rayCrossings(edge, point);
                    }
                });
                out[i] = count;
            }
            return out;
        }

        /// How many times `prepared` crosses the ray from `point` toward +x,
        /// each crossing upward counting one and each downward minus one.
        [[nodiscard]] static int rayCrossings(const Prepared& prepared, const Vector<2, T>& point) {
            const Box<2, T> box = countedBox(prepared);
            if (box.end.x() < point.x() || box.start.y() > point.y() || box.end.y() < point.y()) {
                return 0;
            }
            // Split the edge where it turns in y, then count each piece by
            // its ends, as a polygon's edges are counted.  Where pieces end
            // at the edge's ends, it's taken to start at its startHeight and
            // end at its own end, so that edges meeting at a point the ray
            // passes through see it at the same height and count it once
            // between them.
            int out = 0;
            const Edge& edge = prepared.edge;
            const auto& at = prepared.turns;
            const auto heightAt = [&](T s) {
                return (s == T{} ? prepared.startHeight : (s == T{1} ? prepared.last : pointAt(edge, s)).y()) - point.y();
            };
            for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                T lo = at[i];
                T hi = at[i + 1];
                const T y0 = heightAt(lo);
                const T y1 = heightAt(hi);
                if ((y0 <= T{}) == (y1 <= T{})) {
                    continue;
                }
                // Close in on where the piece crosses the ray's line until
                // x, moving no more than xSpeed for a unit of parameter,
                // can't reach the point's from where it's got to.  An edge
                // wholly to the right crosses the ray.  So does a line
                // running up with the point clearly on its left, or down with
                // it on its right, which closing in finds too: it can only go
                // astray where the point is within rounding of the line.
                bool right = box.start.x() > point.x();
                bool decided = right;
                if (const auto* line = std::get_if<Line<2, T>>(&edge); line != nullptr && !decided) {
                    if (const auto left = across(*line, point, T{})) {
                        right = *left * line->direction().y() > T{};
                        decided = true;
                    }
                }
                // A piece of a circular arc runs through one half of its
                // circle, left or right of the centre, so it meets the ray's
                // line a half-chord to that side, when the point's height is
                // within the piece's own (rather than only the one its start
                // is counted at).
                if (const auto* arc = std::get_if<Arc<T>>(&edge); arc != nullptr && !decided && arc->radius > T{}) {
                    const auto height = [&](T s) { return s == T{} ? prepared.first.y() : (s == T{1} ? prepared.last : pointAt(edge, s)).y(); };
                    const T from = height(lo);
                    const T to = height(hi);
                    if (point.y() >= std::min(from, to) && point.y() <= std::max(from, to)) {
                        const T dy = std::abs(point.y() - arc->center.y());
                        const T half = std::sqrt(std::max(T{}, (arc->radius - dy) * (arc->radius + dy)));
                        const T middle = arc->start.radians() + arc->sweep.radians() * (lo + hi) / 2;
                        right = arc->center.x() + (std::cos(middle) >= T{} ? half : -half) > point.x();
                        decided = true;
                    }
                }
                for (int k = 0; !decided && k < 64; ++k) {
                    const T mid = (lo + hi) / 2;
                    const Vector<2, T> here = pointAt(edge, mid);
                    if (std::abs(here.x() - point.x()) > xSpeedOf(prepared) * (hi - lo) / 2) {
                        right = here.x() > point.x();
                        decided = true;
                    } else if ((here.y() - point.y() <= T{}) == (y0 <= T{})) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                if (!decided) {
                    right = pointAt(edge, (lo + hi) / 2).x() > point.x();
                }
                if (right) {
                    out += y1 > y0 ? 1 : -1;
                }
            }
            return out;
        }

        /// The parameters, from 0 to 1, between which `edge` runs only one
        /// way in y.
        [[nodiscard]] static Turns yTurns(const Edge& edge) { return turnsIn(edge, 1); }

        /// The parameters, from 0 to 1, between which `edge` runs only one
        /// way in the coordinate `axis` (0 for x, 1 for y).
        [[nodiscard]] static Turns turnsIn(const Edge& edge, std::size_t axis) {
            Turns out;
            out.push_back(T{});
            std::visit(
                [&](const auto& e) {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Bezier<2, T>>) {
                        const T a = -e.start[axis] + 3 * e.control1[axis] - 3 * e.control2[axis] + e.end[axis];
                        const T b = 2 * (e.start[axis] - 2 * e.control1[axis] + e.control2[axis]);
                        const T c = e.control1[axis] - e.start[axis];
                        if (a == T{}) {
                            if (b != T{}) {
                                out.push_back(-c / b);
                            }
                        } else if (const T discriminant = b * b - 4 * a * c; discriminant >= T{}) {
                            // As Bezier::boundingBox() finds them, without
                            // losing one to cancellation when a is next to
                            // nothing.
                            if (const T q = -(b + std::copysign(std::sqrt(discriminant), b)) / 2; q != T{}) {
                                out.push_back(q / a);
                                out.push_back(c / q);
                            }
                        }
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        for (const T s : e.turns(axis)) {
                            out.push_back(s);
                        }
                    } else if constexpr (!std::same_as<E, Line<2, T>>) {
                        EllipseArc<T> arc;
                        if constexpr (std::same_as<E, Arc<T>>) {
                            arc = e.ellipseArc();
                        } else {
                            arc = e;
                        }
                        // The coordinate turns where -u sin θ + v cos θ is
                        // zero: on a circle, y where cos θ is and x where
                        // sin θ is.
                        const T sweep = arc.sweep.radians();
                        if (sweep == T{}) {
                            return;
                        }
                        const T pi = std::numbers::pi_v<T>;
                        T first = axis == 1 ? pi / 2 : T{};
                        if constexpr (!std::same_as<E, Arc<T>>) {
                            first = std::atan2(axisV(arc)[axis], axisU(arc)[axis]);
                        }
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
            out.retain([](T s) { return s >= T{} && s <= T{1}; });
            std::sort(out.begin(), out.end());
            return out;
        }

        /// Join `edges` end to start into loops, an end meeting a start no
        /// more than `tolerance` away.
        [[nodiscard]] static BRep stitch(std::vector<Edge> edges, T tolerance) {
            const T reachable = tolerance;
            BRep out;
            std::vector<bool> used(edges.size());
            std::vector<Vector<2, T>> starts;
            starts.reserve(edges.size());
            for (const auto& edge : edges) {
                starts.push_back(startPoint(edge));
            }
            // The edges in order of where they start in x, so those starting
            // within `reachable` of a point are found without looking at the
            // rest.
            std::vector<std::size_t> byX(edges.size());
            for (std::size_t i = 0; i < byX.size(); ++i) {
                byX[i] = i;
            }
            std::ranges::sort(byX, [&](std::size_t a, std::size_t b) { return starts[a].x() < starts[b].x(); });
            // The tolerance defaultTolerance() gives a shape as far out as these edges' ends.
            T extent{};
            for (const auto& edge : edges) {
                for (const Vector<2, T>& point : {startPoint(edge), endPoint(edge)}) {
                    extent = std::max({extent, std::abs(point.x()), std::abs(point.y())});
                }
            }
            const T fine = std::max(extent, T{1}) * std::sqrt(std::numeric_limits<T>::epsilon()) / 16;
            // Makes `loop`, a run of edges end to start, one of the result's loops.
            const auto finish = [&](Loop loop, bool closed) {
                finishLoop(loop, closed, tolerance, fine);
                out.loops.push_back(std::move(loop));
            };
            for (std::size_t first = 0; first < edges.size(); ++first) {
                if (used[first]) {
                    continue;
                }
                used[first] = true;
                Loop loop{{edges[first]}};
                const Vector<2, T> origin = starts[first];
                // How far the loop has got from where it starts.  An edge
                // shorter than `reachable` ends where it starts, as far as
                // the gap can tell, but closes no loop: the walk goes
                // on until it has got further, and a run that never does is
                // a point, and is dropped.
                const auto reachOf = [&](const Edge& edge) {
                    return std::max((endPoint(edge) - origin).magnitude(), (pointAt(edge, T{1} / 2) - origin).magnitude());
                };
                T reach = reachOf(edges[first]);
                while (reach <= reachable || (endPoint(loop.edges.back()) - origin).magnitude() > reachable) {
                    const Vector<2, T> end = endPoint(loop.edges.back());
                    // The nearest unused start, the first of those equally
                    // near.
                    std::size_t next = edges.size();
                    T best = std::numeric_limits<T>::max();
                    const auto from = std::ranges::lower_bound(byX, end.x() - reachable, {}, [&](std::size_t i) { return starts[i].x(); });
                    for (auto at = from; at != byX.end() && starts[*at].x() <= end.x() + reachable; ++at) {
                        const std::size_t i = *at;
                        if (used[i]) {
                            continue;
                        }
                        const T distance = static_cast<T>((starts[i] - end).magnitude());
                        if (distance < best || (distance == best && i < next)) {
                            best = distance;
                            next = i;
                        }
                    }
                    if (next == edges.size() || best > reachable) {
                        break;
                    }
                    used[next] = true;
                    loop.edges.push_back(edges[next]);
                    reach = std::max(reach, reachOf(edges[next]));
                }
                if (reach <= reachable) {
                    continue;
                }
                const bool closed = (endPoint(loop.edges.back()) - origin).magnitude() <= reachable;
                finish(std::move(loop), closed);
            }
            return out;
        }
        /// Makes `loop`, a run of edges end to start (and from its last to its first where
        /// `closed`), fit to be a loop: pieces of one line, circle or offset joined, lines and curves
        /// moved to start where the edge before ends, and gaps between arcs, which can't move,
        /// bridged by lines where wider than the finer of `tolerance` and `fine`.
        static void finishLoop(Loop& loop, bool closed, T tolerance, T fine) {
            rejoin(loop, closed, tolerance);
            // Close the small gaps left where pieces meet, so that lines
            // and curves start exactly where the edge before them ends;
            // before an arc, whose start can't move, a line or curve
            // ends where it starts instead.
            for (std::size_t i = closed ? 0 : 1; i < loop.edges.size(); ++i) {
                Edge& before = loop.edges[(i + loop.edges.size() - 1) % loop.edges.size()];
                const Vector<2, T> end = endPoint(before);
                if (auto* line = std::get_if<Line<2, T>>(&loop.edges[i])) {
                    line->start = end;
                } else if (auto* curve = std::get_if<Bezier<2, T>>(&loop.edges[i])) {
                    curve->start = end;
                } else if (auto* lineBefore = std::get_if<Line<2, T>>(&before)) {
                    lineBefore->end = startPoint(loop.edges[i]);
                } else if (auto* curveBefore = std::get_if<Bezier<2, T>>(&before)) {
                    curveBefore->end = startPoint(loop.edges[i]);
                }
            }
            // Between two arcs, neither of which can move, a gap is
            // bridged by a line, so that the next combination, taking
            // points no further apart than its tolerance as the same,
            // still finds the loop closed; and so too is a gap narrower
            // than `tolerance` but wider than the finer tolerance the
            // shape is measured at by default (see defaultTolerance()),
            // as a ray passing through it would otherwise cross neither
            // arc.  Where two arcs on circles touching each other cross,
            // each is cut a little apart from the other, as where they
            // cross is so ill-determined.
            std::vector<Edge> bridged;
            bridged.reserve(loop.edges.size());
            for (std::size_t i = 0; i < loop.edges.size(); ++i) {
                if (i > 0 || closed) {
                    const Vector<2, T> end = endPoint(loop.edges[(i + loop.edges.size() - 1) % loop.edges.size()]);
                    const Vector<2, T> start = startPoint(loop.edges[i]);
                    if ((start - end).magnitude() > std::min(tolerance, fine)) {
                        bridged.emplace_back(Line<2, T>{end, start});
                    }
                }
                bridged.push_back(std::move(loop.edges[i]));
            }
            loop.edges = std::move(bridged);
        }

        // ---- Combining shapes through their arrangement ----
        //
        // The edges of the shapes combined are cut into pieces between shared vertices: each
        // edge's ends, which its loop shares with the edges either side, and each place two edges
        // cross, which both share.  Edges lying along each other, as where two shapes share a
        // boundary, cross only where the stretch they share ends (see crossings()), so they are
        // cut into the same pieces there.  Pieces joining the same two vertices that lie within the
        // tolerance of each other are one piece.  With the pieces at each vertex in order round
        // it, the pieces bound faces, and how many times each shape winds round a face is found
        // from its neighbour's across a piece, by how that piece's edges run, starting from each
        // connected group's outside, whose winding one ray finds.  So no winding is judged near a
        // curve, however short a piece, and the pieces kept meet end to start at their vertices
        // by construction.

        /// Joins the sets `a` and `b` are in.
        struct Sets {
            std::vector<std::size_t> parent;

            std::size_t add() {
                parent.push_back(parent.size());
                return parent.size() - 1;
            }

            std::size_t root(std::size_t a) {
                while (parent[a] != a) {
                    parent[a] = parent[parent[a]];
                    a = parent[a];
                }
                return a;
            }

            void join(std::size_t a, std::size_t b) {
                a = root(a);
                b = root(b);
                if (a != b) {
                    parent[std::max(a, b)] = std::min(a, b);
                }
            }
        };

        /// A curve's point and first two derivatives at `s` along `edge`.
        [[nodiscard]] static Jet jetOf(const Edge& edge, T s) noexcept {
            return std::visit(
                [&](const auto& e) -> Jet {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::same_as<E, Line<2, T>>) {
                        return {e.start + e.direction() * s, e.direction(), {}, {}};
                    } else if constexpr (std::same_as<E, Bezier<2, T>>) {
                        return bezierJet(e, s);
                    } else if constexpr (std::same_as<E, Arc<T>>) {
                        return ellipseJet(e.ellipseArc(), s);
                    } else if constexpr (std::same_as<E, OffsetCurve<T>>) {
                        const auto jet = e.jetAt(s);
                        return {jet.point, jet.first, jet.second, {}};
                    } else {
                        return ellipseJet(e, s);
                    }
                },
                edge);
        }

        /// How long `edge` is between `s0` and `s1`: exactly for a line or a circular arc, and
        /// otherwise by the chords of 16 pieces.
        [[nodiscard]] static T lengthBetween(const Edge& edge, T s0, T s1) noexcept {
            if (const auto* line = std::get_if<Line<2, T>>(&edge)) {
                return static_cast<T>(line->direction().magnitude()) * std::abs(s1 - s0);
            }
            if (const auto* arc = std::get_if<Arc<T>>(&edge)) {
                return arc->radius * std::abs(arc->sweep.radians()) * std::abs(s1 - s0);
            }
            T out{};
            Vector<2, T> last = pointAt(edge, s0);
            for (int k = 1; k <= 16; ++k) {
                const Vector<2, T> next = pointAt(edge, s0 + (s1 - s0) * static_cast<T>(k) / 16);
                out += static_cast<T>((next - last).magnitude());
                last = next;
            }
            return out;
        }

        /// The area between `edge` and the chord across its ends, measured from its start so that
        /// it is no less exact far from the origin: none for a line, a segment's for an arc.
        [[nodiscard]] static T enclosedBy(const Edge& edge) noexcept {
            if (std::holds_alternative<Line<2, T>>(edge)) {
                return T{};
            }
            if (const auto* arc = std::get_if<Arc<T>>(&edge)) {
                const T angle = std::abs(arc->sweep.radians());
                return arc->radius * arc->radius * (angle - std::sin(angle)) / 2;
            }
            const Vector<2, T> origin = startPoint(edge);
            T twice{};
            Vector<2, T> last{};
            for (int k = 1; k <= 32; ++k) {
                const Vector<2, T> next = pointAt(edge, static_cast<T>(k) / 32) - origin;
                twice += cross(last, next);
                last = next;
            }
            return std::abs(twice) / 2;
        }

        /// The point of `edge` furthest toward negative x: at an end, or where it turns in x,
        /// found exactly, so that nothing of it lies further left by more than rounding.
        [[nodiscard]] static Vector<2, T> leftmostOf(const Edge& edge) {
            Vector<2, T> best = startPoint(edge);
            const auto consider = [&](const Vector<2, T>& point) {
                if (point.x() < best.x()) {
                    best = point;
                }
            };
            consider(endPoint(edge));
            if (const auto* arc = std::get_if<Arc<T>>(&edge)) {
                // The circle's leftmost point, if the arc runs through it.
                const T start = arc->start.radians();
                const T sweep = arc->sweep.radians();
                const T pi = std::numbers::pi_v<T>;
                T toward = std::remainder(pi - start, 2 * pi);
                if (sweep < T{} && toward > T{}) {
                    toward -= 2 * pi;
                } else if (sweep > T{} && toward < T{}) {
                    toward += 2 * pi;
                }
                if (std::abs(toward) <= std::abs(sweep)) {
                    consider(arc->center - Vector<2, T>{arc->radius, T{}});
                }
            } else if (!std::holds_alternative<Line<2, T>>(edge)) {
                for (const T s : turnsIn(edge, 0)) {
                    consider(pointAt(edge, s));
                }
            }
            return best;
        }

        /// Which of the operands' insides make the result's: one operand's alone, or two
        /// combined by `operation`.
        struct Rule {
            std::size_t operands = 1;
            Operation operation = Operation::unite;

            [[nodiscard]] bool inside(const std::array<int, 2>& winding) const noexcept {
                const bool a = winding[0] != 0;
                if (operands == 1) {
                    return a;
                }
                const bool b = winding[1] != 0;
                switch (operation) {
                    case Operation::unite:
                        return a || b;
                    case Operation::intersect:
                        return a && b;
                    case Operation::subtract:
                        break;
                }
                return a && !b;
            }
        };

        // The region `rule` makes of `operands` (one or two shapes), its boundary the pieces of
        // their edges between faces it puts inside and out, as "Combining shapes through their
        // arrangement" above says.  Points closer than `tolerance` along one edge are the same;
        // vertices are rounded to `grid` where it is positive.
        /// What `find(i, out)` adds to `out` for each `i` below `count`, a run of them at a
        /// time: each run's in order, and the runs in order, so that taking them in turn is
        /// taking each `i`'s in turn.  The runs are found at once where there are enough of
        /// them to be worth it (see forEachIndex()), so `find` must only read what is shared,
        /// or write what is `i`'s alone.
        template <class Found, class Find>
        [[nodiscard]] static std::vector<std::vector<Found>> inRuns(std::size_t count, const Find& find) {
            constexpr std::size_t run = 256;
            const std::size_t runs = (count + run - 1) / run;
            std::vector<std::vector<Found>> out(runs);
            const auto findRun = [&](std::size_t r) {
                for (std::size_t i = r * run; i < std::min(count, (r + 1) * run); ++i) {
                    find(i, out[r]);
                }
            };
            if (runs > 1) {
                forEachIndex(runs, findRun);
            } else if (runs == 1) {
                findRun(0);
            }
            return out;
        }

        /// Calls `work(i)` for each `i` below `count`, a run of them at a time, the runs at once
        /// where there are enough of them to be worth it, so `work` must only read what is
        /// shared, or write what is `i`'s alone.
        template <class Work>
        static void forEachInRuns(std::size_t count, const Work& work) {
            constexpr std::size_t run = 256;
            const std::size_t runs = (count + run - 1) / run;
            const auto workRun = [&](std::size_t r) {
                for (std::size_t i = r * run; i < std::min(count, (r + 1) * run); ++i) {
                    work(i);
                }
            };
            if (runs > 1) {
                forEachIndex(runs, workRun);
            } else if (runs == 1) {
                workRun(0);
            }
        }

        [[nodiscard]] static BRep arranged(std::span<const BRep* const> operands, Rule rule, T tolerance, T grid) {
            // Every edge, numbered through the operands in turn, each operand's prepared in its
            // own list, and the vertices at its ends: each loop's corners shared.
            std::vector<int> operandOf;
            // Each vertex's points, weighted by the length of the edge each lies on, so that one
            // made of several sits where its longest edges put it.
            Sets vertices;
            std::vector<Vector<2, T>> sums;
            std::vector<Vector<2, T>> points;
            std::vector<T> weights;
            const auto addVertex = [&](const Vector<2, T>& at, T weight) {
                points.push_back(at);
                sums.push_back(at * weight);
                weights.push_back(weight);
                return vertices.add();
            };
            std::vector<std::array<std::size_t, 2>> endsOf;
            // Where each operand's edges start in that numbering, and the number of them after the last.
            std::vector<std::size_t> begins(operands.size() + 1);
            for (std::size_t o = 0; o < operands.size(); ++o) {
                begins[o + 1] = begins[o] + edgeCount(*operands[o]);
            }
            const std::size_t count = begins.back();
            if (count == 0) {
                return BRep{};
            }
            operandOf.reserve(count);
            endsOf.reserve(count);
            points.reserve(2 * count);
            sums.reserve(2 * count);
            weights.reserve(2 * count);
            vertices.parent.reserve(2 * count);
            // Each edge, and the one before it in its loop.
            std::vector<std::pair<const Edge*, const Edge*>> edgesOf(count);
            {
                std::size_t k = 0;
                for (const BRep* operand : operands) {
                    for (const auto& loop : operand->loops) {
                        for (std::size_t e = 0; e < loop.edges.size(); ++e) {
                            edgesOf[k++] = {&loop.edges[e], &loop.edges[e == 0 ? loop.edges.size() - 1 : e - 1]};
                        }
                    }
                }
            }
            // Each edge prepared, and its ends and length, a run of them at a time on whichever
            // threads are free.  The ends and lengths are kept apart, so that taking them in turn
            // below reads no more than it needs of what those threads wrote.
            std::vector<std::vector<Prepared>> own(operands.size());
            for (std::size_t o = 0; o < operands.size(); ++o) {
                own[o].resize(begins[o + 1] - begins[o]);
            }
            std::vector<std::array<Vector<2, T>, 2>> endPointsOf(count);
            std::vector<T> lengthsOf(count);
            forEachInRuns(count, [&](std::size_t k) {
                const std::size_t o = static_cast<std::size_t>(std::ranges::upper_bound(begins, k) - begins.begin()) - 1;
                const auto [edge, previous] = edgesOf[k];
                Prepared& prepared = own[o][k - begins[o]];
                prepared = prepare(*edge);
                // Counted from the height the edge before it ends, as prepare() counts it.
                if (const Vector<2, T> before = endPoint(*previous); (prepared.first - before).magnitude() <= tolerance) {
                    prepared.startHeight = before.y();
                }
                endPointsOf[k] = {prepared.first, prepared.last};
                lengthsOf[k] = std::max(lengthBetween(*edge, T{}, T{1}), std::numeric_limits<T>::min());
            });
            T extent{};
            for (std::size_t o = 0; o < operands.size(); ++o) {
                std::size_t k = begins[o];
                for (const auto& loop : operands[o]->loops) {
                    const std::size_t begin = k;
                    for (std::size_t e = 0; e < loop.edges.size(); ++e, ++k) {
                        operandOf.push_back(static_cast<int>(o));
                        const auto& [first, last] = endPointsOf[k];
                        endsOf.push_back({addVertex(first, lengthsOf[k]), addVertex(last, lengthsOf[k])});
                        for (const auto& point : {first, last}) {
                            extent = std::max({extent, std::abs(point.x()), std::abs(point.y())});
                        }
                    }
                    for (std::size_t j = begin; j < k; ++j) {
                        vertices.join(endsOf[j][1], endsOf[j + 1 == k ? begin : j + 1][0]);
                    }
                }
            }
            edgesOf = {};
            endPointsOf = {};
            lengthsOf = {};
            // Each operand's edges indexed apart, with a tree where the other has enough edges
            // to be worth looking for near them.
            std::vector<Indexed> indexes;
            indexes.reserve(operands.size());
            for (std::size_t o = 0; o < operands.size(); ++o) {
                const std::size_t size = own[o].size();
                const std::size_t others = operands.size() == 1 ? size : count - size;
                indexes.push_back(indexed(std::move(own[o]), others, tolerance));
            }
            const auto edgeAt = [&](std::size_t k) -> const Prepared& {
                const auto o = static_cast<std::size_t>(operandOf[k]);
                return indexes[o].edges[k - begins[o]];
            };

            // Where each edge is split besides its ends, and the vertex there: where it crosses
            // another edge, which shares the vertex, and where another's end touches it, at that
            // end's vertex.  All in one list, in the order found, gathered by edge below.
            struct Split {
                std::size_t k;
                T s;
                std::size_t v;
            };
            std::vector<Split> splitsFound;
            // The two edges each crossing is between, in the order the crossings were found.
            std::vector<std::pair<std::size_t, std::size_t>> crossedBy;
            // Each operand of two is whole and doesn't cross itself, so only edges of different
            // ones are looked at together, those of the first against the second; one alone,
            // against itself.
            const std::size_t against = operands.size() > 1 ? 1 : 0;
            const std::size_t searched = operands.size() > 1 ? begins[1] : count;
            // What an edge meets of those after it: where it crosses one, where it crosses
            // itself (`j` is `i`), or where an end of one lies along the other.
            enum class Meeting : unsigned char { crossing, endOfOther, endOfEdge };
            struct Met {
                Meeting how;
                std::size_t i;
                std::size_t j;
                // Which end, of j (endOfOther) or of i (endOfEdge).
                std::size_t end;
                // Where along i, and along j.
                T s;
                T t;
                // A crossing's vertex: where it is, and its weight.
                Vector<2, T> at;
                T weight;
            };
            const auto meetingsOf = [&](std::size_t i, std::vector<Met>& out) {
                const Prepared& edge = edgeAt(i);
                // One alone may hold an edge that crosses itself, as the side of a stroke along
                // a curve that loops round does: split where it does at one vertex.
                if (operands.size() == 1) {
                    for (const auto& [s, t] : selfCrossings(edge, tolerance)) {
                        out.push_back({Meeting::crossing, i, i, 0, s, t, (pointAt(edge.edge, s) + pointAt(edge.edge, t)) * (T{1} / 2),
                                       std::max(2 * lengthBetween(edge.edge, T{}, T{1}), std::numeric_limits<T>::min())});
                    }
                }
                visitNear(indexes[against], grown(edge.box, tolerance), [&](std::size_t local) {
                    const std::size_t j = begins[against] + local;
                    const Prepared& other = edgeAt(j);
                    if (j <= i || !overlap(edge.box, other.box, tolerance)) {
                        return;
                    }
                    for (const auto& [s, t] : crossings(edge, other, tolerance)) {
                        out.push_back({Meeting::crossing, i, j, 0, s, t, (pointAt(edge.edge, s) + pointAt(other.edge, t)) * (T{1} / 2),
                                       std::max(lengthBetween(edge.edge, T{}, T{1}) + lengthBetween(other.edge, T{}, T{1}), std::numeric_limits<T>::min())});
                    }
                    for (std::size_t e = 0; e < 2; ++e) {
                        if (const auto s = passing(edge, e == 0 ? other.first : other.last, tolerance)) {
                            out.push_back({Meeting::endOfOther, i, j, e, *s, T{}, {}, T{}});
                        }
                        if (const auto t = passing(other, e == 0 ? edge.first : edge.last, tolerance)) {
                            out.push_back({Meeting::endOfEdge, i, j, e, T{}, *t, {}, T{}});
                        }
                    }
                });
            };
            // Found for runs of edges at once, then taken in turn, so that the vertices are
            // numbered as finding them in turn numbers them.
            for (const auto& found : inRuns<Met>(searched, meetingsOf)) {
                for (const Met& met : found) {
                    switch (met.how) {
                        case Meeting::crossing: {
                            const std::size_t vertex = addVertex(met.at, met.weight);
                            splitsFound.push_back({met.i, met.s, vertex});
                            splitsFound.push_back({met.j, met.t, vertex});
                            crossedBy.emplace_back(met.i, met.j);
                            break;
                        }
                        case Meeting::endOfOther:
                            splitsFound.push_back({met.i, met.s, endsOf[met.j][met.end]});
                            break;
                        case Meeting::endOfEdge:
                            splitsFound.push_back({met.j, met.t, endsOf[met.i][met.end]});
                            break;
                    }
                }
            }
            // An edge passing through where two others cross is split there too, at the same
            // vertex, so that pieces lying along each other always share their ends.
            {
                const std::size_t first = 2 * count;
                // The edge split, where along it, and the crossing's vertex.
                struct Through {
                    std::size_t k;
                    T s;
                    std::size_t v;
                };
                const auto throughOf = [&](std::size_t c, std::vector<Through>& out) {
                    const std::size_t v = first + c;
                    const Vector<2, T> point = points[v];
                    const auto [i, j] = crossedBy[c];
                    for (std::size_t o = 0; o < operands.size(); ++o) {
                        visitNear(indexes[o], grown(Box<2, T>{point, point}, tolerance), [&](std::size_t local) {
                            const std::size_t k = begins[o] + local;
                            if (k == i || k == j) {
                                return;
                            }
                            if (const auto s = passing(edgeAt(k), point, tolerance)) {
                                out.push_back({k, *s, v});
                            }
                        });
                    }
                };
                for (const auto& found : inRuns<Through>(sums.size() - first, throughOf)) {
                    for (const Through& through : found) {
                        splitsFound.push_back({through.k, through.s, through.v});
                    }
                }
            }
            // Each edge's splits, its start and end first and then those found in the order found,
            // all in one array, from splitBegin[k] to splitEnd[k] for the edge k.
            std::vector<std::size_t> splitBegin(count + 1);
            for (const Split& split : splitsFound) {
                ++splitBegin[split.k + 1];
            }
            for (std::size_t k = 0; k < count; ++k) {
                splitBegin[k + 1] += splitBegin[k] + 2;
            }
            std::vector<std::pair<T, std::size_t>> splits(splitBegin[count]);
            std::vector<std::size_t> splitEnd(count);
            for (std::size_t k = 0; k < count; ++k) {
                splits[splitBegin[k]] = {T{}, endsOf[k][0]};
                splits[splitBegin[k] + 1] = {T{1}, endsOf[k][1]};
                splitEnd[k] = splitBegin[k] + 2;
            }
            for (const Split& split : splitsFound) {
                splits[splitEnd[split.k]++] = {split.s, split.v};
            }
            splitsFound = {};
            const auto splitsOf = [&](std::size_t k) {
                return std::span<std::pair<T, std::size_t>>(splits.data() + splitBegin[k], splitEnd[k] - splitBegin[k]);
            };
            // Splits no further apart along an edge than the tolerance are one vertex: each edge's
            // kept at the start of its own, the rest dropped.  A piece shorter than the distance
            // pieces are ordered at round a vertex (see below) has no way to leave it that means
            // anything there, so its ends are one vertex too.  What is joined depends on each
            // edge's splits alone, so the edges are looked at a run at a time on whichever
            // threads are free, and the vertices joined after, which joined in any order end up
            // in the same sets with the same roots.
            const T shortest = 2 * tolerance;
            const auto mergeSplits = [&](std::size_t k, std::vector<std::pair<std::size_t, std::size_t>>& joins) {
                const auto at = splitsOf(k);
                const Edge& edge = edgeAt(k).edge;
                std::ranges::sort(at, {}, [](const auto& split) { return split.first; });
                std::size_t kept = 1;
                for (std::size_t i = 1; i < at.size(); ++i) {
                    if (lengthBetween(edge, at[kept - 1].first, at[i].first) <= tolerance) {
                        joins.emplace_back(at[kept - 1].second, at[i].second);
                        // The edge's end stays at its end.
                        if (i + 1 == at.size()) {
                            at[kept - 1].first = T{1};
                        }
                        continue;
                    }
                    at[kept++] = at[i];
                }
                // There were at least two, its ends, so there is room for the second.
                if (kept == 1) {
                    at[kept++] = {T{1}, at.front().second};
                }
                at.front().first = T{};
                for (std::size_t i = 0; i + 1 < kept; ++i) {
                    if (lengthBetween(edge, at[i].first, at[i + 1].first) < shortest) {
                        joins.emplace_back(at[i].second, at[i + 1].second);
                    }
                }
                splitEnd[k] = splitBegin[k] + kept;
            };
            for (const auto& joins : inRuns<std::pair<std::size_t, std::size_t>>(count, mergeSplits)) {
                for (const auto& [a, b] : joins) {
                    vertices.join(a, b);
                }
            }

            // Each vertex where its points average, on the grid if there is one.
            std::vector<Vector<2, T>> positions(sums.size());
            {
                std::vector<Vector<2, T>> total(sums.size());
                std::vector<T> many(sums.size());
                for (std::size_t v = 0; v < sums.size(); ++v) {
                    const std::size_t r = vertices.root(v);
                    total[r] = total[r] + sums[v];
                    many[r] += weights[v];
                }
                for (std::size_t v = 0; v < sums.size(); ++v) {
                    if (many[v] > T{}) {
                        Vector<2, T> at = total[v] * (T{1} / many[v]);
                        if (grid > T{}) {
                            at = {std::round(at.x() / grid) * grid, std::round(at.y() / grid) * grid};
                        }
                        positions[v] = at;
                    }
                }
            }

            // The pieces, those joining the same vertices and lying along each other made one,
            // each with how much each operand winds more on its left than its right.
            struct Piece {
                Edge edge;
                std::size_t from;
                std::size_t to;
                std::array<int, 2> contribution{};
            };
            std::vector<Piece> pieces;
            // Those of the pieces prepared, as they are needed: where each is among them, if it is.
            constexpr std::size_t unprepared = std::numeric_limits<std::size_t>::max();
            std::vector<std::size_t> preparedAt;
            std::vector<Prepared> preparedPieces;
            const auto preparedPiece = [&](std::size_t p) -> const Prepared& {
                if (preparedAt[p] == unprepared) {
                    preparedAt[p] = preparedPieces.size();
                    preparedPieces.push_back(prepare(pieces[p].edge));
                }
                return preparedPieces[preparedAt[p]];
            };
            // Every candidate piece, then those joining the same two vertices looked at together.
            struct Candidate {
                std::size_t edge;
                T s0;
                T s1;
                std::size_t from;
                std::size_t to;
            };
            std::vector<Candidate> candidates;
            for (std::size_t k = 0; k < count; ++k) {
                const auto at = splitsOf(k);
                for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                    const std::size_t from = vertices.root(at[i].second);
                    const std::size_t to = vertices.root(at[i + 1].second);
                    const T s0 = at[i].first;
                    const T s1 = at[i + 1].first;
                    if (from == to && lengthBetween(edgeAt(k).edge, s0, s1) < shortest) {
                        continue;
                    }
                    candidates.push_back({k, s0, s1, from, to});
                }
            }
            // By the vertices each joins, the lower first, then in the order made.
            std::vector<std::array<std::size_t, 3>> byEnds(candidates.size());
            for (std::size_t c = 0; c < byEnds.size(); ++c) {
                const auto [low, high] = std::minmax(candidates[c].from, candidates[c].to);
                byEnds[c] = {low, high, c};
            }
            std::ranges::sort(byEnds);
            // Each candidate's piece of its edge, made on whichever threads are free, and whether
            // it is dropped: a piece back to where it starts must enclose something, as a circle
            // does, and not just go out and back, as a line between ends made one vertex does.
            std::vector<Edge> parts(candidates.size());
            std::vector<char> dropped(candidates.size());
            forEachInRuns(candidates.size(), [&](std::size_t n) {
                const Candidate& c = candidates[n];
                const Edge& edge = edgeAt(c.edge).edge;
                parts[n] = piece(edge, c.s0, c.s1);
                dropped[n] = c.from == c.to && enclosedBy(parts[n]) <= tolerance * lengthBetween(edge, c.s0, c.s1);
            });
            pieces.reserve(candidates.size());
            preparedAt.reserve(candidates.size());
            for (std::size_t g = 0; g < byEnds.size();) {
                std::size_t end = g + 1;
                while (end < byEnds.size() && byEnds[end][0] == byEnds[g][0] && byEnds[end][1] == byEnds[g][1]) {
                    ++end;
                }
                const std::size_t groupStart = pieces.size();
                for (std::size_t n = g; n < end; ++n) {
                    const Candidate& c = candidates[byEnds[n][2]];
                    const std::size_t k = c.edge;
                    if (dropped[byEnds[n][2]] != 0) {
                        continue;
                    }
                    Edge& part = parts[byEnds[n][2]];
                    std::optional<std::size_t> along;
                    if (pieces.size() > groupStart) {
                        const Vector<2, T> middle = pointAt(edgeAt(k).edge, (c.s0 + c.s1) / 2);
                        for (std::size_t p = groupStart; p < pieces.size(); ++p) {
                            if (passing(preparedPiece(p), middle, tolerance)) {
                                along = p;
                                break;
                            }
                        }
                    }
                    const auto operand = static_cast<std::size_t>(operandOf[k]);
                    if (!along) {
                        pieces.push_back({std::move(part), c.from, c.to, {}});
                        preparedAt.push_back(unprepared);
                        pieces.back().contribution[operand] += 1;
                    } else if (c.from == c.to) {
                        // A loop of one piece runs the same way as another along it, or not.
                        const Vector<2, T> mine = jetOf(part, T{}).first;
                        const Vector<2, T> theirs = jetOf(pieces[*along].edge, T{}).first;
                        pieces[*along].contribution[operand] += mine.dot(theirs) >= T{} ? 1 : -1;
                    } else {
                        pieces[*along].contribution[operand] += pieces[*along].from != c.from ? -1 : 1;
                    }
                }
                g = end;
            }
            parts = {};

            // Half-pieces: 2p runs from `from` to `to`, 2p + 1 back.  At each vertex, those
            // leaving it in order round it from the x axis toward the y axis, by the way each
            // heads to where it has got a little way on, eight times the tolerance or all of it
            // if it is shorter: its heading where it leaves turned by half its curvature times
            // that.  Worked out from its derivatives rather than from points so close together,
            // this orders curves leaving tangent by how they bend, and curves leaving all but
            // tangent as they lie at that scale, however they turn in the first nanometre.
            const std::size_t halves = 2 * pieces.size();
            const auto originOf = [&](std::size_t h) { return h % 2 == 0 ? pieces[h / 2].from : pieces[h / 2].to; };
            const auto twin = [](std::size_t h) { return h ^ 1; };
            std::vector<T> angles(halves);
            forEachInRuns(halves, [&](std::size_t h) {
                const Edge& edge = pieces[h / 2].edge;
                const bool back = h % 2 == 1;
                const Jet jet = jetOf(edge, back ? T{1} : T{});
                Vector<2, T> d = heading(jet, back);
                const T speed = static_cast<T>(jet.first.magnitude());
                T curvature = speed > T{} ? cross(jet.first, jet.second) / (speed * speed * speed) : T{};
                if (back) {
                    d = d * T{-1};
                    curvature = -curvature;
                }
                const T length = lengthBetween(edge, T{}, T{1});
                // A piece so short is its chord, as far as the way it leaves goes: one whose
                // tangent at its end has nothing to do with where it goes, as a scrap of a fold
                // in a stroke's side may, is ordered by where it does go.
                if (length < 64 * tolerance) {
                    const Vector<2, T> chord = back ? startPoint(edge) - endPoint(edge) : endPoint(edge) - startPoint(edge);
                    if (chord != Vector<2, T>{}) {
                        angles[h] = std::atan2(chord.y(), chord.x());
                        return;
                    }
                }
                const T reach = std::min(8 * tolerance, length);
                angles[h] = std::remainder(std::atan2(d.y(), d.x()) + curvature * reach / 2, 2 * std::numbers::pi_v<T>);
            });
            // The half-pieces leaving each vertex, all in one array, each vertex's from its offset.
            std::vector<std::size_t> offsets(sums.size() + 1);
            for (std::size_t h = 0; h < halves; ++h) {
                ++offsets[originOf(h) + 1];
            }
            for (std::size_t v = 0; v < sums.size(); ++v) {
                offsets[v + 1] += offsets[v];
            }
            std::vector<std::size_t> leavingAll(halves);
            {
                std::vector<std::size_t> filled(offsets.begin(), offsets.end() - 1);
                for (std::size_t h = 0; h < halves; ++h) {
                    leavingAll[filled[originOf(h)]++] = h;
                }
            }
            const auto leaving = [&](std::size_t v) { return std::span<std::size_t>(leavingAll.data() + offsets[v], offsets[v + 1] - offsets[v]); };
            std::vector<std::size_t> placeAt(halves);
            // Two leaving all but the same way are ordered by which lies further toward the left
            // halfway along the shorter, as pieces don't cross between their ends: so they are
            // ordered as they part, however long they run within the tolerance of each other.
            // Each vertex's are sorted round from its widest gap, so that none so close straddle
            // where the angles wrap round.
            std::vector<T> lengths(pieces.size());
            forEachInRuns(pieces.size(), [&](std::size_t p) { lengths[p] = lengthBetween(pieces[p].edge, T{}, T{1}); });
            const auto along = [&](std::size_t h, T distance) {
                const T on = lengths[h / 2] > T{} ? std::min(T{1}, distance / lengths[h / 2]) : T{1};
                return pointAt(pieces[h / 2].edge, h % 2 == 0 ? on : T{1} - on);
            };
            constexpr T alike = static_cast<T>(0.05);
            const T turn = 2 * std::numbers::pi_v<T>;
            for (std::size_t v = 0; v < sums.size(); ++v) {
                const auto out = leaving(v);
                if (out.size() < 2) {
                    continue;
                }
                std::ranges::sort(out, [&](std::size_t a, std::size_t b) { return std::tie(angles[a], a) < std::tie(angles[b], b); });
                std::size_t widest = 0;
                T gap{};
                for (std::size_t i = 0; i < out.size(); ++i) {
                    const T after = i + 1 < out.size() ? angles[out[i + 1]] : angles[out[0]] + turn;
                    if (after - angles[out[i]] > gap) {
                        gap = after - angles[out[i]];
                        widest = i;
                    }
                }
                std::ranges::rotate(out, out.begin() + static_cast<std::ptrdiff_t>((widest + 1) % out.size()));
                const T base = angles[out.front()];
                const auto unwrapped = [&](std::size_t h) {
                    T u = angles[h] - base;
                    while (u < T{}) {
                        u += turn;
                    }
                    return u;
                };
                const auto before = [&](std::size_t a, std::size_t b) {
                    const T ua = unwrapped(a);
                    const T ub = unwrapped(b);
                    if (std::abs(ua - ub) > alike) {
                        return ua < ub;
                    }
                    // Which side of `b` the point of `a` halfway along the shorter lies on: to the
                    // right of `b` as it leaves, `a` comes before it round the vertex.
                    const T distance = std::min(lengths[a / 2], lengths[b / 2]) / 2;
                    const Vector<2, T> point = along(a, distance);
                    const T s = nearest(preparedPiece(b / 2), point).first;
                    Vector<2, T> way = derivativeAt(pieces[b / 2].edge, s);
                    if (b % 2 == 1) {
                        way = way * T{-1};
                    }
                    const T side = cross(way, point - pointAt(pieces[b / 2].edge, s));
                    return side != T{} ? side < T{} : a < b;
                };
                for (std::size_t i = 1; i < out.size(); ++i) {
                    for (std::size_t j = i; j > 0 && before(out[j], out[j - 1]); --j) {
                        std::swap(out[j], out[j - 1]);
                    }
                }
                for (std::size_t i = 0; i < out.size(); ++i) {
                    placeAt[out[i]] = i;
                }
            }
            // The half-piece after `h` round the face on its left: at where it ends, the next
            // leaving clockwise from the way back.
            std::vector<std::size_t> nextOf(halves);
            forEachInRuns(halves, [&](std::size_t h) {
                const auto out = leaving(originOf(twin(h)));
                const std::size_t at = placeAt[twin(h)];
                nextOf[h] = out[(at + out.size() - 1) % out.size()];
            });

            // The faces, each half-piece's being the one on its left, with their areas.
            constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
            std::vector<std::size_t> faceOf(halves, none);
            // Each piece's swept area, which both its halves take.
            std::vector<T> sweptAreas(pieces.size());
            forEachInRuns(pieces.size(), [&](std::size_t i) { sweptAreas[i] = std::visit([](const auto& e) { return twiceSweptArea(e); }, pieces[i].edge); });
            std::vector<T> areas;
            std::vector<std::size_t> firstHalf;
            for (std::size_t h = 0; h < halves; ++h) {
                if (faceOf[h] != none) {
                    continue;
                }
                const std::size_t face = areas.size();
                T twice{};
                std::size_t at = h;
                for (std::size_t steps = 0; faceOf[at] == none && steps <= halves; ++steps) {
                    faceOf[at] = face;
                    const T swept = sweptAreas[at / 2];
                    twice += at % 2 == 0 ? swept : -swept;
                    at = nextOf[at];
                }
                areas.push_back(twice / 2);
                firstHalf.push_back(h);
            }

            // The connected groups, each with its outside: its face of least area.
            Sets groups;
            for (std::size_t v = 0; v < sums.size(); ++v) {
                (void)groups.add();
            }
            for (const Piece& p : pieces) {
                groups.join(p.from, p.to);
            }
            std::vector<std::size_t> outside(sums.size(), none);
            for (std::size_t f = 0; f < areas.size(); ++f) {
                const std::size_t g = groups.root(originOf(firstHalf[f]));
                if (outside[g] == none || areas[f] < areas[outside[g]]) {
                    outside[g] = f;
                }
            }
            // How each operand winds round each group's outside: as round a point just left of
            // the group's leftmost point, where none of its own pieces reach.
            std::vector<std::optional<Vector<2, T>>> leftmost(sums.size());
            for (const Piece& p : pieces) {
                const Vector<2, T> point = leftmostOf(p.edge);
                auto& at = leftmost[groups.root(p.from)];
                if (!at || point.x() < at->x()) {
                    at = point;
                }
            }
            std::vector<std::array<int, 2>> windingsOf(areas.size());
            std::vector<bool> known(areas.size());
            {
                std::vector<std::size_t> faces;
                std::vector<Vector<2, T>> probes;
                for (std::size_t g = 0; g < outside.size(); ++g) {
                    if (outside[g] != none) {
                        faces.push_back(outside[g]);
                        probes.push_back(*leftmost[g] - Vector<2, T>{2 * tolerance, T{}});
                    }
                }
                // Each operand's winding, from the edges already indexed, each counted for its own.
                for (std::size_t o = 0; o < operands.size(); ++o) {
                    // Many points are counted quicker with a tree, even round a shape looked through
                    // edge by edge for crossings.
                    Indexed& shape = indexes[o];
                    if (!shape.tree && probes.size() > 32 && shape.edges.size() > 8) {
                        std::vector<Box<2, T>> boxes;
                        boxes.reserve(shape.edges.size());
                        for (const Prepared& edge : shape.edges) {
                            boxes.push_back(grown(countedBox(edge), tolerance));
                        }
                        shape.tree.emplace(boxes);
                    }
                    const std::vector<int> counted = windings(shape, probes);
                    for (std::size_t i = 0; i < faces.size(); ++i) {
                        windingsOf[faces[i]][o] = counted[i];
                    }
                }
                // Out from each outside, across each piece by how its edges wind.
                std::vector<std::size_t> queue(faces.begin(), faces.end());
                for (const std::size_t f : faces) {
                    known[f] = true;
                }
                for (std::size_t q = 0; q < queue.size(); ++q) {
                    const std::size_t f = queue[q];
                    std::size_t h = firstHalf[f];
                    for (std::size_t steps = 0; steps < halves; ++steps, h = nextOf[h]) {
                        if (steps > 0 && h == firstHalf[f]) {
                            break;
                        }
                        const std::size_t g = faceOf[twin(h)];
                        if (known[g]) {
                            continue;
                        }
                        const auto& c = pieces[h / 2].contribution;
                        const int sign = h % 2 == 0 ? 1 : -1;
                        // Left of `h` is `f`, right of it `g`: f = g + its contribution.
                        windingsOf[g] = {windingsOf[f][0] - sign * c[0], windingsOf[f][1] - sign * c[1]};
                        known[g] = true;
                        queue.push_back(g);
                    }
                }
            }

            // The half-pieces kept: those with the result inside on their left and out on their right.
            std::vector<bool> kept(halves);
            for (std::size_t p = 0; p < pieces.size(); ++p) {
                const bool left = rule.inside(windingsOf[faceOf[2 * p]]);
                const bool right = rule.inside(windingsOf[faceOf[2 * p + 1]]);
                if (left != right) {
                    kept[left ? 2 * p : 2 * p + 1] = true;
                }
            }

            // The loops: from each kept half-piece on, at where each ends, the first kept leaving
            // clockwise from the way back.
            const T fine = std::max(extent, T{1}) * std::sqrt(std::numeric_limits<T>::epsilon()) / 16;
            BRep out;
            std::vector<bool> walked(halves);
            for (std::size_t h0 = 0; h0 < halves; ++h0) {
                if (!kept[h0] || walked[h0]) {
                    continue;
                }
                Loop loop;
                std::size_t h = h0;
                bool closed = false;
                for (std::size_t steps = 0; steps <= halves; ++steps) {
                    walked[h] = true;
                    Edge edge = h % 2 == 0 ? pieces[h / 2].edge : reversed(pieces[h / 2].edge);
                    const Vector<2, T>& from = positions[originOf(h)];
                    const Vector<2, T>& to = positions[originOf(twin(h))];
                    if (auto* line = std::get_if<Line<2, T>>(&edge)) {
                        line->start = from;
                        line->end = to;
                    } else if (auto* curve = std::get_if<Bezier<2, T>>(&edge)) {
                        curve->start = from;
                        curve->end = to;
                    }
                    loop.edges.push_back(std::move(edge));
                    const auto around = leaving(originOf(twin(h)));
                    const std::size_t at = placeAt[twin(h)];
                    std::size_t onward = none;
                    for (std::size_t i = 1; i <= around.size(); ++i) {
                        const std::size_t candidate = around[(at + around.size() - i) % around.size()];
                        if (kept[candidate]) {
                            onward = candidate;
                            break;
                        }
                    }
                    if (onward == h0) {
                        closed = true;
                        break;
                    }
                    if (onward == none || walked[onward]) {
                        break;
                    }
                    h = onward;
                }
                finishLoop(loop, closed, tolerance, fine);
                out.loops.push_back(std::move(loop));
            }
            return out;
        }

        /// `a` and the edge `b` following it as one edge, if they're pieces
        /// of the same line, circle or offset running on the same way.
        [[nodiscard]] static std::optional<Edge> joined(const Edge& a, const Edge& b, T tolerance) {
            if (const auto* first = std::get_if<Line<2, T>>(&a)) {
                const auto* second = std::get_if<Line<2, T>>(&b);
                if (second == nullptr || first->direction().dot(second->direction()) <= T{}) {
                    return std::nullopt;
                }
                // Where they meet strays from the line joining their far
                // ends no further than the points that count as the same.
                const Line<2, T> line{first->start, second->end};
                const T length = static_cast<T>(line.direction().magnitude());
                if (!(length > T{}) || std::abs(cross(line.direction(), first->end - line.start)) > tolerance * length) {
                    return std::nullopt;
                }
                return line;
            }
            if (const auto* first = std::get_if<Arc<T>>(&a)) {
                const auto* second = std::get_if<Arc<T>>(&b);
                if (second == nullptr || (first->center - second->center).magnitude() > tolerance || std::abs(first->radius - second->radius) > tolerance ||
                    first->sweep.radians() * second->sweep.radians() <= T{} ||
                    std::abs(first->sweep.radians() + second->sweep.radians()) > 2 * std::numbers::pi_v<T>) {
                    return std::nullopt;
                }
                Arc<T> out = *first;
                out.sweep = first->sweep + second->sweep;
                return out;
            }
            if (const auto* first = std::get_if<OffsetCurve<T>>(&a)) {
                // Pieces of one offset, the second going on from where the first stops.
                const auto* second = std::get_if<OffsetCurve<T>>(&b);
                if (second == nullptr || first->base != second->base || first->distance != second->distance ||
                    (first->to - first->from) * (second->to - second->from) <= T{} ||
                    std::abs(first->to - second->from) > 64 * std::numeric_limits<T>::epsilon() ||
                    (first->endPoint() - second->startPoint()).magnitude() > tolerance) {
                    return std::nullopt;
                }
                OffsetCurve<T> out = *first;
                out.to = second->to;
                return out;
            }
            return std::nullopt;
        }

        /// Join each run of pieces of the same line, circle or offset in
        /// `loop` into one edge, the last edge running on into the first when the loop
        /// is `closed`.
        static void rejoin(Loop& loop, bool closed, T tolerance) {
            std::vector<Edge> out;
            out.reserve(loop.edges.size());
            for (auto& edge : loop.edges) {
                if (!out.empty()) {
                    if (auto both = joined(out.back(), edge, tolerance)) {
                        out.back() = std::move(*both);
                        continue;
                    }
                }
                out.push_back(std::move(edge));
            }
            if (closed && out.size() > 1) {
                if (auto both = joined(out.back(), out.front(), tolerance)) {
                    out.front() = std::move(*both);
                    out.pop_back();
                }
            }
            loop.edges = std::move(out);
        }

        [[nodiscard]] static T cross(const Vector<2, T>& a, const Vector<2, T>& b) noexcept { return a.x() * b.y() - b.x() * a.y(); }

        // Twice the area swept from the origin along each edge: the integral
        // of x dy - y dx, which summed round a closed loop is twice the area
        // it encloses.

        [[nodiscard]] static T twiceSweptArea(const Line<2, T>& line) noexcept { return cross(line.start, line.end); }

        [[nodiscard]] static T twiceSweptArea(const Arc<T>& arc) noexcept { return twiceSweptArea(arc.ellipseArc()); }

        /// With the point at q(θ) about the centre c, p × p' = c × q' + q × q',
        /// and q × q' is the constant product of the radii.
        [[nodiscard]] static T twiceSweptArea(const EllipseArc<T>& arc) noexcept {
            return cross(arc.center, arc.endPoint() - arc.startPoint()) + arc.radii.x() * arc.radii.y() * arc.sweep.radians();
        }

        /// p × p' is a polynomial of degree five in t, which three-point
        /// Gauss–Legendre quadrature integrates exactly.
        [[nodiscard]] static T twiceSweptArea(const OffsetCurve<T>& curve) noexcept { return curve.twiceSweptArea(); }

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

    /// A BRep of floats, in 2 dimensions.
    using BRep2f = BRep<float>;
    /// A BRep of doubles, in 2 dimensions.
    using BRep2d = BRep<double>;

}  // namespace qicad::geo
