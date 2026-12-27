/// @file
/// Bringing the tracks of a bus together, going side by side, round corners, and making them as long as each other.
#include "QiCad/Routing/TrackBus.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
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
        /// those that aren't there, and `lead` how far on they go first at the least.
        Jogs jogsTo(const std::vector<std::optional<std::pair<double, double>>>& across, const BusLanes& lanes, double lead, double radius, bool isSquare) {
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
                    jogs.to[i] = at;
                    jogs.from[i] = at - slant;
                    jogs.end = std::max(jogs.end, at + bend);
                }
            }
            return jogs;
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
        const double centre = how.line ? across(*how.line) : sum / count, reach = lanes.reach();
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
        for (const auto& [lead, radius] : tries) {
            const Jogs jogs = jogsTo(moves, lanes, lead, radius, how.isSquare);
            if (!endAt(jogs.end + how.further)) {
                continue;
            }
            std::vector<std::vector<Point2d>> fans(lanes.count());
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
            bool isClear = true;
            for (std::size_t i = 0; isClear && i < lanes.count(); ++i) {
                if (fans[i].size() < 2) {
                    continue;
                }
                const TrackField field = fieldOf(i, fans);
                for (std::size_t j = 1; isClear && j < fans[i].size(); ++j) {
                    isClear = field.isClear(fans[i][j - 1], fans[i][j], lanes.half[i] - same);
                }
            }
            if (isClear) {
                end.fans = std::move(fans);
                return end;
            }
            if (!isMoving) {
                break;
            }
        }
        // Nor is there any other way to be had where there is only so far to go.
        if (how.isStraight) {
            return std::nullopt;
        }

        // Whatever way each finds round what is there.
        double most = 0;
        for (const auto& move : moves) {
            if (move) {
                most = std::max(most, std::abs(move->first - move->second));
            }
        }
        // Slants are staggered to stay as far apart as the lanes; at right angles, each goes across in a place of its own.
        if (!endAt(most + reach * (how.isSquare ? 2 : 0.9) + widest * 2 + 0.2 + how.further)) {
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
                .distances = how.distances.empty() ? nullptr : how.distances[i].get(),
                .isAllOrNothing = true};
        };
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
        std::array<std::vector<std::vector<Point2d>>, 2> found;
        const auto first = firstThat(found.size(), nullptr, [&](std::size_t attempt, const std::function<bool()>& isMoot) {
            std::vector<std::vector<Point2d>> fans(lanes.count());
            for (std::size_t n = 0; n < order.size(); ++n) {
                const auto at = [&](std::size_t place) {
                    return order[attempt == 0 ? place : order.size() - 1 - place];
                };
                const std::size_t i = at(n);
                if (isMoot()) {
                    return false;
                }
                TrackRoute route = routeTrack(fieldOf(i, fans), requestOf(i));
                if (!route.arrives || route.points.size() < 2) {
                    return false;
                }
                std::ranges::reverse(route.points);
                fans[i] = std::move(route.points);
                // There is no way for one still to go whose ends this is too near to, or that it shuts in.
                for (std::size_t m = n + 1; m < order.size(); ++m) {
                    if (isShut(TrackField({trackObstacle(fans[i], lanes.half[i], lanes.apart[at(m)][i])}), at(m))) {
                        return false;
                    }
                }
                for (std::size_t m = n + 2; m < order.size(); ++m) {
                    if (isShutIn(fieldOf(at(m), fans), requestOf(at(m)))) {
                        return false;
                    }
                }
            }
            found[attempt] = std::move(fans);
            return true;
        });
        if (!first) {
            return std::nullopt;
        }
        end.fans = std::move(found[*first]);
        return end;
    }

    std::vector<geo::OutlineSide> CornerPath::sides() const {
        std::vector<geo::OutlineSide> sides;
        if (points.empty()) {
            return sides;
        }
        Point2d at = points.front();
        const auto line = [&](const Point2d& to) {
            if (length(to - at) <= same) {
                return;
            }
            sides.push_back({.end = to});
            at = to;
        };
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const Vector2d in = unit(points[i] - points[i - 1]), out = unit(points[i + 1] - points[i]);
            const auto tangent = tangentFor(in, out);
            if (radii[i] <= same || !tangent) {
                line(points[i]);
                continue;
            }
            const CornerArc arc = arcAt(points[i], in, out, radii[i], *tangent);
            line(arc.start);
            sides.push_back({.end = arc.end, .through = arc.middle});
            at = arc.end;
        }
        if (points.size() > 1) {
            line(points.back());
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
            for (int step = 0; step <= steps; ++step) {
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

    double leastGap(const std::vector<CornerPath>& wires, const std::vector<double>& half) {
        std::vector<std::vector<Point2d>> flat;
        for (const CornerPath& wire : wires) {
            flat.push_back(wire.flattened(1e-4));
        }
        const auto off = [](const Point2d& point, const Point2d& a, const Point2d& b) {
            const Vector2d on = b - a;
            const double size = on.dot(on);
            return length(point - (a + on * (size > 0 ? std::clamp(on.dot(point - a) / size, 0.0, 1.0) : 0)));
        };
        double least = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < flat.size(); ++i) {
            for (std::size_t j = 0; j < flat.size(); ++j) {
                if (i == j) {
                    continue;
                }
                // Those that don't cross are nearest at a corner or an end of one of them.
                for (const Point2d& point : flat[i]) {
                    for (std::size_t k = 1; k < flat[j].size(); ++k) {
                        least = std::min(least, off(point, flat[j][k - 1], flat[j][k]) - half[i] - half[j]);
                    }
                }
            }
        }
        return std::max(least, 0.0);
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
                        const double offset = aside(way).dot(path.points[i + beside.count] - lead.points[from + beside.count]);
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

        std::optional<BusLayout> best;
        std::tuple<long, long, double> bestWorth;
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
                if (best && worth >= bestWorth) {
                    break;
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
                    double least = 1e9;
                    for (std::size_t wire = 0; wire < wires.size(); ++wire) {
                        least = std::min(least, pathOf(wire).radii[stretches[wire] + n] - half[wire]);
                    }
                    corners = std::max(corners, least);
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
                best = std::move(layout);
                bestWorth = worth;
                break;
            }
        }
        return best;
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

            /// How far along the wire all of it goes.
            double run(double far) const { return std::max(pitch + lean(far) * 2, shape.least); }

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
                    const Point2d from = path.points[i] + way * each.at, to = from + way * how.run(far);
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

        /// Where the meanders of a wire are to go.
        struct MeanderPlaces {
            /// Each as near as can be to one of these, in the order they are along it.
            std::vector<MeanderGoal> goals;
            /// Or in these, from the first on.
            std::vector<Part> parts;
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
            const auto fill = [&](const Part& part, double wanted) {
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
                        free.emplace_back(std::max(free.back().first, each.at + how.run(each.room) + how.gap()), end);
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
                                std::vector<double> turns = sides;
                                if (turns.size() > 1 && turns.front() == side) {
                                    std::ranges::reverse(turns);
                                }
                                if (isJoined) {
                                    turns.resize(1);
                                }
                                for (const double each : turns) {
                                    const auto fits = [&](double far, const auto& hasRoom, const auto& isClear) {
                                        if (at + how.run(far) > to + same) {
                                            return false;
                                        }
                                        const Vector2d out = aside(way) * (each * far), on = way * how.lean(far);
                                        const Point2d last = first + way * how.run(far);
                                        return hasRoom(last) && isClear(first, first + out + on) && isClear(last, last + out - on) &&
                                               isClear(first + out + on, last + out - on);
                                    };
                                    // Out from the wire, so that there is nothing inside it, which a lower one would run into.
                                    constexpr double reachStep = 0.2;
                                    double low = 0, high = leastHeight;
                                    if (fits(high, hasRoom, isClear)) {
                                        // Of all that there is, only what is near can be in the way of it any further out.
                                        const Vector2d on = way * std::min(how.run(furthest), to + same - at), out = aside(way) * (each * furthest);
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
                                    }
                                }
                            }
                            if (best.room < leastHeight) {
                                at += isJoined ? how.gap() : pitch / 2;
                                isJoined = false;
                                continue;
                            }
                            side = best.side;
                            sum += how.added(best.room);
                            if (isJoined) {
                                sum += how.joined(best.room) + how.joined(found.back().room);
                                found.back().joinsNext = best.joinsLast = true;
                            }
                            found.push_back(best);
                            isJoined = isCrossing && how.shape.isSquare && sides.size() > 1;
                            at += how.run(best.room) + (isJoined ? 0 : how.gap());
                        }
                    }
                }
            };
            const Part all = {0, starts.back()};
            for (const Part& part : places.parts) {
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
            fill(all, enough);
            if (sum < least && !(places.parts.empty() && places.goals.empty())) {
                // More of them fit one after another.
                found.clear();
                sum = 0;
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

    bool cutBack(CornerPath& path, double half) {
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

    bool straighten(CornerPath& path, double half, double least) {
        // Files have places to the nanometre.
        constexpr double nearby = 1e-4;
        // As long along its top as they are, or along all of it, with sides that lean by as much.
        const auto isPitch = [&](double size, double lean) {
            return std::ranges::any_of(pitches, [&](double each) { return std::abs(size - each * half) < nearby; }) ||
                   (least > 0 && std::abs(size + lean * 2 - least) < nearby);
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

        /// Of `balance`, that which leaves the wires where they are but for the meanders. When it `isQuick`, only the one way: as high as there is room for.
        bool balanceInPlace(std::vector<CornerPath>& wires, const std::vector<double>& half, const std::vector<std::vector<double>>& apart, double within,
                            const MeanderShape& shape, const std::vector<char>& isBack, const std::vector<char>& isFromEnd,
                            const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& whole, bool isQuick,
                            const std::function<bool()>& isMoot) {
            std::vector<double> lengths;
            for (const CornerPath& wire : wires) {
                lengths.push_back(lengthOf(wire));
            }
            const double longest = std::ranges::max(lengths);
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
            std::vector<std::size_t> ranks(wires.size(), 0);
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
                for (std::size_t i = 0; i < wires.size(); ++i) {
                    ranks[i] = static_cast<std::size_t>(std::ranges::count_if(besides, [&](const Beside& each) { return each.off < besides[i].off; }));
                }
            };
            const auto placesOf = [&](std::size_t i, const Meandering& how) {
                MeanderPlaces places;
                if (shape.mode == MeanderMode::Centred) {
                    places.goals = {{sizeOf(wires[i]) / 2, 1}};
                }
                if (shape.mode == MeanderMode::AtError) {
                    places.goals = errorsOf(besides[i]);
                }
                if (shape.mode == MeanderMode::Interleaved) {
                    // Every other of the parts of the bus that have room for a few of them, and the wires next to it the others.
                    const double size = 4 * (how.pitch + how.gap());
                    std::size_t part = ranks[i] % 2;
                    std::optional<double> from;
                    for (const auto& [along, other] : besides[i].places) {
                        const auto now = static_cast<std::size_t>(other / size);
                        if (from && now > part) {
                            places.parts.emplace_back(*from, along);
                            from.reset();
                        }
                        while (now > part) {
                            part += 2;
                        }
                        if (now == part && !from) {
                            from = along;
                        }
                    }
                    if (from) {
                        places.parts.emplace_back(*from, sizeOf(wires[i]));
                    }
                }
                return places;
            };
            // `isPlaced` is whether it matters where they go, and not only whether there is room.
            const auto isLongEnough = [&](std::size_t i, CornerPath& path, double wide, double furthest, bool isLow, bool isCrossing,
                                          const std::vector<std::vector<Point2d>>& flat, bool isPlaced) {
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
                CornerPath own = turned(path, isTurned);
                const MeanderPlaces places = isPlaced ? placesOf(i, how) : MeanderPlaces{};
                const bool isDone = std::ranges::any_of(sidesOf(i), [&](auto sides) {
                    if (isTurned) {
                        std::ranges::transform(sides, sides.begin(), std::negate());
                    }
                    return lengthen(own, half[i], least, least + within, furthest, how, sides, isLow, isCrossing, {&others, fields[i].get(), &whole}, places);
                });
                if (isDone) {
                    path = turned(std::move(own), isTurned);
                }
                return isDone;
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
                if (!isLongEnough(i, alone, ways[way].first, shape.furthest, false, ways[way].second, plain, false)) {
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
                    if (isPassed() || !isLongEnough(i, made[i], how.wide, how.furthest, how.isLow, how.isCrossing, flat, true)) {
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
            wires = std::move(done[*first]);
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
        if (balanceInPlace(wires, half, apart, within, shape, isBack, isFromEnd, fields, whole, false, isMoot)) {
            return true;
        }
        if (!canOpen || wires.size() < 2 || (isMoot && isMoot())) {
            return false;
        }
        const auto straights = straightsOf(wires, half);
        if (straights.empty()) {
            return false;
        }
        std::vector<double> needs;
        for (const CornerPath& wire : wires) {
            needs.push_back(lengthOf(wire));
        }
        const double longest = std::ranges::max(needs);
        for (double& need : needs) {
            need = std::max(0.0, longest - within - need);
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
                        isClear = fields[i]->isClear(own[k - 1], own[k], half[i]) && whole.isClear(own[k - 1], own[k], half[i]);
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
            if (!isOpen || isPassed() || !balanceInPlace(made, half, apart, within, shape, isBack, isFromEnd, fields, whole, true, isPassed)) {
                return false;
            }
            done[index] = std::move(made);
            return true;
        });
        if (!first) {
            return false;
        }
        wires = std::move(done[*first]);
        return true;
    }

}  // namespace qicad::routing
