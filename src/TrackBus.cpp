/// @file
/// Bringing the tracks of a bus together, going side by side, round corners, and making them as long as each other.
#include "QiCad/Routing/TrackBus.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <ranges>
#include <regex>
#include <set>
#include <tuple>
#include <utility>

#include "QiCad/Geometry/Parallel.hpp"

namespace qicad::routing {
    namespace {

        constexpr double same = 1e-6;

        double cross(const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        }

        double length(const Vector2d& a) {
            return std::sqrt(a.x() * a.x() + a.y() * a.y());
        }

        Vector2d unit(const Vector2d& a) {
            const double size = length(a);
            return size > 0 ? a * (1 / size) : Vector2d(0, 0);
        }

        /// To the left of `a` with y down, as BusLanes has it.
        Vector2d aside(const Vector2d& a) {
            return Vector2d(-a.y(), a.x());
        }

        /// How far from a corner, for each millimetre of radius, an arc between the ways in and out of it starts; none for no corner, or one
        /// that turns right back.
        std::optional<double> tangentFor(const Vector2d& in, const Vector2d& out) {
            const double turn = std::atan2(std::abs(cross(in, out)), in.dot(out));
            if (turn < 1e-4 || turn > 3.0) {
                return std::nullopt;
            }
            return std::tan(turn / 2);
        }

        struct CornerArc {
            Point2d start, middle, end;
        };

        CornerArc arcAt(const Point2d& corner, const Vector2d& in, const Vector2d& out, double radius, double tangent) {
            const Point2d start = corner - in * (radius * tangent), end = corner + out * (radius * tangent);
            const Vector2d inward = unit(out - in);
            // The corner is this far from the centre, which the arc's middle is a radius from.
            const double away = radius * std::sqrt(1 + tangent * tangent);
            return {start, corner + inward * (away - radius), end};
        }

        /// The first index below `count` for which `attempt` is true, if any is. They are tried side by side, and each is told what says whether one before it
        /// has done, or `isStopped` says that none is wanted any more, so that it can give up.
        std::optional<std::size_t> firstThat(std::size_t count, const std::function<bool()>& isStopped,
                                             const std::function<bool(std::size_t, const std::function<bool()>&)>& attempt) {
            std::atomic<std::size_t> first = count;
            geo::forEachIndex(count, [&](std::size_t index) {
                const auto isMoot = [&] {
                    return first.load(std::memory_order_relaxed) < index || (isStopped && isStopped());
                };
                if (isMoot() || !attempt(index, isMoot)) {
                    return;
                }
                std::size_t before = first.load();
                while (index < before && !first.compare_exchange_weak(before, index)) {}
            });
            return first < count ? std::optional(first.load()) : std::nullopt;
        }

        /// `name` in place of KiCad's own for a net that has none, or of a voltage, whose digits don't number anything.
        bool isAlone(const std::string& name) {
            static const std::regex alone(R"((.*/)?(Net-\(|unconnected-\(|[+-]?\d+(\.\d+)?V).*|(.*/)?[+-]?[A-Za-z]*\d+V\d+.*)", std::regex::ECMAScript);
            return std::regex_match(name, alone);
        }

        std::optional<std::string> pairOf(const std::string& net, const std::set<std::string>& all) {
            if (net.empty()) {
                return std::nullopt;
            }
            const std::string base = net.substr(0, net.size() - 1);
            std::string others;
            switch (net.back()) {
                case '+':
                    others = "-";
                    break;
                case '-':
                    others = "+";
                    break;
                case 'P':
                    others = "NM";
                    break;
                case 'N':
                case 'M':
                    others = "P";
                    break;
                case 'p':
                    others = "nm";
                    break;
                case 'n':
                case 'm':
                    others = "p";
                    break;
                default:
                    return std::nullopt;
            }
            for (const char other : others) {
                if (all.contains(base + other)) {
                    return base + other;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    std::vector<std::string> busNets(const std::string& net, const std::vector<std::string>& all) {
        if (net.empty() || isAlone(net)) {
            return {net};
        }
        const std::set<std::string> names(all.begin(), all.end());
        if (const auto other = pairOf(net, names)) {
            std::vector<std::string> both{net, *other};
            // The positive one first.
            if (net.back() == '-' || std::toupper(static_cast<unsigned char>(net.back())) == 'N' ||
                std::toupper(static_cast<unsigned char>(net.back())) == 'M') {
                std::swap(both[0], both[1]);
            }
            return both;
        }
        const auto isDigit = [](char each) {
            return each >= '0' && each <= '9';
        };
        for (std::size_t end = net.size(); end > 0;) {
            if (!isDigit(net[end - 1])) {
                --end;
                continue;
            }
            std::size_t start = end;
            while (start > 0 && isDigit(net[start - 1])) {
                --start;
            }
            const std::string before = net.substr(0, start), after = net.substr(end);
            std::map<std::pair<std::size_t, std::string>, std::string> found;
            for (const std::string& name : names) {
                if (name.size() <= before.size() + after.size() || !name.starts_with(before) || !name.ends_with(after)) {
                    continue;
                }
                const std::string number = name.substr(before.size(), name.size() - before.size() - after.size());
                if (!std::ranges::all_of(number, isDigit)) {
                    continue;
                }
                const std::size_t zeros = std::min(number.find_first_not_of('0'), number.size() - 1);
                found.emplace(std::pair(number.size() - zeros, number.substr(zeros)), name);
            }
            // Its own is there even if it is none of `all`.
            if (found.size() > 1) {
                std::vector<std::string> bus;
                for (const auto& [number, name] : found) {
                    bus.push_back(name);
                }
                if (std::ranges::find(bus, net) == bus.end()) {
                    bus.push_back(net);
                }
                return bus;
            }
            end = start;
        }
        return {net};
    }

    double BusLanes::reach() const {
        double most = 0;
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            most = std::max(most, std::abs(offsets[i]) + half[i]);
        }
        return most;
    }

    void arrange(BusLanes& lanes, const std::vector<Point2d>& starts, const Vector2d& way) {
        std::vector<std::size_t> order(lanes.count());
        std::iota(order.begin(), order.end(), 0);
        const Vector2d side = aside(unit(way));
        const auto across = [&](std::size_t i) {
            return side.dot(starts[i] - Point2d(0, 0));
        };
        std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return across(a) < across(b) - same; });
        arrange(lanes, order);
    }

    void arrange(BusLanes& lanes, const std::vector<std::size_t>& order) {
        lanes.offsets.assign(lanes.count(), 0);
        for (std::size_t i = 1; i < order.size(); ++i) {
            double at = -1e9;
            for (std::size_t j = 0; j < i; ++j) {
                const std::size_t a = order[j], b = order[i];
                // As files have them, and never too near for it.
                at = std::max(at, lanes.offsets[a] + std::ceil((lanes.half[a] + lanes.apart[a][b] + lanes.half[b]) * 1e4 - 1e-3) / 1e4);
            }
            lanes.offsets[order[i]] = at;
        }
        const std::size_t first = order.front(), last = order.back();
        const double middle = (lanes.offsets[first] - lanes.half[first] + lanes.offsets[last] + lanes.half[last]) / 2;
        for (double& offset : lanes.offsets) {
            offset -= middle;
        }
    }

    double unlikeness(const std::vector<Point2d>& a, const std::vector<Point2d>& b) {
        // The least that has to be left out of both for what is left to go the same ways in the same order.
        const auto runsOf = [](const std::vector<Point2d>& points) {
            std::vector<std::pair<int, double>> runs;
            for (std::size_t i = 1; i < points.size(); ++i) {
                const Vector2d along = points[i] - points[i - 1];
                const double far = length(along);
                if (far <= same) {
                    continue;
                }
                const int way = static_cast<int>(std::lround(std::atan2(along.y(), along.x()) / (std::numbers::pi / 4)) + 8) % 8;
                if (!runs.empty() && runs.back().first == way) {
                    runs.back().second += far;
                } else {
                    runs.emplace_back(way, far);
                }
            }
            return runs;
        };
        const auto first = runsOf(a), second = runsOf(b);
        std::vector<double> before(second.size() + 1, 0);
        for (std::size_t j = 0; j < second.size(); ++j) {
            before[j + 1] = before[j] + second[j].second;
        }
        for (const auto& [way, far] : first) {
            std::vector<double> least{before[0] + far};
            for (std::size_t j = 0; j < second.size(); ++j) {
                least.push_back(std::min(before[j + 1] + far, least[j] + second[j].second));
                if (second[j].first == way) {
                    least.back() = std::min(least.back(), before[j]);
                }
            }
            before = std::move(least);
        }
        return before.back();
    }

    std::vector<std::size_t> besideOf(const WireWays& ways, std::size_t own, const Point2d& start, const Point2d& end) {
        std::vector<std::pair<double, std::size_t>> others;
        for (std::size_t i = 0; i < ways.size(); ++i) {
            if (i != own && ways[i].size() > 1) {
                others.emplace_back(length(ways[i].front() - start) + length(ways[i].back() - end), i);
            }
        }
        std::ranges::sort(others);
        std::vector<std::size_t> beside;
        for (const auto& [away, i] : others) {
            // One about twice as far off is beyond the next.
            if (beside.empty() || (beside.size() < 2 && away < others.front().first * 1.6)) {
                beside.push_back(i);
            }
        }
        return beside;
    }

    namespace {

        /// What one way takes by itself, as costOfWays has it.
        double costOfWay(const std::vector<Point2d>& way) {
            constexpr double corner = 0.5;
            double cost = 0;
            for (std::size_t i = 1; i < way.size(); ++i) {
                cost += length(way[i] - way[i - 1]) + (i > 1 ? corner : 0);
            }
            return cost;
        }

        /// How unlike each of those beside it `way`, for the wire `own`, is.
        double strangeness(const WireWays& ways, std::size_t own, const std::vector<Point2d>& way) {
            double cost = 0;
            const auto beside = besideOf(ways, own, way.front(), way.back());
            for (const std::size_t i : beside) {
                cost += unlikeness(way, ways[i]) / static_cast<double>(beside.size());
            }
            return cost;
        }

    }  // namespace

    double costOfWays(const WireWays& ways) {
        double cost = 0;
        for (std::size_t i = 0; i < ways.size(); ++i) {
            if (ways[i].size() > 1) {
                cost += costOfWay(ways[i]) + strangeness(ways, i, ways[i]);
            }
        }
        return cost;
    }

    void makeAlike(WireWays& ways, const std::function<std::vector<Point2d>(std::size_t, const WireWays&, std::vector<std::vector<Point2d>>)>& route) {
        // Less than this is only that they don't turn in the same place.
        constexpr double small = 1;
        for (int round = 0; round < 2; ++round) {
            std::vector<std::pair<double, std::size_t>> odd;
            for (std::size_t i = 0; i < ways.size(); ++i) {
                if (const double unlike = ways[i].size() > 1 ? strangeness(ways, i, ways[i]) : 0; unlike > small) {
                    odd.emplace_back(-unlike, i);
                }
            }
            std::ranges::sort(odd);
            bool isChanged = false;
            double now = costOfWays(ways);
            for (const auto& [_, i] : odd) {
                std::vector<std::vector<Point2d>> alike;
                for (const std::size_t j : besideOf(ways, i, ways[i].front(), ways[i].back())) {
                    alike.push_back(ways[j]);
                }
                WireWays tried = ways;
                tried[i] = route(i, ways, std::move(alike));
                if (tried[i].size() < 2) {
                    continue;
                }
                if (const double cost = costOfWays(tried); cost < now - same) {
                    now = cost;
                    ways = std::move(tried);
                    isChanged = true;
                }
            }
            if (!isChanged) {
                return;
            }
        }
    }

    std::vector<Point2d> likeOthers(const TrackField& field, TrackRequest request, std::vector<std::vector<Point2d>> alike, bool isAny) {
        // Whether there is any way is known sooner than that there is none like them.
        TrackRoute any;
        if (isAny || alike.empty()) {
            any = routeTrack(field, request);
            if (!any.arrives || any.points.size() < 2) {
                return {};
            }
            constexpr double small = 1;
            if (std::ranges::all_of(alike, [&](const auto& other) { return unlikeness(any.points, other) <= small; })) {
                return std::move(any.points);
            }
        }
        request.alike = std::move(alike);
        TrackRoute like = routeTrack(field, request);
        return like.arrives && like.points.size() > 1 ? std::move(like.points) : std::move(any.points);
    }

    TrackObstacle trackObstacle(const std::vector<Point2d>& points, double half, double clearance) {
        TrackObstacle obstacle{{}, half + clearance, true};
        for (std::size_t i = 1; i < points.size(); ++i) {
            obstacle.edges.emplace_back(points[i - 1], points[i]);
        }
        return obstacle;
    }

    std::vector<Vector2d> gatherWays(const std::vector<std::optional<Point2d>>& joints, const Point2d& to, const std::optional<Vector2d>& last, bool isSquare) {
        Vector2d sum(0, 0);
        double count = 0;
        for (const auto& joint : joints) {
            if (!joint) {
                continue;
            }
            sum = sum + (*joint - Point2d(0, 0));
            ++count;
        }
        if (count == 0) {
            return {};
        }
        const Point2d middle = Point2d(0, 0) + sum * (1 / count);
        // Which way they are in a row, and how nearly.
        double xx = 0, xy = 0, yy = 0;
        for (const auto& joint : joints) {
            if (!joint) {
                continue;
            }
            const Vector2d off = *joint - middle;
            xx += off.x() * off.x();
            xy += off.x() * off.y();
            yy += off.y() * off.y();
        }
        const double angle = std::atan2(2 * xy, xx - yy) / 2, spread = std::hypot(xx - yy, 2 * xy), inRow = xx + yy > 0 ? spread / (xx + yy) : 0;
        const Vector2d row(std::cos(angle), std::sin(angle)), towards = unit(to - middle);
        std::vector<std::pair<double, Vector2d>> ways;
        for (int i = 0; i < 8; i += isSquare ? 2 : 1) {
            const double turn = i * std::numbers::pi / 4;
            const Vector2d way(std::cos(turn), std::sin(turn));
            const double over = cross(row, way);
            double worth = way.dot(towards) + 1.5 * inRow * over * over;
            if (last && way.dot(*last) > 0.999) {
                worth += 0.4;
            }
            ways.emplace_back(-worth, way);
        }
        std::ranges::stable_sort(ways, {}, [](const auto& each) { return each.first; });
        std::vector<Vector2d> result;
        for (const auto& [worth, way] : ways) {
            result.push_back(way);
        }
        return result;
    }

    std::optional<Point2d> spread(BusLanes& lanes, const std::vector<Point2d>& points, const Vector2d& way) {
        const Vector2d side = aside(unit(way));
        lanes.offsets.clear();
        for (const Point2d& point : points) {
            lanes.offsets.push_back(side.dot(point - Point2d(0, 0)));
        }
        double least = 1e9, most = -1e9;
        for (std::size_t i = 0; i < lanes.count(); ++i) {
            for (std::size_t j = i + 1; j < lanes.count(); ++j) {
                if (std::abs(lanes.offsets[i] - lanes.offsets[j]) < lanes.half[i] + lanes.apart[i][j] + lanes.half[j] - same) {
                    return std::nullopt;
                }
            }
            least = std::min(least, lanes.offsets[i] - lanes.half[i]);
            most = std::max(most, lanes.offsets[i] + lanes.half[i]);
        }
        const double middle = (least + most) / 2;
        for (double& offset : lanes.offsets) {
            offset -= middle;
        }
        return Point2d(0, 0) + side * middle;
    }

    namespace {

        /// How tracks get to lanes from where they are across the way that they go, each with one jog.
        struct Jogs {
            /// Of each: how far on it leaves its old place, and how far on it is in its new one, the same at right angles.
            std::vector<double> from, to;
            /// How far on they all are.
            double end = 0;
        };

        /// Each jogs as soon as it can, those in front in the way they go before those behind. `across` is where each is and then is to be, none for
        /// those that aren't there, and `lead` how far on they go first at the least. One that doesn't fit there, going by `fits`, asked of which it is and from
        /// how far on to how far on it goes across, does so a little further on, if it fits anywhere there.
        Jogs jogsTo(const std::vector<std::optional<std::pair<double, double>>>& across, const BusLanes& lanes, double lead, double radius, bool isSquare,
                    const std::function<bool(std::size_t, double, double)>& fits) {
            Jogs jogs{std::vector<double>(across.size(), 0), std::vector<double>(across.size(), 0), 0};
            for (const double sign : {1.0, -1.0}) {
                std::vector<std::size_t> order;
                for (std::size_t i = 0; i < across.size(); ++i) {
                    if (across[i] && (across[i]->second - across[i]->first) * sign > same) {
                        order.push_back(i);
                    }
                }
                std::ranges::sort(order, {}, [&](std::size_t i) { return -across[i]->second * sign; });
                for (std::size_t n = 0; n < order.size(); ++n) {
                    const std::size_t i = order[n];
                    const auto [was, is] = *across[i];
                    const double size = std::abs(is - was);
                    // What its corners take up: of two at each end of the jog, up to half of it each.
                    const double bend = isSquare ? std::min(radius, size / 2) : std::min(radius * std::tan(std::numbers::pi / 8), size / std::numbers::sqrt2);
                    const double slant = isSquare ? 0 : size;
                    double at = std::max(lead, bend) + slant;
                    for (std::size_t m = 0; m < n; ++m) {
                        const std::size_t j = order[m];
                        const double pitch = lanes.half[i] + lanes.apart[i][j] + lanes.half[j];
                        // One already past where this gets to isn't in its way.
                        if ((across[j]->first - is) * sign >= pitch) {
                            continue;
                        }
                        at = std::max(at, jogs.to[j] + (isSquare ? pitch : pitch * std::tan(std::numbers::pi / 8)) + 1e-4);
                    }
                    constexpr double step = 0.2, most = 6;
                    for (double on = 0; on <= most; on += step) {
                        if (fits(i, at + on - slant, at + on)) {
                            at += on;
                            break;
                        }
                    }
                    jogs.to[i] = at;
                    jogs.from[i] = at - slant;
                    jogs.end = std::max(jogs.end, at + bend);
                }
            }
            return jogs;
        }

    }  // namespace

    namespace {

        /// Where the lanes of a bus are, across the way it goes, and how far on past the furthest of what they are on all of them are in those.
        struct BesideRow {
            double centre = 0, run = 0;
        };

