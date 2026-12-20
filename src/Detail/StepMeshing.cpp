/// @file
/// Meshing the faces of boundary representations.  Each edge is divided once,
/// along its curve, so that both faces it bounds share its points.  Each face's
/// loops are laid on its surface's parameters (u, v): a seam edge (used twice)
/// at either end of the period, an edge through a pole (where u means nothing)
/// taking u from its neighbours, and a face that winds round a periodic surface
/// cut open from loop to loop (or to a pole).  The region the loops bound there
/// is triangulated, points added inside it until no edge's middle or
/// triangle's centre strays more than the allowed distance from the surface,
/// and the triangles taken back onto the surface.  A face on a sphere is an
/// icosphere instead (sphereFace()), where triangles in the parameters would
/// crowd toward the poles.
#include "Detail/StepMeshing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "Detail/Icosphere.hpp"
#include "Detail/Triangulation.hpp"

namespace qicad::detail::step {

    namespace {

        template <class... Ts>
        struct Overloaded : Ts... {
            using Ts::operator()...;
        };

        /// How close a point is to a pole to be at it (millimetres).
        constexpr double poleTolerance = 1e-5;
        /// How close two vertices are to be one (millimetres).
        constexpr double samePoint = 1e-6;
        /// The most points a face may be divided into.
        constexpr std::size_t mostPoints = 1 << 20;
        /// The most rounds of adding points.
        constexpr int mostRounds = 24;

        /// A corner of a region of the parameter plane, and where it is in space.
        struct Corner {
            Point2d uv;
            Vector3d point;
            /// Whether the side to the next corner is free: across the face, or
            /// at a pole, rather than along an edge.
            bool freeNext = false;
        };

        using Polygon = std::vector<Corner>;

        double signedArea(const Polygon& polygon) {
            double twice = 0.0;
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                const Point2d& a = polygon[i].uv;
                const Point2d& b = polygon[(i + 1) % polygon.size()].uv;
                twice += a.x() * b.y() - b.x() * a.y();
            }
            return twice / 2.0;
        }

