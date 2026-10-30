// The copper board items put on each copper layer.
#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Barcodes.hpp"
#include "Detail/DataMatrix.hpp"
#include "Detail/DimensionText.hpp"
#include "Detail/FramedText.hpp"
#include "Detail/Pads.hpp"
#include "Detail/QrCode.hpp"
#include "Detail/Shapes.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/BarcodeItem.hpp"
#include "KiCad/Board/DimensionItem.hpp"
#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/Layers.hpp"
#include "KiCad/Board/PadItem.hpp"
#include "KiCad/Board/ShapeItem.hpp"
#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Board/TextItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Angle.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/BoxTree.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/OrientedBox.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Nets.hpp"

namespace kicad {

    namespace {

        using geo::BRep2d;
        using geo::Box2d;

        /// How far apart a loop's ends may be and still count as joined.
        constexpr double joinTolerance = 1e-9;

        template <class T>
        concept HasNet = requires(const T& item) {
            { item.net } -> std::convertible_to<const std::optional<NetName>&>;
        };

        /// The copper layer copper is asked for, and the board's copper layers
        /// in stack order.
        struct CopperLayer {
            const std::string& name;
            const std::vector<std::string>& stack;
            const Environment& environment;

            [[nodiscard]] bool outer() const { return name == stack.front() || name == stack.back(); }
        };

        /// The names of the copper layers, in stack order.
        std::vector<std::string> copperLayers(const std::vector<board::LayerDefinition>& layers) {
            std::vector<std::string> out;
            for (const auto& layer : layers) {
                if (layer.name.ends_with(".Cu")) {
                    out.push_back(layer.name);
                }
            }
            return out;
        }

        /// `shape` with each loop that does not end where it starts closed by
        /// a line back to its start, and loops with no edges dropped.
        BRep2d closedLoops(BRep2d shape) {
            std::erase_if(shape.loops, [](const BRep2d::Loop& loop) { return loop.edges.empty(); });
            for (auto& loop : shape.loops) {
                if (!loop.closed(joinTolerance)) {
                    loop.edges.emplace_back(geo::Line2d{BRep2d::endPoint(loop.edges.back()), BRep2d::startPoint(loop.edges.front())});
                }
            }
            return shape;
        }

        /// The closed loop through `corners`, leaving out sides of no length.
        BRep2d polygon(const std::vector<Point2d>& corners) {
            BRep2d::Loop loop;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const Point2d& from = corners[i];
                const Point2d& to = corners[(i + 1) % corners.size()];
                if ((to - from).magnitude() > joinTolerance) {
                    loop.edges.emplace_back(geo::Line2d{from, to});
                }
            }
            return loop.edges.empty() ? BRep2d{} : BRep2d{{std::move(loop)}};
        }

        /// `shape` moved by `matrix`.  Where the matrix keeps circles round
        /// (moving, turning, mirroring and scaling evenly), circular arcs stay
        /// circular arcs; otherwise they become elliptical arcs, as
        /// BRep::transform() leaves them.
        BRep2d placed(BRep2d shape, const Matrix3x3d& matrix) {
            const Vector2d a = geo::transformDirection(matrix, Vector2d{1.0, 0.0});
            const Vector2d b = geo::transformDirection(matrix, Vector2d{0.0, 1.0});
            const double scale = a.magnitude();
            const double tolerance = 1e-12 * std::max(scale * scale, 1.0);
            const bool round = std::abs(b.magnitude() * b.magnitude() - scale * scale) <= tolerance && std::abs(a.x() * b.x() + a.y() * b.y()) <= tolerance;
            if (!round) {
                shape.transform(matrix);
                return shape;
            }
            const bool mirrored = a.x() * b.y() - a.y() * b.x() < 0.0;
            for (auto& loop : shape.loops) {
                for (auto& edge : loop.edges) {
                    edge = kicad::visit(
                        [&](const auto& e) -> BRep2d::Edge {
                            if constexpr (std::is_same_v<std::decay_t<decltype(e)>, geo::Arc2d>) {
                                const Vector2d direction = geo::transformDirection(matrix, Vector2d{e.start.cos(), e.start.sin()});
                                return geo::Arc2d{geo::transformPoint(matrix, e.center), e.radius * scale,
                                                  geo::Angled::radians(std::atan2(direction.y(), direction.x())), mirrored ? -e.sweep : e.sweep};
                            } else {
                                return e.transformed(matrix);
                            }
                        },
                        edge);
                }
            }
            return shape;
        }

