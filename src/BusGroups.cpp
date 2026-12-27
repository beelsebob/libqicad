/// @file
/// Making the wires of groups as long as each other, those of a group in another as one where they can be.
#include "Detail/BusGroups.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <utility>

#include "Detail/WireField.hpp"

namespace qicad::routing {

    std::vector<std::size_t> BusGroup::all() const {
        std::vector<std::size_t> found = wires;
        for (const BusGroup& each : groups) {
            const auto inner = each.all();
            found.insert(found.end(), inner.begin(), inner.end());
        }
        return found;
    }

    BusGroup BusGroup::of(std::size_t count, const board::LengthMatching& matching) {
        BusGroup group{.matching = matching, .isChosen = true};
        for (std::size_t i = 0; i < count; ++i) {
            group.wires.push_back(i);
        }
        return group;
    }

    BusGroup* BusGroup::chosen() {
        if (isChosen) {
            return this;
        }
        for (BusGroup& each : groups) {
            if (BusGroup* found = each.chosen()) {
                return found;
            }
        }
        return nullptr;
    }

}  // namespace qicad::routing

namespace qicad::routing::detail {

    MeanderShape shapeOf(const board::BusMeanders& meanders) {
        using enum board::BusMeanders::Sides;
        using enum board::BusMeanders::Style;
        return {
            .furthest = meanders.furthest,
            .longest = meanders.longest,
            .least = meanders.shortest,
            .isLeft = meanders.sides != Right,
            .isRight = meanders.sides != Left,
            .isOneSided = meanders.sides != Both,
            .isSquare = meanders.style == Square || meanders.style == SquareRound,
            .isRound = meanders.style == SlantedRound || meanders.style == SquareRound,
            .mode = static_cast<MeanderMode>(meanders.mode)};
    }

    const BusGroup* holderOf(const BusGroup& group, std::size_t a, std::size_t b) {
        const auto all = group.all();
        if (std::ranges::find(all, a) == all.end() || std::ranges::find(all, b) == all.end()) {
            return nullptr;
        }
        for (const BusGroup& each : group.groups) {
            if (const BusGroup* found = holderOf(each, a, b)) {
                return found;
            }
        }
        return &group;
    }

    bool isMatched(const BusGroup& group) {
        return group.matching.within || std::ranges::any_of(group.groups, isMatched);
    }

    namespace {

        double cross(const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        }

        Vector2d unit(const Vector2d& way) {
            return way * (1 / lengthOf(way));
        }

        template <typename Value>
        std::vector<Value> pick(const std::vector<Value>& all, const std::vector<std::size_t>& some) {
            std::vector<Value> out;
            for (const std::size_t i : some) {
                out.push_back(all[i]);
            }
            return out;
        }

        CornerPath turned(CornerPath path) {
            std::ranges::reverse(path.points);
            std::ranges::reverse(path.radii);
            return path;
        }

        /// Some wires that run side by side, as one that is as wide as all of them: along the middle of where they do.
        struct Ribbon {
            std::vector<std::size_t> wires;
            BusLayout layout;
            CornerPath middle;
            double reach = 0;
        };

