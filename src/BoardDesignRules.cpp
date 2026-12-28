/// @file
/// Checking a board's design rules: what a request and the DesignRules job share,
/// what its families of checks share, and comparing its copper.
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/BoardText.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad {

    namespace {

        using detail::copperKind;
        using detail::CopperKind;
        using detail::DrcInputs;
        using detail::fillOnLayer;
        using detail::finish;
        using detail::gapBetween;
        using detail::inContact;
        using detail::LayerCopper;
        using detail::LayerItem;
        using detail::leastOverlap;
        using detail::meeting;
        using detail::nanometre;
        using detail::Nearest;
        using detail::nearestBetween;
        using detail::netOf;
        using detail::onGrid;
        using detail::partAt;
        using detail::Participant;
        using detail::Reporting;
        using detail::reportingOf;
        using detail::sharedArea;
        using detail::stopped;
        using detail::stoppedError;
        using detail::uuidOf;
        using drc::Check;
        using geo::BRep2d;

        /// Points this much nearer than others are nearer, and not by rounding alone.
        constexpr double equallyNear = 1e-9;
        /// How many candidate pairs are compared at once by one thread.
        constexpr std::size_t pairsInBatch = 256;

        /// Whether `a` is to be preferred to `b`: by distance, equally near ones by
        /// the specification's fallback of the lexicographically least pair of points
        /// on the nanometre grid.
        bool nearer(const Nearest& a, const Nearest& b) {
            if (std::abs(a.distance - b.distance) > equallyNear) {
                return a.distance < b.distance;
            }
            const auto key = [](const Nearest& n) {
                return std::tuple{onGrid(n.first.x()), onGrid(n.first.y()), onGrid(n.second.x()), onGrid(n.second.y())};
            };
            return key(a) < key(b);
        }

        /// Whether a loop of `other` starts inside `holder`.
        bool holdsLoopOf(const LayerItem& holder, const LayerItem& other) {
            std::optional<BRep2d::Measure> own;
            for (const auto& loop : other.shape.loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                const Point2d start = BRep2d::startPoint(loop.edges.front());
                if (start.x() < holder.box.start.x() || start.x() > holder.box.end.x() || start.y() < holder.box.start.y() || start.y() > holder.box.end.y()) {
                    continue;
                }
                const BRep2d::Measure& measure = holder.measure ? *holder.measure : own ? *own : own.emplace(holder.shape);
                if (measure.windingAt(start) != 0) {
                    return true;
                }
            }
            return false;
        }

        /// The width of the `stroke` a table cell holds, if it holds one to speak of.  KiCad's own
        /// writer writes none, so a file having one has it kept among what a cell did not read.
        std::optional<double> cellStrokeWidth(const board::TableCell& cell) {
            for (const auto& kept : cell.extra) {
                const auto* form = qicad::getIf<Unrecognized>(&kept);
                if (!form || form->name() != "stroke" || !detail::nodeOf(*form).isList()) {
                    continue;
                }
                for (const auto& member : detail::nodeOf(*form).list().args) {
                    if (member.isList() && member.list().head == "width" && member.list().args.size() == 1 && member.list().args[0].isAtom()) {
                        double width = 0.0;
                        const std::string& text = member.list().args[0].atom().value;
                        if (std::from_chars(text.data(), text.data() + text.size(), width).ec == std::errc{} && width >= 0.0) {
                            return width;
                        }
                    }
                }
            }
            return std::nullopt;
        }

        /// The frame `cell` draws with its `stroke`, if it has one, placed by `frame`: its corner
        /// points, or the rectangle between its start and end in its own axes.  With no width,
        /// a nanometre wide, as that is still somewhere to be near.
        BRep2d cellFrame(const board::TableCell& cell, const Matrix3x3d& frame) {
            const auto width = cellStrokeWidth(cell);
            if (!width) {
                return {};
            }
            std::vector<Point2d> corners;
            for (const auto& element : cell.points) {
                if (const auto* point = qicad::getIf<Point2d>(&element)) {
                    corners.push_back(*point);
                }
            }
            if (corners.empty() && cell.end) {
                const geo::RigidTransform turn = cell.position();
                const auto inverse = turn.inverseMatrix();
                const Point2d near = geo::transformPoint(inverse, turn.position);
                const Point2d far = geo::transformPoint(inverse, *cell.end);
                for (const Point2d& corner : {near, Point2d{far.x(), near.y()}, far, Point2d{near.x(), far.y()}}) {
                    corners.push_back(geo::transformPoint(turn.matrix(), corner));
                }
            }
            if (corners.size() < 3) {
                return {};
            }
            BRep2d::Loop loop;
            for (std::size_t k = 0; k < corners.size(); ++k) {
                loop.edges.emplace_back(geo::Line2d{corners[k], corners[(k + 1) % corners.size()]});
            }
            return BRep2d{{std::move(loop)}}.transformed(frame).stroked(std::max(*width, nanometre));
        }

    }  // namespace

    namespace detail {

        Matrix3x3d zoneFrame(const Board& board, const board::ItemReference& reference, const board::ZoneItem& zone) {
            if (!reference.child) {
                return zone.position().matrix();
            }
            return detail::footprintFrame(qicad::get<board::FootprintInstanceItem>(board.items()[reference.item])) * zone.position().matrix();
        }

        BRep2d shapeWithin(const LayerItem& item, const geo::Box2d& box) {
            if (item.loopBoxes.empty()) {
                return item.shape;
            }
            BRep2d out;
            for (std::size_t i = 0; i < item.loopBoxes.size(); ++i) {
                if (gapBetween(item.loopBoxes[i], box) <= 0.0) {
                    out.loops.push_back(item.shape.loops[i]);
                }
            }
            return out;
        }

        CopperKind copperKind(const Board& board, const board::ItemReference& reference) {
            const auto of = [](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem>) {
                    return CopperKind::Track;
                } else if constexpr (std::is_same_v<T, board::ViaItem> || std::is_same_v<T, board::PadItem>) {
                    return CopperKind::Land;
                } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                    return ruleArea(value) ? CopperKind::None : CopperKind::Zone;
                } else if constexpr (std::is_same_v<T, board::ShapeItem> || std::is_same_v<T, board::BarcodeItem>) {
                    return CopperKind::Graphic;
                } else if constexpr (std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem> || std::is_same_v<T, board::FootprintText> ||
                                     std::is_same_v<T, board::FootprintProperty> || std::is_same_v<T, board::DimensionItem> ||
                                     std::is_same_v<T, board::TableItem>) {
                    return CopperKind::Text;
                } else {
                    return CopperKind::None;
                }
            };
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::visit(of, item);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : CopperKind::None;
        }

        const board::TableItem* tableAt(const Board& board, const board::ItemReference& reference) {
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::getIf<board::TableItem>(&item);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint ? qicad::getIf<board::TableItem>(&footprint->footprint.items[*reference.child]) : nullptr;
        }

        Uuid uuidOf(const Board& board, const board::ItemReference& reference) {
            if (reference.cell) {
                const auto* table = tableAt(board, reference);
                return table ? table->cells[*reference.cell].uuid().value_or(Uuid{}) : Uuid{};
            }
            const auto of = [](const auto& value) {
                if constexpr (requires { value.uuid(); }) {
                    return value.uuid().value_or(Uuid{});
                } else if constexpr (requires { value.uuid; }) {
                    return value.uuid.value_or(Uuid{});
                } else if constexpr (requires { value.attributes.uuid; }) {
                    return value.attributes.uuid.value_or(Uuid{});
                } else {
                    return Uuid{};
                }
            };
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::visit(of, item);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : Uuid{};
        }

        std::string netOf(const Board& board, const board::ItemReference& reference) {
            const auto of = [](const auto& value) -> std::string {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, board::ZoneItem>) {
                    const auto net = value.effectiveNet();
                    return net ? net->name : std::string();
                } else if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem> || std::is_same_v<T, board::ViaItem> ||
                                     std::is_same_v<T, board::PadItem> || std::is_same_v<T, board::ShapeItem>) {
                    return value.net ? value.net->name : std::string();
                } else {
                    return {};
                }
            };
            const board::Item& item = board.items()[reference.item];
            if (!reference.child) {
                return qicad::visit(of, item);
            }
            return qicad::visit(of, qicad::get<board::FootprintInstanceItem>(item).footprint.items[*reference.child]);
        }

        std::vector<FilledZone> filledZonesOn(const DrcInputs& inputs, const std::string& layer) {
            std::vector<FilledZone> out;
            const Board& board = inputs.board;
            for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
                if (detail::ruleArea(*zone)) {
                    continue;
                }
                const board::ItemReference reference{zone.itemIndex(), zone.childIndex()};
                const auto* fill = inputs.fills.find(board.itemIds()[zone.itemIndex()], zone.childIndex());
                if (!fill) {
                    continue;
                }
                std::optional<geo::Box2d> box;
                const Matrix3x3d frame = zoneFrame(board, reference, *zone);
                for (const auto& polygon : fill->polygons) {
                    if (polygon.shape.loops.empty() || !fillOnLayer(polygon, *zone, layer)) {
                        continue;
                    }
                    const geo::Box2d placed = polygon.shape.boundingBox().transformed(frame).boundingBox();
                    box = box ? geo::Box2d{Point2d{std::min(box->start.x(), placed.start.x()), std::min(box->start.y(), placed.start.y())},
                                           Point2d{std::max(box->end.x(), placed.end.x()), std::max(box->end.y(), placed.end.y())}}
                              : placed;
                }
                if (box) {
                    const auto net = zone->effectiveNet();
                    out.push_back({reference, net ? net->name : std::string(), *box});
                }
            }
            return out;
        }

        LayerCopper copperOn(const DrcInputs& inputs, const std::string& layer, const std::vector<std::size_t>& needed, std::vector<Error>& warnings) {
            const Board& board = inputs.board;
            std::vector<Result<std::vector<board::CopperShape>>> parts(needed.size());
            detail::threadPool().forEach(needed.size(), [&](std::size_t k) {
                const std::size_t i = needed[k];
                parts[k] = BoardAccess::shapesOn(board, inputs.shown.of(board.itemIds()[i], board.items()[i]), layer, inputs.environment, inputs.fills);
            });

            LayerCopper out;
            for (std::size_t k = 0; k < needed.size(); ++k) {
                if (!parts[k]) {
                    warnings.push_back(
                        {parts[k].error().code, "item " + std::to_string(needed[k]) + "'s copper on " + drc::layerName(layer, board) +
                                                    " could not be found, so was not compared: " + parts[k].error().message});
                    continue;
                }
                for (auto& part : *parts[k]) {
                    const board::ItemReference reference{needed[k], part.child};
                    const CopperKind kind = copperKind(board, reference);
                    if (kind == CopperKind::None || part.shape.loops.empty()) {
                        continue;
                    }
                    LayerItem& item = out[reference];
                    item.kind = kind;
                    item.box = part.shape.boundingBox();
                    for (const auto& loop : part.shape.loops) {
                        item.edges += loop.edges.size();
                    }
                    item.shape = std::move(part.shape);
                    if (item.edges >= manyEdges) {
                        item.measure.emplace(item.shape);
                        item.loopBoxes.reserve(item.shape.loops.size());
                        for (const auto& loop : item.shape.loops) {
                            item.loopBoxes.push_back(loop.boundingBox());
                        }
                    }
                }
            }
            return out;
        }

        LayerCopper tableBodiesOn(const DrcInputs& inputs, const std::string& layer, std::vector<Error>& warnings) {
            LayerCopper out;
            const Board& board = inputs.board;
            if (std::ranges::find(board.layers(), layer, &board::LayerDefinition::name) == board.layers().end()) {
                return out;
            }
            const auto add = [&](const board::ItemReference& reference, BRep2d shape) {
                if (shape.loops.empty()) {
                    return;
                }
                LayerItem& item = out[reference];
                item.kind = CopperKind::Text;
                item.box = shape.boundingBox();
                for (const auto& loop : shape.loops) {
                    item.edges += loop.edges.size();
                }
                item.shape = std::move(shape);
                if (item.edges >= manyEdges) {
                    item.measure.emplace(item.shape);
                }
            };
            const auto addTable = [&](std::size_t i, std::optional<std::size_t> child, const board::Item& shown) {
                // The table drawn as `alter` leaves it, its cells emptied but for `cell`.
                const auto drawn = [&](std::optional<std::size_t> cell, const auto& alter) {
                    board::Item copy = shown;
                    auto* table = child ? qicad::getIf<board::TableItem>(&qicad::getIf<board::FootprintInstanceItem>(&copy)->footprint.items[*child]) : qicad::getIf<board::TableItem>(&copy);
                    for (std::size_t k = 0; k < table->cells.size(); ++k) {
                        if (k != cell) {
                            table->cells[k].text.text.clear();
                            table->cells[k].knockout = false;
                        }
                    }
                    alter(*table);
                    BRep2d shape;
                    auto parts = BoardAccess::shapesOn(board, copy, layer, inputs.environment, inputs.fills);
                    if (!parts) {
                        warnings.push_back({parts.error().code, "a table on " + drc::layerName(layer, board) + " could not be drawn, so was not compared: " + parts.error().message});
                        return shape;
                    }
                    for (auto& part : *parts) {
                        if (part.child == child) {
                            shape = std::move(part.shape);
                        }
                    }
                    return shape;
                };
                const auto withBorder = [](board::TableItem& table, std::optional<double> width) {
                    TableBorder border = table.border.value_or(TableBorder{});
                    border.external = width.has_value();
                    border.header = false;
                    if (width) {
                        Stroke stroke;
                        stroke.width = *width;
                        stroke.type = StrokeType::Solid;
                        border.stroke = stroke;
                    }
                    table.border = border;
                    TableSeparators separators = table.separators.value_or(TableSeparators{});
                    separators.rows = false;
                    separators.cols = false;
                    table.separators = separators;
                };
                // Its outer rectangle is what a hairline border alone goes round the middle of.
                constexpr double hairline = 1e-3;
                const BRep2d framed = drawn(std::nullopt, [&](board::TableItem& table) { withBorder(table, hairline); });
                const auto outer = std::ranges::max_element(framed.loops, {}, [](const BRep2d::Loop& loop) { return std::abs(loop.signedArea()); });
                std::vector<BRep2d> whole{drawn(std::nullopt, [](board::TableItem&) {})};
                if (outer != framed.loops.end()) {
                    whole.push_back(BRep2d{{*outer}}.expanded(-hairline / 2.0));
                }
                add({i, child}, joinedShapes(std::move(whole)));
                const auto* table = child ? qicad::getIf<board::TableItem>(&qicad::get<board::FootprintInstanceItem>(shown).footprint.items[*child]) : qicad::getIf<board::TableItem>(&shown);
                const Matrix3x3d placed = child ? footprintFrame(qicad::get<board::FootprintInstanceItem>(shown)) : Matrix3x3d::identity();
                for (std::size_t k = 0; k < table->cells.size(); ++k) {
                    std::vector<BRep2d> parts{drawn(k, [&](board::TableItem& alone) { withBorder(alone, std::nullopt); })};
                    if (BRep2d frame = cellFrame(table->cells[k], placed); !frame.loops.empty()) {
                        parts.push_back(std::move(frame));
                    }
                    add({i, child, k}, joinedShapes(std::move(parts)));
                }
            };
            for (std::size_t i = 0; i < board.items().size(); ++i) {
                const board::Item& shown = inputs.shown.of(board.itemIds()[i], board.items()[i]);
                if (const auto* table = qicad::getIf<board::TableItem>(&shown)) {
                    if (table->layer == layer) {
                        addTable(i, std::nullopt, shown);
                    }
                } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&shown)) {
                    const auto& children = footprint->footprint.items;
                    for (std::size_t c = 0; c < children.size(); ++c) {
                        if (const auto* child = qicad::getIf<board::TableItem>(&children[c]); child && child->layer == layer) {
                            addTable(i, c, shown);
                        }
                    }
                }
            }
            return out;
        }

        std::optional<Nearest> nearestBetween(const LayerItem& first, const LayerItem& second, double within) {
            const bool firstHeld = first.edges >= second.edges;
            const LayerItem& held = firstHeld ? first : second;
            const LayerItem& other = firstHeld ? second : first;
            std::optional<BRep2d::Measure> own;
            const BRep2d::Measure& measure = held.measure ? *held.measure : own.emplace(held.shape);
            std::optional<Nearest> best;
            measure.forEachApproach(other.shape, within, [&](const BRep2d::Approach& approach) {
                const Nearest candidate =
                    firstHeld ? Nearest{approach.here, approach.there, approach.distance} : Nearest{approach.there, approach.here, approach.distance};
                if (candidate.distance <= within && (!best || nearer(candidate, *best))) {
                    best = candidate;
                }
            });
            return best;
        }

        bool inContact(const LayerItem& first, const LayerItem& second, const std::optional<Nearest>& nearest) {
            return (nearest && nearest->distance <= meeting) || holdsLoopOf(first, second) || holdsLoopOf(second, first);
        }

        std::optional<BRep2d> sharedArea(const LayerItem& first, const LayerItem& second) {
            BRep2d shared = shapeWithin(first, second.box).intersected(shapeWithin(second, first.box));
            return std::abs(shared.signedArea()) < leastOverlap ? std::nullopt : std::optional(std::move(shared));
        }

        std::optional<BRep2d> overlapOf(const LayerItem& first, const LayerItem& second) {
            if (gapBetween(first.box, second.box) > 0.0 || !inContact(first, second, nearestBetween(first, second, meeting))) {
                return std::nullopt;
            }
            return sharedArea(first, second);
        }

        bool touching(const LayerItem& first, const LayerItem& second) {
            return gapBetween(first.box, second.box) <= meeting && inContact(first, second, nearestBetween(first, second, meeting));
        }

        bool hasHole(const BRep2d& land) {
            const bool forward = land.signedArea() >= 0.0;
            return std::ranges::any_of(land.loops, [&](const BRep2d::Loop& loop) { return (loop.signedArea() >= 0.0) != forward; });
        }

        BRep2d solidLand(const BRep2d& land) {
            const bool forward = land.signedArea() >= 0.0;
            BRep2d out;
            for (const auto& loop : land.loops) {
                if ((loop.signedArea() >= 0.0) == forward) {
                    out.loops.push_back(loop);
                }
            }
            return out;
        }

        bool fillOnLayer(const board::FilledPolygon& fill, const board::ZoneItem& zone, const std::string& layer) {
            return fill.layer.empty() ? zone.layers.size() == 1 && zone.layers.front() == layer : fill.layer == layer;
        }

        bool landHolds(const LayerItem& land, const Point2d& point) {
            return land.shape.windingAt(point) != 0 || land.shape.distanceTo(point) <= meeting;
        }

        bool graphicAgainstFill(const LayerCopper& copper, const board::ItemReference& fixture, const board::ItemReference& other) {
            const auto fixed = copper.find(fixture);
            const auto moved = copper.find(other);
            return fixture.child && fixed != copper.end() && moved != copper.end() && fixed->second.kind == CopperKind::Graphic && moved->second.kind == CopperKind::Zone;
        }

        std::vector<const LayerItem*> landsAllowing(const DrcInputs& inputs, const LayerCopper& copper, const board::ItemReference& fixture, const board::ItemReference& other) {
            std::vector<const LayerItem*> out;
            if (!fixture.child) {
                return out;
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&inputs.board.items()[fixture.item]);
            const std::string net = netOf(inputs.board, other);
            if (!footprint || net.empty()) {
                return out;
            }
            const auto fixed = copper.find(fixture);
            const auto& children = footprint->footprint.items;
            const auto* pad = qicad::getIf<board::PadItem>(&children[*fixture.child]);
            if (fixed == copper.end() || (!pad && fixed->second.kind != CopperKind::Graphic)) {
                return out;
            }
            const auto take = [&](std::size_t child) {
                if (const auto land = copper.find(board::ItemReference{fixture.item, child}); land != copper.end() && std::ranges::find(out, &land->second) == out.end()) {
                    out.push_back(&land->second);
                }
            };
            const auto onNet = [&](const board::PadItem& member) {
                return member.net && member.net->name == net;
            };
            const bool againstFill = graphicAgainstFill(copper, fixture, other);
            const board::Item& otherItem = inputs.board.items()[other.item];
            const bool routed = !other.child && (qicad::holdsAlternative<board::SegmentItem>(otherItem) || qicad::holdsAlternative<board::TrackArcItem>(otherItem) ||
                                                 qicad::holdsAlternative<board::ViaItem>(otherItem));
            if (!againstFill && !routed) {
                return out;
            }
            if (againstFill) {
                for (std::size_t c = 0; c < children.size(); ++c) {
                    if (const auto* member = qicad::getIf<board::PadItem>(&children[c]); member && onNet(*member)) {
                        take(c);
                    }
                }
            }
            for (const auto& group : netTieGroups(*footprint)) {
                if (pad && std::ranges::find(group, pad->number) == group.end()) {
                    continue;
                }
                std::vector<std::pair<std::size_t, const board::PadItem*>> members;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    if (const auto* member = qicad::getIf<board::PadItem>(&children[c]); member && std::ranges::find(group, member->number) != group.end()) {
                        members.emplace_back(c, member);
                    }
                }
                if (std::ranges::none_of(members, [&](const auto& member) { return onNet(*member.second); })) {
                    continue;
                }
                for (const auto& [child, member] : members) {
                    if (againstFill || onNet(*member)) {
                        take(child);
                    }
                }
            }
            return out;
        }

        drc::ItemPart partAt(const DrcInputs& inputs, const std::string& layer, const board::ItemReference& reference, const Point2d& point) {
            const board::ZoneItem* zone = nullptr;
            const board::Item& item = inputs.board.items()[reference.item];
            if (!reference.child) {
                zone = qicad::getIf<board::ZoneItem>(&item);
            } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                zone = qicad::getIf<board::ZoneItem>(&footprint->footprint.items[*reference.child]);
            }
            const auto* fill = zone ? inputs.fills.find(inputs.board.itemIds()[reference.item], reference.child) : nullptr;
            if (!fill) {
                return drc::WholeItem{};
            }
            std::vector<std::size_t> onLayer;
            for (std::size_t i = 0; i < fill->polygons.size(); ++i) {
                if (fillOnLayer(fill->polygons[i], *zone, layer)) {
                    onLayer.push_back(i);
                }
            }
            if (onLayer.size() == 1) {
                return drc::FillPart{onLayer.front()};
            }
            const Matrix3x3d frame = zoneFrame(inputs.board, reference, *zone);
            std::optional<std::size_t> best;
            double bestDistance = 0.0;
            for (const std::size_t i : onLayer) {
                const BRep2d placed = detail::placedShape(detail::filledPart(fill->polygons[i]), frame);
                if (placed.windingAt(point) != 0) {
                    return drc::FillPart{i};
                }
                const double distance = placed.distanceTo(point);
                if (!best || distance < bestDistance) {
                    best = i;
                    bestDistance = distance;
                }
            }
            return best ? drc::ItemPart{drc::FillPart{*best}} : drc::ItemPart{drc::WholeItem{}};
        }

        drc::Marker markerOf(Check check, const Point2d& point, std::span<const Uuid> items) {
            // These markers persist no layer, and an item with no UUID is left out.
            drc::Marker out{*drc::markerType(check), onGrid(point.x()), onGrid(point.y()), {}, std::nullopt};
            for (const Uuid& uuid : items) {
                if (!nilUuid(uuid.str()) && out.items.size() < 4) {
                    out.items.push_back(uuid);
                }
            }
            return out;
        }

        drc::Violation pairViolation(const Board& board, Check check, Severity severity, const Participant& first, const Participant& second, const Point2d& point,
                                     const std::optional<std::string>& layer) {
            drc::Violation out;
            out.check = check;
            out.severity = severity;
            out.items = {
                {first.reference, first.uuid, first.part, netOf(board, first.reference)}, {second.reference, second.uuid, second.part, netOf(board, second.reference)}};
            out.locations = {{0, first.point, layer, std::nullopt}, {1, second.point, layer, std::nullopt}};
            const std::array uuids{first.uuid, second.uuid};
            out.marker = markerOf(check, point, uuids);
            return out;
        }

        drc::Violation itemViolation(const Board& board, Check check, Severity severity, const Participant& item) {
            drc::Violation out;
            out.check = check;
            out.severity = severity;
            out.items = {{item.reference, item.uuid, item.part, netOf(board, item.reference)}};
            out.locations = {{0, item.point, std::nullopt, std::nullopt}};
            const std::array uuids{item.uuid};
            out.marker = markerOf(check, item.point, uuids);
            return out;
        }

        Reporting reportingOf(const DrcInputs& inputs, Check check, const std::optional<customRules::Severity>& rule) {
            Reporting out{inputs.rules.checks.at(check), false};
            if (rule) {
                switch (*rule) {
                    case customRules::Severity::Error:
                        out.severity = Severity::Error;
                        break;
                    case customRules::Severity::Warning:
                        out.severity = Severity::Warning;
                        break;
                    case customRules::Severity::Ignore:
                        out.severity = Severity::Ignore;
                        break;
                    case customRules::Severity::Exclusion:
                        out.excluded = true;
                        break;
                }
            }
            return out;
        }

        namespace {

            /// What the item at `reference` shows as it is drawn, if it is text.
            std::string shownTextAt(const DrcInputs& inputs, const board::ItemReference& reference) {
                const auto of = [&](const auto& value) -> std::string {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem>) {
                        return value.text.text;
                    } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                        return value.attributes.text.text;
                    } else if constexpr (std::is_same_v<T, board::TableItem>) {
                        return reference.cell ? value.cells[*reference.cell].text.text : std::string();
                    } else {
                        return {};
                    }
                };
                const board::Item& item = inputs.shown.of(inputs.board.itemIds()[reference.item], inputs.board.items()[reference.item]);
                if (!reference.child) {
                    return qicad::visit(of, item);
                }
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : std::string();
            }

        }  // namespace

        void finish(const DrcInputs& inputs, drc::Violation violation, bool excluded, std::vector<drc::Violation>& found) {
            for (auto& item : violation.items) {
                item.text = shownTextAt(inputs, item.reference);
            }
            // What has no marker has no identity an exclusion could name.
            const auto& exclusions = inputs.rules.exclusions;
            const auto match = std::ranges::find_if(exclusions, [&](const drc::Exclusion& exclusion) { return violation.marker && drc::matches(exclusion, *violation.marker); });
            violation.exclusion = match != exclusions.end() ? std::optional(*match) : excluded ? drc::exclusion(violation) : std::nullopt;
            found.push_back(std::move(violation));
        }

        bool stopped(const DrcInputs& inputs) {
            return inputs.stop && inputs.stop->load(std::memory_order_relaxed);
        }

        Error stoppedError() {
            return {ErrorCode::DocumentChanged, "the check was no longer wanted"};
        }

        bool inBatches(const DrcInputs& inputs, drc::Report& report, std::size_t count, const std::function<void(std::size_t, std::vector<drc::Violation>&)>& visit,
                       const Advanced& advanced) {
            const std::size_t batchesAtOnce = std::max<std::size_t>(threadPool().workers(), 1) * 4;
            for (std::size_t next = 0; next < count;) {
                if (stopped(inputs)) {
                    return false;
                }
                const std::size_t batches = std::min(batchesAtOnce, (count - next + pairsInBatch - 1) / pairsInBatch);
                std::vector<std::vector<drc::Violation>> found(batches);
                threadPool().forEach(batches, [&, start = next](std::size_t batch) {
                    const std::size_t from = start + batch * pairsInBatch;
                    const std::size_t to = std::min(from + pairsInBatch, count);
                    for (std::size_t k = from; k < to; ++k) {
                        visit(k, found[batch]);
                    }
                });
                for (auto& some : found) {
                    report.violations.insert(std::make_move_iterator(some.begin()), std::make_move_iterator(some.end()));
                }
                const std::size_t done = std::min(batches * pairsInBatch, count - next);
                next += done;
                advanced(done);
            }
            return true;
        }

        drc::RequirementSource sourceOf(const board::Clearance& clearance) {
            using Kind = drc::RequirementSource::Kind;
            switch (clearance.source) {
                case board::ClearanceSource::Zone:
                    return {Kind::Zone, {}};
                case board::ClearanceSource::NetClass:
                    return {Kind::NetClass, clearance.rule};
                case board::ClearanceSource::Pad:
                    return {Kind::Pad, {}};
                case board::ClearanceSource::Footprint:
                    return {Kind::Footprint, {}};
                case board::ClearanceSource::Rule:
                    return {Kind::Rule, clearance.rule};
                case board::ClearanceSource::Board:
                    return {Kind::Project, {}};
                case board::ClearanceSource::NetTie:
                    return {Kind::NetTie, {}};
                case board::ClearanceSource::None:
                    break;
            }
            return {Kind::BuiltIn, {}};
        }

        void selectNetClassRule(const DrcInputs& inputs, drc::Violation& violation, const std::string& net, std::string_view setting) {
            if (!violation.measurement || net.empty()) {
                return;
            }
            const drc::RequirementSource::Kind kind = violation.measurement->source.kind;
            if (kind != drc::RequirementSource::Kind::Project && kind != drc::RequirementSource::Kind::BuiltIn) {
                return;
            }
            const EffectiveNetClass effective = effectiveNetClass(inputs.rules.fallbacks.netSettings, NetName{net});
            if (const auto from = effective.from.find(setting); from != effective.from.end()) {
                violation.measurement->rule = drc::RequirementSource{drc::RequirementSource::Kind::NetClass, from->second};
            }
        }

    }  // namespace detail

    namespace {

        /// Two items to compare.
        struct Candidate {
            board::ItemReference a;
            board::ItemReference b;
        };

        /// The pairs of items on `layer` that may be `reach` or closer, and whose
        /// nets are such that it could matter: neither on one net, nor with none
        /// between them.  Those with a zone are found by where its fill is, and only
        /// they take in text.
        std::vector<Candidate> candidatesOn(const DrcInputs& inputs, const std::string& layer, double reach) {
            std::vector<Candidate> out;
            const board::SpatialIndex& index = inputs.index;
            const auto takesPart = [&](const board::SpatialIndex::Entry& entry) {
                const CopperKind kind = copperKind(inputs.board, entry.reference);
                return kind == CopperKind::Track || kind == CopperKind::Land || kind == CopperKind::Graphic;
            };
            const auto faces = [&](const board::SpatialIndex::Entry& entry) {
                const CopperKind kind = copperKind(inputs.board, entry.reference);
                return kind != CopperKind::None && kind != CopperKind::Zone;
            };
            index.forEachPair(layer, reach, [&](const board::SpatialIndex::Entry& a, const board::SpatialIndex::Entry& b) {
                if (a.net != b.net && takesPart(a) && takesPart(b)) {
                    out.push_back({a.reference, b.reference});
                }
            });
            const Vector2d margin{reach, reach};
            const std::vector<detail::FilledZone> zones = detail::filledZonesOn(inputs, layer);
            for (std::size_t i = 0; i < zones.size(); ++i) {
                const detail::FilledZone& zone = zones[i];
                for (const auto& entry : index.overlapping(layer, geo::Box2d{zone.box.start - margin, zone.box.end + margin})) {
                    if (index.netName(entry.net) != zone.net && faces(entry)) {
                        out.push_back({zone.reference, entry.reference});
                    }
                }
                for (std::size_t j = i + 1; j < zones.size(); ++j) {
                    if (zones[j].net != zone.net && gapBetween(zone.box, zones[j].box) <= reach) {
                        out.push_back({zone.reference, zones[j].reference});
                    }
                }
            }
            return out;
        }

        /// The centre line of a track or routed arc, as a shape to measure.
        std::optional<BRep2d> centreLine(const Board& board, const board::ItemReference& reference) {
            const auto line = [](const auto& edge, const Matrix3x3d& frame) {
                BRep2d out;
                out.loops.push_back({{BRep2d::Edge{edge}}});
                return out.transformed(frame);
            };
            const board::Item& item = board.items()[reference.item];
            if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                return line(geo::Line2d{Point2d{}, Point2d{segment->end}}, segment->position().matrix());
            }
            if (const auto* arc = qicad::getIf<board::TrackArcItem>(&item)) {
                return line(arc->arc, arc->position().matrix());
            }
            return std::nullopt;
        }

        /// Where the centre lines of two tracks first meet, in the order of x and
        /// then y; none if they do not.
        std::optional<Point2d> centreLinesMeet(const Board& board, const board::ItemReference& first, const board::ItemReference& second) {
            const auto a = centreLine(board, first);
            const auto b = centreLine(board, second);
            if (!a || !b) {
                return std::nullopt;
            }
            const BRep2d::Measure measure(*a);
            std::optional<Point2d> out;
            measure.forEachApproach(*b, meeting, [&](const BRep2d::Approach& approach) {
                if (approach.distance <= meeting &&
                    (!out || std::pair{onGrid(approach.here.x()), onGrid(approach.here.y())} < std::pair{onGrid(out->x()), onGrid(out->y())})) {
                    out = approach.here;
                }
            });
            return out;
        }

        /// Compares the items of candidate pairs on one layer.
        class CopperCheck {
        public:
            CopperCheck(const DrcInputs& inputs, const std::string& layer, const LayerCopper& copper) : _inputs(inputs), _layer(layer), _copper(copper) {}

            /// Adds what `pair` breaks, if anything, to `found`.
            void compare(const Candidate& pair, std::vector<drc::Violation>& found) const {
                const auto a = _copper.find(pair.a);
                const auto b = _copper.find(pair.b);
                if (a == _copper.end() || b == _copper.end()) {
                    return;
                }
                const auto clearance = _inputs.clearances.clearance(pair.a, pair.b, _layer);
                // A net tie is what lets its items meet, and a negative clearance what
                // lets them overlap.
                if (!clearance || clearance->source == board::ClearanceSource::NetTie || clearance->value < 0.0) {
                    return;
                }
                const double required = runs(Check::Clearance) ? clearance->value : 0.0;
                const double gap = gapBetween(a->second.box, b->second.box);
                if (gap > 0.0 && gap >= required) {
                    return;
                }
                // The marker's order: UUIDs ascending, or failing that, as on the board.
                Uuid firstUuid = uuidOf(_inputs.board, pair.a);
                Uuid secondUuid = uuidOf(_inputs.board, pair.b);
                board::ItemReference first = pair.a;
                board::ItemReference second = pair.b;
                const LayerItem* firstItem = &a->second;
                const LayerItem* secondItem = &b->second;
                if (std::tie(firstUuid, first) > std::tie(secondUuid, second)) {
                    std::swap(firstUuid, secondUuid);
                    std::swap(first, second);
                    std::swap(firstItem, secondItem);
                }
                const double tested = required > 0.0 ? required - _inputs.rules.clearanceEpsilon : 0.0;
                const std::optional<Nearest> nearest = nearestBetween(*firstItem, *secondItem, std::max(required, meeting));
                if (inContact(*firstItem, *secondItem, nearest)) {
                    std::optional<BRep2d> overlap = sharedArea(*firstItem, *secondItem);
                    if (!overlap && !nearest) {
                        return;
                    }
                    // What a land permits is no offence, but what is left of it is.
                    std::vector<const LayerItem*> lands = landsAllowing(first, second);
                    const std::vector<const LayerItem*> others = landsAllowing(second, first);
                    lands.insert(lands.end(), others.begin(), others.end());
                    if (overlap && !lands.empty()) {
                        for (const LayerItem* land : lands) {
                            *overlap = overlap->subtracted(land->shape);
                        }
                        if (std::abs(overlap->signedArea()) < leastOverlap) {
                            return;
                        }
                    } else if (!overlap && std::ranges::any_of(lands, [&](const LayerItem* land) { return detail::landHolds(*land, nearest->first); })) {
                        return;
                    }
                    // On the grid if it can be.  A sliver thinner than the grid has no
                    // such point, so has its least corner.  Boundaries that only touch
                    // have the nearest points.
                    const auto least = overlap ? overlap->leastGridPoint(nanometre) : std::nullopt;
                    const Point2d point = least ? *least : overlap ? overlap->boundingBox().start : nearest->first;
                    const Participant one{first, firstUuid, point};
                    const Participant other{second, secondUuid, point};
                    const std::string firstNet = netOf(_inputs.board, first);
                    const std::string secondNet = netOf(_inputs.board, second);
                    // Contact of two defined nets is a short; a netless item only ever
                    // has a clearance result.
                    if (!firstNet.empty() && !secondNet.empty() && (runs(Check::TracksCrossing) || runs(Check::ShortingItems))) {
                        const auto crossing = firstItem->kind == CopperKind::Track && secondItem->kind == CopperKind::Track && runs(Check::TracksCrossing)
                                                  ? centreLinesMeet(_inputs.board, first, second)
                                                  : std::nullopt;
                        if (crossing) {
                            drc::Violation violation = pairViolation(Check::TracksCrossing, severityOf(Check::TracksCrossing), one, other, *crossing);
                            violation.locations = {drc::Location{std::nullopt, *crossing, _layer, std::move(overlap)}};
                            finish(_inputs, std::move(violation), false, found);
                            return;
                        }
                        if (runs(Check::ShortingItems)) {
                            drc::Violation violation = pairViolation(Check::ShortingItems, severityOf(Check::ShortingItems), one, other, point);
                            violation.locations = {drc::Location{std::nullopt, point, _layer, std::move(overlap)}};
                            violation.detail = drc::NetMismatch{firstNet, secondNet};
                            finish(_inputs, std::move(violation), false, found);
                            return;
                        }
                    }
                    if (tested > 0.0) {
                        foundClearance({point, point, 0.0}, *clearance, one, other, found);
                    }
                    return;
                }
                if (nearest && nearest->distance < tested && !nearMissAllowed(first, nearest->first, second, nearest->second) &&
                    !nearMissAllowed(second, nearest->second, first, nearest->first)) {
                    foundClearance(*nearest, *clearance, {first, firstUuid, nearest->first}, {second, secondUuid, nearest->second}, found);
                }
            }

        private:
            [[nodiscard]] bool runs(Check check) const { return _inputs.rules.checks.contains(check); }

            [[nodiscard]] Severity severityOf(Check check) const { return _inputs.rules.checks.at(check); }

            [[nodiscard]] std::vector<const LayerItem*> landsAllowing(const board::ItemReference& fixture, const board::ItemReference& other) const {
                return detail::landsAllowing(_inputs, _copper, fixture, other);
            }

            /// Whether a near miss between `fixture` and `other` is within a land allowing
            /// them to meet: measured on a graphic against a fill, or else on what comes
            /// to the footprint.  A near miss outside those lands is an ordinary violation.
            [[nodiscard]] bool nearMissAllowed(const board::ItemReference& fixture, const Point2d& onFixture, const board::ItemReference& other,
                                               const Point2d& onOther) const {
                const Point2d& at = detail::graphicAgainstFill(_copper, fixture, other) ? onFixture : onOther;
                const auto lands = landsAllowing(fixture, other);
                return std::ranges::any_of(lands, [&](const LayerItem* land) { return detail::landHolds(*land, at); });
            }

            /// A violation between two items, its marker's point `point`.
            [[nodiscard]] drc::Violation pairViolation(Check check, Severity severity, Participant first, Participant second, const Point2d& point) const {
                first.part = partAt(_inputs, _layer, first.reference, first.point);
                second.part = partAt(_inputs, _layer, second.reference, second.point);
                return detail::pairViolation(_inputs.board, check, severity, first, second, point, _layer);
            }

            void foundClearance(const Nearest& nearest, const board::Clearance& clearance, const Participant& first, const Participant& second,
                                std::vector<drc::Violation>& found) const {
                // A rule's severity decides for it; else the check's.
                const Reporting reporting = reportingOf(_inputs, Check::Clearance, clearance.severity);
                drc::Violation violation = pairViolation(Check::Clearance, reporting.severity, first, second, nearest.first);
                violation.measurement = drc::Measurement{nearest.distance, clearance.value, false, drc::Unit::Millimetres, detail::sourceOf(clearance)};
                finish(_inputs, std::move(violation), reporting.excluded, found);
            }

            const DrcInputs& _inputs;
            const std::string& _layer;
            const LayerCopper& _copper;
        };

        /// The pairs to compare on one copper layer.
        struct LayerPairs {
            std::string layer;
            std::vector<Candidate> pairs;
            detail::KeptWork work;
        };

        /// What a request reads, all its own: the board, the project and the rules
        /// copied, and no board or schematic cache shared.
        struct OwnRequest {
            std::shared_ptr<const Board> board;
            std::shared_ptr<const board::ZoneFills> fills;
            std::shared_ptr<const Project> project;
            std::shared_ptr<const drc::RuleSet> rules;
            Environment environment;
        };

        OwnRequest ownRequest(const Board& board, drc::RuleSet rules, std::optional<Environment> environment) {
            auto project = environment && environment->project ? std::make_shared<const Project>(*environment->project) : nullptr;
            Environment copied = environment ? std::move(*environment) : Environment{};
            copied.project = project.get();
            copied.board = nullptr;
            copied.schematicCache = SchematicCache::emptyLike(copied.schematicCache);
            return {
                detail::BoardAccess::copyForJob(board), detail::BoardAccess::latestFills(board), std::move(project),
                std::make_shared<const drc::RuleSet>(std::move(rules)), std::move(copied)};
        }

        Result<drc::Report> checkOwn(const OwnRequest& request, const drc::ProgressCallback& progress) {
            try {
                const Board& board = *request.board;
                const Environment& environment = request.environment;
                const drc::RuleSet& rules = *request.rules;
                const detail::ShownText shown = detail::shownText(board, environment, nullptr, nullptr);
                const board::SpatialIndex index(nullptr, board, environment, shown);
                const ClearanceResolver clearances(board, environment, rules.fallbacks, rules.customRules ? &*rules.customRules : nullptr);
                return detail::checkBoard(
                    {board, environment, rules, clearances, shown, index, *request.fills, drc::MeasuredFills::Latest, nullptr, progress ? &progress : nullptr});
            } catch (const std::exception& e) {
                return std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
            }
        }

    }  // namespace

    Result<drc::Report> detail::checkBoard(const DrcInputs& inputs) {
        drc::Report report;
        report.measured = inputs.measured;
        report.job = std::make_shared<const DrcJob>(DrcJob{BoardAccess::revision(inputs.board), inputs.fills});
        report.warnings = inputs.rules.warnings;
        const auto& resolverWarnings = inputs.clearances.warnings();
        report.warnings.insert(report.warnings.end(), resolverWarnings.begin(), resolverWarnings.end());

        const auto runs = [&](Check check) {
            return inputs.rules.checks.contains(check);
        };
        const bool comparesCopper = runs(Check::Clearance) || runs(Check::ShortingItems) || runs(Check::TracksCrossing);
        for (const auto& [check, severity] : inputs.rules.checks) {
            if (check != Check::Clearance && check != Check::ShortingItems && check != Check::TracksCrossing && !HoleChecks::covers(check) && !EdgeChecks::covers(check) &&
                !PhysicalChecks::covers(check) && !ItemChecks::covers(check) && !ConnectivityChecks::covers(check) && !CourtyardChecks::covers(check) &&
                !SilkscreenChecks::covers(check) && !StandaloneChecks::covers(check) && !MaskChecks::covers(check) && !LengthChecks::covers(check) && !SliverChecks::covers(check)) {
                report.skipped.insert({check, LengthChecks::unavailability(check).value_or(drc::Unavailability::NotImplemented)});
            }
        }
        const auto tell = [&](std::size_t checked, std::size_t total) {
            if (inputs.progress) {
                (*inputs.progress)(drc::Progress{checked, total, report});
            }
        };

        // Everything to compare is found first, so that how much there is is known.
        const std::vector<std::string> stack = copperStack(inputs.board);
        std::vector<LayerPairs> layers(stack.size());
        const double reach = runs(Check::Clearance) ? std::max(inputs.clearances.largestClearance(), 0.0) : 0.0;
        threadPool().forEach(stack.size(), [&](std::size_t i) {
            layers[i].layer = stack[i];
            if (comparesCopper) {
                layers[i].pairs = candidatesOn(inputs, stack[i], reach);
                layers[i].work = KeptWork(inputs, RuleWork::Copper, stack[i], layers[i].pairs.size(), [&pairs = layers[i].pairs](std::size_t k) { return WorkKey{pairs[k].a, pairs[k].b}; });
            }
        });
        const HoleChecks holes(inputs, stack);
        const EdgeChecks edges(inputs, stack);
        const PhysicalChecks physical(inputs, stack);
        const ItemChecks single(inputs, stack);
        const ConnectivityChecks connectivity(inputs, stack);
        const CourtyardChecks courtyards(inputs, stack);
        const SilkscreenChecks silkscreen(inputs, stack);
        const StandaloneChecks standalone(inputs, stack);
        const MaskChecks mask(inputs, stack);
        const LengthChecks lengths(inputs, stack);
        const SliverChecks slivers(inputs, stack);
        std::size_t total = holes.total() + edges.total() + physical.total() + single.total() + connectivity.total() + courtyards.total() + silkscreen.total() +
                            standalone.total() + mask.total() + lengths.total() + slivers.total();
        for (const auto& layer : layers) {
            total += layer.pairs.size();
        }
        tell(0, total);
        std::size_t checked = 0;
        const Advanced advanced = [&](std::size_t done) {
            checked += done;
            tell(checked, total);
        };

        // Then a layer at a time, as its copper is only needed while it is being
        // checked, what is to be compared shared among the threads a batch at a time.
        for (std::size_t l = 0; l < layers.size(); ++l) {
            auto& [layer, pairs, work] = layers[l];
            std::vector<std::size_t> items = holes.itemsOn(l);
            for (const std::vector<std::size_t>& others : {edges.itemsOn(l), physical.itemsOn(l), single.itemsOn(l), connectivity.itemsOn(l), lengths.itemsOn(l), slivers.itemsOn(l)}) {
                items.insert(items.end(), others.begin(), others.end());
            }
            items.reserve(items.size() + pairs.size() * 2);
            for (std::size_t k = 0; k < pairs.size(); ++k) {
                if (!work.stands(k)) {
                    items.push_back(pairs[k].a.item);
                    items.push_back(pairs[k].b.item);
                }
            }
            // Clearances that stand are joined with new ones, by the copper of both.
            work.standingItems(inputs, [](const drc::Violation& violation) { return violation.check == Check::Clearance; }, items);
            std::ranges::sort(items);
            items.erase(std::ranges::unique(items).begin(), items.end());
            if (items.empty() && !connectivity.worksOn(l) && !inputs.scope) {
                continue;
            }
            if (stopped(inputs)) {
                return std::unexpected(stoppedError());
            }
            const LayerCopper copper = copperOn(inputs, layer, items, report.warnings);
            const CopperCheck check(inputs, layer, copper);
            const auto compare = [&candidates = pairs, &check](std::size_t k, std::vector<drc::Violation>& found) { check.compare(candidates[k], found); };
            // What comparing copper finds is gathered for the layer, so that clearances along runs
            // of track can be joined into one for each stretch.
            drc::Report copperFound;
            const bool compared = inBatches(inputs, copperFound, work, compare, advanced);
            if (compared) {
                std::vector<drc::Violation> found = std::move(copperFound.violations).extract();
                joinClearanceStretches(inputs, layer, copper, found);
                report.violations.insert(std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
            }
            if (!compared || !holes.compareOn(l, copper, report, advanced) ||
                !edges.compareOn(l, copper, report, advanced) || !physical.compareOn(l, copper, report, advanced) || !single.compareOn(l, copper, report, advanced) ||
                !connectivity.compareOn(l, copper, report, advanced) || !lengths.compareOn(l, copper, report, advanced)) {
                return std::unexpected(stoppedError());
            }
            slivers.collectOn(l, copper);
        }
        if (!holes.checkRest(report, advanced) || !edges.checkRest(report, advanced) || !physical.checkRest(report, advanced) || !single.checkRest(report, advanced) ||
            !connectivity.checkRest(report, advanced) || !courtyards.checkRest(report, advanced) || !silkscreen.checkRest(report, advanced) ||
            !standalone.checkRest(report, advanced) || !mask.checkRest(report, advanced) || !lengths.checkRest(report, advanced) ||
            !slivers.checkRest(report, advanced)) {
            return std::unexpected(stoppedError());
        }
        withoutRepeats(report);
        return report;
    }

    Result<detail::CheckedRules> detail::JobTraits<board::JobKind::DesignRules>::run(const JobRun<CheckedRules>& job, const BoardSnapshot& snapshot, const ShownText& shown,
                                                                                     const board::SpatialIndex& index, const BoardClearances& clearances,
                                                                                     const FilledZones& filled) {
        const Environment& environment = snapshot.inputs->environment;
        drc::RuleSet rules = snapshot.board->designRules(environment, snapshot.inputs->rules.get());
        rules.kicadQuirks = snapshot.inputs->kicadQuirks;
        const std::size_t warnedAnyway = rules.warnings.size() + clearances.resolver.warnings().size();
        const auto check = [&](const DrcScope* scope) -> Result<CheckedRules> {
            auto state = std::make_shared<DrcState>(DrcState{snapshot.board, shown, index, filled.fills, {}});
            auto report = checkBoard(
                {*snapshot.board, environment, rules, clearances.resolver, shown, index, filled.fills, drc::MeasuredFills::Authoritative, job.stop, nullptr, scope, state.get()});
            if (!report) {
                return std::unexpected(report.error());
            }
            // What could not be drawn or measured is only told of when it is tried, so a check with
            // any of that to tell is not built on.
            if (report->warnings.size() != warnedAnyway) {
                state.reset();
            }
            return CheckedRules{std::make_shared<const drc::Report>(std::move(*report)), std::move(state), scope != nullptr};
        };
        // Only what was made under these inputs can be built on.
        if (job.previous && job.previous->state && job.previousTag && job.previousTag->inputs == job.tag.inputs) {
            const DrcInputs now{*snapshot.board, environment, rules, clearances.resolver, shown, index, filled.fills, drc::MeasuredFills::Authoritative, job.stop, nullptr};
            if (const auto scope = DrcScope::between(*job.previous->state, now)) {
                auto checked = check(scope.get());
                if (!checked || checked->state) {
                    return checked;
                }
            }
        }
        return check(nullptr);
    }

    drc::RuleSet Board::designRules(const Environment& environment, const CustomRules* rules) const {
        drc::RuleSet out;
        for (const Check check : drc::allChecks()) {
            out.checks.emplace(check, drc::defaultSeverity(check));
        }
        if (rules) {
            out.customRules.emplace(*rules);
        }
        out.fallbacks = detail::fallbacksOf(environment.project);
        const Project* project = environment.project;
        if (!project || !project->boardSettings() || !project->boardSettings()->designSettings) {
            return out;
        }
        const auto& settings = *project->boardSettings()->designSettings;
        if (settings.ruleSeverities) {
            // Aliases first, so that a check's own key wins over them.  The physical
            // clearances have none: they follow their electrical checks, below.
            for (const bool aliases : {true, false}) {
                for (const auto& [identifier, severity] : *settings.ruleSeverities) {
                    const auto check = drc::check(identifier);
                    if (check && *check != Check::PhysicalClearance && *check != Check::PhysicalHoleClearance &&
                        (drc::to_string(*check) != identifier) == aliases) {
                        out.checks[*check] = severity;
                    }
                }
            }
            out.checks[Check::PhysicalClearance] = out.checks.at(Check::Clearance);
            out.checks[Check::PhysicalHoleClearance] = out.checks.at(Check::HoleClearance);
        }
        if (settings.drcExclusions && settings.drcExclusions->is_array()) {
            for (const auto& entry : *settings.drcExclusions) {
                if (auto exclusion = drc::decodeExclusion(entry)) {
                    out.exclusions.push_back(std::move(*exclusion));
                } else {
                    out.warnings.push_back({ErrorCode::InvalidValue, "a DRC exclusion has no marker that can be read, so is not applied: " + entry.dump()});
                }
            }
        }
        return out;
    }

    void Board::checkDesignRules(drc::RuleSet rules, std::optional<Environment> environment, drc::Completion completion, drc::ProgressCallback progress) const {
        detail::threadPool().submit([request = ownRequest(*this, std::move(rules), std::move(environment)), completion = std::move(completion),
                                     progress = std::move(progress)] { completion(checkOwn(request, progress)); });
    }

    Result<drc::Report> Board::checkDesignRulesAndWait(drc::RuleSet rules, std::optional<Environment> environment, drc::ProgressCallback progress) const {
        return checkOwn(ownRequest(*this, std::move(rules), std::move(environment)), progress);
    }

    Result<drc::Report> Board::checkDesignRulesAndWait(const Environment& environment, const CustomRules* rules, drc::ProgressCallback progress) const {
        return checkDesignRulesAndWait(designRules(environment, rules), environment, std::move(progress));
    }

    void Board::checkDesignRules(const Environment& environment, const CustomRules* rules, drc::Completion completion, drc::ProgressCallback progress) const {
        checkDesignRules(designRules(environment, rules), environment, std::move(completion), std::move(progress));
    }

    bool Board::isCurrent(const drc::Report& report) const {
        return report.job && report.job->revision == revision() && report.job->fills == zoneFills();
    }

    std::shared_ptr<const drc::Report> Board::designRuleReport() const noexcept {
        if (!jobCurrent(board::JobKind::DesignRules)) {
            return nullptr;
        }
        const auto& held = _jobs.get()->engine.slot<board::JobKind::DesignRules>();
        return held.error || !held.value ? nullptr : held.value->report;
    }

}  // namespace qicad