        /// The union of `parts`, joined in pairs, then pairs of those, and so
        /// on, as BRep::stroked() joins strokes.
        BRep2d joined(std::vector<BRep2d> parts) {
            std::erase_if(parts, [](const BRep2d& part) { return part.loops.empty(); });
            if (parts.empty()) {
                return {};
            }
            while (parts.size() > 1) {
                std::vector<BRep2d> next;
                next.reserve((parts.size() + 1) / 2);
                for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
                    next.push_back(parts[i].united(parts[i + 1]));
                }
                if (parts.size() % 2 == 1) {
                    next.push_back(std::move(parts.back()));
                }
                parts = std::move(next);
            }
            return std::move(parts.front());
        }

        double strokeWidth(const std::optional<Stroke>& stroke) {
            return stroke && stroke->width ? std::max(*stroke->width, 0.0) : 0.0;
        }

        /// The region inside `region`, which may cross itself, grown by half
        /// `width`.
        BRep2d grownRegion(const BRep2d& region, double width) {
            const BRep2d simple = region.simplified();
            return width > 0.0 ? simple.expanded(width / 2.0) : simple;
        }

        /// The region `edge` and its chord enclose, grown by half `width`.
        BRep2d chordRegion(const BRep2d::Edge& edge, double width) {
            BRep2d::Loop loop{{edge}};
            const Point2d start = BRep2d::startPoint(edge);
            const Point2d end = BRep2d::endPoint(edge);
            if ((start - end).magnitude() > joinTolerance) {
                loop.edges.emplace_back(geo::Line2d{end, start});
            }
            return grownRegion(BRep2d{{std::move(loop)}}, width);
        }

        /// A graphic's copper in its own frame.
        BRep2d graphicCopper(const board::ShapeItem& graphic) {
            const double width = strokeWidth(graphic.stroke);
            // Hatched fills are taken as solid.
            const bool filled = graphic.fill && graphic.fill->type && *graphic.fill->type != board::FillType::None;
            return kicad::visit(
                [&](const auto& s) -> BRep2d {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Line2d> || std::is_same_v<S, geo::Bezier2d>) {
                        return s.strokeBrep(width);
                    } else if constexpr (std::is_same_v<S, geo::Arc2d> || std::is_same_v<S, geo::EllipseArc2d>) {
                        return filled ? chordRegion(s, width) : s.strokeBrep(width);
                    } else if constexpr (std::is_same_v<S, BRep2d>) {
                        const BRep2d outline = closedLoops(s);
                        return filled ? grownRegion(outline, width) : outline.stroked(width);
                    } else {
                        // Boxes, rounded boxes, circles and ellipses.
                        if (!filled) {
                            return s.strokeBrep(width);
                        }
                        return width > 0.0 ? s.expandedBrep(width / 2.0) : s.brep();
                    }
                },
                graphic.shape);
        }

        /// The rectangle or rounded rectangle of `pad`, centred on the origin,
        /// with its chamfered corners cut away.
        BRep2d rectangleCopper(const detail::PadOutline& pad) {
            const Vector2d half = pad.size / 2.0;
            const double smaller = std::min(pad.size.x(), pad.size.y());
            const double radius = pad.shape == board::PadShape::RoundRectangle ? std::clamp(pad.roundrectRratio, 0.0, 0.5) * smaller : 0.0;
            const geo::RoundBox2d rounded{Box2d{half * -1.0, half}, radius};
            const double cut = std::clamp(pad.chamferRatio, 0.0, 0.5) * smaller;
            const board::ChamferCorners& c = pad.chamfer;
            if (!(cut > 0.0) || !(c.topLeft || c.topRight || c.bottomLeft || c.bottomRight)) {
                return rounded.brep();
            }
            // Round from the top left, where y grows downward: each chamfered
            // corner is replaced by the points `cut` along its two sides.
            const double hx = half.x();
            const double hy = half.y();
            std::vector<Point2d> corners;
            const auto corner = [&](bool chamfered, const Point2d& at, const Point2d& before, const Point2d& after) {
                if (chamfered) {
                    corners.insert(corners.end(), {before, after});
                } else {
                    corners.push_back(at);
                }
            };
            corner(c.topLeft, {-hx, -hy}, {-hx, -hy + cut}, {-hx + cut, -hy});
            corner(c.topRight, {hx, -hy}, {hx - cut, -hy}, {hx, -hy + cut});
            corner(c.bottomRight, {hx, hy}, {hx, hy - cut}, {hx - cut, hy});
            corner(c.bottomLeft, {-hx, hy}, {-hx + cut, hy}, {-hx, hy - cut});
            const BRep2d chamfered = polygon(corners);
            return radius > 0.0 ? rounded.brep().intersected(chamfered) : chamfered;
        }

        /// The copper of `pad`, in the pad's own frame (see PadItem's hit
        /// test for how its members are read).
        BRep2d padOutlineCopper(const detail::PadOutline& pad) {
            const Vector2d half = pad.size / 2.0;
            const bool sized = pad.size.x() > 0.0 && pad.size.y() > 0.0;
            BRep2d out;
            switch (pad.shape) {
                case board::PadShape::Circle:
                    if (half.x() > 0.0) {
                        out = geo::Circle2d{{}, half.x()}.brep();
                    }
                    break;
                case board::PadShape::Oval:
                    if (sized) {
                        out = geo::RoundBox2d{Box2d{half * -1.0, half}, std::min(pad.size.x(), pad.size.y()) / 2.0}.brep();
                    }
                    break;
                case board::PadShape::Trapezoid:
                    if (sized) {
                        const Vector2d d = pad.rectangleDelta / 2.0;
                        out = polygon({{-half.x() - d.y(), -half.y() - d.x()},
                                       {half.x() + d.y(), -half.y() + d.x()},
                                       {half.x() - d.y(), half.y() - d.x()},
                                       {-half.x() + d.y(), half.y() + d.x()}})
                                  .simplified();
                    }
                    break;
                case board::PadShape::Rectangle:
                case board::PadShape::RoundRectangle:
                    if (sized) {
                        out = rectangleCopper(pad);
                    }
                    break;
                case board::PadShape::Custom: {
                    std::vector<BRep2d> parts;
                    if (pad.anchor == detail::PadAnchor::Circle && half.x() > 0.0) {
                        parts.push_back(geo::Circle2d{{}, half.x()}.brep());
                    } else if (pad.anchor == detail::PadAnchor::Rectangle && sized) {
                        parts.push_back(Box2d{half * -1.0, half}.brep());
                    }
                    for (const auto& primitive : *pad.primitives) {
                        if (const auto* graphic = kicad::getIf<board::ShapeItem>(&primitive)) {
                            parts.push_back(placed(graphicCopper(*graphic), graphic->position().matrix()));
                        }
                    }
                    out = joined(std::move(parts));
                    break;
                }
            }
            return placed(std::move(out), geo::translationMatrix(Vector2d{pad.offset}));
        }

        /// Whether `layers` names the copper layer `layer`.
        bool listsLayer(const StringList& layers, const CopperLayer& layer) {
            return std::ranges::any_of(layers, [&](const std::string& name) { return name == layer.name || name == "*.Cu" || (layer.outer() && name == "F&B.Cu"); });
        }

        /// The padstack record that shapes `pad` on `layer`, if any.
        const board::PadstackLayer* padstackRecord(const board::PadItem& pad, const CopperLayer& layer) {
            if (!pad.padstack || !pad.padstack->mode || *pad.padstack->mode == board::PadstackMode::Normal) {
                return nullptr;
            }
            std::string name = layer.name;
            if (*pad.padstack->mode == board::PadstackMode::FrontInnerBack && name != "F.Cu" && name != "B.Cu") {
                name = "Inner";
            }
            const auto found = std::ranges::find(pad.padstack->layers, name, &board::PadstackLayer::name);
            return found == pad.padstack->layers.end() ? nullptr : &*found;
        }

        // Each item's copper on a layer, in its parent's frame: the board's,
        // or for a footprint's child, the footprint's.  Items with no copper
        // give an empty shape.

        template <class T>
        Result<BRep2d> copperOf(const T&, const CopperLayer&) {
            return BRep2d{};
        }

        Result<BRep2d> copperOf(const board::SegmentItem& segment, const CopperLayer& layer) {
            if (segment.layer() != layer.name) {
                return BRep2d{};
            }
            return placed(geo::Line2d{Point2d{}, Point2d{segment.end}}.strokeBrep(std::max(segment.width.value_or(0.0), 0.0)), segment.position().matrix());
        }

        Result<BRep2d> copperOf(const board::TrackArcItem& track, const CopperLayer& layer) {
            if (track.layer() != layer.name) {
                return BRep2d{};
            }
            return placed(track.arc.strokeBrep(std::max(track.width.value_or(0.0), 0.0)), track.position().matrix());
        }

        /// Whether `via` spans `layer`: from its start layer to its end layer,
        /// or, without a `layers` pair, F.Cu to B.Cu (every copper layer).
        bool spans(const board::ViaItem& via, const CopperLayer& layer) {
            if (!via.layers) {
                return true;
            }
            const auto position = [&](const std::string& name) {
                return std::ranges::find(layer.stack, name) - layer.stack.begin();
            };
            auto start = position(via.layers->start);
            auto end = position(via.layers->end);
            const auto at = position(layer.name);
            if (start == std::ssize(layer.stack) || end == std::ssize(layer.stack)) {
                return false;
            }
            if (start > end) {
                std::swap(start, end);
            }
            return start <= at && at <= end;
        }

        /// Whether `layer` is the start or end of `via`'s span.
        bool spanEnd(const board::ViaItem& via, const CopperLayer& layer) {
            return via.layers ? layer.name == via.layers->start || layer.name == via.layers->end : layer.outer();
        }

        Result<BRep2d> copperOf(const board::ViaItem& via, const CopperLayer& layer) {
            if (!spans(via, layer)) {
                return BRep2d{};
            }
            // `start_end_only` keeps only the lands on the span's ends.
            if (via.startEndOnly.value_or(false) && !spanEnd(via, layer)) {
                return BRep2d{};
            }
            const double radius = via.diameter(layer.name).value_or(0.0) / 2.0;
            if (!(radius > 0.0)) {
                return BRep2d{};
            }
            return geo::Circle2d{via.position().position, radius}.brep();
        }

        Result<BRep2d> copperOf(const board::PadItem& pad, const CopperLayer& layer) {
            if (!listsLayer(pad.layers, layer)) {
                return BRep2d{};
            }
            const detail::PadOutline own = detail::padOutline(pad);
            const board::PadstackLayer* record = padstackRecord(pad, layer);
            return placed(padOutlineCopper(record ? detail::layerOutline(*record, own) : own), pad.position().matrix());
        }

        Result<BRep2d> copperOf(const board::ShapeItem& graphic, const CopperLayer& layer) {
            if (graphic.layer() != layer.name) {
                return BRep2d{};
            }
            return placed(graphicCopper(graphic), graphic.position().matrix());
        }

        Result<BRep2d> copperOf(const board::TextItem& text, const CopperLayer& layer) {
            if (text.layer() != layer.name) {
                return BRep2d{};
            }
            auto glyphs = text.brep(layer.environment);
            if (!glyphs) {
                return glyphs;
            }
            const BRep2d letters = glyphs->simplified();
            if (!text.knockout) {
                return letters;
            }
            const auto measured = text.text.measure(layer.environment.fontPaths, layer.environment.useSystemFonts);
            if (!measured) {
                return std::unexpected(measured.error());
            }
            const BRep2d box = placed(measured->box.brep(), text.position().matrix() * measured->matrix);
            return letters.loops.empty() ? box : box.subtracted(letters);
        }

        /// A text box's frame in its parent's frame: its corner points, or
        /// the box from its start to its end turned with it.
        BRep2d textBoxFrame(const board::TextBoxItem& box) {
            if (!box.points.empty()) {
                return closedLoops(BRep2d{{detail::pathLoop(box.points)}}).simplified();
            }
            const Point2d end = geo::transformPoint(box.position().inverseMatrix(), box.end.value_or(box.position().position));
            if (end.x() == 0.0 || end.y() == 0.0) {
                return {};
            }
            return placed(Box2d{Point2d{}, end}.brep(), box.position().matrix());
        }

        Result<BRep2d> copperOf(const board::TextBoxItem& box, const CopperLayer& layer) {
            if (box.layer() != layer.name) {
                return BRep2d{};
            }
            auto glyphs = box.brep(layer.environment);
            if (!glyphs) {
                return glyphs;
            }
            const BRep2d letters = glyphs->simplified();
            const BRep2d frame = textBoxFrame(box);
            const double width = box.border.value_or(true) ? strokeWidth(box.stroke) : 0.0;
            if (box.knockout) {
                const BRep2d area = width > 0.0 && !frame.loops.empty() ? frame.expanded(width / 2.0) : frame;
                return letters.loops.empty() ? area : area.subtracted(letters);
            }
            return joined({frame.stroked(width), letters});
        }

        /// The copper of footprint text, in the footprint's frame.
        Result<BRep2d> footprintTextCopper(const board::TextAttributes& attributes, const geo::RigidTransform& position, const CopperLayer& layer) {
            if (attributes.layer != layer.name || attributes.text.hidden.value_or(false)) {
                return BRep2d{};
            }
            return attributes.text.brep(layer.environment.fontPaths, layer.environment.useSystemFonts).transform([&](const BRep2d& glyphs) {
                return placed(glyphs.simplified(), position.matrix());
            });
        }

        Result<BRep2d> copperOf(const board::FootprintText& text, const CopperLayer& layer) {
            return footprintTextCopper(text.attributes, text.position, layer);
        }

        Result<BRep2d> copperOf(const board::FootprintProperty& property, const CopperLayer& layer) {
            return footprintTextCopper(property.attributes, property.position, layer);
        }

        Result<BRep2d> copperOf(const board::ZoneItem& zone, const CopperLayer& layer) {
            std::vector<BRep2d> parts;
            for (const auto& fill : zone.filledPolygons) {
                // A fill with no layer is on the zone's one layer.
                const bool onLayer = fill.layer.empty() ? zone.layers.size() == 1 && zone.layers.front() == layer.name : fill.layer == layer.name;
                if (onLayer) {
                    parts.push_back(closedLoops(fill.shape).simplified());
                }
            }
            return placed(joined(std::move(parts)), zone.position().matrix());
        }

        /// The outline of the dark modules of a `rows` by `columns` matrix
        /// (`isDark(r, c)`), module (r, c) the unit square from (c, r) to
        /// (c + 1, r + 1): the sides between dark and light modules, joined
        /// into loops that turn as BRep loops do (outer loops from the x axis
        /// toward the y axis, holes the other way).  Where two dark modules
        /// meet only at a corner, each loop turns away from the other, so
        /// loops touch there but never cross.
        template <class IsDark>
        BRep2d moduleOutline(int rows, int columns, IsDark isDark) {
            const auto dark = [&](int r, int c) { return r >= 0 && r < rows && c >= 0 && c < columns && isDark(r, c); };
            struct Side {
                int x, y, dx, dy;
                bool used = false;
            };
            // Each dark module's sides that face a light one, with the module
            // on their left; at most two leave any corner.
            std::vector<Side> sides;
            std::vector<std::vector<std::size_t>> leaving(static_cast<std::size_t>((rows + 1) * (columns + 1)));
            const auto corner = [&](int x, int y) { return static_cast<std::size_t>(y * (columns + 1) + x); };
            const auto add = [&](int x, int y, int dx, int dy) {
                leaving[corner(x, y)].push_back(sides.size());
                sides.push_back({x, y, dx, dy});
            };
            for (int r = 0; r < rows; ++r) {
                for (int c = 0; c < columns; ++c) {
                    if (!dark(r, c)) {
                        continue;
                    }
                    if (!dark(r - 1, c)) {
                        add(c, r, 1, 0);
                    }
                    if (!dark(r, c + 1)) {
                        add(c + 1, r, 0, 1);
                    }
                    if (!dark(r + 1, c)) {
                        add(c + 1, r + 1, -1, 0);
                    }
                    if (!dark(r, c - 1)) {
                        add(c, r + 1, 0, -1);
                    }
                }
            }
            BRep2d out;
            for (std::size_t first = 0; first < sides.size(); ++first) {
                if (sides[first].used) {
                    continue;
                }
                // Follow the sides round, turning left where there is a
                // choice, and keep the corners where the direction changes.
                std::vector<Point2d> corners;
                std::size_t at = first;
                while (!sides[at].used) {
                    Side& side = sides[at];
                    side.used = true;
                    corners.emplace_back(side.x, side.y);
                    const int x = side.x + side.dx;
                    const int y = side.y + side.dy;
                    std::size_t next = at;
                    int bestTurn = 2;
                    for (const std::size_t candidate : leaving[corner(x, y)]) {
                        const Side& s = sides[candidate];
                        // Left is -1, straight 0, right 1.
                        const int cross = side.dx * s.dy - side.dy * s.dx;
                        const int turn = cross > 0 ? -1 : cross < 0 ? 1 : 0;
                        if ((!s.used || candidate == first) && turn < bestTurn) {
                            bestTurn = turn;
                            next = candidate;
                        }
                    }
                    at = next;
                }
                std::vector<Point2d> turning;
                for (std::size_t i = 0; i < corners.size(); ++i) {
                    const Point2d& before = corners[(i + corners.size() - 1) % corners.size()];
                    const Point2d& after = corners[(i + 1) % corners.size()];
                    const Vector2d in = corners[i] - before;
                    const Vector2d onward = after - corners[i];
                    if (in.x() * onward.y() - in.y() * onward.x() != 0.0) {
                        turning.push_back(corners[i]);
                    }
                }
                BRep2d::Loop loop;
                for (std::size_t i = 0; i < turning.size(); ++i) {
                    loop.edges.emplace_back(geo::Line2d{turning[i], turning[(i + 1) % turning.size()]});
                }
                out.loops.push_back(std::move(loop));
            }
            return out;
        }

        /// The wide-to-narrow ratio Code 39 bars are drawn at.
        constexpr double code39Ratio = 3.0;

        /// The artwork of `barcode`'s symbol in its own frame, filling its
        /// whole symbol rectangle: loops that neither cross nor overlap, so
        /// lying side by side, or nothing for a symbology this library does
        /// not encode or text it cannot encode.
        std::optional<BRep2d> barcodeArtwork(const board::BarcodeItem& barcode, const Box2d& symbol) {
            const std::string text = barcode.text.value_or("");
            const Vector2d size = symbol.max() - symbol.min();
            if (barcode.type == board::BarcodeType::Code39 || barcode.type == board::BarcodeType::Code128) {
                const auto encoded = barcode.type == board::BarcodeType::Code39 ? detail::code39(text, code39Ratio) : detail::code128(text);
                if (!encoded) {
                    return std::nullopt;
                }
                const double scale = size.x() / encoded->width;
                BRep2d bars;
                for (const auto& bar : encoded->bars) {
                    bars.loops.push_back(
                        Box2d{Point2d{symbol.min().x() + bar.start * scale, symbol.min().y()}, Point2d{symbol.min().x() + bar.end * scale, symbol.max().y()}}
                            .brep()
                            .loops.front());
                }
                return bars;
            }
            if (barcode.type == board::BarcodeType::Qr || barcode.type == board::BarcodeType::MicroQr) {
                const auto encoded =
                    detail::qr::encode(text, static_cast<detail::qr::Level>(barcode.eccLevel), barcode.type == board::BarcodeType::MicroQr);
                if (!encoded) {
                    return std::nullopt;
                }
                const int n = encoded->size;
                return placed(moduleOutline(n, n, [&](int r, int c) { return encoded->dark(r, c); }),
                              geo::translationMatrix(Vector2d{symbol.min()}) * geo::scaleMatrix(Vector2d{size.x() / n, size.y() / n}));
            }
            if (barcode.type == board::BarcodeType::DataMatrix) {
                const auto encoded = detail::datamatrix::encode(text);
                if (!encoded) {
                    return std::nullopt;
                }
                const int rows = encoded->size.rows;
                const int columns = encoded->size.columns;
                return placed(moduleOutline(rows, columns, [&](int r, int c) { return encoded->dark(r, c); }),
                              geo::translationMatrix(Vector2d{symbol.min()}) * geo::scaleMatrix(Vector2d{size.x() / columns, size.y() / rows}));
            }
            return std::nullopt;
        }

        Result<BRep2d> copperOf(const board::BarcodeItem& barcode, const CopperLayer& layer) {
            if (barcode.layer() != layer.name) {
                return BRep2d{};
            }
            const auto text = detail::barcodeText(barcode, layer.environment);
            if (!text) {
                return std::unexpected(text.error());
            }
            const detail::BarcodeLayout layout =
                detail::barcodeLayout(barcode, *text ? std::optional<Box2d>((*text)->boundingBox()) : std::nullopt);
            const bool knockout = barcode.knockout.value_or(false);
            const auto artwork = barcode.size.x() > 0.0 && barcode.size.y() > 0.0 ? barcodeArtwork(barcode, layout.symbol) : std::nullopt;
            // The text lies 1 mm below the symbol and both inside the
            // knockout box, so the parts' loops are put together as they are:
            // the artwork and glyphs, or the box less them.
            BRep2d out = knockout ? layout.knockout.brep() : artwork ? *artwork : layout.symbol.brep();
            if (knockout && artwork) {
                for (const auto& loop : artwork->loops) {
                    out.loops.push_back(loop.reversed());
                }
            }
            if (*text) {
                for (const auto& loop : (*text)->loops) {
                    out.loops.push_back(knockout ? loop.reversed() : loop);
                }
            }
            return placed(std::move(out), barcode.position().matrix());
        }

        // --- Tables ------------------------------------------------------------
        //
        // Drawn from the grid its column widths and row heights make, set on
        // the board at its first cell's start and turned with it, as the PCB
        // format describes table rendering.

        /// The native border and separator stroke when a table omits one.
        constexpr double defaultTableStroke = 0.1;

        /// The renderer outline width a zero-width table stroke selects: one
        /// nanometre.
        constexpr double outlineWidth = 1e-6;

        /// A table line's width: its stroke's, the default when it is absent,
        /// or the outline width when it is zero.
        double tableStroke(const std::optional<Stroke>& stroke) {
            if (!stroke || !stroke->width) {
                return defaultTableStroke;
            }
            return *stroke->width > 0.0 ? *stroke->width : outlineWidth;
        }

        double textPen(const kicad::Text& text);

        /// `text` wrapped to `usable` across: words separated by spaces are
        /// added to a line until the next would make it wider than `usable`
        /// less the text's pen, explicit line breaks kept, and a word wider
        /// than that left whole.
        Result<std::string> wrapped(const kicad::Text& text, double usable, const Environment& environment) {
            const auto& font = text.font;
            const double limit = usable - textPen(text);
            std::string out;
            std::size_t start = 0;
            while (true) {
                const std::size_t newline = text.text.find('\n', start);
                const std::string paragraph = text.text.substr(start, newline == std::string::npos ? std::string::npos : newline - start);
                std::string line;
                std::size_t at = 0;
                while (at <= paragraph.size()) {
                    const std::size_t space = paragraph.find(' ', at);
                    const std::string word = paragraph.substr(at, space == std::string::npos ? std::string::npos : space - at);
                    at = space == std::string::npos ? paragraph.size() + 1 : space + 1;
                    if (word.empty()) {
                        continue;
                    }
                    const std::string candidate = line.empty() ? word : line + " " + word;
                    const auto size = font.measureText(candidate, environment.fontPaths, environment.useSystemFonts);
                    if (!size) {
                        return std::unexpected(size.error());
                    }
                    if (!line.empty() && size->x() > limit) {
                        out += line + "\n";
                        line = word;
                    } else {
                        line = candidate;
                    }
                }
                out += line;
                if (newline == std::string::npos) {
                    break;
                }
                out += "\n";
                start = newline + 1;
            }
            return out;
        }

        /// One cell's box, in the grid's axes, from the cell's stored geometry.
        Box2d storedCellBox(const board::TableCell& cell, const Matrix3x3d& inverse) {
            std::vector<Point2d> corners;
            const Point2d start = cell.position().position;
            if (!cell.points.empty()) {
                for (const auto& element : cell.points) {
                    if (const auto* point = kicad::getIf<Point2d>(&element)) {
                        corners.push_back(geo::transformPoint(inverse, *point));
                    }
                }
            } else {
                corners = {geo::transformPoint(inverse, start), geo::transformPoint(inverse, cell.end.value_or(start))};
            }
            if (corners.empty()) {
                return Box2d{};
            }
            Point2d low = corners.front();
            Point2d high = corners.front();
            for (const auto& p : corners) {
                low = Point2d{std::min(low.x(), p.x()), std::min(low.y(), p.y())};
                high = Point2d{std::max(high.x(), p.x()), std::max(high.y(), p.y())};
            }
            return Box2d{low, high};
        }

        /// The straight run from `from` to `to`, stroked `width` wide.
        BRep2d strokedLine(const Point2d& from, const Point2d& to, double width) { return geo::Line2d{from, to}.strokeBrep(width); }

        Result<BRep2d> copperOf(const board::TableItem& table, const CopperLayer& layer) {
            // The table's layer is every cell's.
            if (table.layer != layer.name || table.cells.empty()) {
                return BRep2d{};
            }
            const std::size_t columns = static_cast<std::size_t>(std::max<std::int64_t>(table.columnCount.value_or(1), 1));
            const std::size_t rows = (table.cells.size() + columns - 1) / columns;
            // The grid's axes, turned as the table is, for sizes it lacks.
            const geo::RigidTransform turn = table.cells.front().position();
            const Matrix3x3d inverse = turn.inverseMatrix();

            // The grid lines, from the stored sizes; a size the table lacks
            // comes from the first cell of its column or row.
            std::vector<double> xs{0.0};
            for (std::size_t c = 0; c < columns; ++c) {
                const double width = c < table.columnWidths.size() ? table.columnWidths[c] : storedCellBox(table.cells[c], inverse).size().x();
                xs.push_back(xs.back() + width);
            }
            std::vector<double> ys{0.0};
            for (std::size_t r = 0; r < rows; ++r) {
                const std::size_t first = std::min(r * columns, table.cells.size() - 1);
                const double height = r < table.rowHeights.size() ? table.rowHeights[r] : storedCellBox(table.cells[first], inverse).size().y();
                ys.push_back(ys.back() + height);
            }

            // The grid is anchored by the centre of cell zero: its origin is
            // that centre less half the size cell zero's span covers, in the
            // table's turned axes.
            const geo::RigidTransform grid = [&] {
                const board::TableCell& first = table.cells.front();
                const Box2d stored = storedCellBox(first, inverse);
                const Point2d centre = geo::transformPoint(turn.matrix(), (stored.min() + stored.max()) / 2.0);
                const CellSpan span = first.span.value_or(CellSpan{});
                const std::size_t spanColumns = std::clamp<std::size_t>(static_cast<std::size_t>(std::max<std::int64_t>(span.columns, 1)), 1, columns);
                const std::size_t spanRows = std::clamp<std::size_t>(static_cast<std::size_t>(std::max<std::int64_t>(span.rows, 1)), 1, rows);
                const Vector2d half{xs[spanColumns] / 2.0, ys[spanRows] / 2.0};
                const geo::RigidTransform turned{Point2d{}, turn.angle};
                return geo::RigidTransform{centre - geo::transformDirection(turned.matrix(), half), turn.angle};
            }();

            // Which visible cell covers each grid location: a cell with a
            // positive span covers its rectangle; one with a zero span is a
            // placeholder for a location another covers.
            std::vector<std::optional<std::size_t>> owner(rows * columns);
            for (std::size_t i = 0; i < table.cells.size(); ++i) {
                const CellSpan span = table.cells[i].span.value_or(CellSpan{});
                if (span.columns <= 0 || span.rows <= 0) {
                    continue;
                }
                const std::size_t row = i / columns;
                const std::size_t column = i % columns;
                for (std::size_t r = row; r < std::min(rows, row + static_cast<std::size_t>(span.rows)); ++r) {
                    for (std::size_t c = column; c < std::min(columns, column + static_cast<std::size_t>(span.columns)); ++c) {
                        owner[r * columns + c] = i;
                    }
                }
            }
            const auto spanned = [&](std::size_t r1, std::size_t c1, std::size_t r2, std::size_t c2) {
                const auto& a = owner[r1 * columns + c1];
                return a && a == owner[r2 * columns + c2];
            };

            const TableBorder border = table.border.value_or(TableBorder{});
            const TableSeparators separators = table.separators.value_or(TableSeparators{});
            const double borderWidth = tableStroke(border.stroke);
            const double separatorWidth = tableStroke(separators.stroke);
            const bool header = border.header.value_or(true);

            // Internal boundaries, joined into runs along each grid line where
            // neighbouring pieces have the same width.
            std::vector<BRep2d> parts;
            // Horizontal boundaries after each row but the last.
            for (std::size_t r = 1; r < rows; ++r) {
                const bool rule = r == 1 && header;
                const double width = rule ? borderWidth : separators.rows.value_or(true) ? separatorWidth : 0.0;
                std::optional<std::pair<double, double>> run;
                for (std::size_t c = 0; c <= columns; ++c) {
                    const bool drawn = c < columns && width > 0.0 && !spanned(r - 1, c, r, c);
                    if (drawn) {
                        run = run ? std::pair{run->first, xs[c + 1]} : std::pair{xs[c], xs[c + 1]};
                    } else if (run) {
                        parts.push_back(strokedLine({run->first, ys[r]}, {run->second, ys[r]}, width));
                        run.reset();
                    }
                }
            }
            // Vertical boundaries after each column but the last; in the first
            // row, the header makes them the border's.
            for (std::size_t c = 1; c < columns; ++c) {
                std::optional<std::pair<double, double>> run;
                double runWidth = 0.0;
                for (std::size_t r = 0; r <= rows; ++r) {
                    double width = 0.0;
                    if (r < rows && !spanned(r, c - 1, r, c)) {
                        width = r == 0 && header ? borderWidth : separators.cols.value_or(true) ? separatorWidth : 0.0;
                    }
                    if (run && width != runWidth) {
                        parts.push_back(strokedLine({xs[c], run->first}, {xs[c], run->second}, runWidth));
                        run.reset();
                    }
                    if (width > 0.0) {
                        run = run ? std::pair{run->first, ys[r + 1]} : std::pair{ys[r], ys[r + 1]};
                        runWidth = width;
                    }
                }
            }
            // The external border: the grid's four sides, with square corners.
            const double width = xs.back();
            const double height = ys.back();
            if (border.external.value_or(true) && width > 0.0 && height > 0.0) {
                const double h = borderWidth / 2.0;
                BRep2d frame = Box2d{Point2d{-h, -h}, Point2d{width + h, height + h}}.brep();
                if (width > borderWidth && height > borderWidth) {
                    frame.loops.push_back(Box2d{Point2d{h, h}, Point2d{width - h, height - h}}.brep().loops.front().reversed());
                }
                parts.push_back(std::move(frame));
            }
            BRep2d out = placed(joined(std::move(parts)), grid.matrix());

            // The visible cells' text, set in their grid rectangles.
            std::vector<BRep2d> texts{std::move(out)};
            for (std::size_t i = 0; i < table.cells.size(); ++i) {
                const board::TableCell& cell = table.cells[i];
                const CellSpan span = cell.span.value_or(CellSpan{});
                if (span.columns <= 0 || span.rows <= 0 || i / columns >= rows) {
                    continue;
                }
                const std::size_t row = i / columns;
                const std::size_t column = i % columns;
                const std::size_t lastRow = std::min(rows, row + static_cast<std::size_t>(span.rows));
                const std::size_t lastColumn = std::min(columns, column + static_cast<std::size_t>(span.columns));
                const Box2d box{Point2d{xs[column], ys[row]}, Point2d{xs[lastColumn], ys[lastRow]}};
                // Text turned a quarter from the grid wraps to the cell's
                // height rather than its width.
                const Margins margins = cell.margins.value_or(Margins{});
                const double quarter = std::fmod(std::abs((cell.position().angle - grid.angle).degrees()), 180.0);
                const bool vertical = std::abs(quarter - 90.0) < 45.0;
                const double usable = vertical ? box.size().y() - margins.top - margins.bottom : box.size().x() - margins.left - margins.right;
                kicad::Text content = cell.text;
                auto lines = wrapped(content, usable, layer.environment);
                if (!lines) {
                    return std::unexpected(lines.error());
                }
                content.text = std::move(*lines);
                detail::FramedText framed = detail::framedText(content, box, grid, cell.margins);
                framed.placement.angle = cell.position().angle;
                const auto glyphs = framed.text.brep(layer.environment.fontPaths, layer.environment.useSystemFonts);
                if (!glyphs) {
                    return std::unexpected(glyphs.error());
                }
                BRep2d letters = placed(glyphs->simplified(), framed.placement.matrix());
                if (cell.knockout.value_or(false)) {
                    // Knockout is of the text alone: its box less its glyphs.
                    const auto measured = framed.text.measure(layer.environment.fontPaths, layer.environment.useSystemFonts);
                    if (!measured) {
                        return std::unexpected(measured.error());
                    }
                    const BRep2d area = placed(measured->box.brep(), framed.placement.matrix() * measured->matrix);
                    letters = letters.loops.empty() ? area : area.subtracted(letters);
                }
                texts.push_back(std::move(letters));
            }
            return joined(std::move(texts));
        }

        // --- Dimensions --------------------------------------------------------
        //
        // Built from their construction as the PCB format describes it: every
        // line drawn with the style's thickness, open two-stroke arrowheads,
        // and the embedded text.

        /// The style's construction defaults, for members a file leaves out.
        constexpr double defaultDimensionThickness = 0.2;
        constexpr double defaultArrowLength = 1.27;
        /// The angle either side of an arrowhead's rearward direction.
        constexpr double arrowHalfAngle = 27.5 * std::numbers::pi / 180.0;

        Vector2d unit(const Vector2d& v) {
            const double length = v.magnitude();
            return length > 0.0 ? v / length : Vector2d{};
        }

        Vector2d turned(const Vector2d& v, double angle) {
            const double c = std::cos(angle);
            const double s = std::sin(angle);
            return {v.x() * c - v.y() * s, v.x() * s + v.y() * c};
        }

        /// A box in the axes of `matrix`, which sets it on the board.
        struct PlacedBox {
            Box2d box;
            Matrix3x3d matrix = Matrix3x3d::identity();
        };

        /// The pieces of the line from `from` to `to` outside `region`.
        std::vector<geo::Line2d> outside(const Point2d& from, const Point2d& to, const PlacedBox& region) {
            const auto invertible = region.matrix.inverse();
            if (!invertible) {
                return {geo::Line2d{from, to}};
            }
            const Matrix3x3d& inverse = *invertible;
            const Point2d a = geo::transformPoint(inverse, from);
            const Point2d b = geo::transformPoint(inverse, to);
            // The run of parameters inside the box, clipped axis by axis.
            double enter = 0.0;
            double leave = 1.0;
            for (std::size_t i = 0; i < 2; ++i) {
                const double delta = b[i] - a[i];
                const double low = region.box.min()[i];
                const double high = region.box.max()[i];
                if (delta == 0.0) {
                    if (a[i] < low || a[i] > high) {
                        return {geo::Line2d{from, to}};
                    }
                    continue;
                }
                double t0 = (low - a[i]) / delta;
                double t1 = (high - a[i]) / delta;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                enter = std::max(enter, t0);
                leave = std::min(leave, t1);
            }
            if (enter >= leave) {
                return {geo::Line2d{from, to}};
            }
            std::vector<geo::Line2d> out;
            const auto at = [&](double t) {
                return from + (to - from) * t;
            };
            if (enter > 0.0) {
                out.push_back({from, at(enter)});
            }
            if (leave < 1.0) {
                out.push_back({at(leave), to});
            }
            return out;
        }

        /// The text frame a leader stops at: a placed rectangle, or a circle.
        struct TextFrame {
            PlacedBox rectangle;
            std::optional<geo::Circle2d> circle;
        };

        /// Where the line from `from` to `to` first meets `frame`'s boundary,
        /// or `to` when it does not.
        Point2d firstHit(const Point2d& from, const Point2d& to, const TextFrame& frame) {
            const Vector2d d = to - from;
            std::optional<double> hit;
            const auto consider = [&](double t) {
                if (t >= 0.0 && t <= 1.0 && (!hit || t < *hit)) {
                    hit = t;
                }
            };
            if (frame.circle) {
                const Vector2d f = from - frame.circle->center;
                const double a = d.x() * d.x() + d.y() * d.y();
                const double b = 2.0 * (f.x() * d.x() + f.y() * d.y());
                const double c = f.x() * f.x() + f.y() * f.y() - frame.circle->radius * frame.circle->radius;
                const double discriminant = b * b - 4.0 * a * c;
                if (a > 0.0 && discriminant >= 0.0) {
                    consider((-b - std::sqrt(discriminant)) / (2.0 * a));
                    consider((-b + std::sqrt(discriminant)) / (2.0 * a));
                }
            } else {
                const Matrix3x3d inverse = frame.rectangle.matrix.inverse().value_or(Matrix3x3d::identity());
                const Point2d a = geo::transformPoint(inverse, from);
                const Point2d b = geo::transformPoint(inverse, to);
                const Box2d& box = frame.rectangle.box;
                for (std::size_t i = 0; i < 2; ++i) {
                    const double delta = b[i] - a[i];
                    if (delta == 0.0) {
                        continue;
                    }
                    for (const double side : {box.min()[i], box.max()[i]}) {
                        const double t = (side - a[i]) / delta;
                        const double other = a[1 - i] + (b[1 - i] - a[1 - i]) * t;
                        if (other >= box.min()[1 - i] && other <= box.max()[1 - i]) {
                            consider(t);
                        }
                    }
                }
            }
            return hit ? from + d * *hit : to;
        }

        /// The dimension's lines, before they are stroked.
        struct DimensionLines {
            std::vector<geo::Line2d> lines;
            std::optional<geo::Circle2d> circle;  ///< A circular text frame.

            /// An open arrowhead with its tip at `tip`, its strokes running
            /// back along `rearward`.
            void arrow(const Point2d& tip, const Vector2d& rearward, double length) {
                const Vector2d back = unit(rearward) * length;
                lines.push_back({tip, tip + turned(back, arrowHalfAngle)});
                lines.push_back({tip, tip + turned(back, -arrowHalfAngle)});
            }
        };

        /// The text of a dimension, placed: its measured box, set on the board.
        Result<PlacedBox> textBox(const board::TextItem& text, const Environment& environment) {
            const auto measured = text.text.measure(environment.fontPaths, environment.useSystemFonts);
            if (!measured) {
                return std::unexpected(measured.error());
            }
            return PlacedBox{measured->box, text.position().matrix() * measured->matrix};
        }

        /// `box` enlarged by `x` on each side across and `y` on each side up
        /// and down (inset where negative).
        PlacedBox enlarged(PlacedBox box, double x, double y) {
            box.box = Box2d{box.box.min() - Vector2d{x, y}, box.box.max() + Vector2d{x, y}};
            return box;
        }

        double textPen(const kicad::Text& text) { return detail::textPen(text); }

        double textPen(const board::TextItem& text) { return detail::textPen(text.text); }

        /// The text angle that reads along `direction`, turned upright.
        double uprightAngle(const Vector2d& direction) {
            const double a = std::atan2(direction.y(), direction.x()) * 180.0 / std::numbers::pi;
            double angle = std::fmod(360.0 - a, 360.0);
            if (angle < 0.0) {
                angle += 360.0;
            }
            return angle > 90.0 && angle <= 270.0 ? angle - 180.0 : angle;
        }

        /// A linear dimension's crossbar and the side its height puts it on.
        struct Crossbar {
            Point2d start;
            Point2d end;
            Vector2d normal;
        };

        Crossbar crossbar(const board::DimensionItem& dimension, const Point2d& p, const Point2d& q) {
            const double height = dimension.height.value_or(0.0);
            if (dimension.type == board::DimensionType::Aligned) {
                const Vector2d d = q - p;
                const Vector2d normal = unit(Vector2d{-d.y(), d.x()});
                return {p + normal * height, q + normal * height, normal};
            }
            if (dimension.orientation.value_or(0) == 1) {
                return {{p.x() + height, p.y()}, {p.x() + height, q.y()}, {1.0, 0.0}};
            }
            return {{p.x(), p.y() + height}, {q.x(), p.y() + height}, {0.0, 1.0}};
        }

        /// A dimension's text as drawn: its string regenerated from the
        /// measurement, or for a leader from its override (by default
        /// "Leader"), and, for linear dimensions not placed by hand, its
        /// anchor and angle from the construction.
        board::TextItem drawnText(const board::DimensionItem& dimension, const board::DimensionStyle& style, const Point2d& p, const Point2d& q) {
            board::TextItem text = *dimension.text;
            const bool linear = dimension.type == board::DimensionType::Aligned || dimension.type == board::DimensionType::Orthogonal;
            if (linear || dimension.type == board::DimensionType::Radial) {
                double measured = (q - p).magnitude();
                if (dimension.type == board::DimensionType::Orthogonal) {
                    measured = dimension.orientation.value_or(0) == 1 ? std::abs(q.y() - p.y()) : std::abs(q.x() - p.x());
                }
                text.text.text = detail::dimensionValue(dimension.format.value_or(board::DimensionFormat{}), measured);
            } else if (dimension.type == board::DimensionType::Leader) {
                board::DimensionFormat format = dimension.format.value_or(board::DimensionFormat{});
                format.overrideValue = format.overrideValue.value_or("Leader");
                text.text.text = detail::dimensionValue(format, 0.0);
            }
            if (dimension.type == board::DimensionType::Radial && style.keepTextAligned.value_or(true)) {
                // Along the leader's run from its knee to the text, to the
                // nearest degree.
                const Point2d knee = q + unit(q - p) * dimension.leaderLength.value_or(0.0);
                const double angle = std::round(uprightAngle(text.position().position - knee));
                text.setPosition(geo::RigidTransform{text.position().position, geo::Angled::degrees(angle)});
            }
            const std::int64_t mode = style.textPositionMode.value_or(0);
            if (!linear || mode == 2) {
                return text;
            }
            const Crossbar bar = crossbar(dimension, p, q);
            const Point2d middle = (bar.start + bar.end) / 2.0;
            const Vector2d c = (q - p) / 2.0;
            const double offset = text.text.font.height.value_or(0.0) + textPen(text);
            Point2d centre = middle;
            if (mode == 0) {
                if (dimension.type == board::DimensionType::Aligned) {
                    // Turned +90 degrees, +x toward -y, when c points right;
                    // -90 when it points left; by the sign of -c.y when it
                    // points neither way.
                    double r = c.x() > 0.0 ? 90.0 : c.x() < 0.0 ? -90.0 : 90.0 * (c.y() < 0.0 ? 1.0 : c.y() > 0.0 ? -1.0 : 0.0);
                    r *= -std::numbers::pi / 180.0;
                    centre = bar.start + c + unit(turned(c, r)) * offset;
                } else {
                    centre = middle + (dimension.orientation.value_or(0) == 1 ? Vector2d{-offset, 0.0} : Vector2d{0.0, -offset});
                }
            }
            double angle = text.position().angle.degrees();
            if (style.keepTextAligned.value_or(true)) {
                if (dimension.type == board::DimensionType::Aligned) {
                    angle = uprightAngle(c);
                } else {
                    // By half the crossbar, not of the measured points.
                    const Vector2d half = (bar.end - bar.start) / 2.0;
                    angle = std::abs(half.x()) > std::abs(half.y()) ? 0.0 : 90.0;
                }
            }
            text.setPosition(geo::RigidTransform{centre, geo::Angled::degrees(angle)});
            return text;
        }

        Result<BRep2d> copperOf(const board::DimensionItem& dimension, const CopperLayer& layer) {
            if (dimension.layer != layer.name) {
                return BRep2d{};
            }
            std::vector<Point2d> points;
            for (const auto& element : dimension.points) {
                if (const auto* point = kicad::getIf<Point2d>(&element)) {
                    points.push_back(*point);
                }
            }
            if (points.size() < 2) {
                return BRep2d{};
            }
            const board::DimensionStyle style = dimension.style.value_or(board::DimensionStyle{});
            const double thickness = style.thickness.value_or(defaultDimensionThickness);
            const double arrowLength = style.arrowLength.value_or(defaultArrowLength);
            const double offset = style.extensionOffset.value_or(0.0);
            const double overshoot = style.extensionHeight.value_or(defaultArrowLength * std::sin(arrowHalfAngle));
            const bool outward = style.arrowDirection.value_or(board::ArrowDirection::Outward) == board::ArrowDirection::Outward;
            const std::int64_t textMode = style.textPositionMode.value_or(0);
            const Point2d p = points[0];
            const Point2d q = points[1];

            // The text as drawn; a centre mark has none.
            std::optional<board::TextItem> text;
            if (dimension.type != board::DimensionType::Center && dimension.text) {
                text = drawnText(dimension, style, p, q);
            }
            std::optional<PlacedBox> textArea;
            if (text) {
                auto area = textBox(*text, layer.environment);
                if (!area) {
                    return std::unexpected(area.error());
                }
                textArea = *area;
            }
            // The rectangle text breaks lines around: its bounds widened by
            // half its width on each side, and on each side up and down by
            // its pen (an aligned dimension's inset by it).
            const auto exclusion = [&]() -> std::optional<PlacedBox> {
                if (!textArea) {
                    return std::nullopt;
                }
                const double pen = textPen(*text);
                return enlarged(*textArea, textArea->box.size().x() / 2.0, dimension.type == board::DimensionType::Aligned ? -pen : pen);
            };

            DimensionLines drawing;
            switch (dimension.type) {
                case board::DimensionType::Aligned:
                case board::DimensionType::Orthogonal: {
                    const double height = dimension.height.value_or(0.0);
                    const Crossbar bar = crossbar(dimension, p, q);
                    const Point2d a = bar.start;
                    const Point2d b = bar.end;
                    const Vector2d normal = bar.normal;
                    // Extension lines: from a gap at each feature point to past
                    // the crossbar.
                    const Vector2d side = normal * (height < 0.0 ? -1.0 : 1.0);
                    for (const auto& [feature, onBar] : {std::pair{p, a}, std::pair{q, b}}) {
                        const Vector2d toBar = onBar - feature;
                        const Vector2d direction = toBar.magnitude() > 0.0 ? unit(toBar) : side;
                        const double length = toBar.magnitude() - offset + overshoot;
                        const Point2d start = feature + direction * offset;
                        drawing.lines.push_back({start, start + direction * length});
                    }
                    // The crossbar, broken around inline text.
                    if (textMode == 1 && exclusion()) {
                        for (const auto& piece : outside(a, b, *exclusion())) {
                            drawing.lines.push_back(piece);
                        }
                    } else {
                        drawing.lines.push_back({a, b});
                    }
                    const Vector2d along = unit(b - a);
                    if (outward) {
                        drawing.arrow(a, along, arrowLength);
                        drawing.arrow(b, -along, arrowLength);
                    } else {
                        drawing.arrow(a, -along, arrowLength);
                        drawing.arrow(b, along, arrowLength);
                        drawing.lines.push_back({a, a - along * (2.0 * arrowLength)});
                        drawing.lines.push_back({b, b + along * (2.0 * arrowLength)});
                    }
                    break;
                }
                case board::DimensionType::Leader: {
                    // The frame: the text's bounds enlarged by half its width
                    // across and twice its pen up and down, or the circle in it.
                    TextFrame frame;
                    const std::int64_t frameType = style.textFrame.value_or(0);
                    if (textArea) {
                        frame.rectangle = enlarged(*textArea, textArea->box.size().x() / 2.0, 2.0 * textPen(*text));
                        if (frameType == 2) {
                            const Point2d centre = geo::transformPoint(frame.rectangle.matrix, (frame.rectangle.box.min() + frame.rectangle.box.max()) / 2.0);
                            const double scale = geo::transformDirection(frame.rectangle.matrix, Vector2d{1.0, 0.0}).magnitude();
                            frame.circle = geo::Circle2d{centre, (frame.rectangle.box.size().x() / 2.0 - textPen(*text) / 2.0) * scale};
                        }
                    }
                    const Vector2d direction = unit(q - p);
                    const Point2d start = p + direction * offset;
                    drawing.arrow(start, direction, arrowLength);
                    const Point2d first = textArea ? firstHit(start, q, frame) : q;
                    drawing.lines.push_back({start, first});
                    if (textArea && first == q) {
                        drawing.lines.push_back({q, firstHit(q, text->position().position, frame)});
                    }
                    if (textArea && frameType == 1) {
                        const auto& r = frame.rectangle;
                        const Point2d corners[] = {geo::transformPoint(r.matrix, r.box.min()), geo::transformPoint(r.matrix, Point2d{r.box.max().x(), r.box.min().y()}),
                                                   geo::transformPoint(r.matrix, r.box.max()), geo::transformPoint(r.matrix, Point2d{r.box.min().x(), r.box.max().y()})};
                        for (std::size_t i = 0; i < 4; ++i) {
                            drawing.lines.push_back({corners[i], corners[(i + 1) % 4]});
                        }
                    } else if (frame.circle) {
                        drawing.circle = frame.circle;
                    }
                    break;
                }
                case board::DimensionType::Radial: {
                    drawing.lines.push_back({p - Vector2d{arrowLength, 0.0}, p + Vector2d{arrowLength, 0.0}});
                    drawing.lines.push_back({p - Vector2d{0.0, arrowLength}, p + Vector2d{0.0, arrowLength}});
                    const Vector2d away = unit(q - p);
                    const Point2d knee = q + away * dimension.leaderLength.value_or(0.0);
                    std::vector<geo::Line2d> leader{{q, knee}};
                    if (textArea) {
                        leader.push_back({knee, text->position().position});
                    }
                    for (const auto& segment : leader) {
                        if (const auto region = exclusion()) {
                            for (const auto& piece : outside(segment.start, segment.end, *region)) {
                                drawing.lines.push_back(piece);
                            }
                        } else {
                            drawing.lines.push_back(segment);
                        }
                    }
                    drawing.arrow(q, away, arrowLength);
                    break;
                }
                case board::DimensionType::Center: {
                    const Vector2d v = q - p;
                    const Vector2d across{-v.y(), v.x()};
                    drawing.lines.push_back({p - v, p + v});
                    drawing.lines.push_back({p - across, p + across});
                    break;
                }
            }

            std::vector<BRep2d> parts;
            for (const auto& line : drawing.lines) {
                parts.push_back(line.strokeBrep(thickness));
            }
            if (drawing.circle) {
                parts.push_back(drawing.circle->strokeBrep(thickness));
            }
            if (text) {
                auto glyphs = text->brep(layer.environment);
                if (!glyphs) {
                    return std::unexpected(glyphs.error());
                }
                parts.push_back(glyphs->simplified());
            }
            return joined(std::move(parts));
        }

        /// The net of an item, if it has one.
        template <class T>
        std::optional<NetName> netOf(const T& item) {
            if constexpr (HasNet<T>) {
                return item.net;
            } else {
                return std::nullopt;
            }
        }

        // `remove_unused_layers` takes a via's or plated pad's land off a
        // layer where nothing connects to it.  The ends of the span stay
        // with `keep_end_layers`, and the layers in `zone_layer_connections`
        // always; a via's `start_end_only` decides alone.
        //
        // Whether a land is flashed and whether it is conditional are apart:
        // a conditional land offers only its hole when another land is
        // tested against it, though `zone_layer_connections` keeps it, and
        // an intermediate `start_end_only` layer offers its hole too.

        bool listed(const StringList& layers, const CopperLayer& layer) {
            return std::ranges::find(layers, layer.name) != layers.end();
        }

        /// Whether `via`'s land on `layer` depends on what connects to it.
        bool conditional(const board::ViaItem& via, const CopperLayer& layer) {
            if (via.startEndOnly.value_or(false) || (via.removeUnusedLayers.value_or(false) && via.keepEndLayers.value_or(false))) {
                return !spanEnd(via, layer);
            }
            return via.removeUnusedLayers.value_or(false);
        }

        /// Whether `pad`'s land on `layer` depends on what connects to it.
        /// Only plated through-hole pads have such lands, and
        /// `keep_end_layers` keeps F.Cu and B.Cu.
        bool conditional(const board::PadItem& pad, const CopperLayer& layer) {
            return pad.type == board::PadType::ThroughHole && pad.removeUnusedLayers.value_or(false) && !(layer.outer() && pad.keepEndLayers.value_or(false));
        }

        /// Whether the land of `via` on `layer` goes when nothing connects to it.
        bool removable(const board::ViaItem& via, const CopperLayer& layer) {
            return !via.startEndOnly.value_or(false) && conditional(via, layer) && !listed(via.zoneLayerConnections, layer);
        }

        /// Whether the land of `pad` on `layer` goes when nothing connects to
        /// it, on the layers it lists.
        bool removable(const board::PadItem& pad, const CopperLayer& layer) {
            return conditional(pad, layer) && !listed(pad.zoneLayerConnections, layer);
        }

        template <class T>
        bool removable(const T&, const CopperLayer&) {
            return false;
        }

        /// Whether the boxes `a` and `b` share a point.
        bool meet(const Box2d& a, const Box2d& b) {
            return !(a.max().x() < b.min().x() || b.max().x() < a.min().x() || a.max().y() < b.min().y() || b.max().y() < a.min().y());
        }

        /// Whether `a`, whose box is `boxA`, and `b` share some area.
        bool overlap(const BRep2d& a, const Box2d& boxA, const BRep2d& b) {
            if (a.loops.empty() || b.loops.empty() || !meet(boxA, b.boundingBox())) {
                return false;
            }
            return !a.intersected(b).loops.empty();
        }

        /// The drilled hole of `via`, in the board's frame.
        BRep2d holeOf(const board::ViaItem& via) {
            const double radius = via.drill.value_or(0.0) / 2.0;
            return radius > 0.0 ? geo::Circle2d{via.position().position, radius}.brep() : BRep2d{};
        }

        /// The drilled hole of `pad`, in its footprint's frame: a disc, or an
        /// oval slot turned with the pad, centred on the pad whatever the
        /// drill's offset.  Backdrills do not widen it.
        BRep2d holeOf(const board::PadItem& pad) {
            if (!pad.drill) {
                return {};
            }
            const Point2d at{};
            BRep2d hole;
            if (pad.drill->oval) {
                const Vector2d half{pad.drill->width.value_or(0.0) / 2.0, pad.drill->height.value_or(0.0) / 2.0};
                if (half.x() > 0.0 && half.y() > 0.0) {
                    hole = geo::RoundBox2d{Box2d{at - half, at + half}, std::min(half.x(), half.y())}.brep();
                }
            } else if (const double radius = pad.drill->diameter.value_or(0.0) / 2.0; radius > 0.0) {
                hole = geo::Circle2d{at, radius}.brep();
            }
            return placed(std::move(hole), pad.position().matrix());
        }

        /// The box around holeOf(via), if it has a hole.
        std::optional<Box2d> holeBox(const board::ViaItem& via) {
            const double radius = via.drill.value_or(0.0) / 2.0;
            if (!(radius > 0.0)) {
                return std::nullopt;
            }
            const Point2d at = via.position().position;
            return Box2d{at - radius, at + radius};
        }

        /// The box around holeOf(pad), in its footprint's frame, if it has a
        /// hole.
        std::optional<Box2d> holeBox(const board::PadItem& pad) {
            if (!pad.drill) {
                return std::nullopt;
            }
            const double radius = pad.drill->diameter.value_or(0.0) / 2.0;
            const Vector2d half =
                pad.drill->oval ? Vector2d{pad.drill->width.value_or(0.0) / 2.0, pad.drill->height.value_or(0.0) / 2.0} : Vector2d{radius, radius};
            if (!(half.x() > 0.0 && half.y() > 0.0)) {
                return std::nullopt;
            }
            return Box2d{half * -1.0, half}.transformed(pad.position().matrix()).boundingBox();
        }

        /// What a via or pad offers a connection on `layer`: its land, or,
        /// where that land is conditional, only its hole, so that no two
        /// conditional lands keep each other.
        Result<BRep2d> connectingCopper(const board::ViaItem& via, const CopperLayer& layer) {
            if (!spans(via, layer)) {
                return BRep2d{};
            }
            if (conditional(via, layer)) {
                return holeOf(via);
            }
            return copperOf(via, layer);
        }

        Result<BRep2d> connectingCopper(const board::PadItem& pad, const CopperLayer& layer) {
            if (!listsLayer(pad.layers, layer)) {
                return BRep2d{};
            }
            if (conditional(pad, layer)) {
                return holeOf(pad);
            }
            return copperOf(pad, layer);
        }

        template <class T>
        Result<BRep2d> connectingCopper(const T& value, const CopperLayer& layer) {
            return copperOf(value, layer);
        }

        // Whether a via or pad offers only its hole on `layer` and the hole,
        // moved into the board's frame, cannot reach `box`: told from the
        // hole's box, without drawing the hole.

        bool holeMisses(const board::ViaItem& via, const CopperLayer& layer, const Box2d& box) {
            if (!spans(via, layer) || !conditional(via, layer)) {
                return false;
            }
            const auto hole = holeBox(via);
            return !hole || !meet(*hole, box);
        }

        /// `matrix` places the pad's footprint.
        bool holeMisses(const board::PadItem& pad, const CopperLayer& layer, const Matrix3x3d& matrix, const Box2d& box) {
            if (!listsLayer(pad.layers, layer) || !conditional(pad, layer)) {
                return false;
            }
            const auto hole = holeBox(pad);
            return !hole || !meet(hole->transformed(matrix).boundingBox(), box);
        }

        template <class T>
        bool holeMisses(const T&, const CopperLayer&, const Box2d&) {
            return false;
        }

        /// The name of a net, "" for the unconnected net or none.
        std::string_view netName(const std::optional<NetName>& net) {
            return net ? std::string_view{net->name} : std::string_view{};
        }

        template <class T>
        concept Track = std::is_same_v<T, board::SegmentItem> || std::is_same_v<T, board::TrackArcItem> || std::is_same_v<T, board::ViaItem>;

        /// The smallest box holding `a` and `b`.
        Box2d around(const Box2d& a, const Box2d& b) {
            return {
                {std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                {std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
        }

        /// A box that overlaps every other, for copper that cannot be bounded.
        Box2d anywhere() {
            const double nan = std::numeric_limits<double>::quiet_NaN();
            return {{nan, nan}, {nan, nan}};
        }

        /// The box around `shape`, or none when it is empty.
        std::optional<Box2d> boxOf(const BRep2d& shape) {
            return shape.loops.empty() ? std::nullopt : std::optional{shape.boundingBox()};
        }

        // A box, in the item's parent's frame, around the copper a track,
        // routed arc, via or pad offers a connection on any copper layer
        // (see connectingCopper()).

        Box2d connectingBox(const board::SegmentItem& segment, const Environment& environment) {
            return segment.boundingBox(environment).value_or(anywhere());
        }

        Box2d connectingBox(const board::TrackArcItem& track, const Environment& environment) {
            return track.boundingBox(environment).value_or(anywhere());
        }

        Box2d connectingBox(const board::ViaItem& via, const Environment& environment) {
            const Box2d box = via.boundingBox(environment).value_or(anywhere());
            const auto hole = holeBox(via);
            return hole ? around(box, *hole) : box;
        }

        /// The pad's box, which covers each outline of its padstack, with
        /// its hole's; and since curved primitives' strokes are drawn only
        /// close to the true curves, each custom outline's copper as drawn.
        Box2d connectingBox(const board::PadItem& pad, const Environment& environment) {
            const auto bounded = pad.boundingBox(environment);
            if (!bounded) {
                return anywhere();
            }
            Box2d box = *bounded;
            const auto add = [&](const std::optional<Box2d>& more) {
                if (more) {
                    box = around(box, *more);
                }
            };
            add(holeBox(pad));
            const detail::PadOutline own = detail::padOutline(pad);
            const auto addCustom = [&](const detail::PadOutline& outline) {
                if (outline.shape == board::PadShape::Custom) {
                    add(boxOf(placed(padOutlineCopper(outline), pad.position().matrix())));
                }
            };
            addCustom(own);
            if (pad.padstack) {
                for (const auto& record : pad.padstack->layers) {
                    addCustom(detail::layerOutline(record, own));
                }
            }
            return box;
        }

    }  // namespace

    /// The board's tracks, routed arcs, vias and footprint pads, by net, each
    /// with a box around the copper it offers a connection on any copper
    /// layer, so that layer removal tests a land only against the copper
    /// near it.
    struct detail::CopperIndex {
        /// A top-level item, or the child of a footprint.
        struct Part {
            std::size_t item;
            std::optional<std::size_t> child;
        };

        /// The parts on one net, and a tree of their boxes, by index.
        struct Net {
            std::vector<Part> parts;
            geo::BoxTree2d boxes;
        };

        /// By name, "" for the unconnected net.
        std::map<std::string, Net, std::less<>> nets;
    };

    namespace {

        std::shared_ptr<const detail::CopperIndex> copperIndex(std::span<const board::Item> items, const Environment& environment) {
            struct Gathered {
                std::vector<detail::CopperIndex::Part> parts;
                std::vector<Box2d> boxes;
            };

            std::map<std::string, Gathered, std::less<>> nets;
            const auto add = [&](const std::optional<NetName>& net, detail::CopperIndex::Part part, const Box2d& box) {
                auto found = nets.find(netName(net));
                if (found == nets.end()) {
                    found = nets.try_emplace(std::string{netName(net)}).first;
                }
                found->second.parts.push_back(part);
                found->second.boxes.push_back(box);
            };
            for (std::size_t i = 0; i < items.size(); ++i) {
                kicad::visit(
                    [&](const auto& value) {
                        using T = std::decay_t<decltype(value)>;
                        if constexpr (Track<T>) {
                            add(value.net, {i, std::nullopt}, connectingBox(value, environment));
                        } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                            const Matrix3x3d matrix = value.transform().matrix();
                            for (std::size_t k = 0; k < value.footprint.items.size(); ++k) {
                                if (const auto* pad = kicad::getIf<board::PadItem>(&value.footprint.items[k])) {
                                    add(pad->net, {i, k}, connectingBox(*pad, environment).transformed(matrix).boundingBox());
                                }
                            }
                        }
                    },
                    items[i]);
            }
            auto out = std::make_shared<detail::CopperIndex>();
            for (auto& [name, net] : nets) {
                out->nets.try_emplace(name, detail::CopperIndex::Net{std::move(net.parts), geo::BoxTree2d{net.boxes}});
            }
            return out;
        }

        /// Whether a track, routed arc, via or pad of `index`, other than the
        /// land's own item and on its net (the unconnected net counting as
        /// one), shares some area with `land` on `layer`.  `self` is the
        /// top-level item the land belongs to, and `child` its index in a
        /// footprint.
        bool connected(const BRep2d& land, const std::optional<NetName>& net, std::span<const board::Item> items, const detail::CopperIndex& index,
                       const board::Item& self, std::optional<std::size_t> child, const CopperLayer& layer) {
            const auto found = index.nets.find(netName(net));
            if (found == index.nets.end() || land.loops.empty()) {
                return false;
            }
            const Box2d box = land.boundingBox();
            const auto touches = [&](const Result<BRep2d>& shape) {
                return shape && overlap(land, box, *shape);
            };
            const auto& parts = found->second.parts;
            // Only copper whose box meets the land's can share area with it;
            // a nanometre more allows for rounding.
            const Box2d near{box.min() - 1e-6, box.max() + 1e-6};
            return found->second.boxes.anyOverlapping(near, [&](std::size_t k) {
                const auto& part = parts[k];
                const board::Item& item = items[part.item];
                const bool same = &item == &self || item == self;
                return kicad::visit(
                    [&](const auto& value) {
                        using T = std::decay_t<decltype(value)>;
                        if constexpr (Track<T>) {
                            return !same && !holeMisses(value, layer, near) && touches(connectingCopper(value, layer));
                        } else if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                            if (same && child == part.child) {
                                return false;
                            }
                            const Matrix3x3d matrix = value.transform().matrix();
                            const auto& pad = kicad::get<board::PadItem>(value.footprint.items[*part.child]);
                            return !holeMisses(pad, layer, matrix, near) &&
                                   touches(connectingCopper(pad, layer).transform([&](BRep2d s) { return placed(std::move(s), matrix); }));
                        } else {
                            return false;
                        }
                    },
                    item);
            });
        }

    }  // namespace

