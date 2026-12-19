/// @file
/// A board's solder melted: see SolderJoints.hpp.
#include "Detail/SolderJoints.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <format>
#include <map>
#include <numbers>
#include <numeric>
#include <utility>

#include "Detail/ThreadPool.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Transform.hpp"

namespace qicad::detail::reflow {

    namespace {

        using geo::BRep2d;
        using Loops = std::vector<std::vector<Point2d>>;

        /// How far above the pad's face metal is looked for: no fillet climbs
        /// higher (mm).
        constexpr double reach = 1.0;
        /// How far beyond the pad's edge metal standing on it is looked for.
        constexpr double margin = 0.02;
        /// How much higher than its lowest the metal may come down and still
        /// be where it stands on the pad.
        constexpr double standing = leadStanding;
        /// How near a piece of metal must come down to its footprint's lowest
        /// on its pads to be a lead (mm).
        constexpr double nearLowest = standing;
        /// How far the metal's height may step along a side of a lead before
        /// the side is broken there (mm).
        constexpr double heightStep = 0.05;
        /// How little of a piece of metal's face toward the board may lie
        /// over a pad, of two or more standing there, before it is told of.
        constexpr double suspectShare = 0.5;
        /// How far below a pad's face metal reaches where it is a pin into
        /// a hole, not a lead standing on the pad (mm).
        constexpr double pinDepth = 0.01;
        /// How far past a through-hole pad's face its pin is looked for, and
        /// so how high its solder may climb it (mm).
        constexpr double pinReach = 3.0;
        /// How far past the pad's face the pin's section is taken.
        constexpr double pinSlice = 0.01;
        /// How far inside its pad's edge a pin's section must stay.
        constexpr double minRing = 0.005;
        /// The grid joints are compared on (mm), and their volumes (mm³).
        constexpr double quantum = 1e-5;
        constexpr double volumeQuantum = 1e-10;

        // --- frames ---------------------------------------------------------------

        /// `p` turned by `turns` quarter turns anticlockwise.
        Point2d turned(const Point2d& p, int turns) {
            switch (((turns % 4) + 4) % 4) {
                case 1:
                    return Point2d{-p.y(), p.x()};
                case 2:
                    return Point2d{-p.x(), -p.y()};
                case 3:
                    return Point2d{p.y(), -p.x()};
                default:
                    return p;
            }
        }

        /// The frame a deposit is solved in: from the model's frame, its face
        /// moved to z = 0 and turned over on the back (a half turn about the
        /// x axis, so that the solder stands up); then turned by `turns`
        /// quarter turns about the z axis and moved back by `offset`.
        struct Frame {
            double face = 0.0;
            bool front = true;
            int turns = 0;
            Point2d offset{0.0, 0.0};

            [[nodiscard]] Point2d in(const Point2d& p) const { return turned(Point2d{p.x(), front ? p.y() : -p.y()}, turns) - offset; }
            [[nodiscard]] Vector3d in(const Vector3d& p) const {
                const Point2d flat = in(Point2d{p.x(), p.y()});
                return Vector3d{flat.x(), flat.y(), front ? p.z() - face : face - p.z()};
            }
            [[nodiscard]] Point2d out(const Point2d& p) const {
                const Point2d back = turned(p + offset, -turns);
                return Point2d{back.x(), front ? back.y() : -back.y()};
            }
            [[nodiscard]] Vector3d out(const Vector3d& p) const {
                const Point2d flat = out(Point2d{p.x(), p.y()});
                return Vector3d{flat.x(), flat.y(), front ? face + p.z() : face - p.z()};
            }
            /// A direction (a normal) back out.
            [[nodiscard]] Vector3d outward(const Vector3d& n) const {
                const Point2d back = turned(Point2d{n.x(), n.y()}, -turns);
                return front ? Vector3d{back.x(), back.y(), n.z()} : Vector3d{back.x(), -back.y(), -n.z()};
            }
            /// The matrix taking points in this frame back out, in the plane.
            [[nodiscard]] Matrix3x3d outMatrix() const {
                Matrix3x3d m = Matrix3x3d::identity();
                const Point2d origin = out(Point2d{0.0, 0.0});
                const Point2d x = out(Point2d{1.0, 0.0}) - origin;
                const Point2d y = out(Point2d{0.0, 1.0}) - origin;
                m[0, 0] = x.x();
                m[0, 1] = x.y();
                m[1, 0] = y.x();
                m[1, 1] = y.y();
                m[2, 0] = origin.x();
                m[2, 1] = origin.y();
                return m;
            }
        };

        // --- polygons -------------------------------------------------------------

        double areaOf(const std::vector<Point2d>& loop) {
            double twice = 0.0;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2d& a = loop[i];
                const Point2d& b = loop[(i + 1) % loop.size()];
                twice += a.x() * b.y() - b.x() * a.y();
            }
            return twice / 2.0;
        }

        double areaOf(const Loops& loops) {
            double total = 0.0;
            for (const auto& loop : loops) {
                total += areaOf(loop);
            }
            return total;
        }

        /// `shape`'s loops as polygons, curves divided to within `tolerance`.
        Loops loopsOf(const BRep2d& shape, double tolerance) {
            Loops out;
            for (const auto& loop : shape.flattened(tolerance).loops) {
                std::vector<Point2d> points;
                for (const auto& edge : loop.edges) {
                    const Point2d p = BRep2d::startPoint(edge);
                    if (points.empty() || (p - points.back()).magnitude() > 1e-12) {
                        points.push_back(p);
                    }
                }
                while (points.size() > 1 && (points.front() - points.back()).magnitude() <= 1e-12) {
                    points.pop_back();
                }
                if (points.size() >= 3) {
                    out.push_back(std::move(points));
                }
            }
            return out;
        }

        BRep2d shapeOf(const Loops& loops) {
            BRep2d out;
            for (const auto& points : loops) {
                BRep2d::Loop loop;
                for (std::size_t i = 0; i < points.size(); ++i) {
                    loop.edges.emplace_back(geo::Line<2, double>{points[i], points[(i + 1) % points.size()]});
                }
                out.loops.push_back(std::move(loop));
            }
            return out;
        }

        /// Whether `p` is inside `loops` (an odd number of crossings).
        bool inside(const Loops& loops, const Point2d& p) {
            bool in = false;
            for (const auto& loop : loops) {
                for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
                    const Point2d& a = loop[i];
                    const Point2d& b = loop[j];
                    if ((a.y() > p.y()) != (b.y() > p.y()) && p.x() < (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                        in = !in;
                    }
                }
            }
            return in;
        }

        double perimeterOf(const std::vector<Point2d>& loop) {
            double total = 0.0;
            for (std::size_t i = 0; i < loop.size(); ++i) {
                total += (loop[(i + 1) % loop.size()] - loop[i]).magnitude();
            }
            return total;
        }

        /// `shape`, its loops turned round where it encloses less than none.
        BRep2d anticlockwise(BRep2d shape) {
            if (shape.signedArea() < 0.0) {
                for (auto& loop : shape.loops) {
                    loop = loop.reversed();
                }
            }
            return shape;
        }

        double distanceTo(const Loops& loops, const Point2d& p) {
            double best = std::numeric_limits<double>::max();
            for (const auto& loop : loops) {
                for (std::size_t i = 0; i < loop.size(); ++i) {
                    const Point2d& a = loop[i];
                    const Vector2d d = loop[(i + 1) % loop.size()] - a;
                    const double dd = d.dot(d);
                    const double t = dd > 0.0 ? std::clamp((p - a).dot(d) / dd, 0.0, 1.0) : 0.0;
                    best = std::min(best, (p - (a + d * t)).magnitude());
                }
            }
            return best;
        }

