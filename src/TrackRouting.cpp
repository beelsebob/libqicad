/// @file
/// Finding the way for a track, and how far it is to places round what is in the way.
#include "QiCad/Routing/TrackRouting.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <queue>
#include <tuple>
#include <unordered_map>

namespace qicad::routing {
    namespace {

        using Box = detail::BoxRuns::Bounds;

        /// Places this near are one: a file's nanometre.
        constexpr double same = 1e-6;
        constexpr double infinite = std::numeric_limits<double>::infinity();
        /// How far apart the places are that distances are known from.
        constexpr double gridStep = 0.2;

        double cross(const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        }

        double length(const Vector2d& a) {
            return std::sqrt(a.x() * a.x() + a.y() * a.y());
        }

        /// How far along ab, from 0 to 1, the nearest place on it to `p` is.
        double nearestPart(const Point2d& p, const Point2d& a, const Point2d& b) {
            const Vector2d along = b - a;
            const double square = along.dot(along);
            return square > 0 ? std::clamp((p - a).dot(along) / square, 0.0, 1.0) : 0;
        }

        double distance(const Point2d& p, const Point2d& a, const Point2d& b) {
            return length(p - (a + (b - a) * nearestPart(p, a, b)));
        }

        double distance(const Point2d& a, const Point2d& b, const Point2d& c, const Point2d& d) {
            const auto apart = [](double p, double q) {
                return (p > 0 && q < 0) || (p < 0 && q > 0);
            };
            if (apart(cross(b - a, c - a), cross(b - a, d - a)) && apart(cross(d - c, a - c), cross(d - c, b - c))) {
                return 0;
            }
            return std::min({distance(a, c, d), distance(b, c, d), distance(c, a, b), distance(d, a, b)});
        }

        Box boxRound(const Point2d& a, const Point2d& b, double by) {
            return {{std::min(a.x(), b.x()) - by, std::min(a.y(), b.y()) - by}, {std::max(a.x(), b.x()) + by, std::max(a.y(), b.y()) + by}};
        }

        /// Whether they share a point.
        bool overlap(const Box& a, const Box& b) {
            // All of them looked at, with nothing to guess at between.
            const auto isBefore = [](double p, double q) {
                return static_cast<unsigned>(p < q);
            };
            return (isBefore(a.high[0], b.low[0]) | isBefore(b.high[0], a.low[0]) | isBefore(a.high[1], b.low[1]) | isBefore(b.high[1], a.low[1])) == 0;
        }

        /// The square of how far `p` is from ab.
        double squareDistance(const Point2d& p, const Point2d& a, const Point2d& b) {
            const Vector2d off = p - (a + (b - a) * nearestPart(p, a, b));
            return off.dot(off);
        }

        /// Whether ab is less than `limit` from cd.
        bool isNearer(const Point2d& a, const Point2d& b, const Point2d& c, const Point2d& d, double limit) {
            if (limit <= 0) {
                return false;
            }
            const double most = limit * limit;
            if (squareDistance(a, c, d) < most || squareDistance(b, c, d) < most || squareDistance(c, a, b) < most || squareDistance(d, a, b) < most) {
                return true;
            }
            const auto apart = [](double p, double q) {
                return (p > 0 && q < 0) || (p < 0 && q > 0);
            };
            return apart(cross(b - a, c - a), cross(b - a, d - a)) && apart(cross(d - c, a - c), cross(d - c, b - c));
        }

        /// `points` less those within `tolerance` of the line between others kept (Douglas and Peucker's).
        std::vector<Point2d> simplified(const std::vector<Point2d>& points, double tolerance) {
            if (points.size() < 3) {
                return points;
            }
            std::vector<char> kept(points.size());
            kept.front() = kept.back() = 1;
            std::vector<std::pair<std::size_t, std::size_t>> spans{{0, points.size() - 1}};
            while (!spans.empty()) {
                const auto [first, last] = spans.back();
                spans.pop_back();
                double furthest = tolerance;
                std::size_t at = 0;
                for (std::size_t i = first + 1; i < last; ++i) {
                    if (const double off = distance(points[i], points[first], points[last]); off > furthest) {
                        furthest = off;
                        at = i;
                    }
                }
                if (at == 0) {
                    continue;
                }
                kept[at] = 1;
                spans.emplace_back(first, at);
                spans.emplace_back(at, last);
            }
            std::vector<Point2d> result;
            for (std::size_t i = 0; i < points.size(); ++i) {
                if (kept[i]) {
                    result.push_back(points[i]);
                }
            }
            return result;
        }

        /// `guide` without its wobbles: straight on as far as that is hardly more than `most` off it, with nothing in between to have gone round.
        /// It bends only by as much as it is further off, so that a bend comes on bit by bit, not all at once; but all the way round what it goes
        /// round. What is done of it hardly changes when more is added to its end.
        std::vector<Point2d> straightened(const std::vector<Point2d>& guide, const TrackField& field, double most, double small) {
            std::vector<Point2d> result{guide.front()};
            // The place in the guide of the last bend, and where that would be if it were eased.
            std::size_t first = 0;
            std::optional<Point2d> eased;
            // Eases the last bend, now that what comes next is known, if nothing is in the way of that.
            const auto ease = [&](const Point2d& next) {
                if (!eased) {
                    return;
                }
                const Point2d before = result[result.size() - 2], bend = result.back();
                if (!field.isAnythingRounded({before, bend, *eased}, small) && !field.isAnythingRounded({*eased, bend, next}, small)) {
                    result.back() = *eased;
                }
                eased.reset();
            };
            for (std::size_t last = 2; last < guide.size(); ++last) {
                std::size_t furthest = first + 1;
                double off = 0;
                for (std::size_t i = first + 1; i < last; ++i) {
                    if (const double each = distance(guide[i], guide[first], guide[last]); each > off) {
                        off = each;
                        furthest = i;
                    }
                }
                const auto from = guide.begin() + static_cast<std::ptrdiff_t>(first), to = guide.begin() + static_cast<std::ptrdiff_t>(last) + 1;
                const bool isRound = field.isAnythingRounded({from, to}, small);
                if (off <= most && !isRound) {
                    continue;
                }
                ease(guide[furthest]);
                result.push_back(guide[furthest]);
                if (!isRound) {
                    const Point2d on = guide[first] + (guide[last] - guide[first]) * nearestPart(guide[furthest], guide[first], guide[last]);
                    eased = guide[furthest] + (on - guide[furthest]) * (most / off);
                }
                first = furthest;
                last = first + 1;
            }
            ease(guide.back());
            result.push_back(guide.back());
            return result;
        }

        /// How far to the side of the way it came, for each of the tolerance, the pointer can go back and still take that back.
        constexpr double backtrack = 11;
        /// How far back it has to have gone, for each millimetre to the side, not to be only going round a bend.
        constexpr double returnPart = 0.5;
        /// More than any way costs that isn't stuck.
        constexpr double stuck = 1e6;
        /// How short a stretch, for each of the tolerance, is no choice of the pointer's.
        constexpr double shortStretch = 1;
        /// How many ways on, keeping less and less of the way before, are compared each time.
        constexpr int mostTries = 3;

        /// Which stretch of `path`, and where on it, the pointer has gone back to by going to `point`, if it has gone back: it can be as far as
        /// `reach` to the side.
        std::optional<std::pair<std::size_t, Point2d>> passedBack(const std::vector<Point2d>& path, const Point2d& point, double tolerance, double reach) {
            if (path.size() < 2) {
                return std::nullopt;
            }
            // How far back along the path from `point` each of its points is.
            std::vector<double> back(path.size());
            back.back() = length(point - path.back());
            for (std::size_t i = path.size() - 1; i-- > 0;) {
                back[i] = back[i + 1] + length(path[i + 1] - path[i]);
            }
            std::optional<std::pair<std::size_t, Point2d>> passed;
            double nearest = reach;
            for (std::size_t i = 1; i < path.size(); ++i) {
                const Vector2d along = path[i] - path[i - 1];
                const Point2d at = path[i - 1] + along * nearestPart(point, path[i - 1], path[i]);
                const double off = length(point - at), round = back[i] + length(path[i] - at);
                // On it again, so that all since was a loop.
                if (off <= tolerance && round > tolerance * 4) {
                    return std::pair(i, at);
                }
                // Gone back past it: the pointer is beside it, not on ahead, having come by a longer way than from there.
                if (off > nearest || along.dot(point - at) > 0.35 * off * length(along) || round - off < std::max(tolerance, off * returnPart)) {
                    continue;
                }
                nearest = off;
                passed.emplace(i, at);
            }
            return passed;
        }

        /// How many stretches of the way before are settled: all but the last two, not counting any too short to have been meant; none that the
        /// pointer has gone back past, nor the one before those; and none there is no longer room for.
        std::size_t settledFor(const TrackField& field, const TrackRequest& request) {
            const std::vector<Point2d>& before = request.previous;
            if (before.size() < 3 || length(before.front() - request.start) > same) {
                return 0;
            }
            std::size_t settled = before.size() - 1;
            for (int free = 0; settled > 0 && free < 2; --settled) {
                if (length(before[settled] - before[settled - 1]) >= request.tolerance * shortStretch) {
                    ++free;
                }
            }
            settled = std::max(settled, std::min(request.settled, before.size() - 1));
            // Further than for the guide, which the way is itself to one side of.
            if (const auto passed = passedBack(before, request.end, request.tolerance, request.tolerance * backtrack * 1.3)) {
                settled = std::min(settled, passed->first - 1);
            }
            for (std::size_t i = 1; i < settled; ++i) {
                if (!field.isClear(before[i - 1], before[i], request.half)) {
                    return i - 1;
                }
            }
            return settled;
        }