        /// `wires` of `paths` as one; none if they don't all run side by side.
        std::optional<Ribbon> ribbonOf(const std::vector<CornerPath>& paths, const std::vector<double>& half, std::vector<std::size_t> wires) {
            const auto own = pick(paths, wires);
            const auto ownHalf = pick(half, wires);
            auto layout = layoutOf(own, ownHalf);
            if (!layout) {
                return std::nullopt;
            }
            Ribbon ribbon{std::move(wires), std::move(*layout), {}, 0};
            const BusLayout& found = ribbon.layout;
            for (std::size_t n = 0; n < own.size(); ++n) {
                ribbon.reach = std::max(ribbon.reach, std::abs(found.offsets[n]) + ownHalf[n]);
            }
            std::vector<Point2d> points = found.spine;
            const std::size_t last = points.size() - 1;
            const Vector2d in = unit(points[1] - points[0]), out = unit(points[last] - points[last - 1]);
            const auto along = [](const Vector2d& way, const Point2d& point) {
                return way.dot(point - Point2d(0, 0));
            };
            // Only as far as all of them go.
            double first = -std::numeric_limits<double>::infinity(), end = -first;
            std::vector<double> radii(points.size(), 0);
            for (std::size_t n = 0; n < own.size(); ++n) {
                const CornerPath path = found.reversed[n] ? turned(own[n]) : own[n];
                first = std::max(first, along(in, path.points[found.stretches[n]]));
                end = std::min(end, along(out, path.points[found.stretches[n] + last]));
                for (std::size_t k = 1; k < last; ++k) {
                    const double radius = path.radii[found.stretches[n] + k];
                    if (radius > 0) {
                        // As `besides` has it, the other way round.
                        const bool isLeft = cross(points[k] - points[k - 1], points[k + 1] - points[k]) > 0;
                        radii[k] = std::max({radii[k], radius + (isLeft ? found.offsets[n] : -found.offsets[n]), 0.0});
                    }
                }
            }
            const Point2d from = points.front() + in * (first - along(in, points.front())), to = points.back() + out * (end - along(out, points.back()));
            points.front() = from;
            points.back() = to;
            if ((points[1] - points[0]).dot(in) <= 1e-3 || (points[last] - points[last - 1]).dot(out) <= 1e-3) {
                return std::nullopt;
            }
            ribbon.middle = {std::move(points), std::move(radii)};
            return ribbon;
        }

        /// Has each wire of `ribbon` in `paths` go beside its middle now that that is `made`, which has more corners on its stretches but is otherwise as it was.
        /// False if they can't.
        bool follow(std::vector<CornerPath>& paths, const Ribbon& ribbon, const CornerPath& made) {
            const auto& before = ribbon.middle.points;
            // What is new on each stretch.
            std::vector<CornerPath> parts(before.size() - 1);
            std::size_t next = 0;
            for (std::size_t i = 0; i < made.points.size(); ++i) {
                if (next < before.size() && lengthOf(made.points[i] - before[next]) < 1e-9) {
                    ++next;
                } else if (next == 0 || next == before.size()) {
                    return false;
                } else {
                    parts[next - 1].points.push_back(made.points[i]);
                    parts[next - 1].radii.push_back(made.radii[i]);
                }
            }
            if (next != before.size()) {
                return false;
            }
            for (std::size_t n = 0; n < ribbon.wires.size(); ++n) {
                CornerPath path = paths[ribbon.wires[n]];
                if (ribbon.layout.reversed[n]) {
                    path = turned(std::move(path));
                }
                const double offset = ribbon.layout.offsets[n];
                // From the last, for those before to stay where they are.
                for (std::size_t k = parts.size(); k-- > 0;) {
                    if (parts[k].points.empty()) {
                        continue;
                    }
                    CornerPath whole = parts[k];
                    whole.points.insert(whole.points.begin(), before[k]);
                    whole.points.push_back(before[k + 1]);
                    whole.radii.insert(whole.radii.begin(), 0);
                    whole.radii.push_back(0);
                    const std::vector<double> asked = std::exchange(whole.radii, std::vector<double>(whole.points.size(), 0));
                    auto beside = besides(whole, offset);
                    if (!beside || beside->points.size() != whole.points.size()) {
                        return false;
                    }
                    for (std::size_t c = 1; c + 1 < asked.size(); ++c) {
                        const bool isLeft = cross(whole.points[c] - whole.points[c - 1], whole.points[c + 1] - whole.points[c]) > 0;
                        const double away = isLeft ? -offset : offset;
                        // About the same centre as the middle's; one too tight for that on the inside is sharp there, and no wider outside.
                        beside->radii[c] = asked[c] > std::abs(offset) + 1e-3 ? asked[c] + away : away > 0 ? asked[c] : 0;
                    }
                    const std::size_t stretch = ribbon.layout.stretches[n] + k;
                    const Vector2d way = unit(path.points[stretch + 1] - path.points[stretch]);
                    if (way.dot(beside->points[1] - path.points[stretch]) <= 0 ||
                        way.dot(path.points[stretch + 1] - beside->points[beside->points.size() - 2]) <= 0) {
                        return false;
                    }
                    const auto at = static_cast<std::ptrdiff_t>(stretch + 1);
                    path.points.insert(path.points.begin() + at, beside->points.begin() + 1, beside->points.end() - 1);
                    path.radii.insert(path.radii.begin() + at, beside->radii.begin() + 1, beside->radii.end() - 1);
                }
                paths[ribbon.wires[n]] = ribbon.layout.reversed[n] ? turned(std::move(path)) : std::move(path);
            }
            return true;
        }