        /// How far on a wire goes as it turns into its lane beside a row, `over` to the side of what it is on: slanting all of the way to a lane near the row, but only
        /// round the corner to one that is given.
        double slantBeside(double over, const BusLanes& lanes, const Gathering& how) {
            return how.isSquare ? 0 : how.line ? std::min(std::abs(over), lanes.reach()) : std::abs(over);
        }

        /// The nearest that `lanes` can go beside a row of `joints` that the bus goes along, with nothing in the way of any as it leaves the row for its own; none if
        /// they are in no such row, or their lanes in another order than they leave it in. The one furthest on goes straight on out of the row, if the others
        /// then have room to go by. With a line that they are to be about, only there.
        std::optional<BesideRow> besideRow(const std::vector<std::optional<Point2d>>& joints, const BusLanes& lanes, const Gathering& how,
                                           const std::vector<std::shared_ptr<const TrackField>>& fields, const std::function<double(const Point2d&)>& across,
                                           const std::function<double(const Point2d&)>& along, double furthest) {
            std::vector<std::size_t> order;
            double low = 1e9, high = -1e9, nearest = 1e9;
            for (std::size_t i = 0; i < lanes.count(); ++i) {
                if (joints[i]) {
                    order.push_back(i);
                    low = std::min(low, across(*joints[i]));
                    high = std::max(high, across(*joints[i]));
                    nearest = std::min(nearest, along(*joints[i]));
                }
            }
            if (order.size() < 2 || (high - low) * 3 > furthest - nearest) {
                return std::nullopt;
            }
            // Those further on are nearer the row, so that none crosses another.
            std::ranges::sort(order, {}, [&](std::size_t i) { return along(*joints[i]); });
            const double to = lanes.offsets[order.back()] < lanes.offsets[order.front()] ? 1 : -1;
            for (std::size_t n = 1; n < order.size(); ++n) {
                if ((lanes.offsets[order[n - 1]] - lanes.offsets[order[n]]) * to <= 0) {
                    return std::nullopt;
                }
            }
            const Vector2d side = [&] {
                // Of the same length each way as `across` and `along` have it.
                const Point2d none(0, 0);
                return Vector2d(across(Point2d(1, 0)) - across(none), across(Point2d(0, 1)) - across(none));
            }();
            const Vector2d on(along(Point2d(1, 0)), along(Point2d(0, 1)));
            const double first = how.line ? across(*how.line) : across(*joints[order.back()]) - lanes.offsets[order.back()];
            const double clearTo = furthest + how.onward;
            const double step = 0.05, most = how.line ? 0 : 5 + high - low;
            for (double off = 0; off <= most; off += step) {
                BesideRow found{first + to * off, 0};
                bool isClear = true;
                for (const std::size_t i : order) {
                    const double lane = found.centre + lanes.offsets[i], over = lane - across(*joints[i]), turn = slantBeside(over, lanes, how);
                    // None goes to its lane through the row.
                    if (over * to < -same) {
                        isClear = false;
                        break;
                    }
                    const Point2d corner = *joints[i] + side * over + on * turn, before = *joints[i] + side * (over - to * turn);
                    found.run = std::max(found.run, along(corner) - furthest);
                    const double half = lanes.half[i] - same;
                    if (!fields[i]->isClear(*joints[i], before, half) || !fields[i]->isClear(before, corner, half) ||
                        !fields[i]->isClear(corner, corner + on * std::max(clearTo - along(corner), 0.0), half)) {
                        isClear = false;
                        break;
                    }
                }
                if (isClear) {
                    return found;
                }
            }
            return std::nullopt;
        }

    }  // namespace

    std::optional<BusEnd> gather(const std::vector<std::optional<Point2d>>& joints, const BusLanes& lanes, const Vector2d& way, const Gathering& how,
                                 const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& spine) {
        // Across the way that the bus goes along here.
        const Vector2d side = aside(how.isLast ? way * -1.0 : way);
        const auto across = [&](const Point2d& point) {
            return side.dot(point - Point2d(0, 0));
        };
        const auto along = [&](const Point2d& point) {
            return way.dot(point - Point2d(0, 0));
        };
        double sum = 0, count = 0, furthest = -1e9, widest = 0;
        for (std::size_t i = 0; i < lanes.count(); ++i) {
            widest = std::max(widest, lanes.half[i]);
            if (!joints[i]) {
                continue;
            }
            sum += across(*joints[i]) - lanes.offsets[i];
            ++count;
            furthest = std::max(furthest, along(*joints[i]));
        }
        if (count == 0) {
            return std::nullopt;
        }
        const double middleOfAll = how.line ? across(*how.line) : sum / count, reach = lanes.reach();
        double centre = middleOfAll;
        const auto placed = [&](double sideways, double on) {
            return Point2d(0, 0) + side * sideways + way * on;
        };
        BusEnd end;
        end.way = way;
        const auto endAt = [&](double run) {
            end.middle = end.turn = placed(centre, furthest + run);
            if (how.isStraight) {
                return true;
            }
            if (spine.room(end.middle, reach) < reach - same) {
                return false;
            }
            // Where it ends, with room for a whole round corner before that, if there is.
            for (const double on : {how.isLast ? reach + how.radius : reach, reach}) {
                end.turn = end.middle + way * on;
                if (spine.isClear(end.middle, end.turn, reach)) {
                    return true;
                }
            }
            return false;
        };
        const auto laneAt = [&](std::size_t i, const Point2d& point) {
            return point + side * lanes.offsets[i];
        };
        const auto fieldOf = [&](std::size_t i, const std::vector<std::vector<Point2d>>& fans) {
            std::vector<TrackObstacle> others;
            for (std::size_t j = 0; j < lanes.count(); ++j) {
                if (j == i) {
                    continue;
                }
                if (!how.isStraight) {
                    others.push_back(trackObstacle({laneAt(j, end.middle), laneAt(j, end.turn)}, lanes.half[j], lanes.apart[i][j]));
                }
                if (!fans[j].empty()) {
                    others.push_back(trackObstacle(fans[j], lanes.half[j], lanes.apart[i][j]));
                }
            }
            return TrackField(std::move(others), fields[i]);
        };

        // Out of the side of a row that the bus goes along, each to its lane beside the row and then along that.
        if (const auto beside = besideRow(joints, lanes, how, fields, across, along, furthest); beside && (how.isBesideRow || (!how.line && !how.isStraight))) {
            centre = beside->centre;
            if (endAt(beside->run + how.further + how.lead)) {
                WireWays fans(lanes.count());
                for (std::size_t i = 0; i < lanes.count(); ++i) {
                    if (joints[i]) {
                        const double lane = centre + lanes.offsets[i], from = along(*joints[i]), over = lane - across(*joints[i]);
                        const double turn = slantBeside(over, lanes, how);
                        fans[i] = {*joints[i]};
                        for (const Point2d& point : {placed(lane - std::copysign(turn, over), from), placed(lane, from + turn)}) {
                            if (length(point - fans[i].back()) > same) {
                                fans[i].push_back(point);
                            }
                        }
                        fans[i].push_back(laneAt(i, end.middle));
                    }
                }
                const auto isFanClear = [&](std::size_t i) {
                    const TrackField field = fieldOf(i, fans);
                    return std::ranges::all_of(std::views::iota(std::size_t(1), std::max<std::size_t>(fans[i].size(), 1)),
                                               [&](std::size_t j) { return field.isClear(fans[i][j - 1], fans[i][j], lanes.half[i] - same); });
                };
                if (std::ranges::all_of(std::views::iota(std::size_t(0), lanes.count()), isFanClear)) {
                    end.fans = std::move(fans);
                    return end;
                }
            }
            centre = middleOfAll;
        }
        if (how.isBesideRow) {
            return std::nullopt;
        }

        // One jog each, as soon as what they are on leaves room.
        std::vector<std::optional<std::pair<double, double>>> moves(lanes.count());
        bool isMoving = false;
        for (std::size_t i = 0; i < lanes.count(); ++i) {
            if (!joints[i]) {
                continue;
            }
            moves[i] = {across(*joints[i]), centre + lanes.offsets[i]};
            isMoving = isMoving || std::abs(moves[i]->first - moves[i]->second) > same;
        }
        // With less room for round corners, if there isn't enough.
        std::vector<std::pair<double, double>> tries;
        for (const double part : {1.0, 0.5, 0.25}) {
            for (const double lead : {0.4, 0.8, 1.2, 1.6, 2.2, 3.0}) {
                tries.emplace_back(how.lead + lead, how.radius * part);
            }
            if (how.radius <= 0) {
                break;
            }
        }

        // Those that fit so, with the rest left out, and where the lanes are then: the first where most do.
        struct Some {
            WireWays fans;
            std::size_t count = 0;
            double run = 0;
        } some;

        for (const auto& [lead, radius] : tries) {
            // They go on in their lanes as far as all of them do, which is known only once it is known where each goes across.
            double run = 0;
            Jogs jogs;
            for (int round = 0; round < 3; ++round) {
                jogs = jogsTo(moves, lanes, lead, radius, how.isSquare, [&](std::size_t i, double from, double to) {
                    if (!how.slides) {
                        return true;
                    }
                    const auto [was, is] = *moves[i];
                    const Point2d corner = placed(was, furthest + from), next = placed(is, furthest + to);
                    const double half = lanes.half[i] - same;
                    return fields[i]->isClear(*joints[i], corner, half) && fields[i]->isClear(corner, next, half) &&
                           (run <= to || fields[i]->isClear(next, placed(is, furthest + run), half));
                });
                if (jogs.end + how.further <= run + same) {
                    break;
                }
                run = jogs.end + how.further;
            }
            if (!endAt(run)) {
                continue;
            }
            WireWays fans(lanes.count());
            for (std::size_t i = 0; i < lanes.count(); ++i) {
                if (!joints[i]) {
                    continue;
                }
                fans[i].push_back(*joints[i]);
                const auto add = [&](const Point2d& point) {
                    if (length(point - fans[i].back()) > same) {
                        fans[i].push_back(point);
                    }
                };
                const auto [was, is] = *moves[i];
                if (std::abs(is - was) > same) {
                    add(placed(was, furthest + jogs.from[i]));
                    add(placed(is, furthest + jogs.to[i]));
                }
                add(laneAt(i, end.middle));
            }
            std::vector<std::size_t> shut;
            for (std::size_t i = 0; i < lanes.count(); ++i) {
                if (fans[i].size() < 2) {
                    continue;
                }
                const TrackField field = fieldOf(i, fans);
                for (std::size_t j = 1; j < fans[i].size(); ++j) {
                    if (!field.isClear(fans[i][j - 1], fans[i][j], lanes.half[i] - same)) {
                        shut.push_back(i);
                        fans[i].clear();
                        break;
                    }
                }
            }
            if (shut.empty()) {
                end.fans = std::move(fans);
                return end;
            }
            if (const auto fit = static_cast<std::size_t>(count) - shut.size(); fit > some.count) {
                some = {std::move(fans), fit, run};
            }
            if (!isMoving) {
                break;
            }
        }
        // Nor is there any other way to be had where there is only so far to go.
        if (how.isStraight || how.effort == Gathering::Effort::simple) {
            return std::nullopt;
        }

        double most = 0;
        for (const auto& move : moves) {
            if (move) {
                most = std::max(most, std::abs(move->first - move->second));
            }
        }
        const auto requestOf = [&](std::size_t i) {
            return TrackRequest{
                .start = laneAt(i, end.middle),
                .end = *joints[i],
                .half = lanes.half[i],
                .heading = way * -1.0,
                .guide = {},
                .tolerance = 0.5,
                .previous = {},
                .settled = 0,
                .isSquare = how.isSquare,
                .isQuick = !how.distances.empty() && !how.isLast,
                .isHasty = how.effort == Gathering::Effort::hasty,
                .distances = how.distances.empty() ? nullptr : how.distances[i].get(),
                .isAllOrNothing = true};
        };
        // Like those beside it if it can, else any way if it `isAny`; from its lane, as `fans` have them here. None if there is none.
        const auto wayOf = [&](std::size_t i, const WireWays& fans, std::vector<std::vector<Point2d>> alike, bool isAny) {
            return likeOthers(fieldOf(i, fans), requestOf(i), std::move(alike), isAny);
        };
        // Lays those that aren't there yet, each like those beside it and in that order; false if one has no way.
        const auto layRest = [&](WireWays& fans, const std::vector<std::size_t>& rest) {
            for (const std::size_t i : rest) {
                std::vector<std::vector<Point2d>> alike;
                if (!how.isTrial) {
                    for (const std::size_t j : besideOf(fans, i, laneAt(i, end.middle), *joints[i])) {
                        alike.push_back(fans[j]);
                    }
                }
                fans[i] = wayOf(i, fans, std::move(alike), true);
                if (fans[i].empty()) {
                    return false;
                }
            }
            return true;
        };
        const auto turnRound = [](WireWays& fans) {
            for (auto& fan : fans) {
                std::ranges::reverse(fan);
            }
        };
        // Where most go so, the rest find their own ways round what is there, between those.
        if (some.count * 2 > static_cast<std::size_t>(count) && endAt(some.run)) {
            std::vector<std::size_t> rest;
            for (std::size_t i = 0; i < lanes.count(); ++i) {
                if (joints[i] && some.fans[i].empty()) {
                    rest.push_back(i);
                }
            }
            turnRound(some.fans);
            if (layRest(some.fans, rest)) {
                turnRound(some.fans);
                end.fans = std::move(some.fans);
                return end;
            }
        }

        // Else all of them do.
        // Slants are staggered to stay as far apart as the lanes; at right angles, each goes across in a place of its own.
        if (!endAt(most + reach * (how.isSquare ? 2 : 0.9) + widest * 2 + 0.2 + how.further + how.lead)) {
            return std::nullopt;
        }
        // Those with least to go first, or if that leaves no way for the rest, last.
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < lanes.count(); ++i) {
            if (joints[i]) {
                order.push_back(i);
            }
        }
        std::ranges::stable_sort(order, {}, [&](std::size_t i) { return std::abs(moves[i]->first - moves[i]->second); });
        // None can go anywhere from where there isn't room for it.
        const auto isShut = [&](const TrackField& field, std::size_t i) {
            const double least = lanes.half[i] - same;
            return field.room(laneAt(i, end.middle), lanes.half[i]) < least || field.room(*joints[i], lanes.half[i]) < least;
        };
        const std::vector<std::vector<Point2d>> none(lanes.count());
        if (std::ranges::any_of(order, [&](std::size_t i) { return isShut(fieldOf(i, none), i); }) ||
            std::ranges::any_of(order, [&](std::size_t i) { return isShutIn(fieldOf(i, none), requestOf(i)); })) {
            return std::nullopt;
        }
        // Where some go round others to get to what they are on, those inside have to be laid first: from either side of the bus. One of many
        // isn't worth it, unless that takes hardly any time.
        std::vector<std::vector<std::size_t>> orders{order, {order.rbegin(), order.rend()}};
        std::ranges::sort(order, {}, [&](std::size_t i) { return lanes.offsets[i]; });
        for (const std::vector<std::size_t>& each : {order, std::vector<std::size_t>(order.rbegin(), order.rend())}) {
            if ((!how.isTrial || how.effort == Gathering::Effort::hasty) && std::ranges::find(orders, each) == orders.end()) {
                orders.push_back(each);
            }
        }
        std::vector<WireWays> found(orders.size());
        const auto lay = [&](std::size_t attempt) {
            WireWays fans(lanes.count());
            for (std::size_t n = 0; n < order.size(); ++n) {
                const auto at = [&](std::size_t place) {
                    return orders[attempt][place];
                };
                const std::size_t i = at(n);
                if (!layRest(fans, {i})) {
                    return;
                }
                // There is no way for one still to go whose ends this is too near to, or that it shuts in.
                for (std::size_t m = n + 1; m < order.size(); ++m) {
                    if (isShut(TrackField({trackObstacle(fans[i], lanes.half[i], lanes.apart[at(m)][i])}), at(m))) {
                        return;
                    }
                }
                for (std::size_t m = n + 2; m < order.size(); ++m) {
                    if (isShutIn(fieldOf(at(m), fans), requestOf(at(m)))) {
                        return;
                    }
                }
            }
            makeAlike(fans, [&](std::size_t i, const WireWays& others, std::vector<std::vector<Point2d>> alike) {
                return wayOf(i, others, std::move(alike), false);
            });
            found[attempt] = std::move(fans);
        };
        if (how.isTrial) {
            for (std::size_t attempt = 0; attempt < found.size() && (attempt == 0 || found[attempt - 1].empty()); ++attempt) {
                lay(attempt);
            }
        } else {
            geo::forEachIndex(found.size(), lay);
        }
        // The better of them.
        std::optional<double> least;
        for (WireWays& fans : found) {
            if (fans.empty()) {
                continue;
            }
            if (const double cost = costOfWays(fans); !least || cost < *least - same) {
                least = cost;
                end.fans = std::move(fans);
            }
        }
        if (!least) {
            return std::nullopt;
        }
        turnRound(end.fans);
        return end;
    }

    namespace {

        /// Takes one wire of a bus round what is in its way.
        class Wobbler {
        public:
            Wobbler(const CornerPath& path, const std::vector<char>& wanted, double half, const TrackField& field, double lean, bool isSquare, bool isRound)
                : _path(path), _wanted(wanted), _half(half), _field(field), _lean(lean), _isSquare(isSquare), _isRound(isRound) {}

            /// Whether all of it is clear.
            bool isClear() const {
                const auto flat = _path.flattened(flatness);
                for (std::size_t i = 1; i < flat.size(); ++i) {
                    if (!_field.isClear(flat[i - 1], flat[i], _half - slack)) {
                        return false;
                    }
                }
                return true;
            }

            /// Whether it could be made to be.
            bool go() {
                const CornerPath path = _path;
                const std::vector<char> wanted = _wanted;
                // What is near together is gone round as one, or if that doesn't do, what is a little further apart too.
                for (const double together : {0.6, 2.5}) {
                    _path = path;
                    _wanted = wanted;
                    bool isStuck = false;
                    for (int n = 0; n < 24 && !isStuck; ++n) {
                        const auto run = firstShut(together);
                        if (!run) {
                            return isClear();
                        }
                        isStuck = !goRound(run->first, run->second);
                    }
                }
                return false;
            }

            const CornerPath& path() const { return _path; }

            const std::vector<char>& wanted() const { return _wanted; }

        private:
            /// How exactly arcs are flat, how much less than all of the room is enough, and how far apart it is looked for.
            static constexpr double flatness = 0.001, slack = 1e-4, step = 0.05;

