// Checking a board's design rules: what a request and the DesignRules job share,
// and comparing its copper.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/BoardText.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/ThreadPool.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/SpatialIndex.hpp"
#include "KiCad/Clearances.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/ZoneIterator.hpp"

namespace kicad {

    namespace {

        using detail::DrcInputs;
        using drc::Check;
        using geo::BRep2d;

        /// A nanometre, the board's grid, in millimetres.
        constexpr double nanometre = 1e-6;
        /// Boundaries this close meet: rounding alone keeps them apart.
        constexpr double meeting = 1e-7;
        /// Points this much nearer than others are nearer, and not by rounding alone.
        constexpr double equallyNear = 1e-9;
        /// Copper sharing less area than this has none to show, in square millimetres:
        /// rounding along a shared edge leaves less, a micrometre of overlap along
        /// ten more.
        constexpr double leastOverlap = 1e-8;
        /// How many candidate pairs are compared at once by one thread.
        constexpr std::size_t pairsInBatch = 256;
        /// How many edges make a shape worth keeping a Measure of.
        constexpr std::size_t manyEdges = 32;

        std::int64_t onGrid(double value) {
            return static_cast<std::int64_t>(std::llround(value / nanometre));
        }

        /// How an item takes part in comparing copper.
        enum class CopperKind {
            None,
            Track,
            /// A via or pad.
            Land,
            /// A copper shape or barcode.
            Graphic,
            /// Text, a text box, a dimension or a table: compared with fills alone.
            Text,
            Zone,
        };

        bool ruleArea(const board::ZoneItem& zone) {
            return zone.keepout.has_value() || (zone.placement && zone.placement->enabled);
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
                return kicad::visit(of, item);
            }
            const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint ? kicad::visit(of, footprint->footprint.items[*reference.child]) : CopperKind::None;
        }

