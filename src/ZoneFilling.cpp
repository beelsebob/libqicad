// Refilling a board's zones: the refill on a worker thread, and the fill of
// one zone (see Board.hpp).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Board.hpp"
#include "Detail/Copper.hpp"
#include "Detail/Pads.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/BarcodeItem.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/PadItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Clearances.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Project.hpp"

namespace kicad {

    namespace detail {

        /// What a refill's worker and applyZoneFill share.
        struct ZoneFillJob {
            /// The board's revision the next result must find; only the
            /// board's own thread, in applyZoneFill, touches it.
            std::uint64_t revision = 0;
            /// Set when a result is refused, to stop the worker.
            std::atomic<bool> cancelled = false;
        };

    }  // namespace detail

    namespace {

        using geo::BRep2d;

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
                return kicad::getIf<board::ZoneItem>(&item);
            }
            auto* instance = kicad::getIf<board::FootprintInstanceItem>(&item);
            return instance && *child < instance->footprint.items.size() ? kicad::getIf<board::ZoneItem>(&instance->footprint.items[*child])
                                                                         : decltype(kicad::getIf<board::ZoneItem>(&item)){};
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
        Point2d pointAlong(const BRep2d::Edge& edge, double s) {
            return std::visit(
                [&](const auto& e) -> Point2d {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Line2d>) {
                        return e.start + (e.end - e.start) * s;
                    } else if constexpr (std::is_same_v<E, geo::Bezier2d>) {
                        return e.pointAt(s);
                    } else {
                        return e.pointAt(e.start + e.sweep * s);
                    }
                },
                edge);
        }

        /// The part of a curved edge from `s0` to `s1` along it, as the same
        /// kind of edge.
        BRep2d::Edge pieceOf(const BRep2d::Edge& edge, double s0, double s1) {
            return std::visit(
                [&](const auto& e) -> BRep2d::Edge {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, geo::Line2d>) {
                        return geo::Line2d{pointAlong(edge, s0), pointAlong(edge, s1)};
                    } else if constexpr (std::is_same_v<E, geo::Bezier2d>) {
                        // De Casteljau: the curve after s0, then the part of
                        // that before s1.
                        const auto split = [](const geo::Bezier2d& c, double t, bool after) {
                            const auto lerp = [&](const Point2d& a, const Point2d& b) { return a + (b - a) * t; };
                            const Point2d a = lerp(c.start, c.control1), b = lerp(c.control1, c.control2), d = lerp(c.control2, c.end);
                            const Point2d ab = lerp(a, b), bd = lerp(b, d);
                            const Point2d at = lerp(ab, bd);
                            return after ? geo::Bezier2d{at, bd, d, c.end} : geo::Bezier2d{c.start, a, ab, at};
                        };
                        const geo::Bezier2d tail = s0 > 0.0 ? split(e, s0, true) : e;
                        return s1 < 1.0 ? split(tail, (s1 - s0) / (1.0 - s0), false) : tail;
                    } else {
                        E out = e;
                        out.start = e.start + e.sweep * s0;
                        out.sweep = e.sweep * (s1 - s0);
                        return out;
                    }
                },
                edge);
        }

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
                const std::size_t taken = (atStart ? 1 : 0) + (atEnd ? 1 : 0);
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
            bool zone = false;
            bool barcode = false;
            std::optional<NetName> net;
        };

        /// What `value`, a board item or a footprint's child, is.
        template <class Value>
        PartKind kindOf(const Value& value) {
            return kicad::visit(
                [](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    PartKind out;
                    if constexpr (std::is_same_v<T, board::PadItem>) {
                        out = {&v, true, true, false, false, v.net};
                    } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                        out = {nullptr, true, true, false, false, v.net};
                    } else if constexpr (std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem>) {
                        out.connects = true;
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
        /// grows it back (see webFiltered()).
        double webInset(double minThickness) { return minThickness / 2.0 - 0.001; }

        /// The first half of webFiltered(): `fill` shrunk by its inset with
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

        /// The second half of webFiltered(): `core` grown back by its inset
        /// with round joins, and clipped to the `fill` it came from.
        BRep2d webRegrown(const BRep2d& core, const BRep2d& fill, double minThickness) {
            const double inset = webInset(minThickness);
            if (!(inset > 0.0) || fill.loops.empty()) {
                return fill;
            }
            return core.expanded(inset).intersected(fill);
        }

        /// `fill` without its parts narrower than `minThickness`: shrunk by
        /// half of it less a micrometre with square joins, blobs left smaller
        /// than it across dropped, the rest grown back with round joins, and
        /// clipped to `fill`.
        BRep2d webFiltered(const BRep2d& fill, double minThickness) {
            return webRegrown(webCore(fill, minThickness), fill, minThickness);
        }

        /// How a pad meets a zone of its net.
        enum class Connection {
            None,
            Thermal,
            Solid,
        };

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

        /// The zone's settings, each its own, else the project's zone
        /// default, else the library's.
        struct ZoneSettings {
            /// The zone's own connection to its net's pads, as a
            /// `zone_connect` code.
            std::int64_t connection = 1;
            /// Its `connect_pads` clearance.
            double clearance = 0.5;
            double thermalGap = 0.5;
            double spokeWidth = 0.5;
            double minThickness = 0.25;
            board::IslandRemoval islands = board::IslandRemoval::Always;
            double islandAreaMin = 10.0;
            std::optional<board::ZoneSmoothing> smoothing;
            double radius = 0.0;
            board::ZoneFillMode mode = board::ZoneFillMode::Polygon;
            /// A hatched fill's grid (see hatched()).
            double hatchThickness = 1.0;
            double hatchGap = 1.5;
            geo::Angled hatchOrientation;
            std::int64_t hatchSmoothingLevel = 0;
            double hatchSmoothingValue = 0.1;
            double hatchMinHoleArea = 0.15;
            /// A thieving fill's pattern (see thieved()).
            std::optional<board::ZoneThieving> thieving;
        };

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

        /// `fill`, the width-filtered fill grown back from `core` (see
        /// webCore()), hatched as `settings` ask, the grid's phase
        /// `position`: bars `hatchThickness` wide (no thinner than
        /// `minThickness` and a micrometre) between square holes `hatchGap`
        /// across.  Each hole is built `minThickness` wider than the gap,
        /// with its corner of least x and y on a multiple of the pitch from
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
            const double gap = settings.hatchGap;
            const double pitch = width + gap;
            const double side = gap + settings.minThickness;
            const double inset = webInset(settings.minThickness);
            // Holes of no area take nothing.
            if (!(side > 0.0) || fill.loops.empty()) {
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
            std::optional<board::ZoneSmoothing> smoothing;
            double radius = std::round(gap * settings.hatchSmoothingValue / 2.0 * 1e6) / 1e6;
            if (settings.hatchSmoothingLevel > 0 && radius > 0.02) {
                smoothing = settings.hatchSmoothingLevel == 1 || radius < 0.04 ? board::ZoneSmoothing::Chamfer : board::ZoneSmoothing::Fillet;
                radius = std::min(radius + settings.minThickness / 2.0, gap / 2.0);
            }
            BRep2d hole = spoke(Point2d{0.0, side / 2.0}, Vector2d{1.0, 0.0}, side, side);
            if (smoothing) {
                hole = smoothed(hole, *smoothing, radius, maxError);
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
            const double minArea = settings.hatchMinHoleArea * side * side;
            std::vector<BRep2d> holes;
            for (auto i = static_cast<std::int64_t>(std::floor(low[0] / pitch)); i * pitch <= high[0]; ++i) {
                for (auto j = static_cast<std::int64_t>(std::floor(low[1] / pitch)); j * pitch <= high[1]; ++j) {
                    const Matrix3x3d at = toBoard * geo::translationMatrix(Vector2d{static_cast<double>(i) * pitch, static_cast<double>(j) * pitch});
                    BRep2d placed = upright(detail::placedShape(hole, at));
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
            geo::Angled angle;
            /// A custom pad's spoke centre lines, its `gr_vector`s, in the
            /// pad's frame.
            std::vector<board::PadThermalVector> vectors;
            /// Whether the pad's spokes follow `vectors` rather than the
            /// standard four: so whenever its layer lists any `gr_vector`,
            /// even one that cannot be used.
            bool templated = false;
        };

        /// A zone's new fill, and whether it was made: a zone not made ready
        /// to fill keeps its cached fill.
        struct Filled {
            std::vector<board::FilledPolygon> polygons;
            bool regenerated = true;
        };

        /// Fills a board's zones, each against the fills made before it, the
        /// layers at once.
        class ZoneFiller {
        public:
            ZoneFiller(const Board& board, const Environment& environment, const CustomRules* rules)
                : _board(board), _environment(environment), _clearances(board, environment, rules), _stack(detail::copperStack(board)),
                  _zones(copperZones(board)), _edge(detail::boardRegion(board)), _edgeCuts(detail::edgeCuts(board)) {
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
                for (const auto& item : items) {
                    if (const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item)) {
                        for (const auto& child : footprint->footprint.items) {
                            if (const auto* pad = kicad::getIf<board::PadItem>(&child)) {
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
                _boxes.reserve(items.size());
                for (const auto& item : items) {
                    _boxes.push_back(kicad::visit(
                        [&](const auto& value) -> std::optional<geo::Box2d> {
                            if constexpr (requires { value.boundingBox(environment); }) {
                                if (auto box = value.boundingBox(environment)) {
                                    return *box;
                                }
                            }
                            return std::nullopt;
                        },
                        item));
                }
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
                    toBoard = detail::footprintFrame(kicad::get<board::FootprintInstanceItem>(item)) * toBoard;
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
                             settings.thermalGap + settings.minThickness;
                const geo::Box2d box = grown(outline.boundingBox(), made.reach);
                for (std::size_t i = 0; i < _boxes.size(); ++i) {
                    if (!_boxes[i] || meet(*_boxes[i], box)) {
                        made.near.push_back(i);
                    }
                }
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
                    if (std::ranges::any_of(slots, [&](const ZoneSlot& slot) { return filledOn(slot, _stack[k]); })) {
                        layers.push_back(k);
                    }
                }
                std::vector<std::optional<Failure>> failures(layers.size());
                std::atomic<std::size_t> next = 0;
                const auto work = [&] {
                    for (std::size_t k = next++; k < layers.size(); k = next++) {
                        failures[k] = fillOn(layers[k], slots, cancelled);
                    }
                };
                const std::size_t threads = std::min<std::size_t>(layers.size(), std::max(1U, std::thread::hardware_concurrency()));
                std::vector<std::thread> helpers;
                try {
                    for (std::size_t i = 1; i < threads; ++i) {
                        helpers.emplace_back(work);
                    }
                } catch (const std::system_error&) {
                    // Fewer threads share the layers.
                }
                work();
                for (auto& helper : helpers) {
                    helper.join();
                }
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
                    return Filled{zone.filledPolygons, false};
                }
                const Made& made = found->second;
                const ZoneSettings& settings = made.settings;
                Filled out;
                for (const auto& layer : _stack) {
                    const LayerWork& work = _layers.at(layer);
                    const auto at = work.parts.find(slot.reference());
                    if (at == work.parts.end()) {
                        continue;
                    }
                    const std::vector<BRep2d>& parts = at->second;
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
                std::map<std::size_t, std::vector<std::pair<std::optional<std::size_t>, BRep2d>>> holes;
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
                /// or a thermal relief's gap and spokes).
                BRep2d outline;
                /// A hatched zone's stored outline on the board, unsmoothed
                /// and flattened, which its holes keep from.
                BRep2d stored;
                std::vector<std::size_t> near;
                double reach = 0.0;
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
                const bool outer = layer == _stack.front() || layer == _stack.back();
                return std::ranges::any_of(zone.layers, [&](const std::string& name) { return name == layer || name == "*.Cu" || (outer && name == "F&B.Cu"); });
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
                    if (!filledOn(slots[i], layer)) {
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

            /// The copper of the item at `index` on the layer `work` is for,
            /// `layer`, a part at a time.
            Result<const std::vector<board::CopperShape>*> copper(LayerWork& work, std::size_t index, const std::string& layer) {
                if (const auto found = work.copper.find(index); found != work.copper.end()) {
                    return &found->second;
                }
                auto parts = _board.copperShapes(_board.items()[index], layer, _environment);
                if (!parts) {
                    return std::unexpected(parts.error());
                }
                const auto& shapes = work.copper.emplace(index, std::move(*parts)).first->second;
                auto& boxes = work.copperBoxes[index];
                for (const auto& part : shapes) {
                    boxes.push_back(part.shape.boundingBox());
                }
                return &shapes;
            }

            /// The holes drilled through the item at `index` on the layer
            /// `work` is for, `layer`, found once.
            const std::vector<std::pair<std::optional<std::size_t>, BRep2d>>& holesOf(LayerWork& work, std::size_t index, const std::string& layer) {
                if (const auto found = work.holes.find(index); found != work.holes.end()) {
                    return found->second;
                }
                const auto& holes = work.holes.emplace(index, detail::drilledHoles(_board.items()[index], layer, _stack)).first->second;
                auto& boxes = work.holeBoxes[index];
                for (const auto& [child, hole] : holes) {
                    boxes.push_back(hole.boundingBox());
                }
                return holes;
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
                if (zone.attributes && zone.attributes->teardrop) {
                    return Connection::Solid;
                }
                if (const auto* own = padstackLayer(pad, layer)) {
                    if (const auto found = connectionOf(own->zoneConnect, pad)) {
                        return *found;
                    }
                }
                if (const auto found = connectionOf(pad.zoneConnect, pad)) {
                    return *found;
                }
                if (const auto rule = _clearances.ruleConnection(at, self, layer)) {
                    return ruled(*rule);
                }
                if (const auto found = connectionOf(footprint.footprint.zoneConnect, pad)) {
                    return *found;
                }
                return connectionOf(settings.connection, pad).value_or(Connection::Thermal);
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
                if (!pad.padstack) {
                    return nullptr;
                }
                const bool outer = layer == _stack.front() || layer == _stack.back();
                for (const auto& entry : pad.padstack->layers) {
                    if (entry.name == layer || (entry.name == "Inner" && !outer)) {
                        return &entry;
                    }
                }
                return nullptr;
            }

            /// The thermal relief of `pad`, whose land on the board is `land`.
            [[nodiscard]] Thermal thermalOf(const board::PadItem& pad, const board::FootprintInstanceItem& footprint, const BRep2d& land,
                                            const ZoneSettings& settings, const board::ItemReference& self, const board::ItemReference& at,
                                            const std::string& layer) const {
                const auto* own = padstackLayer(pad, layer);
                Thermal out;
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
                if (own && own->thermalGap) {
                    out.gap = *own->thermalGap;
                } else if (pad.thermalGap) {
                    out.gap = *pad.thermalGap;
                } else {
                    out.gap = rule(customRules::ConstraintType::ThermalReliefGap, self, at, layer).value_or(settings.thermalGap);
                }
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
                        if (const auto* vector = kicad::getIf<board::PadThermalVector>(&primitive)) {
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
                        const auto* line = kicad::getIf<geo::Line2d>(&edge);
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
                        const double reach = along.magnitude();
                        if (!(reach > 0.0)) {
                            continue;
                        }
                        const Vector2d direction = along.normalised();
                        const std::optional<double> centre = exit(envelope, from, direction, reach);
                        if (!centre) {
                            continue;
                        }
                        const Vector2d side = Vector2d{-direction.y(), direction.x()} * (thermal.width / 2.0);
                        const Point2d back = from - direction * (thermal.width / 2.0);
                        const std::optional<double> right = exit(envelope, back - side, direction, reach + thermal.width);
                        const std::optional<double> left = exit(envelope, back + side, direction, reach + thermal.width);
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
                for (int k = 0; k < 4; ++k) {
                    const Vector2d direction =
                        geo::transformDirection(geo::placementRotationMatrix(thermal.angle + geo::Angled::degrees(90.0 * k)), Vector2d{1.0, 0.0});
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
                // a rule's, else the project's (for the legacy -0.01, half
                // the widest Edge.Cuts stroke).  A negative one clears none.
                double fallback = _edgeClearance;
                if (std::abs(_edgeClearance + 0.01) < 1e-9) {
                    fallback = 0.0;
                    for (const auto& cut : _edgeCuts) {
                        fallback = std::max(fallback, cut.width / 2.0);
                    }
                }
                for (const auto& cut : _edgeCuts) {
                    const double gap = rule(customRules::ConstraintType::EdgeClearance, self, {cut.item, cut.child}, layer).value_or(fallback);
                    if (gap > 0.0 && !cut.edges.loops.empty() && meet(grown(cut.edges.boundingBox(), gap), box)) {
                        obstacles.push_back(cut.edges.stroked(2.0 * gap));
                    }
                }
                std::vector<BRep2d> gaps;
                std::vector<Thermal> thermals;
                std::vector<BRep2d> guarded;  // what a hatch hole may not remove
                for (const std::size_t index : made.near) {
                    const board::Item& item = _board.items()[index];
                    const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
                    auto parts = copper(work, index, layer);
                    if (!parts) {
                        return std::unexpected(parts.error());
                    }
                    const std::vector<geo::Box2d>& partBoxes = work.copperBoxes.at(index);
                    // The parts of the zone's net that connect to it, whose
                    // drills leave the fill whole.
                    std::set<std::optional<std::size_t>> connected;
                    for (std::size_t p = 0; p < (*parts)->size(); ++p) {
                        const board::CopperShape& part = (**parts)[p];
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
                                    obstacles.push_back(grownLand(kind, part.shape, gap, layer));
                                }
                            } else {
                                // Other copper is cleared only by a rule; a
                                // barcode's symbol and text boxes by its own
                                // separation unless a rule gives one.
                                const auto ruled = _clearances.clearance(self, reference, layer);
                                const auto gap =
                                    larger(ruled && ruled->source == board::ClearanceSource::Rule ? std::optional(ruled->value) : std::nullopt, physical);
                                if (kind.barcode) {
                                    auto hulls = detail::barcodeHulls(_board, item, part.child, layer, _environment);
                                    if (!hulls) {
                                        return std::unexpected(hulls.error());
                                    }
                                    for (const auto& hull : *hulls) {
                                        knockOut(obstacles, hull, gap.value_or(barcodeSeparation));
                                    }
                                } else if (gap) {
                                    knockOut(obstacles, part.shape, *gap);
                                }
                            }
                            continue;
                        }
                        if (!kind.connects) {
                            if (physical) {
                                knockOut(obstacles, part.shape, *physical);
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
                            obstacles.push_back(grownLand(kind, part.shape, *physical, layer));
                        }
                        switch (how) {
                            case Connection::Solid:
                                connected.insert(part.child);
                                if (pad == nullptr && kind.drilled) {
                                    guarded.push_back(solid(part.shape).intersected(region));
                                }
                                break;
                            case Connection::None:
                                if (const double gap = physical ? std::max(settings.clearance, *physical) : settings.clearance; gap >= 0.0) {
                                    obstacles.push_back(grownLand(kind, part.shape, gap, layer));
                                }
                                break;
                            case Connection::Thermal: {
                                connected.insert(part.child);
                                Thermal thermal = pad != nullptr ? thermalOf(*pad, *footprint, solid(part.shape), settings, self, reference, layer)
                                                                 : viaThermalOf(solid(part.shape), settings, self, reference, layer);
                                if (thermal.gap >= 0.0) {
                                    gaps.push_back(grownLand(kind, part.shape, thermal.gap, layer));
                                }
                                thermals.push_back(std::move(thermal));
                                break;
                            }
                        }
                    }
                    // Holes: a connected pad's drill leaves the fill whole (the
                    // board's drilling removes that copper), and a connected
                    // via's too unless a physical hole clearance asks
                    // otherwise; the rest keep the hole clearance.
                    const auto& holes = holesOf(work, index, layer);
                    for (std::size_t h = 0; h < holes.size(); ++h) {
                        const auto& [child, hole] = holes[h];
                        if (!reaches(work.holeBoxes.at(index)[h], made.reach)) {
                            continue;
                        }
                        const PartKind kind = child && footprint ? kindOf(footprint->footprint.items[*child]) : kindOf(item);
                        const board::ItemReference reference{index, child};
                        const auto physical = rule(customRules::ConstraintType::PhysicalHoleClearance, self, reference, layer);
                        if (sameNet(zone.effectiveNet(), kind.net) && connected.contains(child)) {
                            if (kind.pad == nullptr && physical) {
                                knockOut(obstacles, hole, *physical);
                            }
                            continue;
                        }
                        const double gap = rule(customRules::ConstraintType::HoleClearance, self, reference, layer).value_or(_holeClearance);
                        knockOut(obstacles, hole, physical ? std::max(gap, *physical) : gap);
                    }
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
                        frame = detail::footprintFrame(kicad::get<board::FootprintInstanceItem>(_board.items()[it.itemIndex()])) * frame;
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
                // Spokes whose ends reach the fill as the width filter leaves
                // it, kept out of the clearances and other pads' gaps; then
                // the filter takes them with the rest.
                const BRep2d filtered = webFiltered(cleared, settings.minThickness);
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
                const std::vector<bool> reached = strictlyInside(filtered, ends);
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
                const BRep2d whole = detail::joinedShapes(std::move(joined));
                const BRep2d core = webCore(whole, settings.minThickness);
                BRep2d fill = webRegrown(core, whole, settings.minThickness);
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
                    if (!onLayer(item, layer)) {
                        continue;
                    }
                    std::vector<BRep2d> parts;
                    if (_made.contains(zone.reference())) {
                        if (const auto at = work.parts.find(zone.reference()); at != work.parts.end()) {
                            parts = at->second;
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
                // The net's copper each part meets.
                std::vector<bool> reaches(n, false);
                for (std::size_t index = 0; index < _boxes.size() && any; ++index) {
                    if (_boxes[index] && !meet(*_boxes[index], reach)) {
                        continue;
                    }
                    const board::Item& item = _board.items()[index];
                    const auto* footprint = kicad::getIf<board::FootprintInstanceItem>(&item);
                    auto parts = copper(work, index, layer);
                    if (!parts) {
                        return std::unexpected(parts.error());
                    }
                    for (const auto& part : **parts) {
                        const PartKind kind = part.child && footprint ? kindOf(footprint->footprint.items[*part.child]) : kindOf(item);
                        if (!kind.connects || !part.net || part.net->name.empty()) {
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
            ClearanceResolver _clearances;
            std::vector<std::string> _stack;
            std::vector<ZoneSlot> _zones;
            /// The board's Edge.Cuts region and shapes.
            BRep2d _edge;
            std::vector<detail::EdgeCut> _edgeCuts;
            /// Each top-level item's box, if it has one.
            std::vector<std::optional<geo::Box2d>> _boxes;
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
        };

        void startRefill(const Board& board, std::uint64_t revision, std::vector<ZoneSlot> slots, const Environment& environment, const CustomRules* rules,
                         board::ZoneFillCompletion completion) {
            std::ranges::stable_sort(slots, above);
            auto job = std::make_shared<detail::ZoneFillJob>();
            job->revision = revision;
            std::vector<ItemId> ids;
            for (const auto& slot : slots) {
                ids.push_back(board.itemIds()[slot.item]);
            }
            // What the worker reads is its own: the board, the project and the
            // rules copied, and no board or schematic cache shared.
            auto project = environment.project ? std::make_shared<const Project>(*environment.project) : nullptr;
            auto copiedRules = rules ? std::make_shared<const CustomRules>(*rules) : nullptr;
            Environment copied = environment;
            copied.project = project.get();
            copied.board = nullptr;
            copied.schematicCache = std::make_shared<SchematicCache>();
            std::thread([snapshot = std::make_shared<const Board>(board.content()), project = std::move(project), rules = std::move(copiedRules),
                         environment = std::move(copied), slots = std::move(slots), ids = std::move(ids), completion = std::move(completion),
                         job = std::move(job)]() mutable {
                std::optional<ZoneFiller> filler;
                try {
                    filler.emplace(*snapshot, environment, rules.get());
                } catch (const std::exception& e) {
                    completion(std::unexpected(Error{ErrorCode::InvalidValue, e.what()}));
                    return;
                }
                const auto abandoned = [&] {
                    if (job->cancelled) {
                        completion(std::unexpected(Error{ErrorCode::DocumentChanged, "the board changed while its zones were being refilled"}));
                    }
                    return job->cancelled.load();
                };
                // Every zone is made ready, then filled, the layers at once,
                // then each one's islands are found among all the fills.  A
                // zone that cannot be made ready fails the refill once those
                // ranked above it are filled, as filling them in turn would.
                std::size_t ready = 0;
                std::optional<Error> unready;
                for (; ready < slots.size(); ++ready) {
                    if (abandoned()) {
                        return;
                    }
                    try {
                        filler->prepare(slots[ready]);
                    } catch (const std::exception& e) {
                        unready = Error{ErrorCode::InvalidValue, e.what()};
                        break;
                    }
                }
                Result<void> filled;
                try {
                    filled = filler->fillLayers(std::span<const ZoneSlot>(slots).first(ready), job->cancelled);
                } catch (const std::exception& e) {
                    filled = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                }
                if (abandoned()) {
                    return;
                }
                if (!filled || unready) {
                    completion(std::unexpected(filled ? std::move(*unready) : std::move(filled.error())));
                    return;
                }
                for (std::size_t i = 0; i < slots.size(); ++i) {
                    if (abandoned()) {
                        return;
                    }
                    Result<Filled> fill = Filled{};
                    try {
                        fill = filler->finish(slots[i]);
                    } catch (const std::exception& e) {
                        fill = std::unexpected(Error{ErrorCode::InvalidValue, e.what()});
                    }
                    if (!fill) {
                        completion(std::unexpected(std::move(fill.error())));
                        return;
                    }
                    completion(board::ZoneFillResult{ids[i], slots[i].child, std::move(fill->polygons), job, fill->regenerated});
                }
            }).detach();
        }

        void failNow(const board::ZoneFillCompletion& completion, std::string message) {
            completion(std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)}));
        }

    }  // namespace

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
        auto item = items()[*index];
        auto* zone = zoneIn(item, result.child);
        if (!zone) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the zone fill result's item is not a zone"});
        }
        zone->filledPolygons = result.filledPolygons;
        if (result.regenerated) {
            if (!zone->fill) {
                zone->fill.emplace();
            }
            zone->fill->filled = true;
        }
        auto applied = transaction("Refill zone", [&](Mutable<Board>& change) { return change.replaceItem(result.item, std::move(item)); });
        if (!applied) {
            return std::unexpected(std::move(applied.error()));
        }
        result.job->revision = revision();
        return zoneIn(items()[*index], result.child);
    }

}  // namespace kicad
