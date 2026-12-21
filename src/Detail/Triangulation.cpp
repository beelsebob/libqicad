/// @file
/// Triangulating polygons: see Triangulation.hpp.
#include "Detail/Triangulation.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

#include "Detail/Logger.hpp"

namespace qicad::detail {

    namespace {

        /// A corner of a loop, linked to its neighbours: the region lies on the
        /// left of the edge from each corner to its next.
        struct Corner {
            Point2d at;
            std::uint32_t index = 0;
            std::uint32_t next = 0;
            std::uint32_t previous = 0;
        };

        /// Twice the signed area of the triangle `a`, `b`, `c`: positive when
        /// it turns from the x axis toward the y axis.
        double turn(const Point2d& a, const Point2d& b, const Point2d& c) {
            return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
        }

        /// The cross product of `u` and `v`: positive when `v` turns from `u`
        /// the way the x axis turns toward the y axis.
        double cross(const Vector2d& u, const Vector2d& v) { return u.x() * v.y() - u.y() * v.x(); }

        /// Whether `a` comes after `b` going down the sweep: lower, or as high
        /// and further right (as if the plane were turned a hair clockwise, so
        /// that no two points are level).
        bool below(const Point2d& a, const Point2d& b) { return a.y() < b.y() || (a.y() == b.y() && a.x() > b.x()); }

        /// What a sweep from the top down does on meeting a corner.
        enum class Kind { Start, Split, End, Merge, Regular };

        /// The corners in the order the sweep meets them, from the top down
        /// (corners at one point together).
        std::vector<std::uint32_t> sweepOrder(const std::vector<Corner>& corners) {
            std::vector<std::uint32_t> order(corners.size());
            for (std::uint32_t c = 0; c < order.size(); ++c) {
                order[c] = c;
            }
            std::ranges::sort(order, [&](std::uint32_t a, std::uint32_t b) { return below(corners[b].at, corners[a].at); });
            return order;
        }

        /// Triangulates polygons with holes, by a sweep.
        class Triangulator {
        public:
            /// `order`: the corners in the order the sweep meets them, as sweepOrder() gives it.
            Triangulator(std::vector<Corner> corners, std::vector<std::uint32_t> order) : _corners(std::move(corners)), _order(std::move(order)) {}

            std::vector<std::array<std::uint32_t, 3>> run() {
                sweep();
                for (std::vector<std::uint32_t>& piece : pieces()) {
                    triangulate(piece);
                }
                return std::move(_triangles);
            }

        private:
            std::vector<Corner> _corners;
            std::vector<std::uint32_t> _order;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> _diagonals;
            std::vector<std::array<std::uint32_t, 3>> _triangles;

            const Point2d& at(std::uint32_t c) const { return _corners[c].at; }

            Kind kindOf(std::uint32_t c) const {
                const Corner& corner = _corners[c];
                const bool previousBelow = below(at(corner.previous), corner.at);
                const bool nextBelow = below(at(corner.next), corner.at);
                const bool convex = turn(at(corner.previous), corner.at, at(corner.next)) >= 0.0;
                if (previousBelow && nextBelow) {
                    return convex ? Kind::Start : Kind::Split;
                }
                if (!previousBelow && !nextBelow) {
                    return convex ? Kind::End : Kind::Merge;
                }
                return Kind::Regular;
            }

            /// Where the edge from corner `e` to its next crosses the level of `p`.
            double xAt(std::uint32_t e, const Point2d& p) const {
                const Point2d& a = at(e);
                const Point2d& b = at(_corners[e].next);
                if (a.y() == b.y()) {
                    return std::max(a.x(), b.x());
                }
                const double t = (p.y() - a.y()) / (b.y() - a.y());
                return a.x() + (b.x() - a.x()) * std::clamp(t, 0.0, 1.0);
            }

            /// Cuts the region into pieces monotone in y, recording the diagonals
            /// that do (a sweep from the top down, keeping the edges it crosses
            /// that have the region on their right, each with its helper: the
            /// lowest corner above the sweep it can see across to its right).
            void sweep() {
                const std::vector<std::uint32_t>& order = _order;
                std::vector<std::uint32_t> kinds(_corners.size());
                for (std::uint32_t c = 0; c < _corners.size(); ++c) {
                    kinds[c] = static_cast<std::uint32_t>(kindOf(c));
                }
                const auto isMerge = [&](std::uint32_t c) { return static_cast<Kind>(kinds[c]) == Kind::Merge; };
                std::vector<std::uint32_t> helper(_corners.size(), 0);
                std::vector<std::uint32_t> crossed;
                const auto remove = [&](std::uint32_t e) {
                    if (const auto found = std::ranges::find(crossed, e); found != crossed.end()) {
                        *found = crossed.back();
                        crossed.pop_back();
                    }
                };
                // The crossed edge nearest the left of corner `c`, if any.  Not
                // one from or to `c`'s point: other corners there (where loops
                // touch) each turn round a piece of the region of their own,
                // apart from `c`'s, and the way left from inside `c`'s piece
                // (which holds the way left when this is asked) passes none of
                // their sides.
                const auto leftOf = [&](std::uint32_t c) -> std::optional<std::uint32_t> {
                    std::optional<std::uint32_t> best;
                    double bestX = 0.0;
                    const Point2d& p = at(c);
                    for (const std::uint32_t e : crossed) {
                        if (at(e) == p || at(_corners[e].next) == p) {
                            continue;
                        }
                        const double x = xAt(e, p);
                        if (x > p.x()) {
                            continue;
                        }
                        // Two from one point at the sweep's level (corners there,
                        // where loops touch, now behind it): the nearer below it
                        // is the one turned further from the x axis toward the y
                        // axis, going down.
                        const bool nearer = !best || x > bestX ||
                                            (x == bestX && at(e) == at(*best) && cross(at(_corners[*best].next) - at(*best), at(_corners[e].next) - at(e)) > 0.0);
                        if (nearer) {
                            best = e;
                            bestX = x;
                        }
                    }
                    return best;
                };
                for (const std::uint32_t c : order) {
                    const std::uint32_t previous = _corners[c].previous;
                    switch (static_cast<Kind>(kinds[c])) {
                    case Kind::Start:
                        crossed.push_back(c);
                        helper[c] = c;
                        break;
                    case Kind::End:
                        if (isMerge(helper[previous])) {
                            _diagonals.emplace_back(c, helper[previous]);
                        }
                        remove(previous);
                        break;
                    case Kind::Split:
                        if (const auto left = leftOf(c)) {
                            _diagonals.emplace_back(c, helper[*left]);
                            helper[*left] = c;
                        }
                        crossed.push_back(c);
                        helper[c] = c;
                        break;
                    case Kind::Merge:
                        if (isMerge(helper[previous])) {
                            _diagonals.emplace_back(c, helper[previous]);
                        }
                        remove(previous);
                        if (const auto left = leftOf(c)) {
                            if (isMerge(helper[*left])) {
                                _diagonals.emplace_back(c, helper[*left]);
                            }
                            helper[*left] = c;
                        }
                        break;
                    case Kind::Regular:
                        // Going down the boundary here, the region lies to the right.
                        if (below(at(_corners[c].next), at(c))) {
                            if (isMerge(helper[previous])) {
                                _diagonals.emplace_back(c, helper[previous]);
                            }
                            remove(previous);
                            crossed.push_back(c);
                            helper[c] = c;
                        } else if (const auto left = leftOf(c)) {
                            if (isMerge(helper[*left])) {
                                _diagonals.emplace_back(c, helper[*left]);
                            }
                            helper[*left] = c;
                        }
                        break;
                    }
                }
            }

            /// The pieces the diagonals cut the region into, each a loop of corners
            /// turning from the x axis toward the y axis: from each edge, the next
            /// is the first clockwise from the way back, round the corner it ends at.
            std::vector<std::vector<std::uint32_t>> pieces() const {
                const std::size_t n = _corners.size();
                std::vector<std::vector<std::uint32_t>> out(n);
                for (std::uint32_t c = 0; c < n; ++c) {
                    out[c].push_back(_corners[c].next);
                }
                for (const auto& [a, b] : _diagonals) {
                    if (a != b) {
                        out[a].push_back(b);
                        out[b].push_back(a);
                    }
                }
                std::vector<std::vector<bool>> used(n);
                for (std::size_t c = 0; c < n; ++c) {
                    used[c].assign(out[c].size(), false);
                }
                // Whether, going clockwise round a corner from the way `back`,
                // the way `a` comes before the way `b`: by the signs of cross
                // products, not by angles, which lose ways a few rounding errors
                // apart (as a diagonal beside a level edge may be).
                // 0: clockwise of `back` by less than a half turn (or by a
                // half turn); 1: by more; 2: `back` itself, last.
                const auto half = [&](const Vector2d& back, const Vector2d& way) {
                    const double side = cross(back, way);
                    if (side < 0.0) {
                        return 0;
                    }
                    if (side > 0.0) {
                        return 1;
                    }
                    return back.dot(way) < 0.0 ? 0 : 2;
                };
                const auto before = [&](const Vector2d& back, const Vector2d& a, const Vector2d& b) {
                    const int ha = half(back, a);
                    const int hb = half(back, b);
                    if (ha != hb) {
                        return ha < hb;
                    }
                    return ha != 2 && cross(a, b) < 0.0;
                };
                std::vector<std::vector<std::uint32_t>> result;
                for (std::uint32_t start = 0; start < n; ++start) {
                    for (std::size_t s = 0; s < out[start].size(); ++s) {
                        if (used[start][s]) {
                            continue;
                        }
                        std::vector<std::uint32_t> piece;
                        std::uint32_t from = start;
                        std::size_t slot = s;
                        while (!used[from][slot] && piece.size() <= n) {
                            used[from][slot] = true;
                            piece.push_back(from);
                            const std::uint32_t to = out[from][slot];
                            const Vector2d back = at(from) - at(to);
                            std::optional<std::size_t> best;
                            for (std::size_t k = 0; k < out[to].size(); ++k) {
                                if (out[to][k] == from && out[to].size() > 1) {
                                    continue;
                                }
                                if (!best || before(back, at(out[to][k]) - at(to), at(out[to][*best]) - at(to))) {
                                    best = k;
                                }
                            }
                            from = to;
                            slot = best.value_or(0);
                        }
                        if (piece.size() >= 3) {
                            result.push_back(std::move(piece));
                        }
                    }
                }
                return result;
            }

