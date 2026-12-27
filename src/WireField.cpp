/// @file
/// Working out what of a board is in the way of wires, by its rules.
#include "Detail/WireField.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <ranges>
#include <utility>
#include <variant>

#include "QiCad/Board/Items.hpp"
#include "QiCad/Geometry/Parallel.hpp"
#include "QiCad/Project.hpp"

namespace qicad::routing::detail {
    using customRules::ConstraintType;
    using geo::BRep2d;

    double lengthOfWay(const std::vector<Point2d>& points) {
        double far = 0;
        for (std::size_t i = 1; i < points.size(); ++i) {
            far += lengthOf(points[i] - points[i - 1]);
        }
        return far;
    }

    double segmentDistance(const Point2d& p, const Point2d& a, const Point2d& b) {
        const double abx = b.x() - a.x(), aby = b.y() - a.y();
        const double lengthSquared = abx * abx + aby * aby;
        const double t = lengthSquared > 0 ? std::clamp(((p.x() - a.x()) * abx + (p.y() - a.y()) * aby) / lengthSquared, 0.0, 1.0) : 0;
        return std::hypot(p.x() - (a.x() + t * abx), p.y() - (a.y() + t * aby));
    }

    void WireField::obstruct(std::shared_ptr<const TrackField> all) {
        field = std::move(all);
        survey = std::make_shared<const TrackSurvey>(field);
    }

    TrackTrial::TrackTrial(const RoutedBoard& routed, const ProjectContext& context, std::vector<std::string> given, const std::string& on)
        : layer(on), nets(std::move(given)) {
        using namespace board;
        const auto trying = std::make_shared<Board>(routed.board->copyWithoutHistory());
        first = trying->items().size();
        firstPlain = first + nets.size();
        for (const std::string& net : nets) {
            widths.push_back(context.project ? context.project->effectiveNetClass(NetName{net}).settings.trackWidth.value_or(defaultTrackWidth)
                                             : defaultTrackWidth);
        }
        const auto added = trying->transaction("Trial", [&](Mutable<Board>& changing) -> Result<void> {
            Result<void> result;
            for (std::size_t i = 0; result && i < nets.size() * 2; ++i) {
                SegmentItem trial(geo::RigidTransform(Point2d(0, 0)), layer);
                trial.end = {1, 0};
                trial.width = i < nets.size() ? widths[i] : defaultTrackWidth;
                if (const std::string& net = nets[i % nets.size()]; !net.empty()) {
                    trial.net = NetName{net};
                }
                trial.uuid() = newUuid();
                result = changing.insertItem(first + i, trial).transform([](const auto&) {});
            }
            return result;
        });
        if (!added) {
            return;
        }
        board = trying;
        resolver.emplace(*board, context);
        flatten(routed, context);
    }

    void TrackTrial::flatten(const RoutedBoard& routed, const ProjectContext& context) {
        using namespace board;
        const auto& items = routed.board->items();
        flat.resize(items.size());
        geo::forEachIndex(items.size(), [&](std::size_t index) {
            const board::Item& item = items[index];
            FlatItem& own = flat[index];
            const auto addKeepout = [&](const ZoneItem& zone) {
                if (!zone.keepout || zone.keepout->tracks != KeepoutRule::NotAllowed || !copperLayersOf(*routed.board, zone).contains(layer)) {
                    return;
                }
                own.keepouts.push_back(flatObstacle(zoneRegion(zone), 0));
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
                if (const auto shapes = routed.board->copperShapes(item, layer, routed.environment, LandHoles::Undrilled, &undrawn)) {
                    for (const CopperShape& shape : *shapes) {
                        const auto* part =
                            footprint && shape.child && *shape.child < footprint->footprint.items.size() ? &footprint->footprint.items[*shape.child] : nullptr;
                        if (part && holdsAlternative<ZoneItem>(*part)) {
                            continue;
                        }
                        own.copper.push_back({shape.child, shape.net, flatObstacle(shape.shape, 0)});
                    }
                }
                if (const auto shapes = routed.board->layerShapes(item, "Edge.Cuts", routed.environment, context.rules.get(), &undrawn)) {
                    for (const CopperShape& shape : *shapes) {
                        own.edges.push_back({shape.child, std::nullopt, flatObstacle(shape.shape, 0)});
                    }
                }
            } catch (const std::exception&) {}
        });
    }

