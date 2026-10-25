// S-expression tree -> Board, with validation.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "detail/board.hpp"
#include "detail/reader.hpp"
#include "detail/sexpr_bind.hpp"
#include "kicad/board.hpp"

namespace kicad::detail::pcb {

using sexpr::Atom;
using sexpr::List;
using sexpr::Node;
using namespace kicad::detail::sx;

namespace {

// --- shared forms --------------------------------------------------------------

std::optional<NetRef> net_ref(Ctx& c, const List& l, const std::string& path) {
    if (c.version < pcb_versions::name_net_references) {
        // The upgrade pass has replaced every valid legacy reference with a
        // quoted name, and reported any it could not resolve.
        if (l.args.size() != 1 || !l.args[0].is_atom() || !l.args[0].atom().quoted) {
            return std::nullopt;
        }
    }
    if (!arity(c, l, path, 1, 1)) {
        return std::nullopt;
    }
    return NetRef{l.args[0].atom().value};
}

std::optional<Fill> fill(Ctx& c, const List& l, const std::string& path) {
    Fill f;
    std::size_t first = 0;
    if (!l.args.empty() && l.args[0].is_atom()) {
        f.type = keyword<FillType>(c, l.args[0], path,
                                   {{"yes", FillType::Yes},
                                    {"no", FillType::No},
                                    {"hatch", FillType::Hatch},
                                    {"reverse_hatch", FillType::ReverseHatch},
                                    {"cross_hatch", FillType::CrossHatch}});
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
void text_members(Ctx& c, Members& m, TextAttributes& t) {
    m.on("at", [&c, &t](const List& l, const std::string& p) {
        t.at = placement(c, l, p);
        return t.at.has_value();
    });
    m.string("layer", t.layer);
    m.on("effects", [&c, &t](const List& l, const std::string& p) {
        t.effects = effects(c, l, p);
        return t.effects.has_value();
    });
    m.uuid(t.uuid);
    m.boolean("hide", t.hide, /*legacy=*/true);
    m.boolean("locked", t.locked, /*legacy=*/true);
    m.boolean("unlocked", t.unlocked, /*legacy=*/true);
}

// --- graphics ------------------------------------------------------------------

std::optional<GraphicShape> graphic_shape(std::string_view head, std::string_view prefix) {
    if (!head.starts_with(prefix)) {
        return std::nullopt;
    }
    const std::string_view kind = head.substr(prefix.size());
    if (kind == "line") return GraphicShape::Line;
    if (kind == "rect") return GraphicShape::Rect;
    if (kind == "circle") return GraphicShape::Circle;
    if (kind == "arc") return GraphicShape::Arc;
    if (kind == "poly") return GraphicShape::Poly;
    if (kind == "curve") return GraphicShape::Curve;
    if (kind == "ellipse") return GraphicShape::Ellipse;
    if (kind == "ellipse_arc") return GraphicShape::EllipseArc;
    return std::nullopt;
}

std::optional<Graphic> graphic(Ctx& c, const List& l, const std::string& path, GraphicShape shape) {
    Graphic g;
    g.shape = shape;
    Members m(c, l, path);
    const auto point_member = [&](std::string name, Opt<Point>& out) {
        m.on(std::move(name), [&c, &out](const List& p, const std::string& at) {
            out = point(c, p, at);
            return out.has_value();
        });
    };
    point_member("start", g.start);
    point_member("mid", g.mid);
    point_member("end", g.end);
    point_member("center", g.center);
    m.number("radius", g.radius);
    m.on("pts", [&](const List& p, const std::string& at) {
        g.pts = pts(c, p, at);
        return g.pts.has_value();
    });
    m.number("major_radius", g.major_radius);
    m.number("minor_radius", g.minor_radius);
    m.number("rotation_angle", g.rotation_angle);
    m.number("start_angle", g.start_angle);
    m.number("end_angle", g.end_angle);
    m.string("layer", g.layer);
    m.on("stroke", [&](const List& s, const std::string& at) {
        g.stroke = stroke(c, s, at);
        return g.stroke.has_value();
    });
    m.on("fill", [&](const List& f, const std::string& at) {
        g.fill = fill(c, f, at);
        return g.fill.has_value();
    });
    m.on("net", [&](const List& n, const std::string& at) {
        g.net = net_ref(c, n, at);
        return g.net.has_value();
    });
    m.uuid(g.uuid);
    m.boolean("locked", g.locked, /*legacy=*/true);
    m.run(0, g.extra);

    switch (shape) {
    case GraphicShape::Line:
    case GraphicShape::Rect:
        m.require("start");
        m.require("end");
        break;
    case GraphicShape::Circle:
        m.require("center");
        m.require("end");
        break;
    case GraphicShape::Arc:
        m.require("start");
        m.require("mid");
        m.require("end");
        break;
    case GraphicShape::Poly: m.require("pts"); break;
    case GraphicShape::Curve:
        m.require("pts");
        if (g.pts && std::ranges::count_if(*g.pts, [](const PathElement& e) {
                         return std::holds_alternative<Point>(e);
                     }) != 4) {
            c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position),
                        "a curve's pts must hold exactly four xy points (start, two controls, end)");
            m.invalidate();
        }
        break;
    case GraphicShape::EllipseArc:
        m.require("start_angle");
        m.require("end_angle");
        [[fallthrough]];
    case GraphicShape::Ellipse:
        m.require("center");
        m.require("major_radius");
        m.require("minor_radius");
        m.require("rotation_angle");
        break;
    }
    if (!m.valid()) {
        return std::nullopt;
    }
    return g;
}

// --- pads ----------------------------------------------------------------------

std::optional<Drill> drill(Ctx& c, const List& l, const std::string& path) {
    Drill d;
    std::size_t first = 0;
    // Leading values: DIAMETER, or oval WIDTH HEIGHT.
    if (!l.args.empty() && l.args[0].is_atom() && !l.args[0].atom().quoted && l.args[0].atom().value == "oval") {
        d.oval = true;
        if (l.args.size() < 3 || !l.args[1].is_atom() || !l.args[2].is_atom()) {
            c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position),
                        "(drill oval ...) requires a width and a height");
            return std::nullopt;
        }
        d.width = number(c, l.args[1], path);
        d.height = number(c, l.args[2], path);
        if (!d.width || !d.height) {
            return std::nullopt;
        }
        first = 3;
    } else if (!l.args.empty() && l.args[0].is_atom()) {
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

std::optional<ChamferCorners> chamfer(Ctx& c, const List& l, const std::string& path) {
    if (!arity(c, l, path, 0, l.args.size())) {
        return std::nullopt;
    }
    ChamferCorners corners;
    for (const auto& a : l.args) {
        const std::string& v = a.atom().value;
        if (v == "top_left") {
            corners.top_left = true;
        } else if (v == "top_right") {
            corners.top_right = true;
        } else if (v == "bottom_left") {
            corners.bottom_left = true;
        } else if (v == "bottom_right") {
            corners.bottom_right = true;
        } else {
            c.pc.report(ErrorCode::InvalidValue, where(path, a.position()),
                        "\"" + v + "\" is not a chamfer corner (expected top_left, top_right, bottom_left or "
                                   "bottom_right)");
            return std::nullopt;
        }
    }
    return corners;
}

std::optional<Pad> pad(Ctx& c, const List& l, const std::string& path) {
    if (!positional(c, l, path, 0, "a pad number") || !positional(c, l, path, 1, "a pad type") ||
        !positional(c, l, path, 2, "a pad shape")) {
        return std::nullopt;
    }
    Pad p;
    p.number = l.args[0].atom().value;
    const auto type = keyword<PadType>(c, l.args[1], path,
                                       {{"thru_hole", PadType::ThruHole},
                                        {"smd", PadType::Smd},
                                        {"connect", PadType::Connect},
                                        {"np_thru_hole", PadType::NpThruHole}});
    const auto shape = keyword<PadShape>(c, l.args[2], path,
                                         {{"circle", PadShape::Circle},
                                          {"rect", PadShape::Rect},
                                          {"oval", PadShape::Oval},
                                          {"trapezoid", PadShape::Trapezoid},
                                          {"roundrect", PadShape::RoundRect},
                                          {"custom", PadShape::Custom}});
    if (!type || !shape) {
        return std::nullopt;
    }
    p.type = *type;
    p.shape = *shape;

    Members m(c, l, path);
    m.on("at", [&](const List& a, const std::string& at) {
        p.at = placement(c, a, at);
        return p.at.has_value();
    });
    m.on("size", [&](const List& s, const std::string& at) {
        const auto v = point(c, s, at);
        if (v) {
            p.size = Size{v->x, v->y};
        }
        return v.has_value();
    });
    m.on("drill", [&](const List& d, const std::string& at) {
        p.drill = drill(c, d, at);
        return p.drill.has_value();
    });
    m.strings("layers", p.layers);
    m.on("net", [&](const List& n, const std::string& at) {
        p.net = net_ref(c, n, at);
        return p.net.has_value();
    });
    m.string("pinfunction", p.pinfunction);
    m.string("pintype", p.pintype);
    m.number("roundrect_rratio", p.roundrect_rratio);
    m.number("chamfer_ratio", p.chamfer_ratio);
    m.on("chamfer", [&](const List& ch, const std::string& at) {
        p.chamfer = chamfer(c, ch, at);
        return p.chamfer.has_value();
    });
    m.number("die_length", p.die_length);
    m.number("clearance", p.clearance);
    m.number("solder_mask_margin", p.solder_mask_margin);
    m.number("solder_paste_margin", p.solder_paste_margin);
    m.number("solder_paste_margin_ratio", p.solder_paste_margin_ratio);
    m.number("thermal_width", p.thermal_width);
    m.number("thermal_gap", p.thermal_gap);
    m.boolean("remove_unused_layers", p.remove_unused_layers, /*legacy=*/true);
    m.boolean("keep_end_layers", p.keep_end_layers, /*legacy=*/true);
    m.boolean("locked", p.locked, /*legacy=*/true);
    m.uuid(p.uuid);
    m.on("primitives", [&](const List& v, const std::string&) {
        p.primitives = v;
        return true;
    });
    m.on("padstack", [&](const List& v, const std::string&) {
        p.padstack = v;
        return true;
    });
    m.run(3, p.extra);
    if (!m.valid()) {
        return std::nullopt;
    }
    return p;
}

// --- zones ---------------------------------------------------------------------

std::optional<ZoneConnectPads> connect_pads(Ctx& c, const List& l, const std::string& path) {
    ZoneConnectPads cp;
    std::size_t first = 0;
    if (!l.args.empty() && l.args[0].is_atom()) {
        cp.mode = keyword<PadConnection>(
            c, l.args[0], path,
            {{"yes", PadConnection::Yes}, {"no", PadConnection::No}, {"thru_hole_only", PadConnection::ThruHoleOnly}});
        if (!cp.mode) {
            return std::nullopt;
        }
        first = 1;
    }
    Members m(c, l, path);
    m.number("clearance", cp.clearance);
    m.run(first, cp.extra);
    if (!m.valid()) {
        return std::nullopt;
    }
    return cp;
}

std::optional<ZoneFill> zone_fill(Ctx& c, const List& l, const std::string& path) {
    ZoneFill f;
    Members m(c, l, path);
    m.on_atom("yes", [&f] { f.filled = true; });
    m.on_atom("no", [&f] { f.filled = false; });
    m.on("mode", [&](const List& mode, const std::string& at) {
        if (!arity(c, mode, at, 1, 1)) {
            return false;
        }
        f.mode = keyword<ZoneFillMode>(c, mode.args[0], at,
                                       {{"segment", ZoneFillMode::Segment},
                                        {"polygon", ZoneFillMode::Polygon},
                                        {"hatch", ZoneFillMode::Hatch},
                                        {"thieving", ZoneFillMode::Thieving}});
        return f.mode.has_value();
    });
    m.run(0, f.extra);
    if (!m.valid()) {
        return std::nullopt;
    }
    return f;
}

std::optional<ZoneKeepout> keepout(Ctx& c, const List& l, const std::string& path) {
    ZoneKeepout k;
    Members m(c, l, path);
    const auto rule = [&](std::string name, Opt<KeepoutRule>& out) {
        m.on(std::move(name), [&c, &out](const List& r, const std::string& at) {
            if (!arity(c, r, at, 1, 1)) {
                return false;
            }
            out = keyword<KeepoutRule>(c, r.args[0], at,
                                       {{"allowed", KeepoutRule::Allowed}, {"not_allowed", KeepoutRule::NotAllowed}});
            return out.has_value();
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

std::optional<ZonePolygon> zone_polygon(Ctx& c, const List& l, const std::string& path) {
    ZonePolygon poly;
    Members m(c, l, path);
    m.on("pts", [&](const List& p, const std::string& at) {
        auto v = pts(c, p, at);
        if (v) {
            poly.pts = std::move(*v);
        }
        return v.has_value();
    });
    m.run(0, poly.extra);
    m.require("pts");
    if (!m.valid()) {
        return std::nullopt;
    }
    return poly;
}

std::optional<FilledPolygon> filled_polygon(Ctx& c, const List& l, const std::string& path) {
    FilledPolygon poly;
    Members m(c, l, path);
    m.string("layer", poly.layer);
    m.boolean("island", poly.island, /*legacy=*/false);
    m.on("pts", [&](const List& p, const std::string& at) {
        auto v = pts(c, p, at);
        if (v) {
            poly.pts = std::move(*v);
        }
        return v.has_value();
    });
    m.run(0, poly.extra);
    m.require("pts");
    if (!m.valid()) {
        return std::nullopt;
    }
    return poly;
}

std::optional<Zone> zone(Ctx& c, const List& l, const std::string& path) {
    Zone z;
    Members m(c, l, path);
    m.on("net", [&](const List& n, const std::string& at) {
        z.net = net_ref(c, n, at);
        return z.net.has_value();
    });
    m.on("layer", [&](const List& n, const std::string& at) {
        auto v = single_string(c, n, at);
        if (v) {
            z.layers = StringList{std::move(*v)};
        }
        return v.has_value();
    });
    m.strings("layers", z.layers);
    m.string("name", z.name);
    m.uuid(z.uuid);
    m.on("hatch", [&](const List& h, const std::string& at) {
        if (!arity(c, h, at, 2, 2)) {
            return false;
        }
        const auto style = keyword<HatchStyle>(
            c, h.args[0], at, {{"none", HatchStyle::None}, {"edge", HatchStyle::Edge}, {"full", HatchStyle::Full}});
        const auto pitch = number(c, h.args[1], at);
        if (!style || !pitch) {
            return false;
        }
        z.hatch = ZoneHatch{*style, *pitch};
        return true;
    });
    m.integer("priority", z.priority);
    m.on("connect_pads", [&](const List& v, const std::string& at) {
        z.connect_pads = connect_pads(c, v, at);
        return z.connect_pads.has_value();
    });
    m.number("min_thickness", z.min_thickness);
    m.on("fill", [&](const List& v, const std::string& at) {
        z.fill = zone_fill(c, v, at);
        return z.fill.has_value();
    });
    m.on("keepout", [&](const List& v, const std::string& at) {
        z.keepout = keepout(c, v, at);
        return z.keepout.has_value();
    });
    m.boolean("locked", z.locked, /*legacy=*/true);
    m.on(
        "polygon",
        [&](const List& v, const std::string& at) {
            auto p = zone_polygon(c, v, at);
            if (p) {
                z.polygons.push_back(std::move(*p));
            }
            return p.has_value();
        },
        /*repeatable=*/true);
    m.on(
        "filled_polygon",
        [&](const List& v, const std::string& at) {
            auto p = filled_polygon(c, v, at);
            if (p) {
                z.filled_polygons.push_back(std::move(*p));
            }
            return p.has_value();
        },
        /*repeatable=*/true);
    m.run(0, z.extra);
    if (m.valid() && z.layers && std::ranges::count_if(l.args, [](const Node& n) {
                                     return n.is_list() && (n.list().head == "layer" || n.list().head == "layers");
                                 }) > 1) {
        c.pc.report(ErrorCode::DuplicateEntry, where(path, l.position), "a zone may have (layer ...) or (layers ...), not both");
        m.invalidate();
    }
    if (!m.valid()) {
        return std::nullopt;
    }
    return z;
}

// --- groups --------------------------------------------------------------------

// --- tracks and vias -----------------------------------------------------------

template <class T>
void track_members(Ctx& c, Members& m, T& t) {
    m.number("width", t.width);
    m.string("layer", t.layer);
    m.on("net", [&c, &t](const List& n, const std::string& at) {
        t.net = net_ref(c, n, at);
        return t.net.has_value();
    });
    m.uuid(t.uuid);
    m.boolean("locked", t.locked, /*legacy=*/true);
}

std::optional<Segment> segment(Ctx& c, const List& l, const std::string& path) {
    Segment s;
    Members m(c, l, path);
    const auto point_member = [&](std::string name, Point& out) {
        m.on(std::move(name), [&c, &out](const List& p, const std::string& at) {
            const auto v = point(c, p, at);
            if (v) {
                out = *v;
            }
            return v.has_value();
        });
    };
    point_member("start", s.start);
    point_member("end", s.end);
    track_members(c, m, s);
    m.run(0, s.extra);
    m.require("start");
    m.require("end");
    if (!m.valid()) {
        return std::nullopt;
    }
    return s;
}

std::optional<TrackArc> track_arc(Ctx& c, const List& l, const std::string& path) {
    TrackArc a;
    Members m(c, l, path);
    const auto point_member = [&](std::string name, Point& out) {
        m.on(std::move(name), [&c, &out](const List& p, const std::string& at) {
            const auto v = point(c, p, at);
            if (v) {
                out = *v;
            }
            return v.has_value();
        });
    };
    point_member("start", a.start);
    point_member("mid", a.mid);
    point_member("end", a.end);
    track_members(c, m, a);
    m.run(0, a.extra);
    m.require("start");
    m.require("mid");
    m.require("end");
    if (!m.valid()) {
        return std::nullopt;
    }
    return a;
}

std::optional<Via> via(Ctx& c, const List& l, const std::string& path) {
    Via v;
    Members m(c, l, path);
    int type_atoms = 0;
    const auto type_atom = [&](std::string name, ViaType type) {
        m.on_atom(std::move(name), [&v, &type_atoms, type] {
            v.type = type;
            ++type_atoms;
        });
    };
    type_atom("blind", ViaType::Blind);
    type_atom("buried", ViaType::Buried);
    type_atom("micro", ViaType::Micro);
    m.on("at", [&](const List& a, const std::string& at) {
        const auto p = point(c, a, at);
        if (p) {
            v.at = *p;
        }
        return p.has_value();
    });
    m.number("size", v.size);
    m.number("drill", v.drill);
    m.on("layers", [&](const List& a, const std::string& at) {
        if (!arity(c, a, at, 2, 2)) {
            return false;
        }
        v.layers = ViaLayers{a.args[0].atom().value, a.args[1].atom().value};
        return true;
    });
    m.on("net", [&](const List& n, const std::string& at) {
        v.net = net_ref(c, n, at);
        return v.net.has_value();
    });
    m.uuid(v.uuid);
    m.boolean("locked", v.locked, /*legacy=*/true);
    m.boolean("free", v.free, /*legacy=*/true);
    m.boolean("remove_unused_layers", v.remove_unused_layers, /*legacy=*/true);
    m.boolean("keep_end_layers", v.keep_end_layers, /*legacy=*/true);
    m.boolean("start_end_only", v.start_end_only, /*legacy=*/true);
    m.run(0, v.extra);
    if (type_atoms > 1) {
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

std::optional<FootprintTransform> transform(Ctx& c, const List& l, const std::string& path) {
    FootprintTransform t;
    Members m(c, l, path);
    m.on("translate", [&](const List& v, const std::string& at) {
        const auto p = point(c, v, at);
        if (p) {
            t.translate = *p;
        }
        return p.has_value();
    });
    m.on("rotate", [&](const List& v, const std::string& at) {
        const auto r = single_number(c, v, at);
        if (r) {
            t.rotate = *r;
        }
        return r.has_value();
    });
    m.on("scale", [&](const List& v, const std::string& at) {
        const auto p = point(c, v, at);
        if (p) {
            t.scale = *p;
        }
        return p.has_value();
    });
    Extra unexpected;
    m.run(0, unexpected);
    if (!unexpected.empty() && m.valid()) {
        c.pc.report(ErrorCode::InvalidValue, where(path, unexpected.front().position()),
                    "(transform ...) contains exactly translate, rotate and scale; found " +
                        describe(unexpected.front()));
        m.invalidate();
    }
    m.require("translate");
    m.require("rotate");
    m.require("scale");
    if (!m.valid()) {
        return std::nullopt;
    }
    return t;
}

std::optional<FootprintText> footprint_text(Ctx& c, const List& l, const std::string& path) {
    if (!positional(c, l, path, 0, "a role") || !positional(c, l, path, 1, "the text")) {
        return std::nullopt;
    }
    FootprintText t;
    const auto role = keyword<TextRole>(
        c, l.args[0], path, {{"reference", TextRole::Reference}, {"value", TextRole::Value}, {"user", TextRole::User}});
    if (!role) {
        return std::nullopt;
    }
    t.role = *role;
    t.text = l.args[1].atom().value;
    Members m(c, l, path);
    text_members(c, m, t.attributes);
    m.run(2, t.extra);
    if (!m.valid()) {
        return std::nullopt;
    }
    return t;
}

std::optional<FootprintProperty> footprint_property(Ctx& c, const List& l, const std::string& path) {
    if (!positional(c, l, path, 0, "a property name") || !positional(c, l, path, 1, "a property value")) {
        return std::nullopt;
    }
    FootprintProperty p;
    p.name = l.args[0].atom().value;
    p.value = l.args[1].atom().value;
    Members m(c, l, path);
    text_members(c, m, p.attributes);
    m.run(2, p.extra);
    if (!m.valid()) {
        return std::nullopt;
    }
    return p;
}

/// Binds `node` with `bind`; on failure (lenient mode) keeps it verbatim.
template <class Item, class T, class F>
void bind_item(Ctx& c, std::vector<Item>& items, const Node& node, F&& bind) {
    std::optional<T> value = bind();
    if (value) {
        items.emplace_back(std::move(*value));
    } else if (!c.pc.failed()) {
        items.emplace_back(node);
    }
}

std::optional<Footprint> footprint(Ctx& c, const List& l, const std::string& path) {
    if (!positional(c, l, path, 0, "a library identifier")) {
        return std::nullopt;
    }
    Footprint f;
    f.lib_id = l.args[0].atom().value;

    // Member forms of the footprint itself.
    Members m(c, l, path);
    m.integer("version", f.version);
    m.string("generator", f.generator);
    m.string("generator_version", f.generator_version);
    m.string("layer", f.layer);
    m.uuid(f.uuid);
    m.on("at", [&](const List& v, const std::string& at) {
        // Older boards have their `at` placement converted by the upgrade
        // pass, so one reaching here is in a current-format board.
        c.pc.report(ErrorCode::InvalidValue, where(at, v.position),
                    "(at ...) is the footprint placement used before format " +
                        std::to_string(pcb_versions::footprint_transform) + "; current boards use (transform ...)");
        return false;
    });
    m.on("transform", [&](const List& v, const std::string& at) {
        f.transform = transform(c, v, at);
        return f.transform.has_value();
    });
    m.boolean("locked", f.locked, /*legacy=*/true);
    m.boolean("placed", f.placed, /*legacy=*/true);
    m.string("descr", f.descr);
    m.string("tags", f.tags);
    m.string("path", f.path);
    m.string("sheetname", f.sheetname);
    m.string("sheetfile", f.sheetfile);
    m.strings("attr", f.attributes);
    m.strings("private_layers", f.private_layers);

    // Children: typed where possible, everything else kept in place.
    m.on(
        "property",
        [&](const List& v, const std::string& at) {
            bind_item<FootprintItem, FootprintProperty>(c, f.items, Node(v), [&] { return footprint_property(c, v, at); });
            return true;
        },
        true);
    m.on(
        "fp_text",
        [&](const List& v, const std::string& at) {
            bind_item<FootprintItem, FootprintText>(c, f.items, Node(v), [&] { return footprint_text(c, v, at); });
            return true;
        },
        true);
    m.on(
        "pad",
        [&](const List& v, const std::string& at) {
            bind_item<FootprintItem, Pad>(c, f.items, Node(v), [&] { return pad(c, v, at); });
            return true;
        },
        true);
    m.on(
        "zone",
        [&](const List& v, const std::string& at) {
            bind_item<FootprintItem, Zone>(c, f.items, Node(v), [&] { return zone(c, v, at); });
            return true;
        },
        true);
    m.on(
        "group",
        [&](const List& v, const std::string& at) {
            bind_item<FootprintItem, Group>(c, f.items, Node(v), [&] { return group(c, v, at); });
            return true;
        },
        true);
    static constexpr std::array<std::string_view, 8> kinds = {"line",  "rect",  "circle",  "arc",
                                                              "poly",  "curve", "ellipse", "ellipse_arc"};
    for (const std::string_view kind : kinds) {
        const std::string head = "fp_" + std::string(kind);
        m.on(
            head,
            [&c, &f, head](const List& v, const std::string& at) {
                const auto shape = graphic_shape(head, "fp_");
                bind_item<FootprintItem, Graphic>(c, f.items, Node(v), [&] { return graphic(c, v, at, *shape); });
                return true;
            },
            true);
    }
    // Children no handler claims are kept verbatim at their position.
    m.run(1, [&f](const Node& node) { f.items.emplace_back(node); });
    if (!m.valid()) {
        return std::nullopt;
    }
    return f;
}

// --- header forms --------------------------------------------------------------

std::optional<GeneralSettings> general(Ctx& c, const List& l, const std::string& path) {
    GeneralSettings g;
    Members m(c, l, path);
    m.number("thickness", g.thickness);
    m.boolean("legacy_teardrops", g.legacy_teardrops, /*legacy=*/true);
    m.run(0, g.extra);
    if (!m.valid()) {
        return std::nullopt;
    }
    return g;
}

std::optional<std::vector<LayerDefinition>> layer_definitions(Ctx& c, const List& l, const std::string& path) {
    std::vector<LayerDefinition> out;
    std::set<std::string> names;
    for (std::size_t i = 0; i < l.args.size(); ++i) {
        const Node& n = l.args[i];
        const std::string at = path + "/" + std::to_string(i);
        if (!n.is_list()) {
            c.pc.report(ErrorCode::InvalidValue, where(at, n.position()),
                        "(layers ...) contains layer entries, found " + describe(n));
            return std::nullopt;
        }
        const List& e = n.list();
        LayerDefinition def;
        // The head of an entry is its numeric ID.
        const auto id = integer(c, Node(Atom{e.head, false, e.position}), at);
        if (!id || !arity(c, e, at, 2, 3)) {
            return std::nullopt;
        }
        def.id = *id;
        def.name = e.args[0].atom().value;
        const auto type = keyword<LayerType>(c, e.args[1], at,
                                             {{"signal", LayerType::Signal},
                                              {"power", LayerType::Power},
                                              {"mixed", LayerType::Mixed},
                                              {"jumper", LayerType::Jumper},
                                              {"auxiliary", LayerType::Auxiliary},
                                              {"front", LayerType::Front},
                                              {"back", LayerType::Back},
                                              {"user", LayerType::User}});
        if (!type) {
            return std::nullopt;
        }
        def.type = *type;
        if (e.args.size() == 3) {
            const Atom& last = e.args[2].atom();
            if (!last.quoted && last.value == "hide") {
                def.hidden = true;
            } else {
                def.display_name = last.value;
            }
        }
        if (!names.insert(def.name).second) {
            c.pc.report(ErrorCode::DuplicateEntry, where(at, e.position),
                        "layer \"" + def.name + "\" is defined more than once");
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

/// Rotate `p` about `centre` by `degrees` with the format's convention:
/// x' = x cos a - y sin a, y' = x sin a + y cos a on the stored coordinates,
/// so with Y growing downward a positive angle is clockwise on screen.
/// Results are rounded to 1e-6 mm to drop floating-point noise.
Point rotate(const Point& p, const Point& centre, double degrees) {
    constexpr double pi = 3.14159265358979323846;
    const double a = degrees * pi / 180.0;
    const double dx = p.x - centre.x;
    const double dy = p.y - centre.y;
    const auto snap = [](double v) {
        const double r = std::round(v * 1e6) / 1e6;
        return r == 0.0 ? 0.0 : r;
    };
    return Point{snap(centre.x + dx * std::cos(a) - dy * std::sin(a)),
                 snap(centre.y + dx * std::sin(a) + dy * std::cos(a))};
}

/// Legacy arc `(start CX CY) (end SX SY) (angle A)` -> start/mid/end.
void upgrade_arc(Ctx& c, List& arc, const std::string& path) {
    if (child_index(arc, "mid")) {
        c.pc.report(ErrorCode::InvalidValue, where(path, arc.position),
                    "an arc in a board of format " + std::to_string(c.version) +
                        " uses the legacy centre/start/angle layout and has no (mid ...)");
        return;
    }
    const auto si = child_index(arc, "start");
    const auto ei = child_index(arc, "end");
    const auto ai = child_index(arc, "angle");
    if (!si || !ei || !ai) {
        c.pc.report(ErrorCode::MissingRequiredField, where(path, arc.position),
                    "a legacy arc requires (start CX CY), (end SX SY) and (angle A)");
        return;
    }
    const auto centre = point(c, arc.args[*si].list(), path + "/start");
    const auto start = point(c, arc.args[*ei].list(), path + "/end");
    const auto sweep = single_number(c, arc.args[*ai].list(), path + "/angle");
    if (!centre || !start || !sweep) {
        return;
    }
    const Point mid = rotate(*start, *centre, *sweep / 2.0);
    const Point end = rotate(*start, *centre, *sweep);
    const auto start_pos = arc.args[*si].position();
    const auto end_pos = arc.args[*ei].position();
    arc.args[*si] = Node(point_list("start", *start, start_pos));
    arc.args[*ei] = Node(point_list("end", end, end_pos));
    arc.args.erase(arc.args.begin() + static_cast<std::ptrdiff_t>(*ai));
    arc.args.insert(arc.args.begin() + static_cast<std::ptrdiff_t>(*si) + 1, Node(point_list("mid", mid, {})));
}

/// Legacy graphic `(width W)` -> `(stroke (width W) (type solid))`.
void upgrade_width(Ctx& c, List& shape, const std::string& path) {
    const auto wi = child_index(shape, "width");
    if (!wi) {
        return;
    }
    if (child_index(shape, "stroke")) {
        c.pc.report(ErrorCode::DuplicateEntry, where(path, shape.position),
                    "a graphic in a board of format " + std::to_string(c.version) +
                        " gives its line width with (width ...), so it cannot also have (stroke ...)");
        return;
    }
    const auto width = single_number(c, shape.args[*wi].list(), path + "/width");
    if (!width) {
        return;
    }
    List stroke("stroke");
    stroke.position = shape.args[*wi].position();
    List w("width");
    w.number(*width);
    stroke.add(std::move(w));
    List type("type");
    type.symbol("solid"); // legacy width has no dash style
    stroke.add(std::move(type));
    shape.args[*wi] = Node(std::move(stroke));
}

/// Legacy object net reference -> `(net "NAME")`.
void upgrade_net(Ctx& c, List& net, const std::string& path, bool in_pad) {
    const auto fail = [&](ErrorCode code, const std::string& detail) {
        c.pc.report(code, where(path, net.position), detail);
    };
    const std::size_t expected = in_pad ? 2 : 1;
    if (net.args.size() != expected) {
        fail(ErrorCode::InvalidDimensions,
             std::string("a ") + (in_pad ? "pad" : "non-pad object") + " net reference in a board of format " +
                 std::to_string(c.version) + " is " + (in_pad ? "(net CODE NAME)" : "(net CODE)"));
        return;
    }
    const auto code = integer(c, net.args[0], path);
    if (!code) {
        return;
    }
    const auto def = c.nets.find(*code);
    if (def == c.nets.end()) {
        fail(ErrorCode::InvalidValue, "net code " + std::to_string(*code) + " is not defined by the board");
        return;
    }
    if (in_pad) {
        if (!net.args[1].is_atom() || net.args[1].atom().value != def->second) {
            fail(ErrorCode::InvalidValue, "net code " + std::to_string(*code) + " is \"" + def->second +
                                              "\" on the board, not " + describe(net.args[1]));
            return;
        }
    }
    net.args.clear();
    net.string(def->second);
}

/// Walk the tree applying the version-selected conversions of nested forms.
void upgrade_nested(Ctx& c, List& l, const std::string& path, bool is_root) {
    std::map<std::string, std::size_t> counts;
    for (auto& child : l.args) {
        if (c.pc.failed()) {
            return;
        }
        if (!child.is_list()) {
            continue;
        }
        List& sub = std::get<List>(child.value);
        const std::string at = path + "/" + sub.head + "[" + std::to_string(counts[sub.head]++) + "]";
        if (sub.head == "net" && !is_root && c.version < pcb_versions::name_net_references) {
            upgrade_net(c, sub, at, l.head == "pad");
            continue;
        }
        if ((sub.head == "gr_arc" || sub.head == "fp_arc") && c.version <= pcb_versions::last_legacy_arcs) {
            upgrade_arc(c, sub, at);
        }
        if (c.version < pcb_versions::graphic_stroke &&
            (graphic_shape(sub.head, "gr_") || graphic_shape(sub.head, "fp_"))) {
            upgrade_width(c, sub, at);
        }
        if (sub.head == "group" && c.version >= pcb_versions::group_id_from &&
            c.version < pcb_versions::group_id_before) {
            for (auto& member : sub.args) {
                if (member.is_list() && member.list().head == "id") {
                    std::get<List>(member.value).head = "uuid"; // the former UUID member
                }
            }
        }
        upgrade_nested(c, sub, at, false);
    }
}

/// Why a legacy footprint cannot be converted faithfully, if it cannot.
std::optional<std::string> conversion_blocker(const List& footprint) {
    for (const auto& child : footprint.args) {
        if (!child.is_list()) {
            continue;
        }
        const List& l = child.list();
        if (l.head == "fp_text_box" || l.head == "point") {
            return "it contains (" + l.head + " ...), whose legacy coordinate frame is not specified";
        }
        if (l.head == "zone") {
            for (const auto& z : l.args) {
                if (!z.is_list() || (z.list().head != "polygon" && z.list().head != "filled_polygon")) {
                    continue;
                }
                const auto pi = child_index(z.list(), "pts");
                if (!pi) {
                    continue;
                }
                for (const auto& e : z.list().args[*pi].list().args) {
                    if (!e.is_list() || e.list().head != "xy") {
                        return "a footprint zone outline holds a non-xy record that cannot be transformed";
                    }
                }
            }
        }
    }
    return std::nullopt;
}

/// Legacy `(at X Y [R])` footprint placement -> `(transform ...)`.
void upgrade_footprint(Ctx& c, List& f, const std::string& path, bool& unconverted) {
    if (const auto ti = child_index(f, "transform")) {
        c.pc.report(ErrorCode::InvalidValue, where(path, f.args[*ti].position()),
                    "(transform ...) placement requires format version " +
                        std::to_string(pcb_versions::footprint_transform) + " or later");
        return;
    }
    const auto ai = child_index(f, "at");
    if (!ai) {
        return;
    }
    const auto at = placement(c, f.args[*ai].list(), path + "/at");
    if (!at) {
        return;
    }
    if (const auto reason = conversion_blocker(f)) {
        unconverted = true;
        if (c.pc.lenient()) {
            c.pc.report(ErrorCode::ConversionRefused, where(path, f.position),
                        "this legacy footprint is kept verbatim and cannot be written in the current format: " +
                            *reason);
        }
        return;
    }
    const Point translate{at->x, at->y};
    const double r = at->angle.value_or(0.0);

    // Text keeps its footprint-relative position, but its legacy angle is
    // absolute: express it relative to the footprint's rotation.
    for (auto& child : f.args) {
        if (!child.is_list()) {
            continue;
        }
        List& l = std::get<List>(child.value);
        if ((l.head == "fp_text" || l.head == "property") && r != 0.0) {
            if (const auto ti = child_index(l, "at")) {
                List& text_at = std::get<List>(l.args[*ti].value);
                const auto p = placement(c, text_at, path + "/" + l.head + "/at");
                if (!p) {
                    return;
                }
                const auto pos = text_at.position;
                text_at = List("at");
                text_at.position = pos;
                text_at.number(p->x).number(p->y).number(p->angle.value_or(0.0) - r);
            }
        }
        // Footprint zone outlines are in board coordinates: map them into
        // the footprint frame with the inverse placement.
        if (l.head == "zone") {
            for (auto& z : l.args) {
                if (!z.is_list() || (z.list().head != "polygon" && z.list().head != "filled_polygon")) {
                    continue;
                }
                List& poly = std::get<List>(z.value);
                const auto pi = child_index(poly, "pts");
                if (!pi) {
                    continue;
                }
                for (auto& e : std::get<List>(poly.args[*pi].value).args) {
                    List& xy = std::get<List>(e.value);
                    const auto p = point(c, xy, path + "/zone/xy");
                    if (!p) {
                        return;
                    }
                    const Point local = rotate(Point{p->x - translate.x, p->y - translate.y}, Point{}, -r);
                    xy = point_list("xy", local, xy.position);
                }
            }
        }
    }

    List t("transform");
    t.position = f.args[*ai].position();
    t.add(point_list("translate", translate, {}));
    List rotate_form("rotate");
    rotate_form.number(r);
    t.add(std::move(rotate_form));
    t.add(point_list("scale", Point{1.0, 1.0}, {}));
    f.args[*ai] = Node(std::move(t));
}

void upgrade(Ctx& c, List& root, const std::string& path, std::set<std::size_t>& unconverted) {
    const auto spelling = [&](List& l, std::string_view old_name, std::string_view new_name, std::int64_t from,
                              const std::string& at) {
        if (l.head == old_name) {
            if (c.version < from) {
                l.head = std::string(new_name);
            } else {
                c.pc.report(ErrorCode::InvalidValue, where(at, l.position),
                            "(" + std::string(old_name) + " ...) is the spelling before format " +
                                std::to_string(from) + "; this board uses (" + std::string(new_name) + " ...)");
            }
        } else if (l.head == new_name && c.version < from) {
            c.pc.report(ErrorCode::InvalidValue, where(at, l.position),
                        "(" + std::string(new_name) + " ...) begins at format " + std::to_string(from) +
                            "; a board of format " + std::to_string(c.version) + " uses (" + std::string(old_name) +
                            " ...)");
        }
    };
    for (auto& child : root.args) {
        if (child.is_list()) {
            List& l = std::get<List>(child.value);
            const std::string at = path + "/" + l.head;
            spelling(l, "page", "paper", pcb_versions::paper_spelling, at);
            spelling(l, "module", "footprint", pcb_versions::footprint_spelling, at);
        }
    }
    if (c.pc.failed()) {
        return;
    }
    upgrade_nested(c, root, path, true);
    if (c.pc.failed() || c.version >= pcb_versions::footprint_transform) {
        return;
    }
    std::size_t index = 0;
    for (std::size_t i = 0; i < root.args.size(); ++i) {
        if (c.pc.failed()) {
            return;
        }
        Node& child = root.args[i];
        if (!child.is_list() || child.list().head != "footprint") {
            continue;
        }
        bool kept = false;
        upgrade_footprint(c, std::get<List>(child.value), path + "/footprint[" + std::to_string(index++) + "]", kept);
        if (kept) {
            unconverted.insert(i);
        }
    }
}

} // namespace

std::optional<Board> bind_board(Ctx& c, const List& root) {
    const std::string path = "kicad_pcb";
    if (root.head != "kicad_pcb") {
        c.pc.report(ErrorCode::InvalidValue, where(path, root.position),
                    "the document must be a (kicad_pcb ...) list, found (" + root.head + " ...)");
        return std::nullopt;
    }

    // Pass 1: the version and the net table, which other forms depend on.
    std::optional<std::int64_t> version;
    for (const auto& n : root.args) {
        if (n.is_list() && n.list().head == "version") {
            if (version) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path + "/version", n.position()),
                            "(version ...) may appear only once");
                return std::nullopt;
            }
            version = single_integer(c, n.list(), path + "/version");
            if (!version) {
                return std::nullopt;
            }
        }
    }
    if (!version) {
        c.pc.report(ErrorCode::MissingRequiredField, where(path, root.position),
                    "(kicad_pcb ...) requires a (version ...) member");
        return std::nullopt;
    }
    if (*version > pcb_versions::current) {
        c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                    "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                        std::to_string(pcb_versions::current));
        if (c.pc.failed()) {
            return std::nullopt;
        }
    }
    c.version = *version;
    if (c.version >= pcb_versions::bar_delimits_atoms) {
        check_bars(c, root, path, pcb_versions::bar_delimits_atoms);
        if (c.pc.failed()) {
            return std::nullopt;
        }
    }

    Board board;
    board.version = *version;
    std::set<std::size_t> accepted_nets; // indices into root.args
    std::size_t net_index = 0;
    for (std::size_t i = 0; i < root.args.size(); ++i) {
        const Node& n = root.args[i];
        if (!n.is_list() || n.list().head != "net") {
            continue;
        }
        const List& l = n.list();
        const std::string at = path + "/net[" + std::to_string(net_index++) + "]";
        if (!arity(c, l, at, 2, 2)) {
            continue;
        }
        const auto code = integer(c, l.args[0], at);
        if (!code) {
            continue;
        }
        if (!c.nets.emplace(*code, l.args[1].atom().value).second) {
            c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position),
                        "net code " + std::to_string(*code) + " is defined more than once");
            continue;
        }
        board.nets.push_back(NetDefinition{*code, l.args[1].atom().value});
        accepted_nets.insert(i);
    }
    if (c.pc.failed()) {
        return std::nullopt;
    }

    // Convert an older board's tree to the current format.
    List current = root;
    std::set<std::size_t> unconverted; // footprints kept verbatim
    upgrade(c, current, path, unconverted);
    if (c.pc.failed()) {
        return std::nullopt;
    }

    // Pass 2: everything, in order.
    std::map<std::string, std::size_t> counts;
    std::set<std::string> header_seen;
    for (std::size_t index = 0; index < current.args.size(); ++index) {
        const Node& n = current.args[index];
        if (c.pc.failed()) {
            return std::nullopt;
        }
        if (!n.is_list()) {
            board.items.emplace_back(n); // comments (and stray atoms) kept in place
            continue;
        }
        const List& l = n.list();
        const std::string at = path + "/" + l.head + "[" + std::to_string(counts[l.head]++) + "]";
        const auto once = [&](std::string_view name) {
            if (!header_seen.insert(std::string(name)).second) {
                c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position),
                            "(" + std::string(name) + " ...) may appear only once");
                board.items.emplace_back(n);
                return false;
            }
            return true;
        };
        const auto keep_if_failed = [&](bool ok) {
            if (!ok && !c.pc.failed()) {
                board.items.emplace_back(n);
            }
        };

        if (l.head == "version") {
            continue; // handled in pass 1
        }
        if (l.head == "net") {
            keep_if_failed(accepted_nets.contains(index)); // bound in pass 1
            continue;
        }
        if (l.head == "generator" || l.head == "generator_version") {
            if (!once(l.head)) {
                continue;
            }
            auto value = single_string(c, l, at);
            (l.head == "generator" ? board.generator : board.generator_version) = value;
            keep_if_failed(value.has_value());
            continue;
        }
        if (l.head == "general") {
            if (!once("general")) {
                continue;
            }
            board.general = general(c, l, at);
            keep_if_failed(board.general.has_value());
            continue;
        }
        if (l.head == "paper") {
            if (!once("paper")) {
                continue;
            }
            board.paper = paper(c, l, at);
            keep_if_failed(board.paper.has_value());
            continue;
        }
        if (l.head == "title_block") {
            if (!once("title_block")) {
                continue;
            }
            board.title_block = title_block(c, l, at);
            keep_if_failed(board.title_block.has_value());
            continue;
        }
        if (l.head == "layers") {
            if (!once("layers")) {
                continue;
            }
            board.layers = layer_definitions(c, l, at);
            keep_if_failed(board.layers.has_value());
            continue;
        }
        if (l.head == "setup") {
            if (!once("setup")) {
                continue;
            }
            board.setup = l;
            continue;
        }
        if (l.head == "property") {
            if (arity(c, l, at, 2, 2)) {
                board.properties.push_back(BoardProperty{l.args[0].atom().value, l.args[1].atom().value});
            } else {
                keep_if_failed(false);
            }
            continue;
        }
        if (l.head == "footprint") {
            if (unconverted.contains(index)) {
                board.items.emplace_back(n); // could not be converted: kept verbatim
                continue;
            }
            bind_item<BoardItem, Footprint>(c, board.items, n, [&] { return footprint(c, l, at); });
            continue;
        }
        if (l.head == "segment") {
            bind_item<BoardItem, Segment>(c, board.items, n, [&] { return segment(c, l, at); });
            continue;
        }
        if (l.head == "arc") {
            bind_item<BoardItem, TrackArc>(c, board.items, n, [&] { return track_arc(c, l, at); });
            continue;
        }
        if (l.head == "via") {
            bind_item<BoardItem, Via>(c, board.items, n, [&] { return via(c, l, at); });
            continue;
        }
        if (l.head == "zone") {
            bind_item<BoardItem, Zone>(c, board.items, n, [&] { return zone(c, l, at); });
            continue;
        }
        if (l.head == "group") {
            bind_item<BoardItem, Group>(c, board.items, n, [&] { return group(c, l, at); });
            continue;
        }
        if (const auto shape = graphic_shape(l.head, "gr_")) {
            bind_item<BoardItem, Graphic>(c, board.items, n, [&] { return graphic(c, l, at, *shape); });
            continue;
        }
        board.items.emplace_back(n); // forms this library does not type
    }
    if (c.pc.failed()) {
        return std::nullopt;
    }
    return board;
}

} // namespace kicad::detail::pcb
