/// @file
/// Drawing wires on a board: what they can start from, and the ways of one by itself.
#include "QiCad/Routing/WireRouter.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <ranges>
#include <set>
#include <tuple>
#include <utility>
#include <variant>

#include "Detail/BusPath.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Project.hpp"

namespace qicad::routing {
    using namespace detail;

    Vector2d WireRoute::heading() const {
        return points.size() < 2 ? Vector2d(0, 0) : points.back() - points[points.size() - 2];
    }

    bool WireRoute::endsOnJoints() const {
        return _ofRest ? _ofRest->endsOnJoints() : _busEnd || (_busStart && _busStart->isWhole);
    }

    std::vector<geo::OutlineSide> WireRoute::sides() const {
        if (path) {
            return path->sides();
        }
        std::vector<geo::OutlineSide> sides;
        for (std::size_t i = 1; i < points.size(); ++i) {
            sides.push_back({.end = points[i]});
        }
        return sides;
    }

    std::vector<Point2d> WireRoute::shownPoints() const {
        return path ? path->flattened(flatness) : points;
    }

    WireRoutePtr WirePath::route(WireRequest request) {
        if (request.after) {
            request.heading = request.after->heading();
        }
        return routeFrom(request);
    }

    namespace {

        /// The nearest to `point` that `centreline` goes, and whether that is one of its ends, which it is if one is within `reach`.
        struct OnTrack {
            Point2d at;
            double away;
            bool isEnd;
        };

        template <typename Track>
        std::optional<OnTrack> nearestOn(const Track& track, const Point2d& point, double reach) {
            std::optional<OnTrack> nearest;
            for (const auto& loop : track.centreline().flattened(flatness).loops) {
                for (const auto& edge : loop.edges) {
                    const Point2d a = geo::BRep2d::startPoint(edge), along = geo::BRep2d::endPoint(edge) - a;
                    const double square = along.dot(along);
                    const Point2d at = a + along * (square > 0 ? std::clamp((point - a).dot(along) / square, 0.0, 1.0) : 0.0);
                    if (const double away = lengthOf(point - at); !nearest || away < nearest->away) {
                        nearest = {at, away, false};
                    }
                }
            }
            if (!nearest) {
                return nearest;
            }
            const Point2d start = track.startPoint(), end = track.endPoint();
            const Point2d& close = lengthOf(point - start) <= lengthOf(point - end) ? start : end;
            if (lengthOf(point - close) <= std::max(reach, track.width.value_or(0) / 2)) {
                nearest->at = close;
                nearest->isEnd = true;
            }
            return nearest;
        }

        /// `width`, or as much of that as there is room for at `point`, to a hundredth of a millimetre. What there isn't even room for the narrowest at has no say.
        double widthAt(const WireField& field, const Point2d& point, double width) {
            const double room = std::floor(field.field->room(point, width / 2) * 200 + 1e-4) / 100;
            return room >= field.least - slack ? std::min(width, std::max(room, field.least)) : width;
        }

        /// Finds ways for one wire.
        class SingleWirePath : public WirePath {
        public:
            SingleWirePath(WireField field, std::string layer, std::string net) : _field(std::move(field)), _layer(std::move(layer)), _net(std::move(net)) {}

            double width() const override { return _field.width; }

            std::vector<std::string> nets() const override { return {_net}; }

            bool isBus() const override { return false; }

            std::optional<WireRoutes> finished(const WireRoutes& routes) override {
                WireRoutes finished;
                for (std::size_t first = 0; first < routes.size();) {
                    // Those as wide as each other are one.
                    std::size_t end = first + 1;
                    while (end < routes.size() && routes[end]->width == routes[first]->width) {
                        ++end;
                    }
                    const WireRoutes some(routes.begin() + static_cast<std::ptrdiff_t>(first), routes.begin() + static_cast<std::ptrdiff_t>(end));
                    first = end;
                    auto [points, curved] = joinedPoints(some);
                    if (std::ranges::none_of(curved, [](char each) { return each != 0; })) {
                        finished.insert(finished.end(), some.begin(), some.end());
                        continue;
                    }
                    const WireRoute& last = *some.back();
                    CornerPath path{std::move(points), {}};
                    joinStraights(path, curved);
                    roundCorners(path, curved, std::max(last.width * curveWidths, leastCurve), 0, last.width / 2, *_field.field);
                    finished.push_back(wireAlong(std::move(path), last.width, _net, last));
                }
                return finished;
            }

