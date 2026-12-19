/// @file
/// Writing ISO 10303-21 files of the AP242 schema.  The entities and their
/// attributes follow ISO 10303-42 (geometry and topology), -41 and -44
/// (products and their structure), -43 (representations), -45 (materials)
/// and -46 (presentation), as AP242's long-form schema gathers them.
#include "Detail/Step.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/StepCuts.hpp"
#include "Detail/StepFusion.hpp"

namespace qicad::detail::step {

    namespace {

        using geo::BRep2d;
        using Edge = BRep2d::Edge;
        using Id = std::size_t;

        std::string ref(Id id) { return std::format("#{}", id); }

        std::string refs(const std::vector<Id>& ids) {
            std::string out = "(";
            for (std::size_t i = 0; i < ids.size(); ++i) {
                out += (i == 0 ? "" : ",") + ref(ids[i]);
            }
            return out + ")";
        }

        std::string boolean(bool value) { return value ? ".T." : ".F."; }

        /// An edge's length, near enough to tell an empty one.
        double extent(const Edge& edge) {
            const auto start = BRep2d::startPoint(edge);
            return std::max((BRep2d::endPoint(edge) - start).magnitude(), (BRep2d::pointAlong(edge, 0.5) - start).magnitude());
        }

        /// The file's uncertainty: points this close are the same.  A
        /// nanometre, the board file's resolution, over which the ends of a
        /// region's neighbouring edges may part a little.
        constexpr double uncertainty = 1e-6;

        /// Whether `edge` can be made to start and end at its loop's vertices
        /// exactly: a line or a Bézier, whose ends can move, but not an arc,
        /// whose circle or ellipse is kept as it is.
        bool movable(const Edge& edge) { return std::holds_alternative<geo::Line2d>(edge) || std::holds_alternative<geo::Bezier2d>(edge); }

        /// Where the curves of `before` and `after`, the edge after it in a
        /// loop, cross near the one's end and the other's start: Newton's
        /// method from there, each curve's parameter free to run a little
        /// past its edge.  The booleans find such a crossing only to their
        /// tolerance, which an offset curve, kept exact, cannot be bent to
        /// meet.  None when it does not settle there.
        std::optional<Point2d> crossing(const Edge& before, const Edge& after) {
            double s = 1.0;
            double t = 0.0;
            for (int i = 0; i < 32; ++i) {
                const Point2d p = BRep2d::pointAlong(before, s);
                const Vector2d r = p - BRep2d::pointAlong(after, t);
                if (r.magnitude() <= 1e-13 * std::max(1.0, p.magnitude())) {
                    const double moved = std::max((p - BRep2d::endPoint(before)).magnitude(), (p - BRep2d::startPoint(after)).magnitude());
                    return moved <= 4.0 * uncertainty ? std::optional(p) : std::nullopt;
                }
                // Each curve's derivative, by central differences: Newton
                // needs only its direction near enough.
                const auto slope = [](const Edge& edge, double at) {
                    constexpr double h = 1e-6;
                    return (BRep2d::pointAlong(edge, at + h) - BRep2d::pointAlong(edge, at - h)) * (0.5 / h);
                };
                const Vector2d a = slope(before, s);
                const Vector2d b = slope(after, t);
                // a ds - b dt = -r.
                const double det = b.x() * a.y() - a.x() * b.y();
                if (!(std::abs(det) > 1e-12 * a.magnitude() * b.magnitude())) {
                    return std::nullopt;
                }
                s += (r.x() * b.y() - b.x() * r.y()) / det;
                t -= (a.x() * r.y() - r.x() * a.y()) / det;
                if (!(std::abs(s - 1.0) < 1e-2 && std::abs(t) < 1e-2)) {
                    return std::nullopt;
                }
            }
            return std::nullopt;
        }

        /// The vertex where `before` and `after`, the edge after it in a
        /// loop, meet: the end of an arc or offset that meets a line or a
        /// Bézier, so that both run through it exactly; where two such meet
        /// and one is an offset, where their curves cross; or else halfway
        /// from where the one ends to where the other starts.
        Point2d meeting(const Edge& before, const Edge& after) {
            const Point2d end = BRep2d::endPoint(before);
            const Point2d start = BRep2d::startPoint(after);
            if (movable(before) != movable(after)) {
                return movable(before) ? start : end;
            }
            if (!movable(before) && end != start &&
                (std::holds_alternative<geo::OffsetCurve2d>(before) || std::holds_alternative<geo::OffsetCurve2d>(after))) {
                if (const auto at = crossing(before, after)) {
                    return *at;
                }
            }
            return end + (start - end) * 0.5;
        }

        /// The parameter of `curve` near `s` at which it passes through
        /// `point`, by Newton's method, or `s` when it passes no closer.
        double through(const geo::OffsetCurve2d& curve, double s, const Point2d& point) {
            double at = s;
            for (int i = 0; i < 32; ++i) {
                const Vector2d r = curve.pointAt(at) - point;
                const Vector2d d = curve.derivativeAt(at);
                const double step = (r.x() * d.x() + r.y() * d.y()) / (d.x() * d.x() + d.y() * d.y());
                at -= step;
                if (!(std::abs(at - s) < 1e-2)) {
                    return s;
                }
                if (std::abs(step) <= 1e-15) {
                    break;
                }
            }
            return (curve.pointAt(at) - point).magnitude() < (curve.pointAt(s) - point).magnitude() ? at : s;
        }

        /// `edge` from vertex `from` to vertex `to`: a line between them, a
        /// Bézier with its ends moved to them and each control point moved
        /// with its end, an offset trimmed (or run on a little) to where it
        /// passes through them, and an arc as it is.
        Edge moved(const Edge& edge, const Point2d& from, const Point2d& to) {
            if (std::holds_alternative<geo::Line2d>(edge)) {
                return geo::Line2d{from, to};
            }
            if (const auto* curve = std::get_if<geo::Bezier2d>(&edge)) {
                return geo::Bezier2d{from, curve->control1 + (from - curve->start), curve->control2 + (to - curve->end), to};
            }
            if (const auto* offset = std::get_if<geo::OffsetCurve2d>(&edge)) {
                const double first = through(*offset, 0.0, from);
                const double last = through(*offset, 1.0, to);
                geo::OffsetCurve2d out = *offset;
                out.from = offset->from + (offset->to - offset->from) * first;
                out.to = offset->from + (offset->to - offset->from) * last;
                return out;
            }
            return edge;
        }

        /// A loop ready to extrude: `edges[k]` from vertex `corners[k]` to the
        /// next.
        struct Prepared {
            std::vector<Edge> edges;
            std::vector<Point2d> corners;
        };