std::string detail::dimensionValue(const board::DimensionFormat& format, double measured) {
        const double nanometres = std::round(measured * 1e6);
        const std::int64_t units = format.units.value_or(3);
        double value = nanometres / 1e6;
        std::string unitName = "mm";
        int setIndex = 2;
        if (units == 0) {
            value = nanometres / 25.4e6;
            unitName = "in";
            setIndex = 0;
        } else if (units == 1) {
            value = nanometres / 25400.0;
            unitName = "mils";
            setIndex = 1;
        }
        // Codes 6 to 9 are digits by unit: inches, mils, millimetres.
        static constexpr int unitDigits[4][3] = {{2, 0, 1}, {3, 1, 2}, {4, 2, 3}, {5, 3, 4}};
        const std::int64_t precision = std::clamp<std::int64_t>(format.precision.value_or(4), 0, 9);
        const int digits = precision <= 5 ? static_cast<int>(precision) : unitDigits[precision - 6][setIndex];
        std::string number;
        if (format.overrideValue) {
            number = *format.overrideValue;
        } else {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.*f", digits, value);
            number = buffer;
            if (number == "-0" || (number.starts_with("-") && std::strtod(number.c_str(), nullptr) == 0.0)) {
                number.erase(0, 1);
            }
            if (format.suppressZeroes.value_or(false) && number.find('.') != std::string::npos) {
                while (number.ends_with('0')) {
                    number.pop_back();
                }
                if (number.ends_with('.')) {
                    number.pop_back();
                }
            }
        }
        const std::int64_t unitsFormat = format.unitsFormat.value_or(0);
        if (unitsFormat == 1) {
            number += " " + unitName;
        } else if (unitsFormat == 2) {
            number += " (" + unitName + ")";
        }
        return format.prefix.value_or("") + number + format.suffix.value_or("");
    }

    double detail::textPen(const kicad::Text& text) {
        const auto& font = text.font;
        const double width = std::abs(font.width.value_or(font.height.value_or(0.0)));
        const double height = std::abs(font.height.value_or(font.width.value_or(0.0)));
        double pen = 0.0;
        if (font.thickness && *font.thickness > 1e-6) {
            pen = *font.thickness;
        } else {
            pen = std::round(width / (font.bold.value_or(false) ? 5.0 : 8.0) * 1e6) / 1e6;
        }
        return std::min(pen, std::min(width, height) / 4.0);
    }

    Result<std::optional<BRep2d>> detail::barcodeText(const board::BarcodeItem& b, const Environment& environment) {
        const std::string content = b.text.value_or("");
        const double height = std::max(b.textHeight.value_or(0.0), 0.0);
        if (b.hide.value_or(false) || content.empty() || !(height > 0.0)) {
            return std::optional<BRep2d>{};
        }
        kicad::Text text;
        text.text = content;
        text.font.height = height;
        text.font.width = height;
        text.font.thickness = std::round(height / 8.0 * 1e6) / 1e6;  // to the nearest nanometre
        auto glyphs = text.brep(environment.fontPaths, environment.useSystemFonts);
        if (!glyphs) {
            return std::unexpected(glyphs.error());
        }
        BRep2d drawn = glyphs->simplified();
        if (drawn.loops.empty()) {
            return std::optional<BRep2d>{};
        }
        const Box2d box = drawn.boundingBox();
        const double top = b.size.y() / 2.0 + 1.0;
        drawn.transform(geo::translationMatrix(Vector2d{-(box.min().x() + box.max().x()) / 2.0, top - box.min().y()}));
        return std::optional<BRep2d>{std::move(drawn)};
    }

    Result<std::vector<board::CopperShape>> Board::copperShapes(const board::Item& item, const std::string& layer, const Environment& environment) const {
        const std::vector<std::string> stack = copperLayers(layers());
        if (std::ranges::find(stack, layer) == stack.end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "\"" + layer + "\" is not a copper layer of the board"});
        }
        const CopperLayer on{layer, stack, environment};
        std::vector<board::CopperShape> out;
        // Adds `value`'s copper, moved by `matrix`, as the part `child`.
        const auto add = [&](const auto& value, std::optional<std::size_t> child, const Matrix3x3d* matrix) -> Result<void> {
            auto shape = copperOf(value, on);
            if (!shape) {
                return std::unexpected(shape.error());
            }
            if (shape->loops.empty()) {
                return {};
            }
            BRep2d onBoard = matrix ? placed(std::move(*shape), *matrix) : std::move(*shape);
            if (removable(value, on)) {
                // No item's box depends on the environment, so the index is
                // kept until the content changes.
                const auto& index = _copperIndex.get(revision(), [&] { return copperIndex(items(), environment); });
                if (!connected(onBoard, netOf(value), items(), *index, item, child, on)) {
                    return {};
                }
            }
            out.push_back({child, netOf(value), std::move(onBoard)});
            return {};
        };
        Result<void> added;
        kicad::visit(
            [&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, board::FootprintInstanceItem>) {
                    const Matrix3x3d matrix = value.transform().matrix();
                    for (std::size_t i = 0; i < value.footprint.items.size() && added; ++i) {
                        kicad::visit([&](const auto& child) { added = add(child, i, &matrix); }, value.footprint.items[i]);
                    }
                } else {
                    added = add(value, std::nullopt, nullptr);
                }
            },
            item);
        if (!added) {
            return std::unexpected(added.error());
        }
        return out;
    }

    Result<geo::BRep2d> Board::copperShape(const board::Item& item, const std::string& layer, const Environment& environment) const {
        return copperShapes(item, layer, environment).transform([](std::vector<board::CopperShape> parts) {
            std::vector<BRep2d> shapes;
            shapes.reserve(parts.size());
            for (auto& part : parts) {
                shapes.push_back(std::move(part.shape));
            }
            return joined(std::move(shapes));
        });
    }

}  // namespace kicad
