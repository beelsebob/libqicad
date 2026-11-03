// Checking a board's `physical_clearance`: how far apart items are, whatever their nets,
// on the layers that make up the board, and the gaps within one zone's fill.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/SpatialIndex.hpp"
#include "KiCad/Clearances.hpp"
#include "KiCad/CustomRules/Constraint.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/BoxTree.hpp"

namespace kicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;

        /// Places this much nearer than others are nearer, and not by rounding alone.
        constexpr double equallyNear = 1e-9;
        /// `rules.max_error` where a project does not give it, and the bounds put on it.
        constexpr double defaultMaxError = 0.005;
        constexpr double leastMaxError = 0.001;
        constexpr double largestMaxError = 1.0;

        /// Two items to compare.
        struct Pair {
            board::ItemReference a;
            board::ItemReference b;
        };

        /// What to compare on a layer that is not copper.
        struct OtherLayer {
            std::string name;
            LayerCopper tables;
            std::vector<Pair> pairs;
        };

        /// Whether `a` and `b` are a cell and the table that holds it, which are never compared.
        bool cellOfTable(const board::ItemReference& a, const board::ItemReference& b) {
            return a.item == b.item && a.child == b.child && a.cell.has_value() != b.cell.has_value();
        }

        bool nearerPlace(const Nearest& a, const Nearest& b) {
            if (std::abs(a.distance - b.distance) > equallyNear) {
                return a.distance < b.distance;
            }
            const auto key = [](const Nearest& n) { return std::tuple{onGrid(n.first.x()), onGrid(n.first.y()), onGrid(n.second.x()), onGrid(n.second.y())}; };
            return key(a) < key(b);
        }

        /// The narrow places across the hole `loop`, of straight sides, nearer than `tested`, and
        /// those whose middles are less than `nearby` from the last, going round, made one, the
        /// narrowest of them.  Each side is compared with all the others but those it runs on
        /// into either way while turned from it by less than `limit` degrees, so with those it
        /// comes back toward: a slit's other side, or a needle's.
        std::vector<Nearest> gapsAcross(const BRep2d::Loop& loop, double tested, double nearby, double limit) {
            std::vector<LayerItem> sides;
            std::vector<geo::Box2d> boxes;
            std::vector<Vector2d> directions;
            for (const auto& edge : loop.edges) {
                const Vector2d along = BRep2d::endPoint(edge) - BRep2d::startPoint(edge);
                const double length = along.magnitude();
                if (length <= 0.0) {
                    continue;
                }
                BRep2d side;
                side.loops.push_back({{edge}});
                sides.push_back(holeItem(std::move(side)));
                boxes.push_back(sides.back().box);
                directions.push_back(Vector2d{along.x() / length, along.y() / length});
            }
            const std::size_t count = sides.size();
            if (count < 2) {
                return {};
            }
            const auto turned = [&](std::size_t a, std::size_t b) {
                const double cosine = directions[a].x() * directions[b].x() + directions[a].y() * directions[b].y();
                return std::acos(std::clamp(cosine, -1.0, 1.0)) * 180.0 / std::numbers::pi;
            };
            // How many sides each way from each are its neighbours.
            std::vector<std::size_t> onward(count);
            std::vector<std::size_t> backward(count);
            for (std::size_t i = 0; i < count; ++i) {
                std::size_t k = 1;
                while (k < count && turned(i, (i + k) % count) < limit) {
                    ++k;
                }
                onward[i] = k - 1;
                k = 1;
                while (k < count && turned(i, (i + count - k) % count) < limit) {
                    ++k;
                }
                backward[i] = k - 1;
            }
            const auto neighbours = [&](std::size_t from, std::size_t to) {
                return (to + count - from) % count <= onward[from] || (from + count - to) % count <= backward[from];
            };
            const geo::BoxTree<2, double> tree(boxes);
            const Vector2d margin{tested, tested};
            std::vector<Nearest> out;
            const auto near = [&](const Nearest& a, const Nearest& b) {
                const auto middle = [](const Nearest& n) { return Point2d{(n.first.x() + n.second.x()) / 2.0, (n.first.y() + n.second.y()) / 2.0}; };
                return (middle(a) - middle(b)).magnitude() < nearby;
            };
            for (std::size_t i = 0; i < count; ++i) {
                std::optional<Nearest> here;
                (void)tree.anyOverlapping(geo::Box2d{boxes[i].start - margin, boxes[i].end + margin}, [&](std::size_t j) {
                    // Each two once, from whichever of them has the other for no neighbour.
                    if (!neighbours(i, j) && (j > i || neighbours(j, i))) {
                        const std::optional<Nearest> nearest = nearestBetween(sides[i], sides[j], tested);
                        if (nearest && nearest->distance < tested - arithmeticNoise && (!here || nearerPlace(*nearest, *here))) {
                            here = nearest;
                        }
                    }
                    return false;
                });
                if (!here) {
                    continue;
                }
                if (out.empty() || !near(*here, out.back())) {
                    out.push_back(*here);
                } else if (nearerPlace(*here, out.back())) {
                    out.back() = *here;
                }
            }
            return out;
        }

    }  // namespace

    struct PhysicalChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;
        /// By position in the stack: what to compare there, and the bodies of its tables.
        std::vector<std::vector<Pair>> onCopper;
        std::vector<LayerCopper> tables;
        /// By position in the stack: the zones with a fill there.
        std::vector<std::vector<board::ItemReference>> zones;
        std::vector<OtherLayer> otherLayers;
        std::vector<Error> warnings;

        /// What is on a layer of the item at `reference`.
        [[nodiscard]] const LayerItem* bodyOf(const board::ItemReference& reference, const LayerCopper& bodies, const LayerCopper& copper) const {
            if (const auto found = bodies.find(reference); found != bodies.end()) {
                return &found->second;
            }
            if (tableAt(inputs.board, reference)) {
                return nullptr;
            }
            const auto on = copper.find(reference);
            return on == copper.end() ? nullptr : &on->second;
        }

        void compare(const Pair& pair, const std::string& layer, const LayerCopper& bodies, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const LayerItem* a = bodyOf(pair.a, bodies, copper);
            const LayerItem* b = bodyOf(pair.b, bodies, copper);
            if (!a || !b) {
                return;
            }
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::PhysicalClearance, pair.a, pair.b, layer);
            // A bound of nothing or less passes whatever it is measured against.
            if (!bounds.min || bounds.min->value <= 0.0) {
                return;
            }
            const Requirement requirement = requirementOf(*bounds.min);
            if (const double gap = gapBetween(a->box, b->box); gap > 0.0 && gap >= requirement.value) {
                return;
            }
            // The marker's order: UUIDs ascending, or failing that, as on the board.
            Participant first{pair.a, uuidOf(inputs.board, pair.a), {}};
            Participant second{pair.b, uuidOf(inputs.board, pair.b), {}};
            const LayerItem* firstItem = a;
            const LayerItem* secondItem = b;
            if (std::tie(first.uuid, first.reference) > std::tie(second.uuid, second.reference)) {
                std::swap(first, second);
                std::swap(firstItem, secondItem);
            }
            const std::optional<Separation> apart = separationOf(*firstItem, *secondItem, requirement.value);
            // Exactly its distance passes, with no epsilon, and no less.
            if (!apart || apart->distance >= quantized(requirement.value) - arithmeticNoise) {
                return;
            }
            first.point = apart->first;
            second.point = apart->second;
            first.part = partAt(inputs, layer, first.reference, first.point);
            second.part = partAt(inputs, layer, second.reference, second.point);
            const Reporting reporting = reportingOf(inputs, Check::PhysicalClearance, requirement.severity);
            drc::Violation violation = pairViolation(inputs.board, Check::PhysicalClearance, reporting.severity, first, second, apart->first, layer);
            if (apart->contact) {
                violation.locations = {drc::Location{std::nullopt, apart->first, layer, apart->overlap}};
            }
            violation.measurement = drc::Measurement{apart->distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Adds a violation of `zone` alone, a gap in its fill on `layer` being `nearest`.
        void foundWithin(const board::ItemReference& zone, const Requirement& requirement, const Nearest& nearest, const std::string& layer, std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::PhysicalClearance, requirement.severity);
            drc::Violation violation = itemViolation(inputs.board, Check::PhysicalClearance, reporting.severity, {zone, uuidOf(inputs.board, zone), nearest.first, partAt(inputs, layer, zone, nearest.first)});
            violation.locations = {{0, nearest.first, layer, std::nullopt}, {0, nearest.second, layer, std::nullopt}};
            violation.measurement = drc::Measurement{nearest.distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Looks within `zone`'s fill on `layer`, under the rule for the zone alone: each outer
        /// outline against the later ones, and across each hole.  An outer outline is not
        /// compared with itself, as what is close there is more likely to be a neck of copper.
        void compareWithin(const board::ItemReference& zone, const std::string& layer, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const auto on = copper.find(zone);
            if (on == copper.end()) {
                return;
            }
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::PhysicalClearance, zone, layer);
            if (!bounds.min || bounds.min->value <= inputs.rules.clearanceEpsilon) {
                return;
            }
            const Requirement requirement = requirementOf(*bounds.min);
            const double required = quantized(requirement.value);
            const double tested = required - inputs.rules.clearanceEpsilon;
            // These look at the fill as stored: so one with curves as it would be written.
            const double flatness = std::clamp(inputs.rules.fallbacks.projectLimits.maxError.value_or(defaultMaxError), leastMaxError, largestMaxError);
            const BRep2d polygons = on->second.shape.flattenedWithin(flatness);
            // Outer loops turn the way the whole does, whatever flipped it.
            const bool forward = polygons.signedArea() >= 0.0;
            std::vector<LayerItem> outers;
            std::vector<geo::Box2d> boxes;
            for (const auto& loop : polygons.loops) {
                if ((loop.signedArea() >= 0.0) == forward) {
                    outers.push_back(holeItem(BRep2d{{loop}}));
                    boxes.push_back(outers.back().box);
                } else {
                    for (const Nearest& gap : gapsAcross(loop, tested, 2.0 * required, 180.0 - inputs.rules.sliverAngleTolerance)) {
                        foundWithin(zone, requirement, gap, layer, found);
                    }
                }
            }
            if (outers.size() < 2) {
                return;
            }
            const geo::BoxTree<2, double> tree(boxes);
            const Vector2d margin{tested, tested};
            for (std::size_t i = 0; i < outers.size(); ++i) {
                (void)tree.anyOverlapping(geo::Box2d{boxes[i].start - margin, boxes[i].end + margin}, [&](std::size_t j) {
                    if (j > i) {
                        const std::optional<Nearest> nearest = nearestBetween(outers[i], outers[j], tested);
                        if (nearest && nearest->distance < tested - arithmeticNoise) {
                            foundWithin(zone, requirement, *nearest, layer, found);
                        }
                    }
                    return false;
                });
            }
        }
    };

    bool PhysicalChecks::covers(Check check) noexcept {
        return check == Check::PhysicalClearance;
    }

    PhysicalChecks::PhysicalChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        data.onCopper.resize(stack.size());
        data.tables.resize(stack.size());
        data.zones.resize(stack.size());
        const std::optional<double> largest = inputs.clearances.largestRuleValue(ConstraintType::PhysicalClearance);
        if (!inputs.rules.checks.contains(Check::PhysicalClearance) || !largest || *largest <= 0.0) {
            return;
        }
        const double reach = *largest;
        const board::SpatialIndex& index = inputs.index;
        const Vector2d margin{reach, reach};
        for (std::size_t l = 0; l < stack.size(); ++l) {
            data.tables[l] = tableBodiesOn(inputs, stack[l], data.warnings);
        }

        // What on `layer` that `faces` takes to compare, a table by its parts among `bodies`, and
        // a cell not with its own table, though with another cell of it.
        const auto pairsOn = [&](const std::string& layer, const LayerCopper& bodies, const auto& faces, std::vector<Pair>& pairs) {
            const auto takesPart = [&](const board::SpatialIndex::Entry& entry) {
                return faces(copperKind(board, entry.reference)) && !tableAt(board, entry.reference);
            };
            index.forEachPair(layer, reach, [&](const board::SpatialIndex::Entry& a, const board::SpatialIndex::Entry& b) {
                if (takesPart(a) && takesPart(b)) {
                    pairs.push_back({a.reference, b.reference});
                }
            });
            for (auto a = bodies.begin(); a != bodies.end(); ++a) {
                for (const auto& entry : index.overlapping(layer, geo::Box2d{a->second.box.start - margin, a->second.box.end + margin})) {
                    if (takesPart(entry)) {
                        pairs.push_back({a->first, entry.reference});
                    }
                }
                for (auto b = std::next(a); b != bodies.end(); ++b) {
                    if (!cellOfTable(a->first, b->first) && gapBetween(a->second.box, b->second.box) <= reach) {
                        pairs.push_back({a->first, b->first});
                    }
                }
            }
        };

        // On copper, all it holds, compared with each other and with the zones' fills, and
        // those by where the fill is.  Two zones are not compared.
        threadPool().forEach(stack.size(), [&](std::size_t l) {
            auto& pairs = data.onCopper[l];
            const auto faces = [](CopperKind kind) { return kind != CopperKind::None && kind != CopperKind::Zone; };
            pairsOn(stack[l], data.tables[l], faces, pairs);
            for (const FilledZone& zone : filledZonesOn(inputs, stack[l])) {
                data.zones[l].push_back(zone.reference);
                for (const auto& entry : index.overlapping(stack[l], geo::Box2d{zone.box.start - margin, zone.box.end + margin})) {
                    if (faces(copperKind(board, entry.reference)) && !tableAt(board, entry.reference)) {
                        pairs.push_back({zone.reference, entry.reference});
                    }
                }
                for (const auto& [reference, body] : data.tables[l]) {
                    if (gapBetween(zone.box, body.box) <= reach) {
                        pairs.push_back({zone.reference, reference});
                    }
                }
            }
        });

        // Elsewhere, only what is placed on the layer: a pad's aperture and a zone are no
        // material there.
        for (const auto& layer : board.layers()) {
            if (!physicalLayer(layer.name)) {
                continue;
            }
            OtherLayer other{layer.name, tableBodiesOn(inputs, layer.name, data.warnings), {}};
            pairsOn(layer.name, other.tables, [](CopperKind kind) { return kind == CopperKind::Graphic || kind == CopperKind::Text; }, other.pairs);
            data.otherLayers.push_back(std::move(other));
        }
    }

    PhysicalChecks::~PhysicalChecks() = default;

    std::size_t PhysicalChecks::total() const noexcept {
        std::size_t out = 0;
        for (const auto& pairs : _data->onCopper) {
            out += pairs.size();
        }
        for (const auto& zones : _data->zones) {
            out += zones.size();
        }
        for (const auto& other : _data->otherLayers) {
            out += other.pairs.size();
        }
        return out;
    }

    std::vector<std::size_t> PhysicalChecks::itemsOn(std::size_t layer) const {
        std::vector<std::size_t> out;
        out.reserve(_data->onCopper[layer].size() * 2 + _data->zones[layer].size());
        for (const auto& pair : _data->onCopper[layer]) {
            out.push_back(pair.a.item);
            out.push_back(pair.b.item);
        }
        for (const auto& zone : _data->zones[layer]) {
            out.push_back(zone.item);
        }
        return out;
    }

    bool PhysicalChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        const auto& pairs = data.onCopper[layer];
        const auto& zones = data.zones[layer];
        return inBatches(
                   data.inputs, report, pairs.size(),
                   [&](std::size_t k, std::vector<drc::Violation>& found) { data.compare(pairs[k], data.stack[layer], data.tables[layer], copper, found); }, advanced) &&
               inBatches(
                   data.inputs, report, zones.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareWithin(zones[k], data.stack[layer], copper, found); }, advanced);
    }

    bool PhysicalChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        report.warnings.insert(report.warnings.end(), data.warnings.begin(), data.warnings.end());
        for (const auto& other : data.otherLayers) {
            if (other.pairs.empty()) {
                continue;
            }
            if (stopped(data.inputs)) {
                return false;
            }
            std::vector<std::size_t> items;
            items.reserve(other.pairs.size() * 2);
            for (const auto& pair : other.pairs) {
                items.push_back(pair.a.item);
                items.push_back(pair.b.item);
            }
            std::ranges::sort(items);
            items.erase(std::ranges::unique(items).begin(), items.end());
            const LayerCopper shapes = copperOn(data.inputs, other.name, items, report.warnings);
            if (!inBatches(
                    data.inputs, report, other.pairs.size(),
                    [&](std::size_t k, std::vector<drc::Violation>& found) { data.compare(other.pairs[k], other.name, other.tables, shapes, found); }, advanced)) {
                return false;
            }
        }
        return true;
    }

}  // namespace kicad::detail