        /// `loop` ready to extrude, no edge's vertices closer than the file's
        /// uncertainty, which its readers take as one point.  An edge that
        /// short, a sliver the plane booleans leave where strokes cross or
        /// touch, is dropped, the shortest first, and its neighbours meet in
        /// its place; an edge whose vertices are as close but which reaches
        /// twice as far from its start (a whole circle, say) is split in two
        /// at its middle, so that every face has distinct vertices and needs
        /// no seam.  Empty when the loop is no more than a speck.
        Prepared prepared(const BRep2d::Loop& loop) {
            std::vector<Edge> edges = loop.edges;
            const std::size_t given = edges.size();
            if (given == 0) {
                return {};
            }
            // The loop as a ring: each edge's neighbours, and the vertex it
            // starts at.
            std::vector<std::size_t> next(given);
            std::vector<std::size_t> previous(given);
            for (std::size_t k = 0; k < given; ++k) {
                next[k] = (k + 1) % given;
                previous[k] = (k + given - 1) % given;
            }
            std::vector<Point2d> corners(given);
            for (std::size_t k = 0; k < given; ++k) {
                corners[k] = meeting(edges[previous[k]], edges[k]);
            }
            // Halves of a split edge, never split again.
            std::vector<bool> halved(given, false);
            std::size_t first = 0;
            std::size_t count = given;

            // The edges whose vertices are too close, by how close.
            std::set<std::pair<double, std::size_t>> close;
            std::vector<double> listed(given, -1.0);
            const auto review = [&](std::size_t k) {
                if (listed[k] >= 0.0) {
                    close.erase({listed[k], k});
                    listed[k] = -1.0;
                }
                if (const double gap = (corners[next[k]] - corners[k]).magnitude(); gap < uncertainty) {
                    close.emplace(gap, k);
                    listed[k] = gap;
                }
            };
            for (std::size_t k = 0; k < given; ++k) {
                review(k);
            }
            while (!close.empty()) {
                const std::size_t k = close.begin()->second;
                close.erase(close.begin());
                listed[k] = -1.0;
                if (!halved[k] && extent(edges[k]) >= 2.0 * uncertainty) {
                    // In two at its middle, the second half after the first.
                    const std::size_t half = edges.size();
                    edges.push_back(BRep2d::part(edges[k], 0.5, 1.0));
                    edges[k] = BRep2d::part(edges[k], 0.0, 0.5);
                    next.push_back(next[k]);
                    previous.push_back(k);
                    previous[next[k]] = half;
                    next[k] = half;
                    corners.push_back(meeting(edges[k], edges[half]));
                    halved[k] = true;
                    halved.push_back(true);
                    listed.push_back(-1.0);
                    ++count;
                    review(k);
                    review(half);
                    continue;
                }
                if (count == 1) {
                    return {};  // a speck
                }
                // Dropped, the edges either side meeting in its place.
                const std::size_t before = previous[k];
                const std::size_t after = next[k];
                next[before] = after;
                previous[after] = before;
                --count;
                if (first == k) {
                    first = after;
                }
                corners[after] = meeting(edges[before], edges[after]);
                review(before);
                if (after != before) {
                    review(after);
                }
            }
            Prepared out;
            for (std::size_t k = first, n = 0; n < count; k = next[k], ++n) {
                out.edges.push_back(moved(edges[k], corners[k], corners[next[k]]));
                out.corners.push_back(corners[k]);
            }
            return out;
        }

        /// `loop` with each offset of a Bézier that ends where its Bézier
        /// stops (a control point on its end: a corner drawn with a handle
        /// on one side only) begun or finished instead by a line from that
        /// end to where the offset has come 10 nm from it.  There the
        /// Bézier's tangent vanishes, so its offset's normal, which an
        /// OFFSET_CURVE_3D takes from it, is undefined, and readers drop the
        /// solid.  No curve the file has can take its place exactly: a
        /// Bézier's derivative vanishes there however it is reparametrized.
        /// Beside the stop the offset turns about the stop's point at its
        /// distance, so the line, ten times the file's uncertainty (no
        /// sliver prepared() drops), parts from it by about the square of
        /// its length over eight times the distance: under a nanometre for
        /// any distance over 0.01 µm.  An offset too short to leave a line
        /// four times as long is kept as it is.
        BRep2d::Loop bridged(const BRep2d::Loop& loop) {
            constexpr double bridge = 10.0 * uncertainty;
            const auto stopsAt = [](const geo::OffsetCurve2d& offset, double s) {
                return std::holds_alternative<geo::Bezier2d>(offset.base) && offset.derivativeAt(s) == Vector2d{};
            };
            // The place along `offset` at which it has come `bridge` from its
            // end at `s`, 0 or 1, found by halving within the quarter of it
            // nearest that end.
            const auto reach = [&](const geo::OffsetCurve2d& offset, double s) -> std::optional<double> {
                const Point2d end = offset.pointAt(s);
                double near = s;
                double far = s == 0.0 ? 0.25 : 0.75;
                if ((offset.pointAt(far) - end).magnitude() < 4.0 * bridge) {
                    return std::nullopt;
                }
                for (int i = 0; i < 64; ++i) {
                    const double middle = 0.5 * (near + far);
                    ((offset.pointAt(middle) - end).magnitude() < bridge ? near : far) = middle;
                }
                return far;
            };
            BRep2d::Loop out;
            for (const Edge& edge : loop.edges) {
                const auto* offset = std::get_if<geo::OffsetCurve2d>(&edge);
                if (!offset || offset->from == offset->to) {
                    out.edges.push_back(edge);
                    continue;
                }
                const std::optional<double> first = stopsAt(*offset, 0.0) ? reach(*offset, 0.0) : std::nullopt;
                const std::optional<double> last = stopsAt(*offset, 1.0) ? reach(*offset, 1.0) : std::nullopt;
                if (!first && !last) {
                    out.edges.push_back(edge);
                    continue;
                }
                const double a = first.value_or(0.0);
                const double b = last.value_or(1.0);
                geo::OffsetCurve2d middle = *offset;
                middle.from = offset->baseParameter(a);
                middle.to = offset->baseParameter(b);
                if (first) {
                    out.edges.emplace_back(geo::Line2d{offset->pointAt(0.0), middle.startPoint()});
                }
                out.edges.emplace_back(middle);
                if (last) {
                    out.edges.emplace_back(geo::Line2d{middle.endPoint(), offset->pointAt(1.0)});
                }
            }
            return out;
        }

        /// Whether an elliptical arc is a circular one.
        bool round(const geo::EllipseArc2d& arc) { return std::abs(arc.radii.x() - arc.radii.y()) <= uncertainty * 1e-3; }

        /// Writes a STEP file's entities, numbering them.
        class Writer {
        public:
            /// Adds `entity` (its text after `#N=`) and returns its N.
            Id add(std::string_view entity) {
                const Id id = _next++;
                _data += std::format("#{}={};\n", id, entity);
                return id;
            }

            /// Sets aside `count` numbers for instances define()d later, and
            /// returns the first.
            Id reserve(std::size_t count = 1) {
                const Id first = _next;
                _next += count;
                return first;
            }

            /// Adds `entity` as `#id`, a number reserve() set aside.
            void define(Id id, std::string_view entity) { _data += std::format("#{}={};\n", id, entity); }

            [[nodiscard]] const std::string& data() const noexcept { return _data; }

            Id point(double x, double y, double z) { return add(std::format("CARTESIAN_POINT('',({},{},{}))", real(x), real(y), real(z))); }

            Id point(const Point2d& p, double z) { return point(p.x(), p.y(), z); }

            /// A direction, shared by every use of it.
            Id direction(double x, double y, double z) {
                const auto key = std::tuple{x == 0.0 ? 0.0 : x, y == 0.0 ? 0.0 : y, z == 0.0 ? 0.0 : z};
                if (const auto found = _directions.find(key); found != _directions.end()) {
                    return found->second;
                }
                const Id id = add(std::format("DIRECTION('',({},{},{}))", real(std::get<0>(key)), real(std::get<1>(key)), real(std::get<2>(key))));
                _directions.emplace(key, id);
                return id;
            }