        protected:
            WireRoutePtr routeFrom(const WireRequest& wanted) override {
                TrackRequest request{
                    .start = wanted.start,
                    .end = wanted.end,
                    .heading = std::nullopt,
                    .guide = wanted.guide,
                    .tolerance = std::max(wanted.tolerance, 0.01),
                    .previous = {}};
                if (wanted.heading.x() != 0 || wanted.heading.y() != 0) {
                    request.heading = wanted.heading;
                }
                if (wanted.tangent.x() != 0 || wanted.tangent.y() != 0) {
                    request.tangent = wanted.tangent;
                }
                request.isSquare = isSquare(wanted.corners);
                // A way that turned otherwise is nothing to keep to.
                if (wanted.previous && isSquare(wanted.previous->corners) == request.isSquare) {
                    request.previous = wanted.previous->points;
                    request.settled = wanted.previous->settledCount;
                }
                double width = _field.width;
                for (const Point2d& point : {request.start, request.end}) {
                    width = widthAt(_field, point, width);
                }
                request.half = width / 2;
                const TrackRoute found = routeTrack(*_field.field, request);
                auto route = std::make_shared<WireRoute>();
                for (const Point2d& point : found.points) {
                    // As files have them, but for where it was asked to start and end.
                    const bool isAsked = &point == &found.points.front() || (found.arrives && &point == &found.points.back());
                    const auto rounded = [&](double value) {
                        return isAsked ? value : std::round(value * 1e6) / 1e6;
                    };
                    route->points.emplace_back(rounded(point.x()), rounded(point.y()));
                }
                route->width = width;
                route->layer = _layer;
                route->net = _net;
                route->arrives = found.arrives;
                route->settledCount = found.settled;
                route->corners = wanted.corners;
                return route;
            }

        private:
            WireField _field;
            std::string _layer, _net;
        };

        /// The parts, but for the item at `own`, with pads on the layer named `layer` of two of `nets` or more.
        std::vector<BusPart> partsWith(const RoutedBoard& routed, const std::vector<std::string>& nets, std::size_t own, const std::string& layer) {
            using namespace board;
            const Board& board = *routed.board;
            std::vector<BusPart> parts;
            for (std::size_t index = 0; index < board.items().size(); ++index) {
                const auto* footprint = index == own ? nullptr : getIf<FootprintInstanceItem>(&board.items()[index]);
                if (!footprint) {
                    continue;
                }
                const auto& children = footprint->footprint.items;
                std::set<std::string> held;
                for (const auto& child : children) {
                    const auto* pad = std::get_if<PadItem>(&child);
                    if (pad && std::ranges::find(nets, netName(pad->net)) != nets.end()) {
                        held.insert(netName(pad->net));
                    }
                }
                if (held.size() < 2) {
                    continue;
                }
                BusPart part{std::vector<std::vector<Point2d>>(nets.size()), {infinite, infinite}, {-infinite, -infinite}};
                try {
                    std::vector<UndrawnItem> undrawn;
                    const auto shapes = board.copperShapes(board.items()[index], layer, routed.environment, LandHoles::Undrilled, &undrawn);
                    if (!shapes) {
                        continue;
                    }
                    std::set<std::size_t> seen;
                    for (const CopperShape& shape : *shapes) {
                        if (!shape.child || *shape.child >= children.size() || !seen.insert(*shape.child).second) {
                            continue;
                        }
                        const auto* pad = std::get_if<PadItem>(&children[*shape.child]);
                        if (!pad) {
                            continue;
                        }
                        const auto at = pad->toBoardSpace().position().position;
                        part.low = {std::min(part.low.x(), at.x()), std::min(part.low.y(), at.y())};
                        part.high = {std::max(part.high.x(), at.x()), std::max(part.high.y(), at.y())};
                        const auto net = std::ranges::find(nets, netName(shape.net));
                        if (net != nets.end()) {
                            part.pads[static_cast<std::size_t>(net - nets.begin())].emplace_back(at.x(), at.y());
                        }
                    }
                } catch (const std::exception&) {
                    // One that can't be worked out isn't there.
                    continue;
                }
                if (std::ranges::count_if(part.pads, [](const auto& pads) { return !pads.empty(); }) >= 2) {
                    parts.push_back(std::move(part));
                }
            }
            return parts;
        }