        /// Which stretch of `start` it is, but for its last, that `points`, which goes on from its end, comes within `apart` of; nought for none.
        std::size_t meets(const std::vector<Point2d>& start, const std::vector<Point2d>& points, double apart) {
            for (std::size_t i = 1; i < start.size(); ++i) {
                // The one it goes on from is next to it at that corner.
                for (std::size_t j = i + 1 == start.size() ? 2 : 1; j < points.size(); ++j) {
                    if (distance(start[i - 1], start[i], points[j - 1], points[j]) < apart) {
                        return i;
                    }
                }
            }
            return 0;
        }

        /// The eight ways a track goes, a grid step each, in order round.
        constexpr std::array<std::pair<int, int>, 8> eightWays{{{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}}};

        /// Finds one route: along a grid from its start, and then with what corners of that can be done without taken out.
        class Router {
        public:
            /// With `whole`, this is for the rest of a way whose start is kept: it goes straight on by its heading before it turns, and goes by the
            /// guide of all of the way, so that what it costs is just what it would as part of that.
            Router(const TrackField& field, const TrackRequest& request, const Router* whole = nullptr)
                : _field(field),
                  _request(request),
                  _keepsHeading(whole != nullptr),
                  // Fine enough for what gaps leave over, but not so fine as to take long over a long way.
                  _pitch(std::max(std::clamp(request.half, 0.05, 0.25), length(request.end - request.start) / 1500)),
                  _turnCost(std::max({4 * request.half, 0.4, turnWorth * request.tolerance})) {
                if (whole) {
                    _trail = whole->_trail;
                    _guide = whole->_guide;
                    _along = whole->_along;
                    _left = whole->_left;
                } else {
                    std::vector<Point2d> guide{request.start};
                    guide.insert(guide.end(), request.guide.begin(), request.guide.end());
                    guide.push_back(request.end);
                    _trail = simplified(guide, request.tolerance / 2);
                    _guide = straightened(_trail, field, request.tolerance * wobble, request.tolerance * smallSize);
                    _along.push_back(0);
                    _left.assign(_guide.size(), 0);
                    for (std::size_t i = 1; i < _guide.size(); ++i) {
                        _along.push_back(_along.back() + length(_guide[i] - _guide[i - 1]));
                    }
                    for (std::size_t i = _guide.size() - 1; i-- > 0;) {
                        _left[i] = _left[i + 1] + trackLength(_guide[i], _guide[i + 1]);
                    }
                }
                Point2d low = _guide[0], high = _guide[0];
                for (const Point2d& point : _guide) {
                    low = {std::min(low.x(), point.x()), std::min(low.y(), point.y())};
                    high = {std::max(high.x(), point.x()), std::max(high.y(), point.y())};
                }
                // Room to get round what is in the way.
                double margin = std::max(10.0, length(high - low) / 2);
                // Where the shortest way may be shut by another, any other as well; how far each is leads it there.
                if (request.distances && request.isQuick) {
                    margin = std::max(margin, 20.0);
                }
                _low = low - Vector2d(margin, margin);
                _high = high + Vector2d(margin, margin);
            }

            TrackRoute route() {
                const double half = _request.half;
                if (_field.room(_request.start, half) < half - same) {
                    return {{}, false, 0, true};
                }
                if (length(_request.end - _request.start) <= same) {
                    return {{_request.start}, true};
                }
                _goal = _request.end;
                bool arrives = _field.room(_goal, half) >= half - same;
                if (!arrives && !_request.isAllOrNothing) {
                    const auto beside = nearestRoom();
                    if (!beside) {
                        return {{_request.start}, false, 0, true};
                    }
                    _goal = *beside;
                }
                // Where there are any to be like, there is known to be some way.
                if (_request.isAllOrNothing && (!arrives || (_request.alike.empty() && isWayShut()))) {
                    return {{_request.start}, false, 0, true};
                }
                auto [points, gotThere] = search(_request.isQuick ? quickHurry : 1, _request.isHasty   ? hastyStates
                                                                                    : canHurry()       ? fewStates
                                                                                    : _request.isQuick ? quickStates
                                                                                                       : mostStates);
                if (!gotThere && _wasCutShort && canHurry()) {
                    return {std::move(points), false, 0, true};
                }
                if (!gotThere && _wasCutShort && !_request.isQuick) {
                    // Too far for that: by the wider gaps, else any way.
                    const double fine = _pitch;
                    auto far = again(fine * coarser, 1.1);
                    if (!far.second) {
                        far = again(fine, usualHurry);
                    }
                    // Whichever got nearer.
                    if (far.second || length(far.first.back() - _goal) < length(points.back() - _goal)) {
                        std::tie(points, gotThere) = std::move(far);
                    }
                }
                if (points.size() > 1) {
                    improve(points);
                }
                if (hasPrevious()) {
                    keepTo(points, gotThere);
                }
                return {std::move(points), arrives && gotThere, 0, !gotThere};
            }

            /// Whether, once it takes long, any way there will do: how far it is from everywhere is known, for looking for one as for one of many.
            bool canHurry() const { return _request.isAllOrNothing && _request.distances; }

            /// How far it is to the end from everywhere that a way may go, round all that is there.
            TrackDistances distances() const { return TrackDistances(_field, _request.end, _request.half, _low, _high, _request.isSquare); }

            /// Whether it was given up for having taken long.
            bool wasCutShort() const { return _wasCutShort; }

            /// Whether it surely doesn't arrive.
            bool isShutIn() const {
                const double half = _request.half, least = half - same;
                return _field.room(_request.start, half) < least ||
                       (length(_request.end - _request.start) > same && (_field.room(_request.end, half) < least || isWayShut()));
            }

            /// What all of `points` costs.
            double costOf(const std::vector<Point2d>& points) const {
                double cost = turns(points);
                for (std::size_t i = 1; i < points.size(); ++i) {
                    cost += runCost(points[i - 1], points[i]);
                }
                return cost;
            }

            /// No more than what going on from `point` costs.
            double leastCost(const Point2d& point) const { return trackLength(point, _request.end); }

            /// What it is worth not to change as many as `count` stretches that are settled: more for each, the further back it is.
            double changingCost(std::size_t count) const { return _turnCost * settledCost * static_cast<double>(count * (count + 1)) / 2; }

        private:
            std::pair<std::vector<Point2d>, bool> again(double pitch, double hurry) {
                _pitch = pitch;
                _tiles.clear();
                _nearTiles.clear();
                _lastTile = nullptr;
                return search(hurry, mostStates);
            }

            /// Where on the guide a place is nearest: how far along, and how far off; and how far from where a track might go for one of the
            /// guide's stretches: anywhere between the two ways along it with one corner, as few stretches are at 45 degrees.
            struct Beside {
                double along = 0, off = 0, stray = infinite, left = 0;
                /// How far it is from where the pointer itself went, wobbles and all.
                double aside = 0;
                /// How much of a change from the way before it is to go there, from 0 to 1, when that is kept to.
                double change = 0;
                Point2d at;
                /// Which of the eight ways each of the tracks beside it goes about there, a bit for each; all for none.
                std::array<std::uint8_t, 2> likely = {0xff, 0xff};
            };

            struct Cell {
                float room = std::numeric_limits<float>::quiet_NaN();
                Beside beside;
            };

            /// A place come to one of the eight ways.
            struct State {
                float cost = std::numeric_limits<float>::infinity();
                /// Which way the place before was come to, or startWay for the first; and whether this is done with.
                std::int8_t before = 0;
                bool isDone = false;
            };

            static constexpr std::int8_t startWay = 8;
            static constexpr std::uint32_t goesOn = std::numeric_limits<std::uint32_t>::max();
            static constexpr int tileSide = 16;

            struct Tile {
                std::array<Cell, tileSide * tileSide> cells;
                std::array<std::array<State, 8>, tileSide * tileSide> states;
            };

            struct Node {
                int x = 0, y = 0;
                std::int8_t way = 0;
            };

            struct Waiting {
                double least;
                double cost;
                Node node;
                /// For one that goes on from `node` to the goal, which of `corners` is on the way; else goesOn. Small, as many are moved each time one is taken.
                std::uint32_t last;

                bool operator<(const Waiting& other) const { return least > other.least; }
            };