        /// The convex hull of `points`, anticlockwise, with points that turn
        /// it by less than `flat` (a distance off the line through their
        /// neighbours) left out.
        std::vector<Point2d> hullOf(std::vector<Point2d> points, double flat) {
            std::ranges::sort(points, [](const Point2d& a, const Point2d& b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
            points.erase(std::unique(points.begin(), points.end()), points.end());
            if (points.size() < 3) {
                return {};
            }
            const auto cross = [](const Point2d& o, const Point2d& a, const Point2d& b) { return (a - o).x() * (b - o).y() - (a - o).y() * (b - o).x(); };
            std::vector<Point2d> hull;
            for (int pass = 0; pass < 2; ++pass) {
                const std::size_t start = hull.size();
                for (std::size_t k = 0; k < points.size(); ++k) {
                    const Point2d& p = pass == 0 ? points[k] : points[points.size() - 1 - k];
                    while (hull.size() >= start + 2 && cross(hull[hull.size() - 2], hull.back(), p) <= 0.0) {
                        hull.pop_back();
                    }
                    hull.push_back(p);
                }
                hull.pop_back();
            }
            bool changed = true;
            while (changed && hull.size() > 3) {
                changed = false;
                for (std::size_t k = 0; k < hull.size() && hull.size() > 3; ++k) {
                    const Point2d& a = hull[(k + hull.size() - 1) % hull.size()];
                    const Point2d& b = hull[(k + 1) % hull.size()];
                    const double base = (b - a).magnitude();
                    if (base > 0.0 && cross(a, hull[k], b) / base < flat) {
                        hull.erase(hull.begin() + static_cast<std::ptrdiff_t>(k));
                        changed = true;
                    }
                }
            }
            return hull.size() >= 3 ? hull : std::vector<Point2d>{};
        }

        // --- keys -----------------------------------------------------------------

        using Key = std::vector<std::int64_t>;

        std::int64_t quantised(double value, double step) { return static_cast<std::int64_t>(std::llround(value / step)); }

        /// The loops' shape, to compare: each loop started at its least point,
        /// the loops in order.
        Key keyOf(const Loops& loops) {
            std::vector<std::vector<std::pair<std::int64_t, std::int64_t>>> all;
            for (const auto& loop : loops) {
                std::vector<std::pair<std::int64_t, std::int64_t>> points;
                for (const Point2d& p : loop) {
                    points.emplace_back(quantised(p.x(), quantum), quantised(p.y(), quantum));
                }
                std::ranges::rotate(points, std::ranges::min_element(points));
                all.push_back(std::move(points));
            }
            std::ranges::sort(all);
            Key out;
            for (const auto& points : all) {
                out.push_back(static_cast<std::int64_t>(points.size()));
                for (const auto& [x, y] : points) {
                    out.push_back(x);
                    out.push_back(y);
                }
            }
            return out;
        }

        // --- the metal standing on a pad -------------------------------------------

        /// A component's metal standing on a pad, as a termination: where it
        /// stands, as the outline of the metal there (anticlockwise) and how
        /// high the metal rises just inside each of its sides (side k from
        /// point k to the next), and as that outline's convex hull and the
        /// height most of it rises to; and how high above the pad it begins.
        /// The outline may be empty where the hull is not, if it could not be
        /// followed.
        struct Lead {
            std::vector<Point2d> outline;
            std::vector<double> tops;
            std::vector<Point2d> hull;
            double bottom = 0.0;
            double top = 0.0;
        };

        /// The metal standing on a pad: each lead, where it stands in a piece
        /// apart; how much of the pad each piece of metal stands on (by place
        /// in melt()'s pieces); or why it cannot be taken so.
        struct Standing {
            std::vector<Lead> leads;
            std::map<std::size_t, double> onPad;
            std::optional<std::string> problem;
        };

        /// The points of the closed line `ring` to keep, in order, so that
        /// none left out is further than `flat` from the line through those
        /// kept on either side of it (Douglas and Peucker's); and those
        /// `fixed` (if given) whatever their place.
        std::vector<std::size_t> simplified(const std::vector<Point2d>& ring, double flat, const std::vector<bool>& fixed = {}) {
            const std::size_t n = ring.size();
            if (n < 4) {
                std::vector<std::size_t> all(n);
                std::iota(all.begin(), all.end(), std::size_t{0});
                return all;
            }
            std::size_t far = 0;
            for (std::size_t k = 1; k < n; ++k) {
                if ((ring[k] - ring[0]).magnitude() > (ring[far] - ring[0]).magnitude()) {
                    far = k;
                }
            }
            std::vector<bool> kept(n, false);
            kept[0] = kept[far] = true;
            for (std::size_t k = 0; k < std::min(n, fixed.size()); ++k) {
                kept[k] = kept[k] || fixed[k];
            }
            // Runs [a, b] of the ring, b past a, counted on round, between
            // the points kept so far.
            std::vector<std::pair<std::size_t, std::size_t>> runs;
            for (std::size_t a = 0; a < n;) {
                std::size_t b = a + 1;
                while (b < n && !kept[b]) {
                    ++b;
                }
                runs.emplace_back(a, b);
                a = b;
            }
            while (!runs.empty()) {
                const auto [a, b] = runs.back();
                runs.pop_back();
                const Point2d& p = ring[a % n];
                const Vector2d d = ring[b % n] - p;
                const double dd = d.dot(d);
                std::size_t worst = a;
                double worstDistance = 0.0;
                for (std::size_t k = a + 1; k < b; ++k) {
                    const Point2d& q = ring[k % n];
                    const double t = dd > 0.0 ? std::clamp((q - p).dot(d) / dd, 0.0, 1.0) : 0.0;
                    const double distance = (q - (p + d * t)).magnitude();
                    if (distance > worstDistance) {
                        worstDistance = distance;
                        worst = k;
                    }
                }
                if (worstDistance > flat) {
                    kept[worst % n] = true;
                    runs.emplace_back(a, worst);
                    runs.emplace_back(worst, b);
                }
            }
            std::vector<std::size_t> out;
            for (std::size_t k = 0; k < n; ++k) {
                if (kept[k]) {
                    out.push_back(k);
                }
            }
            return out;
        }

        /// Whether the closed line `ring` crosses itself.
        bool crossesItself(const std::vector<Point2d>& ring) {
            const std::size_t n = ring.size();
            const auto turn = [](const Point2d& a, const Point2d& b, const Point2d& c) {
                return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
            };
            for (std::size_t i = 0; i < n; ++i) {
                const Point2d& a = ring[i];
                const Point2d& b = ring[(i + 1) % n];
                for (std::size_t j = i + 2; j < n; ++j) {
                    if ((j + 1) % n == i) {
                        continue;
                    }
                    const Point2d& c = ring[j];
                    const Point2d& d = ring[(j + 1) % n];
                    const double abc = turn(a, b, c);
                    const double abd = turn(a, b, d);
                    const double cda = turn(c, d, a);
                    const double cdb = turn(c, d, b);
                    if (((abc > 0.0) != (abd > 0.0)) && ((cda > 0.0) != (cdb > 0.0))) {
                        return true;
                    }
                }
            }
            return false;
        }

        /// The metal of `facets` (`pieceOf[k]` the piece facets[k] is of) on
        /// the pad `loops` bound (in the pad's frame), where solder of
        /// `volume` could reach it.
        Standing leadsOn(const Loops& loops, const std::vector<Facet>& facets, const std::vector<std::size_t>& pieceOf, double volume) {
            Standing out;
            if (facets.empty()) {
                return out;
            }
            Point2d low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
            Point2d high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
            for (const auto& loop : loops) {
                for (const Point2d& p : loop) {
                    low = Point2d{std::min(low.x(), p.x()), std::min(low.y(), p.y())};
                    high = Point2d{std::max(high.x(), p.x()), std::max(high.y(), p.y())};
                }
            }
            low -= Point2d{margin, margin};
            high += Point2d{margin, margin};
            const double area = areaOf(loops);
            if (!(area > 0.0)) {
                return out;
            }
            const double extent = std::max(high.x() - low.x(), high.y() - low.y());
            const double cell = std::clamp(extent / 120.0, 0.004, 0.05);
            const auto columns = static_cast<std::size_t>(std::ceil((high.x() - low.x()) / cell));
            const auto rows = static_cast<std::size_t>(std::ceil((high.y() - low.y()) / cell));
            // The facets in buckets of 4 × 4 cells, those standing on edge
            // (which a vertical ray cannot meet) left out; and all of them.
            constexpr std::size_t bucket = 4;
            const std::size_t bucketColumns = (columns + bucket - 1) / bucket;
            const std::size_t bucketRows = (rows + bucket - 1) / bucket;
            std::vector<std::vector<std::size_t>> buckets(bucketColumns * bucketRows);
            std::vector<std::vector<std::size_t>> everyBucket(bucketColumns * bucketRows);
            for (std::size_t f = 0; f < facets.size(); ++f) {
                const Facet& t = facets[f];
                const Vector3d n = (t[1] - t[0]).cross(t[2] - t[0]);
                const bool upright = !(std::abs(n.z()) > 1e-12 * n.magnitude());
                const double x0 = std::min({t[0].x(), t[1].x(), t[2].x()});
                const double x1 = std::max({t[0].x(), t[1].x(), t[2].x()});
                const double y0 = std::min({t[0].y(), t[1].y(), t[2].y()});
                const double y1 = std::max({t[0].y(), t[1].y(), t[2].y()});
                if (x1 < low.x() || x0 > high.x() || y1 < low.y() || y0 > high.y()) {
                    continue;
                }
                const auto index = [&](double v, double from, std::size_t count) {
                    return std::min(count - 1, static_cast<std::size_t>(std::max(0.0, (v - from) / (cell * bucket))));
                };
                for (std::size_t by = index(y0, low.y(), bucketRows); by <= index(y1, low.y(), bucketRows); ++by) {
                    for (std::size_t bx = index(x0, low.x(), bucketColumns); bx <= index(x1, low.x(), bucketColumns); ++bx) {
                        if (!upright) {
                            buckets[by * bucketColumns + bx].push_back(f);
                        }
                        everyBucket[by * bucketColumns + bx].push_back(f);
                    }
                }
            }
            // The pad's outer loops alone, to tell its holes.
            Loops outer;
            for (const auto& loop : loops) {
                if (areaOf(loop) > 0.0) {
                    outer.push_back(loop);
                }
            }
            // A pin through a hole, whose sides the rays cannot meet.
            if (outer.size() < loops.size()) {
                for (const Facet& t : facets) {
                    const double z0 = std::min({t[0].z(), t[1].z(), t[2].z()});
                    const double z1 = std::max({t[0].z(), t[1].z(), t[2].z()});
                    const Point2d middle{(t[0].x() + t[1].x() + t[2].x()) / 3.0, (t[0].y() + t[1].y() + t[2].y()) / 3.0};
                    if (z0 < 0.01 && z1 > -0.01 && inside(outer, middle) && !inside(loops, middle) && distanceTo(loops, middle) > margin) {
                        out.problem = "a pin stands in its hole";
                        return out;
                    }
                }
            }
            // Up each cell's middle: where the ray first passes through metal
            // that reaches above the pad's face.
            struct Cell {
                bool near = false;  // on the pad or within the margin of it
                bool hole = false;
                bool metal = false;
                // Entering metal it never leaves: a model's lead running into
                // its body unclosed, or rising past the reach.
                bool open = false;
                double bottom = 0.0;
                double top = 0.0;
                // The piece of metal it enters.
                std::size_t piece = 0;
            };
            std::vector<Cell> cells(columns * rows);
            std::vector<std::tuple<double, bool, std::size_t>> hits;
            const double jitterX = 0.5 + 1e-7 * std::numbers::sqrt2;
            const double jitterY = 0.5 + 1e-7 * std::numbers::sqrt3;
            const auto cast = [&](const Point2d& c, Cell& here) {
                // The ray up at `c`, from beneath the pad.
                const auto index = [&](double v, double from, std::size_t count) {
                    return std::min(count - 1, static_cast<std::size_t>(std::max(0.0, (v - from) / cell)));
                };
                const std::size_t i = index(c.x(), low.x(), columns);
                const std::size_t j = index(c.y(), low.y(), rows);
                hits.clear();
                for (const std::size_t f : buckets[(j / bucket) * bucketColumns + i / bucket]) {
                    const Facet& t = facets[f];
                    const double d = (t[1].x() - t[0].x()) * (t[2].y() - t[0].y()) - (t[1].y() - t[0].y()) * (t[2].x() - t[0].x());
                    const auto side = [&](const Vector3d& a, const Vector3d& b) {
                        return ((b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x())) / d;
                    };
                    const double u = side(t[1], t[2]);
                    const double v = side(t[2], t[0]);
                    const double w = side(t[0], t[1]);
                    if (u < 0.0 || v < 0.0 || w < 0.0) {
                        continue;
                    }
                    // Leaving the metal where its face looks up.
                    hits.emplace_back(u * t[0].z() + v * t[1].z() + w * t[2].z(), d > 0.0, f < pieceOf.size() ? pieceOf[f] : 0);
                }
                std::ranges::sort(hits);
                bool in = false;
                double enter = std::numeric_limits<double>::lowest();
                for (const auto& [z, leaving, piece] : hits) {
                    if (!leaving) {
                        if (!in) {
                            enter = z;
                            in = true;
                            here.piece = piece;
                        }
                        continue;
                    }
                    // Leaving metal never entered: a face looking up with
                    // nothing beneath, as where a lead's model runs into
                    // its body unclosed.  Not metal to stand on.
                    if (!in) {
                        continue;
                    }
                    if (z > 0.0) {
                        here.metal = true;
                        here.bottom = std::max(enter, 0.0);
                        here.top = z;
                        break;
                    }
                    in = false;
                    enter = std::numeric_limits<double>::lowest();
                }
                if (!here.metal && in) {
                    here.metal = true;
                    here.open = true;
                    here.bottom = std::max(enter, 0.0);
                    here.top = reach;
                }
            };
            // The highest metal within `near` of `p` across, above the pad:
            // how high a lead whose ray finds it open rises there.
            const auto highestNear = [&](const Point2d& p, double near) {
                const Point2d from = p - Point2d{near, near};
                const Point2d to = p + Point2d{near, near};
                const auto index = [&](double v, double start, std::size_t count) {
                    return std::min(count - 1, static_cast<std::size_t>(std::max(0.0, (v - start) / (cell * bucket))));
                };
                double highest = 0.0;
                std::vector<Vector3d> polygon;
                std::vector<Vector3d> clipped;
                for (std::size_t by = index(from.y(), low.y(), bucketRows); by <= index(to.y(), low.y(), bucketRows); ++by) {
                    for (std::size_t bx = index(from.x(), low.x(), bucketColumns); bx <= index(to.x(), low.x(), bucketColumns); ++bx) {
                        for (const std::size_t f : everyBucket[by * bucketColumns + bx]) {
                            const Facet& t = facets[f];
                            polygon.assign(t.begin(), t.end());
                            // Clipped to the square about `p`, side by side.
                            for (int side = 0; side < 4 && !polygon.empty(); ++side) {
                                const int axis = side / 2;
                                const double bound = side % 2 == 0 ? (axis == 0 ? from.x() : from.y()) : (axis == 0 ? to.x() : to.y());
                                const double sign = side % 2 == 0 ? 1.0 : -1.0;
                                const auto keep = [&](const Vector3d& v) { return sign * ((axis == 0 ? v.x() : v.y()) - bound); };
                                clipped.clear();
                                for (std::size_t k = 0; k < polygon.size(); ++k) {
                                    const Vector3d& a = polygon[k];
                                    const Vector3d& b = polygon[(k + 1) % polygon.size()];
                                    const double ka = keep(a);
                                    const double kb = keep(b);
                                    if (ka >= 0.0) {
                                        clipped.push_back(a);
                                    }
                                    if ((ka >= 0.0) != (kb >= 0.0)) {
                                        clipped.push_back(a + (b - a) * (ka / (ka - kb)));
                                    }
                                }
                                polygon.swap(clipped);
                            }
                            for (const Vector3d& v : polygon) {
                                highest = std::max(highest, v.z());
                            }
                        }
                    }
                }
                return std::min(highest, reach);
            };
            for (std::size_t j = 0; j < rows; ++j) {
                for (std::size_t i = 0; i < columns; ++i) {
                    const Point2d c{low.x() + (static_cast<double>(i) + jitterX) * cell, low.y() + (static_cast<double>(j) + jitterY) * cell};
                    Cell& here = cells[j * columns + i];
                    here.near = inside(loops, c) || distanceTo(loops, c) <= margin;
                    here.hole = !here.near && inside(outer, c);
                    cast(c, here);
                }
            }
            double lowest = std::numeric_limits<double>::max();
            for (const Cell& c : cells) {
                if (c.hole && c.metal && c.bottom <= 0.01) {
                    out.problem = "a pin stands in its hole";
                    return out;
                }
                if (c.near && c.metal) {
                    lowest = std::min(lowest, c.bottom);
                }
            }
            // Out of the solder's reach, as its dome would stand.
            if (lowest > 2.4 * volume / area + 0.01) {
                return out;
            }
            // Where the metal comes down to within `standing` of the lowest,
            // in pieces joined side to side: a lead each, but for those wholly
            // off the pad and its margin.  Over the pad's holes and notches
            // too, so that a lead over one is one piece.
            std::vector<int> group(cells.size(), -1);
            for (std::size_t k = 0; k < cells.size(); ++k) {
                if (cells[k].metal && cells[k].bottom <= lowest + standing) {
                    group[k] = 0;
                }
            }
            std::vector<std::vector<std::size_t>> regions;
            for (std::size_t first = 0; first < cells.size(); ++first) {
                if (group[first] != 0) {
                    continue;
                }
                const int id = static_cast<int>(regions.size()) + 1;
                std::vector<std::size_t> region;
                bool onPad = false;
                std::deque<std::size_t> next{first};
                group[first] = id;
                while (!next.empty()) {
                    const std::size_t k = next.front();
                    next.pop_front();
                    region.push_back(k);
                    onPad = onPad || cells[k].near;
                    const std::size_t i = k % columns;
                    const std::size_t j = k / columns;
                    const auto visit = [&](std::size_t m) {
                        if (group[m] == 0) {
                            group[m] = id;
                            next.push_back(m);
                        }
                    };
                    if (i > 0) {
                        visit(k - 1);
                    }
                    if (i + 1 < columns) {
                        visit(k + 1);
                    }
                    if (j > 0) {
                        visit(k - columns);
                    }
                    if (j + 1 < rows) {
                        visit(k + columns);
                    }
                }
                if (!onPad) {
                    for (const std::size_t k : region) {
                        group[k] = -1;
                    }
                    continue;
                }
                regions.push_back(std::move(region));
            }
            using Lattice = std::array<std::ptrdiff_t, 2>;
            const auto columnCount = static_cast<std::ptrdiff_t>(columns);
            const auto rowCount = static_cast<std::ptrdiff_t>(rows);
            const auto middleOf = [&](std::ptrdiff_t i, std::ptrdiff_t j) {
                return Point2d{low.x() + (static_cast<double>(i) + jitterX) * cell, low.y() + (static_cast<double>(j) + jitterY) * cell};
            };
            // How much of the pad each piece of metal stands on.
            for (const auto& region : regions) {
                for (const std::size_t k : region) {
                    if (inside(loops, middleOf(static_cast<std::ptrdiff_t>(k % columns), static_cast<std::ptrdiff_t>(k / columns)))) {
                        out.onPad[cells[k].piece] += cell * cell;
                    }
                }
            }
            const auto median = [](std::vector<double>& values) {
                std::ranges::nth_element(values, values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2));
                return values[values.size() / 2];
            };
            // Where it stands, followed more closely than by the hull: the
            // edge between the cells it stands in and those beside them where
            // it does not, found between their middles by halving, and how
            // high the metal rises just inside it.  So a castellation's
            // half-hole stays open, a notch in the land beneath it, and its
            // plating rises past the land beside it.
            const auto standsAt = [&](const Point2d& p, double& top) {
                if (p.x() < low.x() || p.y() < low.y() || p.x() > high.x() || p.y() > high.y()) {
                    return false;
                }
                Cell probe;
                cast(p, probe);
                if (!probe.metal || probe.bottom > lowest + standing) {
                    return false;
                }
                top = probe.open ? highestNear(p, 1.5 * cell) : probe.top;
                return true;
            };
            // The cells' edges between in and out, the inside on the left,
            // from corner to corner of the cells.
            struct Edge {
                Lattice from;
                Lattice to;
                Lattice in;
                Lattice out;
            };
            for (std::size_t r = 0; r < regions.size(); ++r) {
                const std::vector<std::size_t>& standingCells = regions[r];
                const int id = static_cast<int>(r) + 1;
                Lead lead;
                std::vector<Point2d> corners;
                std::vector<double> bottoms;
                std::vector<double> tops;
                for (const std::size_t k : standingCells) {
                    const Point2d c{low.x() + static_cast<double>(k % columns) * cell, low.y() + static_cast<double>(k / columns) * cell};
                    for (const Point2d& d : {Point2d{0.0, 0.0}, Point2d{cell, 0.0}, Point2d{cell, cell}, Point2d{0.0, cell}}) {
                        corners.push_back(c + d);
                    }
                    bottoms.push_back(cells[k].bottom);
                    tops.push_back(cells[k].top);
                }
                lead.hull = hullOf(std::move(corners), cell / 4.0);
                if (lead.hull.empty()) {
                    continue;
                }
                lead.bottom = median(bottoms);
                lead.top = std::max(std::min(median(tops), reach), lead.bottom + 0.01);
                const auto isIn = [&](std::ptrdiff_t i, std::ptrdiff_t j) {
                    return i >= 0 && j >= 0 && i < columnCount && j < rowCount && group[static_cast<std::size_t>(j * columnCount + i)] == id;
                };
                std::vector<Edge> edges;
                std::map<Lattice, std::vector<std::size_t>> leaving;
                for (const std::size_t k : standingCells) {
                    const auto i = static_cast<std::ptrdiff_t>(k % columns);
                    const auto j = static_cast<std::ptrdiff_t>(k / columns);
                    const std::array<Edge, 4> sides{Edge{{i, j}, {i + 1, j}, {i, j}, {i, j - 1}}, Edge{{i + 1, j}, {i + 1, j + 1}, {i, j}, {i + 1, j}},
                                                    Edge{{i + 1, j + 1}, {i, j + 1}, {i, j}, {i, j + 1}}, Edge{{i, j + 1}, {i, j}, {i, j}, {i - 1, j}}};
                    for (const Edge& e : sides) {
                        if (!isIn(e.out[0], e.out[1])) {
                            leaving[e.from].push_back(edges.size());
                            edges.push_back(e);
                        }
                    }
                }
                // Followed round, turning left where two cells meet only at a
                // corner (they are not one piece there): the loops.
                std::vector<bool> used(edges.size(), false);
                std::vector<Point2d> ring;
                std::vector<double> ringTops;
                double ringArea = 0.0;
                for (std::size_t start = 0; start < edges.size(); ++start) {
                    if (used[start]) {
                        continue;
                    }
                    std::vector<Point2d> points;
                    std::vector<double> heights;
                    std::size_t e = start;
                    while (!used[e]) {
                        used[e] = true;
                        const Edge& edge = edges[e];
                        Point2d a = middleOf(edge.in[0], edge.in[1]);
                        Point2d b = middleOf(edge.out[0], edge.out[1]);
                        const Cell& inner = cells[static_cast<std::size_t>(edge.in[1] * columnCount + edge.in[0])];
                        double top = inner.open ? highestNear(a, 1.5 * cell) : inner.top;
                        for (int halving = 0; halving < 8; ++halving) {
                            const Point2d m = (a + b) / 2.0;
                            double there = 0.0;
                            if (standsAt(m, there)) {
                                a = m;
                                top = there;
                            } else {
                                b = m;
                            }
                        }
                        points.push_back((a + b) / 2.0);
                        heights.push_back(top);
                        const Lattice way{edge.to[0] - edge.from[0], edge.to[1] - edge.from[1]};
                        const auto turnOf = [&](std::size_t following) {
                            const Lattice w{edges[following].to[0] - edges[following].from[0], edges[following].to[1] - edges[following].from[1]};
                            const std::ptrdiff_t cross = way[0] * w[1] - way[1] * w[0];
                            return cross > 0 ? 0 : (cross == 0 ? 1 : 2);
                        };
                        const auto& choices = leaving[edge.to];
                        e = *std::ranges::min_element(choices, {}, turnOf);
                    }
                    const double enclosed = areaOf(points);
                    if (enclosed > ringArea) {
                        ringArea = enclosed;
                        ring = std::move(points);
                        ringTops = std::move(heights);
                    }
                }
                if (ring.size() >= 3) {
                    // Sides broken where the metal's height steps, as where a
                    // lead's side runs on from over the pad to over a body
                    // behind it: a step kept two points either side of it.
                    const std::size_t m = ring.size();
                    std::vector<bool> steps(m, false);
                    // The height `by` (−2 to 1) points on from point k.
                    const auto heightAt = [&](std::size_t k, std::ptrdiff_t by) { return ringTops[(k + m - 2 + static_cast<std::size_t>(by + 2)) % m]; };
                    for (std::size_t k = 0; m >= 4 && k < m; ++k) {
                        const double before = heightAt(k, -1);
                        const double after = heightAt(k, 0);
                        steps[k] = std::abs(after - before) > heightStep && std::abs(heightAt(k, -2) - before) <= heightStep &&
                                   std::abs(heightAt(k, 1) - after) <= heightStep;
                    }
                    const std::vector<std::size_t> kept = simplified(ring, cell / 4.0, steps);
                    std::vector<Point2d> outline;
                    std::vector<double> sideTops;
                    for (std::size_t s = 0; s < kept.size(); ++s) {
                        outline.push_back(ring[kept[s]]);
                        const std::size_t end = s + 1 < kept.size() ? kept[s + 1] : kept.front() + ring.size();
                        std::vector<double> along;
                        for (std::size_t k = kept[s]; k <= end; ++k) {
                            along.push_back(ringTops[k % ring.size()]);
                        }
                        sideTops.push_back(std::max(std::min(median(along), reach), lead.bottom + 0.01));
                    }
                    if (outline.size() >= 3 && areaOf(outline) > 0.0 && !crossesItself(outline)) {
                        lead.outline = std::move(outline);
                        lead.tops = std::move(sideTops);
                    }
                }
                out.leads.push_back(std::move(lead));
            }
            return out;
        }

        // --- the pin through a hole -------------------------------------------------

        /// The pin standing in a through-hole pad's hole: its section where it
        /// leaves the hole, as a convex hull (anticlockwise), and for a round
        /// pin the circle through it; how high it rises past the pad's face;
        /// none found; or why the solder cannot be melted onto it.
        struct Pin {
            std::vector<Point2d> hull;
            std::optional<double> radius;
            Point2d centre{0.0, 0.0};
            double top = 0.0;
            std::optional<std::string> problem;
        };

        /// Where `facets` cross the plane at height `z`: a segment for each.
        std::vector<std::array<Point2d, 2>> sliced(const std::vector<Facet>& facets, double z) {
            std::vector<std::array<Point2d, 2>> out;
            for (const Facet& t : facets) {
                std::array<Point2d, 2> ends{};
                std::size_t found = 0;
                for (std::size_t k = 0; k < 3 && found < 2; ++k) {
                    const Vector3d& a = t[k];
                    const Vector3d& b = t[(k + 1) % 3];
                    if ((a.z() < z) != (b.z() < z)) {
                        const double f = (z - a.z()) / (b.z() - a.z());
                        ends[found++] = Point2d{a.x() + f * (b.x() - a.x()), a.y() + f * (b.y() - a.y())};
                    }
                }
                if (found == 2) {
                    out.push_back(ends);
                }
            }
            return out;
        }

        /// The pin of `facets` (in the pad's frame: its face at z = 0, the
        /// board beneath) standing in the hole `bore`, `depth` deep.
        Pin pinIn(const Loops& bore, const std::vector<Facet>& facets, double depth) {
            Pin out;
            const auto inBore = [&](const Point2d& p) { return inside(bore, p) || distanceTo(bore, p) <= margin; };
            // Just past the face, and off any face of the model lying level
            // there.
            std::vector<Point2d> section;
            for (const auto& [a, b] : sliced(facets, pinSlice + 1e-7 * std::numbers::sqrt2)) {
                const bool inA = inBore(a);
                if (inA != inBore(b)) {
                    out.problem = "its pin crosses the edge of its hole";
                    return out;
                }
                if (inA) {
                    section.push_back(a);
                    section.push_back(b);
                }
            }
            if (section.empty()) {
                // Metal halfway down the barrel: a pin that stops short.
                for (const auto& [a, b] : sliced(facets, -depth / 2.0 + 1e-7 * std::numbers::sqrt3)) {
                    if (inside(bore, a) && inside(bore, b)) {
                        out.problem = "its pin ends inside its hole";
                        return out;
                    }
                }
                return out;
            }
            out.hull = hullOf(std::move(section), 1e-6);
            if (out.hull.empty()) {
                out.problem = "its pin has no breadth";
                return out;
            }
            // Its centroid, and round if every corner, and the middle of every
            // side, is about as far from it.
            double twice = 0.0;
            Point2d sum{0.0, 0.0};
            for (std::size_t i = 0; i < out.hull.size(); ++i) {
                const Point2d& a = out.hull[i];
                const Point2d& b = out.hull[(i + 1) % out.hull.size()];
                const double cross = a.x() * b.y() - b.x() * a.y();
                twice += cross;
                sum += Point2d{(a.x() + b.x()) * cross, (a.y() + b.y()) * cross};
            }
            out.centre = Point2d{sum.x() / (3.0 * twice), sum.y() / (3.0 * twice)};
            double nearest = std::numeric_limits<double>::max();
            double furthest = 0.0;
            for (std::size_t i = 0; i < out.hull.size(); ++i) {
                const Point2d& p = out.hull[i];
                const Point2d middle = (p + out.hull[(i + 1) % out.hull.size()]) / 2.0;
                for (const double d : {(p - out.centre).magnitude(), (middle - out.centre).magnitude()}) {
                    nearest = std::min(nearest, d);
                    furthest = std::max(furthest, d);
                }
            }
            if (furthest - nearest <= std::max(0.002, 0.05 * furthest)) {
                out.radius = furthest;
            }
            // How high it rises: where rays up through its section first
            // leave metal, the median of them, or as far as it was looked for.
            Point2d low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
            Point2d high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
            for (const Point2d& p : out.hull) {
                low = Point2d{std::min(low.x(), p.x()), std::min(low.y(), p.y())};
                high = Point2d{std::max(high.x(), p.x()), std::max(high.y(), p.y())};
            }
            constexpr int across = 9;
            std::vector<double> tops;
            for (int j = 0; j < across; ++j) {
                for (int i = 0; i < across; ++i) {
                    const Point2d c{low.x() + (high.x() - low.x()) * (i + 0.5 + 1e-7 * std::numbers::sqrt2) / across,
                                    low.y() + (high.y() - low.y()) * (j + 0.5 + 1e-7 * std::numbers::sqrt3) / across};
                    if (!inside({out.hull}, c)) {
                        continue;
                    }
                    double first = std::numeric_limits<double>::max();
                    for (const Facet& t : facets) {
                        const double d = (t[1].x() - t[0].x()) * (t[2].y() - t[0].y()) - (t[1].y() - t[0].y()) * (t[2].x() - t[0].x());
                        // Faces looking up, where a ray leaves the metal.
                        if (!(d > 0.0) || std::max({t[0].z(), t[1].z(), t[2].z()}) <= pinSlice) {
                            continue;
                        }
                        const auto side = [&](const Vector3d& a, const Vector3d& b) {
                            return ((b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x())) / d;
                        };
                        const double u = side(t[1], t[2]);
                        const double v = side(t[2], t[0]);
                        const double w = side(t[0], t[1]);
                        if (u < 0.0 || v < 0.0 || w < 0.0) {
                            continue;
                        }
                        const double z = u * t[0].z() + v * t[1].z() + w * t[2].z();
                        if (z > pinSlice) {
                            first = std::min(first, z);
                        }
                    }
                    tops.push_back(std::min(first, pinReach));
                }
            }
            out.top = pinReach;
            if (!tops.empty()) {
                std::ranges::nth_element(tops, tops.begin() + static_cast<std::ptrdiff_t>(tops.size() / 2));
                out.top = tops[tops.size() / 2];
            }
            return out;
        }

        // --- planning and solving --------------------------------------------------

        /// What a deposit is to be, in its frame.
        struct Plan {
            Frame frame;
            Loops region;
            std::vector<Lead> leads;
            /// Metal standing on it little of which lies on it, told of.
            std::optional<std::string> suspect;
            double volume = 0.0;
            Key key;
            std::optional<std::string> problem;
            /// A through-hole pad's: the pin its solder climbs (none for a
            /// dome), in this frame; and the solder filling its barrel round
            /// the pin, in the model's frame.
            bool throughHole = false;
            std::optional<Wall> pin;
            std::vector<step::Prism> barrel;
            /// Paste's: how much its open vias' barrels hold (Deposit::vias).
            double capacity = 0.0;
        };

        /// What a through-hole pad's deposit is to be: the pin standing in
        /// its hole found, its region the pad less the pin's section, and its
        /// solder the barrel's gap round the pin (as a prism) and a fillet
        /// (filletVolume()) besides what the deposit holds.
        Plan throughHoleOf(const Deposit& deposit, const std::vector<Facet>& facets, const Physics& physics) {
            Plan plan;
            plan.throughHole = true;
            const Deposit::Hole& hole = *deposit.hole;
            const Frame upright{deposit.face, deposit.front, 0, Point2d{0.0, 0.0}};
            const auto framed = [&](const BRep2d& shape) {
                Loops out;
                for (auto loop : loopsOf(shape, physics.maxError / 2.0)) {
                    for (Point2d& p : loop) {
                        p = upright.in(p);
                    }
                    if (!deposit.front) {
                        std::ranges::reverse(loop);
                    }
                    out.push_back(std::move(loop));
                }
                return out;
            };
            Loops region = framed(deposit.region);
            const Loops bore = framed(hole.bore);
            if (region.empty() || !(areaOf(region) > 0.0) || bore.empty()) {
                plan.problem = "its metal has no area";
                return plan;
            }
            std::vector<Facet> moved;
            moved.reserve(facets.size());
            for (const Facet& f : facets) {
                moved.push_back({upright.in(f[0]), upright.in(f[1]), upright.in(f[2])});
            }
            const Pin pin = pinIn(bore, moved, hole.depth);
            if (pin.problem) {
                plan.problem = pin.problem;
                return plan;
            }
            double padPerimeter = 0.0;
            for (const auto& loop : region) {
                if (areaOf(loop) > 0.0) {
                    padPerimeter += perimeterOf(loop);
                }
            }
            double pinPerimeter = 0.0;
            std::optional<Wall> wall;
            BRep2d barrel = hole.bore;
            if (!pin.hull.empty()) {
                Wall standingWall;
                standingWall.closed = true;
                standingWall.bottom = 0.0;
                standingWall.top = pin.top;
                std::vector<Point2d> foot;
                BRep2d section;
                if (pin.radius) {
                    // The circle, its sides short enough that the solver
                    // divides none of them.
                    const double radius = *pin.radius;
                    const int sides = std::max(24, static_cast<int>(std::ceil(2.0 * std::numbers::pi * radius / 0.01)));
                    for (int k = 0; k < sides; ++k) {
                        const double a = 2.0 * std::numbers::pi * k / sides;
                        foot.push_back(pin.centre + Point2d{std::cos(a), std::sin(a)} * radius);
                    }
                    standingWall.radius = radius;
                    standingWall.centre = pin.centre;
                    pinPerimeter = 2.0 * std::numbers::pi * radius;
                    section = geo::Circle2d{upright.out(pin.centre), radius}.brep();
                } else {
                    foot = pin.hull;
                    standingWall.profile = pin.hull;
                    pinPerimeter = perimeterOf(foot);
                    std::vector<Point2d> placed;
                    for (const Point2d& p : foot) {
                        placed.push_back(upright.out(p));
                    }
                    section = shapeOf({placed});
                }
                for (const Point2d& p : foot) {
                    if (!inside(region, p) || distanceTo(region, p) < minRing) {
                        plan.problem = "its pin runs off its pad";
                        return plan;
                    }
                }
                std::ranges::reverse(foot);
                region.push_back(std::move(foot));
                wall = standingWall;
                barrel = hole.bore.subtracted(anticlockwise(section));
            }
            plan.volume = deposit.volume + filletVolume(areaOf(region), padPerimeter, pinPerimeter);
            const double bottom = deposit.front ? deposit.face - hole.depth : deposit.face;
            const double top = deposit.front ? deposit.face : deposit.face + hole.depth;
            if (hole.depth > 0.0) {
                for (auto& piece : anticlockwise(std::move(barrel)).components()) {
                    plan.barrel.push_back(step::Prism{std::move(piece), bottom, top});
                }
            }
            // Each quarter turn, the pad moved to its least corner; the turns
            // giving the least key of its shape, the pin's hole in it.
            std::optional<Key> best;
            for (int turns = 0; turns < 4; ++turns) {
                Point2d least{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
                for (const auto& loop : region) {
                    for (const Point2d& p : loop) {
                        const Point2d q = turned(p, turns);
                        least = Point2d{std::min(least.x(), q.x()), std::min(least.y(), q.y())};
                    }
                }
                Loops turnedRegion;
                for (const auto& loop : region) {
                    std::vector<Point2d> turnedLoop;
                    for (const Point2d& p : loop) {
                        turnedLoop.push_back(turned(p, turns) - least);
                    }
                    turnedRegion.push_back(std::move(turnedLoop));
                }
                Key key = keyOf(turnedRegion);
                if (best && !(key < *best)) {
                    continue;
                }
                best = key;
                plan.frame = Frame{deposit.face, deposit.front, turns, least};
                plan.region = std::move(turnedRegion);
                plan.pin.reset();
                if (wall) {
                    Wall w = *wall;
                    for (Point2d& p : w.profile) {
                        p = turned(p, turns) - least;
                    }
                    w.centre = turned(w.centre, turns) - least;
                    plan.pin = w;
                }
            }
            // Marked apart from paste's keys.
            plan.key = {-1};
            plan.key.insert(plan.key.end(), best->begin(), best->end());
            plan.key.push_back(quantised(plan.volume, volumeQuantum));
            if (plan.pin) {
                plan.key.push_back(quantised(plan.pin->top, quantum));
                plan.key.push_back(quantised(plan.pin->radius, quantum));
            }
            return plan;
        }

        /// A share as a percentage, for warnings: "only 28%", "under 1%".
        std::string percent(double share) {
            return share < 0.01 ? std::string("under 1%") : std::format("only {:.0f}%", std::floor(100.0 * share));
        }

        Plan planOf(const Deposit& deposit, const std::vector<Facet>& facets, const std::vector<std::size_t>& pieceOf, const std::vector<Piece>& pieces,
                    const Physics& physics) {
            if (deposit.hole) {
                return throughHoleOf(deposit, facets, physics);
            }
            Plan plan;
            plan.volume = deposit.volume;
            if (!(deposit.volume > 0.0)) {
                plan.problem = "it holds no solder";
                return plan;
            }
            double capacity = 0.0;
            for (const Deposit::Hole& via : deposit.vias) {
                capacity += std::abs(via.bore.signedArea()) * via.depth;
            }
            // The pad in the deposit's frame, before it is turned.
            Frame upright{deposit.face, deposit.front, 0, Point2d{0.0, 0.0}};
            Loops region;
            for (auto loop : loopsOf(deposit.region, physics.maxError / 2.0)) {
                for (Point2d& p : loop) {
                    p = upright.in(p);
                }
                if (!deposit.front) {
                    std::ranges::reverse(loop);
                }
                region.push_back(std::move(loop));
            }
            if (region.empty() || !(areaOf(region) > 0.0)) {
                plan.problem = "its metal has no area";
                return plan;
            }
            // Each quarter turn, the pad moved to its least corner; the turns
            // giving the least key of its shape alone.
            struct Candidate {
                Frame frame;
                Loops region;
                Key key;
            };
            std::vector<Candidate> candidates;
            for (int turns = 0; turns < 4; ++turns) {
                Candidate c;
                c.frame = Frame{deposit.face, deposit.front, turns, Point2d{0.0, 0.0}};
                Point2d least{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
                for (const auto& loop : region) {
                    for (const Point2d& p : loop) {
                        const Point2d q = turned(p, turns);
                        least = Point2d{std::min(least.x(), q.x()), std::min(least.y(), q.y())};
                    }
                }
                c.frame.offset = least;
                for (const auto& loop : region) {
                    std::vector<Point2d> moved;
                    for (const Point2d& p : loop) {
                        moved.push_back(turned(p, turns) - least);
                    }
                    c.region.push_back(std::move(moved));
                }
                c.key = keyOf(c.region);
                candidates.push_back(std::move(c));
            }
            const Key& least = std::ranges::min_element(candidates, {}, &Candidate::key)->key;
            std::optional<Plan> best;
            for (const Candidate& c : candidates) {
                if (c.key != least) {
                    continue;
                }
                Plan p;
                p.frame = c.frame;
                p.region = c.region;
                p.volume = deposit.volume;
                p.capacity = capacity;
                std::vector<Facet> moved;
                moved.reserve(facets.size());
                for (const Facet& f : facets) {
                    // In from the model's frame: the back's half turn about x
                    // keeps triangles turning the same way.
                    moved.push_back({c.frame.in(f[0]), c.frame.in(f[1]), c.frame.in(f[2])});
                }
                Standing found = leadsOn(p.region, moved, pieceOf, deposit.volume);
                if (found.problem) {
                    p.problem = found.problem;
                    return p;
                }
                p.leads = std::move(found.leads);
                // More than one piece of metal standing on it: each less than
                // half of whose face toward the board lies over the pad told
                // of, as maybe not metal, a short, or a pad of the wrong shape.
                if (found.onPad.size() > 1) {
                    std::vector<std::string> told;
                    for (const auto& [piece, area] : found.onPad) {
                        if (piece >= pieces.size() || pieces[piece].assumed) {
                            continue;
                        }
                        const double whole = deposit.front ? pieces[piece].below : pieces[piece].above;
                        if (whole > 0.0 && area < suspectShare * whole) {
                            const std::string& footprint = pieces[piece].footprint;
                            told.push_back(std::format("touches a piece of {}metal {} of whose face toward the board lies over the pad",
                                                       footprint.empty() || footprint == deposit.reference ? std::string() : footprint + "'s ",
                                                       percent(area / whole)));
                        }
                    }
                    if (!told.empty()) {
                        std::string text;
                        for (const std::string& t : told) {
                            text += (text.empty() ? "" : ", and ") + t;
                        }
                        p.suspect = text + ": it may not be metal, it may be a short, or the pad may be the wrong shape";
                    }
                }
                p.key = c.key;
                p.key.push_back(quantised(deposit.volume, volumeQuantum));
                p.key.push_back(quantised(capacity, volumeQuantum));
                p.key.push_back(static_cast<std::int64_t>(p.leads.size()));
                for (const Lead& lead : p.leads) {
                    for (const auto* line : {&lead.hull, &lead.outline}) {
                        p.key.push_back(static_cast<std::int64_t>(line->size()));
                        for (const Point2d& q : *line) {
                            p.key.push_back(quantised(q.x(), quantum));
                            p.key.push_back(quantised(q.y(), quantum));
                        }
                    }
                    for (const double t : lead.tops) {
                        p.key.push_back(quantised(t, quantum));
                    }
                    p.key.push_back(quantised(lead.bottom, quantum));
                    p.key.push_back(quantised(lead.top, quantum));
                }
                if (!best || p.key < best->key) {
                    best = std::move(p);
                }
            }
            return std::move(*best);
        }

        /// A joint found, in its frame.
        struct Solved {
            std::optional<Surface> surface;
            /// The films beneath the terminations, each from the pad up to how
            /// thick it is.
            std::vector<std::pair<BRep2d, double>> films;
            /// How much its open vias draw down their barrels.
            double drawn = 0.0;
            std::optional<std::string> problem;
        };

        Solved solve(const Plan& plan, const Physics& physics) {
            Solved out;
            Settings settings;
            settings.contactAngle = physics.contactAngle;
            settings.capillaryLength = physics.capillaryLength;
            settings.maxError = physics.maxError;
            settings.maxLevels = 4;
            settings.iterations = 3000;
            settings.maxTriangles = 60000;
            const auto dome = [&](const Loops& region, double volume) {
                if (auto made = joint(region, std::nullopt, volume, settings)) {
                    out.surface = std::move(made->surface);
                } else {
                    out.problem = "its solder did not settle";
                }
            };
            if (plan.throughHole) {
                if (auto made = joint(plan.region, plan.pin, plan.volume, settings)) {
                    out.surface = std::move(made->surface);
                } else {
                    out.problem = "its solder did not settle";
                }
                return out;
            }
            // What the open vias draw down of `available`: as much as they
            // hold, the joint keeping the rest.
            const auto draw = [&](double available) { return std::min(plan.capacity, std::max(0.0, available)); };
            // Whether what the vias leave is too little to keep.
            const auto starved = [&](double rest) { return plan.capacity > 0.0 && rest < 0.02 * plan.volume; };
            if (plan.leads.empty()) {
                out.drawn = draw(plan.volume);
                if (!starved(plan.volume - out.drawn)) {
                    dome(plan.region, plan.volume - out.drawn);
                }
                return out;
            }
            // Standing on `walls`, one for each lead, each from its gap.
            const auto standOn = [&](const std::vector<Wall>& walls) {
                Solved made;
                const BRep2d pad = shapeOf(plan.region);
                BRep2d bare = pad;
                std::vector<BRep2d> unders;
                std::vector<double> covers;
                double covered = 0.0;
                double deepest = 0.0;
                for (const Wall& wall : walls) {
                    const BRep2d lead = shapeOf({wall.profile});
                    unders.push_back(pad.intersected(lead));
                    covers.push_back(unders.back().signedArea());
                    covered += covers.back();
                    deepest = std::max(deepest, wall.bottom);
                    bare = bare.subtracted(lead);
                }
                const double whole = pad.signedArea();
                const double open = bare.signedArea();
                if (!(covered > 1e-9 * whole)) {
                    made.drawn = draw(plan.volume);
                    if (starved(plan.volume - made.drawn)) {
                        return made;
                    }
                    if (auto domed = joint(plan.region, std::nullopt, plan.volume - made.drawn, settings)) {
                        made.surface = std::move(domed->surface);
                    } else {
                        made.problem = "its solder did not settle";
                    }
                    return made;
                }
                // The films beneath the leads, each as thick as its gap; or,
                // the solder short, as thick as it allows, alike beneath each
                // but no thicker than its gap.  How much they hold, and the
                // films made of `available`, and what they take of it.
                const auto filmed = [&](double thickness) {
                    double total = 0.0;
                    for (std::size_t k = 0; k < walls.size(); ++k) {
                        total += covers[k] * std::min(walls[k].bottom, thickness);
                    }
                    return total;
                };
                const double full = filmed(deepest);
                const auto film = [&](double available) {
                    double thickness = deepest;
                    if (full > available) {
                        double low = 0.0;
                        for (int halving = 0; halving < 60; ++halving) {
                            const double middle = (low + thickness) / 2.0;
                            (filmed(middle) < available ? low : thickness) = middle;
                        }
                    }
                    for (std::size_t k = 0; k < walls.size(); ++k) {
                        const double depth = std::min(walls[k].bottom, thickness);
                        if (depth > 1e-6 && covers[k] > 0.0) {
                            made.films.emplace_back(unders[k], depth);
                        }
                    }
                    return filmed(thickness);
                };
                if (open < 0.01 * whole) {
                    made.drawn = draw(plan.volume - film(plan.volume));
                    return made;
                }
                // The bare metal round the leads, but for slivers (under 1%
                // of it) left where a lead's outline meets the pad's edge.
                // Where a lead lies across the pad, more than one piece.
                std::vector<BRep2d> pieces;
                double kept = 0.0;
                for (BRep2d& piece : bare.components()) {
                    const double area = piece.signedArea();
                    if (area >= 0.01 * open) {
                        kept += area;
                        pieces.push_back(std::move(piece));
                    }
                }
                if (pieces.empty()) {
                    made.problem = "its lead divides it";
                    return made;
                }
                // The films first (the gaps are the narrowest), then the vias.
                const double past = plan.volume - full;
                made.drawn = draw(past);
                const double rest = past - made.drawn;
                if (rest < 0.02 * plan.volume || rest / kept < 0.001) {
                    // Starved: all of it drawn in beneath the terminations,
                    // or down the vias.
                    film(plan.volume - made.drawn);
                    return made;
                }
                film(full);
                // The pieces one liquid, joined through the films beneath the
                // leads: solved together, so that they settle at one pressure,
                // each holding what that pressure leaves it.
                Loops region;
                for (const BRep2d& piece : pieces) {
                    for (auto& loop : loopsOf(piece, physics.maxError / 2.0)) {
                        region.push_back(std::move(loop));
                    }
                }
                auto solved = joint(region, walls, rest, settings);
                if (!solved) {
                    made.problem = "its solder did not settle";
                    made.films.clear();
                    return made;
                }
                made.surface = std::move(solved->surface);
                return made;
            };
            // On each lead's outline, each side as high as the metal rises
            // there; failing that, on their convex hulls, as high as most of
            // each rises (an outline too ragged to solve on).
            const auto wallsOf = [&](bool outlines) {
                std::vector<Wall> walls;
                for (const Lead& lead : plan.leads) {
                    Wall wall;
                    wall.closed = true;
                    wall.bottom = lead.bottom;
                    if (outlines && !lead.outline.empty()) {
                        wall.profile = lead.outline;
                        wall.tops = lead.tops;
                        wall.top = std::ranges::max(lead.tops);
                    } else {
                        wall.profile = lead.hull;
                        wall.top = lead.top;
                    }
                    walls.push_back(std::move(wall));
                }
                return walls;
            };
            if (std::ranges::any_of(plan.leads, [](const Lead& lead) { return !lead.outline.empty(); })) {
                Solved made = standOn(wallsOf(true));
                if (!made.problem) {
                    return made;
                }
            }
            return standOn(wallsOf(false));
        }

    }  // namespace

    // --- Neighbourhoods ------------------------------------------------------------

    Neighbourhoods::Neighbourhoods(const std::vector<Deposit>& deposits) {
        constexpr double grown = 0.05;
        Point2d low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Point2d high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
        double size = 0.0;
        for (const Deposit& d : deposits) {
            const auto box = d.region.boundingBox();
            Zone z;
            z.low = Point2d{box.min().x() - grown, box.min().y() - grown};
            z.high = Point2d{box.max().x() + grown, box.max().y() + grown};
            const double below = d.hole ? std::max(d.hole->depth, 0.2) : 0.2;
            const double above = d.hole ? pinReach : reach;
            z.bottom = d.front ? d.face - below : d.face - above;
            z.top = d.front ? d.face + above : d.face + below;
            low = Point2d{std::min(low.x(), z.low.x()), std::min(low.y(), z.low.y())};
            high = Point2d{std::max(high.x(), z.high.x()), std::max(high.y(), z.high.y())};
            size = std::max({size, z.high.x() - z.low.x(), z.high.y() - z.low.y()});
            _zones.push_back(z);
        }
        if (_zones.empty()) {
            return;
        }
        _origin = low;
        _cell = std::max(size, 0.5);
        _columns = static_cast<std::size_t>((high.x() - low.x()) / _cell) + 1;
        _rows = static_cast<std::size_t>((high.y() - low.y()) / _cell) + 1;
        // A grid as coarse as the largest zone, but not so many cells as to
        // fill memory.
        while (_columns * _rows > 4 * _zones.size() + 1024) {
            _cell *= 2.0;
            _columns = static_cast<std::size_t>((high.x() - low.x()) / _cell) + 1;
            _rows = static_cast<std::size_t>((high.y() - low.y()) / _cell) + 1;
        }
        _grid.resize(_columns * _rows);
        for (std::size_t k = 0; k < _zones.size(); ++k) {
            const Zone& z = _zones[k];
            const auto x0 = static_cast<std::size_t>((z.low.x() - _origin.x()) / _cell);
            const auto x1 = std::min(_columns - 1, static_cast<std::size_t>((z.high.x() - _origin.x()) / _cell));
            const auto y0 = static_cast<std::size_t>((z.low.y() - _origin.y()) / _cell);
            const auto y1 = std::min(_rows - 1, static_cast<std::size_t>((z.high.y() - _origin.y()) / _cell));
            for (std::size_t y = y0; y <= y1; ++y) {
                for (std::size_t x = x0; x <= x1; ++x) {
                    _grid[y * _columns + x].push_back(k);
                }
            }
        }
    }

    void Neighbourhoods::near(const Facet& facet, std::vector<std::size_t>& out) const {
        if (_zones.empty()) {
            return;
        }
        const double x0 = std::min({facet[0].x(), facet[1].x(), facet[2].x()});
        const double x1 = std::max({facet[0].x(), facet[1].x(), facet[2].x()});
        const double y0 = std::min({facet[0].y(), facet[1].y(), facet[2].y()});
        const double y1 = std::max({facet[0].y(), facet[1].y(), facet[2].y()});
        const double z0 = std::min({facet[0].z(), facet[1].z(), facet[2].z()});
        const double z1 = std::max({facet[0].z(), facet[1].z(), facet[2].z()});
        const auto index = [&](double v, double from, std::size_t count) {
            return static_cast<std::size_t>(std::clamp((v - from) / _cell, 0.0, static_cast<double>(count - 1)));
        };
        const std::size_t first = out.size();
        for (std::size_t y = index(y0, _origin.y(), _rows); y <= index(y1, _origin.y(), _rows); ++y) {
            for (std::size_t x = index(x0, _origin.x(), _columns); x <= index(x1, _origin.x(), _columns); ++x) {
                for (const std::size_t k : _grid[y * _columns + x]) {
                    const Zone& z = _zones[k];
                    if (x1 >= z.low.x() && x0 <= z.high.x() && y1 >= z.low.y() && y0 <= z.high.y() && z1 >= z.bottom && z0 <= z.top &&
                        std::find(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(), k) == out.end()) {
                        out.push_back(k);
                    }
                }
            }
        }
    }

    // --- melting -------------------------------------------------------------------

    double filletVolume(double area, double padPerimeter, double pinPerimeter) {
        const double rims = padPerimeter + pinPerimeter;
        if (!(area > 0.0) || !(rims > 0.0)) {
            return 0.0;
        }
        constexpr double pi = std::numbers::pi;
        const double width = 2.0 * area / rims;
        const double centroid = (10.0 - 3.0 * pi) / (12.0 - 3.0 * pi);
        return (1.0 - pi / 4.0) * width * width * (pinPerimeter + 2.0 * pi * centroid * width);
    }

    std::vector<Melted> melt(const std::vector<Deposit>& deposits, const std::vector<Metal>& metal, const std::vector<Piece>& pieces,
                             const Physics& physics) {
        const std::size_t count = deposits.size();
        // How low each piece of metal comes over each paste deposit's metal,
        // above its face (below it, into a hole, a pin).
        std::vector<std::map<std::size_t, double>> lows(count);
        threadPool().forEach(count, [&](std::size_t i) {
            if (i >= metal.size() || deposits[i].hole) {
                return;
            }
            const Deposit& deposit = deposits[i];
            const auto box = deposit.region.boundingBox();
            const Point2d low = Point2d{box.min().x(), box.min().y()} - Point2d{margin, margin};
            const Point2d high = Point2d{box.max().x(), box.max().y()} + Point2d{margin, margin};
            for (std::size_t f = 0; f < metal[i].facets.size(); ++f) {
                const Facet& t = metal[i].facets[f];
                if (std::max({t[0].x(), t[1].x(), t[2].x()}) < low.x() || std::min({t[0].x(), t[1].x(), t[2].x()}) > high.x() ||
                    std::max({t[0].y(), t[1].y(), t[2].y()}) < low.y() || std::min({t[0].y(), t[1].y(), t[2].y()}) > high.y()) {
                    continue;
                }
                double h = std::numeric_limits<double>::max();
                for (const Vector3d& v : t) {
                    h = std::min(h, deposit.front ? v.z() - deposit.face : deposit.face - v.z());
                }
                const auto [at, added] = lows[i].try_emplace(metal[i].pieces[f], h);
                at->second = std::min(at->second, h);
            }
        });
        // Each footprint's lowest metal on its pads, pins aside: a lead of it
        // comes down near that, and metal of it that does not (a case beside
        // its leads, overhanging a pad) is not a lead.
        std::size_t owners = 0;
        for (const Piece& piece : pieces) {
            owners = std::max(owners, piece.owner + 1);
        }
        std::vector<double> lowest(owners, std::numeric_limits<double>::max());
        for (std::size_t i = 0; i < count; ++i) {
            for (const auto& [piece, h] : lows[i]) {
                if (h >= -pinDepth && piece < pieces.size()) {
                    lowest[pieces[piece].owner] = std::min(lowest[pieces[piece].owner], std::max(h, 0.0));
                }
            }
        }
        const auto isLead = [&](std::size_t i, std::size_t piece) {
            const auto at = lows[i].find(piece);
            if (at == lows[i].end() || at->second < -pinDepth || piece >= pieces.size()) {
                return true;
            }
            return std::max(at->second, 0.0) <= lowest[pieces[piece].owner] + nearLowest;
        };
        std::vector<Plan> plans(count);
        threadPool().forEach(count, [&](std::size_t i) {
            std::vector<Facet> facets;
            std::vector<std::size_t> pieceOf;
            if (i < metal.size()) {
                for (std::size_t f = 0; f < metal[i].facets.size(); ++f) {
                    if (deposits[i].hole || isLead(i, metal[i].pieces[f])) {
                        facets.push_back(metal[i].facets[f]);
                        pieceOf.push_back(metal[i].pieces[f]);
                    }
                }
            }
            plans[i] = planOf(deposits[i], facets, pieceOf, pieces, physics);
        });
        // Each distinct joint once.
        std::map<Key, std::size_t> joints;
        std::vector<std::size_t> firstOf;
        std::vector<std::size_t> jointOf(count, 0);
        for (std::size_t i = 0; i < count; ++i) {
            if (plans[i].problem) {
                continue;
            }
            const auto [found, added] = joints.try_emplace(plans[i].key, firstOf.size());
            if (added) {
                firstOf.push_back(i);
            }
            jointOf[i] = found->second;
        }
        std::vector<Solved> solved(firstOf.size());
        threadPool().forEach(firstOf.size(), [&](std::size_t k) { solved[k] = solve(plans[firstOf[k]], physics); });
        // Each placed back where its deposit is.
        std::vector<Melted> out(count);
        for (std::size_t i = 0; i < count; ++i) {
            const Plan& plan = plans[i];
            Melted& melted = out[i];
            if (plan.problem) {
                melted.problem = plan.problem;
                continue;
            }
            const Solved& joint = solved[jointOf[i]];
            if (joint.problem) {
                melted.problem = joint.problem;
                continue;
            }
            if (joint.surface) {
                Surface placed;
                placed.triangles = joint.surface->triangles;
                placed.points.reserve(joint.surface->points.size());
                for (const Vector3d& p : joint.surface->points) {
                    placed.points.push_back(plan.frame.out(p));
                }
                for (const Vector3d& n : joint.surface->normals) {
                    placed.normals.push_back(plan.frame.outward(n));
                }
                melted.surfaces.push_back(std::move(placed));
            }
            for (const auto& [shape, thickness] : joint.films) {
                BRep2d film = shape.transformed(plan.frame.outMatrix());
                if (film.signedArea() < 0.0) {
                    for (auto& loop : film.loops) {
                        loop = loop.reversed();
                    }
                }
                const double face = deposits[i].face;
                for (auto& piece : film.components()) {
                    melted.prisms.push_back(
                        step::Prism{std::move(piece), deposits[i].front ? face : face - thickness, deposits[i].front ? face + thickness : face});
                }
            }
            melted.prisms.insert(melted.prisms.end(), plan.barrel.begin(), plan.barrel.end());
            // The open vias' barrels, filled from the pad, each as deep as the
            // rest until it is full.
            const std::vector<Deposit::Hole>& vias = deposits[i].vias;
            if (joint.drawn > 0.0 && !vias.empty()) {
                const auto held = [&](double depth) {
                    double total = 0.0;
                    for (const Deposit::Hole& via : vias) {
                        total += std::abs(via.bore.signedArea()) * std::min(depth, via.depth);
                    }
                    return total;
                };
                double low = 0.0;
                double high = std::ranges::max(vias, {}, &Deposit::Hole::depth).depth;
                for (int halving = 0; halving < 60 && held(high) > joint.drawn; ++halving) {
                    const double middle = (low + high) / 2.0;
                    (held(middle) < joint.drawn ? low : high) = middle;
                }
                const double face = deposits[i].face;
                for (const Deposit::Hole& via : vias) {
                    const double depth = std::min(high, via.depth);
                    for (auto& piece : anticlockwise(via.bore).components()) {
                        melted.prisms.push_back(step::Prism{std::move(piece), deposits[i].front ? face - depth : face, deposits[i].front ? face : face + depth});
                    }
                }
            }
            // Told of where the vias leave the joint short: not where the
            // film beneath a lead takes all but a sliver (2%, as a starved
            // joint's) before them.
            if (joint.drawn >= 0.02 * plan.volume && joint.drawn < plan.capacity * (1.0 - 1e-9)) {
                const bool one = vias.size() == 1;
                melted.notice = std::format("runs down its {} open via{}, which would hold {:.3f} mm³: {} {:.3f} of its {:.3f} mm³, starving its joint",
                                            vias.size(), one ? "" : "s", plan.capacity, one ? "it draws" : "they draw", joint.drawn, plan.volume);
            }
            if (plan.suspect) {
                melted.notice = melted.notice ? *melted.notice + "; and it " + *plan.suspect : *plan.suspect;
            }
        }
        return out;
    }

}  // namespace qicad::detail::reflow
