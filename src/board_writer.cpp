// Board -> S-expression tree.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>

#include "detail/board.hpp"
#include "detail/sexpr_encode.hpp"
#include "kicad/board.hpp"

namespace kicad::detail::pcb {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;

    namespace {

        /// Board forms on top of the shared list builders.
        class Encoder : public sx::Encoder {
        public:
            List net(const board::NetRef& n) {
                if (n.code) {
                    fail(ErrorCode::ConversionRefused, "net code " + std::to_string(*n.code) +
                                                           " is an unresolved legacy reference with no current representation (written as (net " +
                                                           std::to_string(*n.code) + ") it would name a net \"" + std::to_string(*n.code) + "\")");
                }
                return string_form("net", n.name);
            }

            List reference_point(const board::ReferencePoint& p) {
                List l("point");
                l.add(point_form("at", p.at));
                opt_number(l, "size", p.size);
                opt_string(l, "layer", p.layer);
                uuid(l, p.uuid);
                custom(l, p.custom_properties);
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

            void text_attributes(List& l, const board::TextAttributes& t) {
                if (t.at) {
                    l.add(placement(*t.at));
                }
                opt_string(l, "layer", t.layer);
                opt_bool(l, "hide", t.hide);
                opt_bool(l, "locked", t.locked);
                opt_bool(l, "unlocked", t.unlocked);
                uuid(l, t.uuid);
                if (t.effects) {
                    l.add(effects(*t.effects));
                }
            }

            List graphic(const board::Graphic& g, std::string_view prefix) {
                static constexpr std::array<std::string_view, 8> kinds = {"line", "rect", "circle", "arc", "poly", "curve", "ellipse", "ellipse_arc"};
                List l(std::string(prefix) + pick(kinds, g.shape));
                opt_point(l, "start", g.start);
                opt_point(l, "mid", g.mid);
                opt_point(l, "end", g.end);
                opt_point(l, "center", g.center);
                opt_number(l, "radius", g.radius);
                if (g.pts) {
                    l.add(pts(*g.pts));
                }
                opt_number(l, "major_radius", g.major_radius);
                opt_number(l, "minor_radius", g.minor_radius);
                opt_number(l, "rotation_angle", g.rotation_angle);
                opt_number(l, "start_angle", g.start_angle);
                opt_number(l, "end_angle", g.end_angle);
                if (g.stroke) {
                    l.add(stroke(*g.stroke));
                }
                if (g.fill) {
                    l.add(fill(*g.fill));
                }
                opt_bool(l, "locked", g.locked);
                opt_string(l, "layer", g.layer);
                if (g.net) {
                    l.add(net(*g.net));
                }
                uuid(l, g.uuid);
                extra(l, g.extra);
                return l;
            }

            List pad(const board::Pad& p) {
                static constexpr std::array<std::string_view, 4> types = {"thru_hole", "smd", "connect", "np_thru_hole"};
                static constexpr std::array<std::string_view, 6> shapes = {"circle", "rect", "oval", "trapezoid", "roundrect", "custom"};
                List l("pad");
                l.string(p.number);
                l.symbol(pick(types, p.type));
                l.symbol(pick(shapes, p.shape));
                if (p.at) {
                    l.add(placement(*p.at));
                }
                if (p.size) {
                    List s("size");
                    num(s, p.size->width);
                    num(s, p.size->height);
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
                    opt_point(d, "offset", p.drill->offset);
                    extra(d, p.drill->extra);
                    l.add(std::move(d));
                }
                if (p.layers) {
                    l.add(strings_form("layers", *p.layers));
                }
                opt_bool(l, "remove_unused_layers", p.remove_unused_layers);
                opt_bool(l, "keep_end_layers", p.keep_end_layers);
                opt_number(l, "roundrect_rratio", p.roundrect_rratio);
                opt_number(l, "chamfer_ratio", p.chamfer_ratio);
                if (p.chamfer) {
                    List ch("chamfer");
                    if (p.chamfer->top_left)
                        ch.symbol("top_left");
                    if (p.chamfer->top_right)
                        ch.symbol("top_right");
                    if (p.chamfer->bottom_left)
                        ch.symbol("bottom_left");
                    if (p.chamfer->bottom_right)
                        ch.symbol("bottom_right");
                    l.add(std::move(ch));
                }
                if (p.net) {
                    l.add(net(*p.net));
                }
                opt_string(l, "pinfunction", p.pinfunction);
                opt_string(l, "pintype", p.pintype);
                opt_point(l, "rect_delta", p.rect_delta);
                opt_number(l, "die_length", p.die_length);
                opt_number(l, "die_delay", p.die_delay);
                if (p.legacy_die_delay_length) {
                    fail(ErrorCode::ConversionRefused, "pad \"" + p.number + "\" has a die_delay length from a file before format " +
                                                           std::to_string(board::versions::die_delay_time) +
                                                           ", which has no current representation (the current die_delay is a time)");
                }
                opt_number(l, "solder_mask_margin", p.solder_mask_margin);
                opt_number(l, "solder_paste_margin", p.solder_paste_margin);
                opt_number(l, "solder_paste_margin_ratio", p.solder_paste_margin_ratio);
                opt_number(l, "clearance", p.clearance);
                zone_connect(l, p.zone_connect);
                if (p.zone_layer_connections) {
                    l.add(strings_form("zone_layer_connections", *p.zone_layer_connections));
                }
                opt_number(l, "thermal_bridge_width", p.thermal_bridge_width);
                opt_number(l, "thermal_bridge_angle", p.thermal_bridge_angle);
                opt_number(l, "thermal_gap", p.thermal_gap);
                const auto span = [&](std::string head, const std::optional<board::LayerSpanDrill>& d) {
                    if (!d) {
                        return;
                    }
                    List dl(std::move(head));
                    opt_number(dl, "size", d->size);
                    if (d->start_layer || d->end_layer) {
                        List layers("layers");
                        layers.string(d->start_layer.value_or(""));
                        layers.string(d->end_layer.value_or(""));
                        dl.add(std::move(layers));
                    }
                    extra(dl, d->extra);
                    l.add(std::move(dl));
                };
                span("backdrill", p.backdrill);
                span("tertiary_drill", p.tertiary_drill);
                const auto machining = [&](std::string head, const std::optional<board::PostMachining>& m) {
                    if (!m) {
                        return;
                    }
                    static constexpr std::array<std::string_view, 2> kinds = {"counterbore", "countersink"};
                    List ml(std::move(head));
                    ml.symbol(pick(kinds, m->kind));
                    opt_number(ml, "size", m->size);
                    opt_number(ml, "depth", m->depth);
                    opt_number(ml, "angle", m->angle);
                    extra(ml, m->extra);
                    l.add(std::move(ml));
                };
                machining("front_post_machining", p.front_post_machining);
                machining("back_post_machining", p.back_post_machining);
                opt_bool(l, "locked", p.locked);
                if (p.property) {
                    static constexpr std::array<std::string_view, 8> properties = {"pad_prop_bga",        "pad_prop_fiducial_glob", "pad_prop_fiducial_loc",
                                                                                   "pad_prop_testpoint",  "pad_prop_heatsink",      "pad_prop_castellated",
                                                                                   "pad_prop_mechanical", "pad_prop_pressfit"};
                    List prop("property");
                    prop.symbol(pick(properties, *p.property));
                    l.add(std::move(prop));
                }
                custom(l, p.custom_properties);
                if (p.primitives) {
                    l.add(*p.primitives);
                }
                if (p.padstack) {
                    l.add(*p.padstack);
                }
                uuid(l, p.uuid);
                extra(l, p.extra);
                return l;
            }

            List zone(const board::Zone& z) {
                List l("zone");
                if (z.net) {
                    l.add(net(*z.net));
                }
                if (z.layers) {
                    if (z.layers->size() == 1) {
                        l.add(string_form("layer", z.layers->front()));
                    } else {
                        l.add(strings_form("layers", *z.layers));
                    }
                }
                uuid(l, z.uuid);
                opt_string(l, "name", z.name);
                if (z.hatch) {
                    static constexpr std::array<std::string_view, 3> styles = {"none", "edge", "full"};
                    List h("hatch");
                    h.symbol(pick(styles, z.hatch->style));
                    num(h, z.hatch->pitch);
                    l.add(std::move(h));
                }
                opt_integer(l, "priority", z.priority);
                if (z.connect_pads) {
                    static constexpr std::array<std::string_view, 3> modes = {"yes", "no", "thru_hole_only"};
                    List cp("connect_pads");
                    if (z.connect_pads->mode) {
                        cp.symbol(pick(modes, *z.connect_pads->mode));
                    }
                    opt_number(cp, "clearance", z.connect_pads->clearance);
                    extra(cp, z.connect_pads->extra);
                    l.add(std::move(cp));
                }
                opt_number(l, "min_thickness", z.min_thickness);
                if (z.keepout) {
                    List k("keepout");
                    const auto rule = [&k](std::string name, const std::optional<board::KeepoutRule>& r) {
                        if (r) {
                            List entry(std::move(name));
                            entry.symbol(*r == board::KeepoutRule::Allowed ? "allowed" : "not_allowed");
                            k.add(std::move(entry));
                        }
                    };
                    rule("tracks", z.keepout->tracks);
                    rule("vias", z.keepout->vias);
                    rule("pads", z.keepout->pads);
                    rule("copperpour", z.keepout->copperpour);
                    rule("footprints", z.keepout->footprints);
                    extra(k, z.keepout->extra);
                    l.add(std::move(k));
                }
                if (z.fill) {
                    static constexpr std::array<std::string_view, 4> modes = {"segment", "polygon", "hatch", "thieving"};
                    List f("fill");
                    if (z.fill->filled) {
                        f.symbol(*z.fill->filled ? "yes" : "no");
                    }
                    if (z.fill->mode) {
                        List mode("mode");
                        mode.symbol(pick(modes, *z.fill->mode));
                        f.add(std::move(mode));
                    }
                    extra(f, z.fill->extra);
                    l.add(std::move(f));
                }
                opt_bool(l, "locked", z.locked);
                for (const auto& poly : z.polygons) {
                    List pl("polygon");
                    pl.add(pts(poly.pts));
                    extra(pl, poly.extra);
                    l.add(std::move(pl));
                }
                for (const auto& poly : z.filled_polygons) {
                    List pl("filled_polygon");
                    opt_string(pl, "layer", poly.layer);
                    opt_bool(pl, "island", poly.island);
                    pl.add(pts(poly.pts));
                    extra(pl, poly.extra);
                    l.add(std::move(pl));
                }
                extra(l, z.extra);
                return l;
            }

            template <class T>
            void track_tail(List& l, const T& t) {
                opt_number(l, "width", t.width);
                opt_bool(l, "locked", t.locked);
                opt_string(l, "layer", t.layer);
                if (t.net) {
                    l.add(net(*t.net));
                }
                uuid(l, t.uuid);
                extra(l, t.extra);
            }

            List segment(const board::Segment& s) {
                List l("segment");
                l.add(point_form("start", s.start));
                l.add(point_form("end", s.end));
                track_tail(l, s);
                return l;
            }

            List track_arc(const board::TrackArc& a) {
                List l("arc");
                l.add(point_form("start", a.start));
                l.add(point_form("mid", a.mid));
                l.add(point_form("end", a.end));
                track_tail(l, a);
                return l;
            }

            List via(const board::Via& v) {
                List l("via");
                static constexpr std::array<std::string_view, 4> types = {"", "blind", "buried", "micro"};
                if (auto type = pick(types, v.type); !type.empty()) {
                    l.symbol(std::move(type));  // through vias have no type atom
                }
                l.add(point_form("at", v.at));
                opt_number(l, "size", v.size);
                opt_number(l, "drill", v.drill);
                if (v.layers) {
                    List layers("layers");
                    layers.string(v.layers->start);
                    layers.string(v.layers->end);
                    l.add(std::move(layers));
                }
                opt_bool(l, "free", v.free);
                opt_bool(l, "remove_unused_layers", v.remove_unused_layers);
                opt_bool(l, "keep_end_layers", v.keep_end_layers);
                opt_bool(l, "start_end_only", v.start_end_only);
                opt_bool(l, "locked", v.locked);
                if (v.net) {
                    l.add(net(*v.net));
                }
                uuid(l, v.uuid);
                extra(l, v.extra);
                return l;
            }

            /// A footprint's children mapped from its own frame to the frame of the
            /// written format's `at` placement: text angles become absolute and zone
            /// outlines board coordinates.  Records a failure when that is not
            /// possible.
            board::Footprint legacy_frame(board::Footprint f) {
                const std::string what = "footprint \"" + f.lib_id + "\"";
                // Text boxes kept in the legacy frame of the placement they were read
                // with stay valid only under that same placement.
                const bool kept_frame = f.unresolved_frame.has_value();
                if (kept_frame && f.transform != f.unresolved_frame) {
                    fail(ErrorCode::ConversionRefused, what +
                                                           " holds text boxes in the legacy frame of the placement it was read with, so it cannot be "
                                                           "written with a different placement");
                    return f;
                }
                if (!f.transform) {
                    return f;
                }
                const board::FootprintTransform t = *f.transform;
                if (t.scale != Point{1.0, 1.0}) {
                    fail(ErrorCode::ConversionRefused, what + " has a non-unit transform scale, which (at X Y [ANGLE]) placement cannot express");
                    return f;
                }
                if (t.translate == Point{} && t.rotate == 0.0) {
                    return f;  // the frames coincide
                }
                const auto board_point = [&t](const Point& p) {
                    const Point turned = rotate(p, Point{}, t.rotate);
                    return Point{turned.x + t.translate.x, turned.y + t.translate.y};
                };
                // An outline record other than `xy` or `arc` cannot be mapped: such a
                // zone is held in the legacy frame when the footprint was read so.
                const auto mappable = [](const std::vector<PathElement>& pts) {
                    return std::ranges::all_of(pts, [](const PathElement& e) {
                        const auto* n = std::get_if<sexpr::Node>(&e);
                        return n == nullptr || !n->is_list() || n->list().head == "arc";
                    });
                };
                const auto to_board = [&](std::vector<PathElement>& pts) {
                    for (auto& e : pts) {
                        if (auto* p = std::get_if<Point>(&e)) {
                            *p = board_point(*p);
                        } else if (auto& n = std::get<sexpr::Node>(e); n.is_list()) {
                            List arc = n.list();  // start, mid and end points
                            for (auto& a : arc.args) {
                                if (a.is_list() && (a.list().head == "start" || a.list().head == "mid" || a.list().head == "end") &&
                                    a.list().args.size() == 2 && a.list().args[0].is_atom() && a.list().args[1].is_atom()) {
                                    const List& pl = a.list();
                                    const auto coordinate = [](const sexpr::Atom& atom, double& out) {
                                        std::string_view text = atom.value;
                                        if (!text.empty() && text.front() == '+') {
                                            text.remove_prefix(1);
                                        }
                                        const auto r = std::from_chars(text.data(), text.data() + text.size(), out);
                                        return r.ec == std::errc{} && r.ptr == text.data() + text.size();
                                    };
                                    Point local;
                                    if (coordinate(pl.args[0].atom(), local.x) && coordinate(pl.args[1].atom(), local.y)) {
                                        a = Node(point_form(pl.head, board_point(local)));
                                    }
                                }
                            }
                            n = Node(std::move(arc));
                        }
                    }
                };
                const auto absolute = [&](board::TextAttributes& a) {
                    if (a.at && t.rotate != 0.0) {
                        const double angle = a.at->angle.value_or(0.0) + t.rotate;
                        a.at->angle = angle == 0.0 ? std::optional<double>{} : std::optional<double>{angle};
                    }
                };
                for (auto& item : f.items) {
                    if (auto* text = std::get_if<board::FootprintText>(&item)) {
                        absolute(text->attributes);
                    } else if (auto* property = std::get_if<board::FootprintProperty>(&item)) {
                        absolute(property->attributes);
                    } else if (auto* zone = std::get_if<board::Zone>(&item)) {
                        const bool all_mappable = std::ranges::all_of(zone->polygons, [&](const board::ZonePolygon& p) { return mappable(p.pts); }) &&
                                                  std::ranges::all_of(zone->filled_polygons, [&](const board::FilledPolygon& p) { return mappable(p.pts); });
                        if (!all_mappable) {
                            if (!kept_frame) {
                                fail(ErrorCode::ConversionRefused, what +
                                                                       " has a zone outline record other than xy or arc, which cannot be moved to "
                                                                       "board coordinates");
                            }
                            continue;  // held in the legacy frame
                        }
                        for (auto& poly : zone->polygons) {
                            to_board(poly.pts);
                        }
                        for (auto& poly : zone->filled_polygons) {
                            to_board(poly.pts);
                        }
                    } else if (auto* point = std::get_if<board::ReferencePoint>(&item)) {
                        const Point turned = rotate(point->at, Point{}, t.rotate);
                        point->at = Point{turned.x + t.translate.x, turned.y + t.translate.y};
                    } else if (const auto* node = std::get_if<sexpr::Node>(&item);
                               node && node->is_list() && node->list().head == "fp_text_box" && !kept_frame) {
                        fail(ErrorCode::ConversionRefused, what + " contains (fp_text_box ...), whose frame under (at ...) placement is not specified");
                    }
                }
                return f;
            }

            /// `standalone`: a footprint file's root, which declares its own version
            /// (in a board, the board version governs and none is written).
            List footprint(const board::Footprint& source, bool standalone) {
                const board::Footprint f = legacy_frame(source);
                if (const auto colon = f.lib_id.find(':'); colon != std::string::npos && f.lib_id.find(':', colon + 1) != std::string::npos) {
                    fail(ErrorCode::InvalidValue, "footprint \"" + f.lib_id +
                                                      "\": the first colon separates the library from the item name, "
                                                      "which cannot contain one");
                }
                List l("footprint");
                l.string(f.lib_id);
                if (standalone) {
                    opt_integer(l, "version", f.version);
                }
                opt_string(l, "generator", f.generator);
                opt_string(l, "generator_version", f.generator_version);
                opt_string(l, "layer", f.layer);
                uuid(l, f.uuid);
                if (f.transform) {
                    l.add(placement(Placement{
                        f.transform->translate.x, f.transform->translate.y,
                        f.transform->rotate == 0.0 ? std::optional<double>{} : std::optional<double>{f.transform->rotate}}));
                }
                opt_bool(l, "locked", f.locked);
                opt_bool(l, "placed", f.placed);
                opt_string(l, "descr", f.descr);
                opt_string(l, "tags", f.tags);
                opt_string(l, "path", f.path);
                opt_string(l, "sheetname", f.sheetname);
                opt_string(l, "sheetfile", f.sheetfile);
                if (f.attributes) {
                    List attr("attr");
                    for (const auto& a : *f.attributes) {
                        attr.symbol(a);
                    }
                    l.add(std::move(attr));
                }
                if (f.private_layers) {
                    l.add(strings_form("private_layers", *f.private_layers));
                }
                opt_number(l, "height", f.height);
                if (f.net_tie_pad_groups) {
                    l.add(strings_form("net_tie_pad_groups", *f.net_tie_pad_groups));
                }
                opt_bool(l, "duplicate_pad_numbers_are_jumpers", f.duplicate_pad_numbers_are_jumpers);
                if (f.jumper_pad_groups) {
                    List groups("jumper_pad_groups");
                    for (const auto& g : *f.jumper_pad_groups) {
                        groups.add(strings_form("", g));  // a group has no head keyword
                    }
                    l.add(std::move(groups));
                }
                opt_number(l, "solder_mask_margin", f.solder_mask_margin);
                opt_number(l, "solder_paste_margin", f.solder_paste_margin);
                opt_number(l, "solder_paste_margin_ratio", f.solder_paste_margin_ratio);
                opt_number(l, "clearance", f.clearance);
                zone_connect(l, f.zone_connect);
                if (f.component_classes) {
                    List classes("component_classes");
                    for (const auto& c : *f.component_classes) {
                        classes.add(string_form("class", c));
                    }
                    l.add(std::move(classes));
                }
                opt_bool(l, "embedded_fonts", f.embedded_fonts);
                if (f.stackup) {
                    List stackup("stackup");
                    for (const auto& layer : *f.stackup) {
                        stackup.add(string_form("layer", layer));
                    }
                    l.add(std::move(stackup));
                }
                if (f.units) {
                    List units("units");
                    for (const auto& u : *f.units) {
                        List unit("unit");
                        unit.add(string_form("name", u.name));
                        unit.add(strings_form("pins", u.pins));
                        extra(unit, u.extra);
                        units.add(std::move(unit));
                    }
                    l.add(std::move(units));
                }
                custom(l, f.custom_properties);
                for (const auto& item : f.items) {
                    std::visit(
                        [&](const auto& v) {
                            using T = std::decay_t<decltype(v)>;
                            if constexpr (std::is_same_v<T, board::FootprintProperty>) {
                                List p("property");
                                p.string(v.name);
                                p.string(v.value);
                                text_attributes(p, v.attributes);
                                extra(p, v.extra);
                                l.add(std::move(p));
                            } else if constexpr (std::is_same_v<T, board::FootprintText>) {
                                static constexpr std::array<std::string_view, 3> roles = {"reference", "value", "user"};
                                List t("fp_text");
                                t.symbol(pick(roles, v.role));
                                t.string(v.text);
                                text_attributes(t, v.attributes);
                                extra(t, v.extra);
                                l.add(std::move(t));
                            } else if constexpr (std::is_same_v<T, board::Graphic>) {
                                l.add(graphic(v, "fp_"));
                            } else if constexpr (std::is_same_v<T, board::Pad>) {
                                l.add(pad(v));
                            } else if constexpr (std::is_same_v<T, board::Zone>) {
                                l.add(zone(v));
                            } else if constexpr (std::is_same_v<T, Group>) {
                                l.add(group(v));
                            } else if constexpr (std::is_same_v<T, board::Model3D>) {
                                l.add(model(v));
                            } else if constexpr (std::is_same_v<T, board::FootprintVariant>) {
                                l.add(variant(v));
                            } else if constexpr (std::is_same_v<T, board::ReferencePoint>) {
                                l.add(reference_point(v));
                            } else {
                                l.add(v);
                            }
                        },
                        item);
                }
                return l;
            }

            /// The inherited value (-1) is not written.
            static void zone_connect(List& l, const std::optional<std::int64_t>& v) {
                if (v && *v != -1) {
                    opt_integer(l, "zone_connect", v);
                }
            }

            List vector3(std::string head, const board::Vector3& v) {
                List xyz("xyz");
                num(xyz, v.x);
                num(xyz, v.y);
                num(xyz, v.z);
                List l(std::move(head));
                l.add(std::move(xyz));
                return l;
            }

            List model(const board::Model3D& m) {
                List l("model");
                l.string(m.path);
                opt_bool(l, "hide", m.hide);
                opt_number(l, "opacity", m.opacity);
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
                l.add(string_form("name", v.name));
                opt_bool(l, "dnp", v.dnp);
                opt_bool(l, "exclude_from_bom", v.exclude_from_bom);
                opt_bool(l, "exclude_from_pos_files", v.exclude_from_pos_files);
                for (const auto& f : v.fields) {
                    List field("field");
                    field.add(string_form("name", f.name));
                    field.add(string_form("value", f.value));
                    extra(field, f.extra);
                    l.add(std::move(field));
                }
                extra(l, v.extra);
                return l;
            }
        };

