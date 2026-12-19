/// @file
/// Cutting a countersink's cone from a STEP part's shells (see StepCuts.hpp).
///
/// The work is done with the cone narrowing downward: a countersink from the
/// back is cut from the shell turned over (z to -z), and the pieces turned
/// back.  Every new point is made one with a vertex already within a little
/// more than the file's uncertainty of it, so that the edges the faces either
/// side of a cut find for themselves are the same edges; the faces the cut
/// leaves open are then closed by the cone's own faces (and the flat ones
/// where it stops), each found from the edges left with one face, and every
/// edge must end up with two, once each way, or the shell is left uncut.
#include "Detail/StepCuts.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <unordered_map>
#include <utility>
#include <variant>

namespace qicad::detail::step {

    namespace {

        using geo::BRep2d;
        using Curve = BRep2d::Edge;

        /// Heights and distances this close are the same: well inside the
        /// file's uncertainty (1e-6 mm), far outside rounding.
        constexpr double close = 1e-7;
        /// A new point this close to a vertex is that vertex: a little more
        /// than the 1.5e-6 within which StepFusion.cpp makes points one.
        constexpr double snap = 2e-6;
        /// How far out from a stretch of edge on the cone's circle a face is
        /// looked for, to tell which side of the edge it lies.
        constexpr double probe = 1e-5;

        constexpr double tau = 2.0 * std::numbers::pi;

        /// A vector in space.
        struct Vec3 {
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
        };

        double dot(const Vector2d& a, const Vector2d& b) { return a.x() * b.x() + a.y() * b.y(); }

        double cross(const Vector2d& a, const Vector2d& b) { return a.x() * b.y() - a.y() * b.x(); }

        /// A circular elliptical arc as the arc it is.
        Curve circular(const Curve& curve) {
            if (const auto* arc = std::get_if<geo::EllipseArc2d>(&curve); arc && std::abs(arc->radii.x() - arc->radii.y()) <= 1e-9) {
                return geo::Arc2d{arc->center, arc->radii.x(), arc->rotation + arc->start, arc->sweep};
            }
            return curve;
        }

        geo::Box2d boxOf(const Curve& curve) {
            return std::visit([](const auto& e) { return geo::Box2d{e.boundingBox()}; }, curve);
        }