            /// How much further, for each millimetre, something far off the guide is as good as; and for each millimetre of the guide's way round
            /// that is cut off.
            static constexpr double mostStray = 3, skip = 2;
            /// All for each of the tolerance: how much further a way with a corner less is as good as; how far off straight the pointer's wobbles
            /// go; how big something is that it goes round only if it doesn't go over it; how far off the guide is as good as on it; and how much
            /// further off than that costs as much again.
            static constexpr double turnWorth = 1.5, wobble = 2.4, smallSize = 2, strayFree = 1.2, straying = 0.5;
            /// Of the ways with as few corners, the best is the one that goes as the pointer did: along and then on a slant isn't as good as on a
            /// slant and then along, if that is how it went. How far off where it went, for each of the tolerance, is as good as on it; how much
            /// further each millimetre is as good as, by the square of how many times the tolerance it is further off, so that a wobble
            /// isn't worth a corner but a bend is; and the most times that counts.
            static constexpr double besideFree = 0.75, asideCost = 0.1, mostAside = 6;
            /// The most that comes to at right angles, where nothing goes along a slant but steps: enough only to choose the side of one corner.
            static constexpr double squareAside = 0.02;
            /// How many corners' worth the first stretch back that is settled takes to change; the next takes twice that, and so on.
            static constexpr double settledCost = 10;
            /// How much further, for each millimetre that isn't where it was, another way is as good as; and the most that comes to, in
            /// corners. More is steadier, but keeps more corners that could be done without.
            static constexpr double differenceCost = 0.4, mostChange = 4;
            /// How many places each search looks at before going with the best so far.
            static constexpr std::size_t mostStates = 150000, quickStates = 120000, fewStates = 10000, hastyStates = 4000;
            /// How much coarser a grid a way too far for the fine one is looked for on; and by how much what is left is overrated to find any
            /// good way sooner, rather than the best.
            static constexpr double coarser = 3, usualHurry = 1.5, quickHurry = 1.3;
            /// How much further each millimetre that isn't close by anything is as good as, for one of many.
            static constexpr double apartCost = 0.05;
            /// How much further each millimetre that doesn't go the way that those beside it do is as good as; and how much further off than the nearest, and for
            /// each millimetre of that, a stretch of theirs may be and still be as good as beside it, as they don't all turn in the same place.
            static constexpr double unlikeCost = 1, likeSlack = 0.5, likePart = 0.3;

            const TrackField& _field;
            const TrackRequest& _request;
            const bool _keepsHeading;
            double _pitch;
            const double _turnCost;
            /// Where the pointer went, and that without its wobbles.
            std::vector<Point2d> _trail, _guide;
            /// How far along the guide each of its points is.
            std::vector<double> _along;
            /// How long a track from each of them to the end is, that goes by those between.
            std::vector<double> _left;
            Point2d _low, _high, _goal;
            static constexpr std::int64_t nearby = 64;
            std::vector<std::unique_ptr<Tile>> _nearTiles;
            std::unordered_map<std::int64_t, std::unique_ptr<Tile>> _tiles;
            std::int64_t _lastKey = 0;
            Tile* _lastTile = nullptr;
            /// Whether what is found is to be kept to the way before.
            bool _keeps = false;
            /// Whether the last search stopped with places still to look at.
            bool _wasCutShort = false;

            Point2d place(int x, int y) const { return _request.start + Vector2d(x * _pitch, y * _pitch); }

            std::pair<Tile*, std::size_t> tile(int x, int y) {
                // Rounding down, whichever side of the start.
                const std::int64_t column = x >> 4, row = y >> 4, key = (column << 32) ^ (row & 0xffffffff);
                if (!_lastTile || key != _lastKey) {
                    // Most are near the start, and found by where they are.
                    const bool isNear = column >= -nearby && column < nearby && row >= -nearby && row < nearby;
                    if (isNear && _nearTiles.empty()) {
                        _nearTiles.resize(nearby * nearby * 4);
                    }
                    auto& found = isNear ? _nearTiles[static_cast<std::size_t>((row + nearby) * nearby * 2 + column + nearby)] : _tiles[key];
                    if (!found) {
                        found = std::make_unique<Tile>();
                    }
                    _lastTile = found.get();
                    _lastKey = key;
                }
                return {_lastTile, static_cast<std::size_t>((y & 15) * tileSide + (x & 15))};
            }

            const Cell& cell(int x, int y) {
                const auto [held, index] = tile(x, y);
                Cell& cell = held->cells[index];
                if (std::isnan(cell.room)) {
                    const Point2d at = place(x, y);
                    const bool isOut = at.x() < _low.x() || at.y() < _low.y() || at.x() > _high.x() || at.y() > _high.y();
                    // Room enough that a step from there is clear needn't be known better.
                    cell.room = isOut ? -1 : static_cast<float>(_field.room(at, _request.half + _pitch * 1.5));
                    cell.beside = beside(at);
                }
                return cell;
            }

            State& state(const Node& node) {
                const auto [held, index] = tile(node.x, node.y);
                return held->states[index][static_cast<std::size_t>(node.way)];
            }

            Beside beside(const Point2d& point) const {
                Beside best{0, length(point - _guide[0]), infinite, _left[0], length(point - _trail[0]), _keeps ? changeAt(point) : 0, _guide[0]};
                for (std::size_t i = 1; i < _guide.size(); ++i) {
                    const double part = nearestPart(point, _guide[i - 1], _guide[i]);
                    const Point2d at = _guide[i - 1] + (_guide[i] - _guide[i - 1]) * part;
                    if (const double off = length(point - at); off < best.off) {
                        best.along = _along[i - 1] + (_along[i] - _along[i - 1]) * part;
                        best.off = off;
                        best.left = _left[i] + (_left[i - 1] - _left[i]) * (1 - part);
                        best.at = at;
                    }
                    best.stray = std::min(best.stray, strayFrom(point, _guide[i - 1], _guide[i]));
                }
                for (std::size_t i = 1; i < _trail.size(); ++i) {
                    best.aside = std::min(best.aside, distance(point, _trail[i - 1], _trail[i]));
                }
                for (std::size_t n = 0; n < std::min(best.likely.size(), _request.alike.size()); ++n) {
                    best.likely[n] = likelyAt(point, _request.alike[n]);
                }
                return best;
            }

            /// Which of the eight ways `track` goes where it is about as near to `point` as anywhere, a bit for each.
            static std::uint8_t likelyAt(const Point2d& point, const std::vector<Point2d>& track) {
                double nearest = infinite;
                for (std::size_t i = 1; i < track.size(); ++i) {
                    nearest = std::min(nearest, distance(point, track[i - 1], track[i]));
                }
                std::uint8_t ways = 0;
                for (std::size_t i = 1; i < track.size(); ++i) {
                    if (distance(point, track[i - 1], track[i]) <= nearest * (1 + likePart) + likeSlack) {
                        ways |= static_cast<std::uint8_t>(1 << wayAlong(track[i] - track[i - 1]));
                    }
                }
                return ways ? ways : 0xff;
            }

            /// Which of the eight ways is nearest to `along`.
            static int wayAlong(const Vector2d& along) {
                return static_cast<int>(std::lround(std::atan2(along.y(), along.x()) / (std::numbers::pi / 4)) + 8) % 8;
            }

            /// How much further going `way` there is as good as, for each millimetre, for not being the way that those beside it go.
            double unlikeness(const Beside& beside, int way) const {
                const std::size_t count = std::min(beside.likely.size(), _request.alike.size());
                double unlike = 0;
                for (std::size_t n = 0; n < count; ++n) {
                    unlike += beside.likely[n] >> way & 1 ? 0 : unlikeCost / static_cast<double>(count);
                }
                return unlike;
            }

            /// How far `point` is from the parallelogram that the two ways from `a` to `b` with one corner go round.
            double strayFrom(const Point2d& point, const Point2d& a, const Point2d& b) const {
                const auto both = corners(a, b);
                if (both[0] == both[1]) {
                    return distance(point, a, b);
                }
                const double sides[] = {
                    cross(both[0] - a, point - a), cross(b - both[0], point - both[0]), cross(both[1] - b, point - b), cross(a - both[1], point - both[1])};
                const auto [least, most] = std::ranges::minmax(sides);
                if (least >= 0 || most <= 0) {
                    return 0;
                }
                return std::min({distance(point, a, both[0]), distance(point, both[0], b), distance(point, b, both[1]), distance(point, both[1], a)});
            }

            /// How much further a place is as good as, for each millimetre there.
            double strayCost(const Beside& beside) const {
                // There is nowhere that one of many was meant to go but its end.
                if (_request.isQuick) {
                    return 0;
                }
                // At right angles, the corner of the way with fewest is a long way off a slant.
                const double off = beside.stray + (_request.isSquare ? 0 : beside.off * 0.1);
                const double aside = std::clamp(beside.aside / _request.tolerance - besideFree, 0.0, mostAside);
                return std::min(std::max(0.0, off - _request.tolerance * strayFree) / (_request.tolerance * straying), mostStray) +
                       (_request.isSquare ? std::min(aside * aside * asideCost, squareAside) : aside * aside * asideCost);
            }

            /// What going `far`, from beside one place of the guide to beside another, costs.
            double stepCost(double far, const Beside& from, const Beside& to) const {
                // Cutting a corner is no way round cut off.
                const double skipped = std::max(0.0, std::abs(to.along - from.along) - 1.5 * length(to.at - from.at) - _request.tolerance / 4);
                return far * (1 + (strayCost(from) + strayCost(to) + (from.change + to.change) * differenceCost) / 2) + skip * skipped;
            }

