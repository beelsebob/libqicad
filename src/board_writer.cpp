// Board -> S-expression tree.
#include <array>
#include <cmath>
#include <optional>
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
    static List net(const NetRef& n) { return string_form("net", n.name); }

    List fill(const Fill& f) {
        List l("fill");
        if (f.type) {
            static constexpr std::array<std::string_view, 5> names = {"yes", "no", "hatch", "reverse_hatch",
                                                                      "cross_hatch"};
            l.symbol(pick(names, *f.type));
        }
        extra(l, f.extra);
        return l;
    }

    void text_attributes(List& l, const TextAttributes& t) {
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

    List graphic(const Graphic& g, std::string_view prefix) {
        static constexpr std::array<std::string_view, 8> kinds = {"line",  "rect",  "circle",  "arc",
                                                                  "poly",  "curve", "ellipse", "ellipse_arc"};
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

    List pad(const Pad& p) {
        static constexpr std::array<std::string_view, 4> types = {"thru_hole", "smd", "connect", "np_thru_hole"};
        static constexpr std::array<std::string_view, 6> shapes = {"circle",    "rect",      "oval",
                                                                   "trapezoid", "roundrect", "custom"};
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
            if (p.chamfer->top_left) ch.symbol("top_left");
            if (p.chamfer->top_right) ch.symbol("top_right");
            if (p.chamfer->bottom_left) ch.symbol("bottom_left");
            if (p.chamfer->bottom_right) ch.symbol("bottom_right");
            l.add(std::move(ch));
        }
        if (p.net) {
            l.add(net(*p.net));
        }
        opt_string(l, "pinfunction", p.pinfunction);
        opt_string(l, "pintype", p.pintype);
        opt_number(l, "die_length", p.die_length);
        opt_number(l, "solder_mask_margin", p.solder_mask_margin);
        opt_number(l, "solder_paste_margin", p.solder_paste_margin);
        opt_number(l, "solder_paste_margin_ratio", p.solder_paste_margin_ratio);
        opt_number(l, "clearance", p.clearance);
        opt_number(l, "thermal_width", p.thermal_width);
        opt_number(l, "thermal_gap", p.thermal_gap);
        opt_bool(l, "locked", p.locked);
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

    List zone(const Zone& z) {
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
            const auto rule = [&k](std::string name, const Opt<KeepoutRule>& r) {
                if (r) {
                    List entry(std::move(name));
                    entry.symbol(*r == KeepoutRule::Allowed ? "allowed" : "not_allowed");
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

    List segment(const Segment& s) {
        List l("segment");
        l.add(point_form("start", s.start));
        l.add(point_form("end", s.end));
        track_tail(l, s);
        return l;
    }

    List track_arc(const TrackArc& a) {
        List l("arc");
        l.add(point_form("start", a.start));
        l.add(point_form("mid", a.mid));
        l.add(point_form("end", a.end));
        track_tail(l, a);
        return l;
    }

    List via(const Via& v) {
        List l("via");
        static constexpr std::array<std::string_view, 4> types = {"", "blind", "buried", "micro"};
        if (auto type = pick(types, v.type); !type.empty()) {
            l.symbol(std::move(type)); // through vias have no type atom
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

    List footprint(const Footprint& f) {
        List l("footprint");
        l.string(f.lib_id);
        opt_integer(l, "version", f.version);
        opt_string(l, "generator", f.generator);
        opt_string(l, "generator_version", f.generator_version);
        opt_string(l, "layer", f.layer);
        uuid(l, f.uuid);
        if (f.transform) {
            List tr("transform");
            tr.add(point_form("translate", f.transform->translate));
            tr.add(number_form("rotate", f.transform->rotate));
            tr.add(point_form("scale", f.transform->scale));
            l.add(std::move(tr));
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
        for (const auto& item : f.items) {
            std::visit(
                [&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, FootprintProperty>) {
                        List p("property");
                        p.string(v.name);
                        p.string(v.value);
                        text_attributes(p, v.attributes);
                        extra(p, v.extra);
                        l.add(std::move(p));
                    } else if constexpr (std::is_same_v<T, FootprintText>) {
                        static constexpr std::array<std::string_view, 3> roles = {"reference", "value", "user"};
                        List t("fp_text");
                        t.symbol(pick(roles, v.role));
                        t.string(v.text);
                        text_attributes(t, v.attributes);
                        extra(t, v.extra);
                        l.add(std::move(t));
                    } else if constexpr (std::is_same_v<T, Graphic>) {
                        l.add(graphic(v, "fp_"));
                    } else if constexpr (std::is_same_v<T, Pad>) {
                        l.add(pad(v));
                    } else if constexpr (std::is_same_v<T, Zone>) {
                        l.add(zone(v));
                    } else if constexpr (std::is_same_v<T, Group>) {
                        l.add(group(v));
                    } else {
                        l.add(v);
                    }
                },
                item);
        }
        return l;
    }

};

} // namespace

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
        static constexpr std::array<std::string_view, 8> types = {"signal",    "power", "mixed", "jumper",
                                                                  "auxiliary", "front", "back",  "user"};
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
                if constexpr (std::is_same_v<T, Footprint>) {
                    root.add(e.footprint(v));
                } else if constexpr (std::is_same_v<T, Graphic>) {
                    root.add(e.graphic(v, "gr_"));
                } else if constexpr (std::is_same_v<T, Segment>) {
                    root.add(e.segment(v));
                } else if constexpr (std::is_same_v<T, TrackArc>) {
                    root.add(e.track_arc(v));
                } else if constexpr (std::is_same_v<T, Via>) {
                    root.add(e.via(v));
                } else if constexpr (std::is_same_v<T, Zone>) {
                    root.add(e.zone(v));
                } else if constexpr (std::is_same_v<T, Group>) {
                    root.add(Encoder::group(v));
                } else {
                    root.add(v);
                }
            },
            item);
    }
    if (e.error()) {
        return std::unexpected(*e.error());
    }
    return root;
}

} // namespace kicad::detail::pcb