            /// A piece monotone in y triangulated along its two chains, or cut
            /// into ears if it does not come out as a monotone piece should.
            /// Each triangle's corners go round as the piece does, told by the
            /// chain they are on and not by its area: where corners lie in a
            /// line, as along a side in parts, the area's sign is a rounding
            /// error's, and a triangle turned over by it would not join those
            /// beside it.
            void triangulate(const std::vector<std::uint32_t>& piece) {
                const std::size_t m = piece.size();
                if (m == 3) {
                    _triangles.push_back({piece[0], piece[1], piece[2]});
                    return;
                }
                std::size_t top = 0;
                std::size_t bottom = 0;
                for (std::size_t i = 1; i < m; ++i) {
                    if (below(at(piece[top]), at(piece[i]))) {
                        top = i;
                    }
                    if (below(at(piece[i]), at(piece[bottom]))) {
                        bottom = i;
                    }
                }
                // Forward from the top runs down the left chain to the bottom.
                std::vector<bool> left(m, false);
                for (std::size_t i = (top + 1) % m; i != bottom; i = (i + 1) % m) {
                    left[i] = true;
                }
                std::vector<std::size_t> order(m);
                for (std::size_t i = 0; i < m; ++i) {
                    order[i] = i;
                }
                std::ranges::sort(order, [&](std::size_t a, std::size_t b) { return below(at(piece[b]), at(piece[a])); });
                // Monotone: each chain runs down in order.
                for (std::size_t i = 0; i < m; ++i) {
                    if (i == top || i == bottom) {
                        continue;
                    }
                    const std::size_t up = left[i] ? (i + m - 1) % m : (i + 1) % m;
                    if (below(at(piece[up]), at(piece[i]))) {
                        earCut(piece);
                        return;
                    }
                }
                std::vector<std::array<std::uint32_t, 3>> made;
                // The triangle of `upper` then `lower` down one chain (the left
                // one if `onLeft`), and `other` across from or below them.
                const auto emit = [&](std::size_t other, std::size_t upper, std::size_t lower, bool onLeft) {
                    if (onLeft) {
                        made.push_back({piece[other], piece[upper], piece[lower]});
                    } else {
                        made.push_back({piece[other], piece[lower], piece[upper]});
                    }
                };
                std::vector<std::size_t> stack{order[0], order[1]};
                for (std::size_t k = 2; k + 1 < m; ++k) {
                    const std::size_t u = order[k];
                    if (left[u] != left[stack.back()]) {
                        for (std::size_t s = 0; s + 1 < stack.size(); ++s) {
                            emit(u, stack[s], stack[s + 1], left[stack.back()]);
                        }
                        stack = {order[k - 1], u};
                        continue;
                    }
                    std::size_t last = stack.back();
                    stack.pop_back();
                    while (!stack.empty()) {
                        const Point2d& p = at(piece[u]);
                        const Point2d& q = at(piece[last]);
                        const Point2d& r = at(piece[stack.back()]);
                        const bool inside = left[u] ? turn(p, r, q) > 0.0 : turn(p, q, r) > 0.0;
                        if (!inside) {
                            break;
                        }
                        emit(u, stack.back(), last, left[u]);
                        last = stack.back();
                        stack.pop_back();
                    }
                    stack.push_back(last);
                    stack.push_back(u);
                }
                const std::size_t u = order[m - 1];
                for (std::size_t s = 0; s + 1 < stack.size(); ++s) {
                    emit(u, stack[s], stack[s + 1], left[stack.back()]);
                }
                if (made.size() != m - 2) {
                    earCut(piece);
                    return;
                }
                std::ranges::move(made, std::back_inserter(_triangles));
            }

            /// A simple polygon turning from the x axis toward the y axis cut
            /// into ears, one at a time: the slow way, for what the sweep leaves
            /// that is not monotone.
            void earCut(std::vector<std::uint32_t> polygon) {
                std::size_t guard = 0;
                while (polygon.size() > 3 && guard < polygon.size() * polygon.size() + 8) {
                    ++guard;
                    bool cut = false;
                    const std::size_t m = polygon.size();
                    for (std::size_t i = 0; i < m; ++i) {
                        const std::uint32_t a = polygon[(i + m - 1) % m];
                        const std::uint32_t b = polygon[i];
                        const std::uint32_t c = polygon[(i + 1) % m];
                        if (turn(at(a), at(b), at(c)) <= 0.0) {
                            continue;
                        }
                        bool empty = true;
                        for (const std::uint32_t d : polygon) {
                            if (d == a || d == b || d == c || at(d) == at(a) || at(d) == at(b) || at(d) == at(c)) {
                                continue;
                            }
                            if (turn(at(a), at(b), at(d)) >= 0.0 && turn(at(b), at(c), at(d)) >= 0.0 && turn(at(c), at(a), at(d)) >= 0.0) {
                                empty = false;
                                break;
                            }
                        }
                        if (empty) {
                            _triangles.push_back({a, b, c});
                            polygon.erase(polygon.begin() + static_cast<std::ptrdiff_t>(i));
                            cut = true;
                            break;
                        }
                    }
                    if (!cut) {
                        // Nothing convex and clear: take the flattest corner anyway.
                        _triangles.push_back({polygon[polygon.size() - 1], polygon[0], polygon[1]});
                        polygon.erase(polygon.begin());
                    }
                }
                if (polygon.size() == 3) {
                    _triangles.push_back({polygon[0], polygon[1], polygon[2]});
                }
            }
        };

        /// Whether the way `a` out of a point comes before the way `b`, turning
        /// from the x axis toward the y axis.
        bool turnsBefore(const Vector2d& a, const Vector2d& b) {
            const bool aFirstHalf = a.y() > 0.0 || (a.y() == 0.0 && a.x() > 0.0);
            const bool bFirstHalf = b.y() > 0.0 || (b.y() == 0.0 && b.x() > 0.0);
            if (aFirstHalf != bFirstHalf) {
                return aFirstHalf;
            }
            return cross(a, b) > 0.0;
        }

        /// Each side split at the corners lying on it between its ends (where
        /// a loop's corner touches another loop's side, or sides overlap): a
        /// corner put in there at that corner's point.  The corners are found
        /// through a grid of about as many cells as corners.
        void splitSides(std::vector<Corner>& corners) {
            const std::size_t count = corners.size();
            if (count < 3) {
                return;
            }
            double xLow = std::numeric_limits<double>::infinity();
            double yLow = xLow;
            double xHigh = -xLow;
            double yHigh = -xLow;
            for (const Corner& corner : corners) {
                xLow = std::min(xLow, corner.at.x());
                xHigh = std::max(xHigh, corner.at.x());
                yLow = std::min(yLow, corner.at.y());
                yHigh = std::max(yHigh, corner.at.y());
            }
            const double size = std::max(xHigh - xLow, yHigh - yLow);
            if (!(size > 0.0) || !std::isfinite(size)) {
                return;
            }
            const auto cells = static_cast<std::int64_t>(std::ceil(std::sqrt(static_cast<double>(count))));
            const double cell = size / static_cast<double>(cells);
            const auto column = [&](double v, double low) { return std::clamp(static_cast<std::int64_t>(std::floor((v - low) / cell)), std::int64_t{0}, cells); };
            const auto key = [&](std::int64_t i, std::int64_t j) { return static_cast<std::uint64_t>(i * (cells + 1) + j); };
            std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid;
            for (std::uint32_t c = 0; c < count; ++c) {
                grid[key(column(corners[c].at.x(), xLow), column(corners[c].at.y(), yLow))].push_back(c);
            }
            struct Cut {
                std::uint32_t side = 0;
                double along = 0.0;
                std::uint32_t corner = 0;
            };
            std::vector<Cut> cuts;
            for (std::uint32_t c = 0; c < count; ++c) {
                const Point2d& a = corners[c].at;
                const Point2d& b = corners[corners[c].next].at;
                const Vector2d way = b - a;
                const double length = way.dot(way);
                // The cells the side passes through, column by column, and
                // those either side of them.
                const std::int64_t first = column(std::min(a.x(), b.x()), xLow);
                const std::int64_t last = column(std::max(a.x(), b.x()), xLow);
                for (std::int64_t i = first; i <= last; ++i) {
                    double yFrom = std::min(a.y(), b.y());
                    double yTo = std::max(a.y(), b.y());
                    if (a.x() != b.x()) {
                        const double x0 = std::clamp(xLow + static_cast<double>(i) * cell, std::min(a.x(), b.x()), std::max(a.x(), b.x()));
                        const double x1 = std::clamp(xLow + static_cast<double>(i + 1) * cell, std::min(a.x(), b.x()), std::max(a.x(), b.x()));
                        const double y0 = a.y() + way.y() * (x0 - a.x()) / way.x();
                        const double y1 = a.y() + way.y() * (x1 - a.x()) / way.x();
                        yFrom = std::min(y0, y1);
                        yTo = std::max(y0, y1);
                    }
                    const std::int64_t jFirst = std::max(column(yFrom, yLow) - 1, std::int64_t{0});
                    const std::int64_t jLast = std::min(column(yTo, yLow) + 1, cells);
                    for (std::int64_t ii = std::max(i - 1, std::int64_t{0}); ii <= std::min(i + 1, cells); ++ii) {
                        if (ii != i && ii >= first && ii <= last) {
                            continue;  // a column of the side's own, looked at in its turn
                        }
                        for (std::int64_t j = jFirst; j <= jLast; ++j) {
                            const auto found = grid.find(key(ii, j));
                            if (found == grid.end()) {
                                continue;
                            }
                            for (const std::uint32_t d : found->second) {
                                const Point2d& p = corners[d].at;
                                if (p == a || p == b || turn(a, b, p) != 0.0) {
                                    continue;
                                }
                                const double along = (p - a).dot(way);
                                if (along > 0.0 && along < length) {
                                    cuts.push_back({c, along, d});
                                }
                            }
                        }
                    }
                }
            }
            std::ranges::sort(cuts, [](const Cut& u, const Cut& v) { return u.side != v.side ? u.side < v.side : u.along < v.along; });
            // Each side's cuts in turn from its start, once at each point, each
            // after the last put in.
            std::uint32_t after = 0;
            for (std::size_t k = 0; k < cuts.size(); ++k) {
                const Cut& cut = cuts[k];
                if (k == 0 || cuts[k - 1].side != cut.side) {
                    after = cut.side;
                } else if (corners[cuts[k - 1].corner].at == corners[cut.corner].at) {
                    continue;
                }
                const auto added = static_cast<std::uint32_t>(corners.size());
                const std::uint32_t before = corners[after].next;
                corners.push_back(Corner{corners[cut.corner].at, corners[cut.corner].index, before, after});
                corners[after].next = added;
                corners[before].previous = added;
                after = added;
            }
        }

