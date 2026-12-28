/// @file
/// Taking a bus from one layer to another: where the vias for its wires go, the ways of those to them, and what it goes on from there.
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <ranges>
#include <utility>

#include "Detail/BusPath.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Project.hpp"

namespace qicad::routing {
    using namespace detail;

    namespace {

        /// What vias are further apart by than they have to be, so that wires that only just fit between them do.
        constexpr double ease = 2e-3;

        Vector2d unit(const Vector2d& way) {
            const double size = lengthOf(way);
            return size > 0 ? way * (1 / size) : Vector2d(0, 0);
        }

        /// As files have it.
        Point2d rounded(const Point2d& point) {
            return {std::round(point.x() * 1e6) / 1e6, std::round(point.y() * 1e6) / 1e6};
        }

        /// How near `wire` comes to `point`.
        double leastTo(const std::vector<Point2d>& wire, const Point2d& point) {
            double least = infinite;
            for (std::size_t i = 1; i < wire.size(); ++i) {
                least = std::min(least, segmentDistance(point, wire[i - 1], wire[i]));
            }
            return least;
        }

        board::ViaItem viaAt(const BusVia& via, const Point2d& point) {
            board::ViaItem made{geo::RigidTransform(point)};
            made.size = via.diameter;
            made.drill = via.drill;
            made.layers = board::ViaLayers{"F.Cu", "B.Cu"};
            if (!via.net.empty()) {
                made.net = NetName{via.net};
            }
            made.uuid() = newUuid();
            return made;
        }

        /// What the rules of the board of `routed` have for wires on `layer` and `vias`. None if that can't be told.
        std::optional<ViaGaps> gapsOf(const RoutedBoard& routed, const ProjectContext& context, const std::string& layer, const std::vector<BusVia>& vias,
                                      double holesApart) {
            using namespace board;
            using customRules::ConstraintType;
            Board trying = routed.board->copyWithoutHistory();
            const std::size_t first = trying.items().size(), count = vias.size();
            const auto added = trying.transaction("Trial", [&](Mutable<Board>& changing) -> Result<void> {
                Result<void> result;
                for (std::size_t i = 0; result && i < count; ++i) {
                    result = changing.insertItem(first + i, viaAt(vias[i], {0, 0})).transform([](const auto&) {});
                }
                for (std::size_t i = 0; result && i < count; ++i) {
                    SegmentItem track(geo::RigidTransform(Point2d(0, 0)), layer);
                    track.end = {1, 0};
                    track.width = defaultTrackWidth;
                    if (!vias[i].net.empty()) {
                        track.net = NetName{vias[i].net};
                    }
                    track.uuid() = newUuid();
                    result = changing.insertItem(first + count + i, track).transform([](const auto&) {});
                }
                return result;
            });
            if (!added) {
                return std::nullopt;
            }
            const ClearanceResolver resolver(trying, context);
            double holeLimit = 0.25;
            if (context.project) {
                if (const auto& settings = context.project->boardSettings(); settings && settings->designSettings && settings->designSettings->rules) {
                    const auto& limits = settings->designSettings->rules->minLimits;
                    if (const auto found = limits.find("min_hole_clearance"); found != limits.end()) {
                        holeLimit = found->second;
                    }
                }
            }
            const auto clearance = [&](std::size_t a, std::size_t b, const std::string& on) {
                const ItemReference one{first + a, std::nullopt}, other{first + b, std::nullopt};
                const auto found = resolver.clearance(one, other, on);
                return std::max({found ? found->value : 0, resolver.ruleValue(ConstraintType::PhysicalClearance, one, other, on).value_or(0), 0.0});
            };
            const auto fromHole = [&](std::size_t a, std::size_t hole, const std::string& on) {
                const ItemReference one{first + a, std::nullopt}, other{first + hole, std::nullopt};
                return std::max(resolver.ruleValue(ConstraintType::HoleClearance, one, other, on).value_or(holeLimit),
                                resolver.ruleValue(ConstraintType::PhysicalHoleClearance, one, other, on).value_or(0));
            };
            ViaGaps gaps;
            const auto copperLayers = trying.copperLayers();
            for (std::size_t i = 0; i < count; ++i) {
                gaps.nets.push_back(vias[i].net);
                gaps.half.push_back(vias[i].diameter / 2);
                gaps.apart.emplace_back(count, 0);
                gaps.wire.emplace_back(count, 0);
            }
            for (std::size_t i = 0; i < count; ++i) {
                for (std::size_t j = 0; j < count; ++j) {
                    if (i == j) {
                        continue;
                    }
                    const double ring = (vias[j].diameter - vias[j].drill) / 2;
                    gaps.wire[i][j] = std::max(clearance(count + i, j, layer), fromHole(count + i, j, layer) - ring);
                    const auto holes = resolver.ruleBounds(ConstraintType::HoleToHole, ItemReference{first + i, std::nullopt},
                                                           ItemReference{first + j, std::nullopt}, std::string());
                    double apart = (vias[i].drill + vias[j].drill) / 2 + std::max(holes.min ? holes.min->value : holesApart, 0.0);
                    for (const auto& each : copperLayers) {
                        apart = std::max(
                            {apart, gaps.half[i] + gaps.half[j] + clearance(i, j, each.name), gaps.half[i] + vias[j].drill / 2 + fromHole(i, j, each.name)});
                    }
                    gaps.apart[i][j] = std::max(gaps.apart[i][j], apart);
                    gaps.apart[j][i] = std::max(gaps.apart[j][i], apart);
                }
            }
            return gaps;
        }

    }  // namespace

