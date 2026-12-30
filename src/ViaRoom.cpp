/// @file
/// Finding where there is room for vias on a board, by its rules: for one, for those of a bus, or for an array of them.
#include "QiCad/Routing/ViaRoom.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <utility>

#include "Detail/WireField.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Geometry/Parallel.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Routing/WireRouter.hpp"

namespace qicad::routing {
    using namespace detail;
    using customRules::ConstraintType;

    namespace {

        bool overlap(const geo::Box2d& a, const geo::Box2d& b) {
            return a.min().x() <= b.max().x() && a.max().x() >= b.min().x() && a.min().y() <= b.max().y() && a.max().y() >= b.min().y();
        }

        /// The places among `copperLayers` of the first and last that a via of `type` between `layers` is on.
        std::pair<std::int32_t, std::int32_t> spanOf(board::ViaType type, const std::optional<board::ViaLayers>& layers,
                                                     const std::vector<board::LayerDefinition>& copperLayers) {
            board::DrilledHole hole{};
            if (type != board::ViaType::Through && layers) {
                hole.startLayer = layers->start;
                hole.endLayer = layers->end;
            }
            return drilledLayers(hole, copperLayers);
        }

    }  // namespace

    RuleLimits::RuleLimits(const ProjectContext& context) {
        if (!context.project) {
            return;
        }
        if (const auto& settings = context.project->boardSettings(); settings && settings->designSettings && settings->designSettings->rules) {
            limits = settings->designSettings->rules->minLimits;
        }
    }

    double RuleLimits::operator()(const std::string& key, double otherwise) const {
        const auto found = limits.find(key);
        return found == limits.end() ? otherwise : found->second;
    }

    double RuleLimits::copperToEdge() const {
        return std::max((*this)("min_copper_edge_clearance", 0.5), 0.0);
    }

    double RuleLimits::copperToHole() const {
        return (*this)("min_hole_clearance", 0.25);
    }

    double RuleLimits::holeToHole() const {
        return std::max((*this)("min_hole_to_hole", 0.25), 0.0);
    }

    board::ViaItem throughVia(const ProjectContext& context, const std::string& net, const Point2d& point) {
        board::ViaItem via{geo::RigidTransform(point)};
        ViaSize size;
        const NetName name{net};
        if (context.project) {
            const auto netClass = context.project->effectiveNetClass(name);
            size.diameter = netClass.settings.viaDiameter.value_or(size.diameter);
            size.drill = netClass.settings.viaDrill.value_or(size.drill);
        }
        via.size = size.diameter;
        via.drill = size.drill;
        via.layers = board::ViaLayers{"F.Cu", "B.Cu"};
        if (!net.empty()) {
            via.net = name;
        }
        via.uuid() = newUuid();
        return via;
    }

    std::set<std::string> viaLayerNames(const Board& board, board::ViaType type, const std::optional<board::ViaLayers>& layers) {
        const auto copperLayers = board.copperLayers();
        const auto [first, last] = spanOf(type, layers, copperLayers);
        std::set<std::string> names;
        for (std::int32_t i = first; i <= last && i < static_cast<std::int32_t>(copperLayers.size()); ++i) {
            names.insert(copperLayers[static_cast<std::size_t>(i)].name);
        }
        return names;
    }

    // MARK: - ViaRoom

    ViaRoom::ViaRoom(double half, double drillHalf, std::vector<TrackObstacle> copper, std::vector<TrackObstacle> holes)
        : _half(half), _drillHalf(drillHalf), _copper(std::move(copper)), _holes(std::move(holes)) {}

    bool ViaRoom::at(const Point2d& point) const {
        return _copper.room(point, _half) >= _half - slack && _holes.room(point, _drillHalf) >= _drillHalf - slack;
    }

    // MARK: - ViaTrial

