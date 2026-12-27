/// @file
/// S-expression tree -> Board, with validation.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Board.hpp"
#include "Detail/DocumentAccess.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Layers.hpp"
#include "Detail/QiCadMetadata.hpp"
#include "Detail/Reader.hpp"
#include "Detail/SExpressionBind.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/Unrecognized.hpp"
#include "Detail/ZoneCurves.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/BoardMetadata.hpp"
#include "QiCad/Board/ConstraintItem.hpp"
#include "QiCad/Board/DimensionItem.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/GeneratedItem.hpp"
#include "QiCad/Board/GridItem.hpp"
#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ReferencePointItem.hpp"
#include "QiCad/Board/Setup.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/StackupTableItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TargetItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Nets.hpp"

namespace qicad::detail::pcb {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;
    using namespace qicad::detail::sx;

    namespace {

        // --- shared forms --------------------------------------------------------------

        std::optional<NetName> netName(Ctx& c, const List& l, const std::string& path) {
            if (c.version < board::versions::nameNetReferences) {
                // The upgrade pass has replaced every valid legacy reference with a
                // quoted name, and reported any it could not resolve.
                if (l.args.size() != 1 || !l.args[0].isAtom() || !l.args[0].atom().quoted) {
                    return std::nullopt;
                }
            }
            if (!arity(c, l, path, 1, 1)) {
                return std::nullopt;
            }
            return NetName{l.args[0].atom().value};
        }

        std::optional<board::Fill> fill(Ctx& c, const List& l, const std::string& path) {
            board::Fill f;
            std::size_t first = 0;
            if (!l.args.empty() && l.args[0].isAtom()) {
                f.type = keyword<board::FillType>(c, l.args[0], path,
                                                  {{"yes", board::FillType::Solid},
                                                   {"no", board::FillType::None},
                                                   {"hatch", board::FillType::Hatch},
                                                   {"reverse_hatch", board::FillType::ReverseHatch},
                                                   {"cross_hatch", board::FillType::CrossHatch}});
                if (!f.type) {
                    return std::nullopt;
                }
                first = 1;
            }
            Members m(c, l, path);
            m.run(first, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        /// Register the members shared by footprint text and properties.
        void textMembers(Ctx& c, Members& m, board::TextAttributes& t) {
            m.on("layer", [&c, &t](const List& v, const std::string& at) {
                std::optional<std::string> name;
                if (v.args.size() == 2 && v.args[1].isAtom() && !v.args[1].atom().quoted && v.args[1].atom().value == "knockout") {
                    name = string(c, v.args[0], at);
                    t.knockout = true;
                } else {
                    name = singleString(c, v, at);
                }
                if (name) {
                    t.layer = std::move(*name);
                }
                return name.has_value();
            });
            m.on("effects", [&c, &t](const List& l, const std::string& p) { return effects(c, l, p, t.text, t.effectsExtra); });
            m.uuid(t.uuid);
            m.boolean("hide", t.text.hidden, /*legacy=*/true);
            // Text `locked` and `unlocked` never had a presence-only form.
            m.boolean("locked", t.locked, /*legacy=*/false);
            m.boolean("unlocked", t.unlocked, /*legacy=*/false);
        }

        /// `(zone_connect N)`: -1 inherited, 0 none, 1 thermal, 2 solid, 3
        /// through-hole-only thermal.  Another integer is refused (and kept
        /// verbatim in lenient mode).
        void zoneConnection(Ctx& c, Members& m, std::optional<std::int64_t>& out) {
            m.on("zone_connect", [&c, &out](const List& l, const std::string& path) {
                const auto v = singleInteger(c, l, path);
                if (!v) {
                    return false;
                }
                if (*v < -1 || *v > 3) {
                    c.pc.report(ErrorCode::OutOfRange, where(path, l.position),
                                "zone_connect " + std::to_string(*v) +
                                    " is not -1 (inherited), 0 (none), 1 (thermal), 2 (solid) or 3 (through-hole-only "
                                    "thermal)");
                    return false;
                }
                out = v;
                return true;
            });
        }

        /// A member given under its legacy and its current spelling: the later one
        /// in the file is used.  Values that decode differently are reported.
        template <class T>
        void settleSpellings(Ctx& c, const List& l, const std::string& path, std::string_view legacy, std::string_view current,
                             const std::optional<T>& legacyValue, const std::optional<T>& currentValue, std::optional<T>& out, bool agree) {
            if (!legacyValue || !currentValue) {
                out = legacyValue ? legacyValue : currentValue;
                return;
            }
            const bool legacyLater = *childIndex(l, legacy) > *childIndex(l, current);
            out = legacyLater ? legacyValue : currentValue;
            if (!agree) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path, l.position),
                            std::string(legacy) + " is the legacy spelling of " + std::string(current) +
                                "; both are given with different values (the later one is used)");
            }
        }

