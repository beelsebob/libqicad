/// @file
/// Refilling a board's zones: the refill on a worker thread, and the fill of
/// one zone (see Board.hpp).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <iterator>
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Board.hpp"
#include "Detail/BoardJobs.hpp"
#include "Detail/Copper.hpp"
#include "Detail/FootprintVariables.hpp"
#include "Detail/Layers.hpp"
#include "Detail/Pads.hpp"
#include "Detail/ThreadPool.hpp"
#include "Detail/ZoneSettings.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneFills.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    namespace detail {

        /// What a refill's worker and applyZoneFill share.
        struct ZoneFillJob {
            /// The revision of the board the results are for.
            std::uint64_t revision = 0;
            /// Set when a result is refused, to stop the worker.
            std::atomic<bool> cancelled = false;
        };

        /// A zone by its top-level item, and its index in that if a footprint.
        using ZoneKey = std::pair<ItemId, std::optional<std::size_t>>;

        /// One zone's fill on one layer as the ZoneFill job left it, in board
        /// coordinates, before its islands were found: what a zone below it is
        /// cut around, and what finding its islands again starts from.
        struct ZoneLayerFill {
            std::vector<geo::BRep2d> parts;
            geo::BRep2d fill;
            std::optional<geo::Box2d> box;
        };

        /// What the ZoneFill job needs of a zone it has filled, to tell later which
        /// fills an edit leaves standing.
        struct FilledZoneRecord {
            bool teardrop = false;
            std::int64_t priority = 0;
            std::optional<Uuid> uuid;
            std::string net;
            /// Around its outline on the board, and all its fills.
            geo::Box2d outline;
            /// The furthest any copper could reach its fill from.
            double reach = 0.0;
            std::map<std::string, std::shared_ptr<const ZoneLayerFill>> layers;
        };

        /// What the ZoneFill job made its result from.
        struct FillState {
            std::shared_ptr<const BoardSnapshot> snapshot;
            std::shared_ptr<const ShownText> shown;
            board::SpatialIndex index;
            std::map<ZoneKey, FilledZoneRecord> zones;
            /// The board's Edge.Cuts region, and the clearance kept from its
            /// shapes where no rule gives one.
            geo::BRep2d edge;
            double edgeClearance = 0.0;
        };

    }  // namespace detail

    namespace {

        using geo::BRep2d;
        using detail::Connection;
        using detail::connectionOf;
        using detail::settingsOf;
        using detail::ZoneSettings;

        /// A copper zone, by its place in the board's items, with what ranks it.
        struct ZoneSlot {
            std::size_t item = 0;
            std::optional<std::size_t> child;
            bool teardrop = false;
            std::int64_t priority = 0;
            std::optional<Uuid> uuid;

            [[nodiscard]] board::ItemReference reference() const { return {item, child}; }
        };

        /// Whether the zone is a rule area rather than copper.
        bool ruleArea(const board::ZoneItem& zone) {
            return zone.keepout.has_value() || (zone.placement && zone.placement->enabled);
        }

        ZoneSlot slotOf(const ZoneIterator& at) {
            return {at.itemIndex(), at.childIndex(), at->attributes && at->attributes->teardrop, at->priority.value_or(0), at->uuid()};
        }

        /// Whether `a` ranks above `b`: a teardrop area above any other zone,
        /// then the higher priority, then the later UUID.
        bool above(const ZoneSlot& a, const ZoneSlot& b) {
            if (a.teardrop != b.teardrop) {
                return a.teardrop;
            }
            if (a.priority != b.priority) {
                return a.priority > b.priority;
            }
            return a.uuid > b.uuid;
        }

        /// The copper zones of `board`, in item order.
        std::vector<ZoneSlot> copperZones(const Board& board) {
            std::vector<ZoneSlot> out;
            for (auto it = board.zones(); it != ZoneIterator(); ++it) {
                if (!ruleArea(*it)) {
                    out.push_back(slotOf(it));
                }
            }
            return out;
        }

        /// The zone at `child` of `item`, or `item` itself when `child` is none;
        /// null when there is no zone there.
        template <class Item>
        [[nodiscard]] auto* zoneIn(Item& item, std::optional<std::size_t> child) {
            if (!child) {
                return qicad::getIf<board::ZoneItem>(&item);
            }
            auto* instance = qicad::getIf<board::FootprintInstanceItem>(&item);
            return instance && *child < instance->footprint.items.size() ? qicad::getIf<board::ZoneItem>(&instance->footprint.items[*child])
                                                                         : decltype(qicad::getIf<board::ZoneItem>(&item)){};
        }

        /// The outer loops of `shape`: a land without its drilled hole.
        BRep2d solid(const BRep2d& shape) {
            BRep2d out;
            for (const auto& loop : shape.loops) {
                if (loop.signedArea() > 0.0) {
                    out.loops.push_back(loop);
                }
            }
            return out;
        }

        /// `shape` with its loops turned so its outer loops turn from the x
        /// axis toward the y axis, as a mirroring placement may leave them
        /// the other way.
        BRep2d upright(BRep2d shape) {
            if (shape.signedArea() < 0.0) {
                for (auto& loop : shape.loops) {
                    loop = loop.reversed();
                }
            }
            return shape;
        }

        /// Whether `a` and `b` are the same net: both named, the same name.
        bool sameNet(const std::optional<NetName>& a, const std::optional<NetName>& b) {
            return a && b && !a->name.empty() && a->name == b->name;
        }

        /// Whether the boxes `a` and `b` share a point.
        bool meet(const geo::Box2d& a, const geo::Box2d& b) {
            return !(a.max().x() < b.min().x() || b.max().x() < a.min().x() || a.max().y() < b.min().y() || b.max().y() < a.min().y());
        }

        /// `shape` grown by `gap` among `obstacles`: none for a negative
        /// gap, which suppresses the knockout rather than letting the fill
        /// overlap the shape.
        void knockOut(std::vector<BRep2d>& obstacles, const BRep2d& shape, double gap) {
            if (gap >= 0.0) {
                obstacles.push_back(shape.expanded(gap));
            }
        }

        /// `box` grown by `amount` all round.
        geo::Box2d grown(const geo::Box2d& box, double amount) {
            return {box.min() - Vector2d{amount, amount}, box.max() + Vector2d{amount, amount}};
        }

        /// The pieces a circular arc of `radius` sweeping `sweep` is
        /// flattened into within `maxError` (as geo::BRep::flattened()
        /// divides it).
        std::size_t arcPieces(double radius, double sweep, double maxError) {
            double step = radius > maxError ? 2.0 * std::acos(1.0 - maxError / radius) : std::numbers::pi;
            step = std::min(step, 2.0 * std::numbers::pi / 3.0);
            return std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::abs(sweep) / step)));
        }

        /// The point at `s`, from 0 at its start to 1 at its end, along a
        /// curved edge.
        Point2d pointAlong(const BRep2d::Edge& edge, double s) { return BRep2d::pointAlong(edge, s); }

        /// The part of a curved edge from `s0` to `s1` along it, as the same
        /// kind of edge.
        BRep2d::Edge pieceOf(const BRep2d::Edge& edge, double s0, double s1) { return BRep2d::part(edge, s0, s1); }

        /// The pieces a curved edge is flattened into within `maxError`, as
        /// geo::BRep::flattened() divides it; 0 for a line.
        std::size_t piecesOf(const BRep2d::Edge& edge, double maxError) {
            return std::visit(
                [&](const auto& e) -> std::size_t {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Line2d>) {
                        return 0;
                    } else if constexpr (std::is_same_v<E, geo::Arc2d>) {
                        return arcPieces(e.radius, e.sweep.radians(), maxError);
                    } else if constexpr (std::is_same_v<E, geo::EllipseArc2d>) {
                        return arcPieces(std::max(std::abs(e.radii.x()), std::abs(e.radii.y())), e.sweep.radians(), maxError);
                    } else if constexpr (std::is_same_v<E, geo::OffsetCurve2d>) {
                        return BRep2d::flatteningSteps(e, maxError);
                    } else {
                        const double bend =
                            std::max((e.start - e.control1 * 2.0 + e.control2).magnitude(), (e.control1 - e.control2 * 2.0 + e.end).magnitude());
                        return std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(3.0 * bend / (4.0 * maxError)))));
                    }
                },
                edge);
        }

        /// The direction `edge` leaves its start in, or arrives at its end
        /// in; none where it has no length.
        std::optional<Vector2d> heading(const BRep2d::Edge& edge, bool atEnd) {
            const auto unit = [](const Vector2d& v) {
                const double length = v.magnitude();
                return length > 0.0 ? std::optional(v * (1.0 / length)) : std::nullopt;
            };
            if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                return unit(line->end - line->start);
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                const geo::Angled at = atEnd ? arc->end() : arc->start;
                const double turn = arc->sweep.radians() >= 0.0 ? 1.0 : -1.0;
                return Vector2d{-at.sin() * turn, at.cos() * turn};
            }
            // Elliptical arcs and Béziers by a step a millionth along them.
            constexpr double step = 1e-6;
            return atEnd ? unit(pointAlong(edge, 1.0) - pointAlong(edge, 1.0 - step)) : unit(pointAlong(edge, step) - pointAlong(edge, 0.0));
        }

        /// Whether the loop turns where `before` meets `after`.
        bool corner(const BRep2d::Edge& before, const BRep2d::Edge& after) {
            const auto in = heading(before, true);
            const auto out = heading(after, false);
            return in && out && in->x() * out->x() + in->y() * out->y() < 1.0 - 1e-9;
        }

        /// `loop` with the end of each curve at a corner taken as the chord
        /// the board's tolerance would flatten it to, as the side that
        /// corner's smoothing measures against.
        std::vector<BRep2d::Edge> chordedAtCorners(const std::vector<BRep2d::Edge>& loop, double maxError) {
            const std::size_t n = loop.size();
            std::vector<BRep2d::Edge> out;
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t pieces = piecesOf(loop[i], maxError);
                const bool atStart = pieces > 0 && corner(loop[(i + n - 1) % n], loop[i]);
                const bool atEnd = pieces > 0 && corner(loop[i], loop[(i + 1) % n]);
                const std::size_t taken = (atStart ? 1U : 0U) + (atEnd ? 1U : 0U);
                if (taken == 0) {
                    out.push_back(loop[i]);
                    continue;
                }
                const double piece = 1.0 / static_cast<double>(pieces);
                if (pieces <= taken) {
                    // Nothing of the curve is left between its chords.
                    for (std::size_t k = 0; k < pieces; ++k) {
                        out.emplace_back(geo::Line2d{pointAlong(loop[i], piece * static_cast<double>(k)), pointAlong(loop[i], piece * static_cast<double>(k + 1))});
                    }
                    continue;
                }
                const double from = atStart ? piece : 0.0;
                const double to = atEnd ? 1.0 - piece : 1.0;
                if (atStart) {
                    out.emplace_back(geo::Line2d{pointAlong(loop[i], 0.0), pointAlong(loop[i], from)});
                }
                out.push_back(pieceOf(loop[i], from, to));
                if (atEnd) {
                    out.emplace_back(geo::Line2d{pointAlong(loop[i], to), pointAlong(loop[i], 1.0)});
                }
            }
            return out;
        }

        /// `shape` with its corners chamfered, or filleted, by `radius`: at
        /// a corner between two lines, a chamfer reaches along each side the
        /// lesser of `radius` and half the side; a fillet's radius is cut
        /// down so that it reaches no more than half of either side.  A
        /// corner next to a curve meets the chord at the curve's end (see
        /// chordedAtCorners()).
        BRep2d smoothed(const BRep2d& shape, board::ZoneSmoothing smoothing, double radius, double maxError) {
            if (!(radius > 0.0)) {
                return shape;
            }
            BRep2d out;
            for (const auto& given : shape.loops) {
                const std::vector<BRep2d::Edge> edges = chordedAtCorners(given.edges, maxError);
                const std::size_t n = edges.size();
                // How far back along each side its corners take.
                std::vector<double> before(n, 0.0);  // at the side's start
                std::vector<double> after(n, 0.0);   // at its end
                std::vector<std::optional<BRep2d::Edge>> corners(n);  // after side i
                for (std::size_t i = 0; i < n; ++i) {
                    const auto* in = std::get_if<geo::Line2d>(&edges[i]);
                    const auto* onward = std::get_if<geo::Line2d>(&edges[(i + 1) % n]);
                    if (in == nullptr || onward == nullptr || n < 3) {
                        continue;
                    }
                    const double inLength = (in->end - in->start).magnitude();
                    const double outLength = (onward->end - onward->start).magnitude();
                    if (!(inLength > 0.0) || !(outLength > 0.0)) {
                        continue;
                    }
                    const Vector2d u = (in->end - in->start) * (1.0 / inLength);
                    const Vector2d v = (onward->end - onward->start) * (1.0 / outLength);
                    const double turn = std::acos(std::clamp(u.x() * v.x() + u.y() * v.y(), -1.0, 1.0));
                    if (turn < 1e-9 || turn > std::numbers::pi - 1e-9) {
                        continue;
                    }
                    const Point2d at = in->end;
                    double back = 0.0;
                    double forward = 0.0;
                    if (smoothing == board::ZoneSmoothing::Chamfer) {
                        back = std::min(radius, inLength / 2.0);
                        forward = std::min(radius, outLength / 2.0);
                        corners[i] = geo::Line2d{at - u * back, at + v * forward};
                    } else {
                        back = forward = std::min({radius * std::tan(turn / 2.0), inLength / 2.0, outLength / 2.0});
                        const double fillet = back / std::tan(turn / 2.0);
                        const bool left = u.x() * v.y() - u.y() * v.x() > 0.0;
                        const Vector2d normal = left ? Vector2d{-u.y(), u.x()} : Vector2d{u.y(), -u.x()};
                        const Point2d from = at - u * back;
                        const Point2d center = from + normal * fillet;
                        const Vector2d start = from - center;
                        corners[i] = geo::Arc2d{center, fillet, geo::Angled::radians(std::atan2(start.y(), start.x())), geo::Angled::radians(left ? turn : -turn)};
                    }
                    after[i] = back;
                    before[(i + 1) % n] = forward;
                }
                BRep2d::Loop smooth;
                for (std::size_t i = 0; i < n; ++i) {
                    if (const auto* line = std::get_if<geo::Line2d>(&edges[i]); line != nullptr && (before[i] > 0.0 || after[i] > 0.0)) {
                        const Vector2d along = (line->end - line->start) * (1.0 / (line->end - line->start).magnitude());
                        const Point2d start = line->start + along * before[i];
                        const Point2d end = line->end - along * after[i];
                        if ((end - start).magnitude() > 1e-9) {
                            smooth.edges.emplace_back(geo::Line2d{start, end});
                        }
                    } else {
                        smooth.edges.push_back(edges[i]);
                    }
                    if (corners[i]) {
                        smooth.edges.push_back(*corners[i]);
                    }
                }
                out.loops.push_back(std::move(smooth));
            }
            return out;
        }

        /// The square-ended spoke `width` wide from `from` along the unit
        /// `direction` for `length`, in the frame it is given in.
        BRep2d spoke(const Point2d& from, const Vector2d& direction, double length, double width) {
            const Vector2d side = Vector2d{-direction.y(), direction.x()} * (width / 2.0);
            const Point2d to = from + direction * length;
            const Point2d corners[] = {from - side, to - side, to + side, from + side};
            BRep2d::Loop loop;
            for (std::size_t i = 0; i < 4; ++i) {
                loop.edges.emplace_back(geo::Line2d{corners[i], corners[(i + 1) % 4]});
            }
            return BRep2d{{std::move(loop)}};
        }

        /// What a part of an item's copper is, as a zone's fill treats it.
        struct PartKind {
            const board::PadItem* pad = nullptr;
            /// A pad or via: its land is cleared without its hole.
            bool drilled = false;
            /// A pad, via, track or routed arc: it connects a fill it touches.
            bool connects = false;
            /// A graphic shape: of the fill's net, it connects it for island analysis alone, being
            /// cleared and joined otherwise as other copper is.
            bool graphic = false;
            bool zone = false;
            bool barcode = false;
            std::optional<NetName> net;
        };

        /// What `value`, a board item or a footprint's child, is.
        template <class Value>
        PartKind kindOf(const Value& value) {
            return qicad::visit(
                [](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    PartKind out;
                    if constexpr (std::is_same_v<T, board::PadItem>) {
                        out = {&v, true, true, false, false, false, v.net};
                    } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                        out = {nullptr, true, true, false, false, false, v.net};
                    } else if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem>) {
                        out.connects = true;
                    } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                        out.graphic = true;
                    } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                        out.zone = true;
                    } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                        out.barcode = true;
                    }
                    return out;
                },
                value);
        }

        /// Whether each of `points`, put on the one-nanometre grid, lies
        /// inside `shape` and not on its boundary, found for them all
        /// together.
        std::vector<bool> strictlyInside(const BRep2d& shape, const std::vector<Point2d>& points) {
            std::vector<bool> out(points.size(), false);
            if (shape.loops.empty()) {
                return out;
            }
            std::vector<Point2d> onGrid;
            onGrid.reserve(points.size());
            for (const Point2d& point : points) {
                onGrid.emplace_back(std::round(point.x() * 1e6) / 1e6, std::round(point.y() * 1e6) / 1e6);
            }
            const std::vector<int> windings = shape.windingsAt(onGrid);
            const std::vector<bool> clear = shape.beyond(onGrid, 1e-12);
            for (std::size_t i = 0; i < points.size(); ++i) {
                out[i] = windings[i] != 0 && clear[i];
            }
            return out;
        }

        /// The convex hull of `shape`, its curves flattened within
        /// `maxError` first.
        BRep2d convexHull(const BRep2d& shape, double maxError) {
            std::vector<Point2d> points;
            for (const auto& loop : shape.flattened(maxError).loops) {
                for (const auto& edge : loop.edges) {
                    points.push_back(BRep2d::startPoint(edge));
                }
            }
            std::ranges::sort(points, [](const Point2d& a, const Point2d& b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
            points.erase(std::unique(points.begin(), points.end(), [](const Point2d& a, const Point2d& b) { return a.x() == b.x() && a.y() == b.y(); }),
                         points.end());
            if (points.size() < 3) {
                return shape;
            }
            // Andrew's monotone chain, turning from the x axis toward the y.
            const auto turn = [](const Point2d& o, const Point2d& a, const Point2d& b) {
                return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
            };
            std::vector<Point2d> hull(2 * points.size());
            std::size_t k = 0;
            for (std::size_t i = 0; i < points.size(); ++i) {
                while (k >= 2 && turn(hull[k - 2], hull[k - 1], points[i]) <= 0.0) {
                    --k;
                }
                hull[k++] = points[i];
            }
            for (std::size_t i = points.size() - 1, lower = k + 1; i-- > 0;) {
                while (k >= lower && turn(hull[k - 2], hull[k - 1], points[i]) <= 0.0) {
                    --k;
                }
                hull[k++] = points[i];
            }
            hull.resize(k - 1);
            BRep2d::Loop loop;
            for (std::size_t i = 0; i < hull.size(); ++i) {
                loop.edges.emplace_back(geo::Line2d{hull[i], hull[(i + 1) % hull.size()]});
            }
            return BRep2d{{std::move(loop)}};
        }

        /// How far a fill keeps from a barcode of another net: its built-in
        /// visual-separation rule.
        constexpr double barcodeSeparation = 1.0;

        /// How far the width filter for `minThickness` shrinks a fill and
        /// grows it back.  The filter takes a fill's parts narrower than
        /// `minThickness` away: it is shrunk by half of it less a micrometre
        /// with square joins, blobs left smaller than it across dropped
        /// (webCore()), and the rest grown back with round joins and clipped
        /// to the fill (webRegrown()).
        double webInset(double minThickness) { return minThickness / 2.0 - 0.001; }

        /// The width filter's first half: `fill` shrunk by its inset with
        /// square joins, without the blobs left smaller than `minThickness`
        /// across.
        BRep2d webCore(const BRep2d& fill, double minThickness) {
            const double inset = webInset(minThickness);
            if (!(inset > 0.0) || fill.loops.empty()) {
                return fill;
            }
            std::vector<BRep2d> kept;
            for (auto& part : fill.expanded(-inset, BRep2d::Join::square).components()) {
                const Vector2d size = part.boundingBox().size();
                if (std::max(size.x(), size.y()) >= minThickness) {
                    kept.push_back(std::move(part));
                }
            }
            return detail::joinedShapes(std::move(kept));
        }

        /// The width filter's second half: `core` grown back by its inset
        /// with round joins, and clipped to the `fill` it came from.
        BRep2d webRegrown(const BRep2d& core, const BRep2d& fill, double minThickness) {
            const double inset = webInset(minThickness);
            if (!(inset > 0.0) || fill.loops.empty()) {
                return fill;
            }
            return core.expanded(inset).intersected(fill);
        }

        /// `fill`, the width-filtered fill grown back from `core` (see
        /// webCore()), hatched as `settings` ask, the grid's phase
        /// `position`: bars `hatchThickness` wide (no thinner than
        /// `minThickness` and a micrometre) between square holes `hatchGap`
        /// across; or, with `furtherHatchGaps`, those and it in turn, both
        /// ways, a pitch then being a bar and gap of each.  Each hole is
        /// built `minThickness` wider than the gap, with its corner of least x and y on a multiple of the pitch from
        /// the board's origin.  It is smoothed by the smoothing settings,
        /// turned about the origin by `hatchOrientation`, moved by `position`
        /// modulo the pitch, then clipped to `core` shrunk further by the bar
        /// width less `minThickness` (at least twice `maxError`) and to
        /// `outline` (the stored one, flattened) shrunk by `minThickness`,
        /// both with square joins.  A clipped hole smaller than
        /// `hatchMinHoleArea` of its full square is dropped, as is one whose
        /// interior wholly holds any of `guarded` (solid vias' discs).  A
        /// thermal relief's ring, which begins at the fill's edge, is never
        /// inside a clipped hole, so spares none.  The holes are taken from
        /// `core` before the width filter grows it back, which takes back the
        /// edge of every hole: as each lies inside `core`, apart from the
        /// others, that is `fill` less each hole shrunk by the filter's
        /// inset, round where it is concave.
        BRep2d hatched(const BRep2d& fill, const BRep2d& core, const BRep2d& outline, const ZoneSettings& settings, const Point2d& position,
                       std::span<const BRep2d> guarded, double maxError) {
            const double width = std::max(settings.hatchThickness, settings.minThickness + 0.001);
            // The gaps the lines are apart in turn, and where in a pitch each begins.
            std::vector<double> gaps{settings.hatchGap};
            gaps.insert(gaps.end(), settings.furtherHatchGaps.begin(), settings.furtherHatchGaps.end());
            std::vector<double> starts;
            double pitch = 0.0;
            for (const double gap : gaps) {
                starts.push_back(pitch);
                pitch += width + gap;
            }
            const double inset = webInset(settings.minThickness);
            // Holes of no area take nothing.
            if (std::ranges::none_of(gaps, [&](double gap) { return gap + settings.minThickness > 0.0; }) || fill.loops.empty()) {
                return fill;
            }
            const BRep2d inFill = core.expanded(-std::max(width - settings.minThickness, 2.0 * maxError), BRep2d::Join::square);
            const BRep2d inOutline =
                settings.minThickness > 0.0 ? outline.expanded(-settings.minThickness, BRep2d::Join::square) : outline;
            if (inFill.loops.empty() || inOutline.loops.empty()) {
                return fill;
            }
            // The holes' corners: none, chamfered, or filleted (any level
            // above two as two, the arcs being exact).
            const auto holeBetween = [&](double across, double down) {
                const double gap = std::min(across, down);
                const Vector2d size = Vector2d{across, down} + Vector2d{1.0, 1.0} * settings.minThickness;
                BRep2d hole = spoke(Point2d{0.0, size.y() / 2.0}, Vector2d{1.0, 0.0}, size.x(), size.y());
                double radius = std::round(gap * settings.hatchSmoothingValue / 2.0 * 1e6) / 1e6;
                if (settings.hatchSmoothingLevel > 0 && radius > 0.02) {
                    const auto smoothing = settings.hatchSmoothingLevel == 1 || radius < 0.04 ? board::ZoneSmoothing::Chamfer : board::ZoneSmoothing::Fillet;
                    radius = std::min(radius + settings.minThickness / 2.0, gap / 2.0);
                    hole = smoothed(hole, smoothing, radius, maxError);
                }
                return hole;
            };
            /// A hole of a pitch's square: where its corner of least x and y is, and the area under
            /// which a clipped one is dropped.
            struct Hole {
                BRep2d shape;
                Vector2d corner;
                double minArea;
            };
            std::vector<Hole> pattern;
            for (std::size_t i = 0; i < gaps.size(); ++i) {
                for (std::size_t j = 0; j < gaps.size(); ++j) {
                    const double area = (gaps[i] + settings.minThickness) * (gaps[j] + settings.minThickness);
                    if (area > 0.0) {
                        pattern.push_back({holeBetween(gaps[i], gaps[j]), Vector2d{starts[i], starts[j]}, settings.hatchMinHoleArea * area});
                    }
                }
            }
            const Vector2d phase{std::fmod(position.x(), pitch), std::fmod(position.y(), pitch)};
            const Matrix3x3d toBoard = geo::translationMatrix(phase) * geo::placementRotationMatrix(settings.hatchOrientation);
            const Matrix3x3d fromBoard = toBoard.inverse().value_or(Matrix3x3d::identity());
            // The cells the clipped region's box covers, in the grid's frame.
            const geo::Box2d box = inFill.boundingBox();
            double low[2] = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
            double high[2] = {std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
            for (const Point2d& corner : {box.min(), box.max(), Point2d{box.min().x(), box.max().y()}, Point2d{box.max().x(), box.min().y()}}) {
                const Point2d at = geo::transformPoint(fromBoard, corner);
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    low[axis] = std::min(low[axis], at[axis]);
                    high[axis] = std::max(high[axis], at[axis]);
                }
            }
            // Grown a nanometre, so that a hole touching one does not enclose it.
            std::vector<BRep2d> margins;
            std::vector<geo::Box2d> marginBoxes;
            for (const auto& shape : guarded) {
                if (!shape.loops.empty()) {
                    margins.push_back(shape.expanded(1e-6));
                    marginBoxes.push_back(margins.back().boundingBox());
                }
            }
            std::vector<BRep2d> holes;
            for (auto i = static_cast<std::int64_t>(std::floor(low[0] / pitch)); static_cast<double>(i) * pitch <= high[0]; ++i) {
                for (auto j = static_cast<std::int64_t>(std::floor(low[1] / pitch)); static_cast<double>(j) * pitch <= high[1]; ++j) {
                    const Vector2d cell{static_cast<double>(i) * pitch, static_cast<double>(j) * pitch};
                    for (const auto& [shape, offset, minArea] : pattern) {
                        const Matrix3x3d at = toBoard * geo::translationMatrix(cell + offset);
                        BRep2d placed = upright(detail::placedShape(shape, at));
                        if (!meet(placed.boundingBox(), box)) {
                            continue;
                        }
                        for (auto& part : placed.intersected(inFill).intersected(inOutline).components()) {
                            if (part.signedArea() < minArea) {
                                continue;
                            }
                            const geo::Box2d partBox = part.boundingBox();
                            bool encloses = false;
                            for (std::size_t g = 0; g < margins.size() && !encloses; ++g) {
                                encloses = partBox.contains(marginBoxes[g].min()) && partBox.contains(marginBoxes[g].max()) && margins[g].subtracted(part).loops.empty();
                            }
                            if (encloses) {
                                continue;
                            }
                            if (inset > 0.0) {
                                part = part.expanded(-inset);
                            }
                            if (!part.loops.empty()) {
                                holes.push_back(std::move(part));
                            }
                        }
                    }
                }
            }
            return fill.subtracted(std::span<const BRep2d>(holes));
        }

        /// The thieving `pattern` made from `core`, the zone's cleared fill
        /// `whole` shrunk by the width filter (see webCore()), and grown back
        /// as the filter grows it, within `whole`: its grid turned about the
        /// origin by its orientation, then moved by `position`.  Dots and
        /// squares are centred on a grid `size` and `gap` apart, every second
        /// row from the first moved half a stride along when staggered, the
        /// first being the lowest whose centres reach the box of `core`.
        /// Each is built `minThickness` smaller than `size` (but some
        /// nanometres across), and kept where its centre lies inside `core`
        /// shrunk, with square joins, by half that and a nanometre.  Hatch
        /// takes square voids `gap` and `minThickness` across, centred
        /// between the grid's lines and clipped to `core` shrunk by `width`
        /// with square joins, from `core`, so leaving bars `width` wide and a
        /// border.  A length the pattern uses that is not positive makes no
        /// fill.
        BRep2d thieved(const BRep2d& whole, const BRep2d& core, const board::ZoneThieving& pattern, double minThickness, const Point2d& position) {
            const bool hatch = pattern.pattern == board::ThievingPattern::Hatch;
            if (!(pattern.gap > 0.0) || !(hatch ? pattern.width > 0.0 : pattern.size > 0.0)) {
                return {};
            }
            const double stride = hatch ? pattern.width + pattern.gap : pattern.size + pattern.gap;
            const double inset = webInset(minThickness);
            const BRep2d fill = webRegrown(core, whole, minThickness);
            const double half = hatch ? (pattern.gap + minThickness) / 2.0
                                      : std::max(pattern.size - minThickness, pattern.pattern == board::ThievingPattern::Dots ? 2e-6 : 1e-6) / 2.0;
            // Where a void may cut, or a stamp's centre may lie.
            const BRep2d region = core.expanded(-(hatch ? pattern.width : half + 1e-6), BRep2d::Join::square);
            if (fill.loops.empty() || region.loops.empty()) {
                return hatch ? fill : BRep2d{};
            }
            const Matrix3x3d toBoard = geo::translationMatrix(Vector2d{position.x(), position.y()}) * geo::placementRotationMatrix(pattern.orientation);
            const Matrix3x3d fromBoard = toBoard.inverse().value_or(Matrix3x3d::identity());
            const geo::Box2d box = (hatch ? region : core).boundingBox();
            double low[2] = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
            double high[2] = {std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
            for (const Point2d& corner : {box.min(), box.max(), Point2d{box.min().x(), box.max().y()}, Point2d{box.max().x(), box.min().y()}}) {
                const Point2d at = geo::transformPoint(fromBoard, corner);
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    low[axis] = std::min(low[axis], at[axis]);
                    high[axis] = std::max(high[axis], at[axis]);
                }
            }
            // Each cell's centre in the pattern's frame, a void's half a
            // stride off the grid's points; for stamps, from the first row
            // whose centres reach the box of `core`.
            const double off = hatch ? stride / 2.0 : 0.0;
            const double reach = hatch ? half : 0.0;
            std::vector<Point2d> centres;
            const auto first = static_cast<std::int64_t>(std::ceil((low[1] - reach - off) / stride));
            for (std::int64_t j = first; static_cast<double>(j) * stride + off <= high[1] + reach; ++j) {
                const double shift = off + (!hatch && pattern.stagger && (j - first) % 2 != 0 ? stride / 2.0 : 0.0);
                for (auto i = static_cast<std::int64_t>(std::ceil((low[0] - reach - shift) / stride)); static_cast<double>(i) * stride + shift <= high[0] + reach;
                     ++i) {
                    centres.push_back(Point2d{static_cast<double>(i) * stride + shift, static_cast<double>(j) * stride + off});
                }
            }
            const auto square = [&](const Point2d& centre, double side) {
                return upright(detail::placedShape(spoke(centre - Vector2d{side / 2.0, 0.0}, Vector2d{1.0, 0.0}, side, side), toBoard));
            };
            std::vector<BRep2d> pieces;
            if (hatch) {
                for (const Point2d& centre : centres) {
                    for (auto& part : square(centre, 2.0 * half).intersected(region).components()) {
                        if (inset > 0.0) {
                            part = part.expanded(-inset);
                        }
                        if (!part.loops.empty()) {
                            pieces.push_back(std::move(part));
                        }
                    }
                }
                return fill.subtracted(std::span<const BRep2d>(pieces));
            }
            std::vector<Point2d> onBoard;
            onBoard.reserve(centres.size());
            for (const Point2d& centre : centres) {
                onBoard.push_back(geo::transformPoint(toBoard, centre));
            }
            const std::vector<bool> inside = strictlyInside(region, onBoard);
            for (std::size_t k = 0; k < centres.size(); ++k) {
                if (inside[k]) {
                    pieces.push_back(pattern.pattern == board::ThievingPattern::Dots ? geo::Circle<double>{onBoard[k], half}.brep()
                                                                                       : square(centres[k], 2.0 * half));
                }
            }
            const BRep2d stamps = detail::joinedShapes(std::move(pieces));
            return (inset > 0.0 ? stamps.expanded(inset) : stamps).intersected(whole);
        }

        /// A pad's thermal relief, waiting for the fill its spokes join.
        struct Thermal {
            /// The pad's frame on the board.
            Matrix3x3d frame;
            /// The land in the pad's frame.
            BRep2d land;
            double gap = 0.0;
            double width = 0.0;
            /// How many spokes it has, evenly turned from `angle`.
            std::int64_t count = 4;
            geo::Angled angle;
            /// A custom pad's spoke centre lines, its `gr_vector`s, in the
            /// pad's frame.
            std::vector<board::PadThermalVector> vectors;
            /// Whether the pad's spokes follow `vectors` rather than the
            /// evenly turned ones: so whenever its layer lists any `gr_vector`,
            /// even one that cannot be used.
            bool templated = false;
        };

        /// What an edit changed, for the ZoneFill job to refill around.
        struct ChangedParts {
            /// A part of an item, on one layer.
            struct Part {
                /// The layer it is on; none for a hole, on any it goes through.
                std::optional<std::string> layer;
                geo::Box2d box;
            };

            /// What a zone may have to keep clear of or connect to, as it was and
            /// as it is.
            std::vector<Part> parts;
            /// The copper zones changed, added or gone.
            std::set<detail::ZoneKey> zones;
            /// Around each Edge.Cuts shape changed, as it was and as it is.
            std::vector<geo::Box2d> edges;
            /// Whether the board's default hatch positions differ, which the phase
            /// of a hatched or thieving zone may come from.
            bool hatchPositions = false;
        };

        /// A zone's new fill, and whether it was made: a zone not made ready
        /// to fill keeps its fill.
        struct Filled {
            std::vector<board::FilledPolygon> polygons;
            bool regenerated = true;
        };

        /// Fills a board's zones, each against the fills made before it, the
        /// layers at once.
        class ZoneFiller {
        public:
            /// A filler working out for itself what it needs of `board` under
            /// `rules`, as a refill must: its rules and environment are the caller's.
            ZoneFiller(const Board& board, const Environment& environment, const CustomRules* rules, const board::ZoneFills& fills)
                : ZoneFiller(board, environment, fills, std::make_optional<ClearanceResolver>(board, environment, rules), nullptr,
                             std::make_optional<detail::ShownText>(detail::shownText(board, environment, nullptr, nullptr)), nullptr,
                             std::make_optional<board::SpatialIndex>(board, environment), nullptr) {}

            /// A filler of `board` using what jobs have already worked out of it.
            ZoneFiller(const Board& board, const Environment& environment, const board::ZoneFills& fills, const ClearanceResolver& clearances,
                       const detail::ShownText& shown, const board::SpatialIndex& index)
                : ZoneFiller(board, environment, fills, std::nullopt, &clearances, std::nullopt, &shown, std::nullopt, &index) {}

        private:
            ZoneFiller(const Board& board, const Environment& environment, const board::ZoneFills& fills, std::optional<ClearanceResolver> ownClearances,
                       const ClearanceResolver* clearances, std::optional<detail::ShownText> ownShown, const detail::ShownText* shown,
                       std::optional<board::SpatialIndex> ownIndex, const board::SpatialIndex* index)
                : _board(board), _environment(environment), _fills(fills), _ownClearances(std::move(ownClearances)),
                  _clearances(_ownClearances ? *_ownClearances : *clearances), _ownShown(std::move(ownShown)), _shown(_ownShown ? *_ownShown : *shown),
                  _ownIndex(std::move(ownIndex)), _index(_ownIndex ? *_ownIndex : *index), _stack(detail::copperStack(board)), _zones(copperZones(board)), _edge(detail::clippingRegion(board)), _edgeCuts(detail::edgeCuts(board)) {
                for (const auto& layer : _stack) {
                    _layers[layer];
                }
                if (const Project* project = environment.project; project && project->boardSettings() && project->boardSettings()->designSettings &&
                                                                   project->boardSettings()->designSettings->rules) {
                    const auto& limits = project->boardSettings()->designSettings->rules->minLimits;
                    if (const auto found = limits.find("min_hole_clearance"); found != limits.end()) {
                        _holeClearance = found->second;
                    }
                    if (const auto found = limits.find("min_copper_edge_clearance"); found != limits.end()) {
                        _edgeClearance = found->second;
                    }
                    if (const auto& tolerance = project->boardSettings()->designSettings->rules->maxError) {
                        _maxError = std::clamp(*tolerance, 0.001, 1.0);
                    }
                }
                const auto& items = board.items();
                _layerDepths = detail::layerDepths(board, _stack);
                for (const auto& item : items) {
                    if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                        _widestOpening = std::max(_widestOpening, detail::holeOpenings(*via, _stack, _layerDepths).largest);
                    }
                    if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                        for (const auto& child : footprint->footprint.items) {
                            if (const auto* pad = qicad::getIf<board::PadItem>(&child)) {
                                _widestOpening = std::max(_widestOpening, detail::holeOpenings(*pad, *footprint, _stack, _layerDepths).largest);
                                _largestThermalGap = std::max(_largestThermalGap, pad->thermalGap.value_or(0.0));
                                if (pad->padstack) {
                                    for (const auto& entry : pad->padstack->layers) {
                                        _largestThermalGap = std::max(_largestThermalGap, entry.thermalGap.value_or(0.0));
                                    }
                                }
                            }
                        }
                    }
                }
            }

        public:
            /// Limits filling to what `changes` can have changed since `previous`,
            /// once every zone is made ready: on each layer, a zone changed, a zone
            /// near a part changed, and a zone ranked below a zone refilled or gone
            /// that could have touched it; and on all its layers, a zone that an
            /// Edge.Cuts shape changed comes within its clearance of, or where the
            /// board's region differs over it.  A zone's fill depends on nothing else,
            /// but whether its parts are islands depends on the fills of its net it
            /// touches, and those they touch, so those are found again for any zone
            /// joined that way to one refilled or gone, though it is not refilled.
            void planFrom(const detail::FillState& previous, const ChangedParts& changes) {
                _previous = &previous;
                Plan plan;
                const auto rankOf = [](const detail::FilledZoneRecord& record) { return ZoneSlot{0, std::nullopt, record.teardrop, record.priority, record.uuid}; };
                /// What was refilled or has gone, and could take from those below.
                struct Source {
                    ZoneSlot rank;
                    geo::Box2d box;
                };
                std::map<std::string, std::vector<Source>> sources;
                /// A zone refilled or gone, whose net others may have connected through.
                struct Joined {
                    std::string net;
                    geo::Box2d box;
                };
                std::map<std::string, std::vector<Joined>> joins;
                for (const auto& key : changes.zones) {
                    if (const auto record = previous.zones.find(key); record != previous.zones.end()) {
                        for (const auto& [layer, fill] : record->second.layers) {
                            sources[layer].push_back({rankOf(record->second), record->second.outline});
                            joins[layer].push_back({record->second.net, record->second.outline});
                        }
                    }
                }
                std::vector<ZoneSlot> ranked = _zones;
                std::ranges::stable_sort(ranked, above);
                constexpr double rounding = 1e-6;
                // A zone is cut by the board's region and by Edge.Cuts shapes near
                // it, each with its clearance.  What the region lost or gained is
                // what lies between the edges as they were and as they are, which
                // a zone can be in without touching either.
                const double edgeClearanceNow = edgeClearance();
                const double edgeReach = std::max({previous.edgeClearance, edgeClearanceNow, _clearances.largestRuleValue()}) + rounding;
                std::vector<geo::Box2d> edges = changes.edges;
                if (previous.edgeClearance != edgeClearanceNow) {
                    for (const auto& cut : _edgeCuts) {
                        edges.push_back(cut.edges.boundingBox());
                    }
                }
                std::vector<geo::Box2d> regionChanges;
                const bool clippingChanged = previous.edge.loops.empty() != _edge.loops.empty();
                if (!clippingChanged && !changes.edges.empty() && !(previous.edge == _edge)) {
                    for (const BRep2d& part : previous.edge.subtracted(_edge).components()) {
                        regionChanges.push_back(part.boundingBox());
                    }
                    for (const BRep2d& part : _edge.subtracted(previous.edge).components()) {
                        regionChanges.push_back(part.boundingBox());
                    }
                }
                const auto edgeChangesIt = [&](const Made& made, const geo::Box2d& box) {
                    if (std::ranges::any_of(edges, [&](const geo::Box2d& edge) { return meet(grown(edge, edgeReach), box); }) ||
                        std::ranges::any_of(regionChanges, [&](const geo::Box2d& change) { return meet(grown(change, rounding), box); })) {
                        return true;
                    }
                    // Between a region and none, what differs is all that is outside it.
                    return clippingChanged && !made.outline.subtracted(_edge.loops.empty() ? previous.edge : _edge).loops.empty();
                };
                for (const ZoneSlot& slot : ranked) {
                    const auto made = _made.find(slot.reference());
                    if (made == _made.end() || !made->second.filled) {
                        continue;
                    }
                    const detail::ZoneKey key{_board.itemIds()[slot.item], slot.child};
                    const auto record = previous.zones.find(key);
                    const geo::Box2d box = made->second.outline.boundingBox();
                    const bool isNew = record == previous.zones.end() || changes.zones.contains(key) || edgeChangesIt(made->second, box) ||
                                       (changes.hatchPositions && made->second.settings.mode != board::ZoneFillMode::Polygon);
                    const double reach = std::max(made->second.reach, record == previous.zones.end() ? 0.0 : record->second.reach) + rounding;
                    const board::ZoneItem& zone = *zoneIn(_board.items()[slot.item], slot.child);
                    // A layer it was on that has gone from the board takes its
                    // polygons there with it.
                    if (record != previous.zones.end() &&
                        std::ranges::any_of(record->second.layers, [&](const auto& held) { return std::ranges::find(_stack, held.first) == _stack.end(); })) {
                        plan.dropping.insert(slot.reference());
                    }
                    for (const auto& layer : _stack) {
                        if (!onLayer(zone, layer)) {
                            continue;
                        }
                        auto& onThisLayer = sources[layer];
                        const bool refill =
                            isNew || !record->second.layers.contains(layer) ||
                            std::ranges::any_of(changes.parts, [&](const ChangedParts::Part& part) { return (!part.layer || *part.layer == layer) && meet(grown(part.box, reach), box); }) ||
                            std::ranges::any_of(onThisLayer, [&](const Source& source) { return above(source.rank, slot) && meet(grown(source.box, reach), box); });
                        if (refill) {
                            plan.filling.emplace(slot.reference(), layer);
                            plan.islands[layer].insert(slot.reference());
                            joins[layer].push_back({netOf(zone), box});
                            onThisLayer.push_back({slot, box});
                        }
                    }
                }
                // Outward from those through what touches them, which their boxes
                // must meet to do; a zone with no net shares it with nothing.
                for (auto& [layer, joined] : joins) {
                    std::vector<std::size_t> waiting(joined.size());
                    std::iota(waiting.begin(), waiting.end(), std::size_t{0});
                    while (!waiting.empty()) {
                        const Joined from = joined[waiting.back()];
                        waiting.pop_back();
                        if (from.net.empty()) {
                            continue;
                        }
                        for (const ZoneSlot& slot : _zones) {
                            if (!filledOn(slot, layer) || plan.islands[layer].contains(slot.reference())) {
                                continue;
                            }
                            const board::ZoneItem& zone = *zoneIn(_board.items()[slot.item], slot.child);
                            const geo::Box2d box = _made.at(slot.reference()).outline.boundingBox();
                            if (netOf(zone) == from.net && meet(grown(from.box, rounding), box)) {
                                plan.islands[layer].insert(slot.reference());
                                joined.push_back({from.net, box});
                                waiting.push_back(joined.size() - 1);
                            }
                        }
                    }
                }
                _plan = std::move(plan);
            }

            /// Whether the zone `slot` keeps its fill as it is on every layer.
            [[nodiscard]] bool keeps(const ZoneSlot& slot) const {
                if (!_plan || _plan->dropping.contains(slot.reference())) {
                    return false;
                }
                return std::ranges::none_of(_stack, [&](const std::string& layer) { return filledOn(slot, layer) && findsIslands(slot, layer); });
            }

            /// The zones and layers filled, in terms of the board's identifiers.
            [[nodiscard]] std::set<std::tuple<ItemId, std::optional<std::size_t>, std::string>> filled() const {
                std::set<std::tuple<ItemId, std::optional<std::size_t>, std::string>> out;
                for (const auto& slot : _zones) {
                    for (const auto& layer : _stack) {
                        if (filledOn(slot, layer) && refills(slot, layer)) {
                            out.emplace(_board.itemIds()[slot.item], slot.child, layer);
                        }
                    }
                }
                return out;
            }

            /// What a later run needs: what this one found, and what it left standing.
            [[nodiscard]] std::shared_ptr<const detail::FillState> stateFor(std::shared_ptr<const detail::BoardSnapshot> snapshot, const board::SpatialIndex& index) {
                auto state = std::make_shared<detail::FillState>();
                state->snapshot = std::move(snapshot);
                state->shown = std::make_shared<const detail::ShownText>(_shown);
                state->index = index;
                state->edge = _edge;
                state->edgeClearance = edgeClearance();
                for (const auto& slot : _zones) {
                    const auto made = _made.find(slot.reference());
                    if (made == _made.end() || !made->second.filled) {
                        continue;
                    }
                    const board::ZoneItem& zone = *zoneIn(_board.items()[slot.item], slot.child);
                    detail::FilledZoneRecord record{slot.teardrop, slot.priority, slot.uuid, netOf(zone), made->second.outline.boundingBox(), made->second.reach, {}};
                    for (const auto& layer : _stack) {
                        if (!onLayer(zone, layer)) {
                            continue;
                        }
                        LayerWork& work = _layers.at(layer);
                        if (const auto parts = work.parts.find(slot.reference()); parts != work.parts.end()) {
                            const auto box = work.fillBoxes.find(slot.reference());
                            record.layers.emplace(layer, std::make_shared<const detail::ZoneLayerFill>(detail::ZoneLayerFill{
                                                             std::move(parts->second), std::move(work.fills.at(slot.reference())),
                                                             box == work.fillBoxes.end() ? std::nullopt : std::optional(box->second)}));
                        } else if (const auto* kept = keptOn(slot, layer)) {
                            record.layers.emplace(layer, *kept);
                        }
                    }
                    state->zones.emplace(detail::ZoneKey{_board.itemIds()[slot.item], slot.child}, std::move(record));
                }
                return state;
            }

            /// Gets the zone `slot` ready to be filled (see fillLayers()): its
            /// settings, its outline on the board and the items near it.
            void prepare(const ZoneSlot& slot) {
                const board::Item& item = _board.items()[slot.item];
                const board::ZoneItem& zone = *zoneIn(item, slot.child);
                const bool teardrop = zone.attributes && zone.attributes->teardrop;
                const ZoneSettings settings = settingsOf(zone, _environment);
                Matrix3x3d toBoard = zone.position().matrix();
                if (slot.child) {
                    toBoard = detail::footprintFrame(qicad::get<board::FootprintInstanceItem>(item)) * toBoard;
                }
                const auto fromBoard = toBoard.inverse();
                BRep2d outline = detail::zoneOutline(zone);
                Made& made = _made[slot.reference()];
                if (settings.mode == board::ZoneFillMode::Hatch) {
                    made.stored = upright(detail::placedShape(outline, toBoard)).flattened(_maxError);
                }
                if (settings.smoothing && !teardrop) {
                    outline = smoothed(outline, *settings.smoothing, settings.radius, _maxError);
                }
                outline = upright(detail::placedShape(std::move(outline), toBoard));
                made.settings = settings;
                if (outline.loops.empty() || !fromBoard) {
                    return;
                }
                made.fromBoard = *fromBoard;
                made.reach = std::max({_clearances.largestClearance(), _clearances.largestRuleValue(), _holeClearance, settings.clearance, barcodeSeparation,
                                       _largestThermalGap}) +
                             settings.thermalGap + settings.minThickness + _widestOpening / 2.0;
                made.near = _index.overlappingItems(grown(outline.boundingBox(), made.reach));
                std::erase_if(made.near, [&](std::size_t index) { return qicad::getIf<board::ZoneItem>(&_board.items()[index]) != nullptr; });
                made.outline = std::move(outline);
                made.filled = true;
            }

            /// Fills the zones `slots`, highest ranked first and each made
            /// ready (see prepare()), on every layer, then finds which parts
            /// of each layer's fills reach their nets.  A zone's fill on a
            /// layer depends only on the fills of those ranked above it there,
            /// so the layers are filled at once, on as many threads as there
            /// are layers to fill and cores to fill them on, until `cancelled`.
            /// The error is the one filling the zones in turn, layer by layer
            /// in stack order, would meet first.
            Result<void> fillLayers(std::span<const ZoneSlot> slots, const std::atomic<bool>& cancelled) {
                std::vector<std::size_t> layers;  // into the stack
                for (std::size_t k = 0; k < _stack.size(); ++k) {
                    if ((!_plan || _plan->islands.contains(_stack[k])) && std::ranges::any_of(slots, [&](const ZoneSlot& slot) { return filledOn(slot, _stack[k]); })) {
                        layers.push_back(k);
                    }
                }
                std::vector<std::optional<Failure>> failures(layers.size());
                detail::threadPool().forEach(layers.size(), [&](std::size_t k) { failures[k] = fillOn(layers[k], slots, cancelled); });
                const Failure* first = nullptr;
                for (const auto& failure : failures) {
                    if (failure && (!first || std::pair(failure->slot, failure->layer) < std::pair(first->slot, first->layer))) {
                        first = &*failure;
                    }
                }
                if (first) {
                    return std::unexpected(first->error);
                }
                return {};
            }

            /// The new fill of the zone `slot`, after every zone has been
            /// filled: its parts, islands removed or marked, in the zone's
            /// frame.
            Result<Filled> finish(const ZoneSlot& slot) {
                const board::ZoneItem& zone = *zoneIn(_board.items()[slot.item], slot.child);
                const auto found = _made.find(slot.reference());
                if (found == _made.end()) {
                    const auto* kept = _fills.find(_board.itemIds()[slot.item], slot.child);
                    return Filled{kept ? kept->polygons : std::vector<board::FilledPolygon>{}, false};
                }
                const Made& made = found->second;
                const ZoneSettings& settings = made.settings;
                Filled out;
                for (const auto& layer : _stack) {
                    if (!findsIslands(slot, layer)) {
                        // It and its islands stand on this layer.
                        if (const auto* held = _fills.find(_board.itemIds()[slot.item], slot.child)) {
                            for (const auto& polygon : held->polygons) {
                                if (polygon.layer == layer) {
                                    out.polygons.push_back(polygon);
                                }
                            }
                        }
                        continue;
                    }
                    const LayerWork& work = _layers.at(layer);
                    const auto at = work.parts.find(slot.reference());
                    const auto* kept = at == work.parts.end() ? keptOn(slot, layer) : nullptr;
                    if (at == work.parts.end() && !kept) {
                        continue;
                    }
                    const std::vector<BRep2d>& parts = kept ? (*kept)->parts : at->second;
                    auto connected = connectedParts(work, slot);
                    if (!connected) {
                        return std::unexpected(connected.error());
                    }
                    // An intentionally unconnected pour, or a teardrop: nothing
                    // removed or marked.
                    const bool whole = std::ranges::none_of(*connected, [](bool c) { return c; }) || (zone.attributes && zone.attributes->teardrop);
                    for (std::size_t i = 0; i < parts.size(); ++i) {
                        const bool island = !whole && !(*connected)[i];
                        const bool keep = !island || settings.islands == board::IslandRemoval::Never ||
                                          (settings.islands == board::IslandRemoval::BelowArea && settings.islandAreaMin >= 0.0 &&
                                           parts[i].signedArea() >= settings.islandAreaMin);
                        if (keep) {
                            out.polygons.push_back({layer, island, detail::placedShape(parts[i], made.fromBoard), {}});
                        }
                    }
                }
                return out;
            }

        private:
            /// Every zone's fill on a layer, a part at a time, joined where
            /// parts of a net touch.
            struct IslandGraph {
                /// Each part's zone, its parts in order.
                std::vector<board::ItemReference> zones;
                std::vector<std::size_t> parents;
                /// By root: whether its group connects to its net.
                std::vector<bool> connected;

                [[nodiscard]] std::size_t root(std::size_t i) const {
                    while (parents[i] != i) {
                        i = parents[i];
                    }
                    return i;
                }
            };

            /// What filling the zones on one layer finds and keeps, touched
            /// only by the thread filling that layer.
            struct LayerWork {
                /// The copper there, by item, and each part's box.
                std::map<std::size_t, std::vector<board::CopperShape>> copper;
                std::map<std::size_t, std::vector<geo::Box2d>> copperBoxes;
                /// The holes drilled there, by item, and their boxes.
                std::map<std::size_t, std::vector<detail::EffectiveHole>> holes;
                std::map<std::size_t, std::vector<geo::Box2d>> holeBoxes;
                /// The zones' new fills there, in board coordinates, and the
                /// boxes of those not empty.
                std::map<board::ItemReference, BRep2d> fills;
                std::map<board::ItemReference, geo::Box2d> fillBoxes;
                /// The same a part at a time, before their islands are found.
                std::map<board::ItemReference, std::vector<BRep2d>> parts;
                /// Once every zone there is filled.
                std::optional<Result<IslandGraph>> graph;
            };

            /// What an item near a zone adds to its fill on a layer: what
            /// it keeps the fill from, the gaps of its thermal reliefs, the
            /// reliefs, and the parts of the net's vias a hatch keeps whole.
            struct Near {
                std::vector<BRep2d> obstacles;
                std::vector<BRep2d> gaps;
                std::vector<Thermal> thermals;
                std::vector<BRep2d> guarded;
            };

            /// A zone made ready to fill (see prepare()).
            struct Made {
                ZoneSettings settings;
                Matrix3x3d fromBoard = Matrix3x3d::identity();
                /// Whether it has an outline, so is filled on its layers.
                bool filled = false;
                /// Its outline on the board, and the items near it: those
                /// whose boxes come within `reach` of its outline's, the
                /// furthest any copper can take from its fill (by the largest
                /// clearance, rule or hole clearance, a barcode's separation,
                /// or a thermal relief's gap and spokes), but for the board's
                /// zones, which it meets by their rank.
                BRep2d outline;
                /// A hatched zone's stored outline on the board, unsmoothed
                /// and flattened, which its holes keep from.
                BRep2d stored;
                std::vector<std::size_t> near;
                double reach = 0.0;
            };

            /// Which fills to make, when not all of them (see planFrom()).
            struct Plan {
                /// The zones to fill on each layer.
                std::set<std::pair<board::ItemReference, std::string>> filling;
                /// By layer, the zones whose islands are to be found again.
                std::map<std::string, std::set<board::ItemReference>> islands;
                /// The zones with polygons on layers that have gone.
                std::set<board::ItemReference> dropping;
            };

            /// The first zone, by its place among those filled, whose fill on
            /// a layer, by its place in the stack, failed, and why.
            struct Failure {
                std::size_t slot = 0;
                std::size_t layer = 0;
                Error error;
            };

            /// Whether `zone` lists `layer`, by name or as `*.Cu` (or
            /// `F&B.Cu`, an outer layer).
            /// A thieving zone, being of one layer, is on only the first of
            /// its copper layers in the editor's order.
            [[nodiscard]] bool onLayer(const board::ZoneItem& zone, const std::string& layer) const {
                if (zone.isThieving()) {
                    const StringList copper = detail::pcb::zoneCopperLayers(zone, _board.layers());
                    return !copper.empty() && copper.front() == layer;
                }
                return detail::takesLayer(zone.layers, layer);
            }

            /// The name of the net `zone` fills as, "" for none.
            [[nodiscard]] static std::string netOf(const board::ZoneItem& zone) { return zone.effectiveNet() ? zone.effectiveNet()->name : std::string(); }

            /// Whether the zone `slot` is to be filled anew on `layer`, if it is on it.
            [[nodiscard]] bool refills(const ZoneSlot& slot, const std::string& layer) const { return !_plan || _plan->filling.contains({slot.reference(), layer}); }

            /// Whether the islands of the zone `slot` on `layer` are to be found.
            [[nodiscard]] bool findsIslands(const ZoneSlot& slot, const std::string& layer) const {
                if (!_plan) {
                    return true;
                }
                const auto zones = _plan->islands.find(layer);
                return zones != _plan->islands.end() && zones->second.contains(slot.reference());
            }

            /// What an earlier run left of the zone `slot` on `layer`, if it stands.
            [[nodiscard]] const std::shared_ptr<const detail::ZoneLayerFill>* keptOn(const ZoneSlot& slot, const std::string& layer) const {
                if (!_previous || refills(slot, layer)) {
                    return nullptr;
                }
                const auto record = _previous->zones.find(detail::ZoneKey{_board.itemIds()[slot.item], slot.child});
                if (record == _previous->zones.end()) {
                    return nullptr;
                }
                const auto fill = record->second.layers.find(layer);
                return fill == record->second.layers.end() ? nullptr : &fill->second;
            }

            /// Whether the zone `slot` is to be filled on `layer`: made ready
            /// with an outline, and on the layer.
            [[nodiscard]] bool filledOn(const ZoneSlot& slot, const std::string& layer) const {
                const auto made = _made.find(slot.reference());
                return made != _made.end() && made->second.filled && onLayer(*zoneIn(_board.items()[slot.item], slot.child), layer);
            }

            /// Fills each of the zones `slots` on the layer at `index` in the
            /// stack, in turn, unless `cancelled`, then finds which of the
            /// layer's fills reach their nets: the first failure, if any.
            std::optional<Failure> fillOn(std::size_t index, std::span<const ZoneSlot> slots, const std::atomic<bool>& cancelled) {
                const std::string& layer = _stack[index];
                LayerWork& work = _layers.at(layer);
                for (std::size_t i = 0; i < slots.size(); ++i) {
                    if (cancelled) {
                        return std::nullopt;
                    }
                    if (!filledOn(slots[i], layer) || !refills(slots[i], layer)) {
                        continue;
                    }
                    const ZoneSlot& slot = slots[i];
                    const Made& made = _made.at(slot.reference());
                    try {
                        auto parts = fillLayer(work, slot, *zoneIn(_board.items()[slot.item], slot.child), made, layer);
                        if (!parts) {
                            return Failure{i, index, std::move(parts.error())};
                        }
                        const BRep2d& fill = work.fills[slot.reference()] = detail::joinedShapes(*parts);
                        if (!fill.loops.empty()) {
                            work.fillBoxes[slot.reference()] = fill.boundingBox();
                        }
                        work.parts[slot.reference()] = std::move(*parts);
                    } catch (const std::exception& e) {
                        return Failure{i, index, Error{ErrorCode::InvalidValue, e.what()}};
                    }
                }
                try {
                    work.graph = islandGraph(work, layer);
                } catch (const std::exception& e) {
                    work.graph = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                }
                return std::nullopt;
            }

            /// The item at `index` as it is drawn, its text expanded.
            [[nodiscard]] const board::Item& shownItem(std::size_t index) const { return _shown.of(_board.itemIds()[index], _board.items()[index]); }

            /// The clearance kept from Edge.Cuts shapes where no rule gives one: the
            /// project's, or for the legacy -0.01, half the widest Edge.Cuts stroke.
            [[nodiscard]] double edgeClearance() const {
                if (std::abs(_edgeClearance + 0.01) >= 1e-9) {
                    return _edgeClearance;
                }
                double widest = 0.0;
                for (const auto& cut : _edgeCuts) {
                    widest = std::max(widest, cut.width / 2.0);
                }
                return widest;
            }

            /// The copper of the item at `index` on the layer `work` is for,
            /// `layer`, a part at a time.
            Result<const std::vector<board::CopperShape>*> copper(LayerWork& work, std::size_t index, const std::string& layer) {
                if (const auto found = work.copper.find(index); found != work.copper.end()) {
                    return &found->second;
                }
                auto parts = _board.copperShapes(shownItem(index), layer, _environment, _fills);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                return &keepCopper(work, index, std::move(*parts));
            }

            /// Finds the copper and holes on the layer `work` is for, `layer`,
            /// of each of the items at `indices` not yet found there (see
            /// copper() and holesOf()), at once on as many threads as there
            /// are cores.  What cannot be found is left unfound, with why in
            /// `unread` (copper) or `unholed` (holes).
            void findCopper(LayerWork& work, const std::vector<std::size_t>& indices, const std::string& layer, std::map<std::size_t, Error>& unread,
                            std::map<std::size_t, Error>& unholed) {
                std::vector<std::size_t> copperOf;
                std::vector<std::size_t> holesOf;
                for (const std::size_t index : indices) {
                    if (!work.copper.contains(index)) {
                        copperOf.push_back(index);
                    }
                    if (!work.holes.contains(index)) {
                        holesOf.push_back(index);
                    }
                }
                std::vector<Result<std::vector<board::CopperShape>>> copper(copperOf.size());
                std::vector<std::optional<std::vector<detail::EffectiveHole>>> holes(holesOf.size());
                std::vector<std::optional<Error>> failed(holesOf.size());
                detail::threadPool().forEach(copperOf.size() + holesOf.size(), [&](std::size_t k) {
                    if (k < copperOf.size()) {
                        try {
                            copper[k] = _board.copperShapes(shownItem(copperOf[k]), layer, _environment, _fills);
                        } catch (const std::exception& e) {
                            copper[k] = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                        }
                        return;
                    }
                    k -= copperOf.size();
                    try {
                        holes[k] = detail::effectiveHoles(_board.items()[holesOf[k]], layer, _stack, _layerDepths);
                    } catch (const std::exception& e) {
                        failed[k] = Error{ErrorCode::InvalidValue, e.what()};
                    }
                });
                for (std::size_t k = 0; k < copperOf.size(); ++k) {
                    if (copper[k]) {
                        keepCopper(work, copperOf[k], std::move(*copper[k]));
                    } else {
                        unread.emplace(copperOf[k], std::move(copper[k].error()));
                    }
                }
                for (std::size_t k = 0; k < holesOf.size(); ++k) {
                    if (failed[k]) {
                        unholed.emplace(holesOf[k], std::move(*failed[k]));
                    } else {
                        keepHoles(work, holesOf[k], std::move(*holes[k]));
                    }
                }
            }

            /// `shapes`, the copper of the item at `index` on the layer `work`
            /// is for, kept there with each part's box.
            static const std::vector<board::CopperShape>& keepCopper(LayerWork& work, std::size_t index, std::vector<board::CopperShape> shapes) {
                const auto& kept = work.copper.emplace(index, std::move(shapes)).first->second;
                auto& boxes = work.copperBoxes[index];
                for (const auto& part : kept) {
                    boxes.push_back(part.shape.boundingBox());
                }
                return kept;
            }

            /// The holes through the item at `index` on the layer `work` is for,
            /// `layer`, as they are there, opened up by a backdrill or post-machining,
            /// found once.
            const std::vector<detail::EffectiveHole>& holesOf(LayerWork& work, std::size_t index, const std::string& layer) {
                if (const auto found = work.holes.find(index); found != work.holes.end()) {
                    return found->second;
                }
                return keepHoles(work, index, detail::effectiveHoles(_board.items()[index], layer, _stack, _layerDepths));
            }

            /// `holes`, those through the item at `index` on the layer `work`
            /// is for, kept there with their boxes.
            static const std::vector<detail::EffectiveHole>& keepHoles(LayerWork& work, std::size_t index, std::vector<detail::EffectiveHole> holes) {
                const auto& kept = work.holes.emplace(index, std::move(holes)).first->second;
                auto& boxes = work.holeBoxes[index];
                for (const auto& hole : kept) {
                    boxes.push_back(hole.shape.boundingBox());
                }
                return kept;
            }

            /// The box of the fill of the zone `slot` on the layer `work` is
            /// for, `layer`, as fillOf() gives it; none if it is empty.
            Result<std::optional<geo::Box2d>> fillBoxOf(LayerWork& work, const ZoneSlot& slot, const std::string& layer) {
                if (const auto found = work.fillBoxes.find(slot.reference()); found != work.fillBoxes.end()) {
                    return found->second;
                }
                if (work.fills.contains(slot.reference())) {
                    return std::nullopt;
                }
                if (const auto* kept = keptOn(slot, layer)) {
                    return (*kept)->box;
                }
                auto parts = copper(work, slot.item, layer);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                for (std::size_t i = 0; i < (*parts)->size(); ++i) {
                    if ((**parts)[i].child == slot.child) {
                        return work.copperBoxes.at(slot.item)[i];
                    }
                }
                return std::nullopt;
            }

            /// The fill of the zone `slot` on the layer `work` is for,
            /// `layer`, in board coordinates: its new one, if it has been
            /// filled, else its cached one.
            Result<BRep2d> fillOf(LayerWork& work, const ZoneSlot& slot, const std::string& layer) {
                if (const auto found = work.fills.find(slot.reference()); found != work.fills.end()) {
                    return found->second;
                }
                if (const auto* kept = keptOn(slot, layer)) {
                    return (*kept)->fill;
                }
                auto parts = copper(work, slot.item, layer);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                for (const auto& part : **parts) {
                    if (part.child == slot.child) {
                        return part.shape;
                    }
                }
                return BRep2d{};
            }

            /// The clearance the zone keeps from `other` on `layer`, or its
            /// own clearance when the pair has none.
            [[nodiscard]] double clearance(const board::ItemReference& zone, const board::ItemReference& other, const std::string& layer) const {
                if (const auto found = _clearances.clearance(zone, other, layer)) {
                    return found->value;
                }
                return own(zone, layer);
            }

            [[nodiscard]] double own(const board::ItemReference& zone, const std::string& layer) const {
                const auto found = _clearances.ownClearance(zone, layer);
                return found ? found->value : 0.0;
            }

            /// How the pad `pad` of `footprint` meets the zone on `layer`.
            [[nodiscard]] Connection connection(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const board::ZoneItem& zone,
                                                const ZoneSettings& settings, const board::ItemReference& self, const board::ItemReference& at,
                                                const std::string& layer) const {
                return detail::padConnection(_clearances, _stack, pad, footprint, zone, settings, self, at, layer);
            }

            /// How a via meets a zone of its net.  In a solid fill, solidly
            /// unless a rule says none (a solid fill makes no spokes for
            /// vias).  In a hatched one, by a `zone_connection` rule, else the
            /// zone's connection (thermal reliefs for through-hole pads only
            /// counting as solid); thermal reliefs with no positive gap
            /// connect solidly.
            [[nodiscard]] Connection viaConnection(const board::ZoneItem& zone, const ZoneSettings& settings, const board::ItemReference& self,
                                                   const board::ItemReference& at, const std::string& layer) const {
                if (zone.attributes && zone.attributes->teardrop) {
                    return Connection::Solid;
                }
                const auto rule = _clearances.ruleConnection(at, self, layer);
                if (settings.mode != board::ZoneFillMode::Hatch) {
                    return rule && *rule == customRules::ZoneConnection::None ? Connection::None : Connection::Solid;
                }
                Connection how = Connection::Thermal;
                if (rule) {
                    how = ruled(*rule);
                } else if (settings.connection == 0) {
                    how = Connection::None;
                } else if (settings.connection == 2 || settings.connection == 3) {
                    how = Connection::Solid;
                }
                if (how == Connection::Thermal && !(viaThermalGap(settings, self, at, layer) > 0.0)) {
                    return Connection::Solid;
                }
                return how;
            }

            /// A via's thermal gap in a hatched zone: a rule's, else the zone's.
            [[nodiscard]] double viaThermalGap(const ZoneSettings& settings, const board::ItemReference& self, const board::ItemReference& at,
                                               const std::string& layer) const {
                return rule(customRules::ConstraintType::ThermalReliefGap, self, at, layer).value_or(settings.thermalGap);
            }

            static Connection ruled(customRules::ZoneConnection connection) {
                switch (connection) {
                    case customRules::ZoneConnection::Solid:
                        return Connection::Solid;
                    case customRules::ZoneConnection::None:
                        return Connection::None;
                    default:
                        return Connection::Thermal;
                }
            }

            /// The value of the rules' `type` constraint for the zone `self`
            /// and `other` on `layer`, if one matches.
            [[nodiscard]] std::optional<double> rule(customRules::ConstraintType type, const board::ItemReference& self, const board::ItemReference& other,
                                                     const std::string& layer) const {
                return _clearances.ruleValue(type, self, other, layer);
            }

            /// What `land` (a part of the copper of `kind` on `layer`) takes
            /// from the fill when grown by `gap`: a pad's or via's land
            /// without its hole, grown, and for a custom pad whose options
            /// ask for it, the convex hull of that.
            [[nodiscard]] BRep2d grownLand(const PartKind& kind, const BRep2d& land, double gap, const std::string& layer) const {
                if (!kind.drilled) {
                    return land.expanded(gap);
                }
                BRep2d grown = solid(land).expanded(gap);
                if (const board::PadItem* pad = kind.pad) {
                    const auto* own = padstackLayer(*pad, layer);
                    const board::PadShape shape = own && own->shape ? *own->shape : pad->shape;
                    if (shape == board::PadShape::Custom && detail::clearsByConvexHull(own ? own->extra : pad->extra)) {
                        return convexHull(grown, _maxError);
                    }
                }
                return grown;
            }

            /// The larger of `a` and `b`, either of which may be missing.
            static std::optional<double> larger(std::optional<double> a, std::optional<double> b) {
                return a && b ? std::optional(std::max(*a, *b)) : a ? a : b;
            }

            /// The padstack layer of `pad` for `layer`, if it has one.
            [[nodiscard]] const board::PadstackLayer* padstackLayer(const board::PadItem& pad, const std::string& layer) const {
                return detail::padstackLayer(pad, _stack, layer);
            }

            /// The thermal relief of `pad`, whose land on the board is `land`.
            [[nodiscard]] Thermal thermalOf(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const BRep2d& land,
                                            const ZoneSettings& settings, const board::ItemReference& self, const board::ItemReference& at,
                                            const std::string& layer) const {
                const auto* own = padstackLayer(pad, layer);
                Thermal out;
                out.count = settings.spokeCount;
                // The pad's frame unscaled, so its gap and widths are the
                // board's lengths; a scaled footprint scales only where its
                // vectors lie.
                geo::SimilarityTransform placement = footprint.transform();
                for (double* factor : {&placement.scale.x(), &placement.scale.y()}) {
                    if (!std::isfinite(*factor) || !(*factor > 0.0)) {
                        *factor = 1.0;
                    }
                }
                out.frame = geo::RigidTransform(geo::transformPoint(placement.matrix(), pad.position().position), placement.angle + pad.position().angle).matrix();
                out.land = upright(detail::placedShape(land, out.frame.inverse().value_or(Matrix3x3d::identity())));
                out.gap = detail::padThermalGap(_clearances, _stack, pad, settings, self, at, layer);
                if (own && own->thermalBridgeWidth) {
                    out.width = std::max(*own->thermalBridgeWidth, settings.minThickness);
                } else if (pad.thermalBridgeWidth) {
                    out.width = std::max(*pad.thermalBridgeWidth, settings.minThickness);
                } else {
                    out.width = rule(customRules::ConstraintType::ThermalSpokeWidth, self, at, layer).value_or(settings.spokeWidth);
                }
                const board::PadShape shape = own && own->shape ? *own->shape : pad.shape;
                const bool circular = shape == board::PadShape::Circle ||
                                      (shape == board::PadShape::Custom && detail::padAnchor(own ? own->extra : pad.extra) == detail::PadAnchor::Circle);
                if (own && own->thermalBridgeAngle) {
                    out.angle = *own->thermalBridgeAngle;
                } else if (pad.thermalBridgeAngle) {
                    out.angle = *pad.thermalBridgeAngle;
                } else {
                    out.angle = geo::Angled::degrees(circular ? 45.0 : 90.0);
                }
                if (shape == board::PadShape::Custom) {
                    const detail::PadOutline outline = own ? detail::layerOutline(*own, detail::padOutline(pad)) : detail::padOutline(pad);
                    const Vector2d factors = detail::padScaleFactors(outline.shape, placement.scale, pad.position().angle);
                    const auto scaled = [&](const Point2d& p) {
                        const Point2d moved = p + Vector2d{outline.offset};
                        return Point2d{moved.x() * factors.x(), moved.y() * factors.y()};
                    };
                    for (const auto& primitive : *outline.primitives) {
                        // A gr_vector read only leniently, kept verbatim, is no vector.
                        if (const auto* vector = qicad::getIf<board::PadThermalVector>(&primitive)) {
                            out.vectors.push_back({scaled(vector->start), scaled(vector->end), {}});
                            out.templated = true;
                        }
                    }
                }
                return out;
            }

            /// The thermal relief of a via in a hatched zone, whose land on
            /// the board is `land`: a rule's gap and spoke width, else the
            /// zone's, its spokes on the board's axes.
            [[nodiscard]] Thermal viaThermalOf(const BRep2d& land, const ZoneSettings& settings, const board::ItemReference& self,
                                               const board::ItemReference& at, const std::string& layer) const {
                Thermal out;
                out.count = settings.spokeCount;
                out.frame = Matrix3x3d::identity();
                out.land = land;
                out.gap = viaThermalGap(settings, self, at, layer);
                out.width = rule(customRules::ConstraintType::ThermalSpokeWidth, self, at, layer).value_or(settings.spokeWidth);
                out.angle = geo::Angled::degrees(0.0);
                return out;
            }

            /// The hatch phase of `zone` on `layer`: its own, else the
            /// board's `zone_defaults`, else none.
            [[nodiscard]] Point2d hatchPosition(const board::ZoneItem& zone, const std::string& layer) const {
                for (const auto& property : zone.layerProperties) {
                    if (property.layer == layer) {
                        return property.hatchPosition;
                    }
                }
                if (const auto& setup = _board.setup(); setup && setup->zoneDefaults) {
                    for (const auto& property : setup->zoneDefaults->layerProperties) {
                        if (property.layer == layer) {
                            return property.hatchPosition;
                        }
                    }
                }
                return Point2d{0.0, 0.0};
            }

            /// One spoke of a thermal relief on the board, and where it ends
            /// away from the land.
            struct Spoke {
                BRep2d shape;
                Point2d end;
            };

            /// How far the line from `from` along the unit `direction` runs
            /// before it first crosses an edge of `shape`, whose edges are
            /// all lines: none when it does not within `length`.
            [[nodiscard]] static std::optional<double> exit(const BRep2d& shape, const Point2d& from, const Vector2d& direction, double length) {
                std::optional<double> out;
                for (const auto& loop : shape.loops) {
                    for (const auto& edge : loop.edges) {
                        const auto* line = qicad::getIf<geo::Line2d>(&edge);
                        if (!line) {
                            continue;
                        }
                        const Vector2d span = line->end - line->start;
                        const double across = direction.x() * span.y() - direction.y() * span.x();
                        if (std::abs(across) < 1e-15) {
                            continue;
                        }
                        const Vector2d gap = line->start - from;
                        const double t = (gap.x() * span.y() - gap.y() * span.x()) / across;
                        const double u = (gap.x() * direction.y() - gap.y() * direction.x()) / across;
                        if (t > 0.0 && t <= length && u >= 0.0 && u <= 1.0 && (!out || t < *out)) {
                            out = t;
                        }
                    }
                }
                return out;
            }

            /// The spokes of `thermal` on the board, `minThickness` the
            /// zone's, `maxError` how far its curves may stray.
            [[nodiscard]] static std::vector<Spoke> spokes(const Thermal& thermal, double minThickness, double maxError) {
                std::vector<Spoke> out;
                if (!(thermal.width > 0.0) || thermal.land.loops.empty()) {
                    return out;
                }
                const geo::Box2d box = thermal.land.boundingBox();
                const Point2d middle = (box.min() + box.max()) * 0.5;
                const Vector2d reach = box.size() * 0.5 + Vector2d{1.0, 1.0} * (thermal.gap + minThickness / 2.0);
                if (thermal.templated) {
                    // A custom pad's template.  Each line keeps its end in the
                    // land (`start` when both are) and is cut where it first
                    // leaves the raw land grown by the gap and twice the
                    // board's error, `maxError`, its curves flattened within
                    // that error; a line too short to get there, with neither
                    // end in the land, or of no length, makes no spoke.  Each
                    // long side of the bar, first lengthened half the width
                    // at both ends, is cut alone where it first leaves that
                    // outline (no spoke when either never does), so the bar's
                    // end may slant; its inner end stays square.  Both its tips
                    // and the centre line's cut go on by `minThickness`, the
                    // last to the point tested for landing.
                    const BRep2d envelope = thermal.land.expanded(thermal.gap + 2.0 * maxError).flattened(maxError);
                    std::vector<Point2d> points;
                    // Each end is tested where it lies on the nanometre grid.
                    const auto onGrid = [](const Point2d& p) { return Point2d{std::round(p.x() * 1e6) / 1e6, std::round(p.y() * 1e6) / 1e6}; };
                    for (const auto& vector : thermal.vectors) {
                        points.push_back(onGrid(vector.start));
                        points.push_back(onGrid(vector.end));
                    }
                    const std::vector<int> windings = thermal.land.windingsAt(points);
                    for (std::size_t k = 0; k < thermal.vectors.size(); ++k) {
                        const bool startIn = windings[2 * k] != 0;
                        if (!startIn && windings[2 * k + 1] == 0) {
                            continue;
                        }
                        const Point2d from = startIn ? points[2 * k] : points[2 * k + 1];
                        const Vector2d along = startIn ? points[2 * k + 1] - points[2 * k] : points[2 * k] - points[2 * k + 1];
                        const double span = along.magnitude();
                        if (!(span > 0.0)) {
                            continue;
                        }
                        const Vector2d direction = along.normalised();
                        const std::optional<double> centre = exit(envelope, from, direction, span);
                        if (!centre) {
                            continue;
                        }
                        const Vector2d side = Vector2d{-direction.y(), direction.x()} * (thermal.width / 2.0);
                        const Point2d back = from - direction * (thermal.width / 2.0);
                        const std::optional<double> right = exit(envelope, back - side, direction, span + thermal.width);
                        const std::optional<double> left = exit(envelope, back + side, direction, span + thermal.width);
                        if (!right || !left) {
                            continue;
                        }
                        const Point2d corners[] = {back - side, back - side + direction * (*right + minThickness),
                                                   back + side + direction * (*left + minThickness), back + side};
                        BRep2d::Loop loop;
                        for (std::size_t i = 0; i < 4; ++i) {
                            loop.edges.emplace_back(geo::Line2d{corners[i], corners[(i + 1) % 4]});
                        }
                        out.push_back({upright(detail::placedShape(BRep2d{{std::move(loop)}}, thermal.frame)),
                                       geo::transformPoint(thermal.frame, from + direction * (*centre + minThickness))});
                    }
                    return out;
                }
                for (std::int64_t k = 0; k < thermal.count; ++k) {
                    const auto turn = geo::Angled::degrees(360.0 * static_cast<double>(k) / static_cast<double>(thermal.count));
                    const Vector2d direction = geo::transformDirection(geo::placementRotationMatrix(thermal.angle + turn), Vector2d{1.0, 0.0});
                    double length = std::numeric_limits<double>::max();
                    for (std::size_t axis = 0; axis < 2; ++axis) {
                        if (std::abs(direction[axis]) > 1e-12) {
                            length = std::min(length, reach[axis] / std::abs(direction[axis]));
                        }
                    }
                    out.push_back({upright(detail::placedShape(spoke(middle, direction, length, thermal.width), thermal.frame)),
                                   geo::transformPoint(thermal.frame, middle + direction * length)});
                }
                return out;
            }

            /// The zone's fill on the layer `work` is for, `layer`, a part at
            /// a time in board coordinates, before its islands are found.
            /// Copper, holes and zones whose boxes, grown by the furthest any
            /// copper can take from the fill (`made.reach`, or a zone's
            /// clearance), miss the outline's take nothing from it, so are
            /// passed over.
            Result<std::vector<BRep2d>> fillLayer(LayerWork& work, const ZoneSlot& slot, const board::ZoneItem& zone, const Made& made,
                                                  const std::string& layer) {
                const ZoneSettings& settings = made.settings;
                const BRep2d& outline = made.outline;
                const board::ItemReference self = slot.reference();
                const geo::Box2d box = outline.boundingBox();
                const auto reaches = [&](const geo::Box2d& of, double gap) { return meet(grown(of, gap), box); };
                BRep2d region = outline;
                if (!_edge.loops.empty()) {
                    region = region.intersected(_edge);
                }
                std::vector<BRep2d> obstacles;
                // Edge.Cuts shapes' centre lines, grown by the edge clearance:
                // a rule's, else the project's.  A negative one clears none.
                const double fallback = edgeClearance();
                for (const auto& cut : _edgeCuts) {
                    const double gap = rule(customRules::ConstraintType::EdgeClearance, self, {cut.item, cut.child}, layer).value_or(fallback);
                    if (gap > 0.0 && !cut.edges.loops.empty() && meet(grown(cut.edges.boundingBox(), gap), box)) {
                        obstacles.push_back(cut.edges.stroked(2.0 * gap));
                    }
                }
                // What each item near it adds, an item at a time on as many
                // threads as there are cores, its copper and holes there
                // found first, then gathered in turn.
                std::map<std::size_t, Error> unread;
                std::map<std::size_t, Error> unholed;
                findCopper(work, made.near, layer, unread, unholed);
                const auto nearOne = [&](const std::size_t index) -> Result<Near> {
                    Near out;
                    const board::Item& item = _board.items()[index];
                    const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                    const auto shapes = work.copper.find(index);
                    if (shapes == work.copper.end()) {
                        return std::unexpected(unread.at(index));
                    }
                    const std::vector<board::CopperShape>& parts = shapes->second;
                    const std::vector<geo::Box2d>& partBoxes = work.copperBoxes.at(index);
                    // The parts of the zone's net that connect to it, whose
                    // drills leave the fill whole.
                    std::set<std::optional<std::size_t>> connected;
                    for (std::size_t p = 0; p < parts.size(); ++p) {
                        const board::CopperShape& part = parts[p];
                        const PartKind kind = part.child && footprint ? kindOf(footprint->footprint.items[*part.child]) : kindOf(item);
                        const board::ItemReference reference{index, part.child};
                        if (kind.zone) {
                            continue;  // zones by rank, below
                        }
                        // A barcode's text boxes may reach beyond its copper.
                        if (!kind.barcode && !reaches(partBoxes[p], made.reach)) {
                            continue;
                        }
                        const auto physical = rule(customRules::ConstraintType::PhysicalClearance, self, reference, layer);
                        if (!sameNet(zone.effectiveNet(), part.net)) {
                            if (kind.connects) {
                                // A physical clearance raises the electrical one.
                                const double electrical = clearance(self, reference, layer);
                                const double gap = physical ? std::max(electrical, *physical) : electrical;
                                if (gap >= 0.0) {
                                    out.obstacles.push_back(grownLand(kind, part.shape, gap, layer));
                                }
                            } else {
                                // Other copper is cleared only by a rule; a
                                // barcode's symbol and text boxes by its own
                                // separation unless a rule gives one.
                                const auto ruled = _clearances.clearance(self, reference, layer);
                                const auto gap =
                                    larger(ruled && ruled->source == board::ClearanceSource::Rule ? std::optional(ruled->value) : std::nullopt, physical);
                                if (kind.barcode) {
                                    auto hulls = detail::barcodeHulls(_board, shownItem(index), part.child, layer, _environment);
                                    if (!hulls) {
                                        return std::unexpected(hulls.error());
                                    }
                                    for (const auto& hull : *hulls) {
                                        knockOut(out.obstacles, hull, gap.value_or(barcodeSeparation));
                                    }
                                } else if (gap) {
                                    knockOut(out.obstacles, part.shape, *gap);
                                }
                            }
                            continue;
                        }
                        if (!kind.connects) {
                            if (physical) {
                                knockOut(out.obstacles, part.shape, *physical);
                            }
                            continue;
                        }
                        const board::PadItem* pad = kind.pad;
                        Connection how = Connection::Solid;
                        if (pad != nullptr && footprint != nullptr) {
                            how = connection(*pad, *footprint, zone, settings, self, reference, layer);
                        } else if (kind.drilled) {
                            how = viaConnection(zone, settings, self, reference, layer);
                        }
                        // A physical clearance knocks the fill back from a via,
                        // track or routed arc of its own net, breaking that
                        // connection, but not from a pad that connects.
                        if (pad == nullptr && how != Connection::None && physical && *physical >= 0.0) {
                            out.obstacles.push_back(grownLand(kind, part.shape, *physical, layer));
                        }
                        switch (how) {
                            case Connection::Solid:
                                connected.insert(part.child);
                                if (pad == nullptr && kind.drilled) {
                                    out.guarded.push_back(solid(part.shape).intersected(region));
                                }
                                break;
                            case Connection::None:
                                if (const double gap = physical ? std::max(settings.clearance, *physical) : settings.clearance; gap >= 0.0) {
                                    out.obstacles.push_back(grownLand(kind, part.shape, gap, layer));
                                }
                                break;
                            case Connection::Thermal: {
                                connected.insert(part.child);
                                Thermal thermal = pad != nullptr ? thermalOf(*pad, *footprint, solid(part.shape), settings, self, reference, layer)
                                                                 : viaThermalOf(solid(part.shape), settings, self, reference, layer);
                                if (thermal.gap >= 0.0) {
                                    out.gaps.push_back(grownLand(kind, part.shape, thermal.gap, layer));
                                }
                                out.thermals.push_back(std::move(thermal));
                                break;
                            }
                        }
                    }
                    // Holes: a connected pad's drill leaves the fill whole (the
                    // board's drilling removes that copper), and a connected
                    // via's too unless a physical hole clearance asks
                    // otherwise, but what opens it up there beyond that drill is
                    // knocked out even so; the rest keep the hole clearance.
                    const auto drilled = work.holes.find(index);
                    if (drilled == work.holes.end()) {
                        return std::unexpected(unholed.at(index));
                    }
                    const auto& holes = drilled->second;
                    for (std::size_t h = 0; h < holes.size(); ++h) {
                        const auto& [child, hole, opened] = holes[h];
                        if (!reaches(work.holeBoxes.at(index)[h], made.reach)) {
                            continue;
                        }
                        const PartKind kind = child && footprint ? kindOf(footprint->footprint.items[*child]) : kindOf(item);
                        const board::ItemReference reference{index, child};
                        const auto physical = rule(customRules::ConstraintType::PhysicalHoleClearance, self, reference, layer);
                        if (sameNet(zone.effectiveNet(), kind.net) && connected.contains(child)) {
                            if (opened) {
                                knockOut(out.obstacles, hole, physical.value_or(0.0));
                            } else if (kind.pad == nullptr && physical) {
                                knockOut(out.obstacles, hole, *physical);
                            }
                            continue;
                        }
                        const double gap = rule(customRules::ConstraintType::HoleClearance, self, reference, layer).value_or(_holeClearance);
                        knockOut(out.obstacles, hole, physical ? std::max(gap, *physical) : gap);
                    }
                    return out;
                };
                std::vector<std::optional<Result<Near>>> nears(made.near.size());
                detail::threadPool().forEach(made.near.size(), [&](std::size_t k) {
                    try {
                        nears[k] = nearOne(made.near[k]);
                    } catch (const std::exception& e) {
                        nears[k] = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                    }
                });
                std::vector<BRep2d> gaps;
                std::vector<Thermal> thermals;
                std::vector<BRep2d> guarded;  // what a hatch hole may not remove
                for (auto& near : nears) {
                    if (!*near) {
                        return std::unexpected(std::move(near->error()));
                    }
                    std::ranges::move(near->value().obstacles, std::back_inserter(obstacles));
                    std::ranges::move(near->value().gaps, std::back_inserter(gaps));
                    std::ranges::move(near->value().thermals, std::back_inserter(thermals));
                    std::ranges::move(near->value().guarded, std::back_inserter(guarded));
                }
                // Keepouts forbidding copper pours on the layer, which leave
                // a teardrop alone.
                const bool teardrop = zone.attributes && zone.attributes->teardrop;
                for (auto it = _board.zones(); !teardrop && it != ZoneIterator(); ++it) {
                    if (!it->keepout || it->keepout->copperpour != board::KeepoutRule::NotAllowed || !onLayer(*it, layer)) {
                        continue;
                    }
                    Matrix3x3d frame = it->position().matrix();
                    if (it.childIndex()) {
                        frame = detail::footprintFrame(qicad::get<board::FootprintInstanceItem>(_board.items()[it.itemIndex()])) * frame;
                    }
                    if (BRep2d keepout = upright(detail::placedShape(detail::zoneOutline(*it), frame)); !keepout.loops.empty() && reaches(keepout.boundingBox(), 0.0)) {
                        obstacles.push_back(std::move(keepout));
                    }
                }
                // Zones ranked above: their own net's take what they cover,
                // other nets' that and their clearance.
                for (const auto& other : _zones) {
                    const board::ZoneItem& zoneAbove = *zoneIn(_board.items()[other.item], other.child);
                    if (!above(other, slot) || !onLayer(zoneAbove, layer)) {
                        continue;
                    }
                    auto reached = fillBoxOf(work, other, layer);
                    if (!reached) {
                        return std::unexpected(reached.error());
                    }
                    // Netless zones, thieving ones among them, share the
                    // unconnected net.
                    const auto netless = [](const board::ZoneItem& z) { return !z.effectiveNet() || z.effectiveNet()->name.empty(); };
                    const bool same = sameNet(zone.effectiveNet(), zoneAbove.effectiveNet()) || (netless(zone) && netless(zoneAbove));
                    const double gap = same ? 0.0 : clearance(self, other.reference(), layer);
                    if (!*reached || !reaches(**reached, std::max(gap, 0.0))) {
                        continue;
                    }
                    auto fill = fillOf(work, other, layer);
                    if (!fill) {
                        return std::unexpected(fill.error());
                    }
                    if (!fill->loops.empty()) {
                        if (same) {
                            obstacles.push_back(std::move(*fill));
                        } else {
                            knockOut(obstacles, *fill, gap);
                        }
                    }
                }
                const BRep2d available = region.subtracted(std::span<const BRep2d>(obstacles));
                const BRep2d cleared = available.subtracted(std::span<const BRep2d>(gaps));
                // The width filter's core of that, which is the fill's own
                // where no spoke joins it.
                BRep2d core = webCore(cleared, settings.minThickness);
                // Spokes whose ends reach the fill as the width filter leaves
                // it, kept out of the clearances and other pads' gaps; then
                // the filter takes them with the rest.
                std::optional<BRep2d> filtered;
                if (!thermals.empty()) {
                    filtered = webRegrown(core, cleared, settings.minThickness);
                }
                std::vector<geo::Box2d> gapBoxes;
                gapBoxes.reserve(gaps.size());
                for (const auto& gap : gaps) {
                    gapBoxes.push_back(gap.boundingBox());
                }
                std::vector<std::vector<Spoke>> pieces;
                std::vector<Point2d> ends;
                pieces.reserve(thermals.size());
                for (const Thermal& thermal : thermals) {
                    pieces.push_back(spokes(thermal, settings.minThickness, _maxError));
                    for (const Spoke& piece : pieces.back()) {
                        ends.push_back(piece.end);
                    }
                }
                const std::vector<bool> reached = filtered ? strictlyInside(*filtered, ends) : std::vector<bool>{};
                std::vector<BRep2d> joined{cleared};
                for (std::size_t k = 0, e = 0; k < thermals.size(); ++k) {
                    for (auto& piece : pieces[k]) {
                        if (!reached[e++]) {
                            continue;
                        }
                        BRep2d clipped = piece.shape.intersected(available);
                        geo::Box2d clippedBox = clipped.boundingBox();
                        for (std::size_t j = 0; j < gaps.size() && !clipped.loops.empty(); ++j) {
                            if (j != k && meet(gapBoxes[j], clippedBox)) {
                                clipped = clipped.subtracted(gaps[j]);
                                clippedBox = clipped.boundingBox();
                            }
                        }
                        joined.push_back(std::move(clipped));
                    }
                }
                // With no spoke, what is cleared is whole, and its core and
                // filtered fill are those already found.
                const bool spoked = joined.size() > 1;
                const BRep2d whole = spoked ? detail::joinedShapes(std::move(joined)) : cleared;
                if (spoked) {
                    core = webCore(whole, settings.minThickness);
                }
                BRep2d fill = !spoked && filtered ? std::move(*filtered) : webRegrown(core, whole, settings.minThickness);
                if (settings.mode == board::ZoneFillMode::Hatch) {
                    fill = hatched(fill, core, made.stored, settings, hatchPosition(zone, layer), guarded, _maxError);
                } else if (settings.mode == board::ZoneFillMode::Thieving) {
                    fill = thieved(whole, core, *settings.thieving, settings.minThickness, hatchPosition(zone, layer));
                }
                return fill.components();
            }

            /// Whether each part of the zone `slot`'s new fill on `layer`
            /// connects to its net: through copper of the net (pads, vias,
            /// tracks, routed arcs) it meets, or through other parts of fills
            /// of the net, new or kept, it meets (see geo::BRep::meets()).
            Result<std::vector<bool>> connectedParts(const LayerWork& work, const ZoneSlot& slot) const {
                if (!*work.graph) {
                    return std::unexpected(work.graph->error());
                }
                const IslandGraph& graph = **work.graph;
                std::vector<bool> out;
                for (std::size_t i = 0; i < graph.zones.size(); ++i) {
                    if (graph.zones[i] == slot.reference()) {
                        out.push_back(graph.connected[graph.root(i)]);
                    }
                }
                return out;
            }

            /// The island graph of the layer `work` is for, `layer`, once
            /// every zone there is filled.
            Result<IslandGraph> islandGraph(LayerWork& work, const std::string& layer) {
                IslandGraph graph;
                std::vector<BRep2d> shapes;
                std::vector<std::string> nets;
                geo::Box2d reach;
                bool any = false;
                for (const auto& zone : _zones) {
                    const board::ZoneItem& item = *zoneIn(_board.items()[zone.item], zone.child);
                    if (!onLayer(item, layer) || !findsIslands(zone, layer)) {
                        continue;
                    }
                    std::vector<BRep2d> parts;
                    if (_made.contains(zone.reference())) {
                        if (const auto at = work.parts.find(zone.reference()); at != work.parts.end()) {
                            parts = at->second;
                        } else if (const auto* kept = keptOn(zone, layer)) {
                            parts = (*kept)->parts;
                        }
                    } else {
                        auto kept = fillOf(work, zone, layer);
                        if (!kept) {
                            return std::unexpected(kept.error());
                        }
                        parts = kept->components();
                    }
                    for (auto& part : parts) {
                        const geo::Box2d box = part.boundingBox();
                        reach = any ? geo::Box2d{{std::min(reach.min().x(), box.min().x()), std::min(reach.min().y(), box.min().y())},
                                                 {std::max(reach.max().x(), box.max().x()), std::max(reach.max().y(), box.max().y())}}
                                    : box;
                        any = true;
                        graph.zones.push_back(zone.reference());
                        nets.push_back(item.effectiveNet() ? item.effectiveNet()->name : std::string());
                        shapes.push_back(std::move(part));
                    }
                }
                const std::size_t n = shapes.size();
                graph.parents.resize(n);
                for (std::size_t i = 0; i < n; ++i) {
                    graph.parents[i] = i;
                }
                const auto join = [&](std::size_t a, std::size_t b) {
                    const std::size_t x = graph.root(a);
                    const std::size_t y = graph.root(b);
                    if (x != y) {
                        graph.parents[y] = x;
                    }
                };
                // Parts of a net meeting, even along an edge or at a point.
                for (std::size_t i = 0; i < n; ++i) {
                    for (std::size_t j = i + 1; j < n; ++j) {
                        if (!nets[i].empty() && nets[i] == nets[j] && shapes[i].meets(shapes[j])) {
                            join(i, j);
                        }
                    }
                }
                // The net's copper each part meets, its graphics included.
                std::vector<bool> reaches(n, false);
                for (const std::size_t index : any ? _index.overlappingItems(reach) : std::vector<std::size_t>{}) {
                    if (!any) {
                        break;
                    }
                    const board::Item& item = _board.items()[index];
                    // A zone's own fill is neither (it is among the parts).
                    if (qicad::getIf<board::ZoneItem>(&item)) {
                        continue;
                    }
                    const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                    auto parts = copper(work, index, layer);
                    if (!parts) {
                        return std::unexpected(parts.error());
                    }
                    for (const auto& part : **parts) {
                        const PartKind kind = part.child && footprint ? kindOf(footprint->footprint.items[*part.child]) : kindOf(item);
                        if (!(kind.connects || kind.graphic) || !part.net || part.net->name.empty()) {
                            continue;
                        }
                        for (std::size_t i = 0; i < n; ++i) {
                            if (!reaches[i] && nets[i] == part.net->name && shapes[i].meets(part.shape)) {
                                reaches[i] = true;
                            }
                        }
                    }
                }
                graph.connected.assign(n, false);
                for (std::size_t i = 0; i < n; ++i) {
                    if (reaches[i]) {
                        graph.connected[graph.root(i)] = true;
                    }
                }
                return graph;
            }

            const Board& _board;
            const Environment& _environment;
            /// The fills of zones not being filled.
            const board::ZoneFills& _fills;
            /// What an earlier run of the job left, and which fills to make, when
            /// not all of them.
            const detail::FillState* _previous = nullptr;
            std::optional<Plan> _plan;
            std::optional<ClearanceResolver> _ownClearances;
            const ClearanceResolver& _clearances;
            std::optional<detail::ShownText> _ownShown;
            const detail::ShownText& _shown;
            std::optional<board::SpatialIndex> _ownIndex;
            const board::SpatialIndex& _index;
            std::vector<std::string> _stack;
            std::vector<ZoneSlot> _zones;
            /// The board's Edge.Cuts region and shapes.
            BRep2d _edge;
            std::vector<detail::EdgeCut> _edgeCuts;
            std::map<board::ItemReference, Made> _made;
            /// By layer, each for one thread to fill.
            std::map<std::string, LayerWork> _layers;
            /// The project's `rules.min_hole_clearance` and
            /// `rules.min_copper_edge_clearance`, else their built-in values.
            double _holeClearance = 0.25;
            double _edgeClearance = 0.5;
            /// The project's `rules.max_error`, else its built-in value.
            double _maxError = 0.005;
            /// The largest thermal relief gap any pad of the board gives itself.
            double _largestThermalGap = 0.0;
            /// How deep each copper layer is, and the widest any hole is opened up to.
            detail::LayerDepths _layerDepths;
            double _widestOpening = 0.0;
        };

        /// Fills the zones `slots`, highest ranked first, with `filler`, then gives
        /// each one's fill to `deliver` in turn, until `cancelled`.  Every zone is
        /// made ready, then filled, the layers at once, then each one's islands are
        /// found among all the fills.  A zone that cannot be made ready fails the
        /// fill once those ranked above it are filled, as filling them in turn would.
        /// `ready` is called once every zone is made ready.  A zone whose fill
        /// stands is not delivered.
        template <class Ready, class Deliver>
        Result<void> fillZones(ZoneFiller& filler, std::span<const ZoneSlot> slots, const std::atomic<bool>& cancelled, Ready&& ready, Deliver&& deliver) {
            const Error changed{ErrorCode::DocumentChanged, "the board changed while its zones were being refilled"};
            std::size_t prepared = 0;
            std::optional<Error> unready;
            for (; prepared < slots.size(); ++prepared) {
                if (cancelled) {
                    return std::unexpected(changed);
                }
                try {
                    filler.prepare(slots[prepared]);
                } catch (const std::exception& e) {
                    unready = Error{ErrorCode::InvalidValue, e.what()};
                    break;
                }
            }
            if (!unready) {
                ready();
            }
            Result<void> filled;
            try {
                filled = filler.fillLayers(slots.first(prepared), cancelled);
            } catch (const std::exception& e) {
                filled = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
            }
            if (cancelled) {
                return std::unexpected(changed);
            }
            if (!filled || unready) {
                return std::unexpected(filled ? std::move(*unready) : std::move(filled.error()));
            }
            for (std::size_t i = 0; i < slots.size(); ++i) {
                if (cancelled) {
                    return std::unexpected(changed);
                }
                if (filler.keeps(slots[i])) {
                    continue;
                }
                Result<Filled> fill = Filled{};
                try {
                    fill = filler.finish(slots[i]);
                } catch (const std::exception& e) {
                    fill = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                }
                if (!fill) {
                    return std::unexpected(std::move(fill.error()));
                }
                deliver(i, std::move(*fill));
            }
            return {};
        }

        void startRefill(const Board& board, std::uint64_t revision, std::vector<ZoneSlot> slots, const Environment& environment, const CustomRules* rules,
                         board::ZoneFillCompletion completion) {
            std::ranges::stable_sort(slots, above);
            auto job = std::make_shared<detail::ZoneFillJob>();
            job->revision = revision;
            // What the worker reads is its own: the board, the project and the
            // rules copied, and no board or schematic cache shared.
            auto project = environment.project ? std::make_shared<const Project>(*environment.project) : nullptr;
            auto copiedRules = rules ? std::make_shared<const CustomRules>(*rules) : nullptr;
            Environment copied = environment;
            copied.project = project.get();
            copied.board = nullptr;
            copied.schematicCache = SchematicCache::emptyLike(environment.schematicCache);
            detail::threadPool().submit([snapshot = detail::BoardAccess::copyForJob(board), fills = detail::BoardAccess::latestFills(board), project = std::move(project),
                                         rules = std::move(copiedRules), environment = std::move(copied), slots = std::move(slots), completion = std::move(completion),
                                         job = std::move(job)] {
                std::optional<ZoneFiller> filler;
                try {
                    filler.emplace(*snapshot, environment, rules.get(), *fills);
                } catch (const std::exception& e) {
                    completion(std::unexpected(Error{ErrorCode::InvalidValue, e.what()}));
                    return;
                }
                const auto filled = fillZones(*filler, slots, job->cancelled, [] {}, [&](std::size_t i, Filled fill) {
                    completion(board::ZoneFillResult{snapshot->itemIds()[slots[i].item], slots[i].child, std::move(fill.polygons), job, fill.regenerated});
                });
                if (!filled) {
                    completion(std::unexpected(filled.error()));
                }
            });
        }

        /// Whether two copper stacks differ only in layers one has that the other has
        /// not, which changes nothing about the layers both have.  Their order
        /// decides what a via spans, and their ends what is outer.
        bool onlyLayersDiffer(const std::vector<std::string>& a, const std::vector<std::string>& b) {
            if (a.empty() || b.empty() || a.front() != b.front() || a.back() != b.back()) {
                return a == b;
            }
            const auto sharedWith = [](const std::vector<std::string>& from, const std::vector<std::string>& other) {
                std::vector<std::string> out;
                std::ranges::copy_if(from, std::back_inserter(out), [&](const std::string& layer) { return std::ranges::find(other, layer) != other.end(); });
                return out;
            };
            return sharedWith(a, b) == sharedWith(b, a);
        }

        /// What differs for the zones between the board `previous` was made from and
        /// `board`, as far as it can be said what is near what; none if it cannot:
        ///  * A copper stack whose order or ends have changed.
        ///  * Under rules, which can look at them, a group changed, or nets' order on
        ///    the board, or a footprint changed when component classes, which can
        ///    come from the sheets of all the board's footprints, are looked at too.
        /// All else that is not an item either reads through text, as the title block
        /// does, or no zone looks at it.
        /// Whether any via or pad of `board` has post-machining.
        bool hasPostMachining(const Board& board) {
            return std::ranges::any_of(board.items(), [](const board::Item& item) {
                if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                    return via->frontPostMachining || via->backPostMachining;
                }
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                return footprint && std::ranges::any_of(footprint->footprint.items, [](const auto& child) {
                    const auto* pad = qicad::getIf<board::PadItem>(&child);
                    return pad && (pad->frontPostMachining || pad->backPostMachining);
                });
            });
        }

        std::optional<ChangedParts> changedParts(const detail::FillState& previous, const Board& board, const detail::ShownText& shown, const board::SpatialIndex& index,
                                                 const detail::JobInputs& inputs) {
            const Board& before = *previous.snapshot->board;
            const bool hasRules = inputs.rules != nullptr;
            if (hasRules && before.nets() != board.nets()) {
                return std::nullopt;
            }
            const std::vector<std::string> stack = detail::copperStack(board);
            if (!onlyLayersDiffer(detail::copperStack(before), stack)) {
                return std::nullopt;
            }
            // What post-machining opens up goes by how deep the layers lie.
            if (detail::layerDepths(before, detail::copperStack(before)) != detail::layerDepths(board, stack) && hasPostMachining(board)) {
                return std::nullopt;
            }
            const auto& classes = inputs.project ? inputs.project->componentClassSettings() : std::nullopt;
            const bool classesBySheet = classes && classes->sheetComponentClasses && classes->sheetComponentClasses->enabled.value_or(false);
            ChangedParts out;
            const auto zoneDefaultsOf = [](const Board& of) { return of.setup() ? of.setup()->zoneDefaults : std::nullopt; };
            out.hatchPositions = zoneDefaultsOf(before) != zoneDefaultsOf(board);
            // Dashed strokes change with the dash ratios, on copper graphics of any kind.
            if (!detail::sameDashRatios(before.setup(), board.setup())) {
                for (const auto& layer : stack) {
                    for (const auto& entry : index.entries(layer)) {
                        const board::Item& item = board.items()[entry.reference.item];
                        const PartKind kind = entry.reference.child ? kindOf(qicad::get<board::FootprintInstanceItem>(item).footprint.items[*entry.reference.child]) : kindOf(item);
                        if (!kind.connects && !kind.zone) {
                            out.parts.push_back({layer, entry.box});
                        }
                    }
                }
            }
            bool everywhere = false;
            bool footprintChanged = false;
            // A land under layer removal comes and goes with the connecting copper
            // on it, so what it covers counts as changed with that copper.
            const auto addNeighbours = [&](const std::string& layer, const geo::Box2d& box) {
                constexpr double rounding = 1e-6;
                for (const auto& entry : index.overlapping(layer, grown(box, rounding))) {
                    const board::Item& item = board.items()[entry.reference.item];
                    const PartKind kind = entry.reference.child ? kindOf(qicad::get<board::FootprintInstanceItem>(item).footprint.items[*entry.reference.child]) : kindOf(item);
                    if (kind.drilled) {
                        out.parts.push_back({layer, entry.box});
                    }
                }
            };
            // Adds `item` as `from` has it, or only its child `only`.
            const auto add = [&](const board::SpatialIndex& from, const board::Item& item, ItemId id, std::optional<std::size_t> only) {
                const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
                if (hasRules && (qicad::holdsAlternative<GroupItem>(item) || (footprint && std::ranges::any_of(footprint->footprint.items, [](const auto& child) {
                                                                               return qicad::holdsAlternative<GroupItem>(child);
                                                                           })))) {
                    everywhere = true;
                }
                footprintChanged = footprintChanged || footprint != nullptr;
                for (const auto& placed : from.placementsOf(id)) {
                    if (only && placed.child != only) {
                        continue;
                    }
                    if (placed.layer && *placed.layer == "Edge.Cuts") {
                        out.edges.push_back(placed.box);
                        continue;
                    }
                    const PartKind kind = placed.child && footprint ? kindOf(footprint->footprint.items[*placed.child]) : kindOf(item);
                    if (kind.zone) {
                        const auto* zone = placed.child && footprint ? qicad::getIf<board::ZoneItem>(&footprint->footprint.items[*placed.child]) : qicad::getIf<board::ZoneItem>(&item);
                        if (zone && !ruleArea(*zone)) {
                            out.zones.emplace(id, placed.child);
                            continue;
                        }
                    }
                    out.parts.push_back({placed.layer ? std::optional(*placed.layer) : std::nullopt, placed.box});
                    if (kind.connects && placed.layer) {
                        addNeighbours(*placed.layer, placed.box);
                    }
                }
            };
            const auto& beforeIds = before.itemIds();
            const auto& ids = board.itemIds();
            for (std::size_t i = 0; i < beforeIds.size(); ++i) {
                if (!index.positionOf(beforeIds[i])) {
                    add(previous.index, before.items()[i], beforeIds[i], std::nullopt);
                }
            }
            const auto& changes = detail::BoardAccess::itemChanges(board);
            const std::uint64_t revision = detail::BoardAccess::revision(before);
            const auto shownDiffers = [&](ItemId id) { return shown.held(id) != previous.shown->held(id); };
            for (std::size_t i = 0; i < ids.size(); ++i) {
                const auto was = previous.index.positionOf(ids[i]);
                if (!was) {
                    add(index, board.items()[i], ids[i], std::nullopt);
                    continue;
                }
                if (changes[i] <= revision && !shownDiffers(ids[i])) {
                    continue;
                }
                // Each as it is drawn, as what it shows is what a zone is near.
                const board::Item& then = previous.shown->of(ids[i], before.items()[*was]);
                const board::Item& now = shown.of(ids[i], board.items()[i]);
                if (then == now) {
                    continue;
                }
                const auto* oldFootprint = qicad::getIf<board::FootprintInstanceItem>(&then);
                const auto* nowFootprint = qicad::getIf<board::FootprintInstanceItem>(&now);
                bool childByChild = oldFootprint && nowFootprint && oldFootprint->footprint.items.size() == nowFootprint->footprint.items.size();
                std::vector<std::size_t> differing;
                if (childByChild) {
                    for (std::size_t c = 0; c < nowFootprint->footprint.items.size(); ++c) {
                        if (!(oldFootprint->footprint.items[c] == nowFootprint->footprint.items[c])) {
                            differing.push_back(c);
                            // A rule can look at any of a footprint's fields from any part of it.
                            childByChild = childByChild && !(hasRules && qicad::holdsAlternative<board::FootprintProperty>(nowFootprint->footprint.items[c]));
                        }
                    }
                    // All of it matters if what is not one of its children differs.
                    board::FootprintInstanceItem oldShell = *oldFootprint;
                    board::FootprintInstanceItem nowShell = *nowFootprint;
                    oldShell.footprint.items.clear();
                    nowShell.footprint.items.clear();
                    childByChild = childByChild && oldShell == nowShell;
                }
                if (childByChild) {
                    for (const std::size_t c : differing) {
                        add(previous.index, before.items()[*was], ids[i], c);
                        add(index, board.items()[i], ids[i], c);
                    }
                } else {
                    add(previous.index, before.items()[*was], ids[i], std::nullopt);
                    add(index, board.items()[i], ids[i], std::nullopt);
                }
            }
            if (everywhere || (footprintChanged && hasRules && classesBySheet)) {
                return std::nullopt;
            }
            return out;
        }

        void failNow(const board::ZoneFillCompletion& completion, std::string message) {
            completion(std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)}));
        }

    }  // namespace

    namespace detail {

        /// A `zone_connect` code: 0 none, 1 thermal reliefs, 2 solid, 3
        /// thermal reliefs for through-hole pads only; others (-1, inherited)
        /// none.
        std::optional<Connection> connectionOf(std::optional<std::int64_t> code, const board::PadItem& pad) {
            switch (code.value_or(-1)) {
                case 0:
                    return Connection::None;
                case 1:
                    return Connection::Thermal;
                case 2:
                    return Connection::Solid;
                case 3:
                    return pad.type == board::PadType::ThroughHole ? Connection::Thermal : Connection::Solid;
                default:
                    return std::nullopt;
            }
        }

        ZoneSettings settingsOf(const board::ZoneItem& zone, const Environment& environment) {
            const project::ZoneDefaults* defaults = nullptr;
            if (const Project* project = environment.project; project && project->boardSettings() && project->boardSettings()->designSettings) {
                const auto& design = project->boardSettings()->designSettings->defaults;
                if (design && design->zones) {
                    defaults = &*design->zones;
                }
            }
            ZoneSettings out;
            // The zone's own, else the project's, else the built-in default.
            const auto fallback = [&](std::optional<double> own, std::optional<double> project::ZoneDefaults::* member, double builtIn) {
                return own ? *own : defaults && defaults->*member ? *(defaults->*member) : builtIn;
            };
            if (zone.connectPads) {
                static constexpr std::int64_t codes[] = {1, 2, 0, 3};  // by PadConnection
                out.connection = codes[static_cast<std::size_t>(zone.connectPads->mode)];
            } else if (defaults && defaults->padConnection) {
                out.connection = *defaults->padConnection;
            }
            const board::ZoneFill fill = zone.fill.value_or(board::ZoneFill{});
            out.clearance = fallback(zone.connectPads ? zone.connectPads->clearance : std::nullopt, &project::ZoneDefaults::minClearance, out.clearance);
            out.thermalGap = fallback(fill.thermalGap, &project::ZoneDefaults::thermalReliefGap, out.thermalGap);
            out.spokeWidth = fallback(fill.thermalBridgeWidth, &project::ZoneDefaults::thermalReliefSpokeWidth, out.spokeWidth);
            // No relief needs more than fit round it, however many a file asks for.
            out.spokeCount = std::clamp<std::int64_t>(fill.thermalSpokeCount.value_or(out.spokeCount), 1, 64);
            out.minThickness = fallback(zone.minThickness, &project::ZoneDefaults::minThickness, out.minThickness);
            out.islandAreaMin = fallback(fill.islandAreaMin, &project::ZoneDefaults::minIslandArea, out.islandAreaMin);
            if (fill.islandRemoval) {
                out.islands = *fill.islandRemoval;
            } else if (defaults && defaults->removeIslands && *defaults->removeIslands >= 0 && *defaults->removeIslands <= 2) {
                out.islands = static_cast<board::IslandRemoval>(*defaults->removeIslands);
            }
            out.smoothing = fill.smoothing;
            out.radius = fill.radius.value_or(0.0);
            out.mode = fill.mode;
            out.hatchThickness = fallback(fill.hatchThickness, &project::ZoneDefaults::hatchThickness, out.hatchThickness);
            out.hatchGap = fallback(fill.hatchGap, &project::ZoneDefaults::hatchGap, out.hatchGap);
            out.furtherHatchGaps = fill.furtherHatchGaps;
            out.hatchSmoothingValue = fallback(fill.hatchSmoothingValue, &project::ZoneDefaults::hatchSmoothingValue, out.hatchSmoothingValue);
            if (fill.hatchOrientation) {
                out.hatchOrientation = *fill.hatchOrientation;
            } else if (defaults && defaults->hatchOrientation) {
                out.hatchOrientation = *defaults->hatchOrientation;
            }
            if (fill.hatchSmoothingLevel) {
                out.hatchSmoothingLevel = *fill.hatchSmoothingLevel;
            } else if (defaults && defaults->hatchSmoothingLevel) {
                out.hatchSmoothingLevel = *defaults->hatchSmoothingLevel;
            }
            out.hatchMinHoleArea = fill.hatchMinHoleArea.value_or(out.hatchMinHoleArea);
            // A missing pattern is the new zone's.
            out.thieving = fill.thieving.value_or(board::ZoneThieving{.size = 0.5, .gap = 1.0, .width = std::max(out.minThickness, 0.3)});
            return out;
        }

        const board::PadstackLayer* padstackLayer(const board::PadItem& pad, const std::vector<std::string>& stack, const std::string& layer) {
            if (!pad.padstack || stack.empty()) {
                return nullptr;
            }
            const bool outer = layer == stack.front() || layer == stack.back();
            for (const auto& entry : pad.padstack->layers) {
                if (entry.name == layer || (entry.name == "Inner" && !outer)) {
                    return &entry;
                }
            }
            return nullptr;
        }

        Connection padConnection(const ClearanceResolver& clearances, const std::vector<std::string>& stack, const board::PadItem& pad,
                                 const board::FootprintInstanceItem& footprint, const board::ZoneItem& zone, const ZoneSettings& settings,
                                 const board::ItemReference& self, const board::ItemReference& at, const std::string& layer) {
            if (zone.attributes && zone.attributes->teardrop) {
                return Connection::Solid;
            }
            if (const auto* own = padstackLayer(pad, stack, layer)) {
                if (const auto found = connectionOf(own->zoneConnect, pad)) {
                    return *found;
                }
            }
            if (const auto found = connectionOf(pad.zoneConnect, pad)) {
                return *found;
            }
            if (const auto rule = clearances.ruleConnection(at, self, layer)) {
                switch (*rule) {
                    case customRules::ZoneConnection::Solid:
                        return Connection::Solid;
                    case customRules::ZoneConnection::None:
                        return Connection::None;
                    default:
                        return Connection::Thermal;
                }
            }
            if (const auto found = connectionOf(footprint.footprint.zoneConnect, pad)) {
                return *found;
            }
            return connectionOf(settings.connection, pad).value_or(Connection::Thermal);
        }

        double padThermalGap(const ClearanceResolver& clearances, const std::vector<std::string>& stack, const board::PadItem& pad, const ZoneSettings& settings,
                             const board::ItemReference& self, const board::ItemReference& at, const std::string& layer) {
            if (const auto* own = padstackLayer(pad, stack, layer); own && own->thermalGap) {
                return *own->thermalGap;
            }
            if (pad.thermalGap) {
                return *pad.thermalGap;
            }
            return clearances.ruleValue(customRules::ConstraintType::ThermalReliefGap, self, at, layer).value_or(settings.thermalGap);
        }

        std::size_t thermalVectors(const board::PadItem& pad, const std::vector<std::string>& stack, const std::string& layer) {
            const auto* own = padstackLayer(pad, stack, layer);
            if ((own && own->shape ? *own->shape : pad.shape) != board::PadShape::Custom) {
                return 0;
            }
            const PadOutline outline = own ? layerOutline(*own, padOutline(pad)) : padOutline(pad);
            return static_cast<std::size_t>(
                std::ranges::count_if(*outline.primitives, [](const board::PadPrimitive& primitive) { return qicad::holdsAlternative<board::PadThermalVector>(primitive); }));
        }

    }  // namespace detail

    void Board::refillZones(ZoneIterator zones, const Environment& environment, const CustomRules* rules, board::ZoneFillCompletion completion,
                            bool refillLowerPriority) const {
        std::set<const board::ZoneItem*> named;
        for (const auto& zone : zones) {
            named.insert(&zone);
        }
        std::vector<ZoneSlot> all;
        std::vector<bool> chosen;
        std::optional<ZoneSlot> highest;
        std::size_t found = 0;
        for (auto it = this->zones(); it != ZoneIterator(); ++it) {
            if (named.contains(&*it)) {
                ++found;
            }
            if (ruleArea(*it)) {
                continue;
            }
            all.push_back(slotOf(it));
            chosen.push_back(named.contains(&*it));
            if (chosen.back() && (!highest || above(all.back(), *highest))) {
                highest = all.back();
            }
        }
        if (found != named.size()) {
            failNow(completion, "a zone to refill is not on this board");
            return;
        }
        std::vector<ZoneSlot> slots;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (chosen[i] || (refillLowerPriority && highest && above(*highest, all[i]))) {
                slots.push_back(all[i]);
            }
        }
        startRefill(*this, revision(), std::move(slots), environment, rules, std::move(completion));
    }

    void Board::refillZone(const board::ZoneItem& zone, const Environment& environment, const CustomRules* rules, board::ZoneFillCompletion completion,
                           bool refillLowerPriority) const {
        for (auto it = zones(); it != ZoneIterator(); ++it) {
            if (&*it == &zone) {
                // The zone, and those ranked below it; a rule area is not filled.
                std::vector<ZoneSlot> slots;
                const ZoneSlot self = slotOf(it);
                for (auto other = zones(); other != ZoneIterator(); ++other) {
                    if (ruleArea(*other)) {
                        continue;
                    }
                    const ZoneSlot slot = slotOf(other);
                    if (&*other == &zone || (refillLowerPriority && above(self, slot))) {
                        slots.push_back(slot);
                    }
                }
                startRefill(*this, revision(), std::move(slots), environment, rules, std::move(completion));
                return;
            }
        }
        failNow(completion, "the zone to refill is not on this board");
    }

    void Board::refillZones(const Environment& environment, const CustomRules* rules, board::ZoneFillCompletion completion) const {
        startRefill(*this, revision(), copperZones(*this), environment, rules, std::move(completion));
    }

    Result<const board::ZoneItem*> Board::applyZoneFill(const board::ZoneFillResult& result) {
        if (!result.job) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result belongs to no refill"});
        }
        if (result.job->revision != revision()) {
            result.job->cancelled = true;
            return std::unexpected(Error{ErrorCode::DocumentChanged, "the board changed while its zones were being refilled"});
        }
        const auto index = indexOf(result.item);
        if (!index) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result's item is not on this board"});
        }
        const board::ZoneItem* zone = zoneIn(items()[*index], result.child);
        if (!zone) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result's item is not a zone"});
        }
        const auto* held = zoneFills().find(result.item, result.child);
        if (auto set = setZoneFill(*zone, result.filledPolygons, result.regenerated || (held && held->filled)); !set) {
            return std::unexpected(std::move(set.error()));
        }
        return zone;
    }

    Result<detail::FilledZones> detail::JobTraits<board::JobKind::ZoneFill>::run(const JobRun<FilledZones>& job, const BoardSnapshot& snapshot, const ShownText& shown,
                                                                                 const board::SpatialIndex& index, const BoardClearances& clearances) {
        const Board& board = *snapshot.board;
        // Only what a run of this job made under these inputs can be built on.
        // What it was given otherwise (read from a file, or a refill's) is only a
        // start, as nothing says what that was filled against.
        const FillState* previous = job.previous && job.previousTag && job.previousTag->inputs == job.tag.inputs ? job.previous->state.get() : nullptr;
        if (previous && !BoardAccess::contentChangedSince(board, BoardAccess::revision(*previous->snapshot->board)) && previous->shown->items == shown.items) {
            return FilledZones{job.previous->fills, job.previous->state, {}};
        }
        std::optional<ChangedParts> changes;
        if (previous) {
            changes = changedParts(*previous, board, shown, index, *snapshot.inputs);
        }
        static const board::ZoneFills none;
        const board::ZoneFills& latest = job.previous ? job.previous->fills : none;
        // What it does not fill, such as a rule area's stored fill, it keeps.
        board::ZoneFills out;
        for (auto zone = board.zones(); zone != ZoneIterator(); ++zone) {
            out.takeFrom(latest, board.itemIds()[zone.itemIndex()], zone.childIndex());
        }
        std::vector<ZoneSlot> slots = copperZones(board);
        std::ranges::stable_sort(slots, above);
        ZoneFiller filler(board, snapshot.inputs->environment, latest, clearances.resolver, shown, index);
        const auto filled = fillZones(
            filler, slots, *job.stop,
            [&] {
                if (changes) {
                    filler.planFrom(*previous, *changes);
                }
            },
            [&](std::size_t i, Filled fill) {
                const ItemId item = board.itemIds()[slots[i].item];
                // A fill found the same again is the same fill.
                const auto* held = latest.find(item, slots[i].child);
                if (fill.regenerated && !(held && held->filled && held->polygons == fill.polygons)) {
                    out.set(item, slots[i].child, {true, std::move(fill.polygons)});
                }
            });
        if (!filled) {
            return std::unexpected(filled.error());
        }
        auto madeFrom = std::make_shared<const BoardSnapshot>(snapshot);
        return FilledZones{std::move(out), filler.stateFor(std::move(madeFrom), index), filler.filled()};
    }

}  // namespace qicad
