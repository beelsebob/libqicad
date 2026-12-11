// Uniting a STEP part's prisms (see StepFusion.hpp).  The slabs' regions and
// the flat faces between them come from plane booleans, whose results meet
// only to within their tolerance: here points within the file's uncertainty
// of one another are made one, so that no edge is shorter than that, and each
// edge is cut where another's end lies on it, so that every face meets its
// neighbours along the same edges, each used once each way.
#include "Detail/StepFusion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>

#include "Detail/ThreadPool.hpp"
#include "QiCad/Geometry/BoxTree.hpp"

namespace qicad::detail::step {

    namespace {

        using geo::BRep2d;
        using Curve = BRep2d::Edge;

        /// The file's uncertainty (Step.cpp), a nanometre, the board file's
        /// resolution.  Heights closer than it are one height, and points
        /// about as close one vertex (sameVertex), so that no edge is shorter
        /// than it.  A curve then ends about within it of its vertex, as the
        /// file's readers take the two, but where a point on it cuts it
        /// (onCurve).
        constexpr double uncertainty = 1e-6;

        /// How near points must be to be one vertex: within the uncertainty,
        /// with room for rounding, so that neighbours on a board's nanometre
        /// grid, side by side or corner to corner, are always one rather than
        /// one or two as the last bits fall.  The booleans leave knots of
        /// such points where outlines cross within the grid, and a crack
        /// between neighbours has no width to speak of.
        constexpr double sameVertex = 1.5 * uncertainty;

        /// How near a point must lie to a curve to cut it: the point's vertex
        /// is within sameVertex of it, and it within the plane booleans'
        /// own tolerance of the curve, which is less (BRep::defaultTolerance(),
        /// under the uncertainty anywhere within a metre of the origin).
        constexpr double onCurve = 2.0 * uncertainty;

        /// How near the middles of two curves between the same two vertices
        /// must be for the two to be one: as different booleans found it, it
        /// may end anywhere within sameVertex of each vertex.  A curve
        /// from a vertex back to it reaching no further than this from its
        /// start is a speck, not a closed curve.
        constexpr double sameCurve = 4.0 * uncertainty;

        geo::Box2d boxOf(const Curve& curve) {
            return std::visit([](const auto& e) { return geo::Box2d{e.boundingBox()}; }, curve);
        }

        geo::Box2d grown(const geo::Box2d& box, double by) { return {box.min() - Vector2d(by, by), box.max() + Vector2d(by, by)}; }

        bool contains(const geo::Box2d& box, const Point2d& p) {
            return p.x() >= box.min().x() && p.x() <= box.max().x() && p.y() >= box.min().y() && p.y() <= box.max().y();
        }

        /// A curve's size, near enough to tell an empty one.
        double extentOf(const Curve& curve) {
            const Point2d start = BRep2d::startPoint(curve);
            return std::max((BRep2d::endPoint(curve) - start).magnitude(), (BRep2d::pointAlong(curve, 0.5) - start).magnitude());
        }

        Point2d middleOf(const Curve& curve) { return BRep2d::pointAlong(curve, 0.5); }

        /// `curve`, an elliptical arc that is circular (as Step.cpp tells one)
        /// made a circular arc, so that one circle is split alike wherever
        /// it is found.
        Curve circular(const Curve& curve) {
            if (const auto* arc = std::get_if<geo::EllipseArc2d>(&curve); arc && std::abs(arc->radii.x() - arc->radii.y()) <= 1e-9) {
                return geo::Arc2d{arc->center, arc->radii.x(), arc->rotation + arc->start, arc->sweep};
            }
            return curve;
        }

        /// A closed curve in two: a circle or an ellipse at its own fixed
        /// places, so that the same one is split alike wherever it is found,
        /// and a face swept along either half needs no seam.
        std::array<Curve, 2> halves(const Curve& curve) {
            return std::visit(
                [&](const auto& e) -> std::array<Curve, 2> {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Arc2d> || std::is_same_v<E, geo::EllipseArc2d>) {
                        const double turn = e.sweep.radians() >= 0.0 ? std::numbers::pi : -std::numbers::pi;
                        E first = e;
                        E second = e;
                        first.start = geo::Angled::radians(0.0);
                        first.sweep = geo::Angled::radians(turn);
                        second.start = geo::Angled::radians(turn);
                        second.sweep = geo::Angled::radians(turn);
                        return {first, second};
                    } else {
                        return {BRep2d::part(curve, 0.0, 0.5), BRep2d::part(curve, 0.5, 1.0)};
                    }
                },
                curve);
        }

        /// Whether `region` is no more than a sliver the booleans left,
        /// nowhere wider than a few times the uncertainty.
        bool negligible(const BRep2d& region) {
            const geo::Box2d box = region.boundingBox();
            return std::abs(region.signedArea()) <= 4.0 * uncertainty * (box.size().x() + box.size().y());
        }

        /// A point well inside `region` (one of BRep2d::components()): in
        /// from the middle of the longest edge of its outer loop.
        std::optional<Point2d> inside(const BRep2d& region) {
            if (region.loops.empty() || region.loops.front().edges.empty()) {
                return std::nullopt;
            }
            const auto& edges = region.loops.front().edges;
            const Curve& longest = *std::ranges::max_element(edges, {}, extentOf);
            const Point2d middle = middleOf(longest);
            const Vector2d along = BRep2d::runningAt(longest, 0.5);
            if (!(along.magnitude() > 0.0)) {
                return std::nullopt;
            }
            // The outer loop turns anticlockwise: its inside is on the left.
            const Vector2d left = Vector2d(-along.y(), along.x()) * (1.0 / along.magnitude());
            const geo::Box2d box = region.boundingBox();
            for (double step = std::max(box.size().x(), box.size().y()) / 64.0; step > 1e-12; step /= 4.0) {
                const Point2d p = middle + left * step;
                if (region.windingAt(p) != 0) {
                    return p;
                }
            }
            return std::nullopt;
        }

