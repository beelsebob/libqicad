/// @file
/// Checking how a board's copper connects: copper of a net left apart from the rest of it, track
/// ends that meet nothing, parts of fills that reach nothing of their net, and thermal reliefs with
/// too few spokes.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/Layers.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/ZoneSettings.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// How far the search for the nearest of another group first looks, in millimetres;
        /// it looks twice as far each time it finds nothing.
        constexpr double firstReach = 1.0;
        /// The spokes a thermal relief needs where neither a template, a rule nor the project
        /// says.
        constexpr std::int64_t builtInSpokes = 2;

        /// Which of a set of things have been joined.
        class Groups {
        public:
            explicit Groups(std::size_t count = 0) : _parents(count) { std::iota(_parents.begin(), _parents.end(), std::size_t{0}); }

            /// The first of the group `i` is in.
            [[nodiscard]] std::size_t root(std::size_t i) const {
                while (_parents[i] != i) {
                    i = _parents[i];
                }
                return i;
            }

            /// Joins the groups of `a` and `b`; false if they were one.
            bool join(std::size_t a, std::size_t b) {
                a = root(a);
                b = root(b);
                if (a == b) {
                    return false;
                }
                _parents[std::max(a, b)] = std::min(a, b);
                return true;
            }

        private:
            std::vector<std::size_t> _parents;
        };

        /// What of the graph of what connects one node is: a track, routed arc, via, pad or copper
        /// graphic, or one part of a zone's fill on one layer.
        struct Node {
            board::ItemReference reference;
            /// Empty for a netless item, or a part of a netless zone's fill, which connects nothing.
            std::string net;
            /// For a part of a fill: which of the zone's `filled_polygon`s, its layer's position
            /// in the stack, and its box on the board.
            std::optional<std::size_t> polygon;
            std::size_t layer = 0;
            geo::Box2d box{};
            /// Whether it is its zone's only part on its layer, and so all of the zone's copper there.
            bool alone = false;
            /// Whether it is a part of a fill with no copper as it is drawn: a spike of the stored
            /// fill too narrow to be any.  It is no island, and connects and needs nothing.  Known
            /// once its layer is compared, as only a part that reaches nothing can be one.
            bool copperless = false;
            /// Whether it is a copper graphic, which joins what it touches as tracks do.
            bool graphic = false;
        };

        /// Two nodes whose copper may connect on a layer.
        struct Pair {
            std::size_t a = 0;
            std::size_t b = 0;
        };

        /// One end of a track or routed arc, and the nodes on its layer that might connect it.
        struct End {
            std::size_t track = 0;
            bool end = false;
            Point2d point;
            /// Half the track's width: the end's copper is the disc this wide round `point`.
            double radius = 0.0;
            std::size_t layer = 0;
            std::vector<std::size_t> near;
        };

        /// A track, routed arc or copper graphic that may be a spoke made by hand, and the points
        /// it connects by: a track's ends, a graphic's anchors.
        struct Bridge {
            board::ItemReference reference;
            std::vector<Point2d> points;
        };

        /// A pad with a thermal relief to a zone of its net, on a layer.
        struct ThermalPad {
            board::ItemReference zone;
            board::ItemReference pad;
            double gap = 0.0;
            /// The zone's parts of its fill there that may reach the pad, as nodes.
            std::vector<std::size_t> parts;
            /// The tracks, routed arcs and copper graphics of the zone's net there that may reach
            /// across the gap, each a spoke where it does.
            std::vector<Bridge> bridges;
            /// How many vectors a custom pad's thermal template has there, which it then needs:
            /// none for a pad without one.
            std::size_t vectors = 0;
            /// Around all that is looked at of it.
            geo::Box2d box{};
        };

        /// What there is to do on one layer.
        struct LayerWork {
            std::vector<Pair> pairs;
            /// The parts of fills there, as nodes.
            std::vector<std::size_t> parts;
            /// By position among Data::ends.
            std::vector<std::size_t> ends;
            std::vector<ThermalPad> thermals;
            /// Each pair's value is 1 if it touches; each start of a track's, which of its ends are
            /// joined, 1 for the start and 2 for the end; and each thermal relief's, spokesTo().
            KeptWork pairWork{};
            KeptWork endWork{};
            KeptWork thermalWork{};
        };

        /// A point a link between groups runs from, on the nanometre grid: a pad's or via's
        /// position, an end of a track or routed arc, or a vertex of a copper graphic or of a part
        /// of a fill.  Its key, by which equally long links are told apart, is its item's UUID, x,
        /// y and its ordinal among its item's anchors.
        struct Anchor {
            Point2d point;
            std::int64_t x = 0;
            std::int64_t y = 0;
            Uuid uuid;
            std::size_t ordinal = 0;
            std::size_t node = 0;
        };

        [[nodiscard]] auto keyOf(const Anchor& anchor) { return std::tie(anchor.uuid, anchor.x, anchor.y, anchor.ordinal); }

        /// A link between two anchors, by position among those of its net, the one of lower key
        /// first: its square length in square nanometres, exact, and its length.
        struct Link {
            std::uint64_t squared = 0;
            double distance = 0.0;
            std::size_t from = 0;
            std::size_t to = 0;
        };

        /// The link between the anchors `i` and `j` of `anchors`.
        Link linkBetween(const std::vector<Anchor>& anchors, std::size_t i, std::size_t j) {
            if (keyOf(anchors[j]) < keyOf(anchors[i])) {
                std::swap(i, j);
            }
            const auto across = [](std::int64_t a, std::int64_t b) { return static_cast<std::uint64_t>(a < b ? b - a : a - b); };
            const std::uint64_t dx = across(anchors[i].x, anchors[j].x);
            const std::uint64_t dy = across(anchors[i].y, anchors[j].y);
            // Exact for anything less than two metres apart along each axis; beyond that, near enough.
            constexpr std::uint64_t exact = std::uint64_t{1} << 31;
            const double square = static_cast<double>(dx) * static_cast<double>(dx) + static_cast<double>(dy) * static_cast<double>(dy);
            const std::uint64_t squared = dx < exact && dy < exact ? dx * dx + dy * dy : static_cast<std::uint64_t>(std::min(square, 1.8e19));
            return {squared, std::sqrt(square) * nanometre, i, j};
        }

        /// Whether `a` is to be preferred to `b`, of the anchors `anchors`: the shorter, and of
        /// those equally long, by the keys of their ends, lower then higher, as the specification's
        /// fallback has it.
        bool before(const std::vector<Anchor>& anchors, const Link& a, const Link& b) {
            if (a.squared != b.squared) {
                return a.squared < b.squared;
            }
            if (keyOf(anchors[a.from]) != keyOf(anchors[b.from])) {
                return keyOf(anchors[a.from]) < keyOf(anchors[b.from]);
            }
            return keyOf(anchors[a.to]) < keyOf(anchors[b.to]);
        }

        /// `shape`, made ready to measure in place: `item` must not move after.
        void prepareItem(LayerItem& item, BRep2d shape, CopperKind kind) {
            item.kind = kind;
            item.box = shape.boundingBox();
            for (const auto& loop : shape.loops) {
                item.edges += loop.edges.size();
            }
            item.shape = std::move(shape);
            if (item.edges >= manyEdges) {
                item.measure.emplace(item.shape);
                item.loopBoxes.reserve(item.shape.loops.size());
                for (const auto& loop : item.shape.loops) {
                    item.loopBoxes.push_back(loop.boundingBox());
                }
            }
        }

        /// How many stretches of the loops of `contour` lie inside any of the shapes `copper`
        /// measures, each running between two places their boundaries meet; none if a loop lies
        /// inside them all the way round, as it is then not crossed but covered.
        std::optional<std::size_t> stretchesInside(const BRep2d& contour, const std::vector<const BRep2d::Measure*>& copper) {
            const auto inside = [&](const Point2d& point) {
                return std::ranges::any_of(copper, [&](const BRep2d::Measure* shape) { return shape->windingAt(point) != 0; });
            };
            std::size_t out = 0;
            for (const auto& loop : contour.loops) {
                const std::size_t count = loop.edges.size();
                if (count == 0) {
                    continue;
                }
                // Each place they meet, by its edge and how far along it, as one number.
                std::vector<std::pair<double, Point2d>> places;
                for (std::size_t k = 0; k < count; ++k) {
                    const BRep2d alone{{BRep2d::Loop{{loop.edges[k]}}}};
                    for (const BRep2d::Measure* shape : copper) {
                        shape->forEachApproach(alone, meeting, [&](const BRep2d::Approach& approach) {
                            if (approach.distance <= meeting) {
                                const double along = std::clamp(BRep2d::placeNearest(loop.edges[k], approach.there), 0.0, 1.0);
                                places.emplace_back(static_cast<double>(k) + along, approach.there);
                            }
                        });
                    }
                }
                std::ranges::sort(places, {}, &std::pair<double, Point2d>::first);
                // One place where several approaches, or the ends of two edges, found it.
                std::vector<std::pair<double, Point2d>> distinct;
                for (const auto& place : places) {
                    if (distinct.empty() || (place.second - distinct.back().second).magnitude() > meeting) {
                        distinct.push_back(place);
                    }
                }
                if (distinct.size() > 1 && (distinct.front().second - distinct.back().second).magnitude() <= meeting) {
                    distinct.pop_back();
                }
                const auto pointAt = [&](double place) {
                    const double wrapped = std::fmod(place, static_cast<double>(count));
                    const auto k = std::min(static_cast<std::size_t>(wrapped), count - 1);
                    return BRep2d::pointAlong(loop.edges[k], wrapped - static_cast<double>(k));
                };
                if (distinct.empty()) {
                    if (inside(pointAt(0.5))) {
                        return std::nullopt;
                    }
                    continue;
                }
                // Whether each stretch from one place to the next, round the loop, is inside.
                std::vector<bool> within;
                within.reserve(distinct.size());
                for (std::size_t i = 0; i < distinct.size(); ++i) {
                    const double from = distinct[i].first;
                    const double to = i + 1 < distinct.size() ? distinct[i + 1].first : distinct.front().first + static_cast<double>(count);
                    within.push_back(inside(pointAt((from + to) / 2.0)));
                }
                if (std::ranges::all_of(within, [](bool in) { return in; })) {
                    return std::nullopt;
                }
                // Stretches inside either side of a place where the boundaries only touch, or
                // where one shape's boundary lies inside another, are one.
                for (std::size_t i = 0; i < within.size(); ++i) {
                    if (within[i] && !within[(i + within.size() - 1) % within.size()]) {
                        ++out;
                    }
                }
            }
            return out;
        }

        /// The zone at `reference`, if that is one.
        const board::ZoneItem* zoneAt(const Board& board, const board::ItemReference& reference) {
            const board::Item& top = board.items()[reference.item];
            if (!reference.child) {
                return qicad::getIf<board::ZoneItem>(&top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            return footprint ? qicad::getIf<board::ZoneItem>(&footprint->footprint.items[*reference.child]) : nullptr;
        }

        /// The two ends of the track or routed arc at `reference` on the board, start then end, if
        /// that is one.
        std::optional<std::array<Point2d, 2>> trackEnds(const Board& board, const board::ItemReference& reference) {
            if (reference.child) {
                return std::nullopt;
            }
            const board::Item& item = board.items()[reference.item];
            if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                const Matrix3x3d frame = segment->position().matrix();
                return std::array{geo::transformPoint(frame, Point2d{}), geo::transformPoint(frame, Point2d{segment->end})};
            }
            if (const auto* arc = qicad::getIf<board::TrackArcItem>(&item)) {
                const Matrix3x3d frame = arc->position().matrix();
                return std::array{geo::transformPoint(frame, arc->arc.startPoint()), geo::transformPoint(frame, arc->arc.endPoint())};
            }
            return std::nullopt;
        }

        /// The graphic at `reference`, if that is one.
        const board::ShapeItem* shapeAt(const Board& board, const board::ItemReference& reference) {
            const board::Item& top = board.items()[reference.item];
            if (!reference.child) {
                return qicad::getIf<board::ShapeItem>(&top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            return footprint ? qicad::getIf<board::ShapeItem>(&footprint->footprint.items[*reference.child]) : nullptr;
        }

        /// The anchors of `graphic`, the graphic at `reference`, on the board.
        std::vector<Point2d> graphicAnchorsOn(const Board& board, const board::ItemReference& reference, const board::ShapeItem& graphic) {
            return graphicAnchors(graphic, reference.child ? footprintFrame(qicad::get<board::FootprintInstanceItem>(board.items()[reference.item])) : Matrix3x3d::identity());
        }

        /// The track, routed arc or graphic at `reference` as a spoke made by hand might be, if it
        /// is one of those.
        std::optional<Bridge> bridgeAt(const Board& board, const board::ItemReference& reference) {
            if (const auto ends = trackEnds(board, reference)) {
                return Bridge{reference, {(*ends)[0], (*ends)[1]}};
            }
            if (const board::ShapeItem* graphic = shapeAt(board, reference)) {
                return Bridge{reference, graphicAnchorsOn(board, reference, *graphic)};
            }
            return std::nullopt;
        }

    }  // namespace

    /// What the checks hold while they run.
    struct ConnectivityChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;

        /// Every track, routed arc, via and pad, then every part of a fill.
        std::vector<Node> nodes;
        /// The tracks, routed arcs, vias and pads, by item.
        std::map<board::ItemReference, std::size_t> nodeAt;
        /// By position in the stack.
        std::vector<LayerWork> layers;
        std::vector<End> ends;
        /// By position among `ends`: whether anything connects it, as the layers find.
        std::vector<char> endConnected;
        /// What connects to what, as the layers find.
        Groups groups{};
        /// How many nets have nodes, each of which may have pads left apart.
        std::size_t nets = 0;

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// What the outcomes for `node` are kept under: a part of a fill as if a cell of its zone.
        [[nodiscard]] board::ItemReference keyOf(std::size_t node) const {
            board::ItemReference out = nodes[node].reference;
            out.cell = nodes[node].polygon;
            return out;
        }

        /// Whether the pair of `pair` on `layer` stands, and as what.
        [[nodiscard]] std::optional<DrcScope::Was> wasPair(const Pair& pair, const std::string& layer) const {
            auto was = inputs.scope->was(nodes[pair.a].reference, layer, nodes[pair.b].reference, layer);
            for (const auto& [node, key] : {std::pair{pair.a, was ? &was->key.a : nullptr}, std::pair{pair.b, was ? &was->key.b : nullptr}}) {
                if (!was || !nodes[node].polygon) {
                    continue;
                }
                const auto part = inputs.scope->partBefore(nodes[node].reference, layer, *nodes[node].polygon);
                if (!part) {
                    return std::nullopt;
                }
                key->cell = part;
            }
            return was;
        }

        /// Which of `thermal`'s parts of its fill are of `single`, as one number, by their polygons as
        /// they are, or with `before`, as they were on `layer`; none if one of them was not there.
        [[nodiscard]] std::optional<std::int64_t> spokesTo(const ThermalPad& thermal, const std::set<std::size_t>& single, const std::string* before) const {
            std::vector<std::size_t> polygons;
            for (const std::size_t part : thermal.parts) {
                if (single.contains(part)) {
                    const auto polygon = before ? inputs.scope->partBefore(thermal.zone, *before, *nodes[part].polygon) : nodes[part].polygon;
                    if (!polygon) {
                        return std::nullopt;
                    }
                    polygons.push_back(*polygon);
                }
            }
            std::ranges::sort(polygons);
            std::int64_t out = 0;
            for (const std::size_t polygon : polygons) {
                out = out * 1'000'003 + static_cast<std::int64_t>(polygon) + 1;
            }
            return out;
        }

        /// The shape of a part of a fill, on the board.
        [[nodiscard]] BRep2d partShape(const Node& node) const {
            const Board& board = inputs.board;
            const board::ZoneItem& zone = *zoneAt(board, node.reference);
            const auto* fill = inputs.fills.find(board.itemIds()[node.reference.item], node.reference.child);
            return placedShape(filledPart(fill->polygons[*node.polygon]), zoneFrame(board, node.reference, zone));
        }

        /// The copper of `node` on the layer `copper` and `made` are of, as what connects takes it:
        /// a part of a fill, or a land whole across its hole, from `made`, or else from `copper`, which
        /// holds the whole of a zone that is a part's alone; null if it has none there.
        [[nodiscard]] const LayerItem* bodyOf(std::size_t node, const LayerCopper& copper, const std::map<std::size_t, LayerItem>& made) const {
            if (const auto own = made.find(node); own != made.end()) {
                return &own->second;
            }
            if (nodes[node].polygon && !nodes[node].alone) {
                return nullptr;
            }
            const auto item = copper.find(nodes[node].reference);
            return item == copper.end() ? nullptr : &item->second;
        }

        /// The first vertex of the outline of the part of a fill `node`, on the board, in the fill
        /// measured.
        [[nodiscard]] Point2d firstVertex(std::size_t node) const {
            const Node& part = nodes[node];
            const Board& board = inputs.board;
            const board::ZoneItem& zone = *zoneAt(board, part.reference);
            const auto* fill = inputs.fills.find(board.itemIds()[part.reference.item], part.reference.child);
            const BRep2d& stored = fill->polygons[*part.polygon].shape;
            const auto loop = std::ranges::find_if(stored.loops, [](const BRep2d::Loop& held) { return !held.edges.empty(); });
            return loop == stored.loops.end() ? part.box.start : geo::transformPoint(zoneFrame(board, part.reference, zone), BRep2d::startPoint(loop->edges.front()));
        }

        /// Adds an `isolated_copper` violation for the part of a fill `node`, of its zone alone, at
        /// its first vertex.
        void reportIsland(std::size_t node, std::vector<drc::Violation>& found) const {
            const Node& part = nodes[node];
            const Board& board = inputs.board;
            const Reporting reporting = reportingOf(inputs, Check::IsolatedCopper, std::nullopt);
            drc::Violation violation =
                itemViolation(board, Check::IsolatedCopper, reporting.severity, {part.reference, uuidOf(board, part.reference), firstVertex(node), drc::WholeItem{}});
            violation.locations.front().layer = stack[part.layer];
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Notes whether the ends of the track whose start is `at` connect: whether copper of what
        /// is near touches the disc of its track's width round each, or for a track of no width,
        /// holds the point.  One track, routed arc or graphic touching both joins one end alone.
        /// Says which do: 1 for the start, and 2 for the end.
        [[nodiscard]] std::int64_t endsJoined(std::size_t at, const LayerCopper& copper, const std::map<std::size_t, LayerItem>& made) const {
            // Both ends of a track are judged together, from its start, which comes just before its end.
            const End& start = ends[at];
            if (start.end || at + 1 >= ends.size() || ends[at + 1].track != start.track || !ends[at + 1].end) {
                return 0;
            }
            const End& finish = ends[at + 1];
            // What each end's disc touches, of what might connect it.
            const auto touched = [&](const End& end) {
                std::set<std::size_t> out;
                const std::optional<LayerItem> disc = end.radius > 0.0 ? std::optional(holeItem(geo::Circle2d{end.point, end.radius}.brep())) : std::nullopt;
                for (const std::size_t other : end.near) {
                    const LayerItem* body = bodyOf(other, copper, made);
                    if (body && (disc ? touching(*disc, *body) : landHolds(*body, end.point))) {
                        out.insert(other);
                    }
                }
                return out;
            };
            const std::set<std::size_t> atStart = touched(start);
            const std::set<std::size_t> atFinish = touched(finish);
            bool startJoined = false;
            bool finishJoined = false;
            for (const std::size_t other : atStart) {
                if (!atFinish.contains(other)) {
                    startJoined = true;
                }
            }
            for (const std::size_t other : atFinish) {
                if (!atStart.contains(other)) {
                    finishJoined = true;
                    continue;
                }
                // One item touching both ends joins one of them alone, but for a fill, pad or via,
                // which joins both, however far the track's round ends reach beyond it.
                const Node& node = nodes[other];
                const Board& board = inputs.board;
                const auto otherEnds = node.graphic ? std::nullopt : trackEnds(board, node.reference);
                if (node.polygon || (!node.graphic && !otherEnds)) {
                    startJoined = finishJoined = true;
                    continue;
                }
                // The end nearer another route's ends, or else the other item's stored position;
                // the stored end where they are as near.  Compared as the board stores them, on the
                // nanometre grid, so that a tie is exact.
                const auto squared = [](const Point2d& a, const Point2d& b) {
                    const std::int64_t dx = onGrid(a.x()) - onGrid(b.x());
                    const std::int64_t dy = onGrid(a.y()) - onGrid(b.y());
                    return dx * dx + dy * dy;
                };
                const auto distance = [&](const Point2d& point) {
                    if (otherEnds) {
                        return std::min(squared((*otherEnds)[0], point), squared((*otherEnds)[1], point));
                    }
                    return squared(positionOn(board, node.reference), point);
                };
                (distance(start.point) < distance(finish.point) ? startJoined : finishJoined) = true;
            }
            return (startJoined ? 1 : 0) + (finishJoined ? 2 : 0);
        }

        /// Adds a `starved_thermal` violation if `thermal`'s pad has fewer spokes to its zone on
        /// `layer` than are required: each stretch of its fill crossing the middle of its gap, the
        /// land grown by half the gap, and each track, routed arc or graphic made as a spoke by
        /// hand.  Spokes to a part of the fill joined to nothing else, one of `single`, count only
        /// where there are no others.  A pad the fill does not cross to at all is not judged.
        void lookAtThermal(const ThermalPad& thermal, const std::string& layer, const LayerCopper& copper, const std::map<std::size_t, LayerItem>& made,
                           const std::set<std::size_t>& single, std::vector<drc::Violation>& found) const {
            const auto land = copper.find(thermal.pad);
            const auto fill = copper.find(thermal.zone);
            if (land == copper.end() || fill == copper.end()) {
                return;
            }
            const LayerItem solid = holeItem(solidLand(land->second.shape));
            const BRep2d contour = solid.shape.expanded(thermal.gap / 2.0);
            // A deque, as a Measure points into what it measures, and stays.
            std::deque<BRep2d::Measure> own;
            const auto measureOf = [&](const LayerItem& item) { return item.measure ? &*item.measure : &own.emplace_back(item.shape); };
            std::vector<const BRep2d::Measure*> ordinary;
            std::vector<const BRep2d::Measure*> islands;
            for (const std::size_t part : thermal.parts) {
                if (const LayerItem* body = bodyOf(part, copper, made)) {
                    (single.contains(part) ? islands : ordinary).push_back(measureOf(*body));
                }
            }
            const auto crossings = [&](const std::vector<const BRep2d::Measure*>& parts) -> std::optional<std::size_t> {
                return parts.empty() ? std::optional<std::size_t>{0} : stretchesInside(contour, parts);
            };
            const std::optional<std::size_t> ofOrdinary = crossings(ordinary);
            const std::optional<std::size_t> ofIslands = crossings(islands);
            if (!ofOrdinary || !ofIslands) {
                return;
            }
            const std::size_t ofFill = *ofOrdinary > 0 ? *ofOrdinary : *ofIslands;
            if (ofFill == 0) {
                return;
            }
            // A track, routed arc or graphic touching the land, one of its points strictly inside the
            // land grown by half the gap and another in or on the fill: one spoke each.
            const auto inside = [&](const Point2d& point) { return contour.windingAt(point) != 0 && contour.distanceTo(point) > meeting; };
            std::size_t byHand = 0;
            for (const Bridge& bridge : thermal.bridges) {
                const auto item = copper.find(bridge.reference);
                if (item == copper.end() || !touching(solid, item->second)) {
                    continue;
                }
                const auto spans = [&] {
                    for (std::size_t i = 0; i < bridge.points.size(); ++i) {
                        for (std::size_t j = 0; j < bridge.points.size(); ++j) {
                            if (i != j && inside(bridge.points[i]) && landHolds(fill->second, bridge.points[j])) {
                                return true;
                            }
                        }
                    }
                    return false;
                };
                byHand += spans() ? 1U : 0U;
            }
            const std::optional<std::size_t> counted = ofFill + byHand;
            // A template's count, else a rule's, else the project's; a rule selected decides the
            // severity, whatever gives the count.
            const board::RuleBounds bounds = inputs.clearances.ruleBounds(ConstraintType::MinResolvedSpokes, thermal.pad, thermal.zone, layer);
            const std::optional<board::RuleBound>& chosen = bounds.min ? bounds.min : bounds.opt ? bounds.opt : bounds.max;
            Requirement required{static_cast<double>(builtInSpokes), {SourceKind::BuiltIn, {}}, std::nullopt};
            if (thermal.vectors > 0) {
                required = Requirement{static_cast<double>(thermal.vectors), {SourceKind::Pad, {}}, chosen ? chosen->severity : std::nullopt};
            } else if (bounds.selected()) {
                if (!bounds.min) {
                    return;
                }
                required = requirementOf(*bounds.min);
            } else if (const auto& project = inputs.rules.fallbacks.projectLimits.minResolvedSpokes) {
                required = Requirement{static_cast<double>(*project), {SourceKind::Project, {}}, std::nullopt};
            }
            if (static_cast<double>(*counted) >= required.value) {
                return;
            }
            const Board& board = inputs.board;
            const Point2d at = positionOn(board, thermal.pad);
            const Reporting reporting = reportingOf(inputs, Check::StarvedThermal, required.severity);
            // Fixed roles: the zone, then the pad.
            drc::Violation violation = pairViolation(board, Check::StarvedThermal, reporting.severity, {thermal.zone, uuidOf(board, thermal.zone), at},
                                                     {thermal.pad, uuidOf(board, thermal.pad), at}, at, layer);
            violation.locations = {drc::Location{std::nullopt, at, layer, std::nullopt}};
            if (const auto name = drc::markerLayer(layer)) {
                violation.marker->layer = std::string(*name);
            }
            violation.measurement = drc::Measurement{static_cast<double>(*counted), required.value, false, drc::Unit::Count, required.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// The `track_dangling` violation of an end nothing connects, unless it is the second
        /// end of a track whose first is free too: a track has one, at the first free end.
        void reportEnd(std::size_t at, std::vector<drc::Violation>& found) const {
            const End& end = ends[at];
            if (endConnected[at] || (end.end && at > 0 && ends[at - 1].track == end.track && !endConnected[at - 1])) {
                return;
            }
            const board::ItemReference& track = nodes[end.track].reference;
            const Reporting reporting = reportingOf(inputs, Check::TrackDangling, std::nullopt);
            drc::Violation violation =
                itemViolation(inputs.board, Check::TrackDangling, reporting.severity, {track, uuidOf(inputs.board, track), end.point, drc::TrackEnd{end.end}});
            violation.locations.front().layer = stack[end.layer];
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// The anchors of `node` on the board, in the specification's order: a track's or routed
        /// arc's start and end, a via's position, a pad's distinct land centres on the nanometre
        /// grid by x and then y (none for a pad with no land), a graphic's (see graphicAnchors()),
        /// and the first vertex of a part of a fill, its holes adding none (none for a part with no
        /// copper).
        [[nodiscard]] std::vector<Point2d> anchorsOf(std::size_t node) const {
            const Board& board = inputs.board;
            const Node& at = nodes[node];
            if (at.polygon) {
                return at.copperless ? std::vector<Point2d>{} : std::vector{firstVertex(node)};
            }
            if (at.graphic) {
                return graphicAnchorsOn(board, at.reference, *shapeAt(board, at.reference));
            }
            if (const auto points = trackEnds(board, at.reference)) {
                return {(*points)[0], (*points)[1]};
            }
            if (!at.reference.child) {
                return {positionOn(board, at.reference)};
            }
            const auto& footprint = qicad::get<board::FootprintInstanceItem>(board.items()[at.reference.item]);
            std::vector<std::pair<std::int64_t, std::int64_t>> centres;
            for (const Point2d& centre : padLandCentres(qicad::get<board::PadItem>(footprint.footprint.items[*at.reference.child]), footprint, stack)) {
                centres.emplace_back(std::llround(centre.x() / nanometre), std::llround(centre.y() / nanometre));
            }
            std::ranges::sort(centres);
            centres.erase(std::ranges::unique(centres).begin(), centres.end());
            std::vector<Point2d> out;
            for (const auto& [x, y] : centres) {
                out.push_back({static_cast<double>(x) * nanometre, static_cast<double>(y) * nanometre});
            }
            return out;
        }

        /// The anchors of a net's connected components, and which component each anchor is in,
        /// by position among them.
        struct NetApart {
            std::vector<Anchor> anchors;
            std::vector<std::size_t> groupOf;
            std::size_t groups = 0;
        };

        /// The links that join the components of `net` into one, in order: the tree of least
        /// length between their anchors, equally long links decided by their ends' keys (see
        /// before()).  Borůvka's way: each round, each component finds its shortest link to
        /// another, by its anchors looking ever further until they find one.  The largest need
        /// not look, as each of the others finds its own.
        [[nodiscard]] static std::vector<Link> joiningLinks(const NetApart& net) {
            const std::vector<Anchor>& anchors = net.anchors;
            std::vector<geo::Box2d> boxes;
            boxes.reserve(anchors.size());
            geo::Box2d all{anchors.front().point, anchors.front().point};
            for (const Anchor& anchor : anchors) {
                boxes.push_back({anchor.point, anchor.point});
                all = geo::Box2d{Point2d{std::min(all.start.x(), anchor.point.x()), std::min(all.start.y(), anchor.point.y())},
                                 Point2d{std::max(all.end.x(), anchor.point.x()), std::max(all.end.y(), anchor.point.y())}};
            }
            const double furthest = (all.end - all.start).magnitude() + firstReach;
            const geo::BoxTree<2, double> tree(boxes);
            std::vector<Link> out;
            Groups joined(net.groups);
            std::size_t apart = net.groups;
            while (apart > 1) {
                std::vector<std::size_t> sizes(net.groups);
                for (const std::size_t group : net.groupOf) {
                    ++sizes[joined.root(group)];
                }
                const auto largest = static_cast<std::size_t>(std::ranges::max_element(sizes) - sizes.begin());
                std::vector<std::optional<Link>> best(net.groups);
                for (std::size_t i = 0; i < anchors.size(); ++i) {
                    const std::size_t group = joined.root(net.groupOf[i]);
                    if (group == largest) {
                        continue;
                    }
                    std::optional<Link>& nearest = best[group];
                    for (double reach = nearest ? nearest->distance : firstReach;; reach = std::min(reach * 2.0, furthest)) {
                        const Vector2d margin{reach, reach};
                        (void)tree.anyOverlapping(geo::Box2d{boxes[i].start - margin, boxes[i].end + margin}, [&](std::size_t j) {
                            if (joined.root(net.groupOf[j]) != group) {
                                if (const Link link = linkBetween(anchors, i, j); !nearest || before(anchors, link, *nearest)) {
                                    nearest = link;
                                }
                            }
                            return false;
                        });
                        if ((nearest && nearest->distance <= reach) || reach >= furthest) {
                            break;
                        }
                    }
                }
                bool any = false;
                for (const auto& link : best) {
                    if (link && joined.join(net.groupOf[link->from], net.groupOf[link->to])) {
                        out.push_back(*link);
                        --apart;
                        any = true;
                    }
                }
                if (!any) {
                    break;
                }
            }
            std::ranges::sort(out, [&](const Link& a, const Link& b) { return before(anchors, a, b); });
            return out;
        }

        /// The `unconnected_items` violation of `link`: the item of its source anchor, the one of
        /// lower key, then that of its target; a location at each anchor, and the marker at the
        /// source's, on no layer.
        void reportLink(const NetApart& net, const Link& link, std::vector<drc::Violation>& found) const {
            const Board& board = inputs.board;
            const Anchor& source = net.anchors[link.from];
            const Anchor& target = net.anchors[link.to];
            drc::Violation violation;
            violation.check = Check::UnconnectedItems;
            violation.severity = inputs.rules.checks.at(Check::UnconnectedItems);
            for (const Anchor* end : {&source, &target}) {
                const board::ItemReference& reference = nodes[end->node].reference;
                violation.items.push_back({reference, end->uuid, drc::WholeItem{}, netOf(board, reference)});
            }
            violation.locations = {{0, source.point, std::nullopt, std::nullopt}, {1, target.point, std::nullopt, std::nullopt}};
            const std::array uuids{source.uuid, target.uuid};
            violation.marker = markerOf(Check::UnconnectedItems, source.point, uuids);
            finish(inputs, std::move(violation), false, found);
        }
    };

    bool ConnectivityChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::UnconnectedItems:
            case Check::TrackDangling:
            case Check::IsolatedCopper:
            case Check::StarvedThermal:
                return true;
            default:
                return false;
        }
    }

    ConnectivityChecks::ConnectivityChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        const board::SpatialIndex& index = inputs.index;
        data.layers.resize(stack.size());
        const bool unconnected = data.runs(Check::UnconnectedItems);
        const bool isolated = data.runs(Check::IsolatedCopper);
        const bool dangling = data.runs(Check::TrackDangling);
        const bool thermals = data.runs(Check::StarvedThermal);
        if (stack.empty() || (!unconnected && !isolated && !dangling && !thermals)) {
            return;
        }

        // The tracks, routed arcs, vias and pads.
        const auto addItem = [&](const board::ItemReference& reference) {
            data.nodeAt.emplace(reference, data.nodes.size());
            data.nodes.push_back({reference, netOf(board, reference), std::nullopt});
        };
        for (std::size_t i = 0; i < board.items().size(); ++i) {
            const board::Item& item = board.items()[i];
            if (qicad::holdsAlternative<board::SegmentItem>(item) || qicad::holdsAlternative<board::TrackArcItem>(item) || qicad::holdsAlternative<board::ViaItem>(item)) {
                addItem({i, std::nullopt});
            } else if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                const auto& children = footprint->footprint.items;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    if (qicad::holdsAlternative<board::PadItem>(children[c])) {
                        addItem({i, c});
                    }
                }
            }
        }
        // The copper graphics, which connect as tracks do.
        for (const std::string& layer : stack) {
            for (const auto& entry : index.entries(layer)) {
                if (!data.nodeAt.contains(entry.reference) && shapeAt(board, entry.reference)) {
                    addItem(entry.reference);
                    data.nodes.back().graphic = true;
                }
            }
        }
        // The parts of fills on the layers of the stack: of zones with a net, and for
        // `isolated_copper` alone, of netless zones, which connect nothing.  A thieving zone's
        // fill is no conductor.
        std::vector<std::vector<std::size_t>> partsByLayer(stack.size());
        for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
            const board::ItemReference reference{zone.itemIndex(), zone.childIndex()};
            const std::string net = zone->effectiveNet() ? zone->effectiveNet()->name : std::string();
            const auto* fill = inputs.fills.find(board.itemIds()[reference.item], reference.child);
            if (ruleArea(*zone) || zone->isThieving() || !fill || (net.empty() && !isolated)) {
                continue;
            }
            const Matrix3x3d frame = zoneFrame(board, reference, *zone);
            for (std::size_t p = 0; p < fill->polygons.size(); ++p) {
                const board::FilledPolygon& polygon = fill->polygons[p];
                const auto on = std::ranges::find_if(stack, [&](const std::string& layer) { return fillOnLayer(polygon, *zone, layer); });
                if (polygon.shape.loops.empty() || on == stack.end()) {
                    continue;
                }
                const auto layer = static_cast<std::size_t>(on - stack.begin());
                partsByLayer[layer].push_back(data.nodes.size());
                data.nodes.push_back({reference, net, p, layer, polygon.shape.boundingBox().transformed(frame).boundingBox()});
            }
        }
        for (const auto& parts : partsByLayer) {
            std::map<board::ItemReference, std::size_t> perZone;
            for (const std::size_t part : parts) {
                ++perZone[data.nodes[part].reference];
            }
            for (const std::size_t part : parts) {
                data.nodes[part].alone = perZone.at(data.nodes[part].reference) == 1;
            }
        }
        data.groups = Groups(data.nodes.size());

        // Pads of one jumper group of a footprint are joined inside it, as are pads with one
        // number where it says duplicates are jumpers, whatever nets they are on.
        for (std::size_t i = 0; i < board.items().size(); ++i) {
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&board.items()[i]);
            if (!footprint) {
                continue;
            }
            const auto& children = footprint->footprint.items;
            std::vector<std::vector<std::string>> jumpers;
            for (const auto& group : footprint->footprint.jumperPadGroups) {
                jumpers.emplace_back(group.begin(), group.end());
            }
            if (footprint->footprint.duplicatePadNumbersAreJumpers.value_or(false)) {
                std::set<std::string> numbers;
                for (const auto& child : children) {
                    if (const auto* pad = qicad::getIf<board::PadItem>(&child); pad && !pad->number.empty()) {
                        numbers.insert(pad->number);
                    }
                }
                for (const auto& number : numbers) {
                    jumpers.push_back({number});
                }
            }
            for (const auto& group : jumpers) {
                std::optional<std::size_t> first;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    const auto* pad = qicad::getIf<board::PadItem>(&children[c]);
                    if (!pad || std::ranges::find(group, pad->number) == group.end()) {
                        continue;
                    }
                    const std::size_t node = data.nodeAt.at({i, c});
                    if (first) {
                        data.groups.join(*first, node);
                    } else {
                        first = node;
                    }
                }
            }
        }

        // Boxes widened by this much, lest rounding part what only meets.
        const Vector2d meets{meeting, meeting};
        // The box of each zone's outline, if it has one.
        std::map<board::ItemReference, std::optional<geo::Box2d>> outlineAt;
        for (std::size_t l = 0; l < stack.size(); ++l) {
            const std::string& layer = stack[l];
            LayerWork& work = data.layers[l];
            const auto itemNode = [&](const board::SpatialIndex::Entry& entry) -> std::optional<std::size_t> {
                const auto found = data.nodeAt.find(entry.reference);
                return found == data.nodeAt.end() ? std::nullopt : std::optional(found->second);
            };
            // Items of one net that may touch, whose groups only `unconnected_items` asks.
            if (unconnected) {
                index.forEachPair(layer, meeting, [&](const board::SpatialIndex::Entry& a, const board::SpatialIndex::Entry& b) {
                    if (a.net == b.net && !index.netName(a.net).empty()) {
                        if (const auto first = itemNode(a), second = itemNode(b); first && second) {
                            work.pairs.push_back({*first, *second});
                        }
                    }
                });
            }
            // Parts of fills of a net, against the items of their net they may touch, and the
            // parts of fills of their net they may meet: for thermals, what each is joined to.
            const std::vector<std::size_t>& parts = partsByLayer[l];
            if (unconnected || isolated || thermals) {
                work.parts = parts;
                for (std::size_t k = 0; k < parts.size(); ++k) {
                    const Node& part = data.nodes[parts[k]];
                    if (part.net.empty()) {
                        continue;
                    }
                    for (const auto& entry : index.overlapping(layer, geo::Box2d{part.box.start - meets, part.box.end + meets})) {
                        if (const auto node = itemNode(entry); node && index.netName(entry.net) == part.net) {
                            work.pairs.push_back({parts[k], *node});
                        }
                    }
                    for (std::size_t j = k + 1; j < parts.size(); ++j) {
                        const Node& other = data.nodes[parts[j]];
                        if (other.net == part.net && gapBetween(part.box, other.box) <= meeting) {
                            work.pairs.push_back({parts[k], parts[j]});
                        }
                    }
                }
            }
            // Each end of each track or routed arc here, and what may connect it: tracks, routed
            // arcs, vias, pads and parts of fills of its net, netless with netless.  A track keeps
            // what it touches of another named net as well, a short connecting it as far as being
            // left dangling goes, though not as far as the ratsnest goes.
            if (dangling) {
                for (const auto& entry : index.entries(layer)) {
                    const auto points = trackEnds(board, entry.reference);
                    if (!points) {
                        continue;
                    }
                    const std::size_t track = data.nodeAt.at(entry.reference);
                    const board::Item& item = board.items()[entry.reference.item];
                    const auto* segment = qicad::getIf<board::SegmentItem>(&item);
                    const double width = segment ? segment->width.value_or(0.0) : qicad::get<board::TrackArcItem>(item).width.value_or(0.0);
                    const double radius = std::max(width, 0.0) / 2.0;
                    for (std::size_t e = 0; e < 2; ++e) {
                        End end{track, e == 1, (*points)[e], radius, l, {}};
                        const Vector2d margin = Vector2d{radius, radius} + meets;
                        const geo::Box2d box{(*points)[e] - margin, (*points)[e] + margin};
                        const bool named = !data.nodes[track].net.empty();
                        for (const auto& other : index.overlapping(layer, box)) {
                            const bool joins = other.net == entry.net || (named && !index.netName(other.net).empty());
                            if (const auto node = itemNode(other); node && *node != track && joins) {
                                end.near.push_back(*node);
                            }
                        }
                        for (const std::size_t part : parts) {
                            if (named && !data.nodes[part].net.empty() && gapBetween(data.nodes[part].box, box) <= 0.0) {
                                end.near.push_back(part);
                            }
                        }
                        work.ends.push_back(data.ends.size());
                        data.ends.push_back(std::move(end));
                    }
                }
            }
            // The pads of each zone's net within its outline's box, which connect to it by thermal
            // reliefs with a gap, on a layer it has a fill on; and what of its net may bridge each
            // gap by hand.
            if (thermals) {
                std::set<board::ItemReference> filled;
                for (const std::size_t part : parts) {
                    if (!data.nodes[part].net.empty()) {
                        filled.insert(data.nodes[part].reference);
                    }
                }
                for (const board::ItemReference& reference : filled) {
                    const board::ZoneItem& zone = *zoneAt(board, reference);
                    if ((zone.attributes && zone.attributes->teardrop) || !takesLayer(zone.layers, layer)) {
                        continue;
                    }
                    auto [outline, added] = outlineAt.try_emplace(reference);
                    if (added) {
                        const BRep2d shape = placedShape(zoneOutline(zone), zoneFrame(board, reference, zone));
                        if (!shape.loops.empty()) {
                            outline->second = shape.boundingBox();
                        }
                    }
                    if (!outline->second) {
                        continue;
                    }
                    const ZoneSettings settings = settingsOf(zone, inputs.environment);
                    const std::string net = zone.effectiveNet()->name;
                    for (const auto& entry : index.overlapping(layer, geo::Box2d{outline->second->start - meets, outline->second->end + meets})) {
                        if (!entry.reference.child || index.netName(entry.net) != net) {
                            continue;
                        }
                        const auto& footprint = qicad::get<board::FootprintInstanceItem>(board.items()[entry.reference.item]);
                        const auto* pad = qicad::getIf<board::PadItem>(&footprint.footprint.items[*entry.reference.child]);
                        if (!pad || padConnection(inputs.clearances, stack, *pad, footprint, zone, settings, reference, entry.reference, layer) != Connection::Thermal) {
                            continue;
                        }
                        const double gap = padThermalGap(inputs.clearances, stack, *pad, settings, reference, entry.reference, layer);
                        if (gap <= 0.0) {
                            continue;
                        }
                        ThermalPad thermal{reference, entry.reference, gap, {}, {}, thermalVectors(*pad, stack, layer)};
                        for (const std::size_t part : parts) {
                            if (data.nodes[part].reference == reference && gapBetween(data.nodes[part].box, entry.box) <= gap + meeting) {
                                thermal.parts.push_back(part);
                            }
                        }
                        const Vector2d across = Vector2d{gap, gap} + meets;
                        for (const auto& other : index.overlapping(layer, geo::Box2d{entry.box.start - across, entry.box.end + across})) {
                            if (other.net != entry.net || other.reference == entry.reference) {
                                continue;
                            }
                            if (const auto bridge = bridgeAt(board, other.reference)) {
                                thermal.bridges.push_back(*bridge);
                            }
                        }
                        thermal.box = geo::Box2d{entry.box.min() - across, entry.box.max() + across};
                        for (const Bridge& bridge : thermal.bridges) {
                            for (const Point2d& point : bridge.points) {
                                thermal.box = geo::Box2d{Point2d{std::min(thermal.box.start.x(), point.x() - meeting), std::min(thermal.box.start.y(), point.y() - meeting)},
                                                         Point2d{std::max(thermal.box.end.x(), point.x() + meeting), std::max(thermal.box.end.y(), point.y() + meeting)}};
                            }
                        }
                        work.thermals.push_back(std::move(thermal));
                    }
                }
            }
        }
        data.endConnected.assign(data.ends.size(), 0);
        const DrcScope* scope = inputs.scope;
        for (std::size_t l = 0; l < stack.size(); ++l) {
            LayerWork& work = data.layers[l];
            const std::string& layer = stack[l];
            work.pairWork = KeptWork(inputs, RuleWork::Connection, layer, work.pairs.size(), [&](std::size_t k) { return WorkKey{data.keyOf(work.pairs[k].a), data.keyOf(work.pairs[k].b)}; },
                                     [&](std::size_t k) { return data.wasPair(work.pairs[k], layer); });
            // An end is joined by any one thing of many, any of which may have gone.
            const auto endOf = [&](std::size_t k) {
                const End& end = data.ends[work.ends[k]];
                const board::ItemReference& track = data.nodes[end.track].reference;
                return WorkKey{track, board::ItemReference{track.item, std::nullopt, end.end ? 1U : 0U}};
            };
            work.endWork = KeptWork(inputs, RuleWork::TrackEnds, layer, work.ends.size(), endOf, [&, endOf](std::size_t k) -> std::optional<DrcScope::Was> {
                const WorkKey key = endOf(k);
                if (!scope->stands(key.a)) {
                    return std::nullopt;
                }
                const End& end = data.ends[work.ends[k]];
                const auto disturbed = [&](const End& one) {
                    const Vector2d margin = Vector2d{one.radius, one.radius} + meets;
                    return scope->disturbed(layer, geo::Box2d{one.point - margin, one.point + margin});
                };
                // What joins both ends joins one of them, so they are judged together.
                const std::size_t other = end.end ? work.ends[k] - 1 : work.ends[k] + 1;
                return disturbed(end) || disturbed(data.ends[other]) ? std::nullopt : scope->was(key.a, layer, key.b, layer);
            });
            const auto thermalOf = [&](std::size_t k) { return WorkKey{work.thermals[k].zone, work.thermals[k].pad}; };
            work.thermalWork = KeptWork(inputs, RuleWork::Thermal, layer, work.thermals.size(), thermalOf, [&, thermalOf](std::size_t k) -> std::optional<DrcScope::Was> {
                const WorkKey key = thermalOf(k);
                if (!scope->stands(key.a) || !scope->stands(key.b) || scope->disturbed(layer, work.thermals[k].box)) {
                    return std::nullopt;
                }
                return DrcScope::Was{{scope->before(key.a), scope->before(key.b)}};
            });
        }
        if (unconnected) {
            std::set<std::string> nets;
            for (const Node& node : data.nodes) {
                if (!node.net.empty()) {
                    nets.insert(node.net);
                }
            }
            data.nets = nets.size();
        }
    }

    ConnectivityChecks::~ConnectivityChecks() = default;

    std::size_t ConnectivityChecks::total() const noexcept {
        const Data& data = *_data;
        std::size_t out = data.ends.size() + data.nets;
        for (const LayerWork& work : data.layers) {
            out += work.pairs.size() + work.parts.size() + work.ends.size() + work.thermals.size();
        }
        return out;
    }

    std::vector<std::size_t> ConnectivityChecks::itemsOn(std::size_t layer) const {
        const Data& data = *_data;
        const LayerWork& work = data.layers[layer];
        std::vector<std::size_t> out;
        // A part of a fill alone on the layer is the whole of its zone's copper there, which
        // is drawn once for every check; the others are made from the zone's fill.
        const auto add = [&](std::size_t node) {
            if (!data.nodes[node].polygon || data.nodes[node].alone) {
                out.push_back(data.nodes[node].reference.item);
            }
        };
        for (std::size_t k = 0; k < work.pairs.size(); ++k) {
            if (!work.pairWork.stands(k)) {
                add(work.pairs[k].a);
                add(work.pairs[k].b);
            }
        }
        for (std::size_t k = 0; k < work.ends.size(); ++k) {
            if (!work.endWork.stands(k)) {
                for (const std::size_t node : data.ends[work.ends[k]].near) {
                    add(node);
                }
            }
        }
        for (std::size_t k = 0; k < work.thermals.size(); ++k) {
            if (work.thermalWork.stands(k)) {
                continue;
            }
            const ThermalPad& thermal = work.thermals[k];
            out.push_back(thermal.pad.item);
            out.push_back(thermal.zone.item);
            for (const std::size_t part : thermal.parts) {
                add(part);
            }
            for (const Bridge& bridge : thermal.bridges) {
                out.push_back(bridge.reference.item);
            }
        }
        return out;
    }

    bool ConnectivityChecks::worksOn(std::size_t layer) const {
        const LayerWork& work = _data->layers[layer];
        return !work.pairs.empty() || !work.parts.empty() || !work.ends.empty() || !work.thermals.empty();
    }

    bool ConnectivityChecks::compareOn(std::size_t l, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        LayerWork& work = data.layers[l];
        const std::string& layer = data.stack[l];
        const DrcInputs& inputs = data.inputs;

        // The parts of fills here, as the board has them, and lands with holes whole across them,
        // as ordinary connectivity takes them: made where they stay.
        const auto madeFrom = [&](const std::set<std::size_t>& nodes, const LayerCopper& from) {
            std::map<std::size_t, LayerItem> out;
            std::vector<std::size_t> making;
            for (const std::size_t at : nodes) {
                const Node& node = data.nodes[at];
                const auto item = from.find(node.reference);
                const bool holed = !node.polygon && item != from.end() && item->second.kind == CopperKind::Land && hasHole(item->second.shape);
                if (holed || (node.polygon && (!node.alone || item == from.end()))) {
                    out[at];
                    making.push_back(at);
                }
            }
            threadPool().forEach(making.size(), [&](std::size_t k) {
                const Node& node = data.nodes[making[k]];
                if (node.polygon) {
                    prepareItem(out.at(making[k]), data.partShape(node), CopperKind::Zone);
                } else {
                    prepareItem(out.at(making[k]), solidLand(from.at(node.reference).shape), CopperKind::Land);
                }
            });
            return out;
        };
        // Those of what is to be compared, and not of what stands.
        std::set<std::size_t> needed;
        for (std::size_t k = 0; k < work.pairs.size(); ++k) {
            if (!work.pairWork.stands(k)) {
                needed.insert(work.pairs[k].a);
                needed.insert(work.pairs[k].b);
            }
        }
        for (std::size_t k = 0; k < work.ends.size(); ++k) {
            if (!work.endWork.stands(k)) {
                needed.insert(data.ends[work.ends[k]].near.begin(), data.ends[work.ends[k]].near.end());
            }
        }
        for (std::size_t k = 0; k < work.thermals.size(); ++k) {
            if (!work.thermalWork.stands(k)) {
                needed.insert(work.thermals[k].parts.begin(), work.thermals[k].parts.end());
            }
        }
        const std::map<std::size_t, LayerItem> made = madeFrom(needed, copper);

        // What connects: whatever of one net touches, at an edge or a point being enough.
        const auto joined = [&](std::size_t k) { return work.pairWork.value(k) != 0; };
        const auto compare = [&](std::size_t k, std::vector<drc::Violation>&) {
            const Pair& pair = work.pairs[k];
            const LayerItem* a = data.bodyOf(pair.a, copper, made);
            const LayerItem* b = data.bodyOf(pair.b, copper, made);
            work.pairWork.note(k, a && b && touching(*a, *b) ? 1 : 0);
        };
        if (!inBatches(inputs, report, work.pairWork, compare, advanced)) {
            return false;
        }

        // Of the parts of fills here, which reach copper of their net, joined with those they meet.
        std::map<std::size_t, std::size_t> local;
        for (std::size_t k = 0; k < work.parts.size(); ++k) {
            local.emplace(work.parts[k], k);
        }
        Groups met(work.parts.size());
        std::vector<char> reaches(work.parts.size());
        // What each part is joined to, items and parts.
        std::vector<std::set<std::size_t>> partners(work.parts.size());
        for (std::size_t k = 0; k < work.pairs.size(); ++k) {
            if (!joined(k)) {
                continue;
            }
            const Pair& pair = work.pairs[k];
            data.groups.join(pair.a, pair.b);
            for (const auto& [part, other] : {std::pair{pair.a, pair.b}, std::pair{pair.b, pair.a}}) {
                if (const auto at = local.find(part); at != local.end()) {
                    partners[at->second].insert(other);
                }
            }
            const bool first = data.nodes[pair.a].polygon.has_value();
            const bool second = data.nodes[pair.b].polygon.has_value();
            if (first && second) {
                met.join(local.at(pair.a), local.at(pair.b));
            } else if (first || second) {
                reaches[local.at(first ? pair.a : pair.b)] = 1;
            }
        }
        std::vector<char> groupReaches(work.parts.size());
        for (std::size_t k = 0; k < work.parts.size(); ++k) {
            if (reaches[k]) {
                groupReaches[met.root(k)] = 1;
            }
        }
        // Each part that reaches nothing is an island, a pour none of whose parts reach anything
        // included; but a teardrop is part of what it joins, and has none.  Nor is a part with no
        // copper as it is drawn, which touches nothing, so is among these.
        std::vector<std::size_t> islands;
        for (std::size_t k = 0; k < work.parts.size(); ++k) {
            if (groupReaches[met.root(k)]) {
                continue;
            }
            Node& part = data.nodes[work.parts[k]];
            const LayerItem* body = data.bodyOf(work.parts[k], copper, made);
            if (body ? body->shape.loops.empty() : data.partShape(part).loops.empty()) {
                part.copperless = true;
                continue;
            }
            const board::ZoneItem& zone = *zoneAt(inputs.board, part.reference);
            if (!(zone.attributes && zone.attributes->teardrop)) {
                islands.push_back(work.parts[k]);
            }
        }
        const bool isolated = data.runs(Check::IsolatedCopper);
        const auto foundIsland = [&](std::size_t k, std::vector<drc::Violation>& found) {
            if (isolated) {
                data.reportIsland(islands[k], found);
            }
        };
        if (!inBatches(inputs, report, islands.size(), foundIsland, advanced)) {
            return false;
        }
        advanced(work.parts.size() - islands.size());

        const auto lookAtEnd = [&](std::size_t k, std::vector<drc::Violation>&) { work.endWork.note(k, data.endsJoined(work.ends[k], copper, made)); };
        // A part joined to exactly one other thing, for thermals: a pad's spokes to it count only
        // where it has no others.
        std::set<std::size_t> single;
        for (std::size_t k = 0; k < work.parts.size(); ++k) {
            if (partners[k].size() == 1) {
                single.insert(work.parts[k]);
            }
        }
        if (!inBatches(inputs, report, work.endWork, lookAtEnd, advanced)) {
            return false;
        }
        for (std::size_t k = 0; k < work.ends.size(); ++k) {
            const std::size_t at = work.ends[k];
            if (!data.ends[at].end && at + 1 < data.ends.size()) {
                data.endConnected[at] = (work.endWork.value(k) & 1) != 0 ? 1 : 0;
                data.endConnected[at + 1] = (work.endWork.value(k) & 2) != 0 ? 1 : 0;
            }
        }
        // A relief that stands but for which parts are joined to one thing alone, which can change
        // from afar, is looked at after all, with what was not drawn for it.
        std::vector<std::size_t> late;
        std::set<std::size_t> lateParts;
        for (std::size_t k = 0; k < work.thermals.size(); ++k) {
            if (work.thermalWork.stands(k) && data.spokesTo(work.thermals[k], single, &layer) != work.thermalWork.value(k)) {
                work.thermalWork.recheck(k);
                late.push_back(work.thermals[k].pad.item);
                late.push_back(work.thermals[k].zone.item);
                for (const Bridge& bridge : work.thermals[k].bridges) {
                    late.push_back(bridge.reference.item);
                }
                lateParts.insert(work.thermals[k].parts.begin(), work.thermals[k].parts.end());
            }
        }
        // All of what those need, so that each relief has it in one place or the other.
        std::ranges::sort(late);
        late.erase(std::ranges::unique(late).begin(), late.end());
        const LayerCopper lateCopper = late.empty() ? LayerCopper{} : copperOn(inputs, layer, late, report.warnings);
        const std::map<std::size_t, LayerItem> lateMade = madeFrom(lateParts, lateCopper);
        const auto lookAtThermal = [&](std::size_t k, std::vector<drc::Violation>& found) {
            const ThermalPad& thermal = work.thermals[k];
            const bool isLate = std::ranges::binary_search(late, thermal.pad.item) && std::ranges::binary_search(late, thermal.zone.item) &&
                                std::ranges::all_of(thermal.bridges, [&](const Bridge& bridge) { return std::ranges::binary_search(late, bridge.reference.item); }) &&
                                std::ranges::all_of(thermal.parts, [&](std::size_t part) { return lateParts.contains(part); });
            data.lookAtThermal(thermal, layer, isLate ? lateCopper : copper, isLate ? lateMade : made, single, found);
            work.thermalWork.note(k, *data.spokesTo(thermal, single, nullptr));
        };
        return inBatches(inputs, report, work.thermalWork, lookAtThermal, advanced);
    }

    bool ConnectivityChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        const DrcInputs& inputs = data.inputs;
        if (data.runs(Check::TrackDangling)) {
            if (!inBatches(inputs, report, data.ends.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.reportEnd(k, found); }, advanced)) {
                return false;
            }
        } else {
            advanced(data.ends.size());
        }
        if (!data.runs(Check::UnconnectedItems)) {
            return true;
        }

        // Each net's connected components that have anchors, all of which are to be joined, with a
        // pad or without; netless copper needs nothing.
        std::vector<std::vector<Point2d>> anchors(data.nodes.size());
        for (std::size_t node = 0; node < data.nodes.size(); ++node) {
            if (!data.nodes[node].net.empty()) {
                anchors[node] = data.anchorsOf(node);
            }
        }
        std::map<std::string, std::map<std::size_t, std::size_t>> components;
        for (std::size_t node = 0; node < data.nodes.size(); ++node) {
            if (!anchors[node].empty()) {
                auto& groups = components[data.nodes[node].net];
                groups.try_emplace(data.groups.root(node), groups.size());
            }
        }
        std::map<std::string, std::size_t> netAt;
        std::vector<Data::NetApart> nets;
        for (const auto& [name, groups] : components) {
            if (groups.size() > 1) {
                netAt.emplace(name, nets.size());
                nets.push_back({{}, {}, groups.size()});
            }
        }
        advanced(data.nets - nets.size());
        if (nets.empty()) {
            return true;
        }

        // Their anchors, each on the nanometre grid, as the file's coordinates are.
        const Board& board = inputs.board;
        for (std::size_t node = 0; node < data.nodes.size(); ++node) {
            const auto net = netAt.find(data.nodes[node].net);
            if (net == netAt.end() || anchors[node].empty()) {
                continue;
            }
            Data::NetApart& apart = nets[net->second];
            const std::size_t group = components.at(data.nodes[node].net).at(data.groups.root(node));
            const Uuid uuid = uuidOf(board, data.nodes[node].reference);
            for (std::size_t k = 0; k < anchors[node].size(); ++k) {
                const std::int64_t x = std::llround(anchors[node][k].x() / nanometre);
                const std::int64_t y = std::llround(anchors[node][k].y() / nanometre);
                apart.anchors.push_back({Point2d{static_cast<double>(x) * nanometre, static_cast<double>(y) * nanometre}, x, y, uuid, k, node});
                apart.groupOf.push_back(group);
            }
        }
        // A net to a thread, as there are few of them.
        std::vector<std::vector<drc::Violation>> found(nets.size());
        threadPool().forEach(nets.size(), [&](std::size_t k) {
            if (stopped(inputs) || nets[k].anchors.empty()) {
                return;
            }
            for (const Link& link : Data::joiningLinks(nets[k])) {
                data.reportLink(nets[k], link, found[k]);
            }
        });
        if (stopped(inputs)) {
            return false;
        }
        for (auto& some : found) {
            report.violations.insert(std::make_move_iterator(some.begin()), std::make_move_iterator(some.end()));
        }
        advanced(nets.size());
        return true;
    }

}  // namespace qicad::detail