            /// The same of all of ab.
            double runCost(const Point2d& a, const Point2d& b) const {
                const double far = length(b - a);
                const int steps = std::max(1, static_cast<int>(std::ceil(far / (_pitch * 2))));
                double cost = 0;
                const int way = _request.alike.empty() || far <= same ? 0 : wayAlong(b - a);
                Beside from = beside(a);
                for (int i = 1; i <= steps; ++i) {
                    const Beside to = beside(a + (b - a) * (static_cast<double>(i) / steps));
                    cost += stepCost(far / steps, from, to) + far / steps * unlikeness(to, way);
                    from = to;
                }
                return cost;
            }

            /// What turning from going along `a` to going along `b` costs: nothing if either is no way at all, and more than anything for back
            /// on itself.
            double turnCost(const Vector2d& a, const Vector2d& b) const {
                const double both = length(a) * length(b);
                if (both <= same * same) {
                    return 0;
                }
                const double cosine = a.dot(b) / both;
                // At right angles there is no other way to turn.
                return cosine > 0.999 ? 0 : cosine > 0.7 ? _turnCost : cosine > -0.001 ? _turnCost * (_request.isSquare ? 1 : 2.2) : infinite;
            }

            /// The same of setting off along `way`.
            double startCost(const Vector2d& way) const {
                const Vector2d heading = _request.heading.value_or(Vector2d(0, 0));
                const double cost = turnCost(heading, way);
                return _keepsHeading && length(way) > same && cost > 0 ? infinite : cost;
            }

            /// No more than what is left costs, or hardly: the way there, or round by the guide.
            double leastLeft(const Point2d& at, const Beside& beside) const {
                if (_request.isQuick) {
                    return std::max(trackLength(at, _goal), _request.distances ? _request.distances->from(at) : 0);
                }
                // As far as that is from one place on a coarser grid to another.
                constexpr double rounding = 0.4;
                const double round = _request.distances ? _request.distances->from(at) - rounding : 0;
                return std::max({trackLength(at, _goal), 0.95 * beside.left - 2 * beside.off, round});
            }

            /// How long a track from `a` to `b` is at the least, going only the eight ways, or the four.
            double trackLength(const Point2d& a, const Point2d& b) const {
                const double dx = std::abs(b.x() - a.x()), dy = std::abs(b.y() - a.y());
                if (_request.isSquare) {
                    return dx + dy;
                }
                return std::max(dx, dy) + (std::numbers::sqrt2 - 1) * std::min(dx, dy);
            }

            /// Whether there is surely no way at all from the start to the goal: what can be got to from one of them, by gaps a little too narrow too, doesn't
            /// have the other in it. Looked for from both at once, each towards the other, it is known as soon as all round the more shut in of them has been.
            bool isWayShut() const {
                // Finer than for how far it is, so that less of what is too narrow counts. Anywhere with room is no further from a place on it than half across.
                const double step = std::min(gridStep, std::max(_request.half, 0.05)), least = _request.half - step * std::numbers::sqrt2 / 2 - same;
                const int columns = static_cast<int>(std::ceil((_high.x() - _low.x()) / step)) + 2,
                          rows = static_cast<int>(std::ceil((_high.y() - _low.y()) / step)) + 2;
                const auto nearest = [&](const Point2d& point) {
                    return std::pair(static_cast<int>(std::lround((point.x() - _low.x()) / step)),
                                     static_cast<int>(std::lround((point.y() - _low.y()) / step)));
                };
                const std::array<std::pair<int, int>, 2> ends = {nearest(_request.start), nearest(_request.end)};
                // From which end each place has been come to, or that there is no room there.
                constexpr std::int8_t unknown = -1, shut = 2;
                std::vector<std::int8_t> from(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows), unknown);
                const auto at = [&](int x, int y) -> std::int8_t& {
                    return from[static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(x)];
                };
                std::array<std::priority_queue<std::pair<int, std::pair<int, int>>>, 2> waiting;
                for (std::size_t end = 0; end < 2; ++end) {
                    std::int8_t& own = at(ends[end].first, ends[end].second);
                    if (own != unknown) {
                        return false;
                    }
                    own = static_cast<std::int8_t>(end);
                    waiting[end].push({0, ends[end]});
                }
                for (std::size_t end = 0;; end = 1 - end) {
                    if (waiting[end].empty()) {
                        return true;
                    }
                    const auto [x, y] = waiting[end].top().second;
                    waiting[end].pop();
                    for (const auto& [dx, dy] : eightWays) {
                        const int i = x + dx, j = y + dy;
                        if (i < 0 || j < 0 || i >= columns || j >= rows) {
                            continue;
                        }
                        std::int8_t& own = at(i, j);
                        if (own == static_cast<std::int8_t>(1 - end)) {
                            return false;
                        }
                        if (own != unknown) {
                            continue;
                        }
                        if (_field.room(_low + Vector2d(i * step, j * step), _request.half) < least) {
                            own = shut;
                            continue;
                        }
                        own = static_cast<std::int8_t>(end);
                        const auto& [toX, toY] = ends[1 - end];
                        waiting[end].push({-std::max(std::abs(toX - i), std::abs(toY - j)), {i, j}});
                    }
                }
            }

            /// The place on the grid with room for the track that is nearest the end asked for.
            std::optional<Point2d> nearestRoom() {
                const Vector2d to = _request.end - _request.start;
                const int x = static_cast<int>(std::lround(to.x() / _pitch)), y = static_cast<int>(std::lround(to.y() / _pitch));
                std::optional<Point2d> best;
                double nearest = infinite;
                for (int ring = 0; ring * _pitch <= std::min(nearest, 10.0); ++ring) {
                    const auto look = [&](int i, int j) {
                        const Point2d at = place(i, j);
                        // On the same side of what is in the way as before, unless another is clearly nearer.
                        const double away = length(at - _request.end) + (hasPrevious() ? length(at - _request.previous.back()) * 0.4 : 0);
                        if (away >= nearest || cell(i, j).room < _request.half) {
                            return;
                        }
                        nearest = away;
                        best = at;
                    };
                    for (int i = -ring; i <= ring; ++i) {
                        look(x + i, y - ring);
                        look(x + i, y + ring);
                        look(x - ring, y + i);
                        look(x + ring, y + i);
                    }
                }
                return best;
            }

            /// The two ways from `a` to `b` with one corner, at 45 degrees, or square; that is `b` when they are in line.
            std::array<Point2d, 2> corners(const Point2d& a, const Point2d& b) const {
                const double dx = b.x() - a.x(), dy = b.y() - a.y(), both = std::min(std::abs(dx), std::abs(dy));
                if (_request.isSquare) {
                    if (both <= same) {
                        return {b, b};
                    }
                    return {Point2d(b.x(), a.y()), Point2d(a.x(), b.y())};
                }
                if (both <= same || std::abs(std::abs(dx) - std::abs(dy)) <= same) {
                    return {b, b};
                }
                const Vector2d slant(std::copysign(both, dx), std::copysign(both, dy));
                return {a + slant, b - slant};
            }

            /// Whether to look for a way from `at` straight to the goal: when that is near, or nearly in line with a way out from it, as between
            /// pads near together only what is exactly in line gets through.
            bool isByGoal(const Point2d& at) const {
                const double dx = std::abs(_goal.x() - at.x()), dy = std::abs(_goal.y() - at.y()), far = std::max(dx, dy);
                return far <= _pitch * 10 || (far <= 5 && (std::min(dx, dy) <= _pitch || std::abs(dx - dy) <= _pitch));
            }

