/// @file
/// Checking a board's items one at a time: how wide, long and sharply turned tracks are, how
/// big text is, what rules and keepouts do not allow, what rules assert, whether a via connects
/// to anything, and how narrow each net's copper gets.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/KeptRules.hpp"
#include "Detail/Layers.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/DimensionText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/ZoneIterator.hpp"

namespace qicad::detail {

    namespace {

        using customRules::ConstraintType;
        using customRules::ItemKind;
        using drc::Check;
        using geo::BRep2d;
        using SourceKind = drc::RequirementSource::Kind;

        /// Whether the copper at `reference` is a graphic shape, as connects, and not a barcode.
        bool shapeIsGraphic(const Board& board, const board::ItemReference& reference) {
            const board::Item& top = board.items()[reference.item];
            if (!reference.child) {
                return qicad::holdsAlternative<board::ShapeItem>(top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            return footprint && qicad::holdsAlternative<board::ShapeItem>(footprint->footprint.items[*reference.child]);
        }

        /// What arithmetic alone makes of an angle between directions on the board's grid, in
        /// degrees: far less than a nanometre turns a metre by.
        constexpr double angleNoise = 1e-9;
        /// The least width of the silkscreen's lines where the project gives none, in millimetres.
        constexpr double builtInSilkscreenLineWidth = 0.08;
        /// The width of an unfilled graphic stored without one, in millimetres.
        constexpr double defaultGraphicWidth = 0.1;
        /// A glyph whose area, thinned by half a minimum and thickened again, is more than this
        /// part of it more or less than before has strokes narrower than the minimum.
        constexpr double materialGlyphChange = 0.1;
        /// How far two edges of a boundary must turn from each other, as the sine of the angle, to
        /// be a corner: far less than a nanometre in a millimetre, and far more than rounding makes
        /// of where a shape's edges were split or joined.
        constexpr double leastCorner = 1e-6;
        /// How far from square a span may leave a curve, as a sine: only arithmetic's doing.
        constexpr double squareEnough = 1e-4;

        /// The bounds an item is held to.
        struct Limits {
            std::optional<Requirement> min;
            std::optional<Requirement> max;
        };

        /// What breaks `limits` of what measures `measured`, on the board's grid: the `min` if
        /// both do, as for `hole_size`.
        const Requirement* brokenBound(const Limits& limits, double measured, bool& maximum) {
            if (limits.min && onGrid(measured) < onGrid(limits.min->value)) {
                maximum = false;
                return &*limits.min;
            }
            if (limits.max && onGrid(measured) > onGrid(limits.max->value)) {
                maximum = true;
                return &*limits.max;
            }
            return nullptr;
        }

        /// A track or routed arc, as far as checking its size goes.
        struct Track {
            board::ItemReference reference;
            const std::string* layer = nullptr;
            std::optional<double> width;
            double length = 0.0;
            /// Where it is marked: a straight track's middle, and an arc's start.
            Point2d marked;
        };

        /// Two straight tracks of one net that meet, and the angle between them.
        struct Joint {
            board::ItemReference a;
            board::ItemReference b;
            std::string layer;
            Point2d point;
            double angle = 0.0;
        };

        /// A via, and how many layers it has been found connected on so far.
        struct Via {
            board::ItemReference reference;
            std::size_t connected = 0;
        };

        /// A via, on a layer of its span, and what there might connect to it.
        struct ViaOnLayer {
            std::size_t via = 0;
            /// Around it there, and what only meets it.
            geo::Box2d box;
            std::vector<board::ItemReference> near;
        };

        /// A keepout, and what is not allowed in it.
        struct Keepout {
            board::ItemReference reference;
            Uuid uuid;
            const board::ZoneKeepout* rules = nullptr;
            const StringList* layers = nullptr;
            LayerItem area;
            /// That area drawn in by clearanceEpsilon, which all but tracks and routed arcs are
            /// compared with, so that what only meets its outline, such as a fill cut back to it
            /// or a pad beside it, is not in it.
            LayerItem inner{};
        };

        /// What is on a layer that a keepout does not allow, if it overlaps.
        struct InKeepout {
            std::size_t keepout = 0;
            board::ItemReference reference;
            ItemKind kind{};
            /// A fill under the keepout's policy on copper pours.
            bool pour = false;
        };

        /// A footprint that a keepout does not allow, if what it has on one of `layers` meets it.
        struct FootprintInKeepout {
            std::size_t keepout = 0;
            std::size_t footprint = 0;
            const std::vector<std::string>* layers = nullptr;
        };

        /// The items of a net with copper on a layer that a neck can be made of.
        struct NetOnLayer {
            std::string net;
            std::vector<board::ItemReference> items;
        };

        /// One of those items, as a neck may hold it: a land with its hole filled in.
        struct NeckPart {
            board::ItemReference reference;
            const LayerItem* body = nullptr;
        };

        bool teardrop(const board::ZoneItem& zone) {
            return zone.attributes && zone.attributes->teardrop;
        }

        /// Whether the item at `reference` is a rule area.
        bool ruleAreaAt(const Board& board, const board::ItemReference& reference) {
            const board::Item& top = board.items()[reference.item];
            const auto* zone = qicad::getIf<board::ZoneItem>(&top);
            if (reference.child) {
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
                zone = footprint ? qicad::getIf<board::ZoneItem>(&footprint->footprint.items[*reference.child]) : nullptr;
            }
            return zone && ruleArea(*zone);
        }

        /// Whether `font` is drawn with a pen, and not as the outlines of its face.
        bool strokeFont(const Font& font) {
            return !font.face || font.face->empty() || *font.face == "KiCad Font" || *font.face == "Default Font";
        }

        /// The kinds a rule's `disallow` may name the item at `reference` by, other than `hole`,
        /// in the order they are looked at: first what it is most narrowly.
        std::vector<ItemKind> kindsOf(const Board& board, const board::ItemReference& reference) {
            const auto of = [](const auto& value) -> std::vector<ItemKind> {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem>) {
                    return {ItemKind::Track};
                } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                    const ItemKind type = value.type == board::ViaType::Micro    ? ItemKind::MicroVia
                                          : value.type == board::ViaType::Blind  ? ItemKind::BlindVia
                                          : value.type == board::ViaType::Buried ? ItemKind::BuriedVia
                                                                                 : ItemKind::ThroughVia;
                    return {type, ItemKind::Via};
                } else if constexpr (std::is_same_v<T, board::PadItem>) {
                    return {ItemKind::Pad};
                } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                    return ruleArea(value) ? std::vector<ItemKind>{} : std::vector{teardrop(value) ? ItemKind::Track : ItemKind::Zone};
                } else if constexpr (std::is_same_v<T, board::ShapeItem> || std::is_same_v<T, board::BarcodeItem>) {
                    return {ItemKind::Graphic};
                } else if constexpr (std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem> || std::is_same_v<T, board::DimensionItem> ||
                                     std::is_same_v<T, board::TableItem> || std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                    return {ItemKind::Text};
                } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                    return {ItemKind::Footprint};
                } else {
                    return {};
                }
            };
            const board::Item& top = board.items()[reference.item];
            if (!reference.child) {
                return qicad::visit(of, top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : std::vector<ItemKind>{};
        }

        /// Whether the item at `reference` is a via or a pad with a drill, which a rule's
        /// `disallow` may name as `hole` as well.
        bool drilledItem(const Board& board, const board::ItemReference& reference) {
            const board::Item& top = board.items()[reference.item];
            if (!reference.child) {
                return qicad::holdsAlternative<board::ViaItem>(top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            const auto* pad = footprint ? qicad::getIf<board::PadItem>(&footprint->footprint.items[*reference.child]) : nullptr;
            return pad && pad->drill;
        }

        /// The angle between two directions leaving one place, in degrees: 180 for a track
        /// running straight on, and 0 for one doubling back.
        double angleBetween(const Vector2d& a, const Vector2d& b) {
            const double across = a.x() * b.y() - a.y() * b.x();
            const double along = a.x() * b.x() + a.y() * b.y();
            return std::atan2(std::abs(across), along) * 180.0 / std::numbers::pi;
        }

        /// The ends of a straight track on the board.
        std::pair<Point2d, Point2d> endsOf(const board::SegmentItem& segment) {
            const Matrix3x3d frame = segment.position().matrix();
            return {geo::transformPoint(frame, Point2d{}), geo::transformPoint(frame, Point2d{segment.end})};
        }

        /// A place on the board's grid, or the difference of two: whole nanometres, so that whether
        /// tracks meet is exact.  Products of these fit a 64-bit integer on any board under 2 m.
        struct OnGrid {
            std::int64_t x = 0;
            std::int64_t y = 0;

            friend bool operator==(const OnGrid&, const OnGrid&) = default;
        };

        OnGrid gridPlace(const Point2d& point) {
            return {onGrid(point.x()), onGrid(point.y())};
        }

        OnGrid fromTo(const OnGrid& a, const OnGrid& b) {
            return {b.x - a.x, b.y - a.y};
        }

        std::int64_t crossed(const OnGrid& a, const OnGrid& b) {
            return a.x * b.y - a.y * b.x;
        }

        /// Where two straight tracks' centre lines meet and the angle they make there, if they
        /// meet at one place, exactly.  Each runs as it is stored, or back if the place is its
        /// stored end.  Sharing an end, that is a ray leaving it, whatever else they do.  Otherwise
        /// the place is inside one of them, and an angle above 90 degrees has 90 taken off it.
        /// Lines running along each other sharing no end have no one place, and a track of no
        /// length runs no way.
        std::optional<std::pair<Point2d, double>> meetingOf(const std::pair<Point2d, Point2d>& a, const std::pair<Point2d, Point2d>& b) {
            const OnGrid startA = gridPlace(a.first);
            const OnGrid endA = gridPlace(a.second);
            const OnGrid startB = gridPlace(b.first);
            const OnGrid endB = gridPlace(b.second);
            const Vector2d runA = a.second - a.first;
            const Vector2d runB = b.second - b.first;
            if (startA == endA || startB == endB) {
                return std::nullopt;
            }
            const auto at = [&](const Point2d& point, const Vector2d& alongA, const Vector2d& alongB) { return std::pair{point, angleBetween(alongA, alongB)}; };
            const Vector2d backA{-runA.x(), -runA.y()};
            const Vector2d backB{-runB.x(), -runB.y()};
            if (startA == startB) {
                return at(a.first, runA, runB);
            }
            if (startA == endB) {
                return at(a.first, runA, backB);
            }
            if (endA == startB) {
                return at(a.second, backA, runB);
            }
            if (endA == endB) {
                return at(a.second, backA, backB);
            }
            const OnGrid alongA = fromTo(startA, endA);
            const OnGrid alongB = fromTo(startB, endB);
            const OnGrid between = fromTo(startA, startB);
            std::int64_t denominator = crossed(alongA, alongB);
            std::int64_t onA = crossed(between, alongB);
            std::int64_t onB = crossed(between, alongA);
            if (denominator == 0) {
                return std::nullopt;
            }
            if (denominator < 0) {
                denominator = -denominator;
                onA = -onA;
                onB = -onB;
            }
            if (onA < 0 || onA > denominator || onB < 0 || onB > denominator) {
                return std::nullopt;
            }
            const double along = static_cast<double>(onA) / static_cast<double>(denominator);
            const double angle = angleBetween(onA == denominator ? backA : runA, onB == denominator ? backB : runB);
            return std::pair{Point2d{a.first.x() + runA.x() * along, a.first.y() + runA.y() * along}, angle > 90.0 ? angle - 90.0 : angle};
        }

        /// How many of `shape`'s loops turn the way the whole does, and how many the other.
        std::pair<std::size_t, std::size_t> loopsOf(const BRep2d& shape) {
            const bool forward = shape.signedArea() >= 0.0;
            std::pair<std::size_t, std::size_t> out;
            for (const auto& loop : shape.loops) {
                ++((loop.signedArea() >= 0.0) == forward ? out.first : out.second);
            }
            return out;
        }

        double crossOf(const Vector2d& a, const Vector2d& b) {
            return a.x() * b.y() - a.y() * b.x();
        }

        Vector2d unitOf(const Vector2d& v) {
            const double length = v.magnitude();
            return length > 0.0 ? Vector2d{v.x() / length, v.y() / length} : v;
        }

        geo::Box2d boxOf(const BRep2d::Edge& edge) {
            return std::visit([](const auto& e) { return geo::Box2d{e.boundingBox()}; }, edge);
        }

        /// What a neck can start from in a net's copper: a concave corner, where the boundary
        /// turns away from copper, or a curved edge that bends that way all along it.  These are
        /// the edges as a BRep holds them, curves and all, and no polygons made of them.
        struct NeckFeature {
            std::size_t loop = 0;
            /// The edge, or for a corner the edge it starts.
            std::size_t edge = 0;
            bool corner = false;
            /// A corner's place, or the least of a curve's box.
            Point2d point;
            geo::Box2d box;
            /// A curve, as measuring takes it.
            std::optional<LayerItem> curve{};
        };

        /// A net's copper, as a span across it has two sides.
        class NeckBoundary {
        public:
            explicit NeckBoundary(BRep2d copper) : _copper(std::move(copper)), _copperSide(_copper.signedArea() >= 0.0 ? 1.0 : -1.0) {}

            [[nodiscard]] const BRep2d& copper() const noexcept { return _copper; }

            /// The features in the order the boundary reaches them, each loop from its least and those
            /// by their least, so that this does not depend on where a loop happens to start.
            /// Copper is on the left of the way the boundary runs, so a concave one turns right.
            [[nodiscard]] std::vector<NeckFeature> features() const {
                const auto rank = [](const NeckFeature& feature) { return std::tuple{onGrid(feature.point.x()), onGrid(feature.point.y()), feature.loop, feature.edge, feature.corner}; };
                std::vector<std::vector<NeckFeature>> byLoop;
                for (std::size_t l = 0; l < _copper.loops.size(); ++l) {
                    std::vector<NeckFeature> onLoop;
                    const auto& edges = _copper.loops[l].edges;
                    for (std::size_t k = 0; k < edges.size(); ++k) {
                        const Point2d point = BRep2d::startPoint(edges[k]);
                        if (turnAt(l, k) < -leastCorner) {
                            onLoop.push_back({l, k, true, point, geo::Box2d{point, point}});
                        }
                        if (!std::holds_alternative<geo::Line2d>(edges[k]) && bendOf(edges[k]) < 0.0) {
                            BRep2d alone;
                            alone.loops.push_back({{edges[k]}});
                            const geo::Box2d box = boxOf(edges[k]);
                            onLoop.push_back({l, k, false, box.start, box, holeItem(std::move(alone))});
                        }
                    }
                    if (!onLoop.empty()) {
                        std::ranges::rotate(onLoop, std::ranges::min_element(onLoop, {}, rank));
                        byLoop.push_back(std::move(onLoop));
                    }
                }
                std::ranges::sort(byLoop, {}, [&](const std::vector<NeckFeature>& onLoop) { return rank(onLoop.front()); });
                std::vector<NeckFeature> out;
                for (auto& onLoop : byLoop) {
                    std::ranges::move(onLoop, std::back_inserter(out));
                }
                return out;
            }

            /// Which way the boundary turns going into edge `k` of loop `l`, as a sine: less than
            /// zero away from copper, more than zero round it, and nothing where it runs on.
            [[nodiscard]] double turnAt(std::size_t l, std::size_t k) const {
                const auto& edges = _copper.loops[l].edges;
                const Vector2d arriving = unitOf(BRep2d::runningAt(edges[(k + edges.size() - 1) % edges.size()], 1.0));
                const Vector2d leaving = unitOf(BRep2d::runningAt(edges[k], 0.0));
                return crossOf(arriving, leaving) * _copperSide;
            }

            /// Which way a curve bends overall: less than zero away from copper.
            [[nodiscard]] double bendOf(const BRep2d::Edge& edge) const {
                BRep2d::Loop closed;
                closed.edges.push_back(edge);
                closed.edges.emplace_back(geo::Line2d{BRep2d::endPoint(edge), BRep2d::startPoint(edge)});
                return closed.signedArea() * _copperSide;
            }

            /// Whether a span going `way` from `point`, on `feature`, is one a neck can have there.
            /// From a concave corner it has only to go into copper.  On a smooth stretch of a curve,
            /// it must also leave square to it, or the span shortens going one way or the other, and
            /// that is where it belongs.  From the end of a curve at a corner of the other sort,
            /// there is nothing concave for it to start from.
            [[nodiscard]] bool leavesFrom(const NeckFeature& feature, const Point2d& point, const Vector2d& way) const {
                const auto& edges = _copper.loops[feature.loop].edges;
                const auto intoFromCorner = [&](std::size_t k) {
                    const Vector2d arriving = BRep2d::runningAt(edges[(k + edges.size() - 1) % edges.size()], 1.0);
                    const Vector2d leaving = BRep2d::runningAt(edges[k], 0.0);
                    return crossOf(arriving, way) * _copperSide >= 0.0 || crossOf(leaving, way) * _copperSide >= 0.0;
                };
                if (feature.corner) {
                    return intoFromCorner(feature.edge);
                }
                const BRep2d::Edge& edge = edges[feature.edge];
                const double place = BRep2d::placeNearest(edge, point);
                const bool atStart = (point - BRep2d::startPoint(edge)).magnitude() <= meeting;
                const bool atEnd = (point - BRep2d::endPoint(edge)).magnitude() <= meeting;
                if (atStart || atEnd) {
                    const std::size_t vertex = atStart ? feature.edge : (feature.edge + 1) % edges.size();
                    const double turn = turnAt(feature.loop, vertex);
                    if (turn < -leastCorner) {
                        return intoFromCorner(vertex);
                    }
                    if (turn > leastCorner) {
                        return false;
                    }
                }
                const Vector2d running = unitOf(BRep2d::runningAt(edge, place));
                const Vector2d along = unitOf(way);
                return crossOf(running, along) * _copperSide > 0.0 && std::abs(running.x() * along.x() + running.y() * along.y()) <= squareEnough;
            }

            /// A place along the edge `edge` of the loop `loop`.
            struct Place {
                std::size_t loop = 0;
                std::size_t edge = 0;
                Point2d point;
            };

            /// Whether what lies each side of a span from `a` to `b` reaches further than `tested`
            /// along both axes.  Between two places on one loop, that is each way round it, a hole
            /// on either side being within what goes round it.  Between two loops, it is each of
            /// them whole, as if a hole were joined to what is round it by a bridge along the span:
            /// where else one lay would be no more than where it happened to be put.
            [[nodiscard]] bool dividesCopper(const Place& a, const Place& b, double tested) const {
                if (a.loop != b.loop) {
                    return reaches(_copper.loops[a.loop].boundingBox(), tested) && reaches(_copper.loops[b.loop].boundingBox(), tested);
                }
                return reachesRound(a, b, tested) && reachesRound(b, a, tested);
            }

        private:
            [[nodiscard]] static bool reaches(const geo::Box2d& box, double tested) {
                return box.end.x() - box.start.x() > tested && box.end.y() - box.start.y() > tested;
            }

            /// Whether going forward round a loop from `from` to `to` reaches far enough.
            [[nodiscard]] bool reachesRound(const Place& from, const Place& to, double tested) const {
                const auto& edges = _copper.loops[from.loop].edges;
                geo::Box2d box{from.point, from.point};
                const auto grow = [&](const geo::Box2d& part) {
                    box = {Point2d{std::min(box.start.x(), part.start.x()), std::min(box.start.y(), part.start.y())}, Point2d{std::max(box.end.x(), part.end.x()), std::max(box.end.y(), part.end.y())}};
                    return reaches(box, tested);
                };
                const auto partOf = [&](std::size_t edge, double start, double end) { return start < end ? boxOf(BRep2d::part(edges[edge], start, end)) : box; };
                const double placeFrom = BRep2d::placeNearest(edges[from.edge], from.point);
                const double placeTo = BRep2d::placeNearest(edges[to.edge], to.point);
                if (from.edge == to.edge && placeFrom <= placeTo) {
                    return grow(partOf(from.edge, placeFrom, placeTo));
                }
                if (grow(partOf(from.edge, placeFrom, 1.0))) {
                    return true;
                }
                for (std::size_t k = (from.edge + 1) % edges.size(); k != to.edge; k = (k + 1) % edges.size()) {
                    if (grow(boxOf(edges[k]))) {
                        return true;
                    }
                }
                return grow(partOf(to.edge, 0.0, placeTo));
            }

            BRep2d _copper;
            double _copperSide = 1.0;
        };

    }  // namespace

    bool glyphTooThin(const BRep2d& glyph, double minimum) {
        if (glyph.loops.empty()) {
            return false;
        }
        // Each pass offsets with square corners, as KiCad's does, and leaves a resolved shape, as
        // KiCad's simplifying does.  KiCad's offset approximates arcs to 0.02 mm; this one is
        // exact, curves and all.
        const BRep2d thinned = glyph.expanded(-minimum / 2.0, BRep2d::Join::square);
        if (loopsOf(thinned) != loopsOf(glyph)) {
            return true;
        }
        const BRep2d restored = thinned.expanded(minimum / 2.0, BRep2d::Join::square);
        const double whole = std::abs(glyph.signedArea());
        return std::abs(std::abs(restored.signedArea()) - whole) > materialGlyphChange * whole;
    }

    const qicad::Text* textOf(const board::Item& shown, const board::ItemReference& reference) {
        const auto of = [&](const auto& value) -> const qicad::Text* {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, board::TextItem> || std::is_same_v<T, board::TextBoxItem>) {
                return &value.text;
            } else if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                return value.drawn() ? &value.attributes.text : nullptr;
            } else if constexpr (std::is_same_v<T, board::FootprintText>) {
                return &value.attributes.text;
            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                return reference.cell ? &value.cells[*reference.cell].text : nullptr;
            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                return value.text ? &value.text->text : nullptr;
            } else {
                return nullptr;
            }
        };
        if (!reference.child) {
            return qicad::visit(of, shown);
        }
        const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&shown);
        return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : nullptr;
    }

    std::optional<std::string> soleLayerOf(const Board& board, const board::ItemReference& reference) {
        const board::Item& top = board.items()[reference.item];
        const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
        const auto of = [&](const auto& value) -> std::optional<std::string> {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                return value.layer();
            } else if constexpr (std::is_same_v<T, board::FootprintText> || std::is_same_v<T, board::FootprintProperty>) {
                return value.attributes.layer ? value.attributes.layer : footprint ? std::optional(footprint->layer()) : std::nullopt;
            } else if constexpr (std::is_same_v<T, board::DimensionItem> || std::is_same_v<T, board::TableItem>) {
                return value.layer;
            } else if constexpr (std::is_same_v<T, board::ViaItem> || std::is_same_v<T, board::PadItem> || std::is_same_v<T, board::ZoneItem>) {
                return std::nullopt;
            } else if constexpr (requires { value.layer(); }) {
                return value.layer();
            } else {
                return std::nullopt;
            }
        };
        if (!reference.child) {
            return qicad::visit(of, top);
        }
        return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : std::nullopt;
    }

    /// What the checks hold while they run.
    struct ItemChecks::Data {
        const DrcInputs& inputs;
        const std::vector<std::string>& stack;

        std::vector<Track> tracks;
        std::vector<Joint> joints;
        /// The items to ask how wide their lines are, and what their text measures.
        std::vector<board::ItemReference> texts;
        /// Every item, for what `disallow` and `assertion` rules say.
        std::vector<board::ItemReference> items;
        bool disallowRules = false;
        bool assertionRules = false;
        std::vector<Via> vias;
        /// By position in the stack.
        std::vector<std::vector<ViaOnLayer>> viasOn;
        std::vector<KeptWork> viaWork;
        std::vector<Keepout> keepouts;
        std::vector<std::vector<InKeepout>> inKeepouts;
        std::vector<KeptWork> keepoutWork;
        std::vector<FootprintInKeepout> footprintsInKeepouts;
        /// By keepout: the layers a footprint is tested on against it.
        std::vector<std::vector<std::string>> keepoutLayers;
        /// By position in the stack: what is to be looked at for necks, and each minimum anything
        /// asks, as each has a search of its own.
        std::vector<std::vector<NetOnLayer>> netsOn;
        std::vector<KeptWork> netWork;
        std::vector<double> connectionMinimums;
        /// What could not be drawn or found, while looking at items on several threads.
        mutable std::mutex problemsHeld;
        mutable std::vector<Error> problems{};

        [[nodiscard]] bool runs(Check check) const { return inputs.rules.checks.contains(check); }

        /// The project's limit `name`, if it gives one.
        [[nodiscard]] std::optional<Requirement> projectMinimum(const char* name) const {
            const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
            const auto found = limits.find(name);
            if (found == limits.end()) {
                return std::nullopt;
            }
            return Requirement{found->second, {SourceKind::Project, {}}, std::nullopt};
        }

        /// What lines on `layer` are to be, by `bounds` or else, on the silkscreen, by the
        /// project, whose limit had another name up to schema 3 of its board settings, else
        /// by what KiCad has for a project that gives none.
        [[nodiscard]] Limits lineWidthLimits(const board::RuleBounds& bounds, bool onSilk) const {
            Limits out = limitsOf(bounds, !onSilk ? nullptr : projectMinimum("min_silk_line_width") ? "min_silk_line_width" : "min_text_thickness");
            if (onSilk && !bounds.selected() && !out.min) {
                out.min = Requirement{builtInSilkscreenLineWidth, {SourceKind::BuiltIn, {}}, std::nullopt};
            }
            return out;
        }

        /// The bounds of `bounds`, or if no rule was selected the project's limit `name`, if it
        /// has one, which a selected rule replaces whichever of its values it states.
        [[nodiscard]] Limits limitsOf(const board::RuleBounds& bounds, const char* name) const {
            Limits out;
            if (!bounds.selected()) {
                if (name) {
                    out.min = projectMinimum(name);
                }
                return out;
            }
            if (bounds.min) {
                out.min = requirementOf(*bounds.min);
            }
            if (bounds.max) {
                out.max = requirementOf(*bounds.max);
            }
            return out;
        }

        /// A violation of one item, on the layer it is placed on if it has one, the item alone
        /// marked at `at`, or else where it is stored to be.
        [[nodiscard]] drc::Violation ofItem(Check check, Severity severity, const board::ItemReference& reference, drc::ItemPart part = drc::WholeItem{}, const std::optional<Point2d>& at = std::nullopt) const {
            drc::Violation out = itemViolation(inputs.board, check, severity, {reference, uuidOf(inputs.board, reference), at ? *at : positionOn(inputs.board, reference), part});
            out.locations.front().layer = soleLayerOf(inputs.board, reference);
            return out;
        }

        /// Adds a violation of `check` by the item at `reference`, if what it measures breaks `limits`.
        /// `setting`, where given, is the net-class setting whose implicit rule the check selects
        /// where no custom rule is (see selectNetClassRule()).
        void testItem(Check check, const board::ItemReference& reference, double measured, const Limits& limits, std::vector<drc::Violation>& found,
                      const std::optional<Point2d>& at = std::nullopt, std::string_view setting = {}, drc::Detail detail = drc::NoDetail{}) const {
            bool maximum = false;
            const Requirement* broken = brokenBound(limits, measured, maximum);
            if (!broken) {
                return;
            }
            const Reporting reporting = reportingOf(inputs, check, broken->severity);
            drc::Violation violation = ofItem(check, reporting.severity, reference, drc::WholeItem{}, at);
            violation.measurement = drc::Measurement{measured, broken->value, maximum, drc::Unit::Millimetres, broken->source};
            violation.detail = std::move(detail);
            if (!setting.empty()) {
                selectNetClassRule(inputs, violation, netOf(inputs.board, reference), setting);
            }
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        void checkTrack(const Track& track, std::vector<drc::Violation>& found) const {
            if (runs(Check::TrackWidth) && track.width) {
                testItem(Check::TrackWidth, track.reference, *track.width, limitsOf(inputs.clearances.ruleBounds(ConstraintType::TrackWidth, track.reference, *track.layer), "min_track_width"), found, track.marked,
                         "track_width");
            }
            if (runs(Check::TrackSegmentLength)) {
                testItem(Check::TrackSegmentLength, track.reference, track.length, limitsOf(inputs.clearances.ruleBounds(ConstraintType::TrackSegmentLength, track.reference, *track.layer), nullptr),
                         found, track.marked);
            }
        }

        /// Whether `point` is within the land of a pad on `layer`, its hole or not.
        [[nodiscard]] bool insidePad(const Point2d& point, const std::string& layer) const {
            for (const auto& entry : inputs.index.overlapping(layer, geo::Box2d{point, point})) {
                if (!entry.reference.child || copperKind(inputs.board, entry.reference) != CopperKind::Land) {
                    continue;
                }
                auto lands = BoardAccess::wholeLands(inputs.board, inputs.board.items()[entry.reference.item], layer, inputs.environment);
                if (!lands) {
                    noteProblem({lands.error().code, "item " + std::to_string(entry.reference.item) + "'s lands on " + drc::layerName(layer, inputs.board) + " could not be found, so a track angle there was measured regardless: " + lands.error().message});
                    continue;
                }
                for (auto& land : *lands) {
                    if (land.child == entry.reference.child && landHolds(holeItem(std::move(land.shape)), point)) {
                        return true;
                    }
                }
            }
            return false;
        }

        void noteProblem(Error problem) const {
            const std::scoped_lock lock(problemsHeld);
            problems.push_back(std::move(problem));
        }

        void checkJoint(const Joint& joint, std::vector<drc::Violation>& found) const {
            const Limits limits = limitsOf(inputs.clearances.ruleBounds(ConstraintType::TrackAngle, joint.a, joint.b, joint.layer), nullptr);
            const bool tooSharp = limits.min && joint.angle < limits.min->value - angleNoise;
            if (!tooSharp && !(limits.max && joint.angle > limits.max->value + angleNoise)) {
                return;
            }
            if (insidePad(joint.point, joint.layer)) {
                return;
            }
            const Requirement& broken = tooSharp ? *limits.min : *limits.max;
            // The marker's order: UUIDs ascending, or failing that, as on the board.
            Participant first{joint.a, uuidOf(inputs.board, joint.a), joint.point};
            Participant second{joint.b, uuidOf(inputs.board, joint.b), joint.point};
            if (std::tie(first.uuid, first.reference) > std::tie(second.uuid, second.reference)) {
                std::swap(first, second);
            }
            const Reporting reporting = reportingOf(inputs, Check::TrackAngle, broken.severity);
            drc::Violation violation = pairViolation(inputs.board, Check::TrackAngle, reporting.severity, first, second, joint.point, joint.layer);
            violation.measurement = drc::Measurement{joint.angle, broken.value, !tooSharp, drc::Unit::Degrees, broken.source};
            finish(inputs, std::move(violation), reporting.excluded, found);
        }

        /// Whether a graphic without a fill is one whose file means it to be solid, as older ones did:
        /// a circle or rectangle without a width, or a polygon that is not the board's outline.
        [[nodiscard]] static bool solidOfOld(const board::ShapeItem& graphic, double width) {
            if (graphic.fill && graphic.fill->type) {
                return false;
            }
            if (qicad::holdsAlternative<geo::Circle2d>(graphic.shape) || qicad::holdsAlternative<geo::Box2d>(graphic.shape) ||
                qicad::holdsAlternative<geo::RoundBox2d>(graphic.shape)) {
                return width <= 0.0;
            }
            return qicad::holdsAlternative<geo::BRep2d>(graphic.shape) && graphic.layer() != "Edge.Cuts";
        }

        /// The width of the line `item` is drawn in on the board: a graphic's, unless it is filled
        /// solid, or the border of a text box that has one.  An outline without a width, or one
        /// that is not positive, has KiCad's default, but a hatched shape's is as it is stored.
        [[nodiscard]] static std::optional<double> lineWidthOf(const board::Item& top, const board::ItemReference& reference) {
            const auto of = [&](const auto& value) -> std::optional<double> {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, board::ShapeItem>) {
                    const double stored = value.stroke ? value.stroke->width.value_or(0.0) : 0.0;
                    const board::FillType fill = value.fill ? value.fill->type.value_or(board::FillType::None) : board::FillType::None;
                    if (fill == board::FillType::Solid || solidOfOld(value, stored)) {
                        return std::nullopt;
                    }
                    if (stored <= 0.0) {
                        return fill == board::FillType::None ? defaultGraphicWidth : stored;
                    }
                    return reference.child ? value.toBoardSpace().stroke->width : stored;
                } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                    if (!value.border.value_or(false) || !value.stroke || !value.stroke->width) {
                        return std::nullopt;
                    }
                    return reference.child ? value.toBoardSpace().stroke->width : value.stroke->width;
                } else {
                    return std::nullopt;
                }
            };
            if (reference.cell) {
                return std::nullopt;
            }
            if (!reference.child) {
                return qicad::visit(of, top);
            }
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&top);
            return footprint ? qicad::visit(of, footprint->footprint.items[*reference.child]) : std::nullopt;
        }

        void checkLine(const board::ItemReference& reference, std::vector<drc::Violation>& found) const {
            if (!runs(Check::LineWidth)) {
                return;
            }
            const auto width = lineWidthOf(inputs.board.items()[reference.item], reference);
            if (!width) {
                return;
            }
            const std::string layer = soleLayerOf(inputs.board, reference).value_or(std::string());
            const bool onSilk = layer == "F.SilkS" || layer == "B.SilkS";
            testItem(Check::LineWidth, reference, *width, lineWidthLimits(inputs.clearances.ruleBounds(ConstraintType::LineWidth, reference, layer), onSilk),
                     found);
        }

        void checkText(const board::ItemReference& reference, std::vector<drc::Violation>& found) const {
            const board::Item& shown = inputs.shown.of(inputs.board.itemIds()[reference.item], inputs.board.items()[reference.item]);
            const qicad::Text* text = textOf(shown, reference);
            if (!text || text->text.empty() || text->hidden.value_or(false)) {
                return;
            }
            const std::string layer = soleLayerOf(inputs.board, reference).value_or(std::string());
            const bool onSilk = layer == "F.SilkS" || layer == "B.SilkS";
            if (runs(Check::TextHeight) && text->font.height) {
                testItem(Check::TextHeight, reference, std::abs(*text->font.height),
                         limitsOf(inputs.clearances.ruleBounds(ConstraintType::TextHeight, reference, layer), onSilk ? "min_text_height" : nullptr), found);
            }
            if (!runs(Check::LineWidth)) {
                return;
            }
            const Limits limits = lineWidthLimits(inputs.clearances.ruleBounds(ConstraintType::LineWidth, reference, layer), onSilk);
            if (strokeFont(text->font)) {
                testItem(Check::LineWidth, reference, textPen(*text), limits, found, std::nullopt, {}, drc::TextStrokes{});
                return;
            }
            // A face of outlines has no pen to measure, only strokes that may not bear a minimum.
            if (!limits.min || limits.min->value <= 0.0) {
                return;
            }
            // Glyph by glyph (see glyphTooThin()), each simplified alone: one that thinning splits or
            // opens fails, whatever the rest do.  *Drawn exactly from the face, where KiCad tests its
            // stored render cache; on a real board the two agree on every text.  Overbars are strokes,
            // which this does not test.
            const auto glyphs = detail::textGlyphs(*text, inputs.environment.fontPaths, inputs.environment.useSystemFonts);
            if (!glyphs) {
                noteProblem({glyphs.error().code, "text in the face \"" + *text->font.face + "\" could not be drawn, so its thickness was not tested: " + glyphs.error().message});
                return;
            }
            if (std::ranges::any_of(*glyphs, [&](const BRep2d& glyph) { return glyphTooThin(glyph.simplified(), limits.min->value); })) {
                const Reporting reporting = reportingOf(inputs, Check::LineWidth, limits.min->severity);
                drc::Violation violation = ofItem(Check::LineWidth, reporting.severity, reference);
                violation.source = limits.min->source;
                violation.detail = drc::TextStrokes{};
                finish(inputs, std::move(violation), reporting.excluded, found);
            }
        }

        /// Adds what rules say of the item at `reference` alone: of its ordinary kind, and of a
        /// via's or drilled pad's hole, each decided apart.
        void checkRules(const board::ItemReference& reference, std::vector<drc::Violation>& found) const {
            const std::vector<ItemKind> kinds = kindsOf(inputs.board, reference);
            if (disallowRules) {
                const auto report = [&](ItemKind kind, const board::RuleMatch& match, drc::ItemPart part) {
                    const Reporting reporting = reportingOf(inputs, Check::ItemsNotAllowed, match.severity);
                    drc::Violation violation = ofItem(Check::ItemsNotAllowed, reporting.severity, reference, part);
                    violation.detail = drc::DisallowedKind{kind};
                    violation.source = drc::RequirementSource{drc::RequirementSource::Kind::Rule, match.rule};
                    finish(inputs, std::move(violation), reporting.excluded, found);
                };
                for (const ItemKind kind : kinds) {
                    if (const auto match = inputs.clearances.disallowing(kind, reference)) {
                        report(kind, *match, drc::WholeItem{});
                        break;
                    }
                }
                if (drilledItem(inputs.board, reference)) {
                    if (const auto match = inputs.clearances.disallowing(ItemKind::Hole, reference)) {
                        report(ItemKind::Hole, *match, drc::Hole{});
                    }
                }
            }
            if (assertionRules && (!kinds.empty() || ruleAreaAt(inputs.board, reference))) {
                for (const board::BrokenAssertion& broken : inputs.clearances.brokenAssertions(reference)) {
                    const Reporting reporting = reportingOf(inputs, Check::AssertionFailure, broken.rule.severity);
                    drc::Violation violation = ofItem(Check::AssertionFailure, reporting.severity, reference);
                    violation.detail = drc::FailedAssertion{broken.expression};
                    finish(inputs, std::move(violation), reporting.excluded, found);
                }
            }
        }

        /// Whether a via is connected on the layer `copper` is of: if it has a land there,
        /// touching copper of its own net that can connect, lands whole across their holes as
        /// what connects takes them.
        [[nodiscard]] bool connects(const ViaOnLayer& on, const LayerCopper& copper) const {
            const auto land = copper.find(vias[on.via].reference);
            if (land == copper.end()) {
                return false;
            }
            const LayerItem solid = holeItem(solidLand(land->second.shape));
            for (const board::ItemReference& reference : on.near) {
                const auto other = copper.find(reference);
                if (other == copper.end()) {
                    continue;
                }
                const bool holed = other->second.kind == CopperKind::Land && hasHole(other->second.shape);
                if (holed ? touching(solid, holeItem(solidLand(other->second.shape))) : touching(solid, other->second)) {
                    return true;
                }
            }
            return false;
        }

        /// Adds a violation if `body`, the item at `reference`, meets `keepout`, and says if it did:
        /// a track or routed arc (`routed`) touching its outline being enough, and anything else
        /// meeting it drawn in by clearanceEpsilon.  Its marker names the item alone, at the least
        /// grid point of where they overlap, or the point where they touch.
        bool compareWithKeepout(const Keepout& keepout, const board::ItemReference& reference, const LayerItem& body, ItemKind kind, const std::string& layer, std::vector<drc::Violation>& found, bool routed = false) const {
            const LayerItem& area = routed ? keepout.area : keepout.inner;
            if (area.shape.loops.empty() || gapBetween(area.box, body.box) > meeting) {
                return false;
            }
            const std::optional<Nearest> nearest = nearestBetween(body, area, meeting);
            if (!inContact(body, area, nearest)) {
                return false;
            }
            std::optional<BRep2d> overlap = sharedArea(body, area);
            if (!overlap && !nearest) {
                return false;
            }
            const auto least = overlap ? overlap->leastGridPoint(nanometre) : std::nullopt;
            const Point2d point = least ? *least : overlap ? overlap->boundingBox().start : nearest->first;
            const Participant item{reference, uuidOf(inputs.board, reference), point};
            const Reporting reporting = reportingOf(inputs, Check::ItemsNotAllowed, std::nullopt);
            drc::Violation violation = pairViolation(inputs.board, Check::ItemsNotAllowed, reporting.severity, item, {keepout.reference, keepout.uuid, point}, point, layer);
            violation.locations = {drc::Location{std::nullopt, point, layer, std::move(overlap)}};
            const std::array uuids{item.uuid};
            violation.marker = markerOf(Check::ItemsNotAllowed, point, uuids);
            violation.detail = drc::DisallowedKind{kind};
            finish(inputs, std::move(violation), reporting.excluded, found);
            return true;
        }

        void lookInKeepout(const InKeepout& in, std::size_t layer, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            const Keepout& keepout = keepouts[in.keepout];
            const auto body = copper.find(in.reference);
            // A teardrop is a track by kind, but a zone by shape, so is drawn in like a fill.
            const bool routed = in.kind == ItemKind::Track && !in.pour && !in.reference.child &&
                                (qicad::holdsAlternative<board::SegmentItem>(inputs.board.items()[in.reference.item]) ||
                                 qicad::holdsAlternative<board::TrackArcItem>(inputs.board.items()[in.reference.item]));
            if (body != copper.end()) {
                compareWithKeepout(keepout, in.reference, body->second, in.kind, stack[layer], found, routed);
            } else if (const std::optional<LayerItem> drill = drillOn(inputs, stack, in.reference, stack[layer])) {
                // With its land taken off, a hole is still there.
                compareWithKeepout(keepout, in.reference, *drill, in.kind, stack[layer], found);
            }
        }

        /// Whether what a footprint has on `layer` meets a keepout there, reporting it if so: on a
        /// courtyard layer the area of its courtyard, and otherwise its pads, graphics and barcodes.
        bool footprintMeets(const Keepout& keepout, std::size_t footprint, const std::string& layer, std::vector<drc::Violation>& found) const {
            const board::Item& top = inputs.board.items()[footprint];
            const board::ItemReference reference{footprint, std::nullopt};
            if (layer.ends_with(".CrtYd")) {
                BRep2d courtyard = footprintCourtyard(qicad::get<board::FootprintInstanceItem>(top), layer);
                return !courtyard.loops.empty() && compareWithKeepout(keepout, reference, holeItem(std::move(courtyard)), ItemKind::Footprint, layer, found);
            }
            auto parts = BoardAccess::shapesOn(inputs.board, inputs.shown.of(inputs.board.itemIds()[footprint], top), layer, inputs.environment, inputs.fills);
            if (!parts) {
                noteProblem({parts.error().code, "item " + std::to_string(footprint) + "'s copper on " + drc::layerName(layer, inputs.board) + " could not be found, so it was not compared with a keepout: " + parts.error().message});
                return false;
            }
            std::vector<BRep2d> shapes;
            for (auto& part : *parts) {
                const CopperKind kind = copperKind(inputs.board, {footprint, part.child});
                if (kind == CopperKind::Land || kind == CopperKind::Graphic) {
                    shapes.push_back(std::move(part.shape));
                }
            }
            return !shapes.empty() && compareWithKeepout(keepout, reference, holeItem(joinedShapes(std::move(shapes))), ItemKind::Footprint, layer, found);
        }

        /// Adds one violation if a footprint meets a keepout, on the first layer of those it lists
        /// that it does: the layers are a gate, and not a result for each.
        void lookForFootprint(const FootprintInKeepout& in, std::vector<drc::Violation>& found) const {
            for (const std::string& layer : *in.layers) {
                if (footprintMeets(keepouts[in.keepout], in.footprint, layer, found)) {
                    return;
                }
            }
        }

        /// What a neck is required to be, by the rules selecting the first two of what it was
        /// found near, or the one if there is only one, or the project's limit if none is selected.
        [[nodiscard]] std::optional<Requirement> neckRequirement(const std::vector<board::ItemReference>& near, const std::string& layer) const {
            board::RuleBounds bounds;
            if (near.size() == 1) {
                bounds = inputs.clearances.ruleBounds(ConstraintType::ConnectionWidth, near[0], layer);
            } else if (near.size() > 1) {
                bounds = inputs.clearances.ruleBounds(ConstraintType::ConnectionWidth, near[0], near[1], layer);
            }
            if (!bounds.selected()) {
                return projectMinimum("min_connection");
            }
            return bounds.min ? std::optional(requirementOf(*bounds.min)) : std::nullopt;
        }

        /// Adds a violation for each neck in what `net` has on `layer`, all its copper made one
        /// shape, its curves kept.  Each minimum anything asks has a pass of its own.  In it, each
        /// concave feature in turn takes its nearest other that is not next to it, that the span
        /// leaves into copper at both ends, shorter than the minimum, with copper of substance
        /// both ways round.  What is around the span's middle within that minimum says what rule
        /// holds, and only if that rule has this minimum is it a neck of this pass.  A neck puts the
        /// two features and those next to them out of the running, as the same place would otherwise
        /// report again; anything else leaves them in it.
        void lookAtNet(const NetOnLayer& net, const std::string& layer, const LayerCopper& copper, std::vector<drc::Violation>& found) const {
            std::vector<BRep2d> parts;
            std::vector<LayerItem> filled;
            std::vector<NeckPart> held;
            filled.reserve(net.items.size());
            for (const board::ItemReference& reference : net.items) {
                const auto on = copper.find(reference);
                if (on == copper.end()) {
                    continue;
                }
                if (copperKind(inputs.board, reference) == CopperKind::Land) {
                    const bool forward = on->second.shape.signedArea() >= 0.0;
                    BRep2d outer;
                    for (const auto& loop : on->second.shape.loops) {
                        if ((loop.signedArea() >= 0.0) == forward) {
                            outer.loops.push_back(loop);
                        }
                    }
                    parts.push_back(outer);
                    filled.push_back(holeItem(std::move(outer)));
                    held.push_back({reference, &filled.back()});
                } else {
                    parts.push_back(on->second.shape);
                    held.push_back({reference, &on->second});
                }
            }
            if (parts.empty()) {
                return;
            }
            NeckBoundary boundary(parts.size() == 1 ? std::move(parts.front()) : joinedShapes(std::move(parts)));
            const std::vector<NeckFeature> features = boundary.features();
            if (features.size() < 2) {
                return;
            }
            const auto& loops = boundary.copper().loops;
            // Corners and edges take turns round a loop: a corner's slot is twice its edge's position.
            const auto slotOf = [](const NeckFeature& feature) { return 2 * feature.edge + (feature.corner ? 0 : 1); };
            std::map<std::pair<std::size_t, std::size_t>, std::vector<std::size_t>> featureAt;
            std::vector<geo::Box2d> boxes;
            boxes.reserve(features.size());
            for (std::size_t i = 0; i < features.size(); ++i) {
                featureAt[{features[i].loop, slotOf(features[i])}].push_back(i);
                boxes.push_back(features[i].box);
            }
            const geo::BoxTree<2, double> tree(boxes);
            const auto nextTo = [&](const NeckFeature& a, const NeckFeature& b) {
                if (a.loop != b.loop) {
                    return false;
                }
                const std::size_t slots = 2 * loops[a.loop].edges.size();
                const std::size_t apart = (slotOf(a) + slots - slotOf(b)) % slots;
                return std::min(apart, slots - apart) <= 2;
            };
            // How near two features come, exactly: first on `a` and second on `b`.
            const auto nearestOf = [&](const NeckFeature& a, const NeckFeature& b, double within) -> std::optional<Nearest> {
                const auto cornerToCurve = [&](const NeckFeature& corner, const NeckFeature& curve) {
                    const BRep2d::Edge& edge = loops[curve.loop].edges[curve.edge];
                    const Point2d on = BRep2d::pointAlong(edge, BRep2d::placeNearest(edge, corner.point));
                    return std::pair{corner.point, on};
                };
                if (a.corner && b.corner) {
                    return Nearest{a.point, b.point, (b.point - a.point).magnitude()};
                }
                if (a.corner || b.corner) {
                    const auto [onA, onB] = a.corner ? cornerToCurve(a, b) : [&] {
                        const auto [corner, on] = cornerToCurve(b, a);
                        return std::pair{on, corner};
                    }();
                    return Nearest{onA, onB, (onB - onA).magnitude()};
                }
                return nearestBetween(*a.curve, *b.curve, within);
            };
            for (const double minimum : connectionMinimums) {
                std::vector<char> outOfTheRunning(features.size());
                const auto setAside = [&](const NeckFeature& feature) {
                    const std::size_t slots = 2 * loops[feature.loop].edges.size();
                    for (const std::size_t ahead : {std::size_t{0}, std::size_t{1}, std::size_t{2}, slots - 1, slots - 2}) {
                        if (const auto at = featureAt.find({feature.loop, (slotOf(feature) + ahead) % slots}); at != featureAt.end()) {
                            for (const std::size_t i : at->second) {
                                outOfTheRunning[i] = true;
                            }
                        }
                    }
                };
                const Vector2d margin{minimum, minimum};
                for (std::size_t i = 0; i < features.size(); ++i) {
                    if (outOfTheRunning[i]) {
                        continue;
                    }
                    const NeckFeature& a = features[i];
                    struct Other {
                        Nearest span;
                        std::size_t feature = 0;
                    };
                    std::vector<Other> others;
                    (void)tree.anyOverlapping(geo::Box2d{a.box.start - margin, a.box.end + margin}, [&](std::size_t j) {
                        if (j == i || outOfTheRunning[j] || nextTo(a, features[j])) {
                            return false;
                        }
                        const std::optional<Nearest> span = nearestOf(a, features[j], minimum);
                        // On the board's grid, as sizes are, so that exactly the minimum passes.
                        if (span && onGrid(span->distance) < onGrid(minimum) && span->distance > meeting && boundary.leavesFrom(a, span->first, span->second - span->first) &&
                            boundary.leavesFrom(features[j], span->second, span->first - span->second)) {
                            others.push_back({*span, j});
                        }
                        return false;
                    });
                    std::ranges::sort(others, {}, [](const Other& other) { return std::tuple{other.span.distance, other.feature}; });
                    const auto nearestDividing = std::ranges::find_if(others, [&](const Other& other) {
                        const NeckFeature& b = features[other.feature];
                        return boundary.dividesCopper({a.loop, a.edge, other.span.first}, {b.loop, b.edge, other.span.second}, minimum);
                    });
                    if (nearestDividing == others.end()) {
                        continue;
                    }
                    const Nearest& span = nearestDividing->span;
                    const bool inOrder = std::tuple{onGrid(span.first.x()), onGrid(span.first.y())} <= std::tuple{onGrid(span.second.x()), onGrid(span.second.y())};
                    const Point2d& lesser = inOrder ? span.first : span.second;
                    const Point2d& greater = inOrder ? span.second : span.first;
                    const Point2d middle{(lesser.x() + greater.x()) / 2.0, (lesser.y() + greater.y()) / 2.0};
                    const LayerItem around = holeItem(geo::Circle2d{middle, minimum}.brep());
                    // The marker's order: UUIDs ascending, or failing that, as on the board.
                    std::vector<std::pair<Uuid, board::ItemReference>> ordered;
                    for (const NeckPart& part : held) {
                        if (gapBetween(part.body->box, around.box) <= 0.0 && inContact(*part.body, around, nearestBetween(*part.body, around, meeting))) {
                            ordered.emplace_back(uuidOf(inputs.board, part.reference), part.reference);
                        }
                    }
                    std::ranges::sort(ordered);
                    std::vector<board::ItemReference> near;
                    std::vector<Uuid> uuids;
                    for (const auto& [uuid, reference] : ordered) {
                        near.push_back(reference);
                        uuids.push_back(uuid);
                    }
                    const std::optional<Requirement> requirement = neckRequirement(near, layer);
                    if (!requirement || onGrid(requirement->value) != onGrid(minimum)) {
                        continue;
                    }
                    const Reporting reporting = reportingOf(inputs, Check::ConnectionWidth, requirement->severity);
                    drc::Violation violation;
                    violation.check = Check::ConnectionWidth;
                    violation.severity = reporting.severity;
                    for (const auto& [uuid, reference] : ordered) {
                        violation.items.push_back({reference, uuid, partAt(inputs, layer, reference, lesser), netOf(inputs.board, reference)});
                    }
                    violation.locations = {{std::nullopt, lesser, layer, std::nullopt}, {std::nullopt, greater, layer, std::nullopt}};
                    violation.marker = markerOf(Check::ConnectionWidth, lesser, uuids);
                    violation.measurement = drc::Measurement{span.distance, requirement->value, false, drc::Unit::Millimetres, requirement->source};
                    finish(inputs, std::move(violation), reporting.excluded, found);
                    setAside(a);
                    setAside(features[nearestDividing->feature]);
                }
            }
        }

        void reportVia(const Via& via, std::vector<drc::Violation>& found) const {
            if (via.connected >= 2) {
                return;
            }
            const auto rule = inputs.clearances.ruleSelecting(ConstraintType::ViaDangling, via.reference);
            const Reporting reporting = reportingOf(inputs, Check::ViaDangling, rule ? rule->severity : std::nullopt);
            finish(inputs, ofItem(Check::ViaDangling, reporting.severity, via.reference), reporting.excluded, found);
        }
    };

    bool ItemChecks::covers(Check check) noexcept {
        switch (check) {
            case Check::TrackWidth:
            case Check::TrackSegmentLength:
            case Check::TrackAngle:
            case Check::TextHeight:
            case Check::LineWidth:
            case Check::ItemsNotAllowed:
            case Check::AssertionFailure:
            case Check::ViaDangling:
            case Check::ConnectionWidth:
                return true;
            default:
                return false;
        }
    }

    ItemChecks::ItemChecks(const DrcInputs& inputs, const std::vector<std::string>& stack) : _data(std::make_unique<Data>(inputs, stack)) {
        Data& data = *_data;
        const Board& board = inputs.board;
        const board::SpatialIndex& index = inputs.index;
        const ClearanceResolver& resolver = inputs.clearances;
        const auto& limits = inputs.rules.fallbacks.projectLimits.minLimits;
        data.viasOn.resize(stack.size());
        data.inKeepouts.resize(stack.size());
        data.netsOn.resize(stack.size());
        data.viaWork.resize(stack.size());
        data.keepoutWork.resize(stack.size());
        data.netWork.resize(stack.size());

        const bool trackSizes = data.runs(Check::TrackSegmentLength) || data.runs(Check::TrackWidth);
        const bool angles = data.runs(Check::TrackAngle) && resolver.hasRule(ConstraintType::TrackAngle);
        const bool textSizes = data.runs(Check::TextHeight) || data.runs(Check::LineWidth);
        data.disallowRules = data.runs(Check::ItemsNotAllowed) && resolver.hasRule(ConstraintType::Disallow);
        data.assertionRules = data.runs(Check::AssertionFailure) && resolver.hasRule(ConstraintType::Assertion);

        const auto addItem = [&](const board::ItemReference& reference) {
            if (data.disallowRules || data.assertionRules) {
                data.items.push_back(reference);
            }
            if (textSizes) {
                data.texts.push_back(reference);
            }
        };
        for (std::size_t i = 0; i < board.items().size(); ++i) {
            const board::Item& item = board.items()[i];
            const board::ItemReference reference{i, std::nullopt};
            const auto* segment = qicad::getIf<board::SegmentItem>(&item);
            const auto* arc = qicad::getIf<board::TrackArcItem>(&item);
            if (segment || arc) {
                if (trackSizes) {
                    Point2d marked;
                    if (segment) {
                        const auto [start, end] = endsOf(*segment);
                        marked = Point2d{(start.x() + end.x()) / 2.0, (start.y() + end.y()) / 2.0};
                    } else {
                        marked = geo::transformPoint(arc->position().matrix(), arc->arc.startPoint());
                    }
                    data.tracks.push_back({reference, segment ? &segment->layer() : &arc->layer(), segment ? segment->width : arc->width,
                                           segment ? segment->end.magnitude() : static_cast<double>(arc->arc.length()), marked});
                }
            }
            addItem(reference);
            if (const auto* table = qicad::getIf<board::TableItem>(&item)) {
                for (std::size_t cell = 0; cell < table->cells.size(); ++cell) {
                    addItem({i, std::nullopt, cell});
                }
            }
            if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                const auto& children = footprint->footprint.items;
                for (std::size_t c = 0; c < children.size(); ++c) {
                    addItem({i, c});
                    if (const auto* table = qicad::getIf<board::TableItem>(&children[c])) {
                        for (std::size_t cell = 0; cell < table->cells.size(); ++cell) {
                            addItem({i, c, cell});
                        }
                    }
                }
            }
        }
        // Keepouts, each with its area on the board.
        if (data.runs(Check::ItemsNotAllowed)) {
            for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
                if (!zone->keepout) {
                    continue;
                }
                const board::ItemReference reference{zone.itemIndex(), zone.childIndex()};
                BRep2d area = placedShape(zoneOutline(*zone), zoneFrame(board, reference, *zone));
                if (!area.loops.empty()) {
                    BRep2d inner = area.expanded(-inputs.rules.clearanceEpsilon);
                    data.keepouts.push_back({reference, uuidOf(board, reference), &*zone->keepout, &zone->layers, holeItem(std::move(area)), holeItem(std::move(inner))});
                }
            }
        }

        const bool dangling = data.runs(Check::ViaDangling);
        if (data.runs(Check::ConnectionWidth)) {
            data.connectionMinimums = resolver.ruleMinimums(ConstraintType::ConnectionWidth);
            if (const auto ofProject = limits.find("min_connection"); ofProject != limits.end() && ofProject->second > 0.0) {
                data.connectionMinimums.push_back(ofProject->second);
                std::ranges::sort(data.connectionMinimums);
                data.connectionMinimums.erase(std::ranges::unique(data.connectionMinimums).begin(), data.connectionMinimums.end());
            }
        }
        const bool necks = !data.connectionMinimums.empty();
        std::map<board::ItemReference, std::size_t> viaAt;
        if (dangling) {
            for (std::size_t i = 0; i < board.items().size(); ++i) {
                // A free via with no net is exempt, as one with a net is not.
                if (const auto* via = qicad::getIf<board::ViaItem>(&board.items()[i]); via && !(via->free.value_or(false) && netOf(board, {i, std::nullopt}).empty())) {
                    viaAt.emplace(board::ItemReference{i, std::nullopt}, viaAt.size());
                }
            }
            data.vias = std::vector<Via>(viaAt.size());
            for (const auto& [reference, at] : viaAt) {
                data.vias[at].reference = reference;
            }
        }
        const auto kindOf = [&](const board::SpatialIndex::Entry& entry) { return copperKind(board, entry.reference); };
        const auto isVia = [&](const board::ItemReference& reference) { return !reference.child && qicad::holdsAlternative<board::ViaItem>(board.items()[reference.item]); };
        const auto isPad = [&](const board::ItemReference& reference) { return reference.child && copperKind(board, reference) == CopperKind::Land; };
        const auto allowed = [](board::KeepoutRule rule) { return rule == board::KeepoutRule::Allowed; };
        for (std::size_t l = 0; l < stack.size(); ++l) {
            const std::string& layer = stack[l];
            const std::vector<FilledZone> fills = dangling || necks || !data.keepouts.empty() ? filledZonesOn(inputs, layer) : std::vector<FilledZone>{};
            if (angles) {
                index.forEachPair(layer, 0.0, [&](const board::SpatialIndex::Entry& a, const board::SpatialIndex::Entry& b) {
                    const auto* first = a.reference.child ? nullptr : qicad::getIf<board::SegmentItem>(&board.items()[a.reference.item]);
                    const auto* second = b.reference.child ? nullptr : qicad::getIf<board::SegmentItem>(&board.items()[b.reference.item]);
                    if (!first || !second || a.net != b.net) {
                        return;
                    }
                    if (const auto meetingAt = meetingOf(endsOf(*first), endsOf(*second))) {
                        data.joints.push_back({a.reference, b.reference, layer, meetingAt->first, meetingAt->second});
                    }
                });
            }
            std::map<std::string, std::vector<board::ItemReference>> nets;
            if (dangling || necks) {
                for (const auto& entry : index.entries(layer)) {
                    if (const auto via = viaAt.find(entry.reference); via != viaAt.end()) {
                        // What can connect are tracks, routed arcs, lands and fills, of its net.
                        // What touches it, its box widened lest rounding part what only meets.  Of
                        // another named net, what touches connects it too where either may take
                        // another net: a track, routed arc, board graphic or a via not free; so a
                        // via not free keeps everything named it touches, and a free one the
                        // tracks, routed arcs, graphics and vias not free it does.
                        const Vector2d margin{meeting, meeting};
                        ViaOnLayer on{via->second, geo::Box2d{entry.box.start - margin, entry.box.end + margin}, {}};
                        const bool named = !index.netName(entry.net).empty();
                        const bool free = qicad::get<board::ViaItem>(board.items()[entry.reference.item]).free.value_or(false);
                        for (const auto& other : index.overlapping(layer, geo::Box2d{entry.box.start - margin, entry.box.end + margin})) {
                            const CopperKind kind = kindOf(other);
                            // A copper graphic of its net connects as a track does.
                            const bool graphic = kind == CopperKind::Graphic && shapeIsGraphic(board, other.reference);
                            if (other.reference == entry.reference || !(kind == CopperKind::Track || kind == CopperKind::Land || graphic)) {
                                continue;
                            }
                            const auto* otherVia = isVia(other.reference) ? &qicad::get<board::ViaItem>(board.items()[other.reference.item]) : nullptr;
                            const bool mutableOther = kind == CopperKind::Track || graphic || (otherVia && !otherVia->free.value_or(false));
                            const bool shorted = named && !index.netName(other.net).empty() && (!free || mutableOther);
                            if (other.net == entry.net || shorted) {
                                on.near.push_back(other.reference);
                            }
                        }
                        // A netless fill connects nothing, a netless via included.
                        for (const FilledZone& fill : fills) {
                            const bool shorted = named && !free;
                            if (!fill.net.empty() && (fill.net == index.netName(entry.net) || shorted) && gapBetween(fill.box, entry.box) <= meeting) {
                                on.near.push_back(fill.reference);
                            }
                        }
                        data.viasOn[l].push_back(std::move(on));
                    }
                    if (necks && (kindOf(entry) == CopperKind::Track || kindOf(entry) == CopperKind::Land)) {
                        nets[index.netName(entry.net)].push_back(entry.reference);
                    }
                }
            }
            if (necks) {
                for (const FilledZone& fill : fills) {
                    nets[fill.net].push_back(fill.reference);
                }
                for (auto& [net, items] : nets) {
                    data.netsOn[l].push_back({net, std::move(items)});
                }
            }
            for (std::size_t k = 0; k < data.keepouts.size(); ++k) {
                const Keepout& keepout = data.keepouts[k];
                if (!takesLayer(*keepout.layers, stack[l])) {
                    continue;
                }
                for (const auto& entry : index.overlapping(layer, keepout.area.box)) {
                    const board::ItemReference& reference = entry.reference;
                    if (kindOf(entry) == CopperKind::Track && !allowed(keepout.rules->tracks)) {
                        data.inKeepouts[l].push_back({k, reference, ItemKind::Track});
                    } else if (isVia(reference) && !allowed(keepout.rules->vias)) {
                        data.inKeepouts[l].push_back({k, reference, ItemKind::Via});
                    } else if (isPad(reference) && !allowed(keepout.rules->pads)) {
                        data.inKeepouts[l].push_back({k, reference, ItemKind::Pad});
                    }
                }
                for (const FilledZone& fill : fills) {
                    if (gapBetween(fill.box, keepout.area.box) > 0.0) {
                        continue;
                    }
                    // A teardrop is as much a part of the track it widens.
                    const board::Item& top = board.items()[fill.reference.item];
                    const auto& zone = fill.reference.child ? *qicad::getIf<board::ZoneItem>(&qicad::get<board::FootprintInstanceItem>(top).footprint.items[*fill.reference.child]) : qicad::get<board::ZoneItem>(top);
                    if (teardrop(zone)) {
                        if (!allowed(keepout.rules->tracks)) {
                            data.inKeepouts[l].push_back({k, fill.reference, ItemKind::Track});
                        }
                    } else if (!allowed(keepout.rules->copperpour)) {
                        data.inKeepouts[l].push_back({k, fill.reference, ItemKind::Zone, true});
                    }
                }
            }
        }
        const DrcScope* scope = inputs.scope;
        threadPool().forEach(stack.size(), [&](std::size_t l) {
            const std::string& layer = stack[l];
            // A via touches one thing of many, any of which may have gone.
            const auto viaOf = [&data, l](std::size_t k) { return WorkKey{data.vias[data.viasOn[l][k].via].reference, data.vias[data.viasOn[l][k].via].reference}; };
            data.viaWork[l] = KeptWork(inputs, RuleWork::ViaConnection, layer, data.viasOn[l].size(), viaOf, [&, viaOf](std::size_t k) -> std::optional<DrcScope::Was> {
                const WorkKey key = viaOf(k);
                return scope->stands(key.a) && !scope->disturbed(layer, data.viasOn[l][k].box) ? scope->was(key.a, layer, key.b, layer) : std::nullopt;
            });
            // How a fill overlaps a keepout is a matter of all of it.
            const auto inOf = [&data, l](std::size_t k) { return WorkKey{data.keepouts[data.inKeepouts[l][k].keepout].reference, data.inKeepouts[l][k].reference}; };
            data.keepoutWork[l] = KeptWork(inputs, RuleWork::Keepout, layer, data.inKeepouts[l].size(), inOf, [&, inOf](std::size_t k) -> std::optional<DrcScope::Was> {
                const WorkKey key = inOf(k);
                return scope->fillStands(key.b, layer) ? scope->was(key.a, layer, key.b, layer) : std::nullopt;
            });
            // A net's copper is made one shape, so stands only if all of it does, and none of it
            // has gone, which how many items it was made of says.
            const auto netOfAll = [&data, l](std::size_t k) { return WorkKey{data.netsOn[l][k].items.front(), data.netsOn[l][k].items.back()}; };
            data.netWork[l] = KeptWork(inputs, RuleWork::Necks, layer, data.netsOn[l].size(), netOfAll, [&, netOfAll](std::size_t k) -> std::optional<DrcScope::Was> {
                const auto& items = data.netsOn[l][k].items;
                if (!std::ranges::all_of(items, [&](const board::ItemReference& reference) { return scope->stands(reference) && scope->fillStands(reference, layer); })) {
                    return std::nullopt;
                }
                const WorkKey key = netOfAll(k);
                const WorkKey before{scope->before(key.a), scope->before(key.b)};
                const Outcome* outcome = scope->find(RuleWork::Necks, layer, before);
                return outcome && outcome->value == static_cast<std::int64_t>(items.size()) ? std::optional(DrcScope::Was{before}) : std::nullopt;
            });
        });
        // Footprints against a keepout that does not allow them, but the one holding it.
        data.keepoutLayers.resize(data.keepouts.size());
        for (std::size_t k = 0; k < data.keepouts.size(); ++k) {
            const Keepout& keepout = data.keepouts[k];
            if (allowed(keepout.rules->footprints)) {
                continue;
            }
            auto& layers = data.keepoutLayers[k];
            for (std::size_t l = 0; l < stack.size(); ++l) {
                if (takesLayer(*keepout.layers, stack[l])) {
                    layers.push_back(stack[l]);
                }
            }
            for (const std::string& name : *keepout.layers) {
                if (std::ranges::find(stack, name) == stack.end() && std::ranges::find(board.layers(), name, &board::LayerDefinition::name) != board.layers().end()) {
                    layers.push_back(name);
                }
            }
            for (const std::size_t i : index.overlappingItems(keepout.area.box)) {
                if (qicad::holdsAlternative<board::FootprintInstanceItem>(board.items()[i]) && !(keepout.reference.child && keepout.reference.item == i)) {
                    data.footprintsInKeepouts.push_back({k, i, &layers});
                }
            }
        }
    }

    ItemChecks::~ItemChecks() = default;

    std::size_t ItemChecks::total() const noexcept {
        const Data& data = *_data;
        std::size_t out = data.tracks.size() + data.joints.size() + data.texts.size() + data.items.size() + data.vias.size() + data.footprintsInKeepouts.size();
        for (std::size_t l = 0; l < data.stack.size(); ++l) {
            out += data.viasOn[l].size() + data.inKeepouts[l].size() + data.netsOn[l].size();
        }
        return out;
    }

    std::vector<std::size_t> ItemChecks::itemsOn(std::size_t layer) const {
        const Data& data = *_data;
        std::vector<std::size_t> out;
        for (std::size_t k = 0; k < data.viasOn[layer].size(); ++k) {
            const ViaOnLayer& on = data.viasOn[layer][k];
            if (data.viaWork[layer].stands(k)) {
                continue;
            }
            out.push_back(data.vias[on.via].reference.item);
            for (const auto& reference : on.near) {
                out.push_back(reference.item);
            }
        }
        for (std::size_t k = 0; k < data.inKeepouts[layer].size(); ++k) {
            if (!data.keepoutWork[layer].stands(k)) {
                out.push_back(data.inKeepouts[layer][k].reference.item);
            }
        }
        for (std::size_t k = 0; k < data.netsOn[layer].size(); ++k) {
            if (data.netWork[layer].stands(k)) {
                continue;
            }
            for (const auto& reference : data.netsOn[layer][k].items) {
                out.push_back(reference.item);
            }
        }
        return out;
    }

    bool ItemChecks::compareOn(std::size_t layer, const LayerCopper& copper, drc::Report& report, const Advanced& advanced) const {
        Data& data = *_data;
        const auto& vias = data.viasOn[layer];
        const auto& inKeepouts = data.inKeepouts[layer];
        const auto& nets = data.netsOn[layer];
        KeptWork& viaWork = data.viaWork[layer];
        if (!inBatches(
                data.inputs, report, viaWork, [&](std::size_t k, std::vector<drc::Violation>&) { viaWork.note(k, data.connects(vias[k], copper) ? 1 : 0); }, advanced)) {
            return false;
        }
        for (std::size_t k = 0; k < vias.size(); ++k) {
            data.vias[vias[k].via].connected += viaWork.value(k) != 0 ? 1U : 0U;
        }
        return inBatches(
                   data.inputs, report, data.keepoutWork[layer], [&](std::size_t k, std::vector<drc::Violation>& found) { data.lookInKeepout(inKeepouts[k], layer, copper, found); }, advanced) &&
               inBatches(
                   data.inputs, report, data.netWork[layer],
                   [&](std::size_t k, std::vector<drc::Violation>& found) {
                       data.lookAtNet(nets[k], data.stack[layer], copper, found);
                       data.netWork[layer].note(k, static_cast<std::int64_t>(nets[k].items.size()));
                   },
                   advanced);
    }

    bool ItemChecks::checkRest(drc::Report& report, const Advanced& advanced) const {
        const Data& data = *_data;
        if (data.runs(Check::AssertionFailure) && data.inputs.clearances.assertionsUntestable()) {
            report.skipped.insert({Check::AssertionFailure, drc::Unavailability::NeedsGeneratedData});
        }
        KeptWork textWork(data.inputs, RuleWork::Text, {}, data.texts.size(), [&](std::size_t k) { return WorkKey{data.texts[k], data.texts[k]}; });
        KeptWork footprintWork(data.inputs, RuleWork::FootprintInKeepout, {}, data.footprintsInKeepouts.size(), [&](std::size_t k) {
            return WorkKey{data.keepouts[data.footprintsInKeepouts[k].keepout].reference, board::ItemReference{data.footprintsInKeepouts[k].footprint, std::nullopt}};
        });
        const bool done =
            inBatches(
                data.inputs, report, data.tracks.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.checkTrack(data.tracks[k], found); },
                advanced) &&
            inBatches(
                data.inputs, report, data.joints.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.checkJoint(data.joints[k], found); },
                advanced) &&
            inBatches(
                data.inputs, report, textWork,
                [&](std::size_t k, std::vector<drc::Violation>& found) {
                    data.checkText(data.texts[k], found);
                    data.checkLine(data.texts[k], found);
                },
                advanced) &&
            inBatches(
                data.inputs, report, data.items.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.checkRules(data.items[k], found); },
                advanced) &&
            inBatches(
                data.inputs, report, footprintWork,
                [&](std::size_t k, std::vector<drc::Violation>& found) { data.lookForFootprint(data.footprintsInKeepouts[k], found); }, advanced) &&
            inBatches(
                data.inputs, report, data.vias.size(), [&](std::size_t k, std::vector<drc::Violation>& found) { data.reportVia(data.vias[k], found); },
                advanced);
        report.warnings.insert(report.warnings.end(), data.problems.begin(), data.problems.end());
        return done;
    }

}  // namespace qicad::detail
