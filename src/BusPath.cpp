/// @file
/// Finding ways for the wires of a bus: where they come together, the way for all of them from there, and where they go apart again; or each by itself, where that
/// is all that there is room for.
#include "Detail/BusPath.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iterator>
#include <numbers>
#include <numeric>
#include <ranges>
#include <set>

#include "QiCad/Geometry/Parallel.hpp"

namespace qicad::routing::detail {
    namespace {

        /// How much further on than there is just room for the wires are brought together, if that doesn't do.
        constexpr double furtherOn[] = {0, 0.75, 2, 4};

        /// How much further on than what they are on they turn to come together, where they step aside for vias: past those, if that is needed.
        constexpr double pastVias[] = {0, 2, 4, 6.5};

        /// What `waysFrom` keeps what it finds by.
        std::vector<double> keyOfWays(const std::vector<Point2d>& starts, const std::vector<std::optional<Point2d>>& ends,
                                      const std::optional<Vector2d>& heading, double behind, bool square) {
            std::vector<double> key{square ? 1.0 : 0.0, behind, heading ? heading->x() : 0, heading ? heading->y() : 0};
            for (std::size_t i = 0; i < ends.size(); ++i) {
                for (const double each : {starts[i].x(), starts[i].y(), ends[i] ? ends[i]->x() : infinite, ends[i] ? ends[i]->y() : infinite}) {
                    key.push_back(each);
                }
            }
            return key;
        }

        /// Takes out of `points`, and what `curved` has for them, the last place where they go back beside where they just went, nearer to it than `width`: they then
        /// turn off, or end, where they come back to. Whether there was one that could be. Where they start and, if it `isEndKept`, end stays.
        bool foldBack(std::vector<Point2d>& points, std::vector<char>& curved, double width, bool isEndKept) {
            const auto cross = [](const Vector2d& a, const Vector2d& b) {
                return a.x() * b.y() - a.y() * b.x();
            };
            for (std::size_t i = points.size() < 5 ? 0 : points.size() - 4; i > 0; --i) {
                const Vector2d out = points[i + 1] - points[i], over = points[i + 2] - points[i + 1], back = points[i + 3] - points[i + 2];
                if (out.dot(back) > -0.999 * lengthOf(out) * lengthOf(back) || lengthOf(over) >= width) {
                    continue;
                }
                const auto at = [](auto& all, std::size_t n) {
                    return all.begin() + static_cast<std::ptrdiff_t>(n);
                };
                const bool isLast = i + 4 == points.size();
                if (lengthOf(back) > lengthOf(out)) {
                    // Past where it turned to go there: it turns the other way instead, in line with how it goes on.
                    const Vector2d before = points[i] - points[i - 1];
                    const double across = cross(before, back);
                    if (std::abs(across) < 1e-9) {
                        continue;
                    }
                    const Point2d corner = points[i - 1] + before * (cross(points[i + 2] - points[i - 1], back) / across);
                    if (before.dot(corner - points[i - 1]) <= 0 || back.dot(points[i + 3] - corner) <= 0) {
                        continue;
                    }
                    points[i] = corner;
                    points.erase(at(points, i + 1), at(points, i + 3));
                    curved.erase(at(curved, i + 1), at(curved, i + 3));
                    return true;
                }
                // Not as far back as that: it only goes less far.
                const Point2d stop = points[i] + out * (out.dot(points[i + 3] - points[i]) / out.dot(out));
                if (isLast ? isEndKept : std::abs(out.dot(points[i + 4] - points[i + 3])) > 1e-6 * lengthOf(out)) {
                    continue;
                }
                points[i + 1] = stop;
                curved[i + 1] = curved[i + 3];
                points.erase(at(points, i + 2), at(points, i + 4));
                curved.erase(at(curved, i + 2), at(curved, i + 4));
                return true;
            }
            return false;
        }

    }  // namespace

    std::pair<std::vector<Point2d>, std::vector<char>> joinedPoints(const WireRoutes& routes) {
        std::vector<Point2d> points;
        std::vector<char> curved;
        for (const WireRoutePtr& route : routes) {
            const bool round = isRound(route->corners);
            for (const Point2d& point : route->points) {
                if (!points.empty() && lengthOf(point - points.back()) <= 1e-6) {
                    curved.back() = round;
                    continue;
                }
                points.push_back(point);
                curved.push_back(round);
            }
        }
        return {std::move(points), std::move(curved)};
    }

    std::shared_ptr<WireRoute> wireAlong(CornerPath path, double width, const std::string& net, const WireRoute& last) {
        auto route = std::make_shared<WireRoute>();
        route->points = path.points;
        route->width = width;
        route->layer = last.layer;
        route->net = net;
        route->arrives = last.arrives;
        route->corners = last.corners;
        route->path = std::move(path);
        return route;
    }

    BusPath::BusPath(Wires wires)
        : _layer(std::move(wires.layer)),
          _net(std::move(wires.net)),
          _router(std::move(wires.router)),
          _board(std::move(wires.board)),
          _start(wires.start),
          _nets(std::move(wires.nets)),
          _joints(std::move(wires.joints)),
          _fields(std::move(wires.fields)),
          _lanes(std::move(wires.lanes)),
          _spine(std::move(wires.spine)),
          _isMoot(std::move(wires.isMoot)),
          _openSpine(std::move(wires.openSpine)),
          _radius(wires.radius),
          _parts(std::move(wires.parts)) {
        static std::atomic<std::uint64_t> last = 0;
        _id = ++last;
    }

    /// A way for the middle of it.
    BusPath::NewRoute BusPath::newRoute(std::vector<Point2d> points, bool arrives, std::size_t settled, WireCorners corners) const {
        auto route = std::make_shared<WireRoute>();
        route->points = std::move(points);
        route->width = width();
        route->layer = _layer;
        route->net = _net;
        route->arrives = arrives;
        route->settledCount = settled;
        route->corners = corners;
        return route;
    }

    double BusPath::width() const {
        BusLanes lanes = _lanes;
        arrange(lanes, _joints, {1, 0});
        return lanes.reach() * 2;
    }

    /// Has the wires of `end` step aside for the vias where they come together, if this is for that. Whether they can.
    bool BusPath::stepAsideAt(BusEnd& end, const BusLanes& lanes, WireCorners corners) const {
        if (_whole.empty()) {
            return true;
        }
        std::vector<CornerPath> wires;
        std::vector<std::vector<char>> wanted;
        for (const auto& fan : end.fans) {
            wires.push_back({fan, std::vector<double>(fan.size(), 0)});
            wanted.emplace_back(fan.size(), 0);
        }
        std::vector<std::size_t> order(wires.size());
        std::iota(order.begin(), order.end(), 0);
        std::ranges::sort(order, {}, [&](std::size_t i) { return lanes.offsets[i]; });
        if (!wobble(wires, wanted, lanes.half, lanes.apart, order, _whole, isSquare(corners), false)) {
            return false;
        }
        for (std::size_t i = 0; i < wires.size(); ++i) {
            end.fans[i] = std::move(wires[i].points);
        }
        return true;
    }

    /// As `gather` has them; but where they step aside for vias, first out of the side of a row clear of those, `further` on, which leaves none to step aside for.
    std::optional<BusEnd> BusPath::gatherPastVias(const std::vector<std::optional<Point2d>>& joints, const BusLanes& lanes, const Vector2d& way,
                                                  const Gathering& how, double further) const {
        if (!_whole.empty() && how.slides) {
            Gathering beside = how;
            beside.further = further;
            beside.lead = 0;
            beside.isBesideRow = true;
            if (auto end = gather(joints, lanes, way, beside, _whole, *_spine)) {
                return end;
            }
        }
        return gather(joints, lanes, way, how, clearings(), *_spine);
    }

    std::shared_ptr<const BusStart> BusPath::startGoing(const Vector2d& way, int further, double lead, WireCorners corners) {
        return startGoing(way, further, lead, {}, Gathering::Effort::whole, corners);
    }

    /// Likewise, with its lanes in `order`; or if that is empty, as what they start from is across the way it goes. `effort` is how long
    /// to look for one.
    std::shared_ptr<const BusStart> BusPath::startGoing(const Vector2d& way, int further, double lead, const std::vector<std::size_t>& order,
                                                        Gathering::Effort effort, WireCorners corners) {
        const bool isTrial = _isMoot != nullptr || !order.empty();
        const std::tuple key(order, static_cast<int>(effort), static_cast<int>(std::lround(way.x() * 100)), static_cast<int>(std::lround(way.y() * 100)),
                             static_cast<int>(corners), further, static_cast<int>(std::lround(lead * 1000)));
        {
            std::lock_guard guard(_lock);
            if (const auto found = _starts.find(key); found != _starts.end()) {
                return found->second;
            }
        }
        auto start = std::make_shared<BusStart>();
        start->nets = _nets;
        start->lanes = _lanes;
        arrange(start->lanes, _joints, way);
        if (!order.empty()) {
            arrange(start->lanes, order);
        }
        std::vector<std::optional<Point2d>> joints(_joints.begin(), _joints.end());
        const Gathering how{
            .further = _whole.empty() ? furtherOn[further] : 0,
            .lead = lead + (_whole.empty() ? 0 : pastVias[further]),
            .slides = lead <= 0,
            .isTrial = isTrial,
            .effort = effort,
            .isSquare = isSquare(corners),
            .radius = radiusFor(corners),
            .distances = distances(isSquare(corners))};
        auto end = gatherPastVias(joints, start->lanes, way, how, furtherOn[further]);
        if (end && !stepAsideAt(*end, start->lanes, corners)) {
            end.reset();
        }
        if (end) {
            start->end = std::move(*end);
        }
        const std::shared_ptr<const BusStart> made = end ? start : nullptr;
        std::lock_guard guard(_lock);
        return _starts.emplace(key, made).first->second;
    }

    /// As `startGoing`, but where it goes along the row that it starts from, on the side of that which `target` is on if it can: either is as good but for that.
    std::shared_ptr<const BusStart> BusPath::startTowards(const Point2d& target, const Vector2d& way, int further, WireCorners corners) {
        const Vector2d aside(-way.y(), way.x());
        const auto along = [&](const Point2d& point) {
            return way.dot(point - Point2d(0, 0));
        };
        const auto across = [&](const Point2d& point) {
            return aside.dot(point - Point2d(0, 0));
        };
        const auto [back, front] = std::ranges::minmax(_joints | std::views::transform(along));
        const auto [low, high] = std::ranges::minmax(_joints | std::views::transform(across));
        const double to = across(target);
        if ((high - low) * 3 <= front - back && (to < low || to > high)) {
            // Those furthest on are nearest the row.
            std::vector<std::size_t> order(_joints.size());
            std::iota(order.begin(), order.end(), 0);
            std::ranges::stable_sort(order, {}, [&](std::size_t i) { return to > high ? -along(_joints[i]) : along(_joints[i]); });
            if (auto start = startGoing(way, further, 0, order, Gathering::Effort::simple, corners)) {
                return start;
            }
        }
        return startGoing(way, further, 0, corners);
    }

    /// Which of the ways that all of its wires can set off together `way` is best, where some have to go round others. As they are most likely to end on something in
    /// the order that they are named, that is better than another that is as short, or not much shorter. How far each leaves the bus from `target` counts too: beside a
    /// row, that is all that tells one side of it from the other. Null if there is none.
    std::shared_ptr<const BusStart> BusPath::orderlyStartGoing(const Vector2d& way, const Point2d& target, Gathering::Effort effort, WireCorners corners) {
        std::vector<std::size_t> named(_nets.size());
        std::iota(named.begin(), named.end(), 0);
        const std::array<std::vector<std::size_t>, 3> orders{named, std::vector<std::size_t>(named.rbegin(), named.rend()), std::vector<std::size_t>()};
        // How much longer they may be in the order that they are named.
        constexpr double namedWorth = 1.5;
        for (int further = 0; further < static_cast<int>(std::size(furtherOn)); ++further) {
            std::array<std::shared_ptr<const BusStart>, orders.size()> found;
            geo::forEachIndex(found.size(), [&](std::size_t n) { found[n] = startGoing(way, further, 0, orders[n], effort, corners); });
            std::shared_ptr<const BusStart> best;
            double least = infinite;
            for (std::size_t n = 0; n < found.size(); ++n) {
                if (!found[n]) {
                    continue;
                }
                double far = 0;
                for (const auto& fan : found[n]->end.fans) {
                    far += lengthOfWay(fan);
                }
                if (orders[n].empty()) {
                    far *= namedWorth;
                }
                const Vector2d on = target - found[n]->end.middle;
                const double x = std::abs(on.x()), y = std::abs(on.y());
                far += static_cast<double>(_nets.size()) * (isSquare(corners) ? x + y : std::max(x, y) + (std::numbers::sqrt2 - 1) * std::min(x, y));
                if (far >= least) {
                    continue;
                }
                least = far;
                best = found[n];
            }
            if (best) {
                return best;
            }
        }
        return nullptr;
    }

    std::shared_ptr<const BusEnd> BusPath::endOf(const std::shared_ptr<const BusStart>& start, const std::vector<std::optional<Point2d>>& joints,
                                                 const Vector2d& way, int further, WireCorners corners) {
        return endOf(start, joints, way, further, Gathering::Effort::whole, corners);
    }

    /// Likewise, looking for one for as long as `effort` says.
    std::shared_ptr<const BusEnd> BusPath::endOf(const std::shared_ptr<const BusStart>& start, const std::vector<std::optional<Point2d>>& joints,
                                                 const Vector2d& way, int further, Gathering::Effort effort, WireCorners corners) {
        std::vector<std::pair<double, double>> places;
        for (const auto& joint : joints) {
            places.emplace_back(joint ? joint->x() : infinite, joint ? joint->y() : infinite);
        }
        const std::tuple key(start->lanes.offsets, static_cast<int>(effort), std::move(places), static_cast<int>(std::lround(way.x() * 100)),
                             static_cast<int>(std::lround(way.y() * 100)), static_cast<int>(corners), further);
        {
            std::lock_guard guard(_lock);
            if (const auto found = _ends.find(key); found != _ends.end()) {
                return found->second;
            }
        }
        if (_isMoot && _isMoot()) {
            return nullptr;
        }
        const Gathering how{
            .further = _whole.empty() ? furtherOn[further] : 0,
            .lead = _whole.empty() ? 0 : pastVias[further],
            .isTrial = _isMoot != nullptr,
            .effort = effort,
            .isLast = true,
            .isSquare = isSquare(corners),
            .radius = radiusFor(corners),
            .distances = distancesTo(joints, isSquare(corners))};
        auto end = gatherPastVias(joints, start->lanes, way, how, furtherOn[further]);
        if (end && !stepAsideAt(*end, start->lanes, corners)) {
            end.reset();
        }
        const std::shared_ptr<const BusEnd> made = end ? std::make_shared<const BusEnd>(std::move(*end)) : nullptr;
        std::lock_guard guard(_lock);
        return _ends.emplace(key, made).first->second;
    }