            Id up() { return direction(0.0, 0.0, 1.0); }

            Id placement(const Point2d& at, double z, Id axis, Id reference) {
                return add(std::format("AXIS2_PLACEMENT_3D('',{},{},{})", ref(point(at, z)), ref(axis), ref(reference)));
            }

            /// The curve of `edge` at height `z`, and whether the edge runs
            /// the way the curve is parametrized.
            std::pair<Id, bool> curve(const Edge& edge, double z) {
                return std::visit(
                    [&](const auto& e) -> std::pair<Id, bool> {
                        using E = std::decay_t<decltype(e)>;
                        if constexpr (std::is_same_v<E, geo::Line2d>) {
                            const Vector2d along = e.end - e.start;
                            const double length = along.magnitude();
                            const Id vector = add(std::format("VECTOR('',{},{})", ref(direction(along.x() / length, along.y() / length, 0.0)), real(length)));
                            return {add(std::format("LINE('',{},{})", ref(point(e.start, z)), ref(vector))), true};
                        } else if constexpr (std::is_same_v<E, geo::Arc2d>) {
                            return {circle(e.center, e.radius, z), e.sweep.radians() > 0.0};
                        } else if constexpr (std::is_same_v<E, geo::EllipseArc2d>) {
                            return {conic(e, z).first, e.sweep.radians() > 0.0};
                        } else if constexpr (std::is_same_v<E, geo::OffsetCurve2d>) {
                            // The offset of the stretch of the base the edge
                            // runs along, so that nothing reading the file,
                            // finding an end's place on the curve, finds it
                            // where the whole offset passes again: where a
                            // stroke's side crosses itself, as it does where
                            // its curve loops round or where a fold of it is
                            // trimmed.  A Bézier is cut there exactly; an
                            // ellipse is trimmed there by its parameter.  An
                            // ellipse runs one way in the file, so a base
                            // turning the other way is offset to the file's
                            // ellipse's other side.
                            const double low = std::min(e.from, e.to);
                            const double high = std::max(e.from, e.to);
                            Id written{};
                            bool along = true;
                            if (const auto* bezier = std::get_if<geo::Bezier2d>(&e.base)) {
                                written = curve(Edge{bezier->piece(low, high)}, z).first;
                            } else {
                                const auto& arc = std::get<geo::EllipseArc2d>(e.base);
                                const auto [whole, shift] = conic(arc, z);
                                const double start = arc.start.radians() + shift;
                                const double sweep = arc.sweep.radians();
                                along = sweep > 0.0;
                                const double first = start + sweep * (along ? low : high);
                                const double last = start + sweep * (along ? high : low);
                                written = add(std::format("TRIMMED_CURVE('',{},(PARAMETER_VALUE({})),(PARAMETER_VALUE({})),.T.,.PARAMETER.)", ref(whole), real(first),
                                                          real(last)));
                            }
                            const bool forward = (e.to >= e.from) == along;
                            const double distance = along ? e.distance : -e.distance;
                            return {add(std::format("OFFSET_CURVE_3D('',{},{},.F.,{})", ref(written), real(distance), ref(up()))), forward};
                        } else {
                            const Id points[] = {point(e.start, z), point(e.control1, z), point(e.control2, z), point(e.end, z)};
                            return {add(std::format("B_SPLINE_CURVE_WITH_KNOTS('',3,{},.UNSPECIFIED.,.F.,.F.,(4,4),(0.,1.),.UNSPECIFIED.)",
                                                    refs({points[0], points[1], points[2], points[3]}))),
                                    true};
                        }
                    },
                    edge);
            }

            /// The surface swept by `edge` from `z` up by `height`, `bottom`
            /// its curve at `z`, and whether the surface's normal points out
            /// of the solid, whose inside is left of the edge.
            std::pair<Id, bool> side(const Edge& edge, double z, double height, Id bottom) {
                return std::visit(
                    [&](const auto& e) -> std::pair<Id, bool> {
                        using E = std::decay_t<decltype(e)>;
                        if constexpr (std::is_same_v<E, geo::Line2d>) {
                            const Vector2d along = e.end - e.start;
                            const double length = along.magnitude();
                            const Vector2d d(along.x() / length, along.y() / length);
                            // Out of the solid: right of the edge.
                            const Id axes = placement(e.start, z, direction(d.y(), -d.x(), 0.0), direction(d.x(), d.y(), 0.0));
                            return {add(std::format("PLANE('',{})", ref(axes))), true};
                        } else if constexpr (std::is_same_v<E, geo::Arc2d>) {
                            return {cylinder(e.center, e.radius, z), e.sweep.radians() > 0.0};
                        } else if constexpr (std::is_same_v<E, geo::EllipseArc2d>) {
                            if (round(e)) {
                                return {cylinder(e.center, e.radii.x(), z), e.sweep.radians() > 0.0};
                            }
                            return {extrusion(bottom, height), e.sweep.radians() > 0.0};
                        } else if constexpr (std::is_same_v<E, geo::OffsetCurve2d>) {
                            // As curve() takes its sense: the base's way, against
                            // it when it runs backward.
                            const auto* arc = std::get_if<geo::EllipseArc2d>(&e.base);
                            return {extrusion(bottom, height), (e.to >= e.from) == (arc == nullptr || arc->sweep.radians() > 0.0)};
                        } else {
                            return {extrusion(bottom, height), true};
                        }
                    },
                    edge);
            }