        /// A form of a milestone after the written format, anywhere in the written
        /// tree (typed or kept verbatim).  `parent` is the enclosing list's head.
        std::optional<Error> later_form(const List& l, const std::string& parent, bool in_setup) {
            const auto refuse = [](const std::string& what, std::int64_t milestone) {
                return Error{
                    ErrorCode::ConversionRefused,
                    what + " belongs to format " + std::to_string(milestone) + " and cannot be written in format " + std::to_string(board::versions::current)};
            };
            const auto child_with = [&l](std::string_view head, std::string_view value) {
                return std::ranges::any_of(l.args, [&](const Node& n) {
                    return n.is_list() && n.list().head == head && !n.list().args.empty() && n.list().args[0].is_atom() &&
                           n.list().args[0].atom().value == value;
                });
            };
            const std::string& h = l.head;
            const std::string form = "(" + h + " ...)";
            if (h == "custom_property") {
                return refuse(form, board::versions::custom_properties);
            }
            if ((h == "start_shape" || h == "end_shape") && (parent.starts_with("gr_") || parent.starts_with("fp_"))) {
                return refuse("a graphic line ending " + form, board::versions::line_endings);
            }
            if (h == "sim_electrical_type" && parent == "pad") {
                return refuse("pad " + form, board::versions::pad_simulation);
            }
            if (h == "knockout" && parent == "table_cell") {
                return refuse("table-cell " + form, board::versions::cell_knockout);
            }
            if (in_setup && (h == "dielectric_model" || h == "spec_frequency")) {
                return refuse("stackup " + form, board::versions::dielectric_models);
            }
            if (h == "generated" && child_with("type", "via_stitch")) {
                return refuse("a via_stitch generator", board::versions::via_stitching);
            }
            if (h == "generated" && child_with("type", "via_stack")) {
                return refuse("a via_stack generator", board::versions::via_stacks);
            }
            if (h == "link" && parent == "placement") {
                return refuse("a placement-rule area " + form, board::versions::placement_links);
            }
            if (h == "model" && !l.args.empty() && l.args[0].is_list() && l.args[0].list().head == "type") {
                return refuse("a typed 3D body", board::versions::extruded_bodies);
            }
            if (h.ends_with("_ellipse") || h.ends_with("_ellipse_arc")) {
                return refuse("an ellipse " + form, board::versions::ellipses);
            }
            if (h == "fill" && parent == "zone" && child_with("mode", "thieving")) {
                return refuse("copper thieving fill", board::versions::copper_thieving);
            }
            if (h == "net_chains") {
                return refuse(form, board::versions::net_chains);
            }
            if (h == "constraint") {
                return refuse(form, board::versions::constraints);
            }
            if (h == "grid_item") {
                return refuse(form, board::versions::grid_items);
            }
            if (h == "drill_chart" || h == "drill_map") {
                return refuse(form, board::versions::drill_charts);
            }
            if (h == "height" && parent == "footprint") {
                return refuse("footprint " + form, board::versions::footprint_height);
            }
            if ((h == "attr" && parent == "footprint" &&
                 std::ranges::any_of(l.args, [](const Node& n) { return n.is_atom() && n.atom().value == "exclude_from_sim"; })) ||
                (h == "exclude_from_sim" && parent == "variant")) {
                return refuse("exclude_from_sim", board::versions::exclude_from_sim);
            }
            for (const auto& a : l.args) {
                if (a.is_list()) {
                    if (auto error = later_form(a.list(), h, in_setup || h == "setup")) {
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
        std::optional<Error> unquoted_bar(const List& l) {
            for (const auto& a : l.args) {
                if (a.is_list()) {
                    if (auto error = unquoted_bar(a.list())) {
                        return error;
                    }
                } else if (a.is_atom() && !a.atom().quoted && a.atom().value != "|" && a.atom().value.find('|') != std::string::npos) {
                    return Error{
                        ErrorCode::ConversionRefused, "(" + l.head + " ...): the unquoted atom " + a.atom().value + " (from content before format " +
                                                          std::to_string(board::versions::bar_delimits_atoms) + ") would be split at '|' in format " +
                                                          std::to_string(board::versions::current) + ", and quoting it would change its kind"};
                }
            }
            return std::nullopt;
        }

        /// Final checks of a written tree.
        Result<sexpr::List> finish(List root) {
            if (auto error = later_form(root, "", false)) {
                return std::unexpected(*error);
            }
            if (auto error = unquoted_bar(root)) {
                return std::unexpected(*error);
            }
            return root;
        }

        /// A library copy of `f`, as KiCad's standard library serialization writes
        /// it: without placement, schematic path and sheet data, net assignments,
        /// UUIDs, or a `library:` prefix on the name.  A group keeps its own UUID and
        /// those of its members, so that it stays meaningful.  UUIDs inside forms
        /// kept verbatim are not touched.
        board::Footprint without_board_instance_data(board::Footprint f) {
            if (const auto colon = f.lib_id.find(':'); colon != std::string::npos) {
                f.lib_id.erase(0, colon + 1);
            }
            f.uuid.reset();
            f.transform.reset();
            f.placed.reset();
            f.path.reset();
            f.sheetname.reset();
            f.sheetfile.reset();
            std::set<Uuid> referenced;
            for (const auto& item : f.items) {
                if (const auto* group = std::get_if<Group>(&item)) {
                    referenced.insert(group->members.begin(), group->members.end());
                }
            }
            const auto strip = [&referenced](std::optional<Uuid>& uuid) {
                if (uuid && !referenced.contains(*uuid)) {
                    uuid.reset();
                }
            };
            for (auto& item : f.items) {
                if (auto* pad = std::get_if<board::Pad>(&item)) {
                    pad->net.reset();
                    pad->pinfunction.reset();
                    pad->pintype.reset();
                    strip(pad->uuid);
                } else if (auto* graphic = std::get_if<board::Graphic>(&item)) {
                    graphic->net.reset();
                    strip(graphic->uuid);
                } else if (auto* zone = std::get_if<board::Zone>(&item)) {
                    zone->net.reset();
                    strip(zone->uuid);
                } else if (auto* property = std::get_if<board::FootprintProperty>(&item)) {
                    strip(property->attributes.uuid);
                } else if (auto* text = std::get_if<board::FootprintText>(&item)) {
                    strip(text->attributes.uuid);
                }
            }
            return f;
        }

    }  // namespace

    Result<sexpr::List> encode_footprint_file(const board::Footprint& footprint, std::int64_t version, bool board_instance_data) {
        if (const auto colon = footprint.lib_id.find(':'); colon != std::string::npos && footprint.lib_id.find(':', colon + 1) != std::string::npos) {
            return std::unexpected(Error{
                ErrorCode::InvalidValue, "footprint \"" + footprint.lib_id +
                                             "\": the first colon separates the library from the item name, which "
                                             "cannot contain one"});
        }
        if (!board_instance_data && footprint.unresolved_frame) {
            return std::unexpected(Error{
                ErrorCode::ConversionRefused, "footprint \"" + footprint.lib_id +
                                                  "\" holds text boxes in the legacy frame of its placement, so it cannot be "
                                                  "written into a library without that placement"});
        }
        board::Footprint f = board_instance_data ? footprint : without_board_instance_data(footprint);
        f.version = version;
        if (!f.generator) {
            f.generator = "kicad_rw";
        }
        Encoder e;
        List root = e.footprint(f, /*standalone=*/true);
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return finish(std::move(root));
    }

    Result<sexpr::List> encode_board(const Board& board, std::int64_t version) {
        Encoder e;
        List root("kicad_pcb");
        {
            List v("version");
            v.integer(version);
            root.add(std::move(v));
        }
        Encoder::opt_string(root, "generator", board.generator);
        Encoder::opt_string(root, "generator_version", board.generator_version);
        if (board.general) {
            List g("general");
            e.opt_number(g, "thickness", board.general->thickness);
            Encoder::opt_bool(g, "legacy_teardrops", board.general->legacy_teardrops);
            Encoder::extra(g, board.general->extra);
            root.add(std::move(g));
        }
        if (board.paper) {
            root.add(e.paper(*board.paper));
        }
        if (board.title_block) {
            root.add(Encoder::title_block(*board.title_block));
        }
        if (board.layers) {
            static constexpr std::array<std::string_view, 8> types = {"signal", "power", "mixed", "jumper", "auxiliary", "front", "back", "user"};
            List layers("layers");
            for (const auto& def : *board.layers) {
                List entry(std::to_string(def.id));
                entry.string(def.name);
                entry.symbol(e.pick(types, def.type));
                if (def.hidden) {
                    entry.symbol("hide");
                } else if (def.display_name) {
                    entry.string(*def.display_name);
                }
                layers.add(std::move(entry));
            }
            root.add(std::move(layers));
        }
        if (board.setup) {
            root.add(*board.setup);
        }
        for (const auto& p : board.properties) {
            List l("property");
            l.string(p.name);
            l.string(p.value);
            root.add(std::move(l));
        }
        for (const auto& n : board.nets) {
            List l("net");
            l.integer(n.code);
            l.string(n.name);
            root.add(std::move(l));
        }
        for (const auto& item : board.items) {
            std::visit(
                [&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, board::Footprint>) {
                        root.add(e.footprint(v, /*standalone=*/false));
                    } else if constexpr (std::is_same_v<T, board::Graphic>) {
                        root.add(e.graphic(v, "gr_"));
                    } else if constexpr (std::is_same_v<T, board::Segment>) {
                        root.add(e.segment(v));
                    } else if constexpr (std::is_same_v<T, board::TrackArc>) {
                        root.add(e.track_arc(v));
                    } else if constexpr (std::is_same_v<T, board::Via>) {
                        root.add(e.via(v));
                    } else if constexpr (std::is_same_v<T, board::Zone>) {
                        root.add(e.zone(v));
                    } else if constexpr (std::is_same_v<T, Group>) {
                        root.add(Encoder::group(v));
                    } else if constexpr (std::is_same_v<T, board::ReferencePoint>) {
                        root.add(e.reference_point(v));
                    } else {
                        root.add(v);
                    }
                },
                item);
        }
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return finish(std::move(root));
    }

}  // namespace kicad::detail::pcb