        /// Corners at one point (where loops touch, or one passes through a
        /// point twice) relinked so that each turns round one piece of the
        /// region there: from a side out of the point to the next side into
        /// it, turning from the x axis toward the y axis.  Sides running both
        /// ways between two points (where loops share a side) go, as the
        /// region is on both sides of such a pair or on neither.  False, with
        /// `corners` left as they were, where the sides at a point do not take
        /// turns out and in (overlapping, or crossing).
        bool joinAtSharedPoints(std::vector<Corner>& corners, const std::vector<std::uint32_t>& order) {
            const auto count = static_cast<std::uint32_t>(corners.size());
            // Each corner's point, numbered, and how many corners are there.
            std::vector<std::uint32_t> point(count);
            std::vector<std::uint32_t> sharing;
            for (std::uint32_t k = 0; k < count; ++k) {
                if (k == 0 || corners[order[k]].at != corners[order[k - 1]].at) {
                    sharing.push_back(0);
                }
                point[order[k]] = static_cast<std::uint32_t>(sharing.size() - 1);
                ++sharing.back();
            }
            if (sharing.size() == count) {
                return true;
            }
            const auto shared = [&](std::uint32_t c) { return sharing[point[c]] > 1; };
            // Sides both ways between two points, each from a corner to its next.
            std::vector<bool> gone(count, false);
            std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>> unpaired;
            for (std::uint32_t c = 0; c < count; ++c) {
                const std::uint32_t next = corners[c].next;
                if (!shared(c) || !shared(next)) {
                    continue;
                }
                auto& back = unpaired[{point[next], point[c]}];
                if (!back.empty()) {
                    gone[c] = true;
                    gone[back.back()] = true;
                    back.pop_back();
                } else {
                    unpaired[{point[c], point[next]}].push_back(c);
                }
            }
            // At each shared point, its sides in turn round it, each out paired
            // with the in after it: as (in, out), each side by the corner it
            // starts from.
            struct Way {
                Vector2d direction;
                std::uint32_t side = 0;
                bool out = false;
            };
            std::vector<std::pair<std::uint32_t, std::uint32_t>> turns;
            std::vector<Way> ways;
            for (std::uint32_t k = 0; k < count;) {
                std::uint32_t end = k + 1;
                while (end < count && point[order[end]] == point[order[k]]) {
                    ++end;
                }
                if (end - k == 1) {
                    const std::uint32_t c = order[k];
                    turns.emplace_back(corners[c].previous, c);
                    k = end;
                    continue;
                }
                const Point2d& at = corners[order[k]].at;
                ways.clear();
                for (std::uint32_t m = k; m < end; ++m) {
                    const std::uint32_t c = order[m];
                    if (!gone[c]) {
                        ways.push_back({corners[corners[c].next].at - at, c, true});
                    }
                    const std::uint32_t in = corners[c].previous;
                    if (!gone[in]) {
                        ways.push_back({corners[in].at - at, in, false});
                    }
                }
                std::ranges::sort(ways, [](const Way& u, const Way& v) { return turnsBefore(u.direction, v.direction); });
                for (std::size_t w = 0; w < ways.size(); ++w) {
                    const Way& way = ways[w];
                    const Way& after = ways[(w + 1) % ways.size()];
                    if (way.out == after.out || !(turnsBefore(way.direction, after.direction) || turnsBefore(after.direction, way.direction))) {
                        return false;  // two outs or ins in a row, or two sides the same way
                    }
                    if (way.out) {
                        turns.emplace_back(after.side, way.side);
                    }
                }
                k = end;
            }
            // The corners anew, one for each turn, linked by the sides between.
            std::vector<std::uint32_t> byIn(count, count);
            for (std::uint32_t t = 0; t < turns.size(); ++t) {
                byIn[turns[t].first] = t;
            }
            std::vector<Corner> joined;
            joined.reserve(turns.size());
            for (const auto& [in, out] : turns) {
                const Corner& end = corners[corners[in].next];
                joined.push_back(Corner{end.at, end.index, byIn[out], 0});
            }
            for (std::uint32_t t = 0; t < joined.size(); ++t) {
                if (joined[t].next >= joined.size()) {
                    return false;
                }
                joined[joined[t].next].previous = t;
            }
            // Without loops of fewer than three corners, which have no area.
            std::vector<bool> kept(joined.size(), true);
            std::vector<bool> seen(joined.size(), false);
            for (std::uint32_t t = 0; t < joined.size(); ++t) {
                if (seen[t]) {
                    continue;
                }
                std::vector<std::uint32_t> loop;
                for (std::uint32_t u = t; !seen[u]; u = joined[u].next) {
                    seen[u] = true;
                    loop.push_back(u);
                }
                if (loop.size() < 3) {
                    for (const std::uint32_t u : loop) {
                        kept[u] = false;
                    }
                }
            }
            std::vector<std::uint32_t> renumbered(joined.size(), 0);
            corners.clear();
            for (std::uint32_t t = 0; t < joined.size(); ++t) {
                if (kept[t]) {
                    renumbered[t] = static_cast<std::uint32_t>(corners.size());
                    corners.push_back(joined[t]);
                }
            }
            for (Corner& corner : corners) {
                corner.next = renumbered[corner.next];
                corner.previous = renumbered[corner.previous];
            }
            return true;
        }

        /// The loops' points, numbered one loop after another, each moved onto
        /// the first of those a rounding error from it (as where a loop runs
        /// out along a line and back, ending a unit in the last place from
        /// where it turned), so that the sweep takes them for one point.
        std::vector<Point2d> snapped(const std::vector<std::vector<Point2d>>& loops) {
            std::vector<Point2d> points;
            double scale = 0.0;
            for (const auto& loop : loops) {
                for (const Point2d& point : loop) {
                    points.push_back(point);
                    scale = std::max({scale, std::abs(point.x()), std::abs(point.y())});
                }
            }
            // Some thousand units in the last place of the largest coordinate.
            const double near = scale * 0x1p-42;
            if (!(near > 0.0) || !std::isfinite(near)) {
                return points;
            }
            const auto count = static_cast<std::uint32_t>(points.size());
            // Each point's representative: the least numbered it is near,
            // through a chain of points each near the next.
            std::vector<std::uint32_t> root(count);
            for (std::uint32_t k = 0; k < count; ++k) {
                root[k] = k;
            }
            const auto find = [&](std::uint32_t k) {
                while (root[k] != k) {
                    root[k] = root[root[k]];
                    k = root[k];
                }
                return k;
            };
            // The points by the square `near` across each lies in, so that
            // those near one are found in the nine squares round it.
            const auto cell = [&](double v) { return static_cast<std::int64_t>(std::floor(v / near)); };
            const auto key = [](std::int64_t i, std::int64_t j) { return std::pair{i, j}; };
            std::map<std::pair<std::int64_t, std::int64_t>, std::vector<std::uint32_t>> cells;
            bool any = false;
            for (std::uint32_t k = 0; k < count; ++k) {
                const Point2d& p = points[k];
                const std::int64_t i = cell(p.x());
                const std::int64_t j = cell(p.y());
                for (std::int64_t di = -1; di <= 1; ++di) {
                    for (std::int64_t dj = -1; dj <= 1; ++dj) {
                        const auto found = cells.find(key(i + di, j + dj));
                        if (found == cells.end()) {
                            continue;
                        }
                        for (const std::uint32_t other : found->second) {
                            const Point2d& q = points[other];
                            if (std::abs(q.x() - p.x()) <= near && std::abs(q.y() - p.y()) <= near) {
                                const std::uint32_t a = find(k);
                                const std::uint32_t b = find(other);
                                root[std::max(a, b)] = std::min(a, b);
                                any = any || q != p;
                            }
                        }
                    }
                }
                cells[key(i, j)].push_back(k);
            }
            if (any) {
                std::vector<Point2d> moved(points);
                for (std::uint32_t k = 0; k < count; ++k) {
                    moved[k] = points[find(k)];
                }
                return moved;
            }
            return points;
        }