            /// A manifold solid: `prism` with its faces.
            std::optional<Id> solid(const Prism& prism) {
                const double z0 = prism.bottom;
                const double z1 = prism.top;
                const double height = z1 - z0;
                if (!(height > 0.0)) {
                    return std::nullopt;
                }
                struct LoopEdges {
                    std::vector<Id> bottom;
                    std::vector<Id> top;
                };
                std::vector<Id> faces;
                std::vector<LoopEdges> loops;
                for (const auto& given : prism.region.loops) {
                    const auto [edges, corners] = prepared(bridged(given));
                    if (edges.size() < 2) {
                        // Without its outer loop there is no solid.
                        if (loops.empty()) {
                            return std::nullopt;
                        }
                        continue;
                    }
                    const std::size_t n = edges.size();
                    std::vector<Id> lower(n);
                    std::vector<Id> upper(n);
                    std::vector<Id> rising(n);
                    for (std::size_t k = 0; k < n; ++k) {
                        const Point2d& at = corners[k];
                        lower[k] = add(std::format("VERTEX_POINT('',{})", ref(point(at, z0))));
                        upper[k] = add(std::format("VERTEX_POINT('',{})", ref(point(at, z1))));
                        const Id vector = add(std::format("VECTOR('',{},{})", ref(up()), real(height)));
                        const Id line = add(std::format("LINE('',{},{})", ref(point(at, z0)), ref(vector)));
                        rising[k] = add(std::format("EDGE_CURVE('',{},{},{},.T.)", ref(lower[k]), ref(upper[k]), ref(line)));
                    }
                    LoopEdges loop;
                    for (std::size_t k = 0; k < n; ++k) {
                        const std::size_t next = (k + 1) % n;
                        const auto [low, lowSense] = curve(edges[k], z0);
                        const auto [high, highSense] = curve(edges[k], z1);
                        const Id bottom = add(std::format("EDGE_CURVE('',{},{},{},{})", ref(lower[k]), ref(lower[next]), ref(low), boolean(lowSense)));
                        const Id top = add(std::format("EDGE_CURVE('',{},{},{},{})", ref(upper[k]), ref(upper[next]), ref(high), boolean(highSense)));
                        loop.bottom.push_back(bottom);
                        loop.top.push_back(top);
                        // Along the bottom, up, back along the top and down:
                        // anticlockwise seen from outside.
                        const Id bound = add(std::format("EDGE_LOOP('',({},{},{},{}))", oriented(bottom, true), oriented(rising[next], true),
                                                         oriented(top, false), oriented(rising[k], false)));
                        const auto [surface, sense] = side(edges[k], z0, height, low);
                        const Id outer = add(std::format("FACE_OUTER_BOUND('',{},.T.)", ref(bound)));
                        faces.push_back(add(std::format("ADVANCED_FACE('',({}),{},{})", ref(outer), ref(surface), boolean(sense))));
                    }
                    loops.push_back(std::move(loop));
                }
                if (loops.empty()) {
                    return std::nullopt;
                }
                // The caps: the top as the loops run, the bottom against them.
                for (const bool top : {true, false}) {
                    std::vector<Id> bounds;
                    for (std::size_t i = 0; i < loops.size(); ++i) {
                        std::string edges = "(";
                        const std::vector<Id>& ids = top ? loops[i].top : loops[i].bottom;
                        for (std::size_t k = 0; k < ids.size(); ++k) {
                            const Id edge = top ? ids[k] : ids[ids.size() - 1 - k];
                            edges += (k == 0 ? "" : ",") + oriented(edge, top);
                        }
                        const Id loop = add(std::format("EDGE_LOOP('',{})", edges + ")"));
                        bounds.push_back(add(std::format("{}('',{},.T.)", i == 0 ? "FACE_OUTER_BOUND" : "FACE_BOUND", ref(loop))));
                    }
                    const Id plane = add(std::format("PLANE('',{})", ref(placement(Point2d(0.0, 0.0), top ? z1 : z0, up(), direction(1.0, 0.0, 0.0)))));
                    faces.push_back(add(std::format("ADVANCED_FACE('',{},{},{})", refs(bounds), ref(plane), boolean(top))));
                }
                const Id shell = add(std::format("CLOSED_SHELL('',{})", refs(faces)));
                return add(std::format("MANIFOLD_SOLID_BREP('',{})", ref(shell)));
            }

            /// A manifold solid bounded by `shell`.
            Id solid(const Shell& shell) {
                std::vector<Id> vertices;
                for (const Shell::Vertex& v : shell.vertices) {
                    vertices.push_back(add(std::format("VERTEX_POINT('',{})", ref(point(v.at, v.z)))));
                }
                std::vector<Id> edges;
                for (const Shell::Edge& edge : shell.edges) {
                    const Shell::Vertex& start = shell.vertices[edge.start];
                    const Shell::Vertex& end = shell.vertices[edge.end];
                    if (edge.curve) {
                        const auto [along, sense] = edge.cone ? lifted(*edge.curve, *edge.cone, start, end) : curve(*edge.curve, start.z);
                        edges.push_back(add(std::format("EDGE_CURVE('',{},{},{},{})", ref(vertices[edge.start]), ref(vertices[edge.end]), ref(along),
                                                        boolean(sense))));
                        continue;
                    }
                    const Id line = straight(start, end);
                    edges.push_back(add(std::format("EDGE_CURVE('',{},{},{},.T.)", ref(vertices[edge.start]), ref(vertices[edge.end]), ref(line))));
                }
                std::vector<Id> faces;
                for (const Shell::Face& face : shell.faces) {
                    std::vector<Id> bounds;
                    for (std::size_t i = 0; i < face.loops.size(); ++i) {
                        std::string uses = "(";
                        for (std::size_t k = 0; k < face.loops[i].size(); ++k) {
                            uses += (k == 0 ? "" : ",") + oriented(edges[face.loops[i][k].edge], face.loops[i][k].forward);
                        }
                        const Id loop = add(std::format("EDGE_LOOP('',{})", uses + ")"));
                        bounds.push_back(add(std::format("{}('',{},.T.)", i == 0 ? "FACE_OUTER_BOUND" : "FACE_BOUND", ref(loop))));
                    }
                    if (face.cone) {
                        // The solid lies outside a cut's cone, against its normal.
                        faces.push_back(add(std::format("ADVANCED_FACE('',{},{},.F.)", refs(bounds), ref(conical(*face.cone)))));
                    } else if (face.side) {
                        // The curve along the bottom, which only an extrusion needs.
                        const bool swept = std::holds_alternative<geo::Bezier2d>(*face.side) || std::holds_alternative<geo::OffsetCurve2d>(*face.side) ||
                                           (std::holds_alternative<geo::EllipseArc2d>(*face.side) && !round(std::get<geo::EllipseArc2d>(*face.side)));
                        const Id bottom = swept ? curve(*face.side, face.bottom).first : 0;
                        const auto [surface, sense] = side(*face.side, face.bottom, face.top - face.bottom, bottom);
                        faces.push_back(add(std::format("ADVANCED_FACE('',{},{},{})", refs(bounds), ref(surface), boolean(sense))));
                    } else {
                        const Id plane = add(std::format("PLANE('',{})", ref(placement(Point2d(0.0, 0.0), face.bottom, up(), direction(1.0, 0.0, 0.0)))));
                        faces.push_back(add(std::format("ADVANCED_FACE('',{},{},{})", refs(bounds), ref(plane), boolean(face.up))));
                    }
                }
                const Id closed = add(std::format("CLOSED_SHELL('',{})", refs(faces)));
                return add(std::format("MANIFOLD_SOLID_BREP('',{})", ref(closed)));
            }

        private:
            /// The line from `start` to `end`: up, as a side's edges run, or
            /// slanting, as a cut's cone runs.
            Id straight(const Shell::Vertex& start, const Shell::Vertex& end) {
                if (start.at == end.at && end.z > start.z) {
                    const Id vector = add(std::format("VECTOR('',{},{})", ref(up()), real(end.z - start.z)));
                    return add(std::format("LINE('',{},{})", ref(point(start.at, start.z)), ref(vector)));
                }
                const double dx = end.at.x() - start.at.x();
                const double dy = end.at.y() - start.at.y();
                const double dz = end.z - start.z;
                const double length = std::hypot(dx, dy, dz);
                const Id vector = add(std::format("VECTOR('',{},{})", ref(direction(dx / length, dy / length, dz / length)), real(length)));
                return add(std::format("LINE('',{},{})", ref(point(start.at, start.z)), ref(vector)));
            }

            /// The surface of `cone`, its axis pointing the way it widens: its
            /// normal points away from the axis.
            Id conical(const Cone& cone) {
                const double way = cone.gradient > 0.0 ? 1.0 : -1.0;
                const Id axes = placement(cone.centre, cone.apex + cone.gradient * cone.reference, direction(0.0, 0.0, way), direction(1.0, 0.0, 0.0));
                return add(std::format("CONICAL_SURFACE('',{},{},{})", ref(axes), real(cone.reference), real(std::atan(1.0 / std::abs(cone.gradient)))));
            }