        double longestOf(const std::vector<CornerPath>& paths, const std::vector<std::size_t>& wires) {
            double most = 0;
            for (const std::size_t i : wires) {
                most = std::max(most, routing::lengthOf(paths[i]));
            }
            return most;
        }

        /// Balances one group, whose wires are in `paths` among others.
        class Balancer {
        public:
            Balancer(std::vector<CornerPath>& paths, const GroupGround& ground) : _paths(paths), _ground(ground) {}

            /// `most` is what the groups that it is in have its wires differ by at the most, whatever it says itself.
            bool balanceAll(const BusGroup& group, double most, bool canOpen) {
                const double within = std::min(most, group.matching.within.value_or(infinite));
                if (!std::isfinite(within)) {
                    return std::ranges::all_of(group.groups, [&](const BusGroup& each) { return balanceAll(each, infinite, false); });
                }
                if (group.groups.empty()) {
                    return balanceWires(group, longestOf(_paths, group.wires), within, canOpen);
                }
                const double longest = longestOf(_paths, group.all());
                const auto before = _paths;
                for (const bool isAsOne : {true, false}) {
                    if (balanceTo(group, longest, within, isAsOne, canOpen) && spreadOf(group) < within + 1e-3) {
                        return true;
                    }
                    _paths = before;
                    if (_ground.isMoot && _ground.isMoot()) {
                        return false;
                    }
                }
                return false;
            }

        private:
            double spreadOf(const BusGroup& group) const {
                double least = infinite;
                const auto all = group.all();
                for (const std::size_t i : all) {
                    least = std::min(least, routing::lengthOf(_paths[i]));
                }
                return longestOf(_paths, all) - least;
            }

            /// All the wires but `own`, as what is in the way of those.
            std::shared_ptr<const TrackField> fieldOf(const std::vector<std::size_t>& own) const {
                std::vector<TrackObstacle> obstacles;
                for (std::size_t j = 0; j < _paths.size(); ++j) {
                    if (std::ranges::find(own, j) != own.end()) {
                        continue;
                    }
                    double apart = 0;
                    for (const std::size_t i : own) {
                        apart = std::max(apart, _ground.apart[i][j]);
                    }
                    obstacles.push_back(trackObstacle(_paths[j].flattened(flatness), _ground.half[j], apart + flatness));
                }
                return obstacles.empty() ? nullptr : std::make_shared<const TrackField>(std::move(obstacles));
            }

            /// Makes the wires that `group` holds itself about as long as `length`.
            bool balanceWires(const BusGroup& group, double length, double within, bool canOpen) {
                const auto& own = group.wires;
                if (own.empty()) {
                    return true;
                }
                auto wires = pick(_paths, own);
                BalanceTo to{.within = within, .length = length};
                if (const auto others = fieldOf(own)) {
                    to.also.assign(own.size(), {others});
                }
                std::vector<std::vector<double>> apart;
                for (const std::size_t i : own) {
                    apart.push_back(pick(_ground.apart[i], own));
                }
                if (!balance(wires, pick(_ground.half, own), apart, to, shapeOf(group.matching.meanders), pick(_ground.isBack, own),
                             pick(_ground.isFromEnd, own), pick(_ground.fields, own), _ground.whole, canOpen, _ground.isMoot)) {
                    return false;
                }
                for (std::size_t n = 0; n < own.size(); ++n) {
                    _paths[own[n]] = std::move(wires[n]);
                }
                return true;
            }