    std::size_t detail::ViaGaps::of(const std::string& net) const {
        return static_cast<std::size_t>(std::ranges::find(nets, net) - nets.begin());
    }

    namespace detail {

        /// What finds the ways that this does, but to the vias at `places`, by `gaps`, and clear of those of the others.
        std::shared_ptr<BusPath> BusPath::endingOn(const Places& places, const ViaGaps& gaps) {
            std::vector<std::size_t> all(_nets.size());
            std::iota(all.begin(), all.end(), 0);
            std::shared_ptr<BusPath> ending = pathOf(all);
            // How far it was before says nothing of now.
            ending->_distances.clear();
            ending->_start = _start;
            ending->_isFar = _isFar;
            ending->_given.emplace();
            for (const std::string& net : _nets) {
                const std::size_t own = gaps.of(net);
                ending->_given->push_back(own < places.size() ? places[own] : std::nullopt);
            }
            // What is in the way of the wires of `nets`.
            const auto clearOf = [&](const std::shared_ptr<const TrackField>& field, const std::vector<std::string>& nets, bool isAll) {
                std::vector<TrackObstacle> dots;
                for (std::size_t j = 0; j < places.size(); ++j) {
                    if (!places[j] || (!isAll && gaps.nets[j] == nets.front())) {
                        continue;
                    }
                    double apart = 0;
                    for (const std::string& net : nets) {
                        if (const std::size_t i = gaps.of(net); i < places.size()) {
                            apart = std::max(apart, gaps.wire[i][j]);
                        }
                    }
                    dots.push_back({{{*places[j], *places[j]}}, gaps.half[j] + apart, true});
                }
                return std::make_shared<const TrackField>(std::move(dots), field);
            };
            for (std::size_t i = 0; i < _nets.size(); ++i) {
                WireField& field = ending->_fields[i];
                field.obstruct(clearOf(field.field, {_nets[i]}, false));
                if (field.open) {
                    field.open = clearOf(field.open, {_nets[i]}, false);
                }
                if (field.dotted) {
                    field.dotted = clearOf(field.dotted, {_nets[i]}, false);
                }
                if (!ending->_whole.empty()) {
                    ending->_whole[i] = clearOf(ending->_whole[i], {_nets[i]}, false);
                }
            }
            for (auto* spine : {&ending->_spine, &ending->_openSpine, &ending->_wholeSpine}) {
                if (*spine) {
                    *spine = clearOf(*spine, _nets, true);
                }
            }
            return ending;
        }