    /// The radius that the corners of its wires are to have.
    double BusPath::radiusFor(WireCorners corners) const {
        return isRound(corners) ? _radius.value_or(std::max(std::ranges::max(_lanes.half) * 2 * curveWidths, leastCurve)) : 0;
    }

    /// The start of a bus that only goes straight on `way`, its wires where `places` are across that; none if there isn't room.
    std::shared_ptr<const BusStart> BusPath::straightStartGoing(const Vector2d& way, const std::vector<Point2d>& places, WireCorners corners) {
        auto start = std::make_shared<BusStart>();
        start->nets = _nets;
        start->lanes = _lanes;
        start->isStraight = true;
        const auto line = spread(start->lanes, places, way);
        if (!line) {
            return nullptr;
        }
        const std::vector<std::optional<Point2d>> joints(_joints.begin(), _joints.end());
        auto end = gather(joints, start->lanes, way, {.isSquare = isSquare(corners), .radius = radiusFor(corners), .line = line, .isStraight = true},
                          clearings(), *_spine);
        if (!end) {
            return nullptr;
        }
        start->end = std::move(*end);
        return start;
    }

    /// How far wires could go straight on `way` from what they start from, from the furthest on of that, before the first of them is stopped by
    /// anything, of whatever net; up to `most`.
    double BusPath::roomGoing(const Vector2d& way, double most) const {
        constexpr double step = 0.1;
        double furthest = -infinite, stop = infinite;
        for (const Point2d& joint : _joints) {
            furthest = std::max(furthest, way.dot(joint - Point2d(0, 0)));
        }
        const auto look = [&](const Point2d& start, double half) {
            const double from = way.dot(start - Point2d(0, 0));
            // First off what it is on.
            bool isOff = false;
            for (double on = 0; from + on < std::min(stop, furthest + most); on += step) {
                const bool hasRoom = _spine->room(start + way * on, half) >= half - 1e-6;
                if (isOff && !hasRoom) {
                    stop = from + on;
                }
                isOff = isOff || hasRoom;
            }
        };
        Vector2d sum(0, 0);
        for (std::size_t i = 0; i < _joints.size(); ++i) {
            look(_joints[i], _lanes.half[i]);
            sum = sum + (_joints[i] - _joints[0]);
        }
        // Nor could it go on once they are together, where each by itself could.
        look(_joints[0] + sum * (1.0 / static_cast<double>(_joints.size())), _lanes.reach());
        return std::min(stop - furthest, most);
    }

    std::vector<std::shared_ptr<const TrackField>> BusPath::clearings() const {
        std::vector<std::shared_ptr<const TrackField>> fields;
        for (const WireField& field : _fields) {
            fields.push_back(field.field);
        }
        return fields;
    }

    /// The pad of `part` for each net: that at `point`, or else the nearest to what it starts from.
    std::vector<std::optional<Point2d>> BusPath::jointsOf(const BusPart& part, const Point2d& point) const {
        std::vector<std::optional<Point2d>> joints(_nets.size());
        for (std::size_t i = 0; i < _nets.size(); ++i) {
            for (const Point2d& pad : part.pads[i]) {
                const bool isAsked = lengthOf(pad - point) < 1e-3;
                if (isAsked || !joints[i] || lengthOf(pad - _joints[i]) < lengthOf(*joints[i] - _joints[i])) {
                    joints[i] = pad;
                }
                if (isAsked) {
                    break;
                }
            }
        }
        return joints;
    }