    ViaTrial::ViaTrial(const RoutedBoard& board, const ProjectContext& context, std::vector<board::ViaItem> vias)
        : _routed(&board), _context(&context), _limits(context), _vias(std::move(vias)) {
        auto tried = std::make_shared<Board>(board.board->copyWithoutHistory());
        const std::size_t first = tried->items().size();
        const auto added = tried->transaction("Trial", [&](Mutable<Board>& changing) -> Result<void> {
            Result<void> result;
            for (std::size_t i = 0; result && i < _vias.size(); ++i) {
                result = changing.insertItem(first + i, _vias[i]).transform([](const auto&) {});
            }
            return result;
        });
        if (!added) {
            return;
        }
        _board = std::move(tried);
        _resolver.emplace(*_board, context);
    }

    bool ViaTrial::isValid() const {
        return _resolver.has_value();
    }

    board::ItemReference ViaTrial::reference(std::size_t which) const {
        return {_routed->board->items().size() + which, std::nullopt};
    }

    ViaSize ViaTrial::size(std::size_t which) const {
        const board::ItemReference own = reference(which);
        const auto within = [&](ConstraintType type, const std::string& least, double value) {
            const board::RuleBounds bounds = _resolver->ruleBounds(type, own, std::string());
            if (bounds.opt) {
                value = bounds.opt->value;
            }
            if (bounds.max) {
                value = std::min(value, bounds.max->value);
            }
            return std::max(value, bounds.min ? bounds.min->value : _limits(least, 0));
        };
        ViaSize size{_vias[which].size.value_or(ViaSize().diameter), _vias[which].drill.value_or(ViaSize().drill)};
        size.drill = within(ConstraintType::HoleSize, "min_through_hole_diameter", size.drill);
        size.diameter = within(ConstraintType::ViaDiameter, "min_via_diameter", size.diameter);
        const board::RuleBounds rings = _resolver->ruleBounds(ConstraintType::AnnularWidth, own, std::string());
        const double ring = std::max(rings.min ? rings.min->value : _limits("min_via_annular_width", 0), 0.0);
        size.diameter = std::max(size.diameter, size.drill + 2 * ring);
        return size;
    }

    bool ViaTrial::isDisallowed(std::size_t which) const {
        using customRules::ItemKind;
        constexpr ItemKind kinds[] = {ItemKind::ThroughVia, ItemKind::BlindVia, ItemKind::BuriedVia, ItemKind::MicroVia};
        const board::ItemReference own = reference(which);
        return _resolver->disallowing(ItemKind::Via, own) || _resolver->disallowing(kinds[static_cast<std::size_t>(_vias[which].type)], own);
    }

    std::optional<double> ViaTrial::clearance(std::size_t which, const std::string& layer) const {
        const auto found = _resolver->ownClearance(reference(which), layer);
        return found ? std::optional(found->value) : std::nullopt;
    }