            CornerPath _path;
            std::vector<char> _wanted;
            double _half;
            const TrackField& _field;
            /// Which side is the better of two that are about as near: to the left if it is positive.
            double _lean;
            bool _isSquare, _isRound;
            /// What is in the way in the box being looked at.
            std::optional<TrackNearby> _near;
            Point2d _low, _high;

            Vector2d wayOf(std::size_t stretch) const { return unit(_path.points[stretch + 1] - _path.points[stretch]); }

            /// Which stretch a place that far along the path, its corners taken as sharp, is on, and how far along that.
            std::pair<std::size_t, double> stretchAt(double along) const {
                std::size_t i = 0;
                for (; i + 2 < _path.points.size(); ++i) {
                    const double far = length(_path.points[i + 1] - _path.points[i]);
                    if (along <= far) {
                        break;
                    }
                    along -= far;
                }
                return {i, along};
            }

            /// Makes the round corners that the stretches from `first` to `last` have sharp ones, that are to be round again if they can.
            void sharpen(std::size_t first, std::size_t last) {
                for (std::size_t i = first; i <= last + 1 && i < _path.radii.size(); ++i) {
                    if (_path.radii[i] > 0) {
                        _path.radii[i] = 0;
                        _wanted[i] = 1;
                    }
                }
            }

            /// From where to where along the path the first that it isn't clear of is, and any no further than `together` on from there.
            std::optional<std::pair<double, double>> firstShut(double together) {
                // An arc that isn't clear isn't gone round as one.
                for (std::size_t i = 1; i + 1 < _path.points.size(); ++i) {
                    if (_path.radii[i] <= 0) {
                        continue;
                    }
                    const CornerPath corner{{_path.points[i - 1], _path.points[i], _path.points[i + 1]}, {0, _path.radii[i], 0}};
                    const auto flat = corner.flattened(flatness);
                    for (std::size_t j = 2; j + 1 < flat.size(); ++j) {
                        if (!_field.isClear(flat[j - 1], flat[j], _half - slack)) {
                            sharpen(i, i - 1);
                            break;
                        }
                    }
                }
                std::optional<std::pair<double, double>> run;
                double before = 0;
                for (std::size_t i = 0; i + 1 < _path.points.size(); ++i) {
                    const Point2d &a = _path.points[i], &b = _path.points[i + 1];
                    const double far = length(b - a);
                    if (run && before > run->second + together) {
                        break;
                    }
                    if (far <= same || _field.isClear(a, b, _half - slack)) {
                        before += far;
                        continue;
                    }
                    const Vector2d way = unit(b - a);
                    const int count = std::max(1, static_cast<int>(std::ceil(far / step)));
                    for (int n = 0; n < count; ++n) {
                        const double from = far * n / count, to = far * (n + 1) / count;
                        if (run && before + from > run->second + together) {
                            return run;
                        }
                        if (_field.isClear(a + way * from, a + way * to, _half - slack)) {
                            continue;
                        }
                        // What is cut off by the corner's being round isn't there.
                        if ((_path.radii[i] > 0 && from < tangentAt(i)) || (_path.radii[i + 1] > 0 && to > far - tangentAt(i + 1))) {
                            const std::size_t corner = _path.radii[i] > 0 && from < tangentAt(i) ? i : i + 1;
                            const Point2d middle = a + way * ((from + to) / 2);
                            const double off = length(middle - _path.points[corner]);
                            if (off < tangentAt(corner) - step) {
                                continue;
                            }
                        }
                        run = {run ? run->first : before + from, before + to};
                    }
                    before += far;
                }
                return run;
            }

            /// How far from the corner at `i` its arc starts.
            double tangentAt(std::size_t i) const {
                const auto tangent = tangentFor(wayOf(i - 1), wayOf(i));
                return tangent ? _path.radii[i] * *tangent : 0;
            }

            /// A way round: the points in place of those after the stretch `first` starts and before `last` ends.
            struct Detour {
                std::size_t first = 0, last = 0;
                std::vector<Point2d> points;
                double cost = 0;
            };

            /// The way beside the path, `off` to its left, from `from` to `to` along it. At each end it goes on a slant from the path, or straight across for one at
            /// right angles; or if it `slides` there, as far as the corner before or after, which is then further on or less far. None if that isn't clear; `isTopShut` is
            /// whether that is for what is beside the path itself, as longer ones have too.
            std::optional<Detour> detour(double from, double to, double off, bool slidesFrom, bool slidesTo, bool& isTopShut) const {
                Detour made;
                const auto [i, a] = stretchAt(from);
                const auto [j, b] = stretchAt(to);
                if (i == j && !isNearClear(_path.points[i] + wayOf(i) * a + aside(wayOf(i)) * off, _path.points[i] + wayOf(i) * b + aside(wayOf(i)) * off)) {
                    isTopShut = true;
                    return std::nullopt;
                }
                const double lead = _isSquare ? 0 : std::abs(off);
                const auto besideOf = [&](std::size_t stretch, double along) {
                    const Vector2d way = wayOf(stretch);
                    return _path.points[stretch] + way * along + aside(way) * off;
                };
                // Where the stretch beside `stretch` meets the line of `other`, which it turns from or to.
                const auto meeting = [&](std::size_t stretch, std::size_t other) -> std::optional<Point2d> {
                    const Vector2d way = wayOf(stretch), on = wayOf(other);
                    const double turn = cross(on, way);
                    if (std::abs(turn) < 0.1) {
                        return std::nullopt;
                    }
                    const Point2d& start = _path.points[other];
                    const double far = cross(besideOf(stretch, 0) - start, way) / turn;
                    // Which has to leave some of that.
                    const double all = length(_path.points[other + 1] - start), least = 0.1;
                    if (other < stretch ? far < least : far > all - least) {
                        return std::nullopt;
                    }
                    return start + on * far;
                };
                made.first = i;
                made.last = j;
                if (slidesFrom) {
                    const auto met = i > 0 ? meeting(i, i - 1) : std::nullopt;
                    if (!met) {
                        return std::nullopt;
                    }
                    made.first = i - 1;
                    made.points.push_back(*met);
                } else {
                    if (a - lead < 0) {
                        return std::nullopt;
                    }
                    made.points.push_back(_path.points[i] + wayOf(i) * (a - lead));
                    made.points.push_back(besideOf(i, a));
                }
                for (std::size_t k = i + 1; k <= j; ++k) {
                    const Vector2d in = aside(wayOf(k - 1)), out = aside(wayOf(k));
                    made.points.push_back(_path.points[k] + (in + out) * (off / (1 + in.dot(out))));
                }
                if (slidesTo) {
                    const auto met = j + 2 < _path.points.size() ? meeting(j, j + 1) : std::nullopt;
                    if (!met) {
                        return std::nullopt;
                    }
                    made.last = j + 1;
                    made.points.push_back(*met);
                } else {
                    if (b + lead > length(_path.points[j + 1] - _path.points[j])) {
                        return std::nullopt;
                    }
                    made.points.push_back(besideOf(j, b));
                    made.points.push_back(_path.points[j] + wayOf(j) * (b + lead));
                }
                // Nothing of it goes back.
                const auto isBack = [&](std::size_t n, std::size_t stretch) {
                    return (made.points[n + 1] - made.points[n]).dot(wayOf(stretch)) < -same;
                };
                for (std::size_t n = 0; n + 1 < made.points.size(); ++n) {
                    const std::size_t top = slidesFrom ? 0 : 1;
                    if (n >= top && n - top <= j - i && isBack(n, i + n - top)) {
                        return std::nullopt;
                    }
                }
                Point2d at = _path.points[made.first];
                for (std::size_t n = 0; n <= made.points.size(); ++n) {
                    const Point2d& next = n < made.points.size() ? made.points[n] : _path.points[made.last + 1];
                    made.cost += length(next - at) + 0.2;
                    at = next;
                }
                at = _path.points[made.first];
                for (std::size_t n = 0; n < made.points.size(); ++n) {
                    // What it still has of the path may have more in its way, that is gone round next.
                    if ((n > 0 || slidesFrom) && !isNearClear(at, made.points[n])) {
                        return std::nullopt;
                    }
                    at = made.points[n];
                }
                return slidesTo && !isNearClear(at, _path.points[made.last + 1]) ? std::nullopt : std::optional(std::move(made));
            }

            bool isNearClear(const Point2d& a, const Point2d& b) const {
                const auto isIn = [&](const Point2d& point) {
                    return point.x() > _low.x() && point.x() < _high.x() && point.y() > _low.y() && point.y() < _high.y();
                };
                return isIn(a) && isIn(b) ? _near->isClear(a, b) : _field.isClear(a, b, _half - slack);
            }

            bool goRound(double from, double to) {
                constexpr double most = 3, finer = 0.025;
                // It has to go at least as far as there is too little room now.
                double least = finer;
                for (double at = from; at <= to; at += step) {
                    const auto [i, along] = stretchAt(at);
                    least = std::max(least, _half - _field.room(_path.points[i] + wayOf(i) * along, _half));
                }
                const double middle = (from + to) / 2, reach = (to - from) / 2;
                double whole = 0;
                for (std::size_t i = 0; i + 1 < _path.points.size(); ++i) {
                    whole += length(_path.points[i + 1] - _path.points[i]);
                }
                // Only what is near is looked at, again and again.
                const auto [there, on] = stretchAt(middle);
                const Point2d centre = _path.points[there] + wayOf(there) * on;
                const double far = reach * 2 + most * 2;
                _low = centre - Vector2d(far, far);
                _high = centre + Vector2d(far, far);
                _near.emplace();
                _near->gather({&_field}, std::array{_low, _high}, _half - slack);
                std::optional<Detour> best;
                double leastCost = 1e9, found = most;
                for (double off = least; off <= std::min(most, found + 0.15); off += off < least + 0.5 ? finer : finer * 4) {
                    for (const double side : {1.0, -1.0}) {
                        // All of them go by the middle.
                        if (!_near->hasRoom(centre + aside(wayOf(there)) * (off * side))) {
                            continue;
                        }
                        for (const auto& [slidesFrom, slidesTo] :
                             {std::pair(false, false), std::pair(true, false), std::pair(false, true), std::pair(true, true)}) {
                            // As short as it can be.
                            for (const double part : {0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.2, 1.5}) {
                                const double a = std::max(0.0, middle - reach * part), b = std::min(whole, middle + reach * part);
                                bool isTopShut = false;
                                auto tried = detour(a, b, off * side, slidesFrom, slidesTo, isTopShut);
                                if (!tried) {
                                    if (isTopShut) {
                                        break;
                                    }
                                    continue;
                                }
                                // How far it goes to the side matters more than how long that makes it.
                                const double cost = off * 3 + tried->cost - (side * _lean > 0 ? 0.3 : 0) - lengthBetween(tried->first, tried->last);
                                if (cost < leastCost) {
                                    leastCost = cost;
                                    best = std::move(tried);
                                    found = std::min(found, off);
                                }
                                break;
                            }
                        }
                    }
                }
                if (!best) {
                    return false;
                }
                sharpen(best->first == 0 ? 1 : best->first, best->last);
                const auto start = static_cast<std::ptrdiff_t>(best->first) + 1, end = static_cast<std::ptrdiff_t>(best->last) + 1;
                _path.points.erase(_path.points.begin() + start, _path.points.begin() + end);
                _path.radii.erase(_path.radii.begin() + start, _path.radii.begin() + end);
                _wanted.erase(_wanted.begin() + start, _wanted.begin() + end);
                _path.points.insert(_path.points.begin() + start, best->points.begin(), best->points.end());
                _path.radii.insert(_path.radii.begin() + start, best->points.size(), 0);
                _wanted.insert(_wanted.begin() + start, best->points.size(), _isRound);
                // Without those where it turns off at once.
                for (std::size_t i = 1; i + 1 < _path.points.size();) {
                    if (length(_path.points[i] - _path.points[i - 1]) <= same) {
                        _path.points.erase(_path.points.begin() + static_cast<std::ptrdiff_t>(i));
                        _path.radii.erase(_path.radii.begin() + static_cast<std::ptrdiff_t>(i));
                        _wanted.erase(_wanted.begin() + static_cast<std::ptrdiff_t>(i));
                    } else {
                        ++i;
                    }
                }
                joinStraights(_path, _wanted);
                return true;
            }

            double lengthBetween(std::size_t first, std::size_t last) const {
                double all = 0;
                for (std::size_t i = first; i <= last; ++i) {
                    all += length(_path.points[i + 1] - _path.points[i]);
                }
                return all;
            }
        };

    }  // namespace

    bool wobble(std::vector<CornerPath>& wires, std::vector<std::vector<char>>& wanted, const std::vector<double>& half,
                const std::vector<std::vector<double>>& apart, const std::vector<std::size_t>& order,
                const std::vector<std::shared_ptr<const TrackField>>& fields, bool isSquare, bool isRound) {
        const std::size_t count = wires.size();
        std::vector<std::size_t> place(count);
        for (std::size_t n = 0; n < order.size(); ++n) {
            place[order[n]] = n;
        }
        const auto flatOf = [](const CornerPath& path) {
            return path.flattened(0.001);
        };
        // How much less room there is than it takes, at the worst place.
        const auto depthOf = [&](const std::vector<Point2d>& flat, std::size_t i, const TrackField& field) {
            double depth = 0;
            for (std::size_t n = 1; n < flat.size(); ++n) {
                if (field.isClear(flat[n - 1], flat[n], half[i] - 1e-4)) {
                    continue;
                }
                const int steps = std::max(1, static_cast<int>(std::ceil(length(flat[n] - flat[n - 1]) / 0.1)));
                for (int k = 0; k <= steps; ++k) {
                    depth = std::max(depth, half[i] - field.room(flat[n - 1] + (flat[n] - flat[n - 1]) * (static_cast<double>(k) / steps), half[i]));
                }
                depth = std::max(depth, 1e-3);
            }
            return depth;
        };
        // Those that something is in the way of go first, the most so before the others; then those that these are in the way of, from there out.
        std::vector<std::pair<double, std::size_t>> hit;
        for (std::size_t i = 0; i < count; ++i) {
            if (wires[i].points.size() < 2) {
                continue;
            }
            if (const double depth = depthOf(flatOf(wires[i]), i, *fields[i]); depth > 0) {
                hit.emplace_back(-depth, i);
            }
        }
        if (hit.empty()) {
            return true;
        }
        std::ranges::sort(hit);
        std::vector<std::size_t> first;
        for (const auto& [_, i] : hit) {
            first.push_back(i);
        }
        // One that there is no room left for goes before the rest the next time.
        for (std::size_t round = 0; round <= std::min<std::size_t>(count, 2); ++round) {
            std::vector<CornerPath> made = wires;
            std::vector<std::vector<char>> corners = wanted;
            std::vector<std::vector<Point2d>> laid(count);
            std::optional<std::size_t> stuck;
            for (std::size_t n = 0; n < count && !stuck; ++n) {
                std::optional<std::size_t> next;
                for (const std::size_t i : first) {
                    if (laid[i].empty()) {
                        next = i;
                        break;
                    }
                }
                if (!next) {
                    // The nearest to any that has been.
                    std::size_t least = count + 1;
                    for (std::size_t i = 0; i < count; ++i) {
                        if (!laid[i].empty() || wires[i].points.size() < 2) {
                            continue;
                        }
                        for (std::size_t j = 0; j < count; ++j) {
                            const std::size_t away = place[i] > place[j] ? place[i] - place[j] : place[j] - place[i];
                            if (!laid[j].empty() && away < least) {
                                least = away;
                                next = i;
                            }
                        }
                    }
                }
                if (!next) {
                    break;
                }
                const std::size_t i = *next;
                std::vector<TrackObstacle> others;
                for (std::size_t j = 0; j < count; ++j) {
                    if (!laid[j].empty()) {
                        others.push_back(trackObstacle(laid[j], half[j], apart[i][j]));
                    }
                }
                const TrackField field(std::move(others), fields[i]);
                // Towards the side that has fewer, so that fewer make room.
                Wobbler wobbler(wires[i], wanted[i], half[i], field, static_cast<double>(place[i]) * 2 - static_cast<double>(count - 1), isSquare, isRound);
                if (!wobbler.isClear()) {
                    if (!wobbler.go()) {
                        stuck = i;
                        break;
                    }
                    made[i] = wobbler.path();
                    corners[i] = wobbler.wanted();
                }
                laid[i] = flatOf(made[i]);
            }
            if (!stuck) {
                wires = std::move(made);
                wanted = std::move(corners);
                return true;
            }
            if (!first.empty() && first.front() == *stuck) {
                return false;
            }
            std::erase(first, *stuck);
            first.insert(first.begin(), *stuck);
        }
        return false;
    }