            std::pair<std::vector<Point2d>, bool> search(double hurry, std::size_t most) {
                std::vector<Waiting> held;
                held.reserve(1 << 14);
                std::priority_queue<Waiting> waiting(std::less<Waiting>(), std::move(held));
                std::vector<Point2d> lasts;
                const Vector2d heading = _request.heading.value_or(Vector2d(0, 0));
                const auto wayOf = [](std::int8_t way) {
                    const auto& [dx, dy] = eightWays[static_cast<std::size_t>(way)];
                    return Vector2d(dx, dy);
                };

                const auto finish = [&](const Node& node, const Point2d& at, double cost, const Vector2d& arriving) {
                    if (!isByGoal(at)) {
                        return;
                    }
                    const auto both = corners(at, _goal);
                    for (std::size_t i = 0; i < 2; ++i) {
                        const Point2d& corner = both[i];
                        if (i == 1 && corner == both[0]) {
                            break;
                        }
                        if (length(_goal - at) > same) {
                            const double more =
                                (node.way == startWay ? startCost(corner - at) : turnCost(arriving, corner - at)) + turnCost(corner - at, _goal - corner);
                            if (std::isinf(more) || !_field.isClear(at, corner, _request.half) || !_field.isClear(corner, _goal, _request.half)) {
                                continue;
                            }
                            const double all = cost + more + runCost(at, corner) + runCost(corner, _goal);
                            lasts.push_back(corner);
                            waiting.push({all, all, node, static_cast<std::uint32_t>(lasts.size() - 1)});
                        } else {
                            lasts.push_back(_goal);
                            waiting.push({cost, cost, node, static_cast<std::uint32_t>(lasts.size() - 1)});
                        }
                    }
                };

                // What it costs to turn from each way to each, and to set off along it.
                std::array<std::array<double, 8>, 9> turning;
                for (std::int8_t to = 0; to < 8; ++to) {
                    for (std::int8_t from = 0; from < 8; ++from) {
                        turning[static_cast<std::size_t>(from)][static_cast<std::size_t>(to)] = turnCost(wayOf(from), wayOf(to));
                    }
                    turning[startWay][static_cast<std::size_t>(to)] = startCost(wayOf(to));
                }

                // Out from the start, which has nothing before it.
                finish({0, 0, startWay}, _request.start, 0, heading);
                const auto step = [&](const Node& from, const Cell& cellFrom, double cost) {
                    const Point2d at = place(from.x, from.y);
                    // Every other way is along an axis.
                    for (std::int8_t way = 0; way < 8; way = static_cast<std::int8_t>(way + (_request.isSquare ? 2 : 1))) {
                        const double turn = turning[static_cast<std::size_t>(from.way)][static_cast<std::size_t>(way)];
                        if (std::isinf(turn)) {
                            continue;
                        }
                        const auto& [dx, dy] = eightWays[static_cast<std::size_t>(way)];
                        const Node to{from.x + dx, from.y + dy, way};
                        const Cell& cellTo = cell(to.x, to.y);
                        if (cellTo.room < _request.half - same) {
                            continue;
                        }
                        const double far = _pitch * (way % 2 ? std::numbers::sqrt2 : 1);
                        // With that much room at one end there is enough all the way.
                        if (std::max(cellTo.room, cellFrom.room) < _request.half + far && !_field.isClear(at, place(to.x, to.y), _request.half)) {
                            continue;
                        }
                        // One of many leaves what room there is to the others: it goes close by something, where that is as short.
                        const double apart = _request.isQuick && cellTo.room > _request.half + _pitch ? far * apartCost : 0;
                        const double all = cost + turn + stepCost(far, cellFrom.beside, cellTo.beside) + far * unlikeness(cellTo.beside, way) + apart;
                        const double left = leastLeft(place(to.x, to.y), cellTo.beside);
                        if (std::isinf(left)) {
                            continue;
                        }
                        State& found = state(to);
                        if (found.isDone || all >= found.cost - 1e-5) {
                            continue;
                        }
                        found.cost = static_cast<float>(all);
                        found.before = from.way;
                        waiting.push({all + hurry * left, all, to, goesOn});
                    }
                };
                step({0, 0, startWay}, cell(0, 0), 0);

                std::size_t looked = 0;
                Node nearest{0, 0, startWay};
                double least = length(_goal - _request.start);
                while (!waiting.empty() && looked < most) {
                    const Waiting next = waiting.top();
                    waiting.pop();
                    if (next.last != goesOn) {
                        std::vector<Point2d> points = pathTo(next.node);
                        points.push_back(lasts[next.last]);
                        points.push_back(_goal);
                        return {tidied(points), true};
                    }
                    State& own = state(next.node);
                    if (own.isDone) {
                        continue;
                    }
                    own.isDone = true;
                    ++looked;
                    const Point2d at = place(next.node.x, next.node.y);
                    if (const double away = length(_goal - at); away < least) {
                        least = away;
                        nearest = next.node;
                    }
                    const Cell& cellHere = cell(next.node.x, next.node.y);
                    const Vector2d arriving = wayOf(next.node.way);
                    finish(next.node, at, next.cost, arriving);
                    step(next.node, cellHere, next.cost);
                }
                _wasCutShort = !waiting.empty();
                return {tidied(pathTo(nearest)), false};
            }

            std::vector<Point2d> pathTo(Node node) {
                std::vector<Point2d> points;
                while (node.way != startWay) {
                    points.push_back(place(node.x, node.y));
                    const auto [dx, dy] = eightWays[static_cast<std::size_t>(node.way)];
                    node = {node.x - dx, node.y - dy, state(node).before};
                }
                points.push_back(_request.start);
                std::ranges::reverse(points);
                return points;
            }

            /// `points` without those repeated, or along a straight run.
            static std::vector<Point2d> tidied(const std::vector<Point2d>& points) {
                std::vector<Point2d> kept;
                for (const Point2d& point : points) {
                    if (!kept.empty() && length(kept.back() - point) <= same) {
                        continue;
                    }
                    if (kept.size() > 1 && distance(kept.back(), kept[kept.size() - 2], point) <= same) {
                        kept.pop_back();
                    }
                    kept.push_back(point);
                }
                return kept;
            }

            /// Goes straight, or by one corner, between any two corners where that is better: what the grid left over.
            void improve(std::vector<Point2d>& points) const {
                for (int round = 0; round < 8; ++round) {
                    std::optional<std::vector<Point2d>> better;
                    double most = 1e-6;
                    std::vector<double> runs{0};
                    for (std::size_t i = 1; i < points.size(); ++i) {
                        runs.push_back(runs.back() + runCost(points[i - 1], points[i]));
                    }
                    const double turnsNow = turns(points);
                    for (std::size_t from = 0; from + 2 < points.size(); ++from) {
                        for (std::size_t to = points.size() - 1; to > from + 1; --to) {
                            for (const Point2d& corner : corners(points[from], points[to])) {
                                std::vector<Point2d> tried(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(from) + 1);
                                tried.push_back(corner);
                                tried.insert(tried.end(), points.begin() + static_cast<std::ptrdiff_t>(to), points.end());
                                tried = tidied(tried);
                                const double saved =
                                    runs[to] - runs[from] + turnsNow - turns(tried) - runCost(points[from], corner) - runCost(corner, points[to]);
                                if (!(saved > most) || !_field.isClear(points[from], corner, _request.half) ||
                                    !_field.isClear(corner, points[to], _request.half)) {
                                    continue;
                                }
                                most = saved;
                                better = std::move(tried);
                            }
                        }
                    }
                    if (!better) {
                        return;
                    }
                    points = std::move(*better);
                }
            }

            bool hasPrevious() const { return _request.previous.size() > 1 && length(_request.previous.front() - _request.start) <= same; }

            /// How much of a change from the way before it is to go to `point`, from 0 to 1.
            double changeAt(const Point2d& point) const {
                const double most = _request.tolerance / 2;
                double off = most;
                for (std::size_t i = 1; i < _request.previous.size(); ++i) {
                    off = std::min(off, distance(point, _request.previous[i - 1], _request.previous[i]));
                }
                return off / most;
            }

            /// What it is worth not to have `points` in place of the way before: more, up to a limit, the more of it is elsewhere, and the further.
            double changeCost(const std::vector<Point2d>& points) const {
                double changed = 0;
                for (std::size_t i = 1; i < points.size(); ++i) {
                    const Vector2d along = points[i] - points[i - 1];
                    const int steps = std::max(1, static_cast<int>(std::ceil(length(along) * 2 / _request.tolerance)));
                    for (int step = 0; step < steps; ++step) {
                        changed += length(along) / steps * changeAt(points[i - 1] + along * ((step + 0.5) / steps));
                    }
                }
                const double most = _turnCost * mostChange;
                // Levelling off, not cut off, so that of two that are both much changed the less changed is still the better.
                return most * changed * differenceCost / (most + changed * differenceCost);
            }

            /// Has `points`, which `gotThere` or didn't, be as near the way before as is worth it.
            void keepTo(std::vector<Point2d>& points, bool& gotThere) {
                if (auto kept = keptTo(points, gotThere)) {
                    points = std::move(*kept);
                    gotThere = true;
                    return;
                }
                // It is good enough itself, unless it is much changed for want of a simple way on.
                const double change = changeCost(points);
                if (gotThere && change <= _turnCost) {
                    return;
                }
                _keeps = true;
                auto [near, nearGotThere] = again(_pitch, 1);
                if (near.size() > 1) {
                    improve(near);
                }
                _keeps = false;
                const bool isAsNear = nearGotThere || (!gotThere && length(near.back() - _goal) <= length(points.back() - _goal) + _request.tolerance / 2);
                if (!isAsNear || (gotThere && costOf(near) + changeCost(near) >= costOf(points) + change)) {
                    return;
                }
                points = std::move(near);
                gotThere = nearGotThere;
            }

            /// The way before, going on from one of its corners to the goal, if that is as good as `found`, which `gotThere` or didn't, given that
            /// it hardly changes. Without this, of two ways that cost about the same now one would be found and now the other as the pointer moves.
            std::optional<std::vector<Point2d>> keptTo(const std::vector<Point2d>& found, bool gotThere) const {
                const std::vector<Point2d>& before = _request.previous;
                std::optional<std::vector<Point2d>> best;
                double least = gotThere ? costOf(found) + changeCost(found) : infinite;
                std::vector<Point2d> kept;
                for (const Point2d& from : before) {
                    if (!kept.empty() && !_field.isClear(kept.back(), from, _request.half)) {
                        break;
                    }
                    kept.push_back(from);
                    for (const Point2d& corner : corners(from, _goal)) {
                        std::vector<Point2d> tried = kept;
                        tried.push_back(corner);
                        tried.push_back(_goal);
                        tried = tidied(tried);
                        if (tried.size() < 2) {
                            continue;
                        }
                        const double cost = costOf(tried) + changeCost(tried);
                        if (cost >= least || !_field.isClear(from, corner, _request.half) || !_field.isClear(corner, _goal, _request.half)) {
                            continue;
                        }
                        least = cost;
                        best = std::move(tried);
                    }
                }
                return best;
            }