        geo::Box2d joined(const geo::Box2d& a, const geo::Box2d& b) {
            return {Point2d(std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())),
                    Point2d(std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y()))};
        }

        /// How far `p` is from `box` (0 inside it).
        double distanceTo(const geo::Box2d& box, const Point2d& p) {
            const double dx = std::max({0.0, box.min().x() - p.x(), p.x() - box.max().x()});
            const double dy = std::max({0.0, box.min().y() - p.y(), p.y() - box.max().y()});
            return std::hypot(dx, dy);
        }

        /// The place along `arc` (0 at its start, 1 at its end) of the point at angle `angle`, which may lie off it.
        double placeOnArc(const geo::Arc2d& arc, double angle) {
            const double sweep = arc.sweep.radians();
            double turned = std::fmod(sweep >= 0.0 ? angle - arc.start.radians() : arc.start.radians() - angle, tau);
            if (turned < 0.0) {
                turned += tau;
            }
            return std::abs(sweep) > 0.0 ? turned / std::abs(sweep) : 2.0;
        }

        /// Whether `s` lies strictly inside an edge, clear of its ends.
        bool within(double s) { return s > 1e-12 && s < 1.0 - 1e-12; }

        /// Where `f` changes sign along `curve`, strictly inside it: found by
        /// sampling, then halving.
        template <class F>
        std::vector<double> rootsAlong(const Curve& curve, F f) {
            constexpr int samples = 128;
            std::vector<double> out;
            double s0 = 0.0;
            double f0 = f(BRep2d::pointAlong(curve, 0.0));
            for (int i = 1; i <= samples; ++i) {
                const double s1 = static_cast<double>(i) / samples;
                const double f1 = f(BRep2d::pointAlong(curve, s1));
                if ((f0 < 0.0) != (f1 < 0.0)) {
                    double low = s0;
                    double high = s1;
                    const bool negative = f0 < 0.0;
                    for (int k = 0; k < 64 && high - low > 1e-16; ++k) {
                        const double middle = (low + high) / 2.0;
                        ((f(BRep2d::pointAlong(curve, middle)) < 0.0) == negative ? low : high) = middle;
                    }
                    const double s = (low + high) / 2.0;
                    if (within(s)) {
                        out.push_back(s);
                    }
                }
                s0 = s1;
                f0 = f1;
            }
            return out;
        }

        /// Where `curve` crosses the circle of radius `r` round `c`.
        std::vector<double> circleCrossings(const Curve& given, const Point2d& c, double r) {
            const Curve curve = circular(given);
            std::vector<double> out;
            if (const auto* line = std::get_if<geo::Line2d>(&curve)) {
                const Vector2d d = line->end - line->start;
                const Vector2d w = line->start - c;
                const double a = dot(d, d);
                const double b = 2.0 * dot(d, w);
                const double k = dot(w, w) - r * r;
                const double discriminant = b * b - 4.0 * a * k;
                // Touching the circle, or as near as makes no difference: where it touches.
                const double foot = a > 0.0 ? -b / (2.0 * a) : 0.0;
                if (a > 0.0 && std::abs((line->start + d * foot - c).magnitude() - r) <= close) {
                    if (within(foot)) {
                        out.push_back(foot);
                    }
                } else if (a > 0.0 && discriminant > 0.0) {
                    const double root = std::sqrt(discriminant);
                    for (const double s : {(-b - root) / (2.0 * a), (-b + root) / (2.0 * a)}) {
                        if (within(s)) {
                            out.push_back(s);
                        }
                    }
                }
            } else if (const auto* arc = std::get_if<geo::Arc2d>(&curve)) {
                const Vector2d u = c - arc->center;
                const double d = u.magnitude();
                const double big = arc->radius;
                if (d > close) {
                    const double x = (d * d + big * big - r * r) / (2.0 * d);
                    const double y2 = big * big - x * x;
                    if (std::abs(d - (big + r)) <= close || std::abs(d - std::abs(big - r)) <= close) {
                        // Touching the circle: where it touches.
                        const Vector2d p = u * ((x >= 0.0 ? big : -big) / d);
                        const double s = placeOnArc(*arc, std::atan2(p.y(), p.x()));
                        if (within(s)) {
                            out.push_back(s);
                        }
                    } else if (y2 > 0.0) {
                        const double y = std::sqrt(y2);
                        const Vector2d along = u * (1.0 / d);
                        const Vector2d across(-along.y(), along.x());
                        for (const double side : {-1.0, 1.0}) {
                            const Vector2d p = along * x + across * (side * y);
                            const double s = placeOnArc(*arc, std::atan2(p.y(), p.x()));
                            if (within(s)) {
                                out.push_back(s);
                            }
                        }
                    }
                }
            } else {
                out = rootsAlong(curve, [&](const Point2d& p) { return (p - c).magnitude() - r; });
            }
            std::ranges::sort(out);
            return out;
        }

        /// Where `curve` crosses the line through `c` parallel to x.
        std::vector<double> axisCrossings(const Curve& given, const Point2d& c) {
            const Curve curve = circular(given);
            std::vector<double> out;
            if (const auto* line = std::get_if<geo::Line2d>(&curve)) {
                const double dy = line->end.y() - line->start.y();
                if (dy != 0.0) {
                    const double s = (c.y() - line->start.y()) / dy;
                    if (within(s)) {
                        out.push_back(s);
                    }
                }
            } else if (const auto* arc = std::get_if<geo::Arc2d>(&curve)) {
                const double v = (c.y() - arc->center.y()) / arc->radius;
                if (std::abs(v) < 1.0) {
                    const double first = std::asin(v);
                    for (const double angle : {first, std::numbers::pi - first}) {
                        const double s = placeOnArc(*arc, angle);
                        if (within(s)) {
                            out.push_back(s);
                        }
                    }
                }
            } else {
                out = rootsAlong(curve, [&](const Point2d& p) { return p.y() - c.y(); });
            }
            std::ranges::sort(out);
            return out;
        }

        /// The angle from `a` round to `b`, between -π and π.
        double angleBetween(const Vector2d& a, const Vector2d& b) { return std::atan2(cross(a, b), dot(a, b)); }

        double turnBetween(const Curve& curve, const Point2d& m, double s0, double s1, const Point2d& p0, const Point2d& p1, int depth) {
            const double angle = angleBetween(p0 - m, p1 - m);
            if ((depth >= 4 && std::abs(angle) < 0.2) || depth > 40) {
                return angle;
            }
            const double middle = (s0 + s1) / 2.0;
            const Point2d pm = BRep2d::pointAlong(curve, middle);
            return turnBetween(curve, m, s0, middle, p0, pm, depth + 1) + turnBetween(curve, m, middle, s1, pm, p1, depth + 1);
        }

        /// How far `curve` turns round `m`, seen from it, in radians.
        double turnOf(const Curve& curve, const Point2d& m) {
            if (const auto* line = std::get_if<geo::Line2d>(&curve)) {
                return angleBetween(line->start - m, line->end - m);
            }
            return turnBetween(curve, m, 0.0, 1.0, BRep2d::startPoint(curve), BRep2d::endPoint(curve), 0);
        }

        /// How many times `curves`, closed loops between them, wind round `m`.
        int windingOf(const std::vector<Curve>& curves, const Point2d& m) {
            double turned = 0.0;
            for (const Curve& curve : curves) {
                turned += turnOf(curve, m);
            }
            return static_cast<int>(std::lround(turned / tau));
        }

        /// The countersink in the frame where it narrows downward.
        struct Sink {
            Point2d centre;
            double face = 0.0;
            double radius = 0.0;
            double slope = 1.0;
            double deep = 0.0;
            /// Its radius where it stops: 0 at its point.
            double end = 0.0;

            /// Its radius at height `z`.
            [[nodiscard]] double rho(double z) const { return radius - (face - z) * slope; }
            /// The height at which its radius is `r`.
            [[nodiscard]] double zeta(double r) const { return face - (radius - r) / slope; }
            [[nodiscard]] double from(const Point2d& p) const { return (p - centre).magnitude(); }
            [[nodiscard]] Cone cone() const { return Cone{centre, face - radius / slope, 1.0 / slope, radius}; }
            /// The height its edge reaches at distance `d` from its axis: where
            /// its cone does, but not below where it stops; none beyond its face.
            [[nodiscard]] double reach(double d) const { return d >= radius ? std::numeric_limits<double>::infinity() : std::max(zeta(d), deep); }
        };

        Cone mirroredCone(Cone cone) {
            cone.apex = -cone.apex;
            cone.gradient = -cone.gradient;
            return cone;
        }

        /// `shell` turned over, z to -z, its loops turned to run anticlockwise
        /// seen from outside again.
        Shell mirrored(const Shell& shell) {
            Shell out = shell;
            for (Shell::Vertex& v : out.vertices) {
                v.z = -v.z;
            }
            for (Shell::Edge& e : out.edges) {
                if (e.cone) {
                    e.cone = mirroredCone(*e.cone);
                }
            }
            for (Shell::Face& f : out.faces) {
                const double bottom = f.bottom;
                f.bottom = -f.top;
                f.top = -bottom;
                if (f.cone) {
                    f.cone = mirroredCone(*f.cone);
                } else if (!f.side) {
                    f.up = !f.up;
                }
                for (auto& loop : f.loops) {
                    std::ranges::reverse(loop);
                    for (Shell::Use& use : loop) {
                        use.forward = !use.forward;
                    }
                }
            }
            return out;
        }

        /// Cuts one shell.
        class Cutter {
        public:
            Cutter(const Shell& shell, const Sink& sink) : _a(shell), _s(sink) {}

            std::optional<std::vector<Shell>> run() {
                _vertices = _a.vertices;
                for (std::size_t v = 0; v < _vertices.size(); ++v) {
                    _grid[cellKey(_vertices[v].at, _vertices[v].z)].push_back(v);
                }
                // The shell's edges first, as they are; their pieces after.
                _edges = _a.edges;
                _onCone.assign(_edges.size(), false);
                _onDeep.assign(_edges.size(), false);
                _pieces.resize(_a.edges.size());
                for (std::size_t i = 0; i < _a.edges.size(); ++i) {
                    split(i);
                }
                for (const Shell::Face& face : _a.faces) {
                    if (face.side) {
                        sideFace(face);
                    } else if (face.cone) {
                        oldCone(face);
                    }
                }
                levels();
                for (const Shell::Face& face : _a.faces) {
                    if (!face.side && !face.cone) {
                        flatFace(face);
                    }
                }
                if (!_failed) {
                    closing();
                }
                if (_failed) {
                    return std::nullopt;
                }
                return assembled();
            }

        private:
            /// A stretch of one of the shell's edges, from `from` to `to` along
            /// it, and the edge made of it.
            struct Piece {
                double from = 0.0;
                double to = 1.0;
                std::size_t edge = 0;
            };

            /// An edge as a loop runs it.
            struct Directed {
                std::size_t edge = 0;
                bool forward = true;
            };

            /// A circle the cone has at a height where faces may meet it.
            struct Level {
                double z = 0.0;
                double r = 0.0;
                bool deep = false;
                /// Its arcs, anticlockwise, from vertex to vertex, and their edges once made.
                struct Arc {
                    double from = 0.0;
                    double to = 0.0;
                    std::size_t start = 0;
                    std::size_t end = 0;
                    std::optional<std::size_t> edge;
                };
                std::vector<Arc> arcs;
            };

            // --- vertices and edges -----------------------------------------------------

            static std::uint64_t cellKey(const Point2d& p, double z) { return cellKey(cellOf(p.x()), cellOf(p.y()), cellOf(z)); }

            static std::int64_t cellOf(double v) { return static_cast<std::int64_t>(std::floor(v / (4.0 * snap))); }

            static std::uint64_t cellKey(std::int64_t x, std::int64_t y, std::int64_t z) {
                std::uint64_t h = static_cast<std::uint64_t>(x) * 0x9E3779B97F4A7C15ull;
                h ^= static_cast<std::uint64_t>(y) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
                h ^= static_cast<std::uint64_t>(z) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
                return h;
            }

            /// The vertex at `p`, `z`: one already within `snap` of it, else a new one.
            std::size_t vertexAt(const Point2d& p, double z) {
                const std::int64_t cx = cellOf(p.x());
                const std::int64_t cy = cellOf(p.y());
                const std::int64_t cz = cellOf(z);
                std::optional<std::size_t> best;
                double nearest = snap;
                for (std::int64_t i = -1; i <= 1; ++i) {
                    for (std::int64_t j = -1; j <= 1; ++j) {
                        for (std::int64_t k = -1; k <= 1; ++k) {
                            const auto found = _grid.find(cellKey(cx + i, cy + j, cz + k));
                            if (found == _grid.end()) {
                                continue;
                            }
                            for (const std::size_t v : found->second) {
                                const double d = std::hypot(_vertices[v].at.x() - p.x(), _vertices[v].at.y() - p.y(), _vertices[v].z - z);
                                if (d <= nearest) {
                                    nearest = d;
                                    best = v;
                                }
                            }
                        }
                    }
                }
                if (best) {
                    return *best;
                }
                _vertices.push_back({p, z});
                _grid[cellKey(p, z)].push_back(_vertices.size() - 1);
                return _vertices.size() - 1;
            }

            std::size_t addEdge(Shell::Edge edge, bool onCone, bool onDeep) {
                _edges.push_back(std::move(edge));
                _onCone.push_back(onCone);
                _onDeep.push_back(onDeep);
                return _edges.size() - 1;
            }

            /// Whether an edge of the shell lies flat at its vertices' height.
            static bool flat(const Shell::Edge& e) { return e.curve.has_value() && !e.cone; }

            /// Whether an edge of the shell runs straight up or down.
            bool riser(const Shell::Edge& e) const {
                return !e.curve && (_a.vertices[e.start].at - _a.vertices[e.end].at).magnitude() <= close;
            }

            /// The radius of the disc the cone takes from what lies flat at `z`,
            /// as an edge sees it (both sides of the height where it stops).
            std::optional<double> splitRadius(double z) const {
                if (std::abs(z - _s.deep) <= close) {
                    return _s.end > close ? std::optional(_s.end) : std::nullopt;
                }
                if (z > _s.deep && z <= _s.face + close) {
                    return std::min(_s.rho(z), _s.radius);
                }
                return std::nullopt;
            }

            /// The radius of the disc a flat face at `z` loses: below it, nothing
            /// where the cone stops.
            std::optional<double> discRadius(double z, bool up) const {
                if (std::abs(z - _s.deep) <= close) {
                    return up ? std::nullopt : splitRadius(z);
                }
                return splitRadius(z);
            }

            /// Whether `curve` is an arc round the cone's axis of radius `r`.
            bool onCircle(const Curve& curve, double r) const {
                const Curve round = circular(curve);
                const auto* arc = std::get_if<geo::Arc2d>(&round);
                return arc && (arc->center - _s.centre).magnitude() <= close && std::abs(arc->radius - r) <= close;
            }

            /// Whether `curve` is an arc round the cone's axis.
            bool concentric(const Curve& curve) const {
                const Curve round = circular(curve);
                const auto* arc = std::get_if<geo::Arc2d>(&round);
                return arc && (arc->center - _s.centre).magnitude() <= close;
            }

            /// Cuts edge `i` of the shell where the cone meets it: a flat one where
            /// it crosses the cone's circle at its height (or, lying on that circle,
            /// at the line through its axis), one up a side where the cone reaches it.
            void split(std::size_t i) {
                const Shell::Edge& e = _a.edges[i];
                _pieces[i] = {Piece{0.0, 1.0, i}};
                const Shell::Vertex& a = _a.vertices[e.start];
                const Shell::Vertex& b = _a.vertices[e.end];
                if (flat(e)) {
                    const double z = a.z;
                    const auto r = splitRadius(z);
                    if (!r) {
                        return;
                    }
                    const bool deepLevel = std::abs(z - _s.deep) <= close;
                    _onDeep[i] = deepLevel;
                    if (distanceTo(boxOf(*e.curve), _s.centre) >= *r + close) {
                        return;
                    }
                    const bool lying = onCircle(*e.curve, *r);
                    _onCone[i] = lying;
                    const std::vector<double> at = lying ? axisCrossings(*e.curve, _s.centre) : circleCrossings(*e.curve, _s.centre, *r);
                    if (at.empty()) {
                        return;
                    }
                    std::vector<double> stops = {0.0};
                    stops.insert(stops.end(), at.begin(), at.end());
                    stops.push_back(1.0);
                    std::vector<std::size_t> corners;
                    for (const double s : stops) {
                        corners.push_back(s == 0.0 ? e.start : s == 1.0 ? e.end : vertexAt(BRep2d::pointAlong(*e.curve, s), z));
                    }
                    _pieces[i].clear();
                    for (std::size_t k = 0; k + 1 < stops.size(); ++k) {
                        if (corners[k] == corners[k + 1]) {
                            continue;
                        }
                        const std::size_t made = addEdge({corners[k], corners[k + 1], BRep2d::part(*e.curve, stops[k], stops[k + 1]), std::nullopt}, lying, deepLevel);
                        _pieces[i].push_back({stops[k], stops[k + 1], made});
                    }
                    return;
                }
                if (riser(e)) {
                    const double d = _s.from(a.at);
                    const double low = std::min(a.z, b.z);
                    const double high = std::max(a.z, b.z);
                    if (d >= _s.radius - close || high <= _s.deep + close || low >= _s.face - close) {
                        return;
                    }
                    if (high > _s.face + close) {
                        _failed = true;  // up past the face inside the cone: the prisms should have no such thing
                        return;
                    }
                    const double cut = _s.reach(d);
                    if (cut > low + close && cut < high - close) {
                        const std::size_t middle = vertexAt(a.at, cut);
                        const double place = (cut - a.z) / (b.z - a.z);
                        _pieces[i] = {Piece{0.0, place, addEdge({e.start, middle, std::nullopt, std::nullopt}, false, false)},
                                      Piece{place, 1.0, addEdge({middle, e.end, std::nullopt, std::nullopt}, false, false)}};
                    }
                    return;
                }
                // An edge of an earlier cut: left alone, so long as this one stays clear of it.
                if (reachable(e)) {
                    _failed = true;
                }
            }

            /// Whether an edge an earlier cut made comes near enough to this cone to meet it.
            bool reachable(const Shell::Edge& e) const {
                const Shell::Vertex& a = _a.vertices[e.start];
                const Shell::Vertex& b = _a.vertices[e.end];
                geo::Box2d box{Point2d(std::min(a.at.x(), b.at.x()), std::min(a.at.y(), b.at.y())), Point2d(std::max(a.at.x(), b.at.x()), std::max(a.at.y(), b.at.y()))};
                double low = std::min(a.z, b.z);
                const double high = std::max(a.z, b.z);
                if (e.curve) {
                    box = joined(box, boxOf(*e.curve));
                    if (e.cone) {
                        // A hyperbola dips below its ends.
                        const double s = BRep2d::placeNearest(*e.curve, e.cone->centre);
                        low = std::min(low, e.cone->apex + e.cone->gradient * (BRep2d::pointAlong(*e.curve, s) - e.cone->centre).magnitude());
                    }
                }
                return distanceTo(box, _s.centre) < _s.radius + close && high > _s.deep - close && low < _s.face + close;
            }

            /// The pieces of the shell's edge `i` as a loop runs it.
            std::vector<Directed> piecesAlong(std::size_t i, bool forward) const {
                std::vector<Directed> out;
                for (const Piece& piece : _pieces[i]) {
                    out.push_back({piece.edge, forward});
                }
                if (!forward) {
                    std::ranges::reverse(out);
                }
                return out;
            }

            // --- geometry of the edges made -----------------------------------------

            const Shell::Vertex& fromOf(const Directed& d) const { return _vertices[d.forward ? _edges[d.edge].start : _edges[d.edge].end]; }

            std::size_t fromIndex(const Directed& d) const { return d.forward ? _edges[d.edge].start : _edges[d.edge].end; }

            std::size_t toIndex(const Directed& d) const { return d.forward ? _edges[d.edge].end : _edges[d.edge].start; }

            /// Which way edge `e` runs at its start or its end.
            Vec3 tangentOf(const Shell::Edge& e, bool atEnd) const {
                if (e.curve) {
                    const double s = atEnd ? 1.0 : 0.0;
                    const Vector2d d = BRep2d::runningAt(*e.curve, s);
                    double dz = 0.0;
                    if (e.cone) {
                        const Vector2d r = BRep2d::pointAlong(*e.curve, s) - e.cone->centre;
                        const double length = r.magnitude();
                        dz = length > 0.0 ? e.cone->gradient * dot(r, d) / length : 0.0;
                    }
                    return {d.x(), d.y(), dz};
                }
                const Shell::Vertex& a = _vertices[e.start];
                const Shell::Vertex& b = _vertices[e.end];
                return {b.at.x() - a.at.x(), b.at.y() - a.at.y(), b.z - a.z};
            }

            /// Which way a loop leaves along `d`, and arrives at its end.
            Vec3 leaving(const Directed& d) const {
                const Vec3 t = tangentOf(_edges[d.edge], !d.forward);
                return d.forward ? t : Vec3{-t.x, -t.y, -t.z};
            }

            Vec3 arriving(const Directed& d) const {
                const Vec3 t = tangentOf(_edges[d.edge], d.forward);
                return d.forward ? t : Vec3{-t.x, -t.y, -t.z};
            }

            /// From the vertex at its end (`atEnd`) or its start, as a loop runs
            /// it, to a point a little way along `d`.
            Vec3 chordOf(const Directed& d, bool atEnd) const {
                const Shell::Edge& e = _edges[d.edge];
                // At the edge's own end, or its start.
                const bool fromEnd = atEnd == d.forward;
                const Shell::Vertex& v = _vertices[fromEnd ? e.end : e.start];
                constexpr double little = 1e-3;
                if (e.curve) {
                    const Point2d p = BRep2d::pointAlong(*e.curve, fromEnd ? 1.0 - little : little);
                    const double z = e.cone ? e.cone->apex + e.cone->gradient * (p - e.cone->centre).magnitude() : v.z;
                    return {p.x() - v.at.x(), p.y() - v.at.y(), z - v.z};
                }
                const Shell::Vertex& w = _vertices[fromEnd ? e.start : e.end];
                return {(w.at.x() - v.at.x()) * little, (w.at.y() - v.at.y()) * little, (w.z - v.z) * little};
            }

            /// The curve `d` runs along, seen from above.
            Curve planOf(const Directed& d) const {
                const Shell::Edge& e = _edges[d.edge];
                if (e.curve) {
                    return d.forward ? *e.curve : BRep2d::reversed(*e.curve);
                }
                return geo::Line2d{fromOf(d).at, _vertices[toIndex(d)].at};
            }

            // --- loops and faces -----------------------------------------------------

            using Project = std::function<Vector2d(std::size_t, const Vec3&)>;

            /// `edges` joined into loops, each turning, where more than one edge
            /// leaves a vertex, as tightly as it can while keeping its face on its
            /// left as `project` sees it there.
            std::optional<std::vector<std::vector<Directed>>> loopsOf(const std::vector<Directed>& edges, const Project& project) const {
                std::unordered_map<std::size_t, std::vector<std::size_t>> leavingFrom;
                for (std::size_t k = 0; k < edges.size(); ++k) {
                    leavingFrom[fromIndex(edges[k])].push_back(k);
                }
                std::vector<bool> used(edges.size(), false);
                std::vector<std::vector<Directed>> out;
                for (std::size_t first = 0; first < edges.size(); ++first) {
                    if (used[first]) {
                        continue;
                    }
                    std::vector<Directed> loop = {edges[first]};
                    used[first] = true;
                    const std::size_t home = fromIndex(edges[first]);
                    std::size_t at = toIndex(edges[first]);
                    Vec3 in = arriving(edges[first]);
                    std::size_t guard = 0;
                    while (at != home) {
                        if (++guard > edges.size()) {
                            return std::nullopt;
                        }
                        // Which way each edge leaves, and, to tell apart edges leaving
                        // the same way (touching), which way it bends.
                        const Vector2d back = project(at, Vec3{-in.x, -in.y, -in.z});
                        const Vector2d backChord = project(at, chordOf(loop.back(), true));
                        const auto turnFrom = [](const Vector2d& from, const Vector2d& to) {
                            double turn = std::fmod(std::atan2(from.y(), from.x()) - std::atan2(to.y(), to.x()), tau);
                            if (turn < 0.0) {
                                turn += tau;
                            }
                            return turn <= 1e-12 ? tau : turn;
                        };
                        std::optional<std::size_t> next;
                        double bestTurn = 0.0;
                        double bestBend = 0.0;
                        for (const std::size_t k : leavingFrom[at]) {
                            if (used[k]) {
                                continue;
                            }
                            const double bend = turnFrom(backChord, project(at, chordOf(edges[k], false)));
                            double turn = turnFrom(back, project(at, leaving(edges[k])));
                            if (turn <= 1e-7 || turn >= tau - 1e-7) {
                                turn = bend < std::numbers::pi ? 0.0 : tau;
                            }
                            if (!next || turn < bestTurn - 1e-7 || (turn <= bestTurn + 1e-7 && bend < bestBend)) {
                                bestTurn = turn;
                                bestBend = bend;
                                next = k;
                            }
                        }
                        if (!next) {
                            return std::nullopt;
                        }
                        used[*next] = true;
                        loop.push_back(edges[*next]);
                        at = toIndex(edges[*next]);
                        in = arriving(edges[*next]);
                    }
                    out.push_back(std::move(loop));
                }
                return out;
            }

            /// Loops of a face seen from above (from below when `below`), each
            /// outer one with the holes inside it: none if some loop is no area,
            /// or a hole lies in none.
            std::optional<std::vector<std::vector<std::vector<Directed>>>> grouped(std::vector<std::vector<Directed>> loops, bool below) const {
                struct Shape {
                    BRep2d::Loop plan;
                    double area = 0.0;
                };
                std::vector<Shape> shapes;
                for (const auto& loop : loops) {
                    Shape shape;
                    for (const Directed& d : loop) {
                        shape.plan.edges.push_back(planOf(d));
                    }
                    shape.area = shape.plan.signedArea() * (below ? -1.0 : 1.0);
                    if (std::abs(shape.area) <= 1e-14) {
                        return std::nullopt;
                    }
                    shapes.push_back(std::move(shape));
                }
                std::vector<std::size_t> outers;
                for (std::size_t k = 0; k < shapes.size(); ++k) {
                    if (shapes[k].area > 0.0) {
                        outers.push_back(k);
                    }
                }
                std::vector<std::vector<std::vector<Directed>>> out;
                std::map<std::size_t, std::size_t> faceOf;
                for (const std::size_t k : outers) {
                    faceOf[k] = out.size();
                    out.push_back({loops[k]});
                }
                for (std::size_t k = 0; k < shapes.size(); ++k) {
                    if (shapes[k].area > 0.0) {
                        continue;
                    }
                    const Point2d p = BRep2d::pointAlong(shapes[k].plan.edges.front(), 0.5);
                    std::optional<std::size_t> host;
                    for (const std::size_t o : outers) {
                        if ((!host || shapes[o].area < shapes[*host].area) && BRep2d{{shapes[o].plan}}.windingAt(p) != 0) {
                            host = o;
                        }
                    }
                    if (!host) {
                        return std::nullopt;
                    }
                    out[faceOf[*host]].push_back(loops[k]);
                }
                return out;
            }

            void addFace(Shell::Face face, const std::vector<std::vector<Directed>>& loops) {
                face.loops.clear();
                for (const auto& loop : loops) {
                    std::vector<Shell::Use> uses;
                    for (const Directed& d : loop) {
                        uses.push_back({d.edge, d.forward});
                    }
                    face.loops.push_back(std::move(uses));
                }
                _faces.push_back(std::move(face));
            }

            /// `face` as it is, but on its edges' pieces.
            void kept(const Shell::Face& face) {
                std::vector<std::vector<Directed>> loops;
                for (const auto& loop : face.loops) {
                    std::vector<Directed> uses;
                    for (const Shell::Use& use : loop) {
                        for (const Directed& d : piecesAlong(use.edge, use.forward)) {
                            uses.push_back(d);
                        }
                    }
                    loops.push_back(std::move(uses));
                }
                addFace(face, loops);
            }

            // --- the shell's faces ---------------------------------------------------------

            /// A face an earlier cut made: kept, so long as this one stays clear of it.
            void oldCone(const Shell::Face& face) {
                for (const auto& loop : face.loops) {
                    for (const Shell::Use& use : loop) {
                        if (_pieces[use.edge].size() != 1 || reachable(_a.edges[use.edge])) {
                            _failed = true;
                            return;
                        }
                    }
                }
                kept(face);
            }

            /// A side: what lies below the cone, as it crosses the side from its
            /// bottom up to its top, and below where it stops.
            void sideFace(const Shell::Face& face) {
                const Curve e = circular(*face.side);
                const double b = face.bottom;
                const double t = face.top;
                const double topRadius = _s.rho(std::min(t, _s.face));
                if (t <= _s.deep + close || b >= _s.face - close || distanceTo(boxOf(e), _s.centre) >= topRadius - close ||
                    _s.from(BRep2d::pointAlong(e, BRep2d::placeNearest(e, _s.centre))) >= topRadius - close) {
                    kept(face);
                    return;
                }
                if (t > _s.face + close) {
                    _failed = true;  // up past the face inside the cone
                    return;
                }
                // Where the cone's edge on the side changes: crossing the bottom,
                // the top, or where it stops; or the line through its axis.
                const double bottomRadius = b > _s.deep + close ? _s.rho(b) : std::abs(b - _s.deep) <= close ? _s.end : -1.0;
                std::vector<double> stops = {0.0, 1.0};
                const auto add = [&](const std::vector<double>& more) { stops.insert(stops.end(), more.begin(), more.end()); };
                if (bottomRadius > close) {
                    add(circleCrossings(e, _s.centre, bottomRadius));
                }
                add(circleCrossings(e, _s.centre, topRadius));
                if (_s.end > close && _s.deep > b + close && _s.deep < t - close) {
                    add(circleCrossings(e, _s.centre, _s.end));
                }
                add(axisCrossings(e, _s.centre));
                if (const auto* line = std::get_if<geo::Line2d>(&e)) {
                    // Through the axis: where it passes, the cone's edge turns.
                    const Vector2d d = line->end - line->start;
                    const double length2 = dot(d, d);
                    const double s = length2 > 0.0 ? dot(_s.centre - line->start, d) / length2 : 0.0;
                    if (within(s) && (line->start + d * s - _s.centre).magnitude() <= close) {
                        stops.push_back(s);
                    }
                }
                std::ranges::sort(stops);
                stops.erase(std::unique(stops.begin(), stops.end(), [](double x, double y) { return y - x < 1e-12; }), stops.end());
                if (stops.back() < 1.0) {
                    stops.back() = 1.0;
                }
                // Each stretch between: gone, whole, or up to the cone or to where it stops.
                enum class Kind { Gone, Whole, Cone, Deep };
                std::vector<Kind> kinds;
                for (std::size_t k = 0; k + 1 < stops.size(); ++k) {
                    const double d = _s.from(BRep2d::pointAlong(e, (stops[k] + stops[k + 1]) / 2.0));
                    const double reach = _s.reach(d);
                    kinds.push_back(reach <= b + close ? Kind::Gone : reach >= t - close ? Kind::Whole : _s.zeta(d) > _s.deep ? Kind::Cone : Kind::Deep);
                }
                // The corners of the face, where its edges up its ends stand.
                std::optional<Point2d> startCorner;
                std::optional<Point2d> endCorner;
                const Point2d first = BRep2d::startPoint(e);
                const Point2d last = BRep2d::endPoint(e);
                for (const auto& loop : face.loops) {
                    for (const Shell::Use& use : loop) {
                        for (const std::size_t v : {_a.edges[use.edge].start, _a.edges[use.edge].end}) {
                            const Point2d& p = _a.vertices[v].at;
                            if ((p - first).magnitude() < 10.0 * snap && (!startCorner || (p - first).magnitude() < (*startCorner - first).magnitude())) {
                                startCorner = p;
                            }
                            if ((p - last).magnitude() < 10.0 * snap && (!endCorner || (p - last).magnitude() < (*endCorner - last).magnitude())) {
                                endCorner = p;
                            }
                        }
                    }
                }
                const auto pointAt = [&](double s) { return s == 0.0 && startCorner ? *startCorner : s == 1.0 && endCorner ? *endCorner : BRep2d::pointAlong(e, s); };
                const bool round = concentric(e);
                std::vector<Directed> edges;
                // The shell's edges, as much of each as is left.
                for (const auto& loop : face.loops) {
                    for (const Shell::Use& use : loop) {
                        const Shell::Edge& given = _a.edges[use.edge];
                        for (const Directed& d : piecesAlong(use.edge, use.forward)) {
                            const Shell::Edge& piece = _edges[d.edge];
                            bool keep = true;
                            if (flat(given)) {
                                // Along the bottom, the loop runs the side's way; along the top, back.
                                const double z = _vertices[piece.start].z;
                                const Point2d m = BRep2d::pointAlong(*piece.curve, 0.5);
                                const double way = dot(BRep2d::runningAt(*piece.curve, 0.5), BRep2d::runningAt(e, BRep2d::placeNearest(e, m)));
                                const bool bottom = (way > 0.0) == d.forward;
                                if (std::abs(z - b) > close && std::abs(z - t) > close) {
                                    // An earlier cut's edge: kept, so long as it is below this cut, all along it.
                                    for (const double f : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                                        if (!bottom || !(_s.reach(_s.from(BRep2d::pointAlong(*piece.curve, f))) > z + close)) {
                                            _failed = true;
                                            return;
                                        }
                                    }
                                }
                                const double reach = _s.reach(_s.from(m));
                                keep = bottom ? reach > z + close : reach > z - close;
                            } else if (riser(given)) {
                                const Shell::Vertex& p = _vertices[piece.start];
                                const Shell::Vertex& q = _vertices[piece.end];
                                const double zm = (p.z + q.z) / 2.0;
                                keep = !(zm > _s.reach(_s.from(p.at)) && zm < _s.face + close);
                            } else if (given.cone && !reachable(given)) {
                                // An earlier cut's edge across the side, which this cut stays clear of.
                                keep = true;
                            } else {
                                _failed = true;
                                return;
                            }
                            if (keep) {
                                edges.push_back(d);
                            }
                        }
                    }
                }
                // How much of the side the face spans: an earlier cut across it
                // may have left it in pieces, each with the whole side's curve.
                double spanFrom = 0.0;
                double spanTo = 1.0;
                if ((first - last).magnitude() > close) {
                    spanFrom = 1.0;
                    spanTo = 0.0;
                    for (const auto& loop : face.loops) {
                        for (const Shell::Use& use : loop) {
                            for (const std::size_t v : {_a.edges[use.edge].start, _a.edges[use.edge].end}) {
                                const double s = BRep2d::placeNearest(e, _a.vertices[v].at);
                                spanFrom = std::min(spanFrom, s);
                                spanTo = std::max(spanTo, s);
                            }
                        }
                    }
                }
                // The new edges along the top of what is left, run back.
                const Cone cone = _s.cone();
                for (std::size_t k = 0; k < kinds.size(); ++k) {
                    if (kinds[k] != Kind::Cone && kinds[k] != Kind::Deep) {
                        continue;
                    }
                    if (stops[k + 1] <= spanFrom + 1e-9 || stops[k] >= spanTo - 1e-9) {
                        continue;  // on another piece of the side
                    }
                    if (stops[k] < spanFrom - 1e-9 || stops[k + 1] > spanTo + 1e-9) {
                        _failed = true;  // across the end of this piece, where an earlier cut meets this one
                        return;
                    }
                    const Point2d p0 = pointAt(stops[k]);
                    const Point2d p1 = pointAt(stops[k + 1]);
                    const Curve along = BRep2d::part(e, stops[k], stops[k + 1]);
                    std::size_t made = 0;
                    if (kinds[k] == Kind::Deep) {
                        const std::size_t a = vertexAt(p0, _s.deep);
                        const std::size_t c = vertexAt(p1, _s.deep);
                        made = addEdge({a, c, along, std::nullopt}, false, true);
                    } else if (round) {
                        const double z = _s.zeta(_s.from(BRep2d::pointAlong(e, (stops[k] + stops[k + 1]) / 2.0)));
                        made = addEdge({vertexAt(p0, z), vertexAt(p1, z), along, std::nullopt}, true, false);
                    } else {
                        made = addEdge({vertexAt(p0, _s.zeta(_s.from(p0))), vertexAt(p1, _s.zeta(_s.from(p1))), along, cone}, true, false);
                    }
                    if (_edges[made].start == _edges[made].end) {
                        continue;
                    }
                    edges.push_back({made, false});
                }
                if (edges.empty()) {
                    return;
                }
                const auto loops = loopsOf(edges, [&](std::size_t v, const Vec3& d) {
                    const double s = BRep2d::placeNearest(e, _vertices[v].at);
                    Vector2d along = BRep2d::runningAt(e, s);
                    const double length = along.magnitude();
                    along = length > 0.0 ? along * (1.0 / length) : Vector2d(1.0, 0.0);
                    return Vector2d(d.x * along.x() + d.y * along.y(), d.z);
                });
                if (!loops) {
                    _failed = true;
                    return;
                }
                for (const auto& loop : *loops) {
                    addFace(face, {loop});
                }
            }

            /// The circles where faces may meet the cone: each flat face's height
            /// within it, and where it stops; each cut into arcs at every vertex on
            /// it and at the line through its axis.
            void levels() {
                std::vector<double> heights;
                for (const Shell::Face& face : _a.faces) {
                    if (!face.side && !face.cone && (splitRadius(face.bottom))) {
                        heights.push_back(face.bottom);
                    }
                }
                if (_s.end > close) {
                    heights.push_back(_s.deep);
                }
                std::ranges::sort(heights);
                heights.erase(std::unique(heights.begin(), heights.end(), [](double x, double y) { return y - x <= close; }), heights.end());
                for (const double z : heights) {
                    const auto r = splitRadius(z);
                    if (!r || *r <= close) {
                        continue;
                    }
                    Level level;
                    level.z = z;
                    level.r = *r;
                    level.deep = std::abs(z - _s.deep) <= close;
                    vertexAt(_s.centre + Vector2d(*r, 0.0), z);
                    vertexAt(_s.centre - Vector2d(*r, 0.0), z);
                    std::vector<std::pair<double, std::size_t>> around;
                    for (std::size_t v = 0; v < _vertices.size(); ++v) {
                        const Shell::Vertex& p = _vertices[v];
                        if (std::abs(p.z - z) <= close && std::abs(_s.from(p.at) - *r) <= 2.0 * snap) {
                            double angle = std::atan2(p.at.y() - _s.centre.y(), p.at.x() - _s.centre.x());
                            if (angle < 0.0) {
                                angle += tau;
                            }
                            around.emplace_back(angle, v);
                        }
                    }
                    std::ranges::sort(around);
                    for (std::size_t k = 0; k < around.size(); ++k) {
                        const auto& [from, start] = around[k];
                        const auto& [toAngle, end] = around[(k + 1) % around.size()];
                        const double to = k + 1 == around.size() ? toAngle + tau : toAngle;
                        if (start == end || to - from <= 1e-12) {
                            continue;
                        }
                        level.arcs.push_back({from, to, start, end, std::nullopt});
                    }
                    _levels.push_back(std::move(level));
                }
            }

            Level* levelAt(double z) {
                for (Level& level : _levels) {
                    if (std::abs(level.z - z) <= close) {
                        return &level;
                    }
                }
                return nullptr;
            }

            std::size_t arcEdge(Level& level, Level::Arc& arc) {
                if (!arc.edge) {
                    arc.edge = addEdge({arc.start, arc.end, geo::Arc2d{_s.centre, level.r, geo::Angled::radians(arc.from), geo::Angled::radians(arc.to - arc.from)}, std::nullopt},
                                       true, level.deep);
                }
                return *arc.edge;
            }

            static Point2d middleOf(const Sink& s, const Level& level, const Level::Arc& arc) {
                const double angle = (arc.from + arc.to) / 2.0;
                return s.centre + Vector2d(std::cos(angle), std::sin(angle)) * level.r;
            }

            /// A flat face: less the disc the cone has at its height.
            void flatFace(const Shell::Face& face) {
                const double z = face.bottom;
                const auto r = discRadius(z, face.up);
                if (!r || *r <= close) {
                    kept(face);
                    return;
                }
                // The face's region, seen from above.
                BRep2d region;
                geo::Box2d box{_s.centre, _s.centre};
                bool boxed = false;
                for (const auto& loop : face.loops) {
                    BRep2d::Loop plan;
                    for (const Shell::Use& use : loop) {
                        const Shell::Edge& e = _a.edges[use.edge];
                        if (!e.curve) {
                            _failed = true;
                            return;
                        }
                        plan.edges.push_back(use.forward ? *e.curve : BRep2d::reversed(*e.curve));
                        box = boxed ? joined(box, boxOf(*e.curve)) : boxOf(*e.curve);
                        boxed = true;
                    }
                    region.loops.push_back(std::move(plan));
                }
                if (distanceTo(box, _s.centre) >= *r + close) {
                    kept(face);
                    return;
                }
                std::vector<Directed> edges;
                bool changed = false;
                for (const auto& loop : face.loops) {
                    for (const Shell::Use& use : loop) {
                        for (const Directed& d : piecesAlong(use.edge, use.forward)) {
                            const Point2d m = BRep2d::pointAlong(*_edges[d.edge].curve, 0.5);
                            const double dm = _s.from(m);
                            bool keep = dm > *r + close;
                            if (!keep && dm >= *r - close && dm > 0.0) {
                                // On the circle: kept where the face lies outside it.
                                keep = region.windingAt(m + (m - _s.centre) * (probe / dm)) != 0;
                            }
                            if (keep) {
                                edges.push_back(d);
                            } else {
                                changed = true;
                            }
                        }
                    }
                }
                Level* level = levelAt(z);
                if (level) {
                    for (Level::Arc& arc : level->arcs) {
                        const Point2d m = middleOf(_s, *level, arc);
                        if (region.distanceTo(m) <= 10.0 * snap || region.windingAt(m) == 0) {
                            continue;
                        }
                        // Round the hole the disc leaves: clockwise seen from outside.
                        edges.push_back({arcEdge(*level, arc), !face.up});
                        changed = true;
                    }
                }
                if (!changed) {
                    kept(face);
                    return;
                }
                if (edges.empty()) {
                    return;
                }
                const bool below = !face.up;
                const auto loops = loopsOf(edges, [below](std::size_t, const Vec3& d) { return Vector2d(d.x, below ? -d.y : d.y); });
                const auto faces = loops ? grouped(*loops, below) : std::nullopt;
                if (!faces) {
                    _failed = true;
                    return;
                }
                for (const auto& loopsOfFace : *faces) {
                    addFace(face, loopsOfFace);
                }
            }

            /// Whether the shell holds `m` just above (or just below) where the cone stops.
            bool solidAt(const Point2d& m, bool above) const {
                std::vector<Curve> curves;
                for (const Shell::Face& face : _a.faces) {
                    if (!face.side) {
                        continue;
                    }
                    const bool spans = above ? face.bottom <= _s.deep + close && face.top > _s.deep + close : face.bottom < _s.deep - close && face.top >= _s.deep - close;
                    if (spans) {
                        curves.push_back(*face.side);
                    }
                }
                return windingOf(curves, m) != 0;
            }

            /// The cone's faces, and the flat ones where it stops, from the edges
            /// left with one face.
            void closing() {
                std::vector<std::pair<int, int>> uses(_edges.size(), {0, 0});
                for (const Shell::Face& face : _faces) {
                    for (const auto& loop : face.loops) {
                        for (const Shell::Use& use : loop) {
                            ++(use.forward ? uses[use.edge].first : uses[use.edge].second);
                        }
                    }
                }
                std::vector<Directed> onCone;
                std::vector<Directed> onDeep;
                for (std::size_t i = 0; i < _edges.size(); ++i) {
                    const auto [forward, backward] = uses[i];
                    if (forward + backward != 1) {
                        if (forward > 1 || backward > 1) {
                            _failed = true;
                            return;
                        }
                        continue;
                    }
                    const Directed d{i, backward == 1};
                    if (_onCone[i]) {
                        onCone.push_back(d);
                    } else if (_onDeep[i]) {
                        onDeep.push_back(d);
                    } else {
                        _failed = true;
                        return;
                    }
                }
                // Where it stops flat: the arcs with the solid both above them,
                // outside, and below, inside, bound both the cone and the flat
                // face there.
                for (Level& level : _levels) {
                    if (!level.deep) {
                        continue;
                    }
                    for (Level::Arc& arc : level.arcs) {
                        if (arc.edge && uses[*arc.edge] != std::pair{0, 0}) {
                            continue;
                        }
                        const Point2d m = middleOf(_s, level, arc);
                        const Vector2d out = (m - _s.centre) * (probe / level.r);
                        if (solidAt(m + out, true) && solidAt(m - out, false)) {
                            const std::size_t made = arcEdge(level, arc);
                            onCone.push_back({made, false});
                            onDeep.push_back({made, true});
                        }
                    }
                }
                if (!onCone.empty()) {
                    std::vector<Curve> boundary;
                    for (const Directed& d : onCone) {
                        boundary.push_back(planOf(d));
                    }
                    // Halved along the line through the axis.
                    const std::size_t given = onCone.size();
                    for (const double way : {1.0, -1.0}) {
                        std::vector<std::pair<double, std::size_t>> along;
                        for (std::size_t k = 0; k < given; ++k) {
                            for (const std::size_t v : {fromIndex(onCone[k]), toIndex(onCone[k])}) {
                                const Point2d& p = _vertices[v].at;
                                if (std::abs(p.y() - _s.centre.y()) <= snap && (p.x() - _s.centre.x()) * way > close) {
                                    along.emplace_back(_s.from(p), v);
                                }
                            }
                        }
                        if (_s.end <= close) {
                            along.emplace_back(0.0, vertexAt(_s.centre, _s.deep));
                        }
                        std::ranges::sort(along);
                        along.erase(std::unique(along.begin(), along.end(), [](const auto& x, const auto& y) { return x.second == y.second; }), along.end());
                        for (std::size_t k = 0; k + 1 < along.size(); ++k) {
                            const double r = (along[k].first + along[k + 1].first) / 2.0;
                            if (windingOf(boundary, _s.centre + Vector2d(way * r, 0.0)) == 0) {
                                continue;
                            }
                            const std::size_t made = addEdge({along[k].second, along[k + 1].second, std::nullopt, std::nullopt}, true, false);
                            onCone.push_back({made, true});
                            onCone.push_back({made, false});
                        }
                    }
                    const auto loops = loopsOf(onCone, [](std::size_t, const Vec3& d) { return Vector2d(d.x, d.y); });
                    const auto faces = loops ? grouped(*loops, false) : std::nullopt;
                    if (!faces) {
                        _failed = true;
                        return;
                    }
                    Shell::Face face;
                    face.cone = _s.cone();
                    face.bottom = _s.deep;
                    face.top = _s.face;
                    for (const auto& loopsOfFace : *faces) {
                        addFace(face, loopsOfFace);
                    }
                }
                if (!onDeep.empty()) {
                    const auto loops = loopsOf(onDeep, [](std::size_t, const Vec3& d) { return Vector2d(d.x, d.y); });
                    const auto faces = loops ? grouped(*loops, false) : std::nullopt;
                    if (!faces) {
                        _failed = true;
                        return;
                    }
                    Shell::Face face;
                    face.bottom = face.top = _s.deep;
                    face.up = true;
                    for (const auto& loopsOfFace : *faces) {
                        addFace(face, loopsOfFace);
                    }
                }
            }

            /// The faces made, each piece of them a shell of its own; none unless
            /// every edge is used once each way.
            std::optional<std::vector<Shell>> assembled() const {
                std::vector<std::pair<int, int>> uses(_edges.size(), {0, 0});
                std::vector<std::vector<std::size_t>> facesOf(_edges.size());
                for (std::size_t f = 0; f < _faces.size(); ++f) {
                    for (const auto& loop : _faces[f].loops) {
                        for (const Shell::Use& use : loop) {
                            ++(use.forward ? uses[use.edge].first : uses[use.edge].second);
                            facesOf[use.edge].push_back(f);
                        }
                    }
                }
                for (const auto& use : uses) {
                    if (use != std::pair{0, 0} && use != std::pair{1, 1}) {
                        return std::nullopt;
                    }
                }
                std::vector<std::size_t> parent(_faces.size());
                std::iota(parent.begin(), parent.end(), std::size_t{0});
                const auto find = [&](std::size_t x) {
                    while (parent[x] != x) {
                        x = parent[x] = parent[parent[x]];
                    }
                    return x;
                };
                for (const auto& faces : facesOf) {
                    for (std::size_t k = 1; k < faces.size(); ++k) {
                        parent[find(faces[k])] = find(faces[0]);
                    }
                }
                std::map<std::size_t, std::size_t> shellOf;
                std::vector<Shell> out;
                std::vector<std::map<std::size_t, std::size_t>> vertexMaps;
                std::vector<std::map<std::size_t, std::size_t>> edgeMaps;
                for (std::size_t f = 0; f < _faces.size(); ++f) {
                    const auto [found, added] = shellOf.try_emplace(find(f), out.size());
                    if (added) {
                        out.emplace_back();
                        vertexMaps.emplace_back();
                        edgeMaps.emplace_back();
                    }
                    Shell& shell = out[found->second];
                    auto& vertices = vertexMaps[found->second];
                    auto& edges = edgeMaps[found->second];
                    const auto vertex = [&](std::size_t v) {
                        const auto [at, fresh] = vertices.try_emplace(v, shell.vertices.size());
                        if (fresh) {
                            shell.vertices.push_back(_vertices[v]);
                        }
                        return at->second;
                    };
                    Shell::Face face = _faces[f];
                    for (auto& loop : face.loops) {
                        for (Shell::Use& use : loop) {
                            const auto [at, fresh] = edges.try_emplace(use.edge, shell.edges.size());
                            if (fresh) {
                                Shell::Edge e = _edges[use.edge];
                                e.start = vertex(e.start);
                                e.end = vertex(e.end);
                                shell.edges.push_back(std::move(e));
                            }
                            use.edge = at->second;
                        }
                    }
                    shell.faces.push_back(std::move(face));
                }
                return out;
            }

            const Shell& _a;
            Sink _s;
            bool _failed = false;
            std::vector<Shell::Vertex> _vertices;
            std::unordered_map<std::uint64_t, std::vector<std::size_t>> _grid;
            std::vector<Shell::Edge> _edges;
            std::vector<bool> _onCone;
            std::vector<bool> _onDeep;
            std::vector<std::vector<Piece>> _pieces;
            std::vector<Level> _levels;
            std::vector<Shell::Face> _faces;
        };

    }  // namespace

    bool mayReach(const Countersink& sink, const geo::Box2d& box, double bottom, double top) {
        const double low = sink.front ? sink.deep : sink.face;
        const double high = sink.front ? sink.face : sink.deep;
        return distanceTo(box, sink.centre) < sink.radius + close && top > low + close && bottom < high - close;
    }

    Bounds boundsOf(const Shell& shell) {
        Bounds out;
        bool first = true;
        for (const Shell::Vertex& v : shell.vertices) {
            const geo::Box2d point{v.at, v.at};
            out.box = first ? point : joined(out.box, point);
            out.bottom = first ? v.z : std::min(out.bottom, v.z);
            out.top = first ? v.z : std::max(out.top, v.z);
            first = false;
        }
        for (const Shell::Edge& e : shell.edges) {
            if (!e.curve) {
                continue;
            }
            out.box = joined(out.box, boxOf(*e.curve));
            if (e.cone) {
                const double s = BRep2d::placeNearest(*e.curve, e.cone->centre);
                const double z = e.cone->apex + e.cone->gradient * (BRep2d::pointAlong(*e.curve, s) - e.cone->centre).magnitude();
                out.bottom = std::min(out.bottom, z);
                out.top = std::max(out.top, z);
            }
        }
        return out;
    }

    std::optional<std::vector<Shell>> cut(const Shell& shell, const Countersink& sink) {
        if (!(sink.radius > close) || !(sink.slope > 0.0)) {
            return std::vector<Shell>{shell};
        }
        Sink s;
        s.centre = sink.centre;
        s.radius = sink.radius;
        s.slope = sink.slope;
        s.face = sink.front ? sink.face : -sink.face;
        s.deep = sink.front ? sink.deep : -sink.deep;
        if (!(s.deep < s.face)) {
            return std::vector<Shell>{shell};
        }
        s.end = std::max(0.0, s.rho(s.deep));
        if (s.end <= close) {
            s.end = 0.0;
            s.deep = s.zeta(0.0);
        }
        if (sink.front) {
            return Cutter(shell, s).run();
        }
        auto pieces = Cutter(mirrored(shell), s).run();
        if (pieces) {
            for (Shell& piece : *pieces) {
                piece = mirrored(piece);
            }
        }
        return pieces;
    }

    std::vector<Solid> solidsOf(const Part& part, const std::vector<Countersink>& sinks, std::vector<std::size_t>* uncut) {
        std::vector<Solid> out;
        // The shells left of `shell` once every countersink reaching it is
        // cut from it; each one this library cannot cut is left uncut there.
        const auto cutShell = [&](Shell shell) {
            if (sinks.empty()) {
                out.emplace_back(std::move(shell));
                return;
            }
            std::vector<std::pair<Shell, Bounds>> pieces;
            const Bounds bounds = boundsOf(shell);
            pieces.emplace_back(std::move(shell), bounds);
            for (std::size_t k = 0; k < sinks.size(); ++k) {
                std::vector<std::pair<Shell, Bounds>> next;
                for (auto& [piece, box] : pieces) {
                    if (!mayReach(sinks[k], box.box, box.bottom, box.top)) {
                        next.emplace_back(std::move(piece), box);
                        continue;
                    }
                    if (auto left = cut(piece, sinks[k])) {
                        for (Shell& made : *left) {
                            const Bounds more = boundsOf(made);
                            next.emplace_back(std::move(made), more);
                        }
                        continue;
                    }
                    next.emplace_back(std::move(piece), box);
                    if (uncut) {
                        uncut->push_back(k);
                    }
                }
                pieces = std::move(next);
            }
            for (auto& [piece, box] : pieces) {
                out.emplace_back(std::move(piece));
            }
        };
        std::vector<Prism> apart;
        if (part.fused) {
            Fused united = fused(part.solids);
            for (Shell& shell : united.shells) {
                cutShell(std::move(shell));
            }
            apart = std::move(united.prisms);
        }
        for (const Prism& prism : part.fused ? apart : part.solids) {
            // A prism a countersink reaches, as a shell it can be cut from.
            const geo::Box2d box = sinks.empty() ? geo::Box2d{} : prism.region.boundingBox();
            if (std::ranges::any_of(sinks, [&](const Countersink& sink) { return mayReach(sink, box, prism.bottom, prism.top); })) {
                Fused alone = fused({prism});
                if (alone.shells.size() == 1 && alone.prisms.empty()) {
                    cutShell(std::move(alone.shells.front()));
                    continue;
                }
                if (uncut) {
                    for (std::size_t k = 0; k < sinks.size(); ++k) {
                        if (mayReach(sinks[k], box, prism.bottom, prism.top)) {
                            uncut->push_back(k);
                        }
                    }
                }
            }
            out.emplace_back(prism);
        }
        return out;
    }

}  // namespace qicad::detail::step