            /// The points of `cone` over `edge`, from `from` to `to`, and whether
            /// the edge runs the way the curve is parametrized.  Over a line, a
            /// hyperbola, or a straight line up the cone where the line passes
            /// through its axis (a cut splits a line there).  Over anything else,
            /// where the cone meets the side the curve sweeps in a curve no STEP
            /// entity holds exactly: a cubic B-spline through it, its pieces
            /// meeting smoothly, each halved until within a ten-millionth of a
            /// millimetre of it (this library's choice).
            std::pair<Id, bool> lifted(const Edge& edge, const Cone& cone, const Shell::Vertex& from, const Shell::Vertex& to) {
                if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                    const Vector2d along = line->end - line->start;
                    const double length = along.magnitude();
                    const Vector2d d(along.x() / length, along.y() / length);
                    const Vector2d toCentre = cone.centre - line->start;
                    const Point2d foot = line->start + d * (toCentre.x() * d.x() + toCentre.y() * d.y());
                    const Vector2d out = foot - cone.centre;
                    const double h = out.magnitude();
                    if (h <= 1e-9) {
                        return {straight(from, to), true};
                    }
                    const Vector2d n(out.x() / h, out.y() / h);
                    const double way = cone.gradient > 0.0 ? 1.0 : -1.0;
                    // Its real axis up (or down) the cone, its other one along the line.
                    const Id axes = placement(foot, cone.apex, direction(n.x(), n.y(), 0.0), direction(0.0, 0.0, way));
                    const Id hyperbola = add(std::format("HYPERBOLA('',{},{},{})", ref(axes), real(std::abs(cone.gradient) * h), real(h)));
                    const Vector2d y(n.y() * way, -n.x() * way);
                    const auto parameter = [&](const Point2d& p) { return std::asinh(((p - foot).x() * y.x() + (p - foot).y() * y.y()) / h); };
                    return {hyperbola, parameter(to.at) > parameter(from.at)};
                }
                const auto pointAt = [&](double s) {
                    const Point2d p = BRep2d::pointAlong(edge, s);
                    return std::array<double, 3>{p.x(), p.y(), cone.apex + cone.gradient * (p - cone.centre).magnitude()};
                };
                const auto slopeAt = [&](double s) {
                    const Point2d p = BRep2d::pointAlong(edge, s);
                    const Vector2d d = BRep2d::runningAt(edge, s);
                    const Vector2d r = p - cone.centre;
                    const double distance = r.magnitude();
                    return std::array<double, 3>{d.x(), d.y(), distance > 0.0 ? cone.gradient * (r.x() * d.x() + r.y() * d.y()) / distance : 0.0};
                };
                // Hermite cubics, each its stretch of the curve's own parameter
                // long, so that where two meet they share their slope as well
                // as their point: written as one B-spline with double knots there.
                std::vector<std::array<double, 3>> controls;
                std::vector<double> knots = {0.0};
                const std::function<void(double, double, int)> piece = [&](double s0, double s1, int depth) {
                    const double h = s1 - s0;
                    const auto p0 = pointAt(s0);
                    const auto p3 = pointAt(s1);
                    const auto d0 = slopeAt(s0);
                    const auto d1 = slopeAt(s1);
                    std::array<std::array<double, 3>, 4> c{};
                    for (std::size_t k = 0; k < 3; ++k) {
                        c[0][k] = p0[k];
                        c[1][k] = p0[k] + d0[k] * h / 3.0;
                        c[2][k] = p3[k] - d1[k] * h / 3.0;
                        c[3][k] = p3[k];
                    }
                    double worst = 0.0;
                    for (const double t : {0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875}) {
                        const auto q = pointAt(s0 + h * t);
                        const double u = 1.0 - t;
                        double gap = 0.0;
                        for (std::size_t k = 0; k < 3; ++k) {
                            const double b = u * u * u * c[0][k] + 3.0 * u * u * t * c[1][k] + 3.0 * u * t * t * c[2][k] + t * t * t * c[3][k];
                            gap += (b - q[k]) * (b - q[k]);
                        }
                        worst = std::max(worst, std::sqrt(gap));
                    }
                    if (worst > 1e-7 && depth < 24) {
                        piece(s0, s0 + h / 2.0, depth + 1);
                        piece(s0 + h / 2.0, s1, depth + 1);
                        return;
                    }
                    if (controls.empty()) {
                        controls.push_back(c[0]);
                    }
                    controls.push_back(c[1]);
                    controls.push_back(c[2]);
                    knots.push_back(s1);
                };
                piece(0.0, 1.0, 0);
                controls.push_back(pointAt(1.0));
                std::vector<Id> points;
                for (const auto& c : controls) {
                    points.push_back(point(c[0], c[1], c[2]));
                }
                std::string multiplicities = "(4";
                std::string values = "(" + real(knots.front());
                for (std::size_t k = 1; k < knots.size(); ++k) {
                    multiplicities += k + 1 == knots.size() ? ",4)" : ",2";
                    values += "," + real(knots[k]);
                }
                values += ")";
                return {add(std::format("B_SPLINE_CURVE_WITH_KNOTS('',3,{},.UNSPECIFIED.,.F.,.F.,{},{},.UNSPECIFIED.)", refs(points), multiplicities, values)), true};
            }

            std::string oriented(Id edge, bool forward) { return ref(add(std::format("ORIENTED_EDGE('',*,*,{},{})", ref(edge), boolean(forward)))); }

            /// The whole circle or ellipse `arc` is part of, at height `z`,
            /// running the way its parameter grows, and what to add to the
            /// arc's parameter for the file's.  An ellipse's first semi-axis
            /// is its longer, as readers may take it to be, so one longer
            /// across than along has its axes turned a quarter turn, and its
            /// parameter with them.
            std::pair<Id, double> conic(const geo::EllipseArc2d& arc, double z) {
                const double c = arc.rotation.cos();
                const double s = arc.rotation.sin();
                if (round(arc)) {
                    return {circle(arc.center, arc.radii.x(), z, c, s), 0.0};
                }
                if (arc.radii.x() >= arc.radii.y()) {
                    const Id axes = placement(arc.center, z, up(), direction(c, s, 0.0));
                    return {add(std::format("ELLIPSE('',{},{},{})", ref(axes), real(arc.radii.x()), real(arc.radii.y()))), 0.0};
                }
                // Along the arc's second axis, the point at θ is the file's at θ - π/2.
                const Id axes = placement(arc.center, z, up(), direction(-s, c, 0.0));
                return {add(std::format("ELLIPSE('',{},{},{})", ref(axes), real(arc.radii.y()), real(arc.radii.x()))), -std::numbers::pi / 2};
            }

            Id circle(const Point2d& centre, double radius, double z, double cosine = 1.0, double sine = 0.0) {
                const Id axes = placement(centre, z, up(), direction(cosine, sine, 0.0));
                return add(std::format("CIRCLE('',{},{})", ref(axes), real(radius)));
            }

            Id cylinder(const Point2d& centre, double radius, double z) {
                const Id axes = placement(centre, z, up(), direction(1.0, 0.0, 0.0));
                return add(std::format("CYLINDRICAL_SURFACE('',{},{})", ref(axes), real(radius)));
            }

            Id extrusion(Id curve, double height) {
                const Id vector = add(std::format("VECTOR('',{},{})", ref(up()), real(height)));
                return add(std::format("SURFACE_OF_LINEAR_EXTRUSION('',{},{})", ref(curve), ref(vector)));
            }