        /// The UUID of an item, empty if it has none.
        Uuid uuidOf(const Board& board, const board::ItemReference& reference) {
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
                return kicad::visit(of, item);
            }
            const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
            return footprint ? kicad::visit(of, footprint->footprint.items[*reference.child]) : Uuid{};
        }

        /// How far apart two ordered boxes are, along the axis they are furthest
        /// apart on; less than zero if they overlap on both.
        double gapBetween(const geo::Box2d& a, const geo::Box2d& b) {
            return std::max({a.start.x() - b.end.x(), b.start.x() - a.end.x(), a.start.y() - b.end.y(), b.start.y() - a.end.y()});
        }

        /// The frame a zone's fill is placed on the board by.
        Matrix3x3d zoneFrame(const Board& board, const board::ItemReference& reference, const board::ZoneItem& zone) {
            if (!reference.child) {
                return zone.position().matrix();
            }
            return detail::footprintFrame(kicad::get<board::FootprintInstanceItem>(board.items()[reference.item])) * zone.position().matrix();
        }

        /// Whether one of a zone's stored polygons is on `layer`.
        bool fillOnLayer(const board::FilledPolygon& fill, const board::ZoneItem& zone, const std::string& layer) {
            return fill.layer.empty() ? zone.layers.size() == 1 && zone.layers.front() == layer : fill.layer == layer;
        }

        /// A zone with a fill on a layer, where that fill is: not always within
        /// its outline, where the spatial index has it, if it has since been edited.
        struct FilledZone {
            board::ItemReference reference;
            std::string net;
            geo::Box2d box;
        };

        std::vector<FilledZone> filledZonesOn(const DrcInputs& inputs, const std::string& layer) {
            std::vector<FilledZone> out;
            const Board& board = inputs.board;
            for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
                if (ruleArea(*zone)) {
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
            const std::vector<FilledZone> zones = filledZonesOn(inputs, layer);
            for (std::size_t i = 0; i < zones.size(); ++i) {
                const FilledZone& zone = zones[i];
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

        /// An item's copper on the layer being checked.
        struct LayerItem {
            CopperKind kind = CopperKind::None;
            BRep2d shape;
            geo::Box2d box;
            std::size_t edges = 0;
            /// Of `shape`, for one of many edges, and the box of each of its loops.
            std::optional<BRep2d::Measure> measure;
            std::vector<geo::Box2d> loopBoxes;
        };

        /// By item.  A map, since `measure` points into its element.
        using LayerCopper = std::map<board::ItemReference, LayerItem>;

        /// The copper on `layer` of each item of `pairs`.
        LayerCopper copperOn(const DrcInputs& inputs, const std::string& layer, const std::vector<Candidate>& pairs, std::vector<Error>& warnings) {
            const Board& board = inputs.board;
            std::vector<std::size_t> needed;
            needed.reserve(pairs.size() * 2);
            for (const auto& pair : pairs) {
                needed.push_back(pair.a.item);
                needed.push_back(pair.b.item);
            }
            std::ranges::sort(needed);
            needed.erase(std::ranges::unique(needed).begin(), needed.end());

            std::vector<Result<std::vector<board::CopperShape>>> parts(needed.size());
            detail::threadPool().forEach(needed.size(), [&](std::size_t k) {
                const std::size_t i = needed[k];
                parts[k] = board.copperShapes(inputs.shown.of(board.itemIds()[i], board.items()[i]), layer, inputs.environment, inputs.fills);
            });

            LayerCopper out;
            for (std::size_t k = 0; k < needed.size(); ++k) {
                if (!parts[k]) {
                    warnings.push_back(
                        {parts[k].error().code, "item " + std::to_string(needed[k]) + "'s copper on " + layer +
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

        /// A nearest point on each of two items, in the order of their marker.
        struct Nearest {
            Point2d first;
            Point2d second;
            double distance = 0.0;
        };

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

        /// The nearest points of the boundaries of `first` and `second`, if they
        /// come within `within`.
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

        /// `item`'s shape as far as anything within `box` can tell: without the loops
        /// that do not reach the box, as they wind round nothing in it.  So what a
        /// large fill shares with something small does not take all the fill's holes.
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

        /// Whether `first` and `second` are in contact: their boundaries meeting, or
        /// a loop of one inside the other.  Boundaries that do not meet share area only
        /// in that second way: the boundary of what they share would otherwise have to
        /// be made of something.
        bool inContact(const LayerItem& first, const LayerItem& second, const std::optional<Nearest>& nearest) {
            return (nearest && nearest->distance <= meeting) || holdsLoopOf(first, second) || holdsLoopOf(second, first);
        }

        /// The area `first` and `second` share, if they share any to speak of.
        std::optional<BRep2d> sharedArea(const LayerItem& first, const LayerItem& second) {
            BRep2d shared = shapeWithin(first, second.box).intersected(shapeWithin(second, first.box));
            return std::abs(shared.signedArea()) < leastOverlap ? std::nullopt : std::optional(std::move(shared));
        }

        /// The centre line of a track or routed arc, as a shape to measure.
        std::optional<BRep2d> centreLine(const Board& board, const board::ItemReference& reference) {
            const auto line = [](const auto& edge, const Matrix3x3d& frame) {
                BRep2d out;
                out.loops.push_back({{BRep2d::Edge{edge}}});
                return out.transformed(frame);
            };
            const board::Item& item = board.items()[reference.item];
            if (const auto* segment = kicad::getIf<board::SegmentItem>(&item)) {
                return line(geo::Line2d{Point2d{}, Point2d{segment->end}}, segment->position().matrix());
            }
            if (const auto* arc = kicad::getIf<board::TrackArcItem>(&item)) {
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
                    } else if (!overlap && std::ranges::any_of(lands, [&](const LayerItem* land) { return holds(*land, nearest->first); })) {
                        return;
                    }
                    // On the grid if it can be.  A sliver thinner than the grid has no
                    // such point, so has its least corner.  Boundaries that only touch
                    // have the nearest points.
                    const auto least = overlap ? overlap->leastGridPoint(nanometre) : std::nullopt;
                    const Point2d point = least ? *least : overlap ? overlap->boundingBox().start : nearest->first;
                    const Participant one{first, firstUuid, point};
                    const Participant other{second, secondUuid, point};
                    const std::string firstNet = netOf(first);
                    const std::string secondNet = netOf(second);
                    // Contact of two defined nets is a short; a netless item only ever
                    // has a clearance result.
                    if (!firstNet.empty() && !secondNet.empty() && (runs(Check::TracksCrossing) || runs(Check::ShortingItems))) {
                        const auto crossing = firstItem->kind == CopperKind::Track && secondItem->kind == CopperKind::Track && runs(Check::TracksCrossing)
                                                  ? centreLinesMeet(_inputs.board, first, second)
                                                  : std::nullopt;
                        if (crossing) {
                            drc::Violation violation = pairViolation(Check::TracksCrossing, severityOf(Check::TracksCrossing), one, other, *crossing);
                            violation.locations = {drc::Location{std::nullopt, *crossing, _layer, std::move(overlap)}};
                            finish(std::move(violation), std::nullopt, found);
                            return;
                        }
                        if (runs(Check::ShortingItems)) {
                            drc::Violation violation = pairViolation(Check::ShortingItems, severityOf(Check::ShortingItems), one, other, point);
                            violation.locations = {drc::Location{std::nullopt, point, _layer, std::move(overlap)}};
                            violation.detail = drc::NetMismatch{firstNet, secondNet};
                            finish(std::move(violation), std::nullopt, found);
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
            /// An item of a violation, and where on it.
            struct Participant {
                board::ItemReference reference;
                Uuid uuid;
                Point2d point;
            };

            [[nodiscard]] bool runs(Check check) const { return _inputs.rules.checks.contains(check); }

            [[nodiscard]] Severity severityOf(Check check) const { return _inputs.rules.checks.at(check); }

            /// The net of a compared item, by name; empty if it has none.
            [[nodiscard]] std::string netOf(const board::ItemReference& reference) const {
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
                const board::Item& item = _inputs.board.items()[reference.item];
                if (!reference.child) {
                    return kicad::visit(of, item);
                }
                return kicad::visit(of, kicad::get<board::FootprintInstanceItem>(item).footprint.items[*reference.child]);
            }

            [[nodiscard]] static bool holds(const LayerItem& land, const Point2d& point) {
                return land.shape.windingAt(point) != 0 || land.shape.distanceTo(point) <= meeting;
            }

            [[nodiscard]] bool graphicAgainstFill(const board::ItemReference& fixture, const board::ItemReference& other) const {
                const auto fixed = _copper.find(fixture);
                const auto moved = _copper.find(other);
                return fixture.child && fixed != _copper.end() && moved != _copper.end() && fixed->second.kind == CopperKind::Graphic &&
                       moved->second.kind == CopperKind::Zone;
            }

            /// The lands within which `other`'s copper may reach `fixture`, an item of a
            /// footprint, by the specification's two exceptions:
            ///  * A net tie: `fixture` a pad of a group or a copper shape of its footprint,
            ///    and `other` a track, routed arc or via on a net of a pad of that group,
            ///    within the land of a pad of the group on that net.  Entering the other
            ///    tied pad is not exempt, and nor is any other copper.
            ///  * A footprint's graphic against a fill: within the land of a pad of the
            ///    footprint on the fill's net, or of a pad tied to one.
            /// Anywhere else, nothing allows it.
            [[nodiscard]] std::vector<const LayerItem*> landsAllowing(const board::ItemReference& fixture, const board::ItemReference& other) const {
                std::vector<const LayerItem*> out;
                if (!fixture.child) {
                    return out;
                }
                const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&_inputs.board.items()[fixture.item]);
                const std::string net = netOf(other);
                if (!footprint || net.empty()) {
                    return out;
                }
                const auto fixed = _copper.find(fixture);
                const auto& children = footprint->footprint.items;
                const auto* pad = kicad::getIf<board::PadItem>(&children[*fixture.child]);
                if (fixed == _copper.end() || (!pad && fixed->second.kind != CopperKind::Graphic)) {
                    return out;
                }
                const auto take = [&](std::size_t child) {
                    if (const auto land = _copper.find(board::ItemReference{fixture.item, child});
                        land != _copper.end() && std::ranges::find(out, &land->second) == out.end()) {
                        out.push_back(&land->second);
                    }
                };
                const auto onNet = [&](const board::PadItem& member) {
                    return member.net && member.net->name == net;
                };
                const bool againstFill = graphicAgainstFill(fixture, other);
                const board::Item& otherItem = _inputs.board.items()[other.item];
                const bool routed =
                    !other.child && (kicad::holdsAlternative<board::SegmentItem>(otherItem) || kicad::holdsAlternative<board::TrackArcItem>(otherItem) ||
                                     kicad::holdsAlternative<board::ViaItem>(otherItem));
                if (!againstFill && !routed) {
                    return out;
                }
                if (againstFill) {
                    for (std::size_t c = 0; c < children.size(); ++c) {
                        if (const auto* member = kicad::getIf<board::PadItem>(&children[c]); member && onNet(*member)) {
                            take(c);
                        }
                    }
                }
                for (const auto& group : detail::netTieGroups(*footprint)) {
                    if (pad && std::ranges::find(group, pad->number) == group.end()) {
                        continue;
                    }
                    std::vector<std::pair<std::size_t, const board::PadItem*>> members;
                    for (std::size_t c = 0; c < children.size(); ++c) {
                        if (const auto* member = kicad::getIf<board::PadItem>(&children[c]);
                            member && std::ranges::find(group, member->number) != group.end()) {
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

            /// Whether a near miss between `fixture` and `other` is within a land allowing
            /// them to meet: measured on a graphic against a fill, or else on what comes
            /// to the footprint.  A near miss outside those lands is an ordinary violation.
            [[nodiscard]] bool nearMissAllowed(const board::ItemReference& fixture, const Point2d& onFixture, const board::ItemReference& other,
                                               const Point2d& onOther) const {
                const Point2d& at = graphicAgainstFill(fixture, other) ? onFixture : onOther;
                const auto lands = landsAllowing(fixture, other);
                return std::ranges::any_of(lands, [&](const LayerItem* land) { return holds(*land, at); });
            }

            /// The part of `reference` at `point`: of a zone's fill, which of its
            /// `filled_polygon`s holds it, or else is nearest.
            [[nodiscard]] drc::ItemPart partAt(const board::ItemReference& reference, const Point2d& point) const {
                const board::ZoneItem* zone = nullptr;
                const board::Item& item = _inputs.board.items()[reference.item];
                if (!reference.child) {
                    zone = kicad::getIf<board::ZoneItem>(&item);
                } else if (const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item)) {
                    zone = kicad::getIf<board::ZoneItem>(&footprint->footprint.items[*reference.child]);
                }
                const auto* fill = zone ? _inputs.fills.find(_inputs.board.itemIds()[reference.item], reference.child) : nullptr;
                if (!fill) {
                    return drc::WholeItem{};
                }
                std::vector<std::size_t> onLayer;
                for (std::size_t i = 0; i < fill->polygons.size(); ++i) {
                    if (fillOnLayer(fill->polygons[i], *zone, _layer)) {
                        onLayer.push_back(i);
                    }
                }
                if (onLayer.size() == 1) {
                    return drc::FillPart{onLayer.front()};
                }
                const Matrix3x3d frame = zoneFrame(_inputs.board, reference, *zone);
                std::optional<std::size_t> best;
                double bestDistance = 0.0;
                for (const std::size_t i : onLayer) {
                    const BRep2d placed = detail::placedShape(fill->polygons[i].shape, frame);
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

            /// A violation between two items, its marker's point `point`.
            [[nodiscard]] drc::Violation pairViolation(Check check, Severity severity, const Participant& first, const Participant& second,
                                                       const Point2d& point) const {
                drc::Violation out;
                out.check = check;
                out.severity = severity;
                out.items = {
                    {first.reference, first.uuid, partAt(first.reference, first.point), netOf(first.reference)},
                    {second.reference, second.uuid, partAt(second.reference, second.point), netOf(second.reference)}};
                out.locations = {{0, first.point, _layer, std::nullopt}, {1, second.point, _layer, std::nullopt}};
                // These markers persist no layer, and an item with no UUID is left out.
                out.marker = drc::Marker{*drc::markerType(check), onGrid(point.x()), onGrid(point.y()), {}, std::nullopt};
                for (const Uuid* uuid : {&first.uuid, &second.uuid}) {
                    if (!detail::nilUuid(uuid->str())) {
                        out.marker->items.push_back(*uuid);
                    }
                }
                return out;
            }

            /// Marks `violation` as excluded where it is, and adds it to `found`.
            /// `excluded` says a rule's severity excludes it, whatever the project lists.
            void finish(drc::Violation violation, std::optional<drc::Exclusion> excluded, std::vector<drc::Violation>& found) const {
                const auto& exclusions = _inputs.rules.exclusions;
                const auto match =
                    std::ranges::find_if(exclusions, [&](const drc::Exclusion& exclusion) { return drc::matches(exclusion, *violation.marker); });
                violation.exclusion = match != exclusions.end() ? std::optional(*match) : std::move(excluded);
                found.push_back(std::move(violation));
            }

            void foundClearance(const Nearest& nearest, const board::Clearance& clearance, const Participant& first, const Participant& second,
                                std::vector<drc::Violation>& found) const {
                // A rule's severity decides for it; else the check's.
                Severity severity = severityOf(Check::Clearance);
                bool excluded = false;
                if (clearance.severity) {
                    switch (*clearance.severity) {
                        case customRules::Severity::Error:
                            severity = Severity::Error;
                            break;
                        case customRules::Severity::Warning:
                            severity = Severity::Warning;
                            break;
                        case customRules::Severity::Ignore:
                            severity = Severity::Ignore;
                            break;
                        case customRules::Severity::Exclusion:
                            excluded = true;
                            break;
                    }
                }
                drc::Violation violation = pairViolation(Check::Clearance, severity, first, second, nearest.first);
                violation.measurement = drc::Measurement{nearest.distance, clearance.value, false, drc::Unit::Millimetres, sourceOf(clearance)};
                std::optional<drc::Exclusion> byRule = excluded ? drc::exclusion(violation) : std::nullopt;
                finish(std::move(violation), std::move(byRule), found);
            }

            const DrcInputs& _inputs;
            const std::string& _layer;
            const LayerCopper& _copper;
        };

        /// The pairs to compare on one copper layer.
        struct LayerPairs {
            std::string layer;
            std::vector<Candidate> pairs;
        };

        [[nodiscard]] bool stopped(const DrcInputs& inputs) {
            return inputs.stop && inputs.stop->load(std::memory_order_relaxed);
        }

        [[nodiscard]] Error stoppedError() {
            return {ErrorCode::DocumentChanged, "the check was no longer wanted"};
        }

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
            copied.schematicCache = std::make_shared<SchematicCache>();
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
        for (const auto& [check, severity] : inputs.rules.checks) {
            if (check != Check::Clearance && check != Check::ShortingItems && check != Check::TracksCrossing) {
                report.skipped.insert({check, drc::Unavailability::NotImplemented});
            }
        }
        const auto tell = [&](std::size_t checked, std::size_t total) {
            if (inputs.progress) {
                (*inputs.progress)(drc::Progress{checked, total, report});
            }
        };
        if (!runs(Check::Clearance) && !runs(Check::ShortingItems) && !runs(Check::TracksCrossing)) {
            tell(0, 0);
            return report;
        }

        // Every candidate pair is found first, so that how many there are is known.
        const std::vector<std::string> stack = copperStack(inputs.board);
        std::vector<LayerPairs> layers(stack.size());
        const double reach = runs(Check::Clearance) ? std::max(inputs.clearances.largestClearance(), 0.0) : 0.0;
        threadPool().forEach(stack.size(), [&](std::size_t i) {
            layers[i].layer = stack[i];
            layers[i].pairs = candidatesOn(inputs, stack[i], reach);
        });
        std::size_t total = 0;
        for (const auto& layer : layers) {
            total += layer.pairs.size();
        }
        tell(0, total);

        // Then a layer at a time, as its copper is only needed while it is being
        // checked, the pairs shared among the threads a batch at a time.
        const std::size_t batchesAtOnce = std::max<std::size_t>(threadPool().workers(), 1) * 4;
        std::size_t checked = 0;
        for (const auto& [layer, pairs] : layers) {
            if (pairs.empty()) {
                continue;
            }
            if (stopped(inputs)) {
                return std::unexpected(stoppedError());
            }
            const LayerCopper copper = copperOn(inputs, layer, pairs, report.warnings);
            const CopperCheck check(inputs, layer, copper);
            for (std::size_t next = 0; next < pairs.size();) {
                if (stopped(inputs)) {
                    return std::unexpected(stoppedError());
                }
                const std::size_t batches = std::min(batchesAtOnce, (pairs.size() - next + pairsInBatch - 1) / pairsInBatch);
                std::vector<std::vector<drc::Violation>> found(batches);
                threadPool().forEach(batches, [&, start = next](std::size_t batch) {
                    const std::size_t from = start + batch * pairsInBatch;
                    const std::size_t to = std::min(from + pairsInBatch, pairs.size());
                    for (std::size_t k = from; k < to; ++k) {
                        check.compare(pairs[k], found[batch]);
                    }
                });
                for (auto& some : found) {
                    report.violations.insert(std::make_move_iterator(some.begin()), std::make_move_iterator(some.end()));
                }
                const std::size_t done = std::min(batches * pairsInBatch, pairs.size() - next);
                next += done;
                checked += done;
                tell(checked, total);
            }
        }
        return report;
    }

    Result<drc::Report> detail::JobTraits<board::JobKind::DesignRules>::run(const JobRun<drc::Report>& job, const BoardSnapshot& snapshot,
                                                                            const ShownText& shown, const board::SpatialIndex& index,
                                                                            const BoardClearances& clearances, const FilledZones& filled) {
        const Environment& environment = snapshot.inputs->environment;
        const drc::RuleSet rules = snapshot.board->designRules(environment, snapshot.inputs->rules.get());
        return checkBoard(
            {*snapshot.board, environment, rules, clearances.resolver, shown, index, filled.fills, drc::MeasuredFills::Authoritative, job.stop, nullptr});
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
        return held.error ? nullptr : held.value;
    }

}  // namespace kicad