        /// `route`, which `from` found, as one that `to`, which ends on vias, goes on from; `made` is what others have been made of.
        WireRoutePtr BusPath::endingOn(const WireRoutePtr& route, BusPath& from, BusPath& to, const Places& places, const ViaGaps& gaps, Endings& made) {
            if (!route || !route->_rest) {
                return route;
            }
            std::shared_ptr<BusPath>& rest = made[route->_rest.get()];
            if (!rest) {
                rest = route->_rest == from._openly ? to.openly() : route->_rest->endingOn(places, gaps);
            }
            auto same = std::make_shared<WireRoute>(*route);
            same->_finisher = 0;
            same->_finished.reset();
            same->_before = endingOn(route->_before, from, to, places, gaps, made);
            same->_ofRest = endingOn(route->_ofRest, *route->_rest, *rest, places, gaps, made);
            same->_rest = rest;
            return same;
        }

        /// The first way there is, for what `request` asks, to the vias at `places`: with those ending before them that do in `like`, which `from` found.
        WireRoutePtr BusPath::wayOnto(const WireRoutePtr& like, BusPath& from, const WireRequest& request, const Places& places, const ViaGaps& gaps) {
            if (!like->_rest || like->_rest == from._openly) {
                return routeFrom(request);
            }
            const std::shared_ptr<BusPath> rest = like->_rest->endingOn(places, gaps);
            return ofRest(rest->wayOnto(like->_ofRest, *like->_rest, request, places, gaps), rest, like->_ended);
        }

