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

namespace kicad::geo {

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
        /// other, so curves stay curves, and pieces of the same line or
        /// circle meeting end to end joined into one.  Each shape's inside is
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

        /// The region within `amount` of this shape when `amount` is
        /// positive: the shape grown outward by that much, its convex
        /// corners rounded to that radius and its holes shrunk.  A negative
        /// `amount` shrinks the shape instead, leaving the points further
        /// than `-amount` inside its boundary, so its concave corners are
        /// rounded, its holes grow and parts narrower than twice that vanish.
        /// An amount of zero leaves the shape as it is.  This is the shape
        /// united with, or with taken away, the stroke of its boundary twice
        /// `amount` thick (see stroked()), so lines and circular arcs stay
        /// exact and elliptical arcs and Béziers are followed by Béziers close
        /// to the true offset.  The shape should be closed() and not cross
        /// itself, with its outer loops turning one way and its holes the
        /// other; should its outer loops turn from the y axis toward the x
        /// axis, every loop is reversed first, so the result's outer loops
        /// always turn from the x axis toward the y axis.  Points closer than
        /// `tolerance` count as the same, as united() takes it.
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
            return shape.subtracted(shape.stroked(-2 * amount, tolerance), tolerance);
        }

        /// This shape with its loops' crossings resolved: the region where
        /// the loops wind round a point a nonzero number of times, bounded by
        /// loops that don't cross themselves or each other, so that it can
        /// be given to united().  Every edge of the result is a piece of an
        /// edge of this shape, so curves stay curves, and pieces of the same
        /// line or circle meeting end to end are joined into one.  Outer loops
        /// turn from the x axis toward the y axis and holes the other way,
        /// whichever way this shape's loops turn.  Points closer than
        /// `tolerance` count as the same, as united() takes it.
        [[nodiscard]] BRep simplified(T tolerance = T{}) const {
            if (tolerance <= T{}) {
                tolerance = defaultTolerance();
            }
            const std::vector<Prepared> edges = prepare(*this);
            const Splits splits = splitParameters(edges, edges, true, tolerance).first;
            // Each piece is kept where the winding is zero on one side of it
            // and not on the other, turned so the inside is on its left.
            // Pieces running along each other are kept once, as the first.
            const T reach = tolerance * 8;
            std::vector<Edge> kept;
            std::vector<Prepared> keptSoFar;
            for (std::size_t k = 0; k < edges.size(); ++k) {
                const Edge& edge = edges[k].edge;
                const auto& at = splits[k];
                for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                    const T mid = (at[i] + at[i + 1]) / 2;
                    const Vector<2, T> point = pointAt(edge, mid);
                    const Vector<2, T> side = leftOf(derivativeAt(edge, mid)) * reach;
                    const bool left = winding(edges, point + side) != 0;
                    const bool right = winding(edges, point - side) != 0;
                    if (left == right || boundaryDirection(keptSoFar, point, tolerance)) {
                        continue;
                    }
                    const Edge part = piece(edge, at[i], at[i + 1]);
                    kept.push_back(left ? part : reversed(part));
                    keptSoFar.push_back(prepare(kept.back()));
                }
            }
            return stitch(std::move(kept), tolerance);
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
            std::vector<BRep> parts;
            for (const auto& loop : loops) {
                for (const auto& edge : loop.edges) {
                    if (BRep part = stroke(edge, thickness); !part.loops.empty()) {
                        parts.push_back(std::move(part));
                    }
                }
            }
            if (parts.empty()) {
                return {};
            }
            // Joined in pairs, then pairs of those, and so on: each union
            // joins two shapes of about the same size, neighbours first, so
            // every edge takes part in only as many unions as there are
            // rounds.
            while (parts.size() > 1) {
                std::vector<BRep> joined;
                joined.reserve((parts.size() + 1) / 2);
                for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
                    joined.push_back(parts[i].united(parts[i + 1], tolerance));
                }
                if (parts.size() % 2 == 1) {
                    joined.push_back(std::move(parts.back()));
                }
                parts = std::move(joined);
            }
            return std::move(parts.front());
        }

        friend bool operator==(const BRep&, const BRep&) = default;

    private:
        // A tolerance in proportion to the shape's size.
        [[nodiscard]] T defaultTolerance() const noexcept {
            const Box<2, T> box = boundingBox();
            T extent{};
            for (std::size_t i = 0; i < 2; ++i) {
                extent = std::max({extent, std::abs(box.start[i]), std::abs(box.end[i])});
            }
            return std::max(extent, T{1}) * std::sqrt(std::numeric_limits<T>::epsilon()) / 16;
        }

        enum class Operation {
            unite,
            intersect,
            subtract
        };

        // Each shape split where it meets the other, keeping the pieces of
        // its boundary that bound the result.
        [[nodiscard]] BRep combined(const BRep& other, Operation operation, T tolerance) const {
            if (tolerance <= T{}) {
                tolerance = std::max(defaultTolerance(), other.defaultTolerance());
            }

            // Where each edge must be split: where it crosses an edge of the
            // other shape, and where an end of the other's edges touches it.
            // A shape combined with itself is split as simplified() splits
            // it, each edge apart from itself.
            const bool same = this == &other;
            const std::vector<Prepared> edgesA = prepare(*this);
            const std::vector<Prepared> preparedB = same ? std::vector<Prepared>{} : prepare(other);
            const std::vector<Prepared>& edgesB = same ? edgesA : preparedB;
            auto [splitsA, splitsB] = splitParameters(edgesA, edgesB, same, tolerance);
            if (same) {
                splitsB = splitsA;
            }

            // Taking `other` away is intersecting with its outside, bounded
            // by its loops run backward.
            const bool subtract = operation == Operation::subtract;
            std::vector<Edge> kept;
            const auto keep = [&](const std::vector<Prepared>& edges, const Splits& splits, const std::vector<Prepared>& against, bool first) {
                const bool keepInside = operation == Operation::intersect || (subtract && !first);
                // Which way the stand-in for `against` runs along it.
                const T sign = subtract && first ? T{-1} : T{1};
                for (std::size_t k = 0; k < edges.size(); ++k) {
                    const Edge& edge = edges[k].edge;
                    const auto& at = splits[k];
                    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                        const T mid = (at[i] + at[i + 1]) / 2;
                        const Vector<2, T> point = pointAt(edge, mid);
                        // A piece running along the other's boundary is kept
                        // once, from the first shape, when both run the same
                        // way, and dropped when they run apart since the
                        // shapes then lie either side of it.
                        if (const auto direction = boundaryDirection(against, point, tolerance)) {
                            if (!first || derivativeAt(edge, mid).dot(*direction) * sign <= T{}) {
                                continue;
                            }
                        } else if ((winding(against, point) != 0) != keepInside) {
                            continue;
                        }
                        const Edge part = piece(edge, at[i], at[i + 1]);
                        kept.push_back(subtract && !first ? reversed(part) : part);
                    }
                }
            };
            keep(edgesA, splitsA, edgesB, true);
            keep(edgesB, splitsB, edgesA, false);
            return stitch(std::move(kept), tolerance);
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

        // For each edge of a shape in turn, loop by loop, the sorted
        // parameters it's split at, from 0 to 1.
        using Splits = std::vector<std::vector<T>>;

        // An edge with what splitting it and sorting its pieces look up
        // again and again: its ends and box, the polyline samples() divides
        // it into, with each segment's box grown to take in the slack
        // crossings() allows and a box round all of those, the parameters
        // between which it runs only one way in y, and the most x moves for
        // a unit of parameter along it.
        struct Prepared {
            Edge edge;
            Vector<2, T> first;
            Vector<2, T> last;
            Box<2, T> box;
            std::vector<T> at;
            std::vector<Vector<2, T>> points;
            std::vector<Box<2, T>> segments;
            Box<2, T> reach;
            std::vector<T> turns;
            T xSpeed;
        };

        [[nodiscard]] static Prepared prepare(const Edge& edge) {
            Prepared out{edge, startPoint(edge), endPoint(edge), edgeBox(edge), samples(edge), {}, {}, {}, yTurns(edge), xSpeed(edge)};
            out.points.reserve(out.at.size());
            for (const T s : out.at) {
                out.points.push_back(pointAt(edge, s));
            }
            // Polylines crossing within 1/64 of a segment's length past its
            // ends count; twice that keeps rounding from losing any.
            out.segments.reserve(out.points.size() - 1);
            out.reach = {out.points.front(), out.points.front()};
            for (std::size_t i = 0; i + 1 < out.points.size(); ++i) {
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

        // Every edge of `shape` prepared, loop by loop.
        [[nodiscard]] static std::vector<Prepared> prepare(const BRep& shape) {
            std::vector<Prepared> out;
            std::size_t count = 0;
            for (const auto& loop : shape.loops) {
                count += loop.edges.size();
            }
            out.reserve(count);
            for (const auto& loop : shape.loops) {
                for (const auto& edge : loop.edges) {
                    out.push_back(prepare(edge));
                }
            }
            return out;
        }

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

        // The most x moves for a unit of parameter along `edge`.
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
                    } else {
                        return std::abs(e.sweep.radians()) * std::max(std::abs(e.radii.x()), std::abs(e.radii.y()));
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

        // The parameter on the edge `prepared` nearest `point`, and its
        // distance.
        [[nodiscard]] static std::pair<T, T> nearest(const Prepared& prepared, const Vector<2, T>& point) {
            const Edge& edge = prepared.edge;
            const auto& at = prepared.at;
            T best{};
            T bestDistance = std::numeric_limits<T>::max();
            for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                const Vector<2, T> a = prepared.points[i];
                const Vector<2, T> d = prepared.points[i + 1] - a;
                const T length = d.dot(d);
                const T t = length > T{} ? std::clamp((point - a).dot(d) / length, T{}, T{1}) : T{};
                const T distance = static_cast<T>((a + d * t - point).magnitude());
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = at[i] + (at[i + 1] - at[i]) * t;
                }
            }
            // Newton's method, until it settles.
            for (int i = 0; i < 16; ++i) {
                const Vector<2, T> d = derivativeAt(edge, best);
                const T length = d.dot(d);
                if (length == T{}) {
                    break;
                }
                const T next = std::clamp(best - (pointAt(edge, best) - point).dot(d) / length, T{}, T{1});
                if (next == best) {
                    break;
                }
                best = next;
            }
            return {best, static_cast<T>((pointAt(edge, best) - point).magnitude())};
        }

        // Where the edges `a` and `b` cross, as pairs of parameters.
        [[nodiscard]] static std::vector<std::pair<T, T>> crossings(const Prepared& a, const Prepared& b, T tolerance) {
            std::vector<std::pair<T, T>> out;
            const auto& atA = a.at;
            const auto& atB = b.at;
            for (std::size_t i = 0; i + 1 < atA.size(); ++i) {
                // Segments whose grown boxes miss can't cross.
                if (!overlap(a.segments[i], b.reach, T{})) {
                    continue;
                }
                const Vector<2, T> p = a.points[i];
                const Vector<2, T> r = a.points[i + 1] - p;
                for (std::size_t j = 0; j + 1 < atB.size(); ++j) {
                    if (!overlap(a.segments[i], b.segments[j], T{})) {
                        continue;
                    }
                    const Vector<2, T> q = b.points[j];
                    const Vector<2, T> d = b.points[j + 1] - q;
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
                    T s = std::clamp(atA[i] + (atA[i + 1] - atA[i]) * u, T{}, T{1});
                    T t = std::clamp(atB[j] + (atB[j + 1] - atB[j]) * v, T{}, T{1});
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

        // Where each edge of `a`, and each of `b`, is split: where it
        // crosses an edge of the other, and where an end of the other's
        // edges touches it.  Each pair of edges is looked at once, for both.
        // When `a` and `b` are the same edges, as `same` says, no edge is
        // split against itself, since its crossings with itself are
        // everywhere, and only the splits of `a` are given.
        [[nodiscard]] static std::pair<Splits, Splits> splitParameters(const std::vector<Prepared>& a, const std::vector<Prepared>& b, bool same, T tolerance) {
            Splits splitsA(a.size(), std::vector<T>{T{}, T{1}});
            Splits splitsB(same ? 0 : b.size(), std::vector<T>{T{}, T{1}});
            Splits& splitsOther = same ? splitsA : splitsB;
            // Where the ends of `other` touch `edge`.
            const auto touches = [&](const Prepared& edge, const Prepared& other, std::vector<T>& at) {
                for (const auto& end : {other.first, other.last}) {
                    if (!overlap(Box<2, T>{end, end}, edge.box, tolerance)) {
                        continue;
                    }
                    if (const auto [s, distance] = nearest(edge, end); distance <= tolerance) {
                        at.push_back(s);
                    }
                }
            };
            for (std::size_t i = 0; i < a.size(); ++i) {
                for (std::size_t j = same ? i + 1 : 0; j < b.size(); ++j) {
                    if (!overlap(a[i].box, b[j].box, tolerance)) {
                        continue;
                    }
                    for (const auto& [s, t] : crossings(a[i], b[j], tolerance)) {
                        splitsA[i].push_back(s);
                        splitsOther[j].push_back(t);
                    }
                    touches(a[i], b[j], splitsA[i]);
                    touches(b[j], a[i], splitsOther[j]);
                }
            }
            // Drop splits too close to the one before, keeping the ends.
            const auto tidy = [&](Splits& splits, const std::vector<Prepared>& edges) {
                for (std::size_t k = 0; k < splits.size(); ++k) {
                    const Edge& edge = edges[k].edge;
                    std::vector<T>& at = splits[k];
                    std::ranges::sort(at);
                    std::vector<T> kept{T{}};
                    for (std::size_t i = 1; i < at.size(); ++i) {
                        const bool last = i + 1 == at.size();
                        if ((pointAt(edge, at[i]) - pointAt(edge, kept.back())).magnitude() <= tolerance) {
                            if (last) {
                                kept.back() = T{1};
                            }
                            continue;
                        }
                        if (!last && (pointAt(edge, at[i]) - edges[k].last).magnitude() <= tolerance) {
                            continue;
                        }
                        kept.push_back(at[i]);
                    }
                    if (kept.size() == 1) {
                        kept.push_back(T{1});
                    }
                    kept.front() = T{};
                    at = std::move(kept);
                }
            };
            tidy(splitsA, a);
            tidy(splitsB, b);
            return {std::move(splitsA), std::move(splitsB)};
        }

        // The direction of the edge of `shape` passing within `tolerance` of
        // `point`, if one does.
        [[nodiscard]] static std::optional<Vector<2, T>> boundaryDirection(const std::vector<Prepared>& shape, const Vector<2, T>& point, T tolerance) {
            const Box<2, T> box{point, point};
            for (const Prepared& edge : shape) {
                if (!overlap(box, edge.box, tolerance)) {
                    continue;
                }
                if (const auto [s, distance] = nearest(edge, point); distance <= tolerance) {
                    return derivativeAt(edge.edge, s);
                }
            }
            return std::nullopt;
        }

        // How many times the loops of `shape` wind round `point`, counted
        // where they cross the ray from it toward +x.
        [[nodiscard]] static int winding(const std::vector<Prepared>& shape, const Vector<2, T>& point) {
            int out = 0;
            for (const Prepared& prepared : shape) {
                const Box<2, T>& box = prepared.box;
                if (box.end.x() < point.x() || box.start.y() > point.y() || box.end.y() < point.y()) {
                    continue;
                }
                // Split the edge where it turns in y, then count each piece
                // by its ends, as a polygon's edges are counted.
                // The edge's own ends are used where pieces end there, so
                // that edges meeting at a point the ray passes through see it
                // at the same height and count it once between them.
                const Edge& edge = prepared.edge;
                const auto& at = prepared.turns;
                const auto heightAt = [&](T s) {
                    return (s == T{} ? prepared.first : s == T{1} ? prepared.last : pointAt(edge, s)).y() - point.y();
                };
                for (std::size_t i = 0; i + 1 < at.size(); ++i) {
                    T lo = at[i];
                    T hi = at[i + 1];
                    const T y0 = heightAt(lo);
                    const T y1 = heightAt(hi);
                    if ((y0 <= T{}) == (y1 <= T{})) {
                        continue;
                    }
                    // Close in on where the piece crosses the ray's line
                    // until x, moving no more than xSpeed for a unit of
                    // parameter, can't reach the point's from where it's
                    // got to.  An edge wholly to the right crosses the ray.
                    bool right = box.start.x() > point.x();
                    bool decided = right;
                    for (int k = 0; !decided && k < 64; ++k) {
                        const T mid = (lo + hi) / 2;
                        const Vector<2, T> here = pointAt(edge, mid);
                        if (std::abs(here.x() - point.x()) > prepared.xSpeed * (hi - lo) / 2) {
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
            std::vector<Vector<2, T>> starts;
            starts.reserve(edges.size());
            for (const auto& edge : edges) {
                starts.push_back(startPoint(edge));
            }
            // The edges in order of where they start in x, so those starting
            // within `tolerance` of a point are found without looking at the
            // rest.
            std::vector<std::size_t> byX(edges.size());
            for (std::size_t i = 0; i < byX.size(); ++i) {
                byX[i] = i;
            }
            std::ranges::sort(byX, [&](std::size_t a, std::size_t b) { return starts[a].x() < starts[b].x(); });
            for (std::size_t first = 0; first < edges.size(); ++first) {
                if (used[first]) {
                    continue;
                }
                used[first] = true;
                Loop loop{{edges[first]}};
                const Vector<2, T> origin = starts[first];
                while ((endPoint(loop.edges.back()) - origin).magnitude() > tolerance) {
                    const Vector<2, T> end = endPoint(loop.edges.back());
                    // The nearest unused start, the first of those equally
                    // near.
                    std::size_t next = edges.size();
                    T best = std::numeric_limits<T>::max();
                    const auto from = std::ranges::lower_bound(byX, end.x() - tolerance, {}, [&](std::size_t i) { return starts[i].x(); });
                    for (auto at = from; at != byX.end() && starts[*at].x() <= end.x() + tolerance; ++at) {
                        const std::size_t i = *at;
                        if (used[i]) {
                            continue;
                        }
                        const T gap = static_cast<T>((starts[i] - end).magnitude());
                        if (gap < best || (gap == best && i < next)) {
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
                const bool closed = (endPoint(loop.edges.back()) - origin).magnitude() <= tolerance;
                rejoin(loop, closed, tolerance);
                // Close the small gaps left where pieces meet, so that lines
                // and curves start exactly where the edge before them ends.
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

        // `a` and the edge `b` following it as one edge, if they're pieces
        // of the same line or circle running on the same way.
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
            return std::nullopt;
        }

        // Join each run of pieces of the same line or circle in `loop` into
        // one edge, the last edge running on into the first when the loop
        // is `closed`.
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

}  // namespace kicad::geo
