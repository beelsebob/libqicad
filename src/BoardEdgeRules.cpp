/// @file
/// Checking a board's edge: whether its outline is one, how near copper comes to it and to
/// what is drawn on Margin, what lies wholly outside it, and text placed on it.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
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
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// The specification's `edge_clearance` where nothing else gives one.
        constexpr double builtInEdgeClearance = 0.5;
        /// The project's limit that asks for half the widest Edge.Cuts stroke.
        constexpr double strokeBasedLimit = -0.01;
        /// Copper this much nearer than other copper is nearer, and not by rounding alone.
        constexpr double equallyNear = 1e-9;
        const std::string edgeLayer = "Edge.Cuts";
        const std::string marginLayer = "Margin";

        /// A graphic that copper keeps clear of.
        struct Obstacle {
            board::ItemReference reference;
            Uuid uuid;
            LayerItem shape;
            /// Whether what it encloses is part of it: a filled shape, or what Margin's
            /// stroke draws.  An Edge.Cuts shape not filled is only its centre line.
            bool solid = false;
            /// Where anything near it must be: each edge's box, as the shape's own may span
            /// the whole board, or that shape's own if all it encloses counts.
            std::vector<geo::Box2d> boxes;
        };

        /// An item with copper on a layer, and the obstacles near enough to compare it with.
        struct ItemNearEdge {
            board::ItemReference reference;
            std::vector<std::size_t> obstacles;
        };

        /// What has been seen of an item for `copper_outside_board`, over the layers so far.
        struct SeenOutside {
            bool onBoard = false;
            std::size_t layers = 0;
            std::size_t firstLayer = 0;
        };

        /// What looking at an item on a layer says of it for `copper_outside_board`.
        enum class Whereabouts : char {
            Unknown,
            OnBoard,
            Outside,
        };

        /// Whether the item at `reference` is left out of comparing copper with the edge: a
        /// connector or castellated pad.
        bool leftOut(const Board& board, const board::ItemReference& reference) {
            if (!reference.child) {
                return false;
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&board.items()[reference.item]);
            const auto* pad = footprint ? qicad::getIf<board::PadItem>(&footprint->footprint.items[*reference.child]) : nullptr;
            return pad && (pad->type == board::PadType::Connect || pad->property == board::PadProperty::Castellated);
        }

        /// Whether what is at `reference` is copper as the edge sees it, other than a zone's
        /// outline, whose fill is looked at instead.
        bool facesEdge(const Board& board, const board::ItemReference& reference) {
            const CopperKind kind = copperKind(board, reference);
            return (kind == CopperKind::Track || kind == CopperKind::Land || kind == CopperKind::Graphic || kind == CopperKind::Text) && !leftOut(board, reference);
        }

        geo::Box2d boxOfEdge(const BRep2d::Edge& edge) {
            return std::visit([](const auto& e) { return geo::Box2d{e.boundingBox()}; }, edge);
        }

        int windingOf(const LayerItem& item, const Point2d& point) {
            return item.measure ? item.measure->windingAt(point) : item.shape.windingAt(point);
        }

        bool inBox(const geo::Box2d& box, const Point2d& point) {
            return point.x() >= box.start.x() && point.x() <= box.end.x() && point.y() >= box.start.y() && point.y() <= box.end.y();
        }

        /// A start of one of `shape`'s loops inside `holder`, if there is one.  Where their
        /// boundaries do not meet, that loop is wholly inside.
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

        /// Where `value` is stored to be, in the frame of what holds it, if it says: none for an
        /// empty table, as its position is the origin wherever it is held.
        template <class T>
        std::optional<Point2d> storedPosition(const T& value) {
            if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::ViaItem> || std::is_same_v<T, board::PadItem> || std::is_same_v<T, board::TextItem> ||
                          std::is_same_v<T, board::TextBoxItem> || std::is_same_v<T, board::BarcodeItem>) {
                return value.position().position;
            } else if constexpr (std::is_same_v<T, board::TrackArcItem>) {
                return geo::transformPoint(value.position().matrix(), value.arc.center);
            } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                return graphicPosition(value);
            } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                return value.position.position;
            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                for (const auto& point : value.points) {
                    if (const auto* at = std::get_if<Point2d>(&point)) {
                        return *at;
                    }
                }
                return std::nullopt;
            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                return value.cells.empty() ? std::nullopt : std::optional(value.cells.front().position().position);
            } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                return value.position().position;
            } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                for (const auto& polygon : value.polygons) {
                    for (const auto& loop : polygon.shape.loops) {
                        if (!loop.edges.empty()) {
                            return geo::transformPoint(value.position().matrix(), BRep2d::startPoint(loop.edges.front()));
                        }
                    }
                }
                return std::nullopt;
            } else {
                return std::nullopt;
            }
        }

        /// The middle of the box around all a board's items are, the origin if it has none.
        Point2d boardCentre(const board::SpatialIndex& index) {
            std::optional<geo::Box2d> around;
            for (const auto& layer : index.layers()) {
                for (const auto& entry : index.entries(layer)) {
                    if (std::isnan(entry.box.start.x())) {
                        continue;
                    }
                    around = around ? geo::Box2d{Point2d{std::min(around->start.x(), entry.box.start.x()), std::min(around->start.y(), entry.box.start.y())},
                                                 Point2d{std::max(around->end.x(), entry.box.end.x()), std::max(around->end.y(), entry.box.end.y())}}
                                    : entry.box;
                }
            }
            return around ? Point2d{(around->start.x() + around->end.x()) / 2.0, (around->start.y() + around->end.y()) / 2.0} : Point2d{};
        }

        /// Whether `value` is text or something like it assigned to Edge.Cuts, showing or not.
        template <class T>
        bool textOnEdge(const T& value) {
            if constexpr (std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem> || std::is_same_v<T, board::BarcodeItem>) {
                return value.layer() == edgeLayer;
            } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                return value.attributes.layer == edgeLayer;
            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                return value.layer == edgeLayer;
            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                return value.layer == edgeLayer;
            } else {
                return false;
            }
        }

    }  // namespace

    Point2d positionOn(const Board& board, const board::ItemReference& reference) {
        const auto of = [](const auto& value) { return storedPosition(value); };
        const board::Item& item = board.items()[reference.item];
        const auto* footprint = reference.child ? qicad::getIf<board::FootprintInstanceItem>(&item) : nullptr;
        std::optional<Point2d> at;
        if (reference.cell) {
            at = tableAt(board, reference)->cells[*reference.cell].position().position;
        } else if (footprint) {
            at = qicad::visit(of, footprint->footprint.items[*reference.child]);
        } else if (!reference.child) {
            at = qicad::visit(of, item);
        }
        if (!at) {
            return {};
        }
        return footprint ? geo::transformPoint(footprintFrame(*footprint), *at) : *at;
    }

    std::optional<LayerItem> drillOn(const DrcInputs& inputs, const std::vector<std::string>& stack, const board::ItemReference& reference, const std::string& layer) {
        const board::Item& top = inputs.board.items()[reference.item];
        if (reference.child) {
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            const auto* pad = footprint ? qicad::getIf<board::PadItem>(&footprint->footprint.items[*reference.child]) : nullptr;
            if (!pad || pad->type != board::PadType::ThroughHole) {
                return std::nullopt;
            }
        } else if (!qicad::holdsAlternative<board::ViaItem>(top)) {
            return std::nullopt;
        }
        for (auto& [child, shape] : drilledHoles(top, layer, stack)) {
            if (child == reference.child) {
                return holeItem(std::move(shape));
            }
        }
        return std::nullopt;
    }

    /// What the checks hold while they run.
    struct EdgeChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;

        bool clearance = false;
        bool outside = false;
        /// Edge.Cuts shapes, in the order boardOutline() was given them, and then what is
        /// drawn on Margin.  Reserved once, as a shape's Measure points into it.
        std::vector<Obstacle> obstacles;
        std::vector<OutlineFault> faults;
        /// The region the outline encloses, with a Measure; empty unless it is valid.
        LayerItem region;
        /// `edge_clearance` where no rule gives one.
        Requirement fallback;
        /// By position in the stack: the items to look at there, and the bodies of its tables.
        std::vector<std::vector<ItemNearEdge>> onLayer;
        std::vector<KeptWork> layerWork;
        std::vector<LayerCopper> tableBodies;
        /// What is known so far of the items that may be outside.
        std::map<board::ItemReference, SeenOutside> seenOutside;
        /// What has been found so far, by item, obstacle and place, as a land on another
        /// layer may find the same again.
        std::map<std::tuple<board::ItemReference, board::ItemReference, std::int64_t, std::int64_t>, drc::Violation> findings;
        std::vector<Error> warnings;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// Whether `item` has nothing in common with the board, a touch being something.
        [[nodiscard]] bool whollyOutside(const LayerItem& item) const {
            if (const std::optional<Nearest> nearest = nearestBetween(item, region, meeting); nearest && nearest->distance <= meeting) {
                return false;
            }
            // Their boundaries apart, it is inside the board, around all of it or apart.
            return windingOf(region, BRep2d::startPoint(item.shape.loops.front().edges.front())) == 0 && !loopWithin(item, region.shape);
        }

        /// How close `obstacle` and `item` come, the obstacle's point first, if within
        /// `within`; 0 if they meet, or one holds a loop of the other.
        [[nodiscard]] static std::optional<Nearest> approachOf(const Obstacle& obstacle, const LayerItem& item, double within) {
            const std::optional<Nearest> nearest = nearestBetween(obstacle.shape, item, std::max(within, meeting));
            if (nearest && nearest->distance <= meeting) {
                return Nearest{nearest->first, nearest->second, 0.0};
            }
            if (const auto held = loopWithin(item, obstacle.shape.shape)) {
                return Nearest{*held, *held, 0.0};
            }
            if (obstacle.solid) {
                if (const auto held = loopWithin(obstacle.shape, item.shape)) {
                    return Nearest{*held, *held, 0.0};
                }
            }
            return nearest;
        }

        /// What is on the layer at `position` of the stack of the item at `reference`.
        [[nodiscard]] const LayerItem* bodyOf(const board::ItemReference& reference, std::size_t position, const LayerCopper& copper) const {
            if (const auto ofTable = tableBodies[position].find(reference); ofTable != tableBodies[position].end()) {
                return &ofTable->second;
            }
            if (tableAt(inputs.board, reference)) {
                return nullptr;
            }
            const auto on = copper.find(reference);
            return on == copper.end() ? nullptr : &on->second;
        }

        /// Looks at the item `near` on the layer at `stackPosition` of the stack, adding the
        /// violation of its edge clearance there, if it has one: of the obstacle it comes
        /// nearest of those it is too near, and of those equally near, the least point and
        /// then UUID, which is the specification's fallback for what it has no order for.
        [[nodiscard]] Whereabouts compare(const ItemNearEdge& near, std::size_t stackPosition, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const std::string& layer = stack[stackPosition];
            const LayerItem* body = bodyOf(near.reference, stackPosition, copper);
            const std::optional<LayerItem> drill = body ? std::nullopt : drillOn(inputs, stack, near.reference, layer);
            if (!body && !drill) {
                return Whereabouts::Unknown;
            }
            const LayerItem& item = body ? *body : *drill;
            if (clearance) {
                const Obstacle* nearestObstacle = nullptr;
                Nearest closest;
                Requirement broken;
                for (const std::size_t at : near.obstacles) {
                    const Obstacle& obstacle = obstacles[at];
                    // Evaluated with no layer, whatever layer its copper is on.
                    const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::EdgeClearance, near.reference, obstacle.reference, std::string());
                    const Requirement requirement = bounds.min ? requirementOf(*bounds.min) : fallback;
                    if (requirement.value < 0.0) {
                        continue;
                    }
                    const double threshold = std::max(quantized(requirement.value) - inputs.rules.clearanceEpsilon, 0.0);
                    const std::optional<Nearest> apart = approachOf(obstacle, item, threshold);
                    // Even with nothing required, contact is a collision.
                    if (!apart || (apart->distance > meeting && apart->distance >= threshold - arithmeticNoise)) {
                        continue;
                    }
                    const auto rank = [](const Nearest& nearest, const Uuid& uuid) { return std::tuple{onGrid(nearest.first.x()), onGrid(nearest.first.y()), uuid}; };
                    if (!nearestObstacle || apart->distance < closest.distance - equallyNear ||
                        (apart->distance <= closest.distance + equallyNear && rank(*apart, obstacle.uuid) < rank(closest, nearestObstacle->uuid))) {
                        nearestObstacle = &obstacle;
                        closest = *apart;
                        broken = requirement;
                    }
                }
                if (nearestObstacle) {
                    const Reporting reporting = reportingOf(inputs, Check::CopperEdgeClearance, broken.severity);
                    const Participant ofObstacle{nearestObstacle->reference, nearestObstacle->uuid, closest.first, drc::WholeItem{}};
                    const Participant ofItem{near.reference, uuidOf(inputs.board, near.reference), closest.second, drill ? drc::ItemPart{drc::Hole{}} : partAt(inputs, layer, near.reference, closest.second)};
                    // The obstacle and then the item, as fixed roles.
                    drc::Violation violation = pairViolation(inputs.board, Check::CopperEdgeClearance, reporting.severity, ofObstacle, ofItem, closest.first, layer);
                    violation.measurement = drc::Measurement{closest.distance, broken.value, false, drc::Unit::Millimetres, broken.source};
                    finish(inputs, std::move(violation), reporting.excluded, found);
                }
            }
            if (!outside || copperKind(inputs.board, near.reference) == CopperKind::Zone) {
                return Whereabouts::Unknown;
            }
            return whollyOutside(item) ? Whereabouts::Outside : Whereabouts::OnBoard;
        }

        /// Reports each item with copper that all lay outside, once.
        void reportOutside(std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::CopperOutsideBoard, std::nullopt);
            for (const auto& [reference, seen] : seenOutside) {
                if (seen.onBoard) {
                    continue;
                }
                drc::Violation violation =
                    itemViolation(inputs.board, Check::CopperOutsideBoard, reporting.severity, {reference, uuidOf(inputs.board, reference), positionOn(inputs.board, reference), drc::WholeItem{}});
                // There is no one layer to name for what is on several.
                if (seen.layers == 1) {
                    violation.locations.front().layer = stack[seen.firstLayer];
                }
                finish(inputs, std::move(violation), reporting.excluded, found);
            }
        }

        /// Reports each thing wrong with the outline.  Its marker's items are ascending, as
        /// the specification's fallback says for a check whose native order is not to be had.
        /// A run that does not close names the shapes at its two loose ends, one shape twice
        /// where it is at both.
        void reportFaults(std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::InvalidOutline, std::nullopt);
            for (const OutlineFault& fault : faults) {
                const std::vector<std::size_t>& named = fault.ends.empty() ? fault.cuts : fault.ends;
                std::vector<const Obstacle*> shapes;
                shapes.reserve(named.size());
                for (const std::size_t cut : named) {
                    shapes.push_back(&obstacles[cut]);
                }
                std::ranges::sort(shapes, {}, [](const Obstacle* shape) { return std::tie(shape->uuid, shape->reference); });
                drc::Violation violation;
                violation.check = Check::InvalidOutline;
                violation.severity = reporting.severity;
                std::vector<Uuid> uuids;
                uuids.reserve(shapes.size());
                for (const Obstacle* shape : shapes) {
                    violation.items.push_back({shape->reference, shape->uuid, drc::WholeItem{}, netOf(inputs.board, shape->reference)});
                    uuids.push_back(shape->uuid);
                }
                for (const Point2d& point : fault.points) {
                    violation.locations.push_back({std::nullopt, point, edgeLayer, std::nullopt});
                }
                // With no shape to go by, the middle of the board, on no item.
                const Point2d marker = fault.cuts.empty() ? boardCentre(inputs.index) : fault.marker;
                if (violation.locations.empty()) {
                    violation.locations.push_back({std::nullopt, marker, edgeLayer, std::nullopt});
                }
                violation.marker = markerOf(Check::InvalidOutline, marker, uuids);
                violation.detail = drc::OutlineProblem{fault.condition};
                finish(inputs, std::move(violation), reporting.excluded, found);
            }
        }

        /// Reports what is assigned to Edge.Cuts that is text or like it.  Whether it shows
        /// makes no difference, so this goes by the items and not the index.
        void reportText(std::vector<drc::Violation>& found) const {
            const Reporting reporting = reportingOf(inputs, Check::TextOnEdgeCuts, std::nullopt);
            const auto report = [&](const board::ItemReference& reference) {
                drc::Violation violation =
                    itemViolation(inputs.board, Check::TextOnEdgeCuts, reporting.severity, {reference, uuidOf(inputs.board, reference), positionOn(inputs.board, reference), drc::WholeItem{}});
                violation.locations.front().layer = edgeLayer;
                finish(inputs, std::move(violation), reporting.excluded, found);
            };
            const auto isText = [](const auto& value) { return textOnEdge(value); };
            // A table and each of its cells are items of their own, a cell without a layer
            // of its own being on its table's.
            const auto reportCells = [&](const board::ItemReference& reference) {
                if (const auto* table = tableAt(inputs.board, reference)) {
                    for (std::size_t k = 0; k < table->cells.size(); ++k) {
                        if (table->cells[k].layer().empty() ? table->layer == edgeLayer : table->cells[k].layer() == edgeLayer) {
                            report({reference.item, reference.child, k});
                        }
                    }
                }
            };
            const auto& items = inputs.board.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&items[i])) {
                    const auto& children = footprint->footprint.items;
                    for (std::size_t c = 0; c < children.size(); ++c) {
                        if (qicad::visit(isText, children[c])) {
                            report({i, c});
                        }
                        reportCells({i, c});
                    }
                } else {
                    if (qicad::visit(isText, items[i])) {
                        report({i, std::nullopt});
                    }
                    reportCells({i, std::nullopt});
                }
            }
        }
    };

    bool EdgeChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::CopperEdgeClearance:
            case Check::CopperOutsideBoard:
            case Check::InvalidOutline:
            case Check::TextOnEdgeCuts:
                return true;
            default:
                return false;
        }
    }

    EdgeChecks::EdgeChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        data.onLayer.resize(stack.size());
        data.layerWork.resize(stack.size());
        data.tableBodies.resize(stack.size());
        data.clearance = data.runs(Check::CopperEdgeClearance);
        data.outside = data.runs(Check::CopperOutsideBoard);
        if (!data.clearance && !data.outside && !data.runs(Check::InvalidOutline)) {
            return;
        }
        const std::vector<EdgeCut> cuts = edgeCuts(board);
        BoardOutline outline = boardOutline(cuts);
        data.faults = std::move(outline.faults);
        // The specification has nothing compared with part of an outline.
        if (data.faults.empty() && !outline.region.loops.empty()) {
            data.region = holeItem(std::move(outline.region));
            data.region.measure.emplace(data.region.shape);
        }
        // No outline to speak of says nothing of what is outside it.
        data.outside = data.outside && !data.region.shape.loops.empty();

        // What is drawn on Margin, stroke and all, the graphics alone: a solid obstacle filled,
        // and any other not, whatever fill it has: hatch marks are no part of it.
        const auto graphicAt = [&](const board::ItemReference& reference) -> const board::ShapeItem* {
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::getIf<board::ShapeItem>(&item);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint ? qicad::getIf<board::ShapeItem>(&footprint->footprint.items[*reference.child]) : nullptr;
        };
        std::map<board::ItemReference, BRep2d> drawnOnMargin;
        if (std::ranges::find(board.layers(), marginLayer, &board::LayerDefinition::name) != board.layers().end()) {
            std::vector<std::size_t> items;
            for (const auto& entry : inputs.index.entries(marginLayer)) {
                if (graphicAt(entry.reference)) {
                    items.push_back(entry.reference.item);
                }
            }
            std::ranges::sort(items);
            items.erase(std::ranges::unique(items).begin(), items.end());
            const auto filledAsObstacle = [](board::ShapeItem& graphic) {
                if (graphic.layer() == marginLayer) {
                    board::Fill fill = graphic.fill.value_or(board::Fill{});
                    fill.type = solidObstacle(graphic) ? board::FillType::Solid : board::FillType::None;
                    graphic.fill = fill;
                }
            };
            for (const std::size_t i : items) {
                board::Item copy = inputs.shown.of(board.itemIds()[i], board.items()[i]);
                if (auto* graphic = qicad::getIf<board::ShapeItem>(&copy)) {
                    filledAsObstacle(*graphic);
                } else if (auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&copy)) {
                    for (auto& child : footprint->footprint.items) {
                        if (auto* childShape = qicad::getIf<board::ShapeItem>(&child)) {
                            filledAsObstacle(*childShape);
                        }
                    }
                }
                auto parts = BoardAccess::shapesOn(board, copy, marginLayer, inputs.environment, inputs.fills);
                if (!parts) {
                    data.warnings.push_back({parts.error().code, "item " + std::to_string(i) + " on " + drc::layerName(marginLayer, board) + " could not be drawn, so copper was not compared with it: " + parts.error().message});
                    continue;
                }
                for (auto& part : *parts) {
                    const board::ItemReference reference{i, part.child};
                    if (graphicAt(reference) && !part.shape.loops.empty()) {
                        drawnOnMargin.emplace(reference, std::move(part.shape));
                    }
                }
            }
        }

        const auto addBoxes = [](Obstacle& obstacle, bool filled) {
            if (filled) {
                obstacle.boxes.push_back(obstacle.shape.box);
                return;
            }
            for (const auto& loop : obstacle.shape.shape.loops) {
                for (const auto& edge : loop.edges) {
                    obstacle.boxes.push_back(boxOfEdge(edge));
                }
            }
        };
        double widestStroke = 0.0;
        data.obstacles.reserve(cuts.size() + drawnOnMargin.size());
        for (const EdgeCut& cut : cuts) {
            const board::ItemReference reference{cut.item, cut.child};
            widestStroke = std::max(widestStroke, cut.width);
            Obstacle& obstacle = data.obstacles.emplace_back();
            obstacle.reference = reference;
            obstacle.uuid = uuidOf(board, reference);
            obstacle.shape = holeItem(cut.edges);
            if (obstacle.shape.edges >= manyEdges) {
                obstacle.shape.measure.emplace(obstacle.shape.shape);
            }
            // Only what closes has an inside to fill.
            obstacle.solid = cut.filled && cut.edges.closed(1e-9);
            addBoxes(obstacle, obstacle.solid);
        }
        for (auto& [reference, drawn] : drawnOnMargin) {
            const board::ShapeItem* graphic = graphicAt(reference);
            if (!graphic) {
                continue;
            }
            Obstacle& obstacle = data.obstacles.emplace_back();
            obstacle.reference = reference;
            obstacle.uuid = uuidOf(board, reference);
            obstacle.shape = holeItem(std::move(drawn));
            if (obstacle.shape.edges >= manyEdges) {
                obstacle.shape.measure.emplace(obstacle.shape.shape);
            }
            obstacle.solid = true;
            addBoxes(obstacle, solidObstacle(*graphic));
        }

        const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
        if (const auto limit = limits.find("min_copper_edge_clearance"); limit == limits.end()) {
            data.fallback = {builtInEdgeClearance, {SourceKind::BuiltIn, {}}};
        } else if (std::abs(limit->second - strokeBasedLimit) < 1e-9) {
            data.fallback = {widestStroke / 2.0, {SourceKind::Project, {}}};
        } else {
            data.fallback = {limit->second, {SourceKind::Project, {}}};
        }

        // What to look at on each layer: all that comes near an obstacle, and for what is
        // outside, what does not reach one having one side only to be on.
        if (data.clearance || data.outside) {
            const double reach = data.clearance ? std::max({data.fallback.value, inputs.clearances.largestRuleValue(ConstraintType::EdgeClearance).value_or(0.0), 0.0}) : 0.0;
            const Vector2d margin{reach, reach};
            const board::SpatialIndex& index = inputs.index;
            const auto beyond = [&](const geo::Box2d& box) {
                return windingOf(data.region, Point2d{(box.start.x() + box.end.x()) / 2.0, (box.start.y() + box.end.y()) / 2.0}) == 0;
            };
            for (std::size_t l = 0; l < stack.size(); ++l) {
                data.tableBodies[l] = tableBodiesOn(inputs, stack[l], data.warnings);
            }
            // A table is measured by its parts, among the bodies apart.
            const auto fromIndex = [&](const board::ItemReference& reference) {
                return facesEdge(board, reference) && !tableAt(board, reference);
            };
            threadPool().forEach(stack.size(), [&](std::size_t l) {
                std::map<board::ItemReference, std::vector<std::size_t>> near;
                for (std::size_t o = 0; o < data.obstacles.size(); ++o) {
                    for (const geo::Box2d& box : data.obstacles[o].boxes) {
                        for (const auto& entry : index.overlapping(stack[l], geo::Box2d{box.start - margin, box.end + margin})) {
                            if (fromIndex(entry.reference)) {
                                auto& shapes = near[entry.reference];
                                if (shapes.empty() || shapes.back() != o) {
                                    shapes.push_back(o);
                                }
                            }
                        }
                    }
                }
                // A zone's fill need only be compared; it is not tested for being outside.
                if (data.clearance) {
                    for (const FilledZone& zone : filledZonesOn(inputs, stack[l])) {
                        for (std::size_t o = 0; o < data.obstacles.size(); ++o) {
                            if (!data.obstacles[o].boxes.empty() && gapBetween(zone.box, data.obstacles[o].shape.box) <= reach) {
                                near[zone.reference].push_back(o);
                            }
                        }
                    }
                }
                for (const auto& [reference, body] : data.tableBodies[l]) {
                    for (std::size_t o = 0; o < data.obstacles.size(); ++o) {
                        if (std::ranges::any_of(data.obstacles[o].boxes, [&](const geo::Box2d& box) { return gapBetween(body.box, box) <= reach; })) {
                            near[reference].push_back(o);
                        }
                    }
                }
                if (data.outside) {
                    for (const auto& entry : index.entries(stack[l])) {
                        if (fromIndex(entry.reference) && !near.contains(entry.reference) && beyond(entry.box)) {
                            near.try_emplace(entry.reference);
                        }
                    }
                    for (const auto& [reference, body] : data.tableBodies[l]) {
                        if (!near.contains(reference) && beyond(body.box)) {
                            near.try_emplace(reference);
                        }
                    }
                }
                auto& items = data.onLayer[l];
                items.reserve(near.size());
                for (auto& [reference, shapes] : near) {
                    items.push_back({reference, std::move(shapes)});
                }
                // Which obstacle is nearest is a matter of them all, and whether it is outside one of
                // the whole outline; and one item twice stands only if none of its fill has changed.
                const auto keyOf = [&items](std::size_t k) { return WorkKey{items[k].reference, items[k].reference}; };
                data.layerWork[l] = KeptWork(inputs, RuleWork::Edge, stack[l], items.size(), keyOf, [&, keyOf](std::size_t k) {
                    const WorkKey key = keyOf(k);
                    return inputs.scope->edgeStands() ? inputs.scope->was(key.a, stack[l], key.b, stack[l]) : std::nullopt;
                });
            });
        }
    }

    EdgeChecks::~EdgeChecks() = default;

    std::size_t EdgeChecks::total() const noexcept {
        std::size_t out = 0;
        for (const auto& items : _data->onLayer) {
            out += items.size();
        }
        return out;
    }

    std::vector<std::size_t> EdgeChecks::itemsOn(std::size_t layer) const {
        std::vector<std::size_t> out;
        out.reserve(_data->onLayer[layer].size());
        for (std::size_t k = 0; k < _data->onLayer[layer].size(); ++k) {
            if (!_data->layerWork[layer].stands(k)) {
                out.push_back(_data->onLayer[layer][k].reference.item);
            }
        }
        return out;
    }

    bool EdgeChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report&, const Advanced& advanced) const {
        Data& data = *_data;
        const auto& items = data.onLayer[layer];
        KeptWork& work = data.layerWork[layer];
        static_assert(static_cast<int>(Whereabouts::Unknown) == 0, "what is not noted is not known");
        drc::Report here;
        if (!inBatches(
                data.inputs, here, work,
                [&](std::size_t k, std::vector<drc::Violation>& found) { work.note(k, static_cast<std::int64_t>(data.compare(items[k], layer, copper, found))); }, advanced)) {
            return false;
        }
        for (std::size_t k = 0; k < items.size(); ++k) {
            const auto whereabouts = static_cast<Whereabouts>(work.value(k));
            if (whereabouts != Whereabouts::Unknown) {
                auto [seen, first] = data.seenOutside.try_emplace(items[k].reference);
                if (first) {
                    seen->second.firstLayer = layer;
                }
                seen->second.onBoard = seen->second.onBoard || whereabouts == Whereabouts::OnBoard;
                ++seen->second.layers;
            }
        }
        // The same item, obstacle and place are one finding: on the layer it comes nearest,
        // the first of those equally near.
        for (const drc::Violation& violation : here.violations) {
            const auto [known, first] = data.findings.try_emplace({violation.items[1].reference, violation.items[0].reference, violation.marker->xNanometres, violation.marker->yNanometres}, violation);
            if (!first && violation.measurement->measured < known->second.measurement->measured - equallyNear) {
                known->second = violation;
            }
        }
        return true;
    }

    bool EdgeChecks::checkRest(drc::Report& report, const Advanced&) const {
        const Data& data = *_data;
        report.warnings.insert(report.warnings.end(), data.warnings.begin(), data.warnings.end());
        std::vector<drc::Violation> found;
        found.reserve(data.findings.size());
        for (const auto& [where, violation] : data.findings) {
            found.push_back(violation);
        }
        if (data.outside) {
            data.reportOutside(found);
        }
        if (data.runs(Check::InvalidOutline)) {
            data.reportFaults(found);
        }
        if (data.runs(Check::TextOnEdgeCuts)) {
            data.reportText(found);
        }
        report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        return true;
    }

}  // namespace qicad::detail
