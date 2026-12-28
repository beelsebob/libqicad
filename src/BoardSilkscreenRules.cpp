/// @file
/// Checking the silkscreen: how near it comes to other silkscreen, to what is on its side's copper and
/// technical layers, to the openings in its side's solder mask, and to the board's edge.
#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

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
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// Places this much nearer than others are nearer, and not by rounding alone.
        constexpr double equallyNear = 1e-9;
        const std::string edgeLayer = "Edge.Cuts";

        /// Two items to compare.
        struct Pair {
            board::ItemReference a;
            board::ItemReference b;
        };

        /// An Edge.Cuts shape the silkscreen keeps clear of.
        struct EdgeShape {
            board::ItemReference reference;
            Uuid uuid;
            LayerItem shape;
            /// Whether what it encloses is part of it: a filled shape that closes.  Any other is
            /// only its centre line.
            bool solid = false;
            /// Where anything near it must be: each edge's box, as the shape's own may span the
            /// whole board, or that shape's own if all it encloses counts.
            std::vector<geo::Box2d> boxes;
        };

        /// A silk item and the edge shapes near enough to compare it with.
        struct NearEdge {
            board::ItemReference silk;
            std::vector<std::size_t> shapes;
        };

        /// A layer whose geometry the silkscreen of a side keeps clear of, other than its mask: the
        /// top-level items whose geometry there is needed, and silk items (`a`) against it (`b`).
        struct Target {
            std::string layer;
            std::vector<std::size_t> items{};
            std::vector<Pair> pairs{};
        };

        /// One side of the board: its silkscreen, mask and outer copper, and what is to be compared there.
        struct Side {
            std::string silk;
            std::string mask;
            std::string copper;
            bool front = true;
            /// The bodies of the tables on the silkscreen, a cell and its table apart.
            LayerCopper tables{};
            /// The top-level items whose silkscreen, and whose openings in the mask, are needed.
            std::vector<std::size_t> silkItems{};
            std::vector<std::size_t> maskItems{};
            /// The openings vias not tented on this side make, by via.
            std::map<board::ItemReference, LayerItem> vias{};
            /// Silk against silk, silk against an opening (`b`), and silk against the edge.
            std::vector<Pair> silkPairs{};
            std::vector<Pair> openingPairs{};
            std::vector<NearEdge> nearEdge{};
            /// Silk against the side's copper, adhesive, paste, courtyard and fabrication layers,
            /// and Edge.Cuts and Margin.
            std::vector<Target> targets{};
        };

        /// Whether `a` and `b` are a cell and the table that holds it, which are never compared.
        bool cellOfTable(const board::ItemReference& a, const board::ItemReference& b) {
            return a.item == b.item && a.child == b.child && a.cell.has_value() != b.cell.has_value();
        }

        int windingOf(const LayerItem& item, const Point2d& point) {
            return item.measure ? item.measure->windingAt(point) : item.shape.windingAt(point);
        }

        bool inBox(const geo::Box2d& box, const Point2d& point) {
            return point.x() >= box.start.x() && point.x() <= box.end.x() && point.y() >= box.start.y() && point.y() <= box.end.y();
        }

        /// A start of one of `shape`'s loops inside `holder`, if there is one.
        std::optional<Point2d> loopWithin(const LayerItem& holder, const BRep2d& shape) {
            for (const auto& loop : shape.loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                if (const Point2d start = BRep2d::startPoint(loop.edges.front()); inBox(holder.box, start) && windingOf(holder, start) != 0) {
                    return start;
                }
            }
            return std::nullopt;
        }

        geo::Box2d boxOfEdge(const BRep2d::Edge& edge) {
            return std::visit([](const auto& e) { return geo::Box2d{e.boundingBox()}; }, edge);
        }

        /// `shape` as measuring takes it, with a Measure if it has many edges.
        LayerItem measured(BRep2d shape) {
            LayerItem out = holeItem(std::move(shape));
            if (out.edges >= manyEdges) {
                out.measure.emplace(out.shape);
            }
            return out;
        }

        /// Whether the item at `reference` is a graphic shape, which a barcode is not.
        bool shapeAt(const Board& board, const board::ItemReference& reference) {
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::holdsAlternative<board::ShapeItem>(item);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint && qicad::holdsAlternative<board::ShapeItem>(footprint->footprint.items[*reference.child]);
        }

        /// Whether `a` and `b` are both graphic shapes with one parent, one footprint or both the
        /// board's own, which are never compared, on one layer or two, as a drawing meets itself
        /// where its lines join.  A barcode is compared with anything.
        bool ofOneDrawing(const Board& board, const board::ItemReference& a, const board::ItemReference& b) {
            const bool oneParent = a.child.has_value() == b.child.has_value() && (!a.child || a.item == b.item);
            return oneParent && shapeAt(board, a) && shapeAt(board, b);
        }

    }  // namespace

    /// What the checks hold while they run.
    struct SilkscreenChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;

        bool overlap = false;  ///< `silk_overlap`: silk against silk and every target but the mask.
        bool overMask = false;  ///< `silk_over_copper`: silk against the openings in the mask.
        bool edge = false;
        /// `silk_clearance` where no rule gives one, between two silk items.
        Requirement fallback;
        std::vector<Side> sides;
        std::vector<EdgeShape> edgeShapes;
        std::vector<Error> warnings;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// What `silk_clearance` requires between `a`, silk, and `b`, a rule tested on `layer`, the
        /// layer of `b`, if they are compared at all.  Where no rule is selected: against silk, the
        /// implicit rule of the project's limit, else 0; against the mask, 0, which is also the least
        /// any rule asks there; and against anything else, no comparison.
        [[nodiscard]] std::optional<Requirement> requirementOf(const board::ItemReference& a, const board::ItemReference& b, const std::string& layer) const {
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::SilkscreenClearance, a, b, layer);
            const bool mask = layer == "F.Mask" || layer == "B.Mask";
            if (bounds.min) {
                Requirement out = detail::requirementOf(*bounds.min);
                out.value = mask ? std::max(out.value, 0.0) : out.value;
                return out;
            }
            if (layer == "F.SilkS" || layer == "B.SilkS") {
                return fallback;
            }
            return mask ? std::optional(Requirement{0.0, {SourceKind::BuiltIn, {}}}) : std::nullopt;
        }

        /// The openings in the mask of `side`, by item, as maskOpenings() and viaOpenings() make them.
        /// Those of the pads, graphics and the like are drawn for the top-level `items`.
        [[nodiscard]] std::map<board::ItemReference, LayerItem> openingsOn(const Side& side, const std::vector<std::size_t>& items, std::vector<Error>& found) const {
            const bool hasCopper = std::ranges::find(stack, side.copper) != stack.end();
            LayerCopper out = maskOpenings(inputs, side.mask, hasCopper ? side.copper : std::string(), items, found);
            for (const auto& [reference, via] : side.vias) {
                out.emplace(reference, via);
            }
            return out;
        }

        /// The body on `side` of the silk item at `reference`.
        [[nodiscard]] static const LayerItem* bodyOf(const board::ItemReference& reference, const Side& side, const LayerCopper& silk, const Board& board) {
            if (const auto found = side.tables.find(reference); found != side.tables.end()) {
                return &found->second;
            }
            if (tableAt(board, reference)) {
                return nullptr;
            }
            const auto on = silk.find(reference);
            return on == silk.end() ? nullptr : &on->second;
        }

        /// How `first` and `second` break `required`, if they do: nearer than it when it is more
        /// than nothing, and else touching or overlapping.
        [[nodiscard]] static std::optional<Separation> breaking(const LayerItem& first, const LayerItem& second, double required) {
            if (required > 0.0) {
                if (gapBetween(first.box, second.box) >= required) {
                    return std::nullopt;
                }
                std::optional<Separation> apart = separationOf(first, second, required);
                // Exactly its distance passes, with no epsilon, and no less.
                return apart && apart->distance < required - arithmeticNoise ? apart : std::nullopt;
            }
            if (gapBetween(first.box, second.box) > meeting) {
                return std::nullopt;
            }
            std::optional<Separation> apart = separationOf(first, second, 0.0);
            return apart && apart->contact ? apart : std::nullopt;
        }

        /// Adds a violation of `check` between `first` and `second`, in that order, as `apart`
        /// says, on the silkscreen `layer`.
        void report(Check check, const Requirement& requirement, const Participant& first, const Participant& second, const Separation& apart, const std::string& layer,
                    bool measuring, std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, check, requirement.severity);
            drc::Violation violation = pairViolation(inputs.board, check, reporting.severity, first, second, apart.first, layer);
            if (apart.contact) {
                violation.locations = {drc::Location{std::nullopt, apart.first, layer, apart.overlap}};
            }
            if (measuring) {
                violation.measurement = drc::Measurement{apart.distance, requirement.value, false, drc::Unit::Millimetres, requirement.source};
            } else {
                violation.source = requirement.source;
            }
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// The participants of a pair, ascending by UUID, or failing that as on the board, with
        /// their bodies in the same order.
        [[nodiscard]] std::pair<std::array<Participant, 2>, std::array<const LayerItem*, 2>> ordered(const Pair& pair, const LayerItem* a, const LayerItem* b) const {
            std::array<Participant, 2> participants{Participant{pair.a, uuidOf(inputs.board, pair.a), {}}, Participant{pair.b, uuidOf(inputs.board, pair.b), {}}};
            std::array<const LayerItem*, 2> bodies{a, b};
            if (std::tie(participants[0].uuid, participants[0].reference) > std::tie(participants[1].uuid, participants[1].reference)) {
                std::swap(participants[0], participants[1]);
                std::swap(bodies[0], bodies[1]);
            }
            return {participants, bodies};
        }

        /// Adds a violation of `check` if a silk item and another on `layer` come nearer than
        /// `silk_clearance`, or meet: the other being `other`, if it is given, and else silk.
        void compareWith(Check check, const Side& side, const Pair& pair, const LayerCopper& silk, const LayerItem* other, const std::string& layer,
                         std::vector<drc::Violation>& found) const {
            const LayerItem* a = bodyOf(pair.a, side, silk, inputs.board);
            const LayerItem* b = other ? other : bodyOf(pair.b, side, silk, inputs.board);
            if (!a || !b) {
                return;
            }
            const std::optional<Requirement> ruled = requirementOf(pair.a, pair.b, layer);
            if (!ruled || ruled->value < 0.0) {
                return;
            }
            const Requirement& requirement = *ruled;
            auto [participants, bodies] = ordered(pair, a, b);
            const double required = quantized(requirement.value);
            const std::optional<Separation> apart = breaking(*bodies[0], *bodies[1], required);
            if (!apart) {
                return;
            }
            participants[0].point = apart->first;
            participants[1].point = apart->second;
            report(check, requirement, participants[0], participants[1], *apart, side.silk, required > 0.0, found);
        }

        /// Adds a violation if a silk item comes too near an opening in the mask.
        void compareOpening(const Side& side, const Pair& pair, const LayerCopper& silk, const std::map<board::ItemReference, LayerItem>& openings,
                            std::vector<drc::Violation>& found) const {
            if (const auto opening = openings.find(pair.b); opening != openings.end()) {
                compareWith(Check::SilkscreenOverCopper, side, pair, silk, &opening->second, side.mask, found);
            }
        }

        /// Adds a violation if a silk item comes too near what is on a target layer.
        void compareTarget(const Side& side, const Target& target, const Pair& pair, const LayerCopper& silk, const LayerCopper& drawn, std::vector<drc::Violation>& found) const {
            if (const auto other = drawn.find(pair.b); other != drawn.end()) {
                compareWith(Check::SilkscreenOverlap, side, pair, silk, &other->second, target.layer, found);
            }
        }

        /// How close `shape` and `item` come, if within `within`: 0 if they meet, or one holds a
        /// loop of the other, as far as each holds anything.
        [[nodiscard]] static std::optional<Nearest> approachOf(const EdgeShape& shape, const LayerItem& item, double within) {
            const std::optional<Nearest> nearest = nearestBetween(shape.shape, item, std::max(within, meeting));
            if (nearest && nearest->distance <= meeting) {
                return Nearest{nearest->first, nearest->second, 0.0};
            }
            if (const auto held = loopWithin(item, shape.shape.shape)) {
                return Nearest{*held, *held, 0.0};
            }
            if (shape.solid) {
                if (const auto held = loopWithin(shape.shape, item.shape)) {
                    return Nearest{*held, *held, 0.0};
                }
            }
            return nearest;
        }

        /// Adds the violation of a silk item's clearance from the board's edge, if it has one: of
        /// the shape it comes nearest of those it is too near, and of those equally near, the least
        /// point and then UUID.  Touching or crossing the edge reports with nothing required.
        void compareEdge(const Side& side, const NearEdge& near, const LayerCopper& silk, std::vector<drc::Violation>& found) const {
            const LayerItem* body = bodyOf(near.silk, side, silk, inputs.board);
            if (!body) {
                return;
            }
            const EdgeShape* nearestShape = nullptr;
            Nearest closest;
            Requirement broken;
            for (const std::size_t at : near.shapes) {
                const EdgeShape& shape = edgeShapes[at];
                // The edge's own pass reports silk crossing it whether or not a rule asks for more.
                const Requirement requirement = requirementOf(near.silk, shape.reference, edgeLayer).value_or(Requirement{0.0, {SourceKind::BuiltIn, {}}});
                if (requirement.value < 0.0) {
                    continue;
                }
                const double threshold = quantized(requirement.value);
                const std::optional<Nearest> apart = approachOf(shape, *body, threshold);
                if (!apart || (apart->distance > meeting && apart->distance >= threshold - arithmeticNoise)) {
                    continue;
                }
                const auto rank = [](const Nearest& nearest, const Uuid& uuid) { return std::tuple{onGrid(nearest.first.x()), onGrid(nearest.first.y()), uuid}; };
                if (!nearestShape || apart->distance < closest.distance - equallyNear ||
                    (apart->distance <= closest.distance + equallyNear && rank(*apart, shape.uuid) < rank(closest, nearestShape->uuid))) {
                    nearestShape = &shape;
                    closest = *apart;
                    broken = requirement;
                }
            }
            if (!nearestShape) {
                return;
            }
            // The edge's shape and then the silk, as fixed roles, at the edge.
            const Participant ofShape{nearestShape->reference, nearestShape->uuid, closest.first};
            const Participant ofSilk{near.silk, uuidOf(inputs.board, near.silk), closest.second};
            const Separation apart{closest.distance, ofShape.point, ofSilk.point, closest.distance <= meeting, std::nullopt};
            // Nothing required, there is nothing to measure by.
            report(Check::SilkscreenEdgeClearance, broken, ofShape, ofSilk, apart, side.silk, quantized(broken.value) > 0.0, found);
        }
    };

    bool SilkscreenChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::SilkscreenOverlap:
            case Check::SilkscreenOverCopper:
            case Check::SilkscreenEdgeClearance:
                return true;
            default:
                return false;
        }
    }

    SilkscreenChecks::SilkscreenChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        data.overlap = data.runs(Check::SilkscreenOverlap);
        data.overMask = data.runs(Check::SilkscreenOverCopper);
        data.edge = data.runs(Check::SilkscreenEdgeClearance);
        const bool openings = data.overMask;
        if (!data.overlap && !openings && !data.edge) {
            return;
        }
        const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
        if (const auto limit = limits.find("min_silk_clearance"); limit != limits.end()) {
            data.fallback = {limit->second, {SourceKind::Project, {}}};
        } else {
            data.fallback = {0.0, {SourceKind::BuiltIn, {}}};
        }
        const double reach = std::max({data.fallback.value, inputs.clearances.largestRuleValue(ConstraintType::SilkscreenClearance).value_or(0.0), 0.0});
        const board::SpatialIndex& index = inputs.index;
        const auto hasLayer = [&](const std::string& name) { return std::ranges::find(board.layers(), name, &board::LayerDefinition::name) != board.layers().end(); };

        // The widest a pad's opening in the mask can reach beyond its land.
        const double widestMargin = openings ? widestMaskMargin(inputs) : 0.0;

        // The edge's shapes, centre lines or what they fill.
        if (data.edge) {
            const std::vector<EdgeCut> cuts = edgeCuts(board);
            data.edgeShapes.reserve(cuts.size());
            for (const EdgeCut& cut : cuts) {
                EdgeShape& shape = data.edgeShapes.emplace_back();
                shape.reference = {cut.item, cut.child};
                shape.uuid = uuidOf(board, shape.reference);
                shape.shape = measured(cut.edges);
                // Only what closes has an inside to fill.
                shape.solid = cut.filled && cut.edges.closed(1e-9);
                if (shape.solid) {
                    shape.boxes.push_back(shape.shape.box);
                } else {
                    for (const auto& loop : shape.shape.shape.loops) {
                        for (const auto& edge : loop.edges) {
                            shape.boxes.push_back(boxOfEdge(edge));
                        }
                    }
                }
            }
        }

        for (const bool front : {true, false}) {
            Side side{front ? "F.SilkS" : "B.SilkS", front ? "F.Mask" : "B.Mask", front ? "F.Cu" : "B.Cu", front};
            if (!hasLayer(side.silk)) {
                continue;
            }
            side.tables = tableBodiesOn(inputs, side.silk, data.warnings);
            // Silk is graphics and text, a table by its parts among the bodies apart.
            const auto isSilk = [&](const board::SpatialIndex::Entry& entry) {
                const CopperKind kind = copperKind(board, entry.reference);
                return (kind == CopperKind::Graphic || kind == CopperKind::Text) && !tableAt(board, entry.reference);
            };
            std::vector<board::SpatialIndex::Entry> silk;
            for (const auto& entry : index.entries(side.silk)) {
                if (isSilk(entry)) {
                    silk.push_back(entry);
                    side.silkItems.push_back(entry.reference.item);
                }
            }
            for (const auto& [reference, body] : side.tables) {
                side.silkItems.push_back(reference.item);
            }
            const Vector2d margin{reach, reach};

            // Silk against silk: any two, but two graphics of one parent, whose lines meet where its
            // drawing joins.
            if (data.overlap) {
                index.forEachPair(side.silk, reach, [&](const board::SpatialIndex::Entry& a, const board::SpatialIndex::Entry& b) {
                    if (isSilk(a) && isSilk(b) && !ofOneDrawing(board, a.reference, b.reference)) {
                        side.silkPairs.push_back({a.reference, b.reference});
                    }
                });
                for (auto a = side.tables.begin(); a != side.tables.end(); ++a) {
                    for (const auto& entry : index.overlapping(side.silk, geo::Box2d{a->second.box.start - margin, a->second.box.end + margin})) {
                        if (isSilk(entry)) {
                            side.silkPairs.push_back({a->first, entry.reference});
                        }
                    }
                    for (auto b = std::next(a); b != side.tables.end(); ++b) {
                        if (!cellOfTable(a->first, b->first) && gapBetween(a->second.box, b->second.box) <= reach) {
                            side.silkPairs.push_back({a->first, b->first});
                        }
                    }
                }
            }

            // Silk against the openings in its side's mask: pads, graphics, text and zones' stored
            // fills placed there, and the vias not tented on that side.
            // With no mask on the side, nothing is open in it.
            if (openings && hasLayer(side.mask)) {
                const bool hasCopper = std::ranges::find(stack, side.copper) != stack.end();
                side.vias = viaOpenings(inputs, stack, side.copper);
                const std::vector<FilledZone> maskZones = filledZonesOn(inputs, side.mask);
                std::vector<geo::Box2d> viaBoxes;
                std::vector<board::ItemReference> viaReferences;
                for (const auto& [reference, opening] : side.vias) {
                    viaBoxes.push_back(opening.box);
                    viaReferences.push_back(reference);
                }
                const geo::BoxTree<2, double> viaTree(viaBoxes);
                const Vector2d further{reach + widestMargin, reach + widestMargin};
                const auto openingsNear = [&](const board::ItemReference& reference, const geo::Box2d& box) {
                    for (const auto& entry : index.overlapping(side.mask, geo::Box2d{box.start - further, box.end + further})) {
                        if (opensMask(board, entry.reference) && !ofOneDrawing(board, reference, entry.reference)) {
                            side.openingPairs.push_back({reference, entry.reference});
                            side.maskItems.push_back(entry.reference.item);
                        }
                    }
                    // Outer copper naming the mask opens it where its copper is.
                    if (hasCopper) {
                        for (const auto& entry : index.overlapping(side.copper, geo::Box2d{box.start - further, box.end + further})) {
                            if (exposedMaskOf(board, entry.reference) == side.mask && !ofOneDrawing(board, reference, entry.reference)) {
                                side.openingPairs.push_back({reference, entry.reference});
                                side.maskItems.push_back(entry.reference.item);
                            }
                        }
                    }
                    (void)viaTree.anyOverlapping(geo::Box2d{box.start - margin, box.end + margin}, [&](std::size_t v) {
                        side.openingPairs.push_back({reference, viaReferences[v]});
                        return false;
                    });
                    for (const FilledZone& zone : maskZones) {
                        if (gapBetween(zone.box, box) <= reach) {
                            side.openingPairs.push_back({reference, zone.reference});
                            side.maskItems.push_back(zone.reference.item);
                        }
                    }
                };
                for (const auto& entry : silk) {
                    openingsNear(entry.reference, entry.box);
                }
                for (const auto& [reference, body] : side.tables) {
                    openingsNear(reference, body.box);
                }
            }

            // Silk against what is on its side's copper and technical layers, and on Edge.Cuts and
            // Margin, as it is drawn there: zones by their fills.
            // With no rule to compare them by, they are not compared.
            if (data.overlap && inputs.clearances.hasRule(ConstraintType::SilkscreenClearance)) {
                const std::string prefix = front ? "F." : "B.";
                std::vector<std::string> layers;
                if (std::ranges::find(stack, side.copper) != stack.end()) {
                    layers.push_back(side.copper);
                }
                for (const std::string& name : {prefix + "Adhes", prefix + "Paste", prefix + "CrtYd", prefix + "Fab", std::string("Edge.Cuts"), std::string("Margin")}) {
                    if (hasLayer(name)) {
                        layers.push_back(name);
                    }
                }
                for (const std::string& layer : layers) {
                    Target target{layer};
                    const std::vector<FilledZone> zones = filledZonesOn(inputs, layer);
                    const auto targetsNear = [&](const board::ItemReference& reference, const geo::Box2d& box) {
                        for (const auto& entry : index.overlapping(layer, geo::Box2d{box.start - margin, box.end + margin})) {
                            const CopperKind kind = copperKind(board, entry.reference);
                            if (kind != CopperKind::None && kind != CopperKind::Zone && !ofOneDrawing(board, reference, entry.reference)) {
                                target.pairs.push_back({reference, entry.reference});
                                target.items.push_back(entry.reference.item);
                            }
                        }
                        for (const FilledZone& zone : zones) {
                            if (gapBetween(zone.box, box) <= reach) {
                                target.pairs.push_back({reference, zone.reference});
                                target.items.push_back(zone.reference.item);
                            }
                        }
                    };
                    for (const auto& entry : silk) {
                        targetsNear(entry.reference, entry.box);
                    }
                    for (const auto& [reference, body] : side.tables) {
                        targetsNear(reference, body.box);
                    }
                    if (!target.pairs.empty()) {
                        std::ranges::sort(target.items);
                        target.items.erase(std::ranges::unique(target.items).begin(), target.items.end());
                        side.targets.push_back(std::move(target));
                    }
                }
            }

            // Silk against the edge, along each shape's edges.
            if (data.edge) {
                std::map<board::ItemReference, std::vector<std::size_t>> near;
                for (std::size_t s = 0; s < data.edgeShapes.size(); ++s) {
                    for (const geo::Box2d& box : data.edgeShapes[s].boxes) {
                        for (const auto& entry : index.overlapping(side.silk, geo::Box2d{box.start - margin, box.end + margin})) {
                            if (isSilk(entry)) {
                                auto& shapes = near[entry.reference];
                                if (shapes.empty() || shapes.back() != s) {
                                    shapes.push_back(s);
                                }
                            }
                        }
                        for (const auto& [reference, body] : side.tables) {
                            if (gapBetween(body.box, box) <= reach) {
                                auto& shapes = near[reference];
                                if (shapes.empty() || shapes.back() != s) {
                                    shapes.push_back(s);
                                }
                            }
                        }
                    }
                }
                side.nearEdge.reserve(near.size());
                for (auto& [reference, shapes] : near) {
                    side.nearEdge.push_back({reference, std::move(shapes)});
                }
            }

            for (auto* items : {&side.silkItems, &side.maskItems}) {
                std::ranges::sort(*items);
                items->erase(std::ranges::unique(*items).begin(), items->end());
            }
            data.sides.push_back(std::move(side));
        }
    }

    SilkscreenChecks::~SilkscreenChecks() = default;

    std::size_t SilkscreenChecks::total() const noexcept {
        std::size_t out = 0;
        for (const Side& side : _data->sides) {
            out += side.silkPairs.size() + side.openingPairs.size() + side.nearEdge.size();
            for (const Target& target : side.targets) {
                out += target.pairs.size();
            }
        }
        return out;
    }

    bool SilkscreenChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        report.warnings.insert(report.warnings.end(), data.warnings.begin(), data.warnings.end());
        for (const Side& side : data.sides) {
            if (side.silkPairs.empty() && side.openingPairs.empty() && side.nearEdge.empty() && side.targets.empty()) {
                continue;
            }
            if (stopped(data.inputs)) {
                return false;
            }
            const DrcInputs& inputs = data.inputs;
            const DrcScope* scope = inputs.scope;
            const auto pairWork = [&](RuleWork work, const std::string& on, const std::vector<Pair>& pairs, const std::string& other) {
                const auto keyOf = [&pairs](std::size_t k) { return WorkKey{pairs[k].a, pairs[k].b}; };
                return KeptWork(inputs, work, on, pairs.size(), keyOf, [&](std::size_t k) { return scope->was(pairs[k].a, side.silk, pairs[k].b, other); });
            };
            KeptWork silkWork = pairWork(RuleWork::Silkscreen, side.silk, side.silkPairs, side.silk);
            KeptWork openingWork = pairWork(RuleWork::SilkscreenOpening, side.silk, side.openingPairs, side.mask);
            // Which of the edge's shapes is nearest is a matter of them all.
            KeptWork edgeWork(inputs, RuleWork::SilkscreenEdge, side.silk, side.nearEdge.size(), [&](std::size_t k) { return WorkKey{side.nearEdge[k].silk, side.nearEdge[k].silk}; },
                              [&](std::size_t k) {
                                  return scope->edgeStands() ? scope->was(side.nearEdge[k].silk, side.silk, side.nearEdge[k].silk, side.silk) : std::nullopt;
                              });
            std::vector<KeptWork> targetWork;
            targetWork.reserve(side.targets.size());
            for (const Target& target : side.targets) {
                targetWork.push_back(pairWork(RuleWork::SilkscreenTarget, side.silk + " " + target.layer, target.pairs, target.layer));
            }
            // What the entries that do not stand are of.
            std::vector<std::size_t> silkItems = side.silkItems;
            std::vector<std::size_t> maskItems = side.maskItems;
            const auto tidy = [](std::vector<std::size_t>& items) {
                std::ranges::sort(items);
                items.erase(std::ranges::unique(items).begin(), items.end());
            };
            if (scope) {
                silkItems.clear();
                maskItems.clear();
                for (std::size_t k = 0; k < side.silkPairs.size(); ++k) {
                    if (!silkWork.stands(k)) {
                        silkItems.push_back(side.silkPairs[k].a.item);
                        silkItems.push_back(side.silkPairs[k].b.item);
                    }
                }
                for (std::size_t k = 0; k < side.openingPairs.size(); ++k) {
                    if (!openingWork.stands(k)) {
                        silkItems.push_back(side.openingPairs[k].a.item);
                        if (!side.vias.contains(side.openingPairs[k].b)) {
                            maskItems.push_back(side.openingPairs[k].b.item);
                        }
                    }
                }
                for (std::size_t k = 0; k < side.nearEdge.size(); ++k) {
                    if (!edgeWork.stands(k)) {
                        silkItems.push_back(side.nearEdge[k].silk.item);
                    }
                }
                for (std::size_t t = 0; t < side.targets.size(); ++t) {
                    for (std::size_t k = 0; k < side.targets[t].pairs.size(); ++k) {
                        if (!targetWork[t].stands(k)) {
                            silkItems.push_back(side.targets[t].pairs[k].a.item);
                        }
                    }
                }
                tidy(silkItems);
                tidy(maskItems);
            }
            const LayerCopper silk = copperOn(inputs, side.silk, silkItems, report.warnings);
            const std::map<board::ItemReference, LayerItem> openings = side.openingPairs.empty() ? std::map<board::ItemReference, LayerItem>{} : data.openingsOn(side, maskItems, report.warnings);
            if (!inBatches(
                    data.inputs, report, silkWork,
                    [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareWith(Check::SilkscreenOverlap, side, side.silkPairs[k], silk, nullptr, side.silk, found); },
                    advanced) ||
                !inBatches(
                    data.inputs, report, openingWork,
                    [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareOpening(side, side.openingPairs[k], silk, openings, found); }, advanced) ||
                !inBatches(
                    data.inputs, report, edgeWork, [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareEdge(side, side.nearEdge[k], silk, found); },
                    advanced)) {
                return false;
            }
            for (std::size_t t = 0; t < side.targets.size(); ++t) {
                const Target& target = side.targets[t];
                if (stopped(data.inputs)) {
                    return false;
                }
                std::vector<std::size_t> items = target.items;
                if (scope) {
                    items.clear();
                    for (std::size_t k = 0; k < target.pairs.size(); ++k) {
                        if (!targetWork[t].stands(k)) {
                            items.push_back(target.pairs[k].b.item);
                        }
                    }
                    tidy(items);
                }
                const LayerCopper drawn = copperOn(data.inputs, target.layer, items, report.warnings);
                if (!inBatches(
                        data.inputs, report, targetWork[t],
                        [&](std::size_t k, std::vector<drc::Violation>& found) { data.compareTarget(side, target, target.pairs[k], silk, drawn, found); }, advanced)) {
                    return false;
                }
            }
        }
        return true;
    }

}  // namespace qicad::detail