        /// Where the vias could go, the best first: `route` is the way to where they are asked for, which may not get there.
        std::vector<BusPath::Places> BusPath::viaPlaces(const WireRoutes& before, const WireRoutePtr& route, const WireRequest& request,
                                                        const std::vector<BusVia>& vias, const ViaGaps& gaps) {
            const auto isFine = [&](const Places& places) {
                for (std::size_t i = 0; i < places.size(); ++i) {
                    if (places[i] && vias[i].hasRoom && !vias[i].hasRoom(*places[i])) {
                        return false;
                    }
                }
                return true;
            };
            // Those that go on to there, and how they are side by side.
            const BusPath* leaf = this;
            WireRoutePtr last = route->points.size() > 1 || before.empty() ? route : before.back();
            while (last->_rest) {
                leaf = last->_rest.get();
                last = last->_ofRest;
            }
            const WireRoutePtr& settled = before.empty() ? route : before.back();
            Vector2d way = unit(route->points.size() > 1 ? route->heading() : settled->points.size() > 1 ? settled->heading() : request.end - request.start);
            if (way.x() == 0 && way.y() == 0) {
                return {};
            }
            const Vector2d aside(-way.y(), way.x());
            const bool isTogether = last->_busStart && !last->_busStart->isWhole;
            std::vector<double> across;
            for (std::size_t i = 0; i < leaf->_nets.size(); ++i) {
                across.push_back(isTogether ? last->_busStart->lanes.offsets[i] : aside.dot(leaf->_joints[i] - Point2d(0, 0)));
            }
            std::vector<std::size_t> order;
            for (std::size_t i = 0; i < leaf->_nets.size(); ++i) {
                if (gaps.of(leaf->_nets[i]) < vias.size()) {
                    order.push_back(i);
                }
            }
            if (order.size() < 2) {
                return {};
            }
            std::ranges::stable_sort(order, {}, [&](std::size_t i) { return across[i]; });
            const std::size_t count = order.size();
            const auto viaOf = [&](std::size_t n) {
                return gaps.of(leaf->_nets[order[n]]);
            };
            // How far across the way the wire of one has to be from the via of another to go on past it.
            const auto past = [&](std::size_t n, std::size_t m) {
                return gaps.half[viaOf(m)] + gaps.wire[viaOf(n)][viaOf(m)] + leaf->_lanes.half[order[n]] + ease;
            };
            // Where each is from the middle of them all, along the way and across it.
            using Shape = std::vector<Vector2d>;
            const auto centred = [&](Shape shape) {
                Vector2d low(infinite, infinite), high(-infinite, -infinite);
                for (const Vector2d& each : shape) {
                    low = {std::min(low.x(), each.x()), std::min(low.y(), each.y())};
                    high = {std::max(high.x(), each.x()), std::max(high.y(), each.y())};
                }
                for (Vector2d& each : shape) {
                    each = each - (low + high) * 0.5;
                }
                return shape;
            };
            std::vector<std::pair<double, Shape>> shapes;
            Shape row{{0, 0}};
            for (std::size_t n = 1; n < count; ++n) {
                row.push_back(row.back() + Vector2d(0, gaps.apart[viaOf(n - 1)][viaOf(n)] + ease));
            }
            shapes.emplace_back(0, centred(row));
            for (const double slope : {1.0, -1.0}) {
                Shape slant{{0, 0}};
                for (std::size_t n = 1; n < count; ++n) {
                    const double by = std::max({(gaps.apart[viaOf(n - 1)][viaOf(n)] + ease) / std::numbers::sqrt2, past(n - 1, n), past(n, n - 1)});
                    slant.push_back(slant.back() + Vector2d(by * slope, by));
                }
                shapes.emplace_back(1.5, centred(slant));
            }
            if (count > 2) {
                // Every other one further back, with the wires of the rest between those.
                for (const std::size_t odd : {std::size_t(1), std::size_t(0)}) {
                    std::vector<double> places{0};
                    for (std::size_t n = 1; n < count; ++n) {
                        double by = places.back() + std::max(past(n - 1, n), past(n, n - 1));
                        if (n > 1) {
                            by = std::max(by, places[n - 2] + gaps.apart[viaOf(n - 2)][viaOf(n)] + ease);
                        }
                        places.push_back(by);
                    }
                    double back = 0;
                    for (std::size_t n = 1; n < count; ++n) {
                        const double apart = gaps.apart[viaOf(n - 1)][viaOf(n)] + ease, by = places[n] - places[n - 1];
                        back = std::max(back, std::sqrt(std::max(0.0, apart * apart - by * by)));
                    }
                    Shape staggered;
                    for (std::size_t n = 0; n < count; ++n) {
                        staggered.emplace_back(n % 2 == odd ? -back : 0, places[n]);
                    }
                    shapes.emplace_back(1, centred(staggered));
                }
            }

            // From where they are asked for, along the way and across it: on is better than back, as there may not be room to go apart before there.
            struct Attempt {
                double cost;
                const Shape* shape;
                Vector2d by;
            };

            // Its wires go apart over the last stretch before the vias, each as far on as it goes across: those that it is too short for are only tried after the rest,
            // or not at all where nothing before it can be otherwise.
            const double stretch = route->points.size() > 1 ? lengthOf(route->heading()) : 0;
            const auto shortBy = [&](const Shape& shape, double on, double over) {
                constexpr double lead = 0.5;
                double most = 0;
                for (std::size_t n = 0; isTogether && n < count; ++n) {
                    most = std::max(most, std::abs(shape[n].y() + over - across[order[n]]) + lead - (stretch + on + shape[n].x()));
                }
                return most;
            };
            std::vector<Attempt> attempts;
            for (const auto& [cost, shape] : shapes) {
                for (const double on : {0.0, 0.5, 1.0, 2.0, 3.0, 4.5, 6.0, 8.0, 10.0, 13.0, -0.5, -1.0, -2.0, -3.0, -4.5, -6.0}) {
                    for (const double over : {0.0, 0.5, -0.5, 1.0, -1.0, 2.0, -2.0, 3.0, -3.0, 5.0, -5.0}) {
                        const double lacks = shortBy(shape, on, over);
                        if (lacks > 0 && route->points.size() < 2) {
                            continue;
                        }
                        attempts.push_back({lacks + cost + std::abs(on) * (on < 0 ? 1.1 : 1) + std::abs(over) * 1.2, &shape, {on, over}});
                    }
                }
            }
            std::ranges::stable_sort(attempts, {}, &Attempt::cost);
            std::vector<Places> found;
            // Looking for ways takes far longer than for room.
            constexpr std::size_t enough = 6;
            for (const Attempt& attempt : attempts) {
                Places places(vias.size());
                for (std::size_t n = 0; n < count; ++n) {
                    const Vector2d off = (*attempt.shape)[n] + attempt.by;
                    places[viaOf(n)] = rounded(request.end + way * off.x() + aside * off.y());
                }
                if (isFine(places)) {
                    found.push_back(std::move(places));
                    if (found.size() == enough) {
                        break;
                    }
                }
            }
            return found;
        }