        /// Older text records carry `hide` inside `effects`; current ones as a
        /// sibling.  Move it to the sibling member.  When both are given the later
        /// one in the file wins, and contradictory values are reported.
        void settleEffectsHide(Ctx& c, board::TextAttributes& t, const List& l, const std::string& path) {
            std::optional<std::size_t> sibling;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                if ((n.isAtom() && !n.atom().quoted && n.atom().value == "hide") || (n.isList() && n.list().head == "hide")) {
                    sibling = i;
                }
            }
            const auto effectsIndex = childIndex(l, "effects");
            Extra& extra = t.effectsExtra;
            for (std::size_t i = 0; i < extra.size(); ++i) {
                const Node n = nodeOf(extra[i]);
                std::optional<bool> hide;
                if (n.isAtom() && !n.atom().quoted && n.atom().value == "hide") {
                    hide = true;
                } else if (n.isList() && n.list().head == "hide") {
                    hide = boolean(c, n.list(), path + "/effects/hide", /*legacy=*/true);
                    if (!hide) {
                        continue;  // reported; kept verbatim
                    }
                } else {
                    continue;
                }
                if (!t.text.hidden || !sibling) {
                    t.text.hidden = hide;
                } else if (*t.text.hidden != *hide) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(path, l.position),
                                "hide is given beside the text and inside effects with different values (the later one is "
                                "used)");
                    if (effectsIndex && *effectsIndex > *sibling) {
                        t.text.hidden = hide;
                    }
                }
                extra.erase(extra.begin() + static_cast<std::ptrdiff_t>(i--));
            }
        }

        /// Binds `node` with `bind`; on failure (lenient mode) keeps it verbatim.
        template <class Item, class T, class F>
        void bindItem(Ctx& c, std::vector<Item>& items, const Node& node, F&& bind) {
            std::optional<T> value = bind();
            if (value) {
                items.emplace_back(std::move(*value));
            } else if (!c.pc.failed()) {
                items.push_back(keptAs<Item>(node));
            }
        }

        // --- graphics ------------------------------------------------------------------

        /// The kind of a graphic record, by its name after the `gr_` or `fp_` prefix.
        enum class GraphicKind {
            Line,
            Rectangle,
            Circle,
            Arc,
            Polygon,
            Curve,
            Ellipse,
            EllipseArc
        };

        std::optional<GraphicKind> graphicShape(std::string_view head, std::string_view prefix) {
            if (!head.starts_with(prefix)) {
                return std::nullopt;
            }
            const std::string_view kind = head.substr(prefix.size());
            if (kind == "line")
                return GraphicKind::Line;
            if (kind == "rect")
                return GraphicKind::Rectangle;
            if (kind == "circle")
                return GraphicKind::Circle;
            if (kind == "arc")
                return GraphicKind::Arc;
            if (kind == "poly")
                return GraphicKind::Polygon;
            if (kind == "curve")
                return GraphicKind::Curve;
            if (kind == "ellipse")
                return GraphicKind::Ellipse;
            if (kind == "ellipse_arc")
                return GraphicKind::EllipseArc;
            return std::nullopt;
        }

        /// `primitive`: a custom pad's primitive, whose line width is a direct
        /// `(width W)` (held as the stroke's width) unless it has a stroke.
        /// `(layer NAME)`, or `(layers COPPER MASK)` for outer copper showing through the mask of its side,
        /// and its `(solder_mask_margin LENGTH)`.  Any other `layers` is refused: inner copper names no
        /// mask, and one side's copper shows through no other side's.
        template <class T>
        void layerMembers(Ctx& c, Members& m, T& item) {
            m.string("layer", item.layer());
            m.on("layers", [&c, &item](const List& v, const std::string& at) {
                const auto names = stringList(c, v, at);
                if (!names) {
                    return false;
                }
                if (names->size() != 2 || ((*names)[0] != "F.Cu" && (*names)[0] != "B.Cu") || (*names)[1] != (*names)[0].substr(0, 2) + "Mask") {
                    c.pc.report(ErrorCode::InvalidValue, where(at, v.position), "only outer copper and its own side's mask can be listed together, as (layers \"F.Cu\" \"F.Mask\")");
                    return false;
                }
                item.layer() = (*names)[0];
                item.maskLayer = (*names)[1];
                return true;
            });
            m.number("solder_mask_margin", item.solderMaskMargin);
        }

        std::optional<board::ShapeItem> graphic(Ctx& c, const List& l, const std::string& path, GraphicKind shape, bool primitive = false) {
            board::ShapeItem g;
            Members m(c, l, path);
            std::optional<Point2d> start;
            std::optional<Point2d> mid;
            std::optional<Point2d> end;
            std::optional<Point2d> center;
            std::optional<double> radius;
            std::vector<PathElement> pts;
            std::optional<double> majorRadius;
            std::optional<double> minorRadius;
            std::optional<Angled> rotationAngle;
            std::optional<Angled> startAngle;
            std::optional<Angled> endAngle;
            std::optional<double> width;
            if (primitive && !childIndex(l, "stroke")) {
                m.number("width", width);
            }
            const auto pointMember = [&](std::string name, std::optional<Point2d>& out) {
                m.on(std::move(name), [&c, &out](const List& p, const std::string& at) {
                    out = point(c, p, at);
                    return out.has_value();
                });
            };
            pointMember("start", start);
            pointMember("mid", mid);
            pointMember("end", end);
            pointMember("center", center);
            m.number("radius", radius);
            m.on("pts", [&](const List& p, const std::string& at) { return assign(pts, points(c, p, at)); });
            m.number("major_radius", majorRadius);
            m.number("minor_radius", minorRadius);
            m.angle("rotation_angle", rotationAngle);
            m.angle("start_angle", startAngle);
            m.angle("end_angle", endAngle);
            layerMembers(c, m, g);
            m.on("stroke", [&](const List& s, const std::string& at) {
                g.stroke = stroke(c, s, at);
                return g.stroke.has_value();
            });
            m.on("fill", [&](const List& f, const std::string& at) {
                g.fill = fill(c, f, at);
                return g.fill.has_value();
            });
            m.on("start_shape", [&](const List& v, const std::string& at) {
                g.startShape = lineEnding(c, v, at);
                return g.startShape.has_value();
            });
            m.on("end_shape", [&](const List& v, const std::string& at) {
                g.endShape = lineEnding(c, v, at);
                return g.endShape.has_value();
            });
            m.on("net", [&](const List& n, const std::string& at) {
                g.net = netName(c, n, at);
                return g.net.has_value();
            });
            m.uuid(g.uuid());
            m.boolean("locked", g.locked(), /*legacy=*/true);
            m.run(0, g.extra);
            if (width) {
                g.stroke = Stroke{.width = width, .type = {}, .color = {}, .extra = {}};
            }

            switch (shape) {
                case GraphicKind::Line:
                case GraphicKind::Rectangle:
                    m.require("start");
                    m.require("end");
                    break;
                case GraphicKind::Circle:
                    m.require("center");
                    m.require("end");
                    break;
                case GraphicKind::Arc:
                    m.require("start");
                    m.require("mid");
                    m.require("end");
                    break;
                case GraphicKind::Polygon:
                    m.require("pts");
                    break;
                case GraphicKind::Curve:
                    m.require("pts");
                    if (!pts.empty() && std::ranges::count_if(pts, [](const PathElement& e) { return qicad::holdsAlternative<Point2d>(e); }) != 4) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position),
                                    "a curve's pts must hold exactly four xy points (start, two controls, end)");
                        m.invalidate();
                    }
                    break;
                case GraphicKind::EllipseArc:
                    m.require("start_angle");
                    m.require("end_angle");
                    [[fallthrough]];
                case GraphicKind::Ellipse:
                    m.require("center");
                    m.require("major_radius");
                    m.require("minor_radius");
                    m.require("rotation_angle");
                    break;
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            switch (shape) {
                case GraphicKind::Line:
                    g.shape = geo::Line2d{*start, *end};
                    break;
                case GraphicKind::Rectangle:
                    if (radius) {
                        g.shape = geo::RoundBox2d{{*start, *end}, *radius};
                    } else {
                        g.shape = geo::Box2d{*start, *end};
                    }
                    break;
                case GraphicKind::Circle:
                {
                    // Placed at its centre and turned toward its end, so that
                    // the end is where its outline starts, on the local x axis.
                    const Vector2d toEnd = *end - *center;
                    g.setPosition(geo::RigidTransform(*center, geo::Angled::degrees(std::atan2(-toEnd.y(), toEnd.x()) * 180.0 / std::numbers::pi)));
                    g.shape = geo::Circle2d{{}, toEnd.magnitude()};
                }
                    break;
                case GraphicKind::Arc: {
                    // Three points on a line are a segment between the first and last.
                    if (const auto arc = detail::arcThrough(*start, *mid, *end)) {
                        g.shape = *arc;
                    } else {
                        g.shape = geo::Line2d{*start, *end};
                    }
                    break;
                }
                case GraphicKind::Polygon:
                    g.shape = geo::BRep2d{{detail::pathLoop(pts)}};
                    break;
                case GraphicKind::Curve: {
                    std::vector<Point2d> controls;
                    for (const auto& element : pts) {
                        if (const auto* p = qicad::getIf<Point2d>(&element)) {
                            controls.push_back(*p);
                        }
                    }
                    g.shape = geo::Bezier2d{controls[0], controls[1], controls[2], controls[3]};
                    break;
                }
                case GraphicKind::Ellipse:
                    g.shape = geo::Ellipse2d{*center, Vector2d{*majorRadius, *minorRadius}, *rotationAngle};
                    break;
                case GraphicKind::EllipseArc:
                    g.shape = geo::EllipseArc2d{*center, Vector2d{*majorRadius, *minorRadius}, *rotationAngle, *startAngle, *endAngle - *startAngle};
                    break;
            }
            return g;
        }

        // --- pads ----------------------------------------------------------------------

        std::optional<board::Drill> drill(Ctx& c, const List& l, const std::string& path) {
            board::Drill d;
            std::size_t first = 0;
            // Leading values: DIAMETER, or oval WIDTH HEIGHT.
            if (!l.args.empty() && l.args[0].isAtom() && !l.args[0].atom().quoted && l.args[0].atom().value == "oval") {
                d.oval = true;
                if (l.args.size() < 3 || !l.args[1].isAtom() || !l.args[2].isAtom()) {
                    c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "(drill oval ...) requires a width and a height");
                    return std::nullopt;
                }
                d.width = number(c, l.args[1], path);
                d.height = number(c, l.args[2], path);
                if (!d.width || !d.height) {
                    return std::nullopt;
                }
                first = 3;
            } else if (!l.args.empty() && l.args[0].isAtom()) {
                d.diameter = number(c, l.args[0], path);
                if (!d.diameter) {
                    return std::nullopt;
                }
                first = 1;
            }
            Members m(c, l, path);
            m.on("offset", [&](const List& o, const std::string& at) {
                d.offset = point(c, o, at);
                return d.offset.has_value();
            });
            m.run(first, d.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return d;
        }

        std::optional<board::ChamferCorners> chamfer(Ctx& c, const List& l, const std::string& path) {
            if (!arity(c, l, path, 0, l.args.size())) {
                return std::nullopt;
            }
            board::ChamferCorners corners;
            for (const auto& a : l.args) {
                const std::string& v = a.atom().value;
                if (v == "top_left") {
                    corners.topLeft = true;
                } else if (v == "top_right") {
                    corners.topRight = true;
                } else if (v == "bottom_left") {
                    corners.bottomLeft = true;
                } else if (v == "bottom_right") {
                    corners.bottomRight = true;
                } else {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()),
                                "\"" + v +
                                    "\" is not a chamfer corner (expected top_left, top_right, bottom_left or "
                                    "bottom_right)");
                    return std::nullopt;
                }
            }
            return corners;
        }

        /// `(backdrill (size D) (layers START END))` / `(tertiary_drill ...)`.
        std::optional<board::LayerSpanDrill> layerSpanDrill(Ctx& c, const List& l, const std::string& path) {
            board::LayerSpanDrill d;
            Members m(c, l, path);
            m.number("size", d.size);
            m.on("layers", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 2, 2)) {
                    return false;
                }
                d.startLayer = v.args[0].atom().value;
                d.endLayer = v.args[1].atom().value;
                return true;
            });
            m.run(0, d.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return d;
        }

        /// `(front_post_machining KIND [(size L)] [(depth L)] [(angle DEGREES)])`: the cone's whole angle.
        std::optional<board::PostMachining> postMachining(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "counterbore or countersink")) {
                return std::nullopt;
            }
            board::PostMachining p;
            const auto kind = keyword<board::PostMachiningKind>(
                c, l.args[0], path, {{"counterbore", board::PostMachiningKind::Counterbore}, {"countersink", board::PostMachiningKind::Countersink}});
            if (!kind) {
                return std::nullopt;
            }
            p.kind = *kind;
            Members m(c, l, path);
            m.number("size", p.size);
            m.number("depth", p.depth);
            m.angle("angle", p.angle);
            m.run(1, p.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        std::optional<board::PadShape> padShape(Ctx& c, const Node& n, const std::string& path) {
            return keyword<board::PadShape>(c, n, path,
                                            {{"circle", board::PadShape::Circle},
                                             {"rect", board::PadShape::Rectangle},
                                             {"oval", board::PadShape::Oval},
                                             {"trapezoid", board::PadShape::Trapezoid},
                                             {"roundrect", board::PadShape::RoundRectangle},
                                             {"custom", board::PadShape::Custom}});
        }

        void pointMember(Ctx& c, Members& m, std::string name, std::optional<Point2d>& out);

        /// `(gr_vector (start X1 Y1) (end X2 Y2))`: a thermal spoke's centre line.
        /// Graphic decoration on it, repeated or not, changes nothing, so is
        /// read and dropped.
        std::optional<board::PadThermalVector> padThermalVector(Ctx& c, const List& l, const std::string& path) {
            if (c.version < board::versions::padThermalVectors) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                            "gr_vector begins at format " + std::to_string(board::versions::padThermalVectors) + "; this content is of format " +
                                std::to_string(c.version));
                return std::nullopt;
            }
            board::PadThermalVector v;
            Members m(c, l, path);
            std::optional<Point2d> start;
            std::optional<Point2d> end;
            pointMember(c, m, "start", start);
            pointMember(c, m, "end", end);
            for (const char* decoration : {"width", "stroke", "layer", "layers", "locked", "uuid", "tstamp", "fill", "net"}) {
                m.on(decoration, [](const List&, const std::string&) { return true; }, /*repeatable=*/true);
            }
            m.onAtom("locked", [] {});
            m.run(0, v.extra);
            m.require("start");
            m.require("end");
            if (!m.valid()) {
                return std::nullopt;
            }
            v.start = *start;
            v.end = *end;
            return v;
        }

        /// `(primitives (gr_SHAPE ...) ...)`: the graphics of a custom pad.
        std::optional<std::vector<board::PadPrimitive>> padPrimitives(Ctx& c, const List& l, const std::string& path) {
            std::vector<board::PadPrimitive> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return std::nullopt;
                }
                if (n.isList() && n.list().head == "gr_vector") {
                    const std::string at = path + "/gr_vector[" + std::to_string(index++) + "]";
                    bindItem<board::PadPrimitive, board::PadThermalVector>(c, out, n, [&] { return padThermalVector(c, n.list(), at); });
                    continue;
                }
                const auto shape = n.isList() ? graphicShape(n.list().head, "gr_") : std::nullopt;
                if (!shape) {
                    out.push_back(keptAs<board::PadPrimitive>(n));  // comments and other records, kept
                    continue;
                }
                const std::string at = path + "/" + n.list().head + "[" + std::to_string(index++) + "]";
                bindItem<board::PadPrimitive, board::ShapeItem>(c, out, n, [&] { return graphic(c, n.list(), at, *shape, /*primitive=*/true); });
            }
            return out;
        }

        /// `(layer NAME MEMBER...)` in a padstack.
        std::optional<board::PadstackLayer> padstackLayer(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a layer name")) {
                return std::nullopt;
            }
            board::PadstackLayer p;
            p.name = l.args[0].atom().value;
            Members m(c, l, path);
            m.on("shape", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                p.shape = padShape(c, v.args[0], at);
                return p.shape.has_value();
            });
            m.on("size", [&](const List& v, const std::string& at) {
                const auto size = point(c, v, at);
                if (size) {
                    p.size = Vector2d{size->x(), size->y()};
                }
                return size.has_value();
            });
            m.on("offset", [&](const List& v, const std::string& at) {
                p.offset = point(c, v, at);
                return p.offset.has_value();
            });
            m.on("rect_delta", [&](const List& v, const std::string& at) {
                p.rectangleDelta = point(c, v, at);
                return p.rectangleDelta.has_value();
            });
            m.number("roundrect_rratio", p.roundrectRratio);
            m.number("chamfer_ratio", p.chamferRatio);
            m.on("chamfer", [&](const List& v, const std::string& at) {
                p.chamfer = chamfer(c, v, at);
                return p.chamfer.has_value();
            });
            m.number("thermal_bridge_width", p.thermalBridgeWidth);
            m.angle("thermal_bridge_angle", p.thermalBridgeAngle);
            m.number("thermal_gap", p.thermalGap);
            zoneConnection(c, m, p.zoneConnect);
            m.number("clearance", p.clearance);
            m.on("primitives", [&](const List& v, const std::string& at) { return assign(p.primitives, padPrimitives(c, v, at)); });
            m.run(1, p.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        std::optional<board::Padstack> padstack(Ctx& c, const List& l, const std::string& path) {
            board::Padstack p;
            Members m(c, l, path);
            m.on("mode", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                p.mode = keyword<board::PadstackMode>(c, v.args[0], at,
                                                      {{"normal", board::PadstackMode::Normal},
                                                       {"front_inner_back", board::PadstackMode::FrontInnerBack},
                                                       {"custom", board::PadstackMode::Custom}});
                return p.mode.has_value();
            });
            m.on(
                "layer",
                [&](const List& v, const std::string& at) {
                    auto layer = padstackLayer(c, v, at);
                    if (layer) {
                        p.layers.push_back(std::move(*layer));
                    }
                    return layer.has_value();
                },
                /*repeatable=*/true);
            m.run(0, p.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        std::optional<board::PadItem> pad(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a pad number") || !positional(c, l, path, 1, "a pad type") || !positional(c, l, path, 2, "a pad shape")) {
                return std::nullopt;
            }
            
            board::PadItem p;
            
            Members m(c, l, path);
            m.on("at", [&](const List& a, const std::string& at) {
                std::optional<geo::RigidTransform> position = placement(c, a, at);
                if (position.has_value()) {
                    p.setPosition(position.value());
                }
                return position.has_value();
            });
            
            p.number = l.args[0].atom().value;
            const auto type = keyword<board::PadType>(c, l.args[1], path,
                                                      {{"thru_hole", board::PadType::ThroughHole},
                                                       {"smd", board::PadType::Smd},
                                                       {"connect", board::PadType::Connect},
                                                       {"np_thru_hole", board::PadType::NonPlatedThroughHole},
                                                       {"non_component", board::PadType::NonComponent}});
            const auto shape = padShape(c, l.args[2], path);
            if (!type || !shape) {
                return std::nullopt;
            }
            p.type = *type;
            p.shape = *shape;

            m.on("size", [&](const List& s, const std::string& at) {
                const auto v = point(c, s, at);
                if (v) {
                    p.size = Vector2d{v->x(), v->y()};
                }
                return v.has_value();
            });
            m.on("drill", [&](const List& d, const std::string& at) {
                p.drill = drill(c, d, at);
                if (p.drill && p.type == board::PadType::NonComponent) {
                    // One has no hole, whatever its file says.
                    for (auto* size : {&p.drill->diameter, &p.drill->width, &p.drill->height}) {
                        if (*size) {
                            *size = 0.0;
                        }
                    }
                }
                return p.drill.has_value();
            });
            m.strings("layers", p.layers);
            m.on("net", [&](const List& n, const std::string& at) {
                p.net = netName(c, n, at);
                return p.net.has_value();
            });
            m.string("pinfunction", p.pinFunction);
            m.string("pintype", p.pinType);
            m.number("roundrect_rratio", p.roundrectRratio);
            m.number("chamfer_ratio", p.chamferRatio);
            m.on("chamfer", [&](const List& ch, const std::string& at) {
                p.chamfer = chamfer(c, ch, at);
                return p.chamfer.has_value();
            });
            m.on("rect_delta", [&](const List& v, const std::string& at) {
                p.rectangleDelta = point(c, v, at);
                return p.rectangleDelta.has_value();
            });
            m.number("die_length", p.dieLength);
            // A length before dieDelayTime, a time from it.
            m.number("die_delay", c.version < board::versions::dieDelayTime ? p._legacy.dieDelayLength : p.dieDelay);
            m.number("clearance", p.clearance);
            m.number("solder_mask_margin", p.solderMaskMargin);
            m.number("solder_paste_margin", p.solderPasteMargin);
            m.number("solder_paste_margin_ratio", p.solderPasteMarginRatio);
            zoneConnection(c, m, p.zoneConnect);
            m.strings("zone_layer_connections", p.zoneLayerConnections);
            std::optional<double> bridgeWidth;
            std::optional<double> legacyWidth;
            m.number("thermal_bridge_width", bridgeWidth);
            m.number("thermal_width", legacyWidth);  // legacy spelling of the same setting
            m.angle("thermal_bridge_angle", p.thermalBridgeAngle);
            m.number("thermal_gap", p.thermalGap);
            m.boolean("remove_unused_layers", p.removeUnusedLayers, /*legacy=*/true);
            m.boolean("keep_end_layers", p.keepEndLayers, /*legacy=*/true);
            const auto drillSpan = [&](std::string name, std::optional<board::LayerSpanDrill>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = layerSpanDrill(c, v, at);
                    return out.has_value();
                });
            };
            drillSpan("backdrill", p.backdrill);
            drillSpan("tertiary_drill", p.tertiaryDrill);
            const auto machining = [&](std::string name, std::optional<board::PostMachining>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = postMachining(c, v, at);
                    return out.has_value();
                });
            };
            machining("front_post_machining", p.frontPostMachining);
            machining("back_post_machining", p.backPostMachining);
            m.boolean("locked", p.locked(), /*legacy=*/true);
            m.uuid(p.uuid());
            m.on("property", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                p.property = keyword<board::PadProperty>(c, v.args[0], at,
                                                         {{"pad_prop_bga", board::PadProperty::Bga},
                                                          {"pad_prop_fiducial_glob", board::PadProperty::FiducialGlobal},
                                                          {"pad_prop_fiducial_loc", board::PadProperty::FiducialLocal},
                                                          {"pad_prop_testpoint", board::PadProperty::Testpoint},
                                                          {"pad_prop_heatsink", board::PadProperty::Heatsink},
                                                          {"pad_prop_castellated", board::PadProperty::Castellated},
                                                          {"pad_prop_mechanical", board::PadProperty::Mechanical},
                                                          {"pad_prop_pressfit", board::PadProperty::Pressfit}});
                return p.property.has_value();
            });
            customProperties(c, m, p.customProperties);
            m.on("sim_electrical_type", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                p.simulationElectricalType = keyword<board::PadSimulationType>(
                    c, v.args[0], at, {{"source", board::PadSimulationType::Source}, {"sink", board::PadSimulationType::Sink}});
                return p.simulationElectricalType.has_value();
            });
            m.on("primitives", [&](const List& v, const std::string& at) { return assign(p.primitives, padPrimitives(c, v, at)); });
            m.on("padstack", [&](const List& v, const std::string& at) {
                p.padstack = padstack(c, v, at);
                return p.padstack.has_value();
            });
            m.run(3, p.extra);
            if (m.valid()) {
                settleSpellings(c, l, path, "thermal_width", "thermal_bridge_width", legacyWidth, bridgeWidth, p.thermalBridgeWidth,
                                legacyWidth == bridgeWidth);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        // --- zones ---------------------------------------------------------------------

        /// A zone keyword, which is never quoted: a quoted atom is a string.
        template <class E>
        std::optional<E> zoneKeyword(Ctx& c, const Node& n, const std::string& path, std::initializer_list<std::pair<std::string_view, E>> choices) {
            if (n.isAtom() && n.atom().quoted) {
                c.pc.report(ErrorCode::InvalidValue, where(path, n.position()), "\"" + n.atom().value + "\" is quoted, so it is a string, not a keyword");
                return std::nullopt;
            }
            return keyword<E>(c, n, path, choices);
        }

        void pointMember(Ctx& c, Members& m, std::string name, std::optional<Point2d>& out);

        /// `(name LENGTH)`: a length that must not be negative, or, when
        /// `positive`, must be greater than zero.
        void length(Ctx& c, Members& m, std::string name, std::optional<double>& out, bool positive = false) {
            m.on(std::move(name), [&c, &out, positive](const List& l, const std::string& path) {
                const auto v = singleNumber(c, l, path);
                if (!v) {
                    return false;
                }
                if (positive ? *v <= 0.0 : *v < 0.0) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                                "(" + l.head + " ...) must be " + (positive ? "positive" : "non-negative"));
                    return false;
                }
                out = v;
                return true;
            });
        }

        std::optional<board::ZoneConnectPads> connectPads(Ctx& c, const List& l, const std::string& path) {
            board::ZoneConnectPads cp;
            std::size_t first = 0;
            if (!l.args.empty() && l.args[0].isAtom()) {
                const auto mode = zoneKeyword<board::PadConnection>(
                    c, l.args[0], path,
                    {{"yes", board::PadConnection::Yes}, {"no", board::PadConnection::No}, {"thru_hole_only", board::PadConnection::ThroughHoleOnly}});
                if (!mode) {
                    return std::nullopt;
                }
                cp.mode = *mode;
                first = 1;
            }
            Members m(c, l, path);
            length(c, m, "clearance", cp.clearance);
            m.run(first, cp.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return cp;
        }

        /// Thieving fill cannot be read from content of a format before it.
        bool thievingAllowed(Ctx& c, const List& l, const std::string& path) {
            if (c.version >= board::versions::copperThieving) {
                return true;
            }
            c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                        "thieving fill begins at format " + std::to_string(board::versions::copperThieving) + "; this content is of format " +
                            std::to_string(c.version));
            return false;
        }

        std::optional<board::ZoneThieving> thieving(Ctx& c, const List& l, const std::string& path) {
            if (!thievingAllowed(c, l, path)) {
                return std::nullopt;
            }
            board::ZoneThieving t;
            Members m(c, l, path);
            std::optional<board::ThievingPattern> pattern;
            std::optional<double> size;
            std::optional<double> gap;
            std::optional<double> width;
            std::optional<bool> stagger;
            std::optional<Angled> orientation;
            m.on("type", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                pattern = zoneKeyword<board::ThievingPattern>(
                    c, v.args[0], at,
                    {{"dots", board::ThievingPattern::Dots}, {"squares", board::ThievingPattern::Squares}, {"hatch", board::ThievingPattern::Hatch}});
                return pattern.has_value();
            });
            length(c, m, "size", size, /*positive=*/true);
            length(c, m, "gap", gap, /*positive=*/true);
            length(c, m, "width", width, /*positive=*/true);
            m.boolean("stagger", stagger, /*legacy=*/false);
            m.angle("orientation", orientation);
            m.run(0, t.extra);
            for (const char* head : {"type", "size", "gap", "width", "stagger", "orientation"}) {
                m.require(head);
            }
            if (!m.valid() || !pattern || !size || !gap || !width || !stagger || !orientation) {
                return std::nullopt;
            }
            t.pattern = *pattern;
            t.size = *size;
            t.gap = *gap;
            t.width = *width;
            t.stagger = *stagger;
            t.orientation = *orientation;
            return t;
        }

        /// `filled` is set by whether the zone's `fill` says `yes`.
        std::optional<board::ZoneFill> zoneFill(Ctx& c, const List& l, const std::string& path, bool& filled) {
            board::ZoneFill f;
            Members m(c, l, path);
            m.onAtom("yes", [&filled] { filled = true; });
            m.onAtom("no", [&filled] { filled = false; });  // not in the format, but harmless
            m.on("mode", [&](const List& mode, const std::string& at) {
                if (!arity(c, mode, at, 1, 1)) {
                    return false;
                }
                if (!mode.args[0].atom().quoted && mode.args[0].atom().value == "thieving" && !thievingAllowed(c, mode, at)) {
                    return false;
                }
                const auto v = zoneKeyword<board::ZoneFillMode>(c, mode.args[0], at,
                                                            {{"segment", board::ZoneFillMode::Polygon},
                                                             {"polygon", board::ZoneFillMode::Polygon},
                                                             {"hatch", board::ZoneFillMode::Hatch},
                                                             {"thieving", board::ZoneFillMode::Thieving}});
                if (v) {
                    f.mode = *v;
                }
                return v.has_value();
            });
            length(c, m, "thermal_gap", f.thermalGap);
            length(c, m, "thermal_bridge_width", f.thermalBridgeWidth);
            m.on("smoothing", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                // Legacy `none` is the same as no smoothing member.
                const auto style = zoneKeyword<std::optional<board::ZoneSmoothing>>(
                    c, v.args[0], at, {{"none", std::nullopt}, {"chamfer", board::ZoneSmoothing::Chamfer}, {"fillet", board::ZoneSmoothing::Fillet}});
                if (style) {
                    f.smoothing = *style;
                }
                return style.has_value();
            });
            length(c, m, "radius", f.radius);
            m.on("island_removal_mode", [&](const List& v, const std::string& at) {
                const auto code = singleInteger(c, v, at);
                if (!code) {
                    return false;
                }
                if (*code < 0 || *code > 2) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, v.position), "island_removal_mode must be 0, 1 or 2, not " + std::to_string(*code));
                    return false;
                }
                f.islandRemoval = static_cast<board::IslandRemoval>(*code);
                return true;
            });
            m.number("island_area_min", f.islandAreaMin);
            length(c, m, "hatch_thickness", f.hatchThickness);
            length(c, m, "hatch_gap", f.hatchGap);
            m.angle("hatch_orientation", f.hatchOrientation);
            m.on("hatch_smoothing_level", [&](const List& v, const std::string& at) {
                const auto level = singleInteger(c, v, at);
                if (level && *level < 0) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, v.position), "hatch_smoothing_level must not be negative");
                    return false;
                }
                f.hatchSmoothingLevel = level;
                return level.has_value();
            });
            m.number("hatch_smoothing_value", f.hatchSmoothingValue);
            m.on("hatch_border_algorithm", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                f.hatchBorderAlgorithm = zoneKeyword<board::HatchBorderAlgorithm>(
                    c, v.args[0], at,
                    {{"hatch_thickness", board::HatchBorderAlgorithm::HatchThickness}, {"min_thickness", board::HatchBorderAlgorithm::MinThickness}});
                return f.hatchBorderAlgorithm.has_value();
            });
            m.number("hatch_min_hole_area", f.hatchMinHoleArea);
            m.on("thieving", [&](const List& v, const std::string& at) {
                f.thieving = thieving(c, v, at);
                return f.thieving.has_value();
            });
            // Obsolete, and ignored by current geometry: read and dropped.
            std::optional<std::int64_t> arcSegments;
            m.integer("arc_segments", arcSegments);
            m.run(0, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        std::optional<board::ZoneKeepout> keepout(Ctx& c, const List& l, const std::string& path) {
            board::ZoneKeepout k;
            Members m(c, l, path);
            const auto rule = [&](std::string name, board::KeepoutRule& out) {
                m.on(std::move(name), [&c, &out](const List& r, const std::string& at) {
                    if (!arity(c, r, at, 1, 1)) {
                        return false;
                    }
                    const auto v = zoneKeyword<board::KeepoutRule>(c, r.args[0], at,
                                                               {{"allowed", board::KeepoutRule::Allowed}, {"not_allowed", board::KeepoutRule::NotAllowed}});
                    if (v) {
                        out = *v;
                    }
                    return v.has_value();
                });
            };
            rule("tracks", k.tracks);
            rule("vias", k.vias);
            rule("copperpour", k.copperpour);
            rule("pads", k.pads);
            rule("footprints", k.footprints);
            m.run(0, k.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return k;
        }

        std::optional<board::ZonePolygon> zonePolygon(Ctx& c, const List& l, const std::string& path) {
            board::ZonePolygon polygon;
            Members m(c, l, path);
            m.on("pts", [&](const List& p, const std::string& at) {
                auto v = points(c, p, at);
                if (v) {
                    polygon.shape = geo::BRep2d{{detail::pathLoop(*v)}};
                }
                return v.has_value();
            });
            m.run(0, polygon.extra);
            m.require("pts");
            if (!m.valid()) {
                return std::nullopt;
            }
            return polygon;
        }

        std::optional<board::FilledPolygon> filledPolygon(Ctx& c, const List& l, const std::string& path) {
            board::FilledPolygon polygon;
            Members m(c, l, path);
            std::optional<std::string> layer;
            std::optional<bool> island;
            m.string("layer", layer);
            m.boolean("island", island, /*legacy=*/false);
            m.on("pts", [&](const List& p, const std::string& at) {
                auto v = points(c, p, at);
                if (v) {
                    polygon.shape = geo::BRep2d{{detail::pathLoop(*v)}};
                }
                return v.has_value();
            });
            m.run(0, polygon.extra);
            m.require("pts");
            if (!m.valid()) {
                return std::nullopt;
            }
            polygon.layer = std::move(layer).value_or(std::string{});
            polygon.island = island.value_or(false);
            return polygon;
        }

        /// Custom properties with names unique ignoring ASCII case: a repeated
        /// name keeps its first spelling and place, and takes the last value.
        CustomProperties uniqueCustomProperties(CustomProperties properties) {
            CustomProperties out;
            for (auto& p : properties) {
                const auto it = std::ranges::find_if(out, [&](const CustomProperty& q) { return sameNameIgnoringAsciiCase(q.name, p.name); });
                if (it != out.end()) {
                    it->value = std::move(p.value);
                } else {
                    out.push_back(std::move(p));
                }
            }
            return out;
        }

        std::optional<board::ZonePlacementLink> placementLink(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the link UUID")) {
                return std::nullopt;
            }
            board::ZonePlacementLink link;
            link.uuid = Uuid(l.args[0].atom().value);
            Members m(c, l, path);
            m.boolean("placement", link.placement, /*legacy=*/false);
            m.boolean("routing", link.routing, /*legacy=*/false);
            m.boolean("connected_routing", link.connectedRouting, /*legacy=*/false);
            m.boolean("other_items", link.otherItems, /*legacy=*/false);
            m.boolean("group_items", link.groupItems, /*legacy=*/false);
            m.boolean("locked_items", link.lockedItems, /*legacy=*/false);
            m.on("anchor", [&](const List& v, const std::string& at) {
                link.anchor = singleUuid(c, v, at);
                return link.anchor.has_value();
            });
            m.run(1, link.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return link;
        }

        std::optional<board::ZonePlacement> zonePlacement(Ctx& c, const List& l, const std::string& path) {
            board::ZonePlacement p;
            Members m(c, l, path);
            m.boolean("enabled", p.enabled, /*legacy=*/false);
            std::size_t selectors = 0;
            const auto selector = [&](std::string head, board::PlacementSourceType type) {
                m.on(std::move(head), [&c, &p, &selectors, type](const List& v, const std::string& at) {
                    auto name = singleString(c, v, at);
                    if (name) {
                        ++selectors;
                        p.source = board::ZonePlacementSource{type, std::move(*name)};
                    }
                    return name.has_value();
                });
            };
            selector("sheetname", board::PlacementSourceType::Sheet);
            selector("component_class", board::PlacementSourceType::ComponentClass);
            selector("group", board::PlacementSourceType::Group);
            m.on("link", [&](const List& v, const std::string& at) {
                p.link = placementLink(c, v, at);
                return p.link.has_value();
            });
            m.run(0, p.extra);
            if (m.valid() && selectors > 1) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                            "a placement rule area selects by one of sheetname, component_class or group, not several");
                m.invalidate();
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        /// `(property (layer L) (hatch_position (xy X Y)))`
        std::optional<board::ZoneLayerProperties> zoneLayerProperties(Ctx& c, const List& l, const std::string& path) {
            board::ZoneLayerProperties p;
            Members m(c, l, path);
            std::optional<std::string> layer;
            std::optional<Point2d> position;
            m.string("layer", layer);
            m.on("hatch_position", [&](const List& v, const std::string& at) {
                Members hp(c, v, at);
                pointMember(c, hp, "xy", position);
                Extra unexpected;
                hp.run(0, unexpected);
                hp.require("xy");
                if (hp.valid() && !unexpected.empty()) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, v.position), "(hatch_position ...) holds only an (xy X Y) point");
                    hp.invalidate();
                }
                return hp.valid() && position.has_value();
            });
            m.run(0, p.extra);
            m.require("layer");
            m.require("hatch_position");
            if (!m.valid() || !layer || !position) {
                return std::nullopt;
            }
            p.layer = std::move(*layer);
            p.hatchPosition = *position;
            return p;
        }

        /// `(attr [(teardrop (type T))])`
        std::optional<board::ZoneAttributes> zoneAttributes(Ctx& c, const List& l, const std::string& path) {
            board::ZoneAttributes a;
            Members m(c, l, path);
            m.on("teardrop", [&](const List& v, const std::string& at) {
                board::ZoneTeardrop t;
                Members tm(c, v, at);
                std::optional<board::TeardropType> type;
                tm.on("type", [&](const List& tv, const std::string& tat) {
                    if (!arity(c, tv, tat, 1, 1)) {
                        return false;
                    }
                    type = zoneKeyword<board::TeardropType>(c, tv.args[0], tat,
                                                            {{"padvia", board::TeardropType::PadVia}, {"track_end", board::TeardropType::TrackEnd}});
                    return type.has_value();
                });
                tm.run(0, t.extra);
                tm.require("type");
                if (!tm.valid() || !type) {
                    return false;
                }
                t.type = *type;
                a.teardrop = std::move(t);
                return true;
            });
            m.run(0, a.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return a;
        }

        /// The zone `l`, to go at `index` among the items beside `fills`, which
        /// its fill, if it has one, is added to.
        std::optional<board::ZoneItem> zone(Ctx& c, const List& l, const std::string& path, std::vector<board::StoredZoneFill>& fills, std::size_t index) {
            board::ZoneItem z;
            board::StoredZoneFill fill{index, false, {}};
            Members m(c, l, path);
            m.on("net", [&](const List& n, const std::string& at) {
                z.net = netName(c, n, at);
                return z.net.has_value();
            });
            m.on("layer", [&](const List& n, const std::string& at) {
                auto v = singleString(c, n, at);
                if (v) {
                    z.layers = StringList{std::move(*v)};
                }
                return v.has_value();
            });
            m.strings("layers", z.layers);
            std::optional<std::string> name;
            m.string("name", name);
            m.on("attr", [&](const List& v, const std::string& at) {
                z.attributes = zoneAttributes(c, v, at);
                return z.attributes.has_value();
            });
            m.uuid(z.uuid());
            m.on("hatch", [&](const List& h, const std::string& at) {
                if (!arity(c, h, at, 2, 2)) {
                    return false;
                }
                const auto style = zoneKeyword<board::HatchStyle>(
                    c, h.args[0], at, {{"none", board::HatchStyle::None}, {"edge", board::HatchStyle::Edge}, {"full", board::HatchStyle::Full}});
                const auto pitch = number(c, h.args[1], at);
                if (!style || !pitch) {
                    return false;
                }
                if (*pitch < 0.0) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, h.position), "a hatch pitch must be non-negative");
                    return false;
                }
                z.hatch = board::ZoneHatch{*style, *pitch};
                return true;
            });
            m.integer("priority", z.priority);
            m.on("connect_pads", [&](const List& v, const std::string& at) {
                z.connectPads = connectPads(c, v, at);
                return z.connectPads.has_value();
            });
            length(c, m, "min_thickness", z.minThickness);
            m.on("fill", [&](const List& v, const std::string& at) {
                z.fill = zoneFill(c, v, at, fill.filled);
                return z.fill.has_value();
            });
            m.on(
                "property",
                [&](const List& v, const std::string& at) {
                    auto p = zoneLayerProperties(c, v, at);
                    if (!p) {
                        return false;
                    }
                    // The first record for a layer is the one that applies;
                    // a later one is kept as it is.
                    if (std::ranges::any_of(z.layerProperties, [&](const auto& q) { return q.layer == p->layer; })) {
                        z.extra.push_back(keep(Node(v)));
                    } else {
                        z.layerProperties.push_back(std::move(*p));
                    }
                    return true;
                },
                /*repeatable=*/true);
            // Compatibility metadata for an old fill algorithm, and a very old
            // fill cache: read and dropped, as current output has neither.
            std::optional<bool> filledAreasThickness;
            m.boolean("filled_areas_thickness", filledAreasThickness, /*legacy=*/false);
            m.on("fill_segments", [](const List&, const std::string&) { return true; });
            m.on("keepout", [&](const List& v, const std::string& at) {
                z.keepout = keepout(c, v, at);
                return z.keepout.has_value();
            });
            m.on("placement", [&](const List& v, const std::string& at) {
                z.placement = zonePlacement(c, v, at);
                return z.placement.has_value();
            });
            customProperties(c, m, z.customProperties);
            m.boolean("locked", z.locked(), /*legacy=*/false);  // never presence-only
            m.on(
                "polygon",
                [&](const List& v, const std::string& at) {
                    auto p = zonePolygon(c, v, at);
                    if (p) {
                        z.polygons.push_back(std::move(*p));
                    }
                    return p.has_value();
                },
                /*repeatable=*/true);
            m.on(
                "filled_polygon",
                [&](const List& v, const std::string& at) {
                    auto p = filledPolygon(c, v, at);
                    if (p) {
                        fill.polygons.push_back(std::move(*p));
                    }
                    return p.has_value();
                },
                /*repeatable=*/true);
            m.run(0, z.extra);
            z.customProperties = uniqueCustomProperties(std::move(z.customProperties));
            if (m.valid() && !z.layers.empty() &&
                std::ranges::count_if(l.args, [](const Node& n) { return n.isList() && (n.list().head == "layer" || n.list().head == "layers"); }) > 1) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path, l.position), "a zone may have (layer ...) or (layers ...), not both");
                m.invalidate();
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            // A thieving zone is netless, whatever net it names.
            if (z.isThieving() && z.net) {
                if (!z.net->name.empty()) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                                "copper-thieving zones are netless; this one names the net \"" + z.net->name + "\"");
                }
                z.net.reset();
            }
            z.name = std::move(name).value_or(std::string{});
            if (fill.filled || !fill.polygons.empty()) {
                fills.push_back(std::move(fill));
            }
            return z;
        }

        // --- groups --------------------------------------------------------------------

        // --- tracks and vias -----------------------------------------------------------

        template <class T>
        void trackMembers(Ctx& c, Members& m, T& t) {
            m.number("width", t.width);
            m.on("net", [&c, &t](const List& n, const std::string& at) {
                t.net = netName(c, n, at);
                return t.net.has_value();
            });
            m.uuid(t.uuid());
            m.boolean("locked", t.locked(), /*legacy=*/true);
        }

        /// The start is the segment's position; its end is held relative to it.
        std::optional<board::SegmentItem> segment(Ctx& c, const List& l, const std::string& path) {
            board::SegmentItem s;
            Members m(c, l, path);
            std::optional<Point2d> start;
            std::optional<Point2d> end;
            pointMember(c, m, "start", start);
            pointMember(c, m, "end", end);
            layerMembers(c, m, s);
            trackMembers(c, m, s);
            m.run(0, s.extra);
            m.require("start");
            m.require("end");
            if (!m.valid()) {
                return std::nullopt;
            }
            s.setPosition(geo::RigidTransform(*start));
            s.end = *end - *start;
            return s;
        }

        /// The mid point is the arc's position; the arc is held relative to it.
        /// Three points on a line are a segment, with the arc's ends and all else
        /// it says.
        std::optional<board::Item> trackArc(Ctx& c, const List& l, const std::string& path) {
            board::TrackArcItem a;
            Members m(c, l, path);
            std::optional<Point2d> start;
            std::optional<Point2d> mid;
            std::optional<Point2d> end;
            pointMember(c, m, "start", start);
            pointMember(c, m, "mid", mid);
            pointMember(c, m, "end", end);
            layerMembers(c, m, a);
            trackMembers(c, m, a);
            m.run(0, a.extra);
            m.require("start");
            m.require("mid");
            m.require("end");
            if (!m.valid()) {
                return std::nullopt;
            }
            const auto arc = detail::arcThrough(*start - *mid, Point2d{}, *end - *mid);
            if (!arc) {
                board::SegmentItem s;
                s.setPosition(geo::RigidTransform(*start));
                s.end = *end - *start;
                s.width = a.width;
                s.net = a.net;
                s.uuid() = a.uuid();
                s.locked() = a.locked();
                s.layer() = a.layer();
                s.extra = std::move(a.extra);
                return s;
            }
            a.setPosition(geo::RigidTransform(*mid));
            a.arc = *arc;
            return a;
        }

        std::optional<board::ViaProtection> viaProtection(Ctx& c, const List& l, const std::string& path);

        /// A child of `l` that a strict record does not allow.
        void rejectMember(Ctx& c, const std::string& path, const Node& node) {
            if (node.isComment()) {
                return;
            }
            c.pc.report(ErrorCode::InvalidValue, where(path, node.position()), "a via padstack allows only (mode ...) and (layer NAME (size DIAMETER)) records");
        }

        /// `(layer NAME (size DIAMETER))`: strictly that, unlike a pad's padstack
        /// layer.
        std::optional<board::ViaPadstackLayer> viaPadstackLayer(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a layer name")) {
                return std::nullopt;
            }
            board::ViaPadstackLayer p;
            p.name = l.args[0].atom().value;
            Members m(c, l, path);
            std::optional<double> diameter;
            length(c, m, "size", diameter, /*positive=*/true);
            m.run(1, [&](const Node& node) {
                rejectMember(c, path, node);
                m.invalidate();
            });
            m.require("size");
            if (!m.valid()) {
                return std::nullopt;
            }
            p.diameter = *diameter;
            return p;
        }

        std::optional<board::ViaPadstack> viaPadstack(Ctx& c, const List& l, const std::string& path) {
            board::ViaPadstack p;
            Members m(c, l, path);
            m.on("mode", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                // `normal` is not a via mode: a via with one diameter has no padstack.
                const auto mode = keyword<board::PadstackMode>(
                    c, v.args[0], at, {{"front_inner_back", board::PadstackMode::FrontInnerBack}, {"custom", board::PadstackMode::Custom}});
                if (mode) {
                    p.mode = *mode;
                }
                return mode.has_value();
            });
            m.on(
                "layer",
                [&](const List& v, const std::string& at) {
                    auto layer = viaPadstackLayer(c, v, at);
                    if (layer) {
                        p.layers.push_back(std::move(*layer));
                    }
                    return layer.has_value();
                },
                /*repeatable=*/true);
            m.run(0, [&](const Node& node) {
                rejectMember(c, path, node);
                m.invalidate();
            });
            m.require("mode");
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        std::optional<board::ViaItem> via(Ctx& c, const List& l, const std::string& path) {
            board::ViaItem v;
            Members m(c, l, path);
            m.on("at", [&](const List& a, const std::string& at) {
                const auto p = point(c, a, at);
                if (p) {
                    v.setPosition(*p);
                }
                return p.has_value();
            });

            int typeAtoms = 0;
            const auto typeAtom = [&](std::string name, board::ViaType type) {
                m.onAtom(std::move(name), [&v, &typeAtoms, type] {
                    v.type = type;
                    ++typeAtoms;
                });
            };
            typeAtom("blind", board::ViaType::Blind);
            typeAtom("buried", board::ViaType::Buried);
            typeAtom("micro", board::ViaType::Micro);
            m.number("size", v.size);
            m.number("drill", v.drill);
            m.on("backdrill", [&](const List& a, const std::string& at) {
                v.backdrill = layerSpanDrill(c, a, at);
                return v.backdrill.has_value();
            });
            m.on("tertiary_drill", [&](const List& a, const std::string& at) {
                v.tertiaryDrill = layerSpanDrill(c, a, at);
                return v.tertiaryDrill.has_value();
            });
            const auto machining = [&](std::string head, std::optional<board::PostMachining>& out) {
                m.on(std::move(head), [&c, &out](const List& a, const std::string& at) {
                    out = postMachining(c, a, at);
                    return out.has_value();
                });
            };
            machining("front_post_machining", v.frontPostMachining);
            machining("back_post_machining", v.backPostMachining);
            const auto protection = [&](std::string head, std::optional<board::ViaProtection>& out) {
                m.on(std::move(head), [&c, &out](const List& a, const std::string& at) {
                    out = viaProtection(c, a, at);
                    return out.has_value();
                });
            };
            protection("tenting", v.tenting);
            protection("covering", v.covering);
            protection("plugging", v.plugging);
            m.boolean("filling", v.filling, /*legacy=*/false);
            m.boolean("capping", v.capping, /*legacy=*/false);
            m.on("layers", [&](const List& a, const std::string& at) {
                if (!arity(c, a, at, 2, 2)) {
                    return false;
                }
                v.layers = board::ViaLayers{a.args[0].atom().value, a.args[1].atom().value};
                return true;
            });
            m.on("net", [&](const List& n, const std::string& at) {
                v.net = netName(c, n, at);
                return v.net.has_value();
            });
            m.uuid(v.uuid());
            m.boolean("locked", v.locked(), /*legacy=*/true);
            m.boolean("free", v.free, /*legacy=*/true);
            m.boolean("remove_unused_layers", v.removeUnusedLayers, /*legacy=*/true);
            m.boolean("keep_end_layers", v.keepEndLayers, /*legacy=*/true);
            m.boolean("start_end_only", v.startEndOnly, /*legacy=*/true);
            m.strings("zone_layer_connections", v.zoneLayerConnections);
            m.on("padstack", [&](const List& a, const std::string& at) {
                v.padstack = viaPadstack(c, a, at);
                return v.padstack.has_value();
            });
            m.run(0, v.extra);
            if (typeAtoms > 1) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "a via may have at most one type atom");
                m.invalidate();
            }
            m.require("at");
            m.require("size");
            m.require("drill");
            m.require("layers");
            if (!m.valid()) {
                return std::nullopt;
            }
            return v;
        }

        // --- footprints ----------------------------------------------------------------

        std::optional<geo::SimilarityTransform> transform(Ctx& c, const List& l, const std::string& path) {
            geo::SimilarityTransform t;
            Members m(c, l, path);
            Vector2d translate{0.0, 0.0};
            Angle<double> rotate;
            Vector2d scale{1.0, 1.0};
            m.on("translate", [&](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    translate = *p;
                }
                return p.has_value();
            });
            m.on("rotate", [&](const List& v, const std::string& at) {
                const auto r = singleNumber(c, v, at);
                if (r) {
                    rotate = Angled::degrees(*r);
                }
                return r.has_value();
            });
            m.on("scale", [&](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    scale = *p;
                }
                return p.has_value();
            });
            std::vector<Node> unexpected;
            m.run(0, [&unexpected](const Node& n) { unexpected.push_back(n); });
            if (!unexpected.empty() && m.valid()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, unexpected.front().position()),
                            "(transform ...) contains exactly translate, rotate and scale; found " + describe(unexpected.front()));
                m.invalidate();
            }
            m.require("translate");
            m.require("rotate");
            m.require("scale");

            t = geo::SimilarityTransform(translate, rotate, scale);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// `(HEAD (CHILD VALUE) ...)`: the values of single-string child lists,
        /// e.g. `(component_classes (class NAME) ...)` and `(stackup (layer NAME) ...)`.
        std::optional<StringList> namedValues(Ctx& c, const List& l, const std::string& path, const std::string& child) {
            StringList out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + child + "[" + std::to_string(i) + "]";
                if (!n.isList() || n.list().head != child) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()),
                                "(" + l.head + " ...) contains (" + child + " ...) entries, found " + describe(n));
                    return std::nullopt;
                }
                auto v = singleString(c, n.list(), at);
                if (!v) {
                    return std::nullopt;
                }
                out.push_back(std::move(*v));
            }
            return out;
        }

        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`.  The groups are lists without
        /// a head keyword: a group beginning with a quoted pad number is read with an
        /// empty head, one beginning with an unquoted pad number has it as its head.
        /// Pad numbers are string tokens, so a numeric-looking one must be quoted.
        std::optional<std::vector<StringList>> jumperPadGroups(Ctx& c, const List& l, const std::string& path) {
            std::vector<StringList> out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + std::to_string(i);
                if (!n.isList()) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, n.position()),
                                "(jumper_pad_groups ...) contains lists of pad numbers, found " + describe(n));
                    return std::nullopt;
                }
                const List& g = n.list();
                if (!arity(c, g, at, 0, g.args.size())) {
                    return std::nullopt;
                }
                StringList group;
                const auto add = [&](const std::string& value, bool quoted, sexpr::Position p) {
                    if (!quoted && sexpr::isNumber(value)) {
                        c.pc.report(ErrorCode::TypeMismatch, where(at, p), "pad number " + value + " in a jumper group must be quoted (\"" + value + "\")");
                        return false;
                    }
                    group.push_back(value);
                    return true;
                };
                if (!g.head.empty() && !add(g.head, false, g.position)) {
                    return std::nullopt;
                }
                for (const auto& a : g.args) {
                    if (!add(a.atom().value, a.atom().quoted, a.position())) {
                        return std::nullopt;
                    }
                }
                out.push_back(std::move(group));
            }
            return out;
        }

        std::optional<board::FootprintUnit> footprintUnit(Ctx& c, const List& l, const std::string& path) {
            board::FootprintUnit u;
            std::optional<std::string> name;
            std::optional<StringList> pins;
            Members m(c, l, path);
            m.string("name", name);
            m.strings("pins", pins);
            m.run(0, u.extra);
            m.require("name");
            if (!m.valid()) {
                return std::nullopt;
            }
            u.name = std::move(*name);
            u.pins = pins.value_or(StringList{});
            return u;
        }

        std::optional<std::vector<board::FootprintUnit>> footprintUnits(Ctx& c, const List& l, const std::string& path) {
            std::vector<board::FootprintUnit> out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/unit[" + std::to_string(i) + "]";
                if (!n.isList() || n.list().head != "unit") {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()), "(units ...) contains (unit ...) entries, found " + describe(n));
                    return std::nullopt;
                }
                auto u = footprintUnit(c, n.list(), at);
                if (!u) {
                    return std::nullopt;
                }
                out.push_back(std::move(*u));
            }
            return out;
        }

        /// A decimal number held exactly: digits × 10^exponent.
        struct Decimal {
            bool negative = false;
            std::string digits;  ///< No leading or trailing zeros; empty for zero.
            std::int64_t exponent = 0;

            friend bool operator==(const Decimal&, const Decimal&) = default;
        };

        Decimal normalized(bool negative, std::string digits, std::int64_t exponent) {
            const auto first = digits.find_first_not_of('0');
            if (first == std::string::npos) {
                return Decimal{};
            }
            digits.erase(0, first);
            while (digits.back() == '0') {
                digits.pop_back();
                ++exponent;
            }
            return Decimal{negative, std::move(digits), exponent};
        }

        /// The exact value of a number atom (which has already been validated).
        std::optional<Decimal> decimal(std::string_view text) {
            if (!sexpr::isNumber(text)) {
                return std::nullopt;
            }
            bool negative = false;
            if (text.front() == '+' || text.front() == '-') {
                negative = text.front() == '-';
                text.remove_prefix(1);
            }
            std::string digits;
            std::int64_t exponent = 0;
            bool fraction = false;
            std::size_t i = 0;
            for (; i < text.size() && text[i] != 'e' && text[i] != 'E'; ++i) {
                if (text[i] == '.') {
                    fraction = true;
                    continue;
                }
                digits.push_back(text[i]);
                exponent -= fraction ? 1 : 0;
            }
            if (i < text.size()) {
                std::string_view e = text.substr(i + 1);
                if (!e.empty() && e.front() == '+') {
                    e.remove_prefix(1);
                }
                std::int64_t power = 0;
                if (std::from_chars(e.data(), e.data() + e.size(), power).ec != std::errc{}) {
                    return std::nullopt;
                }
                exponent += power;
            }
            return normalized(negative, std::move(digits), exponent);
        }

        /// Exactly `inches` × 25.4.
        Decimal inchesToMm(const Decimal& inches) {
            std::string product;
            int carry = 0;
            for (auto it = inches.digits.rbegin(); it != inches.digits.rend(); ++it) {
                const int v = (*it - '0') * 254 + carry;
                product.push_back(static_cast<char>('0' + v % 10));
                carry = v / 10;
            }
            for (; carry > 0; carry /= 10) {
                product.push_back(static_cast<char>('0' + carry % 10));
            }
            std::reverse(product.begin(), product.end());
            return normalized(inches.negative, std::move(product), inches.exponent - 1);
        }

        /// The double nearest to a decimal.
        double toDouble(const Decimal& d) {
            if (d.digits.empty()) {
                return 0.0;
            }
            const std::string text = d.digits + "e" + std::to_string(d.exponent);
            double value = 0.0;
            std::from_chars(text.data(), text.data() + text.size(), value);
            return d.negative ? -value : value;
        }

        /// `(point (at X Y) [(size L)] [(layer L)] [(uuid U)] ...)`
        std::optional<board::ReferencePointItem> referencePoint(Ctx& c, const List& l, const std::string& path) {
            board::ReferencePointItem p;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) {
                const auto pt = point(c, v, at);
                if (pt) {
                    p.setPosition(geo::RigidTransform(*pt));
                }
                return pt.has_value();
            });
            m.number("size", p.size);
            m.string("layer", p.layer());
            m.uuid(p.uuid());
            customProperties(c, m, p.customProperties);
            m.run(0, p.extra);
            m.require("at");
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        /// `(NAME (xyz X Y Z))` inside a model.
        std::optional<Vector3d> modelVector(Ctx& c, const List& l, const std::string& path) {
            if (l.args.size() != 1 || !l.args[0].isList() || l.args[0].list().head != "xyz") {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "(" + l.head + " ...) contains exactly one (xyz X Y Z)");
                return std::nullopt;
            }
            const List& xyz = l.args[0].list();
            if (!arity(c, xyz, path + "/xyz", 3, 3)) {
                return std::nullopt;
            }
            const auto x = number(c, xyz.args[0], path + "/xyz");
            const auto y = number(c, xyz.args[1], path + "/xyz");
            const auto z = number(c, xyz.args[2], path + "/xyz");
            if (!x || !y || !z) {
                return std::nullopt;
            }
            return Vector3d{*x, *y, *z};
        }

        std::optional<board::Model3D> model(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a model path")) {
                return std::nullopt;
            }
            board::Model3D model;
            model.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.boolean("hide", model.hide, /*legacy=*/true);
            m.number("opacity", model.opacity);
            const auto vector = [&](std::string name, std::optional<Vector3d>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = modelVector(c, v, at);
                    return out.has_value();
                });
            };
            vector("offset", model.offset);
            vector("scale", model.scale);
            vector("rotate", model.rotate);
            // Legacy offset, in inches.
            std::optional<Vector3d> legacyOffset;
            vector("at", legacyOffset);
            m.run(1, model.extra);
            if (m.valid() && legacyOffset) {
                // Converted and compared as exact decimals: inches times 25.4.
                const auto xyz = [&l](std::string_view head) {
                    return l.args[*childIndex(l, head)].list().args[0].list().args;
                };
                std::array<Decimal, 3> mm;
                for (std::size_t i = 0; i < 3; ++i) {
                    mm[i] = inchesToMm(*decimal(xyz("at")[i].atom().value));
                }
                const std::optional<Vector3d> legacyMm = Vector3d{toDouble(mm[0]), toDouble(mm[1]), toDouble(mm[2])};
                bool agree = false;
                if (model.offset) {
                    const auto offset = xyz("offset");
                    agree = *decimal(offset[0].atom().value) == mm[0] && *decimal(offset[1].atom().value) == mm[1] && *decimal(offset[2].atom().value) == mm[2];
                }
                settleSpellings(c, l, path, "at", "offset", legacyMm, model.offset, model.offset, agree);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return model;
        }

        /// A typed 3D body, `(model (type extruded) MEMBER...)`.  A body of another
        /// type is not bound (std::nullopt without a report), so it is kept.
        std::optional<board::ExtrudedBody> extrudedBody(Ctx& c, const List& l, const std::string& path) {
            const List& type = l.args[0].list();
            if (type.args.size() != 1 || !type.args[0].isAtom() || type.args[0].atom().value != "extruded") {
                return std::nullopt;
            }
            board::ExtrudedBody b;
            Members m(c, l, path);
            m.on("type", [](const List&, const std::string&) { return true; });  // checked above
            m.boolean("hide", b.hide, /*legacy=*/true);
            m.number("overall_height", b.overallHeight);
            m.number("body_pcb_gap", b.bodyPcbGap);
            m.string("layer", b.layer);
            m.on("material", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                b.material = keyword<board::BodyMaterial>(c, v.args[0], at,
                                                          {{"plastic", board::BodyMaterial::Plastic},
                                                           {"matte", board::BodyMaterial::Matte},
                                                           {"metal", board::BodyMaterial::Metal},
                                                           {"copper", board::BodyMaterial::Copper}});
                return b.material.has_value();
            });
            m.on("color", [&](const List& v, const std::string& at) {
                if (v.args.size() == 1 && v.args[0].isAtom() && !v.args[0].atom().quoted && v.args[0].atom().value == "unspecified") {
                    b.color = board::BodyColor{};
                    return true;
                }
                const auto rgba = color(c, v, at);
                if (rgba) {
                    b.color = board::BodyColor{rgba};
                }
                return rgba.has_value();
            });
            const auto vector = [&](std::string name, std::optional<Vector3d>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = modelVector(c, v, at);
                    return out.has_value();
                });
            };
            vector("offset", b.offset);
            vector("scale", b.scale);
            vector("rotate", b.rotate);
            m.uuid(b.uuid);
            m.run(0, b.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        // --- text, tables, images, dimensions ----------------------------------------------

        /// `(layer NAME [knockout])`
        void layerWithKnockout(Ctx& c, Members& m, std::string& layer, bool& knockout) {
            m.on("layer", [&c, &layer, &knockout](const List& v, const std::string& at) {
                std::optional<std::string> name;
                if (v.args.size() == 2 && v.args[1].isAtom() && !v.args[1].atom().quoted && v.args[1].atom().value == "knockout") {
                    name = string(c, v.args[0], at);
                    knockout = true;
                } else {
                    name = singleString(c, v, at);
                }
                if (name) {
                    layer = std::move(*name);
                }
                return name.has_value();
            });
        }

        void effectsMember(Ctx& c, Members& m, Text& text, Extra& extra) {
            m.on("effects", [&c, &text, &extra](const List& v, const std::string& at) { return effects(c, v, at, text, extra); });
        }

        void pointMember(Ctx& c, Members& m, std::string name, std::optional<Point2d>& out) {
            m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                out = point(c, v, at);
                return out.has_value();
            });
        }

        /// `(gr_text TEXT MEMBER...)`
        std::optional<board::TextItem> boardText(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            board::TextItem t;
            t.text.text = l.args[0].atom().value;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) {
                const auto p = placement(c, v, at);
                if (p) {
                    t.setPosition(geo::RigidTransform(*p));
                }
                return p.has_value();
            });
            layerWithKnockout(c, m, t.layer(), t.knockout);
            m.uuid(t.uuid());
            m.boolean("locked", t.locked(), /*legacy=*/true);
            effectsMember(c, m, t.text, t.effectsExtra);
            m.run(1, t.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// The geometry members text boxes and table cells share: the start and
        /// angle are the text's placement.
        template <class T>
        void boxGeometry(Ctx& c, Members& m, T& b) {
            m.on("start", [&c, &b](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    b.setPosition(geo::RigidTransform(*p, b.position().angle));
                }
                return p.has_value();
            });
            pointMember(c, m, "end", b.end);
            m.on("pts", [&c, &b](const List& v, const std::string& at) { return assign(b.points, points(c, v, at)); });
            m.on("angle", [&c, &b](const List& v, const std::string& at) {
                const auto angle = singleNumber(c, v, at);
                if (angle) {
                    b.setPosition(geo::RigidTransform(b.position().position, Angled::degrees(*angle)));
                }
                return angle.has_value();
            });
            m.on("margins", [&c, &b](const List& v, const std::string& at) {
                b.margins = margins(c, v, at);
                return b.margins.has_value();
            });
        }

        /// `(gr_text_box TEXT MEMBER...)` and `(fp_text_box TEXT MEMBER...)`
        std::optional<board::TextBoxItem> textBox(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            board::TextBoxItem b;
            b.text.text = l.args[0].atom().value;
            Members m(c, l, path);
            boxGeometry(c, m, b);
            layerWithKnockout(c, m, b.layer(), b.knockout);
            m.uuid(b.uuid());
            m.boolean("locked", b.locked(), /*legacy=*/true);
            effectsMember(c, m, b.text, b.effectsExtra);
            m.boolean("border", b.border, /*legacy=*/false);
            m.on("stroke", [&](const List& v, const std::string& at) {
                b.stroke = stroke(c, v, at);
                return b.stroke.has_value();
            });
            m.run(1, b.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        std::optional<board::TableCell> tableCell(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            board::TableCell cell;
            cell.text.text = l.args[0].atom().value;
            Members m(c, l, path);
            boxGeometry(c, m, cell);
            m.on("span", [&](const List& v, const std::string& at) -> bool {
                cell.span = cellSpan(c, v, at);
                return cell.span.has_value();
            });
            m.string("layer", cell.layer());
            m.uuid(cell.uuid());
            effectsMember(c, m, cell.text, cell.effectsExtra);
            m.boolean("knockout", cell.knockout, /*legacy=*/false);
            m.run(1, cell.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return cell;
        }

        /// The members shared by tables and generated tables.
        void tableMembers(Ctx& c, Members& m, board::TableItem& t) {
            m.integer("column_count", t.columnCount);
            m.boolean("locked", t.locked, /*legacy=*/false);
            m.string("layer", t.layer);
            m.on("border", [&](const List& v, const std::string& at) {
                t.border = tableBorder(c, v, at);
                return t.border.has_value();
            });
            m.on("separators", [&](const List& v, const std::string& at) {
                t.separators = tableSeparators(c, v, at);
                return t.separators.has_value();
            });
            m.on("column_widths", [&](const List& v, const std::string& at) { return assign(t.columnWidths, numbers(c, v, at)); });
            m.on("row_heights", [&](const List& v, const std::string& at) { return assign(t.rowHeights, numbers(c, v, at)); });
            m.on("cells", [&](const List& v, const std::string& at) {
                std::size_t index = 0;
                for (const auto& n : v.args) {
                    if (!n.isList() || n.list().head != "table_cell") {
                        c.pc.report(ErrorCode::InvalidValue, where(at, n.position()), "(cells ...) contains table_cell records, found " + describe(n));
                        return false;
                    }
                    auto cell = tableCell(c, n.list(), at + "/table_cell[" + std::to_string(index++) + "]");
                    if (!cell) {
                        return false;
                    }
                    t.cells.push_back(std::move(*cell));
                }
                return true;
            });
            m.uuid(t.uuid);
        }

        std::optional<board::TableItem> table(Ctx& c, const List& l, const std::string& path) {
            board::TableItem t;
            Members m(c, l, path);
            tableMembers(c, m, t);
            m.run(0, t.extra);
            m.require("cells");
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// Drill charts and maps belong on a documentation layer.  One on
        /// another layer is kept as it is, and reported.
        void documentationLayer(Ctx& c, const std::optional<std::string>& layer, const std::string& head, const std::string& path) {
            static constexpr std::array<std::string_view, 6> named = {"F.Fab", "B.Fab", "Dwgs.User", "Cmts.User", "Eco1.User", "Eco2.User"};
            if (!layer || std::ranges::find(named, *layer) != named.end()) {
                return;
            }
            if (layer->starts_with("User.")) {
                const std::string_view digits = std::string_view(*layer).substr(5);
                int number = 0;
                const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
                if (ec == std::errc{} && end == digits.data() + digits.size() && !digits.starts_with('0') && number >= 1 && number <= 45) {
                    return;
                }
            }
            c.pc.report(ErrorCode::InvalidValue, path, "(" + head + " ...) must be on a documentation layer, not " + *layer);
        }

        std::optional<board::TableColumn> tableColumn(Ctx& c, const List& l, const std::string& path);

        std::optional<board::DrillChartItem> drillChart(Ctx& c, const List& l, const std::string& path) {
            board::DrillChartItem t;
            Members m(c, l, path);
            tableMembers(c, m, t);
            m.on(
                "column",
                [&](const List& v, const std::string& at) {
                    auto column = tableColumn(c, v, at);
                    if (!column) {
                        return false;
                    }
                    t.columns.push_back(std::move(*column));
                    return true;
                },
                /*repeatable=*/true);
            m.run(0, t.extra);
            m.require("cells");
            if (!m.valid()) {
                return std::nullopt;
            }
            documentationLayer(c, t.layer, l.head, path);
            return t;
        }

        std::optional<board::TableColumn> tableColumn(Ctx& c, const List& l, const std::string& path) {
            board::TableColumn column;
            Members m(c, l, path);
            m.string("id", column.id);
            m.string("name", column.name);
            m.on("justify", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                column.justification = keyword<HorizontalJustification>(
                    c, v.args[0], at, {{"left", HorizontalJustification::Left}, {"center", HorizontalJustification::Center}, {"right", HorizontalJustification::Right}});
                return column.justification.has_value();
            });
            m.number("width", column.width);
            m.boolean("hide", column.hidden, /*legacy=*/false);
            m.run(0, column.extra);
            m.require("id");
            if (!m.valid()) {
                return std::nullopt;
            }
            column.width = std::clamp(column.width, 0.0, 1000.0);
            return column;
        }

        std::optional<board::StackupTableItem> stackupTable(Ctx& c, const List& l, const std::string& path) {
            static constexpr std::array<std::string_view, 7> ids = {"layer", "type", "material", "thickness", "color", "epsilon_r", "loss_tangent"};
            constexpr double widest = 10'000.0;
            board::StackupTableItem t;
            Extra unused;
            bool listed = false;
            Members m(c, l, path);
            tableMembers(c, m, t);
            m.on("units", [&](const List& v, const std::string& at) {
                using enum board::StackupTableUnits;
                return arity(c, v, at, 1, 1) && assign(t.units, keyword<board::StackupTableUnits>(c, v.args[0], at, {{"mm", Millimetres}, {"inch", Inches}, {"mils", Mils}}));
            });
            m.on("precision", [&](const List& v, const std::string& at) {
                if (!assign(t.precision, singleInteger(c, v, at))) {
                    return false;
                }
                t.precision = std::clamp<std::int64_t>(t.precision, 0, 6);
                return true;
            });
            m.on(
                "column",
                [&](const List& v, const std::string& at) {
                    auto column = tableColumn(c, v, at);
                    if (!column) {
                        return false;
                    }
                    listed = true;
                    if (std::ranges::find(ids, column->id) == ids.end() ||
                        std::ranges::find(t.columns, column->id, &board::TableColumn::id) != t.columns.end()) {
                        unused.push_back(keptAs<ExtraItem>(Node(v)));
                    } else {
                        t.columns.push_back(std::move(*column));
                    }
                    return true;
                },
                /*repeatable=*/true);
            m.on("row_keys", [&](const List& v, const std::string& at) {
                for (const auto& n : v.args) {
                    if (!n.isList() || n.list().head != "key") {
                        c.pc.report(ErrorCode::InvalidValue, where(at, n.position()), "(row_keys ...) contains key records, found " + describe(n));
                        return false;
                    }
                    if (!arity(c, n.list(), at + "/key", 2, 2)) {
                        return false;
                    }
                    const auto row = integer(c, n.list().args[0], at + "/key");
                    if (!row) {
                        return false;
                    }
                    t.rowKeys.insert_or_assign(*row, n.list().args[1].atom().value);
                }
                return true;
            });
            m.run(0, t.extra);
            m.require("cells");
            if (!m.valid()) {
                return std::nullopt;
            }
            std::ranges::move(unused, std::back_inserter(t.extra));
            documentationLayer(c, t.layer, l.head, path);
            const auto wrong = [&](const std::string& what) { c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "(stackup_table ...) " + what); };
            if (listed && std::ranges::all_of(t.columns, &board::TableColumn::hidden)) {
                wrong("shows none of its columns");
            }
            double width = 0.0;
            for (const auto& column : t.columns) {
                width += column.width;
            }
            if (width > widest) {
                wrong("has columns wider than 10000 mm together");
            }
            if (t.columnCount && *t.columnCount < 1) {
                wrong("must have a column_count of at least 1");
            }
            return t;
        }

        /// `(data [|] CHUNK... [|])`: base64 chunks, optionally between `|` atoms.
        bool imageData(Ctx& c, const List& l, const std::string& path, board::ImageItem& out) {
            std::vector<std::string> tokens;
            for (const auto& a : l.args) {
                if (!a.isAtom()) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "image data is base64 text, found " + describe(a));
                    return false;
                }
                tokens.push_back(a.atom().value);
            }
            out.dataDelimited = tokens.size() >= 2 && tokens.front() == "|" && tokens.back() == "|";
            if (out.dataDelimited) {
                tokens.erase(tokens.begin());
                tokens.pop_back();
            }
            for (const auto& t : tokens) {
                if (!isBase64(t)) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "image data chunk \"" + t + "\" is not base64");
                    return false;
                }
            }
            out.data = std::move(tokens);
            return true;
        }

        std::optional<board::ImageItem> image(Ctx& c, const List& l, const std::string& path) {
            board::ImageItem img;
            geo::RigidTransform position;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) { return assign(position.position, point(c, v, at)); });
            m.on("rotate", [&](const List& v, const std::string& at) {
                const auto degrees = singleNumber(c, v, at);
                if (degrees) {
                    position.angle = Angled::degrees(*degrees);
                }
                return degrees.has_value();
            });
            m.number("opacity", img.opacity);
            m.string("layer", img.layer());
            m.number("scale", img.scale);
            m.boolean("locked", img.locked(), /*legacy=*/true);
            m.on("data", [&](const List& v, const std::string& at) { return imageData(c, v, at, img); });
            m.uuid(img.uuid());
            customProperties(c, m, img.customProperties);
            m.run(0, img.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            img.setPosition(position);
            if (img.opacity) {
                img.opacity = std::clamp(*img.opacity, 0.0, 1.0);
            }
            return img;
        }

        std::optional<board::DimensionFormat> dimensionFormat(Ctx& c, const List& l, const std::string& path) {
            board::DimensionFormat f;
            Members m(c, l, path);
            m.string("prefix", f.prefix);
            m.string("suffix", f.suffix);
            m.integer("units", f.units);
            m.integer("units_format", f.unitsFormat);
            m.integer("precision", f.precision);
            m.string("override_value", f.overrideValue);
            m.boolean("suppress_zeroes", f.suppressZeroes, /*legacy=*/true);
            m.run(0, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        std::optional<board::DimensionStyle> dimensionStyle(Ctx& c, const List& l, const std::string& path) {
            board::DimensionStyle s;
            Members m(c, l, path);
            m.number("thickness", s.thickness);
            m.number("arrow_length", s.arrowLength);
            m.integer("text_position_mode", s.textPositionMode);
            m.on("arrow_direction", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                s.arrowDirection =
                    keyword<board::ArrowDirection>(c, v.args[0], at, {{"inward", board::ArrowDirection::Inward}, {"outward", board::ArrowDirection::Outward}});
                return s.arrowDirection.has_value();
            });
            m.number("extension_height", s.extensionHeight);
            m.integer("text_frame", s.textFrame);
            m.number("extension_offset", s.extensionOffset);
            m.boolean("keep_text_aligned", s.keepTextAligned, /*legacy=*/true);
            m.run(0, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        /// `(dimension (type TYPE) MEMBER...)`.  The format before typed dimensions,
        /// with the measured value as a positional argument, is not bound
        /// (std::nullopt without a report), so it is kept.
        std::optional<board::DimensionItem> dimension(Ctx& c, const List& l, const std::string& path) {
            if (!l.args.empty() && l.args[0].isAtom()) {
                return std::nullopt;
            }
            board::DimensionItem d;
            Members m(c, l, path);
            m.on("type", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                const auto type = keyword<board::DimensionType>(c, v.args[0], at,
                                                                {{"aligned", board::DimensionType::Aligned},
                                                                 {"orthogonal", board::DimensionType::Orthogonal},
                                                                 {"leader", board::DimensionType::Leader},
                                                                 {"center", board::DimensionType::Center},
                                                                 {"radial", board::DimensionType::Radial}});
                if (type) {
                    d.type = *type;
                }
                return type.has_value();
            });
            m.boolean("locked", d.locked, /*legacy=*/true);
            m.string("layer", d.layer);
            m.uuid(d.uuid);
            m.on("pts", [&](const List& v, const std::string& at) { return assign(d.points, points(c, v, at)); });
            m.number("height", d.height);
            m.integer("orientation", d.orientation);
            m.number("leader_length", d.leaderLength);
            m.on("gr_text", [&](const List& v, const std::string& at) {
                d.text = boardText(c, v, at);
                return d.text.has_value();
            });
            m.on("format", [&](const List& v, const std::string& at) {
                d.format = dimensionFormat(c, v, at);
                return d.format.has_value();
            });
            m.on("style", [&](const List& v, const std::string& at) {
                d.style = dimensionStyle(c, v, at);
                return d.style.has_value();
            });
            m.run(0, d.extra);
            m.require("type");
            if (!m.valid()) {
                return std::nullopt;
            }
            return d;
        }

        std::optional<board::TargetItem> target(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a target shape")) {
                return std::nullopt;
            }
            const auto shape = keyword<board::TargetShape>(c, l.args[0], path, {{"plus", board::TargetShape::Plus}, {"x", board::TargetShape::X}});
            if (!shape) {
                return std::nullopt;
            }
            board::TargetItem t;
            t.shape = *shape;
            Members m(c, l, path);
            m.on("at", [&c, &t](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    t.setPosition(geo::RigidTransform(*p));
                }
                return p.has_value();
            });
            m.number("size", t.size);
            m.number("width", t.width);
            m.string("layer", t.layer());
            m.boolean("locked", t.locked(), /*legacy=*/true);
            m.uuid(t.uuid());
            m.run(1, t.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// `(NAME A B)` as a vector.
        void vectorMember(Ctx& c, Members& m, std::string name, std::optional<Vector2d>& out) {
            m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    out = Vector2d{p->x(), p->y()};
                }
                return p.has_value();
            });
        }

        std::optional<board::BarcodeItem> barcode(Ctx& c, const List& l, const std::string& path) {
            board::BarcodeItem b;
            Members m(c, l, path);
            m.boolean("locked", b.locked(), /*legacy=*/false);
            m.on("at", [&](const List& v, const std::string& at) {
                std::optional<geo::RigidTransform> position = placement(c, v, at);
                if (position) {
                    b.setPosition(position.value());
                }
                return position.has_value();
            });
            m.string("layer", b.layer());
            m.on("size", [&c, &b](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    b.size = *p;
                }
                return p.has_value();
            });
            m.string("text", b.text);
            m.number("text_height", b.textHeight);
            m.on("type", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                std::optional<board::BarcodeType> type = keyword<board::BarcodeType>(c, v.args[0], at,
                                                        {{"code39", board::BarcodeType::Code39},
                                                         {"code128", board::BarcodeType::Code128},
                                                         {"datamatrix", board::BarcodeType::DataMatrix},
                                                         {"qr", board::BarcodeType::Qr},
                                                         {"microqr", board::BarcodeType::MicroQr}});
                if (type) {
                    b.type = type.value();
                }
                return type.has_value();
            });
            m.on("ecc_level", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                std::optional<board::BarcodeEccLevel> eccLevel = keyword<board::BarcodeEccLevel>(
                    c, v.args[0], at,
                    {{"L", board::BarcodeEccLevel::L}, {"M", board::BarcodeEccLevel::M}, {"Q", board::BarcodeEccLevel::Q}, {"H", board::BarcodeEccLevel::H}});
                if (eccLevel) {
                    b.eccLevel = eccLevel.value();
                }
                return eccLevel.has_value();
            });
            m.boolean("hide", b.hide, /*legacy=*/false);
            m.boolean("knockout", b.knockout, /*legacy=*/false);
            vectorMember(c, m, "margins", b.margins);
            m.uuid(b.uuid());
            customProperties(c, m, b.customProperties);
            m.run(0, b.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        /// `(member ITEM-UUID ANCHOR [VERTEX-INDEX])`
        std::optional<board::ConstraintMember> constraintMember(Ctx& c, const List& l, const std::string& path) {
            if (!arity(c, l, path, 2, 3)) {
                return std::nullopt;
            }
            const auto item = string(c, l.args[0], path);
            const auto anchor = keyword<board::ConstraintAnchor>(c, l.args[1], path,
                                                                 {{"whole", board::ConstraintAnchor::Whole},
                                                                  {"start", board::ConstraintAnchor::Start},
                                                                  {"end", board::ConstraintAnchor::End},
                                                                  {"mid", board::ConstraintAnchor::Mid},
                                                                  {"center", board::ConstraintAnchor::Center},
                                                                  {"radius", board::ConstraintAnchor::Radius},
                                                                  {"vertex", board::ConstraintAnchor::Vertex}});
            if (!item || !anchor) {
                return std::nullopt;
            }
            board::ConstraintMember member{Uuid(*item), *anchor, std::nullopt};
            if (l.args.size() == 3) {
                if (*anchor != board::ConstraintAnchor::Vertex) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "only a vertex member has an index");
                    return std::nullopt;
                }
                member.vertexIndex = integer(c, l.args[2], path);
                if (!member.vertexIndex) {
                    return std::nullopt;
                }
            }
            return member;
        }

        std::optional<board::ConstraintItem> constraint(Ctx& c, const List& l, const std::string& path) {
            board::ConstraintItem k;
            Members m(c, l, path);
            m.on("type", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                const auto type = keyword<board::ConstraintType>(c, v.args[0], at,
                                                                 {{"undefined", board::ConstraintType::Undefined},
                                                                  {"coincident", board::ConstraintType::Coincident},
                                                                  {"horizontal", board::ConstraintType::Horizontal},
                                                                  {"vertical", board::ConstraintType::Vertical},
                                                                  {"parallel", board::ConstraintType::Parallel},
                                                                  {"perpendicular", board::ConstraintType::Perpendicular},
                                                                  {"collinear", board::ConstraintType::Collinear},
                                                                  {"symmetric", board::ConstraintType::Symmetric},
                                                                  {"equal_length", board::ConstraintType::EqualLength},
                                                                  {"equal_radius", board::ConstraintType::EqualRadius},
                                                                  {"point_on_line", board::ConstraintType::PointOnLine},
                                                                  {"midpoint", board::ConstraintType::Midpoint},
                                                                  {"fixed_position", board::ConstraintType::FixedPosition},
                                                                  {"fixed_length", board::ConstraintType::FixedLength},
                                                                  {"concentric", board::ConstraintType::Concentric},
                                                                  {"fixed_radius", board::ConstraintType::FixedRadius},
                                                                  {"angular_dimension", board::ConstraintType::AngularDimension},
                                                                  {"tangent", board::ConstraintType::Tangent},
                                                                  {"arc_angle", board::ConstraintType::ArcAngle}});
                if (type) {
                    k.type = *type;
                }
                return type.has_value();
            });
            m.uuid(k.uuid);
            m.on("members", [&](const List& v, const std::string& at) {
                std::size_t index = 0;
                for (const auto& n : v.args) {
                    if (!n.isList() || n.list().head != "member") {
                        c.pc.report(ErrorCode::InvalidValue, where(at, n.position()), "(members ...) contains member records, found " + describe(n));
                        return false;
                    }
                    auto member = constraintMember(c, n.list(), at + "/member[" + std::to_string(index++) + "]");
                    if (!member) {
                        return false;
                    }
                    k.members.push_back(std::move(*member));
                }
                return true;
            });
            m.number("value", k.value);
            m.boolean("driving", k.driving, /*legacy=*/false);
            customProperties(c, m, k.customProperties);
            m.run(0, k.extra);
            m.require("type");
            if (!m.valid()) {
                return std::nullopt;
            }
            return k;
        }

        std::optional<board::GridItem> gridItem(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a grid kind")) {
                return std::nullopt;
            }
            const auto kind = keyword<board::GridKind>(c, l.args[0], path, {{"xy", board::GridKind::Cartesian}, {"polar", board::GridKind::Polar}});
            if (!kind) {
                return std::nullopt;
            }
            board::GridItem g;
            g.kind = *kind;
            Members m(c, l, path);
            m.on("at", [&c, &g](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    g.setPosition(geo::RigidTransform(*p));
                }
                return p.has_value();
            });
            vectorMember(c, m, "extent", g.extent);
            vectorMember(c, m, "spacing", g.spacing);
            m.angle("angle", g.angle);
            m.integer("priority", g.priority);
            m.integer("tick_interval", g.tickInterval);
            m.on("affects", [&](const List& v, const std::string& at) {
                board::GridAffects a;
                Members am(c, v, at);
                std::optional<bool> cursor = false;
                std::optional<bool> routing = false;
                std::optional<bool> placement = false;
                am.boolean("cursor", cursor, /*legacy=*/false);
                am.boolean("routing", routing, /*legacy=*/false);
                am.boolean("placement", placement, /*legacy=*/false);
                if (cursor) {
                    a.cursor = cursor.value();
                }
                if (routing) {
                    a.routing = routing.value();
                }
                if (placement) {
                    a.placement = placement.value();
                }
                am.run(0, a.extra);
                if (!am.valid()) {
                    return false;
                }
                g.affects = std::move(a);
                return true;
            });
            m.boolean("locked", g.locked(), /*legacy=*/false);
            m.uuid(g.uuid());
            customProperties(c, m, g.customProperties);
            m.run(1, g.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return g;
        }

        /// `(span all|START END [backdrill] [npth])`
        std::optional<board::DrillMapSpan> drillMapSpan(Ctx& c, const List& l, const std::string& path) {
            board::DrillMapSpan s;
            std::size_t i = 0;
            if (!l.args.empty() && l.args[0].isAtom() && !l.args[0].atom().quoted && l.args[0].atom().value == "all") {
                i = 1;
            } else {
                if (!arity(c, l, path, 2, 4)) {
                    return std::nullopt;
                }
                s.startLayer = string(c, l.args[0], path);
                s.endLayer = string(c, l.args[1], path);
                if (!s.startLayer || !s.endLayer) {
                    return std::nullopt;
                }
                i = 2;
            }
            for (; i < l.args.size(); ++i) {
                const auto flag = keyword<bool>(c, l.args[i], path, {{"backdrill", true}, {"npth", false}});
                if (!flag) {
                    return std::nullopt;
                }
                (*flag ? s.backdrill : s.npth) = true;
            }
            return s;
        }

        std::optional<board::DrillMapItem> drillMap(Ctx& c, const List& l, const std::string& path) {
            board::DrillMapItem d;
            Members m(c, l, path);
            m.uuid(d.uuid());
            m.boolean("locked", d.locked(), /*legacy=*/false);
            m.string("layer", d.layer());
            m.on("offset", [&c, &d](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    d.setPosition(geo::RigidTransform(*p));
                }
                return p.has_value();
            });
            m.number("size", d.size);
            m.on("span", [&](const List& v, const std::string& at) {
                std::optional<board::DrillMapSpan> span = drillMapSpan(c, v, at);
                if (span) {
                    d.span = span.value();
                }
                return span.has_value();
            });
            m.boolean("outline_slots", d.outlineSlots, /*legacy=*/false);
            m.boolean("guide_cross", d.guideCross, /*legacy=*/false);
            m.run(0, d.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            documentationLayer(c, d.layer(), l.head, path);
            return d;
        }

        std::optional<board::GeneratedItem> generated(Ctx& c, const List& l, const std::string& path) {
            board::GeneratedItem g;
            std::optional<std::string> type;
            Members m(c, l, path);
            m.uuid(g.uuid);
            m.string("type", type);
            m.string("name", g.name);
            m.string("layer", g.layer);
            m.boolean("locked", g.locked, /*legacy=*/false);
            m.on("members", [&](const List& v, const std::string& at) {
                auto members = uuidList(c, v, at);
                if (members) {
                    g.members = std::move(*members);
                }
                return members.has_value();
            });
            m.run(0, g.extra);
            m.require("type");
            if (!m.valid()) {
                return std::nullopt;
            }
            g.type = std::move(*type);
            return g;
        }

        std::optional<VariantField> variantField(Ctx& c, const List& l, const std::string& path) {
            VariantField f;
            std::optional<std::string> name;
            std::optional<std::string> value;
            Members m(c, l, path);
            m.string("name", name);
            m.string("value", value);
            m.run(0, f.extra);
            m.require("name");
            m.require("value");
            if (!m.valid()) {
                return std::nullopt;
            }
            f.name = std::move(*name);
            f.value = std::move(*value);
            return f;
        }

        std::optional<board::FootprintVariant> footprintVariant(Ctx& c, const List& l, const std::string& path) {
            board::FootprintVariant v;
            std::optional<std::string> name;
            Members m(c, l, path);
            m.string("name", name);
            m.boolean("dnp", v.dnp, /*legacy=*/false);
            m.boolean("exclude_from_bom", v.excludeFromBom, /*legacy=*/false);
            m.boolean("exclude_from_pos_files", v.excludeFromPositionFiles, /*legacy=*/false);
            m.boolean("exclude_from_sim", v.excludeFromSimulation, /*legacy=*/true);
            m.on(
                "field",
                [&](const List& f, const std::string& at) {
                    auto field = variantField(c, f, at);
                    if (field) {
                        v.fields.push_back(std::move(*field));
                    }
                    return field.has_value();
                },
                /*repeatable=*/true);
            m.run(0, v.extra);
            m.require("name");
            if (!m.valid()) {
                return std::nullopt;
            }
            v.name = std::move(*name);
            return v;
        }

        /// `(attr ...)`, with the legacy `virtual` read as its two current atoms.
        std::optional<StringList> footprintAttributes(Ctx& c, const List& l, const std::string& path) {
            auto atoms = stringList(c, l, path);
            if (!atoms) {
                return std::nullopt;
            }
            StringList out;
            const auto add = [&out](const std::string& a) {
                if (std::ranges::find(out, a) == out.end()) {
                    out.push_back(a);
                }
            };
            for (const auto& a : *atoms) {
                if (a == "virtual") {
                    add("exclude_from_pos_files");
                    add("exclude_from_bom");
                } else {
                    add(a);
                }
            }
            return out;
        }

        std::optional<board::FootprintText> footprintText(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a role") || !positional(c, l, path, 1, "the text")) {
                return std::nullopt;
            }
            board::FootprintText t;
            const auto role = keyword<board::TextRole>(
                c, l.args[0], path, {{"reference", board::TextRole::Reference}, {"value", board::TextRole::Value}, {"user", board::TextRole::User}});
            if (!role) {
                return std::nullopt;
            }
            t.role = *role;
            t.attributes.text.text = l.args[1].atom().value;
            Members m(c, l, path);
            m.on("at", [&c, &t](const List& at, const std::string& p) {
                const auto v = placement(c, at, p);
                if (v) {
                    t.position = *v;
                }
                return v.has_value();
            });
            textMembers(c, m, t.attributes);
            m.run(2, t.extra);
            settleEffectsHide(c, t.attributes, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        std::optional<board::FootprintProperty> footprintProperty(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a property name") || !positional(c, l, path, 1, "a property value")) {
                return std::nullopt;
            }
            board::FootprintProperty p;
            p.name = l.args[0].atom().value;
            p.attributes.text.text = l.args[1].atom().value;
            Members m(c, l, path);
            m.on("at", [&c, &p](const List& at, const std::string& ps) {
                const auto v = placement(c, at, ps);
                if (v) {
                    p.position = geo::RigidTransform(*v);
                }
                return v.has_value();
            });
            textMembers(c, m, p.attributes);
            m.run(2, p.extra);
            settleEffectsHide(c, p.attributes, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        /// A `footprint` record: the definition, and the members that place it on
        /// a board.
        std::optional<board::FootprintInstanceItem> footprint(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a library identifier")) {
                return std::nullopt;
            }
            board::FootprintInstanceItem instance;
            board::FootprintContent& f = instance.footprint;
            f.libraryId = l.args[0].atom().value;

            // Member forms of the footprint itself.
            Members m(c, l, path);
            m.integer("version", f.version);
            m.generator(f.generator);
            m.string("layer", instance.layer());
            m.uuid(instance.uuid());
            m.on("at", [&](const List& v, const std::string& at) {
                // Older boards have their `at` placement converted by the upgrade
                // pass, so one reaching here is in a current-format board.
                c.pc.report(ErrorCode::InvalidValue, where(at, v.position),
                            "(at ...) is the footprint placement used before format " + std::to_string(board::versions::footprintTransform) +
                                "; current boards use (transform ...)");
                return false;
            });
            m.on("transform", [&](const List& v, const std::string& at) {
                std::optional<geo::SimilarityTransform> t = transform(c, v, at);
                if (t) {
                    instance.setTransform(t.value());
                }
                return t.has_value();
            });
            m.boolean("locked", instance.locked(), /*legacy=*/true);
            m.boolean("placed", instance.placed, /*legacy=*/true);
            m.string("descr", f.description);
            m.string("tags", f.tags);
            m.string("path", instance.path);
            m.string("sheetname", instance.sheetname);
            m.string("sheetfile", instance.sheetfile);
            m.on("attr", [&](const List& v, const std::string& at) -> bool {
                return assign(f.attributes, footprintAttributes(c, v, at));
            });
            m.strings("private_layers", f.privateLayers);
            m.number("height", f.height);
            m.strings("net_tie_pad_groups", f.netTiePadGroups);
            m.boolean("duplicate_pad_numbers_are_jumpers", f.duplicatePadNumbersAreJumpers, /*legacy=*/false);
            m.on("jumper_pad_groups", [&](const List& v, const std::string& at) -> bool {
                return assign(f.jumperPadGroups, jumperPadGroups(c, v, at));
            });
            m.number("solder_mask_margin", f.solderMaskMargin);
            m.number("solder_paste_margin", f.solderPasteMargin);
            m.number("solder_paste_margin_ratio", f.solderPasteMarginRatio);
            m.number("clearance", f.clearance);
            zoneConnection(c, m, f.zoneConnect);
            m.on("component_classes", [&](const List& v, const std::string& at) -> bool {
                return assign(f.componentClasses, namedValues(c, v, at, "class"));
            });
            m.boolean("embedded_fonts", f.embeddedFonts, /*legacy=*/false);
            m.on("stackup", [&](const List& v, const std::string& at) -> bool {
                return assign(f.stackup, namedValues(c, v, at, "layer"));
            });
            m.on("units", [&](const List& v, const std::string& at) -> bool {
                return assign(f.units, footprintUnits(c, v, at));
            });
            customProperties(c, m, f.customProperties);

            // Children: typed where possible, everything else kept in place.
            m.on(
                "property",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, board::FootprintProperty>(c, f.items, Node(v), [&] { return footprintProperty(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "fp_text",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, board::FootprintText>(c, f.items, Node(v), [&] { return footprintText(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "pad",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, board::PadItem>(c, f.items, Node(v), [&] { return pad(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "zone",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, board::ZoneItem>(c, f.items, Node(v), [&] { return zone(c, v, at, f.zoneFills, f.items.size()); });
                    return true;
                },
                true);
            m.on(
                "group",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, GroupItem>(c, f.items, Node(v), [&] { return group(c, v, at, /*presenceLocked=*/false); });
                    return true;
                },
                true);
            m.on(
                "model",
                [&](const List& v, const std::string& at) {
                    if (!v.args.empty() && v.args[0].isList() && v.args[0].list().head == "type") {
                        // A typed 3D body: `extruded` is typed; a type not yet known
                        // is kept as it is.  Neither is a path model.
                        bindItem<board::FootprintItem, board::ExtrudedBody>(c, f.items, Node(v), [&] { return extrudedBody(c, v, at); });
                        return true;
                    }
                    bindItem<board::FootprintItem, board::Model3D>(c, f.items, Node(v), [&] { return model(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "point",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, board::ReferencePointItem>(c, f.items, Node(v), [&] { return referencePoint(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "variant",
                [&](const List& v, const std::string& at) {
                    bindItem<board::FootprintItem, board::FootprintVariant>(c, f.items, Node(v), [&] { return footprintVariant(c, v, at); });
                    return true;
                },
                true);
            const auto child = [&](std::string head, auto bind) {
                using T = typename std::invoke_result_t<decltype(bind), const List&, const std::string&>::value_type;
                m.on(
                    std::move(head),
                    [&c, &f, bind](const List& v, const std::string& at) {
                        bindItem<board::FootprintItem, T>(c, f.items, Node(v), [&] { return bind(v, at); });
                        return true;
                    },
                    true);
            };
            child("fp_text_box", [&c](const List& v, const std::string& at) { return textBox(c, v, at); });
            child("table", [&c](const List& v, const std::string& at) { return table(c, v, at); });
            child("image", [&c](const List& v, const std::string& at) { return image(c, v, at); });
            child("dimension", [&c](const List& v, const std::string& at) { return dimension(c, v, at); });
            child("barcode", [&c](const List& v, const std::string& at) { return barcode(c, v, at); });
            child("constraint", [&c](const List& v, const std::string& at) { return constraint(c, v, at); });
            m.on("embedded_files", [&](const List& v, const std::string& at) -> bool {
                return assign(f.embeddedFiles, embeddedFiles(c, v, at));
            });
            static constexpr std::array<std::string_view, 8> kinds = {"line", "rect", "circle", "arc", "poly", "curve", "ellipse", "ellipse_arc"};
            for (const std::string_view kind : kinds) {
                const std::string head = "fp_" + std::string(kind);
                m.on(
                    head,
                    [&c, &f, head](const List& v, const std::string& at) {
                        const auto shape = graphicShape(head, "fp_");
                        bindItem<board::FootprintItem, board::ShapeItem>(c, f.items, Node(v), [&] { return graphic(c, v, at, *shape); });
                        return true;
                    },
                    true);
            }
            // Children no handler claims are kept verbatim at their position.
            m.run(1, [&f](const Node& node) { f.items.push_back(keptAs<board::FootprintItem>(node)); });
            if (!m.valid()) {
                return std::nullopt;
            }
            return instance;
        }

        // --- header forms --------------------------------------------------------------

        /// The members of one stackup section; `first` also accepts the layer's
        /// `type`.
        bool stackupSection(Ctx& c, const List& section, const std::string& path, board::StackupSublayer& out, std::optional<std::string>* type) {
            Members m(c, section, path);
            if (type != nullptr) {
                m.string("type", *type);
            }
            m.string("color", out.color);
            m.on("thickness", [&](const List& v, const std::string& at) {
                if (v.args.size() == 2 && v.args[1].isAtom() && !v.args[1].atom().quoted && v.args[1].atom().value == "locked") {
                    out.thickness = number(c, v.args[0], at);
                    out.thicknessLocked = true;
                } else {
                    out.thickness = singleNumber(c, v, at);
                }
                return out.thickness.has_value();
            });
            m.string("material", out.material);
            m.number("epsilon_r", out.epsilonR);
            m.number("loss_tangent", out.lossTangent);
            m.number("spec_frequency", out.specificationFrequency);
            m.on("dielectric_model", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                out.dielectricModel = keyword<board::DielectricModel>(
                    c, v.args[0], at, {{"constant", board::DielectricModel::Constant}, {"djordjevic_sarkar", board::DielectricModel::DjordjevicSarkar}});
                return out.dielectricModel.has_value();
            });
            m.run(0, out.extra);
            return m.valid();
        }

        /// `(layer NAME (type TYPE) MEMBER... [addsublayer MEMBER...]...)`
        std::optional<board::StackupLayer> stackupLayer(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a layer name")) {
                return std::nullopt;
            }
            board::StackupLayer layer;
            layer.name = l.args[0].atom().value;
            // Split the members into sections at each bare `addsublayer`.
            std::vector<List> sections(1, List(l.head));
            for (std::size_t i = 1; i < l.args.size(); ++i) {
                const Node& a = l.args[i];
                if (a.isAtom() && !a.atom().quoted && a.atom().value == "addsublayer") {
                    sections.emplace_back(l.head);
                    sections.back().position = a.position();
                    continue;
                }
                sections.back().args.push_back(a);
            }
            sections.front().position = l.position;
            bool ok = stackupSection(c, sections.front(), path, layer.properties, &layer.type);
            for (std::size_t i = 1; i < sections.size(); ++i) {
                board::StackupSublayer sub;
                ok = stackupSection(c, sections[i], path + "/addsublayer[" + std::to_string(i - 1) + "]", sub, nullptr) && ok;
                layer.sublayers.push_back(std::move(sub));
            }
            if (!ok) {
                return std::nullopt;
            }
            return layer;
        }

        std::optional<board::Stackup> stackup(Ctx& c, const List& l, const std::string& path) {
            board::Stackup s;
            Members m(c, l, path);
            m.on(
                "layer",
                [&](const List& v, const std::string& at) {
                    auto layer = stackupLayer(c, v, at);
                    if (layer) {
                        s.layers.push_back(std::move(*layer));
                    }
                    return layer.has_value();
                },
                /*repeatable=*/true);
            m.string("copper_finish", s.copperFinish);
            m.boolean("dielectric_constraints", s.dielectricConstraints, /*legacy=*/false);
            m.on("edge_connector", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                s.edgeConnector = keyword<board::EdgeConnector>(
                    c, v.args[0], at, {{"no", board::EdgeConnector::No}, {"yes", board::EdgeConnector::Yes}, {"bevelled", board::EdgeConnector::Bevelled}});
                return s.edgeConnector.has_value();
            });
            m.boolean("castellated_pads", s.castellatedPads, /*legacy=*/false);
            m.boolean("edge_plating", s.edgePlating, /*legacy=*/false);
            m.run(0, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        /// `(tenting (front B) (back B))`, or the older `(tenting [front] [back])`.
        std::optional<board::ViaProtection> viaProtection(Ctx& c, const List& l, const std::string& path) {
            board::ViaProtection v;
            if (std::ranges::all_of(l.args, [](const Node& a) { return a.isAtom() && !a.atom().quoted; })) {
                v.front = false;
                v.back = false;
                for (const auto& a : l.args) {
                    const std::string& side = a.atom().value;
                    if (side == "front") {
                        v.front = true;
                    } else if (side == "back") {
                        v.back = true;
                    } else if (side != "none") {
                        c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "\"" + side + "\" is not a side (expected front, back or none)");
                        return std::nullopt;
                    }
                }
                return v;
            }
            Members m(c, l, path);
            m.boolean("front", v.front, /*legacy=*/false);
            m.boolean("back", v.back, /*legacy=*/false);
            m.run(0, v.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return v;
        }

        /// The `(tolerance ...)` list of a `(drill_symbol_profile ...)`: its
        /// class defaults and exact diameter overrides, in file order.  None,
        /// having reported, for a profile whose list is not of the documented
        /// layout, so that the profile is kept verbatim with it.
        std::optional<board::DrillTolerances> drillTolerances(Ctx& c, const List& profile, const std::string& path) {
            const List* list = nullptr;
            for (const auto& a : profile.args) {
                if (a.isList() && a.list().head == "tolerance") {
                    if (list) {
                        c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "a drill symbol profile holds at most one tolerance list");
                        return std::nullopt;
                    }
                    list = &a.list();
                }
            }
            if (!list) {
                return std::nullopt;
            }
            board::DrillTolerances out;
            const auto report = [&](const Node& at, const std::string& detail) {
                c.pc.report(ErrorCode::InvalidValue, where(path, at.position()), detail);
            };
            for (const auto& child : list->args) {
                if (child.isComment()) {
                    out.extra.push_back(keep(child));
                    continue;
                }
                const auto* entry = child.isList() ? &child.list() : nullptr;
                if (!entry || (entry->head != "plated" && entry->head != "non_plated" && entry->head != "drill")) {
                    report(child, "a tolerance entry is `(plated PLUS MINUS)`, `(non_plated PLUS MINUS)` or `(drill CLASS DIAMETER PLUS MINUS)`, found " +
                                      describe(child));
                    return std::nullopt;
                }
                const bool drilled = entry->head == "drill";
                if (entry->args.size() != (drilled ? 4U : 2U)) {
                    report(*entry,
                           "(" + entry->head + " ...) takes " + std::to_string(drilled ? 4 : 2) + " values, found " + std::to_string(entry->args.size()));
                    return std::nullopt;
                }
                // The input signs are ignored: both deviations are magnitudes.
                auto magnitude = [&](std::size_t i, const std::string& what) -> std::optional<double> {
                    if (!entry->args[i].isAtom()) {
                        report(entry->args[i], "the " + what + " of a tolerance entry is a number, found " + describe(entry->args[i]));
                        return std::nullopt;
                    }
                    const auto value = number(c, entry->args[i], path + "/tolerance/" + entry->head);
                    return value ? std::optional(std::abs(*value)) : std::nullopt;
                };
                board::DrillTolerances::Entry made;
                made.plated = entry->head != "non_plated";
                std::optional<double> diameter;
                if (drilled) {
                    const auto& klass = entry->args[0];
                    if (!klass.isAtom() || klass.atom().quoted || (klass.atom().value != "plated" && klass.atom().value != "non_plated")) {
                        report(klass, "a drill tolerance override names the bare `plated` or `non_plated`, found " + describe(klass));
                        return std::nullopt;
                    }
                    made.plated = klass.atom().value == "plated";
                    diameter = magnitude(1, "diameter");
                }
                const auto plus = magnitude(drilled ? 2 : 0, "plus deviation");
                const auto minus = magnitude(drilled ? 3 : 1, "minus deviation");
                if (!plus || !minus || (drilled && !diameter)) {
                    return std::nullopt;
                }
                made.diameter = diameter;
                made.deviation.plus = *plus;
                made.deviation.minus = *minus;
                out.entries.push_back(std::move(made));
            }
            return out;
        }

        std::optional<board::Setup> setup(Ctx& c, const List& l, const std::string& path) {
            board::Setup s;
            Members m(c, l, path);
            m.on("stackup", [&](const List& v, const std::string& at) {
                s.stackup = stackup(c, v, at);
                return s.stackup.has_value();
            });
            m.number("pad_to_mask_clearance", s.padToMaskClearance);
            m.number("solder_mask_min_width", s.solderMaskMinWidth);
            m.number("solder_mask_to_copper_clearance", s.solderMaskToCopperClearance);
            m.number("pad_to_paste_clearance", s.padToPasteClearance);
            m.number("pad_to_paste_clearance_ratio", s.padToPasteClearanceRatio);
            m.boolean("allow_soldermask_bridges_in_footprints", s.allowSoldermaskBridgesInFootprints, /*legacy=*/false);
            const auto protection = [&](std::string head, std::optional<board::ViaProtection>& out) {
                m.on(std::move(head), [&c, &out](const List& v, const std::string& at) {
                    out = viaProtection(c, v, at);
                    return out.has_value();
                });
            };
            protection("tenting", s.tenting);
            protection("covering", s.covering);
            protection("plugging", s.plugging);
            m.boolean("capping", s.capping, /*legacy=*/false);
            m.boolean("filling", s.filling, /*legacy=*/false);
            m.on("zone_defaults", [&](const List& v, const std::string& at) {
                board::ZoneDefaults d;
                Members zm(c, v, at);
                zm.on(
                    "property",
                    [&](const List& pv, const std::string& pat) {
                        auto p = zoneLayerProperties(c, pv, pat);
                        if (!p) {
                            return false;
                        }
                        // The first record for a layer is the one that
                        // applies; a later one is kept as it is.
                        if (std::ranges::any_of(d.layerProperties, [&](const auto& q) { return q.layer == p->layer; })) {
                            d.extra.push_back(keep(Node(pv)));
                        } else {
                            d.layerProperties.push_back(std::move(*p));
                        }
                        return true;
                    },
                    /*repeatable=*/true);
                zm.run(0, d.extra);
                if (!zm.valid()) {
                    return false;
                }
                s.zoneDefaults = std::move(d);
                return true;
            });
            m.on("aux_axis_origin", [&](const List& v, const std::string& at) {
                s.auxiliaryAxisOrigin = point(c, v, at);
                return s.auxiliaryAxisOrigin.has_value();
            });
            m.on("grid_origin", [&](const List& v, const std::string& at) {
                s.gridOrigin = point(c, v, at);
                return s.gridOrigin.has_value();
            });
            m.on("drill_symbol_profile", [&](const List& v, const std::string& at) {
                // The profile is kept as read; its tolerance list is typed and
                // taken out of the kept record when it is of the layout.
                List profile = v;
                if (const auto tolerances = drillTolerances(c, profile, at)) {
                    std::erase_if(profile.args, [](const Node& n) { return n.isList() && n.list().head == "tolerance"; });
                    s.drillTolerances = std::move(tolerances);
                }
                s.extra.push_back(keep(Node(std::move(profile))));
                return true;
            });
            m.run(0, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        std::optional<board::GeneralSettings> general(Ctx& c, const List& l, const std::string& path) {
            board::GeneralSettings g;
            Members m(c, l, path);
            m.number("thickness", g.thickness);
            m.boolean("legacy_teardrops", g.legacyTeardrops, /*legacy=*/true);
            m.run(0, g.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return g;
        }

        std::optional<std::vector<board::LayerDefinition>> layerDefinitions(Ctx& c, const List& l, const std::string& path) {
            std::vector<board::LayerDefinition> out;
            std::set<std::string> names;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + std::to_string(i);
                if (!n.isList()) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, n.position()), "(layers ...) contains layer entries, found " + describe(n));
                    return std::nullopt;
                }
                const List& e = n.list();
                board::LayerDefinition def;
                // The head of an entry is its numeric ID.
                const auto id = integer(c, Node(Atom{e.head, false, e.position}), at);
                if (!id || !arity(c, e, at, 2, 3)) {
                    return std::nullopt;
                }
                def.id = *id;
                def.name = e.args[0].atom().value;
                const auto type = keyword<board::LayerType>(c, e.args[1], at,
                                                            {{"signal", board::LayerType::Signal},
                                                             {"power", board::LayerType::Power},
                                                             {"mixed", board::LayerType::Mixed},
                                                             {"jumper", board::LayerType::Jumper},
                                                             {"auxiliary", board::LayerType::Auxiliary},
                                                             {"front", board::LayerType::Front},
                                                             {"back", board::LayerType::Back},
                                                             {"user", board::LayerType::User}});
                if (!type) {
                    return std::nullopt;
                }
                def.type = *type;
                if (e.args.size() == 3) {
                    const Atom& last = e.args[2].atom();
                    if (!last.quoted && last.value == "hide") {
                        def.hidden = true;
                    } else {
                        def.displayName = last.value;
                    }
                }
                if (!names.insert(def.name).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, e.position), "layer \"" + def.name + "\" is defined more than once");
                    return std::nullopt;
                }
                out.push_back(std::move(def));
            }
            return out;
        }

        // --- upgrading older boards ----------------------------------------------------
        //
        // An older board is rewritten, as a tree, into the current format before it
        // is bound, so the model only ever holds current-format data.  Every rule
        // here is selected by the declared version.

        /// Legacy arc `(start CX CY) (end SX SY) (angle A)` -> start/mid/end.
        void upgradeArc(Ctx& c, List& arc, const std::string& path) {
            if (childIndex(arc, "mid")) {
                c.pc.report(ErrorCode::InvalidValue, where(path, arc.position),
                            "an arc in a board of format " + std::to_string(c.version) + " uses the legacy centre/start/angle layout and has no (mid ...)");
                return;
            }
            const auto si = childIndex(arc, "start");
            const auto ei = childIndex(arc, "end");
            const auto ai = childIndex(arc, "angle");
            if (!si || !ei || !ai) {
                c.pc.report(ErrorCode::MissingRequiredField, where(path, arc.position), "a legacy arc requires (start CX CY), (end SX SY) and (angle A)");
                return;
            }
            const auto centre = point(c, arc.args[*si].list(), path + "/start");
            const auto start = point(c, arc.args[*ei].list(), path + "/end");
            const auto sweep = singleNumber(c, arc.args[*ai].list(), path + "/angle");
            if (!centre || !start || !sweep) {
                return;
            }
            // The sweep is not an ordinary rotation: positive runs clockwise on
            // screen, the opposite way to rotate().
            const Angled sweepAngle = Angled::degrees(-*sweep);
            const Point2d mid = rotate(*start, *centre, sweepAngle / 2.0);
            const Point2d end = rotate(*start, *centre, sweepAngle);
            const auto startPosition = arc.args[*si].position();
            const auto endPosition = arc.args[*ei].position();
            arc.args[*si] = Node(pointList("start", *start, startPosition));
            arc.args[*ei] = Node(pointList("end", end, endPosition));
            arc.args.erase(arc.args.begin() + static_cast<std::ptrdiff_t>(*ai));
            arc.args.insert(arc.args.begin() + static_cast<std::ptrdiff_t>(*si) + 1, Node(pointList("mid", mid, {})));
        }

        /// Legacy graphic `(width W)` -> `(stroke (width W) (type solid))`.
        void upgradeWidth(Ctx& c, List& shape, const std::string& path) {
            const auto wi = childIndex(shape, "width");
            if (!wi) {
                return;
            }
            if (childIndex(shape, "stroke")) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path, shape.position),
                            "a graphic in a board of format " + std::to_string(c.version) +
                                " gives its line width with (width ...), so it cannot also have (stroke ...)");
                return;
            }
            const auto width = singleNumber(c, shape.args[*wi].list(), path + "/width");
            if (!width) {
                return;
            }
            List stroke("stroke");
            stroke.position = shape.args[*wi].position();
            List w("width");
            w.number(*width);
            stroke.add(std::move(w));
            List type("type");
            type.symbol("solid");  // legacy width has no dash style
            stroke.add(std::move(type));
            shape.args[*wi] = Node(std::move(stroke));
        }

        /// From fontBaseThickness, a bold stroke font's `thickness` is its base
        /// width; the model (and the written format) hold the rendered width: base
        /// width times 1.6, to the nearest integer number of nanometres (internal
        /// board units).  A font without a `face`, or with `KiCad Font` or `Default
        /// Font`, is a stroke font; other faces are outline fonts.
        void renderedBoldThickness(Ctx& c, List& font, const std::string& path) {
            bool bold = false;
            for (const auto& a : font.args) {
                if (a.isAtom() && !a.atom().quoted && a.atom().value == "bold") {
                    bold = true;
                } else if (a.isList() && a.list().head == "bold") {
                    bold = a.list().args.empty() ||
                           (a.list().args[0].isAtom() && (a.list().args[0].atom().value == "yes" || a.list().args[0].atom().value == "true"));
                }
            }
            const auto ti = childIndex(font, "thickness");
            if (const auto fi = childIndex(font, "face")) {
                const List& face = font.args[*fi].list();
                const bool stroke = face.args.size() == 1 && face.args[0].isAtom() &&
                                    (face.args[0].atom().value == "KiCad Font" || face.args[0].atom().value == "Default Font");
                if (!stroke) {
                    return;  // an outline font
                }
            }
            if (!bold || !ti) {
                return;
            }
            List& thickness = qicad::get<List>(font.args[*ti].value);
            const auto base = singleNumber(c, thickness, path + "/thickness");
            if (!base) {
                return;
            }
            const auto position = thickness.position;
            thickness = List("thickness");
            thickness.position = position;
            thickness.number(std::round(*base * 1.6 * 1e6) / 1e6);
        }

        /// From imageScale an image's scale is relative to its corrected PPI; the
        /// model (and the written format) hold it relative to the legacy PPI: scale
        /// times legacy PPI over corrected PPI.  A missing scale is 1.
        void legacyImageScale(Ctx& c, List& image, const std::string& path) {
            const auto di = childIndex(image, "data");
            if (!di) {
                return;
            }
            std::string base64;
            for (const auto& a : image.args[*di].list().args) {
                if (a.isAtom() && a.atom().value != "|") {
                    base64 += a.atom().value;
                }
            }
            const auto bytes = detail::decodeBase64(base64);
            const auto ppi = detail::imagePpi(bytes ? detail::imageResolution(*bytes, /*bmp=*/true) : std::nullopt);
            if (ppi.corrected == ppi.legacy) {
                return;
            }
            double scale = 1.0;
            const auto si = childIndex(image, "scale");
            if (si) {
                const auto v = singleNumber(c, image.args[*si].list(), path + "/scale");
                if (!v) {
                    return;
                }
                scale = *v;
            }
            List converted("scale");
            converted.number(scale * static_cast<double>(ppi.legacy) / static_cast<double>(ppi.corrected));
            if (si) {
                converted.position = image.args[*si].position();
                image.args[*si] = Node(std::move(converted));
            } else {
                image.add(std::move(converted));
            }
        }

        /// Legacy object net reference -> `(net "NAME")`.  A code-only reference in
        /// a footprint-library file, which has no net table, is left as it is.
        void upgradeNet(Ctx& c, List& net, const std::string& path, bool inPad) {
            const auto fail = [&](ErrorCode code, const std::string& detail) {
                c.pc.report(code, where(path, net.position), detail);
            };
            const std::string document = c.library ? "footprint file" : "board";
            const std::size_t expected = inPad ? 2 : 1;
            if (net.args.size() != expected) {
                fail(ErrorCode::InvalidDimensions, std::string("a ") + (inPad ? "pad" : "non-pad object") + " net reference in a " + document + " of format " +
                                                       std::to_string(c.version) + " is " + (inPad ? "(net CODE NAME)" : "(net CODE)"));
                return;
            }
            const auto code = integer(c, net.args[0], path);
            if (!code) {
                return;
            }
            if (c.library) {
                // There is no net table: a pad keeps the name it gives, never the
                // code.  The caller drops another object's code-only reference.
                if (!inPad) {
                    return;
                }
                if (!net.args[1].isAtom()) {
                    fail(ErrorCode::TypeMismatch, "expected a net name, found " + describe(net.args[1]));
                    return;
                }
                const std::string name = net.args[1].atom().value;
                net.args.clear();
                net.string(name);
                return;
            }
            const auto def = c.nets.find(*code);
            if (def == c.nets.end()) {
                fail(ErrorCode::InvalidValue, "net code " + std::to_string(*code) + " is not defined by the board");
                return;
            }
            if (inPad) {
                if (!net.args[1].isAtom() || net.args[1].atom().value != def->second) {
                    fail(ErrorCode::InvalidValue,
                         "net code " + std::to_string(*code) + " is \"" + def->second + "\" on the board, not " + describe(net.args[1]));
                    return;
                }
            }
            net.args.clear();
            net.string(def->second);
        }

        /// Walk the tree applying the version-selected conversions of nested forms.
        void upgradeNested(Ctx& c, List& l, const std::string& path, bool isRoot) {
            std::map<std::string, std::size_t> counts;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                if (c.pc.failed()) {
                    return;
                }
                Node& child = l.args[i];
                if (!child.isList()) {
                    continue;
                }
                List& sub = qicad::get<List>(child.value);
                const std::string at = path + "/" + sub.head + "[" + std::to_string(counts[sub.head]++) + "]";
                if (isRoot && sub.head == "footprint") {
                    continue;  // upgraded at its own effective version
                }
                if (sub.head == "net" && !isRoot && c.version < board::versions::nameNetReferences) {
                    if (c.library && l.head != "pad") {
                        // A code-only reference in a footprint file has no net table
                        // to resolve it, and a footprint file's net assignments are
                        // board-instance data: it is dropped.
                        l.args.erase(l.args.begin() + static_cast<std::ptrdiff_t>(i--));
                        continue;
                    }
                    upgradeNet(c, sub, at, l.head == "pad");
                    continue;
                }
                if ((sub.head == "gr_arc" || sub.head == "fp_arc") && c.version <= board::versions::lastLegacyArcs) {
                    upgradeArc(c, sub, at);
                }
                if (c.version < board::versions::graphicStroke && (graphicShape(sub.head, "gr_") || graphicShape(sub.head, "fp_"))) {
                    upgradeWidth(c, sub, at);
                }
                if (sub.head == "font" && c.version >= board::versions::fontBaseThickness) {
                    renderedBoldThickness(c, sub, at);
                }
                if (sub.head == "image" && c.version >= board::versions::imageScale) {
                    legacyImageScale(c, sub, at);
                }
                // Groups begin at groupIdFrom, but one in earlier content is still
                // accepted, with `id` (or `uuid`) as its identity.
                if (sub.head == "group" && c.version < board::versions::groupIdBefore) {
                    for (auto& member : sub.args) {
                        if (member.isList() && member.list().head == "id") {
                            qicad::get<List>(member.value).head = "uuid";  // the former UUID member
                        }
                    }
                }
                upgradeNested(c, sub, at, false);
            }
        }

        /// The points of an outline record that a placement maps: an `xy` point,
        /// or the `start`, `mid` and `end` of an `arc`.  std::nullopt for any other
        /// record.
        std::optional<std::vector<List*>> outlinePoints(Node& record) {
            if (!record.isList()) {
                return std::vector<List*>{};  // a comment
            }
            List& l = qicad::get<List>(record.value);
            if (l.head == "xy") {
                return std::vector<List*>{&l};
            }
            if (l.head != "arc") {
                return std::nullopt;
            }
            std::vector<List*> points;
            for (auto& a : l.args) {
                if (a.isList() && (a.list().head == "start" || a.list().head == "mid" || a.list().head == "end")) {
                    points.push_back(&qicad::get<List>(a.value));
                }
            }
            return points;
        }

        /// The `pts` lists of a zone's outline and cached fill.  (A layer's
        /// `hatch_position` is in board coordinates in every frame.)
        std::vector<List*> zoneOutlines(List& zone) {
            std::vector<List*> out;
            for (auto& z : zone.args) {
                if (!z.isList() || (z.list().head != "polygon" && z.list().head != "filled_polygon")) {
                    continue;
                }
                List& polygon = qicad::get<List>(z.value);
                if (const auto pi = childIndex(polygon, "pts")) {
                    out.push_back(&qicad::get<List>(polygon.args[*pi].value));
                }
            }
            return out;
        }

        /// A footprint's own `version`, when it has a valid one.
        std::optional<std::int64_t> ownVersion(const List& f) {
            for (const auto& n : f.args) {
                if (!n.isList() || n.list().head != "version" || n.list().args.size() != 1 || !n.list().args[0].isAtom()) {
                    continue;
                }
                const Atom& a = n.list().args[0].atom();
                std::int64_t v = 0;
                const auto r = std::from_chars(a.value.data(), a.value.data() + a.value.size(), v);
                if (!a.quoted && r.ec == std::errc{} && r.ptr == a.value.data() + a.value.size()) {
                    return v;
                }
            }
            return std::nullopt;
        }

        /// The version that governs a footprint inside a board: the greater of the
        /// board's and the footprint's own.
        std::int64_t effectiveVersion(const Ctx& c, const List& f) {
            return std::max(c.version, ownVersion(f).value_or(c.version));
        }

        /// Sets the context's version for the lifetime of the scope.
        class VersionScope {
        public:
            VersionScope(Ctx& c, std::int64_t version) : _c(c), _saved(c.version) { _c.version = version; }

            ~VersionScope() { _c.version = _saved; }

            VersionScope(const VersionScope&) = delete;
            VersionScope& operator=(const VersionScope&) = delete;

        private:
            Ctx& _c;
            std::int64_t _saved;
        };

        List transformList(const Point2d& translate, const Angled& rotate, sexpr::Position position) {
            List t("transform");
            t.position = position;
            t.add(pointList("translate", translate, {}));
            List rotateForm("rotate");
            rotateForm.number(rotate.degrees());
            t.add(std::move(rotateForm));
            t.add(pointList("scale", Point2d{1.0, 1.0}, {}));
            return t;
        }

        /// The `pts` lists of a zone's cached fill.
        std::vector<List*> zoneFills(List& zone) {
            std::vector<List*> out;
            for (auto& z : zone.args) {
                if (!z.isList() || z.list().head != "filled_polygon") {
                    continue;
                }
                List& polygon = qicad::get<List>(z.value);
                if (const auto pi = childIndex(polygon, "pts")) {
                    out.push_back(&qicad::get<List>(polygon.args[*pi].value));
                }
            }
            return out;
        }

        /// Maps the points of `outlines` by `matrix`.  False when a point
        /// cannot be read.
        bool mapOutlines(Ctx& c, const std::vector<List*>& outlines, const Matrix3x3d& matrix, const std::string& path) {
            std::vector<List*> points;
            for (List* outline : outlines) {
                for (auto& e : outline->args) {
                    if (const auto record = outlinePoints(e)) {
                        points.insert(points.end(), record->begin(), record->end());
                    }
                }
            }
            for (List* xy : points) {
                const auto p = point(c, *xy, path + "/" + xy->head);
                if (!p) {
                    return false;
                }
                *xy = pointList(xy->head, transformPoint(matrix, *p), xy->position);
            }
            return true;
        }

        /// Takes an image in a footprint from the board's frame into that of the
        /// footprint, placed by `t`.  False when its placement cannot be read.
        bool mapImage(Ctx& c, List& image, const geo::SimilarityTransform& t, const std::string& path) {
            if (const auto ai = childIndex(image, "at")) {
                List& at = qicad::get<List>(image.args[*ai].value);
                const auto p = point(c, at, path + "/at");
                if (!p) {
                    return false;
                }
                at = pointList("at", transformPoint(t.inverseMatrix(), *p), at.position);
            }
            if (t.angle == Angled{}) {
                return true;
            }
            const auto ri = childIndex(image, "rotate");
            const auto turned = ri ? singleNumber(c, image.args[*ri].list(), path + "/rotate") : std::optional(0.0);
            if (!turned) {
                return false;
            }
            List rotate("rotate");
            rotate.position = ri ? image.args[*ri].position() : image.position;
            rotate.number(*turned - t.angle.degrees());
            if (ri) {
                image.args[*ri] = Node(std::move(rotate));
            } else {
                image.args.push_back(Node(std::move(rotate)));
            }
            return true;
        }

        /// How a footprint's placement was read.
        struct Placed {
            /// Children that cannot be mapped (text boxes, whose legacy frame is
            /// unspecified) are kept as read, under this placement.
            std::optional<geo::SimilarityTransform> unresolvedFrame;
        };

        /// Read a legacy footprint's children into its own frame.  `placement` is
        /// the index of its `at` (replaced by the equivalent `transform`) or its
        /// `transform` (kept exactly, scale included).  Children that cannot be
        /// mapped stay as they are, and the placement is recorded in `out`.
        void convertLegacyChildren(Ctx& c, List& f, const std::string& path, std::size_t placement, const geo::SimilarityTransform& t, Placed& out) {
            // Board coordinates -> the footprint frame: the full inverse transform.
            const Matrix3x3d toFootprintFrame = t.inverseMatrix();
            const Point2d translate = t.position;
            const Angled r = t.angle;
            const bool rotated = r != Angled::degrees(0.0);
            // An identity placement leaves every coordinate frame unchanged, so the
            // contents convert exactly whatever their legacy frame.
            const bool identity = translate == Point2d{} && !rotated && t.scale == Point2d{1.0, 1.0};

            // Text keeps its footprint-relative position, but its legacy angle is
            // absolute: express it relative to the footprint's rotation.
            for (auto& child : f.args) {
                if (!child.isList()) {
                    continue;
                }
                List& l = qicad::get<List>(child.value);
                if ((l.head == "fp_text" || l.head == "property") && rotated) {
                    if (const auto ti = childIndex(l, "at")) {
                        List& textAt = qicad::get<List>(l.args[*ti].value);
                        const auto p = sx::placement(c, textAt, path + "/" + l.head + "/at");
                        if (!p) {
                            return;
                        }
                        const auto position = textAt.position;
                        textAt = List("at");
                        textAt.position = position;
                        textAt.number(p->position.x()).number(p->position.y()).number((p->angle - r).degrees());
                    }
                }
                // Footprint zone outlines are in board coordinates: map every point
                // into the footprint frame with the full inverse placement.  Other
                // outline records are dropped when the zone is read.
                if (l.head == "zone" && !identity) {
                    std::vector<List*> points;
                    for (List* outline : zoneOutlines(l)) {
                        for (auto& e : outline->args) {
                            if (const auto record = outlinePoints(e)) {
                                points.insert(points.end(), record->begin(), record->end());
                            }
                        }
                    }
                    for (List* xy : points) {
                        const auto p = point(c, *xy, path + "/zone/" + xy->head);
                        if (!p) {
                            return;
                        }
                        *xy = pointList(xy->head, transformPoint(toFootprintFrame, *p), xy->position);
                    }
                }
                // Reference points are in board coordinates too.
                if (l.head == "point") {
                    if (const auto ai = childIndex(l, "at")) {
                        List& at = qicad::get<List>(l.args[*ai].value);
                        const auto p = point(c, at, path + "/point/at");
                        if (!p) {
                            return;
                        }
                        at = pointList("at", transformPoint(toFootprintFrame, *p), at.position);
                    }
                }
                if (l.head == "fp_text_box" && !identity) {
                    out.unresolvedFrame = t;
                }
            }
            if (f.args[placement].list().head == "at") {
                f.args[placement] = Node(transformList(translate, r, f.args[placement].position()));
            }
        }

        /// Bring a footprint's placement to the `transform` form of the model.  The
        /// version (the footprint's effective one) selects the child-coordinate
        /// interpretation; either placement form is accepted for recovery.
        void placeFootprint(Ctx& c, List& f, const std::string& path, Placed& out) {
            const auto ai = childIndex(f, "at");
            const auto ti = childIndex(f, "transform");
            if (ai && ti) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path, f.args[*ti].position()),
                            "a footprint may have (at ...) or (transform ...) placement, not both");
                return;
            }
            std::optional<geo::SimilarityTransform> t;
            if (ai) {
                const auto at = sx::placement(c, f.args[*ai].list(), path + "/at");
                if (!at) {
                    return;
                }
                t = geo::SimilarityTransform{Point2d{at->position.x(), at->position.y()}, at->angle, Point2d{1.0, 1.0}};
            } else if (ti) {
                t = transform(c, f.args[*ti].list(), path + "/transform");
                if (!t) {
                    return;
                }
            } else {
                return;
            }
            // At every version a pad keeps its footprint-relative position, but
            // its angle (absolute zero when omitted) is absolute: express it
            // relative to the footprint's rotation.
            if (t->angle != Angled::degrees(0.0)) {
                for (auto& child : f.args) {
                    if (!child.isList() || child.list().head != "pad") {
                        continue;
                    }
                    List& l = qicad::get<List>(child.value);
                    if (const auto pi = childIndex(l, "at")) {
                        List& padAt = qicad::get<List>(l.args[*pi].value);
                        const auto p = sx::placement(c, padAt, path + "/pad/at");
                        if (!p) {
                            return;
                        }
                        const auto position = padAt.position;
                        padAt = List("at");
                        padAt.position = position;
                        padAt.number(p->position.x()).number(p->position.y()).number((p->angle - t->angle).degrees());
                    }
                }
            }
            // An image's centre and angle are the board's, at every version.
            if (*t != geo::SimilarityTransform{}) {
                for (auto& child : f.args) {
                    if (child.isList() && child.list().head == "image" &&
                        !mapImage(c, qicad::get<List>(child.value), *t, path + "/image")) {
                        return;
                    }
                }
            }
            if (c.version >= board::versions::footprintTransform) {
                // Children are already in the footprint frame: an `at` only spells
                // the same placement.  Zones' cached fills alone are in board
                // coordinates, and are mapped into the footprint frame.
                if (ai) {
                    f.args[*ai] = Node(transformList(t->position, t->angle, f.args[*ai].position()));
                }
                const Matrix3x3d toFootprintFrame = t->inverseMatrix();
                for (auto& child : f.args) {
                    if (child.isList() && child.list().head == "zone" &&
                        !mapOutlines(c, zoneFills(qicad::get<List>(child.value)), toFootprintFrame, path + "/zone")) {
                        return;
                    }
                }
                return;
            }
            convertLegacyChildren(c, f, path, ai ? *ai : *ti, *t, out);
        }

        /// Convert one board footprint record, at the context's (effective) version.
        void upgradeFootprint(Ctx& c, List& f, const std::string& path, Placed& out) {
            if (const auto own = ownVersion(f); own && *own > board::versions::newestReadable) {
                c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", f.position),
                            "format version " + std::to_string(*own) + " is newer than the newest supported version " +
                                std::to_string(board::versions::newestReadable));
                if (c.pc.failed()) {
                    return;
                }
            }
            upgradeNested(c, f, path, false);
            if (!c.pc.failed()) {
                placeFootprint(c, f, path, out);
            }
        }

        /// Split atoms at `|` where the governing version makes it a token: the
        /// whole board, or the footprints whose own version does.
        void splitBoardBars(Ctx& c, List& root, const std::string& path) {
            if (c.version >= board::versions::barDelimitsAtoms) {
                splitBars(c, root, path);
                return;
            }
            for (auto& child : root.args) {
                if (child.isList() && (child.list().head == "footprint" || child.list().head == "module")) {
                    List& f = qicad::get<List>(child.value);
                    if (effectiveVersion(c, f) >= board::versions::barDelimitsAtoms) {
                        splitBars(c, f, path + "/" + f.head);
                    }
                }
            }
        }

        void upgrade(Ctx& c, List& root, const std::string& path, std::map<std::size_t, Placed>& placed) {
            const auto spelling = [&](List& l, std::string_view oldName, std::string_view newName, std::int64_t from, const std::string& at) {
                if (l.head == oldName) {
                    if (c.version < from) {
                        l.head = std::string(newName);
                    } else {
                        c.pc.report(ErrorCode::InvalidValue, where(at, l.position),
                                    "(" + std::string(oldName) + " ...) is the spelling before format " + std::to_string(from) + "; this board uses (" +
                                        std::string(newName) + " ...)");
                    }
                } else if (l.head == newName && c.version < from) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, l.position),
                                "(" + std::string(newName) + " ...) begins at format " + std::to_string(from) + "; a board of format " +
                                    std::to_string(c.version) + " uses (" + std::string(oldName) + " ...)");
                }
            };
            for (auto& child : root.args) {
                if (child.isList()) {
                    List& l = qicad::get<List>(child.value);
                    const std::string at = path + "/" + l.head;
                    spelling(l, "page", "paper", board::versions::paperSpelling, at);
                    if (l.head == "module") {
                        l.head = "footprint";  // either root spelling is accepted at any version
                    }
                }
            }
            if (c.pc.failed()) {
                return;
            }
            upgradeNested(c, root, path, true);
            if (c.pc.failed()) {
                return;
            }
            std::size_t index = 0;
            for (std::size_t i = 0; i < root.args.size(); ++i) {
                if (c.pc.failed()) {
                    return;
                }
                Node& child = root.args[i];
                if (!child.isList() || child.list().head != "footprint") {
                    continue;
                }
                List& f = qicad::get<List>(child.value);
                const std::string at = path + "/footprint[" + std::to_string(index++) + "]";
                const VersionScope scope(c, effectiveVersion(c, f));
                upgradeFootprint(c, f, at, placed[i]);
            }
        }

        /// Gives the tracks of `items` that `lists` are of their traces.  One whose tracks are no longer all there, on one layer
        /// and net and running on from each other, is none.
        void restoreTraces(std::vector<board::Item>& items, const std::vector<std::vector<std::string>>& lists) {
            if (lists.empty()) {
                return;
            }
            std::map<std::string, std::size_t> tracks;
            const auto withTrack = [&](std::size_t index, const auto& use) {
                if (auto* segment = qicad::getIf<board::SegmentItem>(&items[index])) {
                    use(*segment);
                } else if (auto* arc = qicad::getIf<board::TrackArcItem>(&items[index])) {
                    use(*arc);
                }
            };
            for (std::size_t index = 0; index < items.size(); ++index) {
                withTrack(index, [&](const auto& track) {
                    if (track.uuid()) {
                        tracks[track.uuid()->str()] = index;
                    }
                });
            }
            std::vector<board::Item> pieces;
            std::vector<std::size_t> places;
            for (const auto& list : lists) {
                pieces.clear();
                places.clear();
                const Uuid trace = newUuid();
                for (const auto& uuid : list) {
                    const auto found = tracks.find(uuid);
                    if (found == tracks.end()) {
                        break;
                    }
                    withTrack(found->second, [&](auto track) {
                        if (!track.trace) {
                            track.trace = board::TracePlace{trace, static_cast<double>(places.size())};
                            places.push_back(found->second);
                            pieces.emplace_back(std::move(track));
                        }
                    });
                }
                if (places.size() != list.size() || std::set(places.begin(), places.end()).size() != places.size() ||
                    board::traces(pieces).size() != 1) {
                    continue;
                }
                for (std::size_t i = 0; i < places.size(); ++i) {
                    items[places[i]] = std::move(pieces[i]);
                }
            }
        }

        /// Says how long the traces of `items` that `lengths` are of are to be, each by one of its tracks; and how those of the groups that `groups` are of are
        /// matched.
        void restoreMatching(std::vector<board::Item>& items, const std::map<std::string, board::LengthMatching>& lengths,
                             const std::map<std::string, board::LengthMatching>& groups) {
            if (!groups.empty()) {
                for (auto& item : items) {
                    if (auto* group = qicad::getIf<GroupItem>(&item); group && group->uuid) {
                        if (const auto found = groups.find(group->uuid->str()); found != groups.end()) {
                            group->matching = found->second;
                        }
                    }
                }
            }
            if (lengths.empty()) {
                return;
            }
            const auto withTrack = [&](std::size_t index, const auto& use) {
                if (auto* segment = qicad::getIf<board::SegmentItem>(&items[index])) {
                    use(*segment);
                } else if (auto* arc = qicad::getIf<board::TrackArcItem>(&items[index])) {
                    use(*arc);
                }
            };
            for (const auto& trace : board::traces(items)) {
                std::optional<board::LengthMatching> length;
                for (const auto& piece : trace.pieces) {
                    withTrack(piece.item, [&](const auto& track) {
                        const auto found = track.uuid() && !length ? lengths.find(track.uuid()->str()) : lengths.end();
                        if (found != lengths.end()) {
                            length = found->second;
                        }
                    });
                }
                const Uuid own = newUuid();
                for (const auto& piece : trace.pieces) {
                    withTrack(piece.item, [&](auto& track) {
                        // One that is all of its trace has none of its own yet.
                        if (length && !track.trace) {
                            track.trace = board::TracePlace{own};
                        }
                        if (length) {
                            track.trace->length = length;
                        }
                    });
                }
            }
        }

        /// Makes groups of the traces of `items` that `lists` name, each by one of its tracks, as files had buses before those were groups.  Those no longer
        /// there, or in a group, are left out, and one left with less than two is none.
        /// `meanders` are those of the buses, by the first of each list.
        void restoreBuses(std::vector<board::Item>& items, const std::vector<std::vector<std::string>>& lists,
                          const std::map<std::string, board::BusMeanders>& meanders) {
            if (lists.empty()) {
                return;
            }
            const auto uuidOf = [&](std::size_t index) -> std::optional<Uuid> {
                const auto* segment = qicad::getIf<board::SegmentItem>(&items[index]);
                return segment ? segment->uuid() : qicad::get<board::TrackArcItem>(items[index]).uuid();
            };
            const auto traces = board::traces(items);
            std::map<std::string, std::size_t> traceOf;
            for (std::size_t i = 0; i < traces.size(); ++i) {
                for (const auto& piece : traces[i].pieces) {
                    if (const auto uuid = uuidOf(piece.item)) {
                        traceOf[uuid->str()] = i;
                    }
                }
            }
            std::set<std::size_t> taken;
            for (const auto& item : items) {
                if (const auto* group = qicad::getIf<GroupItem>(&item)) {
                    for (const auto& member : group->members) {
                        if (const auto found = traceOf.find(member.str()); found != traceOf.end()) {
                            taken.insert(found->second);
                        }
                    }
                }
            }
            for (const auto& list : lists) {
                std::set<std::size_t> bus;
                for (const auto& uuid : list) {
                    if (const auto found = traceOf.find(uuid); found != traceOf.end() && !taken.contains(found->second)) {
                        bus.insert(found->second);
                    }
                }
                if (bus.size() < 2) {
                    continue;
                }
                taken.insert(bus.begin(), bus.end());
                GroupItem group;
                group.name = "Bus";
                group.uuid = newUuid();
                for (const std::size_t trace : bus) {
                    for (const auto& piece : traces[trace].pieces) {
                        if (const auto uuid = uuidOf(piece.item)) {
                            group.members.push_back(*uuid);
                        }
                    }
                }
                group.matching.emplace();
                if (const auto its = meanders.find(list.front()); its != meanders.end()) {
                    group.matching->meanders = its->second;
                }
                items.emplace_back(std::move(group));
            }
        }

        /// Gives the groups of `items` that `arrays` are of what lays their vias out.  One whose vias are no longer those it was
        /// written with is a group like any other; one only moved is moved with them.
        void restoreViaArrays(std::vector<board::Item>& items, const std::vector<detail::ViaArrayMetadata>& arrays) {
            if (arrays.empty()) {
                return;
            }
            std::map<std::string, const board::ViaItem*> vias;
            for (const auto& item : items) {
                if (const auto* via = qicad::getIf<board::ViaItem>(&item); via && via->uuid()) {
                    vias[via->uuid()->str()] = via;
                }
            }
            for (const auto& held : arrays) {
                const auto group = std::ranges::find_if(items, [&](const auto& item) {
                    const auto* each = qicad::getIf<GroupItem>(&item);
                    return each && each->uuid && each->uuid->str() == held.uuid;
                });
                if (!held.array || group == items.end()) {
                    continue;
                }
                auto& own = qicad::get<GroupItem>(*group);
                std::set<std::string> members;
                for (const auto& member : own.members) {
                    members.insert(member.str());
                }
                board::ViaArray array = *held.array;
                bool same = members.size() == held.vias.size();
                const board::ViaItem* first = nullptr;
                Vector2d moved;
                for (const auto& [uuid, at] : held.vias) {
                    const auto found = vias.find(uuid);
                    if (!same || !members.contains(uuid) || found == vias.end()) {
                        same = false;
                        break;
                    }
                    const board::ViaItem& via = *found->second;
                    const auto place = via.position().position;
                    const Vector2d by{place.x() - at.x(), place.y() - at.y()};
                    if (!first) {
                        first = &via;
                        moved = by;
                    }
                    // Further than two roundings to the nanometre can put them.
                    if ((by - moved).magnitude() > 5e-6 || via.type != first->type || via.size != first->size || via.drill != first->drill ||
                        via.layers != first->layers || via.net != first->net) {
                        same = false;
                        break;
                    }
                }
                if (!same) {
                    continue;
                }
                if (first) {
                    if (moved.magnitude() > 5e-6) {
                        array.first = {array.first.x() + moved.x(), array.first.y() + moved.y()};
                        // Not transform(), which makes its arcs elliptical.
                        for (auto& loop : array.outline.loops) {
                            for (auto& edge : loop.edges) {
                                if (auto* line = std::get_if<geo::Line2d>(&edge)) {
                                    line->start = line->start + moved;
                                    line->end = line->end + moved;
                                } else if (auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                                    arc->center = arc->center + moved;
                                } else if (auto* curve = std::get_if<geo::Bezier2d>(&edge)) {
                                    for (auto* point : {&curve->start, &curve->control1, &curve->control2, &curve->end}) {
                                        *point = *point + moved;
                                    }
                                }
                            }
                        }
                    }
                    // What was changed of every via is so of the array.
                    array.type = first->type;
                    array.size = first->size.value_or(array.size);
                    array.drill = first->drill.value_or(array.drill);
                    array.layers = first->layers;
                    array.net = first->net ? first->net->name : std::string();
                }
                own.viaArray = std::move(array);
            }
        }

    }  // namespace

    StringList zoneCopperLayers(const board::ZoneItem& zone, const std::vector<board::LayerDefinition>& layers) {
        StringList copper;
        for (const auto& layer : layers) {
            if (layer.name.ends_with(".Cu")) {
                copper.push_back(layer.name);
            }
        }
        // Without a table (a footprint file), the outer layers and the inner
        // ones the zone names.
        if (layers.empty()) {
            copper = {"F.Cu", "B.Cu"};
            for (const auto& name : zone.layers) {
                if (name.starts_with("In") && name.ends_with(".Cu") && std::ranges::find(copper, name) == copper.end()) {
                    copper.push_back(name);
                }
            }
        }
        const auto rank = [](const std::string& name) -> std::int64_t {
            if (name == "F.Cu") {
                return 0;
            }
            if (name == "B.Cu") {
                return std::numeric_limits<std::int64_t>::max();
            }
            std::int64_t n = std::numeric_limits<std::int64_t>::max() - 1;
            if (name.starts_with("In")) {
                std::from_chars(name.data() + 2, name.data() + name.size(), n);
            }
            return n;
        };
        std::ranges::stable_sort(copper, {}, rank);
        StringList out;
        for (const auto& name : copper) {
            if (takesLayer(zone.layers, name)) {
                out.push_back(name);
            }
        }
        return out;
    }

    /// A thieving zone is of one copper layer: one naming more is reported
    /// once, and in lenient mode kept on the first of them.
    void checkThievingLayers(Ctx& c, board::ZoneItem& zone, const std::vector<board::LayerDefinition>& layers, const std::string& path) {
        if (!zone.isThieving()) {
            return;
        }
        const StringList copper = zoneCopperLayers(zone, layers);
        if (copper.size() <= 1) {
            return;
        }
        std::string found;
        for (const auto& name : copper) {
            found += (found.empty() ? "" : ", ") + name;
        }
        c.pc.report(ErrorCode::InvalidValue, path, "copper-thieving zones must use exactly one copper layer; found " + found);
        zone.layers = StringList{copper.front()};
    }

    std::optional<board::Content> bindBoard(Ctx& c, const List& root) {
        const std::string path = "kicad_pcb";
        if (root.head != "kicad_pcb") {
            c.pc.report(ErrorCode::InvalidValue, where(path, root.position), "the document must be a (kicad_pcb ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }

        // Pass 1: the version and the net table, which other forms depend on.
        std::optional<std::int64_t> version;
        for (const auto& n : root.args) {
            if (n.isList() && n.list().head == "version") {
                if (version) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(path + "/version", n.position()), "(version ...) may appear only once");
                    return std::nullopt;
                }
                version = singleInteger(c, n.list(), path + "/version");
                if (!version) {
                    return std::nullopt;
                }
            }
        }
        if (!version) {
            version = board::versions::unversionedBoard;  // the legacy fallback
        }
        if (*version > board::versions::newestReadable) {
            c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                        "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                            std::to_string(board::versions::newestReadable));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = *version;
        List current = root;
        splitBoardBars(c, current, path);
        checkHeadless(c, current, path);
        if (c.pc.failed()) {
            return std::nullopt;
        }

        board::Content board;
        board.version = *version;
        std::set<std::size_t> acceptedNets;  // indices into current.args
        std::size_t netIndex = 0;
        for (std::size_t i = 0; i < current.args.size(); ++i) {
            const Node& n = current.args[i];
            if (!n.isList() || n.list().head != "net") {
                continue;
            }
            const List& l = n.list();
            const std::string at = path + "/net[" + std::to_string(netIndex++) + "]";
            if (!arity(c, l, at, 2, 2)) {
                continue;
            }
            const auto code = integer(c, l.args[0], at);
            if (!code) {
                continue;
            }
            if (!c.nets.emplace(*code, l.args[1].atom().value).second) {
                c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "net code " + std::to_string(*code) + " is defined more than once");
                continue;
            }
            acceptedNets.insert(i);
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }

        // Convert an older board's tree to the current format.
        std::map<std::size_t, Placed> placed;  // by index into current.args
        upgrade(c, current, path, placed);
        if (c.pc.failed()) {
            return std::nullopt;
        }

        // Pass 2: everything, in order.
        std::map<std::string, std::size_t> counts;
        std::set<std::string> headerSeen;
        for (std::size_t index = 0; index < current.args.size(); ++index) {
            const Node& n = current.args[index];
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.isList()) {
                board.items.push_back(keptAs<board::Item>(n));  // comments (and stray atoms) kept in place
                continue;
            }
            const List& l = n.list();
            const std::string at = path + "/" + l.head + "[" + std::to_string(counts[l.head]++) + "]";
            const auto once = [&](std::string_view name) {
                if (!headerSeen.insert(std::string(name)).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "(" + std::string(name) + " ...) may appear only once");
                    board.items.push_back(keptAs<board::Item>(n));
                    return false;
                }
                return true;
            };
            const auto keepIfFailed = [&](bool ok) {
                if (!ok && !c.pc.failed()) {
                    board.items.push_back(keptAs<board::Item>(n));
                }
            };

            if (l.head == "version") {
                continue;  // handled in pass 1
            }
            if (l.head == "net") {
                keepIfFailed(acceptedNets.contains(index));  // bound in pass 1
                continue;
            }
            if (l.head == "generator" || l.head == "generator_version") {
                if (!once(l.head)) {
                    continue;
                }
                auto value = singleString(c, l, at);
                if (value) {
                    generatorMember(board.generator, l.head, std::move(*value));
                }
                keepIfFailed(value.has_value());
                continue;
            }
            if (l.head == "general") {
                if (!once("general")) {
                    continue;
                }
                board.generalSettings = general(c, l, at);
                keepIfFailed(board.generalSettings.has_value());
                continue;
            }
            if (l.head == "paper") {
                if (!once("paper")) {
                    continue;
                }
                board.pageSetup = pageSetup(c, l, at);
                keepIfFailed(board.pageSetup.has_value());
                continue;
            }
            if (l.head == "title_block") {
                if (!once("title_block")) {
                    continue;
                }
                board.titleBlock = titleBlock(c, l, at);
                keepIfFailed(board.titleBlock.has_value());
                continue;
            }
            if (l.head == "layers") {
                if (!once("layers")) {
                    continue;
                }
                keepIfFailed(assign(board.layers, layerDefinitions(c, l, at)));
                continue;
            }
            if (l.head == "setup") {
                if (!once("setup")) {
                    continue;
                }
                board.setup = setup(c, l, at);
                keepIfFailed(board.setup.has_value());
                continue;
            }
            if (l.head == "property") {
                if (arity(c, l, at, 2, 2)) {
                    board.properties.push_back(board::Property{l.args[0].atom().value, l.args[1].atom().value});
                } else {
                    keepIfFailed(false);
                }
                continue;
            }
            if (l.head == "footprint") {
                const Placed& how = placed[index];
                const VersionScope scope(c, effectiveVersion(c, l));
                bindItem<board::Item, board::FootprintInstanceItem>(c, board.items, n, [&] {
                    auto f = footprint(c, l, at);
                    if (f) {
                        f->unresolvedFrame = how.unresolvedFrame;
                    }
                    return f;
                });
                continue;
            }
            if (l.head == "segment") {
                bindItem<board::Item, board::SegmentItem>(c, board.items, n, [&] { return segment(c, l, at); });
                continue;
            }
            if (l.head == "arc") {
                bindItem<board::Item, board::Item>(c, board.items, n, [&] { return trackArc(c, l, at); });
                continue;
            }
            if (l.head == "via") {
                bindItem<board::Item, board::ViaItem>(c, board.items, n, [&] { return via(c, l, at); });
                continue;
            }
            if (l.head == "zone") {
                bindItem<board::Item, board::ZoneItem>(c, board.items, n, [&] { return zone(c, l, at, board.zoneFills, board.items.size()); });
                continue;
            }
            if (l.head == "point") {
                bindItem<board::Item, board::ReferencePointItem>(c, board.items, n, [&] { return referencePoint(c, l, at); });
                continue;
            }
            if (l.head == "group") {
                bindItem<board::Item, GroupItem>(c, board.items, n, [&] { return group(c, l, at, /*presenceLocked=*/false); });
                continue;
            }
            if (const auto shape = graphicShape(l.head, "gr_")) {
                bindItem<board::Item, board::ShapeItem>(c, board.items, n, [&] { return graphic(c, l, at, *shape); });
                continue;
            }
            if (l.head == "gr_text") {
                bindItem<board::Item, board::TextItem>(c, board.items, n, [&] { return boardText(c, l, at); });
                continue;
            }
            if (l.head == "gr_text_box") {
                bindItem<board::Item, board::TextBoxItem>(c, board.items, n, [&] { return textBox(c, l, at); });
                continue;
            }
            if (l.head == "table") {
                bindItem<board::Item, board::TableItem>(c, board.items, n, [&] { return table(c, l, at); });
                continue;
            }
            if (l.head == "image") {
                bindItem<board::Item, board::ImageItem>(c, board.items, n, [&] { return image(c, l, at); });
                continue;
            }
            if (l.head == "dimension") {
                bindItem<board::Item, board::DimensionItem>(c, board.items, n, [&] { return dimension(c, l, at); });
                continue;
            }
            if (l.head == "target") {
                bindItem<board::Item, board::TargetItem>(c, board.items, n, [&] { return target(c, l, at); });
                continue;
            }
            if (l.head == "barcode") {
                bindItem<board::Item, board::BarcodeItem>(c, board.items, n, [&] { return barcode(c, l, at); });
                continue;
            }
            if (l.head == "constraint") {
                bindItem<board::Item, board::ConstraintItem>(c, board.items, n, [&] { return constraint(c, l, at); });
                continue;
            }
            if (l.head == "grid_item") {
                bindItem<board::Item, board::GridItem>(c, board.items, n, [&] { return gridItem(c, l, at); });
                continue;
            }
            if (l.head == "drill_chart") {
                bindItem<board::Item, board::DrillChartItem>(c, board.items, n, [&] { return drillChart(c, l, at); });
                continue;
            }
            if (l.head == "stackup_table") {
                bindItem<board::Item, board::StackupTableItem>(c, board.items, n, [&] { return stackupTable(c, l, at); });
                continue;
            }
            if (l.head == "drill_map") {
                bindItem<board::Item, board::DrillMapItem>(c, board.items, n, [&] { return drillMap(c, l, at); });
                continue;
            }
            if (l.head == "generated") {
                bindItem<board::Item, board::GeneratedItem>(c, board.items, n, [&] { return generated(c, l, at); });
                continue;
            }
            if (l.head == "embedded_fonts") {
                if (!once("embedded_fonts")) {
                    continue;
                }
                board.embeddedFonts = boolean(c, l, at, /*legacy=*/false);
                keepIfFailed(board.embeddedFonts.has_value());
                continue;
            }
            if (l.head == "embedded_files") {
                if (!once("embedded_files")) {
                    continue;
                }
                keepIfFailed(assign(board.embeddedFiles, embeddedFiles(c, l, at)));
                continue;
            }
            board.items.push_back(keptAs<board::Item>(n));  // forms this library does not type
        }
        // What the format has no place for in a zone, a polygon, a group or a track.
        const detail::BoardFileMetadata metadata = detail::takeMetadata(board.embeddedFiles);
        restoreViaArrays(board.items, metadata.viaArrays);
        restoreTraces(board.items, metadata.traces);
        restoreMatching(board.items, metadata.lengths, metadata.groups);
        restoreBuses(board.items, metadata.buses, metadata.busMeanders);
        for (const auto& held : metadata.polygons) {
            for (auto& item : board.items) {
                auto* graphic = qicad::getIf<board::ShapeItem>(&item);
                auto* polygon = graphic ? std::get_if<geo::BRep2d>(&graphic->shape) : nullptr;
                if (polygon && graphic->uuid() && graphic->uuid()->str() == held.uuid) {
                    detail::restoreCurves({polygon}, held.curves);
                }
            }
        }
        for (const auto& held : metadata.zones) {
            for (auto& item : board.items) {
                auto* zone = qicad::getIf<board::ZoneItem>(&item);
                if (!zone || !zone->uuid() || zone->uuid()->str() != held.uuid) {
                    continue;
                }
                std::vector<geo::BRep2d*> outlines;
                for (auto& polygon : zone->polygons) {
                    outlines.push_back(&polygon.shape);
                }
                detail::restoreCurves(outlines, held.curves);
                if (held.thermalSpokeCount || !held.furtherHatchGaps.empty()) {
                    zone->fill = zone->fill.value_or(board::ZoneFill{});
                    zone->fill->thermalSpokeCount = held.thermalSpokeCount;
                    zone->fill->furtherHatchGaps = held.furtherHatchGaps;
                }
            }
        }
        std::size_t zones = 0;
        std::size_t footprints = 0;
        for (auto& item : board.items) {
            if (auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                checkThievingLayers(c, *zone, board.layers, "kicad_pcb/zone[" + std::to_string(zones++) + "]");
            } else if (auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                std::size_t inner = 0;
                for (auto& child : footprint->footprint.items) {
                    if (auto* childZone = qicad::getIf<board::ZoneItem>(&child)) {
                        checkThievingLayers(c, *childZone, board.layers,
                                            "kicad_pcb/footprint[" + std::to_string(footprints) + "]/zone[" + std::to_string(inner++) + "]");
                    }
                }
                ++footprints;
            }
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        return board;
    }

    namespace {

        /// The footprint of a `(kicad_footprint_lib (version N) (generator S)
        /// (generator_version S) (footprint ...))` record, with that header as its own:
        /// its version is the later of the two.  Comments go to `comments`.
        std::optional<List> unwrapFootprint(Ctx& c, const List& root, std::vector<Comment>& comments) {
            const std::string path = root.head;
            std::optional<std::int64_t> version;
            std::map<std::string, const Node*> generator;
            std::vector<const Node*> footprints;
            for (const auto& n : root.args) {
                if (n.isComment()) {
                    comments.push_back(Comment{n.comment().text});
                    continue;
                }
                const std::string head = n.isList() ? n.list().head : std::string();
                if (head == "version") {
                    if (version) {
                        c.pc.report(ErrorCode::DuplicateEntry, where(path + "/version", n.position()), "(version ...) may appear only once");
                    } else {
                        version = singleInteger(c, n.list(), path + "/version");
                    }
                } else if (head == "generator" || head == "generator_version") {
                    if (!generator.emplace(head, &n).second) {
                        c.pc.report(ErrorCode::DuplicateEntry, where(path + "/" + head, n.position()), "(" + head + " ...) may appear only once");
                    }
                } else if (head == "footprint") {
                    if (!version) {
                        c.pc.report(ErrorCode::MissingRequiredField, where(path, n.position()), "(version ...) must come before the footprint");
                    }
                    footprints.push_back(&n);
                } else {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()),
                                "a footprint library file holds a header and a footprint; " + describe(n) + " was left out");
                }
                if (c.pc.failed()) {
                    return std::nullopt;
                }
            }
            if (footprints.empty()) {
                c.pc.refuse(ErrorCode::MissingRequiredField, where(path, root.position), "the file holds no footprint");
                return std::nullopt;
            }
            // Of several, KiCad's library has the first by name.
            const auto name = [](const Node* n) {
                const List& l = n->list();
                const std::string id = !l.args.empty() && l.args[0].isAtom() ? l.args[0].atom().value : std::string();
                return id.substr(id.find(':') + 1);  // all of it, without one
            };
            const Node* chosen = *std::ranges::min_element(footprints, {}, name);
            if (footprints.size() > 1 && c.pc.lenient()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, root.position),
                            "the file holds " + std::to_string(footprints.size()) + " footprints; only " + name(chosen) + " was read");
            }
            List out = chosen->list();
            for (const auto& [head, node] : generator) {
                if (!childIndex(out, head)) {
                    out.args.push_back(*node);
                }
            }
            const std::int64_t outer = version.value_or(board::versions::footprintLibraryHeader);
            List header("version");
            header.position = root.position;
            header.integer(outer);
            if (const auto i = childIndex(out, "version")) {
                const auto own = singleInteger(c, out.args[*i].list(), path + "/footprint/version");
                if (c.pc.failed()) {
                    return std::nullopt;
                }
                if (own.value_or(0) < outer) {
                    out.args[*i] = Node(std::move(header));
                }
            } else {
                out.args.push_back(Node(std::move(header)));
            }
            return out;
        }

    }  // namespace

    std::optional<board::FootprintContent> bindFootprintFile(Ctx& c, const List& document) {
        c.library = true;
        std::vector<Comment> comments;
        std::optional<List> unwrapped;
        if (document.head == "kicad_footprint_lib") {
            unwrapped = unwrapFootprint(c, document, comments);
            if (!unwrapped) {
                return std::nullopt;
            }
        }
        const List& root = unwrapped ? *unwrapped : document;
        if (root.head != "footprint" && root.head != "module") {
            c.pc.report(ErrorCode::InvalidValue, where(root.head, root.position), "the document must be a (footprint ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }
        const std::string path = "footprint";

        // The declared version selects how older content is read.  A footprint
        // without one predates footprint-file versions.
        std::optional<std::int64_t> version;
        for (const auto& n : root.args) {
            if (n.isList() && n.list().head == "version") {
                if (version) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(path + "/version", n.position()), "(version ...) may appear only once");
                    return std::nullopt;
                }
                version = singleInteger(c, n.list(), path + "/version");
                if (!version) {
                    return std::nullopt;
                }
            }
        }
        if (version && *version > board::footprintVersions::newestReadable) {
            c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                        "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                            std::to_string(board::footprintVersions::newestReadable));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = version.value_or(board::footprintVersions::unversioned);

        // Convert older content to the current format, by the board format's
        // version-gated rules.  The legacy `module` root is accepted at any
        // version.
        List current = root;
        current.head = "footprint";
        if (c.version >= board::versions::barDelimitsAtoms) {
            splitBars(c, current, path);
        }
        checkHeadless(c, current, path);
        if (c.pc.failed()) {
            return std::nullopt;
        }
        upgradeNested(c, current, path, false);
        if (c.pc.failed()) {
            return std::nullopt;
        }
        Placed how;
        placeFootprint(c, current, path, how);
        if (c.pc.failed()) {
            return std::nullopt;
        }
        auto instance = footprint(c, current, path);
        if (!instance) {
            return std::nullopt;
        }
        // A footprint file holds a definition, which has no placement.  A record
        // copied from a board may still carry one; it is dropped.
        if (how.unresolvedFrame) {
            c.pc.refuse(ErrorCode::ConversionRefused, path,
                        "the footprint has text boxes or zones in the legacy frame of its (at ...) placement, which cannot be mapped into the "
                        "footprint's own frame, and a footprint file has no placement to keep them under");
            return std::nullopt;
        }
        if (c.pc.lenient()) {
            std::vector<std::string> dropped;
            const auto note = [&dropped](bool present, std::string name) {
                if (present) {
                    dropped.push_back(std::move(name));
                }
            };
            const auto t = instance->transform();
            note(!instance->layer().empty() && instance->layer() != "F.Cu", "layer");
            note(instance->uuid().has_value(), "uuid");
            note(t.position != Point2d{} || t.angle != Angled::degrees(0.0) || t.scale != Point2d{1.0, 1.0}, "placement");
            note(instance->locked(), "locked");
            note(instance->placed, "placed");
            note(instance->path.has_value(), "path");
            note(instance->sheetname.has_value(), "sheetname");
            note(instance->sheetfile.has_value(), "sheetfile");
            if (!dropped.empty()) {
                std::string names;
                for (const auto& name : dropped) {
                    names += (names.empty() ? "" : ", ") + name;
                }
                c.pc.report(ErrorCode::InvalidValue, path,
                            "members that place a footprint on a board (" + names + ") are not part of a footprint file and were dropped");
            }
        }
        std::size_t zones = 0;
        for (auto& child : instance->footprint.items) {
            if (auto* zone = qicad::getIf<board::ZoneItem>(&child)) {
                checkThievingLayers(c, *zone, {}, path + "/zone[" + std::to_string(zones++) + "]");
            }
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        instance->footprint.leadingComments = std::move(comments);
        return std::move(instance->footprint);
    }

}  // namespace qicad::detail::pcb