        /// Points within `tolerance` of one another made one.  Every point is
        /// gathered first, and those within it of one another, and of those
        /// within it of them, are grouped, so that where a point is found
        /// first makes no difference: a point a booleans' rounding away from
        /// another is one with whatever that one is one with.  The first of a
        /// group gathered stands for the rest.
        class Points {
        public:
            explicit Points(double tolerance) : _tolerance(tolerance) {}

            /// `p`, before settle().
            void gather(const Point2d& p) {
                const auto [x, y] = cellOf(p);
                std::vector<std::size_t>& cell = _cells[key(x, y)];
                for (const std::size_t i : cell) {
                    if (_raw[i] == p) {
                        return;
                    }
                }
                cell.push_back(_raw.size());
                _raw.push_back(p);
            }

            /// The gathered points grouped, each group one point.
            void settle() {
                std::vector<std::size_t> parent(_raw.size());
                std::iota(parent.begin(), parent.end(), std::size_t{0});
                const auto find = [&](std::size_t x) {
                    while (parent[x] != x) {
                        x = parent[x] = parent[parent[x]];
                    }
                    return x;
                };
                for (std::size_t i = 0; i < _raw.size(); ++i) {
                    near(_raw[i], [&](std::size_t j) {
                        if (j != i) {
                            const std::size_t a = find(i);
                            const std::size_t b = find(j);
                            if (a != b) {
                                parent[std::max(a, b)] = std::min(a, b);
                            }
                        }
                    });
                }
                _pointOf.assign(_raw.size(), 0);
                std::vector<std::size_t> pointOfRoot(_raw.size(), _raw.size());
                for (std::size_t i = 0; i < _raw.size(); ++i) {
                    const std::size_t root = find(i);
                    if (pointOfRoot[root] == _raw.size()) {
                        pointOfRoot[root] = _points.size();
                        _points.push_back(_raw[root]);
                    }
                    _pointOf[i] = pointOfRoot[root];
                }
            }

            /// The point `p` is one with: that of the nearest gathered point,
            /// or, for one not gathered and near none, a point of its own.
            std::size_t of(const Point2d& p) {
                std::optional<std::size_t> best;
                double nearest = _tolerance;
                near(p, [&](std::size_t i) {
                    if (const double d = (_raw[i] - p).magnitude(); d <= nearest) {
                        nearest = d;
                        best = i;
                    }
                });
                if (!best) {
                    gather(p);
                    best = _raw.size() - 1;
                    _pointOf.push_back(_points.size());
                    _points.push_back(p);
                }
                return _pointOf[*best];
            }

            [[nodiscard]] const Point2d& operator[](std::size_t i) const { return _points[i]; }

            [[nodiscard]] std::size_t size() const { return _points.size(); }

            /// Point `i` moved to `p`, once every point has been found.
            void move(std::size_t i, const Point2d& p) { _points[i] = p; }

