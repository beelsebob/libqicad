// Meshing the faces of boundary representations.  Each edge is divided once,
// along its curve, so that both faces it bounds share its points.  Each face's
// loops are laid on its surface's parameters (u, v): a seam edge (used twice)
// at either end of the period, an edge through a pole (where u means nothing)
// taking u from its neighbours, and a face that winds round a periodic surface
// cut open from loop to loop (or to a pole).  The region the loops bound there
// is triangulated, points added inside it until no edge's middle or
// triangle's centre strays more than the allowed distance from the surface,
// and the triangles taken back onto the surface.
#include "Detail/StepMeshing.hpp"

#include <algorithm>
#include <string>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <unordered_set>
#include <utility>

#include "Detail/Triangulation.hpp"

namespace kicad::detail::step {

    namespace {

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
                const Corner& last = polygon.back();
                const Corner& first = polygon.front();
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

    Mesher::Mesher(const Geometry& geometry, double maxError)
        : _geometry(geometry), _maxError(maxError), _edges(geometry.edges.size()), _edgeDone(geometry.edges.size(), false) {}

    void Mesher::problem(const std::string& text) {
        if (std::ranges::find(_problems, text) == _problems.end()) {
            _problems.push_back(text);
        }
    }

    const Parametric& Mesher::parametric(std::size_t surface) {
        auto found = _surfaces.find(surface);
        if (found == _surfaces.end()) {
            found = _surfaces.emplace(surface, Parametric(_geometry.surfaces[surface])).first;
        }
        return found->second;
    }

    const std::vector<Vector3d>* Mesher::edgePoints(std::size_t index) {
        if (_edgeDone[index]) {
            return _edges[index] ? &*_edges[index] : nullptr;
        }
        _edgeDone[index] = true;
        const Geometry::Edge& edge = _geometry.edges[index];
        if (!edge.curve) {
            return nullptr;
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
                _edges[index] = std::vector<Vector3d>{start, end};
                return &*_edges[index];
            }
            t0 = edge.sameSense ? span.low : span.high;
            t1 = edge.sameSense ? span.high : span.low;
        }
        const std::vector<double> along = divided(curve, t0, t1, _maxError);
        std::vector<Vector3d> points;
        points.reserve(along.size());
        points.push_back(start);
        for (std::size_t i = 1; i + 1 < along.size(); ++i) {
            points.push_back(evaluate(curve, along[i]).point);
        }
        points.push_back(end);
        _edges[index] = std::move(points);
        return &*_edges[index];
    }

    Triangles Mesher::body(std::size_t index) {
        Triangles out;
        for (const Geometry::Shell& shell : _geometry.bodies[index].shells) {
            for (const std::size_t f : shell.faces) {
                face(f, shell.reversed, out);
            }
        }
        return out;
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
        if (face.loops.empty()) {
            return fail("with no edges");
        }
        const Parametric& surface = parametric(*face.surface);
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
            const std::vector<double> lines = surface.gridLines(alongV, alongV ? vLow : uLow, alongV ? vHigh : uHigh, e);
            if (lines.size() >= 2) {
                return lines[1] - lines[0];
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
            Polygon out;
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
                out.push_back(Corner{b, pb, true});
            };
            for (std::size_t k = 1; k < along.size(); ++k) {
                const Vector3d next = surface.at(along[k].x(), along[k].y()).point;
                divide(along[k - 1], previous, along[k], next, 0);
                previous = next;
            }
            out.pop_back();  // `to` itself
            return out;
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
            if (!anySeamed && std::ranges::none_of(polygons, [](const Polygon& polygon) { return signedArea(polygon) > 0.0; }) && uPeriod) {
                // Holes in a surface closed all round: the outline is a whole
                // period, cut open along u = u0 (and v = v0, or from pole to pole).
                std::vector<const Parametric::Pole*> ends;
                for (const Parametric::Pole& pole : surface.poles()) {
                    if (!pole.vFails) {
                        ends.push_back(&pole);
                    }
                }
                std::ranges::sort(ends, {}, [](const Parametric::Pole* pole) { return pole->at; });
                if (!vPeriod && ends.size() < 2) {
                    return fail("whose loops bound no region");
                }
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
                Polygon out = cut(Point2d(from.y(), from.x()), Point2d(to.y(), to.x()));
                for (Corner& corner : out) {
                    corner.uv = Point2d(corner.uv.y(), corner.uv.x());
                }
                return out;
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
                for (std::size_t k = 1; k < pieces; ++k) {
                    divided.push_back(Corner{a.uv + (b.uv - a.uv) * (static_cast<double>(k) / static_cast<double>(pieces)), a.point, true});
                }
            }
            polygon = std::move(divided);
        }
        std::erase_if(polygons, [](const Polygon& polygon) { return polygon.size() < 3; });
        if (polygons.empty()) {
            return fail("whose loops have no extent");
        }
        // Each turning as its depth among the others says: outlines
        // counter-clockwise, holes clockwise.
        for (std::size_t i = 0; i < polygons.size(); ++i) {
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
        {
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
                    added += add(uv, from) ? 1 : 0;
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
            const Vector3d area = (places[b] - places[a]).cross(places[c] - places[a]);
            if (!(area.magnitude() > 1e-18)) {
                continue;  // at a pole, or along a seam: nothing to see
            }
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

}  // namespace kicad::detail::step