    WireField wireField(const RoutedBoard& routed, const ProjectContext& context, const TrackTrial& trial, std::size_t which, const board::ItemReference& start,
                        bool mindsOwn) {
        using namespace board;
        using customRules::ConstraintType;
        WireField made;
        if (!trial.resolver) {
            return made;
        }
        const std::string &net = trial.nets[which], &layer = trial.layer;
        const auto& board = trial.board;
        const ItemReference track{trial.first + which, std::nullopt};
        const ClearanceResolver& resolver = *trial.resolver;
        made.width = trial.widths[which];

        std::map<std::string, double> limits;
        if (context.project) {
            if (const auto& settings = context.project->boardSettings(); settings && settings->designSettings && settings->designSettings->rules) {
                limits = settings->designSettings->rules->minLimits;
            }
        }
        const auto limit = [&](const std::string& key, double otherwise) {
            const auto found = limits.find(key);
            return found == limits.end() ? otherwise : found->second;
        };
        const RuleBounds widths = resolver.ruleBounds(ConstraintType::TrackWidth, track, layer);
        made.least = std::max(widths.min ? widths.min->value : limit("min_track_width", leastTrackWidth), 0.01);
        if (widths.opt) {
            made.width = widths.opt->value;
        }
        made.isRuled = widths.opt.has_value();
        if (widths.max) {
            made.width = std::min(made.width, widths.max->value);
        }
        made.width = std::max(made.width, made.least);

        const auto& items = routed.board->items();
        const auto copperLayers = board->copperLayers();
        // KiCad's way of asking for half the widest line of the edge, which is as far as its middle: these are the lines' own edges.
        const double edgeLimit = std::max(limit("min_copper_edge_clearance", 0.5), 0.0), holeLimit = limit("min_hole_clearance", 0.25);
        std::vector<std::vector<TrackObstacle>> found(items.size()), edges(items.size());
        std::vector<std::vector<Point2d>> joints(items.size());
        const auto isOwn = [&](const std::optional<NetName>& other, const ItemReference& reference) {
            if (mindsOwn) {
                return false;
            }
            return net.empty() ? netName(other).empty() && reference == start : netName(other) == net;
        };
        geo::forEachIndex(items.size(), [&](std::size_t index) {
            const board::Item& item = items[index];
            const TrackTrial::FlatItem& own = trial.flat[index];
            found[index] = own.keepouts;
            try {
                const auto* footprint = getIf<FootprintInstanceItem>(&item);
                for (const TrackTrial::Flat& each : own.copper) {
                    const ItemReference reference{index, each.child};
                    if (isOwn(each.net, reference)) {
                        const auto* part =
                            footprint && each.child && *each.child < footprint->footprint.items.size() ? &footprint->footprint.items[*each.child] : nullptr;
                        if (const auto* pad = part ? std::get_if<PadItem>(part) : nullptr) {
                            joints[index].push_back(pad->toBoardSpace().position().position);
                        } else if (const auto* via = getIf<ViaItem>(&item)) {
                            joints[index].push_back(via->position().position);
                        }
                        continue;
                    }
                    auto clearance = resolver.clearance(track, reference, layer);
                    if (!clearance) {
                        clearance = resolver.ownClearance(track, layer);
                    }
                    double apart = clearance ? clearance->value : 0;
                    if (const auto physical = resolver.ruleValue(ConstraintType::PhysicalClearance, track, reference, layer)) {
                        apart = std::max(apart, *physical);
                    }
                    found[index].push_back(each.shape);
                    found[index].back().clearance += std::max(apart, 0.0);
                }
                for (const TrackTrial::Flat& each : own.edges) {
                    const auto bounds = resolver.ruleBounds(ConstraintType::EdgeClearance, track, ItemReference{index, each.child}, std::string());
                    const double clearance = std::max(bounds.min ? bounds.min->value : edgeLimit, 0.0) + each.shape.clearance;
                    // In short lengths, for those by a pad at the edge to be let nearer without the rest.
                    for (const auto& [a, b] : each.shape.edges) {
                        const int parts = std::max(1, static_cast<int>(std::ceil(lengthOf(b - a) / 0.5)));
                        for (int i = 0; i < parts; ++i) {
                            edges[index].push_back(
                                {{{a + (b - a) * (static_cast<double>(i) / parts), a + (b - a) * (static_cast<double>(i + 1) / parts)}}, clearance, true});
                        }
                    }
                }
            } catch (const std::exception&) {}
        });
        std::vector<TrackObstacle> obstacles;
        // Which of them are of vias.
        std::vector<char> isVia;
        const auto isOfVia = [&](std::size_t index) {
            return index < items.size() && getIf<ViaItem>(&items[index]) != nullptr;
        };
        for (auto* each : {&found, &edges}) {
            for (std::size_t index = 0; index < each->size(); ++index) {
                isVia.insert(isVia.end(), (*each)[index].size(), isOfVia(index));
                std::ranges::move((*each)[index], std::back_inserter(obstacles));
            }
        }
        const auto position =
            static_cast<std::int32_t>(std::ranges::find(copperLayers, layer, [](const auto& each) { return each.name; }) - copperLayers.begin());
        for (const DrilledHole& drilled : routed.board->drilledHoles()) {
            const auto [first, last] = drilledLayers(drilled, copperLayers);
            if (position < first || position > last || isOwn(drilled.net, drilled.reference)) {
                continue;
            }
            double apart = resolver.ruleValue(ConstraintType::HoleClearance, track, drilled.reference, layer).value_or(holeLimit);
            if (const auto physical = resolver.ruleValue(ConstraintType::PhysicalHoleClearance, track, drilled.reference, layer)) {
                apart = std::max(apart, *physical);
            }
            obstacles.push_back(flatObstacle(drillShape(drilled), std::max(apart, 0.0)));
            isVia.push_back(isOfVia(drilled.reference.item));
        }

        // What the net's own pads and vias are too near for a track to leave them is no nearer to the track than it was to them.
        std::vector<Point2d> own;
        for (const auto& some : joints) {
            own.insert(own.end(), some.begin(), some.end());
        }
        if (!own.empty()) {
            const double half = made.width / 2, least = made.least / 2;
            for (TrackObstacle& obstacle : obstacles) {
                if (obstacle.edges.empty()) {
                    continue;
                }
                Point2d low = obstacle.edges[0].first, high = low;
                for (const auto& [a, b] : obstacle.edges) {
                    low = {std::min({low.x(), a.x(), b.x()}), std::min({low.y(), a.y(), b.y()})};
                    high = {std::max({high.x(), a.x(), b.x()}), std::max({high.y(), a.y(), b.y()})};
                }
                const double needed = obstacle.clearance + least;
                double given = obstacle.clearance;
                for (const Point2d& joint : own) {
                    if (joint.x() < low.x() - needed || joint.x() > high.x() + needed || joint.y() < low.y() - needed || joint.y() > high.y() + needed) {
                        continue;
                    }
                    double away = needed;
                    for (const auto& [a, b] : obstacle.edges) {
                        away = std::min(away, segmentDistance(joint, a, b));
                    }
                    if (away < needed - slack) {
                        given = std::min(given, std::max(0.0, away - half));
                    }
                }
                obstacle.clearance = given;
            }
        }
        if (std::ranges::none_of(isVia, [](char each) { return each != 0; })) {
            made.obstruct(std::make_shared<const TrackField>(std::move(obstacles)));
            return made;
        }
        std::vector<TrackObstacle> vias, others;
        for (std::size_t i = 0; i < obstacles.size(); ++i) {
            (isVia[i] ? vias : others).push_back(std::move(obstacles[i]));
        }
        made.open = std::make_shared<const TrackField>(std::move(others));
        std::vector<TrackObstacle> dots;
        for (const TrackObstacle& via : vias) {
            if (via.edges.empty()) {
                continue;
            }
            Vector2d sum(0, 0);
            for (const auto& [a, _] : via.edges) {
                sum = sum + (a - Point2d(0, 0));
            }
            const Point2d middle = Point2d(0, 0) + sum * (1 / static_cast<double>(via.edges.size()));
            double reach = 0;
            for (const auto& [a, _] : via.edges) {
                reach = std::max(reach, lengthOf(a - middle));
            }
            // Its hole is in its pad.
            const auto same = std::ranges::find_if(dots, [&](const TrackObstacle& other) { return lengthOf(other.edges[0].first - middle) < 1e-3; });
            if (same != dots.end()) {
                same->clearance = std::max(same->clearance, reach + via.clearance);
            } else {
                dots.push_back({{{middle, middle}}, reach + via.clearance, true});
            }
        }
        made.dotted = std::make_shared<const TrackField>(std::move(dots), made.open);
        made.obstruct(std::make_shared<const TrackField>(std::move(vias), made.open));
        return made;
    }