    /// A way for each wire from `starts` to `ends`, where it has both, found one after another in whichever order lets most of them get there. Empty for
    /// those that don't. `heading` is which way they come, if any, and `behind` how far each has come that way, which the others keep clear of.
    std::shared_ptr<const WireWays> BusPath::waysFrom(const std::vector<Point2d>& starts, const std::vector<std::optional<Point2d>>& ends,
                                                      const std::optional<Vector2d>& heading, double behind, bool square) {
        std::vector<double> key = keyOfWays(starts, ends, heading, behind, square);
        {
            std::lock_guard guard(_lock);
            if (const auto found = _separateWays.find(key); found != _separateWays.end()) {
                return found->second;
            }
        }
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < ends.size(); ++i) {
            if (ends[i]) {
                order.push_back(i);
            }
        }
        std::vector<std::vector<std::size_t>> orders{order};
        const auto across = [&](std::size_t i) {
            const Vector2d off = *ends[i] - starts[i];
            return std::min(std::abs(off.x()), std::abs(off.y()));
        };
        std::ranges::stable_sort(order, {}, across);
        orders.push_back(order);
        for (std::size_t i = 0; i < 2; ++i) {
            orders.emplace_back(orders[i].rbegin(), orders[i].rend());
        }
        const auto known = behind > 0 ? distances(square) : std::vector<std::shared_ptr<const TrackDistances>>();
        if (behind > 0 && heading && order.size() > 1) {
            // Of a bus, those in the middle first, and out from there, so that none is shut in by one that goes the same way outside it. The middle is between
            // the two of which one has the most further to go, as round something; or where they go to one side and to the other.
            std::ranges::sort(order);
            const Vector2d beside(-heading->y(), heading->x());
            std::size_t round = 1, apart = 0;
            double most = 0;
            for (std::size_t n = 0; n < order.size(); ++n) {
                const std::size_t i = order[n];
                if (n > 0) {
                    const double more = std::abs(known[i]->from(starts[i]) - known[order[n - 1]]->from(starts[order[n - 1]]));
                    if (more > most && std::isfinite(more)) {
                        most = more;
                        round = n;
                    }
                }
                // Lanes may be numbered from either side.
                const double side = beside.dot(starts[order.back()] - starts[order.front()]) < 0 ? -1 : 1;
                if (side * beside.dot(*ends[i] - starts[i]) < 0) {
                    apart = n + 1;
                }
            }
            orders.clear();
            const auto outwards = [&](std::size_t middle, bool isBackFirst) {
                const auto between = order.begin() + static_cast<std::ptrdiff_t>(middle);
                std::vector<std::size_t> back(std::make_reverse_iterator(between), order.rend()), on(between, order.end());
                auto& all = isBackFirst ? back : on;
                const auto& rest = isBackFirst ? on : back;
                all.insert(all.end(), rest.begin(), rest.end());
                if (std::ranges::find(orders, all) == orders.end()) {
                    orders.push_back(all);
                }
            };
            for (const std::size_t middle : {round, apart}) {
                outwards(middle, true);
                outwards(middle, false);
            }
        }
        std::vector<WireWays> found(orders.size(), WireWays(ends.size()));
        // The fewest that any of them has left out in the end: one that has left out more needn't go on.
        std::atomic<std::size_t> fewest = ends.size() + 1;
        // How far on each keeps the lane beside it free for one that hasn't been found a way yet to turn off in, as those nearer the edge turn first.
        const auto kept = [this, count = ends.size()](std::size_t i, std::size_t j) {
            const auto pitch = [this](std::size_t a, std::size_t b) {
                return _lanes.half[a] + _lanes.half[b] + _lanes.apart[a][b];
            };
            double far = pitch(i, j);
            if (j < i) {
                for (std::size_t k = 0; k < j; ++k) {
                    far += pitch(k, k + 1);
                }
            } else {
                for (std::size_t k = j; k + 1 < count; ++k) {
                    far += pitch(k, k + 1);
                }
            }
            return far;
        };
        // And how far out from what it ends on, for it to get there past those that go by: no further than one on a slant to the next goes by.
        double near = 3;
        for (std::size_t i = 0; i < ends.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                if (ends[i] && ends[j]) {
                    near = std::min(near, lengthOf(*ends[i] - *ends[j]));
                }
            }
        }
        std::vector<double> outs(ends.size(), near * 0.85);
        // At right angles nothing goes by on a slant, so the first across could go anywhere: as far as there is nothing in its way, less what the others take to
        // come down there.
        for (std::size_t i = 0; behind > 0 && square && heading && i < ends.size(); ++i) {
            if (!ends[i]) {
                continue;
            }
            const double far = heading->dot(*ends[i] - starts[i]) * 0.7;
            double open = 0;
            for (constexpr double step = 0.5;
                 open + step < far && _fields[i].field->isClear(*ends[i] - *heading * open, *ends[i] - *heading * (open + step), _lanes.half[i]);) {
                open += step;
            }
            outs[i] = std::max(outs[i], open - behind * 2);
        }
        // With as much round them as a way may take.
        constexpr double round = 20;
        Point2d lowest(infinite, infinite), highest(-infinite, -infinite);
        for (std::size_t i = 0; i < ends.size(); ++i) {
            if (!ends[i]) {
                continue;
            }
            for (const Point2d& point : {starts[i], *ends[i]}) {
                lowest = {std::min(lowest.x(), point.x() - round), std::min(lowest.y(), point.y() - round)};
                highest = {std::max(highest.x(), point.x() + round), std::max(highest.y(), point.y() + round)};
            }
        }
        geo::forEachIndex(orders.size(), [&](std::size_t n) {
            WireWays& ways = found[n];
            std::size_t without = 0;
            const auto clearOf = [&](std::size_t i, const WireWays& ways) {
                std::vector<TrackObstacle> others;
                for (std::size_t j = 0; j < ways.size(); ++j) {
                    if (!ways[j].empty()) {
                        others.push_back(trackObstacle(ways[j], _lanes.half[j], _lanes.apart[i][j]));
                    }
                    if (j != i && behind > 0 && heading) {
                        others.push_back(trackObstacle({starts[j] + *heading * (ways[j].empty() && ends[j] ? kept(i, j) : 0), starts[j] - *heading * behind},
                                                       _lanes.half[j], _lanes.apart[i][j]));
                    }
                }
                for (std::size_t j = 0; behind > 0 && heading && j < ways.size(); ++j) {
                    if (j != i && ways[j].empty() && ends[j]) {
                        others.push_back(trackObstacle({*ends[j], *ends[j] - *heading * outs[j]}, _lanes.half[j], _lanes.apart[i][j]));
                    }
                }
                return TrackField(std::move(others), _fields[i].field);
            };
            // Like those beside it if it can, else any way if `isAny`.
            const auto wayOf = [&](std::size_t i, const WireWays& ways, std::vector<std::vector<Point2d>> alike, bool isAny) -> std::vector<Point2d> {
                const TrackField field = clearOf(i, ways);
                // For those with nowhere they are to set off, how far it is round what is there, those before them too: else they would look everywhere on this side
                // of that first. By what is surely wide enough, or failing that, by what may be.
                std::vector<Point2d> route;
                for (const bool isExact : {true, false}) {
                    std::optional<TrackDistances> far;
                    if (behind <= 0) {
                        far = _fields[i].survey->distances(field, *ends[i], _lanes.half[i], lowest, highest, square, isExact);
                    }
                    if (far && std::isinf(far->from(starts[i]))) {
                        continue;
                    }
                    TrackRequest request{
                        .start = starts[i],
                        .end = *ends[i],
                        .half = _lanes.half[i],
                        .heading = heading,
                        .guide = {},
                        .tolerance = 0.5,
                        .previous = {},
                        .settled = 0,
                        .isSquare = square,
                        .isQuick = true,
                        .distances = far ? &*far : known[i].get(),
                        .isAllOrNothing = true};
                    route = likeOthers(field, std::move(request), alike, isAny);
                    if (!route.empty() || behind > 0) {
                        break;
                    }
                }
                return route;
            };
            for (const std::size_t i : orders[n]) {
                if (without > fewest.load()) {
                    ways.assign(ways.size(), {});
                    return;
                }
                std::vector<std::vector<Point2d>> alike;
                // Of those that don't all get there, only how many do matters; and one of many is made alike once all of them do.
                if (without == 0 && !_isMoot) {
                    for (const std::size_t j : besideOf(ways, i, starts[i], *ends[i])) {
                        alike.push_back(ways[j]);
                    }
                }
                ways[i] = wayOf(i, ways, std::move(alike), true);
                if (ways[i].empty()) {
                    ++without;
                }
            }
            for (std::size_t now = fewest.load(); without < now && !fewest.compare_exchange_weak(now, without);) {}
            if (without == 0) {
                makeAlike(ways, [&](std::size_t i, const WireWays& others, std::vector<std::vector<Point2d>> alike) {
                    return wayOf(i, others, std::move(alike), false);
                });
            }
        });
        // The one by which most get there, and of those the best.
        const auto best = std::ranges::min_element(found, {}, [](const WireWays& ways) {
            return std::pair(std::ranges::count_if(ways, [](const auto& each) { return each.empty(); }), costOfWays(ways));
        });
        std::lock_guard guard(_lock);
        return _separateWays.emplace(std::move(key), std::make_shared<const WireWays>(std::move(*best))).first->second;
    }

    /// How far it is to what each of its wires starts from, clear of all but the others.
    std::vector<std::shared_ptr<const TrackDistances>> BusPath::distances(bool square) {
        {
            std::lock_guard guard(_lock);
            if (const auto found = _distances.find(square); found != _distances.end()) {
                return found->second;
            }
        }
        Point2d low = _joints.front(), high = low;
        for (const Point2d& joint : _joints) {
            low = {std::min(low.x(), joint.x()), std::min(low.y(), joint.y())};
            high = {std::max(high.x(), joint.x()), std::max(high.y(), joint.y())};
        }
        constexpr double round = 25;
        const Vector2d margin(round, round);
        std::vector<std::shared_ptr<const TrackDistances>> distances(_joints.size());
        const Point2d from = low - margin, to = high + margin;
        geo::forEachIndex(distances.size(), [&](std::size_t i) { distances[i] = _fields[i].survey->distances(_joints[i], _lanes.half[i], from, to, square); });
        std::lock_guard guard(_lock);
        return _distances.emplace(square, std::move(distances)).first->second;
    }

    /// How far it is to each of `ends`, for the wire that has it, clear of all but the others.
    std::vector<std::shared_ptr<const TrackDistances>> BusPath::distancesTo(const std::vector<std::optional<Point2d>>& ends, bool square) {
        std::vector<double> key{square ? 1.0 : 0.0};
        for (const auto& end : ends) {
            key.insert(key.end(), {end ? end->x() : infinite, end ? end->y() : infinite});
        }
        // Those that ask at the same time wait for the first, which takes no longer than each by itself.
        std::lock_guard guard(_endsLock);
        if (const auto found = _endDistances.find(key); found != _endDistances.end()) {
            return found->second;
        }
        std::vector<std::shared_ptr<const TrackDistances>> distances(ends.size());
        geo::forEachIndex(distances.size(), [&](std::size_t i) {
            constexpr double round = 25;
            const Vector2d margin(round, round);
            if (const auto& end = ends[i]) {
                distances[i] = _fields[i].survey->distances(*end, _lanes.half[i], *end - margin, *end + margin, square);
            }
        });
        return _endDistances.emplace(std::move(key), std::move(distances)).first->second;
    }

    /// What finds the ways of only those of its wires in `own`.
    std::shared_ptr<BusPath> BusPath::pathOf(const std::vector<std::size_t>& own) {
        Wires wires{
            .layer = _layer, .net = _net, .spine = _spine, .openSpine = _openSpine, .radius = _radius, .router = _router, .board = _board, .isMoot = _isMoot};
        for (const std::size_t i : own) {
            wires.nets.push_back(_nets[i]);
            wires.joints.push_back(_joints[i]);
            wires.fields.push_back(_fields[i]);
            wires.lanes.half.push_back(_lanes.half[i]);
            wires.lanes.apart.emplace_back();
            for (const std::size_t j : own) {
                wires.lanes.apart.back().push_back(_lanes.apart[i][j]);
            }
        }
        wires.start = wires.joints.front();
        auto some = std::make_shared<BusPath>(std::move(wires));
        for (const std::size_t i : own) {
            if (!_whole.empty()) {
                some->_whole.push_back(_whole[i]);
            }
        }
        some->_wholeSpine = _wholeSpine;
        std::lock_guard guard(_lock);
        for (const auto& [square, distances] : _distances) {
            for (const std::size_t i : own) {
                some->_distances[square].push_back(distances[i]);
            }
        }
        return some;
    }

    /// What finds the ways of its wires but for the vias; nullptr if there are none.
    std::shared_ptr<BusPath> BusPath::openly() {
        if (!_openSpine) {
            return nullptr;
        }
        {
            std::lock_guard guard(_lock);
            if (_openly) {
                return _openly;
            }
        }
        std::vector<std::size_t> all(_nets.size());
        std::iota(all.begin(), all.end(), 0);
        std::shared_ptr<BusPath> open = pathOf(all);
        open->_distances.clear();
        open->_start = _start;
        open->_wholeSpine = std::exchange(open->_spine, std::exchange(open->_openSpine, nullptr));
        open->_given = _given;
        open->_parts = _parts;
        for (WireField& field : open->_fields) {
            open->_whole.push_back(field.dotted ? std::exchange(field.dotted, nullptr) : field.field);
            if (field.open) {
                field.obstruct(std::exchange(field.open, nullptr));
            }
        }
        std::lock_guard guard(_lock);
        if (!_openly) {
            _openly = open;
        }
        return _openly;
    }

    /// What finds the ways on, past the one of `_parts` at `index`, of the wires that don't end there by `ways`; nullptr if there aren't two.
    std::shared_ptr<BusPath> BusPath::restPast(std::size_t index, const WireWays& ways, bool square) {
        {
            std::lock_guard guard(_lock);
            if (const auto found = _rests.find({index, square}); found != _rests.end()) {
                return found->second;
            }
        }
        std::vector<std::size_t> own;
        for (std::size_t i = 0; i < ways.size(); ++i) {
            if (ways[i].empty()) {
                own.push_back(i);
            }
        }
        std::shared_ptr<BusPath> rest = nullptr;
        if (own.size() > 1) {
            rest = pathOf(own);
            rest->_distances.clear();
            // Clear of those that do.
            const auto clearOf = [&](const std::shared_ptr<const TrackField>& field, const std::vector<std::size_t>& wires) {
                std::vector<TrackObstacle> others;
                for (std::size_t j = 0; j < ways.size(); ++j) {
                    if (ways[j].empty()) {
                        continue;
                    }
                    double apart = 0;
                    for (const std::size_t i : wires) {
                        apart = std::max(apart, _lanes.apart[i][j]);
                    }
                    others.push_back(trackObstacle(ways[j], _lanes.half[j], apart));
                }
                return std::make_shared<const TrackField>(std::move(others), field);
            };
            for (std::size_t n = 0; n < own.size(); ++n) {
                WireField& field = rest->_fields[n];
                field.obstruct(clearOf(field.field, {own[n]}));
                if (field.open) {
                    field.open = clearOf(field.open, {own[n]});
                }
                if (field.dotted) {
                    field.dotted = clearOf(field.dotted, {own[n]});
                }
                if (!rest->_whole.empty()) {
                    rest->_whole[n] = clearOf(rest->_whole[n], {own[n]});
                }
            }
            rest->_spine = clearOf(_spine, own);
            if (_openSpine) {
                rest->_openSpine = clearOf(_openSpine, own);
            }
            if (_wholeSpine) {
                rest->_wholeSpine = clearOf(_wholeSpine, own);
            }
            for (std::size_t n = 0; n < _parts.size(); ++n) {
                if (n == index) {
                    continue;
                }
                BusPart part{{}, _parts[n].low, _parts[n].high};
                for (const std::size_t i : own) {
                    part.pads.push_back(_parts[n].pads[i]);
                }
                if (std::ranges::count_if(part.pads, [](const auto& pads) { return !pads.empty(); }) >= 2) {
                    rest->_parts.push_back(std::move(part));
                }
            }
        }
        std::lock_guard guard(_lock);
        return _rests.emplace(std::pair(index, square), rest).first->second;
    }

    /// What is in the way of the whole bus, its own wires before `start` too, but for where they come together.
    std::shared_ptr<const TrackField> BusPath::spineClearOf(const BusStart& start) const {
        const double off = start.lanes.reach() * 2 + 1;
        const Point2d& middle = start.end.middle;
        std::vector<TrackObstacle> own;
        for (std::size_t i = 0; i < start.end.fans.size(); ++i) {
            std::vector<Point2d> before;
            for (const Point2d& point : start.end.fans[i]) {
                if (lengthOf(point - middle) > off) {
                    before.push_back(point);
                    continue;
                }
                // As far as where it comes that near.
                if (!before.empty()) {
                    const Point2d last = before.back();
                    double least = 0, most = 1;
                    for (int n = 0; n < 20; ++n) {
                        const double part = (least + most) / 2;
                        (lengthOf(last + (point - last) * part - middle) > off ? least : most) = part;
                    }
                    before.push_back(last + (point - last) * least);
                }
                break;
            }
            const double gap = *std::ranges::max_element(start.lanes.apart[i]);
            if (before.size() > 1) {
                own.push_back(trackObstacle(before, start.lanes.half[i], gap));
            }
        }
        return std::make_shared<const TrackField>(std::move(own), _spine);
    }

    /// The start of a bus that comes together with its middle at `middle`, however far that is from what its wires start from, each finding its own way
    /// there; it goes `way` on from there. Null if there isn't room for the bus. Those that don't get there have no fan.
    std::shared_ptr<const BusStart> BusPath::startAt(const Point2d& middle, const Vector2d& way, WireCorners corners) {
        auto start = std::make_shared<BusStart>();
        start->nets = _nets;
        start->lanes = _lanes;
        arrange(start->lanes, _joints, way);
        const double reach = start->lanes.reach();
        start->end.way = way;
        start->end.middle = middle;
        start->end.turn = middle + way * reach;
        if (_spine->room(middle, reach) < reach - 1e-6 || !_spine->isClear(middle, start->end.turn, reach)) {
            return nullptr;
        }
        const Vector2d aside(-way.y(), way.x());
        std::vector<Point2d> places;
        for (const double offset : start->lanes.offsets) {
            places.push_back(middle + aside * offset);
        }
        const std::vector<std::optional<Point2d>> joints(_joints.begin(), _joints.end());
        start->end.fans = *waysFrom(places, joints, way * -1.0, reach, isSquare(corners));
        for (auto& fan : start->end.fans) {
            std::ranges::reverse(fan);
        }
        return start;
    }

    /// `route`, found by `rest`, as that of all, of which `ended` have ended on the way.
    BusPath::NewRoute BusPath::ofRest(const WireRoutePtr& route, std::shared_ptr<BusPath> rest, WireRoutePtr ended) const {
        auto whole = std::make_shared<WireRoute>();
        whole->points = route->points;
        whole->width = route->width;
        whole->layer = route->layer;
        whole->net = route->net;
        whole->arrives = route->arrives;
        whole->settledCount = route->settledCount;
        whole->corners = route->corners;
        whole->_ended = std::move(ended);
        whole->_rest = std::move(rest);
        whole->_ofRest = route;
        return whole;
    }

    /// Which of `_parts` a bus to `target` goes over most of the pads of, the nearest first: those between what it starts from and where it is together.
    std::vector<std::size_t> BusPath::partsTowards(const Point2d& target) const {
        const std::vector<std::optional<Point2d>> joints(_joints.begin(), _joints.end());
        const Vector2d ahead = gatherWays(joints, target, std::nullopt, true).front();
        const auto along = [&](const Point2d& point) {
            return ahead.dot(point - Point2d(0, 0));
        };
        const auto sideways = [&](const Point2d& point) {
            return Vector2d(-ahead.y(), ahead.x()).dot(point - Point2d(0, 0));
        };
        double furthest = -infinite, least = infinite, most = -infinite;
        for (const Point2d& joint : _joints) {
            furthest = std::max(furthest, along(joint));
            least = std::min(least, sideways(joint));
            most = std::max(most, sideways(joint));
        }
        const double far = along(target) - furthest, reach = width() / 2, middle = sideways(target);
        std::vector<std::pair<double, std::size_t>> found;
        for (std::size_t n = 0; n < _parts.size() && far > 0; ++n) {
            std::size_t count = 0, over = 0;
            double nearest = infinite;
            for (const auto& pads : _parts[n].pads) {
                if (pads.empty()) {
                    continue;
                }
                ++count;
                over += std::ranges::any_of(pads, [&](const Point2d& pad) {
                    const double part = (along(pad) - furthest) / far, across = sideways(pad);
                    nearest = std::min(nearest, part);
                    constexpr double beside = 1;
                    return part > 0 && part < 1 && across > std::lerp(least, middle - reach, part) - beside &&
                           across < std::lerp(most, middle + reach, part) + beside;
                });
            }
            if (over > 1 && over * 2 >= count) {
                found.emplace_back(nearest, n);
            }
        }
        std::ranges::sort(found);
        std::vector<std::size_t> parts;
        for (const auto& [_, n] : found) {
            parts.push_back(n);
        }
        return parts;
    }

    /// The ways of those wires that have `ends` to them from what they start from, with sharp corners: as a bus of only those goes, or if that can't, each
    /// by itself. Null if most of them don't get there.
    std::shared_ptr<const WireWays> BusPath::waysTo(const std::vector<std::optional<Point2d>>& ends, bool square) {
        std::pair<std::vector<std::pair<double, double>>, bool> key{{}, square};
        for (const auto& end : ends) {
            key.first.emplace_back(end ? end->x() : infinite, end ? end->y() : infinite);
        }
        {
            std::lock_guard guard(_lock);
            if (const auto found = _ways.find(key); found != _ways.end()) {
                return found->second;
            }
        }
        std::vector<std::size_t> own;
        for (std::size_t i = 0; i < ends.size(); ++i) {
            if (ends[i]) {
                own.push_back(i);
            }
        }
        WireWays ways(ends.size());
        const auto count = [&] {
            return static_cast<std::size_t>(std::ranges::count_if(ways, [](const auto& way) { return !way.empty(); }));
        };
        if (own.size() > 1 && !_given) {
            std::shared_ptr<BusPath> some = pathOf(own);
            some->_given.emplace();
            for (const std::size_t i : own) {
                some->_given->push_back(ends[i]);
            }
            const Point2d to = *ends[own.front()];
            WireRoutePtr route = some->route({.start = some->_start, .end = to, .tolerance = 0.5, .corners = cornersOf(square, false)});
            const std::optional<WireRoutes> wires = route->arrives ? some->finished({route}) : std::nullopt;
            for (std::size_t n = 0; wires && wires->size() == own.size() && n < own.size(); ++n) {
                if (const auto& path = (*wires)[n]->path) {
                    ways[own[n]] = path->points;
                }
            }
            if (count() < own.size()) {
                // Those without an end aren't in the way of the others, so what it found of them each by itself is what there is.
                const auto separate = some->waysFrom(some->_joints, *some->_given, std::nullopt, 0, square);
                WireWays all(ends.size());
                for (std::size_t n = 0; n < own.size(); ++n) {
                    all[own[n]] = (*separate)[n];
                }
                const auto asked = keyOfWays(_joints, ends, std::nullopt, 0, square);
                std::lock_guard guard(_lock);
                _separateWays.emplace(asked, std::make_shared<const WireWays>(std::move(all)));
            }
        }
        if (count() < own.size()) {
            ways = *waysFrom(_joints, ends, std::nullopt, 0, square);
        }
        const auto made = count() > 1 && count() * 2 >= own.size() ? std::make_shared<const WireWays>(std::move(ways)) : nullptr;
        std::lock_guard guard(_lock);
        return _ways.emplace(std::move(key), made).first->second;
    }

    /// What the bus would end on at `point`, if that is on a pad, via or track of one of its nets, other than what it starts from.
    std::vector<std::optional<Point2d>> BusPath::endJointsAt(const Point2d& point) const {
        if (_given) {
            return *_given;
        }
        // Inside a part, those of its pads are meant, whether or not it is on one.
        constexpr double near = 5, beside = 0.3;
        const BusPart* nearest = nullptr;
        double least = near;
        for (const BusPart& part : _parts) {
            if (point.x() < part.low.x() - beside || point.x() > part.high.x() + beside || point.y() < part.low.y() - beside ||
                point.y() > part.high.y() + beside) {
                continue;
            }
            for (const auto& pads : part.pads) {
                for (const Point2d& pad : pads) {
                    if (lengthOf(pad - point) >= least) {
                        continue;
                    }
                    least = lengthOf(pad - point);
                    nearest = &part;
                }
            }
        }
        if (nearest) {
            return jointsOf(*nearest, point);
        }
        for (std::size_t i = 0; i < _nets.size(); ++i) {
            if (lengthOf(_joints[i] - point) < 1e-3) {
                return {};
            }
        }
        const auto joint = _router ? _router->jointNear(point, 1e-6, {_layer}) : std::nullopt;
        if (!joint || joint->net.empty() || std::ranges::find(_nets, joint->net) == _nets.end() || lengthOf(joint->point - point) > 1e-3) {
            return {};
        }
        auto joints = jointsNear(*_board, point, _nets, *joint, _layer);
        for (std::size_t i = 0; i < joints.size(); ++i) {
            // One with none but what it starts from is done with there.
            if (joints[i] && lengthOf(*joints[i] - _joints[i]) < 1e-3) {
                joints[i].reset();
            }
        }
        return joints;
    }

    WireRoutePtr BusPath::routeFrom(const WireRequest& request) {
        const WireCorners corners = request.corners;
        const WireRoutePtr& settled = request.after;
        const bool square = isSquare(corners);
        WireRoutePtr previous = request.previous;
        if (previous && isSquare(previous->corners) != square) {
            previous = nullptr;
        }
        // The same, for what finds the ways of some of them, or as if from no way before.
        const auto asked = [&](WireRoutePtr after, WireRoutePtr before) {
            WireRequest same = request;
            same.after = std::move(after);
            same.previous = std::move(before);
            return same;
        };
        // As they would go but for the vias, stepping aside for those, if that can be done.
        if (const std::shared_ptr<BusPath> open = !settled || (settled->_rest && settled->_rest == _openly) ? openly() : nullptr) {
            const auto wholeOf = [&](const WireRoutePtr& route) -> WireRoutePtr {
                const NewRoute whole = ofRest(route, open, nullptr);
                whole->_before = settled;
                return whole;
            };
            const auto isFine = [&](const WireRoutePtr& whole) {
                WireRoutes routes;
                for (WireRoutePtr each = whole; each; each = each->_before) {
                    routes.insert(routes.begin(), each);
                }
                const auto made = finished(routes);
                return made && !made->empty();
            };
            WireRoutePtr route =
                open->routeFrom(asked(settled ? settled->_ofRest : nullptr, previous && previous->_rest == open ? previous->_ofRest : nullptr));
            WireRoutePtr whole = wholeOf(route);
            if (isFine(whole)) {
                return whole;
            }
            if (settled) {
                // Round them, all together.
                if (settled->_ofRest->_rest) {
                    return whole;
                }
                return wholeOf(routeOfAllFrom(asked(settled->_ofRest, nullptr)));
            }
            if (previous && previous->_rest == open) {
                previous = nullptr;
            }
        }
        // Some have ended: only the rest go on.
        if (settled && settled->_rest) {
            std::shared_ptr<BusPath> rest = settled->_rest;
            WireRoutePtr route = rest->routeFrom(asked(settled->_ofRest, previous && previous->_rest == rest ? previous->_ofRest : nullptr));
            return ofRest(route, rest, nullptr);
        }
        const Point2d& target = request.end;
        const bool isFirst = !settled;
        // Past a part, those with pads there end on them.
        WireRoutePtr besides = nullptr;
        if (isFirst && !_given && !_parts.empty() && endJointsAt(target).empty()) {
            for (const std::size_t part : partsTowards(target)) {
                const auto ways = waysTo(jointsOf(_parts[part], {infinite, infinite}), square);
                std::shared_ptr<BusPath> rest = ways ? restPast(part, *ways, square) : nullptr;
                if (!rest) {
                    continue;
                }
                WireRoutePtr route = rest->routeFrom(asked(nullptr, previous && previous->_rest == rest ? previous->_ofRest : nullptr));
                WireRoutePtr whole = ofRest(route, rest, routeOf(ways, target, corners));
                if (!finished({whole})) {
                    continue;
                }
                if (route->arrives) {
                    return whole;
                }
                besides = whole;
                break;
            }
        }
        if (besides) {
            // Unless all of them can go on where those can't.
            WireRoutePtr all = routeOfAllFrom(asked(nullptr, previous));
            return all->arrives ? all : besides;
        }
        return routeOfAllFrom(asked(settled, previous));
    }

    /// Those `ways`, each to what its wire ends on, as one; it ends where the nearest of those to `target` does.
    WireRoutePtr BusPath::routeOf(const std::shared_ptr<const WireWays>& ways, const Point2d& target, WireCorners corners) const {
        auto start = std::make_shared<BusStart>();
        start->nets = _nets;
        start->lanes = _lanes;
        start->isWhole = true;
        start->end.fans = *ways;
        const std::vector<Point2d>* nearest = nullptr;
        for (const auto& way : *ways) {
            if (!way.empty() && (!nearest || lengthOf(way.back() - target) < lengthOf(nearest->back() - target))) {
                nearest = &way;
            }
        }
        const NewRoute route = newRoute(*nearest, true, 0, corners);
        route->_busStart = start;
        return route;
    }

    /// As `routeFrom`, of all its wires together, none of them ending on the way.
    WireRoutePtr BusPath::routeOfAllFrom(const WireRequest& wanted) {
        const WireCorners corners = wanted.corners;
        const bool square = isSquare(corners);
        const Point2d& target = wanted.end;
        const Vector2d &heading = wanted.heading, &tangent = wanted.tangent;
        const bool isFirst = !wanted.after, hasTangent = tangent.x() != 0 || tangent.y() != 0;
        WireRoutePtr previous = wanted.previous;
        const auto made = [&](std::vector<Point2d> points, bool arrives, std::size_t settled) {
            return newRoute(std::move(points), arrives, settled, corners);
        };
        // No way at all.
        const auto nowhere = [&] {
            return made({wanted.start}, false, 0);
        };
        const auto ends = endJointsAt(target);

        // Each its own way to what it ends on, those with nothing there left out.
        const auto each = [&]() -> WireRoutePtr {
            const auto ways = waysTo(ends, square);
            if (!ways) {
                return nullptr;
            }
            WireRoutePtr route = routeOf(ways, target, corners);
            return finished({route}) ? route : nullptr;
        };

        // From `from`, straight to `to`, and apart there if it ends on anything.
        const auto finishStraight = [&](const std::shared_ptr<const BusStart>& start, bool isFirst, const Point2d& from, const Point2d& to,
                                        const std::shared_ptr<const BusEnd>& end) -> WireRoutePtr {
            const NewRoute route = made({from, to}, true, 0);
            route->_busStart = start;
            route->_busEnd = end;
            return isFirst && !finished({route}) ? nullptr : route;
        };

        // What is in the way of the whole bus.
        std::shared_ptr<const TrackField> spine = _spine;
        // The way on from `start`, whose first point is where the wires come together, if it is the first.
        // Whether the bus found no way to somewhere that its wires could go apart again.
        bool isAnyLost = false;
        const auto wayBy = [&](const std::shared_ptr<const BusStart>& start) -> WireRoutePtr {
            const double half = start->lanes.reach();
            TrackRequest request{
                .start = isFirst ? start->end.turn : wanted.start,
                .end = target,
                .half = half,
                .heading = std::nullopt,
                .guide = {},
                .tolerance = std::max(wanted.tolerance, 0.01),
                .previous = {},
                .settled = 0,
                .isSquare = square};
            request.heading = isFirst ? start->end.way : heading;
            if (hasTangent) {
                request.tangent = tangent;
            }
            const bool isSame = previous && (!isFirst || previous->_busStart == start);
            std::vector<Point2d> before = isSame ? previous->points : std::vector<Point2d>();
            // Less where it comes together, and where it goes apart.
            if (isFirst && !before.empty()) {
                before.erase(before.begin());
            }
            if (isSame && previous->_busEnd && !before.empty()) {
                before.pop_back();
            }
            const auto routed = [&](const Point2d& end, bool keeps) {
                TrackRequest asked = request;
                asked.end = end;
                asked.previous = keeps ? before : std::vector<Point2d>();
                asked.settled = keeps ? std::min<std::size_t>(previous->settledCount, before.empty() ? 0 : before.size() - 1) : 0;
                // What the pointer did over where the wires come together isn't the bus's.
                asked.guide.clear();
                for (const Point2d& point : wanted.guide) {
                    if (!isFirst || start->end.way.dot(point - start->end.turn) > 0) {
                        asked.guide.push_back(point);
                    }
                }
                return routeTrack(*spine, asked);
            };
            const auto finish = [&](std::vector<Point2d> points, bool arrives, std::size_t settled) {
                if (isFirst) {
                    points.insert(points.begin(), start->end.middle);
                }
                for (Point2d& point : points) {
                    point = {std::round(point.x() * 1e6) / 1e6, std::round(point.y() * 1e6) / 1e6};
                }
                const NewRoute route = made(points, arrives, settled);
                route->_busStart = start;
                return route;
            };
            // Straight on to where its wires go apart again, in line with it.
            const auto straightOn = [&](const Vector2d& on) -> WireRoutePtr {
                const Point2d first = isFirst ? start->end.middle : request.start;
                if (ends.empty()) {
                    const double far = on.dot(target - first);
                    return far > 1e-3 ? finishStraight(start, isFirst, first, first + on * far, nullptr) : nullptr;
                }
                auto end = gather(ends, start->lanes, on * -1.0,
                                  {.isLast = true, .isSquare = square, .radius = radiusFor(corners), .line = first, .isStraight = true}, clearings(), *_spine);
                if (!end || on.dot(end->middle - first) < 1e-3) {
                    return nullptr;
                }
                const Point2d middle = end->middle;
                return finishStraight(start, isFirst, first, middle, std::make_shared<const BusEnd>(std::move(*end)));
            };
            const auto heads = [&] {
                const double size = lengthOf(*request.heading);
                return size > 0 ? *request.heading * (1 / size) : *request.heading;
            };
            // With no room to go apart in order, each goes its own way from where it is.
            const auto separately = [&]() -> WireRoutePtr {
                const Vector2d on = heads(), aside(-on.y(), on.x());
                constexpr double onBy = 0.05;
                auto end = std::make_shared<BusEnd>();
                end->middle = end->turn = request.start + on * onBy;
                end->way = on * -1.0;
                std::vector<Point2d> places;
                for (const double offset : start->lanes.offsets) {
                    places.push_back(end->middle + aside * offset);
                }
                end->fans = *waysFrom(places, ends, on, 0, square);
                const auto count = std::ranges::count_if(end->fans, [](const auto& fan) { return !fan.empty(); });
                if (count < 2 || count * 2 < std::ranges::count_if(ends, [](const auto& joint) { return joint.has_value(); })) {
                    return nullptr;
                }
                for (auto& fan : end->fans) {
                    std::ranges::reverse(fan);
                }
                return finishStraight(start, false, request.start, end->middle, end);
            };
            if (start->isStraight) {
                WireRoutePtr route = straightOn(isFirst ? start->end.way : heads());
                return route || isFirst || ends.empty() ? route : separately();
            }
            // What it ends on may be in line with it, or as good as.
            const double small = corners == WireCorners::SquareRound ? half * 2 : half;
            if (!ends.empty() && !request.tangent && lengthOf(*request.heading) > 0) {
                const Vector2d on = heads(), aside(-on.y(), on.x());
                double sum = 0, count = 0;
                for (std::size_t i = 0; i < ends.size(); ++i) {
                    if (!ends[i]) {
                        continue;
                    }
                    sum += aside.dot(*ends[i] - request.start) - start->lanes.offsets[i];
                    ++count;
                }
                if (count > 0 && std::abs(sum / count) < small) {
                    if (WireRoutePtr route = straightOn(on)) {
                        return route;
                    }
                }
            }
            if (!ends.empty()) {
                std::optional<Vector2d> last;
                if (isSame && previous->_busEnd) {
                    last = previous->_busEnd->way;
                }
                const std::vector<Vector2d> outs = gatherWays(ends, request.start, last, square);
                // Going the way of each of them in turn, first no further than there is room, and then further.
                // The best way as far on as it takes, before any other is thought of.
                constexpr std::size_t first = std::size(furtherOn);
                const auto outOf = [&](std::size_t n) {
                    return outs[n < first ? 0 : (n - first) / 2 + 1];
                };
                const auto endAt = [&](std::size_t n) {
                    return endOf(start, ends, outOf(n), static_cast<int>(n < first ? n : (n - first) % 2), corners);
                };
                const auto routeTo = [&](const std::shared_ptr<const BusEnd>& end) {
                    return routed(end->turn, isSame && previous->_busEnd == end);
                };
                // One of many ways to lay a bus out most likely takes more than the first of them, so all are found at once, and the ways there.
                const bool isOneOfMany = _isMoot != nullptr;
                std::vector<std::optional<TrackRoute>> found(first + (outs.size() - 1) * 2);
                if (isOneOfMany) {
                    geo::forEachIndex(found.size(), [&](std::size_t n) {
                        if (const auto end = endAt(n)) {
                            found[n] = routeTo(end);
                        }
                    });
                }
                // Where the wires can't step aside for the vias along the way, all of them go round those together.
                const std::size_t rounds = isFirst && _wholeSpine ? 2 : 1;
                for (std::size_t each = 0; each < found.size() * rounds; ++each) {
                    const std::size_t n = each / rounds;
                    const bool isRound = each % rounds != 0;
                    // Otherwise where the first won't do, all the others at once, which are then ready to be tried in turn.
                    if (n == 1 && !isRound && !isOneOfMany) {
                        geo::forEachIndex(found.size() - 1, [&](std::size_t other) { (void)endAt(other + 1); });
                    }
                    const auto end = endAt(n);
                    if (!end) {
                        continue;
                    }
                    const auto openly = isRound ? std::exchange(spine, _wholeSpine) : spine;
                    // Where there was no way to one, there may be none to any, which is known much sooner than none is found.
                    TrackRequest asked = request;
                    asked.end = end->turn;
                    const bool isShut = isAnyLost && !found[n] && isShutIn(*spine, asked);
                    TrackRoute route = isShut ? TrackRoute() : found[n] && !isRound ? std::move(*found[n]) : routeTo(end);
                    spine = openly;
                    if (!route.arrives || route.points.empty()) {
                        isAnyLost = true;
                        continue;
                    }
                    const Vector2d arriving = route.points.size() > 1 ? route.points.back() - route.points[route.points.size() - 2] : *request.heading;
                    if (arriving.dot(outOf(n)) > 1e-6) {
                        continue;
                    }
                    route.points.push_back(end->middle);
                    const NewRoute whole = finish(std::move(route.points), true, route.settled);
                    whole->_busEnd = end;
                    // It is no way at all if its wires don't fit, which only all of it can tell when it is the first.
                    if (isFirst && !finished({whole})) {
                        continue;
                    }
                    return whole;
                }
            }
            // Still among what it starts from.
            const auto isNear = [&] {
                const auto from = [&](const Point2d& point) {
                    return std::ranges::min(_joints | std::views::transform([&](const Point2d& joint) { return lengthOf(joint - point); }));
                };
                return from(target) < from(start->end.turn) + half * 2;
            };
            if (isFirst && isNear() && start->end.way.dot(target - start->end.turn) < 0 &&
                lengthOf(target - start->end.turn) < lengthOf(start->end.turn - _start) + half * 2) {
                return finish({start->end.turn}, false, 0);
            }
            if (!isFirst && !ends.empty() && request.heading && lengthOf(*request.heading) > 0) {
                if (WireRoutePtr route = straightOn(heads())) {
                    return route;
                }
                if (WireRoutePtr route = separately()) {
                    return route;
                }
            }
            // One nearly in line goes straight there: a jog too small for the whole of the bus to make isn't what is meant.
            Point2d place = target;
            if (!request.tangent && ends.empty()) {
                const Vector2d off = target - request.start;
                // A slant across the corner from the way it comes goes that much further on.
                constexpr double slant = 0.5;
                const Vector2d on = heads();
                const auto beside = [&](double sideways, double heading) {
                    return square || std::abs(heading) < 0.99 ? 0 : heading * std::max(sideways * heading, slant);
                };
                const double onward = on.dot(off), across = on.x() * off.y() - on.y() * off.x();
                if (onward > 0 && onward < small && std::abs(across) < small) {
                    place = request.start + on * onward;
                } else if (std::abs(off.x()) < std::min(small, std::abs(off.y()))) {
                    place = {request.start.x() + beside(off.x(), on.x()), target.y()};
                } else if (std::abs(off.y()) < std::min(small, std::abs(off.x()))) {
                    place = {target.x(), request.start.y() + beside(off.y(), on.y())};
                }
            }
            TrackRoute route = routed(place, isSame && !previous->_busEnd);
            if (route.points.size() < 2) {
                return nullptr;
            }
            // Nor is a last stretch too short for all of them to turn into.
            if (ends.empty() && route.arrives && route.points.size() > 2 && lengthOf(route.points.back() - route.points[route.points.size() - 2]) < half) {
                route.points.pop_back();
                route.settled = std::min(route.settled, route.points.size() - 1);
            }
            return finish(std::move(route.points), route.arrives && ends.empty(), route.settled);
        };
        const auto way = [&](const std::shared_ptr<const BusStart>& start) -> WireRoutePtr {
            WireRoutePtr route = wayBy(start);
            if (!route || !isFirst || !_wholeSpine || !ends.empty() || finished({route})) {
                return route;
            }
            const auto openly = std::exchange(spine, _wholeSpine);
            WireRoutePtr round = wayBy(start);
            spine = openly;
            return round && finished({round}) ? round : route;
        };

        if (!isFirst) {
            // Of the bus as it started.
            WireRoutePtr route = wanted.after->_busStart ? way(wanted.after->_busStart) : nullptr;
            return route ? route : nowhere();
        }
        std::optional<Vector2d> last;
        if (previous && previous->_busStart) {
            last = previous->_busStart->end.way;
        }
        const std::vector<std::optional<Point2d>> joints(_joints.begin(), _joints.end());
        // The nearest way to the one it is to set off, if there is one.
        const Point2d towards = hasTangent ? wanted.start + tangent * 1e4 : target;

        // Whether any goes a long way round, as out through the gaps of a part and back to where the bus starts from.
        const auto isRound = [](const BusStart& start) {
            return std::ranges::any_of(start.end.fans, [](const auto& fan) {
                constexpr double round = 8;
                double far = 0;
                for (std::size_t i = 1; i < fan.size(); ++i) {
                    far += lengthOf(fan[i] - fan[i - 1]);
                }
                return !fan.empty() && far > lengthOf(fan.back() - fan.front()) * std::numbers::sqrt2 + round;
            });
        };
        WireRoutePtr denied = nullptr;
        bool isDeniedFine = false;

        // Where there isn't far to go, wires aren't brought together, only to go apart again: they go straight over.
        const Vector2d ahead = gatherWays(joints, towards, std::nullopt, square).front();
        const auto along = [&](const Point2d& point) {
            return ahead.dot(point - Point2d(0, 0));
        };
        const auto sideways = [&](const Point2d& point) {
            return Vector2d(-ahead.y(), ahead.x()).dot(point - Point2d(0, 0));
        };
        double furthest = -infinite, least = infinite, most = -infinite;
        for (const Point2d& joint : _joints) {
            furthest = std::max(furthest, along(joint));
            least = std::min(least, sideways(joint));
            most = std::max(most, sideways(joint));
        }
        const auto straight = [&](double part, const std::vector<Point2d>& others) -> WireRoutePtr {
            std::vector<Point2d> places;
            for (std::size_t i = 0; i < _joints.size(); ++i) {
                places.push_back(others.empty() ? _joints[i] : _joints[i] + (others[i] - _joints[i]) * part);
            }
            const auto start = straightStartGoing(ahead, places, corners);
            return start ? way(start) : nullptr;
        };
        const auto over = [&]() -> WireRoutePtr {
            std::vector<Point2d> others;
            for (std::size_t i = 0; i < ends.size(); ++i) {
                others.push_back(ends[i].value_or(_joints[i]));
            }
            for (const double part : {0.0, 1.0, 0.5}) {
                if (WireRoutePtr route = straight(part, others)) {
                    return route;
                }
            }
            return nullptr;
        };
        // How long all its wires are.
        const auto lengthOfAll = [&](const WireRoutePtr& route) {
            double all = 0;
            for (const WireRoutePtr& wire : finished({route}).value_or(WireRoutes())) {
                if (wire->path) {
                    all += lengthOf(*wire->path);
                }
            }
            return all;
        };
        // What going together is worth, for each millimetre of what they would take each by itself.
        constexpr double togetherWorth = 1.25;
        // And how much longer than straight there is too long where not all of them can go by themselves, to compare it with.
        constexpr double tooLong = 1.6;
        // Whether it goes a long way round to what it ends on.
        const auto isLong = [&](const WireRoutePtr& route, double times) {
            double least = 0;
            for (std::size_t i = 0; i < ends.size(); ++i) {
                const double x = std::abs(ends[i]->x() - _joints[i].x()), y = std::abs(ends[i]->y() - _joints[i].y());
                least += square ? x + y : std::max(x, y) + (std::numbers::sqrt2 - 1) * std::min(x, y);
            }
            return lengthOfAll(route) > least * times;
        };
        // And each by itself wouldn't. Where they can't all go by themselves, it is only if it goes `times` as far as straight there.
        const auto isDetour = [&](const WireRoutePtr& route, double times = infinite) {
            if (!isLong(route, togetherWorth)) {
                return false;
            }
            const double all = lengthOfAll(route);
            if (std::isinf(times)) {
                WireRoutePtr other = each();
                return other && all > lengthOfAll(other) * togetherWorth;
            }
            const auto ways = waysFrom(_joints, ends, std::nullopt, 0, square);
            if (std::ranges::any_of(std::views::iota(std::size_t(0), ends.size()), [&](std::size_t i) { return ends[i] && (*ways)[i].empty(); })) {
                return isLong(route, times);
            }
            WireRoutePtr other = routeOf(ways, target, corners);
            return finished({other}) ? all > lengthOfAll(other) * togetherWorth : isLong(route, times);
        };
        // Together as soon as they can be, straight ahead, before `nearest`.
        const auto bundled = [&](double nearest) -> WireRoutePtr {
            for (int further = 0; further < static_cast<int>(std::size(furtherOn)); ++further) {
                const auto start = startGoing(ahead, further, 0, corners);
                if (!start) {
                    continue;
                }
                if (along(start->end.turn) > nearest) {
                    return nullptr;
                }
                WireRoutePtr route = way(start);
                if (route && route->arrives && finished({route})) {
                    return route;
                }
            }
            return nullptr;
        };
        // Whether any of its wires goes on past where it turns off, only to come back.
        const auto turnsBack = [&](const WireRoutePtr& route) {
            for (const WireRoutePtr& wire : finished({route}).value_or(WireRoutes())) {
                if (!wire->path) {
                    continue;
                }
                const auto& points = wire->path->points;
                for (std::size_t i = 2; i < points.size(); ++i) {
                    const Vector2d a = points[i - 1] - points[i - 2], b = points[i] - points[i - 1];
                    if (a.dot(b) < -0.999 * lengthOf(a) * lengthOf(b)) {
                        return true;
                    }
                    // Likewise right beside where it went.
                    if (i + 1 == points.size() || lengthOf(b) > wire->width * 2) {
                        continue;
                    }
                    const Vector2d c = points[i + 1] - points[i];
                    if (a.dot(c) < -0.999 * lengthOf(a) * lengthOf(c)) {
                        return true;
                    }
                }
            }
            return false;
        };
        // Together from near what they start from to near what they end on, whichever way they go from the one and come to the other: the best of all of those.
        const auto grouped = [&]() -> WireRoutePtr {
            // What each millimetre that they go by themselves, and each corner of the bus, is worth of going together.
            constexpr double apart = 1.3, corner = 1;
            const auto wires = static_cast<double>(_nets.size());
            const auto costOf = [&](const std::vector<std::vector<Point2d>>& fans) {
                double far = 0;
                for (const auto& fan : fans) {
                    for (std::size_t i = 1; i < fan.size(); ++i) {
                        far += lengthOf(fan[i] - fan[i - 1]);
                    }
                }
                return far * apart;
            };
            const auto leastFrom = [&](const Point2d& a, const Point2d& b) {
                const double x = std::abs(a.x() - b.x()), y = std::abs(a.y() - b.y());
                return square ? x + y : std::max(x, y) + (std::numbers::sqrt2 - 1) * std::min(x, y);
            };
            // Only across the row that they are in, or along it: it can turn from there at once.
            std::vector<Vector2d> outs = gatherWays(joints, towards, std::nullopt, square), ins = gatherWays(ends, _joints.front(), std::nullopt, square);
            for (auto* each : {&outs, &ins}) {
                const Vector2d best = each->front();
                std::erase_if(*each, [&](const Vector2d& other) {
                    const double part = std::abs(best.dot(other));
                    return part > 0.1 && part < 0.9;
                });
            }
            // Their lanes in the order that they are in along or across either end, or that they are named in, from one side or the other.
            std::vector<std::vector<std::size_t>> orders;
            const auto add = [&](std::vector<std::size_t> order) {
                for (int back = 0; back < 2; ++back) {
                    if (std::ranges::find(orders, order) == orders.end()) {
                        orders.push_back(order);
                    }
                    std::ranges::reverse(order);
                }
            };
            std::vector<std::size_t> named(_nets.size());
            std::iota(named.begin(), named.end(), 0);
            add(named);
            for (const auto* row : {&joints, &ends}) {
                const Vector2d on = row == &joints ? outs.front() : ins.front();
                for (const Vector2d& way : {on, Vector2d(-on.y(), on.x())}) {
                    std::vector<std::size_t> order = named;
                    // Those side by side are in no order that way.
                    const auto at = [&](std::size_t i) {
                        return std::round(way.dot(*(*row)[i] - Point2d(0, 0)) * 100);
                    };
                    std::ranges::stable_sort(order, {}, at);
                    if (std::ranges::adjacent_find(order, {}, at) == order.end()) {
                        add(order);
                    }
                }
            }
            // Only the lanes of each, to find what they end on by.
            std::vector<std::shared_ptr<const BusStart>> laid;
            for (const auto& order : orders) {
                auto lanes = std::make_shared<BusStart>();
                lanes->nets = _nets;
                lanes->lanes = _lanes;
                arrange(lanes->lanes, order);
                laid.push_back(std::move(lanes));
            }
            const std::size_t count = orders.size();
            std::vector<std::shared_ptr<const BusStart>> begun(outs.size() * count);
            std::vector<std::shared_ptr<const BusEnd>> ended(ins.size() * count);
            // Which of the orders have a way that is simple at either end: another is most likely no way at all, and takes long to be found so. Nor is another way
            // likely to be better at that end; but where both ends have one, the best way out of each may be.
            std::vector<char> isBegun(count, 0), isEnded(count, 0), isLikely(count, 0);
            struct Way {
                std::shared_ptr<const BusStart> start;
                std::shared_ptr<const BusEnd> end;
                double fans = 0, least = 0;
            };
            // The simple ones, then those soon found, then any for the likely orders, and then any at all.
            for (int effort = 0; effort < 4; ++effort) {
                const auto isTried = [&](bool isStart, std::size_t n) {
                    return effort == 0 || effort == 3 ||
                           (isLikely[n % count] != 0 &&
                            ((isStart ? isBegun : isEnded)[n % count] == 0 || (n < count && isBegun[n % count] != 0 && isEnded[n % count] != 0)));
                };
                const std::size_t starts = begun.size();
                geo::forEachIndex(starts + ended.size(), [&](std::size_t n) {
                    const bool isStart = n < starts;
                    const std::size_t of = isStart ? n : n - starts;
                    if (!isTried(isStart, of) || (isStart ? begun[of] != nullptr : ended[of] != nullptr)) {
                        return;
                    }
                    for (int further = 0; further < static_cast<int>(std::size(furtherOn)); ++further) {
                        if (isStart) {
                            begun[of] =
                                startGoing(outs[of / count], further, 0, orders[of % count], static_cast<Gathering::Effort>(std::min(effort, 2)), corners);
                        } else {
                            ended[of] = endOf(laid[of % count], ends, ins[of / count], further, static_cast<Gathering::Effort>(std::min(effort, 2)), corners);
                        }
                        if (isStart ? begun[of] != nullptr : ended[of] != nullptr) {
                            break;
                        }
                    }
                });
                if (effort == 0) {
                    for (std::size_t n = 0; n < begun.size(); ++n) {
                        isBegun[n % count] |= begun[n] ? 1 : 0;
                    }
                    for (std::size_t n = 0; n < ended.size(); ++n) {
                        isEnded[n % count] |= ended[n] ? 1 : 0;
                    }
                    for (std::size_t n = 0; n < count; ++n) {
                        isLikely[n] = isBegun[n] | isEnded[n];
                    }
                    if (std::ranges::none_of(isLikely, [](char each) { return each != 0; })) {
                        std::ranges::fill(isLikely, 1);
                    }
                }
                std::vector<Way> ways;
                for (std::size_t a = 0; a < begun.size(); ++a) {
                    if (!begun[a]) {
                        continue;
                    }
                    for (std::size_t b = a % count; b < ended.size(); b += count) {
                        if (!ended[b]) {
                            continue;
                        }
                        const double fans = costOf(begun[a]->end.fans) + costOf(ended[b]->fans);
                        ways.push_back({begun[a], ended[b], fans, fans + wires * leastFrom(begun[a]->end.middle, ended[b]->middle)});
                    }
                }
                std::ranges::stable_sort(ways, {}, &Way::least);
                WireRoutePtr best = nullptr;
                double least = infinite;
                constexpr std::size_t most = 24;
                for (std::size_t n = 0; n < std::min(ways.size(), most) && ways[n].least < least; ++n) {
                    const Way& each = ways[n];
                    // The pointer only says what it ends on, not how it gets there.
                    const TrackRequest request{
                        .start = each.start->end.turn,
                        .end = each.end->turn,
                        .half = each.start->lanes.reach(),
                        .heading = each.start->end.way,
                        .guide = {},
                        .tolerance = std::max(wanted.tolerance, 0.01),
                        .previous = {},
                        .settled = 0,
                        .isSquare = square,
                        .isQuick = true};
                    if (isShutIn(*spine, request)) {
                        continue;
                    }
                    TrackRoute route = routeTrack(*spine, request);
                    if (!route.arrives || route.points.empty()) {
                        continue;
                    }
                    const Vector2d arriving = route.points.size() > 1 ? route.points.back() - route.points[route.points.size() - 2] : *request.heading;
                    if (arriving.dot(each.end->way) > 1e-6) {
                        continue;
                    }
                    route.points.insert(route.points.begin(), each.start->end.middle);
                    route.points.push_back(each.end->middle);
                    double cost = each.fans;
                    for (std::size_t i = 1; i < route.points.size(); ++i) {
                        cost += wires * (lengthOf(route.points[i] - route.points[i - 1]) + corner);
                    }
                    if (cost >= least) {
                        continue;
                    }
                    for (Point2d& point : route.points) {
                        point = {std::round(point.x() * 1e6) / 1e6, std::round(point.y() * 1e6) / 1e6};
                    }
                    const NewRoute whole = made(route.points, true, 0);
                    whole->_busStart = each.start;
                    whole->_busEnd = each.end;
                    if (!finished({whole}) || turnsBack(whole)) {
                        continue;
                    }
                    best = whole;
                    least = cost;
                }
                // A simple one is as good as any only if it goes the best way out of both.
                const bool isBest = best && ((best->_busStart->end.way.dot(outs.front()) > 0.99 && best->_busEnd->way.dot(ins.front()) > 0.99));
                if (isBest && !isDetour(best, tooLong)) {
                    return best;
                }
                // Where the best way out of both can be had, but not all of the way between those, it may be from further on than they are first.
                if (best && best->_busStart->end.way.dot(outs.front()) < 0.99) {
                    const bool isOpen = std::ranges::any_of(std::views::iota(std::size_t(0), count), [&](std::size_t n) { return begun[n] && ended[n]; });
                    WireRoutePtr direct = isOpen ? bundled(infinite) : nullptr;
                    if (direct && lengthOfAll(direct) < lengthOfAll(best)) {
                        return direct;
                    }
                }
                // Looking for longer wouldn't find one much shorter.
                if (effort > 0 && best) {
                    return isDetour(best, tooLong) ? nullptr : best;
                }
            }
            return nullptr;
        };
        // Where they can't simply be brought together and go apart again, all the ways that they could go as one are thought of before any other: looking for one
        // where there is none takes long.
        if (!ends.empty() && !_isFar && !_given && !_isMoot && !hasTangent && std::ranges::all_of(ends, [](const auto& end) { return end.has_value(); })) {
            std::shared_ptr<const BusStart> simple;
            for (int further = 0; !simple && further < static_cast<int>(std::size(furtherOn)); ++further) {
                simple = startGoing(ahead, further, 0, {}, Gathering::Effort::simple, corners);
            }
            const auto ins = gatherWays(ends, simple ? simple->end.turn : _joints.front(), std::nullopt, square);
            if (!simple || !endOf(simple, ends, ins.front(), 0, Gathering::Effort::simple, corners)) {
                double nearest = infinite;
                for (const auto& end : ends) {
                    nearest = std::min(nearest, along(*end));
                }
                if (nearest > furthest && (!simple || nearest - furthest < (along(simple->end.middle) - furthest + width() / 2) * 2)) {
                    if (WireRoutePtr route = over()) {
                        return route;
                    }
                }
                if (WireRoutePtr route = grouped()) {
                    return route;
                }
            }
        }
        // Likewise on the way there, in the order that they are most likely to end in.
        if (ends.empty() && !_isFar && !_given && !_isMoot && !hasTangent) {
            bool isSimple = false;
            for (int further = 0; !isSimple && further < static_cast<int>(std::size(furtherOn)); ++further) {
                isSimple = startGoing(ahead, further, 0, {}, Gathering::Effort::simple, corners) != nullptr;
            }
            if (!isSimple) {
                // Whichever way takes least, all told; that it goes already is better than one about as good.
                const auto outs = gatherWays(joints, towards, std::nullopt, square);
                std::vector<Vector2d> tried;
                for (const Vector2d& out : outs) {
                    if (const double part = std::abs(ahead.dot(out)); (part < 0.1 || part > 0.9) && out.dot(target - _joints.front()) > 0) {
                        tried.push_back(out);
                    }
                }
                std::vector<std::shared_ptr<const BusStart>> begun(tried.size());
                for (const auto effort : {Gathering::Effort::hasty, Gathering::Effort::whole}) {
                    geo::forEachIndex(begun.size(), [&](std::size_t n) { begun[n] = orderlyStartGoing(tried[n], target, effort, corners); });
                    if (std::ranges::any_of(begun, [](const auto& start) { return start != nullptr; })) {
                        break;
                    }
                }
                const auto costOf = [&](const std::shared_ptr<const BusStart>& start) {
                    if (!start || isRound(*start)) {
                        return static_cast<double>(infinite);
                    }
                    double far = 0;
                    for (const auto& fan : start->end.fans) {
                        far += lengthOfWay(fan);
                    }
                    const Point2d& middle = start->end.middle;
                    const double x = std::abs(target.x() - middle.x()), y = std::abs(target.y() - middle.y());
                    constexpr double same = 0.9;
                    return (far + static_cast<double>(_nets.size()) * (square ? x + y : std::max(x, y) + (std::numbers::sqrt2 - 1) * std::min(x, y))) *
                           (previous && previous->_busStart == start ? same : 1);
                };
                std::ranges::stable_sort(begun, {}, costOf);
                WireRoutePtr nearest = nullptr;
                for (const auto& start : begun) {
                    if (std::isinf(costOf(start))) {
                        break;
                    }
                    WireRoutePtr route = way(start);
                    // One that doesn't get there may turn, at its end, where there isn't room for all of them to.
                    for (std::vector<Point2d> points = route && !route->arrives ? route->points : std::vector<Point2d>();
                         points.size() > 2 && !finished({route});) {
                        points.pop_back();
                        const NewRoute shorter = made(points, false, 0);
                        shorter->_busStart = start;
                        route = shorter;
                    }
                    if (!route || !finished({route})) {
                        continue;
                    }
                    if (route->arrives) {
                        return route;
                    }
                    // Where none gets there, the best goes as near as it can, unless that is nowhere near.
                    const auto fromJoints = [&](const Point2d& point) {
                        return std::ranges::min(_joints | std::views::transform([&](const Point2d& joint) { return lengthOf(joint - point); }));
                    };
                    if (!nearest && (fromJoints(target) < fromJoints(start->end.turn) || lengthOf(route->points.back() - target) < fromJoints(target) / 2)) {
                        nearest = route;
                    }
                }
                if (nearest) {
                    return nearest;
                }
            }
        }
        // Past what is near them, if there isn't room at once.
        std::shared_ptr<const BusStart> together;
        for (int further = 0; !together && further < static_cast<int>(std::size(furtherOn)); ++further) {
            together = startGoing(ahead, further, 0, corners);
        }
        const double reach = width() / 2;
        // What bringing them together takes, and as much of the bus as is worth it.
        const double run = together ? along(together->end.middle) - furthest + reach : infinite;
        bool isOver = false;
        if (!ends.empty()) {
            double nearest = infinite;
            for (const auto& end : ends) {
                nearest = end ? std::min(nearest, along(*end)) : nearest;
            }
            isOver = nearest > furthest && nearest - furthest < run * 2;
            if (isOver) {
                // Those with nothing there would only get in the way.
                const bool isSome = std::ranges::any_of(ends, [](const auto& end) { return !end; });
                if (WireRoutePtr route = isSome ? each() : over()) {
                    return route;
                }
                WireRoutePtr asOne = isSome ? nullptr : bundled(nearest);
                WireRoutePtr other = isSome ? over() : each();
                if (asOne && (!other || lengthOfAll(asOne) < lengthOfAll(other) * togetherWorth)) {
                    return asOne;
                }
                if (other) {
                    return other;
                }
                if (_given) {
                    return nowhere();
                }
            }
        } else if (const double far = along(target) - furthest; far > 1e-3 && sideways(target) > least - reach && sideways(target) < most + reach) {
            const double room = roomGoing(ahead, std::min(run * 2, 25.0));
            if (far < room && room < run * 2) {
                if (WireRoutePtr route = straight(0, {})) {
                    return route;
                }
            }
            // Past what is there, through its own pads if that is what it is, they are brought together once they are past it.
            if (far >= room && room < std::min(run * 2, 25.0)) {
                for (int past = 0; past < 4; ++past) {
                    const auto start = startGoing(ahead, 0, room + past * 1.5, corners);
                    if (!start || along(start->end.middle) - furthest < room + 1) {
                        continue;
                    }
                    WireRoutePtr route = way(start);
                    if (!route || !finished({route})) {
                        continue;
                    }
                    if (!isRound(*start)) {
                        return route;
                    }
                    denied = route;
                    isDeniedFine = route->arrives;
                    break;
                }
            }
        }

        std::vector<Vector2d> setsOff = gatherWays(joints, towards, last, square);
        // It doesn't turn back.
        if (towards != target) {
            std::erase_if(setsOff, [&](const Vector2d& out) { return out.dot(tangent) < 0; });
        }
        // Further on the best way is better than any other, unless that is past where it is to go.
        if (!_isFar && !denied && !hasTangent && !ends.empty() && std::ranges::all_of(ends, [](const auto& end) { return end.has_value(); })) {
            double nearest = infinite;
            for (const auto& end : ends) {
                nearest = std::min(nearest, along(*end));
            }
            WireRoutePtr route = bundled(nearest);
            if (route && !isDetour(route)) {
                return route;
            }
            // Going round them together is better than each by itself.
            if (_wholeSpine) {
                return nowhere();
            }
            if (route) {
                return each();
            }
        }
        int ready = 0;
        for (int further = 0; !_isFar && !denied && further < static_cast<int>(std::size(furtherOn)); ++further) {
            for (const Vector2d& out : setsOff) {
                const auto start = startTowards(target, out, further, corners);
                if (!start) {
                    // Where the first won't do, all the others at once, which are then ready to be tried in turn: the first few, and then the rest.
                    const int some = further == 0 ? 1 : static_cast<int>(std::size(furtherOn));
                    if (ready < some) {
                        const int before = std::exchange(ready, some);
                        geo::forEachIndex(setsOff.size() * static_cast<std::size_t>(some - before), [&](std::size_t n) {
                            (void)startGoing(setsOff[n % setsOff.size()], before + static_cast<int>(n / setsOff.size()), 0, corners);
                        });
                    }
                    continue;
                }
                WireRoutePtr route = way(start);
                // One that doesn't get to what it is to end on is no better than going straight over.
                if (route && !route->arrives && !ends.empty() && !isOver) {
                    isOver = true;
                    if (WireRoutePtr direct = over()) {
                        return direct;
                    }
                    if (WireRoutePtr direct = each()) {
                        return direct;
                    }
                }
                const bool isFine = route && (!ends.empty() || finished({route}));
                // One that is stopped short by something other than what the pointer is on may get there if they come together further on.
                if (isFine && ((route->arrives && !isRound(*start)) || !ends.empty() || hasTangent ||
                               _spine->room(target, start->lanes.reach()) < start->lanes.reach() - 1e-6)) {
                    return route;
                }
                if (isFine) {
                    denied = route;
                    isDeniedFine = route->arrives;
                }
                if (route && !denied) {
                    denied = route;
                }
                if (route) {
                    break;
                }
            }
            if (denied) {
                break;
            }
        }
        // They can't all come together near what they start from. Further on, nearer the pointer, they may: each by its own way there, as through the gaps of a
        // part. On a grid, so that as the pointer goes on it is mostly the same one.
        if (ends.empty() && !hasTangent) {
            constexpr double grid = 2.5;
            Vector2d sum(0, 0);
            for (const Point2d& joint : _joints) {
                sum = sum + (joint - Point2d(0, 0));
            }
            const Point2d centre = Point2d(0, 0) + sum * (1 / static_cast<double>(_joints.size()));
            std::shared_ptr<const BusStart> best;
            std::size_t reached = 1;
            const auto outs = gatherWays(joints, towards, std::nullopt, square);
            for (std::size_t n = 0; n < std::min<std::size_t>(outs.size(), 2); ++n) {
                const Vector2d out = outs[n], beside(-out.y(), out.x());
                const auto onward = [&](const Point2d& point) {
                    return out.dot(point - Point2d(0, 0));
                };
                const auto aside = [&](const Point2d& point) {
                    return beside.dot(point - Point2d(0, 0));
                };
                double first = -infinite;
                for (const Point2d& joint : _joints) {
                    first = std::max(first, onward(joint));
                }
                for (int back = 0; back < 3; ++back) {
                    const double far = (std::floor((onward(target) - reach - first) / grid) - back) * grid;
                    if (far < grid) {
                        break;
                    }
                    for (const double sidelong : {std::round(aside(target) / grid) * grid, aside(centre)}) {
                        const auto start = startAt(Point2d(0, 0) + out * (first + far) + beside * sidelong, out, corners);
                        if (!start) {
                            continue;
                        }
                        const auto count = static_cast<std::size_t>(std::ranges::count_if(start->end.fans, [](const auto& fan) { return !fan.empty(); }));
                        if (count < _joints.size()) {
                            if (count > reached) {
                                reached = count;
                                best = start;
                            }
                            continue;
                        }
                        spine = spineClearOf(*start);
                        WireRoutePtr route = way(start);
                        if (route && finished({route})) {
                            return route;
                        }
                        // Kept to the way before, it may have corners too near together for all of them.
                        if (!previous || previous->_busStart != start) {
                            continue;
                        }
                        WireRoutePtr before = previous;
                        previous = nullptr;
                        route = way(start);
                        previous = before;
                        if (route && finished({route})) {
                            return route;
                        }
                    }
                }
            }
            // Which of them to do without is for what goes round the vias to find.
            if (best && !_whole.empty()) {
                return nowhere();
            }
            // Without those that can't get there.
            if (best && reached < _joints.size() && !isDeniedFine) {
                std::vector<std::size_t> own;
                for (std::size_t i = 0; i < _joints.size(); ++i) {
                    if (!best->end.fans[i].empty()) {
                        own.push_back(i);
                    }
                }
                std::shared_ptr<BusPath> some = pathOf(own);
                some->_isFar = true;
                {
                    std::lock_guard guard(_lock);
                    some = _partsOf.emplace(own, some).first->second;
                }
                WireRequest asked = wanted;
                asked.previous = previous && previous->_rest == some ? previous->_ofRest : nullptr;
                WireRoutePtr route = some->routeFrom(asked);
                WireRoutePtr whole = ofRest(route, some, nullptr);
                if (finished({whole})) {
                    return whole;
                }
            }
        }
        return denied ? denied : nowhere();
    }

    std::optional<WireRoutes> BusPath::finished(const WireRoutes& routes) {
        // It is asked for again and again: whether there is room, how long they are, and then to be shown.
        const WireRoute* only = routes.size() == 1 ? routes.front().get() : nullptr;
        if (only) {
            std::lock_guard guard(_lock);
            if (only->_finisher == _id) {
                return only->_finished;
            }
        }
        std::optional<WireRoutes> finished = newlyFinished(routes);
        if (only) {
            std::lock_guard guard(_lock);
            only->_finished = finished;
            only->_finisher = _id;
        }
        return finished;
    }

    std::optional<WireRoutes> BusPath::newlyFinished(const WireRoutes& routes) {
        if (routes.empty()) {
            return WireRoutes();
        }
        const WireRoutePtr &first = routes.front(), &last = routes.back();
        if (first->_rest) {
            WireRoutes rest;
            for (const WireRoutePtr& route : routes) {
                if (route->_rest != first->_rest) {
                    return std::nullopt;
                }
                rest.push_back(route->_ofRest);
            }
            auto ended = first->_ended ? finished({first->_ended}) : WireRoutes();
            const auto others = first->_rest->finished(rest);
            if (!ended || !others) {
                return std::nullopt;
            }
            ended->insert(ended->end(), others->begin(), others->end());
            return ended;
        }
        if (!first->_busStart) {
            return std::nullopt;
        }
        const BusStart& start = *first->_busStart;
        // The board may have been changed since it was started.
        if (start.nets != _nets) {
            return std::nullopt;
        }
        if (start.isWhole && routes.size() > 1) {
            return std::nullopt;
        }
        auto [points, curved] = joinedPoints(routes);
        auto made = finishedAlong(points, curved, *first, *last);
        // Where it goes back along itself none of its wires can turn, so it doesn't go there at all.
        while (!made && foldBack(points, curved, start.lanes.reach() * 2, last->_busEnd != nullptr)) {
            made = finishedAlong(points, curved, *first, *last);
        }
        return made;
    }

    /// The wires of a bus whose middle goes through `points`, `curved` being which of those are to be round, from what `first` starts from to what `last` ends on.
    std::optional<WireRoutes> BusPath::finishedAlong(std::vector<Point2d> points, std::vector<char> curved, const WireRoute& first, const WireRoute& last) {
        const BusStart& start = *first._busStart;
        CornerPath middle{std::move(points), {}};
        joinStraights(middle, curved);
        BusCourse course{std::move(middle), std::move(curved), start.end.fans, last._busEnd ? last._busEnd->fans : WireWays(), isRound(first.corners)};
        std::optional<WireRoutes> best = laidAlong(course, start, last, *_spine);
        // Where the bus turns to go along a row that it has only just come together from, or turns out of the way along one just before it goes apart, each wire
        // turns into its lane there by itself, rather than all of them coming together first.
        const auto lengthOfAll = [](const WireRoutes& wires) {
            double all = 0;
            for (const WireRoutePtr& wire : wires) {
                all += wire->path ? routing::lengthOf(*wire->path) : 0;
            }
            return all;
        };
        const TrackField open({});
        // The start again if it couldn't, as it may be that only the end had no room.
        std::array<bool, 2> isTurned{false, false};
        for (const bool isLast : {false, true, false}) {
            if (isTurned[isLast ? 1 : 0]) {
                continue;
            }
            for (const Beside where : {Beside::Forwards, Beside::Backwards, Beside::AsItGoes}) {
                auto turned = turnedAtOnce(course, start, isLast, where, false, last.corners);
                if (!turned) {
                    continue;
                }
                // Going where it did, about as long will do: corners that are round elsewhere make some difference.
                const double most = where == Beside::AsItGoes ? 1.02 : 1;
                // The bus as a whole has no room to go round right past what the nearest of its wires is on, but that wire has: so its corners are made as if there was
                // nothing in the way, as each wire is looked at by itself then, or if that won't do, only where the whole has room.
                auto wires = laidAlong(*turned, start, last, open);
                if (!wires) {
                    wires = laidAlong(*turned, start, last, *_spine);
                }
                // What is in the way may be past the end of the row, before the bus turns.
                if (!wires) {
                    if (auto past = turnedAtOnce(course, start, isLast, where, true, last.corners)) {
                        turned = std::move(past);
                        wires = laidAlong(*turned, start, last, open);
                        if (!wires) {
                            wires = laidAlong(*turned, start, last, *_spine);
                        }
                    }
                }
                if (wires && (!best || lengthOfAll(*wires) <= lengthOfAll(*best) * most)) {
                    best = std::move(wires);
                    course = std::move(*turned);
                    isTurned[isLast ? 1 : 0] = true;
                    break;
                }
            }
        }
        return best;
    }

    /// `course`, but with its wires going from what they start from, or if it `isLast`, end on, each into its lane along the row that those are in, where the
    /// bus turns as soon as they are together. It then goes on that way as `where` has it: as near the row as there is room for, one way along it or the other, to
    /// where that meets the way it went; or where it went along the row itself. If it `isPast`, that is as near as there
    /// is room for all the way there, and not only beside the row. None if it doesn't turn so, or can't.
    std::optional<BusPath::BusCourse> BusPath::turnedAtOnce(const BusCourse& course, const BusStart& start, bool isLast, Beside where, bool isPast,
                                                            WireCorners corners) const {
        const WireWays& fans = isLast ? course.endFans : course.startFans;
        if (start.isWhole || start.isStraight || fans.size() < 2 || std::ranges::any_of(fans, [](const auto& fan) { return fan.size() < 2; })) {
            return std::nullopt;
        }
        // From that end.
        std::vector<Point2d> points = course.spine.points;
        std::vector<char> curved = course.curved;
        if (isLast) {
            std::ranges::reverse(points);
            std::ranges::reverse(curved);
        }
        if (points.size() < 3) {
            return std::nullopt;
        }
        std::vector<std::optional<Point2d>> joints;
        for (const auto& fan : fans) {
            joints.emplace_back(fan.front());
        }
        const auto wayAt = [&](std::size_t i) {
            const Vector2d along = points[i + 1] - points[i];
            return along * (1 / lengthOf(along));
        };
        const auto cross = [](const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        };
        const Vector2d out = wayAt(0);
        // Whether it turns at `i` because it can by then: further on than it takes to, it goes that way for its own sake.
        constexpr double onward = 6;
        const auto isSoon = [&](std::size_t i) {
            return out.dot(points[i] - points[0]) <= start.lanes.reach() * 3 + onward;
        };
        // The way along the row, of those that a bus goes: from one side of the bus to the other.
        const auto [least, most] = std::ranges::minmax_element(start.lanes.offsets);
        const Vector2d row =
            *joints[static_cast<std::size_t>(most - start.lanes.offsets.begin())] - *joints[static_cast<std::size_t>(least - start.lanes.offsets.begin())];
        const double turn = isSquare(corners) ? std::numbers::pi / 2 : std::numbers::pi / 4, angle = std::round(std::atan2(row.y(), row.x()) / turn) * turn;
        const Vector2d along(std::cos(angle), std::sin(angle));

        Gathering how{.isLast = isLast, .isSquare = isSquare(corners), .radius = radiusFor(corners), .isStraight = true, .isBesideRow = true};
        Vector2d way = where == Beside::Backwards ? along * -1.0 : along;
        // The first of its points that it still goes to.
        std::size_t next = 1;
        if (where == Beside::AsItGoes) {
            while (next + 1 < points.size() && std::abs(cross(along, wayAt(next))) > 0.01) {
                ++next;
            }
            if (next + 1 >= points.size() || !isSoon(next)) {
                return std::nullopt;
            }
            way = wayAt(next);
            how.line = points[next];
            ++next;
        }
        // The vias too, which are what it goes beside.
        const auto& around = _whole.empty() ? clearings() : _whole;
        auto end = gather(joints, start.lanes, way, how, around, *_spine);
        if (!end) {
            return std::nullopt;
        }
        std::vector<Point2d> path{end->middle};
        std::vector<char> round{0};
        if (where == Beside::AsItGoes) {
            if (isPast || way.dot(points[next] - end->middle) < 1e-3) {
                return std::nullopt;
            }
        } else {
            // On to the first of its stretches after the one that it sets off by which that meets.
            const std::size_t after = next;
            for (;; ++next) {
                if (next + 1 >= points.size() || !isSoon(next)) {
                    return std::nullopt;
                }
                const Vector2d on = wayAt(next);
                const double across = cross(way, on);
                if (std::abs(across) < 0.01) {
                    continue;
                }
                const Point2d corner = end->middle + way * (cross(points[next] - end->middle, on) / across);
                if (way.dot(corner - end->middle) > 1e-3 && on.dot(points[next + 1] - corner) > 1e-3) {
                    if (isPast && how.onward <= 0) {
                        // To about where the nearest to the row turns.
                        double furthest = way.dot(*joints.front() - corner);
                        for (const auto& joint : joints) {
                            furthest = std::max(furthest, way.dot(*joint - corner));
                        }
                        how.onward = -furthest - start.lanes.reach();
                        if (how.onward <= 0 || !(end = gather(joints, start.lanes, way, how, around, *_spine))) {
                            return std::nullopt;
                        }
                        path = {end->middle};
                        next = after - 1;
                        continue;
                    }
                    path.push_back(corner);
                    round.push_back(curved[next]);
                    ++next;
                    break;
                }
            }
        }
        path.insert(path.end(), points.begin() + static_cast<std::ptrdiff_t>(next), points.end());
        round.insert(round.end(), curved.begin() + static_cast<std::ptrdiff_t>(next), curved.end());
        if (isLast) {
            std::ranges::reverse(path);
            std::ranges::reverse(round);
        }
        BusCourse turned{{std::move(path), {}}, std::move(round), course.startFans, course.endFans, course.isStartRound};
        (isLast ? turned.endFans : turned.startFans) = end->fans;
        joinStraights(turned.spine, turned.curved);
        return turned;
    }

    /// Has the first and last corners of `spine`, round for the bus as a whole, no wider than leaves each of its wires room to turn round out of its lane before
    /// them, as roundly as the innermost goes round those: else the last to come in beside a row would have to turn there sharply. Whether they all have.
    bool BusPath::leaveRoomToTurn(CornerPath& spine, const BusCourse& course, const BusLanes& lanes, bool isEndRound, const TrackField& room) const {
        if (spine.points.size() < 3) {
            return true;
        }
        bool isRoom = true;
        const auto cross = [](const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        };
        const auto wayTo = [](const Point2d& from, const Point2d& to) {
            return (to - from) * (1 / lengthOf(to - from));
        };
        // For each millimetre of the radius of a corner, how far before it that starts.
        const auto tangentOf = [&](const Vector2d& in, const Vector2d& out) {
            return std::abs(cross(in, out)) / (1 + in.dot(out));
        };
        const double reach = lanes.reach();
        for (const bool isLast : {false, true}) {
            const WireWays& fans = isLast ? course.endFans : course.startFans;
            if (fans.size() != lanes.count()) {
                continue;
            }
            const double widest = (isLast ? isEndRound : course.isStartRound) ? radiusFor(WireCorners::SquareRound) : 0;
            const std::size_t end = isLast ? spine.points.size() - 1 : 0, at = isLast ? end - 1 : 1, after = isLast ? at - 1 : 2;
            const double radius = spine.radii[at];
            if (radius <= reach) {
                continue;
            }
            // Out from the row.
            const Vector2d way = wayTo(spine.points[end], spine.points[at]), on = wayTo(spine.points[at], spine.points[after]);
            const double tangent = tangentOf(way, on), side = cross(way, on) > 0 ? 1 : -1;
            const Vector2d aside(-way.y(), way.x());
            double innermost = 0;
            std::vector<double> inwards;
            for (const double offset : lanes.offsets) {
                inwards.push_back((isLast ? -offset : offset) * side);
                innermost = std::max(innermost, inwards.back());
            }
            double most = radius;
            for (std::size_t i = 0; i < fans.size(); ++i) {
                const auto& fan = fans[i];
                if (fan.empty()) {
                    continue;
                }
                // Where it turns into its lane, or else starts, and how round it can be there.
                std::size_t turn = 0;
                double own = 0, before = 0;
                for (std::size_t j = fan.size(); turn == 0 && j-- > 1;) {
                    const double size = lengthOf(fan[j] - fan[j - 1]);
                    if (size > 1e-6 && std::abs(cross(wayTo(fan[j - 1], fan[j]), way)) > 1e-3) {
                        turn = j;
                        own = tangentOf(wayTo(fan[j - 1], fan[j]), way);
                        before = std::min(widest, (j > 1 ? size / 2 : size) / own);
                    }
                }
                const Point2d corner = spine.points[at] + aside * (inwards[i] * side) + way * (inwards[i] * -tangent);
                const double length = way.dot(corner - fan[turn]);
                double fits = (length - before * own) / tangent + inwards[i];
                if (fits - innermost < before) {
                    fits = (length + inwards[i] * tangent + innermost * own) / (tangent + own);
                }
                most = std::min(most, fits);
            }
            if (most >= radius - 1e-9) {
                continue;
            }
            if (most <= innermost + 0.01) {
                isRoom = false;
                continue;
            }
            CornerPath tighter = spine;
            std::vector<char> only(spine.points.size(), 0);
            only[at] = 1;
            roundCorners(tighter, only, most, 0, reach, room);
            if (tighter.radii[at] > innermost) {
                spine = std::move(tighter);
            } else {
                isRoom = false;
            }
        }
        return isRoom;
    }

    /// The wires of a bus along `course`, as `last` ends, its corners round where the whole of it has room in `room`; none if there isn't room for the wires.
    std::optional<WireRoutes> BusPath::laidAlong(const BusCourse& course, const BusStart& start, const WireRoute& last, const TrackField& room) const {
        bool isTight = false;
        auto wires = laidAlong(course, start, last, room, Corners::Shared, isTight);
        if (!wires) {
            wires = laidAlong(course, start, last, room, Corners::WholeFirst, isTight);
        }
        // Each by itself only where they can go together too: the bus may be gone on with from here, and there might be no room for that otherwise.
        if (wires && isTight) {
            if (auto each = laidAlong(course, start, last, room, Corners::EachWhereTight, isTight)) {
                return each;
            }
        }
        return wires;
    }

    /// As that, its corners only as `how` has them. `isTight` is set if the innermost of its wires goes hardly round any of them that is about one centre.
    std::optional<WireRoutes> BusPath::laidAlong(const BusCourse& course, const BusStart& start, const WireRoute& last, const TrackField& room, Corners how,
                                                 bool& isTight) const {
        const BusLanes& lanes = start.lanes;
        CornerPath spine = course.spine;
        std::vector<char> curved = course.curved;
        const double reach = lanes.reach(), widest = std::ranges::max(lanes.half) * 2;
        // About the same centres, so that they stay as far apart; so none is so tight that the innermost has none.
        const double most = _radius.value_or(std::max(widest * curveWidths, leastCurve)) + reach;
        // Its wires can go straight on from where it starts and ends, to where the first of them turns off: its corners there have that room too, if each wire has.
        const auto roundOff = [&](CornerPath& path, const std::vector<char>& wanted) {
            // Those that each go their own way are in no lanes.
            if (start.isWhole || path.points.size() < 3 || how == Corners::WholeFirst) {
                roundCorners(path, wanted, most, reach, reach, room);
                return;
            }
            CornerPath longer = path;
            bool isLonger = false;
            for (const bool isLast : {false, true}) {
                const WireWays& fans = isLast ? course.endFans : course.startFans;
                Point2d& end = isLast ? longer.points.back() : longer.points.front();
                const Point2d& next = isLast ? path.points[path.points.size() - 2] : path.points[1];
                const Vector2d out = (end - next) * (1 / lengthOf(end - next));
                double further = 0;
                for (const auto& fan : fans) {
                    if (!fan.empty()) {
                        further = std::max(further, out.dot(fan.front() - end));
                    }
                }
                end = end + out * further;
                isLonger = isLonger || further > 0;
            }
            if (isLonger) {
                roundCorners(longer, wanted, most, reach, reach, room);
                longer.points.front() = path.points.front();
                longer.points.back() = path.points.back();
                if (leaveRoomToTurn(longer, course, lanes, isRound(last.corners), room)) {
                    path = std::move(longer);
                    return;
                }
            }
            roundCorners(path, wanted, most, reach, reach, room);
            leaveRoomToTurn(path, course, lanes, isRound(last.corners), room);
        };
        CornerPath joined = spine;
        std::vector<char> joinedCurved = curved;
        joinCorners(joined, joinedCurved, reach);
        roundOff(joined, joinedCurved);
        // Those joined have to be round, or go further than the way found.
        if (joined.points.size() < spine.points.size() && std::ranges::all_of(std::views::iota(std::size_t(1), joined.points.size() - 1), [&](std::size_t i) {
                return joined.radii[i] > 0 || std::ranges::find(spine.points, joined.points[i]) != spine.points.end();
            })) {
            spine = std::move(joined);
            curved = std::move(joinedCurved);
        } else {
            roundOff(spine, curved);
        }
        // Where the innermost would hardly be round, there being no room for the outermost to go as far round as that takes, each goes round by itself.
        const double widestOfEach = radiusFor(WireCorners::SquareRound);
        std::vector<char> isEachRound(spine.points.size(), 0);
        for (std::size_t i = 1; i + 1 < spine.points.size() && !start.isWhole; ++i) {
            const Vector2d in = spine.points[i] - spine.points[i - 1], out = spine.points[i + 1] - spine.points[i];
            const double side = in.x() * out.y() - in.y() * out.x() > 0 ? 1 : -1;
            double innermost = 0;
            for (const double offset : lanes.offsets) {
                innermost = std::max(innermost, offset * side);
            }
            if (curved[i] && spine.radii[i] - innermost < widestOfEach / 2) {
                isTight = true;
                if (how == Corners::EachWhereTight) {
                    spine.radii[i] = 0;
                    isEachRound[i] = 1;
                }
            }
        }

        std::vector<CornerPath> wires;
        std::vector<std::vector<char>> wanted;
        for (std::size_t i = 0; i < lanes.count(); ++i) {
            auto lane = start.isWhole ? std::optional(CornerPath()) : besides(spine, lanes.offsets[i]);
            if (!lane) {
                return std::nullopt;
            }
            CornerPath wire;
            std::vector<char> round;
            const auto add = [&](const Point2d& point, double radius, bool isRound) {
                if (!wire.points.empty() && lengthOf(point - wire.points.back()) <= 1e-6) {
                    // Where it leaves its lane right at the end of that, it turns there all the same.
                    round.back() = static_cast<char>(round.back() || isRound);
                    return;
                }
                wire.points.push_back(point);
                wire.radii.push_back(radius);
                round.push_back(isRound);
            };
            for (const Point2d& point : course.startFans[i]) {
                add(point, 0, course.isStartRound);
            }
            for (std::size_t j = 0; j < lane->points.size(); ++j) {
                add(lane->points[j], lane->radii[j], lane->points.size() == isEachRound.size() && isEachRound[j]);
            }
            if (!course.endFans.empty() && !course.endFans[i].empty()) {
                for (const Point2d& point : course.endFans[i] | std::views::reverse) {
                    add(point, 0, isRound(last.corners));
                }
            }
            // Straight on through where they came together is no corner.
            joinStraights(wire, round);
            // Nor does one go on past where it turns off, only to come back.
            CornerPath shorter = wire;
            if (cutBack(shorter, lanes.half[i], true)) {
                const auto flat = shorter.flattened(flatness / 4);
                const auto& field = _whole.empty() ? _fields[i].field : _whole[i];
                if (std::ranges::all_of(std::views::iota(std::size_t(1), flat.size()),
                                        [&](std::size_t j) { return field->isClear(flat[j - 1], flat[j], lanes.half[i] - flatness / 2); })) {
                    wire = std::move(shorter);
                    round.assign(wire.points.size(), 0);
                    for (std::size_t j = 1; j + 1 < round.size(); ++j) {
                        round[j] = wire.radii[j] <= 0 && isRound(last.corners);
                    }
                }
            }
            wires.push_back(std::move(wire));
            wanted.push_back(std::move(round));
        }

        if (!_whole.empty()) {
            std::vector<std::size_t> order(wires.size());
            std::iota(order.begin(), order.end(), 0);
            // Those that each go their own way are as they start.
            const Vector2d row = _joints.back() - _joints.front();
            std::ranges::stable_sort(order, {}, [&](std::size_t i) { return start.isWhole ? row.dot(_joints[i] - _joints.front()) : lanes.offsets[i]; });
            if (!wobble(wires, wanted, lanes.half, lanes.apart, order, _whole, isSquare(last.corners), isRound(last.corners))) {
                return std::nullopt;
            }
        }

        // Each clear of the board and of the others, first with the corners where they come together sharp.
        std::vector<std::vector<Point2d>> flat;
        for (const CornerPath& wire : wires) {
            flat.push_back(wire.flattened(flatness / 4));
        }
        const auto fieldOf = [&](std::size_t i) {
            std::vector<TrackObstacle> others;
            for (std::size_t j = 0; j < wires.size(); ++j) {
                // What flattening arcs takes off.
                if (j != i && flat[j].size() > 1) {
                    others.push_back(trackObstacle(flat[j], lanes.half[j], lanes.apart[i][j] - flatness));
                }
            }
            return TrackField(std::move(others), _whole.empty() ? _fields[i].field : _whole[i]);
        };
        for (std::size_t i = 0; i < wires.size(); ++i) {
            if (flat[i].size() < 2) {
                continue;
            }
            const TrackField field = fieldOf(i);
            for (std::size_t j = 1; j < flat[i].size(); ++j) {
                if (!field.isClear(flat[i][j - 1], flat[i][j], lanes.half[i] - flatness / 2)) {
                    return std::nullopt;
                }
            }
        }
        // Then with what of those can be round. One is in the way of the next until it is round itself, so they are gone over both ways.
        for (int pass = 0; pass < 3; ++pass) {
            bool isChanged = false;
            for (std::size_t n = 0; n < wires.size(); ++n) {
                const std::size_t i = pass % 2 ? wires.size() - 1 - n : n;
                if (std::ranges::none_of(wanted[i], [](char each) { return each != 0; })) {
                    continue;
                }
                const std::vector<double> before = wires[i].radii;
                roundCorners(wires[i], wanted[i], _radius.value_or(std::max(lanes.half[i] * 2 * curveWidths, leastCurve)), 0, lanes.half[i], fieldOf(i));
                if (wires[i].radii == before) {
                    continue;
                }
                isChanged = true;
                flat[i] = wires[i].flattened(flatness / 4);
            }
            if (!isChanged) {
                break;
            }
        }
        WireRoutes finished;
        for (std::size_t i = 0; i < wires.size(); ++i) {
            if (wires[i].points.size() < 2) {
                continue;
            }
            const NewRoute wire = wireAlong(std::move(wires[i]), lanes.half[i] * 2, _nets[i], last);
            wire->isOfBus = true;
            finished.push_back(wire);
        }
        return finished;
    }

    std::optional<WireRoutes> BusPath::finishedAlong(std::vector<Point2d> points, double width, std::shared_ptr<const BusStart> start,
                                                     std::shared_ptr<const BusEnd> end, WireCorners corners) {
        auto route = std::make_shared<WireRoute>();
        route->points = std::move(points);
        route->width = width;
        route->layer = _layer;
        route->arrives = true;
        route->corners = corners;
        route->_busStart = std::move(start);
        route->_busEnd = std::move(end);
        return finished({route});
    }

    std::optional<WireRoutes> BusPath::wiresTo(const std::vector<std::optional<Point2d>>& ends, const Point2d& target, std::vector<Point2d> guide,
                                               WireCorners corners) {
        const std::size_t count = _nets.size();
        const bool square = isSquare(corners);
        const auto loose = static_cast<std::size_t>(std::ranges::count_if(ends, [](const auto& end) { return !end; }));
        // What finds the ways of those that end on nothing, if any do.
        BusPath* rest = this;
        std::shared_ptr<BusPath> past;
        WireRoutePtr besides;
        if (loose < count) {
            // All that end on anything first, and the others clear of those.
            std::shared_ptr<const WireWays> ways = waysTo(ends, square);
            const auto isAll = [&] {
                return ways && std::ranges::all_of(std::views::iota(std::size_t(0), count), [&](std::size_t i) { return !ends[i] || !(*ways)[i].empty(); });
            };
            if (!isAll()) {
                ways = waysFrom(_joints, ends, std::nullopt, 0, square);
            }
            if (!isAll()) {
                return std::nullopt;
            }
            besides = routeOf(ways, **std::ranges::find_if(ends, [](const auto& end) { return end.has_value(); }), corners);
            past = loose > 1 ? restPast(0, *ways, square) : nullptr;
            if (loose > 1 && !past) {
                return std::nullopt;
            }
            rest = past.get();
        }
        std::optional<WireRoutes> made;
        if (rest) {
            const Vector2d last = guide.back() - guide[guide.size() - 2], on = last * (1 / lengthOf(last));
            // Or if they don't fit so, to a little before that or beyond.
            for (const double further : {0.0, -0.5, 0.5, -1.25, 1.25}) {
                if (_isMoot && _isMoot()) {
                    return std::nullopt;
                }
                guide.back() = target + on * further;
                const WireRoutePtr route = rest->route({.start = rest->_start, .end = guide.back(), .guide = guide, .tolerance = 0.1, .corners = corners});
                if (!route->arrives) {
                    continue;
                }
                made = finished({rest == this ? route : ofRest(route, past, besides)});
                if (made && made->size() == count) {
                    break;
                }
            }
        } else {
            made = finished({besides});
        }
        if (!made || made->size() != count) {
            return std::nullopt;
        }
        WireRoutes inOrder;
        for (const std::string& net : _nets) {
            for (const WireRoutePtr& route : *made) {
                if (net == route->net) {
                    inOrder.push_back(route);
                }
            }
        }
        return inOrder.size() == count ? std::optional(std::move(inOrder)) : std::nullopt;
    }

}  // namespace qicad::routing::detail