        std::optional<ViaRow> BusPath::viaRow(const WireRoutes& before, const WireRequest& request, const std::vector<BusVia>& vias, const ViaGaps& gaps) {
            const auto rowOf = [&](WireRoutes wires, Places places) {
                ViaRow row{std::move(wires), std::move(places), {}};
                for (std::size_t i = 0; i < vias.size(); ++i) {
                    row.isNew.push_back(row.places[i] && !(vias[i].isJoined && vias[i].isJoined(*row.places[i])));
                }
                return row;
            };
            // On what its wires are on already, if vias fit there.
            const auto isFine = [&](const ViaRow& row) {
                for (std::size_t i = 0; i < vias.size(); ++i) {
                    if (!row.isNew[i]) {
                        continue;
                    }
                    if (vias[i].hasRoom && !vias[i].hasRoom(*row.places[i])) {
                        return false;
                    }
                    for (std::size_t j = 0; j < vias.size(); ++j) {
                        if (i != j && row.places[j] && lengthOf(*row.places[i] - *row.places[j]) < gaps.apart[i][j] - slack) {
                            return false;
                        }
                    }
                }
                return std::ranges::count_if(row.places, [](const auto& place) { return place.has_value(); }) > 1;
            };
            // Whether each wire is clear of the vias of the others.
            const auto isClear = [&](const ViaRow& row) {
                return std::ranges::all_of(row.wires, [&](const WireRoutePtr& wire) {
                    const std::size_t own = gaps.of(wire->net);
                    const auto points = wire->shownPoints();
                    return std::ranges::all_of(std::views::iota(std::size_t(0), vias.size()), [&](std::size_t j) {
                        return j == own || own == vias.size() || !row.isNew[j] ||
                               leastTo(points, *row.places[j]) >= gaps.half[j] + gaps.wire[own][j] + wire->width / 2 - 2 * flatness;
                    });
                });
            };
            const bool isThere = lengthOf(request.end - request.start) < 1e-6;
            if (isThere && before.empty()) {
                Places places(vias.size());
                for (std::size_t i = 0; i < _nets.size(); ++i) {
                    if (const std::size_t own = gaps.of(_nets[i]); own < vias.size()) {
                        places[own] = _joints[i];
                    }
                }
                ViaRow row = rowOf({}, std::move(places));
                return isFine(row) ? std::optional(std::move(row)) : std::nullopt;
            }
            WireRoutePtr route = isThere ? newRoute({request.start}, false, 0, request.corners) : routeFrom(request);
            if (route->endsOnJoints()) {
                WireRoutes all = before;
                all.push_back(route);
                auto wires = finished(all);
                if (!wires) {
                    return std::nullopt;
                }
                Places places(vias.size());
                for (const WireRoutePtr& wire : *wires) {
                    if (const std::size_t own = gaps.of(wire->net); own < vias.size() && !wire->points.empty()) {
                        places[own] = wire->points.back();
                    }
                }
                ViaRow row = rowOf(std::move(*wires), std::move(places));
                return isFine(row) && isClear(row) ? std::optional(std::move(row)) : std::nullopt;
            }
            for (Places& places : viaPlaces(before, route, request, vias, gaps)) {
                const std::shared_ptr<BusPath> ending = endingOn(places, gaps);
                Endings made;
                WireRoutes all;
                for (const WireRoutePtr& each : before) {
                    all.push_back(endingOn(each, *this, *ending, places, gaps, made));
                }
                WireRequest asked = request;
                asked.previous = nullptr;
                asked.after = all.empty() ? nullptr : all.back();
                const WireRoutePtr on = all.empty() ? ending->wayOnto(route, *this, asked, places, gaps) : ending->routeFrom(asked);
                if (!on->arrives || !on->endsOnJoints()) {
                    continue;
                }
                all.push_back(on);
                auto wires = ending->finished(all);
                if (!wires) {
                    continue;
                }
                // All that have a via get to it.
                const bool isAll = std::ranges::all_of(std::views::iota(std::size_t(0), vias.size()), [&](std::size_t i) {
                    return !places[i] || std::ranges::any_of(*wires, [&](const WireRoutePtr& wire) {
                        return wire->net == vias[i].net && !wire->points.empty() && lengthOf(wire->points.back() - *places[i]) < 1e-5;
                    });
                });
                if (!isAll) {
                    continue;
                }
                ViaRow row = rowOf(std::move(*wires), std::move(places));
                if (isClear(row)) {
                    return row;
                }
            }
            return std::nullopt;
        }

    }  // namespace detail