        /// Takes out those of `joints`, one for each of `nets`, that are connected already, so that the rest of a bus can be drawn: pads and vias with a track on
        /// them, and places on tracks other than an end that stops short. Unless `joint` is one of those, and there are no two that aren't, when it is to go on
        /// from all of them. From a track's end that stops short, those of the others that do are what it goes with.
        void leaveOutConnected(const RoutedBoard& routed, std::vector<std::optional<Point2d>>& joints, const std::vector<std::string>& nets,
                               const WireJoint& joint, const std::string& layer) {
            using namespace board;
            constexpr double reach = 25, same = 1e-4;
            const Board& board = *routed.board;
            const Point2d& from = joint.point;
            const auto& boxes = routed.boxes();
            std::vector<std::vector<Point2d>> ends(nets.size());
            std::vector<std::vector<CopperShape>> lands(nets.size());
            const auto netOf = [&](const auto& net) {
                return static_cast<std::size_t>(std::ranges::find(nets, netName(net)) - nets.begin());
            };
            for (std::size_t index = 0; index < board.items().size(); ++index) {
                const board::Item& item = board.items()[index];
                withTrack(item, [&](const auto& track) {
                    const std::size_t net = netOf(track.net);
                    if (track.layer() != layer || net == nets.size()) {
                        return;
                    }
                    ends[net].push_back(track.startPoint());
                    ends[net].push_back(track.endPoint());
                });
                const auto& box = boxes[index];
                if (!box || (!getIf<FootprintInstanceItem>(&item) && !getIf<ViaItem>(&item))) {
                    continue;
                }
                const auto isBy = [&](const Point2d& at, double within) {
                    return at.x() >= box->min().x() - within && at.x() <= box->max().x() + within && at.y() >= box->min().y() - within &&
                           at.y() <= box->max().y() + within;
                };
                if (!isBy(from, reach) && std::ranges::none_of(joints, [&](const auto& each) { return each && isBy(*each, 0); })) {
                    continue;
                }
                try {
                    std::vector<UndrawnItem> undrawn;
                    auto shapes = board.copperShapes(item, layer, routed.environment, LandHoles::Undrilled, &undrawn);
                    if (!shapes) {
                        continue;
                    }
                    for (CopperShape& shape : *shapes) {
                        if (const std::size_t net = netOf(shape.net); net < nets.size()) {
                            lands[net].push_back(std::move(shape));
                        }
                    }
                } catch (const std::exception&) {
                    // One that can't be worked out isn't there.
                }
            }
            const auto landAt = [&](std::size_t i, const Point2d& at) {
                return std::ranges::find_if(lands[i], [&](const CopperShape& land) { return covers(land.shape, at, 0); });
            };
            // Whether a track stops there, with nothing it is joined to.
            const auto stopsAt = [&](std::size_t i, const Point2d& at) {
                return std::ranges::count_if(ends[i], [&](const Point2d& end) { return lengthOf(end - at) < same; }) == 1 && landAt(i, at) == lands[i].end();
            };
            const std::size_t own = netOf(std::optional<NetName>(NetName{joint.net}));
            if (own < nets.size() && stopsAt(own, from)) {
                for (std::size_t i = 0; i < nets.size(); ++i) {
                    double least = reach;
                    for (const Point2d& end : ends[i]) {
                        if (i == own || lengthOf(end - from) >= least || !stopsAt(i, end)) {
                            continue;
                        }
                        least = lengthOf(end - from);
                        joints[i] = end;
                    }
                }
            }
            std::vector<char> isConnected(nets.size(), 0);
            std::size_t isolated = 0;
            for (std::size_t i = 0; i < nets.size(); ++i) {
                if (!joints[i]) {
                    continue;
                }
                const auto land = landAt(i, *joints[i]);
                isConnected[i] = land != lands[i].end() ? std::ranges::any_of(ends[i], [&](const Point2d& end) { return covers(land->shape, end, 0); })
                                                        : !stopsAt(i, *joints[i]);
                isolated += !isConnected[i];
            }
            if (own < nets.size() && isConnected[own] && isolated < 2) {
                return;
            }
            for (std::size_t i = 0; i < nets.size(); ++i) {
                if (isConnected[i]) {
                    joints[i].reset();
                }
            }
        }

    }  // namespace

