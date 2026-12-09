#include "Detail/Triangulation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <optional>
#include <utility>

namespace kicad::detail {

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

        /// Whether `a` comes after `b` going down the sweep: lower, or as high
        /// and further right (as if the plane were turned a hair clockwise, so
        /// that no two points are level).
        bool below(const Point2d& a, const Point2d& b) { return a.y() < b.y() || (a.y() == b.y() && a.x() > b.x()); }

        enum class Kind { Start, Split, End, Merge, Regular };

        class Triangulator {
        public:
            explicit Triangulator(std::vector<Corner> corners) : _corners(std::move(corners)) {}

            std::vector<std::array<std::uint32_t, 3>> run() {
                sweep();
                for (std::vector<std::uint32_t>& piece : pieces()) {
                    triangulate(piece);
                }
                return std::move(_triangles);
            }

        private:
            std::vector<Corner> _corners;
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
                std::vector<std::uint32_t> order(_corners.size());
                for (std::uint32_t c = 0; c < order.size(); ++c) {
                    order[c] = c;
                }
                std::ranges::sort(order, [&](std::uint32_t a, std::uint32_t b) { return below(at(b), at(a)); });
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
                // The crossed edge nearest the left of corner `c`, if any.
                const auto leftOf = [&](std::uint32_t c) -> std::optional<std::uint32_t> {
                    std::optional<std::uint32_t> best;
                    double bestX = 0.0;
                    const Point2d& p = at(c);
                    for (const std::uint32_t e : crossed) {
                        if (e == c || _corners[e].next == c) {
                            continue;
                        }
                        const double x = xAt(e, p);
                        if (x <= p.x() && (!best || x > bestX)) {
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
                const double tau = 2.0 * std::numbers::pi;
                const auto angleOf = [&](std::uint32_t from, std::uint32_t to) {
                    return std::atan2(at(to).y() - at(from).y(), at(to).x() - at(from).x());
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
                            const double back = angleOf(to, from);
                            std::size_t best = 0;
                            double bestTurn = tau + 1.0;
                            for (std::size_t k = 0; k < out[to].size(); ++k) {
                                double clockwise = std::fmod(back - angleOf(to, out[to][k]) + 2.0 * tau, tau);
                                if (out[to][k] == from || clockwise <= 0.0) {
                                    clockwise = tau;
                                }
                                if (clockwise < bestTurn) {
                                    bestTurn = clockwise;
                                    best = k;
                                }
                            }
                            from = to;
                            slot = best;
                        }
                        if (piece.size() >= 3) {
                            result.push_back(std::move(piece));
                        }
                    }
                }
                return result;
            }

            void emit(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::vector<std::array<std::uint32_t, 3>>& out) const {
                if (turn(at(a), at(b), at(c)) < 0.0) {
                    std::swap(b, c);
                }
                out.push_back({a, b, c});
            }

            /// A piece monotone in y triangulated along its two chains, or cut
            /// into ears if it does not come out as a monotone piece should.
            void triangulate(const std::vector<std::uint32_t>& piece) {
                const std::size_t m = piece.size();
                if (m == 3) {
                    emit(piece[0], piece[1], piece[2], _triangles);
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
                std::vector<std::size_t> stack{order[0], order[1]};
                for (std::size_t k = 2; k + 1 < m; ++k) {
                    const std::size_t u = order[k];
                    if (left[u] != left[stack.back()]) {
                        for (std::size_t s = 0; s + 1 < stack.size(); ++s) {
                            emit(piece[u], piece[stack[s]], piece[stack[s + 1]], made);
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
                        emit(piece[u], piece[last], piece[stack.back()], made);
                        last = stack.back();
                        stack.pop_back();
                    }
                    stack.push_back(last);
                    stack.push_back(u);
                }
                const std::size_t u = order[m - 1];
                for (std::size_t s = 0; s + 1 < stack.size(); ++s) {
                    emit(piece[u], piece[stack[s]], piece[stack[s + 1]], made);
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
                    emit(polygon[0], polygon[1], polygon[2], _triangles);
                }
            }
        };

    }  // namespace

    std::vector<std::array<std::uint32_t, 3>> triangulated(const std::vector<std::vector<Point2d>>& loops) {
        std::vector<Corner> corners;
        std::uint32_t index = 0;
        for (const auto& loop : loops) {
            // Without corners repeated one after another, which have no way round.
            const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
            for (std::size_t i = 0; i < loop.size(); ++i, ++index) {
                if (corners.size() > first && corners.back().at == loop[i]) {
                    continue;
                }
                corners.push_back(Corner{loop[i], index, 0, 0});
            }
            while (corners.size() > first + 1 && corners.back().at == corners[first].at) {
                corners.pop_back();
            }
            const std::uint32_t count = static_cast<std::uint32_t>(corners.size()) - first;
            if (count < 3) {
                corners.resize(first);
                continue;
            }
            for (std::uint32_t k = 0; k < count; ++k) {
                corners[first + k].next = first + (k + 1) % count;
                corners[first + k].previous = first + (k + count - 1) % count;
            }
        }
        std::vector<std::uint32_t> indices;
        indices.reserve(corners.size());
        for (const Corner& corner : corners) {
            indices.push_back(corner.index);
        }
        auto triangles = Triangulator(std::move(corners)).run();
        for (auto& triangle : triangles) {
            for (std::uint32_t& corner : triangle) {
                corner = indices[corner];
            }
        }
        return triangles;
    }

}  // namespace kicad::detail