        private:
            /// Each gathered point within the tolerance of `p`.
            template <typename F>
            void near(const Point2d& p, F&& visit) const {
                const auto [x, y] = cellOf(p);
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        const auto found = _cells.find(key(x + dx, y + dy));
                        if (found == _cells.end()) {
                            continue;
                        }
                        for (const std::size_t i : found->second) {
                            if ((_raw[i] - p).magnitude() <= _tolerance) {
                                visit(i);
                            }
                        }
                    }
                }
            }

            [[nodiscard]] std::pair<std::int64_t, std::int64_t> cellOf(const Point2d& p) const {
                return {static_cast<std::int64_t>(std::floor(p.x() / _tolerance)), static_cast<std::int64_t>(std::floor(p.y() / _tolerance))};
            }

            static std::uint64_t key(std::int64_t x, std::int64_t y) {
                return static_cast<std::uint64_t>(x) * 0x9E3779B97F4A7C15ull ^ (static_cast<std::uint64_t>(y) + 0x632BE59BD9B4E019ull);
            }

            double _tolerance;
            std::vector<Point2d> _raw;
            std::vector<std::size_t> _pointOf;
            std::vector<Point2d> _points;
            std::unordered_map<std::uint64_t, std::vector<std::size_t>> _cells;
        };

        /// A curve between two of the points.
        struct Run {
            Curve curve;
            std::size_t from = 0;
            std::size_t to = 0;
        };

        /// A closed run of curves, each from where the one before ends.
        using Loop = std::vector<Run>;

        /// A flat face's loops, the outer one first.
        using Area = std::vector<Loop>;

        /// A region's component, or a slab's boundary, as each loop's curves.
        using Component = std::vector<std::vector<Curve>>;

        /// The shell of one piece: `regions[i]` from `levels[i]` to
        /// `levels[i + 1]`, each piece of one sharing area with the next.
        class Builder {
        public:
            Builder(std::span<const double> levels, std::span<const BRep2d> regions) : _levels(levels), _regions(regions), _points(sameVertex) {}

            /// None where the faces fail to meet edge for edge.
            std::optional<Shell> build() {
                const std::size_t m = _regions.size();
                // The flat faces at each height, up where only the slab below
                // has the area, down where only the one above has it, and
                // each slab's boundary, as curves, their points all gathered
                // before any is made one with another.
                // The regions found side by side, their points then gathered
                // in order.
                std::vector<BRep2d> upRegions(m + 1);
                std::vector<BRep2d> downRegions(m + 1);
                threadPool().forEach(m + 1, [&](std::size_t j) {
                    const BRep2d* below = j > 0 ? &_regions[j - 1] : nullptr;
                    const BRep2d* above = j < m ? &_regions[j] : nullptr;
                    upRegions[j] = !below ? BRep2d{} : !above ? *below : below->subtracted(*above);
                    downRegions[j] = !above ? BRep2d{} : !below ? *above : above->subtracted(*below);
                });
                std::vector<std::vector<Component>> ups(m + 1);
                std::vector<std::vector<Component>> downs(m + 1);
                for (std::size_t j = 0; j <= m; ++j) {
                    ups[j] = gathered(upRegions[j]);
                    downs[j] = gathered(downRegions[j]);
                }
                std::vector<Component> slabs(m);
                for (std::size_t i = 0; i < m; ++i) {
                    for (const auto& loop : _regions[i].loops) {
                        slabs[i].push_back(gathered(loop));
                    }
                }
                _points.settle();
                _ups.resize(m + 1);
                _downs.resize(m + 1);
                for (std::size_t j = 0; j <= m; ++j) {
                    if (!areas(ups[j], _ups[j]) || !areas(downs[j], _downs[j])) {
                        return std::nullopt;
                    }
                }
                _slabs.resize(m);
                for (std::size_t i = 0; i < m; ++i) {
                    std::vector<Loop> loops;
                    for (const auto& curves : slabs[i]) {
                        auto loop = prepared(curves);
                        if (!loop) {
                            return std::nullopt;
                        }
                        if (!loop->empty()) {
                            loops.push_back(std::move(*loop));
                        }
                    }
                    if (auto clean = cleaned(loops)) {
                        loops = std::move(*clean);
                    }
                    _slabs[i] = std::move(loops);
                }
                index();
                snapped();
                columns();
                flats();
                if (!paired()) {
                    return std::nullopt;
                }
                return assembled();
            }

        private:
            /// What a flat edge's use is: the top of a side face below its
            /// height or the bottom of one above, or on a face up or down.
            enum class Kind { Below, Above, Up, Down };

            /// An edge as a face's loop runs it, before the edges are joined:
            /// a flat one (`_flats`) or one up a slab's side (`_risers`).
            struct Use {
                bool rising = false;
                std::size_t edge = 0;
                bool forward = true;
                Kind kind = Kind::Up;
            };

            struct Face {
                std::optional<Curve> side;
                double bottom = 0.0;
                double top = 0.0;
                bool up = true;
                std::vector<std::vector<Use>> loops;
            };

            /// A piece of a slab's boundary at a height.
            struct Flat {
                std::size_t level = 0;
                Run run;
            };

            /// Up the side of slab `slab` at point `at`.
            struct Riser {
                std::size_t slab = 0;
                std::size_t at = 0;
            };

            /// An edge of a slab's boundary running on up through slabs `first` to `last`.
            struct Column {
                Run run;
                std::size_t first = 0;
                std::size_t last = 0;
                /// In each of those slabs, the loop and place of the edge.
                std::vector<std::pair<std::size_t, std::size_t>> at;
            };

            /// The points a height's faces and edges meet at, found by box.
            struct Level {
                std::vector<std::size_t> points;
                geo::BoxTree<2, double> tree;
            };

            /// A loop's curves, as prepared() takes them, their ends (and
            /// the middle of one that comes back to its start) gathered.
            std::vector<Curve> gathered(const BRep2d::Loop& loop) {
                std::vector<Curve> curves;
                for (const Curve& curve : offsetsJoined(loop).edges) {
                    curves.push_back(circular(curve));
                }
                if (curves.size() == 1) {
                    const auto [first, second] = halves(curves.front());
                    curves = {first, second};
                }
                for (const Curve& curve : curves) {
                    const Point2d start = BRep2d::startPoint(curve);
                    const Point2d end = BRep2d::endPoint(curve);
                    _points.gather(start);
                    _points.gather(end);
                    if ((end - start).magnitude() <= uncertainty && extentOf(curve) > sameCurve) {
                        _points.gather(middleOf(curve));
                    }
                }
                return curves;
            }

            /// `region`'s components, each loop's curves gathered().
            std::vector<Component> gathered(const BRep2d& region) {
                std::vector<Component> out;
                if (region.loops.empty()) {
                    return out;
                }
                for (const BRep2d& component : region.components()) {
                    Component loops;
                    for (const auto& loop : component.loops) {
                        loops.push_back(gathered(loop));
                    }
                    out.push_back(std::move(loops));
                }
                return out;
            }

            /// A region's components as faces, what has no width taken out
            /// (cleaned()).  A sliver is kept as long as it has some: the
            /// sides above and below it meet its edges.
            bool areas(const std::vector<Component>& components, std::vector<Area>& out) {
                for (const Component& component : components) {
                    Area area;
                    for (const auto& curves : component) {
                        auto loop = prepared(curves);
                        if (!loop) {
                            return false;
                        }
                        if (!loop->empty()) {
                            area.push_back(std::move(*loop));
                        } else if (area.empty()) {
                            break;  // its outer loop is nothing
                        }
                    }
                    if (area.empty()) {
                        continue;
                    }
                    if (auto clean = cleaned(area)) {
                        for (Area& face : grouped(std::move(*clean))) {
                            out.push_back(std::move(face));
                        }
                    } else {
                        out.push_back(std::move(area));
                    }
                }
                return true;
            }

            /// `loops` with what has no width taken out, or none when they
            /// have none of it.  Points within sameVertex of one another
            /// are one (prepared()), so where the region narrows to less, its
            /// two sides run between the same points: a spike, a slit or a
            /// crack, as copper a nanometre from copper leaves.  Each run is
            /// cut where a point of the loops lies on it, runs there and back
            /// along the same curve are dropped in pairs, and the rest are
            /// traced into loops again, at a point several leave taking the
            /// one turning furthest left, so that loops touching there come
            /// apart, each with the region on its left.
            std::optional<std::vector<Loop>> cleaned(const std::vector<Loop>& loops) const {
                std::vector<std::size_t> points;
                for (const Loop& loop : loops) {
                    for (const Run& run : loop) {
                        points.push_back(run.from);
                    }
                }
                std::ranges::sort(points);
                points.erase(std::ranges::unique(points).begin(), points.end());
                std::vector<geo::Box2d> boxes;
                for (const std::size_t p : points) {
                    boxes.push_back({_points[p], _points[p]});
                }
                const geo::BoxTree<2, double> tree{std::span<const geo::Box2d>(boxes)};
                std::vector<Run> runs;
                for (const Loop& loop : loops) {
                    for (const Run& run : loop) {
                        std::ranges::move(cut(run, points, tree), std::back_inserter(runs));
                    }
                }
                // Pairs there and back along the same curve (sameCurve).
                std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> between;
                for (std::size_t r = 0; r < runs.size(); ++r) {
                    between[{runs[r].from, runs[r].to}].push_back(r);
                }
                std::vector<bool> gone(runs.size(), false);
                bool any = false;
                for (std::size_t r = 0; r < runs.size(); ++r) {
                    if (gone[r]) {
                        continue;
                    }
                    const auto back = between.find({runs[r].to, runs[r].from});
                    if (back == between.end()) {
                        continue;
                    }
                    const Point2d middle = middleOf(runs[r].curve);
                    for (const std::size_t s : back->second) {
                        if (!gone[s] && s != r && (middleOf(runs[s].curve) - middle).magnitude() <= sameCurve) {
                            gone[r] = gone[s] = true;
                            any = true;
                            break;
                        }
                    }
                }
                if (!any) {
                    return std::nullopt;
                }
                // The rest traced into loops.
                std::multimap<std::size_t, std::size_t> leaving;
                for (std::size_t r = 0; r < runs.size(); ++r) {
                    if (!gone[r]) {
                        leaving.emplace(runs[r].from, r);
                    }
                }
                const auto direction = [](const Curve& curve, double s) {
                    Vector2d d = BRep2d::runningAt(curve, s);
                    if (!(d.magnitude() > 0.0)) {
                        d = BRep2d::endPoint(curve) - BRep2d::startPoint(curve);
                    }
                    return d;
                };
                std::vector<Loop> out;
                std::vector<bool> used(runs.size(), false);
                for (std::size_t first = 0; first < runs.size(); ++first) {
                    if (gone[first] || used[first]) {
                        continue;
                    }
                    Loop loop;
                    std::size_t at = first;
                    while (true) {
                        used[at] = true;
                        loop.push_back(runs[at]);
                        // Of the runs leaving where this one ends, the one
                        // turning least far clockwise from straight back.
                        const Vector2d in = direction(runs[at].curve, 1.0) * -1.0;
                        const double back = std::atan2(in.y(), in.x());
                        std::optional<std::size_t> next;
                        double best = 0.0;
                        const auto [begin, end] = leaving.equal_range(runs[at].to);
                        for (auto it = begin; it != end; ++it) {
                            if (used[it->second] && it->second != first) {
                                continue;
                            }
                            const Vector2d d = direction(runs[it->second].curve, 0.0);
                            double turn = std::remainder(back - std::atan2(d.y(), d.x()), 2.0 * std::numbers::pi);
                            if (turn <= 0.0) {
                                turn += 2.0 * std::numbers::pi;
                            }
                            if (!next || turn < best) {
                                next = it->second;
                                best = turn;
                            }
                        }
                        if (!next || *next == first) {
                            break;
                        }
                        at = *next;
                    }
                    if (loop.size() < 2 || loop.back().to != loop.front().from) {
                        continue;
                    }
                    if (loop.size() == 2 && (middleOf(loop[0].curve) - middleOf(loop[1].curve)).magnitude() <= sameCurve) {
                        continue;  // there and back along one curve
                    }
                    out.push_back(std::move(loop));
                }
                return out;
            }

            /// `run` cut at each of `points` (found by `tree`) that lies on it.
            std::vector<Run> cut(const Run& run, const std::vector<std::size_t>& points, const geo::BoxTree<2, double>& tree) const {
                std::vector<std::pair<double, std::size_t>> cuts;
                for (const std::size_t k : tree.overlapping(grown(boxOf(run.curve), onCurve))) {
                    const std::size_t p = points[k];
                    if (p == run.from || p == run.to) {
                        continue;
                    }
                    const double s = BRep2d::placeNearest(run.curve, _points[p]);
                    if (s > 0.0 && s < 1.0 && (BRep2d::pointAlong(run.curve, s) - _points[p]).magnitude() <= onCurve) {
                        cuts.emplace_back(s, p);
                    }
                }
                if (cuts.empty()) {
                    return {run};
                }
                std::ranges::sort(cuts);
                std::vector<Run> out;
                double s0 = 0.0;
                std::size_t from = run.from;
                for (const auto& [s, p] : cuts) {
                    if (p == from) {
                        continue;
                    }
                    out.push_back({BRep2d::part(run.curve, s0, s), from, p});
                    s0 = s;
                    from = p;
                }
                if (from == run.to) {
                    return out.empty() ? std::vector<Run>{run} : out;
                }
                out.push_back({BRep2d::part(run.curve, s0, 1.0), from, run.to});
                return out;
            }

            /// `loops` as faces: each turning anticlockwise, with those
            /// turning clockwise that lie inside it, the least such.
            static std::vector<Area> grouped(std::vector<Loop> loops) {
                std::vector<BRep2d::Loop> shapes;
                std::vector<double> sizes;
                for (const Loop& loop : loops) {
                    BRep2d::Loop shape;
                    for (const Run& run : loop) {
                        shape.edges.push_back(run.curve);
                    }
                    sizes.push_back(shape.signedArea());
                    shapes.push_back(std::move(shape));
                }
                std::vector<Area> out;
                std::vector<std::size_t> faceOf(loops.size(), loops.size());
                for (std::size_t l = 0; l < loops.size(); ++l) {
                    if (sizes[l] > 0.0) {
                        faceOf[l] = out.size();
                        out.push_back({loops[l]});
                    }
                }
                for (std::size_t l = 0; l < loops.size(); ++l) {
                    if (sizes[l] > 0.0 || out.empty()) {
                        continue;
                    }
                    const Run& longest = *std::ranges::max_element(loops[l], {}, [](const Run& run) { return extentOf(run.curve); });
                    const Point2d p = middleOf(longest.curve);
                    std::optional<std::size_t> within;
                    for (std::size_t o = 0; o < loops.size(); ++o) {
                        if (faceOf[o] < out.size() && BRep2d{{shapes[o]}}.windingAt(p) != 0 && (!within || sizes[o] < sizes[*within])) {
                            within = o;
                        }
                    }
                    out[within ? faceOf[*within] : 0].push_back(std::move(loops[l]));
                }
                return out;
            }

            /// A loop's curves (gathered()) between the points: a closed curve
            /// split in two, empty curves left out.  Empty when nothing is
            /// left; none when the curves do not join up.
            std::optional<Loop> prepared(const std::vector<Curve>& curves) {
                Loop out;
                for (const Curve& curve : curves) {
                    const std::size_t from = _points.of(BRep2d::startPoint(curve));
                    const std::size_t to = _points.of(BRep2d::endPoint(curve));
                    if (from != to) {
                        out.push_back({curve, from, to});
                    } else if (extentOf(curve) > sameCurve) {
                        // A closed curve among others: in two at its middle.
                        const std::size_t middle = _points.of(middleOf(curve));
                        out.push_back({BRep2d::part(curve, 0.0, 0.5), from, middle});
                        out.push_back({BRep2d::part(curve, 0.5, 1.0), middle, to});
                    }
                }
                if (out.size() < 2) {
                    return Loop{};
                }
                for (std::size_t k = 0; k < out.size(); ++k) {
                    if (out[k].to != out[(k + 1) % out.size()].from) {
                        return std::nullopt;
                    }
                }
                if (out.size() == 2 && out[0].from == out[1].to && (middleOf(out[0].curve) - middleOf(out[1].curve)).magnitude() <= sameCurve) {
                    return Loop{};  // there and back along one curve
                }
                return out;
            }

            /// The points at each height: those of the slabs' boundaries
            /// either side and of the flat faces there.
            void index() {
                const std::size_t m = _regions.size();
                _at.resize(m + 1);
                for (std::size_t j = 0; j <= m; ++j) {
                    std::vector<std::size_t> points;
                    const auto add = [&](const Loop& loop) {
                        for (const Run& run : loop) {
                            points.push_back(run.from);
                        }
                    };
                    for (const std::size_t i : {j - 1, j}) {
                        if (i < m) {
                            std::ranges::for_each(_slabs[i], add);
                        }
                    }
                    for (const auto* faces : {&_ups[j], &_downs[j]}) {
                        for (const Area& area : *faces) {
                            std::ranges::for_each(area, add);
                        }
                    }
                    std::ranges::sort(points);
                    points.erase(std::ranges::unique(points).begin(), points.end());
                    std::vector<geo::Box2d> boxes;
                    for (const std::size_t p : points) {
                        boxes.push_back({_points[p], _points[p]});
                    }
                    _at[j].tree = geo::BoxTree<2, double>(std::span<const geo::Box2d>(boxes));
                    _at[j].points = std::move(points);
                }
            }

            /// Each point an offset curve passes within `onCurve` of moved onto
            /// it, its ends first: an offset, kept exact, cannot be bent to a
            /// vertex off it, while the lines and Béziers that share the point
            /// are moved to it as they are written.  The first offset to claim
            /// a point keeps it.
            void snapped() {
                const std::size_t m = _regions.size();
                std::vector<bool> claimed(_points.size(), false);
                const auto snap = [&](std::size_t p, const Point2d& at) {
                    if (!claimed[p]) {
                        claimed[p] = true;
                        _points.move(p, at);
                    }
                };
                for (std::size_t j = 0; j <= m; ++j) {
                    const auto visit = [&](const Loop& loop) {
                        for (const Run& run : loop) {
                            if (!std::holds_alternative<geo::OffsetCurve2d>(run.curve)) {
                                continue;
                            }
                            snap(run.from, BRep2d::startPoint(run.curve));
                            snap(run.to, BRep2d::endPoint(run.curve));
                            const Level& at = _at[j];
                            for (const std::size_t k : at.tree.overlapping(grown(boxOf(run.curve), onCurve))) {
                                const std::size_t p = at.points[k];
                                if (p == run.from || p == run.to || claimed[p]) {
                                    continue;
                                }
                                const double s = BRep2d::placeNearest(run.curve, _points[p]);
                                const Point2d on = BRep2d::pointAlong(run.curve, s);
                                if (s > 0.0 && s < 1.0 && (on - _points[p]).magnitude() <= onCurve) {
                                    snap(p, on);
                                }
                            }
                        }
                    };
                    for (const std::size_t i : {j - 1, j}) {
                        if (i < m) {
                            std::ranges::for_each(_slabs[i], visit);
                        }
                    }
                    for (const auto* faces : {&_ups[j], &_downs[j]}) {
                        for (const Area& area : *faces) {
                            std::ranges::for_each(area, visit);
                        }
                    }
                }
            }

            /// `run`'s curve run exactly through its vertices.
            [[nodiscard]] Curve exact(const Run& run) const {
                return throughVertices(run.curve, _points[run.from], _points[run.to]);
            }

            /// `run` at height `level`, cut wherever a point there lies on it.
            std::vector<Run> split(const Run& run, std::size_t level) const {
                const Level& at = _at[level];
                std::vector<std::pair<double, std::size_t>> cuts;
                for (const std::size_t k : at.tree.overlapping(grown(boxOf(run.curve), onCurve))) {
                    const std::size_t p = at.points[k];
                    if (p == run.from || p == run.to) {
                        continue;
                    }
                    const double s = BRep2d::placeNearest(run.curve, _points[p]);
                    if (s > 0.0 && s < 1.0 && (BRep2d::pointAlong(run.curve, s) - _points[p]).magnitude() <= onCurve) {
                        cuts.emplace_back(s, p);
                    }
                }
                if (cuts.empty()) {
                    return {run};
                }
                std::ranges::sort(cuts);
                std::vector<Run> out;
                double s0 = 0.0;
                std::size_t from = run.from;
                for (const auto& [s, p] : cuts) {
                    if (p == from) {
                        continue;
                    }
                    out.push_back({BRep2d::part(run.curve, s0, s), from, p});
                    s0 = s;
                    from = p;
                }
                if (from == run.to) {
                    return out.empty() ? std::vector<Run>{run} : out;
                }
                out.push_back({BRep2d::part(run.curve, s0, 1.0), from, run.to});
                return out;
            }

            /// The flat edge that is `piece` at height `level`, the same for
            /// every face it bounds.
            std::size_t flat(std::size_t level, const Run& piece) {
                const auto key = std::tuple{level, std::min(piece.from, piece.to), std::max(piece.from, piece.to)};
                std::vector<std::size_t>& same = _flatKeys[key];
                const Point2d middle = middleOf(piece.curve);
                for (const std::size_t f : same) {
                    if ((middleOf(_flats[f].run.curve) - middle).magnitude() <= sameCurve) {
                        return f;
                    }
                }
                _flats.push_back({level, piece});
                same.push_back(_flats.size() - 1);
                return _flats.size() - 1;
            }

            /// The uses of `run`'s pieces at `level`, along it or back.
            void along(const Run& run, std::size_t level, bool forward, Kind kind, std::vector<Use>& loop) {
                std::vector<Run> pieces = split(run, level);
                if (!forward) {
                    std::ranges::reverse(pieces);
                }
                for (const Run& piece : pieces) {
                    const std::size_t f = flat(level, piece);
                    // The way the loop runs it against the way the edge runs.
                    const std::size_t start = forward ? piece.from : piece.to;
                    loop.push_back({false, f, start == _flats[f].run.from, kind});
                }
            }

            /// The side faces: each edge of a slab's boundary swept up as far
            /// as it runs on unchanged.
            void columns() {
                const std::size_t m = _regions.size();
                // Each slab's risers: up from the start of each edge.
                _riserBase.resize(m);
                for (std::size_t i = 0; i < m; ++i) {
                    for (const Loop& loop : _slabs[i]) {
                        _riserBase[i].push_back(_risers.size());
                        for (const Run& run : loop) {
                            _risers.push_back({i, run.from});
                        }
                    }
                }
                std::vector<Column> columns;
                std::multimap<std::pair<std::size_t, std::size_t>, std::size_t> previous;
                for (std::size_t i = 0; i < m; ++i) {
                    std::multimap<std::pair<std::size_t, std::size_t>, std::size_t> current;
                    for (std::size_t l = 0; l < _slabs[i].size(); ++l) {
                        for (std::size_t k = 0; k < _slabs[i][l].size(); ++k) {
                            const Run& run = _slabs[i][l][k];
                            std::optional<std::size_t> onward;
                            const auto [begin, end] = previous.equal_range({run.from, run.to});
                            for (auto it = begin; it != end; ++it) {
                                const Column& below = columns[it->second];
                                if (below.last + 1 == i && (middleOf(below.run.curve) - middleOf(run.curve)).magnitude() <= sameCurve) {
                                    onward = it->second;
                                    break;
                                }
                            }
                            if (!onward) {
                                columns.push_back({run, i, i, {}});
                                onward = columns.size() - 1;
                            }
                            columns[*onward].last = i;
                            columns[*onward].at.emplace_back(l, k);
                            current.emplace(std::pair{run.from, run.to}, *onward);
                        }
                    }
                    previous = std::move(current);
                }
                for (const Column& column : columns) {
                    Face face{exact(column.run), _levels[column.first], _levels[column.last + 1], true, {}};
                    std::vector<Use> loop;
                    // Along the bottom, up the end, back along the top and
                    // down the start: anticlockwise seen from outside.
                    along(column.run, column.first, true, Kind::Above, loop);
                    for (std::size_t i = column.first; i <= column.last; ++i) {
                        const auto [l, k] = column.at[i - column.first];
                        loop.push_back({true, _riserBase[i][l] + (k + 1) % _slabs[i][l].size(), true, Kind::Up});
                    }
                    along(column.run, column.last + 1, false, Kind::Below, loop);
                    for (std::size_t i = column.last + 1; i-- > column.first;) {
                        const auto [l, k] = column.at[i - column.first];
                        loop.push_back({true, _riserBase[i][l] + k, false, Kind::Up});
                    }
                    face.loops.push_back(std::move(loop));
                    _faces.push_back(std::move(face));
                }
            }

            /// The flat faces, up as their loops run and down against them.
            void flats() {
                for (std::size_t j = 0; j < _ups.size(); ++j) {
                    for (const bool up : {true, false}) {
                        for (const Area& area : up ? _ups[j] : _downs[j]) {
                            Face face{std::nullopt, _levels[j], _levels[j], up, {}};
                            for (const Loop& given : area) {
                                std::vector<Use> loop;
                                if (up) {
                                    for (const Run& run : given) {
                                        along(run, j, true, Kind::Up, loop);
                                    }
                                } else {
                                    for (auto run = given.rbegin(); run != given.rend(); ++run) {
                                        along(*run, j, false, Kind::Down, loop);
                                    }
                                }
                                face.loops.push_back(std::move(loop));
                            }
                            _faces.push_back(std::move(face));
                        }
                    }
                }
            }

            /// Whether every edge is used once each way.  Where the slabs
            /// either side of a height meet only along an edge, crosswise,
            /// four faces use it: it is made two, one for each solid wedge.
            bool paired() {
                struct At {
                    std::size_t face;
                    std::size_t loop;
                    std::size_t place;
                };
                std::vector<std::vector<At>> flatUses(_flats.size());
                std::vector<std::vector<At>> riserUses(_risers.size());
                for (std::size_t f = 0; f < _faces.size(); ++f) {
                    for (std::size_t l = 0; l < _faces[f].loops.size(); ++l) {
                        for (std::size_t p = 0; p < _faces[f].loops[l].size(); ++p) {
                            const Use& use = _faces[f].loops[l][p];
                            (use.rising ? riserUses : flatUses)[use.edge].push_back({f, l, p});
                        }
                    }
                }
                const auto useAt = [&](const At& at) -> Use& { return _faces[at.face].loops[at.loop][at.place]; };
                const auto opposite = [&](const At& a, const At& b) { return useAt(a).forward != useAt(b).forward; };
                for (const auto& uses : riserUses) {
                    if (uses.size() != 2 || !opposite(uses[0], uses[1])) {
                        return false;
                    }
                }
                const std::size_t flats = _flats.size();
                for (std::size_t f = 0; f < flats; ++f) {
                    const auto& uses = flatUses[f];
                    if (uses.size() == 2 && opposite(uses[0], uses[1])) {
                        continue;
                    }
                    if (uses.size() != 4) {
                        return false;
                    }
                    std::map<Kind, std::vector<At>> byKind;
                    for (const At& at : uses) {
                        byKind[useAt(at).kind].push_back(at);
                    }
                    for (const Kind kind : {Kind::Below, Kind::Above, Kind::Up, Kind::Down}) {
                        if (byKind[kind].size() != 1) {
                            return false;
                        }
                    }
                    // The wedge below: its side and the face up over it; the
                    // wedge above: its side and the face down under it.
                    if (!opposite(byKind[Kind::Below][0], byKind[Kind::Up][0]) || !opposite(byKind[Kind::Above][0], byKind[Kind::Down][0])) {
                        return false;
                    }
                    _flats.push_back(_flats[f]);
                    useAt(byKind[Kind::Above][0]).edge = _flats.size() - 1;
                    useAt(byKind[Kind::Down][0]).edge = _flats.size() - 1;
                }
                return true;
            }

            /// The shell: risers one above another joined where nothing else
            /// meets them between, and each face's loops in its edges.
            std::optional<Shell> assembled() {
                Shell shell;
                std::map<std::pair<std::size_t, std::size_t>, std::size_t> vertexOf;
                const auto vertex = [&](std::size_t point, std::size_t level) {
                    const auto [found, added] = vertexOf.try_emplace({point, level}, shell.vertices.size());
                    if (added) {
                        shell.vertices.push_back({_points[point], _levels[level]});
                    }
                    return found->second;
                };
                // How many edges meet at each vertex, and the risers there.
                std::map<std::pair<std::size_t, std::size_t>, std::size_t> degree;
                for (const Flat& f : _flats) {
                    ++degree[{f.run.from, f.level}];
                    ++degree[{f.run.to, f.level}];
                }
                std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> risersFrom;
                for (std::size_t r = 0; r < _risers.size(); ++r) {
                    ++degree[{_risers[r].at, _risers[r].slab}];
                    ++degree[{_risers[r].at, _risers[r].slab + 1}];
                    risersFrom[{_risers[r].at, _risers[r].slab}].push_back(r);
                }
                // Each riser joined to the one above it where they alone meet.
                std::vector<std::size_t> lowest(_risers.size());
                std::iota(lowest.begin(), lowest.end(), std::size_t{0});
                std::vector<std::size_t> above(_risers.size(), _risers.size());
                for (std::size_t r = 0; r < _risers.size(); ++r) {
                    const std::pair top{_risers[r].at, _risers[r].slab + 1};
                    if (degree[top] != 2) {
                        continue;
                    }
                    const auto next = risersFrom.find(top);
                    if (next != risersFrom.end() && next->second.size() == 1) {
                        above[r] = next->second.front();
                    }
                }
                std::vector<bool> joinedBelow(_risers.size(), false);
                for (std::size_t r = 0; r < _risers.size(); ++r) {
                    if (above[r] < _risers.size()) {
                        joinedBelow[above[r]] = true;
                    }
                }
                std::vector<std::size_t> riserEdge(_risers.size());
                for (std::size_t r = 0; r < _risers.size(); ++r) {
                    if (joinedBelow[r]) {
                        continue;
                    }
                    std::size_t top = r;
                    while (above[top] < _risers.size()) {
                        top = above[top];
                    }
                    const std::size_t edge = shell.edges.size();
                    shell.edges.push_back({vertex(_risers[r].at, _risers[r].slab), vertex(_risers[top].at, _risers[top].slab + 1), std::nullopt});
                    for (std::size_t at = r;; at = above[at]) {
                        riserEdge[at] = edge;
                        if (at == top) {
                            break;
                        }
                    }
                }
                std::vector<std::size_t> flatEdge(_flats.size());
                for (std::size_t f = 0; f < _flats.size(); ++f) {
                    flatEdge[f] = shell.edges.size();
                    shell.edges.push_back({vertex(_flats[f].run.from, _flats[f].level), vertex(_flats[f].run.to, _flats[f].level), exact(_flats[f].run)});
                }
                std::vector<std::pair<int, int>> uses(shell.edges.size(), {0, 0});
                for (const Face& given : _faces) {
                    Shell::Face face{given.side, given.bottom, given.top, given.up, {}};
                    for (const auto& loop : given.loops) {
                        std::vector<Shell::Use> edges;
                        for (const Use& use : loop) {
                            const Shell::Use joined{use.rising ? riserEdge[use.edge] : flatEdge[use.edge], use.forward};
                            if (!edges.empty() && edges.back().edge == joined.edge && edges.back().forward == joined.forward) {
                                continue;
                            }
                            edges.push_back(joined);
                        }
                        while (edges.size() > 1 && edges.back().edge == edges.front().edge && edges.back().forward == edges.front().forward) {
                            edges.pop_back();
                        }
                        for (const Shell::Use& use : edges) {
                            ++(use.forward ? uses[use.edge].first : uses[use.edge].second);
                        }
                        face.loops.push_back(std::move(edges));
                    }
                    shell.faces.push_back(std::move(face));
                }
                if (!std::ranges::all_of(uses, [](const auto& use) { return use == std::pair{1, 1}; })) {
                    return std::nullopt;
                }
                return shell;
            }

            std::span<const double> _levels;
            std::span<const BRep2d> _regions;
            Points _points;
            std::vector<std::vector<Area>> _ups;
            std::vector<std::vector<Area>> _downs;
            std::vector<std::vector<Loop>> _slabs;
            std::vector<Level> _at;
            std::vector<Flat> _flats;
            std::map<std::tuple<std::size_t, std::size_t, std::size_t>, std::vector<std::size_t>> _flatKeys;
            std::vector<Riser> _risers;
            /// By slab, the first riser of each loop.
            std::vector<std::vector<std::size_t>> _riserBase;
            std::vector<Face> _faces;
        };

        /// Which of `pieces` `p` lies in.
        std::optional<std::size_t> locate(const std::vector<BRep2d>& pieces, const std::vector<geo::Box2d>& boxes, const Point2d& p) {
            for (std::size_t k = 0; k < pieces.size(); ++k) {
                if (contains(boxes[k], p) && pieces[k].windingAt(p) != 0) {
                    return k;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Fused fused(const std::vector<Prism>& prisms) {
        Fused out;
        // The heights where any prism begins or ends.
        std::vector<const Prism*> solid;
        std::vector<double> levels;
        for (const Prism& prism : prisms) {
            if (!(prism.top > prism.bottom) || prism.region.loops.empty()) {
                continue;
            }
            solid.push_back(&prism);
            levels.push_back(prism.bottom);
            levels.push_back(prism.top);
        }
        if (solid.empty()) {
            return out;
        }
        // Each height that stands at least the uncertainty above the last.
        std::ranges::sort(levels);
        levels.erase(std::unique(levels.begin(), levels.end(), [](double a, double b) { return b - a < uncertainty; }), levels.end());
        const auto levelOf = [&](double z) { return static_cast<std::size_t>(std::ranges::lower_bound(levels, z - uncertainty) - levels.begin()); };
        const std::size_t m = levels.size() - 1;

        // Each slab's region and its pieces.
        std::vector<std::vector<BRep2d>> over(m);
        for (const Prism* prism : solid) {
            for (std::size_t i = levelOf(prism->bottom); i < levelOf(prism->top) && i < m; ++i) {
                over[i].push_back(prism->region);
            }
        }
        std::vector<BRep2d> slabs(m);
        std::vector<std::vector<BRep2d>> pieces(m);
        std::vector<std::vector<geo::Box2d>> boxes(m);
        threadPool().forEach(m, [&](std::size_t i) {
            if (over[i].empty()) {
                return;
            }
            slabs[i] = over[i].size() == 1 ? over[i].front() : BRep2d::united(over[i]);
            for (BRep2d& piece : slabs[i].components()) {
                if (!negligible(piece)) {
                    boxes[i].push_back(piece.boundingBox());
                    pieces[i].push_back(std::move(piece));
                }
            }
        });

        // Pieces of neighbouring slabs sharing area are one.
        std::vector<std::size_t> base(m + 1, 0);
        for (std::size_t i = 0; i < m; ++i) {
            base[i + 1] = base[i] + pieces[i].size();
        }
        std::vector<std::size_t> parent(base[m]);
        std::iota(parent.begin(), parent.end(), std::size_t{0});
        const auto find = [&](std::size_t x) {
            while (parent[x] != x) {
                x = parent[x] = parent[parent[x]];
            }
            return x;
        };
        // Which pieces each pair of neighbouring slabs share area between,
        // found side by side, and then joined in order.
        std::vector<std::vector<std::pair<std::size_t, std::size_t>>> joins(m);
        threadPool().forEach(m, [&](std::size_t i) {
            if (i == 0 || pieces[i - 1].empty() || pieces[i].empty()) {
                return;
            }
            for (const BRep2d& shared : slabs[i - 1].intersected(slabs[i]).components()) {
                if (negligible(shared)) {
                    continue;
                }
                const auto p = inside(shared);
                const auto a = p ? locate(pieces[i - 1], boxes[i - 1], *p) : std::nullopt;
                const auto b = p ? locate(pieces[i], boxes[i], *p) : std::nullopt;
                if (a && b) {
                    joins[i].emplace_back(*a, *b);
                }
            }
        });
        for (std::size_t i = 1; i < m; ++i) {
            for (const auto& [a, b] : joins[i]) {
                parent[find(base[i - 1] + a)] = find(base[i] + b);
            }
        }

        // Each solid, in the order its first piece comes.
        std::vector<std::size_t> order;
        std::map<std::size_t, std::vector<std::pair<std::size_t, std::size_t>>> groups;
        for (std::size_t i = 0; i < m; ++i) {
            for (std::size_t k = 0; k < pieces[i].size(); ++k) {
                auto& group = groups[find(base[i] + k)];
                if (group.empty()) {
                    order.push_back(find(base[i] + k));
                }
                group.emplace_back(i, k);
            }
        }
        // Each solid's shell, the solids side by side, kept in that order.
        std::vector<std::optional<Shell>> shells(order.size());
        threadPool().forEach(order.size(), [&](std::size_t s) {
            const auto& group = groups.at(order[s]);
            const std::size_t first = group.front().first;
            const std::size_t last = group.back().first;
            std::vector<BRep2d> regions(last - first + 1);
            for (const auto& [i, k] : group) {
                auto& loops = regions[i - first].loops;
                loops.insert(loops.end(), pieces[i][k].loops.begin(), pieces[i][k].loops.end());
            }
            Builder builder(std::span<const double>(levels).subspan(first, last - first + 2), regions);
            shells[s] = builder.build();
        });
        for (std::size_t s = 0; s < order.size(); ++s) {
            if (shells[s]) {
                out.shells.push_back(std::move(*shells[s]));
                continue;
            }
            for (const auto& [i, k] : groups.at(order[s])) {
                out.prisms.push_back({pieces[i][k], levels[i], levels[i + 1]});
            }
        }
        return out;
    }

}  // namespace qicad::detail::step