            double turns(const std::vector<Point2d>& points) const {
                double cost = points.size() > 1 ? startCost(points[1] - points[0]) : 0;
                for (std::size_t i = 2; i < points.size(); ++i) {
                    cost += turnCost(points[i - 1] - points[i - 2], points[i] - points[i - 1]);
                }
                return cost;
            }
        };

    }  // namespace

    /// How many of a row each of the next is round.
    constexpr std::size_t runLength = 8;

    detail::BoxRuns::BoxRuns(std::vector<Bounds> boxes, bool isInOrder) : _boxes(std::move(boxes)) {
        if (_boxes.empty()) {
            return;
        }
        const std::size_t count = _boxes.size();
        // One that isn't known to be anywhere could be everywhere.
        for (Bounds& each : _boxes) {
            for (std::size_t i = 0; i < 2; ++i) {
                if (std::isnan(each.low[i]) || std::isnan(each.high[i])) {
                    each = {{-infinite, -infinite}, {infinite, infinite}};
                }
            }
        }
        if (!isInOrder && count > runLength) {
            // By where their middles are along a curve that goes everywhere nearby before it goes on.
            std::array<double, 2> low{infinite, infinite}, high{-infinite, -infinite};
            const auto middle = [&](std::size_t n, std::size_t i) {
                return std::clamp(_boxes[n].low[i], -1e6, 1e6) / 2 + std::clamp(_boxes[n].high[i], -1e6, 1e6) / 2;
            };
            for (std::size_t n = 0; n < count; ++n) {
                for (std::size_t i = 0; i < 2; ++i) {
                    low[i] = std::min(low[i], middle(n, i));
                    high[i] = std::max(high[i], middle(n, i));
                }
            }
            const double size = std::max({high[0] - low[0], high[1] - low[1], 1e-9});
            const auto spread = [](std::uint64_t bits) {
                bits = (bits | bits << 16) & 0x0000ffff0000ffff;
                bits = (bits | bits << 8) & 0x00ff00ff00ff00ff;
                bits = (bits | bits << 4) & 0x0f0f0f0f0f0f0f0f;
                bits = (bits | bits << 2) & 0x3333333333333333;
                return (bits | bits << 1) & 0x5555555555555555;
            };
            std::vector<std::pair<std::uint64_t, std::size_t>> order(count);
            for (std::size_t n = 0; n < count; ++n) {
                const auto at = [&](std::size_t i) {
                    return spread(static_cast<std::uint64_t>((middle(n, i) - low[i]) / size * 0xffff));
                };
                order[n] = {at(0) | at(1) << 1, n};
            }
            std::ranges::sort(order);
            std::vector<Bounds> sorted(count);
            _indices.resize(count);
            for (std::size_t n = 0; n < count; ++n) {
                _indices[n] = order[n].second;
                sorted[n] = _boxes[order[n].second];
            }
            _boxes = std::move(sorted);
        }
        _boxes.reserve(count + count / (runLength - 1) + 8);
        _rows = {0, count};
        while (_rows.back() - _rows[_rows.size() - 2] > 1) {
            const std::size_t first = _rows[_rows.size() - 2], last = _rows.back();
            for (std::size_t start = first; start < last; start += runLength) {
                Bounds all = _boxes[start];
                for (std::size_t n = start + 1; n < std::min(start + runLength, last); ++n) {
                    for (std::size_t i = 0; i < 2; ++i) {
                        all.low[i] = std::min(all.low[i], _boxes[n].low[i]);
                        all.high[i] = std::max(all.high[i], _boxes[n].high[i]);
                    }
                }
                _boxes.push_back(all);
            }
            _rows.push_back(_boxes.size());
        }
    }

    template <class Asked>
    bool detail::BoxRuns::any(const Bounds& region, const Asked& isIt) const {
        if (_boxes.empty()) {
            return false;
        }

        struct Place {
            std::size_t row, first, last;
        };

        // At most what is left of a run waits in each row, and there are never as many rows as this.
        std::array<Place, 24> waiting;
        std::size_t count = 0;
        waiting[count++] = {_rows.size() - 2, _boxes.size() - 1, _boxes.size()};
        while (count > 0) {
            Place& at = waiting[count - 1];
            while (at.first < at.last && !overlap(_boxes[at.first], region)) {
                ++at.first;
            }
            if (at.first == at.last) {
                --count;
                continue;
            }
            const std::size_t found = at.first++;
            if (at.row == 0) {
                if (isIt(_indices.empty() ? found : _indices[found])) {
                    return true;
                }
                continue;
            }
            const std::size_t start = _rows[at.row - 1] + (found - _rows[at.row]) * runLength;
            waiting[count++] = {at.row - 1, start, std::min(start + runLength, _rows[at.row])};
        }
        return false;
    }

    namespace {

        /// Whether `point` is inside `obstacle`.
        bool isWithin(const TrackObstacle& obstacle, const Point2d& point) {
            bool isIn = false;
            for (const auto& [a, b] : obstacle.edges) {
                if ((a.y() > point.y()) != (b.y() > point.y()) && point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                    isIn = !isIn;
                }
            }
            return isIn;
        }

    }  // namespace

    TrackField::TrackField(std::vector<TrackObstacle> obstacles, std::shared_ptr<const TrackField> base)
        : _obstacles(std::move(obstacles)), _base(std::move(base)) {
        std::vector<Box> edges, boxes;
        for (const TrackObstacle& obstacle : _obstacles) {
            Point2d low(infinite, infinite), high(-infinite, -infinite);
            for (const auto& [a, b] : obstacle.edges) {
                _edges.push_back({a, b, obstacle.clearance, 0});
                edges.push_back(boxRound(a, b, obstacle.clearance));
                low = {std::min({low.x(), a.x(), b.x()}), std::min({low.y(), a.y(), b.y()})};
                high = {std::max({high.x(), a.x(), b.x()}), std::max({high.y(), a.y(), b.y()})};
            }
            const double size = std::max(high.x() - low.x(), high.y() - low.y());
            for (std::size_t i = _edges.size() - obstacle.edges.size(); i < _edges.size(); ++i) {
                _edges[i].size = size;
            }
            // One of nothing is nowhere.
            boxes.push_back(obstacle.edges.empty() || obstacle.isOpen ? Box{{1e9, 1e9}, {1e9, 1e9}} : Box{{low.x(), low.y()}, {high.x(), high.y()}});
        }
        // A few are the wires of a bus or so, whose edges are in order.
        const bool isInOrder = _obstacles.size() <= 16;
        _edgeTree = detail::BoxRuns(std::move(edges), isInOrder);
        _obstacleTree = detail::BoxRuns(std::move(boxes), isInOrder);
    }

    double TrackField::room(const Point2d& point, double most) const {
        const double own = roomBesidesBase(point, most);
        return _base && own >= 0 ? _base->room(point, own) : own;
    }

    double TrackField::roomBesidesBase(const Point2d& point, double most) const {
        const bool isInside = _obstacleTree.any(boxRound(point, point, 0), [&](std::size_t index) { return isWithin(_obstacles[index], point); });
        if (isInside) {
            return -1;
        }
        double least = most;
        (void)_edgeTree.any(boxRound(point, point, most), [&](std::size_t index) {
            const Edge& edge = _edges[index];
            // Only what is nearer than the nearest so far is worth a root.
            const double nearer = least + edge.clearance, square = squareDistance(point, edge.a, edge.b);
            if (nearer <= 0 || square < nearer * nearer) {
                least = std::min(least, std::sqrt(square) - edge.clearance);
            }
            return false;
        });
        return least;
    }

    bool TrackField::isClear(const Point2d& a, const Point2d& b, double half) const {
        if (_base && !_base->isClear(a, b, half)) {
            return false;
        }
        // A little at a time, as a box round a long way on a slant holds much that isn't near it.
        const int parts = std::max(1, static_cast<int>(std::ceil(length(b - a) / 2)));
        for (int i = 0; i < parts; ++i) {
            const Point2d from = a + (b - a) * (static_cast<double>(i) / parts), to = a + (b - a) * (static_cast<double>(i + 1) / parts);
            if (_edgeTree.any(boxRound(from, to, half), [&](std::size_t index) {
                    const Edge& edge = _edges[index];
                    return isNearer(from, to, edge.a, edge.b, edge.clearance + half - same);
                })) {
                return false;
            }
        }
        return true;
    }

    void TrackField::gather(const Point2d& low, const Point2d& high, TrackNearby& near) const {
        const Box region = boxRound(low, high, near._half);
        (void)_edgeTree.any(region, [&](std::size_t index) {
            near._edges.push_back(&_edges[index]);
            return false;
        });
        (void)_obstacleTree.any(region, [&](std::size_t index) {
            near._obstacles.push_back(&_obstacles[index]);
            return false;
        });
        if (_base) {
            _base->gather(low, high, near);
        }
    }

    void TrackNearby::gather(const std::vector<const TrackField*>& fields, std::span<const Point2d> round, double half) {
        _edges.clear();
        _obstacles.clear();
        _half = half;
        Point2d low(infinite, infinite), high(-infinite, -infinite);
        for (const Point2d& point : round) {
            low = {std::min(low.x(), point.x()), std::min(low.y(), point.y())};
            high = {std::max(high.x(), point.x()), std::max(high.y(), point.y())};
        }
        for (const TrackField* field : fields) {
            field->gather(low, high, *this);
        }
    }

    bool TrackNearby::hasRoom(const Point2d& point) const {
        return std::ranges::none_of(
                   _edges, [&](const TrackField::Edge* edge) { return std::sqrt(squareDistance(point, edge->a, edge->b)) - edge->clearance < _half - same; }) &&
               std::ranges::none_of(_obstacles, [&](const TrackObstacle* obstacle) { return isWithin(*obstacle, point); });
    }

    bool TrackNearby::isClear(const Point2d& a, const Point2d& b) const {
        return std::ranges::none_of(_edges, [&](const TrackField::Edge* edge) { return isNearer(a, b, edge->a, edge->b, edge->clearance + _half - same); });
    }

    bool TrackField::isAnythingRounded(const std::vector<Point2d>& path, double small) const {
        if (path.size() < 3) {
            return false;
        }
        if (_base && _base->isAnythingRounded(path, small)) {
            return true;
        }
        Point2d low = path[0], high = path[0];
        for (const Point2d& point : path) {
            low = {std::min(low.x(), point.x()), std::min(low.y(), point.y())};
            high = {std::max(high.x(), point.x()), std::max(high.y(), point.y())};
        }
        const auto isWithin = [&](const Point2d& point) {
            bool isIn = false;
            for (std::size_t i = 0, before = path.size() - 1; i < path.size(); before = i++) {
                const Point2d &a = path[before], &b = path[i];
                if ((a.y() > point.y()) != (b.y() > point.y()) && point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                    isIn = !isIn;
                }
            }
            return isIn;
        };
        return _obstacleTree.any(boxRound(low, high, 0), [&](std::size_t index) {
            Point2d least(infinite, infinite), most(-infinite, -infinite);
            for (const auto& [a, b] : _obstacles[index].edges) {
                least = {std::min({least.x(), a.x(), b.x()}), std::min({least.y(), a.y(), b.y()})};
                most = {std::max({most.x(), a.x(), b.x()}), std::max({most.y(), a.y(), b.y()})};
            }
            const double size = std::max(most.x() - least.x(), most.y() - least.y());
            const Point2d middle = least + (most - least) * 0.5;
            if (size > small || !isWithin(middle)) {
                return false;
            }
            for (std::size_t i = 1; i < path.size(); ++i) {
                if (distance(middle, path[i - 1], path[i]) < size / 2) {
                    return false;
                }
            }
            return true;
        }) || _edgeTree.any(boxRound(low, high, 0), [&](std::size_t index) {
            const Edge& edge = _edges[index];
            return edge.size > small && (isWithin(edge.a) || isWithin(edge.b));
        });
    }

    TrackDistances::TrackDistances(const TrackField& field, const Point2d& to, double half, const Point2d& low, const Point2d& high, bool isSquare,
                                   bool isExact)
        : TrackDistances([&](std::size_t, const Point2d& at) { return field.room(at, half); }, to, half, low, high, isSquare, isExact) {}

    TrackDistances::TrackDistances(const std::function<double(std::size_t, const Point2d&)>& room, const Point2d& to, double half, const Point2d& low,
                                   const Point2d& high, bool isSquare, bool isExact)
        : _low(low),
          _columns(static_cast<int>(std::ceil((high.x() - low.x()) / gridStep)) + 1),
          _rows(static_cast<int>(std::ceil((high.y() - low.y()) / gridStep)) + 1),
          _far(static_cast<std::size_t>(_columns) * static_cast<std::size_t>(_rows), std::numeric_limits<float>::infinity()) {
        // Anywhere on a finer grid with room for it is no further from one of these than this.
        const double loose = half - gridStep * std::numbers::sqrt2 / 2, least = isExact ? half : loose;
        const auto at = [&](int x, int y) {
            return static_cast<std::size_t>(y) * static_cast<std::size_t>(_columns) + static_cast<std::size_t>(x);
        };
        // Whether there is room, once that has been asked.
        std::vector<std::int8_t> isOpen(_far.size(), -1);
        const int x = static_cast<int>(std::lround((to.x() - low.x()) / gridStep)), y = static_cast<int>(std::lround((to.y() - low.y()) / gridStep));
        if (x < 0 || y < 0 || x >= _columns || y >= _rows) {
            std::ranges::fill(_far, 0.0f);
            return;
        }
        _far[at(x, y)] = 0;

        // Those come to, by how far that is: in turn, each of a little less than a step, so that none leads to another of its own turn, nor to one more than two on.
        struct Reached {
            float far;
            int x, y;
        };

        constexpr double turn = gridStep * 0.95;
        std::array<std::vector<Reached>, 4> waiting;
        waiting[0].push_back({0.0f, x, y});
        std::size_t count = 1;
        for (std::size_t now = 0; count > 0; ++now) {
            auto& some = waiting[now % waiting.size()];
            for (const Reached& each : some) {
                if (each.far > _far[at(each.x, each.y)]) {
                    continue;
                }
                for (std::size_t way = 0; way < eightWays.size(); way += isSquare ? 2 : 1) {
                    const int i = each.x + eightWays[way].first, j = each.y + eightWays[way].second;
                    if (i < 0 || j < 0 || i >= _columns || j >= _rows) {
                        continue;
                    }
                    const std::size_t index = at(i, j);
                    const auto next = static_cast<float>(each.far + gridStep * (way % 2 ? std::numbers::sqrt2 : 1));
                    if (next >= _far[index]) {
                        continue;
                    }
                    if (isOpen[index] < 0) {
                        isOpen[index] = room(index, low + Vector2d(i * gridStep, j * gridStep)) >= least - same;
                    }
                    if (!isOpen[index]) {
                        continue;
                    }
                    _far[index] = next;
                    waiting[static_cast<std::size_t>(next / turn) % waiting.size()].push_back({next, i, j});
                    ++count;
                }
            }
            count -= some.size();
            some.clear();
        }
        if (!isExact) {
            return;
        }
        // What is next to those with room may have some on the finer grid.
        const std::vector<float> known = _far;
        for (int j = 0; j < _rows; ++j) {
            for (int i = 0; i < _columns; ++i) {
                float& far = _far[at(i, j)];
                if (std::isfinite(far)) {
                    continue;
                }
                for (std::size_t way = 0; way < eightWays.size(); ++way) {
                    const int m = i + eightWays[way].first, n = j + eightWays[way].second;
                    if (m < 0 || n < 0 || m >= _columns || n >= _rows) {
                        continue;
                    }
                    far = std::min(far, static_cast<float>(known[at(m, n)] + gridStep * (way % 2 ? std::numbers::sqrt2 : 1)));
                }
                if (std::isfinite(far) && room(at(i, j), low + Vector2d(i * gridStep, j * gridStep)) < loose - same) {
                    far = std::numeric_limits<float>::infinity();
                }
            }
        }
    }

    double TrackDistances::from(const Point2d& point) const {
        const int x = static_cast<int>(std::lround((point.x() - _low.x()) / gridStep)), y = static_cast<int>(std::lround((point.y() - _low.y()) / gridStep));
        if (x < 0 || y < 0 || x >= _columns || y >= _rows) {
            return 0;
        }
        return static_cast<double>(_far[static_cast<std::size_t>(y) * static_cast<std::size_t>(_columns) + static_cast<std::size_t>(x)]);
    }

    struct TrackSurvey::Kept {
        /// How much room there is at each place of a grid, once one has been looked at; before, it isn't a number.
        struct Rooms {
            explicit Rooms(std::size_t count) : at(count) {
                for (auto& each : at) {
                    each.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_relaxed);
                }
            }

            std::vector<std::atomic<float>> at;
        };

        /// By what they are for, and where.
        using Key = std::array<double, 8>;

        struct Known {
            std::once_flag once;
            std::shared_ptr<const TrackDistances> distances;
        };

        std::mutex lock;
        std::map<Key, std::shared_ptr<Rooms>> rooms;
        std::map<Key, std::shared_ptr<Known>> known;

        std::shared_ptr<Rooms> roomsFor(double half, const Point2d& low, const Point2d& high) {
            // As TrackDistances has them.
            const auto columns = static_cast<std::size_t>(std::ceil((high.x() - low.x()) / gridStep)) + 1,
                       rows = static_cast<std::size_t>(std::ceil((high.y() - low.y()) / gridStep)) + 1;
            std::lock_guard guard(lock);
            auto& found = keptFor(rooms, {half, low.x(), low.y(), high.x(), high.y(), 0, 0, 0});
            if (!found) {
                found = std::make_shared<Rooms>(columns * rows);
            }
            return found;
        }

        /// That of `all` for `key`, with room made for it if there are many.
        template <class Value>
        static Value& keptFor(std::map<Key, Value>& all, const Key& key) {
            constexpr std::size_t most = 12;
            if (all.size() >= most && !all.contains(key)) {
                all.clear();
            }
            return all[key];
        }
    };

    TrackSurvey::TrackSurvey(std::shared_ptr<const TrackField> field) : _field(std::move(field)), _kept(std::make_unique<Kept>()) {}

    TrackSurvey::~TrackSurvey() = default;

    std::shared_ptr<const TrackDistances> TrackSurvey::distances(const Point2d& to, double half, const Point2d& low, const Point2d& high, bool isSquare) const {
        std::shared_ptr<Kept::Known> found;
        {
            std::lock_guard guard(_kept->lock);
            auto& kept = Kept::keptFor(_kept->known, {to.x(), to.y(), half, low.x(), low.y(), high.x(), high.y(), isSquare ? 1.0 : 0.0});
            if (!kept) {
                kept = std::make_shared<Kept::Known>();
            }
            found = kept;
        }
        std::call_once(found->once, [&] { found->distances = std::make_shared<const TrackDistances>(*_field, to, half, low, high, isSquare); });
        return found->distances;
    }

    TrackDistances TrackSurvey::distances(const TrackField& field, const Point2d& to, double half, const Point2d& low, const Point2d& high, bool isSquare,
                                          bool isExact) const {
        const auto rooms = _kept->roomsFor(half, low, high);
        return TrackDistances(
            [&](std::size_t index, const Point2d& at) {
                std::atomic<float>& kept = rooms->at[index];
                float room = kept.load(std::memory_order_relaxed);
                if (std::isnan(room)) {
                    room = static_cast<float>(_field->room(at, half));
                    kept.store(room, std::memory_order_relaxed);
                }
                return room < 0 ? room : field.roomBesidesBase(at, static_cast<double>(room));
            },
            to, half, low, high, isSquare, isExact);
    }

    namespace {

        /// The way that sets off along `request.tangent`: as far as it takes to go straight to the end from there, or if that isn't clear, as far as is
        /// best for going round what is in the way.
        TrackRoute routeAlongTangent(const TrackField& field, const TrackRequest& request) {
            const Point2d& start = request.start;
            const Vector2d to = request.end - start, tangent = *request.tangent * (1 / length(*request.tangent));
            const double half = request.half, across = cross(tangent, to), far = length(to);
            if (field.room(start, half) < half - same) {
                return {{}, false, 0, true};
            }
            if (far <= same) {
                return {{start}, true};
            }
            const bool hasRoom = field.room(request.end, half) >= half - same;
            if (std::abs(across) <= same * 2 && tangent.dot(to) > 0 && hasRoom && field.isClear(start, request.end, half)) {
                return {{start, request.end}, true};
            }

            // Where on it each way to the end leaves it, that doesn't turn back.
            std::vector<double> turns;
            std::optional<std::pair<double, Point2d>> best;
            for (std::size_t way = 0; way < eightWays.size(); way += request.isSquare ? 2 : 1) {
                const Vector2d on = Vector2d(eightWays[way].first, eightWays[way].second) * (way % 2 ? std::numbers::sqrt2 / 2 : 1);
                const double turn = cross(tangent, on);
                if (std::abs(turn) < 1e-6 || tangent.dot(on) < -1e-6) {
                    continue;
                }
                // Along the tangent by `along`, and then this way by `rest`.
                const double along = cross(to, on) / turn, rest = across / turn;
                if (along <= same || rest <= same) {
                    continue;
                }
                turns.push_back(along);
                const Point2d corner = start + tangent * along;
                if (best && along + rest >= best->first) {
                    continue;
                }
                if (hasRoom && field.isClear(start, corner, half) && field.isClear(corner, request.end, half)) {
                    best = {along + rest, corner};
                }
            }
            if (best) {
                return {{start, best->second, request.end}, true};
            }

            // How far along it there is room, no further than is of any use.
            double clear = 0;
            const double step = std::max(half, far / 200), most = std::max(far * 1.5, step * 8);
            while (clear < most && field.isClear(start + tangent * clear, start + tangent * (clear + step), half)) {
                clear += step;
            }
            if (clear <= 0) {
                return {{start}, false, 0, true};
            }
            // Enough of it to be seen for what it is.
            const double least = std::min(clear, std::max(half * 4, request.tolerance));
            std::vector<double> tried{least};
            for (const double part : {0.25, 0.5, 0.75, 1.0}) {
                tried.push_back(std::max(least, std::min(clear, far) * part));
            }
            for (const double along : turns) {
                if (along > least && along < clear) {
                    tried.push_back(along);
                }
            }
            std::ranges::sort(tried);
            TrackRoute found;
            double lowest = infinite;
            double before = -1;
            for (const double along : tried) {
                if (along - before < step / 2) {
                    continue;
                }
                before = along;
                TrackRequest rest = request;
                rest.tangent.reset();
                rest.start = start + tangent * along;
                rest.heading = tangent;
                rest.previous.clear();
                rest.settled = 0;
                TrackRoute route = routeTrack(field, rest);
                if (route.points.empty()) {
                    continue;
                }
                double cost = along + (route.arrives ? 0 : stuck + length(route.points.back() - request.end) * 10);
                for (std::size_t i = 1; i < route.points.size(); ++i) {
                    cost += length(route.points[i] - route.points[i - 1]) + std::max({4 * half, 0.4, 1.5 * request.tolerance});
                }
                if (cost >= lowest) {
                    continue;
                }
                lowest = cost;
                route.points.insert(route.points.begin(), start);
                route.settled = 0;
                found = std::move(route);
            }
            if (found.points.empty()) {
                return {{start}, false, 0, true};
            }
            return found;
        }

    }  // namespace

    TrackRoute routeTrack(const TrackField& field, const TrackRequest& request) {
        if (request.tangent && length(*request.tangent) > same) {
            return routeAlongTangent(field, request);
        }
        const std::vector<Point2d>& before = request.previous;
        const std::size_t most = settledFor(field, request);
        if (most == 0) {
            Router router(field, request);
            TrackRoute route = router.route();
            if (route.arrives || !router.canHurry() || !router.wasCutShort()) {
                return route;
            }
            // By how far it is round those of the others that are there by now too, as far off as it looks.
            TrackRequest hurried = request;
            hurried.isQuick = true;
            hurried.isAllOrNothing = false;
            const TrackDistances distances = Router(field, hurried).distances();
            if (std::isinf(distances.from(request.start))) {
                return route;
            }
            hurried.distances = &distances;
            Router quick(field, hurried);
            route = quick.route();
            if (route.arrives || request.isQuick || !quick.wasCutShort()) {
                return route;
            }
            // There may still be one, for one that is worth looking longer for.
            hurried.isQuick = false;
            return Router(field, hurried).route();
        }
        const Router whole(field, request);
        // With all that is settled kept, and then with less and less of it, for as long as that might be better by more than it is to change it.
        std::optional<TrackRoute> best;
        double least = infinite;
        int tries = 0;
        for (std::size_t kept = most;;) {
            const std::size_t given = most - kept;
            const double changing = whole.changingCost(given);
            const auto keptEnd = before.begin() + static_cast<std::ptrdiff_t>(kept > 0 ? kept : 1);
            const std::vector<Point2d> start(before.begin(), keptEnd);
            if (best && whole.costOf(start) + whole.leastCost(start.back()) + changing >= least) {
                if (kept == 0) {
                    break;
                }
                kept = kept > given + 1 ? kept - given - 1 : 0;
                continue;
            }
            if (best && !best->isStuck && ++tries >= mostTries) {
                break;
            }
            TrackRequest rest = request;
            if (kept > 0) {
                // On from the start of the last stretch that is kept, the way that goes.
                rest.start = start.back();
                rest.heading = before[kept] - before[kept - 1];
                rest.previous.assign(keptEnd - 1, before.end());
            }
            TrackRoute route = Router(field, rest, kept > 0 ? &whole : nullptr).route();
            const bool isStuck = route.isStuck;
            std::size_t met = 0;
            if (route.points.size() > 1) {
                met = meets(start, route.points, request.half * 2);
                route.points.insert(route.points.begin(), start.begin(), start.end() - 1);
                route.settled = kept;
                // Next to nothing left of the last that is kept is a change of that too, not a way to have it kept.
                const double last = kept > 0 ? length(route.points[kept] - route.points[kept - 1]) : infinite;
                const bool isStub = last < std::min(request.tolerance * shortStretch, length(before[kept > 0 ? kept : 1] - start.back()) - same);
                const double cost = whole.costOf(route.points) + (isStub ? whole.changingCost(given + 1) : changing) + (isStuck ? stuck : 0) +
                                    length(route.points.back() - request.end) * 2;
                if (met == 0 && cost < least) {
                    least = cost;
                    best = std::move(route);
                }
            }
            if (kept == 0) {
                if (!best) {
                    return route;
                }
                break;
            }
            // One less, then two less than that, and so on; or all, if there is no way on, as that takes long to find.
            kept = isStuck ? 0 : met > 0 ? met - 1 : kept > given + 1 ? kept - given - 1 : 0;
        }
        return std::move(*best);
    }

    bool isShutIn(const TrackField& field, const TrackRequest& request) {
        return Router(field, request).isShutIn();
    }

    void extendGuide(std::vector<Point2d>& path, const Point2d& point, double tolerance) {
        if (!path.empty() && length(path.back() - point) <= same) {
            return;
        }
        if (const auto passed = passedBack(path, point, tolerance, tolerance * backtrack)) {
            path.resize(passed->first);
            path.push_back(passed->second);
        }
        path.push_back(point);
    }

}  // namespace qicad::routing