            std::string _data;
            Id _next = 1;
            std::map<std::tuple<double, double, double>, Id> _directions;
        };

        std::string rgb(const Rgb& colour) {
            const auto unit = [](double v) { return real(std::clamp(v, 0.0, 1.0)); };
            return std::format("COLOUR_RGB('',{},{},{})", unit(colour.red), unit(colour.green), unit(colour.blue));
        }

    }  // namespace

    geo::BRep2d::Edge throughVertices(const geo::BRep2d::Edge& edge, const geo::Point2d& from, const geo::Point2d& to) {
        return moved(edge, from, to);
    }

    geo::BRep2d::Loop offsetStopsBridged(const geo::BRep2d::Loop& loop) { return bridged(loop); }

    geo::BRep2d::Loop offsetsJoined(const geo::BRep2d::Loop& loop) {
        const std::size_t n = loop.edges.size();
        if (n < 2) {
            return loop;
        }
        const auto offset = [](const Edge& edge) { return std::holds_alternative<geo::OffsetCurve2d>(edge); };
        // The corner before each edge, where one of its neighbours is an offset.
        std::vector<std::optional<Point2d>> corners(n);
        bool any = false;
        for (std::size_t k = 0; k < n; ++k) {
            const Edge& before = loop.edges[(k + n - 1) % n];
            if ((offset(before) || offset(loop.edges[k])) && BRep2d::endPoint(before) != BRep2d::startPoint(loop.edges[k])) {
                corners[k] = meeting(before, loop.edges[k]);
                any = true;
            }
        }
        if (!any) {
            return loop;
        }
        geo::BRep2d::Loop out;
        for (std::size_t k = 0; k < n; ++k) {
            const Edge& edge = loop.edges[k];
            const std::optional<Point2d>& start = corners[k];
            const std::optional<Point2d>& end = corners[(k + 1) % n];
            out.edges.push_back(start || end ? moved(edge, start.value_or(BRep2d::startPoint(edge)), end.value_or(BRep2d::endPoint(edge))) : edge);
        }
        return out;
    }

    std::string real(double value) {
        if (value == 0.0 || !std::isfinite(value)) {
            return "0.";
        }
        std::string text = std::format("{}", value);
        std::string exponent;
        if (const auto e = text.find_first_of("eE"); e != std::string::npos) {
            exponent = "E" + text.substr(e + 1);
            text.resize(e);
        }
        if (text.find('.') == std::string::npos) {
            text += '.';
        }
        return text + exponent;
    }

    std::string string(std::string_view text) {
        std::string out = "'";
        std::vector<std::uint32_t> wide;
        const auto flush = [&] {
            if (wide.empty()) {
                return;
            }
            out += "\\X2\\";
            for (const std::uint32_t c : wide) {
                if (c >= 0x10000) {
                    const std::uint32_t v = c - 0x10000;
                    out += std::format("{:04X}{:04X}", 0xD800 + (v >> 10), 0xDC00 + (v & 0x3FF));
                } else {
                    out += std::format("{:04X}", c);
                }
            }
            out += "\\X0\\";
            wide.clear();
        };
        for (std::size_t i = 0; i < text.size();) {
            const auto byte = static_cast<unsigned char>(text[i]);
            std::uint32_t c = byte;
            std::size_t length = 1;
            if (byte >= 0x80) {
                length = byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC0 ? 2 : 1;
                c = length == 1 ? 0xFFFD : byte & (0x3F >> (length - 1));
                for (std::size_t k = 1; k < length; ++k) {
                    if (i + k >= text.size() || (static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) {
                        c = 0xFFFD;
                        length = k;
                        break;
                    }
                    c = (c << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
                }
            }
            i += length;
            if (c >= 0x20 && c <= 0x7E) {
                flush();
                out += static_cast<char>(c);
                if (c == '\'' || c == '\\') {
                    out += static_cast<char>(c);
                }
            } else {
                wide.push_back(c);
            }
        }
        flush();
        return out + "'";
    }

    std::string write(const Model& model, std::vector<std::size_t>* uncut) {
        Writer w;

        // The units and the context every representation is in.
        const Id millimetre = w.add("(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.))");
        const Id radian = w.add("(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.))");
        const Id steradian = w.add("(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT())");
        const Id accuracy = w.add(std::format("UNCERTAINTY_MEASURE_WITH_UNIT(LENGTH_MEASURE({}),{},'distance_accuracy_value','confusion accuracy')",
                                              real(uncertainty), ref(millimetre)));
        const Id context = w.add(std::format("(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNCERTAINTY_ASSIGNED_CONTEXT(({}))"
                                             "GLOBAL_UNIT_ASSIGNED_CONTEXT(({},{},{}))REPRESENTATION_CONTEXT('','3D'))",
                                             ref(accuracy), ref(millimetre), ref(radian), ref(steradian)));

        // The application and the products.
        const Id application = w.add("APPLICATION_CONTEXT('managed model based 3d engineering')");
        w.add(std::format("APPLICATION_PROTOCOL_DEFINITION('international standard','ap242_managed_model_based_3d_engineering',2014,{})", ref(application)));
        const Id productContext = w.add(std::format("PRODUCT_CONTEXT('',{},'mechanical')", ref(application)));
        const Id definitionContext = w.add(std::format("PRODUCT_DEFINITION_CONTEXT('part definition',{},'design')", ref(application)));
        std::vector<Id> products;
        std::set<std::string> ids;
        struct Defined {
            Id definition;
            Id shape;
        };
        const auto product = [&](const std::string& name) {
            std::string id = name.empty() ? "part" : name;
            for (int n = 2; ids.contains(id); ++n) {
                id = std::format("{} {}", name, n);
            }
            ids.insert(id);
            const Id p = w.add(std::format("PRODUCT({},{},'',({}))", string(id), string(name), ref(productContext)));
            products.push_back(p);
            const Id formation = w.add(std::format("PRODUCT_DEFINITION_FORMATION('','',{})", ref(p)));
            const Id definition = w.add(std::format("PRODUCT_DEFINITION('design','',{},{})", ref(formation), ref(definitionContext)));
            return Defined{definition, w.add(std::format("PRODUCT_DEFINITION_SHAPE('','',{})", ref(definition)))};
        };

        const Defined root = product(model.name);
        const Id rootOrigin = w.placement(Point2d(0.0, 0.0), 0.0, w.up(), w.direction(1.0, 0.0, 0.0));
        // Defined last, when every placement in it is known.
        const Id rootRepresentation = w.reserve();
        std::vector<Id> rootItems = {rootOrigin};
        w.add(std::format("SHAPE_DEFINITION_REPRESENTATION({},{})", ref(root.shape), ref(rootRepresentation)));

        // g/cm³, for densities.
        std::optional<Id> densityUnit;
        const auto perCubicCentimetre = [&] {
            if (!densityUnit) {
                const Id gram = w.add("(MASS_UNIT()NAMED_UNIT(*)SI_UNIT($,.GRAM.))");
                const Id centimetre = w.add("(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.CENTI.,.METRE.))");
                const Id mass = w.add(std::format("DERIVED_UNIT_ELEMENT({},1.)", ref(gram)));
                const Id volume = w.add(std::format("DERIVED_UNIT_ELEMENT({},-3.)", ref(centimetre)));
                densityUnit = w.add(std::format("DERIVED_UNIT(({},{}))", ref(mass), ref(volume)));
            }
            return *densityUnit;
        };

        std::vector<Id> styled;
        std::size_t usage = 0;
        // `child` (its representation and origin) placed where it is in `parent`.
        const auto place = [&](const Defined& child, Id childRepresentation, Id childOrigin, const std::string& name, const Defined& parent,
                               Id parentRepresentation, Id parentOrigin) {
            ++usage;
            const Id occurrence = w.add(std::format("NEXT_ASSEMBLY_USAGE_OCCURRENCE({},{},'',{},{},$)", string(std::format("NAUO{}", usage)),
                                                    string(name), ref(parent.definition), ref(child.definition)));
            const Id occurrenceShape = w.add(std::format("PRODUCT_DEFINITION_SHAPE('','',{})", ref(occurrence)));
            const Id transformation = w.add(std::format("ITEM_DEFINED_TRANSFORMATION('','',{},{})", ref(childOrigin), ref(parentOrigin)));
            const Id relationship = w.add(std::format("(REPRESENTATION_RELATIONSHIP('','',{},{})REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION({})"
                                                      "SHAPE_REPRESENTATION_RELATIONSHIP())",
                                                      ref(childRepresentation), ref(parentRepresentation), ref(transformation)));
            w.add(std::format("CONTEXT_DEPENDENT_SHAPE_REPRESENTATION({},{})", ref(relationship), ref(occurrenceShape)));
        };

        // The folders, the root first: each a product holding the next.
        struct Folder {
            Defined defined;
            Id representation = 0;
            Id origin = 0;
            std::vector<Id> items;
            std::string name;
        };
        std::map<std::vector<std::string>, Folder> folders;
        folders.emplace(std::vector<std::string>{}, Folder{root, rootRepresentation, rootOrigin, {}, model.name});
        const auto folderAt = [&](this const auto& self, const std::vector<std::string>& path) -> Folder& {
            if (const auto found = folders.find(path); found != folders.end()) {
                return found->second;
            }
            const std::vector<std::string> above(path.begin(), path.end() - 1);
            self(above);
            Folder made{product(path.back()), w.reserve(), w.placement(Point2d(0.0, 0.0), 0.0, w.up(), w.direction(1.0, 0.0, 0.0)), {}, path.back()};
            made.items.push_back(made.origin);
            w.add(std::format("SHAPE_DEFINITION_REPRESENTATION({},{})", ref(made.defined.shape), ref(made.representation)));
            const Folder& parent = folders.at(above);
            place(made.defined, made.representation, made.origin, made.name, parent.defined, parent.representation, parent.origin);
            return folders.emplace(path, std::move(made)).first->second;
        };

        // The parts' solids, each a body.
        struct Body {
            std::size_t part = 0;
            Id solid = 0;
            std::string name;
        };
        std::vector<Body> bodies;
        for (std::size_t i = 0; i < model.parts.size(); ++i) {
            const Part& part = model.parts[i];
            std::vector<Id> solids;
            for (const Solid& solid : solidsOf(part, model.countersinks, uncut)) {
                if (const auto* shell = std::get_if<Shell>(&solid)) {
                    solids.push_back(w.solid(*shell));
                } else if (const auto made = w.solid(std::get<Prism>(solid))) {
                    solids.push_back(*made);
                }
            }
            for (std::size_t n = 0; n < solids.size(); ++n) {
                bodies.push_back({i, solids[n], part.numbered && solids.size() > 1 ? std::format("{} {}", part.name, n + 1) : part.name});
            }
        }

        std::vector<std::optional<Id>> assignments(model.parts.size());
        for (const Body& body : bodies) {
            const Part& part = model.parts[body.part];
            const std::vector<Id> solids = {body.solid};
            const Folder& holder = folderAt(part.folder);
            const Defined defined = product(body.name);
            const Id origin = w.placement(Point2d(0.0, 0.0), 0.0, w.up(), w.direction(1.0, 0.0, 0.0));
            std::vector<Id> items = solids;
            items.push_back(origin);
            const Id representation = w.add(std::format("ADVANCED_BREP_SHAPE_REPRESENTATION({},{},{})", string(body.name), refs(items), ref(context)));
            w.add(std::format("SHAPE_DEFINITION_REPRESENTATION({},{})", ref(defined.shape), ref(representation)));
            place(defined, representation, origin, body.name, holder.defined, holder.representation, holder.origin);

            // Its appearance, on each solid.
            if (!assignments[body.part]) {
                const Appearance& look = part.appearance;
                const Id colour = w.add(rgb(look.colour));
                const Id specularColour = w.add(rgb(look.specularColour));
                const Id fillColour = w.add(std::format("FILL_AREA_STYLE_COLOUR('',{})", ref(colour)));
                const Id fillStyle = w.add(std::format("FILL_AREA_STYLE('',({}))", ref(fillColour)));
                const Id fill = w.add(std::format("SURFACE_STYLE_FILL_AREA({})", ref(fillStyle)));
                const Id transparent = w.add(std::format("SURFACE_STYLE_TRANSPARENT({})", real(std::clamp(look.transparency, 0.0, 1.0))));
                const auto unit = [](double v) { return real(std::clamp(v, 0.0, 1.0)); };
                const Id reflectance = w.add(std::format("SURFACE_STYLE_REFLECTANCE_AMBIENT_DIFFUSE_SPECULAR({},{},{},{},{})", unit(look.ambient),
                                                         unit(look.diffuse), unit(look.specular), real(std::max(look.specularExponent, 0.0)),
                                                         ref(specularColour)));
                const Id rendering = w.add(std::format("SURFACE_STYLE_RENDERING_WITH_PROPERTIES(.NORMAL_SHADING.,{},({},{}))", ref(colour),
                                                       ref(transparent), ref(reflectance)));
                const Id sideStyle = w.add(std::format("SURFACE_SIDE_STYLE('',({},{}))", ref(fill), ref(rendering)));
                const Id surfaceStyle = w.add(std::format("SURFACE_STYLE_USAGE(.BOTH.,{})", ref(sideStyle)));
                const Id assignment = w.add(std::format("PRESENTATION_STYLE_ASSIGNMENT(({}))", ref(surfaceStyle)));
                assignments[body.part] = assignment;
            }
            const Id assignment = *assignments[body.part];
            for (const Id solid : solids) {
                styled.push_back(w.add(std::format("STYLED_ITEM('color',({}),{})", ref(assignment), ref(solid))));
            }

            // Its material.
            if (part.material) {
                w.add(std::format("MATERIAL_DESIGNATION({},({}))", string(*part.material), ref(defined.definition)));
                const Id property = w.add(std::format("PROPERTY_DEFINITION('material property','material name',{})", ref(defined.definition)));
                const Id item = w.add(std::format("DESCRIPTIVE_REPRESENTATION_ITEM({},{})", string(*part.material), string(*part.material)));
                const Id named = w.add(std::format("REPRESENTATION('material name',({}),{})", ref(item), ref(context)));
                w.add(std::format("PROPERTY_DEFINITION_REPRESENTATION({},{})", ref(property), ref(named)));
            }
            if (part.density) {
                const Id property = w.add(std::format("PROPERTY_DEFINITION('material property','density',{})", ref(defined.definition)));
                const Id measure = w.add(std::format("MEASURE_REPRESENTATION_ITEM('density measure',POSITIVE_RATIO_MEASURE({}),{})", real(*part.density),
                                                     ref(perCubicCentimetre())));
                const Id density = w.add(std::format("REPRESENTATION('density',({}),{})", ref(measure), ref(context)));
                w.add(std::format("PROPERTY_DEFINITION_REPRESENTATION({},{})", ref(property), ref(density)));
            }
        }
        if (!styled.empty()) {
            w.add(std::format("MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',{},{})", refs(styled), ref(context)));
        }

        // Other files' products, each copied once and placed at each instance.
        std::optional<Id> lengthDimensions;
        for (const Component& component : model.components) {
            if (!component.source || component.instances.empty()) {
                continue;
            }
            const Source& source = *component.source;
            // Scaled, each context's length unit replaced by one `scale` times
            // its size, in our millimetres.
            std::map<std::size_t, std::pair<std::size_t, Id>> scaledUnits;
            if (component.scale != 1.0) {
                if (!lengthDimensions) {
                    lengthDimensions = w.add("DIMENSIONAL_EXPONENTS(1.,0.,0.,0.,0.,0.,0.)");
                }
                for (const Source::Context& unitContext : source.contexts()) {
                    const Id measure = w.add(std::format("LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE({}),{})",
                                                         real(unitContext.millimetres.value_or(1.0) * component.scale), ref(millimetre)));
                    const Id unit = w.add(std::format("(CONVERSION_BASED_UNIT({},{})LENGTH_UNIT()NAMED_UNIT({}))", string("scaled length"), ref(measure),
                                                      ref(*lengthDimensions)));
                    scaledUnits.emplace(unitContext.context, std::pair{unitContext.lengthUnit, unit});
                }
            }
            // An origin among the items of each top product's representation,
            // which each placement takes there.
            struct Origin {
                Id placement;
                std::size_t itemsEnd;
                bool itemsEmpty;
            };
            std::map<std::size_t, Origin> origins;
            for (const Source::Root& top : source.roots()) {
                if (!origins.contains(top.representation)) {
                    const Id at = w.add("CARTESIAN_POINT('',(0.,0.,0.))");
                    const Id axis = w.add("DIRECTION('',(0.,0.,1.))");
                    const Id reference = w.add("DIRECTION('',(1.,0.,0.))");
                    const Id placement = w.add(std::format("AXIS2_PLACEMENT_3D('',{},{},{})", ref(at), ref(axis), ref(reference)));
                    origins.emplace(top.representation, Origin{placement, top.itemsEnd, top.itemsEmpty});
                }
            }
            // The copy, numbered on from here in the source's order.
            const auto& entities = source.entities();
            const Id base = w.reserve(entities.size());
            const auto renumbered = [&](std::size_t id) { return base + *source.indexOf(id); };
            for (std::size_t i = 0; i < entities.size(); ++i) {
                const Source::Entity& entity = entities[i];
                if (!entity.referenced && typeOf(entity.text) == "APPLICATION_PROTOCOL_DEFINITION") {
                    continue;  // ours names the file's schema
                }
                const auto scaled = scaledUnits.find(entity.id);
                const auto origin = origins.find(entity.id);
                std::string text;
                std::size_t from = 0;
                const auto copy = [&](std::size_t to) {
                    if (origin != origins.end() && origin->second.itemsEnd >= from && origin->second.itemsEnd < to) {
                        text.append(entity.text, from, origin->second.itemsEnd - from);
                        text += (origin->second.itemsEmpty ? "" : ",") + ref(origin->second.placement);
                        from = origin->second.itemsEnd;
                    }
                    text.append(entity.text, from, to - from);
                    from = to;
                };
                for (const std::uint32_t at : entity.references) {
                    copy(at);
                    const std::size_t id = Source::referenceAt(entity, at);
                    text += ref(scaled != scaledUnits.end() && id == scaled->second.first ? scaled->second.second : renumbered(id));
                    from = at + 1;
                    while (from < entity.text.size() && entity.text[from] >= '0' && entity.text[from] <= '9') {
                        ++from;
                    }
                }
                copy(entity.text.size());
                w.define(base + i, text);
            }
            // Its instances.
            for (const Instance& instance : component.instances) {
                const auto clean = [](double v) { return std::abs(v) < 1e-12 ? 0.0 : std::abs(v - 1.0) < 1e-15 ? 1.0 : std::abs(v + 1.0) < 1e-15 ? -1.0 : v; };
                const auto& m = instance.placement;
                const Id at = w.point(clean(m[3][0]), clean(m[3][1]), clean(m[3][2]));
                const Id axis = w.direction(clean(m[2][0]), clean(m[2][1]), clean(m[2][2]));
                const Id reference = w.direction(clean(m[0][0]), clean(m[0][1]), clean(m[0][2]));
                const Id target = w.add(std::format("AXIS2_PLACEMENT_3D('',{},{},{})", ref(at), ref(axis), ref(reference)));
                Folder& holder = folderAt(instance.folder);
                holder.items.push_back(target);
                for (const Source::Root& top : source.roots()) {
                    ++usage;
                    const std::string designator = instance.designator.empty() ? "$" : string(instance.designator);
                    const Id occurrence = w.add(std::format("NEXT_ASSEMBLY_USAGE_OCCURRENCE({},{},'',{},{},{})", string(std::format("NAUO{}", usage)),
                                                            string(instance.name), ref(holder.defined.definition), ref(renumbered(top.definition)), designator));
                    const Id occurrenceShape = w.add(std::format("PRODUCT_DEFINITION_SHAPE('','',{})", ref(occurrence)));
                    const Id transformation =
                        w.add(std::format("ITEM_DEFINED_TRANSFORMATION('','',{},{})", ref(origins.at(top.representation).placement), ref(target)));
                    const Id relationship =
                        w.add(std::format("(REPRESENTATION_RELATIONSHIP('','',{},{})REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION({})"
                                          "SHAPE_REPRESENTATION_RELATIONSHIP())",
                                          ref(renumbered(top.representation)), ref(holder.representation), ref(transformation)));
                    w.add(std::format("CONTEXT_DEPENDENT_SHAPE_REPRESENTATION({},{})", ref(relationship), ref(occurrenceShape)));
                }
            }
        }
        for (auto& [path, folder] : folders) {
            if (path.empty()) {
                std::ranges::copy(folder.items, std::back_inserter(rootItems));
                continue;
            }
            w.define(folder.representation, std::format("SHAPE_REPRESENTATION({},{},{})", string(folder.name), refs(folder.items), ref(context)));
        }
        w.define(rootRepresentation, std::format("SHAPE_REPRESENTATION({},{},{})", string(model.name), refs(rootItems), ref(context)));
        w.add(std::format("PRODUCT_RELATED_PRODUCT_CATEGORY('part',$,{})", refs(products)));

        std::string out = "ISO-10303-21;\nHEADER;\n";
        out += std::format("FILE_DESCRIPTION(({}),'2;1');\n", string("Printed circuit board"));
        out += std::format("FILE_NAME({},{},(''),(''),{},{},'');\n", string(model.fileName), string(model.timeStamp), string("libqicad"),
                           string("libqicad"));
        out += "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF { 1 0 10303 442 1 1 4 }'));\nENDSEC;\nDATA;\n";
        out += w.data();
        out += "ENDSEC;\nEND-ISO-10303-21;\n";
        return out;
    }

}  // namespace qicad::detail::step