    std::vector<std::optional<Point2d>> detail::jointsNear(const RoutedBoard& routed, const Point2d& point, const std::vector<std::string>& nets,
                                                           const WireJoint& joint, const std::string& layer) {
        using namespace board;
        constexpr double reach = 25, unlike = 5, elsewhere = 5, ofPart = 1e4;
        const Board& board = *routed.board;
        std::vector<std::optional<std::pair<double, Point2d>>> nearest(nets.size());
        const auto consider = [&](const std::optional<NetName>& net, const Point2d& at, bool isLand, bool isElsewhere) {
            const auto found = std::ranges::find(nets, netName(net));
            if (found == nets.end()) {
                return;
            }
            const double off = lengthOf(at - point);
            // A long row of them is one bus.
            if (off > reach && (!isLand || isElsewhere)) {
                return;
            }
            // Those of the same part before any others, however far along it.
            const bool isOfPart = joint.isLand && joint.reference.child && isLand && !isElsewhere;
            const double worth = off + (isLand == joint.isLand ? 0 : unlike) + (isElsewhere ? elsewhere : 0) - (isOfPart ? ofPart : 0);
            auto& best = nearest[static_cast<std::size_t>(found - nets.begin())];
            if (!best || worth < best->first) {
                best = {worth, at};
            }
        };
        const auto& boxes = routed.boxes();
        for (std::size_t index = 0; index < board.items().size(); ++index) {
            const auto& box = boxes[index];
            if (!box || point.x() < box->min().x() - reach || point.x() > box->max().x() + reach || point.y() < box->min().y() - reach ||
                point.y() > box->max().y() + reach) {
                continue;
            }
            const board::Item& item = board.items()[index];
            try {
                const auto ends = [&](const auto* track) {
                    if (!track || track->layer() != layer) {
                        return;
                    }
                    consider(track->net, track->startPoint(), false, false);
                    consider(track->net, track->endPoint(), false, false);
                };
                ends(getIf<SegmentItem>(&item));
                ends(getIf<TrackArcItem>(&item));
                const auto* footprint = getIf<FootprintInstanceItem>(&item);
                const auto* via = getIf<ViaItem>(&item);
                if (!footprint && !via) {
                    continue;
                }
                std::vector<UndrawnItem> undrawn;
                const auto shapes = board.copperShapes(item, layer, routed.environment, LandHoles::Undrilled, &undrawn);
                if (!shapes) {
                    continue;
                }
                for (const CopperShape& shape : *shapes) {
                    if (via) {
                        consider(shape.net, via->position().position, true, joint.reference.child.has_value());
                    }
                    if (!footprint || !shape.child || *shape.child >= footprint->footprint.items.size()) {
                        continue;
                    }
                    if (const auto* pad = std::get_if<PadItem>(&footprint->footprint.items[*shape.child])) {
                        consider(shape.net, pad->toBoardSpace().position().position, true, joint.reference.item != index);
                    }
                }
            } catch (const std::exception&) {
                // One that can't be worked out isn't there.
            }
        }
        std::vector<std::optional<Point2d>> joints(nets.size());
        for (std::size_t i = 0; i < nets.size(); ++i) {
            if (nearest[i]) {
                joints[i] = nearest[i]->second;
            }
            // Just where it is, not at the end of the track that it is on.
            if (!joint.net.empty() && nets[i] == joint.net) {
                joints[i] = joint.point;
            }
        }
        return joints;
    }

    WireRouter::WireRouter(std::shared_ptr<const ProjectContext> context, std::shared_ptr<const RoutedBoard> board)
        : _context(std::move(context)), _board(std::move(board)) {}

    std::vector<std::string> WireRouter::busNets(const std::string& net) const {
        std::vector<std::string> all;
        for (const auto& each : _board->board->nets()) {
            all.push_back(each.name);
        }
        return routing::busNets(net, all);
    }

    std::shared_ptr<WirePath> WireRouter::path(const WireJoint& joint, const std::string& layer) const {
        if (std::ranges::none_of(_board->board->copperLayers(), [&](const auto& each) { return each.name == layer; })) {
            return nullptr;
        }
        const TrackTrial trial(*_board, *_context, {joint.net}, layer);
        WireField field = wireField(*_board, *_context, trial, 0, joint.reference);
        if (!field.field) {
            return nullptr;
        }
        return std::make_shared<SingleWirePath>(std::move(field), layer, joint.net);
    }