    std::optional<ViaRow> WireRouter::viaRow(WirePath& path, const std::string& layer, const WireRoutes& before, const WireRequest& request,
                                             const std::vector<BusVia>& vias, double holesApart) const {
        auto* bus = dynamic_cast<BusPath*>(&path);
        if (!bus || vias.empty()) {
            return std::nullopt;
        }
        const auto gaps = gapsOf(*_board, *_context, layer, vias, holesApart);
        if (!gaps) {
            return std::nullopt;
        }
        WireRequest asked = request;
        asked.after = before.empty() ? nullptr : before.back();
        if (asked.after) {
            asked.heading = asked.after->heading();
        }
        return bus->viaRow(before, asked, vias, *gaps);
    }

    std::shared_ptr<const Board> WireRouter::boardWith(const std::vector<BusVia>& vias, const ViaRow& row) const {
        using namespace board;
        auto with = std::make_shared<Board>(_board->board->copyWithoutHistory());
        const auto added = with->transaction("Trial", [&](Mutable<Board>& changing) -> Result<void> {
            Result<void> result;
            std::size_t next = _board->board->items().size();
            for (std::size_t i = 0; result && i < vias.size() && i < row.places.size(); ++i) {
                if (row.places[i] && row.isNew[i]) {
                    result = changing.insertItem(next++, viaAt(vias[i], *row.places[i])).transform([](const auto&) {});
                }
            }
            for (const WireRoutePtr& wire : row.wires) {
                const auto points = wire->shownPoints();
                for (std::size_t i = 1; result && i < points.size(); ++i) {
                    SegmentItem track(geo::RigidTransform(points[i - 1]), wire->layer);
                    track.end = points[i] - points[i - 1];
                    track.width = wire->width;
                    if (!wire->net.empty()) {
                        track.net = NetName{wire->net};
                    }
                    track.uuid() = newUuid();
                    result = changing.insertItem(next++, track).transform([](const auto&) {});
                }
            }
            return result;
        });
        return added ? with : nullptr;
    }

    std::shared_ptr<WirePath> WireRouter::busPath(const std::vector<BusVia>& vias, const ViaRow& row, const WireRoutes& made, const std::string& layer) const {
        std::vector<std::string> nets;
        std::vector<Point2d> joints;
        for (std::size_t i = 0; i < vias.size() && i < row.places.size(); ++i) {
            if (row.places[i]) {
                nets.push_back(vias[i].net);
                joints.push_back(*row.places[i]);
            }
        }
        if (nets.size() < 2) {
            return nullptr;
        }
        // Parts that it has been on already are only passed.
        std::vector<Point2d> left = joints;
        for (const WireRoutePtr& wire : made) {
            if (!wire->points.empty()) {
                left.push_back(wire->points.front());
                left.push_back(wire->points.back());
            }
        }
        const auto joint = jointNear(joints.front(), 1e-3, {layer}, nets.front());
        return joint ? busPath(nets, joints, *joint, layer, left) : nullptr;
    }

}  // namespace qicad::routing
