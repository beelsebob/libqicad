/// @file
/// Board -> S-expression tree.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>

#include "Detail/BoardImages.hpp"
#include "Detail/Board.hpp"
#include "Detail/QiCadMetadata.hpp"
#include "Detail/SExpressionEncode.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/ZoneCurves.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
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
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::detail::pcb {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;

    namespace {

        /// The fill `fills` holds for the item at `index`; null when it has none.
        const board::StoredZoneFill* storedFill(const std::vector<board::StoredZoneFill>& fills, std::size_t index) {
            const auto found = std::ranges::find(fills, index, &board::StoredZoneFill::item);
            return found == fills.end() ? nullptr : &*found;
        }

        /// Board forms on top of the shared list builders.
        class Encoder : public sx::Encoder {
        public:
            /// Zone fills are flattened to within `maxError`, kept within
            /// 0.001 to 1 mm (see WriteOptions::maxError).
            /// `version` is that of the format the document was read from.
            Encoder(double maxError, std::int64_t version) : _maxError(std::clamp(maxError, 0.001, 1.0)), _version(version) {}

            /// How far lines written for a curve may stray from it.
            [[nodiscard]] double maxError() const { return _maxError; }

            /// A cached fill as the file holds it: each part of `shape` as one
            /// loop, its holes bridged to it (see geo::BRep::fractured()), and
            /// its curves flattened to lines within the tolerance, adding nothing
            /// to it, so that it keeps as clear of other copper as it did (see
            /// geo::BRep::flattenedWithin()).  A single loop is only flattened, so
            /// a fill read from a file is written back as it was.
            [[nodiscard]] std::vector<geo::BRep2d::Loop> fillLoops(geo::BRep2d shape) const {
                if (shape.loops.size() > 1) {
                    if (shape.signedArea() < 0.0) {
                        for (auto& loop : shape.loops) {
                            loop = loop.reversed();
                        }
                    }
                    shape = shape.fractured();
                }
                return shape.flattenedWithin(_maxError).loops;
            }

            List net(const NetName& n) { return stringForm("net", n.name); }

            List referencePoint(const board::ReferencePointItem& p) {
                List l("point");
                l.add(pointForm("at", p.position().position));
                optNumber(l, "size", p.size);
                optString(l, "layer", p.layer());
                uuid(l, p.uuid());
                custom(l, p.customProperties);
                extra(l, p.extra);
                return l;
            }

            List fill(const board::Fill& f) {
                List l("fill");
                if (f.type) {
                    static constexpr std::array<std::string_view, 5> names = {"yes", "no", "hatch", "reverse_hatch", "cross_hatch"};
                    l.symbol(pick(names, *f.type));
                }
                extra(l, f.extra);
                return l;
            }

            void textAttributes(List& l, const geo::RigidTransform& position, const board::TextAttributes& t) {
                l.add(placement(position));
                if (t.layer) {
                    List ll("layer");
                    ll.string(*t.layer);
                    if (t.knockout) {
                        ll.symbol("knockout");
                    }
                    l.add(std::move(ll));
                }
                optBool(l, "hide", t.text.hidden);
                optBool(l, "locked", t.locked);
                optBool(l, "unlocked", t.unlocked);
                uuid(l, t.uuid);
                optEffects(l, t.text, t.effectsExtra, /*schematic=*/false);
            }

            /// `(layer NAME)`, or `(layers COPPER MASK)` for outer copper showing through its side's
            /// mask, and its `(solder_mask_margin LENGTH)`.
            template <class T>
            void layerTail(List& l, const T& item) {
                if (item.maskLayer) {
                    l.add(stringsForm("layers", StringList{item.layer(), *item.maskLayer}));
                } else {
                    optString(l, "layer", item.layer());
                }
                optNumber(l, "solder_mask_margin", item.solderMaskMargin);
            }

            /// `primitive`: a custom pad's primitive, whose line width is written as a
            /// direct `(width W)` when its stroke has nothing more.
            List graphic(const board::ShapeItem& g, std::string_view prefix, bool primitive = false) {
                static constexpr std::array<std::string_view, 9> kinds = {"line", "rect", "rect", "circle", "arc", "poly", "curve", "ellipse", "ellipse_arc"};
                List l(std::string(prefix) + std::string(kinds[g.shape.index()]));
                qicad::visit(
                    [&](const auto& shape) {
                        using T = std::decay_t<decltype(shape)>;
                        if constexpr (std::is_same_v<T, geo::Line2d> || std::is_same_v<T, geo::Box2d>) {
                            l.add(pointForm("start", shape.start));
                            l.add(pointForm("end", shape.end));
                        } else if constexpr (std::is_same_v<T, geo::RoundBox2d>) {
                            l.add(pointForm("start", shape.box.start));
                            l.add(pointForm("end", shape.box.end));
                            optNumber(l, "radius", shape.radius);
                        } else if constexpr (std::is_same_v<T, geo::Circle2d>) {
                            // The end is where the outline starts, on the local x
                            // axis.  Both are rounded to 1e-6 mm (a file's internal
                            // unit) to drop the noise of placing them.
                            const Matrix3x3d placement = g.position().matrix();
                            const auto rounded = [&](const Point2d& p) {
                                const Point2d placed = geo::transformPoint(placement, p);
                                return Point2d{std::round(placed.x() * 1e6) / 1e6 + 0.0, std::round(placed.y() * 1e6) / 1e6 + 0.0};  // + 0.0 drops -0
                            };
                            l.add(pointForm("center", rounded(shape.center)));
                            l.add(pointForm("end", rounded(shape.center + Vector2d{shape.radius, 0.0})));
                        } else if constexpr (std::is_same_v<T, geo::Arc2d>) {
                            const PathArc points = detail::arcPoints(shape);
                            l.add(pointForm("start", points.start));
                            l.add(pointForm("mid", points.mid));
                            l.add(pointForm("end", points.end));
                        } else if constexpr (std::is_same_v<T, geo::BRep2d>) {
                            // Its curves are lines here; encodeBoard() writes the curves of a board's own.
                            l.add(points(detail::writtenOutlines(shape, _maxError).paths.front()));
                        } else if constexpr (std::is_same_v<T, geo::Bezier2d>) {
                            l.add(points({shape.start, shape.control1, shape.control2, shape.end}));
                        } else {
                            l.add(pointForm("center", shape.center));
                            optNumber(l, "major_radius", shape.radii.x());
                            optNumber(l, "minor_radius", shape.radii.y());
                            optAngle(l, "rotation_angle", shape.rotation);
                            if constexpr (std::is_same_v<T, geo::EllipseArc2d>) {
                                optAngle(l, "start_angle", shape.start);
                                optAngle(l, "end_angle", shape.end());
                            }
                        }
                    },
                    g.shape);
                if (g.stroke && primitive && !g.stroke->type && !g.stroke->color && g.stroke->extra.empty()) {
                    optNumber(l, "width", g.stroke->width);
                } else if (g.stroke) {
                    l.add(stroke(*g.stroke));
                }
                if (g.fill) {
                    l.add(fill(*g.fill));
                }
                if (g.startShape) {
                    l.add(lineEnding("start_shape", *g.startShape));
                }
                if (g.endShape) {
                    l.add(lineEnding("end_shape", *g.endShape));
                }
                optBool(l, "locked", g.locked());
                layerTail(l, g);
                if (g.net) {
                    l.add(net(*g.net));
                }
                uuid(l, g.uuid());
                extra(l, g.extra);
                return l;
            }

            static List chamfer(const board::ChamferCorners& c) {
                List ch("chamfer");
                if (c.topLeft)
                    ch.symbol("top_left");
                if (c.topRight)
                    ch.symbol("top_right");
                if (c.bottomLeft)
                    ch.symbol("bottom_left");
                if (c.bottomRight)
                    ch.symbol("bottom_right");
                return ch;
            }

            List primitives(const std::vector<board::PadPrimitive>& items) {
                List l("primitives");
                for (const auto& item : items) {
                    if (const auto* g = qicad::getIf<board::ShapeItem>(&item)) {
                        l.add(graphic(*g, "gr_", /*primitive=*/true));
                    } else if (const auto* v = qicad::getIf<board::PadThermalVector>(&item)) {
                        List vector("gr_vector");
                        vector.add(pointForm("start", v->start));
                        vector.add(pointForm("end", v->end));
                        extra(vector, v->extra);
                        l.add(std::move(vector));
                    } else {
                        l.add(nodeOf(item));
                    }
                }
                return l;
            }

            List padstack(const board::Padstack& p) {
                static constexpr std::array<std::string_view, 3> modes = {"normal", "front_inner_back", "custom"};
                static constexpr std::array<std::string_view, 6> shapes = {"circle", "rect", "oval", "trapezoid", "roundrect", "custom"};
                List l("padstack");
                if (p.mode) {
                    l.add(List("mode").symbol(pick(modes, *p.mode)));
                }
                for (const auto& layer : p.layers) {
                    List entry("layer");
                    entry.string(layer.name);
                    if (layer.shape) {
                        entry.add(List("shape").symbol(pick(shapes, *layer.shape)));
                    }
                    if (layer.size) {
                        List size("size");
                        num(size, layer.size->x());
                        num(size, layer.size->y());
                        entry.add(std::move(size));
                    }
                    optPoint(entry, "offset", layer.offset);
                    optPoint(entry, "rect_delta", layer.rectangleDelta);
                    optNumber(entry, "roundrect_rratio", layer.roundrectRratio);
                    optNumber(entry, "chamfer_ratio", layer.chamferRatio);
                    if (layer.chamfer) {
                        entry.add(chamfer(*layer.chamfer));
                    }
                    optNumber(entry, "thermal_bridge_width", layer.thermalBridgeWidth);
                    optAngle(entry, "thermal_bridge_angle", layer.thermalBridgeAngle);
                    optNumber(entry, "thermal_gap", layer.thermalGap);
                    zoneConnect(entry, layer.zoneConnect);
                    optNumber(entry, "clearance", layer.clearance);
                    if (!layer.primitives.empty()) {
                        entry.add(primitives(layer.primitives));
                    }
                    extra(entry, layer.extra);
                    l.add(std::move(entry));
                }
                extra(l, p.extra);
                return l;
            }

            List pad(const board::PadItem& p) {
                static constexpr std::array<std::string_view, 5> types = {"thru_hole", "smd", "connect", "np_thru_hole", "non_component"};
                static constexpr std::array<std::string_view, 6> shapes = {"circle", "rect", "oval", "trapezoid", "roundrect", "custom"};
                List l("pad");
                l.string(p.number);
                l.symbol(pick(types, p.type));
                l.symbol(pick(shapes, p.shape));
                l.add(placement(p.position()));
                if (p.size) {
                    List s("size");
                    num(s, p.size->x());
                    num(s, p.size->y());
                    l.add(std::move(s));
                }
                if (p.drill) {
                    List d("drill");
                    if (p.drill->oval) {
                        d.symbol("oval");
                        num(d, p.drill->width.value_or(0.0));
                        num(d, p.drill->height.value_or(0.0));
                    } else if (p.drill->diameter) {
                        num(d, *p.drill->diameter);
                    }
                    optPoint(d, "offset", p.drill->offset);
                    extra(d, p.drill->extra);
                    l.add(std::move(d));
                }
                if (!p.layers.empty()) {
                    l.add(stringsForm("layers", p.layers));
                }
                optBool(l, "remove_unused_layers", p.removeUnusedLayers);
                optBool(l, "keep_end_layers", p.keepEndLayers);
                optNumber(l, "roundrect_rratio", p.roundrectRratio);
                optNumber(l, "chamfer_ratio", p.chamferRatio);
                if (p.chamfer) {
                    l.add(chamfer(*p.chamfer));
                }
                if (p.net) {
                    l.add(net(*p.net));
                }
                optString(l, "pinfunction", p.pinFunction);
                optString(l, "pintype", p.pinType);
                optPoint(l, "rect_delta", p.rectangleDelta);
                optNumber(l, "die_length", p.dieLength);
                optNumber(l, "die_delay", p.dieDelay);
                if (p._legacy.dieDelayLength) {
                    fail(ErrorCode::ConversionRefused, "pad \"" + p.number + "\" has a die_delay length from a file before format " +
                                                           std::to_string(board::versions::dieDelayTime) +
                                                           ", which has no current representation (the current die_delay is a time)");
                }
                optNumber(l, "solder_mask_margin", p.solderMaskMargin);
                optNumber(l, "solder_paste_margin", p.solderPasteMargin);
                optNumber(l, "solder_paste_margin_ratio", p.solderPasteMarginRatio);
                optNumber(l, "clearance", p.clearance);
                zoneConnect(l, p.zoneConnect);
                if (!p.zoneLayerConnections.empty()) {
                    l.add(stringsForm("zone_layer_connections", p.zoneLayerConnections));
                }
                optNumber(l, "thermal_bridge_width", p.thermalBridgeWidth);
                optAngle(l, "thermal_bridge_angle", p.thermalBridgeAngle);
                optNumber(l, "thermal_gap", p.thermalGap);
                layerSpanDrill(l, "backdrill", p.backdrill);
                layerSpanDrill(l, "tertiary_drill", p.tertiaryDrill);
                postMachining(l, "front_post_machining", p.frontPostMachining);
                postMachining(l, "back_post_machining", p.backPostMachining);
                optBool(l, "locked", p.locked());
                if (p.property) {
                    static constexpr std::array<std::string_view, 8> properties = {"pad_prop_bga",        "pad_prop_fiducial_glob", "pad_prop_fiducial_loc",
                                                                                   "pad_prop_testpoint",  "pad_prop_heatsink",      "pad_prop_castellated",
                                                                                   "pad_prop_mechanical", "pad_prop_pressfit"};
                    List prop("property");
                    prop.symbol(pick(properties, *p.property));
                    l.add(std::move(prop));
                }
                if (p.simulationElectricalType) {
                    static constexpr std::array<std::string_view, 2> simulationTypes = {"source", "sink"};
                    l.add(List("sim_electrical_type").symbol(pick(simulationTypes, *p.simulationElectricalType)));
                }
                custom(l, p.customProperties);
                if (!p.primitives.empty()) {
                    l.add(primitives(p.primitives));
                }
                if (p.padstack) {
                    l.add(padstack(*p.padstack));
                }
                uuid(l, p.uuid());
                extra(l, p.extra);
                return l;
            }

            List zonePlacement(const board::ZonePlacement& p) {
                List l("placement");
                l.add(boolForm("enabled", p.enabled));
                if (p.source) {
                    static constexpr std::array<std::string_view, 3> heads = {"sheetname", "component_class", "group"};
                    l.add(stringForm(pick(heads, p.source->type), p.source->name));
                }
                if (p.link) {
                    List link("link");
                    link.string(p.link->uuid.str());
                    link.add(boolForm("placement", p.link->placement));
                    link.add(boolForm("routing", p.link->routing));
                    link.add(boolForm("connected_routing", p.link->connectedRouting));
                    link.add(boolForm("other_items", p.link->otherItems));
                    link.add(boolForm("group_items", p.link->groupItems));
                    link.add(boolForm("locked_items", p.link->lockedItems));
                    if (p.link->anchor) {
                        link.add(stringForm("anchor", p.link->anchor->str()));
                    }
                    extra(link, p.link->extra);
                    l.add(std::move(link));
                }
                extra(l, p.extra);
                return l;
            }

            List zoneFill(const board::ZoneFill& z, bool filled) {
                List f("fill");
                if (filled) {
                    f.symbol("yes");
                }
                if (z.mode != board::ZoneFillMode::Polygon) {
                    static constexpr std::array<std::string_view, 3> modes = {"polygon", "hatch", "thieving"};
                    List mode("mode");
                    mode.symbol(pick(modes, z.mode));
                    f.add(std::move(mode));
                }
                optNumber(f, "thermal_gap", z.thermalGap);
                optNumber(f, "thermal_bridge_width", z.thermalBridgeWidth);
                if (z.smoothing) {
                    static constexpr std::array<std::string_view, 2> styles = {"chamfer", "fillet"};
                    List smoothing("smoothing");
                    smoothing.symbol(pick(styles, *z.smoothing));
                    f.add(std::move(smoothing));
                }
                optNumber(f, "radius", z.radius);
                if (z.islandRemoval) {
                    optInteger(f, "island_removal_mode", static_cast<std::int64_t>(*z.islandRemoval));
                }
                optNumber(f, "island_area_min", z.islandAreaMin);
                optNumber(f, "hatch_thickness", z.hatchThickness);
                optNumber(f, "hatch_gap", z.hatchGap);
                optAngle(f, "hatch_orientation", z.hatchOrientation);
                optInteger(f, "hatch_smoothing_level", z.hatchSmoothingLevel);
                optNumber(f, "hatch_smoothing_value", z.hatchSmoothingValue);
                if (z.hatchBorderAlgorithm) {
                    static constexpr std::array<std::string_view, 2> algorithms = {"hatch_thickness", "min_thickness"};
                    List algorithm("hatch_border_algorithm");
                    algorithm.symbol(pick(algorithms, *z.hatchBorderAlgorithm));
                    f.add(std::move(algorithm));
                }
                optNumber(f, "hatch_min_hole_area", z.hatchMinHoleArea);
                if (z.thieving) {
                    static constexpr std::array<std::string_view, 3> patterns = {"dots", "squares", "hatch"};
                    List t("thieving");
                    List type("type");
                    type.symbol(pick(patterns, z.thieving->pattern));
                    t.add(std::move(type));
                    t.add(numberForm("size", z.thieving->size));
                    t.add(numberForm("gap", z.thieving->gap));
                    t.add(numberForm("width", z.thieving->width));
                    t.add(boolForm("stagger", z.thieving->stagger));
                    t.add(numberForm("orientation", z.thieving->orientation.degrees()));
                    extra(t, z.thieving->extra);
                    f.add(std::move(t));
                }
                extra(f, z.extra);
                return f;
            }

            /// `stored`: the zone's fill, if it has one.
            List zone(const board::ZoneItem& z, const board::StoredZoneFill* stored) {
                List l("zone");
                if (const auto zoneNet = z.effectiveNet()) {
                    l.add(net(*zoneNet));
                }
                optBool(l, "locked", z.locked());
                if (!z.layers.empty()) {
                    if (z.layers.size() == 1) {
                        l.add(stringForm("layer", z.layers.front()));
                    } else {
                        l.add(stringsForm("layers", z.layers));
                    }
                }
                uuid(l, z.uuid());
                if (!z.name.empty()) {
                    l.add(stringForm("name", z.name));
                }
                if (z.hatch) {
                    static constexpr std::array<std::string_view, 3> styles = {"none", "edge", "full"};
                    List h("hatch");
                    h.symbol(pick(styles, z.hatch->style));
                    num(h, z.hatch->pitch);
                    l.add(std::move(h));
                }
                optInteger(l, "priority", z.priority);
                if (z.attributes) {
                    List a("attr");
                    if (z.attributes->teardrop) {
                        static constexpr std::array<std::string_view, 2> types = {"padvia", "track_end"};
                        List t("teardrop");
                        List type("type");
                        type.symbol(pick(types, z.attributes->teardrop->type));
                        t.add(std::move(type));
                        extra(t, z.attributes->teardrop->extra);
                        a.add(std::move(t));
                    }
                    extra(a, z.attributes->extra);
                    l.add(std::move(a));
                }
                if (z.connectPads) {
                    static constexpr std::array<std::string_view, 4> modes = {"", "yes", "no", "thru_hole_only"};
                    List cp("connect_pads");
                    if (z.connectPads->mode != board::PadConnection::ThermalReliefs) {
                        cp.symbol(pick(modes, z.connectPads->mode));
                    }
                    optNumber(cp, "clearance", z.connectPads->clearance);
                    extra(cp, z.connectPads->extra);
                    l.add(std::move(cp));
                }
                optNumber(l, "min_thickness", z.minThickness);
                if (z.keepout) {
                    List k("keepout");
                    const auto rule = [&k](std::string name, board::KeepoutRule r) {
                        List entry(std::move(name));
                        entry.symbol(r == board::KeepoutRule::Allowed ? "allowed" : "not_allowed");
                        k.add(std::move(entry));
                    };
                    rule("tracks", z.keepout->tracks);
                    rule("vias", z.keepout->vias);
                    rule("pads", z.keepout->pads);
                    rule("copperpour", z.keepout->copperpour);
                    rule("footprints", z.keepout->footprints);
                    extra(k, z.keepout->extra);
                    l.add(std::move(k));
                }
                if (z.placement) {
                    l.add(zonePlacement(*z.placement));
                }
                if (z.fill || (stored && stored->filled)) {
                    l.add(zoneFill(z.fill.value_or(board::ZoneFill{}), stored && stored->filled));
                }
                layerProperties(l, z.layerProperties, "a zone");
                // Its curves are lines here; encodeBoard() writes the curves themselves.
                const detail::WrittenOutlines outlines = detail::writtenOutlines(z, _maxError);
                for (std::size_t i = 0; i < z.polygons.size(); ++i) {
                    const board::ZonePolygon& polygon = z.polygons[i];
                    List pl("polygon");
                    pl.add(points(outlines.paths[i]));
                    extra(pl, polygon.extra);
                    l.add(std::move(pl));
                }
                static const std::vector<board::FilledPolygon> none;
                for (const auto& polygon : stored ? stored->polygons : none) {
                    std::vector<geo::BRep2d::Loop> loops = fillLoops(polygon.shape);
                    if (loops.empty()) {
                        loops.emplace_back();
                    }
                    // A record for each part; its extra material goes with
                    // the first.
                    for (std::size_t i = 0; i < loops.size(); ++i) {
                        List pl("filled_polygon");
                        if (!polygon.layer.empty()) {
                            pl.add(stringForm("layer", polygon.layer));
                        }
                        if (polygon.island) {
                            optBool(pl, "island", true);
                        }
                        pl.add(points(shapePath(geo::BRep2d{{std::move(loops[i])}})));
                        if (i == 0) {
                            extra(pl, polygon.extra);
                        }
                        l.add(std::move(pl));
                    }
                }
                for (auto a = z.customProperties.begin(); a != z.customProperties.end(); ++a) {
                    for (auto b = std::next(a); b != z.customProperties.end(); ++b) {
                        if (sameNameIgnoringAsciiCase(a->name, b->name)) {
                            fail(ErrorCode::InvalidValue, "a zone holds more than one custom property named \"" + b->name + "\", ignoring case");
                        }
                    }
                }
                custom(l, z.customProperties);
                extra(l, z.extra);
                return l;
            }

            template <class T>
            void trackTail(List& l, const T& t) {
                optNumber(l, "width", t.width);
                optBool(l, "locked", t.locked());
                layerTail(l, t);
                if (t.net) {
                    l.add(net(*t.net));
                }
                uuid(l, t.uuid());
                extra(l, t.extra);
            }

            /// A point computed from a position and a relative or curved member,
            /// in board coordinates, rounded to the nanometre (the board
            /// format's resolution) so that a point read is written back as it
            /// was, not with the rounding error of the computation.
            static Point2d placed(const geo::RigidTransform& position, const Point2d& local) {
                const Point2d p = transformPoint(position.matrix(), local);
                const auto nanometres = [](double v) { return std::round(v * 1e6) / 1e6; };
                return Point2d{nanometres(p.x()), nanometres(p.y())};
            }

            List segment(const board::SegmentItem& s) {
                List l("segment");
                l.add(pointForm("start", s.position().position));
                l.add(pointForm("end", placed(s.position(), s.end)));
                trackTail(l, s);
                return l;
            }

            /// The mid point is written as the arc's position, which the arc
            /// passes through.
            List trackArc(const board::TrackArcItem& a) {
                List l("arc");
                l.add(pointForm("start", placed(a.position(), a.arc.startPoint())));
                l.add(pointForm("mid", a.position().position));
                l.add(pointForm("end", placed(a.position(), a.arc.endPoint())));
                trackTail(l, a);
                return l;
            }

            /// `(front_post_machining KIND [(size L)] [(depth L)] [(angle DEGREES)])`, to a tenth of a degree.
            void postMachining(List& l, std::string head, const std::optional<board::PostMachining>& m) {
                if (!m) {
                    return;
                }
                static constexpr std::array<std::string_view, 2> kinds = {"counterbore", "countersink"};
                List ml(std::move(head));
                ml.symbol(pick(kinds, m->kind));
                optNumber(ml, "size", m->size);
                optNumber(ml, "depth", m->depth);
                if (m->angle) {
                    optAngle(ml, "angle", Angled::degrees(std::round(m->angle->degrees() * 10.0) / 10.0));
                }
                extra(ml, m->extra);
                l.add(std::move(ml));
            }

            /// `(backdrill (size D) (layers START END))` / `(tertiary_drill ...)`.
            void layerSpanDrill(List& l, std::string head, const std::optional<board::LayerSpanDrill>& d) {
                // One with no size, or that starts from no layer, drills nothing.
                if (!d || !(d->size.value_or(0.0) > 0.0) || d->startLayer.value_or("").empty()) {
                    return;
                }
                List dl(std::move(head));
                optNumber(dl, "size", d->size);
                if (d->startLayer || d->endLayer) {
                    List layers("layers");
                    layers.string(d->startLayer.value_or(""));
                    layers.string(d->endLayer.value_or(""));
                    dl.add(std::move(layers));
                }
                extra(dl, d->extra);
                l.add(std::move(dl));
            }

            List viaPadstack(const board::ViaPadstack& p) {
                List l("padstack");
                l.add(List("mode").symbol(p.mode == board::PadstackMode::Custom ? "custom" : "front_inner_back"));
                for (const auto& layer : p.layers) {
                    List entry("layer");
                    entry.string(layer.name);
                    List size("size");
                    num(size, layer.diameter);
                    entry.add(std::move(size));
                    l.add(std::move(entry));
                }
                return l;
            }

            List via(const board::ViaItem& v) {
                List l("via");
                static constexpr std::array<std::string_view, 4> types = {"", "blind", "buried", "micro"};
                if (auto type = pick(types, v.type); !type.empty()) {
                    l.symbol(std::move(type));  // through vias have no type atom
                }
                l.add(pointForm("at", v.position().position));
                optNumber(l, "size", v.size);
                optNumber(l, "drill", v.drill);
                layerSpanDrill(l, "backdrill", v.backdrill);
                layerSpanDrill(l, "tertiary_drill", v.tertiaryDrill);
                postMachining(l, "front_post_machining", v.frontPostMachining);
                postMachining(l, "back_post_machining", v.backPostMachining);
                if (v.layers) {
                    List layers("layers");
                    layers.string(v.layers->start);
                    layers.string(v.layers->end);
                    l.add(std::move(layers));
                }
                optBool(l, "remove_unused_layers", v.removeUnusedLayers);
                optBool(l, "keep_end_layers", v.keepEndLayers);
                optBool(l, "start_end_only", v.startEndOnly);
                optBool(l, "locked", v.locked());
                optBool(l, "free", v.free);
                if (!v.zoneLayerConnections.empty()) {
                    l.add(stringsForm("zone_layer_connections", v.zoneLayerConnections));
                }
                for (const auto& [head, protection] :
                     {std::pair{"tenting", &v.tenting}, std::pair{"covering", &v.covering}, std::pair{"plugging", &v.plugging}}) {
                    if (*protection) {
                        l.add(viaProtection(head, **protection));
                    }
                }
                optBool(l, "filling", v.filling);
                optBool(l, "capping", v.capping);
                if (v.padstack) {
                    l.add(viaPadstack(*v.padstack));
                }
                if (v.net) {
                    l.add(net(*v.net));
                }
                uuid(l, v.uuid());
                extra(l, v.extra);
                return l;
            }

            /// A footprint's children mapped from its own frame to the frame of the
            /// written format's `at` placement: text and pad angles become absolute, and zone
            /// outlines and images board coordinates.  Records a failure when that is not
            /// possible.
            board::FootprintInstanceItem legacyFrame(board::FootprintInstanceItem instance) {
                board::FootprintContent& f = instance.footprint;
                const std::string what = "footprint \"" + f.libraryId + "\"";
                // Text boxes kept in the legacy frame of the placement they were read
                // with stay valid only under that same placement.
                const bool keptFrame = instance.unresolvedFrame.has_value();
                if (keptFrame && instance.transform() != instance.unresolvedFrame) {
                    fail(ErrorCode::ConversionRefused, what +
                                                           " holds text boxes in the legacy frame of the placement it was read with, so it cannot be "
                                                           "written with a different placement");
                    return instance;
                }
                const geo::SimilarityTransform t = instance.transform();
                if (t.scale != Point2d{1.0, 1.0}) {
                    fail(ErrorCode::ConversionRefused, what + " has a non-unit transform scale, which (at X Y [ANGLE]) placement cannot express");
                    return instance;
                }
                const bool rotated = t.angle != Angled::degrees(0.0);
                if (t.position == Point2d{} && !rotated) {
                    return instance;  // the frames coincide
                }
                const auto boardPoint = [&t](const Point2d& p) {
                    const Point2d turned = rotate(p, Point2d{}, t.angle);
                    return Point2d{turned.x() + t.position.x(), turned.y() + t.position.y()};
                };
                const auto toBoard = [&](geo::BRep2d& shape) {
                    shape = detail::withoutCurves(std::move(shape), _maxError);
                    for (auto& loop : shape.loops) {
                        std::vector<PathElement> points = detail::loopPath(loop);
                        for (auto& e : points) {
                            if (auto* p = qicad::getIf<Point2d>(&e)) {
                                *p = boardPoint(*p);
                            } else if (auto* arc = qicad::getIf<PathArc>(&e)) {
                                *arc = PathArc{boardPoint(arc->start), boardPoint(arc->mid), boardPoint(arc->end)};
                            }
                        }
                        loop = detail::pathLoop(points);
                    }
                };
                const auto absolute = [&](geo::RigidTransform& position) {
                    if (rotated) {
                        position.angle = (position.angle + t.angle).normalised();
                    }
                };
                for (auto& item : f.items) {
                    if (auto* text = qicad::getIf<board::FootprintText>(&item)) {
                        absolute(text->position);
                    } else if (auto* property = qicad::getIf<board::FootprintProperty>(&item)) {
                        absolute(property->position);
                    } else if (auto* pad = qicad::getIf<board::PadItem>(&item)) {
                        geo::RigidTransform position = pad->position();
                        absolute(position);
                        pad->setPosition(position);
                    } else if (auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                        for (auto& polygon : zone->polygons) {
                            toBoard(polygon.shape);
                        }
                    } else if (auto* point = qicad::getIf<board::ReferencePointItem>(&item)) {
                        point->setPosition(geo::RigidTransform{boardPoint(point->position().position), point->position().angle});
                    } else if (auto* image = qicad::getIf<board::ImageItem>(&item)) {
                        geo::RigidTransform position{boardPoint(image->position().position), image->position().angle};
                        absolute(position);
                        image->setPosition(position);
                    } else if (qicad::holdsAlternative<board::TextBoxItem>(item) && !keptFrame) {
                        fail(ErrorCode::ConversionRefused, what + " contains (fp_text_box ...), whose frame under (at ...) placement is not specified");
                    }
                }
                for (auto& stored : instance.footprint.zoneFills) {
                    for (auto& polygon : stored.polygons) {
                        toBoard(polygon.shape);
                    }
                }
                return instance;
            }

            /// `standalone`: a footprint file's root, which declares its own version
            /// (in a board, the board version governs and none is written).
            List footprint(const board::FootprintInstanceItem& source, bool standalone) {
                const board::FootprintInstanceItem instance = legacyFrame(source);
                const board::FootprintContent& f = instance.footprint;
                if (const auto colon = f.libraryId.find(':'); colon != std::string::npos && f.libraryId.find(':', colon + 1) != std::string::npos) {
                    fail(ErrorCode::InvalidValue, "footprint \"" + f.libraryId +
                                                      "\": the first colon separates the library from the item name, "
                                                      "which cannot contain one");
                }
                List l("footprint");
                l.string(f.libraryId);
                if (standalone) {
                    optInteger(l, "version", f.version);
                }
                generator(l, f.generator);
                optString(l, "layer", instance.layer());
                uuid(l, instance.uuid());
                // A footprint file's definition has no placement of its own.
                if (const geo::RigidTransform& at = instance.position(); !standalone || at != geo::RigidTransform{}) {
                    l.add(placement(at));
                }
                optBool(l, "locked", instance.locked());
                optBool(l, "placed", instance.placed);
                optString(l, "descr", f.description);
                optString(l, "tags", f.tags);
                optString(l, "path", instance.path);
                optString(l, "sheetname", instance.sheetname);
                optString(l, "sheetfile", instance.sheetfile);
                if (!f.attributes.empty()) {
                    List attr("attr");
                    for (const auto& a : f.attributes) {
                        attr.symbol(a);
                    }
                    l.add(std::move(attr));
                }
                if (!f.privateLayers.empty()) {
                    l.add(stringsForm("private_layers", f.privateLayers));
                }
                optNumber(l, "height", f.height);
                if (!f.netTiePadGroups.empty()) {
                    l.add(stringsForm("net_tie_pad_groups", f.netTiePadGroups));
                }
                optBool(l, "duplicate_pad_numbers_are_jumpers", f.duplicatePadNumbersAreJumpers);
                if (!f.jumperPadGroups.empty()) {
                    List groups("jumper_pad_groups");
                    for (const auto& g : f.jumperPadGroups) {
                        groups.add(stringsForm("", g));  // a group has no head keyword
                    }
                    l.add(std::move(groups));
                }
                optNumber(l, "solder_mask_margin", f.solderMaskMargin);
                optNumber(l, "solder_paste_margin", f.solderPasteMargin);
                optNumber(l, "solder_paste_margin_ratio", f.solderPasteMarginRatio);
                optNumber(l, "clearance", f.clearance);
                zoneConnect(l, f.zoneConnect);
                if (!f.componentClasses.empty()) {
                    List classes("component_classes");
                    for (const auto& c : f.componentClasses) {
                        classes.add(stringForm("class", c));
                    }
                    l.add(std::move(classes));
                }
                optBool(l, "embedded_fonts", f.embeddedFonts);
                if (!f.embeddedFiles.empty()) {
                    l.add(embeddedFiles(f.embeddedFiles));
                }
                if (!f.stackup.empty()) {
                    List stackup("stackup");
                    for (const auto& layer : f.stackup) {
                        stackup.add(stringForm("layer", layer));
                    }
                    l.add(std::move(stackup));
                }
                if (!f.units.empty()) {
                    List units("units");
                    for (const auto& u : f.units) {
                        List unit("unit");
                        unit.add(stringForm("name", u.name));
                        unit.add(stringsForm("pins", u.pins));
                        extra(unit, u.extra);
                        units.add(std::move(unit));
                    }
                    l.add(std::move(units));
                }
                custom(l, f.customProperties);
                for (std::size_t index = 0; index < f.items.size(); ++index) {
                    const auto& item = f.items[index];
                    qicad::visit(
                        [&](const auto& v) {
                            using T = std::decay_t<decltype(v)>;
                            if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                                List p("property");
                                p.string(v.name);
                                p.string(v.attributes.text.text);
                                // Footprint filters are metadata, with no placement or effects.
                                // (Its angle is the footprint's here, as a field's is written.)
                                board::TextAttributes bare = v.attributes;
                                bare.text.text.clear();
                                const bool metadata = v.name == "ki_fp_filters" && v.position.position == Point2d() && bare == board::TextAttributes();
                                if (!metadata) {
                                    textAttributes(p, v.position, v.attributes);
                                }
                                extra(p, v.extra);
                                l.add(std::move(p));
                            } else if constexpr (std::is_same_v<T, board::FootprintText>) {
                                static constexpr std::array<std::string_view, 3> roles = {"reference", "value", "user"};
                                List t("fp_text");
                                t.symbol(pick(roles, v.role));
                                t.string(v.attributes.text.text);
                                textAttributes(t, v.position, v.attributes);
                                extra(t, v.extra);
                                l.add(std::move(t));
                            } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                                l.add(graphic(v, "fp_"));
                            } else if constexpr (std::is_same_v<T, board::PadItem>) {
                                l.add(pad(v));
                            } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                                l.add(zone(v, storedFill(f.zoneFills, index)));
                            } else if constexpr (std::is_same_v<T, GroupItem>) {
                                l.add(group(v));
                            } else if constexpr (std::is_same_v<T, board::Model3D>) {
                                l.add(model(v));
                            } else if constexpr (std::is_same_v<T, board::FootprintVariant>) {
                                l.add(variant(v));
                            } else if constexpr (std::is_same_v<T, board::ReferencePointItem>) {
                                l.add(referencePoint(v));
                            } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                                l.add(textBox(v, "fp_"));
                            } else if constexpr (std::is_same_v<T, board::TableItem>) {
                                l.add(table(v));
                            } else if constexpr (std::is_same_v<T, board::ImageItem>) {
                                l.add(image(v, detail::turnsByQuarters(_version, f.version)));
                            } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                                l.add(dimension(v));
                            } else if constexpr (std::is_same_v<T, board::ExtrudedBody>) {
                                l.add(extrudedBody(v));
                            } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                                l.add(barcode(v));
                            } else if constexpr (std::is_same_v<T, board::ConstraintItem>) {
                                l.add(constraint(v));
                            } else {
                                l.add(nodeOf(v));
                            }
                        },
                        item);
                }
                return l;
            }

            /// The inherited value (-1) is not written.
            static void zoneConnect(List& l, const std::optional<std::int64_t>& v) {
                if (v && *v != -1) {
                    optInteger(l, "zone_connect", v);
                }
            }

            List vector3(std::string head, const Vector3d& v) {
                List xyz("xyz");
                num(xyz, v.x());
                num(xyz, v.y());
                num(xyz, v.z());
                List l(std::move(head));
                l.add(std::move(xyz));
                return l;
            }

            void stackupSection(List& l, const board::StackupSublayer& s) {
                optString(l, "color", s.color);
                if (s.thickness) {
                    List t("thickness");
                    num(t, *s.thickness);
                    if (s.thicknessLocked) {
                        t.symbol("locked");
                    }
                    l.add(std::move(t));
                }
                optString(l, "material", s.material);
                optNumber(l, "epsilon_r", s.epsilonR);
                optNumber(l, "loss_tangent", s.lossTangent);
                optNumber(l, "spec_frequency", s.specificationFrequency);
                if (s.dielectricModel) {
                    static constexpr std::array<std::string_view, 2> models = {"constant", "djordjevic_sarkar"};
                    l.add(List("dielectric_model").symbol(pick(models, *s.dielectricModel)));
                }
                extra(l, s.extra);
            }

            List stackup(const board::Stackup& s) {
                List l("stackup");
                for (const auto& layer : s.layers) {
                    List entry("layer");
                    entry.string(layer.name);
                    optString(entry, "type", layer.type);
                    stackupSection(entry, layer.properties);
                    for (const auto& sub : layer.sublayers) {
                        entry.symbol("addsublayer");
                        stackupSection(entry, sub);
                    }
                    l.add(std::move(entry));
                }
                optString(l, "copper_finish", s.copperFinish);
                optBool(l, "dielectric_constraints", s.dielectricConstraints);
                if (s.edgeConnector) {
                    static constexpr std::array<std::string_view, 3> connectors = {"no", "yes", "bevelled"};
                    l.add(List("edge_connector").symbol(pick(connectors, *s.edgeConnector)));
                }
                optBool(l, "castellated_pads", s.castellatedPads);
                optBool(l, "edge_plating", s.edgePlating);
                extra(l, s.extra);
                return l;
            }

            static List viaProtection(std::string head, const board::ViaProtection& v) {
                List l(std::move(head));
                optBool(l, "front", v.front);
                optBool(l, "back", v.back);
                extra(l, v.extra);
                return l;
            }

            /// `properties`, each `(property (layer L) (hatch_position (xy X
            /// Y)))`, added to `l`; `owner` names what holds them.
            void layerProperties(List& l, const std::vector<board::ZoneLayerProperties>& properties, const std::string& owner) {
                for (const auto& p : properties) {
                    if (std::ranges::count(properties, p.layer, &board::ZoneLayerProperties::layer) > 1) {
                        fail(ErrorCode::InvalidValue, owner + " holds more than one hatch position for layer \"" + p.layer + "\"");
                    }
                    List pl("property");
                    pl.add(stringForm("layer", p.layer));
                    List position("hatch_position");
                    position.add(pointForm("xy", p.hatchPosition));
                    pl.add(std::move(position));
                    extra(pl, p.extra);
                    l.add(std::move(pl));
                }
            }

            /// The `(tolerance ...)` list of a drill symbol profile.
            List drillTolerances(const board::DrillTolerances& t) {
                List out("tolerance");
                for (const auto& entry : t.entries) {
                    List e(entry.diameter ? "drill" : (entry.plated ? "plated" : "non_plated"));
                    if (entry.diameter) {
                        e.symbol(entry.plated ? "plated" : "non_plated");
                        e.number(*entry.diameter);
                    }
                    e.number(entry.deviation.plus);
                    e.number(entry.deviation.minus);
                    out.add(std::move(e));
                }
                extra(out, t.extra);
                return out;
            }

            /// The typed tolerance goes into the `drill_symbol_profile` record
            /// among the kept setup members, in its documented place: after
            /// `freeze_assignments` and before the assignments.  A record is
            /// made when there is none to hold it.  The written format has no
            /// place for the list, so writing it is refused (see laterForm()).
            void addDrillTolerances(List& setup, const board::DrillTolerances& t) {
                List tolerance = drillTolerances(t);
                for (auto& member : setup.args) {
                    auto* profile = std::get_if<List>(&member.value);
                    if (!profile || profile->head != "drill_symbol_profile") {
                        continue;
                    }
                    std::size_t at = profile->args.size();
                    for (std::size_t i = 0; i < profile->args.size(); ++i) {
                        const auto* child = std::get_if<List>(&profile->args[i].value);
                        if (child && child->head == "assignment") {
                            at = i;
                            break;
                        }
                        if (child && child->head == "freeze_assignments") {
                            at = i + 1;
                        }
                    }
                    profile->args.insert(profile->args.begin() + static_cast<std::ptrdiff_t>(at), Node(std::move(tolerance)));
                    return;
                }
                List profile("drill_symbol_profile");
                profile.add(std::move(tolerance));
                setup.args.push_back(Node(std::move(profile)));
            }

            List setup(const board::Setup& s) {
                List l("setup");
                if (s.stackup) {
                    l.add(stackup(*s.stackup));
                }
                optNumber(l, "pad_to_mask_clearance", s.padToMaskClearance);
                optNumber(l, "solder_mask_min_width", s.solderMaskMinWidth);
                optNumber(l, "solder_mask_to_copper_clearance", s.solderMaskToCopperClearance);
                optNumber(l, "pad_to_paste_clearance", s.padToPasteClearance);
                optNumber(l, "pad_to_paste_clearance_ratio", s.padToPasteClearanceRatio);
                optBool(l, "allow_soldermask_bridges_in_footprints", s.allowSoldermaskBridgesInFootprints);
                if (s.tenting) {
                    l.add(viaProtection("tenting", *s.tenting));
                }
                if (s.covering) {
                    l.add(viaProtection("covering", *s.covering));
                }
                if (s.plugging) {
                    l.add(viaProtection("plugging", *s.plugging));
                }
                optBool(l, "capping", s.capping);
                optBool(l, "filling", s.filling);
                if (s.zoneDefaults) {
                    List d("zone_defaults");
                    layerProperties(d, s.zoneDefaults->layerProperties, "the zone defaults");
                    extra(d, s.zoneDefaults->extra);
                    l.add(std::move(d));
                }
                if (s.auxiliaryAxisOrigin) {
                    l.add(pointForm("aux_axis_origin", *s.auxiliaryAxisOrigin));
                }
                if (s.gridOrigin) {
                    l.add(pointForm("grid_origin", *s.gridOrigin));
                }
                extra(l, s.extra);
                if (s.drillTolerances && !s.drillTolerances->entries.empty()) {
                    addDrillTolerances(l, *s.drillTolerances);
                }
                return l;
            }

            /// Not written when there is no layer.
            void layerWithKnockout(List& l, const std::string& layer, bool knockout) {
                if (!layer.empty()) {
                    List ll("layer");
                    ll.string(layer);
                    if (knockout) {
                        ll.symbol("knockout");
                    }
                    l.add(std::move(ll));
                }
            }

            List boardText(const board::TextItem& t) {
                List l("gr_text");
                l.string(t.text.text);
                l.add(placement(t.position()));
                layerWithKnockout(l, t.layer(), t.knockout);
                uuid(l, t.uuid());
                optBool(l, "locked", t.locked());
                optEffects(l, t.text, t.effectsExtra, /*schematic=*/false);
                extra(l, t.extra);
                return l;
            }

            /// The start (the text's position) is written when there are no corner
            /// points.
            template <class T>
            void boxGeometry(List& l, const T& b) {
                if (b.points.empty()) {
                    l.add(pointForm("start", b.position().position));
                }
                optPoint(l, "end", b.end);
                if (!b.points.empty()) {
                    l.add(points(b.points));
                }
                if (b.position().angle != Angled::degrees(0.0)) {
                    l.add(numberForm("angle", b.position().angle.degrees()));
                }
                if (b.margins) {
                    l.add(margins(*b.margins));
                }
            }

            List textBox(const board::TextBoxItem& b, std::string_view prefix) {
                List l(std::string(prefix) + "text_box");
                l.string(b.text.text);
                boxGeometry(l, b);
                layerWithKnockout(l, b.layer(), b.knockout);
                uuid(l, b.uuid());
                optBool(l, "locked", b.locked());
                optEffects(l, b.text, b.effectsExtra, /*schematic=*/false);
                optBool(l, "border", b.border);
                if (b.stroke) {
                    l.add(stroke(*b.stroke));
                }
                extra(l, b.extra);
                return l;
            }

            List table(const board::TableItem& t) {
                List l("table");
                tableMembers(l, t);
                return l;
            }

            /// The `(column ...)` records of a generated table, in display order.
            void tableColumns(List& l, const std::vector<board::TableColumn>& columns) {
                static constexpr std::array<std::string_view, 3> justifications = {"center", "left", "right"};
                for (const auto& c : columns) {
                    List column("column");
                    column.add(List("id").symbol(c.id));
                    optString(column, "name", c.name);
                    if (c.justification) {
                        column.add(List("justify").symbol(pick(justifications, *c.justification)));
                    }
                    if (c.width != 0.0) {
                        optNumber(column, "width", c.width);
                    }
                    if (c.hidden) {
                        optBool(column, "hide", true);
                    }
                    extra(column, c.extra);
                    l.add(std::move(column));
                }
            }

            List drillChart(const board::DrillChartItem& t) {
                List l("drill_chart");
                tableColumns(l, t.columns);
                tableMembers(l, t);
                return l;
            }

            List stackupTable(const board::StackupTableItem& t) {
                static constexpr std::array<std::string_view, 3> units = {"mm", "inch", "mils"};
                List l("stackup_table");
                if (t.units != board::StackupTableUnits::Millimetres) {
                    l.add(List("units").symbol(pick(units, t.units)));
                }
                if (t.precision != 3) {
                    optInteger(l, "precision", t.precision);
                }
                tableColumns(l, t.columns);
                if (!t.rowKeys.empty()) {
                    List keys("row_keys");
                    for (const auto& [row, key] : t.rowKeys) {
                        keys.add(List("key").integer(row).string(key));
                    }
                    l.add(std::move(keys));
                }
                tableMembers(l, t);
                return l;
            }

            /// The members shared by tables and generated tables.
            void tableMembers(List& l, const board::TableItem& t) {
                optInteger(l, "column_count", t.columnCount);
                optBool(l, "locked", t.locked);
                optString(l, "layer", t.layer);
                if (t.border) {
                    l.add(tableBorder(*t.border));
                }
                if (t.separators) {
                    l.add(tableSeparators(*t.separators));
                }
                if (!t.columnWidths.empty()) {
                    l.add(numbers("column_widths", t.columnWidths));
                }
                if (!t.rowHeights.empty()) {
                    l.add(numbers("row_heights", t.rowHeights));
                }
                List cells("cells");
                for (const auto& cell : t.cells) {
                    List c("table_cell");
                    c.string(cell.text.text);
                    boxGeometry(c, cell);
                    if (cell.span) {
                        c.add(span(*cell.span));
                    }
                    optString(c, "layer", cell.layer());
                    uuid(c, cell.uuid());
                    optEffects(c, cell.text, cell.effectsExtra, /*schematic=*/false);
                    optBool(c, "knockout", cell.knockout);
                    extra(c, cell.extra);
                    cells.add(std::move(c));
                }
                l.add(std::move(cells));
                uuid(l, t.uuid);
                extra(l, t.extra);
            }

            /// The written format has no angle for an image: one turned by quarters has
            /// its picture turned instead, and any other is refused (laterForm()).  With
            /// `byQuarters` every angle is one a footprint was turned by, and the picture
            /// follows it as KiCad 10's would.
            List image(const board::ImageItem& source, bool byQuarters = false) {
                constexpr double tolerance = 1e-6;  // degrees
                board::ImageItem img = source;
                const Angled angle = source.position().angle;
                const int turn = detail::pictureTurn(angle);
                if (byQuarters || std::abs((angle - Angled::degrees(90.0 * turn)).normalisedSigned().degrees()) <= tolerance) {
                    using enum detail::PixelChange;
                    if (turn == 0 || detail::changePixels(img, std::array{QuarterTurn, HalfTurn, ThreeQuarterTurn}.at(static_cast<std::size_t>(turn) - 1))) {
                        img.setPosition(geo::RigidTransform(source.position().position));
                    }
                }
                List l("image");
                l.add(pointForm("at", img.position().position));
                optString(l, "layer", img.layer());
                if (img.position().angle != Angled{}) {
                    l.add(List("rotate").number(img.position().angle.degrees()));
                }
                optNumber(l, "scale", img.scale);
                if (img.opacity && *img.opacity != 1.0) {
                    optNumber(l, "opacity", img.opacity);
                }
                optBool(l, "locked", img.locked());
                if (!img.data.empty()) {
                    List data("data");
                    if (img.dataDelimited) {
                        data.symbol("|");
                    }
                    for (const auto& chunk : img.data) {
                        data.symbol(chunk);
                    }
                    if (img.dataDelimited) {
                        data.symbol("|");
                    }
                    l.add(std::move(data));
                }
                uuid(l, img.uuid());
                custom(l, img.customProperties);
                extra(l, img.extra);
                return l;
            }

            List dimension(const board::DimensionItem& d) {
                static constexpr std::array<std::string_view, 5> types = {"aligned", "orthogonal", "leader", "center", "radial"};
                List l("dimension");
                optBool(l, "locked", d.locked);
                l.add(List("type").symbol(pick(types, d.type)));
                optString(l, "layer", d.layer);
                uuid(l, d.uuid);
                if (!d.points.empty()) {
                    l.add(points(d.points));
                }
                optNumber(l, "height", d.height);
                optInteger(l, "orientation", d.orientation);
                optNumber(l, "leader_length", d.leaderLength);
                if (d.text) {
                    l.add(boardText(*d.text));
                }
                if (d.format) {
                    const auto& f = *d.format;
                    List fl("format");
                    optString(fl, "prefix", f.prefix);
                    optString(fl, "suffix", f.suffix);
                    optInteger(fl, "units", f.units);
                    optInteger(fl, "units_format", f.unitsFormat);
                    optInteger(fl, "precision", f.precision);
                    optString(fl, "override_value", f.overrideValue);
                    optBool(fl, "suppress_zeroes", f.suppressZeroes);
                    extra(fl, f.extra);
                    l.add(std::move(fl));
                }
                if (d.style) {
                    const auto& st = *d.style;
                    List sl("style");
                    optNumber(sl, "thickness", st.thickness);
                    optNumber(sl, "arrow_length", st.arrowLength);
                    optInteger(sl, "text_position_mode", st.textPositionMode);
                    if (st.arrowDirection) {
                        static constexpr std::array<std::string_view, 2> directions = {"inward", "outward"};
                        sl.add(List("arrow_direction").symbol(pick(directions, *st.arrowDirection)));
                    }
                    optNumber(sl, "extension_height", st.extensionHeight);
                    optInteger(sl, "text_frame", st.textFrame);
                    optNumber(sl, "extension_offset", st.extensionOffset);
                    optBool(sl, "keep_text_aligned", st.keepTextAligned);
                    extra(sl, st.extra);
                    l.add(std::move(sl));
                }
                extra(l, d.extra);
                return l;
            }

            List target(const board::TargetItem& t) {
                static constexpr std::array<std::string_view, 2> shapes = {"plus", "x"};
                List l("target");
                l.symbol(pick(shapes, t.shape));
                l.add(pointForm("at", t.position().position));
                optNumber(l, "size", t.size);
                optNumber(l, "width", t.width);
                optString(l, "layer", t.layer());
                optBool(l, "locked", t.locked());
                uuid(l, t.uuid());
                extra(l, t.extra);
                return l;
            }

            List barcode(const board::BarcodeItem& b) {
                static constexpr std::array<std::string_view, 5> types = {"code39", "code128", "datamatrix", "qr", "microqr"};
                static constexpr std::array<std::string_view, 4> levels = {"L", "M", "Q", "H"};
                List l("barcode");
                optBool(l, "locked", b.locked());
                // KiCad can't read one without its angle, even of zero.
                List at("at");
                num(at, b.position().position.x());
                num(at, b.position().position.y());
                num(at, b.position().angle.degrees());
                l.add(std::move(at));
                optString(l, "layer", b.layer());
                l.add(pointForm("size", b.size));
                optString(l, "text", b.text);
                optNumber(l, "text_height", b.textHeight);
                l.add(List("type").symbol(pick(types, b.type)));
                // Error correction is meaningful only for QR and Micro QR codes.
                if (b.type == board::BarcodeType::Qr || b.type == board::BarcodeType::MicroQr) {
                    l.add(List("ecc_level").symbol(pick(levels, b.eccLevel)));
                }
                optBool(l, "hide", b.hide);
                optBool(l, "knockout", b.knockout);
                optVector(l, "margins", b.margins);
                uuid(l, b.uuid());
                custom(l, b.customProperties);
                extra(l, b.extra);
                return l;
            }

            List constraint(const board::ConstraintItem& k) {
                static constexpr std::array<std::string_view, 19> types = {
                    "undefined",  "coincident",   "horizontal",        "vertical",      "parallel", "perpendicular",  "collinear",
                    "symmetric",  "equal_length", "equal_radius",      "point_on_line", "midpoint", "fixed_position", "fixed_length",
                    "concentric", "fixed_radius", "angular_dimension", "tangent",       "arc_angle"};
                static constexpr std::array<std::string_view, 7> anchors = {"whole", "start", "end", "mid", "center", "radius", "vertex"};
                List l("constraint");
                l.add(List("type").symbol(pick(types, k.type)));
                uuid(l, k.uuid);
                List members("members");
                for (const auto& m : k.members) {
                    List member("member");
                    member.string(m.item.str());
                    member.symbol(pick(anchors, m.anchor));
                    if (m.vertexIndex) {
                        member.integer(*m.vertexIndex);
                    }
                    members.add(std::move(member));
                }
                l.add(std::move(members));
                optNumber(l, "value", k.value);
                optBool(l, "driving", k.driving);
                custom(l, k.customProperties);
                extra(l, k.extra);
                return l;
            }

            List gridItem(const board::GridItem& g) {
                List l("grid_item");
                l.symbol(g.kind == board::GridKind::Cartesian ? "xy" : "polar");
                l.add(pointForm("at", g.position().position));
                optVector(l, "extent", g.extent);
                optVector(l, "spacing", g.spacing);
                optAngle(l, "angle", g.angle);
                optInteger(l, "priority", g.priority);
                optInteger(l, "tick_interval", g.tickInterval);
                if (g.affects) {
                    List a("affects");
                    a.add(boolForm("cursor", g.affects->cursor));
                    a.add(boolForm("routing", g.affects->routing));
                    a.add(boolForm("placement", g.affects->placement));
                    extra(a, g.affects->extra);
                    l.add(std::move(a));
                }
                optBool(l, "locked", g.locked());
                uuid(l, g.uuid());
                custom(l, g.customProperties);
                extra(l, g.extra);
                return l;
            }

            List drillMap(const board::DrillMapItem& d) {
                List l("drill_map");
                uuid(l, d.uuid());
                optBool(l, "locked", d.locked());
                optString(l, "layer", d.layer());
                l.add(pointForm("offset", d.position().position));
                optNumber(l, "size", d.size);
                {
                    List s("span");
                    if (d.span.startLayer && d.span.endLayer) {
                        s.string(*d.span.startLayer);
                        s.string(*d.span.endLayer);
                    } else {
                        s.symbol("all");
                    }
                    if (d.span.backdrill) {
                        s.symbol("backdrill");
                    }
                    if (d.span.npth) {
                        s.symbol("npth");
                    }
                    l.add(std::move(s));
                }
                optBool(l, "outline_slots", d.outlineSlots);
                optBool(l, "guide_cross", d.guideCross);
                extra(l, d.extra);
                return l;
            }

            void optVector(List& parent, std::string head, const std::optional<Vector2d>& v) {
                if (v) {
                    parent.add(pointForm(std::move(head), Point2d{v->x(), v->y()}));
                }
            }

            static List generated(const board::GeneratedItem& g) {
                List l("generated");
                uuid(l, g.uuid);
                l.add(List("type").symbol(g.type));
                optString(l, "name", g.name);
                optString(l, "layer", g.layer);
                optBool(l, "locked", g.locked);
                extra(l, g.extra);  // the generator's settings
                l.add(uuidsForm("members", g.members));
                return l;
            }

            List extrudedBody(const board::ExtrudedBody& b) {
                static constexpr std::array<std::string_view, 4> materials = {"plastic", "matte", "metal", "copper"};
                List l("model");
                l.add(List("type").symbol("extruded"));
                optBool(l, "hide", b.hide);
                optNumber(l, "overall_height", b.overallHeight);
                optNumber(l, "body_pcb_gap", b.bodyPcbGap);
                optString(l, "layer", b.layer);
                if (b.material) {
                    l.add(List("material").symbol(pick(materials, *b.material)));
                }
                if (b.color) {
                    if (b.color->rgba) {
                        l.add(color(*b.color->rgba));
                    } else {
                        l.add(List("color").symbol("unspecified"));
                    }
                }
                if (b.offset) {
                    l.add(vector3("offset", *b.offset));
                }
                if (b.scale) {
                    l.add(vector3("scale", *b.scale));
                }
                if (b.rotate) {
                    l.add(vector3("rotate", *b.rotate));
                }
                uuid(l, b.uuid);
                extra(l, b.extra);
                return l;
            }

            List model(const board::Model3D& m) {
                List l("model");
                l.string(m.path);
                optBool(l, "hide", m.hide);
                optNumber(l, "opacity", m.opacity);
                if (m.offset) {
                    l.add(vector3("offset", *m.offset));
                }
                if (m.scale) {
                    l.add(vector3("scale", *m.scale));
                }
                if (m.rotate) {
                    l.add(vector3("rotate", *m.rotate));
                }
                extra(l, m.extra);
                return l;
            }

            static List variant(const board::FootprintVariant& v) {
                List l("variant");
                l.add(stringForm("name", v.name));
                optBool(l, "dnp", v.dnp);
                optBool(l, "exclude_from_bom", v.excludeFromBom);
                optBool(l, "exclude_from_pos_files", v.excludeFromPositionFiles);
                optBool(l, "exclude_from_sim", v.excludeFromSimulation);
                for (const auto& f : v.fields) {
                    List field("field");
                    field.add(stringForm("name", f.name));
                    field.add(stringForm("value", f.value));
                    extra(field, f.extra);
                    l.add(std::move(field));
                }
                extra(l, v.extra);
                return l;
            }

        private:
            double _maxError;
            std::int64_t _version;
        };

        /// A form of a milestone after the written format, anywhere in the written
        /// tree (typed or kept verbatim).  `parent` is the enclosing list's head.
        std::optional<Error> laterForm(const List& l, const std::string& parent, bool inSetup) {
            const auto refuse = [](const std::string& what, std::int64_t milestone) {
                return Error{
                    ErrorCode::ConversionRefused,
                    what + " belongs to format " + std::to_string(milestone) + " and cannot be written in format " + std::to_string(board::versions::current)};
            };
            const auto childWith = [&l](std::string_view head, std::string_view value) {
                return std::ranges::any_of(l.args, [&](const Node& n) {
                    return n.isList() && n.list().head == head && !n.list().args.empty() && n.list().args[0].isAtom() && n.list().args[0].atom().value == value;
                });
            };
            const std::string& h = l.head;
            const std::string form = "(" + h + " ...)";
            if (h == "custom_property") {
                return refuse(form, board::versions::customProperties);
            }
            if ((h == "start_shape" || h == "end_shape") && (parent.starts_with("gr_") || parent.starts_with("fp_"))) {
                return refuse("a graphic line ending " + form, board::versions::lineEndings);
            }
            if (h == "pad" && l.args.size() > 1 && l.args[1].isAtom() && !l.args[1].atom().quoted && l.args[1].atom().value == "non_component") {
                return refuse("a non_component pad", board::versions::nonComponentPads);
            }
            if (h == "sim_electrical_type" && parent == "pad") {
                return refuse("pad " + form, board::versions::padSimulation);
            }
            if (h == "knockout" && parent == "table_cell") {
                return refuse("table-cell " + form, board::versions::cellKnockout);
            }
            if (inSetup && (h == "dielectric_model" || h == "spec_frequency")) {
                return refuse("stackup " + form, board::versions::dielectricModels);
            }
            if (h == "generated" && childWith("type", "via_stitch")) {
                return refuse("a via_stitch generator", board::versions::viaStitching);
            }
            if (h == "generated" && childWith("type", "via_stack")) {
                return refuse("a via_stack generator", board::versions::viaStacks);
            }
            if (h == "link" && parent == "placement") {
                return refuse("a placement-rule area " + form, board::versions::placementLinks);
            }
            if (h == "model" && !l.args.empty() && l.args[0].isList() && l.args[0].list().head == "type") {
                return refuse("a typed 3D body", board::versions::extrudedBodies);
            }
            if (h.ends_with("_ellipse") || h.ends_with("_ellipse_arc")) {
                return refuse("an ellipse " + form, board::versions::ellipses);
            }
            if (h == "fill" && parent == "zone" && childWith("mode", "thieving")) {
                return refuse("copper thieving fill", board::versions::copperThieving);
            }
            if (h == "thieving" && parent == "fill") {
                return refuse("a copper thieving pattern", board::versions::copperThieving);
            }
            if (h == "net_chains") {
                return refuse(form, board::versions::netChains);
            }
            if (h == "constraint") {
                return refuse(form, board::versions::constraints);
            }
            if (h == "grid_item") {
                return refuse(form, board::versions::gridItems);
            }
            if (h == "drill_chart" || h == "drill_map") {
                return refuse(form, board::versions::drillCharts);
            }
            if ((h == "rotate" || h == "opacity") && parent == "image") {
                return refuse("image " + form, board::versions::imageRotation);
            }
            if (h == "stackup_table") {
                return refuse(form, board::versions::stackupTables);
            }
            if (h == "tolerance" && parent == "drill_symbol_profile") {
                return refuse("drill " + form, board::versions::drillTolerances);
            }
            if (h == "height" && parent == "footprint") {
                return refuse("footprint " + form, board::versions::footprintHeight);
            }
            if ((h == "attr" && parent == "footprint" &&
                 std::ranges::any_of(l.args, [](const Node& n) { return n.isAtom() && n.atom().value == "exclude_from_sim"; })) ||
                (h == "exclude_from_sim" && parent == "variant")) {
                return refuse("exclude_from_sim", board::versions::excludeFromSimulation);
            }
            for (const auto& a : l.args) {
                if (a.isList()) {
                    if (auto error = laterForm(a.list(), h, inSetup || h == "setup")) {
                        return error;
                    }
                }
            }
            return std::nullopt;
        }

        /// The written format splits unquoted atoms at `|`.  Known string fields are
        /// always written quoted, so an unquoted atom containing one comes from older
        /// content kept as read; quoting it would change its kind, so it is refused.
        /// A lone `|` is the delimiter.
        std::optional<Error> unquotedBar(const List& l) {
            for (const auto& a : l.args) {
                if (a.isList()) {
                    if (auto error = unquotedBar(a.list())) {
                        return error;
                    }
                } else if (a.isAtom() && !a.atom().quoted && a.atom().value != "|" && a.atom().value.find('|') != std::string::npos) {
                    return Error{
                        ErrorCode::ConversionRefused, "(" + l.head + " ...): the unquoted atom " + a.atom().value + " (from content before format " +
                                                          std::to_string(board::versions::barDelimitsAtoms) + ") would be split at '|' in format " +
                                                          std::to_string(board::versions::current) + ", and quoting it would change its kind"};
                }
            }
            return std::nullopt;
        }

        /// Final checks of a written tree.
        Result<sexpr::List> finish(List root) {
            if (auto error = laterForm(root, "", false)) {
                return std::unexpected(*error);
            }
            if (auto error = unquotedBar(root)) {
                return std::unexpected(*error);
            }
            return root;
        }

        /// A library copy of `f`, as KiCad's standard library serialization writes
        /// it: without net assignments, UUIDs, or a `library:` prefix on the name.
        /// A group keeps its own UUID and those of its members, so that it stays
        /// meaningful.  UUIDs inside forms kept verbatim are not touched.
        board::FootprintContent withoutBoardInstanceData(board::FootprintContent f) {
            if (const auto colon = f.libraryId.find(':'); colon != std::string::npos) {
                f.libraryId.erase(0, colon + 1);
            }
            std::set<Uuid> referenced;
            for (const auto& item : f.items) {
                if (const auto* group = qicad::getIf<GroupItem>(&item)) {
                    referenced.insert(group->members.begin(), group->members.end());
                }
            }
            const auto strip = [&referenced](std::optional<Uuid>& uuid) {
                if (uuid && !referenced.contains(*uuid)) {
                    uuid.reset();
                }
            };
            for (auto& item : f.items) {
                if (auto* pad = qicad::getIf<board::PadItem>(&item)) {
                    pad->net.reset();
                    pad->pinFunction.reset();
                    pad->pinType.reset();
                    strip(pad->uuid());
                } else if (auto* graphic = qicad::getIf<board::ShapeItem>(&item)) {
                    graphic->net.reset();
                    strip(graphic->uuid());
                } else if (auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                    zone->net.reset();
                    strip(zone->uuid());
                } else if (auto* property = qicad::getIf<board::FootprintProperty>(&item)) {
                    strip(property->attributes.uuid);
                } else if (auto* text = qicad::getIf<board::FootprintText>(&item)) {
                    strip(text->attributes.uuid);
                }
            }
            return f;
        }

        /// What lays out each array of vias among `items`, and where its vias are.
        std::vector<detail::ViaArrayMetadata> viaArraysOf(const std::vector<board::Item>& items) {
            std::vector<detail::ViaArrayMetadata> out;
            std::map<std::string, Point2d> places;
            for (const auto& item : items) {
                const auto* group = qicad::getIf<GroupItem>(&item);
                if (!group || !group->uuid || !group->viaArray) {
                    continue;
                }
                if (places.empty()) {
                    for (const auto& other : items) {
                        if (const auto* via = qicad::getIf<board::ViaItem>(&other); via && via->uuid()) {
                            const auto at = via->position().position;
                            places.emplace(via->uuid()->str(), Point2d{at.x(), at.y()});
                        }
                    }
                }
                auto& own = out.emplace_back(detail::ViaArrayMetadata{group->uuid->str(), group->viaArray, {}});
                for (const auto& member : group->members) {
                    if (const auto place = places.find(member.str()); place != places.end()) {
                        own.vias.emplace_back(*place);
                    }
                }
            }
            return out;
        }

        /// The UUIDs of the tracks of each trace among `items` that has more than one, in order.
        std::vector<std::vector<std::string>> tracesOf(const std::vector<board::Item>& items) {
            std::vector<std::vector<std::string>> out;
            for (const auto& trace : board::traces(items)) {
                if (trace.pieces.size() < 2) {
                    continue;
                }
                std::vector<std::string> uuids;
                for (const auto& piece : trace.pieces) {
                    const auto* segment = qicad::getIf<board::SegmentItem>(&items[piece.item]);
                    const auto& uuid = segment ? segment->uuid() : qicad::get<board::TrackArcItem>(items[piece.item]).uuid();
                    if (uuid) {
                        uuids.push_back(uuid->str());
                    }
                }
                if (uuids.size() == trace.pieces.size()) {
                    out.push_back(std::move(uuids));
                }
            }
            return out;
        }

        /// How each group of `items` that says how its traces are matched has them, by its UUID.
        std::map<std::string, board::LengthMatching> groupsOf(const std::vector<board::Item>& items) {
            std::map<std::string, board::LengthMatching> out;
            for (const auto& item : items) {
                if (const auto* group = qicad::getIf<GroupItem>(&item); group && group->uuid && group->matching) {
                    out.emplace(group->uuid->str(), *group->matching);
                }
            }
            return out;
        }

        /// How long each trace of `items` is to be, where that has been said, by the UUID of its first track.
        std::map<std::string, board::LengthMatching> lengthsOf(const std::vector<board::Item>& items) {
            std::map<std::string, board::LengthMatching> out;
            for (const auto& trace : board::traces(items)) {
                const auto keep = [&](const auto& track) {
                    if (track.trace && track.trace->length && track.uuid()) {
                        out.emplace(track.uuid()->str(), *track.trace->length);
                    }
                };
                const auto& first = items[trace.pieces.front().item];
                if (const auto* segment = qicad::getIf<board::SegmentItem>(&first)) {
                    keep(*segment);
                } else {
                    keep(qicad::get<board::TrackArcItem>(first));
                }
            }
            return out;
        }

    }  // namespace

    Result<sexpr::List> encodeFootprintFile(const board::FootprintContent& footprint, std::int64_t version, bool boardInstanceData, double maxError) {
        if (const auto colon = footprint.libraryId.find(':'); colon != std::string::npos && footprint.libraryId.find(':', colon + 1) != std::string::npos) {
            return std::unexpected(Error{
                ErrorCode::InvalidValue, "footprint \"" + footprint.libraryId +
                                             "\": the first colon separates the library from the item name, which "
                                             "cannot contain one"});
        }
        // A footprint file holds the definition alone, always on the front.
        board::FootprintInstanceItem file(geo::SimilarityTransform{}, "F.Cu");
        file.footprint = boardInstanceData ? footprint : withoutBoardInstanceData(footprint);
        file.footprint.version = version;
        if (!file.footprint.generator) {
            file.footprint.generator = Generator::currentLibQiCad;
        }
        Encoder e(maxError, footprint.version.value_or(0));
        List root = e.footprint(file, /*standalone=*/true);
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return finish(std::move(root));
    }

    Result<sexpr::List> encodeBoard(const Board& board, std::int64_t version, double maxError) {
        Encoder e(maxError, board.version());
        List root("kicad_pcb");
        {
            List v("version");
            v.integer(version);
            root.add(std::move(v));
        }
        Encoder::generator(root, board.generator());
        if (board.generalSettings()) {
            List g("general");
            e.optNumber(g, "thickness", board.generalSettings()->thickness);
            Encoder::optBool(g, "legacy_teardrops", board.generalSettings()->legacyTeardrops);
            Encoder::extra(g, board.generalSettings()->extra);
            root.add(std::move(g));
        }
        if (board.pageSetup()) {
            root.add(e.pageSetup(*board.pageSetup()));
        }
        if (board.titleBlock()) {
            root.add(Encoder::titleBlock(*board.titleBlock()));
        }
        if (!board.layers().empty()) {
            static constexpr std::array<std::string_view, 8> types = {"signal", "power", "mixed", "jumper", "auxiliary", "front", "back", "user"};
            List layers("layers");
            for (const auto& def : board.layers()) {
                List entry(std::to_string(def.id));
                entry.string(def.name);
                entry.symbol(e.pick(types, def.type));
                if (def.hidden) {
                    entry.symbol("hide");
                } else if (def.displayName) {
                    entry.string(*def.displayName);
                }
                layers.add(std::move(entry));
            }
            root.add(std::move(layers));
        }
        if (board.setup()) {
            root.add(e.setup(*board.setup()));
        }
        for (const auto& p : board.properties()) {
            List l("property");
            l.string(p.name);
            l.string(p.value);
            root.add(std::move(l));
        }
        // The net table is derived: the unconnected net, then each net the
        // items name, in order of first use.
        const auto& nets = board.nets();
        for (std::size_t code = 0; code <= nets.size(); ++code) {
            List l("net");
            l.integer(static_cast<std::int64_t>(code));
            l.string(code == 0 ? std::string() : nets[code - 1].name);
            root.add(std::move(l));
        }
        // The items, with the fills that are written in them.
        const board::Content content = board.contentWithFills();
        for (std::size_t index = 0; index < content.items.size(); ++index) {
            const auto& item = content.items[index];
            qicad::visit(
                [&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, board::FootprintInstanceItem>) {
                        root.add(e.footprint(v, /*standalone=*/false));
                    } else if constexpr (std::is_same_v<T, board::ShapeItem>) {
                        root.add(e.graphic(v, "gr_"));
                    } else if constexpr (std::is_same_v<T, board::SegmentItem>) {
                        root.add(e.segment(v));
                    } else if constexpr (std::is_same_v<T, board::TrackArcItem>) {
                        root.add(e.trackArc(v));
                    } else if constexpr (std::is_same_v<T, board::ViaItem>) {
                        root.add(e.via(v));
                    } else if constexpr (std::is_same_v<T, board::ZoneItem>) {
                        root.add(e.zone(v, storedFill(content.zoneFills, index)));
                    } else if constexpr (std::is_same_v<T, GroupItem>) {
                        root.add(Encoder::group(v));
                    } else if constexpr (std::is_same_v<T, board::ReferencePointItem>) {
                        root.add(e.referencePoint(v));
                    } else if constexpr (std::is_same_v<T, board::TextItem>) {
                        root.add(e.boardText(v));
                    } else if constexpr (std::is_same_v<T, board::TextBoxItem>) {
                        root.add(e.textBox(v, "gr_"));
                    } else if constexpr (std::is_same_v<T, board::TableItem>) {
                        root.add(e.table(v));
                    } else if constexpr (std::is_same_v<T, board::ImageItem>) {
                        root.add(e.image(v));
                    } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                        root.add(e.dimension(v));
                    } else if constexpr (std::is_same_v<T, board::TargetItem>) {
                        root.add(e.target(v));
                    } else if constexpr (std::is_same_v<T, board::GeneratedItem>) {
                        root.add(Encoder::generated(v));
                    } else if constexpr (std::is_same_v<T, board::BarcodeItem>) {
                        root.add(e.barcode(v));
                    } else if constexpr (std::is_same_v<T, board::ConstraintItem>) {
                        root.add(e.constraint(v));
                    } else if constexpr (std::is_same_v<T, board::GridItem>) {
                        root.add(e.gridItem(v));
                    } else if constexpr (std::is_same_v<T, board::DrillChartItem>) {
                        root.add(e.drillChart(v));
                    } else if constexpr (std::is_same_v<T, board::DrillMapItem>) {
                        root.add(e.drillMap(v));
                    } else if constexpr (std::is_same_v<T, board::StackupTableItem>) {
                        root.add(e.stackupTable(v));
                    } else {
                        root.add(nodeOf(v));
                    }
                },
                item);
        }
        Encoder::optBool(root, "embedded_fonts", board.embeddedFonts());
        // What the format has no place for in a zone, a polygon, a group or a track.
        detail::BoardFileMetadata metadata;
        metadata.viaArrays = viaArraysOf(board.items());
        metadata.traces = tracesOf(board.items());
        metadata.groups = groupsOf(board.items());
        metadata.lengths = lengthsOf(board.items());
        for (const auto& item : board.items()) {
            if (const auto* graphic = qicad::getIf<board::ShapeItem>(&item)) {
                const auto* polygon = std::get_if<geo::BRep2d>(&graphic->shape);
                if (polygon && graphic->uuid() && detail::hasCurves(*polygon)) {
                    metadata.polygons.push_back({graphic->uuid()->str(), detail::writtenOutlines(*polygon, e.maxError()).curves});
                }
                continue;
            }
            const auto* zone = qicad::getIf<board::ZoneItem>(&item);
            if (!zone || !zone->uuid()) {
                continue;
            }
            detail::ZoneMetadata own{zone->uuid()->str(), detail::writtenOutlines(*zone, e.maxError()).curves, {}, {}};
            if (zone->fill) {
                own.thermalSpokeCount = zone->fill->thermalSpokeCount;
                own.furtherHatchGaps = zone->fill->furtherHatchGaps;
            }
            if (!own.empty()) {
                metadata.zones.push_back(std::move(own));
            }
        }
        if (const auto files = detail::withMetadata(board.embeddedFiles(), metadata); !files.empty()) {
            root.add(e.embeddedFiles(files));
        }
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return finish(std::move(root));
    }

}  // namespace qicad::detail::pcb