    ViaRoom ViaTrial::room(std::size_t which, const ViaSize& size, const geo::Box2d& region, const std::optional<board::ItemReference>& start,
                           const std::set<std::size_t>& without) const {
        using namespace board;
        const ClearanceResolver& resolver = *_resolver;
        const Board& board = *_routed->board;
        const ViaItem& via = _vias[which];
        const ItemReference own = reference(which);
        const std::string net = netName(via.net);
        const double half = size.diameter / 2, drillHalf = size.drill / 2, ring = half - drillHalf;
        const double edgeLimit = _limits.copperToEdge(), holeLimit = _limits.copperToHole(), apartLimit = _limits.holeToHole();
        const auto isOwn = [&](const std::optional<NetName>& other, const ItemReference& reference) {
            return net.empty() ? netName(other).empty() && start && reference == *start : netName(other) == net;
        };
        const double far = half + std::max(viaReach, resolver.largestRuleValue());
        const geo::Box2d near{region.min() - Vector2d(far, far), region.max() + Vector2d(far, far)};
        const auto copperLayers = board.copperLayers();
        const auto span = spanOf(via.type, via.layers, copperLayers);
        const auto onLayers = viaLayerNames(board, via.type, via.layers);

        const auto& items = board.items();
        const auto& boxes = _routed->boxes();
        std::vector<std::size_t> close;
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (!without.contains(index) && (!boxes[index] || overlap(near, *boxes[index]))) {
                close.push_back(index);
            }
        }
        std::vector<std::vector<TrackObstacle>> found(close.size());
        geo::forEachIndex(close.size(), [&](std::size_t place) {
            const std::size_t index = close[place];
            const board::Item& item = items[index];
            auto& obstacles = found[place];
            const auto addKeepout = [&](const ZoneItem& zone) {
                if (!zone.keepout || zone.keepout->vias != KeepoutRule::NotAllowed ||
                    std::ranges::none_of(copperLayersOf(board, zone), [&](const auto& layer) { return onLayers.contains(layer); })) {
                    return;
                }
                obstacles.push_back(flatObstacle(zoneRegion(zone), 0));
            };
            // One that can't be worked out is in nothing's way.
            try {
                if (const auto* zone = getIf<ZoneItem>(&item)) {
                    addKeepout(*zone);
                    return;
                }
                const auto* footprint = getIf<FootprintInstanceItem>(&item);
                if (footprint) {
                    for (const auto& part : footprint->footprint.items) {
                        if (const auto* zone = getIf<ZoneItem>(&part)) {
                            addKeepout(zone->toBoardSpace());
                        }
                    }
                }
                std::vector<UndrawnItem> undrawn;
                for (const auto& layer : copperLayers) {
                    if (!onLayers.contains(layer.name)) {
                        continue;
                    }
                    const auto shapes = board.copperShapes(item, layer.name, _routed->environment, LandHoles::Undrilled, &undrawn);
                    if (!shapes) {
                        continue;
                    }
                    for (const CopperShape& shape : *shapes) {
                        if (footprint && shape.child && *shape.child < footprint->footprint.items.size() &&
                            holdsAlternative<ZoneItem>(footprint->footprint.items[*shape.child])) {
                            continue;
                        }
                        const ItemReference reference{index, shape.child};
                        if (isOwn(shape.net, reference)) {
                            continue;
                        }
                        auto clearance = resolver.clearance(own, reference, layer.name);
                        if (!clearance) {
                            clearance = resolver.ownClearance(own, layer.name);
                        }
                        double apart = clearance ? clearance->value : 0;
                        if (const auto physical = resolver.ruleValue(ConstraintType::PhysicalClearance, own, reference, layer.name)) {
                            apart = std::max(apart, *physical);
                        }
                        // From its hole, which is further in.
                        apart = std::max(apart, resolver.ruleValue(ConstraintType::HoleClearance, own, reference, layer.name).value_or(holeLimit) - ring);
                        obstacles.push_back(flatObstacle(shape.shape, std::max(apart, 0.0)));
                    }
                }
                if (const auto shapes = board.layerShapes(item, "Edge.Cuts", _routed->environment, _context->rules.get(), &undrawn)) {
                    for (const CopperShape& shape : *shapes) {
                        const auto bounds = resolver.ruleBounds(ConstraintType::EdgeClearance, own, ItemReference{index, shape.child}, std::string());
                        TrackObstacle edge = flatObstacle(shape.shape, std::max(bounds.min ? bounds.min->value : edgeLimit, 0.0));
                        edge.isOpen = true;
                        obstacles.push_back(std::move(edge));
                    }
                }
            } catch (const std::exception&) {}
        });
        std::vector<TrackObstacle> copper, holes;
        for (auto& some : found) {
            std::ranges::move(some, std::back_inserter(copper));
        }
        for (const DrilledHole& drilled : board.drilledHoles()) {
            // However it is turned.
            const double length = std::max(drilled.size.x(), drilled.size.y());
            const Vector2d reach(length, length);
            if (without.contains(drilled.reference.item) || !overlap(near, {drilled.centre - reach, drilled.centre + reach})) {
                continue;
            }
            const auto its = drilledLayers(drilled, copperLayers);
            if (its.first > span.second || its.second < span.first) {
                continue;
            }
            const RuleBounds bounds = resolver.ruleBounds(ConstraintType::HoleToHole, own, drilled.reference, std::string());
            holes.push_back(flatObstacle(drillShape(drilled), std::max(bounds.min ? bounds.min->value : apartLimit, 0.0)));
            if (isOwn(drilled.net, drilled.reference)) {
                continue;
            }
            const std::string layer = copperLayers.empty() ? "" : copperLayers.front().name;
            const double apart = resolver.ruleValue(ConstraintType::HoleClearance, own, drilled.reference, layer).value_or(holeLimit);
            copper.push_back(flatObstacle(drillShape(drilled), std::max(apart, 0.0)));
        }
        return ViaRoom(half, drillHalf, std::move(copper), std::move(holes));
    }

    // MARK: - WireRouter

    std::optional<ViaSize> WireRouter::viaWithRoom(const std::string& net, const Point2d& point, const std::optional<board::ItemReference>& start,
                                                   const std::vector<PlacedHole>& others) const {
        const ViaTrial trial(*_board, *_context, {throughVia(*_context, net, point)});
        if (!trial.isValid() || trial.isDisallowed(0)) {
            return std::nullopt;
        }
        const ViaSize size = trial.size(0);
        const double holesApart = RuleLimits(*_context).holeToHole();
        for (const PlacedHole& other : others) {
            if (lengthOf(point - other.point) < (size.drill + other.drill) / 2 + holesApart - slack) {
                return std::nullopt;
            }
        }
        return trial.room(0, size, {point, point}, start).at(point) ? std::optional(size) : std::nullopt;
    }

    std::vector<BusVia> WireRouter::viasFor(const std::vector<std::string>& nets, const Point2d& middle) const {
        std::vector<board::ViaItem> tried;
        for (const std::string& net : nets) {
            tried.push_back(throughVia(*_context, net, middle));
        }
        const ViaTrial trial(*_board, *_context, std::move(tried));
        if (!trial.isValid()) {
            return {};
        }
        std::vector<std::string> layers;
        for (const auto& layer : _board->board->copperLayers()) {
            layers.push_back(layer.name);
        }
        std::vector<ViaSize> sizes;
        double length = 0;
        for (std::size_t i = 0; i < nets.size(); ++i) {
            sizes.push_back(trial.size(i));
            length += sizes.back().diameter + 0.5;
        }
        // The furthest that a row is put from where it is asked for, and half as long as one can be.
        const double reach = 14 + length / 2;
        const geo::Box2d region{middle - Vector2d(reach, reach), middle + Vector2d(reach, reach)};
        std::vector<BusVia> vias;
        for (std::size_t i = 0; i < nets.size(); ++i) {
            BusVia via{nets[i], sizes[i].diameter, sizes[i].drill, nullptr, nullptr};
            if (trial.isDisallowed(i)) {
                via.hasRoom = [](const Point2d&) {
                    return false;
                };
            } else {
                const auto room = std::make_shared<const ViaRoom>(trial.room(i, sizes[i], region));
                via.hasRoom = [room, middle, reach, router = *this, net = nets[i]](const Point2d& point) {
                    if (std::max(std::abs(point.x() - middle.x()), std::abs(point.y() - middle.y())) <= reach) {
                        return room->at(point);
                    }
                    return router.viaWithRoom(net, point).has_value();
                };
            }
            via.isJoined = [router = *this, layers, net = nets[i]](const Point2d& point) {
                const auto joint = router.jointNear(point, 1e-6, layers, net);
                return joint && joint->isLand && lengthOf(joint->point - point) < 1e-3 && joint->layers.size() == layers.size();
            };
            vias.push_back(std::move(via));
        }
        return vias;
    }

}  // namespace qicad::routing