    std::vector<geo::OutlineSide> CornerPath::sides() const {
        std::vector<geo::OutlineSide> sides;
        if (points.empty()) {
            return sides;
        }
        Point2d at = points.front();
        const auto line = [&](const Point2d& to, double least) {
            if (length(to - at) <= least) {
                return;
            }
            sides.push_back({.end = to});
            at = to;
        };
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const Vector2d in = unit(points[i] - points[i - 1]), out = unit(points[i + 1] - points[i]);
            const auto tangent = tangentFor(in, out);
            if (radii[i] <= same || !tangent) {
                line(points[i], same);
                continue;
            }
            const CornerArc arc = arcAt(points[i], in, out, radii[i], *tangent);
            // What rounding leaves between two arcs is no line.
            line(arc.start, same * 10);
            sides.push_back({.end = arc.end, .through = arc.middle});
            at = arc.end;
        }
        if (points.size() > 1) {
            line(points.back(), same);
        }
        return sides;
    }

    std::vector<Point2d> CornerPath::flattened(double tolerance) const {
        if (points.empty()) {
            return {};
        }
        std::vector<Point2d> flat{points.front()};
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const Vector2d in = unit(points[i] - points[i - 1]), out = unit(points[i + 1] - points[i]);
            const auto tangent = tangentFor(in, out);
            const double radius = radii[i];
            if (radius <= same || !tangent) {
                flat.push_back(points[i]);
                continue;
            }
            const CornerArc arc = arcAt(points[i], in, out, radius, *tangent);
            const Point2d centre = arc.start + aside(in) * (cross(in, out) > 0 ? radius : -radius);
            const double turn = std::atan2(cross(in, out), in.dot(out));
            const double each = 2 * std::acos(std::max(0.0, 1 - tolerance / radius));
            const int steps = std::clamp(static_cast<int>(std::ceil(std::abs(turn) / std::max(each, 0.01))), 1, 200);
            const Vector2d from = arc.start - centre;
            // One that starts where the last corner is, or the arc there ends, has that point already, as sides() has no line there.
            for (int step = length(arc.start - flat.back()) <= same * 10 ? 1 : 0; step <= steps; ++step) {
                const double angle = turn * step / steps, c = std::cos(angle), s = std::sin(angle);
                flat.push_back(centre + Vector2d(from.x() * c - from.y() * s, from.x() * s + from.y() * c));
            }
        }
        if (points.size() > 1) {
            flat.push_back(points.back());
        }
        return flat;
    }

    void joinStraights(CornerPath& path, std::vector<char>& wanted) {
        path.radii.resize(path.points.size(), 0);
        for (std::size_t i = 1; i + 1 < path.points.size();) {
            const Vector2d in = path.points[i] - path.points[i - 1], out = path.points[i + 1] - path.points[i];
            // To the nanometre that files have them to.
            if (std::abs(cross(in, out)) > 2e-6 * std::max(length(in), length(out)) || in.dot(out) <= 0) {
                ++i;
                continue;
            }
            const auto at = static_cast<std::ptrdiff_t>(i);
            path.points.erase(path.points.begin() + at);
            path.radii.erase(path.radii.begin() + at);
            wanted.erase(wanted.begin() + at);
        }
    }

    void joinCorners(CornerPath& path, std::vector<char>& wanted, double least) {
        for (std::size_t i = 1; i + 2 < path.points.size(); ++i) {
            const Vector2d in = unit(path.points[i] - path.points[i - 1]), out = unit(path.points[i + 2] - path.points[i + 1]),
                           between = path.points[i + 1] - path.points[i];
            const double first = cross(in, unit(between)), second = cross(unit(between), out), turn = cross(in, out);
            if (!wanted[i] || !wanted[i + 1] || first * second <= 0 || first * turn <= 0 || in.dot(out) < -1e-6) {
                continue;
            }
            const auto a = tangentFor(in, unit(between)), b = tangentFor(unit(between), out);
            if (!a || !b || length(between) >= least * (*a + *b)) {
                continue;
            }
            path.points[i] = path.points[i] + in * (cross(between, out) / turn);
            const auto gone = static_cast<std::ptrdiff_t>(i + 1);
            path.points.erase(path.points.begin() + gone);
            path.radii.erase(path.radii.begin() + gone);
            wanted.erase(wanted.begin() + gone);
        }
    }

    void roundCorners(CornerPath& path, const std::vector<char>& wanted, double most, double least, double half, const TrackField& field) {
        const std::size_t count = path.points.size();
        path.radii.resize(count, 0);
        if (count < 3) {
            return;
        }
        std::vector<Vector2d> ways(count);
        std::vector<double> lengths(count, 0);
        for (std::size_t i = 1; i < count; ++i) {
            ways[i] = unit(path.points[i] - path.points[i - 1]);
            lengths[i] = length(path.points[i] - path.points[i - 1]);
        }
        const auto tangentAt = [&](std::size_t i) {
            return i > 0 && i + 1 < count ? tangentFor(ways[i], ways[i + 1]) : std::nullopt;
        };
        // What `corner` can have of the stretch whose other end is `other`: half, if that is to be round too; else all that it leaves.
        const auto share = [&](std::size_t stretch, std::size_t other) {
            const auto tangent = tangentAt(other);
            if (!tangent) {
                return lengths[stretch];
            }
            if (path.radii[other] > 0 && !wanted[other]) {
                return lengths[stretch] - path.radii[other] * *tangent;
            }
            return wanted[other] ? lengths[stretch] / 2 : lengths[stretch];
        };
        const auto isClearAt = [&](std::size_t i, double radius, double tangent) {
            const CornerPath bend{
                {path.points[i] - ways[i] * (radius * tangent), path.points[i], path.points[i] + ways[i + 1] * (radius * tangent)}, {0, radius, 0}};
            const std::vector<Point2d> flat = bend.flattened(0.002);
            for (std::size_t j = 1; j < flat.size(); ++j) {
                if (!field.isClear(flat[j - 1], flat[j], half)) {
                    return false;
                }
            }
            return true;
        };
        std::vector<double> radii = path.radii;
        for (std::size_t i = 1; i + 1 < count; ++i) {
            const auto tangent = tangentAt(i);
            if (!wanted[i]) {
                continue;
            }
            radii[i] = 0;
            if (!tangent) {
                continue;
            }
            double radius = std::min(most, std::min(share(i, i - 1), share(i + 1, i + 1)) / *tangent);
            for (int attempt = 0; attempt < 12 && radius >= std::max(least, 0.01); ++attempt, radius *= 0.8) {
                if (!isClearAt(i, radius, *tangent)) {
                    continue;
                }
                radii[i] = radius;
                break;
            }
            // One that all but gets to an end of the path goes all the way, or stops well short of it: no speck of a track is left there.
            constexpr double speck = 0.05;
            for (const auto& [stretch, isEnd] : {std::pair(i, i == 1), std::pair(i + 1, i + 2 == count)}) {
                const double left = lengths[stretch] - radii[i] * *tangent;
                if (!isEnd || radii[i] <= 0 || left <= same || left >= speck) {
                    continue;
                }
                const double whole = lengths[stretch] / *tangent, other = stretch == i ? share(i + 1, i + 1) : share(i, i - 1);
                if (whole * *tangent <= other && isClearAt(i, whole, *tangent)) {
                    radii[i] = whole;
                } else {
                    radii[i] = std::max(0.0, (lengths[stretch] - speck) / *tangent);
                }
            }
        }
        path.radii = std::move(radii);
    }

    std::optional<CornerPath> besides(const CornerPath& path, double offset) {
        struct Stretch {
            Point2d from;
            Vector2d way;
        };

        std::vector<Stretch> stretches;
        /// That of the corner after each stretch.
        std::vector<double> radii;
        Point2d last = path.points.front();
        for (std::size_t i = 1; i < path.points.size(); ++i) {
            if (length(path.points[i] - path.points[i - 1]) <= same) {
                continue;
            }
            const Vector2d way = unit(path.points[i] - path.points[i - 1]);
            last = path.points[i] + aside(way) * offset;
            // Straight on is the same stretch.
            if (!stretches.empty() && stretches.back().way.dot(way) > 1 - 1e-12) {
                radii.back() = path.radii[i];
                continue;
            }
            stretches.push_back({path.points[i - 1] + aside(way) * offset, way});
            radii.push_back(path.radii[i]);
        }
        if (stretches.empty()) {
            return std::nullopt;
        }
        const Point2d first = stretches.front().from;
        const auto meet = [](const Stretch& a, const Stretch& b) -> std::optional<Point2d> {
            const double across = cross(a.way, b.way);
            if (std::abs(across) < 1e-9) {
                return std::nullopt;
            }
            return a.from + a.way * (cross(b.from - a.from, b.way) / across);
        };
        // A short stretch on the inside of two bends may have nothing left of it: what is on either side of it then meets.
        for (;;) {
            std::vector<Point2d> points{first};
            for (std::size_t i = 1; i < stretches.size(); ++i) {
                const auto corner = meet(stretches[i - 1], stretches[i]);
                if (!corner) {
                    return std::nullopt;
                }
                points.push_back(*corner);
            }
            points.push_back(last);
            std::optional<std::size_t> gone;
            for (std::size_t i = 0; i < stretches.size() && !gone; ++i) {
                if (stretches[i].way.dot(points[i + 1] - points[i]) < -same) {
                    gone = i;
                }
            }
            if (!gone) {
                CornerPath made{std::move(points), {0}};
                for (std::size_t i = 1; i < stretches.size(); ++i) {
                    const double radius = radii[i - 1];
                    // On the inside of a bend to the left, as that is with y down.
                    const double turned = cross(stretches[i - 1].way, stretches[i].way) > 0 ? radius - offset : radius + offset;
                    made.radii.push_back(radius > 0 ? std::max(turned, 0.0) : 0);
                }
                made.radii.push_back(0);
                return made;
            }
            // Its ends have to stay where they are.
            if (*gone == 0 || *gone + 1 == stretches.size()) {
                return std::nullopt;
            }
            stretches.erase(stretches.begin() + static_cast<std::ptrdiff_t>(*gone));
            radii.erase(radii.begin() + static_cast<std::ptrdiff_t>(*gone));
            radii[*gone - 1] = 0;
        }
    }

    std::optional<CornerPath> cornerPath(const Point2d& start, const std::vector<geo::OutlineSide>& sides) {
        CornerPath path{{start}, {0}};
        const auto add = [&](const Point2d& point, double radius) {
            if (length(point - path.points.back()) <= same) {
                return;
            }
            path.points.push_back(point);
            path.radii.push_back(radius);
        };
        Point2d at = start;
        for (const geo::OutlineSide& side : sides) {
            if (side.controls) {
                return std::nullopt;
            }
            if (side.through) {
                // The corner is where the ways in and out of it meet: on the line from its centre through its middle.
                const Vector2d chord = side.end - at, rise = *side.through - (at + chord * 0.5);
                const double halfChord = length(chord) / 2, height = length(rise);
                if (halfChord <= same) {
                    return std::nullopt;
                }
                // A quarter of the angle it turns.
                const double quarter = std::atan2(height, halfChord);
                if (quarter > 0.77) {
                    return std::nullopt;
                }
                if (quarter > 1e-6) {
                    add(at + chord * 0.5 + unit(rise) * (halfChord * std::tan(2 * quarter)), halfChord / std::sin(2 * quarter));
                }
            }
            add(side.end, 0);
            at = side.end;
        }
        // Where an arc goes on from a line is no corner, nor is where one track goes on from another.
        for (std::size_t i = 1; i + 1 < path.points.size();) {
            const Vector2d in = path.points[i] - path.points[i - 1], out = path.points[i + 1] - path.points[i];
            if (path.radii[i] > 0 || std::abs(cross(unit(in), out)) > 1e-4 + length(out) * 1e-5 || in.dot(out) <= 0) {
                ++i;
                continue;
            }
            path.points.erase(path.points.begin() + static_cast<std::ptrdiff_t>(i));
            path.radii.erase(path.radii.begin() + static_cast<std::ptrdiff_t>(i));
        }
        return path.points.size() > 1 ? std::optional(path) : std::nullopt;
    }

    std::vector<double> BusLayout::gaps(const std::vector<double>& half) const {
        std::vector<double> gaps;
        for (std::size_t i = 1; i < order.size(); ++i) {
            gaps.push_back(offsets[order[i]] - offsets[order[i - 1]] - half[order[i]] - half[order[i - 1]]);
        }
        return gaps;
    }

    namespace {

        /// A wire as the straight lines that it is nearly, and the boxes that so many of them after each other are in.
        struct FlatWire {
            static constexpr std::size_t run = 12;

            struct Box {
                Point2d low, high;
            };

            std::vector<Point2d> points;
            std::vector<Box> boxes;

            explicit FlatWire(const CornerPath& wire) : points(wire.flattened(1e-4)) {
                for (std::size_t from = 0; from + 1 < points.size(); from += run) {
                    Box box{points[from], points[from]};
                    for (std::size_t k = from + 1; k < points.size() && k <= from + run; ++k) {
                        box.low = Point2d(std::min(box.low.x(), points[k].x()), std::min(box.low.y(), points[k].y()));
                        box.high = Point2d(std::max(box.high.x(), points[k].x()), std::max(box.high.y(), points[k].y()));
                    }
                    boxes.push_back(box);
                }
            }

            /// How far it is from the nearest of `points` to the middle of this, if that is less than `most`; else `most`.
            double nearestTo(const std::vector<Point2d>& others, double most) const {
                if (most <= 0) {
                    return most;
                }
                double least = most * most;
                for (const Point2d& point : others) {
                    for (std::size_t n = 0; n < boxes.size(); ++n) {
                        const double dx = std::max({boxes[n].low.x() - point.x(), point.x() - boxes[n].high.x(), 0.0}),
                                     dy = std::max({boxes[n].low.y() - point.y(), point.y() - boxes[n].high.y(), 0.0});
                        if (dx * dx + dy * dy >= least) {
                            continue;
                        }
                        for (std::size_t k = n * run + 1; k < points.size() && k <= (n + 1) * run; ++k) {
                            const Vector2d on = points[k] - points[k - 1], to = point - points[k - 1];
                            const double size = on.dot(on);
                            const Vector2d off = to - on * (size > 0 ? std::clamp(on.dot(to) / size, 0.0, 1.0) : 0);
                            least = std::min(least, off.dot(off));
                        }
                    }
                }
                return std::sqrt(least);
            }
        };

        std::vector<FlatWire> flatWires(const std::vector<CornerPath>& wires) {
            return {wires.begin(), wires.end()};
        }

        /// How far apart two of them are from edge to edge, if that is less than `most`; else `most`. Those that don't cross are nearest at a corner or an end of
        /// one of them.
        double gapBetween(const FlatWire& a, const FlatWire& b, double halves, double most) {
            const double off = a.nearestTo(b.points, most + halves);
            return std::min(most, b.nearestTo(a.points, off) - halves);
        }

    }  // namespace

    double leastGap(const std::vector<CornerPath>& wires, const std::vector<double>& half) {
        const auto flat = flatWires(wires);
        double least = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < flat.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                least = gapBetween(flat[i], flat[j], half[i] + half[j], least);
            }
        }
        return std::max(least, 0.0);
    }

    std::vector<std::vector<double>> gapsBetween(const std::vector<CornerPath>& wires, const std::vector<double>& half, double most) {
        const auto flat = flatWires(wires);
        std::vector<std::vector<double>> gaps(wires.size(), std::vector<double>(wires.size(), most));
        for (std::size_t i = 0; i < flat.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                gaps[i][j] = gaps[j][i] = std::max(gapBetween(flat[i], flat[j], half[i] + half[j], most), 0.0);
            }
        }
        return gaps;
    }

    std::optional<BusLayout> layoutOf(const std::vector<CornerPath>& wires, const std::vector<double>& half) {
        constexpr double gridStep = 2e-3;
        if (wires.size() < 2) {
            return std::nullopt;
        }
        // Each both ways round.
        std::vector<std::array<CornerPath, 2>> both;
        for (const CornerPath& wire : wires) {
            CornerPath back = wire;
            std::ranges::reverse(back.points);
            std::ranges::reverse(back.radii);
            both.push_back({wire, std::move(back)});
        }
        const CornerPath& lead = wires[0];
        const auto wayOf = [](const CornerPath& path, std::size_t i) {
            return unit(path.points[i + 1] - path.points[i]);
        };

        /// A stretch of a wire beside one of the first, and how many after it are as far beside those after that.
        struct Beside {
            int turn;
            std::size_t stretch, count;
            double offset;
        };

        const auto besidesOf = [&](std::size_t wire, std::size_t from) {
            std::vector<Beside> found;
            for (int turn = 0; turn < 2; ++turn) {
                const CornerPath& path = both[wire][static_cast<std::size_t>(turn)];
                for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
                    Beside beside{turn, i, 0, 0};
                    while (from + beside.count + 1 < lead.points.size() && i + beside.count + 1 < path.points.size()) {
                        const Vector2d way = wayOf(lead, from + beside.count), own = wayOf(path, i + beside.count);
                        if (own.dot(way) < 0 || std::abs(cross(own, way)) > 1e-3) {
                            break;
                        }
                        // One before it or after it, as a stub by a pad can be, isn't beside it however near its line is.
                        const Point2d& a = lead.points[from + beside.count];
                        const double start = way.dot(path.points[i + beside.count] - a), end = way.dot(path.points[i + beside.count + 1] - a);
                        if (beside.count == 0 && std::min(end, way.dot(lead.points[from + 1] - a)) - std::max(start, 0.0) <= gridStep) {
                            break;
                        }
                        const double offset = aside(way).dot(path.points[i + beside.count] - a);
                        if (beside.count == 0) {
                            beside.offset = offset;
                        } else if (std::abs(offset - beside.offset) > gridStep) {
                            break;
                        }
                        ++beside.count;
                    }
                    if (beside.count > 0) {
                        found.push_back(beside);
                    }
                }
            }
            return found;
        };

        /// One way to have them, the less the better; how far they are all side by side for by it, and the most that two next to each other are apart.
        struct Candidate {
            std::tuple<long, long, double> worth;
            double size, gap;
            BusLayout layout;
        };

        std::vector<Candidate> candidates;
        for (std::size_t from = 0; from + 1 < lead.points.size(); ++from) {
            std::vector<std::vector<Beside>> found(wires.size());
            std::size_t count = lead.points.size() - 1 - from;
            for (std::size_t wire = 1; wire < wires.size(); ++wire) {
                found[wire] = besidesOf(wire, from);
                std::size_t most = 0;
                for (const Beside& each : found[wire]) {
                    most = std::max(most, each.count);
                }
                count = std::min(count, most);
            }
            for (; count > 0; --count) {
                BusLayout layout;
                layout.reversed.assign(wires.size(), 0);
                layout.offsets.assign(wires.size(), 0);
                std::vector<std::size_t> stretches(wires.size(), from);
                for (std::size_t wire = 1; wire < wires.size(); ++wire) {
                    const Beside* nearest = nullptr;
                    for (const Beside& each : found[wire]) {
                        if (each.count >= count && (!nearest || std::abs(each.offset) < std::abs(nearest->offset))) {
                            nearest = &each;
                        }
                    }
                    layout.reversed[wire] = static_cast<char>(nearest->turn);
                    layout.offsets[wire] = nearest->offset;
                    stretches[wire] = nearest->stretch;
                }
                // All there together, along the first of the stretches and the last, and none on another.
                const auto pathOf = [&](std::size_t wire) -> const CornerPath& {
                    return both[wire][static_cast<std::size_t>(layout.reversed[wire])];
                };
                const auto shared = [&](std::size_t n) {
                    const Vector2d way = wayOf(lead, from + n);
                    double first = -1e9, last = 1e9, start = 1e9, end = -1e9;
                    for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                        const CornerPath& path = pathOf(wire);
                        const double a = way.dot(path.points[stretches[wire] + n] - Point2d(0, 0)),
                                     b = way.dot(path.points[stretches[wire] + n + 1] - Point2d(0, 0));
                        first = std::max(first, a);
                        last = std::min(last, b);
                        start = std::min(start, a);
                        end = std::max(end, b);
                    }
                    return std::tuple(last - first, start, end);
                };
                const auto [sharedFirst, start, firstEnd] = shared(0);
                const auto [sharedLast, lastStart, end] = shared(count - 1);
                layout.order.resize(wires.size());
                std::iota(layout.order.begin(), layout.order.end(), 0);
                std::ranges::sort(layout.order, {}, [&](std::size_t wire) { return layout.offsets[wire]; });
                const std::vector<double> gaps = layout.gaps(half);
                if (sharedFirst <= gridStep || sharedLast <= gridStep || std::ranges::min(gaps) < -gridStep) {
                    continue;
                }
                const std::size_t right = layout.order.front(), left = layout.order.back();
                const double low = layout.offsets[right] - half[right], high = layout.offsets[left] + half[left], middle = (low + high) / 2;
                double size = 0;
                for (std::size_t n = 0; n < count; ++n) {
                    size += length(lead.points[from + n + 1] - lead.points[from + n]);
                }
                const std::tuple worth(std::lround((high - low) / gridStep), -static_cast<long>(count), -size);
                // At the first and the last, only where all of them are.
                double together = sharedFirst;
                if (count > 1) {
                    together += size + sharedLast - length(lead.points[from + 1] - lead.points[from]) -
                                length(lead.points[from + count] - lead.points[from + count - 1]);
                }

                for (double& offset : layout.offsets) {
                    offset -= middle;
                }
                const auto beside = [&](std::size_t n) {
                    return lead.points[from + n] + aside(wayOf(lead, from + n)) * middle;
                };
                const auto levelled = [&](std::size_t n, double along) {
                    const Vector2d way = wayOf(lead, from + n);
                    return beside(n) + way * (along - way.dot(beside(n) - Point2d(0, 0)));
                };
                layout.spine.push_back(levelled(0, start));
                for (std::size_t n = 1; n < count; ++n) {
                    const Vector2d in = wayOf(lead, from + n - 1), out = wayOf(lead, from + n);
                    layout.spine.push_back(beside(n - 1) + in * (cross(beside(n) - beside(n - 1), out) / cross(in, out)));
                }
                layout.spine.push_back(levelled(count - 1, end));
                // Those that are round, on the inside edge; that of a corner with no room for it is no guide.
                double corners = 0, others = 0;
                for (std::size_t n = 1; n < count; ++n) {
                    double least = 1e9, tightest = 1e9, widest = 0;
                    for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                        const double radius = pathOf(wire).radii[stretches[wire] + n];
                        least = std::min(least, radius - half[wire]);
                        tightest = std::min(tightest, radius);
                        widest = std::max(widest, radius);
                    }
                    // Where each goes round by itself, all are as round as was asked.
                    corners = std::max(corners, widest - tightest < gridStep ? tightest : least);
                }
                for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                    const CornerPath& path = pathOf(wire);
                    for (std::size_t i = 0; i < path.points.size(); ++i) {
                        others = std::max(others, path.radii[i]);
                        if (i + 1 == path.points.size()) {
                            continue;
                        }
                        const Vector2d way = wayOf(path, i);
                        layout.isSquare = layout.isSquare && std::min(std::abs(way.x()), std::abs(way.y())) < 1e-2;
                    }
                }
                layout.radius = corners > same ? corners : others;
                layout.stretches = std::move(stretches);
                candidates.push_back({worth, together, std::ranges::max(gaps), std::move(layout)});
                break;
            }
        }
        if (candidates.empty()) {
            return std::nullopt;
        }
        // Where they are nearest together, but not where that is only for a little by pads that are nearer together than they are, or further apart.
        constexpr double leastPart = 0.05, much = 0.2;
        const double longest = std::ranges::max(candidates, {}, &Candidate::size).size;
        double most = 0;
        for (const CornerPath& wire : wires) {
            most = std::max(most, lengthOf(wire));
        }
        std::optional<double> nearest;
        std::erase_if(candidates, [&](const Candidate& each) {
            if (each.size < longest * leastPart) {
                return true;
            }
            if (each.size > most * much) {
                return false;
            }
            if (!nearest) {
                nearest = leastGap(wires, half);
            }
            return each.gap > *nearest + 2 * gridStep;
        });
        if (candidates.empty()) {
            return std::nullopt;
        }
        return std::move(std::ranges::min_element(candidates, {}, &Candidate::worth)->layout);
    }

    double lengthOf(const CornerPath& path) {
        double sum = 0;
        for (std::size_t i = 1; i < path.points.size(); ++i) {
            const Vector2d in = path.points[i] - path.points[i - 1];
            sum += length(in);
            if (i + 1 == path.points.size() || path.radii[i] <= same) {
                continue;
            }
            const Vector2d out = path.points[i + 1] - path.points[i];
            // An arc for as much of the ways in and out of the corner.
            if (const auto tangent = tangentFor(unit(in), unit(out))) {
                sum += path.radii[i] * (2 * std::atan(*tangent) - 2 * *tangent);
            }
        }
        return sum;
    }

    namespace {

        /// How long the top of a meander is, and how far it is from one to the next, for each millimetre that a wire is wide to each side: twice its width between
        /// them, or as much, where there isn't room otherwise.
        constexpr double pitches[] = {6, 4};

        /// Meanders of one `pitch`.
        struct Meandering {
            const MeanderShape& shape;
            double pitch;
            /// How many of them can go as far along the wire as they may, and not as little.
            std::size_t longs = 0;

            /// The radius of the corners of one that goes `far` out.
            double radius(double far) const {
                if (!shape.isRound) {
                    return 0;
                }
                // At right angles two of them share each side; the arcs of half that take less of theirs.
                return shape.isSquare ? std::min(far, pitch) / 2 : std::min(far, pitch);
            }

            /// How much longer one makes a wire.
            double added(double far) const {
                if (shape.isSquare) {
                    return 2 * far - (8 - 2 * std::numbers::pi) * radius(far);
                }
                return 2 * (std::numbers::sqrt2 - 1) * far - 4 * (2 * (std::numbers::sqrt2 - 1) - std::numbers::pi / 4) * radius(far);
            }

            /// How far along the wire each of its sides goes.
            double lean(double far) const { return shape.isSquare ? 0 : far; }

            /// How much longer still it is for each of its ends that goes straight on to the next, on the other side, rather than turning onto the line.
            double joined(double far) const { return (2 - std::numbers::pi / 2) * radius(far); }

            /// How far along the wire all of it goes, if it is as long as they may be or not.
            double run(double far, bool isLong = false) const { return std::max({pitch + lean(far) * 2, shape.least, isLong ? shape.longest : 0}); }

            /// How far the wire goes along its own line from one to the next.
            double gap() const { return std::max(pitch, shape.least); }

            /// The furthest out that one can go, for how long it can be.
            double furthest() const {
                if (pitch > shape.longest + same) {
                    return 0;
                }
                return shape.isSquare ? shape.furthest : std::min(shape.furthest, (shape.longest - pitch) / 2);
            }
        };

        /// Where a meander can go: on which stretch of a wire, how far along it, to which side, and how far out there is room for.
        struct Meander {
            std::size_t stretch;
            double at, side, room;
            /// Whether the one before it, or after, is on the other side right next to it, with no going along the line in between.
            bool joinsLast = false, joinsNext = false;
            /// Whether it goes as far along the wire as it may.
            bool isLong = false;
        };

        /// `path` with `meanders`, which are in order along it, none further out than `most`.
        CornerPath withMeanders(const CornerPath& path, const std::vector<Meander>& meanders, double most, const Meandering& how) {
            CornerPath made;
            const auto add = [&](const Point2d& point, double radius) {
                made.points.push_back(point);
                made.radii.push_back(radius);
            };
            std::size_t next = 0;
            for (std::size_t i = 0; i < path.points.size(); ++i) {
                add(path.points[i], path.radii[i]);
                if (i + 1 == path.points.size()) {
                    break;
                }
                const Vector2d way = unit(path.points[i + 1] - path.points[i]);
                for (; next < meanders.size() && meanders[next].stretch == i; ++next) {
                    const Meander& each = meanders[next];
                    const double far = std::min(most, each.room), radius = how.radius(far);
                    const Point2d from = path.points[i] + way * each.at, to = from + way * how.run(far, each.isLong);
                    const Vector2d out = aside(way) * (each.side * far), on = way * how.lean(far);
                    if (!each.joinsLast) {
                        add(from, radius);
                    }
                    for (const Point2d& point : {from + out + on, to + out - on}) {
                        add(point, radius);
                    }
                    if (!each.joinsNext) {
                        add(to, radius);
                    }
                }
            }
            return made;
        }

        /// Some of a wire, by how far along its points each end of it is.
        using Part = std::pair<double, double>;

        /// Somewhere that a wire is to be made longer, by how far along its points that is; and how much of all that it needs, it needs there or before.
        struct MeanderGoal {
            double at, share;
        };

        /// Some of a wire that meanders are to go in: to which side, if that isn't nought, and whether those there can be as long as they may be.
        struct MeanderPart {
            double first, second;
            double side = 0;
            bool isLong = false;
        };

        /// Where the meanders of a wire are to go.
        struct MeanderPlaces {
            /// Each as near as can be to one of these, in the order they are along it.
            std::vector<MeanderGoal> goals;
            /// Or in these, from the first on.
            std::vector<MeanderPart> parts;
            /// Whether they can go nowhere else.
            bool isOnly = false;
        };

        double sizeOf(const CornerPath& path) {
            double size = 0;
            for (std::size_t i = 1; i < path.points.size(); ++i) {
                size += length(path.points[i] - path.points[i - 1]);
            }
            return size;
        }

        /// Makes `path` at least `least` longer, and no more than `most`, unless there isn't room. Its meanders go no further out than `furthest`, to those of
        /// `sides`, and with `isLow` there are more of them, and lower, than there have to be. `others` is all that is in its way, its own pads too.
        /// When `isCrossing`, those at right angles go from one side straight to the other where they can, and not along the line in between.
        /// They go in the `places` given as far as there is room there, and what doesn't as near its start as it can.
        bool lengthen(CornerPath& path, double half, double least, double most, double furthest, const Meandering& how, const std::vector<double>& sides,
                      bool isLow, bool isCrossing, const std::vector<const TrackField*>& others, const MeanderPlaces& places) {
            const double pitch = how.pitch;
            furthest = std::min(furthest, how.furthest());
            if (furthest < 0.05) {
                return false;
            }
            // Lower than this they are hardly worth it.
            const double leastHeight = std::min(0.3, furthest);
            std::vector<Meander> found;
            double sum = 0;
            std::size_t longs = 0;
            const double enough = isLow ? least * 2 : least;
            const auto inOrder = [](const Meander& a, const Meander& b) {
                return std::pair(a.stretch, a.at) < std::pair(b.stretch, b.at);
            };
            std::vector<double> starts = {0};
            for (std::size_t i = 1; i < path.points.size(); ++i) {
                starts.push_back(starts.back() + length(path.points[i] - path.points[i - 1]));
            }
            TrackNearby near, nearOwn;
            // Finds more of them in `part`, from its start on, until there are enough for `wanted`.
            const auto fill = [&](const MeanderPart& part, double wanted) {
                for (std::size_t i = 0; i + 1 < path.points.size() && sum < wanted; ++i) {
                    if (starts[i + 1] <= part.first || starts[i] >= part.second) {
                        continue;
                    }
                    const Point2d start = path.points[i];
                    const Vector2d along = path.points[i + 1] - start, way = unit(along);
                    const double size = length(along);
                    // What a corner's arc takes of it, and a little more.
                    const auto taken = [&](std::size_t corner) {
                        if (corner == 0 || corner + 1 == path.points.size()) {
                            return how.gap() / 2;
                        }
                        const auto tangent =
                            tangentFor(unit(path.points[corner] - path.points[corner - 1]), unit(path.points[corner + 1] - path.points[corner]));
                        return tangent.value_or(0) * path.radii[corner] + how.gap() / 2;
                    };
                    // What is left between those that it has.
                    std::vector<Part> free = {{std::max(taken(i), part.first - starts[i]), std::min(size - taken(i + 1), part.second - starts[i])}};
                    std::vector<Meander> had;
                    std::ranges::copy_if(found, std::back_inserter(had), [&](const Meander& each) { return each.stretch == i; });
                    std::ranges::sort(had, inOrder);
                    for (const Meander& each : had) {
                        const double end = free.back().second;
                        free.back().second = std::min(end, each.at - how.gap());
                        free.emplace_back(std::max(free.back().first, each.at + how.run(each.room, each.isLong) + how.gap()), end);
                    }
                    std::erase_if(free, [&](const Part& each) { return each.second - each.first < pitch; });
                    if (free.empty()) {
                        continue;
                    }
                    // The rest of the wire itself, with the meanders that it has so far, but for where this stretch meets it.
                    std::vector<TrackObstacle> own;
                    const auto keepOff = [&](std::size_t first, std::size_t last) {
                        if (last <= first) {
                            return;
                        }
                        CornerPath part;
                        part.points.assign(path.points.begin() + static_cast<std::ptrdiff_t>(first),
                                           path.points.begin() + static_cast<std::ptrdiff_t>(last) + 1);
                        part.radii.assign(part.points.size(), 0);
                        for (std::size_t n = first + 1; n < last; ++n) {
                            part.radii[n - first] = path.radii[n];
                        }
                        std::vector<Meander> before;
                        for (const Meander& each : found) {
                            if (each.stretch < first || each.stretch >= last) {
                                continue;
                            }
                            before.push_back(each);
                            before.back().stretch -= first;
                        }
                        std::ranges::sort(before, inOrder);
                        part = withMeanders(part, before, furthest, how);
                        std::vector<Point2d> flat = part.flattened(1e-3);
                        const auto cut = [&](bool isFront) {
                            if (isFront) {
                                std::ranges::reverse(flat);
                            }
                            double off = pitch;
                            while (flat.size() > 1) {
                                const Vector2d back = flat[flat.size() - 2] - flat.back();
                                if (length(back) > off) {
                                    flat.back() = flat.back() + unit(back) * off;
                                    break;
                                }
                                off -= length(back);
                                flat.pop_back();
                            }
                            if (isFront) {
                                std::ranges::reverse(flat);
                            }
                        };
                        cut(first == i + 1);
                        if (flat.size() > 1) {
                            own.push_back(trackObstacle(flat, half, pitch - half * 2));
                        }
                    };
                    keepOff(0, i);
                    keepOff(i + 1, path.points.size() - 1);
                    const TrackField self(std::move(own));
                    const auto isClear = [&](const Point2d& a, const Point2d& b) {
                        return self.isClear(a, b, half) && std::ranges::all_of(others, [&](const TrackField* field) { return field->isClear(a, b, half); });
                    };
                    const auto hasRoom = [&](const Point2d& point) {
                        return std::ranges::all_of(others, [&](const TrackField* field) { return field->room(point, half) >= half - same; });
                    };
                    for (const auto& [from, to] : free) {
                        double side = sides.back();
                        // Whether it is right after another.
                        bool isJoined = false;
                        for (double at = from; at + how.run(leastHeight) <= to + same && sum < wanted;) {
                            const Point2d first = start + way * at;
                            Meander best{i, at, side, 0};
                            if (hasRoom(first)) {
                                // One each side in turn, where there is as much room.
                                std::vector<double> turns = part.side != 0 && sides.size() > 1 ? std::vector<double>{part.side} : sides;
                                if (turns.size() > 1 && turns.front() == side) {
                                    std::ranges::reverse(turns);
                                }
                                if (isJoined) {
                                    turns.resize(1);
                                }
                                const auto tryTurn = [&](double each, bool isLong) {
                                    const auto fits = [&](double far, const auto& hasRoom, const auto& isClear) {
                                        if (at + how.run(far, isLong) > to + same) {
                                            return false;
                                        }
                                        const Vector2d out = aside(way) * (each * far), on = way * how.lean(far);
                                        const Point2d last = first + way * how.run(far, isLong);
                                        return hasRoom(last) && isClear(first, first + out + on) && isClear(last, last + out - on) &&
                                               isClear(first + out + on, last + out - on);
                                    };
                                    // Out from the wire, so that there is nothing inside it, which a lower one would run into.
                                    constexpr double reachStep = 0.2;
                                    double low = 0, high = leastHeight;
                                    if (fits(high, hasRoom, isClear)) {
                                        // Of all that there is, only what is near can be in the way of it any further out.
                                        const Vector2d on = way * std::min(how.run(furthest, isLong), to + same - at), out = aside(way) * (each * furthest);
                                        const std::array round = {first, first + on, first + out, first + on + out};
                                        near.gather(others, round, half);
                                        nearOwn.gather({&self}, round, half);
                                        const auto isRoomNear = [&](const Point2d& point) {
                                            return near.hasRoom(point);
                                        };
                                        const auto isClearNear = [&](const Point2d& a, const Point2d& b) {
                                            return nearOwn.isClear(a, b) && near.isClear(a, b);
                                        };
                                        do {
                                            low = high;
                                            high = std::min(high + reachStep, furthest);
                                        } while (low < furthest && fits(high, isRoomNear, isClearNear));
                                        for (int n = 0; n < 4 && low < high; ++n) {
                                            const double middle = (low + high) / 2;
                                            (fits(middle, isRoomNear, isClearNear) ? low : high) = middle;
                                        }
                                    }
                                    if (low > best.room + 0.01) {
                                        best = {i, at, each, low};
                                        best.isLong = isLong;
                                    }
                                };
                                if (part.isLong && longs < how.longs) {
                                    for (const double each : turns) {
                                        tryTurn(each, true);
                                    }
                                }
                                if (best.room < leastHeight) {
                                    for (const double each : turns) {
                                        tryTurn(each, false);
                                    }
                                }
                            }
                            if (best.room < leastHeight) {
                                at += isJoined ? how.gap() : pitch / 2;
                                isJoined = false;
                                continue;
                            }
                            side = best.side;
                            longs += best.isLong;
                            sum += how.added(best.room);
                            if (isJoined) {
                                sum += how.joined(best.room) + how.joined(found.back().room);
                                found.back().joinsNext = best.joinsLast = true;
                            }
                            found.push_back(best);
                            isJoined = isCrossing && how.shape.isSquare && sides.size() > 1 && part.side == 0;
                            at += how.run(best.room, best.isLong) + (isJoined ? 0 : how.gap());
                        }
                    }
                }
            };
            const MeanderPart all = {0, starts.back()};
            for (const MeanderPart& part : places.parts) {
                fill(part, enough);
            }
            for (const MeanderGoal& goal : places.goals) {
                const double wanted = enough * goal.share;
                if (sum >= wanted) {
                    continue;
                }
                // Within as little to each side of it as does.
                const auto before = found;
                const double had = sum;
                double low = 0, high = std::max(goal.at, all.second - goal.at);
                fill({goal.at - high, goal.at + high}, wanted);
                if (sum < wanted) {
                    continue;
                }
                auto best = found;
                double reached = sum;
                while (high - low > pitch / 2) {
                    const double middle = (low + high) / 2;
                    found = before;
                    sum = had;
                    fill({goal.at - middle, goal.at + middle}, wanted);
                    if (sum < wanted) {
                        low = middle;
                        continue;
                    }
                    high = middle;
                    best = found;
                    reached = sum;
                }
                found = std::move(best);
                sum = reached;
            }
            if (places.isOnly && sum < least) {
                return false;
            }
            if (!places.isOnly) {
                fill(all, enough);
            }
            if (sum < least && !(places.parts.empty() && places.goals.empty())) {
                // More of them fit one after another.
                found.clear();
                sum = 0;
                longs = 0;
                fill(all, enough);
            }
            if (sum < least) {
                return false;
            }
            const auto added = [&](double far) {
                double all = 0;
                for (const Meander& each : found) {
                    const double own = std::min(far, each.room);
                    all += how.added(own) + how.joined(own) * (each.joinsLast + each.joinsNext);
                }
                return all;
            };
            // Fewer, if they would all be hardly any, and those are enough.
            while (found.size() > 1 && added(leastHeight) > least) {
                const Meander last = found.back(), before = found[found.size() - 2];
                found.pop_back();
                if (last.joinsLast) {
                    found.back().joinsNext = false;
                }
                if (added(furthest) >= least) {
                    continue;
                }
                found.back() = before;
                found.push_back(last);
                break;
            }
            const double wanted = std::max(least, std::min(how.added(leastHeight), most));
            double low = 0, high = furthest;
            for (int n = 0; n < 60; ++n) {
                const double middle = (low + high) / 2;
                (added(middle) < wanted ? low : high) = middle;
            }
            std::ranges::sort(found, inOrder);
            path = withMeanders(path, found, high, how);
            return true;
        }

    }  // namespace

    bool cutBack(CornerPath& path, double half, bool isAllTheWay) {
        bool isAny = false;
        for (std::size_t i = 1; i + 2 < path.points.size();) {
            // On to b and back from c, which may be the same, to d, where it turns off to e.
            const Point2d a = path.points[i - 1], b = path.points[i];
            const std::size_t last = length(path.points[i + 1] - b) < 4 * half && i + 3 < path.points.size() ? i + 1 : i;
            const Point2d c = path.points[last], d = path.points[last + 1], e = path.points[last + 2];
            const Vector2d on = b - a, back = d - c, off = e - d;
            const double over = cross(on, off);
            const auto isBack = [&] {
                return on.dot(back) < -0.999 * length(on) * length(back);
            };
            // All the way back past where it turned on to it: it goes that way at once.
            if (isAllTheWay && isBack() && on.dot(d - a) < -1e-3 * length(on)) {
                const auto at = static_cast<std::ptrdiff_t>(i), to = static_cast<std::ptrdiff_t>(last);
                path.points.erase(path.points.begin() + at, path.points.begin() + to + 1);
                path.radii.erase(path.radii.begin() + at, path.radii.begin() + to + 1);
                if (i > 1) {
                    const Vector2d in = a - path.points[i - 2];
                    const double halfway = std::atan2(std::abs(cross(in, d - a)), in.dot(d - a)) / 2;
                    path.radii[i - 1] = halfway > 0.01 ? std::min(path.radii[i - 1], std::min(length(in), length(d - a)) / 2 / std::tan(halfway)) : 0;
                }
                isAny = true;
                continue;
            }
            if (!isBack() || std::abs(over) < 0.1 * length(on) * length(off)) {
                ++i;
                continue;
            }
            // Where the way on crosses that off it.
            const double along = cross(d - a, off) / over;
            const Point2d turn = a + on * along;
            if (along * length(on) < 1e-3 || along > 1 || (e - turn).dot(off) <= 0) {
                ++i;
                continue;
            }
            const double halfway = std::atan2(std::abs(over), on.dot(off)) / 2;
            const double radius = std::min(path.radii[last + 1], std::min(length(turn - a), length(e - turn)) / 2 / std::tan(halfway));
            const auto at = static_cast<std::ptrdiff_t>(i), to = static_cast<std::ptrdiff_t>(last);
            path.points[i] = turn;
            path.radii[i] = radius;
            path.points.erase(path.points.begin() + at + 1, path.points.begin() + to + 2);
            path.radii.erase(path.radii.begin() + at + 1, path.radii.begin() + to + 2);
            isAny = true;
        }
        return isAny;
    }

    double MeanderShape::shortest(double half) const {
        return half * std::ranges::min(pitches) + (isSquare ? 0 : 0.2);
    }

    bool straighten(CornerPath& path, double half, double least, double longest, const std::optional<Among>& among) {
        // Files have places to the nanometre.
        constexpr double nearby = 1e-4;
        // As long along its top as they are, or along all of it, with sides that lean by as much.
        const auto isPitch = [&](double size, double lean) {
            if (among) {
                // Its top is longer than that of the middle of them, or shorter, as it is outside or inside it.
                const double more = 2 * std::abs(among->offset) * (lean > nearby ? std::numbers::sqrt2 - 1 : 1);
                return std::ranges::any_of(std::array{size - more, size + more}, [&](double middle) {
                    return std::ranges::any_of(pitches, [&](double each) { return std::abs(middle - each * among->reach) < 2 * nearby; }) ||
                           (least > 0 && std::abs(middle + lean * 2 - least) < 2 * nearby) ||
                           (longest > 0 && std::abs(middle + lean * 2 - longest) < 2 * nearby);
                });
            }
            return std::ranges::any_of(pitches, [&](double each) { return std::abs(size - each * half) < nearby; }) ||
                   (least > 0 && std::abs(size + lean * 2 - least) < nearby) || (longest > 0 && std::abs(size + lean * 2 - longest) < nearby);
        };
        // Of some that go from side to side, the last of the points there from the one at `first`, where they leave the line, seen as going `way`; nought if they
        // aren't that.
        const auto endOfJoined = [&](std::size_t first, const Vector2d& way, double near) -> std::size_t {
            const auto& points = path.points;
            const Point2d a = points[first];
            double before = 0;
            for (std::size_t i = first; i + 3 < points.size(); i += 2) {
                const Vector2d out = points[i + 1] - points[i], top = points[i + 2] - points[i + 1], back = points[i + 3] - points[i + 2];
                const double far = cross(way, points[i + 1] - a);
                if (std::abs(way.dot(out)) > near || std::abs(cross(way, top)) > near || std::abs(way.dot(back)) > near) {
                    return 0;
                }
                if (std::abs(far) < 4e-4 || far * before > 0 || way.dot(top) <= 0 || !isPitch(length(top), 0)) {
                    return 0;
                }
                before = far;
                if (std::abs(cross(way, points[i + 3] - a)) > near) {
                    continue;
                }
                return i > first && i + 4 < points.size() && way.dot(points[i + 4] - points[i + 3]) > 0 &&
                               std::abs(cross(way, points[i + 4] - points[i + 3])) < near
                           ? i + 3
                           : 0;
            }
            return 0;
        };
        bool isAny = false;
        for (std::size_t i = 1; i + 4 < path.points.size();) {
            // Which way the line goes is known best from where they come back to it.
            if (const std::size_t rough = endOfJoined(i, unit(path.points[i] - path.points[i - 1]), 1e-2); rough > 0) {
                const Vector2d along = unit(path.points[rough] - path.points[i]);
                if (endOfJoined(i, along, nearby) == rough && std::abs(cross(along, path.points[i] - path.points[i - 1])) < nearby) {
                    path.points.erase(path.points.begin() + static_cast<std::ptrdiff_t>(i), path.points.begin() + static_cast<std::ptrdiff_t>(rough) + 1);
                    path.radii.erase(path.radii.begin() + static_cast<std::ptrdiff_t>(i), path.radii.begin() + static_cast<std::ptrdiff_t>(rough) + 1);
                    isAny = true;
                    continue;
                }
            }
            const Point2d &before = path.points[i - 1], &a = path.points[i], &b = path.points[i + 1], &c = path.points[i + 2], &d = path.points[i + 3],
                          &after = path.points[i + 4];
            const Vector2d way = unit(d - a), out = b - a, back = c - d;
            const auto isAlong = [&](const Point2d& from, const Point2d& to) {
                return way.dot(to - from) > 0 && std::abs(cross(way, to - from)) < nearby;
            };
            // Its sides are as far out, and lean as much, by nothing or by half a right angle.
            const double far = cross(way, out), lean = way.dot(out);
            const bool isLike = std::abs(cross(way, back) - far) < nearby && std::abs(way.dot(back) + lean) < nearby &&
                                (std::abs(lean) < nearby || std::abs(lean - std::abs(far)) < nearby);
            if (!isLike || std::abs(far) < 4e-4 || !isPitch(length(c - b), std::abs(lean)) || !isAlong(b, c) || !isAlong(before, a) || !isAlong(d, after)) {
                ++i;
                continue;
            }
            const auto first = static_cast<std::ptrdiff_t>(i);
            path.points.erase(path.points.begin() + first, path.points.begin() + first + 4);
            path.radii.erase(path.radii.begin() + first, path.radii.begin() + first + 4);
            isAny = true;
        }
        return isAny;
    }

    namespace {

        /// Which places of a wire are beside which of another, from the start of both to the end: how far along the points of each, and how far to the right of the
        /// other, as it is shown, it is.
        struct Beside {
            std::vector<std::pair<double, double>> places;
            double off = 0;
        };

        Beside besideOf(const CornerPath& wire, const CornerPath& other) {
            constexpr std::size_t mostSamples = 400;
            const double step = std::max({0.25, sizeOf(wire) / mostSamples, sizeOf(other) / mostSamples});

            struct Place {
                Point2d point;
                Vector2d way;
                double along;
            };

            const auto placesOf = [&](const CornerPath& path) {
                std::vector<Place> places;
                double start = 0;
                for (std::size_t i = 1; i < path.points.size(); ++i) {
                    const Vector2d on = path.points[i] - path.points[i - 1];
                    const double size = length(on);
                    if (size < same) {
                        continue;
                    }
                    const auto count = static_cast<std::size_t>(std::ceil(size / step));
                    for (std::size_t n = places.empty() ? 0 : 1; n <= count; ++n) {
                        const double along = size * static_cast<double>(n) / static_cast<double>(count);
                        places.push_back({path.points[i - 1] + unit(on) * along, unit(on), start + along});
                    }
                    start += size;
                }
                return places;
            };
            const auto a = placesOf(wire), b = placesOf(other);
            Beside beside;
            if (a.empty() || b.empty()) {
                return beside;
            }
            // The way to go along both, never back, with them nearest to each other all in all.
            std::vector<double> before(b.size(), INFINITY), now(b.size());
            std::vector<char> steps(a.size() * b.size());
            for (std::size_t i = 0; i < a.size(); ++i) {
                for (std::size_t j = 0; j < b.size(); ++j) {
                    double least = i + j == 0 ? 0 : INFINITY;
                    char from = 0;
                    const auto take = [&](double cost, char way) {
                        from = cost < least ? way : from;
                        least = cost < least ? cost : least;
                    };
                    if (i > 0 && j > 0) {
                        take(before[j - 1], 3);
                    }
                    if (i > 0) {
                        take(before[j], 1);
                    }
                    if (j > 0) {
                        take(now[j - 1], 2);
                    }
                    const Vector2d apart = a[i].point - b[j].point;
                    now[j] = least + std::sqrt(apart.dot(apart));
                    steps[i * b.size() + j] = from;
                }
                std::swap(before, now);
            }
            for (std::size_t i = a.size() - 1, j = b.size() - 1;;) {
                beside.places.emplace_back(a[i].along, b[j].along);
                beside.off += cross(b[j].way, a[i].point - b[j].point);
                const char from = steps[i * b.size() + j];
                if (from == 0) {
                    break;
                }
                if (from != 2) {
                    --i;
                }
                if (from != 1) {
                    --j;
                }
            }
            beside.off /= static_cast<double>(beside.places.size());
            std::ranges::reverse(beside.places);
            return beside;
        }

        /// Where a wire, beside a longer one as in `beside`, gets shorter than that, and stays so.
        std::vector<MeanderGoal> errorsOf(const Beside& beside) {
            struct Error {
                double from, to, at, size;
            };

            // Nearer to each other than this, they are one.
            constexpr double nearby = 2;
            std::vector<Error> errors;
            double left = INFINITY;
            for (std::size_t i = beside.places.size(); i-- > 0;) {
                const auto& [along, other] = beside.places[i];
                // What is made up for further on isn't one.
                const double next = i == 0 ? 0 : std::min(left, std::max(0.0, other - along));
                if (std::isfinite(left) && left - next > same) {
                    const double size = left - next, at = (along + beside.places[i + 1].first) / 2;
                    if (!errors.empty() && errors.back().from - at < nearby) {
                        Error& last = errors.back();
                        last.at = (last.at * last.size + at * size) / (last.size + size);
                        last.size += size;
                        last.from = at;
                    } else {
                        errors.push_back({at, at, at, size});
                    }
                }
                left = next;
            }
            std::ranges::reverse(errors);
            double all = 0;
            for (const Error& each : errors) {
                all += each.size;
            }
            // Too little for a meander of its own goes with the one next to it.
            while (errors.size() > 1) {
                const auto least = std::ranges::min_element(errors, {}, &Error::size);
                if (least->size >= std::max(0.6, all * 0.05)) {
                    break;
                }
                const bool isBefore = least != errors.begin() && (least + 1 == errors.end() || least->at - (least - 1)->at <= (least + 1)->at - least->at);
                (isBefore ? least - 1 : least + 1)->size += least->size;
                errors.erase(least);
            }
            std::vector<MeanderGoal> goals;
            double sum = 0;
            for (const Error& each : errors) {
                goals.push_back({each.at, all > 0 ? (sum += each.size) / all : 1});
            }
            if (!goals.empty()) {
                goals.back().share = 1;
            }
            return goals;
        }

        /// Further than this from each other, two wires are as good as not beside each other.
        constexpr double furthestCoupled = 3;

        /// How much two wires `far` from each other, from middle to middle, couple for each millimetre that they go the same way.
        double couplingAt(double far) {
            return far < furthestCoupled ? 1 / std::max(far * far, 1e-4) - 1 / (furthestCoupled * furthestCoupled) : 0;
        }

        /// A way, with what of it is near any place quick to find.
        class NearWay {
        public:
            explicit NearWay(const std::vector<Point2d>& points) {
                if (points.empty()) {
                    return;
                }
                corner = points.front();
                Point2d last = corner;
                for (const Point2d& point : points) {
                    corner = {std::min(corner.x(), point.x()), std::min(corner.y(), point.y())};
                    last = {std::max(last.x(), point.x()), std::max(last.y(), point.y())};
                }
                corner = corner - Vector2d(furthestCoupled, furthestCoupled);
                const Vector2d all = last - corner + Vector2d(furthestCoupled, furthestCoupled);
                cell = std::max(furthestCoupled / 2, std::max(all.x(), all.y()) / 200);
                columns = static_cast<std::size_t>(all.x() / cell) + 1;
                rows = static_cast<std::size_t>(all.y() / cell) + 1;
                cells.resize(columns * rows);
                for (std::size_t i = 1; i < points.size(); ++i) {
                    const Vector2d on = points[i] - points[i - 1];
                    if (length(on) < same) {
                        continue;
                    }
                    const auto at = static_cast<std::uint32_t>(pieces.size());
                    pieces.push_back({points[i - 1], unit(on), length(on)});
                    const Vector2d a = points[i - 1] - corner, b = points[i] - corner;
                    const auto from = [&](double x, double y) {
                        return static_cast<std::size_t>(std::max(0.0, std::min(x, y) - furthestCoupled) / cell);
                    };
                    const auto to = [&](double x, double y, std::size_t count) {
                        return std::min(count - 1, static_cast<std::size_t>((std::max(x, y) + furthestCoupled) / cell));
                    };
                    for (std::size_t row = from(a.y(), b.y()); row <= to(a.y(), b.y(), rows); ++row) {
                        for (std::size_t column = from(a.x(), b.x()); column <= to(a.x(), b.x(), columns); ++column) {
                            cells[row * columns + column].push_back(at);
                        }
                    }
                }
            }

            /// How far `point` is from it; infinitely if it is further than they couple.
            double distance(const Point2d& point) const {
                double least = furthestCoupled * furthestCoupled;
                forEachNear(point, [&](const Vector2d& off, const Vector2d&) { least = std::min(least, off.dot(off)); });
                return least < furthestCoupled * furthestCoupled ? std::sqrt(least) : INFINITY;
            }

            /// How much a wire at `point` that goes `way` couples to it, for each millimetre: as much as to whichever piece of it that is most to.
            double couplingOf(const Point2d& point, const Vector2d& way) const {
                double most = 0;
                forEachNear(point, [&](const Vector2d& off, const Vector2d& on) {
                    const double far = off.dot(off);
                    if (far < furthestCoupled * furthestCoupled) {
                        most = std::max(most, std::abs(way.dot(on)) * (1 / std::max(far, 1e-4) - 1 / (furthestCoupled * furthestCoupled)));
                    }
                });
                return most;
            }

        private:
            struct Piece {
                Point2d from;
                Vector2d way;
                double size;
            };

            void forEachNear(const Point2d& point, const auto& body) const {
                const Vector2d at = point - corner;
                if (cells.empty() || at.x() < 0 || at.y() < 0) {
                    return;
                }
                const auto column = static_cast<std::size_t>(at.x() / cell), row = static_cast<std::size_t>(at.y() / cell);
                if (column >= columns || row >= rows) {
                    return;
                }
                for (const std::uint32_t i : cells[row * columns + column]) {
                    const Piece& piece = pieces[i];
                    const Vector2d off = point - piece.from;
                    body(off - piece.way * std::clamp(off.dot(piece.way), 0.0, piece.size), piece.way);
                }
            }

            Point2d corner;
            double cell = 1;
            std::size_t columns = 0, rows = 0;
            std::vector<Piece> pieces;
            std::vector<std::vector<std::uint32_t>> cells;
        };

        /// How much a wire along `points` couples to `others`.
        double couplingOf(const std::vector<Point2d>& points, const std::vector<const NearWay*>& others) {
            constexpr double step = 0.15;
            double all = 0;
            for (std::size_t i = 1; i < points.size(); ++i) {
                const Vector2d on = points[i] - points[i - 1];
                const double size = length(on);
                if (size < same) {
                    continue;
                }
                const Vector2d way = unit(on);
                const double count = std::ceil(size / step);
                for (double n = 0.5; n < count; ++n) {
                    for (const NearWay* other : others) {
                        all += other->couplingOf(points[i - 1] + on * (n / count), way) * size / count;
                    }
                }
            }
            return all;
        }

        /// Where the meanders of each wire of a bus have it couple least to those next to it.
        class Interleaving {
        public:
            Interleaving() = default;

            /// `wires` all go from the start of the bus on, and `besides` is where each is beside the longest.
            Interleaving(const std::vector<CornerPath>& wires, const std::vector<Beside>& besides) : order(wires.size()), ranks(wires.size()) {
                std::iota(order.begin(), order.end(), std::size_t(0));
                std::ranges::stable_sort(order, {}, [&](std::size_t i) { return besides[i].off; });
                for (std::size_t n = 0; n < order.size(); ++n) {
                    ranks[order[n]] = n;
                }
                for (std::size_t i = 0; i < wires.size(); ++i) {
                    std::vector<Place>& own = places.emplace_back();
                    std::size_t at = 1;
                    double start = 0;
                    for (const auto& [along, other] : besides[i].places) {
                        const auto& points = wires[i].points;
                        while (at + 1 < points.size() && along > start + length(points[at] - points[at - 1])) {
                            start += length(points[at] - points[at - 1]);
                            ++at;
                        }
                        if (own.empty() || along > own.back().along) {
                            own.push_back({points[at - 1] + unit(points[at] - points[at - 1]) * (along - start), along, other});
                        }
                    }
                }
            }

            /// The wire next to `i` to the left of the bus, or to its right, if there is one.
            std::optional<std::size_t> nextTo(std::size_t i, bool isRight) const {
                if (isRight ? ranks[i] + 1 == order.size() : ranks[i] == 0) {
                    return std::nullopt;
                }
                return order[isRight ? ranks[i] + 1 : ranks[i] - 1];
            }

            /// The parts of wire `i` with room for meanders to `sides` that go `far` out, or for some that go at least `least`, each about `size` along the bus: from
            /// those where they add least to how much it couples, for how much longer they make it, on. `left` and `right` are the wires next to it, if there are any,
            /// with what they have so far, and it can be as near to them as `clear` says. Some may be long where being out there is better than not.
            std::vector<MeanderPart> partsOf(std::size_t i, double far, double least, double size, const std::vector<double>& sides, const NearWay* left,
                                             const NearWay* right, const std::array<double, 2>& clear) const {
                struct Cell {
                    MeanderPart part;
                    std::size_t at;
                    std::array<double, 2> away;
                    double cost = INFINITY;
                };

                std::vector<Cell> cells;
                for (const Place& place : places[i]) {
                    const auto at = static_cast<std::size_t>(std::max(0.0, place.other) / size);
                    if (cells.empty() || cells.back().at != at) {
                        // From where the one before it ends.
                        cells.push_back({{cells.empty() ? place.along : cells.back().part.second, place.along}, at, {INFINITY, INFINITY}});
                    }
                    Cell& cell = cells.back();
                    cell.part.second = place.along;
                    cell.away[0] = std::min(cell.away[0], left ? left->distance(place.point) : INFINITY);
                    cell.away[1] = std::min(cell.away[1], right ? right->distance(place.point) : INFINITY);
                }
                for (Cell& cell : cells) {
                    for (const double side : sides) {
                        const std::size_t to = side > 0 ? 1 : 0;
                        const double out = std::min(far, cell.away[to] - clear[to]);
                        if (out < least) {
                            continue;
                        }
                        const double more =
                            couplingAt(cell.away[to] - out) + couplingAt(cell.away[1 - to] + out) - couplingAt(cell.away[0]) - couplingAt(cell.away[1]);
                        if (more / out < cell.cost) {
                            cell.cost = more / out;
                            cell.part.side = side;
                            cell.part.isLong = more <= 0;
                        }
                    }
                }
                // Those that long ones can go in are one where they are next to each other.
                std::vector<Cell> parts;
                for (const Cell& cell : cells) {
                    if (!std::isfinite(cell.cost)) {
                        continue;
                    }
                    if (!parts.empty() && cell.part.isLong && parts.back().part.isLong && parts.back().part.side == cell.part.side &&
                        parts.back().part.second == cell.part.first) {
                        const double before = parts.back().part.second - parts.back().part.first, more = cell.part.second - cell.part.first;
                        parts.back().cost = (parts.back().cost * before + cell.cost * more) / std::max(before + more, same);
                        parts.back().part.second = cell.part.second;
                    } else {
                        parts.push_back(cell);
                    }
                }
                std::ranges::stable_sort(parts, {}, [](const Cell& each) { return std::round(each.cost * 1e4); });
                std::vector<MeanderPart> found;
                for (const Cell& each : parts) {
                    found.push_back(each.part);
                }
                return found;
            }

        private:
            struct Place {
                Point2d point;
                double along, other;
            };

            /// The wires from the left of the bus to its right, and where each is in that.
            std::vector<std::size_t> order, ranks;
            /// Places along each wire, by how far along it, and along the longest, they are.
            std::vector<std::vector<Place>> places;
        };

    }  // namespace

    double coupling(const std::vector<CornerPath>& wires) {
        std::vector<std::vector<Point2d>> flat;
        std::vector<NearWay> near;
        for (const CornerPath& wire : wires) {
            flat.push_back(wire.flattened(2e-3));
            near.emplace_back(flat.back());
        }
        double all = 0;
        for (std::size_t i = 0; i < wires.size(); ++i) {
            std::vector<const NearWay*> others;
            for (std::size_t j = 0; j < wires.size(); ++j) {
                if (j != i) {
                    others.push_back(&near[j]);
                }
            }
            all += couplingOf(flat[i], others);
        }
        return all / 2;
    }

    namespace {

        /// How long each of `wires` is, with what more `to` says it has.
        std::vector<double> lengthsOf(const std::vector<CornerPath>& wires, const BalanceTo& to) {
            std::vector<double> lengths;
            for (std::size_t i = 0; i < wires.size(); ++i) {
                lengths.push_back(lengthOf(wires[i]) + (i < to.extra.size() ? to.extra[i] : 0));
            }
            return lengths;
        }

        /// Of `balance`, that which leaves the wires where they are but for the meanders. When it `isQuick`, only the one way: as high as there is room for.
        /// If `isBest`, interleaved ones are then put where they are better than that.
        bool balanceInPlace(std::vector<CornerPath>& wires, const std::vector<double>& half, const std::vector<std::vector<double>>& apart, const BalanceTo& to,
                            const MeanderShape& shape, const std::vector<char>& isBack, const std::vector<char>& isFromEnd,
                            const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& whole, bool isQuick, bool isBest,
                            const std::function<bool()>& isMoot) {
            const double within = to.within;
            const std::vector<double> lengths = lengthsOf(wires, to);
            const double longest = std::max(to.length.value_or(0), std::ranges::max(lengths));
            // Nearer than this to as long as asked, one is: a meander for so little would be too small to be made out as one again.
            constexpr double nearEnough = 1e-3;
            std::vector<std::size_t> order;
            for (std::size_t i = 0; i < wires.size(); ++i) {
                if (longest - lengths[i] > within + nearEnough) {
                    order.push_back(i);
                }
            }
            if (order.empty()) {
                return true;
            }
            // Those with most to gain first, or last.
            std::ranges::stable_sort(order, {}, [&](std::size_t i) { return lengths[i]; });
            const std::vector<std::size_t> back(order.rbegin(), order.rend());
            std::vector<std::vector<Point2d>> plain;
            constexpr double flatness = 2e-3;
            for (const CornerPath& wire : wires) {
                plain.push_back(wire.flattened(flatness));
            }
            // As low as does.
            std::vector<double> heights;
            for (double furthest = 1; !isQuick && furthest < shape.furthest; furthest *= 2) {
                heights.push_back(furthest);
            }
            heights.push_back(shape.furthest);
            // With y down, what `aside` gives is on the right as it is shown.
            const auto sidesOf = [&](std::size_t i) {
                std::vector<std::vector<double>> sides;
                const double left = isBack[i] ? 1 : -1;
                if (shape.isLeft && shape.isRight && !shape.isOneSided) {
                    return std::vector<std::vector<double>>{{left, -left}};
                }
                if (shape.isLeft) {
                    sides.push_back({left});
                }
                if (shape.isRight) {
                    sides.push_back({-left});
                }
                return sides;
            };
            // Where along each they go, seen from the start of the bus on.
            const auto turned = [](CornerPath path, bool isTurned) {
                if (isTurned) {
                    std::ranges::reverse(path.points);
                    std::ranges::reverse(path.radii);
                }
                return path;
            };
            std::vector<Beside> besides(wires.size());
            Interleaving interleaving;
            const auto findBesides = [&] {
                if (shape.mode != MeanderMode::AtError && shape.mode != MeanderMode::Interleaved) {
                    return;
                }
                const auto lead = static_cast<std::size_t>(std::ranges::max_element(lengths) - lengths.begin());
                const CornerPath other = turned(wires[lead], isFromEnd[lead]);
                geo::forEachIndex(wires.size(), [&](std::size_t i) {
                    if (i != lead) {
                        besides[i] = besideOf(turned(wires[i], isFromEnd[i]), other);
                    }
                });
                if (besides[lead].places.empty()) {
                    besides[lead].places = {{0, 0}, {sizeOf(other), sizeOf(other)}};
                }
                if (shape.mode == MeanderMode::Interleaved) {
                    std::vector<CornerPath> onwards;
                    for (std::size_t i = 0; i < wires.size(); ++i) {
                        onwards.push_back(turned(wires[i], isFromEnd[i]));
                    }
                    interleaving = Interleaving(onwards, besides);
                }
            };
            const auto placesOf = [&](std::size_t i) {
                MeanderPlaces places;
                if (shape.mode == MeanderMode::Centred) {
                    places.goals = {{sizeOf(wires[i]) / 2, 1}};
                }
                if (shape.mode == MeanderMode::AtError) {
                    places.goals = errorsOf(besides[i]);
                }
                return places;
            };
            // Any there is room for; where the shape has them; or if they are interleaved, those that have it couple least to the wires beside it.
            enum class Wanted {
                Any,
                Placed,
                Best
            };
            const auto isLongEnough = [&](std::size_t i, CornerPath& path, double wide, double furthest, bool isLow, bool isCrossing,
                                          const std::vector<std::vector<Point2d>>& flat, Wanted wanted) {
                std::vector<TrackObstacle> beside;
                for (std::size_t j = 0; j < wires.size(); ++j) {
                    if (j != i) {
                        beside.push_back(trackObstacle(flat[j], half[j], apart[i][j] + flatness));
                    }
                }
                const TrackField others(std::move(beside));
                const double least = longest - within - lengths[i];
                const Meandering how{shape, wide * half[i]};
                const bool isTurned = (isFromEnd[i] != 0) != (shape.mode == MeanderMode::FromEnd);
                const CornerPath plainOwn = turned(path, isTurned);
                auto allSides = sidesOf(i);
                for (auto& sides : allSides) {
                    if (isTurned) {
                        std::ranges::transform(sides, sides.begin(), std::negate());
                    }
                }
                std::vector<const TrackField*> inWay = {&others, fields[i].get(), &whole};
                for (std::size_t n = 0; i < to.also.size() && n < to.also[i].size(); ++n) {
                    inWay.push_back(to.also[i][n].get());
                }
                const auto isDoneWith = [&](CornerPath& own, double height, const std::vector<double>& sides, const MeanderPlaces& places,
                                            std::size_t longs = 0) {
                    return lengthen(own, half[i], least, least + to.over.value_or(within), height, Meandering{shape, how.pitch, longs}, sides, isLow,
                                    isCrossing, inWay, places);
                };

                struct Try {
                    double height;
                    const std::vector<double>* sides;
                    /// How many of those that can be long are.
                    double longs;
                    CornerPath path;
                    double cost = INFINITY;
                };

                std::vector<Try> tries;
                if (shape.mode == MeanderMode::Interleaved && wanted != Wanted::Any) {
                    for (double height = 0.4; height < furthest * 1.3; height *= 1.4) {
                        for (const auto& sides : allSides) {
                            const double far = std::min({height, furthest, how.furthest()});
                            if (far < 0.05) {
                                continue;
                            }
                            tries.push_back({.height = far, .sides = &sides, .longs = 0, .path = {}});
                            const double count = std::ceil(least / how.added(far));
                            if (wanted == Wanted::Best && how.run(far, true) > how.run(far) + same) {
                                tries.push_back({.height = far, .sides = &sides, .longs = count, .path = {}});
                                if (count > 2) {
                                    tries.push_back({.height = far, .sides = &sides, .longs = std::floor(count / 2), .path = {}});
                                }
                            }
                        }
                    }
                    std::array<std::optional<NearWay>, 2> next;
                    std::array<double, 2> clear = {0, 0};
                    std::vector<const NearWay*> nextTo;
                    for (const bool isRight : {false, true}) {
                        if (const auto j = interleaving.nextTo(i, isRight)) {
                            next[isRight].emplace(flat[*j]);
                            clear[isRight] = apart[i][*j] + half[i] + half[*j];
                            nextTo.push_back(&*next[isRight]);
                        }
                    }
                    const auto make = [&](Try& each) {
                        MeanderPlaces places;
                        places.isOnly = true;
                        places.parts = interleaving.partsOf(i, each.height, std::min(0.3, each.height), 4 * (how.pitch + how.gap()), *each.sides,
                                                            next[0] ? &*next[0] : nullptr, next[1] ? &*next[1] : nullptr, clear);
                        CornerPath own = plainOwn;
                        if (!isDoneWith(own, each.height, *each.sides, places, static_cast<std::size_t>(each.longs))) {
                            return false;
                        }
                        each.path = std::move(own);
                        return true;
                    };
                    if (wanted == Wanted::Best) {
                        geo::forEachIndex(tries.size(), [&](std::size_t n) {
                            if (!(isMoot && isMoot()) && make(tries[n])) {
                                tries[n].cost = couplingOf(tries[n].path.flattened(flatness), nextTo);
                            }
                        });
                        const auto best = std::ranges::min_element(tries, {}, &Try::cost);
                        if (best == tries.end() || best->cost >= couplingOf(flat[i], nextTo) * 0.999) {
                            return false;
                        }
                        path = turned(std::move(best->path), isTurned);
                        return true;
                    }
                    for (Try& each : tries) {
                        if (make(each)) {
                            path = turned(std::move(each.path), isTurned);
                            return true;
                        }
                    }
                }
                const MeanderPlaces places = wanted == Wanted::Any ? MeanderPlaces{} : placesOf(i);
                CornerPath own = plainOwn;
                if (!std::ranges::any_of(allSides, [&](const auto& sides) { return isDoneWith(own, furthest, sides, places); })) {
                    return false;
                }
                path = turned(std::move(own), isTurned);
                return true;
            };
            // As far apart along the wire as they are wide, or where there isn't room for that, from side to side with nothing in between; and then narrower.
            std::vector<std::pair<double, bool>> ways;
            for (const double wide : pitches) {
                ways.emplace_back(wide, false);
                if (shape.isSquare && shape.isLeft && shape.isRight && !shape.isOneSided) {
                    ways.emplace_back(wide, true);
                }
            }
            // Where one hasn't the room even with no meanders beside it, there is no need to look any further.
            std::vector<std::atomic<bool>> hasRoom(ways.size());
            for (auto& each : hasRoom) {
                each = true;
            }
            geo::forEachIndex(ways.size() * order.size(), [&](std::size_t n) {
                const std::size_t way = n / order.size(), i = order[n % order.size()];
                if (!hasRoom[way] || (isMoot && isMoot())) {
                    return;
                }
                CornerPath alone = wires[i];
                if (!isLongEnough(i, alone, ways[way].first, shape.furthest, false, ways[way].second, plain, Wanted::Any)) {
                    hasRoom[way] = false;
                }
            });

            struct Attempt {
                double wide;
                bool isCrossing;
                double furthest;
                bool isLow, isLast;
            };

            std::vector<Attempt> attempts;
            for (std::size_t way = 0; way < ways.size(); ++way) {
                if (!hasRoom[way]) {
                    continue;
                }
                for (const double furthest : heights) {
                    for (const auto& [isLow, isLast] : {std::pair(false, false), std::pair(true, false), std::pair(false, true), std::pair(true, true)}) {
                        if (!isQuick || (!isLow && !isLast)) {
                            attempts.push_back({ways[way].first, ways[way].second, furthest, isLow, isLast});
                        }
                    }
                }
            }
            if (attempts.empty() || (isMoot && isMoot())) {
                return false;
            }
            findBesides();
            std::vector<std::vector<CornerPath>> done(attempts.size());
            const auto first = firstThat(attempts.size(), isMoot, [&](std::size_t n, const std::function<bool()>& isPassed) {
                const Attempt& how = attempts[n];
                std::vector<CornerPath> made = wires;
                auto flat = plain;
                for (const std::size_t i : how.isLast ? back : order) {
                    if (isPassed() || !isLongEnough(i, made[i], how.wide, how.furthest, how.isLow, how.isCrossing, flat, Wanted::Placed)) {
                        return false;
                    }
                    flat[i] = made[i].flattened(flatness);
                }
                done[n] = std::move(made);
                return true;
            });
            if (!first) {
                return false;
            }
            std::vector<CornerPath> made = std::move(done[*first]);
            if (isBest && shape.mode == MeanderMode::Interleaved) {
                // Now that all of them have theirs, each can have them where they are better for those beside it, for as long as any can.
                const Attempt& how = attempts[*first];
                std::vector<std::vector<Point2d>> flat;
                for (const CornerPath& wire : made) {
                    flat.push_back(wire.flattened(flatness));
                }
                constexpr int mostRounds = 3;
                std::vector<char> isDue(wires.size(), 1);
                for (int round = 0; round < mostRounds; ++round) {
                    for (const std::size_t i : order) {
                        if (!isDue[i]) {
                            continue;
                        }
                        isDue[i] = 0;
                        CornerPath better = wires[i];
                        if ((isMoot && isMoot()) || !isLongEnough(i, better, how.wide, shape.furthest, false, how.isCrossing, flat, Wanted::Best)) {
                            continue;
                        }
                        made[i] = std::move(better);
                        flat[i] = made[i].flattened(flatness);
                        for (const bool isRight : {false, true}) {
                            if (const auto next = interleaving.nextTo(i, isRight)) {
                                isDue[*next] = 1;
                            }
                        }
                    }
                }
            }
            wires = std::move(made);
            return true;
        }

        /// Where all the wires of a bus go straight on side by side: from `low` to `high` along `way`.
        struct Straight {
            Vector2d way;
            double low, high;
            /// Of each wire, which of its stretches is there, whether it goes the other way along it, and how far to the side it is.
            std::vector<std::size_t> stretches;
            std::vector<char> against;
            std::vector<double> offsets;
            /// The wires, by how far to the side they are.
            std::vector<std::size_t> order;
        };

        double alongOf(const Vector2d& way, const Point2d& point) {
            return way.dot(point - Point2d(0, 0));
        }

        /// Those of `wires`, the longest first.
        std::vector<Straight> straightsOf(const std::vector<CornerPath>& wires, const std::vector<double>& half) {
            constexpr double leastStraight = 3;
            const auto taken = [](const CornerPath& path, std::size_t corner) {
                if (corner == 0 || corner + 1 == path.points.size()) {
                    return 0.0;
                }
                return tangentFor(unit(path.points[corner] - path.points[corner - 1]), unit(path.points[corner + 1] - path.points[corner])).value_or(0) *
                       path.radii[corner];
            };
            std::vector<Straight> found;
            const CornerPath& lead = wires.front();
            for (std::size_t from = 0; from + 1 < lead.points.size(); ++from) {
                if (length(lead.points[from + 1] - lead.points[from]) < leastStraight) {
                    continue;
                }
                Straight all{
                    .way = unit(lead.points[from + 1] - lead.points[from]),
                    .low = -1e9,
                    .high = 1e9,
                    .stretches = {},
                    .against = {},
                    .offsets = {},
                    .order = {}};
                const double beside = alongOf(aside(all.way), lead.points[from]);
                for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                    const CornerPath& path = wires[wire];
                    std::optional<std::size_t> nearest;
                    double low = 0, high = 0, off = INFINITY;
                    bool isAgainst = false;
                    for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
                        const Vector2d own = path.points[i + 1] - path.points[i];
                        if (std::abs(cross(all.way, own)) > 1e-4 * length(own) + 1e-5 || length(own) < leastStraight) {
                            continue;
                        }
                        const bool goesBack = all.way.dot(own) < 0;
                        const double start = alongOf(all.way, path.points[i]), end = alongOf(all.way, path.points[i + 1]);
                        const double a = goesBack ? end + taken(path, i + 1) : start + taken(path, i),
                                     b = goesBack ? start - taken(path, i) : end - taken(path, i + 1);
                        const double away = std::abs(alongOf(aside(all.way), path.points[i]) - beside);
                        if (std::min(b, all.high) - std::max(a, all.low) < leastStraight || away >= off) {
                            continue;
                        }
                        nearest = i;
                        off = away;
                        low = a;
                        high = b;
                        isAgainst = goesBack;
                    }
                    if (!nearest) {
                        break;
                    }
                    all.stretches.push_back(*nearest);
                    all.against.push_back(isAgainst);
                    all.offsets.push_back(alongOf(aside(all.way), path.points[*nearest]));
                    all.low = std::max(all.low, low + half[wire] * 8);
                    all.high = std::min(all.high, high - half[wire] * 8);
                }
                if (all.stretches.size() < wires.size() || all.high - all.low < leastStraight) {
                    continue;
                }
                all.order.resize(wires.size());
                std::iota(all.order.begin(), all.order.end(), 0);
                std::ranges::sort(all.order, {}, [&](std::size_t wire) { return all.offsets[wire]; });
                found.push_back(std::move(all));
            }
            std::ranges::stable_sort(found, std::greater(), [](const Straight& each) { return each.high - each.low; });
            return found;
        }

        /// How much later along the bus one that is a millimetre further in turns out to open it: a little more than has them as far apart as before as they do.
        double staggerOf(bool isSquare) {
            return isSquare ? 1.05 : 0.5;
        }

        /// Has each of `wires` go `moves` to the side along most of `there`, where it isn't nought, and back again: false if that is too short for it.
        /// What of each is new, if anything, is in `made`.
        bool openOut(std::vector<CornerPath>& wires, const Straight& there, const std::vector<double>& moves, bool isSquare, std::vector<CornerPath>& made) {
            // Longer than a meander is, and for some of those.
            constexpr double leastTop = 2;
            const double stagger = staggerOf(isSquare);
            made.assign(wires.size(), {});
            const double lowest = there.offsets[there.order.front()], highest = there.offsets[there.order.back()];
            // The corners of each no rounder than leaves them as far from those of the next one in, which are inside them.
            std::vector<double> radii(wires.size(), 0);
            if (std::ranges::any_of(wires,
                                    [](const CornerPath& wire) { return std::ranges::any_of(wire.radii, [](double radius) { return radius > same; }); })) {
                for (const bool isUp : {true, false}) {
                    std::vector<std::size_t> some = there.order;
                    if (!isUp) {
                        std::ranges::reverse(some);
                    }
                    std::optional<std::size_t> inner;
                    for (const std::size_t wire : some) {
                        const double far = isUp ? moves[wire] : -moves[wire];
                        if (far < 1e-6) {
                            continue;
                        }
                        radii[wire] = std::min(1.0, isSquare ? far * 0.45 : far);
                        if (inner) {
                            radii[wire] = std::min(radii[wire], radii[*inner] + std::abs(there.offsets[wire] - there.offsets[*inner]));
                        }
                        inner = wire;
                    }
                }
            }
            const double clear = std::ranges::max(radii) * (isSquare ? 1 : std::numbers::sqrt2 - 1);
            for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                const double move = moves[wire], far = std::abs(move);
                if (far < 1e-6) {
                    continue;
                }
                const double in = stagger * (move > 0 ? highest - there.offsets[wire] : there.offsets[wire] - lowest), lean = isSquare ? 0 : far;
                const double from = there.low + clear + in, to = there.high - clear - in;
                if (to - from - lean * 2 < leastTop) {
                    return false;
                }
                const Vector2d side = aside(there.way);
                const auto at = [&](double along, double off) {
                    return Point2d(0, 0) + there.way * along + side * (there.offsets[wire] + off);
                };
                std::vector<Point2d> points = {at(from, 0), at(from + lean, move), at(to - lean, move), at(to, 0)};
                if (there.against[wire]) {
                    std::ranges::reverse(points);
                }
                const std::vector<double> round(4, radii[wire]);
                CornerPath& path = wires[wire];
                const auto place = static_cast<std::ptrdiff_t>(there.stretches[wire] + 1);
                path.points.insert(path.points.begin() + place, points.begin(), points.end());
                path.radii.insert(path.radii.begin() + place, round.begin(), round.end());
                // With some of what comes before and after, as its first and last corners would be sharp without.
                const Vector2d on = there.way * ((there.against[wire] ? -1 : 1) * (clear + 0.05));
                points.insert(points.begin(), points.front() - on);
                points.push_back(points.back() + on);
                made[wire] = {std::move(points), {0, radii[wire], radii[wire], radii[wire], radii[wire], 0}};
            }
            return true;
        }

    }  // namespace

    std::vector<ClosedWire> closeUp(std::vector<CornerPath>& wires) {
        constexpr double nearby = 2e-4;

        struct Opened {
            std::size_t wire, at;
            Point2d from, to;
            double move, off, low, high;
            bool isSquare;
        };

        std::vector<ClosedWire> closed;
        for (std::size_t lead = 0; lead < wires.size(); ++lead) {
            for (std::size_t first = 1; first + 4 < wires[lead].points.size();) {
                const Vector2d way = unit(wires[lead].points[first + 3] - wires[lead].points[first]), side = aside(way);
                // What of `path` goes out to the side from its point `i`, along, and back.
                const auto openedAt = [&](std::size_t wire, std::size_t i) -> std::optional<Opened> {
                    const auto& points = wires[wire].points;
                    Point2d a = points[i], b = points[i + 1], c = points[i + 2], d = points[i + 3];
                    const auto isAlong = [&](const Point2d& from, const Point2d& to) {
                        return length(to - from) > nearby && std::abs(cross(way, to - from)) < nearby;
                    };
                    if (!isAlong(points[i - 1], a) || !isAlong(b, c) || !isAlong(d, points[i + 4]) || std::abs(cross(way, d - a)) > nearby) {
                        return std::nullopt;
                    }
                    if (way.dot(a - points[i - 1]) * way.dot(d - a) <= 0 || way.dot(points[i + 4] - d) * way.dot(d - a) <= 0 ||
                        way.dot(c - b) * way.dot(d - a) <= 0) {
                        return std::nullopt;
                    }
                    if (way.dot(d - a) < 0) {
                        std::swap(a, d);
                        std::swap(b, c);
                    }
                    const double move = side.dot(b - a), lean = way.dot(b - a);
                    if (std::abs(move) < 1e-3 || std::abs(way.dot(d - c) - lean) > nearby) {
                        return std::nullopt;
                    }
                    const bool isSquare = std::abs(lean) < nearby;
                    if (!isSquare && std::abs(lean - std::abs(move)) > nearby) {
                        return std::nullopt;
                    }
                    return Opened{wire, i, points[i], points[i + 3], move, side.dot(a - Point2d(0, 0)), alongOf(way, a), alongOf(way, d), isSquare};
                };
                const auto own = openedAt(lead, first);
                if (!own) {
                    ++first;
                    continue;
                }
                std::vector<Opened> all = {*own};
                for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                    if (wire == lead) {
                        continue;
                    }
                    for (std::size_t i = 1; i + 4 < wires[wire].points.size(); ++i) {
                        const auto each = openedAt(wire, i);
                        if (!each || each->isSquare != own->isSquare || std::min(each->high, own->high) <= std::max(each->low, own->low)) {
                            continue;
                        }
                        all.push_back(*each);
                        break;
                    }
                }
                // One at least stays where it was, and those to each side of it go further the further out they are, each turning later than that outside it.
                bool isOurs = all.size() < wires.size();
                for (const int sign : {1, -1}) {
                    std::vector<Opened> some;
                    std::ranges::copy_if(all, std::back_inserter(some), [&](const Opened& each) { return each.move * sign > 0; });
                    std::ranges::sort(some, {}, [&](const Opened& each) { return each.off * sign; });
                    for (std::size_t i = 1; i < some.size(); ++i) {
                        const Opened &in = some[i - 1], &out = some[i];
                        const double later = staggerOf(own->isSquare) * (out.off - in.off) * sign;
                        isOurs = isOurs && std::abs(out.move) > std::abs(in.move) - nearby && std::abs(in.low - out.low - later) < 1e-3 &&
                                 std::abs(out.high - in.high - later) < 1e-3;
                    }
                }
                if (!isOurs) {
                    ++first;
                    continue;
                }
                for (const Opened& each : all) {
                    closed.push_back({each.wire, each.from, each.to});
                    CornerPath& path = wires[each.wire];
                    const auto at = static_cast<std::ptrdiff_t>(each.at);
                    path.points.erase(path.points.begin() + at, path.points.begin() + at + 4);
                    path.radii.erase(path.radii.begin() + at, path.radii.begin() + at + 4);
                }
            }
        }
        return closed;
    }

    bool balance(std::vector<CornerPath>& wires, const std::vector<double>& half, const std::vector<std::vector<double>>& apart, double within,
                 const MeanderShape& shape, const std::vector<char>& isBack, const std::vector<char>& isFromEnd,
                 const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& whole, bool canOpen, const std::function<bool()>& isMoot) {
        return balance(wires, half, apart, BalanceTo{.within = within}, shape, isBack, isFromEnd, fields, whole, canOpen, isMoot);
    }

    bool balance(std::vector<CornerPath>& wires, const std::vector<double>& half, const std::vector<std::vector<double>>& apart, const BalanceTo& to,
                 const MeanderShape& shape, const std::vector<char>& isBack, const std::vector<char>& isFromEnd,
                 const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& whole, bool canOpen, const std::function<bool()>& isMoot) {
        if (balanceInPlace(wires, half, apart, to, shape, isBack, isFromEnd, fields, whole, false, true, isMoot)) {
            return true;
        }
        if (!canOpen || wires.size() < 2 || (isMoot && isMoot())) {
            return false;
        }
        const auto straights = straightsOf(wires, half);
        if (straights.empty()) {
            return false;
        }
        std::vector<double> needs = lengthsOf(wires, to);
        const double longest = std::max(to.length.value_or(0), std::ranges::max(needs));
        for (double& need : needs) {
            need = std::max(0.0, longest - to.within - need);
        }
        const double most = std::ranges::max(needs);
        if (most <= 0) {
            return false;
        }
        const bool isSquare = std::ranges::all_of(wires, [](const CornerPath& path) {
            for (std::size_t i = 1; i < path.points.size(); ++i) {
                const Vector2d way = unit(path.points[i] - path.points[i - 1]);
                if (std::min(std::abs(way.x()), std::abs(way.y())) > 1e-3) {
                    return false;
                }
            }
            return true;
        });
        const std::size_t count = wires.size();
        // Which stays where it is: that in the middle, or else one nearer an edge, with all the room made to one side.
        std::vector<std::size_t> anchors(count);
        std::iota(anchors.begin(), anchors.end(), 0);
        std::ranges::stable_sort(anchors, {}, [&](std::size_t i) { return std::abs(static_cast<double>(i) - static_cast<double>(count - 1) / 2); });
        if (count > 5) {
            anchors = {anchors.front(), 0, count - 1, count / 4, count - 1 - count / 4};
        }

        /// `now` opened out along `there` by up to `room` between two of them, if there is anywhere to.
        const auto opened = [&](const std::vector<CornerPath>& now, const Straight& there, double room) -> std::optional<std::vector<CornerPath>> {
            std::vector<double> sums(count, 0);
            for (std::size_t i = 1; i < count; ++i) {
                const std::size_t before = there.order[i - 1], after = there.order[i];
                sums[i] = sums[i - 1] + room * std::sqrt(std::max(needs[before], needs[after]) / most);
            }
            for (const std::size_t anchor : anchors) {
                std::vector<double> moves(count);
                for (std::size_t i = 0; i < count; ++i) {
                    moves[there.order[i]] = sums[i] - sums[anchor];
                }
                auto next = now;
                std::vector<CornerPath> made;
                if (!openOut(next, there, moves, isSquare, made)) {
                    continue;
                }
                std::vector<std::vector<Point2d>> flat;
                for (const CornerPath& wire : next) {
                    flat.push_back(wire.flattened(2e-3));
                }
                bool isClear = true;
                for (std::size_t i = 0; i < count && isClear; ++i) {
                    if (made[i].points.empty()) {
                        continue;
                    }
                    const auto own = made[i].flattened(2e-3);
                    for (std::size_t k = 1; k < own.size() && isClear; ++k) {
                        isClear = fields[i]->isClear(own[k - 1], own[k], half[i]) && whole.isClear(own[k - 1], own[k], half[i]) &&
                                  (i >= to.also.size() ||
                                   std::ranges::all_of(to.also[i], [&](const auto& field) { return field->isClear(own[k - 1], own[k], half[i]); }));
                    }
                    if (!isClear) {
                        break;
                    }
                    std::vector<TrackObstacle> beside;
                    for (std::size_t j = 0; j < count; ++j) {
                        if (j != i) {
                            beside.push_back(trackObstacle(flat[j], half[j], apart[i][j]));
                        }
                    }
                    const TrackField others(std::move(beside));
                    for (std::size_t k = 1; k < own.size() && isClear; ++k) {
                        isClear = others.isClear(own[k - 1], own[k], half[i] - 5e-3);
                    }
                }
                if (isClear) {
                    return next;
                }
            }
            return std::nullopt;
        };
        // By as little as does, along the longest of the straights, or that and the next.
        const double widest = shape.furthest * (shape.isOneSided || !shape.isLeft || !shape.isRight ? 1 : 2) + half.front() * 2;
        std::vector<std::pair<std::size_t, double>> attempts;
        for (std::size_t some = 1; some <= std::min<std::size_t>(straights.size(), 3); ++some) {
            for (double room = 0.4; room < widest * 1.3; room *= 1.4) {
                attempts.emplace_back(some, room);
            }
        }
        std::vector<std::vector<CornerPath>> done(attempts.size());
        std::vector<std::vector<CornerPath>> plain(attempts.size());
        const auto first = firstThat(attempts.size(), isMoot, [&](std::size_t index, const std::function<bool()>& isPassed) {
            const auto& [some, room] = attempts[index];
            auto made = wires;
            bool isOpen = false;
            for (std::size_t n = 0; n < some; ++n) {
                if (isPassed()) {
                    return false;
                }
                // Its stretches are elsewhere once another has been opened.
                const auto now = n == 0 ? straights : straightsOf(made, half);
                const auto there = std::ranges::find_if(now, [&](const Straight& each) {
                    return std::abs(cross(each.way, straights[n].way)) < 1e-4 && std::abs(each.low - straights[n].low) < 1e-3 &&
                           std::abs(each.high - straights[n].high) < 1e-3;
                });
                if (there == now.end()) {
                    continue;
                }
                if (auto next = opened(made, *there, std::min(room, widest))) {
                    made = std::move(*next);
                    isOpen = true;
                }
            }
            if (!isOpen || isPassed()) {
                return false;
            }
            plain[index] = made;
            if (!balanceInPlace(made, half, apart, to, shape, isBack, isFromEnd, fields, whole, true, false, isPassed)) {
                return false;
            }
            done[index] = std::move(made);
            return true;
        });
        if (!first) {
            return false;
        }
        wires = std::move(done[*first]);
        // Only this one is worth making better.
        if (shape.mode == MeanderMode::Interleaved) {
            std::vector<CornerPath>& best = plain[*first];
            if (balanceInPlace(best, half, apart, to, shape, isBack, isFromEnd, fields, whole, true, true, isMoot)) {
                wires = std::move(best);
            }
        }
        return true;
    }

}  // namespace qicad::routing