        /// Whether a loop running from `a` to `b` to `c` turns straight back
        /// at `b` (but for rounding), out along a line and back over no area.
        bool turnsBack(const Point2d& a, const Point2d& b, const Point2d& c) {
            const Vector2d out = b - a;
            const Vector2d back = c - b;
            return out.dot(back) < 0.0 && std::abs(cross(out, back)) <= 0x1p-40 * out.magnitude() * back.magnitude();
        }

        /// `loop`'s corners without those where it turns straight back (taken
        /// away until none is left, so that a spike out along a line and back
        /// goes whole) or repeats the corner before: a loop of no area comes
        /// out with fewer than three corners.
        void withoutSpikes(std::vector<Corner>& loop) {
            std::vector<Corner> kept;
            kept.reserve(loop.size());
            for (const Corner& corner : loop) {
                while (kept.size() >= 2 && turnsBack(kept[kept.size() - 2].at, kept.back().at, corner.at)) {
                    kept.pop_back();
                }
                if (kept.empty() || kept.back().at != corner.at) {
                    kept.push_back(corner);
                }
            }
            // Round the join between the last corner and the first.
            for (bool changed = true; changed && kept.size() >= 3;) {
                const std::size_t n = kept.size();
                changed = true;
                if (kept.back().at == kept.front().at || turnsBack(kept[n - 2].at, kept[n - 1].at, kept[0].at)) {
                    kept.pop_back();
                } else if (turnsBack(kept[n - 1].at, kept[0].at, kept[1].at)) {
                    kept.erase(kept.begin());
                } else {
                    changed = false;
                }
            }
            loop = std::move(kept);
        }

        /// The region `loops` bound, as triangulated() takes them, cut by the
        /// sweep into pieces monotone in y and each piece into triangles; with
        /// `split`, each side first split at the corners lying on it.  With
        /// `tidy`, corners a rounding error apart are first taken for one (as
        /// snapped() moves them), and spikes out along a line and back cut
        /// off (as withoutSpikes() does), so that loops of no area go: the
        /// triangles then cover the region, but not those spikes' sides.
        std::vector<std::array<std::uint32_t, 3>> swept(const std::vector<std::vector<Point2d>>& loops, bool split = false, bool tidy = false) {
            std::vector<Point2d> points;
            if (tidy) {
                points = snapped(loops);
            } else {
                for (const auto& loop : loops) {
                    points.insert(points.end(), loop.begin(), loop.end());
                }
            }
            std::vector<Corner> corners;
            std::vector<Corner> loopCorners;
            std::uint32_t index = 0;
            for (const auto& loop : loops) {
                // Without corners repeated one after another, which have no way round.
                loopCorners.clear();
                for (std::size_t i = 0; i < loop.size(); ++i, ++index) {
                    if (!loopCorners.empty() && loopCorners.back().at == points[index]) {
                        continue;
                    }
                    loopCorners.push_back(Corner{points[index], index, 0, 0});
                }
                while (loopCorners.size() > 1 && loopCorners.back().at == loopCorners.front().at) {
                    loopCorners.pop_back();
                }
                if (tidy) {
                    withoutSpikes(loopCorners);
                }
                const auto count = static_cast<std::uint32_t>(loopCorners.size());
                if (count < 3) {
                    continue;
                }
                const auto first = static_cast<std::uint32_t>(corners.size());
                for (std::uint32_t k = 0; k < count; ++k) {
                    Corner& corner = corners.emplace_back(loopCorners[k]);
                    corner.next = first + (k + 1) % count;
                    corner.previous = first + (k + count - 1) % count;
                }
            }
            if (split) {
                splitSides(corners);
            }
            std::vector<std::uint32_t> order = sweepOrder(corners);
            for (std::size_t k = 1; k < order.size(); ++k) {
                if (corners[order[k]].at == corners[order[k - 1]].at) {
                    // Corners at one point: relinked, and the order anew.
                    std::vector<Corner> joined = corners;
                    if (joinAtSharedPoints(joined, order)) {
                        corners = std::move(joined);
                        order = sweepOrder(corners);
                    }
                    break;
                }
            }
            std::vector<std::uint32_t> indices;
            indices.reserve(corners.size());
            for (const Corner& corner : corners) {
                indices.push_back(corner.index);
            }
            auto triangles = Triangulator(std::move(corners), std::move(order)).run();
            for (auto& triangle : triangles) {
                for (std::uint32_t& corner : triangle) {
                    corner = indices[corner];
                }
            }
            return triangles;
        }

        /// How well triangles cover a region.
        struct Fit {
            /// How far their areas add up to other than the region's, or their
            /// areas' sizes do (as where triangles overlap, or one turns
            /// over), against the size of the loops' areas.
            double miss = 0.0;
            /// How many have no area at all (corners in a line, as where
            /// sides overlap and the sweep has made a piece between them).
            std::size_t flat = 0;
        };

        /// How well `triangles` (numbered as triangulated() numbers them)
        /// cover the region `loops` bound.
        Fit fitOf(const std::vector<std::vector<Point2d>>& loops, const std::vector<std::array<std::uint32_t, 3>>& triangles) {
            std::vector<Point2d> points;
            double region = 0.0;
            double size = 0.0;
            for (const auto& loop : loops) {
                points.insert(points.end(), loop.begin(), loop.end());
                double twice = 0.0;
                for (std::size_t i = 1; i + 1 < loop.size(); ++i) {
                    twice += turn(loop[0], loop[i], loop[i + 1]);
                }
                region += twice / 2.0;
                size += std::abs(twice) / 2.0;
            }
            Fit fit;
            double covered = 0.0;
            double sizes = 0.0;
            for (const auto& [a, b, c] : triangles) {
                const double twice = turn(points[a], points[b], points[c]);
                covered += twice / 2.0;
                sizes += std::abs(twice) / 2.0;
                fit.flat += twice == 0.0 ? 1 : 0;
            }
            const double off = std::max(std::abs(covered - region), std::abs(sizes - region));
            fit.miss = size > 0.0 ? off / size : off;
            return fit;
        }

    }  // namespace

    namespace {

        std::atomic<std::size_t> fallbacks{0};

        const Logger triangulationLogger("triangulation");

    }  // namespace

    std::size_t triangulationFallbacks() noexcept { return fallbacks.load(std::memory_order_relaxed); }