    std::optional<Gaps> busGaps(const TrackTrial& trial, double pairGap, bool isPair) {
        using namespace board;
        if (!trial.resolver) {
            return std::nullopt;
        }
        const ClearanceResolver& resolver = *trial.resolver;
        const auto& nets = trial.nets;
        const std::string& layer = trial.layer;
        const std::size_t first = trial.firstPlain;
        Gaps gaps(nets.size(), std::vector<double>(nets.size(), 0));
        for (std::size_t i = 0; i < nets.size(); ++i) {
            for (std::size_t j = i + 1; j < nets.size(); ++j) {
                const ItemReference a{first + i, std::nullopt}, b{first + j, std::nullopt};
                const auto clearance = resolver.clearance(a, b, layer);
                double gap = clearance ? clearance->value : 0;
                if (const auto physical = resolver.ruleValue(customRules::ConstraintType::PhysicalClearance, a, b, layer)) {
                    gap = std::max(gap, *physical);
                }
                if (isPair) {
                    const RuleBounds asked = resolver.ruleBounds(customRules::ConstraintType::DifferentialPairGap, a, b, layer);
                    if (const auto& given = asked.opt ? asked.opt : asked.min) {
                        pairGap = given->value;
                    }
                }
                gaps[i][j] = gaps[j][i] = std::max({gap, pairGap, 0.0});
            }
        }
        return gaps;
    }

    std::vector<WireField> busFields(const RoutedBoard& routed, const ProjectContext& context, const TrackTrial& trial, const board::ItemReference& start,
                                     std::size_t lead) {
        const std::size_t count = trial.nets.size();
        std::vector<WireField> fields(count + 1);
        geo::forEachIndex(count + 1, [&](std::size_t i) { fields[i] = wireField(routed, context, trial, i < count ? i : lead, start, i == count); });
        return fields;
    }

}  // namespace qicad::routing::detail