    std::shared_ptr<WirePath> WireRouter::busPath(const WireJoint& joint, const std::string& layer) const {
        if (joint.net.empty()) {
            return nullptr;
        }
        if (std::ranges::none_of(_board->board->copperLayers(), [&](const auto& each) { return each.name == layer; })) {
            return nullptr;
        }
        const std::vector<std::string> nets = busNets(joint.net);
        auto joints = jointsNear(*_board, joint.point, nets, joint, layer);
        leaveOutConnected(*_board, joints, nets, joint, layer);
        std::vector<std::string> own;
        std::vector<Point2d> starts;
        for (std::size_t i = 0; i < nets.size(); ++i) {
            if (joints[i]) {
                own.push_back(nets[i]);
                starts.push_back(*joints[i]);
            }
        }
        return busPath(own, starts, joint, layer, {});
    }

    std::shared_ptr<WirePath> WireRouter::busPath(const std::vector<std::string>& nets, const std::vector<Point2d>& joints, const WireJoint& joint,
                                                  const std::string& layer, const std::vector<Point2d>& left) const {
        // Of all there could be of it, not only those that are.
        const std::vector<std::string> all = busNets(joint.net);
        const bool isPair = all.size() == 2 && !std::isdigit(static_cast<unsigned char>(all[0].back()));
        BusPath::Wires wires{.layer = layer, .net = joint.net, .nets = nets, .joints = joints, .start = joint.point, .router = *this, .board = _board};
        if (wires.nets.size() < 2) {
            return nullptr;
        }

        const TrackTrial trial(*_board, *_context, wires.nets, layer);
        const auto lead = std::ranges::find(wires.nets, joint.net);
        wires.fields =
            busFields(*_board, *_context, trial, joint.reference, lead == wires.nets.end() ? 0 : static_cast<std::size_t>(lead - wires.nets.begin()));
        if (std::ranges::any_of(wires.fields, [](const WireField& each) { return !each.field; })) {
            return nullptr;
        }
        wires.spine = wires.fields.back().field;
        wires.openSpine = wires.fields.back().open;
        wires.fields.pop_back();
        double pairGap = 0;
        for (std::size_t i = 0; i < wires.nets.size(); ++i) {
            WireField& field = wires.fields[i];
            if (isPair && _context->project) {
                const auto settings = _context->project->effectiveNetClass(NetName{wires.nets[i]}).settings;
                if (!field.isRuled) {
                    field.width = std::max(settings.differentialPairWidth.value_or(field.width), field.least);
                }
                pairGap = std::max(pairGap, settings.differentialPairGap.value_or(0));
            }
            // As a wire alone is.
            wires.lanes.half.push_back(widthAt(field, wires.joints[i], field.width) / 2);
        }
        auto gaps = busGaps(trial, pairGap, isPair);
        if (!gaps) {
            return nullptr;
        }
        wires.lanes.apart = std::move(*gaps);
        wires.parts = partsWith(*_board, wires.nets, joint.reference.item, layer);
        std::erase_if(wires.parts, [&](const BusPart& part) {
            return std::ranges::any_of(part.pads, [&](const auto& pads) {
                return std::ranges::any_of(
                    pads, [&](const Point2d& pad) { return std::ranges::any_of(left, [&](const Point2d& each) { return lengthOf(each - pad) < 1e-3; }); });
            });
        });
        return std::make_shared<BusPath>(std::move(wires));
    }

