/// @file
/// Building a check of a board's design rules on the last one: what an edit leaves standing,
/// and what each list of work takes over.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using geo::BRep2d;

        /// Ends of a fill's edges this close are one place: far further apart than the ends that a
        /// loop joins, and far nearer than any two things a fill goes round.
        constexpr double sameEnd = 1e-5;
        /// How much further than any rule asks things are looked for, for the clearances that no
        /// rule or project gives.
        constexpr double furtherReach = 1.0;

        geo::Box2d grownBy(const geo::Box2d& box, double by) {
            const Vector2d margin{by, by};
            return {box.min() - margin, box.max() + margin};
        }

        geo::Box2d around(const geo::Box2d& a, const geo::Box2d& b) {
            return {
                Point2d{std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                Point2d{std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
        }

        bool unplaced(const geo::Box2d& box) {
            return std::isnan(box.start.x()) || std::isnan(box.start.y()) || std::isnan(box.end.x()) || std::isnan(box.end.y());
        }

        /// Whether a land of `item` can go from a layer for want of anything connecting to it.
        bool losesLands(const board::Item& item) {
            if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                return via->removeUnusedLayers.value_or(false);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint && std::ranges::any_of(footprint->footprint.items, [](const auto& child) {
                       const auto* pad = qicad::getIf<board::PadItem>(&child);
                       return pad && pad->removeUnusedLayers.value_or(false);
                   });
        }

        bool holdsGroup(const board::Item& item) {
            if (qicad::holdsAlternative<GroupItem>(item)) {
                return true;
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint && std::ranges::any_of(footprint->footprint.items, [](const auto& child) { return qicad::holdsAlternative<GroupItem>(child); });
        }

        /// The furthest apart two things can be and either matter to the other.
        double furthestReach(const DrcInputs& inputs) {
            double out = std::max(inputs.clearances.largestClearance(), 0.0);
            for (const ConstraintType type :
                 {ConstraintType::HoleClearance, ConstraintType::PhysicalHoleClearance, ConstraintType::PhysicalClearance, ConstraintType::EdgeClearance,
                  ConstraintType::SilkscreenClearance}) {
                out = std::max(out, inputs.clearances.largestRuleValue(type).value_or(0.0));
            }
            for (const char* name : {"min_clearance", "min_hole_clearance", "min_copper_edge_clearance", "min_silk_clearance"}) {
                const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
                if (const auto found = limits.find(name); found != limits.end()) {
                    out = std::max(out, found->second);
                }
            }
            const auto& setup = inputs.board.setup();
            const double betweenOpenings = setup ? std::max(setup->solderMaskMinWidth.value_or(0.0), setup->solderMaskToCopperClearance.value_or(0.0)) : 0.0;
            return out + std::max(betweenOpenings, 0.0) + widestMaskMargin(inputs) + furtherReach;
        }

        /// One edge of a fill, and the polygon it is of.
        struct FillEdge {
            std::uint64_t hash = 0;
            const BRep2d::Edge* edge = nullptr;
            std::size_t polygon = 0;
        };

        /// The edges of the polygons of `fill` on `layer`, in order of their hashes, and in `closing`
        /// those that close a loop left open.
        std::vector<FillEdge> edgesOf(const board::ZoneFills::Zone* fill, const board::ZoneItem& zone, const std::string& layer,
                                      std::vector<std::unique_ptr<BRep2d::Edge>>& closing) {
            std::vector<FillEdge> out;
            if (!fill) {
                return out;
            }
            const auto add = [&](const BRep2d::Edge& edge, std::size_t polygon) {
                const Point2d start = BRep2d::startPoint(edge);
                const Point2d end = BRep2d::endPoint(edge);
                std::uint64_t hash = edge.index();
                for (const double value : {start.x(), start.y(), end.x(), end.y()}) {
                    hash = (hash ^ std::hash<double>{}(value)) * 0x9E3779B97F4A7C15ULL;
                    hash ^= hash >> 29U;
                }
                out.push_back({hash, &edge, polygon});
            };
            for (std::size_t p = 0; p < fill->polygons.size(); ++p) {
                if (!fillOnLayer(fill->polygons[p], zone, layer)) {
                    continue;
                }
                for (const auto& loop : fill->polygons[p].shape.loops) {
                    if (loop.edges.empty()) {
                        continue;
                    }
                    for (const auto& edge : loop.edges) {
                        add(edge, p);
                    }
                    const Point2d last = BRep2d::endPoint(loop.edges.back());
                    const Point2d first = BRep2d::startPoint(loop.edges.front());
                    if (last != first) {
                        add(*closing.emplace_back(std::make_unique<BRep2d::Edge>(geo::Line2d{last, first})), p);
                    }
                }
            }
            std::ranges::sort(out, {}, &FillEdge::hash);
            return out;
        }

        /// Boxes round each run of `edges` that join end to end.  The difference between two shapes is
        /// bounded by the edges only one of them has, which close among themselves, so is all within
        /// these boxes.
        std::vector<geo::Box2d> boxesRound(const std::vector<const BRep2d::Edge*>& edges) {
            std::vector<std::size_t> parents(edges.size());
            std::iota(parents.begin(), parents.end(), std::size_t{0});
            const auto root = [&](std::size_t i) {
                while (parents[i] != i) {
                    parents[i] = parents[parents[i]];
                    i = parents[i];
                }
                return i;
            };
            std::map<std::pair<std::int64_t, std::int64_t>, std::size_t> ends;
            for (std::size_t i = 0; i < edges.size(); ++i) {
                for (const Point2d& end : {BRep2d::startPoint(*edges[i]), BRep2d::endPoint(*edges[i])}) {
                    const auto x = static_cast<std::int64_t>(std::floor(end.x() / sameEnd));
                    const auto y = static_cast<std::int64_t>(std::floor(end.y() / sameEnd));
                    for (std::int64_t dx = -1; dx <= 1; ++dx) {
                        for (std::int64_t dy = -1; dy <= 1; ++dy) {
                            if (const auto found = ends.find({x + dx, y + dy}); found != ends.end()) {
                                parents[root(i)] = root(found->second);
                            }
                        }
                    }
                    ends.emplace(std::pair{x, y}, i);
                }
            }
            std::map<std::size_t, geo::Box2d> boxes;
            for (std::size_t i = 0; i < edges.size(); ++i) {
                const geo::Box2d box = BRep2d::Loop{{*edges[i]}}.boundingBox();
                const auto [at, added] = boxes.try_emplace(root(i), box);
                if (!added) {
                    at->second = around(at->second, box);
                }
            }
            std::vector<geo::Box2d> out;
            out.reserve(boxes.size());
            for (const auto& [first, box] : boxes) {
                out.push_back(box);
            }
            return out;
        }

        /// The layer of a polygon of the fill of `zone`: the zone's own where it names none.
        const std::string* layerOf(const board::FilledPolygon& polygon, const board::ZoneItem& zone) {
            if (!polygon.layer.empty()) {
                return &polygon.layer;
            }
            return zone.layers.size() == 1 ? &zone.layers.front() : nullptr;
        }

    }  // namespace

    void Outcomes::sort() {
        std::ranges::stable_sort(_entries, {}, [](const auto& entry) -> const WorkKey& { return entry.first; });
    }

    const Outcome* Outcomes::find(const WorkKey& key) const {
        const auto found = std::ranges::lower_bound(_entries, key, {}, [](const auto& entry) -> const WorkKey& { return entry.first; });
        return found != _entries.end() && found->first == key ? &found->second : nullptr;
    }

    std::optional<DrcScope::FillChange> DrcScope::fillChange(const board::ZoneFills::Zone* then, const board::ZoneFills::Zone* now, const board::ZoneItem& zone,
                                                             const std::string& layer, const Matrix3x3d& frame) {
        std::vector<std::unique_ptr<BRep2d::Edge>> closing;
        const std::vector<FillEdge> was = edgesOf(then, zone, layer, closing);
        const std::vector<FillEdge> is = edgesOf(now, zone, layer, closing);
        std::vector<const BRep2d::Edge*> differing;
        // Which polygons share an edge.
        std::set<std::pair<std::size_t, std::size_t>> shared;
        std::vector<char> used;
        for (std::size_t i = 0, j = 0; i < was.size() || j < is.size();) {
            if (j == is.size() || (i < was.size() && was[i].hash < is[j].hash)) {
                differing.push_back(was[i++].edge);
                continue;
            }
            if (i == was.size() || is[j].hash < was[i].hash) {
                differing.push_back(is[j++].edge);
                continue;
            }
            const std::uint64_t hash = was[i].hash;
            std::size_t after = j;
            while (after < is.size() && is[after].hash == hash) {
                ++after;
            }
            used.assign(after - j, 0);
            for (; i < was.size() && was[i].hash == hash; ++i) {
                std::size_t k = j;
                while (k < after && (used[k - j] || !(*is[k].edge == *was[i].edge))) {
                    ++k;
                }
                if (k == after) {
                    differing.push_back(was[i].edge);
                } else {
                    used[k - j] = 1;
                    shared.emplace(is[k].polygon, was[i].polygon);
                }
            }
            for (std::size_t k = j; k < after; ++k) {
                if (!used[k - j]) {
                    differing.push_back(is[k].edge);
                }
            }
            j = after;
        }
        FillChange out;
        std::map<std::size_t, std::size_t> sharing;
        std::map<std::size_t, std::size_t> sharedBy;
        for (const auto& [polygon, before] : shared) {
            ++sharing[polygon];
            ++sharedBy[before];
        }
        bool renumbered = false;
        for (const auto& [polygon, before] : shared) {
            if (sharing[polygon] == 1 && sharedBy[before] == 1) {
                out.partBefore.emplace(polygon, before);
            }
            renumbered = renumbered || polygon != before;
        }
        if (differing.empty() && !renumbered) {
            return std::nullopt;
        }
        for (const geo::Box2d& box : boxesRound(differing)) {
            out.boxes.push_back(box.transformed(frame).boundingBox());
        }
        return out;
    }

    std::unique_ptr<const DrcScope> DrcScope::between(const DrcState& state, const DrcInputs& now) {
        const Board& before = *state.board;
        const Board& board = now.board;
        const std::uint64_t revision = BoardAccess::revision(before);
        if (BoardAccess::otherThanItemsChangedSince(board, revision)) {
            return nullptr;
        }
        const bool hasRules = now.rules.customRules.has_value();
        if (hasRules && before.nets() != board.nets()) {
            return nullptr;
        }
        const Project* project = now.environment.project;
        const auto& classes = project ? project->componentClassSettings() : std::nullopt;
        const bool classesBySheet = hasRules && classes && classes->sheetComponentClasses && classes->sheetComponentClasses->enabled.value_or(false);

        std::unique_ptr<DrcScope> out(new DrcScope(state));
        const auto& ids = board.itemIds();
        const auto& items = board.items();
        out->_changed.assign(ids.size(), 0);
        out->_before.assign(ids.size(), 0);
        out->_now.assign(before.items().size(), 0);
        std::map<std::string, std::vector<geo::Box2d>> disturbed;
        const std::vector<std::string> layers = now.index.layers();
        bool everywhere = false;
        // Notes `item`, as it was or is, as something changed where `index` has it.
        const auto disturb = [&](const board::SpatialIndex& index, const board::Item& item, ItemId id) {
            everywhere = everywhere || std::holds_alternative<Unrecognized>(item) || (hasRules && holdsGroup(item)) ||
                         (classesBySheet && qicad::holdsAlternative<board::FootprintInstanceItem>(item));
            for (const auto& placed : index.placementsOf(id)) {
                everywhere = everywhere || unplaced(placed.box);
                if (placed.layer) {
                    out->_edgeStands = out->_edgeStands && *placed.layer != "Edge.Cuts" && *placed.layer != "Margin";
                    disturbed[*placed.layer].push_back(placed.box);
                } else {
                    for (const std::string& layer : layers) {
                        disturbed[layer].push_back(placed.box);
                    }
                }
            }
        };

        const auto& changes = BoardAccess::itemChanges(board);
        std::vector<char> kept(before.items().size(), 0);
        std::size_t changed = 0;
        std::optional<std::size_t> last;
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const auto was = state.index.positionOf(ids[i]);
            if (!was) {
                out->_changed[i] = 1;
                disturb(now.index, items[i], ids[i]);
                ++changed;
                continue;
            }
            if (last && *was < *last) {
                return nullptr;
            }
            last = *was;
            kept[*was] = 1;
            out->_before[i] = *was;
            out->_now[*was] = i;
            out->_moved = out->_moved || *was != i;
            const bool shownDiffers = now.shown.held(ids[i]) != state.shown.held(ids[i]);
            if ((changes[i] <= revision && !shownDiffers) ||
                (before.items()[*was] == items[i] && state.shown.of(ids[i], before.items()[*was]) == now.shown.of(ids[i], items[i]))) {
                continue;
            }
            out->_changed[i] = 1;
            disturb(state.index, before.items()[*was], ids[i]);
            disturb(now.index, items[i], ids[i]);
            ++changed;
        }
        for (std::size_t i = 0; i < kept.size(); ++i) {
            if (!kept[i]) {
                disturb(state.index, before.items()[i], before.itemIds()[i]);
                ++changed;
            }
        }
        if (everywhere || changed * 2 > ids.size()) {
            return nullptr;
        }

        // A land under layer removal comes and goes with the copper connecting to it, and offers
        // only its hole to others such, so the items holding those near what changed count as
        // changed, but not those near them.
        constexpr double rounding = 1e-6;
        std::set<std::size_t> neighbours;
        for (const std::string& layer : copperStack(board)) {
            for (const geo::Box2d& box : disturbed[layer]) {
                for (const auto& entry : now.index.overlapping(layer, grownBy(box, rounding))) {
                    if (!out->_changed[entry.reference.item] && losesLands(items[entry.reference.item])) {
                        neighbours.insert(entry.reference.item);
                    }
                }
            }
        }
        for (const std::size_t i : neighbours) {
            out->_changed[i] = 1;
            disturb(now.index, items[i], ids[i]);
        }

        // Fills: those of zones that have changed or gone are changed where they were and are, and
        // others where their edges differ.
        const auto disturbFill = [&](const Board& of, const board::ZoneFills& fills, const board::ItemReference& reference, const board::ZoneItem& zone) {
            if (const auto* fill = fills.find(of.itemIds()[reference.item], reference.child)) {
                const Matrix3x3d frame = zoneFrame(of, reference, zone);
                for (const auto& polygon : fill->polygons) {
                    if (const std::string* layer = layerOf(polygon, zone); layer && !polygon.shape.loops.empty()) {
                        disturbed[*layer].push_back(polygon.shape.boundingBox().transformed(frame).boundingBox());
                    }
                }
            }
        };
        for (auto zone = before.zones(); zone != ZoneIterator(); ++zone) {
            if (!kept[zone.itemIndex()] || out->_changed[out->_now[zone.itemIndex()]]) {
                disturbFill(before, state.fills, {zone.itemIndex(), zone.childIndex()}, *zone);
            }
        }
        const double reach = furthestReach(now);
        for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
            const board::ItemReference reference{zone.itemIndex(), zone.childIndex()};
            if (out->_changed[reference.item]) {
                disturbFill(board, now.fills, reference, *zone);
                continue;
            }
            const auto* then = state.fills.find(ids[reference.item], reference.child);
            const auto* is = now.fills.find(ids[reference.item], reference.child);
            if (then == is) {
                continue;
            }
            std::set<std::string> on;
            for (const auto* fill : {then, is}) {
                if (fill) {
                    for (const auto& polygon : fill->polygons) {
                        if (const std::string* layer = layerOf(polygon, *zone)) {
                            on.insert(*layer);
                        }
                    }
                }
            }
            const Matrix3x3d frame = zoneFrame(board, reference, *zone);
            for (const std::string& layer : on) {
                std::optional<FillChange> change = fillChange(then, is, *zone, layer, frame);
                if (!change) {
                    continue;
                }
                change->near.assign(ids.size(), 0);
                for (const geo::Box2d& box : change->boxes) {
                    disturbed[layer].push_back(box);
                    for (const std::size_t i : now.index.overlappingItems(grownBy(box, reach))) {
                        change->near[i] = 1;
                    }
                }
                out->_fills.emplace(std::pair{reference, layer}, std::move(*change));
            }
        }
        for (const auto& [layer, boxes] : disturbed) {
            if (boxes.empty()) {
                continue;
            }
            out->_disturbed.emplace(layer, geo::BoxTree<2, double>(boxes));
        }
        return out;
    }

    const DrcScope::FillChange* DrcScope::changeOf(const board::ItemReference& reference, const std::string& layer) const {
        if (_fills.empty()) {
            return nullptr;
        }
        const auto found = _fills.find({board::ItemReference{reference.item, reference.child}, layer});
        return found == _fills.end() ? nullptr : &found->second;
    }

    bool DrcScope::disturbed(const std::string& layer, const geo::Box2d& box) const {
        const auto found = _disturbed.find(layer);
        return found != _disturbed.end() && found->second.anyOverlapping(box, [](std::size_t) { return true; });
    }

    std::optional<DrcScope::Was> DrcScope::was(const board::ItemReference& a, const std::string& layerA, const board::ItemReference& b,
                                               const std::string& layerB) const {
        if (!stands(a) || !stands(b)) {
            return std::nullopt;
        }
        const FillChange* ofA = changeOf(a, layerA);
        const FillChange* ofB = changeOf(b, layerB);
        if ((ofA && (ofB || ofA->near[b.item])) || (ofB && ofB->near[a.item])) {
            return std::nullopt;
        }
        return Was{{before(a), before(b)}, ofA != nullptr || ofB != nullptr};
    }

    std::optional<std::size_t> DrcScope::partBefore(const board::ItemReference& reference, const std::string& layer, std::size_t polygon) const {
        const FillChange* change = changeOf(reference, layer);
        if (!change) {
            return polygon;
        }
        const auto found = change->partBefore.find(polygon);
        return found == change->partBefore.end() ? std::nullopt : std::optional(found->second);
    }

    const Outcome* DrcScope::find(RuleWork work, const std::string& layer, const WorkKey& key) const {
        const auto found = _state.outcomes.find({work, layer});
        return found == _state.outcomes.end() ? nullptr : found->second.find(key);
    }

    std::shared_ptr<const std::vector<drc::Violation>> DrcScope::carried(const std::shared_ptr<const std::vector<drc::Violation>>& violations) const {
        if (!violations || !_moved) {
            return violations;
        }
        auto out = std::make_shared<std::vector<drc::Violation>>(*violations);
        for (drc::Violation& violation : *out) {
            for (drc::ViolationItem& item : violation.items) {
                item.reference.item = _now[item.reference.item];
            }
        }
        return out;
    }

    KeptWork::KeptWork(const DrcInputs& inputs, RuleWork work, std::string layer, std::size_t count, std::function<WorkKey(std::size_t)> keyOf,
                       const Finder& was)
        : _work(work), _layer(std::move(layer)), _keyOf(std::move(keyOf)), _values(count, 0) {
        const DrcScope* scope = inputs.scope;
        if (!scope || count == 0) {
            return;
        }
        _standing.assign(count, 0);
        _outcomes.assign(count, nullptr);
        constexpr std::size_t together = 1024;
        threadPool().forEach((count + together - 1) / together, [&](std::size_t batch) {
            for (std::size_t k = batch * together; k < std::min(count, (batch + 1) * together); ++k) {
                std::optional<DrcScope::Was> entry;
                if (was) {
                    entry = was(k);
                } else {
                    const WorkKey key = _keyOf(k);
                    entry = scope->was(key.a, _layer, key.b, _layer);
                }
                if (!entry) {
                    continue;
                }
                const Outcome* outcome = scope->find(_work, _layer, entry->key);
                if (outcome && outcome->violations && entry->refilled) {
                    continue;
                }
                _standing[k] = 1;
                _outcomes[k] = outcome;
                _values[k] = outcome ? outcome->value : 0;
            }
        });
    }

    void KeptWork::standingItems(const DrcInputs& inputs, const std::function<bool(const drc::Violation&)>& wanted, std::vector<std::size_t>& out) const {
        for (std::size_t k = 0; k < _standing.size(); ++k) {
            if (!stands(k) || !_outcomes[k] || !_outcomes[k]->violations) {
                continue;
            }
            const auto violations = inputs.scope->carried(_outcomes[k]->violations);
            for (const drc::Violation& violation : *violations) {
                if (wanted(violation)) {
                    for (const drc::ViolationItem& item : violation.items) {
                        out.push_back(item.reference.item);
                    }
                }
            }
        }
    }

    bool inBatches(const DrcInputs& inputs, drc::Report& report, KeptWork& work, const std::function<void(std::size_t, std::vector<drc::Violation>&)>& visit,
                   const Advanced& advanced) {
        if (!inputs.keeping) {
            return inBatches(inputs, report, work.size(), visit, advanced);
        }
        std::vector<std::shared_ptr<const std::vector<drc::Violation>>> violations(work.size());
        const auto look = [&](std::size_t k, std::vector<drc::Violation>& found) {
            if (work.stands(k)) {
                if (work._outcomes[k] && work._outcomes[k]->violations) {
                    violations[k] = inputs.scope->carried(work._outcomes[k]->violations);
                    found.insert(found.end(), violations[k]->begin(), violations[k]->end());
                }
                return;
            }
            const std::size_t from = found.size();
            visit(k, found);
            if (found.size() > from) {
                violations[k] = std::make_shared<const std::vector<drc::Violation>>(found.begin() + static_cast<std::ptrdiff_t>(from), found.end());
            }
        };
        if (!inBatches(inputs, report, work.size(), look, advanced)) {
            return false;
        }
        Outcomes& outcomes = inputs.keeping->outcomes[{work._work, work._layer}];
        for (std::size_t k = 0; k < work.size(); ++k) {
            if (violations[k] || work._values[k] != 0) {
                outcomes.add(work._keyOf(k), {std::move(violations[k]), work._values[k]});
            }
        }
        outcomes.sort();
        return true;
    }

}  // namespace qicad::detail