            /// Makes all the wires of `group` about as long as `length`, those of each group in it as one if they are to be, and can be.
            bool balanceTo(const BusGroup& group, double length, double within, bool isAsOne, bool canOpen) {
                // Of how much its wires can differ by, what those of a group in it can among themselves.
                const auto innerOf = [&](const BusGroup& each) {
                    return std::min(each.matching.within.value_or(infinite), within / 2);
                };
                std::vector<Ribbon> ribbons;
                std::vector<const BusGroup*> asOne, apart;
                for (const BusGroup& each : group.groups) {
                    auto ribbon = isAsOne ? ribbonOf(_paths, _ground.half, each.all()) : std::nullopt;
                    if (ribbon) {
                        ribbons.push_back(std::move(*ribbon));
                        asOne.push_back(&each);
                    } else {
                        apart.push_back(&each);
                    }
                }
                if (isAsOne && ribbons.empty()) {
                    return false;
                }
                if (ribbons.empty() ? !balanceWires(group, length, within, canOpen) : !balanceUnits(group, ribbons, asOne, length, within, innerOf, canOpen)) {
                    return false;
                }
                // Those opened out can be longer than any was.
                length = std::max(length, longestOf(_paths, group.wires));
                for (const BusGroup* each : apart) {
                    if (!balanceTo(*each, length, std::min(within, each->matching.within.value_or(infinite)), false, false)) {
                        return false;
                    }
                }
                return std::ranges::all_of(asOne, [&](const BusGroup* each) { return balanceAll(*each, innerOf(*each), false); });
            }

            /// The wires that `group` holds itself, and `ribbons`, the wires of each of `groups`, as if each were one.
            bool balanceUnits(const BusGroup& group, const std::vector<Ribbon>& ribbons, const std::vector<const BusGroup*>& groups, double length,
                              double within, const auto& innerOf, bool canOpen) {
                const std::size_t count = group.wires.size() + ribbons.size();
                std::vector<std::vector<std::size_t>> units;
                std::vector<CornerPath> wires;
                std::vector<double> half;
                std::vector<char> isBack, isFromEnd;
                std::vector<std::shared_ptr<const TrackField>> fields;
                BalanceTo to{.within = within, .length = length, .over = within};
                to.also.resize(count);
                std::vector<std::size_t> taken;
                const auto add = [&](std::vector<std::size_t> own, CornerPath path, double reach, double extra) {
                    isBack.push_back(_ground.isBack[own[0]]);
                    isFromEnd.push_back(_ground.isFromEnd[own[0]]);
                    fields.push_back(_ground.fields[own[0]]);
                    for (std::size_t n = 1; n < own.size(); ++n) {
                        to.also[units.size()].push_back(_ground.fields[own[n]]);
                    }
                    wires.push_back(std::move(path));
                    half.push_back(reach);
                    to.extra.push_back(extra);
                    taken.insert(taken.end(), own.begin(), own.end());
                    units.push_back(std::move(own));
                };
                for (const std::size_t i : group.wires) {
                    add({i}, _paths[i], _ground.half[i], 0);
                }
                for (std::size_t n = 0; n < ribbons.size(); ++n) {
                    const Ribbon& ribbon = ribbons[n];
                    // Its wires can be shorter than the longest of them, and are still not to be too short for the rest.
                    const double inner = innerOf(*groups[n]);
                    *to.over = std::min(*to.over, within - inner);
                    add(ribbon.wires, ribbon.middle, ribbon.reach, longestOf(_paths, ribbon.wires) - routing::lengthOf(ribbon.middle) - inner);
                }
                std::vector<std::vector<double>> apart(count, std::vector<double>(count, 0));
                for (std::size_t a = 0; a < count; ++a) {
                    for (std::size_t b = 0; b < count; ++b) {
                        for (const std::size_t i : units[a]) {
                            for (const std::size_t j : units[b]) {
                                apart[a][b] = a == b ? 0 : std::max(apart[a][b], _ground.apart[i][j]);
                            }
                        }
                    }
                }
                // Where the wires of a ribbon aren't side by side, it isn't there for the rest to keep off, nor are any that aren't of this.
                for (std::size_t a = 0; a < count; ++a) {
                    std::vector<TrackObstacle> obstacles;
                    const auto keepOff = [&](const std::vector<Point2d>& points, std::size_t j) {
                        double most = 0;
                        for (const std::size_t i : units[a]) {
                            most = std::max(most, _ground.apart[i][j]);
                        }
                        if (points.size() > 1) {
                            obstacles.push_back(trackObstacle(points, _ground.half[j], most + flatness));
                        }
                    };
                    for (std::size_t j = 0; j < _paths.size(); ++j) {
                        if (std::ranges::find(taken, j) == taken.end()) {
                            keepOff(_paths[j].flattened(flatness), j);
                        }
                    }
                    for (std::size_t n = 0; n < ribbons.size(); ++n) {
                        if (group.wires.size() + n == a) {
                            continue;
                        }
                        for (std::size_t w = 0; w < ribbons[n].wires.size(); ++w) {
                            const std::size_t j = ribbons[n].wires[w];
                            const BusLayout& layout = ribbons[n].layout;
                            const CornerPath path = layout.reversed[w] ? turned(_paths[j]) : _paths[j];
                            const auto first = static_cast<std::ptrdiff_t>(layout.stretches[w]);
                            const auto last = first + static_cast<std::ptrdiff_t>(layout.spine.size()) - 1;
                            keepOff({path.points.begin(), path.points.begin() + first + 1}, j);
                            keepOff({path.points.begin() + last, path.points.end()}, j);
                        }
                    }
                    if (!obstacles.empty()) {
                        to.also[a].push_back(std::make_shared<const TrackField>(std::move(obstacles)));
                    }
                }
                const auto before = wires;
                if (!balance(wires, half, apart, to, shapeOf(group.matching.meanders), isBack, isFromEnd, fields, _ground.whole, canOpen, _ground.isMoot)) {
                    return false;
                }
                for (std::size_t n = 0; n < group.wires.size(); ++n) {
                    _paths[group.wires[n]] = std::move(wires[n]);
                }
                for (std::size_t n = 0; n < ribbons.size(); ++n) {
                    if (!follow(_paths, ribbons[n], wires[group.wires.size() + n])) {
                        return false;
                    }
                }
                return true;
            }