    bool keepsSides(const std::vector<std::pair<std::uint32_t, std::uint32_t>>& sides, const std::vector<std::array<std::uint32_t, 3>>& triangles) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> kept;
        kept.reserve(triangles.size() * 3);
        for (const auto& corners : triangles) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t i = corners[k];
                const std::uint32_t j = corners[(k + 1) % 3];
                const std::pair side{std::min(i, j), std::max(i, j)};
                if (std::ranges::binary_search(sides, side)) {
                    kept.push_back(side);
                }
            }
        }
        std::ranges::sort(kept);
        return kept == sides;
    }

    std::vector<std::array<std::uint32_t, 3>> triangulated(const std::vector<std::vector<Point2d>>& loops) {
        // As near exact as rounding lets the areas add up.
        constexpr double exact = 1e-9;
        auto triangles = swept(loops);
        Fit fit = fitOf(loops, triangles);
        if (fit.miss <= exact && fit.flat == 0) {
            return triangles;
        }
        // Again with each side split at the corners lying on it (where a
        // loop's corner touches another's side, or sides overlap), which takes
        // a search the sweep need not make otherwise.
        auto splitTriangles = swept(loops, true);
        const Fit splitFit = fitOf(loops, splitTriangles);
        if (splitFit.miss <= exact && (splitFit.flat == 0 || fit.miss > exact)) {
            return splitTriangles;
        }
        if (fit.miss <= exact) {
            return triangles;  // flat triangles splitting could not part (as a spike out and back)
        }
        if (splitFit.miss < fit.miss) {
            triangles = std::move(splitTriangles);
            fit = splitFit;
        }
        // Again with corners a rounding error apart taken for one, and spikes
        // out along a line and back (as where a loop of no area runs out from
        // another's corner, its far corners a unit in the last place apart)
        // cut off: the triangles no longer keep those spikes' sides, but
        // cover the region.
        for (const bool split : {false, true}) {
            auto tidyTriangles = swept(loops, split, true);
            const Fit tidyFit = fitOf(loops, tidyTriangles);
            if (tidyFit.miss <= exact) {
                return tidyTriangles;
            }
            if (tidyFit.miss < fit.miss) {
                triangles = std::move(tidyTriangles);
                fit = tidyFit;
            }
        }
        // Rounding defeated the sweep (or the loops cross): the triangulation
        // that merges corners a rounding error apart, if it does better.
        fallbacks.fetch_add(1, std::memory_order_relaxed);
        std::size_t corners = 0;
        for (const auto& loop : loops) {
            corners += loop.size();
        }
        triangulationLogger.debug("{} loops of {} corners: the sweep's triangles miss the region by {:g} of its size; triangulating it as a constrained Delaunay triangulation instead",
                                  loops.size(), corners, fit.miss);
        ConstrainedTriangulation constrained(loops);
        std::vector<std::array<std::uint32_t, 3>> delaunay;
        delaunay.reserve(constrained.triangles().size());
        for (const ConstrainedTriangulation::Triangle& triangle : constrained.triangles()) {
            delaunay.push_back(triangle.corners);
        }
        if (fitOf(loops, delaunay).miss < fit.miss) {
            return delaunay;
        }
        return triangles;
    }

    namespace {

        /// Twice the signed area of `a`, `b`, `c`, positive turning from x toward y.
        double orient(const Point2d& a, const Point2d& b, const Point2d& c) {
            return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
        }

        /// Positive when `d` lies inside the circle through `a`, `b`, `c` (which
        /// turn from x toward y) by more than rounding could make it.
        bool insideCircle(const Point2d& a, const Point2d& b, const Point2d& c, const Point2d& d) {
            const double ax = a.x() - d.x();
            const double ay = a.y() - d.y();
            const double bx = b.x() - d.x();
            const double by = b.y() - d.y();
            const double cx = c.x() - d.x();
            const double cy = c.y() - d.y();
            const double la = ax * ax + ay * ay;
            const double lb = bx * bx + by * by;
            const double lc = cx * cx + cy * cy;
            const double det = ax * (by * lc - lb * cy) - ay * (bx * lc - lb * cx) + la * (bx * cy - by * cx);
            const double scale = la + lb + lc;
            return det > 1e-12 * scale * scale;
        }

        /// Whether triangle (a, b, c) turns the wrong way or has (next to) no
        /// area: a sliver along a straight line.  On a curved surface such a
        /// sliver is a triangle in space all the same, so it is flipped away
        /// rather than dropped.
        bool degenerate(const Point2d& a, const Point2d& b, const Point2d& c, double tolerance = 1e-10) {
            const double longest = std::max({(b - a).dot(b - a), (c - b).dot(c - b), (a - c).dot(a - c)});
            return !(orient(a, b, c) > tolerance * longest);
        }

        /// How far `p` lies to the left of the line from `a` through `b`.
        double leftOf(const Point2d& a, const Point2d& b, const Point2d& p) {
            const double length = (b - a).magnitude();
            return length > 0.0 ? orient(a, b, p) / length : 0.0;
        }

    }  // namespace

    ConstrainedTriangulation::ConstrainedTriangulation(const std::vector<std::vector<Point2d>>& loops) {
        for (const auto& loop : loops) {
            _points.insert(_points.end(), loop.begin(), loop.end());
        }
        const std::size_t count = _points.size();
        if (!build(loops)) {
            // Rounding defeated the flips: the sweep's triangles instead.
            _points.resize(count);
            _triangles.clear();
            _around.clear();
            fromSweep(loops);
        }
        _last = 0;
    }

    ConstrainedTriangulation::ConstrainedTriangulation(const std::vector<std::vector<Point2d>>& loops, Winding) {
        for (const auto& loop : loops) {
            _points.insert(_points.end(), loop.begin(), loop.end());
        }
        const std::size_t count = _points.size();
        if (!buildWinding(loops)) {
            _points.resize(count);
            _triangles.clear();
            _windings.clear();
            _around.clear();
        }
        _along.reset();
        _last = 0;
    }

    void ConstrainedTriangulation::touch(std::size_t t) {
        if (_around.size() < _points.size()) {
            _around.resize(_points.size(), -1);
        }
        for (const std::uint32_t corner : _triangles[t].corners) {
            _around[corner] = static_cast<std::int32_t>(t);
        }
    }

    std::optional<std::pair<std::size_t, int>> ConstrainedTriangulation::sideFrom(std::uint32_t from, std::uint32_t to) const {
        const auto has = [&](std::size_t t) -> int {
            const Triangle& triangle = _triangles[t];
            for (int k = 0; k < 3; ++k) {
                if (triangle.corners[static_cast<std::size_t>(k)] == from) {
                    return k;
                }
            }
            return -1;
        };
        std::optional<std::size_t> start;
        if (from < _around.size() && _around[from] >= 0 && has(static_cast<std::size_t>(_around[from])) >= 0) {
            start = static_cast<std::size_t>(_around[from]);
        } else {
            for (std::size_t t = 0; t < _triangles.size() && !start; ++t) {
                if (has(t) >= 0) {
                    start = t;
                }
            }
        }
        if (!start) {
            return std::nullopt;
        }
        // Round the corner one way, then (if the way out of the region stops
        // that) the other.
        for (const bool forward : {true, false}) {
            std::size_t t = *start;
            for (std::size_t step = 0; step <= _triangles.size(); ++step) {
                const int k = has(t);
                if (k < 0) {
                    break;
                }
                const Triangle& triangle = _triangles[t];
                if (triangle.corners[static_cast<std::size_t>((k + 1) % 3)] == to) {
                    return std::pair{t, k};
                }
                const std::int32_t next = triangle.across[static_cast<std::size_t>(forward ? (k + 2) % 3 : k)];
                if (next < 0) {
                    break;
                }
                t = static_cast<std::size_t>(next);
                if (t == *start) {
                    return std::nullopt;
                }
            }
        }
        return std::nullopt;
    }

    void ConstrainedTriangulation::constrain(std::uint32_t a, std::uint32_t b) {
        for (const auto& [from, to] : {std::pair{a, b}, std::pair{b, a}}) {
            if (const auto side = sideFrom(from, to)) {
                _triangles[side->first].boundary[static_cast<std::size_t>(side->second)] = true;
            }
        }
    }

    bool ConstrainedTriangulation::splits(std::size_t t, std::size_t onSide, const Point2d& point) const {
        const Triangle& triangle = _triangles[t];
        const std::size_t s = onSide;
        if (triangle.across[s] < 0) {
            return false;
        }
        const Triangle& other = _triangles[static_cast<std::size_t>(triangle.across[s])];
        const std::uint32_t a = triangle.corners[s];
        const std::uint32_t b = triangle.corners[(s + 1) % 3];
        const std::uint32_t c = triangle.corners[(s + 2) % 3];
        std::size_t j = 0;
        while (j < 3 && !(other.corners[j] == b && other.corners[(j + 1) % 3] == a)) {
            ++j;
        }
        if (j == 3) {
            return false;
        }
        const std::uint32_t d = other.corners[(j + 2) % 3];
        return orient(_points[a], point, _points[c]) > 0.0 && orient(point, _points[b], _points[c]) > 0.0 && orient(_points[b], point, _points[d]) > 0.0 &&
               orient(point, _points[a], _points[d]) > 0.0;
    }

    void ConstrainedTriangulation::split(std::size_t t, std::size_t onSide, std::uint32_t index) {
        const Triangle triangle = _triangles[t];
        if (onSide == 3) {
            // The triangle in three.
            const auto [a, b, c] = triangle.corners;
            const std::size_t t1 = _triangles.size();
            const std::size_t t2 = t1 + 1;
            Triangle first;
            first.corners = {a, b, index};
            first.across = {triangle.across[0], static_cast<std::int32_t>(t1), static_cast<std::int32_t>(t2)};
            first.boundary = {triangle.boundary[0], false, false};
            Triangle second;
            second.corners = {b, c, index};
            second.across = {triangle.across[1], static_cast<std::int32_t>(t2), static_cast<std::int32_t>(t)};
            second.boundary = {triangle.boundary[1], false, false};
            Triangle third;
            third.corners = {c, a, index};
            third.across = {triangle.across[2], static_cast<std::int32_t>(t), static_cast<std::int32_t>(t1)};
            third.boundary = {triangle.boundary[2], false, false};
            _triangles[t] = first;
            _triangles.push_back(second);
            _triangles.push_back(third);
            repoint(triangle.across[1], t, t1);
            repoint(triangle.across[2], t, t2);
            touch(t);
            touch(t1);
            touch(t2);
            legalise({{t, 0}, {t1, 0}, {t2, 0}});
            return;
        }
        // The side it lies on, and the triangles either side of that.
        const std::size_t s = onSide;
        const auto u = static_cast<std::size_t>(triangle.across[s]);
        const Triangle other = _triangles[u];
        const std::uint32_t a = triangle.corners[s];
        const std::uint32_t b = triangle.corners[(s + 1) % 3];
        const std::uint32_t c = triangle.corners[(s + 2) % 3];
        std::size_t j = 0;
        while (j < 3 && !(other.corners[j] == b && other.corners[(j + 1) % 3] == a)) {
            ++j;
        }
        const std::uint32_t d = other.corners[(j + 2) % 3];
        const bool halves = triangle.boundary[s];
        const std::size_t tB = _triangles.size();
        const std::size_t uB = tB + 1;
        const std::int32_t bc = triangle.across[(s + 1) % 3];
        const std::int32_t ca = triangle.across[(s + 2) % 3];
        const std::int32_t ad = other.across[(j + 1) % 3];
        const std::int32_t db = other.across[(j + 2) % 3];
        // t: (a, p, c); tB: (p, b, c); u: (b, p, d); uB: (p, a, d).
        Triangle tA;
        tA.corners = {a, index, c};
        tA.across = {static_cast<std::int32_t>(uB), static_cast<std::int32_t>(tB), ca};
        tA.boundary = {halves, false, triangle.boundary[(s + 2) % 3]};
        Triangle tBTriangle;
        tBTriangle.corners = {index, b, c};
        tBTriangle.across = {static_cast<std::int32_t>(u), bc, static_cast<std::int32_t>(t)};
        tBTriangle.boundary = {halves, triangle.boundary[(s + 1) % 3], false};
        Triangle uA;
        uA.corners = {b, index, d};
        uA.across = {static_cast<std::int32_t>(tB), static_cast<std::int32_t>(uB), db};
        uA.boundary = {halves, false, other.boundary[(j + 2) % 3]};
        Triangle uBTriangle;
        uBTriangle.corners = {index, a, d};
        uBTriangle.across = {static_cast<std::int32_t>(t), ad, static_cast<std::int32_t>(u)};
        uBTriangle.boundary = {halves, other.boundary[(j + 1) % 3], false};
        _triangles[t] = tA;
        _triangles[u] = uA;
        _triangles.push_back(tBTriangle);
        _triangles.push_back(uBTriangle);
        repoint(bc, t, tB);
        repoint(ad, u, uB);
        touch(t);
        touch(u);
        touch(tB);
        touch(uB);
        legalise({{t, 2}, {tB, 1}, {u, 2}, {uB, 1}});
    }

    std::optional<bool> ConstrainedTriangulation::constrained(const std::vector<std::vector<Point2d>>& loops, std::uint32_t& first) {
        const std::size_t count = _points.size();
        if (count < 3) {
            return std::nullopt;
        }
        double xLow = std::numeric_limits<double>::infinity();
        double yLow = xLow;
        double xHigh = -xLow;
        double yHigh = -xLow;
        for (const Point2d& p : _points) {
            xLow = std::min(xLow, p.x());
            xHigh = std::max(xHigh, p.x());
            yLow = std::min(yLow, p.y());
            yHigh = std::max(yHigh, p.y());
        }
        const double size = std::max(xHigh - xLow, yHigh - yLow);
        if (!(size > 0.0) || !std::isfinite(size)) {
            return std::nullopt;
        }
        // Lengths this short (against the region's size and where it lies) are
        // nothing: points this close are one, a point this close to a side is
        // on it.
        const double near = 1e-12 * std::max({size, std::abs(xLow), std::abs(xHigh), std::abs(yLow), std::abs(yHigh)});
        // A triangle round everything, its corners numbered after the points.
        const Point2d centre((xLow + xHigh) / 2.0, (yLow + yHigh) / 2.0);
        first = static_cast<std::uint32_t>(count);
        _points.push_back(centre + Point2d(-64.0 * size, -64.0 * size));
        _points.push_back(centre + Point2d(64.0 * size, -64.0 * size));
        _points.push_back(centre + Point2d(0.0, 64.0 * size));
        Triangle outer;
        outer.corners = {first, first + 1, first + 2};
        _triangles.push_back(outer);
        touch(0);

        // Each point added in turn (one a rounding error from another being that one).
        std::vector<std::uint32_t> alias(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            alias[i] = i;
            const Point2d& p = _points[i];
            const auto found = locate(p);
            if (!found) {
                return std::nullopt;
            }
            const std::size_t t = *found;
            _last = t;
            const Triangle& triangle = _triangles[t];
            std::optional<std::uint32_t> same;
            std::size_t onSide = 3;
            for (std::size_t side = 0; side < 3; ++side) {
                const std::uint32_t corner = triangle.corners[side];
                if ((p - _points[corner]).magnitude() <= near) {
                    same = corner;
                }
                if (leftOf(_points[corner], _points[triangle.corners[(side + 1) % 3]], p) <= near && triangle.across[side] >= 0) {
                    onSide = side;
                }
            }
            if (same) {
                alias[i] = *same;
                continue;
            }
            if (onSide != 3 && !splits(t, onSide, p)) {
                onSide = 3;  // a sliver, which flips will take away
            }
            split(t, onSide, i);
        }

        // Each loop's sides made edges.
        bool missing = false;
        for (std::size_t l = 0, base = 0; l < loops.size(); base += loops[l].size(), ++l) {
            std::vector<std::uint32_t> corners;
            for (std::size_t k = 0; k < loops[l].size(); ++k) {
                const std::uint32_t corner = alias[base + k];
                if (corners.empty() || corners.back() != corner) {
                    corners.push_back(corner);
                }
            }
            while (corners.size() > 1 && corners.back() == corners.front()) {
                corners.pop_back();
            }
            if (corners.size() < 3) {
                continue;
            }
            for (std::size_t k = 0; k < corners.size(); ++k) {
                missing = !recover(corners[k], corners[(k + 1) % corners.size()], near, 0) || missing;
            }
        }
        return missing;
    }

    bool ConstrainedTriangulation::build(const std::vector<std::vector<Point2d>>& loops) {
        const std::size_t count = _points.size();
        std::uint32_t first = 0;
        const std::optional<bool> made = constrained(loops, first);
        if (!made) {
            return false;
        }
        const bool missing = *made;

        // Inside: across an odd number of loops' sides from the triangle round
        // everything; or where a side could not be made an edge (loops that
        // cross, divided as they are), where its centre lies inside an odd
        // number of loops.
        std::vector<int> parity(_triangles.size(), -1);
        std::vector<std::size_t> pending;
        if (missing) {
            for (std::size_t t = 0; t < _triangles.size(); ++t) {
                const auto& [a, b, c] = _triangles[t].corners;
                const Point2d middle = (_points[a] + _points[b] + _points[c]) / 3.0;
                bool in = false;
                for (const auto& loop : loops) {
                    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
                        const Point2d& p = loop[i];
                        const Point2d& q = loop[j];
                        if ((p.y() > middle.y()) != (q.y() > middle.y()) && middle.x() < (q.x() - p.x()) * (middle.y() - p.y()) / (q.y() - p.y()) + p.x()) {
                            in = !in;
                        }
                    }
                }
                parity[t] = in ? 1 : 0;
            }
        }
        for (std::size_t t = 0; t < _triangles.size() && !missing; ++t) {
            if (std::ranges::any_of(_triangles[t].corners, [&](std::uint32_t corner) { return corner >= first; })) {
                parity[t] = 0;
                pending.push_back(t);
                break;
            }
        }
        while (!pending.empty()) {
            const std::size_t t = pending.back();
            pending.pop_back();
            for (std::size_t side = 0; side < 3; ++side) {
                const std::int32_t next = _triangles[t].across[side];
                if (next < 0 || parity[static_cast<std::size_t>(next)] >= 0) {
                    continue;
                }
                parity[static_cast<std::size_t>(next)] = parity[t] ^ (_triangles[t].boundary[side] ? 1 : 0);
                pending.push_back(static_cast<std::size_t>(next));
            }
        }
        std::vector<std::int32_t> renumbered(_triangles.size(), -1);
        std::vector<Triangle> kept;
        for (std::size_t t = 0; t < _triangles.size(); ++t) {
            const bool outside = std::ranges::any_of(_triangles[t].corners, [&](std::uint32_t corner) { return corner >= first; });
            if (parity[t] == 1 && !outside) {
                renumbered[t] = static_cast<std::int32_t>(kept.size());
                kept.push_back(_triangles[t]);
            }
        }
        for (Triangle& triangle : kept) {
            for (std::size_t side = 0; side < 3; ++side) {
                const std::int32_t next = triangle.across[side];
                triangle.across[side] = next >= 0 ? renumbered[static_cast<std::size_t>(next)] : -1;
                if (triangle.across[side] < 0) {
                    triangle.boundary[side] = true;
                }
            }
        }
        if (kept.empty()) {
            return false;
        }
        _triangles = std::move(kept);
        _points.resize(count);
        _around.assign(count, -1);
        for (std::size_t t = 0; t < _triangles.size(); ++t) {
            touch(t);
        }
        return true;
    }

    bool ConstrainedTriangulation::buildWinding(const std::vector<std::vector<Point2d>>& loops) {
        const std::size_t count = _points.size();
        _along.emplace();
        std::uint32_t first = 0;
        const std::optional<bool> missing = constrained(loops, first);
        if (!missing || *missing) {
            return false;
        }
        const auto along = [&](std::uint32_t from, std::uint32_t to) {
            const auto found = _along->find((std::uint64_t{from} << 32) | to);
            return found == _along->end() ? 0 : found->second;
        };
        // From the triangle round everything, gone round no times, across each
        // edge: one more time for each side along it the other way (the
        // triangle beyond on its left), one fewer for each this way.
        std::vector<std::optional<int>> winding(_triangles.size());
        std::vector<std::size_t> pending;
        for (std::size_t t = 0; t < _triangles.size() && pending.empty(); ++t) {
            if (std::ranges::any_of(_triangles[t].corners, [&](std::uint32_t corner) { return corner >= first; })) {
                winding[t] = 0;
                pending.push_back(t);
            }
        }
        while (!pending.empty()) {
            const std::size_t t = pending.back();
            pending.pop_back();
            for (std::size_t side = 0; side < 3; ++side) {
                const std::int32_t next = _triangles[t].across[side];
                if (next < 0) {
                    continue;
                }
                const std::uint32_t p = _triangles[t].corners[side];
                const std::uint32_t q = _triangles[t].corners[(side + 1) % 3];
                const int there = *winding[t] - along(p, q) + along(q, p);
                std::optional<int>& known = winding[static_cast<std::size_t>(next)];
                if (known) {
                    if (*known != there) {
                        return false;  // loops crossing between corners
                    }
                    continue;
                }
                known = there;
                pending.push_back(static_cast<std::size_t>(next));
            }
        }
        std::vector<std::int32_t> renumbered(_triangles.size(), -1);
        std::vector<Triangle> kept;
        for (std::size_t t = 0; t < _triangles.size(); ++t) {
            const bool outside = std::ranges::any_of(_triangles[t].corners, [&](std::uint32_t corner) { return corner >= first; });
            if (!winding[t] || (outside && *winding[t] != 0)) {
                return false;
            }
            if (*winding[t] != 0) {
                renumbered[t] = static_cast<std::int32_t>(kept.size());
                kept.push_back(_triangles[t]);
                _windings.push_back(*winding[t]);
            }
        }
        for (Triangle& triangle : kept) {
            for (std::size_t side = 0; side < 3; ++side) {
                const std::int32_t next = triangle.across[side];
                triangle.across[side] = next >= 0 ? renumbered[static_cast<std::size_t>(next)] : -1;
                if (triangle.across[side] < 0) {
                    triangle.boundary[side] = true;
                }
            }
        }
        _triangles = std::move(kept);
        _points.resize(count);
        _around.assign(count, -1);
        for (std::size_t t = 0; t < _triangles.size(); ++t) {
            touch(t);
        }
        return true;
    }

    bool ConstrainedTriangulation::recover(std::uint32_t a, std::uint32_t b, double near, int depth) {
        if (a == b) {
            return true;
        }
        if (sideFrom(a, b) || sideFrom(b, a)) {
            constrain(a, b);
            if (_along) {
                ++(*_along)[(std::uint64_t{a} << 32) | b];
            }
            return true;
        }
        if (depth > 64) {
            return false;
        }
        const Point2d& pa = _points[a];
        const Point2d& pb = _points[b];
        const Vector2d along = pb - pa;
        const double length = along.magnitude();
        // A corner on the side between its ends splits it there.
        const auto between = [&](std::uint32_t corner) {
            const Point2d& p = _points[corner];
            const double at = (p - pa).dot(along);
            return std::abs(leftOf(pa, pb, p)) <= near && at > 0.0 && at < length * length;
        };
        // The triangle round a that the side leaves a through.
        if (a >= _around.size() || _around[a] < 0) {
            return false;
        }
        std::size_t t = static_cast<std::size_t>(_around[a]);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> crossing;
        std::uint32_t right = 0;
        std::uint32_t left = 0;
        bool found = false;
        for (std::size_t step = 0; step <= 2 * _triangles.size() + 2 && !found; ++step) {
            const Triangle& triangle = _triangles[t];
            std::size_t k = 0;
            while (k < 3 && triangle.corners[k] != a) {
                ++k;
            }
            if (k == 3) {
                return false;
            }
            const std::uint32_t u = triangle.corners[(k + 1) % 3];
            const std::uint32_t v = triangle.corners[(k + 2) % 3];
            if (between(u)) {
                return recover(a, u, near, depth + 1) && recover(u, b, near, depth + 1);
            }
            if (between(v)) {
                return recover(a, v, near, depth + 1) && recover(v, b, near, depth + 1);
            }
            if (orient(pa, _points[u], pb) > 0.0 && orient(pa, _points[v], pb) < 0.0) {
                right = u;
                left = v;
                found = true;
                crossing.emplace_back(u, v);
                break;
            }
            const std::int32_t next = triangle.across[(k + 2) % 3];
            if (next < 0) {
                return false;
            }
            t = static_cast<std::size_t>(next);
        }
        if (!found) {
            return false;
        }
        // The sides the line crosses, triangle by triangle to b.
        for (std::size_t step = 0;; ++step) {
            if (step > _triangles.size()) {
                return false;
            }
            const auto side = sideFrom(left, right);
            if (!side) {
                return false;
            }
            const Triangle& beyond = _triangles[side->first];
            const std::uint32_t w = beyond.corners[static_cast<std::size_t>((side->second + 2) % 3)];
            if (w == b) {
                break;
            }
            if (between(w)) {
                return recover(a, w, near, depth + 1) && recover(w, b, near, depth + 1);
            }
            if (orient(pa, pb, _points[w]) > 0.0) {
                left = w;
            } else {
                right = w;
            }
            crossing.emplace_back(right, left);
        }
        // Each crossing side flipped, while it can be, until none crosses.
        const auto crosses = [&](std::uint32_t p, std::uint32_t q) {
            if (p == a || p == b || q == a || q == b) {
                return false;
            }
            const double sp = orient(pa, pb, _points[p]);
            const double sq = orient(pa, pb, _points[q]);
            if (!((sp > 0.0 && sq < 0.0) || (sp < 0.0 && sq > 0.0))) {
                return false;
            }
            return (orient(_points[p], _points[q], pa) > 0.0) != (orient(_points[p], _points[q], pb) > 0.0);
        };
        std::vector<std::pair<std::uint32_t, std::uint32_t>> made;
        // Flipping the crossing sides in turn can take a number of flips
        // growing with the square of their count.
        std::size_t budget = std::min(4 * crossing.size() * crossing.size() + 256, 64 * crossing.size() + (std::size_t{1} << 22));
        std::size_t head = 0;
        while (head < crossing.size()) {
            if (budget-- == 0) {
                return false;
            }
            const auto [p, q] = crossing[head++];
            auto side = sideFrom(p, q);
            if (!side) {
                side = sideFrom(q, p);
            }
            if (!side) {
                continue;  // already flipped away
            }
            if (_triangles[side->first].boundary[static_cast<std::size_t>(side->second)]) {
                return false;  // two loops' sides cross
            }
            const std::size_t t0 = side->first;
            if (!flip(t0, side->second, true)) {
                crossing.emplace_back(p, q);  // not yet convex: later
                continue;
            }
            // t0 is now (c, p or q, d), c–d the side made.
            const std::uint32_t c = _triangles[t0].corners[0];
            const std::uint32_t d = _triangles[t0].corners[2];
            if (crosses(c, d)) {
                crossing.emplace_back(c, d);
            } else {
                made.emplace_back(c, d);
            }
        }
        if (!sideFrom(a, b) && !sideFrom(b, a)) {
            return false;
        }
        constrain(a, b);
        if (_along) {
            ++(*_along)[(std::uint64_t{a} << 32) | b];
        }
        // The new sides made Delaunay again where they may be.
        for (int round = 0; round < 8; ++round) {
            bool flipped = false;
            for (const auto& [p, q] : made) {
                if ((p == a && q == b) || (p == b && q == a)) {
                    continue;
                }
                if (const auto side = sideFrom(p, q)) {
                    flipped = flip(side->first, side->second, false) || flipped;
                }
            }
            if (!flipped) {
                break;
            }
        }
        return true;
    }

    void ConstrainedTriangulation::fromSweep(const std::vector<std::vector<Point2d>>& loops) {
        std::set<std::pair<std::uint32_t, std::uint32_t>> loopEdges;
        std::uint32_t first = 0;
        for (const auto& loop : loops) {
            // The loop's edges, as triangulated() keeps them: repeated points dropped.
            std::vector<std::uint32_t> kept;
            for (std::uint32_t i = 0; i < loop.size(); ++i) {
                if (!kept.empty() && _points[kept.back()] == loop[i]) {
                    continue;
                }
                kept.push_back(first + i);
            }
            while (kept.size() > 1 && _points[kept.back()] == _points[kept.front()]) {
                kept.pop_back();
            }
            for (std::size_t i = 0; kept.size() >= 3 && i < kept.size(); ++i) {
                const std::uint32_t a = kept[i];
                const std::uint32_t b = kept[(i + 1) % kept.size()];
                loopEdges.emplace(std::min(a, b), std::max(a, b));
            }
            first += static_cast<std::uint32_t>(loop.size());
        }
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<std::size_t, int>> open;
        for (const auto& corners : swept(loops)) {
            const Point2d& p0 = _points[corners[0]];
            const Point2d& p1 = _points[corners[1]];
            const Point2d& p2 = _points[corners[2]];
            const double longest = std::max({(p1 - p0).dot(p1 - p0), (p2 - p1).dot(p2 - p1), (p0 - p2).dot(p0 - p2)});
            if (!(orient(p0, p1, p2) > -1e-10 * longest)) {
                continue;  // turned over: not part of the region
            }
            const std::size_t t = _triangles.size();
            Triangle& triangle = _triangles.emplace_back();
            triangle.corners = corners;
            for (int side = 0; side < 3; ++side) {
                const std::uint32_t a = corners[static_cast<std::size_t>(side)];
                const std::uint32_t b = corners[static_cast<std::size_t>((side + 1) % 3)];
                const auto key = std::pair{std::min(a, b), std::max(a, b)};
                triangle.boundary[static_cast<std::size_t>(side)] = loopEdges.contains(key);
                if (const auto found = open.find(key); found != open.end()) {
                    const auto [other, otherSide] = found->second;
                    triangle.across[static_cast<std::size_t>(side)] = static_cast<std::int32_t>(other);
                    _triangles[other].across[static_cast<std::size_t>(otherSide)] = static_cast<std::int32_t>(t);
                    open.erase(found);
                } else {
                    open.emplace(key, std::pair{t, side});
                }
            }
        }
        for (Triangle& triangle : _triangles) {
            for (std::size_t side = 0; side < 3; ++side) {
                if (triangle.across[side] < 0) {
                    triangle.boundary[side] = true;
                }
            }
        }
        for (std::size_t t = 0; t < _triangles.size(); ++t) {
            touch(t);
        }
        // Delaunay: every edge flipped that should be, until none is.
        std::vector<std::pair<std::size_t, int>> pending;
        for (std::size_t t = 0; t < _triangles.size(); ++t) {
            for (int side = 0; side < 3; ++side) {
                if (!_triangles[t].boundary[static_cast<std::size_t>(side)]) {
                    pending.emplace_back(t, side);
                }
            }
        }
        std::size_t budget = 16 * pending.size() + 64;
        while (!pending.empty() && budget-- > 0) {
            const auto [t, side] = pending.back();
            pending.pop_back();
            const std::int32_t other = _triangles[t].across[static_cast<std::size_t>(side)];
            if (flip(t, side, false)) {
                // The flipped pair's outer edges may now want flipping.
                for (int k = 0; k < 3; ++k) {
                    pending.emplace_back(t, k);
                    if (other >= 0) {
                        pending.emplace_back(static_cast<std::size_t>(other), k);
                    }
                }
            }
        }
    }

    void ConstrainedTriangulation::repoint(std::int32_t neighbour, std::size_t from, std::size_t to) {
        if (neighbour < 0) {
            return;
        }
        for (std::int32_t& across : _triangles[static_cast<std::size_t>(neighbour)].across) {
            if (across == static_cast<std::int32_t>(from)) {
                across = static_cast<std::int32_t>(to);
                return;
            }
        }
    }

    bool ConstrainedTriangulation::flip(std::size_t t, int side, bool always) {
        Triangle& first = _triangles[t];
        const auto s = static_cast<std::size_t>(side);
        if (first.boundary[s] || first.across[s] < 0) {
            return false;
        }
        const auto n = static_cast<std::size_t>(first.across[s]);
        Triangle& second = _triangles[n];
        const std::uint32_t a = first.corners[s];
        const std::uint32_t b = first.corners[(s + 1) % 3];
        const std::uint32_t c = first.corners[(s + 2) % 3];
        std::size_t j = 0;
        while (j < 3 && !(second.corners[j] == b && second.corners[(j + 1) % 3] == a)) {
            ++j;
        }
        if (j == 3) {
            return false;
        }
        const std::uint32_t d = second.corners[(j + 2) % 3];
        const Point2d& pa = _points[a];
        const Point2d& pb = _points[b];
        const Point2d& pc = _points[c];
        const Point2d& pd = _points[d];
        // A sliver is flipped whenever it can be; others when Delaunay (or the
        // rule preferred) wants.
        const bool sliver = degenerate(pa, pb, pc) || degenerate(pb, pa, pd);
        if (!always && !sliver && !(_prefers ? _prefers(a, b, c, d) : insideCircle(pa, pb, pc, pd))) {
            return false;
        }
        // c–d must cross a–b, the two new triangles both turning the right
        // way: by more than rounding when a side is being made, where a thin
        // triangle may be the only way to make it; clearly, otherwise.
        const double tolerance = always ? 1e-14 : 1e-10;
        if (degenerate(pc, pa, pd, tolerance) || degenerate(pd, pb, pc, tolerance)) {
            return false;
        }
        const std::int32_t bc = first.across[(s + 1) % 3];
        const std::int32_t ca = first.across[(s + 2) % 3];
        const bool bcBoundary = first.boundary[(s + 1) % 3];
        const bool caBoundary = first.boundary[(s + 2) % 3];
        const std::int32_t ad = second.across[(j + 1) % 3];
        const std::int32_t db = second.across[(j + 2) % 3];
        const bool adBoundary = second.boundary[(j + 1) % 3];
        const bool dbBoundary = second.boundary[(j + 2) % 3];
        // First becomes (c, a, d); second (d, b, c).
        first.corners = {c, a, d};
        first.across = {ca, ad, static_cast<std::int32_t>(n)};
        first.boundary = {caBoundary, adBoundary, false};
        second.corners = {d, b, c};
        second.across = {db, bc, static_cast<std::int32_t>(t)};
        second.boundary = {dbBoundary, bcBoundary, false};
        repoint(ad, n, t);
        repoint(bc, t, n);
        touch(t);
        touch(n);
        return true;
    }

    void ConstrainedTriangulation::legalise(std::vector<std::pair<std::size_t, int>> pending) {
        // Each pending side faces the new point, which is the corner after it but one.
        std::size_t budget = 64 * _triangles.size() + 64;
        while (!pending.empty() && budget-- > 0) {
            const auto [t, side] = pending.back();
            pending.pop_back();
            const std::uint32_t point = _triangles[t].corners[static_cast<std::size_t>((side + 2) % 3)];
            const std::int32_t other = _triangles[t].across[static_cast<std::size_t>(side)];
            if (!flip(t, side, false)) {
                continue;
            }
            // Now t is (point, a, d) and other (d, b, point): their sides away
            // from the point are t's side 1 and other's side 0.
            if (_triangles[t].corners[0] == point) {
                pending.emplace_back(t, 1);
            }
            if (other >= 0 && _triangles[static_cast<std::size_t>(other)].corners[2] == point) {
                pending.emplace_back(static_cast<std::size_t>(other), 0);
            }
        }
    }

    std::optional<std::size_t> ConstrainedTriangulation::locate(const Point2d& point, std::optional<std::uint32_t> from) const {
        if (_triangles.empty()) {
            return std::nullopt;
        }
        // Inside, or beyond a side by no more than rounding (as a point at a
        // side's middle may be, beyond the side of both its triangles).
        const double rounding = 1e-12 * std::max({1.0, std::abs(point.x()), std::abs(point.y())});
        const auto inside = [&](std::size_t k) {
            const Triangle& triangle = _triangles[k];
            for (std::size_t side = 0; side < 3; ++side) {
                if (leftOf(_points[triangle.corners[side]], _points[triangle.corners[(side + 1) % 3]], point) < -rounding) {
                    return false;
                }
            }
            return true;
        };
        std::size_t t = std::min(_last, _triangles.size() - 1);
        if (from && *from < _around.size() && _around[*from] >= 0) {
            // Outward from a triangle beside the corner, through its
            // neighbours, nearest first: in a narrow region a straight walk
            // soon meets the boundary.
            t = static_cast<std::size_t>(_around[*from]);
            if (inside(t)) {
                return t;
            }
            std::vector<std::size_t> queue{t};
            std::set<std::size_t> seen{t};
            for (std::size_t head = 0; head < queue.size() && head < 512; ++head) {
                const std::size_t k = queue[head];
                if (inside(k)) {
                    return k;
                }
                for (const std::int32_t next : _triangles[k].across) {
                    if (next >= 0 && seen.insert(static_cast<std::size_t>(next)).second) {
                        queue.push_back(static_cast<std::size_t>(next));
                    }
                }
            }
        }
        const std::size_t limit = 1024 + 8 * static_cast<std::size_t>(std::sqrt(static_cast<double>(_triangles.size())));
        for (std::size_t step = 0; step < limit; ++step) {
            // Across the first side (starting from a different one each step,
            // so that rounding cannot send the walk round in a circle) that
            // the point lies beyond and that has a triangle across it.
            const Triangle& triangle = _triangles[t];
            bool beyondAny = false;
            std::int32_t next = -1;
            for (int k = 0; k < 3 && next < 0; ++k) {
                const auto side = static_cast<std::size_t>((step + static_cast<std::size_t>(k)) % 3);
                const Point2d& a = _points[triangle.corners[side]];
                const Point2d& b = _points[triangle.corners[(side + 1) % 3]];
                if (orient(a, b, point) < 0.0) {
                    beyondAny = true;
                    next = triangle.across[side];
                }
            }
            if (!beyondAny) {
                return t;
            }
            if (next < 0) {
                break;
            }
            t = static_cast<std::size_t>(next);
        }
        // The walk was turned back by the boundary: look at every triangle.
        std::optional<std::size_t> best;
        double bestTurn = -std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < _triangles.size(); ++k) {
            const Triangle& triangle = _triangles[k];
            double least = std::numeric_limits<double>::infinity();
            for (int side = 0; side < 3; ++side) {
                const Point2d& a = _points[triangle.corners[static_cast<std::size_t>(side)]];
                const Point2d& b = _points[triangle.corners[static_cast<std::size_t>((side + 1) % 3)]];
                least = std::min(least, leftOf(a, b, point));
            }
            if (least > bestTurn) {
                bestTurn = least;
                best = k;
            }
        }
        if (!best || bestTurn < -rounding) {
            return std::nullopt;
        }
        return best;
    }

    std::optional<std::uint32_t> ConstrainedTriangulation::insert(const Point2d& point, double near, std::optional<std::uint32_t> from) {
        const auto found = locate(point, from);
        if (!found) {
            return std::nullopt;
        }
        const std::size_t t = *found;
        _last = t;
        const Triangle triangle = _triangles[t];
        std::array<double, 3> distances{};
        for (std::size_t side = 0; side < 3; ++side) {
            const Point2d& a = _points[triangle.corners[side]];
            const Point2d& b = _points[triangle.corners[(side + 1) % 3]];
            if ((point - a).magnitude() <= near) {
                return std::nullopt;
            }
            distances[side] = leftOf(a, b, point);
        }
        std::size_t onSide = 3;
        for (std::size_t side = 0; side < 3; ++side) {
            if (distances[side] <= near) {
                if (triangle.boundary[side] || triangle.across[side] < 0 || onSide != 3) {
                    return std::nullopt;
                }
                onSide = side;
            }
        }
        if (onSide != 3 && !splits(t, onSide, point)) {
            return std::nullopt;
        }
        const auto index = static_cast<std::uint32_t>(_points.size());
        _points.push_back(point);
        split(t, onSide, index);
        return index;
    }

}  // namespace qicad::detail