        /// Whether `p` lies inside `polygon` (by crossings).
        bool contains(const Polygon& polygon, const Point2d& p) {
            bool inside = false;
            for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                const Point2d& a = polygon[i].uv;
                const Point2d& b = polygon[j].uv;
                if ((a.y() > p.y()) != (b.y() > p.y()) && p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                    inside = !inside;
                }
            }
            return inside;
        }

        /// Whether `inner` lies inside `outer`, the two not crossing: judged by
        /// most of up to nine of its corners spread round it that are not
        /// corners of `outer` too (as where loops touch).
        bool inside(const Polygon& inner, const Polygon& outer) {
            const std::size_t step = std::max<std::size_t>(1, inner.size() / 9);
            int votes = 0;
            for (std::size_t i = 0; i < inner.size(); i += step) {
                const Corner& corner = inner[i];
                const double tolerance = 1e-9 * std::max({1.0, std::abs(corner.uv.x()), std::abs(corner.uv.y())});
                const bool shared = std::ranges::any_of(outer, [&](const Corner& other) {
                    return other.point == corner.point || (other.uv - corner.uv).magnitude() <= tolerance;
                });
                if (!shared) {
                    votes += contains(outer, corner.uv) ? 1 : -1;
                }
            }
            if (votes == 0 && inner.size() >= 2) {
                return contains(outer, (inner[0].uv + inner[1].uv) * 0.5);
            }
            return votes > 0;
        }

        /// `polygon` run the other way, each free side kept free.
        Polygon reversed(const Polygon& polygon, bool cyclic) {
            const std::size_t n = polygon.size();
            Polygon out(polygon.rbegin(), polygon.rend());
            for (std::size_t k = 0; k < n; ++k) {
                // out[k]→out[k+1] is polygon[n-1-k]→polygon[n-2-k], polygon[n-2-k]'s side.
                if (n - 1 - k >= 1) {
                    out[k].freeNext = polygon[n - 2 - k].freeNext;
                } else {
                    out[k].freeNext = cyclic ? polygon[n - 1].freeNext : false;
                }
            }
            return out;
        }

        void shift(Polygon& polygon, double du, double dv) {
            for (Corner& corner : polygon) {
                corner.uv.x() += du;
                corner.uv.y() += dv;
            }
        }

        Polygon swappedAxes(const Polygon& polygon, bool cyclic) {
            Polygon out = polygon;
            for (Corner& corner : out) {
                corner.uv = Point2d(corner.uv.y(), corner.uv.x());
            }
            return reversed(out, cyclic);
        }

        /// A loop that winds once round a periodic surface in u: from its first
        /// corner to its last, the same point a period on (`way` +1) or back
        /// (-1).  The face lies above it (greater v) when `way` is +1, below
        /// when -1.
        struct Chain {
            Polygon corners;
            int way = 1;

            [[nodiscard]] double meanV() const {
                double sum = 0.0;
                for (const Corner& corner : corners) {
                    sum += corner.uv.y();
                }
                return corners.empty() ? 0.0 : sum / static_cast<double>(corners.size());
            }
            [[nodiscard]] double lowestV() const {
                double out = std::numeric_limits<double>::infinity();
                for (const Corner& corner : corners) {
                    out = std::min(out, corner.uv.y());
                }
                return out;
            }
            [[nodiscard]] double highestV() const {
                double out = -std::numeric_limits<double>::infinity();
                for (const Corner& corner : corners) {
                    out = std::max(out, corner.uv.y());
                }
                return out;
            }
        };

        /// A pole where u means nothing: v there, and the point.
        struct UPole {
            double v = 0.0;
            Vector3d point;
        };

        /// The regions that chains winding round a periodic surface in u (and
        /// the holes among them) bound: each pair of chains (a lower one with
        /// the face above it and an upper with the face below) a band cut open
        /// from one to the other, a chain with the face reaching a pole a cap
        /// cut open to the pole.  `cut` gives the free corners inside a straight
        /// cut between two points of the parameter plane (in u from `from` to
        /// `to`); `at` the point of the surface at parameters.  None when the
        /// chains do not pair up so.
        template <class Cut>
        std::optional<std::vector<Polygon>> bands(std::vector<Chain> chains, std::vector<Polygon> holes, double uPeriod, std::optional<double> vPeriod,
                                                  const std::vector<UPole>& poles, const Cut& cut) {
            // Where to cut: between the holes, round the period.
            std::vector<std::pair<double, double>> taken;
            for (const Polygon& hole : holes) {
                double low = std::numeric_limits<double>::infinity();
                double high = -low;
                for (const Corner& corner : hole) {
                    low = std::min(low, corner.uv.x());
                    high = std::max(high, corner.uv.x());
                }
                const double start = low - uPeriod * std::floor(low / uPeriod);
                taken.emplace_back(start, start + (high - low));
            }
            double cutAt = chains.front().corners.front().uv.x();
            if (!taken.empty()) {
                std::ranges::sort(taken);
                double gap = -1.0;
                for (std::size_t i = 0; i < taken.size(); ++i) {
                    const double end = std::max_element(taken.begin(), taken.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                                                        [](const auto& a, const auto& b) { return a.second < b.second; })
                                           ->second;
                    const double next = i + 1 < taken.size() ? taken[i + 1].first : taken.front().first + uPeriod;
                    if (next - end > gap) {
                        gap = next - end;
                        cutAt = (end + next) / 2.0;
                    }
                }
            }
            // Each chain started at its corner nearest the cut.
            for (Chain& chain : chains) {
                const std::size_t n = chain.corners.size() - 1;
                std::size_t best = 0;
                double bestOff = std::numeric_limits<double>::infinity();
                for (std::size_t i = 0; i < n; ++i) {
                    const double d = chain.corners[i].uv.x() - cutAt;
                    const double off = std::abs(d - uPeriod * std::round(d / uPeriod));
                    if (off < bestOff && !chain.corners[i].freeNext) {
                        bestOff = off;
                        best = i;
                    }
                }
                Polygon turned(chain.corners.begin() + static_cast<std::ptrdiff_t>(best), chain.corners.begin() + static_cast<std::ptrdiff_t>(n));
                for (std::size_t i = 0; i <= best; ++i) {
                    Corner corner = chain.corners[i];
                    corner.uv.x() += chain.way * uPeriod;
                    turned.push_back(corner);
                }
                turned.back().freeNext = false;
                const double d = turned.front().uv.x() - cutAt;
                shift(turned, -uPeriod * std::round(d / uPeriod), 0.0);
                chain.corners = std::move(turned);
            }
            std::ranges::sort(chains, {}, [](const Chain& chain) { return chain.meanV(); });
            if (vPeriod && chains.front().way < 0 && chains.back().way > 0) {
                Chain top = std::move(chains.back());
                chains.pop_back();
                shift(top.corners, 0.0, -*vPeriod);
                chains.insert(chains.begin(), std::move(top));
            }
            std::vector<Polygon> out;
            // The nearest pole beyond `v` (its v moved by periods, where v has one).
            const auto poleBeyond = [&](double v, bool above) -> std::optional<UPole> {
                std::optional<UPole> best;
                for (const UPole& pole : poles) {
                    for (const double shifted : {pole.v, pole.v + vPeriod.value_or(0.0), pole.v - vPeriod.value_or(0.0)}) {
                        if ((above ? shifted > v : shifted < v) && (!best || (above ? shifted < best->v : shifted > best->v))) {
                            best = UPole{shifted, pole.point};
                        }
                    }
                }
                return best;
            };
            const auto append = [](Polygon& to, const Polygon& from, double du) {
                for (Corner corner : from) {
                    corner.uv.x() += du;
                    to.push_back(corner);
                }
            };
            // A cap: the chain, a cut to the pole, along the pole, and back.
            const auto cap = [&](const Chain& chain, const UPole& pole) {
                Polygon polygon = chain.corners;
                // Copies: appending to `polygon` below may move its corners.
                const Corner last = polygon.back();
                const Corner first = polygon.front();
                polygon.back().freeNext = true;
                const Polygon up = cut(last.uv, Point2d(last.uv.x(), pole.v));
                append(polygon, up, 0.0);
                polygon.push_back(Corner{Point2d(last.uv.x(), pole.v), pole.point, true});
                polygon.push_back(Corner{Point2d(first.uv.x(), pole.v), pole.point, true});
                Polygon down = reversed(up, false);
                for (Corner& corner : down) {
                    corner.freeNext = true;
                }
                append(polygon, down, first.uv.x() - last.uv.x());
                return polygon;
            };
            std::size_t i = 0;
            if (chains.front().way < 0) {
                const auto pole = poleBeyond(chains.front().lowestV(), false);
                if (!pole) {
                    return std::nullopt;
                }
                out.push_back(cap(chains.front(), *pole));
                i = 1;
            }
            while (i < chains.size()) {
                if (chains[i].way < 0) {
                    return std::nullopt;
                }
                if (i + 1 < chains.size() && chains[i + 1].way < 0) {
                    const Chain& lower = chains[i];
                    const Chain& upper = chains[i + 1];
                    const double du = lower.corners.back().uv.x() - upper.corners.front().uv.x();
                    const double turnU = uPeriod * std::round(du / uPeriod);
                    Polygon polygon = lower.corners;
                    polygon.back().freeNext = true;
                    const Point2d upperStart(upper.corners.front().uv.x() + turnU, upper.corners.front().uv.y());
                    const Polygon across = cut(polygon.back().uv, upperStart);
                    append(polygon, across, 0.0);
                    append(polygon, upper.corners, turnU);
                    polygon.back().freeNext = true;
                    Polygon back = reversed(across, false);
                    for (Corner& corner : back) {
                        corner.freeNext = true;
                    }
                    append(polygon, back, -turnU);
                    out.push_back(std::move(polygon));
                    i += 2;
                    continue;
                }
                const auto pole = poleBeyond(chains[i].highestV(), true);
                if (!pole) {
                    return std::nullopt;
                }
                out.push_back(cap(chains[i], *pole));
                ++i;
            }
            // The holes, each moved by periods into the region it lies in.
            for (Polygon& hole : holes) {
                bool placed = false;
                for (const double dv : {0.0, vPeriod.value_or(0.0), -vPeriod.value_or(0.0)}) {
                    for (const double du : {0.0, uPeriod, -uPeriod, 2.0 * uPeriod, -2.0 * uPeriod}) {
                        const Point2d probe(hole.front().uv.x() + du, hole.front().uv.y() + dv);
                        if (!placed && std::ranges::any_of(out, [&](const Polygon& polygon) { return contains(polygon, probe); })) {
                            shift(hole, du, dv);
                            placed = true;
                        }
                    }
                }
            }
            out.insert(out.end(), holes.begin(), holes.end());
            return out;
        }

        std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b) {
            return static_cast<std::uint64_t>(std::min(a, b)) << 32 | std::max(a, b);
        }

        std::uint64_t triangleKey(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
            std::array<std::uint32_t, 3> sorted{a, b, c};
            std::ranges::sort(sorted);
            return static_cast<std::uint64_t>(sorted[0]) << 42 ^ static_cast<std::uint64_t>(sorted[1]) << 21 ^ sorted[2];
        }

    }  // namespace

    std::vector<double> Lattice::between(double a, double b) const {
        std::vector<double> out;
        if (lines.empty()) {
            return out;
        }
        // Far more turns than any face makes: a span this long (or not
        // finite) can only come from parameters gone wrong, and counting its
        // lines round a period would not end (nor, past 2^53, would `k`).
        constexpr double mostPeriods = 1e4;
        if (period && (!std::isfinite(a) || !std::isfinite(b) || !(std::abs(b - a) / *period <= mostPeriods))) {
            throw Runaway(std::format("a span of {} to {} round a period of {}", a, b, *period));
        }
        const double low = std::min(a, b) + tolerance;
        const double high = std::max(a, b) - tolerance;
        if (!(high > low)) {
            return out;
        }
        if (period) {
            const double base = lines.front();
            for (double k = std::floor((low - base) / *period) - 1.0; base + k * *period <= high; k += 1.0) {
                for (const double line : lines) {
                    const double at = line + k * *period;
                    if (at > low && at < high) {
                        out.push_back(at);
                    }
                }
            }
        } else {
            for (auto at = std::ranges::upper_bound(lines, low); at != lines.end() && *at < high; ++at) {
                out.push_back(*at);
            }
        }
        if (a > b) {
            std::ranges::reverse(out);
        }
        return out;
    }

    std::optional<double> Lattice::near(double at) const {
        if (lines.empty()) {
            return std::nullopt;
        }
        double k = 0.0;
        double reduced = at;
        if (period) {
            k = std::floor((at - lines.front()) / *period);
            reduced = at - k * *period;
        }
        const auto found = std::ranges::lower_bound(lines, reduced);
        std::optional<double> best;
        const auto consider = [&](double line) {
            if (std::abs(line - reduced) <= tolerance && (!best || std::abs(line - reduced) < std::abs(*best - reduced))) {
                best = line;
            }
        };
        if (found != lines.end()) {
            consider(*found);
        }
        if (found != lines.begin()) {
            consider(*std::prev(found));
        }
        if (period) {
            consider(lines.front() + *period);
        }
        if (!best) {
            return std::nullopt;
        }
        return *best + k * period.value_or(0.0);
    }

    Mesher::Mesher(const Geometry& geometry, double maxError)
        : _geometry(geometry), _maxError(maxError), _edges(geometry.edges.size()), _edgeDone(geometry.edges.size(), false),
          _edgeFaces(geometry.edges.size()), _surfaceFaces(geometry.surfaces.size()), _crossChecked(geometry.faces.size(), false),
          _crossed(geometry.faces.size(), false) {
        for (std::size_t f = 0; f < geometry.faces.size(); ++f) {
            const Geometry::Face& face = geometry.faces[f];
            if (face.surface && *face.surface < _surfaceFaces.size()) {
                _surfaceFaces[*face.surface].push_back(f);
            }
            for (const auto& loop : face.loops) {
                for (const Geometry::Use& use : loop) {
                    if (use.edge < _edgeFaces.size() && (_edgeFaces[use.edge].empty() || _edgeFaces[use.edge].back() != f)) {
                        _edgeFaces[use.edge].push_back(f);
                    }
                }
            }
        }
        // Twins: edges between the same two vertices whose curves pass the
        // same points at the same fractions of the way along (the same way
        // round, or the other).  The first of them is divided where each of
        // their faces needs it, and the rest take its points.
        // (Vertices are the same where they are at the same point.)
        _twins.resize(geometry.edges.size());
        std::vector<std::size_t> vertexAt(geometry.vertices.size());
        std::map<std::array<std::int64_t, 3>, std::vector<std::size_t>> cells;
        const auto cellOf = [](const Vector3d& p) {
            return std::array{static_cast<std::int64_t>(std::floor(p.x() / samePoint)), static_cast<std::int64_t>(std::floor(p.y() / samePoint)),
                              static_cast<std::int64_t>(std::floor(p.z() / samePoint))};
        };
        for (std::size_t v = 0; v < geometry.vertices.size(); ++v) {
            const Vector3d& p = geometry.vertices[v];
            vertexAt[v] = v;
            const auto cell = cellOf(p);
            bool found = false;
            for (std::int64_t dx = -1; dx <= 1 && !found; ++dx) {
                for (std::int64_t dy = -1; dy <= 1 && !found; ++dy) {
                    for (std::int64_t dz = -1; dz <= 1 && !found; ++dz) {
                        const auto near = cells.find({cell[0] + dx, cell[1] + dy, cell[2] + dz});
                        if (near == cells.end()) {
                            continue;
                        }
                        for (const std::size_t other : near->second) {
                            if ((geometry.vertices[other] - p).magnitude() <= samePoint) {
                                vertexAt[v] = other;
                                found = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!found) {
                cells[cell].push_back(v);
            }
        }
        std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> between;
        for (std::size_t e = 0; e < geometry.edges.size(); ++e) {
            const Geometry::Edge& edge = geometry.edges[e];
            if (edge.curve && !_edgeFaces[e].empty()) {
                between[std::minmax(vertexAt[edge.start], vertexAt[edge.end])].push_back(e);
            }
        }
        const auto along = [&](const Run& r, double fraction) { return evaluate(*r.curve, r.from + (r.to - r.from) * fraction).point; };
        for (const auto& [ends, edges] : between) {
            for (std::size_t i = 1; i < edges.size(); ++i) {
                const std::optional<Run> mine = run(edges[i]);
                if (!mine) {
                    continue;
                }
                for (std::size_t j = 0; j < i && !_twins[edges[i]]; ++j) {
                    const std::optional<Run> theirs = run(edges[j]);
                    if (!theirs || _twins[edges[j]]) {
                        continue;
                    }
                    const bool sameStart = vertexAt[geometry.edges[edges[i]].start] == vertexAt[geometry.edges[edges[j]].start];
                    for (const bool reversed : {!sameStart, sameStart}) {
                        bool same = true;
                        for (int k = 1; k < 8 && same; ++k) {
                            const double fraction = k / 8.0;
                            same = (along(*mine, fraction) - along(*theirs, reversed ? 1.0 - fraction : fraction)).magnitude() <= samePoint;
                        }
                        if (same) {
                            _twins[edges[i]] = Twin{edges[j], reversed};
                            _edgeFaces[edges[j]].insert(_edgeFaces[edges[j]].end(), _edgeFaces[edges[i]].begin(), _edgeFaces[edges[i]].end());
                            break;
                        }
                    }
                }
            }
        }
    }

    void Mesher::problem(const std::string& text) {
        if (std::ranges::find(_problems, text) == _problems.end()) {
            _problems.push_back(text);
        }
    }

    const std::vector<Vector3d>& Mesher::twinPoints(std::size_t index) {
        const Twin& twin = *_twins[index];
        std::vector<Vector3d>& mine = _edges[index].emplace(*_edges[twin.edge]);
        if (twin.reversed) {
            std::ranges::reverse(mine);
        }
        // Its ends its own vertices' points (a hair from the other's).
        mine.front() = _geometry.vertices[_geometry.edges[index].start];
        mine.back() = _geometry.vertices[_geometry.edges[index].end];
        return mine;
    }

    void Mesher::crossLoops(std::size_t index) {
        if (_crossChecked[index]) {
            return;
        }
        _crossChecked[index] = true;
        const Geometry::Face& face = _geometry.faces[index];
        if (!face.problem.empty() || !face.surface || !std::holds_alternative<surface::Plane>(_geometry.surfaces[*face.surface])) {
            return;
        }
        const Parametric& surface = parametric(*face.surface);
        // Each side of each edge, as the edge runs.
        struct Side {
            std::size_t edge = 0;
            std::size_t segment = 0;
            Point2d a;
            Point2d b;
        };
        std::vector<Side> sides;
        double extent = 0.0;
        for (const auto& loop : face.loops) {
            for (const Geometry::Use& use : loop) {
                const std::vector<Vector3d>* points = edgePoints(use.edge);
                if (!points) {
                    return;
                }
                Point2d last = surface.parametersOf(points->front());
                for (std::size_t i = 0; i + 1 < points->size(); ++i) {
                    const Point2d next = surface.parametersOf((*points)[i + 1]);
                    sides.push_back(Side{use.edge, i, last, next});
                    extent = std::max({extent, std::abs(next.x()), std::abs(next.y())});
                    last = next;
                }
            }
        }
        const auto at = [&](const Side& side, double fraction) {
            const std::vector<Vector3d>& points = *_edges[side.edge];
            return points[side.segment] + (points[side.segment + 1] - points[side.segment]) * fraction;
        };
        // What to add: for each edge, (segment, fraction along it, point).
        std::map<std::size_t, std::vector<std::tuple<std::size_t, double, Vector3d>>> adding;
        bool crossing = false;
        const double flat = 1e-12 * std::max(1.0, extent);
        const auto orient = [](const Point2d& a, const Point2d& b, const Point2d& c) {
            return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
        };
        // A corner of one side on the other, between its ends and not at them.
        const auto lying = [&](const Side& side, const Point2d& p, const Vector3d& point) -> std::optional<double> {
            const Vector2d along = side.b - side.a;
            const double length = along.magnitude();
            if (!(length > 0.0) || std::abs(orient(side.a, side.b, p)) > flat * length) {
                return std::nullopt;
            }
            const double fraction = (p - side.a).dot(along) / (length * length);
            const std::vector<Vector3d>& points = *_edges[side.edge];
            if (fraction <= 0.0 || fraction >= 1.0 || (point - points[side.segment]).magnitude() <= samePoint ||
                (point - points[side.segment + 1]).magnitude() <= samePoint) {
                return std::nullopt;
            }
            return fraction;
        };
        std::vector<std::size_t> order(sides.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            order[i] = i;
        }
        const auto low = [&](std::size_t i) { return std::min(sides[i].a.x(), sides[i].b.x()); };
        const auto high = [&](std::size_t i) { return std::max(sides[i].a.x(), sides[i].b.x()); };
        std::ranges::sort(order, {}, low);
        for (std::size_t m = 0; m < order.size(); ++m) {
            const Side& one = sides[order[m]];
            for (std::size_t n = m + 1; n < order.size() && low(order[n]) <= high(order[m]) + flat; ++n) {
                const Side& other = sides[order[n]];
                if (std::max(one.a.y(), one.b.y()) + flat < std::min(other.a.y(), other.b.y()) ||
                    std::max(other.a.y(), other.b.y()) + flat < std::min(one.a.y(), one.b.y())) {
                    continue;
                }
                const std::vector<Vector3d>& onePoints = *_edges[one.edge];
                const std::vector<Vector3d>& otherPoints = *_edges[other.edge];
                const Vector3d& p0 = onePoints[one.segment];
                const Vector3d& p1 = onePoints[one.segment + 1];
                const Vector3d& q0 = otherPoints[other.segment];
                const Vector3d& q1 = otherPoints[other.segment + 1];
                const double c0 = orient(one.a, one.b, other.a);
                const double c1 = orient(one.a, one.b, other.b);
                const double d0 = orient(other.a, other.b, one.a);
                const double d1 = orient(other.a, other.b, one.b);
                const double oneLength = (one.b - one.a).magnitude();
                const double otherLength = (other.b - other.a).magnitude();
                const bool across = ((c0 > flat * oneLength && c1 < -flat * oneLength) || (c0 < -flat * oneLength && c1 > flat * oneLength)) &&
                                    ((d0 > flat * otherLength && d1 < -flat * otherLength) || (d0 < -flat * otherLength && d1 > flat * otherLength));
                if (across) {
                    const double t = d0 / (d0 - d1);
                    const double u = c0 / (c0 - c1);
                    const Vector3d point = at(one, t);
                    // Where it is all but at a corner of either, that corner.
                    std::optional<Vector3d> corner;
                    for (const Vector3d* end : {&p0, &p1, &q0, &q1}) {
                        if ((point - *end).magnitude() <= samePoint) {
                            corner = *end;
                        }
                    }
                    if (!corner) {
                        adding[one.edge].emplace_back(one.segment, t, point);
                        adding[other.edge].emplace_back(other.segment, u, point);
                        crossing = true;
                        continue;
                    }
                }
                // A corner of one on the other's side.
                for (const auto& [side, p, point] : {std::tuple{&one, other.a, q0}, std::tuple{&one, other.b, q1}, std::tuple{&other, one.a, p0},
                                                     std::tuple{&other, one.b, p1}}) {
                    if (const std::optional<double> fraction = lying(*side, p, point)) {
                        adding[side->edge].emplace_back(side->segment, *fraction, point);
                    }
                }
            }
        }
        if (!crossing) {
            return;
        }
        _crossed[index] = true;
        // Added to each edge (a twin's to the edge it is a twin of, and so to
        // every twin of that).
        std::map<std::size_t, std::vector<std::tuple<std::size_t, double, Vector3d>>> byEdge;
        for (auto& [edge, points] : adding) {
            std::size_t to = edge;
            if (const std::optional<Twin> twin = _twins[edge]) {
                to = twin->edge;
                const std::size_t segments = _edges[edge]->size() - 1;
                for (auto& [segment, fraction, point] : points) {
                    if (twin->reversed) {
                        segment = segments - 1 - segment;
                        fraction = 1.0 - fraction;
                    }
                }
            }
            byEdge[to].insert(byEdge[to].end(), points.begin(), points.end());
        }
        for (auto& [edge, points] : byEdge) {
            std::ranges::sort(points, [](const auto& x, const auto& y) { return std::tie(std::get<0>(x), std::get<1>(x)) < std::tie(std::get<0>(y), std::get<1>(y)); });
            const std::vector<Vector3d>& before = *_edges[edge];
            std::vector<Vector3d> after;
            std::size_t next = 0;
            for (std::size_t i = 0; i < before.size(); ++i) {
                after.push_back(before[i]);
                for (; next < points.size() && std::get<0>(points[next]) == i; ++next) {
                    const Vector3d& point = std::get<2>(points[next]);
                    if (!(point == after.back()) && !(i + 1 < before.size() && point == before[i + 1])) {
                        after.push_back(point);
                    }
                }
            }
            setPoints(edge, std::move(after));
        }
    }

    void Mesher::setPoints(std::size_t index, std::vector<Vector3d> points) {
        std::size_t to = index;
        if (const std::optional<Twin> twin = _twins[index]) {
            to = twin->edge;
            if (twin->reversed) {
                std::ranges::reverse(points);
            }
            points.front() = _geometry.vertices[_geometry.edges[to].start];
            points.back() = _geometry.vertices[_geometry.edges[to].end];
        }
        _edges[to] = std::move(points);
        _edgeDone[to] = true;
        for (std::size_t other = 0; other < _twins.size(); ++other) {
            if (_twins[other] && _twins[other]->edge == to && _edgeDone[other]) {
                twinPoints(other);
            }
        }
    }

    void Mesher::sliverFace(std::size_t index) {
        const Geometry::Face& face = _geometry.faces[index];
        if (!face.problem.empty() || face.loops.size() != 1 || face.loops.front().size() < 2 || !face.surface ||
            !std::holds_alternative<surface::Plane>(_geometry.surfaces[*face.surface])) {
            return;
        }
        const std::vector<Geometry::Use>& loop = face.loops.front();
        const std::size_t n = loop.size();
        // Each use's points as the loop runs, and where it turns right back.
        std::vector<std::vector<Vector3d>> along;
        for (const Geometry::Use& use : loop) {
            const std::vector<Vector3d>* points = edgePoints(use.edge);
            if (!points || points->size() < 2 || !run(use.edge)) {
                return;
            }
            std::vector<Vector3d>& mine = along.emplace_back(*points);
            if (!use.forward) {
                std::ranges::reverse(mine);
            }
        }
        std::vector<std::size_t> turns;
        for (std::size_t i = 0; i < n; ++i) {
            const std::vector<Vector3d>& before = along[(i + n - 1) % n];
            const Vector3d in = before.back() - before[before.size() - 2];
            const Vector3d out = along[i][1] - along[i][0];
            if (in.dot(out) < -0.99 * in.magnitude() * out.magnitude()) {
                turns.push_back(i);
            }
        }
        if (turns.size() != 2) {
            return;
        }
        // Out from one turn to the other, and back: the way with fewer edges
        // back (each to take the points of those out beside it).
        std::array<std::vector<std::size_t>, 2> paths;
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t k = turns[side]; k != turns[1 - side]; k = (k + 1) % n) {
                paths[side].push_back(k);
            }
        }
        const std::size_t backSide = paths[1].size() <= paths[0].size() ? 1 : 0;
        const std::vector<std::size_t>& backPath = paths[backSide];
        const std::vector<std::size_t>& out = paths[1 - backSide];
        for (const std::size_t k : backPath) {
            if (std::ranges::any_of(out, [&](std::size_t j) { return loop[j].edge == loop[k].edge; }) ||
                std::ranges::count_if(backPath, [&](std::size_t j) { return loop[j].edge == loop[k].edge; }) != 1) {
                return;
            }
        }
        // Each curve a hair from the other way's.
        const auto distanceTo = [&](const Vector3d& p, const std::vector<std::size_t>& path) {
            double best = std::numeric_limits<double>::infinity();
            for (const std::size_t k : path) {
                const Curve& curve = *run(loop[k].edge)->curve;
                best = std::min(best, (evaluate(curve, parameterOf(curve, p)).point - p).magnitude());
            }
            return best;
        };
        const double within = _maxError / 10.0;
        double gap = 0.0;
        for (std::size_t side = 0; side < 2; ++side) {
            for (const std::size_t k : paths[side]) {
                const Run r = *run(loop[k].edge);
                for (int step = 1; step < 16; ++step) {
                    const Vector3d p = evaluate(*r.curve, r.from + (r.to - r.from) * step / 16.0).point;
                    gap = std::max(gap, distanceTo(p, paths[1 - side]));
                    if (!(gap <= within)) {
                        return;
                    }
                }
            }
        }
        // The edges out, each chord within the allowed distance of the one
        // back as well: of its own curve by that less the gap between them.
        const double fine = _maxError - gap;
        std::vector<Vector3d> joined;
        for (const std::size_t k : out) {
            const std::size_t edge = loop[k].edge;
            const Curve& curve = *run(edge)->curve;
            const std::vector<Vector3d> points = *_edges[edge];
            std::vector<Vector3d> finer{points.front()};
            const auto divide = [&](auto& self, const Vector3d& a, const Vector3d& b, int depth) -> void {
                const Vector3d middle = evaluate(curve, parameterOf(curve, (a + b) * 0.5)).point;
                const Vector3d chord = b - a;
                const double length2 = chord.dot(chord);
                const double f = length2 > 0.0 ? std::clamp((middle - a).dot(chord) / length2, 0.0, 1.0) : 0.0;
                if (depth < 12 && (middle - (a + chord * f)).magnitude() > fine) {
                    self(self, a, middle, depth + 1);
                    self(self, middle, b, depth + 1);
                } else {
                    finer.push_back(b);
                }
            };
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                divide(divide, points[i], points[i + 1], 0);
            }
            if (finer.size() != points.size()) {
                setPoints(edge, finer);
            }
            std::vector<Vector3d> taken = *_edges[edge];
            if (!loop[k].forward) {
                std::ranges::reverse(taken);
            }
            joined.insert(joined.end(), taken.begin() + (joined.empty() ? 0 : 1), taken.end());
        }
        // The edges back along them, each between the points out nearest
        // its ends (its own vertices' points at them).  Where those are a
        // hair from the points out (vertices a file has twice), the face
        // keeps what is between them.
        std::ranges::reverse(joined);
        std::vector<std::size_t> cuts{0};
        for (std::size_t i = 1; i < backPath.size(); ++i) {
            const Vector3d& vertex = along[backPath[i]].front();
            std::optional<std::size_t> nearest;
            for (std::size_t j = cuts.back() + 1; j + 1 < joined.size(); ++j) {
                if (!nearest || (joined[j] - vertex).magnitude() < (joined[*nearest] - vertex).magnitude()) {
                    nearest = j;
                }
            }
            if (!nearest || !((joined[*nearest] - vertex).magnitude() <= within)) {
                return;
            }
            cuts.push_back(*nearest);
        }
        cuts.push_back(joined.size() - 1);
        bool kept = false;
        for (std::size_t i = 0; i < backPath.size(); ++i) {
            const Geometry::Use& use = loop[backPath[i]];
            std::vector<Vector3d> points(joined.begin() + static_cast<std::ptrdiff_t>(cuts[i]), joined.begin() + static_cast<std::ptrdiff_t>(cuts[i + 1]) + 1);
            if (points.size() < 2) {
                return;
            }
            kept = kept || !(points.front() == along[backPath[i]].front()) || !(points.back() == along[backPath[i]].back());
            if (!use.forward) {
                std::ranges::reverse(points);
            }
            points.front() = _geometry.vertices[_geometry.edges[use.edge].start];
            points.back() = _geometry.vertices[_geometry.edges[use.edge].end];
            setPoints(use.edge, std::move(points));
        }
        // What is left (between vertices a hair apart) by how many times the
        // loop goes round it.
        _crossed[index] = kept;
    }

    const Parametric& Mesher::parametric(std::size_t surface) {
        auto found = _surfaces.find(surface);
        if (found == _surfaces.end()) {
            found = _surfaces.emplace(surface, Parametric(_geometry.surfaces[surface])).first;
        }
        return found->second;
    }

    std::optional<Mesher::Run> Mesher::run(std::size_t index) const {
        const Geometry::Edge& edge = _geometry.edges[index];
        if (!edge.curve) {
            return std::nullopt;
        }
        const Curve& curve = _geometry.curves[*edge.curve];
        const Vector3d& start = _geometry.vertices[edge.start];
        const Vector3d& end = _geometry.vertices[edge.end];
        const Span span = spanOf(curve);
        const bool closed = edge.start == edge.end || (start - end).magnitude() <= samePoint;
        double t0 = parameterOf(curve, start);
        double t1 = parameterOf(curve, end, t0);
        if (span.periodic) {
            const double period = span.high - span.low;
            if (closed) {
                t1 = edge.sameSense ? t0 + period : t0 - period;
            } else if (edge.sameSense) {
                t1 = t0 + std::fmod(std::fmod(t1 - t0, period) + period, period);
                if (t1 <= t0) {
                    t1 += period;
                }
            } else {
                t1 = t0 - std::fmod(std::fmod(t0 - t1, period) + period, period);
                if (t1 >= t0) {
                    t1 -= period;
                }
            }
        } else if (closed) {
            if (!std::isfinite(span.low)) {
                return std::nullopt;
            }
            t0 = edge.sameSense ? span.low : span.high;
            t1 = edge.sameSense ? span.high : span.low;
        }
        return Run{&curve, t0, t1};
    }

    const std::vector<Vector3d>* Mesher::edgePoints(std::size_t index) {
        if (_edgeDone[index]) {
            return _edges[index] ? &*_edges[index] : nullptr;
        }
        _edgeDone[index] = true;
        if (const std::optional<Twin> twin = _twins[index]) {
            return edgePoints(twin->edge) ? &twinPoints(index) : nullptr;
        }
        const Geometry::Edge& edge = _geometry.edges[index];
        if (!edge.curve) {
            return nullptr;
        }
        const Vector3d& start = _geometry.vertices[edge.start];
        const Vector3d& end = _geometry.vertices[edge.end];
        const std::optional<Run> along = run(index);
        if (!along) {
            _edges[index] = std::vector<Vector3d>{start, end};
            return &*_edges[index];
        }
        const Curve& curve = *along->curve;
        std::vector<double> parameters = divided(curve, along->from, along->to, _maxError);
        // Where each face it bounds is flat or has a lattice: a point where it
        // crosses each line of the lattices too.  (A face that bends both ways
        // is divided inside as finely as its edges are, and would be divided
        // more for such points: its edges are left as they are, and the faces
        // beside them make do.)
        const bool latticed = std::ranges::all_of(_edgeFaces[index], [&](std::size_t f) {
            const std::optional<std::size_t> s = _geometry.faces[f].surface;
            return s && (std::holds_alternative<surface::Plane>(_geometry.surfaces[*s]) || lattice(*s));
        });
        std::vector<double> cuts;
        std::vector<std::size_t> surfaces;
        for (const std::size_t f : latticed ? _edgeFaces[index] : std::vector<std::size_t>{}) {
            const std::optional<std::size_t> s = _geometry.faces[f].surface;
            if (!s || std::ranges::find(surfaces, *s) != surfaces.end()) {
                continue;
            }
            surfaces.push_back(*s);
            if (const Lattice* lines = lattice(*s)) {
                const std::vector<double> more = crossings(*along, *lines, parametric(*s));
                cuts.insert(cuts.end(), more.begin(), more.end());
            }
        }
        if (!cuts.empty()) {
            // The crossings kept, and the points between: on a spline (where
            // they include a point at each of its knots) only those the chords
            // need, each chord as long as the curve's points it passes (and
            // those between them) allow; on any other curve all of them, as
            // another edge along it (where a file has two) is divided.
            const double way = along->to > along->from ? 1.0 : -1.0;
            const double slack = 1e-12 * std::max({1.0, std::abs(along->from), std::abs(along->to)});
            std::vector<std::pair<double, bool>> merged;
            for (const double t : parameters) {
                merged.emplace_back(t, false);
            }
            for (const double cut : cuts) {
                if ((cut - along->from) * way > slack && (along->to - cut) * way > slack) {
                    merged.emplace_back(cut, true);
                }
            }
            std::ranges::sort(merged, [&](const auto& x, const auto& y) { return x.first * way < y.first * way; });
            std::vector<std::pair<double, bool>> unique;
            for (const auto& entry : merged) {
                if (!unique.empty() && std::abs(entry.first - unique.back().first) <= slack) {
                    unique.back().second = unique.back().second || entry.second;
                } else {
                    unique.push_back(entry);
                }
            }
            // No crossing so close to another point (an end above all) that a
            // face would take the two for one, or make a sliver of them: the
            // line is near enough that point.  (The curve's own points stay,
            // as another edge along it would have them.)
            std::vector<Vector3d> at;
            at.reserve(unique.size());
            {
                const double apart = std::max(10.0 * samePoint, _maxError / 10.0);
                std::vector<std::pair<double, bool>> spaced;
                for (std::size_t k = 0; k < unique.size(); ++k) {
                    const Vector3d p = evaluate(curve, unique[k].first).point;
                    const bool crossing = unique[k].second && k > 0 && k + 1 < unique.size();
                    if (crossing && (at.back() - p).magnitude() <= apart) {
                        continue;
                    }
                    if (!crossing) {
                        while (spaced.size() > 1 && spaced.back().second && (at.back() - p).magnitude() <= apart) {
                            spaced.pop_back();
                            at.pop_back();
                        }
                    }
                    spaced.push_back(unique[k]);
                    at.push_back(p);
                }
                unique = std::move(spaced);
            }
            const auto chordHolds = [&](std::size_t from, std::size_t to) {
                const Vector3d& a = at[from];
                const Vector3d& b = at[to];
                const auto off = [&](const Vector3d& p) {
                    const Vector3d d = b - a;
                    const double length2 = d.dot(d);
                    const double f = length2 > 0.0 ? std::clamp((p - a).dot(d) / length2, 0.0, 1.0) : 0.0;
                    return (p - (a + d * f)).magnitude();
                };
                for (std::size_t k = from; k < to; ++k) {
                    if ((k > from && off(at[k]) > _maxError) || off(evaluate(curve, (unique[k].first + unique[k + 1].first) / 2.0).point) > _maxError) {
                        return false;
                    }
                }
                return true;
            };
            const bool fewer = std::holds_alternative<curve::Spline>(curve) || std::holds_alternative<curve::Polyline>(curve);
            parameters = {unique.front().first};
            for (std::size_t i = 0; i + 1 < unique.size();) {
                std::size_t j = i + 1;
                while (fewer && j + 1 < unique.size() && !unique[j].second && chordHolds(i, j + 1)) {
                    ++j;
                }
                parameters.push_back(unique[j].first);
                i = j;
            }
        }
        std::vector<Vector3d> all;
        all.reserve(parameters.size());
        all.push_back(start);
        for (std::size_t i = 1; i + 1 < parameters.size(); ++i) {
            all.push_back(evaluate(curve, parameters[i]).point);
        }
        all.push_back(end);
        // No point a hundredth of the allowed distance from the one kept
        // before it (or from the end), where the chord past it still holds
        // the curve: where a curve all but stops (at a cusp, or over knot
        // spans of next to no length) faces would make slivers of next to no
        // area of such points, each its own way.
        const double crowded = std::max(samePoint, _maxError * 1e-2);
        const auto holds = [&](std::size_t from, std::size_t to) {
            const Vector3d& a = all[from];
            const Vector3d& b = all[to];
            const auto off = [&](const Vector3d& p) {
                const Vector3d d = b - a;
                const double length2 = d.dot(d);
                const double f = length2 > 0.0 ? std::clamp((p - a).dot(d) / length2, 0.0, 1.0) : 0.0;
                return (p - (a + d * f)).magnitude();
            };
            for (std::size_t k = from; k < to; ++k) {
                if ((k > from && off(all[k]) > _maxError) || off(evaluate(curve, (parameters[k] + parameters[k + 1]) / 2.0).point) > _maxError) {
                    return false;
                }
            }
            return true;
        };
        std::vector<Vector3d> points{start};
        std::size_t kept = 0;
        for (std::size_t i = 1; i + 1 < all.size(); ++i) {
            const bool nearBefore = (all[i] - all[kept]).magnitude() <= crowded;
            const bool nearEnd = (all.back() - all[i]).magnitude() <= crowded;
            if (!((nearBefore || nearEnd) && holds(kept, i + 1))) {
                points.push_back(all[i]);
                kept = i;
            }
        }
        points.push_back(end);
        _edges[index] = std::move(points);
        return &*_edges[index];
    }

    std::vector<double> Mesher::crossings(const Run& along, const Lattice& lines, const Parametric& surface) const {
        std::vector<double> out;
        const std::size_t axis = lines.axis;
        // Its parameters on the surface, near `seed`; none at a pole where
        // the lattice's parameter means nothing.
        const auto laid = [&](double t, std::optional<Point2d> seed) -> std::optional<Point2d> {
            const Vector3d p = evaluate(*along.curve, t).point;
            for (const Parametric::Pole& pole : surface.poles()) {
                if (pole.vFails == (axis == 1) && (p - pole.point).magnitude() <= poleTolerance) {
                    return std::nullopt;
                }
            }
            return surface.parametersOf(p, seed);
        };
        std::optional<Point2d> last;
        double lastT = along.from;
        for (const double t : divided(*along.curve, along.from, along.to, _maxError)) {
            const std::optional<Point2d> here = laid(t, last);
            if (here && lines.near((*here)[axis])) {
                out.push_back(t);  // on a line already: to be kept
            }
            if (here && last) {
                for (const double line : lines.between((*last)[axis], (*here)[axis])) {
                    // Halved until the crossing is pinned down.
                    double low = lastT;
                    double high = t;
                    const bool lowBelow = (*last)[axis] < line;
                    for (int round = 0; round < 80; ++round) {
                        const double middle = (low + high) / 2.0;
                        if (!(std::abs(high - low) > 1e-15 * std::max(1.0, std::abs(middle)))) {
                            break;
                        }
                        const std::optional<Point2d> m = laid(middle, last);
                        if (!m) {
                            break;
                        }
                        if (((*m)[axis] < line) == lowBelow) {
                            low = middle;
                        } else {
                            high = middle;
                        }
                    }
                    out.push_back((low + high) / 2.0);
                }
            }
            last = here;
            lastT = t;
        }
        return out;
    }

    const Lattice* Mesher::lattice(std::size_t index) {
        if (const auto found = _lattices.find(index); found != _lattices.end()) {
            return found->second ? &*found->second : nullptr;
        }
        const double e = _maxError;
        const Surface& surface = _geometry.surfaces[index];
        constexpr double twoPi = 2.0 * std::numbers::pi;
        // How far the faces on the surface reach from an axis.
        const auto widest = [&](const Vector3d& origin, const Vector3d& axis) {
            double out = 0.0;
            const auto reach = [&](const Vector3d& p) {
                const Vector3d q = p - origin;
                out = std::max(out, (q - axis * q.dot(axis)).magnitude());
            };
            for (const std::size_t f : _surfaceFaces[index]) {
                for (const auto& loop : _geometry.faces[f].loops) {
                    for (const Geometry::Use& use : loop) {
                        const Geometry::Edge& edge = _geometry.edges[use.edge];
                        reach(_geometry.vertices[edge.start]);
                        reach(_geometry.vertices[edge.end]);
                        if (const std::optional<Run> along = run(use.edge)) {
                            for (const double t : divided(*along->curve, along->from, along->to, e)) {
                                reach(evaluate(*along->curve, t).point);
                            }
                        }
                    }
                }
            }
            return out;
        };
        // Evenly round a turn, for a circle as wide as `radius`.
        const auto round = [&](double radius) -> std::optional<Lattice> {
            if (!(radius > 0.0) || !std::isfinite(radius)) {
                return std::nullopt;
            }
            const auto count = static_cast<std::size_t>(std::max(1.0, std::ceil(twoPi / angleStep(radius, e) - 1e-9)));
            Lattice out;
            for (std::size_t k = 0; k < count; ++k) {
                out.lines.push_back(twoPi * static_cast<double>(k) / static_cast<double>(count));
            }
            out.period = twoPi;
            return out;
        };
        std::optional<Lattice> made = std::visit(
            Overloaded{
                [&](const surface::Cylinder& cylinder) { return round(cylinder.radius); },
                [&](const surface::Cone& cone) { return round(widest(cone.frame.origin, cone.frame.z)); },
                [&](const surface::Revolution& revolution) -> std::optional<Lattice> {
                    // A line in a plane with the axis turns into a cone (or a
                    // cylinder); one skew to it into a hyperboloid, which bends both ways.
                    const auto* line = std::get_if<curve::Line>(&revolution.curve);
                    const double axisLength = revolution.axis.magnitude();
                    if (!line || !(axisLength > 0.0)) {
                        return std::nullopt;
                    }
                    const Vector3d axis = revolution.axis / axisLength;
                    const Vector3d normal = axis.cross(line->direction);
                    if (normal.magnitude() > 1e-12 && std::abs((line->origin - revolution.origin).dot(normal.normalised())) > 1e-9) {
                        return std::nullopt;
                    }
                    return round(widest(revolution.origin, axis));
                },
                [&](const surface::Extrusion& extrusion) -> std::optional<Lattice> {
                    if (std::holds_alternative<curve::Line>(extrusion.curve)) {
                        return std::nullopt;  // a plane
                    }
                    const Span span = spanOf(extrusion.curve);
                    if (!std::isfinite(span.low) || !std::isfinite(span.high) || !(span.high > span.low)) {
                        return std::nullopt;
                    }
                    Lattice out;
                    out.lines = divided(extrusion.curve, span.low, span.high, e);
                    if (span.periodic) {
                        out.lines.pop_back();
                        out.period = span.high - span.low;
                    }
                    return out;
                },
                [&](const surface::Spline& spline) -> std::optional<Lattice> {
                    // Straight one way (of degree 1 that way only): the lines
                    // across the other way where each row along it needs them.
                    if ((spline.uDegree == 1) == (spline.vDegree == 1)) {
                        return std::nullopt;
                    }
                    const std::size_t axis = spline.uDegree == 1 ? 1 : 0;
                    const std::vector<double>& knots = axis == 0 ? spline.uKnots : spline.vKnots;
                    const std::vector<double>& rowKnots = axis == 0 ? spline.vKnots : spline.uKnots;
                    const int degree = axis == 0 ? spline.uDegree : spline.vDegree;
                    const std::size_t count = axis == 0 ? spline.uCount : spline.vCount;
                    const std::size_t rowCount = axis == 0 ? spline.vCount : spline.uCount;
                    const double low = knots[static_cast<std::size_t>(degree)];
                    std::vector<double> rows;
                    for (std::size_t k = 1; k <= rowCount; ++k) {
                        if (rows.empty() || rowKnots[k] > rows.back()) {
                            rows.push_back(rowKnots[k]);
                        }
                    }
                    const Parametric& on = parametric(index);
                    const auto at = [&](double c, double w) { return axis == 0 ? on.at(c, w).point : on.at(w, c).point; };
                    const auto holds = [&](double a, double b) {
                        for (const double w : rows) {
                            const Vector3d pa = at(a, w);
                            const Vector3d pb = at(b, w);
                            for (int k = 1; k < 8; ++k) {
                                const double f = k / 8.0;
                                if ((at(a + (b - a) * f, w) - (pa + (pb - pa) * f)).magnitude() > e) {
                                    return false;
                                }
                            }
                        }
                        return true;
                    };
                    // Each line as far on from the last as the rows allow (found
                    // by doubling, then halving), and one at each kink (a knot as
                    // many times over as the degree).
                    std::vector<double> kinks;
                    for (std::size_t k = static_cast<std::size_t>(degree) + 1; k < count; ++k) {
                        std::size_t times = 1;
                        while (k + times <= count && knots[k + times] == knots[k]) {
                            ++times;
                        }
                        if (knots[k] > low && times >= static_cast<std::size_t>(degree) && (kinks.empty() || knots[k] > kinks.back())) {
                            kinks.push_back(knots[k]);
                        }
                    }
                    kinks.push_back(knots[count]);
                    Lattice out;
                    out.axis = axis;
                    out.lines.push_back(low);
                    double guess = (knots[count] - low) / 16.0;
                    for (const double end : kinks) {
                        while (out.lines.size() < 8192 && out.lines.back() < end) {
                            const double from = out.lines.back();
                            double good = from;
                            double bad = std::min(end, from + guess);
                            while (holds(from, bad) && bad < end) {
                                good = bad;
                                bad = std::min(end, from + 2.0 * (bad - from));
                            }
                            if (holds(from, bad)) {
                                good = bad;
                            } else {
                                for (int halving = 0; halving < 12 || good == from; ++halving) {
                                    const double middle = (good + bad) / 2.0;
                                    if (holds(from, middle)) {
                                        good = middle;
                                    } else {
                                        bad = middle;
                                    }
                                    if (halving > 60) {
                                        good = middle;
                                        break;
                                    }
                                }
                            }
                            guess = good - from;
                            out.lines.push_back(end - good <= 1e-12 * std::max(1.0, std::abs(end)) ? end : good);
                        }
                    }
                    if (const std::optional<double> period = axis == 0 ? on.uPeriod() : on.vPeriod()) {
                        out.lines.pop_back();
                        out.period = period;
                    }
                    return out;
                },
                [&](const auto&) -> std::optional<Lattice> { return std::nullopt; },
            },
            surface);
        if (made && made->lines.empty()) {
            made.reset();
        }
        if (made) {
            made->tolerance = 1e-9 * std::max(1.0, made->period.value_or(made->lines.back() - made->lines.front()));
        }
        return _lattices.emplace(index, std::move(made)).first->second ? &*_lattices[index] : nullptr;
    }

    std::optional<std::vector<std::array<std::uint32_t, 3>>> Mesher::sweptOnLattice(const std::vector<std::vector<Point2d>>& polygons,
                                                                                     const Lattice& lines, const Parametric& surface,
                                                                                     const std::vector<Vector3d>& places, double su, double sv) const {
        const std::size_t axis = lines.axis;
        const std::size_t other = 1 - axis;
        const double curvedScale = axis == 0 ? su : sv;
        const double straightScale = axis == 0 ? sv : su;
        // Laid with the way it bends up the sweep, each corner on a line
        // exactly there; turned (not mirrored) so that loops turn as they did.
        std::vector<Point2d> uvs;
        std::vector<std::vector<Point2d>> laid;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> sides;
        for (const auto& polygon : polygons) {
            std::vector<Point2d>& loop = laid.emplace_back();
            const auto first = static_cast<std::uint32_t>(uvs.size());
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                const Point2d& uv = polygon[i];
                const double c = lines.near(uv[axis]).value_or(uv[axis]);
                uvs.push_back(uv);
                const double straight = uv[other] * straightScale;
                loop.push_back(axis == 0 ? Point2d(-straight, c * curvedScale) : Point2d(straight, c * curvedScale));
                const auto k = static_cast<std::uint32_t>(first + i);
                sides.emplace_back(std::min(k, i + 1 < polygon.size() ? k + 1 : first), std::max(k, i + 1 < polygon.size() ? k + 1 : first));
            }
        }
        // Straight runs made straight, where rounding has them a hair apart.
        {
            double extent = 0.0;
            std::vector<double*> values;
            for (auto& loop : laid) {
                for (Point2d& point : loop) {
                    values.push_back(&point.x());
                    extent = std::max({extent, std::abs(point.x()), std::abs(point.y())});
                }
            }
            std::ranges::sort(values, {}, [](const double* value) { return *value; });
            const double tolerance = 1e-10 * std::max(1.0, extent);
            for (std::size_t i = 1; i < values.size(); ++i) {
                if (*values[i] - *values[i - 1] <= tolerance) {
                    *values[i] = *values[i - 1];
                }
            }
        }
        std::vector<Point2d> points;
        double region = 0.0;
        double size = 0.0;
        for (const auto& loop : laid) {
            points.insert(points.end(), loop.begin(), loop.end());
            double twice = 0.0;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2d& a = loop[i];
                const Point2d& b = loop[(i + 1) % loop.size()];
                twice += a.x() * b.y() - b.x() * a.y();
            }
            region += twice / 2.0;
            size += std::abs(twice) / 2.0;
        }
        auto triangles = triangulated(laid);
        // Covering the region once, none of them flat (three corners in a
        // line, where a run of them lies along a line of the lattice, would
        // leave a hole when dropped)…
        double covered = 0.0;
        double sizes = 0.0;
        for (const auto& [a, b, c] : triangles) {
            const double twice = (points[b].x() - points[a].x()) * (points[c].y() - points[a].y()) - (points[b].y() - points[a].y()) * (points[c].x() - points[a].x());
            if (!(std::abs(twice) > 1e-15 * size)) {
                return std::nullopt;
            }
            covered += twice / 2.0;
            sizes += std::abs(twice) / 2.0;
        }
        if (!(size > 0.0) || std::abs(covered - region) > 1e-9 * size || std::abs(sizes - region) > 1e-9 * size) {
            return std::nullopt;
        }
        // …each side of the polygons a side of as many triangles as it is of
        // polygons (where a polygon runs out along a line and back, the area
        // alone cannot tell)…
        std::ranges::sort(sides);
        if (!keepsSides(sides, triangles)) {
            return std::nullopt;
        }
        // …and within the allowed distance of the surface, across it (more
        // only by as much as its corners lie off it, where the file's edges
        // miss its surfaces by a little).
        const double limit = _maxError * (1.0 + 1e-6) + 1e-12;
        const auto off = [&](const Vector3d& p, const Point2d& near) {
            const Point2d uv = surface.parametersOf(p, near);
            return (surface.at(uv.x(), uv.y()).point - p).magnitude();
        };
        std::vector<double> cornerOff(places.size(), -1.0);
        const auto offAt = [&](std::uint32_t k) {
            if (cornerOff[k] < 0.0) {
                cornerOff[k] = off(places[k], uvs[k]);
            }
            return cornerOff[k];
        };
        for (const auto& corners : triangles) {
            const auto [a, b, c] = corners;
            if (!((places[b] - places[a]).cross(places[c] - places[a]).magnitude() > 1e-18)) {
                continue;
            }
            if (off((places[a] + places[b] + places[c]) / 3.0, (uvs[a] + uvs[b] + uvs[c]) / 3.0) > limit + std::max({offAt(a), offAt(b), offAt(c)})) {
                return std::nullopt;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t i = corners[k];
                const std::uint32_t j = corners[(k + 1) % 3];
                if (i < j && !std::ranges::binary_search(sides, std::pair{i, j}) &&
                    off((places[i] + places[j]) * 0.5, (uvs[i] + uvs[j]) * 0.5) > limit + std::max(offAt(i), offAt(j))) {
                    return std::nullopt;
                }
            }
        }
        return triangles;
    }

    Triangles Mesher::body(std::size_t index) {
        Triangles out;
        // First each sliver's edges made one, then each crossing of a face's
        // loops added to the edges there, so that every face along them has
        // it.
        for (const Geometry::Shell& shell : _geometry.bodies[index].shells) {
            for (const std::size_t f : shell.faces) {
                if (!_crossChecked[f]) {
                    sliverFace(f);
                }
            }
        }
        for (const Geometry::Shell& shell : _geometry.bodies[index].shells) {
            for (const std::size_t f : shell.faces) {
                crossLoops(f);
            }
        }
        for (const Geometry::Shell& shell : _geometry.bodies[index].shells) {
            for (const std::size_t f : shell.faces) {
                const std::size_t positions = out.positions.size();
                const std::size_t triangles = out.triangles.size();
                try {
                    face(f, shell.reversed, out);
                } catch (const Lattice::Runaway& runaway) {
                    // Whatever of the face was emitted taken back out.
                    out.positions.resize(positions);
                    out.normals.resize(positions);
                    out.triangles.resize(triangles);
                    out.faces.resize(triangles);
                    problem(std::format("has a face with {}, which this library cannot mesh, so it is left out", runaway.what()));
                }
            }
        }
        return out;
    }

    namespace {

        /// The point of triangle (a, b, c) nearest `p`.
        Vector3d nearestOn(const Vector3d& p, const Vector3d& a, const Vector3d& b, const Vector3d& c) {
            const Vector3d ab = b - a;
            const Vector3d ac = c - a;
            const Vector3d ap = p - a;
            const double d1 = ab.dot(ap);
            const double d2 = ac.dot(ap);
            if (d1 <= 0.0 && d2 <= 0.0) {
                return a;
            }
            const Vector3d bp = p - b;
            const double d3 = ab.dot(bp);
            const double d4 = ac.dot(bp);
            if (d3 >= 0.0 && d4 <= d3) {
                return b;
            }
            const double vc = d1 * d4 - d3 * d2;
            if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
                return a + ab * (d1 / (d1 - d3));
            }
            const Vector3d cp = p - c;
            const double d5 = ab.dot(cp);
            const double d6 = ac.dot(cp);
            if (d6 >= 0.0 && d5 <= d6) {
                return c;
            }
            const double vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
                return a + ac * (d2 / (d2 - d6));
            }
            const double va = d3 * d6 - d5 * d4;
            if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
                return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
            }
            const double sum = va + vb + vc;
            if (!(sum > 0.0)) {
                return a;
            }
            return a + ab * (vb / sum) + ac * (vc / sum);
        }

        /// The distance from `p` to the segment from `a` to `b`.
        double distanceToSegment(const Vector3d& p, const Vector3d& a, const Vector3d& b) {
            const Vector3d ab = b - a;
            const double length = ab.dot(ab);
            const double t = length > 0.0 ? std::clamp((p - a).dot(ab) / length, 0.0, 1.0) : 0.0;
            return (p - (a + ab * t)).magnitude();
        }

        /// Segments filed by the cubes of a grid they come within `reach` of,
        /// to find those near a point without looking at them all.
        class SegmentGrid {
        public:
            SegmentGrid(double reach) : _reach(reach), _size(2.0 * reach) {}

            void add(const Vector3d& a, const Vector3d& b) {
                const auto index = static_cast<std::uint32_t>(_segments.size());
                _segments.emplace_back(a, b);
                const auto low = cellOf(Vector3d(std::min(a.x(), b.x()), std::min(a.y(), b.y()), std::min(a.z(), b.z())) - Vector3d(_reach, _reach, _reach));
                const auto high = cellOf(Vector3d(std::max(a.x(), b.x()), std::max(a.y(), b.y()), std::max(a.z(), b.z())) + Vector3d(_reach, _reach, _reach));
                for (std::int64_t x = low[0]; x <= high[0]; ++x) {
                    for (std::int64_t y = low[1]; y <= high[1]; ++y) {
                        for (std::int64_t z = low[2]; z <= high[2]; ++z) {
                            _cells[key({x, y, z})].push_back(index);
                        }
                    }
                }
            }

            /// Whether some segment comes within the reach of `p`.
            [[nodiscard]] bool near(const Vector3d& p) const {
                const auto found = _cells.find(key(cellOf(p)));
                if (found == _cells.end()) {
                    return false;
                }
                return std::ranges::any_of(found->second, [&](std::uint32_t i) { return distanceToSegment(p, _segments[i].first, _segments[i].second) < _reach; });
            }

        private:
            [[nodiscard]] std::array<std::int64_t, 3> cellOf(const Vector3d& p) const {
                return {static_cast<std::int64_t>(std::floor(p.x() / _size)), static_cast<std::int64_t>(std::floor(p.y() / _size)),
                        static_cast<std::int64_t>(std::floor(p.z() / _size))};
            }
            static std::uint64_t key(const std::array<std::int64_t, 3>& cell) {
                constexpr std::uint64_t mask = (std::uint64_t{1} << 21) - 1;
                return (static_cast<std::uint64_t>(cell[0]) & mask) | ((static_cast<std::uint64_t>(cell[1]) & mask) << 21) |
                       ((static_cast<std::uint64_t>(cell[2]) & mask) << 42);
            }

            double _reach = 0.0;
            double _size = 0.0;
            std::vector<std::pair<Vector3d, Vector3d>> _segments;
            std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> _cells;
        };

    }  // namespace

    bool Mesher::sphereFace(std::size_t index, const surface::Sphere& sphere, bool inReversedShell, Triangles& out) {
        const Geometry::Face& face = _geometry.faces[index];
        const Vector3d& centre = sphere.frame.origin;
        const double r = sphere.radius;
        if (!(r > 0.0)) {
            return false;
        }
        const double e = _maxError;
        const Icosphere& ball = icosphereWithin(r, e);
        // Turned so that the triangles face out of the body.
        const bool flip = !face.sameSense != inReversedShell;
        const auto inFrame = [&](const Vector3d& unit) { return sphere.frame.x * unit.x() + sphere.frame.y * unit.y() + sphere.frame.z * unit.z(); };
        const auto emit = [&](const std::vector<Vector3d>& places, const std::vector<std::array<std::uint32_t, 3>>& triangles) {
            const auto base = static_cast<std::uint32_t>(out.positions.size());
            for (const Vector3d& place : places) {
                const Vector3d normal = (place - centre).normalised();
                out.positions.push_back(place);
                out.normals.push_back(flip ? -normal : normal);
            }
            for (auto [a, b, c] : triangles) {
                if (flip) {
                    std::swap(b, c);
                }
                if (places[a] == places[b] || places[b] == places[c] || places[c] == places[a]) {
                    continue;  // two corners at one point: no sides but a pair that cancel
                }
                out.triangles.push_back({base + a, base + b, base + c});
                out.faces.push_back(index);
            }
        };

        // --- its loops as seen from outside the sphere, without its seams ---------
        // An edge the face takes twice is a seam within it, not a side of it.
        std::map<std::size_t, int> uses;
        for (const auto& loop : face.loops) {
            for (const Geometry::Use& use : loop) {
                ++uses[use.edge];
            }
        }
        struct Piece {
            std::size_t from = 0;
            std::size_t to = 0;
            std::vector<Vector3d> points;
            std::size_t loop = 0;
        };
        std::vector<Piece> pieces;
        for (std::size_t l = 0; l < face.loops.size(); ++l) {
            std::vector<Geometry::Use> ordered = face.loops[l];
            if (!face.sameSense) {
                std::ranges::reverse(ordered);
                for (Geometry::Use& use : ordered) {
                    use.forward = !use.forward;
                }
            }
            for (const Geometry::Use& use : ordered) {
                if (uses[use.edge] > 1) {
                    continue;
                }
                const auto* points = edgePoints(use.edge);
                if (!points || points->size() < 2) {
                    return false;
                }
                const Geometry::Edge& edge = _geometry.edges[use.edge];
                Piece& piece = pieces.emplace_back(Piece{use.forward ? edge.start : edge.end, use.forward ? edge.end : edge.start, *points, l});
                if (!use.forward) {
                    std::ranges::reverse(piece.points);
                }
            }
        }
        // The sides left joined end to start into loops again: those a seam
        // parted, and those (as round a band) a seam joined into one.
        const auto meets = [&](const Piece& a, const Piece& b) {
            return a.to == b.from || (_geometry.vertices[a.to] - _geometry.vertices[b.from]).magnitude() <= samePoint;
        };
        std::vector<std::vector<Vector3d>> cycles;
        std::vector<bool> taken(pieces.size(), false);
        for (std::size_t first = 0; first < pieces.size(); ++first) {
            if (taken[first]) {
                continue;
            }
            std::vector<Vector3d> cycle;
            std::size_t at = first;
            bool closed = false;
            for (std::size_t step = 0; step < pieces.size(); ++step) {
                taken[at] = true;
                cycle.insert(cycle.end(), pieces[at].points.begin(), pieces[at].points.end() - 1);
                if (meets(pieces[at], pieces[first])) {
                    closed = true;
                    break;
                }
                // The next side of its loop if it starts where this ends, else any.
                std::optional<std::size_t> next;
                if (at + 1 < pieces.size() && !taken[at + 1] && pieces[at + 1].loop == pieces[at].loop && meets(pieces[at], pieces[at + 1])) {
                    next = at + 1;
                }
                for (std::size_t k = 0; k < pieces.size() && !next; ++k) {
                    if (!taken[k] && meets(pieces[at], pieces[k])) {
                        next = k;
                    }
                }
                if (!next) {
                    return false;
                }
                at = *next;
            }
            if (!closed) {
                return false;
            }
            // Corners repeated by edges with no length (at a pole) dropped.
            std::vector<Vector3d> kept;
            for (const Vector3d& p : cycle) {
                if (kept.empty() || (p - kept.back()).magnitude() > samePoint) {
                    kept.push_back(p);
                }
            }
            while (kept.size() > 1 && (kept.back() - kept.front()).magnitude() <= samePoint) {
                kept.pop_back();
            }
            if (kept.size() >= 3) {
                cycles.push_back(std::move(kept));
            }
        }

        // --- the whole sphere: the icosphere as it is ------------------------------
        if (cycles.empty()) {
            std::vector<Vector3d> places;
            places.reserve(ball.points.size());
            for (const Vector3d& unit : ball.points) {
                places.push_back(centre + inFrame(unit) * r);
            }
            emit(places, ball.triangles);
            return true;
        }

        // --- part of it: seen from a point of the sphere outside the face ---------
        // Stereographic projection from that point keeps circles circles, so
        // that Delaunay triangles in the plane are those of the sphere (the
        // faces of the points' hull), the icosphere's own where the face has
        // its points; and it keeps the loops turning as they turn seen from
        // outside, so that the face lies to their left.
        const auto unitOf = [&](const Vector3d& p) { return (p - centre) / r; };
        std::vector<Vector3d> candidates;
        Vector3d mean;
        std::size_t count = 0;
        for (const auto& cycle : cycles) {
            Vector3d middle;
            for (const Vector3d& p : cycle) {
                middle += unitOf(p);
            }
            mean += middle;
            count += cycle.size();
            if (middle.magnitude() > 1e-3 * static_cast<double>(cycle.size())) {
                candidates.push_back(middle.normalised());
                candidates.push_back(-middle.normalised());
            }
        }
        if (mean.magnitude() > 1e-3 * static_cast<double>(count)) {
            candidates.push_back(mean.normalised());
            candidates.push_back(-mean.normalised());
        }
        for (const Vector3d& corner : icosphere(1).points) {
            candidates.push_back(inFrame(corner));
        }
        // Furthest from the loops first, where the plane stretches least.
        std::vector<std::pair<double, Vector3d>> ranked;
        for (const Vector3d& candidate : candidates) {
            double nearest = 2.0;
            for (const auto& cycle : cycles) {
                for (const Vector3d& p : cycle) {
                    nearest = std::min(nearest, 1.0 - candidate.dot(unitOf(p).normalised()));
                }
            }
            ranked.emplace_back(nearest, candidate);
        }
        std::ranges::stable_sort(ranked, std::ranges::greater{}, &std::pair<double, Vector3d>::first);
        struct View {
            Vector3d from;
            Vector3d first;
            Vector3d second;
        };
        const auto viewFrom = [](const Vector3d& from) {
            const Vector3d across = std::abs(from.x()) < 0.6 ? Vector3d(1.0, 0.0, 0.0) : Vector3d(0.0, 1.0, 0.0);
            const Vector3d first = (across - from * across.dot(from)).normalised();
            return View{from, first, from.cross(first)};
        };
        // In the plane, the axes taken second then first: seen from the side
        // away from the point projected from, as the face is seen from outside.
        const auto project = [&](const View& view, const Vector3d& p) {
            const Vector3d unit = unitOf(p);
            const double away = std::max(1.0 - unit.dot(view.from), 1e-300);
            return Point2d(unit.dot(view.second) * r / away, unit.dot(view.first) * r / away);
        };
        std::optional<View> chosen;
        std::vector<std::vector<Point2d>> loops;
        for (const auto& [nearest, candidate] : ranked) {
            if (!(nearest > 1e-6)) {
                break;
            }
            const View view = viewFrom(candidate);
            std::vector<std::vector<Point2d>> projected;
            double twiceArea = 0.0;
            for (const auto& cycle : cycles) {
                std::vector<Point2d>& loop = projected.emplace_back();
                for (const Vector3d& p : cycle) {
                    loop.push_back(project(view, p));
                }
                for (std::size_t i = 0; i < loop.size(); ++i) {
                    const Point2d& a = loop[i];
                    const Point2d& b = loop[(i + 1) % loop.size()];
                    twiceArea += a.x() * b.y() - b.x() * a.y();
                }
            }
            // Bounded, so outside the face, when the loops add area.
            if (twiceArea > 0.0) {
                chosen = view;
                loops = std::move(projected);
                break;
            }
        }
        if (!chosen) {
            return false;
        }
        double extent = 0.0;
        std::vector<Vector3d> places;
        for (std::size_t c = 0; c < cycles.size(); ++c) {
            places.insert(places.end(), cycles[c].begin(), cycles[c].end());
            for (const Point2d& point : loops[c]) {
                extent = std::max({extent, std::abs(point.x()), std::abs(point.y())});
            }
        }
        const double near = 1e-9 * std::max(1.0, extent);
        ConstrainedTriangulation mesh(loops);
        if (mesh.triangles().empty() || mesh.points().size() != places.size()) {
            return false;
        }
        const auto add = [&](const Vector3d& place, std::optional<std::uint32_t> from) {
            if (mesh.points().size() >= mostPoints || mesh.points().size() != places.size()) {
                return false;
            }
            if (mesh.insert(project(*chosen, place), near, from)) {
                places.push_back(place);
                return true;
            }
            return false;
        };

        // The icosphere's points inside the face, but for those so near its
        // sides that they would make slivers there.
        SegmentGrid sides(0.5 * ball.longestSide * r);
        for (const auto& cycle : cycles) {
            for (std::size_t i = 0; i < cycle.size(); ++i) {
                sides.add(cycle[i], cycle[(i + 1) % cycle.size()]);
            }
        }
        for (const Vector3d& unit : ball.points) {
            const Vector3d direction = inFrame(unit);
            if (direction.dot(chosen->from) > 1.0 - 1e-9) {
                continue;
            }
            const Vector3d place = centre + direction * r;
            if (!sides.near(place)) {
                add(place, std::nullopt);
            }
        }

        // Points added between the icosphere's and the sides wherever a
        // triangle still comes more than the allowed distance inside: on the
        // sphere straight out from the middle of its longest side that does
        // (no side along an edge), else from its nearest point to the centre.
        for (int round = 0; round < mostRounds; ++round) {
            std::vector<std::pair<Vector3d, std::uint32_t>> wanted;
            for (const auto& triangle : mesh.triangles()) {
                const auto [a, b, c] = triangle.corners;
                if (r - (nearestOn(centre, places[a], places[b], places[c]) - centre).magnitude() <= e) {
                    continue;
                }
                std::optional<Vector3d> towards;
                double longest = 0.0;
                for (std::size_t side = 0; side < 3; ++side) {
                    if (triangle.boundary[side]) {
                        continue;
                    }
                    const Vector3d& p = places[triangle.corners[side]];
                    const Vector3d& q = places[triangle.corners[(side + 1) % 3]];
                    const Vector3d middle = (p + q) * 0.5;
                    if (r - (middle - centre).magnitude() > e && (q - p).magnitude() > longest) {
                        longest = (q - p).magnitude();
                        towards = middle - centre;
                    }
                }
                if (!towards) {
                    towards = nearestOn(centre, places[a], places[b], places[c]) - centre;
                }
                if (towards->magnitude() > 1e-12 * r) {
                    wanted.emplace_back(centre + towards->normalised() * r, a);
                }
            }
            std::size_t added = 0;
            for (const auto& [place, from] : wanted) {
                added += add(place, from) ? 1U : 0U;
            }
            if (!added) {
                break;
            }
        }
        std::vector<std::array<std::uint32_t, 3>> triangles;
        triangles.reserve(mesh.triangles().size());
        for (const auto& triangle : mesh.triangles()) {
            triangles.push_back(triangle.corners);
        }
        emit(places, triangles);
        return true;
    }

    bool Mesher::face(std::size_t index, bool inReversedShell, Triangles& out) {
        const Geometry::Face& face = _geometry.faces[index];
        if (!face.problem.empty()) {
            problem(face.problem + ", so the face is left out");
            return false;
        }
        if (!face.surface) {
            problem("has a face on a surface this library cannot mesh, so the face is left out");
            return false;
        }
        const auto fail = [&](std::string_view why) {
            problem(std::format("has a face {}, which this library cannot mesh, so it is left out", why));
            return false;
        };
        // A face whose loops go along each of their sides as often one way as
        // the other (a face of no width, between two faces that meet across
        // it, along twin edges) bounds nothing: it has no triangles.  (Not
        // one taking an edge twice on a surface closed round, where that is
        // a seam: a whole sphere's loop is one.)
        {
            std::map<std::pair<std::array<double, 3>, std::array<double, 3>>, int> sides;
            std::vector<std::size_t> edges;
            bool followed = !face.loops.empty();
            for (const auto& loop : face.loops) {
                for (const Geometry::Use& use : loop) {
                    edges.push_back(use.edge);
                    const auto* points = followed ? edgePoints(use.edge) : nullptr;
                    if (!points) {
                        followed = false;
                        break;
                    }
                    for (std::size_t i = 0; i + 1 < points->size(); ++i) {
                        std::array a{(*points)[i].x(), (*points)[i].y(), (*points)[i].z()};
                        std::array b{(*points)[i + 1].x(), (*points)[i + 1].y(), (*points)[i + 1].z()};
                        if (a != b) {
                            const bool along = (a < b) == use.forward;
                            sides[std::minmax(a, b)] += along ? 1 : -1;
                        }
                    }
                }
            }
            std::ranges::sort(edges);
            const bool seamless = std::ranges::adjacent_find(edges) == edges.end() || std::holds_alternative<surface::Plane>(_geometry.surfaces[*face.surface]);
            if (followed && seamless && std::ranges::all_of(sides, [](const auto& side) { return side.second == 0; })) {
                return true;
            }
        }
        // A sphere (or part of one) from an icosphere, unless its loops are
        // more than that can follow.
        if (const auto* sphere = std::get_if<surface::Sphere>(&_geometry.surfaces[*face.surface]); sphere && sphereFace(index, *sphere, inReversedShell, out)) {
            return true;
        }
        if (face.loops.empty()) {
            return fail("with no edges");
        }
        const Parametric& surface = parametric(*face.surface);
        const Lattice* const lines = lattice(*face.surface);
        const std::optional<double> uPeriod = surface.uPeriod();
        const std::optional<double> vPeriod = surface.vPeriod();
        const double e = _maxError;

        // --- each edge laid on the surface's parameters ---------------------------
        struct Laid {
            std::size_t edge = 0;
            std::vector<Vector3d> points;
            std::vector<Point2d> uv;
            /// For each point, 1 where u means nothing there, 2 where v does not.
            std::vector<std::uint8_t> fails;
            /// 1 or 2: a seam at the low or high end of u's period; 3 or 4 of v's.
            int seam = 0;
        };
        std::vector<std::vector<Laid>> loops;
        std::map<std::size_t, int> uses;
        for (const auto& loop : face.loops) {
            // As seen from the side the surface's normal points to.
            std::vector<Geometry::Use> ordered = loop;
            if (!face.sameSense) {
                std::ranges::reverse(ordered);
                for (Geometry::Use& use : ordered) {
                    use.forward = !use.forward;
                }
            }
            std::vector<Laid>& laidLoop = loops.emplace_back();
            std::optional<double> seedU;
            std::optional<double> seedV;
            for (const Geometry::Use& use : ordered) {
                const auto* points = edgePoints(use.edge);
                if (!points) {
                    return fail("with an edge on a curve this library cannot follow");
                }
                Laid laid;
                laid.edge = use.edge;
                laid.points = *points;
                if (!use.forward) {
                    std::ranges::reverse(laid.points);
                }
                for (const Vector3d& p : laid.points) {
                    std::optional<Point2d> seed;
                    if (seedU || seedV) {
                        seed = Point2d(seedU.value_or(0.0), seedV.value_or(0.0));
                    }
                    Point2d uv = surface.parametersOf(p, seed);
                    if (!seedU && uPeriod && seed) {
                        uv.x() = std::fmod(std::fmod(uv.x(), *uPeriod) + *uPeriod, *uPeriod);
                    }
                    if (!seedV && vPeriod && seed) {
                        uv.y() = std::fmod(std::fmod(uv.y(), *vPeriod) + *vPeriod, *vPeriod);
                    }
                    std::uint8_t fails = 0;
                    for (const Parametric::Pole& pole : surface.poles()) {
                        if ((p - pole.point).magnitude() <= poleTolerance) {
                            if (pole.vFails) {
                                fails |= 2;
                                uv.x() = pole.at;
                            } else {
                                fails |= 1;
                                uv.y() = pole.at;
                            }
                        }
                    }
                    if (!(fails & 1)) {
                        seedU = uv.x();
                    }
                    if (!(fails & 2)) {
                        seedV = uv.y();
                    }
                    laid.uv.push_back(uv);
                    laid.fails.push_back(fails);
                }
                ++uses[use.edge];
                laidLoop.push_back(std::move(laid));
            }
        }

        // --- seams: an edge used twice, along u or v, at either end of the period --
        for (auto& loop : loops) {
            for (Laid& laid : loop) {
                if (uses[laid.edge] != 2) {
                    continue;
                }
                std::optional<double> uLow;
                std::optional<double> uHigh;
                std::optional<double> vLow;
                std::optional<double> vHigh;
                std::optional<double> uFirst;
                std::optional<double> uLast;
                std::optional<double> vFirst;
                std::optional<double> vLast;
                for (std::size_t i = 0; i < laid.uv.size(); ++i) {
                    if (!(laid.fails[i] & 1)) {
                        uLow = std::min(uLow.value_or(laid.uv[i].x()), laid.uv[i].x());
                        uHigh = std::max(uHigh.value_or(laid.uv[i].x()), laid.uv[i].x());
                        uFirst = uFirst.value_or(laid.uv[i].x());
                        uLast = laid.uv[i].x();
                    }
                    if (!(laid.fails[i] & 2)) {
                        vLow = std::min(vLow.value_or(laid.uv[i].y()), laid.uv[i].y());
                        vHigh = std::max(vHigh.value_or(laid.uv[i].y()), laid.uv[i].y());
                        vFirst = vFirst.value_or(laid.uv[i].y());
                        vLast = laid.uv[i].y();
                    }
                }
                if (uPeriod && uLow && vFirst && *uHigh - *uLow <= 1e-6 * *uPeriod && *vLast != *vFirst) {
                    laid.seam = *vLast > *vFirst ? 2 : 1;
                } else if (vPeriod && vLow && uFirst && *vHigh - *vLow <= 1e-6 * *vPeriod && *uLast != *uFirst) {
                    laid.seam = *uLast > *uFirst ? 3 : 4;
                }
            }
        }

        // --- each loop's corners, each edge moved by periods to follow on ----------
        struct Assembled {
            Polygon corners;
            std::vector<std::uint8_t> fails;
            /// Whether both uses of a seam are in it: then the face is what it
            /// bounds, whichever way it turns.
            bool seamed = false;
        };
        std::vector<Assembled> assembled;
        const auto sameParameter = [](double a, double b, std::optional<double> period) {
            return std::abs(a - b) <= 1e-7 * std::max({1.0, std::abs(a), std::abs(b), period.value_or(0.0)});
        };
        std::map<std::size_t, std::pair<double, std::size_t>> seamAt;
        for (std::size_t loopIndex = 0; loopIndex < loops.size(); ++loopIndex) {
            const auto& loop = loops[loopIndex];
            Assembled a;
            std::optional<double> lastU;
            std::optional<double> lastV;
            for (const Laid& laid : loop) {
                std::array<double, 2> by{0.0, 0.0};
                for (int axis = 0; axis < 2; ++axis) {
                    const std::optional<double> period = axis == 0 ? uPeriod : vPeriod;
                    if (!period) {
                        continue;
                    }
                    const auto bit = static_cast<std::uint8_t>(axis == 0 ? 1 : 2);
                    std::optional<double> first;
                    for (std::size_t i = 0; i < laid.uv.size() && !first; ++i) {
                        if (!(laid.fails[i] & bit)) {
                            first = laid.uv[i][static_cast<std::size_t>(axis)];
                        }
                    }
                    if (!first) {
                        continue;
                    }
                    const bool seamHere = axis == 0 ? (laid.seam == 1 || laid.seam == 2) : (laid.seam == 3 || laid.seam == 4);
                    const std::optional<double>& last = axis == 0 ? lastU : lastV;
                    std::optional<double> target;
                    if (seamHere) {
                        // A period from its other use: on the side the edge
                        // before leads to, or where that does not say, the side
                        // the way it runs says (high going up the period).
                        if (const auto found = seamAt.find(laid.edge); found != seamAt.end()) {
                            const double up = found->second.first + *period;
                            const double down = found->second.first - *period;
                            const bool high = laid.seam == 2 || laid.seam == 4;
                            if (last && std::abs(std::abs(*last - up) - std::abs(*last - down)) > 0.25 * *period) {
                                target = std::abs(*last - up) < std::abs(*last - down) ? up : down;
                            } else {
                                target = high ? up : down;
                            }
                            a.seamed = a.seamed || found->second.second == loopIndex;
                        }
                    }
                    if (!target && last) {
                        target = *last;
                    }
                    if (target) {
                        by[static_cast<std::size_t>(axis)] = *period * std::round((*target - *first) / *period);
                    }
                    if (seamHere && !seamAt.contains(laid.edge)) {
                        seamAt.emplace(laid.edge, std::pair{*first + by[static_cast<std::size_t>(axis)], loopIndex});
                    }
                }
                for (std::size_t i = 0; i < laid.points.size(); ++i) {
                    Corner corner{Point2d(laid.uv[i].x() + by[0], laid.uv[i].y() + by[1]), laid.points[i], false};
                    const std::uint8_t fails = laid.fails[i];
                    if (!a.corners.empty() && a.corners.back().point == corner.point) {
                        const Corner& previous = a.corners.back();
                        const std::uint8_t previousFails = a.fails.back();
                        const bool sameU = (fails & 1) || (previousFails & 1) || sameParameter(previous.uv.x(), corner.uv.x(), uPeriod);
                        const bool sameV = (fails & 2) || (previousFails & 2) || sameParameter(previous.uv.y(), corner.uv.y(), vPeriod);
                        if (sameU && sameV) {
                            a.fails.back() |= fails;
                            continue;
                        }
                    }
                    a.corners.push_back(corner);
                    a.fails.push_back(fails);
                }
                for (std::size_t i = laid.uv.size(); i-- > 0;) {
                    if (!(laid.fails[i] & 1)) {
                        lastU = laid.uv[i].x() + by[0];
                        break;
                    }
                }
                for (std::size_t i = laid.uv.size(); i-- > 0;) {
                    if (!(laid.fails[i] & 2)) {
                        lastV = laid.uv[i].y() + by[1];
                        break;
                    }
                }
            }
            if (a.corners.size() >= 2) {
                assembled.push_back(std::move(a));
            }
        }

        // --- closed loops, and chains winding round a period -----------------------
        std::vector<Polygon> closedLoops;
        bool anySeamed = false;
        std::vector<Chain> uChains;
        std::vector<Chain> vChains;
        for (Assembled& a : assembled) {
            int uWay = 0;
            int vWay = 0;
            const Corner& front = a.corners.front();
            const Corner& back = a.corners.back();
            if (front.point == back.point) {
                const bool uKnown = !(a.fails.front() & 1) && !(a.fails.back() & 1);
                const bool vKnown = !(a.fails.front() & 2) && !(a.fails.back() & 2);
                const double du = uKnown ? back.uv.x() - front.uv.x() : 0.0;
                const double dv = vKnown ? back.uv.y() - front.uv.y() : 0.0;
                if (uPeriod && std::abs(std::abs(du) - *uPeriod) <= 1e-3 * *uPeriod) {
                    uWay = du > 0.0 ? 1 : -1;
                }
                if (vPeriod && std::abs(std::abs(dv) - *vPeriod) <= 1e-3 * *vPeriod) {
                    vWay = dv > 0.0 ? 1 : -1;
                }
                if (!uWay && !vWay) {
                    a.fails.front() |= a.fails.back();
                    a.corners.pop_back();
                    a.fails.pop_back();
                }
            }
            if (uWay && vWay) {
                return fail("with a loop winding round its surface both ways");
            }
            // Poles: a corner where u (or v) means nothing becomes two, taking it
            // from the corners either side, joined along the pole.
            const bool cyclic = !uWay && !vWay;
            const std::size_t n = a.corners.size();
            Polygon expanded;
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint8_t fails = a.fails[i];
                if (!fails) {
                    expanded.push_back(a.corners[i]);
                    continue;
                }
                if (fails == 3) {
                    continue;
                }
                const auto defined = [&](std::size_t from, bool forward) -> std::optional<std::size_t> {
                    for (std::size_t step = 1; step < n; ++step) {
                        std::size_t k = 0;
                        if (forward) {
                            if (!cyclic && from + step >= n) {
                                return std::nullopt;
                            }
                            k = (from + step) % n;
                        } else {
                            if (!cyclic && step > from) {
                                return std::nullopt;
                            }
                            k = (from + n - step) % n;
                        }
                        if (!(a.fails[k] & fails)) {
                            return k;
                        }
                    }
                    return std::nullopt;
                };
                const auto before = defined(i, false);
                const auto after = defined(i, true);
                const std::size_t axis = fails == 1 ? 0 : 1;
                Corner first = a.corners[i];
                Corner second = a.corners[i];
                if (before) {
                    first.uv[axis] = a.corners[*before].uv[axis];
                }
                if (after) {
                    second.uv[axis] = a.corners[*after].uv[axis];
                }
                if (!before) {
                    first.uv[axis] = second.uv[axis];
                }
                if (!after) {
                    second.uv[axis] = first.uv[axis];
                }
                const bool apart = !sameParameter(first.uv[axis], second.uv[axis], axis == 0 ? uPeriod : vPeriod);
                first.freeNext = apart;
                expanded.push_back(first);
                if (apart) {
                    expanded.push_back(second);
                }
            }
            if (uWay) {
                uChains.push_back(Chain{std::move(expanded), uWay});
            } else if (vWay) {
                vChains.push_back(Chain{std::move(expanded), vWay});
            } else if (expanded.size() >= 3) {
                closedLoops.push_back(std::move(expanded));
                anySeamed = anySeamed || a.seamed;
            }
        }
        if (!uChains.empty() && !vChains.empty()) {
            return fail("with loops winding round its surface both ways");
        }

        // --- how finely to divide free sides ----------------------------------------
        double uLow = std::numeric_limits<double>::infinity();
        double uHigh = -uLow;
        double vLow = uLow;
        double vHigh = -uLow;
        double uSpeed = 0.0;
        double vSpeed = 0.0;
        std::size_t speeds = 0;
        const auto measure = [&](const Polygon& polygon) {
            for (const Corner& corner : polygon) {
                uLow = std::min(uLow, corner.uv.x());
                uHigh = std::max(uHigh, corner.uv.x());
                vLow = std::min(vLow, corner.uv.y());
                vHigh = std::max(vHigh, corner.uv.y());
                const SurfacePoint s = surface.at(corner.uv.x(), corner.uv.y());
                uSpeed = std::max(uSpeed, s.du.magnitude());
                vSpeed = std::max(vSpeed, s.dv.magnitude());
                ++speeds;
            }
        };
        for (const Polygon& polygon : closedLoops) {
            measure(polygon);
        }
        for (const Chain& chain : uChains) {
            measure(chain.corners);
        }
        for (const Chain& chain : vChains) {
            measure(chain.corners);
        }
        if (!speeds) {
            return fail("whose loops have no extent");
        }
        if (uPeriod && !uChains.empty()) {
            uHigh = std::max(uHigh, uLow + *uPeriod);
        }
        if (vPeriod && !vChains.empty()) {
            vHigh = std::max(vHigh, vLow + *vPeriod);
        }
        for (const Parametric::Pole& pole : surface.poles()) {
            if (!pole.vFails) {
                vLow = std::min(vLow, pole.at);
                vHigh = std::max(vHigh, pole.at);
            } else {
                uLow = std::min(uLow, pole.at);
                uHigh = std::max(uHigh, pole.at);
            }
        }
        const auto stepOf = [&](bool alongV) {
            const std::vector<double> grid = surface.gridLines(alongV, alongV ? vLow : uLow, alongV ? vHigh : uHigh, e);
            if (grid.size() >= 2) {
                return grid[1] - grid[0];
            }
            const double speed = alongV ? vSpeed : uSpeed;
            const double extent = alongV ? vHigh - vLow : uHigh - uLow;
            if (!(speed > 0.0)) {
                return extent > 0.0 ? extent : 1.0;
            }
            // As though it bent as a circle as wide as the face is far.
            return std::min(extent > 0.0 ? extent : 1.0, angleStep(speed, e));
        };
        const double uStep = stepOf(false);
        const double vStep = stepOf(true);

        /// The free corners inside a straight cut from `from` to `to`, each
        /// side a step at most and within the allowed distance of the surface.
        const auto cut = [&](const Point2d& from, const Point2d& to) {
            Polygon corners;
            const auto pieces = static_cast<std::size_t>(
                std::clamp(std::max(std::abs(to.x() - from.x()) / uStep, std::abs(to.y() - from.y()) / vStep), 1.0, 4096.0));
            std::vector<Point2d> along;
            for (std::size_t k = 0; k <= pieces; ++k) {
                along.push_back(from + (to - from) * (static_cast<double>(k) / static_cast<double>(pieces)));
            }
            Vector3d previous = surface.at(from.x(), from.y()).point;
            const auto divide = [&](this const auto& self, const Point2d& a, const Vector3d& pa, const Point2d& b, const Vector3d& pb, int depth) -> void {
                const Point2d m = (a + b) * 0.5;
                const Vector3d pm = surface.at(m.x(), m.y()).point;
                if (depth < 16 && (pm - (pa + pb) * 0.5).magnitude() > e) {
                    self(a, pa, m, pm, depth + 1);
                    self(m, pm, b, pb, depth + 1);
                    return;
                }
                corners.push_back(Corner{b, pb, true});
            };
            for (std::size_t k = 1; k < along.size(); ++k) {
                const Vector3d next = surface.at(along[k].x(), along[k].y()).point;
                divide(along[k - 1], previous, along[k], next, 0);
                previous = next;
            }
            corners.pop_back();  // `to` itself
            if (lines) {
                // A corner where it crosses each line of the lattice too.
                const std::size_t axis = lines->axis;
                const double span = to[axis] - from[axis];
                Polygon merged;
                std::size_t next = 0;
                const auto fraction = [&](const Point2d& uv) {
                    const Vector2d whole = to - from;
                    return (uv - from).dot(whole) / whole.dot(whole);
                };
                for (const double line : lines->between(from[axis], to[axis])) {
                    const double f = (line - from[axis]) / span;
                    while (next < corners.size() && fraction(corners[next].uv) < f - 1e-12) {
                        merged.push_back(corners[next++]);
                    }
                    while (next < corners.size() && fraction(corners[next].uv) <= f + 1e-12) {
                        ++next;  // as good as on the line
                    }
                    Point2d uv = from + (to - from) * f;
                    uv[axis] = line;
                    merged.push_back(Corner{uv, surface.at(uv.x(), uv.y()).point, true});
                }
                merged.insert(merged.end(), corners.begin() + static_cast<std::ptrdiff_t>(next), corners.end());
                corners = std::move(merged);
            }
            return corners;
        };

        // --- the regions to triangulate --------------------------------------------
        std::vector<Polygon> polygons;
        if (uChains.empty() && vChains.empty()) {
            if (closedLoops.empty()) {
                return fail("whose loops have no extent");
            }
            // All in one period: each loop moved by periods to lie by the largest.
            std::size_t largest = 0;
            for (std::size_t i = 0; i < closedLoops.size(); ++i) {
                if (std::abs(signedArea(closedLoops[i])) > std::abs(signedArea(closedLoops[largest]))) {
                    largest = i;
                }
            }
            const auto centre = [](const Polygon& polygon) {
                Point2d sum;
                for (const Corner& corner : polygon) {
                    sum += corner.uv;
                }
                return sum / static_cast<double>(polygon.size());
            };
            const Point2d middle = centre(closedLoops[largest]);
            for (Polygon& polygon : closedLoops) {
                const Point2d c = centre(polygon);
                shift(polygon, uPeriod ? *uPeriod * std::round((middle.x() - c.x()) / *uPeriod) : 0.0,
                      vPeriod ? *vPeriod * std::round((middle.y() - c.y()) / *vPeriod) : 0.0);
            }
            polygons = std::move(closedLoops);
            // Where each pole of v's ends (from below), for a whole period cut
            // open from one to the other.
            std::vector<const Parametric::Pole*> ends;
            for (const Parametric::Pole& pole : surface.poles()) {
                if (!pole.vFails) {
                    ends.push_back(&pole);
                }
            }
            std::ranges::sort(ends, {}, [](const Parametric::Pole* pole) { return pole->at; });
            // (On a surface closed round u but open in v, with no poles to
            // close it, holes would leave a face without end: the file has its
            // loops the wrong way round, and they are outlines.)
            if (!anySeamed && std::ranges::none_of(polygons, [](const Polygon& polygon) { return signedArea(polygon) > 0.0; }) && uPeriod &&
                (vPeriod || ends.size() >= 2)) {
                // Holes in a surface closed all round: the outline is a whole
                // period, cut open along u = u0 (and v = v0, or from pole to pole).
                // Each cut through a gap between the holes.
                const auto gapIn = [&](std::size_t axis, double period) {
                    std::vector<std::pair<double, double>> taken;
                    for (const Polygon& hole : polygons) {
                        double low = std::numeric_limits<double>::infinity();
                        double high = -low;
                        for (const Corner& corner : hole) {
                            low = std::min(low, corner.uv[axis]);
                            high = std::max(high, corner.uv[axis]);
                        }
                        const double start = low - period * std::floor(low / period);
                        taken.emplace_back(start, start + (high - low));
                    }
                    std::ranges::sort(taken);
                    double best = taken.front().first - 0.5 * period;
                    double widest = -1.0;
                    double reach = -std::numeric_limits<double>::infinity();
                    for (std::size_t i = 0; i < taken.size(); ++i) {
                        reach = std::max(reach, taken[i].second);
                        const double next = i + 1 < taken.size() ? taken[i + 1].first : taken.front().first + period;
                        if (next - reach > widest) {
                            widest = next - reach;
                            best = (reach + next) / 2.0;
                        }
                    }
                    return best;
                };
                const double u0 = gapIn(0, *uPeriod);
                const double vb = vPeriod ? gapIn(1, *vPeriod) : ends.front()->at;
                const double vt = vPeriod ? vb + *vPeriod : ends.back()->at;
                for (Polygon& hole : polygons) {
                    const Point2d first = hole.front().uv;
                    shift(hole, -*uPeriod * std::floor((first.x() - u0) / *uPeriod), vPeriod ? -*vPeriod * std::floor((first.y() - vb) / *vPeriod) : 0.0);
                }
                const double u1 = u0 + *uPeriod;
                const Vector3d low = vPeriod ? surface.at(u0, vb).point : ends.front()->point;
                const Vector3d high = vPeriod ? low : ends.back()->point;
                const Polygon up = cut(Point2d(u0, vb), Point2d(u0, vt));
                const Polygon along = vPeriod ? cut(Point2d(u0, vb), Point2d(u1, vb)) : Polygon{};
                Polygon window;
                window.push_back(Corner{Point2d(u0, vb), low, true});
                for (Corner corner : along) {
                    window.push_back(corner);
                }
                window.push_back(Corner{Point2d(u1, vb), low, true});
                for (Corner corner : up) {
                    corner.uv.x() = u1;
                    window.push_back(corner);
                }
                window.push_back(Corner{Point2d(u1, vt), high, true});
                for (auto corner = along.rbegin(); corner != along.rend(); ++corner) {
                    window.push_back(Corner{Point2d(corner->uv.x(), vt), corner->point, true});
                }
                window.push_back(Corner{Point2d(u0, vt), high, true});
                for (auto corner = up.rbegin(); corner != up.rend(); ++corner) {
                    window.push_back(*corner);
                }
                polygons.insert(polygons.begin(), std::move(window));
                uLow = std::min(uLow, u0);
                uHigh = std::max(uHigh, u1);
                vLow = std::min(vLow, vb);
                vHigh = std::max(vHigh, vt);
            }
        } else {
            const bool swapped = !vChains.empty();
            std::vector<Chain> chains = swapped ? std::move(vChains) : std::move(uChains);
            std::vector<Polygon> holes = std::move(closedLoops);
            std::vector<UPole> poles;
            for (const Parametric::Pole& pole : surface.poles()) {
                if (pole.vFails == swapped) {
                    poles.push_back(UPole{pole.at, pole.point});
                }
            }
            if (swapped) {
                for (Chain& chain : chains) {
                    chain.corners = swappedAxes(chain.corners, false);
                    chain.way = -chain.way;
                }
                for (Polygon& hole : holes) {
                    hole = swappedAxes(hole, true);
                }
            }
            const auto swappedCut = [&](const Point2d& from, const Point2d& to) {
                if (!swapped) {
                    return cut(from, to);
                }
                Polygon unswapped = cut(Point2d(from.y(), from.x()), Point2d(to.y(), to.x()));
                for (Corner& corner : unswapped) {
                    corner.uv = Point2d(corner.uv.y(), corner.uv.x());
                }
                return unswapped;
            };
            auto made = bands(std::move(chains), std::move(holes), swapped ? *vPeriod : *uPeriod, swapped ? uPeriod : vPeriod, poles, swappedCut);
            if (!made) {
                return fail("whose loops wind round its surface in a way this library cannot follow");
            }
            polygons = std::move(*made);
            if (swapped) {
                for (Polygon& polygon : polygons) {
                    polygon = swappedAxes(polygon, true);
                }
            }
        }

        // Free sides at a pole divided along it (each point the pole's).
        for (Polygon& polygon : polygons) {
            Polygon divided;
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                const Corner& a = polygon[i];
                const Corner& b = polygon[(i + 1) % polygon.size()];
                divided.push_back(a);
                if (!a.freeNext || !(a.point == b.point)) {
                    continue;
                }
                const auto pieces = static_cast<std::size_t>(
                    std::clamp(std::ceil(std::max(std::abs(b.uv.x() - a.uv.x()) / uStep, std::abs(b.uv.y() - a.uv.y()) / vStep)), 1.0, 4096.0));
                std::vector<double> fractions;
                for (std::size_t k = 1; k < pieces; ++k) {
                    fractions.push_back(static_cast<double>(k) / static_cast<double>(pieces));
                }
                // And where it crosses each line of the lattice.
                std::vector<std::pair<double, double>> onLines;
                if (lines && b.uv[lines->axis] != a.uv[lines->axis]) {
                    const std::size_t axis = lines->axis;
                    for (const double line : lines->between(a.uv[axis], b.uv[axis])) {
                        onLines.emplace_back((line - a.uv[axis]) / (b.uv[axis] - a.uv[axis]), line);
                    }
                    std::erase_if(fractions, [&](double f) {
                        return std::ranges::any_of(onLines, [&](const auto& on) { return std::abs(on.first - f) <= 1e-12; });
                    });
                }
                std::vector<std::pair<double, std::optional<double>>> along;
                for (const double f : fractions) {
                    along.emplace_back(f, std::nullopt);
                }
                for (const auto& [f, line] : onLines) {
                    along.emplace_back(f, line);
                }
                std::ranges::sort(along, {}, [](const auto& entry) { return entry.first; });
                for (const auto& [f, line] : along) {
                    Point2d uv = a.uv + (b.uv - a.uv) * f;
                    if (line) {
                        uv[lines->axis] = *line;
                    }
                    divided.push_back(Corner{uv, a.point, true});
                }
            }
            polygon = std::move(divided);
        }
        std::erase_if(polygons, [](const Polygon& polygon) { return polygon.size() < 3; });
        if (polygons.empty()) {
            return fail("whose loops have no extent");
        }
        // A plane whose loops cross (each crossing now a corner of both sides
        // there): each region as many times as the loops go round it, turned
        // over where they go round it the other way, so that the triangles
        // keep each side as the loops run along it.
        std::optional<std::vector<std::array<std::uint32_t, 3>>> wound;
        if (_crossed[index] && uChains.empty() && vChains.empty()) {
            std::vector<std::vector<Point2d>> laid;
            for (const Polygon& polygon : polygons) {
                std::vector<Point2d>& loop = laid.emplace_back();
                for (const Corner& corner : polygon) {
                    loop.push_back(corner.uv);
                }
            }
            const ConstrainedTriangulation mesh(laid, ConstrainedTriangulation::Winding{});
            if (!mesh.triangles().empty()) {
                wound.emplace();
                for (std::size_t t = 0; t < mesh.triangles().size(); ++t) {
                    const auto [a, b, c] = mesh.triangles()[t].corners;
                    const int times = mesh.windings()[t];
                    for (int k = 0; k < std::abs(times); ++k) {
                        wound->push_back(times > 0 ? std::array{a, b, c} : std::array{a, c, b});
                    }
                }
            }
        }
        // Each turning as its depth among the others says: outlines
        // counter-clockwise, holes clockwise.
        for (std::size_t i = 0; i < polygons.size() && !wound; ++i) {
            std::size_t depth = 0;
            for (std::size_t j = 0; j < polygons.size(); ++j) {
                if (j != i && inside(polygons[i], polygons[j])) {
                    ++depth;
                }
            }
            if ((depth % 2 == 0) != (signedArea(polygons[i]) > 0.0)) {
                polygons[i] = reversed(polygons[i], true);
            }
        }

        // --- triangulated, in parameters scaled to be about as long as in space -----
        double su = 0.0;
        double sv = 0.0;
        std::size_t counted = 0;
        for (const Polygon& polygon : polygons) {
            for (const Corner& corner : polygon) {
                const SurfacePoint s = surface.at(corner.uv.x(), corner.uv.y());
                su += s.du.magnitude();
                sv += s.dv.magnitude();
                ++counted;
            }
        }
        su = su > 0.0 ? su / static_cast<double>(counted) : 1.0;
        sv = sv > 0.0 ? sv / static_cast<double>(counted) : 1.0;
        std::vector<std::vector<Point2d>> scaled;
        std::vector<Point2d> uvs;
        std::vector<Vector3d> places;
        double extent = 0.0;
        for (const Polygon& polygon : polygons) {
            std::vector<Point2d>& loop = scaled.emplace_back();
            for (const Corner& corner : polygon) {
                loop.emplace_back(corner.uv.x() * su, corner.uv.y() * sv);
                uvs.push_back(corner.uv);
                places.push_back(corner.point);
                extent = std::max({extent, std::abs(loop.back().x()), std::abs(loop.back().y())});
            }
        }
        const double near = 1e-9 * std::max(1.0, extent);
        // Coordinates that differ only by rounding made one, so that a run of
        // corners along a line of constant u or v is straight for the sweep.
        for (int axis = 0; axis < 2; ++axis) {
            std::vector<double*> values;
            for (auto& loop : scaled) {
                for (Point2d& point : loop) {
                    values.push_back(&point[static_cast<std::size_t>(axis)]);
                }
            }
            std::ranges::sort(values, {}, [](const double* value) { return *value; });
            const double tolerance = 1e-10 * std::max(1.0, extent);
            for (std::size_t i = 1; i < values.size(); ++i) {
                if (*values[i] - *values[i - 1] <= tolerance) {
                    *values[i] = *values[i - 1];
                }
            }
        }

        std::vector<std::array<std::uint32_t, 3>> triangles;
        // Bending one way only: a sweep between the lines of its lattice, which
        // needs no points inside.
        bool swept = false;
        if (wound) {
            triangles = std::move(*wound);
        } else if (lines) {
            std::vector<std::vector<Point2d>> laid;
            for (const Polygon& polygon : polygons) {
                std::vector<Point2d>& loop = laid.emplace_back();
                for (const Corner& corner : polygon) {
                    loop.push_back(corner.uv);
                }
            }
            if (auto made = sweptOnLattice(laid, *lines, surface, places, su, sv)) {
                triangles = std::move(*made);
                swept = true;
                ++_sweptFaces;
            }
        }
        if (!swept && !wound) {
            // Constrained Delaunay even on a plane, where a run of corners along
            // a line would otherwise leave slivers with no area.
            ConstrainedTriangulation mesh(scaled);
            // Points numbered as the triangulation numbers them, their places
            // known before they are added, for preferring() to measure.
            const auto add = [&](const Point2d& uv, std::optional<std::uint32_t> from) {
                if (mesh.points().size() >= mostPoints || mesh.points().size() != uvs.size()) {
                    return false;
                }
                uvs.push_back(uv);
                places.push_back(surface.at(uv.x(), uv.y()).point);
                if (mesh.insert(Point2d(uv.x() * su, uv.y() * sv), near, from)) {
                    return true;
                }
                uvs.pop_back();
                places.pop_back();
                return false;
            };
            // A grid across the region, where the surface bends both ways.
            const bool curved = !surface.plane();
            const std::vector<double> uLines = curved ? surface.gridLines(false, uLow, uHigh, e) : std::vector<double>{};
            const std::vector<double> vLines = curved ? surface.gridLines(true, vLow, vHigh, e) : std::vector<double>{};
            if (!uLines.empty() && !vLines.empty()) {
                const double margin = 0.3 * uStep;
                for (const double v : vLines) {
                    if (v < vLow + 0.3 * vStep || v > vHigh - 0.3 * vStep) {
                        continue;
                    }
                    std::vector<double> crossings;
                    for (const Polygon& polygon : polygons) {
                        for (std::size_t i = 0; i < polygon.size(); ++i) {
                            const Point2d& a = polygon[i].uv;
                            const Point2d& b = polygon[(i + 1) % polygon.size()].uv;
                            if ((a.y() > v) != (b.y() > v)) {
                                crossings.push_back(a.x() + (b.x() - a.x()) * (v - a.y()) / (b.y() - a.y()));
                            }
                        }
                    }
                    std::ranges::sort(crossings);
                    for (std::size_t k = 0; k + 1 < crossings.size(); k += 2) {
                        for (const double u : uLines) {
                            if (u > crossings[k] + margin && u < crossings[k + 1] - margin) {
                                add(Point2d(u, v), std::nullopt);
                            }
                        }
                    }
                }
            }
            // Points added where an edge's middle or a triangle's centre strays,
            // an edge flipped only for a shorter one on the surface: Delaunay in
            // the parameters is not Delaunay on the surface, and its flips could
            // bring back as long an edge as a point split, round after round.
            // Never for a triangle with no area on the surface, such as one with
            // two corners at a pole, which would be left out.
            mesh.preferring([&](std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
                const double old = (places[a] - places[b]).magnitude();
                if (!((places[c] - places[d]).magnitude() < old * (1.0 - 1e-9))) {
                    return false;
                }
                const auto twiceArea = [&](std::uint32_t i, std::uint32_t j, std::uint32_t k) {
                    return (places[j] - places[i]).cross(places[k] - places[i]).magnitude();
                };
                const double least = 1e-9 * old * old;
                return twiceArea(c, a, d) > least && twiceArea(d, b, c) > least;
            });
            std::unordered_set<std::uint64_t> settledEdges;
            std::unordered_set<std::uint64_t> settledTriangles;
            for (int round = 0; curved && round < mostRounds; ++round) {
                // Each point with a corner beside it, to look for it from.
                std::vector<std::pair<Point2d, std::uint32_t>> wanted;
                const auto& current = mesh.triangles();
                for (std::size_t t = 0; t < current.size(); ++t) {
                    const auto& triangle = current[t];
                    bool split = false;
                    for (std::size_t side = 0; side < 3; ++side) {
                        if (triangle.boundary[side] || (triangle.across[side] >= 0 && static_cast<std::size_t>(triangle.across[side]) < t)) {
                            continue;
                        }
                        const std::uint32_t a = triangle.corners[side];
                        const std::uint32_t b = triangle.corners[(side + 1) % 3];
                        const std::uint64_t key = edgeKey(a, b);
                        if (settledEdges.contains(key)) {
                            continue;
                        }
                        const Point2d middle = (uvs[a] + uvs[b]) * 0.5;
                        if ((surface.at(middle.x(), middle.y()).point - (places[a] + places[b]) * 0.5).magnitude() > e) {
                            wanted.emplace_back(middle, a);
                            split = true;
                        } else {
                            settledEdges.insert(key);
                        }
                    }
                    if (split) {
                        continue;
                    }
                    const auto [a, b, c] = triangle.corners;
                    const std::uint64_t key = triangleKey(a, b, c);
                    if (settledTriangles.contains(key)) {
                        continue;
                    }
                    const Point2d centre = (uvs[a] + uvs[b] + uvs[c]) / 3.0;
                    if ((surface.at(centre.x(), centre.y()).point - (places[a] + places[b] + places[c]) / 3.0).magnitude() > e) {
                        wanted.emplace_back(centre, a);
                    } else {
                        settledTriangles.insert(key);
                    }
                }
                std::size_t added = 0;
                for (const auto& [uv, from] : wanted) {
                    added += add(uv, from) ? 1U : 0U;
                }
                if (!added) {
                    break;
                }
            }
            for (const auto& triangle : mesh.triangles()) {
                triangles.push_back(triangle.corners);
            }
        }

        // --- onto the surface, facing out ------------------------------------------
        const bool flip = !face.sameSense != inReversedShell;
        const auto base = static_cast<std::uint32_t>(out.positions.size());
        std::vector<bool> lacking(uvs.size(), false);
        for (std::size_t i = 0; i < uvs.size(); ++i) {
            const SurfacePoint s = surface.at(uvs[i].x(), uvs[i].y());
            Vector3d normal = s.normal();
            const double length = normal.magnitude();
            if (!(length > 1e-9 * s.du.magnitude() * s.dv.magnitude()) || !(length > 0.0)) {
                lacking[i] = true;
                normal = Vector3d();
            } else {
                normal = normal / (flip ? -length : length);
            }
            out.positions.push_back(places[i]);
            out.normals.push_back(normal);
        }
        for (auto [a, b, c] : triangles) {
            if (flip) {
                std::swap(b, c);
            }
            // Two corners at one point (at a pole, or either side of a seam):
            // nothing to see, and its sides but one pair that cancel.  A
            // triangle with no area but three corners apart stays, its
            // sides another's.
            if (places[a] == places[b] || places[b] == places[c] || places[c] == places[a]) {
                continue;
            }
            const Vector3d area = (places[b] - places[a]).cross(places[c] - places[a]);
            for (const std::uint32_t k : {a, b, c}) {
                if (lacking[k]) {
                    out.normals[base + k] += area;
                }
            }
            out.triangles.push_back({base + a, base + b, base + c});
            out.faces.push_back(index);
        }
        for (std::size_t i = 0; i < uvs.size(); ++i) {
            if (lacking[i]) {
                out.normals[base + i] = out.normals[base + i].normalised();
            }
        }
        return true;
    }

}  // namespace qicad::detail::step