            static constexpr double flatness = 2e-3;

            std::vector<CornerPath>& _paths;
            const GroupGround& _ground;
        };

        /// `path` without the meanders that `made` says it has.
        bool straightenBy(CornerPath& path, double half, const board::BusMeanders& made, const std::optional<Among>& among = std::nullopt) {
            return straighten(path, half, made.shortest, made.mode == board::BusMeanders::Mode::Interleaved ? made.longest : 0, among);
        }

    }  // namespace

    bool straightenGroup(std::vector<CornerPath>& paths, const std::vector<double>& half, const BusGroup& group) {
        bool isAny = false;
        const board::BusMeanders& made = group.made ? *group.made : group.matching.meanders;
        for (const std::size_t i : group.wires) {
            isAny = straightenBy(paths[i], half[i], made) || isAny;
        }
        for (const BusGroup& each : group.groups) {
            // First its own, which are on those that it has as one.
            isAny = straightenGroup(paths, half, each) || isAny;
            const auto wires = each.all();
            // Where there wasn't room for that, each has them by itself.
            for (const std::size_t i : wires) {
                isAny = straightenBy(paths[i], half[i], made) || isAny;
            }
            const auto ribbon = ribbonOf(paths, half, wires);
            if (!ribbon) {
                continue;
            }
            for (std::size_t n = 0; n < wires.size(); ++n) {
                isAny = straightenBy(paths[wires[n]], half[wires[n]], made, Among{ribbon->layout.offsets[n], ribbon->reach}) || isAny;
            }
        }
        return isAny;
    }

    bool balanceGroup(std::vector<CornerPath>& paths, const BusGroup& group, const GroupGround& ground, bool canOpen) {
        auto made = paths;
        if (!Balancer(made, ground).balanceAll(group, infinite, canOpen)) {
            return false;
        }
        paths = std::move(made);
        return true;
    }

}  // namespace qicad::routing::detail
