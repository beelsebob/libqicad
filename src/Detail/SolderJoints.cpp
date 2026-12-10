#include "Detail/SolderJoints.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <numbers>
#include <utility>

#include "Detail/ThreadPool.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Transform.hpp"

namespace kicad::detail::reflow {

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
        constexpr double standing = 0.1;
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
        /// stands (anticlockwise), how high above the pad it begins and how
        /// high it rises; none found; or a reason it cannot be taken so.
        struct Lead {
            std::vector<Point2d> hull;
            double bottom = 0.0;
            double top = 0.0;
            std::optional<std::string> problem;
        };

        /// The metal of `facets` on the pad `loops` bound (in the pad's
        /// frame), where solder of `volume` could reach it.
        Lead leadOn(const Loops& loops, const std::vector<Facet>& facets, double volume) {
            Lead out;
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
            // (which a vertical ray cannot meet) left out.
            constexpr std::size_t bucket = 4;
            const std::size_t bucketColumns = (columns + bucket - 1) / bucket;
            const std::size_t bucketRows = (rows + bucket - 1) / bucket;
            std::vector<std::vector<std::size_t>> buckets(bucketColumns * bucketRows);
            for (std::size_t f = 0; f < facets.size(); ++f) {
                const Facet& t = facets[f];
                const Vector3d n = (t[1] - t[0]).cross(t[2] - t[0]);
                if (!(std::abs(n.z()) > 1e-12 * n.magnitude())) {
                    continue;
                }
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
                        buckets[by * bucketColumns + bx].push_back(f);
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
                double bottom = 0.0;
                double top = 0.0;
            };
            std::vector<Cell> cells(columns * rows);
            std::vector<std::pair<double, bool>> hits;
            const double jitterX = 0.5 + 1e-7 * std::numbers::sqrt2;
            const double jitterY = 0.5 + 1e-7 * std::numbers::sqrt3;
            for (std::size_t j = 0; j < rows; ++j) {
                for (std::size_t i = 0; i < columns; ++i) {
                    const Point2d c{low.x() + (static_cast<double>(i) + jitterX) * cell, low.y() + (static_cast<double>(j) + jitterY) * cell};
                    Cell& here = cells[j * columns + i];
                    here.near = inside(loops, c) || distanceTo(loops, c) <= margin;
                    here.hole = !here.near && inside(outer, c);
                    if (!here.near && !here.hole) {
                        continue;
                    }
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
                        hits.emplace_back(u * t[0].z() + v * t[1].z() + w * t[2].z(), d > 0.0);
                    }
                    std::ranges::sort(hits);
                    bool in = false;
                    double enter = std::numeric_limits<double>::lowest();
                    for (const auto& [z, leaving] : hits) {
                        if (!leaving) {
                            if (!in) {
                                enter = z;
                                in = true;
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
                        here.bottom = std::max(enter, 0.0);
                        here.top = reach;
                    }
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
            std::vector<std::size_t> standingCells;
            std::vector<int> group(cells.size(), -1);
            for (std::size_t k = 0; k < cells.size(); ++k) {
                if (cells[k].near && cells[k].metal && cells[k].bottom <= lowest + standing) {
                    standingCells.push_back(k);
                    group[k] = 0;
                }
            }
            // One piece of metal, else not a termination.
            {
                std::deque<std::size_t> next{standingCells.front()};
                group[standingCells.front()] = 1;
                std::size_t reached = 0;
                while (!next.empty()) {
                    const std::size_t k = next.front();
                    next.pop_front();
                    ++reached;
                    const std::size_t i = k % columns;
                    const std::size_t j = k / columns;
                    const auto visit = [&](std::size_t m) {
                        if (group[m] == 0) {
                            group[m] = 1;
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
                if (reached != standingCells.size()) {
                    out.problem = "more than one piece of metal stands on it";
                    return out;
                }
            }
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
            const auto median = [](std::vector<double>& values) {
                std::ranges::nth_element(values, values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2));
                return values[values.size() / 2];
            };
            out.hull = hullOf(std::move(corners), cell / 4.0);
            if (out.hull.empty()) {
                return Lead{};
            }
            out.bottom = median(bottoms);
            out.top = std::max(std::min(median(tops), reach), out.bottom + 0.01);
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
            Lead lead;
            double volume = 0.0;
            Key key;
            std::optional<std::string> problem;
            /// A through-hole pad's: the pin its solder climbs (none for a
            /// dome), in this frame; and the solder filling its barrel round
            /// the pin, in the model's frame.
            bool throughHole = false;
            std::optional<Wall> pin;
            std::vector<step::Prism> barrel;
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
                Wall standing;
                standing.closed = true;
                standing.bottom = 0.0;
                standing.top = pin.top;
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
                    standing.radius = radius;
                    standing.centre = pin.centre;
                    pinPerimeter = 2.0 * std::numbers::pi * radius;
                    section = geo::Circle2d{upright.out(pin.centre), radius}.brep();
                } else {
                    foot = pin.hull;
                    standing.profile = pin.hull;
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
                wall = standing;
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

        Plan planOf(const Deposit& deposit, const std::vector<Facet>& facets, const Physics& physics) {
            if (deposit.hole) {
                return throughHoleOf(deposit, facets, physics);
            }
            Plan plan;
            plan.volume = deposit.volume;
            if (!(deposit.volume > 0.0)) {
                plan.problem = "it holds no solder";
                return plan;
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
                std::vector<Facet> moved;
                moved.reserve(facets.size());
                for (const Facet& f : facets) {
                    // In from the model's frame: the back's half turn about x
                    // keeps triangles turning the same way.
                    moved.push_back({c.frame.in(f[0]), c.frame.in(f[1]), c.frame.in(f[2])});
                }
                p.lead = leadOn(p.region, moved, deposit.volume);
                if (p.lead.problem) {
                    p.problem = p.lead.problem;
                    return p;
                }
                p.key = c.key;
                p.key.push_back(quantised(deposit.volume, volumeQuantum));
                p.key.push_back(static_cast<std::int64_t>(p.lead.hull.size()));
                if (!p.lead.hull.empty()) {
                    for (const Point2d& q : p.lead.hull) {
                        p.key.push_back(quantised(q.x(), quantum));
                        p.key.push_back(quantised(q.y(), quantum));
                    }
                    p.key.push_back(quantised(p.lead.bottom, quantum));
                    p.key.push_back(quantised(p.lead.top, quantum));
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
            /// The film beneath the termination, from the pad up to `filmTop`.
            std::optional<BRep2d> film;
            double filmTop = 0.0;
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
            if (plan.lead.hull.empty()) {
                dome(plan.region, plan.volume);
                return out;
            }
            const BRep2d pad = shapeOf(plan.region);
            const BRep2d lead = shapeOf({plan.lead.hull});
            const BRep2d under = pad.intersected(lead);
            const BRep2d bare = pad.subtracted(lead);
            const double whole = pad.signedArea();
            const double covered = under.signedArea();
            const double open = bare.signedArea();
            if (!(covered > 1e-9 * whole)) {
                dome(plan.region, plan.volume);
                return out;
            }
            const double gap = plan.lead.bottom;
            // A film beneath the termination, as thick as the gap or as the
            // solder allows.
            const auto film = [&](double thickness) {
                if (thickness > 1e-6) {
                    out.film = under;
                    out.filmTop = thickness;
                }
            };
            if (open < 0.01 * whole) {
                film(std::min(gap, plan.volume / covered));
                return out;
            }
            if (bare.components().size() != 1) {
                out.problem = "its lead divides it";
                return out;
            }
            const double rest = plan.volume - covered * gap;
            if (rest < 0.02 * plan.volume || rest / open < 0.001) {
                // Starved: all of it drawn in beneath the termination.
                film(std::min(gap, plan.volume / covered));
                return out;
            }
            film(gap);
            Wall wall;
            wall.profile = plan.lead.hull;
            wall.closed = true;
            wall.bottom = gap;
            wall.top = plan.lead.top;
            if (auto made = joint(loopsOf(bare, physics.maxError / 2.0), wall, rest, settings)) {
                out.surface = std::move(made->surface);
            } else {
                out.problem = "its solder did not settle";
                out.film.reset();
            }
            return out;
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

    std::vector<Melted> melt(const std::vector<Deposit>& deposits, const std::vector<std::vector<Facet>>& metal, const Physics& physics) {
        const std::size_t count = deposits.size();
        std::vector<Plan> plans(count);
        threadPool().forEach(count, [&](std::size_t i) { plans[i] = planOf(deposits[i], i < metal.size() ? metal[i] : std::vector<Facet>{}, physics); });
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
            if (joint.film) {
                BRep2d film = joint.film->transformed(plan.frame.outMatrix());
                if (film.signedArea() < 0.0) {
                    for (auto& loop : film.loops) {
                        loop = loop.reversed();
                    }
                }
                const double face = deposits[i].face;
                for (auto& piece : film.components()) {
                    melted.prisms.push_back(step::Prism{std::move(piece), deposits[i].front ? face : face - joint.filmTop,
                                                        deposits[i].front ? face + joint.filmTop : face});
                }
            }
            melted.prisms.insert(melted.prisms.end(), plan.barrel.begin(), plan.barrel.end());
        }
        return out;
    }

}  // namespace kicad::detail::reflow