    std::optional<WireJoint> WireRouter::jointNear(const Point2d& point, double reach, const std::vector<std::string>& layers,
                                                   const std::optional<std::string>& wanted) const {
        using namespace board;
        const Board& board = *_board->board;
        // How far off it is; the first of the layers it is on; pads and vias before tracks' ends before the rest of them; and how far off its middle is.
        std::optional<std::tuple<double, std::size_t, int, double>> least;
        std::optional<WireJoint> nearest;
        const auto consider = [&](double away, int rank, const Point2d& at, const std::optional<NetName>& net, const std::vector<std::size_t>& on,
                                  ItemReference reference) {
            if (on.empty() || away > reach || (wanted && netName(net) != *wanted)) {
                return;
            }
            const std::tuple own{away, on.front(), rank, lengthOf(point - at)};
            if (least && own >= *least) {
                return;
            }
            least = own;
            std::vector<std::string> names;
            for (const std::size_t layer : on) {
                names.push_back(layers[layer]);
            }
            nearest = WireJoint{at, netName(net), std::move(names), reference, rank == 0};
        };
        const auto considerTrack = [&](const auto& track, std::size_t index, std::optional<std::size_t> child = std::nullopt) {
            const auto layer = std::ranges::find(layers, track.layer());
            if (layer == layers.end()) {
                return;
            }
            const auto on = nearestOn(track, point, reach);
            if (on) {
                consider(std::max(0.0, on->away - track.width.value_or(0) / 2), on->isEnd ? 1 : 2, on->at, track.net,
                         {static_cast<std::size_t>(layer - layers.begin())}, {index, child});
            }
        };
        // Pads and vias are on all the layers that their copper is under the place on, or if it is on none, near it on.
        const auto considerLand = [&](const board::Item& item, std::size_t index) {
            struct Land {
                std::optional<NetName> net;
                std::vector<std::size_t> under, near;
            };
            std::map<std::optional<std::size_t>, Land> lands;
            std::vector<UndrawnItem> undrawn;
            for (std::size_t layer = 0; layer < layers.size(); ++layer) {
                const auto shapes = board.copperShapes(item, layers[layer], _board->environment, LandHoles::Undrilled, &undrawn);
                if (!shapes) {
                    continue;
                }
                for (const CopperShape& shape : *shapes) {
                    if (!covers(shape.shape, point, reach, true)) {
                        continue;
                    }
                    Land& land = lands[shape.child];
                    land.net = shape.net;
                    land.near.push_back(layer);
                    if (covers(shape.shape, point, 0, true)) {
                        land.under.push_back(layer);
                    }
                }
            }
            const auto* footprint = getIf<FootprintInstanceItem>(&item);
            for (const auto& [child, land] : lands) {
                std::optional<Point2d> at;
                if (const auto* via = getIf<ViaItem>(&item)) {
                    at = via->position().position;
                }
                if (footprint && child && *child < footprint->footprint.items.size()) {
                    if (const auto* pad = std::get_if<PadItem>(&footprint->footprint.items[*child])) {
                        at = pad->toBoardSpace().position().position;
                    }
                }
                if (at) {
                    consider(land.under.empty() ? reach : 0, 0, *at, land.net, land.near, {index, child});
                }
            }
        };
        const auto& boxes = _board->boxes();
        for (std::size_t index = 0; index < board.items().size(); ++index) {
            const auto& box = boxes[index];
            if (!box || point.x() < box->min().x() - reach || point.x() > box->max().x() + reach || point.y() < box->min().y() - reach ||
                point.y() > box->max().y() + reach) {
                continue;
            }
            const board::Item& item = board.items()[index];
            try {
                if (const auto* track = getIf<SegmentItem>(&item)) {
                    considerTrack(*track, index);
                } else if (const auto* arc = getIf<TrackArcItem>(&item)) {
                    considerTrack(*arc, index);
                } else if (holdsAlternative<ViaItem>(item) || holdsAlternative<FootprintInstanceItem>(item)) {
                    considerLand(item, index);
                }
                const auto* footprint = getIf<FootprintInstanceItem>(&item);
                if (!footprint) {
                    continue;
                }
                // The lines of a net that are a footprint's own wires.
                for (std::size_t child = 0; child < footprint->footprint.items.size(); ++child) {
                    const auto* part = getIf<ShapeItem>(&footprint->footprint.items[child]);
                    if (!part || netName(part->net).empty()) {
                        continue;
                    }
                    const ShapeItem shape = part->toBoardSpace();
                    const auto line = [&](auto track, const auto& along) {
                        track.width = shape.stroke ? shape.stroke->width : std::nullopt;
                        track.net = shape.net;
                        if constexpr (requires { track.arc; }) {
                            track.arc = along;
                        } else {
                            track.end = along;
                        }
                        considerTrack(track, index, child);
                    };
                    if (const auto* straight = std::get_if<geo::Line2d>(&shape.shape)) {
                        const auto matrix = shape.position().matrix();
                        const Point2d from(geo::transformPoint(matrix, straight->start)), to(geo::transformPoint(matrix, straight->end));
                        line(SegmentItem(geo::RigidTransform(from), shape.layer()), to - from);
                    } else if (const auto* arc = std::get_if<geo::Arc2d>(&shape.shape)) {
                        line(TrackArcItem(shape.position(), {}, shape.layer()), *arc);
                    }
                }
            } catch (const std::exception&) {
                // One that can't be worked out isn't there.
            }
        }
        return nearest;
    }
}  // namespace qicad::routing
