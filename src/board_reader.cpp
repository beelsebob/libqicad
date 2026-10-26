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
#include "detail/document_access.hpp"
#include "detail/image_resolution.hpp"
#include "detail/reader.hpp"
#include "detail/sexpr_bind.hpp"
#include "detail/unrecognized.hpp"
#include "kicad/board.hpp"

namespace kicad::detail::pcb {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;
    using namespace kicad::detail::sx;

    namespace {

        // --- shared forms --------------------------------------------------------------

        std::optional<board::NetRef> net_ref(Ctx& c, const List& l, const std::string& path) {
            if (c.version < board::versions::name_net_references && c.library && l.args.size() == 1 && l.args[0].is_atom() && !l.args[0].atom().quoted &&
                sexpr::is_integer(l.args[0].atom().value)) {
                // A code-only reference kept as such: a footprint file cannot resolve it.
                const auto code = integer(c, l.args[0], path);
                if (!code) {
                    return std::nullopt;
                }
                return board::NetRef{.name = {}, .code = code};
            }
            if (c.version < board::versions::name_net_references) {
                // The upgrade pass has replaced every valid legacy reference with a
                // quoted name, and reported any it could not resolve.
                if (l.args.size() != 1 || !l.args[0].is_atom() || !l.args[0].atom().quoted) {
                    return std::nullopt;
                }
            }
            if (!arity(c, l, path, 1, 1)) {
                return std::nullopt;
            }
            return board::NetRef{l.args[0].atom().value};
        }

        std::optional<board::Fill> fill(Ctx& c, const List& l, const std::string& path) {
            board::Fill f;
            std::size_t first = 0;
            if (!l.args.empty() && l.args[0].is_atom()) {
                f.type = keyword<board::FillType>(c, l.args[0], path,
                                                  {{"yes", board::FillType::Yes},
                                                   {"no", board::FillType::No},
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
        void text_members(Ctx& c, Members& m, board::TextAttributes& t) {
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
            // Text `locked` and `unlocked` never had a presence-only form.
            m.boolean("locked", t.locked, /*legacy=*/false);
            m.boolean("unlocked", t.unlocked, /*legacy=*/false);
        }

        /// `(zone_connect N)`: -1 inherited, 0 none, 1 thermal, 2 solid, 3
        /// through-hole-only thermal.  Another integer is refused (and kept
        /// verbatim in lenient mode).
        void zone_connection(Ctx& c, Members& m, std::optional<std::int64_t>& out) {
            m.on("zone_connect", [&c, &out](const List& l, const std::string& path) {
                const auto v = single_integer(c, l, path);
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
        void settle_spellings(Ctx& c, const List& l, const std::string& path, std::string_view legacy, std::string_view current,
                              const std::optional<T>& legacy_value, const std::optional<T>& current_value, std::optional<T>& out, bool agree) {
            if (!legacy_value || !current_value) {
                out = legacy_value ? legacy_value : current_value;
                return;
            }
            const bool legacy_later = *child_index(l, legacy) > *child_index(l, current);
            out = legacy_later ? legacy_value : current_value;
            if (!agree) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path, l.position),
                            std::string(legacy) + " is the legacy spelling of " + std::string(current) +
                                "; both are given with different values (the later one is used)");
            }
        }

        /// Older text records carry `hide` inside `effects`; current ones as a
        /// sibling.  Move it to the sibling member.  When both are given the later
        /// one in the file wins, and contradictory values are reported.
        void settle_effects_hide(Ctx& c, board::TextAttributes& t, const List& l, const std::string& path) {
            if (!t.effects) {
                return;
            }
            std::optional<std::size_t> sibling;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                if ((n.is_atom() && !n.atom().quoted && n.atom().value == "hide") || (n.is_list() && n.list().head == "hide")) {
                    sibling = i;
                }
            }
            const auto effects_index = child_index(l, "effects");
            Extra& extra = t.effects->extra;
            for (std::size_t i = 0; i < extra.size(); ++i) {
                const Node n = node_of(extra[i]);
                std::optional<bool> hide;
                if (n.is_atom() && !n.atom().quoted && n.atom().value == "hide") {
                    hide = true;
                } else if (n.is_list() && n.list().head == "hide") {
                    hide = boolean(c, n.list(), path + "/effects/hide", /*legacy=*/true);
                    if (!hide) {
                        continue;  // reported; kept verbatim
                    }
                } else {
                    continue;
                }
                if (!t.hide || !sibling) {
                    t.hide = hide;
                } else if (*t.hide != *hide) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(path, l.position),
                                "hide is given beside the text and inside effects with different values (the later one is "
                                "used)");
                    if (effects_index && *effects_index > *sibling) {
                        t.hide = hide;
                    }
                }
                extra.erase(extra.begin() + static_cast<std::ptrdiff_t>(i--));
            }
        }

        /// Binds `node` with `bind`; on failure (lenient mode) keeps it verbatim.
        template <class Item, class T, class F>
        void bind_item(Ctx& c, std::vector<Item>& items, const Node& node, F&& bind) {
            std::optional<T> value = bind();
            if (value) {
                items.emplace_back(std::move(*value));
            } else if (!c.pc.failed()) {
                items.push_back(kept_as<Item>(node));
            }
        }

        // --- graphics ------------------------------------------------------------------

        std::optional<board::GraphicShape> graphic_shape(std::string_view head, std::string_view prefix) {
            if (!head.starts_with(prefix)) {
                return std::nullopt;
            }
            const std::string_view kind = head.substr(prefix.size());
            if (kind == "line")
                return board::GraphicShape::Line;
            if (kind == "rect")
                return board::GraphicShape::Rect;
            if (kind == "circle")
                return board::GraphicShape::Circle;
            if (kind == "arc")
                return board::GraphicShape::Arc;
            if (kind == "poly")
                return board::GraphicShape::Poly;
            if (kind == "curve")
                return board::GraphicShape::Curve;
            if (kind == "ellipse")
                return board::GraphicShape::Ellipse;
            if (kind == "ellipse_arc")
                return board::GraphicShape::EllipseArc;
            return std::nullopt;
        }

        /// `primitive`: a custom pad's primitive, whose line width is a direct
        /// `(width W)` (held as the stroke's width) unless it has a stroke.
        std::optional<board::Graphic> graphic(Ctx& c, const List& l, const std::string& path, board::GraphicShape shape, bool primitive = false) {
            board::Graphic g;
            g.shape = shape;
            Members m(c, l, path);
            std::optional<double> width;
            if (primitive && !child_index(l, "stroke")) {
                m.number("width", width);
            }
            const auto point_member = [&](std::string name, std::optional<Point>& out) {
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
            m.on("start_shape", [&](const List& v, const std::string& at) {
                g.start_shape = line_ending(c, v, at);
                return g.start_shape.has_value();
            });
            m.on("end_shape", [&](const List& v, const std::string& at) {
                g.end_shape = line_ending(c, v, at);
                return g.end_shape.has_value();
            });
            m.on("net", [&](const List& n, const std::string& at) {
                g.net = net_ref(c, n, at);
                return g.net.has_value();
            });
            m.uuid(g.uuid);
            m.boolean("locked", g.locked, /*legacy=*/true);
            m.run(0, g.extra);
            if (width) {
                g.stroke = Stroke{.width = width, .type = {}, .color = {}, .extra = {}};
            }

            switch (shape) {
                case board::GraphicShape::Line:
                case board::GraphicShape::Rect:
                    m.require("start");
                    m.require("end");
                    break;
                case board::GraphicShape::Circle:
                    m.require("center");
                    m.require("end");
                    break;
                case board::GraphicShape::Arc:
                    m.require("start");
                    m.require("mid");
                    m.require("end");
                    break;
                case board::GraphicShape::Poly:
                    m.require("pts");
                    break;
                case board::GraphicShape::Curve:
                    m.require("pts");
                    if (g.pts && std::ranges::count_if(*g.pts, [](const PathElement& e) { return std::holds_alternative<Point>(e); }) != 4) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position),
                                    "a curve's pts must hold exactly four xy points (start, two controls, end)");
                        m.invalidate();
                    }
                    break;
                case board::GraphicShape::EllipseArc:
                    m.require("start_angle");
                    m.require("end_angle");
                    [[fallthrough]];
                case board::GraphicShape::Ellipse:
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

        std::optional<board::Drill> drill(Ctx& c, const List& l, const std::string& path) {
            board::Drill d;
            std::size_t first = 0;
            // Leading values: DIAMETER, or oval WIDTH HEIGHT.
            if (!l.args.empty() && l.args[0].is_atom() && !l.args[0].atom().quoted && l.args[0].atom().value == "oval") {
                d.oval = true;
                if (l.args.size() < 3 || !l.args[1].is_atom() || !l.args[2].is_atom()) {
                    c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "(drill oval ...) requires a width and a height");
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

        std::optional<board::ChamferCorners> chamfer(Ctx& c, const List& l, const std::string& path) {
            if (!arity(c, l, path, 0, l.args.size())) {
                return std::nullopt;
            }
            board::ChamferCorners corners;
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
                                "\"" + v +
                                    "\" is not a chamfer corner (expected top_left, top_right, bottom_left or "
                                    "bottom_right)");
                    return std::nullopt;
                }
            }
            return corners;
        }

        /// `(backdrill (size D) (layers START END))` / `(tertiary_drill ...)`.
        std::optional<board::LayerSpanDrill> layer_span_drill(Ctx& c, const List& l, const std::string& path) {
            board::LayerSpanDrill d;
            Members m(c, l, path);
            m.number("size", d.size);
            m.on("layers", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 2, 2)) {
                    return false;
                }
                d.start_layer = v.args[0].atom().value;
                d.end_layer = v.args[1].atom().value;
                return true;
            });
            m.run(0, d.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return d;
        }

        /// `(front_post_machining KIND [(size L)] [(depth L)] [(angle A)])`.
        std::optional<board::PostMachining> post_machining(Ctx& c, const List& l, const std::string& path) {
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
            m.number("angle", p.angle);
            m.run(1, p.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        std::optional<board::PadShape> pad_shape(Ctx& c, const Node& n, const std::string& path) {
            return keyword<board::PadShape>(c, n, path,
                                            {{"circle", board::PadShape::Circle},
                                             {"rect", board::PadShape::Rect},
                                             {"oval", board::PadShape::Oval},
                                             {"trapezoid", board::PadShape::Trapezoid},
                                             {"roundrect", board::PadShape::RoundRect},
                                             {"custom", board::PadShape::Custom}});
        }

        /// `(primitives (gr_SHAPE ...) ...)`: the graphics of a custom pad.
        std::optional<std::vector<board::PadPrimitive>> pad_primitives(Ctx& c, const List& l, const std::string& path) {
            std::vector<board::PadPrimitive> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return std::nullopt;
                }
                const auto shape = n.is_list() ? graphic_shape(n.list().head, "gr_") : std::nullopt;
                if (!shape) {
                    out.push_back(kept_as<board::PadPrimitive>(n));  // comments and other records, kept
                    continue;
                }
                const std::string at = path + "/" + n.list().head + "[" + std::to_string(index++) + "]";
                bind_item<board::PadPrimitive, board::Graphic>(c, out, n, [&] { return graphic(c, n.list(), at, *shape, /*primitive=*/true); });
            }
            return out;
        }

        /// `(layer NAME MEMBER...)` in a padstack.
        std::optional<board::PadstackLayer> padstack_layer(Ctx& c, const List& l, const std::string& path) {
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
                p.shape = pad_shape(c, v.args[0], at);
                return p.shape.has_value();
            });
            m.on("size", [&](const List& v, const std::string& at) {
                const auto size = point(c, v, at);
                if (size) {
                    p.size = Size{size->x, size->y};
                }
                return size.has_value();
            });
            m.on("offset", [&](const List& v, const std::string& at) {
                p.offset = point(c, v, at);
                return p.offset.has_value();
            });
            m.on("rect_delta", [&](const List& v, const std::string& at) {
                p.rect_delta = point(c, v, at);
                return p.rect_delta.has_value();
            });
            m.number("roundrect_rratio", p.roundrect_rratio);
            m.number("chamfer_ratio", p.chamfer_ratio);
            m.on("chamfer", [&](const List& v, const std::string& at) {
                p.chamfer = chamfer(c, v, at);
                return p.chamfer.has_value();
            });
            m.number("thermal_bridge_width", p.thermal_bridge_width);
            m.number("thermal_bridge_angle", p.thermal_bridge_angle);
            m.number("thermal_gap", p.thermal_gap);
            zone_connection(c, m, p.zone_connect);
            m.number("clearance", p.clearance);
            m.on("primitives", [&](const List& v, const std::string& at) {
                p.primitives = pad_primitives(c, v, at);
                return p.primitives.has_value();
            });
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
                    auto layer = padstack_layer(c, v, at);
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

        std::optional<board::Pad> pad(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a pad number") || !positional(c, l, path, 1, "a pad type") || !positional(c, l, path, 2, "a pad shape")) {
                return std::nullopt;
            }
            board::Pad p;
            p.number = l.args[0].atom().value;
            const auto type = keyword<board::PadType>(c, l.args[1], path,
                                                      {{"thru_hole", board::PadType::ThruHole},
                                                       {"smd", board::PadType::Smd},
                                                       {"connect", board::PadType::Connect},
                                                       {"np_thru_hole", board::PadType::NpThruHole}});
            const auto shape = pad_shape(c, l.args[2], path);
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
            m.on("rect_delta", [&](const List& v, const std::string& at) {
                p.rect_delta = point(c, v, at);
                return p.rect_delta.has_value();
            });
            m.number("die_length", p.die_length);
            // A length before die_delay_time, a time from it.
            m.number("die_delay", c.version < board::versions::die_delay_time ? p.legacy_die_delay_length : p.die_delay);
            m.number("clearance", p.clearance);
            m.number("solder_mask_margin", p.solder_mask_margin);
            m.number("solder_paste_margin", p.solder_paste_margin);
            m.number("solder_paste_margin_ratio", p.solder_paste_margin_ratio);
            zone_connection(c, m, p.zone_connect);
            m.strings("zone_layer_connections", p.zone_layer_connections);
            std::optional<double> bridge_width;
            std::optional<double> legacy_width;
            m.number("thermal_bridge_width", bridge_width);
            m.number("thermal_width", legacy_width);  // legacy spelling of the same setting
            m.number("thermal_bridge_angle", p.thermal_bridge_angle);
            m.number("thermal_gap", p.thermal_gap);
            m.boolean("remove_unused_layers", p.remove_unused_layers, /*legacy=*/true);
            m.boolean("keep_end_layers", p.keep_end_layers, /*legacy=*/true);
            const auto drill_span = [&](std::string name, std::optional<board::LayerSpanDrill>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = layer_span_drill(c, v, at);
                    return out.has_value();
                });
            };
            drill_span("backdrill", p.backdrill);
            drill_span("tertiary_drill", p.tertiary_drill);
            const auto machining = [&](std::string name, std::optional<board::PostMachining>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = post_machining(c, v, at);
                    return out.has_value();
                });
            };
            machining("front_post_machining", p.front_post_machining);
            machining("back_post_machining", p.back_post_machining);
            m.boolean("locked", p.locked, /*legacy=*/true);
            m.uuid(p.uuid);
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
            custom_properties(c, m, p.custom_properties);
            m.on("sim_electrical_type", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                p.sim_electrical_type = keyword<board::PadSimulationType>(
                    c, v.args[0], at, {{"source", board::PadSimulationType::Source}, {"sink", board::PadSimulationType::Sink}});
                return p.sim_electrical_type.has_value();
            });
            m.on("primitives", [&](const List& v, const std::string& at) {
                p.primitives = pad_primitives(c, v, at);
                return p.primitives.has_value();
            });
            m.on("padstack", [&](const List& v, const std::string& at) {
                p.padstack = padstack(c, v, at);
                return p.padstack.has_value();
            });
            m.run(3, p.extra);
            if (m.valid()) {
                settle_spellings(c, l, path, "thermal_width", "thermal_bridge_width", legacy_width, bridge_width, p.thermal_bridge_width,
                                 legacy_width == bridge_width);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        // --- zones ---------------------------------------------------------------------

        std::optional<board::ZoneConnectPads> connect_pads(Ctx& c, const List& l, const std::string& path) {
            board::ZoneConnectPads cp;
            std::size_t first = 0;
            if (!l.args.empty() && l.args[0].is_atom()) {
                cp.mode = keyword<board::PadConnection>(
                    c, l.args[0], path,
                    {{"yes", board::PadConnection::Yes}, {"no", board::PadConnection::No}, {"thru_hole_only", board::PadConnection::ThruHoleOnly}});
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

        std::optional<board::ZoneFill> zone_fill(Ctx& c, const List& l, const std::string& path) {
            board::ZoneFill f;
            Members m(c, l, path);
            m.on_atom("yes", [&f] { f.filled = true; });
            m.on_atom("no", [&f] { f.filled = false; });
            m.on("mode", [&](const List& mode, const std::string& at) {
                if (!arity(c, mode, at, 1, 1)) {
                    return false;
                }
                if (!mode.args[0].atom().quoted && mode.args[0].atom().value == "thieving" && c.version < board::versions::copper_thieving) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, mode.position),
                                "thieving fill begins at format " + std::to_string(board::versions::copper_thieving) + "; this content is of format " +
                                    std::to_string(c.version));
                    return false;
                }
                f.mode = keyword<board::ZoneFillMode>(c, mode.args[0], at,
                                                      {{"segment", board::ZoneFillMode::Segment},
                                                       {"polygon", board::ZoneFillMode::Polygon},
                                                       {"hatch", board::ZoneFillMode::Hatch},
                                                       {"thieving", board::ZoneFillMode::Thieving}});
                return f.mode.has_value();
            });
            m.run(0, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        std::optional<board::ZoneKeepout> keepout(Ctx& c, const List& l, const std::string& path) {
            board::ZoneKeepout k;
            Members m(c, l, path);
            const auto rule = [&](std::string name, std::optional<board::KeepoutRule>& out) {
                m.on(std::move(name), [&c, &out](const List& r, const std::string& at) {
                    if (!arity(c, r, at, 1, 1)) {
                        return false;
                    }
                    out = keyword<board::KeepoutRule>(c, r.args[0], at,
                                                      {{"allowed", board::KeepoutRule::Allowed}, {"not_allowed", board::KeepoutRule::NotAllowed}});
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

        std::optional<board::ZonePolygon> zone_polygon(Ctx& c, const List& l, const std::string& path) {
            board::ZonePolygon poly;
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

        std::optional<board::FilledPolygon> filled_polygon(Ctx& c, const List& l, const std::string& path) {
            board::FilledPolygon poly;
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

        std::optional<board::Zone> zone(Ctx& c, const List& l, const std::string& path) {
            board::Zone z;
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
                const auto style = keyword<board::HatchStyle>(
                    c, h.args[0], at, {{"none", board::HatchStyle::None}, {"edge", board::HatchStyle::Edge}, {"full", board::HatchStyle::Full}});
                const auto pitch = number(c, h.args[1], at);
                if (!style || !pitch) {
                    return false;
                }
                z.hatch = board::ZoneHatch{*style, *pitch};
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
            m.boolean("locked", z.locked, /*legacy=*/false);  // never presence-only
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
            if (m.valid() && z.layers &&
                std::ranges::count_if(l.args, [](const Node& n) { return n.is_list() && (n.list().head == "layer" || n.list().head == "layers"); }) > 1) {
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

        std::optional<board::Segment> segment(Ctx& c, const List& l, const std::string& path) {
            board::Segment s;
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

        std::optional<board::TrackArc> track_arc(Ctx& c, const List& l, const std::string& path) {
            board::TrackArc a;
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

        std::optional<board::Via> via(Ctx& c, const List& l, const std::string& path) {
            board::Via v;
            Members m(c, l, path);
            int type_atoms = 0;
            const auto type_atom = [&](std::string name, board::ViaType type) {
                m.on_atom(std::move(name), [&v, &type_atoms, type] {
                    v.type = type;
                    ++type_atoms;
                });
            };
            type_atom("blind", board::ViaType::Blind);
            type_atom("buried", board::ViaType::Buried);
            type_atom("micro", board::ViaType::Micro);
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
                v.layers = board::ViaLayers{a.args[0].atom().value, a.args[1].atom().value};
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

        std::optional<board::FootprintTransform> transform(Ctx& c, const List& l, const std::string& path) {
            board::FootprintTransform t;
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
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// `(HEAD (CHILD VALUE) ...)`: the values of single-string child lists,
        /// e.g. `(component_classes (class NAME) ...)` and `(stackup (layer NAME) ...)`.
        std::optional<StringList> named_values(Ctx& c, const List& l, const std::string& path, const std::string& child) {
            StringList out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + child + "[" + std::to_string(i) + "]";
                if (!n.is_list() || n.list().head != child) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()),
                                "(" + l.head + " ...) contains (" + child + " ...) entries, found " + describe(n));
                    return std::nullopt;
                }
                auto v = single_string(c, n.list(), at);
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
        std::optional<std::vector<StringList>> jumper_pad_groups(Ctx& c, const List& l, const std::string& path) {
            std::vector<StringList> out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + std::to_string(i);
                if (!n.is_list()) {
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
                    if (!quoted && sexpr::is_number(value)) {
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

        std::optional<board::FootprintUnit> footprint_unit(Ctx& c, const List& l, const std::string& path) {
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

        std::optional<std::vector<board::FootprintUnit>> footprint_units(Ctx& c, const List& l, const std::string& path) {
            std::vector<board::FootprintUnit> out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/unit[" + std::to_string(i) + "]";
                if (!n.is_list() || n.list().head != "unit") {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()), "(units ...) contains (unit ...) entries, found " + describe(n));
                    return std::nullopt;
                }
                auto u = footprint_unit(c, n.list(), at);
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
            if (!sexpr::is_number(text)) {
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
        Decimal inches_to_mm(const Decimal& inches) {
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
        double to_double(const Decimal& d) {
            if (d.digits.empty()) {
                return 0.0;
            }
            const std::string text = d.digits + "e" + std::to_string(d.exponent);
            double value = 0.0;
            std::from_chars(text.data(), text.data() + text.size(), value);
            return d.negative ? -value : value;
        }

        /// `(point (at X Y) [(size L)] [(layer L)] [(uuid U)] ...)`
        std::optional<board::ReferencePoint> reference_point(Ctx& c, const List& l, const std::string& path) {
            board::ReferencePoint p;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) {
                const auto pt = point(c, v, at);
                if (pt) {
                    p.at = *pt;
                }
                return pt.has_value();
            });
            m.number("size", p.size);
            m.string("layer", p.layer);
            m.uuid(p.uuid);
            custom_properties(c, m, p.custom_properties);
            m.run(0, p.extra);
            m.require("at");
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        /// `(NAME (xyz X Y Z))` inside a model.
        std::optional<board::Vector3> model_vector(Ctx& c, const List& l, const std::string& path) {
            if (l.args.size() != 1 || !l.args[0].is_list() || l.args[0].list().head != "xyz") {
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
            return board::Vector3{*x, *y, *z};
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
            const auto vector = [&](std::string name, std::optional<board::Vector3>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = model_vector(c, v, at);
                    return out.has_value();
                });
            };
            vector("offset", model.offset);
            vector("scale", model.scale);
            vector("rotate", model.rotate);
            // Legacy offset, in inches.
            std::optional<board::Vector3> legacy_offset;
            vector("at", legacy_offset);
            m.run(1, model.extra);
            if (m.valid() && legacy_offset) {
                // Converted and compared as exact decimals: inches times 25.4.
                const auto xyz = [&l](std::string_view head) {
                    return l.args[*child_index(l, head)].list().args[0].list().args;
                };
                std::array<Decimal, 3> mm;
                for (std::size_t i = 0; i < 3; ++i) {
                    mm[i] = inches_to_mm(*decimal(xyz("at")[i].atom().value));
                }
                const std::optional<board::Vector3> legacy_mm = board::Vector3{to_double(mm[0]), to_double(mm[1]), to_double(mm[2])};
                bool agree = false;
                if (model.offset) {
                    const auto offset = xyz("offset");
                    agree = *decimal(offset[0].atom().value) == mm[0] && *decimal(offset[1].atom().value) == mm[1] && *decimal(offset[2].atom().value) == mm[2];
                }
                settle_spellings(c, l, path, "at", "offset", legacy_mm, model.offset, model.offset, agree);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return model;
        }

        /// A typed 3D body, `(model (type extruded) MEMBER...)`.  A body of another
        /// type is not bound (std::nullopt without a report), so it is kept.
        std::optional<board::ExtrudedBody> extruded_body(Ctx& c, const List& l, const std::string& path) {
            const List& type = l.args[0].list();
            if (type.args.size() != 1 || !type.args[0].is_atom() || type.args[0].atom().value != "extruded") {
                return std::nullopt;
            }
            board::ExtrudedBody b;
            Members m(c, l, path);
            m.on("type", [](const List&, const std::string&) { return true; });  // checked above
            m.boolean("hide", b.hide, /*legacy=*/true);
            m.number("overall_height", b.overall_height);
            m.number("body_pcb_gap", b.body_pcb_gap);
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
                if (v.args.size() == 1 && v.args[0].is_atom() && !v.args[0].atom().quoted && v.args[0].atom().value == "unspecified") {
                    b.color = board::BodyColor{};
                    return true;
                }
                const auto rgba = color(c, v, at);
                if (rgba) {
                    b.color = board::BodyColor{rgba};
                }
                return rgba.has_value();
            });
            const auto vector = [&](std::string name, std::optional<board::Vector3>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    out = model_vector(c, v, at);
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
        void layer_with_knockout(Ctx& c, Members& m, std::optional<std::string>& layer, bool& knockout) {
            m.on("layer", [&c, &layer, &knockout](const List& v, const std::string& at) {
                if (v.args.size() == 2 && v.args[1].is_atom() && !v.args[1].atom().quoted && v.args[1].atom().value == "knockout") {
                    layer = string(c, v.args[0], at);
                    knockout = true;
                } else {
                    layer = single_string(c, v, at);
                }
                return layer.has_value();
            });
        }

        void effects_member(Ctx& c, Members& m, std::optional<Effects>& out) {
            m.on("effects", [&c, &out](const List& v, const std::string& at) {
                out = effects(c, v, at);
                return out.has_value();
            });
        }

        void point_member(Ctx& c, Members& m, std::string name, std::optional<Point>& out) {
            m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                out = point(c, v, at);
                return out.has_value();
            });
        }

        /// `(gr_text TEXT MEMBER...)`
        std::optional<board::Text> board_text(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            board::Text t;
            t.text = l.args[0].atom().value;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) {
                t.at = placement(c, v, at);
                return t.at.has_value();
            });
            layer_with_knockout(c, m, t.layer, t.knockout);
            m.uuid(t.uuid);
            m.boolean("locked", t.locked, /*legacy=*/true);
            effects_member(c, m, t.effects);
            m.run(1, t.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// The geometry members text boxes and table cells share.
        template <class T>
        void box_geometry(Ctx& c, Members& m, T& b) {
            point_member(c, m, "start", b.start);
            point_member(c, m, "end", b.end);
            m.on("pts", [&c, &b](const List& v, const std::string& at) {
                b.pts = pts(c, v, at);
                return b.pts.has_value();
            });
            m.number("angle", b.angle);
            m.on("margins", [&c, &b](const List& v, const std::string& at) {
                b.margins = margins(c, v, at);
                return b.margins.has_value();
            });
        }

        /// `(gr_text_box TEXT MEMBER...)` and `(fp_text_box TEXT MEMBER...)`
        std::optional<board::TextBox> text_box(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            board::TextBox b;
            b.text = l.args[0].atom().value;
            Members m(c, l, path);
            box_geometry(c, m, b);
            layer_with_knockout(c, m, b.layer, b.knockout);
            m.uuid(b.uuid);
            m.boolean("locked", b.locked, /*legacy=*/true);
            effects_member(c, m, b.effects);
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

        std::optional<board::TableCell> table_cell(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            board::TableCell cell;
            cell.text = l.args[0].atom().value;
            Members m(c, l, path);
            box_geometry(c, m, cell);
            m.on("span", [&](const List& v, const std::string& at) {
                cell.span = cell_span(c, v, at);
                return cell.span.has_value();
            });
            m.string("layer", cell.layer);
            m.uuid(cell.uuid);
            effects_member(c, m, cell.effects);
            m.boolean("knockout", cell.knockout, /*legacy=*/false);
            m.run(1, cell.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return cell;
        }

        std::optional<board::Table> table(Ctx& c, const List& l, const std::string& path) {
            board::Table t;
            Members m(c, l, path);
            m.integer("column_count", t.column_count);
            m.boolean("locked", t.locked, /*legacy=*/false);
            m.string("layer", t.layer);
            m.on("border", [&](const List& v, const std::string& at) {
                t.border = table_border(c, v, at);
                return t.border.has_value();
            });
            m.on("separators", [&](const List& v, const std::string& at) {
                t.separators = table_separators(c, v, at);
                return t.separators.has_value();
            });
            m.on("column_widths", [&](const List& v, const std::string& at) {
                t.column_widths = numbers(c, v, at);
                return t.column_widths.has_value();
            });
            m.on("row_heights", [&](const List& v, const std::string& at) {
                t.row_heights = numbers(c, v, at);
                return t.row_heights.has_value();
            });
            m.on("cells", [&](const List& v, const std::string& at) {
                std::size_t index = 0;
                for (const auto& n : v.args) {
                    if (!n.is_list() || n.list().head != "table_cell") {
                        c.pc.report(ErrorCode::InvalidValue, where(at, n.position()), "(cells ...) contains table_cell records, found " + describe(n));
                        return false;
                    }
                    auto cell = table_cell(c, n.list(), at + "/table_cell[" + std::to_string(index++) + "]");
                    if (!cell) {
                        return false;
                    }
                    t.cells.push_back(std::move(*cell));
                }
                return true;
            });
            m.uuid(t.uuid);
            m.run(0, t.extra);
            m.require("cells");
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// `(data [|] CHUNK... [|])`: base64 chunks, optionally between `|` atoms.
        bool image_data(Ctx& c, const List& l, const std::string& path, board::Image& out) {
            std::vector<std::string> tokens;
            for (const auto& a : l.args) {
                if (!a.is_atom()) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "image data is base64 text, found " + describe(a));
                    return false;
                }
                tokens.push_back(a.atom().value);
            }
            out.data_delimited = tokens.size() >= 2 && tokens.front() == "|" && tokens.back() == "|";
            if (out.data_delimited) {
                tokens.erase(tokens.begin());
                tokens.pop_back();
            }
            for (const auto& t : tokens) {
                if (!is_base64(t)) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "image data chunk \"" + t + "\" is not base64");
                    return false;
                }
            }
            out.data = std::move(tokens);
            return true;
        }

        std::optional<board::Image> image(Ctx& c, const List& l, const std::string& path) {
            board::Image img;
            Members m(c, l, path);
            point_member(c, m, "at", img.at);
            m.string("layer", img.layer);
            m.number("scale", img.scale);
            m.boolean("locked", img.locked, /*legacy=*/true);
            m.on("data", [&](const List& v, const std::string& at) { return image_data(c, v, at, img); });
            m.uuid(img.uuid);
            custom_properties(c, m, img.custom_properties);
            m.run(0, img.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return img;
        }

        std::optional<board::DimensionFormat> dimension_format(Ctx& c, const List& l, const std::string& path) {
            board::DimensionFormat f;
            Members m(c, l, path);
            m.string("prefix", f.prefix);
            m.string("suffix", f.suffix);
            m.integer("units", f.units);
            m.integer("units_format", f.units_format);
            m.integer("precision", f.precision);
            m.string("override_value", f.override_value);
            m.boolean("suppress_zeroes", f.suppress_zeroes, /*legacy=*/true);
            m.run(0, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        std::optional<board::DimensionStyle> dimension_style(Ctx& c, const List& l, const std::string& path) {
            board::DimensionStyle s;
            Members m(c, l, path);
            m.number("thickness", s.thickness);
            m.number("arrow_length", s.arrow_length);
            m.integer("text_position_mode", s.text_position_mode);
            m.on("arrow_direction", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                s.arrow_direction =
                    keyword<board::ArrowDirection>(c, v.args[0], at, {{"inward", board::ArrowDirection::Inward}, {"outward", board::ArrowDirection::Outward}});
                return s.arrow_direction.has_value();
            });
            m.number("extension_height", s.extension_height);
            m.integer("text_frame", s.text_frame);
            m.number("extension_offset", s.extension_offset);
            m.boolean("keep_text_aligned", s.keep_text_aligned, /*legacy=*/true);
            m.run(0, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        /// `(dimension (type TYPE) MEMBER...)`.  The format before typed dimensions,
        /// with the measured value as a positional argument, is not bound
        /// (std::nullopt without a report), so it is kept.
        std::optional<board::Dimension> dimension(Ctx& c, const List& l, const std::string& path) {
            if (!l.args.empty() && l.args[0].is_atom()) {
                return std::nullopt;
            }
            board::Dimension d;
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
            m.on("pts", [&](const List& v, const std::string& at) {
                d.pts = pts(c, v, at);
                return d.pts.has_value();
            });
            m.number("height", d.height);
            m.integer("orientation", d.orientation);
            m.number("leader_length", d.leader_length);
            m.on("gr_text", [&](const List& v, const std::string& at) {
                d.text = board_text(c, v, at);
                return d.text.has_value();
            });
            m.on("format", [&](const List& v, const std::string& at) {
                d.format = dimension_format(c, v, at);
                return d.format.has_value();
            });
            m.on("style", [&](const List& v, const std::string& at) {
                d.style = dimension_style(c, v, at);
                return d.style.has_value();
            });
            m.run(0, d.extra);
            m.require("type");
            if (!m.valid()) {
                return std::nullopt;
            }
            return d;
        }

        std::optional<board::Target> target(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a target shape")) {
                return std::nullopt;
            }
            const auto shape = keyword<board::TargetShape>(c, l.args[0], path, {{"plus", board::TargetShape::Plus}, {"x", board::TargetShape::X}});
            if (!shape) {
                return std::nullopt;
            }
            board::Target t;
            t.shape = *shape;
            Members m(c, l, path);
            point_member(c, m, "at", t.at);
            m.number("size", t.size);
            m.number("width", t.width);
            m.string("layer", t.layer);
            m.boolean("locked", t.locked, /*legacy=*/true);
            m.uuid(t.uuid);
            m.run(1, t.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        std::optional<board::Generated> generated(Ctx& c, const List& l, const std::string& path) {
            board::Generated g;
            std::optional<std::string> type;
            Members m(c, l, path);
            m.uuid(g.uuid);
            m.string("type", type);
            m.string("name", g.name);
            m.string("layer", g.layer);
            m.boolean("locked", g.locked, /*legacy=*/false);
            m.on("members", [&](const List& v, const std::string& at) {
                auto members = uuid_list(c, v, at);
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

        std::optional<VariantField> variant_field(Ctx& c, const List& l, const std::string& path) {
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

        std::optional<board::FootprintVariant> footprint_variant(Ctx& c, const List& l, const std::string& path) {
            board::FootprintVariant v;
            std::optional<std::string> name;
            Members m(c, l, path);
            m.string("name", name);
            m.boolean("dnp", v.dnp, /*legacy=*/false);
            m.boolean("exclude_from_bom", v.exclude_from_bom, /*legacy=*/false);
            m.boolean("exclude_from_pos_files", v.exclude_from_pos_files, /*legacy=*/false);
            m.on(
                "field",
                [&](const List& f, const std::string& at) {
                    auto field = variant_field(c, f, at);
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
        std::optional<StringList> footprint_attributes(Ctx& c, const List& l, const std::string& path) {
            auto atoms = string_list(c, l, path);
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

        std::optional<board::FootprintText> footprint_text(Ctx& c, const List& l, const std::string& path) {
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
            t.text = l.args[1].atom().value;
            Members m(c, l, path);
            text_members(c, m, t.attributes);
            m.run(2, t.extra);
            settle_effects_hide(c, t.attributes, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        std::optional<board::FootprintProperty> footprint_property(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a property name") || !positional(c, l, path, 1, "a property value")) {
                return std::nullopt;
            }
            board::FootprintProperty p;
            p.name = l.args[0].atom().value;
            p.value = l.args[1].atom().value;
            Members m(c, l, path);
            text_members(c, m, p.attributes);
            m.run(2, p.extra);
            settle_effects_hide(c, p.attributes, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        /// A `footprint` record: the definition, and the members that place it on
        /// a board.
        std::optional<board::FootprintInstance> footprint(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a library identifier")) {
                return std::nullopt;
            }
            board::FootprintInstance instance;
            Footprint& f = instance.footprint;
            f.lib_id() = l.args[0].atom().value;

            // Member forms of the footprint itself.
            Members m(c, l, path);
            m.integer("version", f.version());
            m.string("generator", f.generator());
            m.string("generator_version", f.generator_version());
            m.string("layer", instance.layer);
            m.uuid(instance.uuid);
            m.on("at", [&](const List& v, const std::string& at) {
                // Older boards have their `at` placement converted by the upgrade
                // pass, so one reaching here is in a current-format board.
                c.pc.report(ErrorCode::InvalidValue, where(at, v.position),
                            "(at ...) is the footprint placement used before format " + std::to_string(board::versions::footprint_transform) +
                                "; current boards use (transform ...)");
                return false;
            });
            m.on("transform", [&](const List& v, const std::string& at) {
                instance.transform = transform(c, v, at);
                return instance.transform.has_value();
            });
            m.boolean("locked", instance.locked, /*legacy=*/true);
            m.boolean("placed", instance.placed, /*legacy=*/true);
            m.string("descr", f.descr());
            m.string("tags", f.tags());
            m.string("path", instance.path);
            m.string("sheetname", instance.sheetname);
            m.string("sheetfile", instance.sheetfile);
            m.on("attr", [&](const List& v, const std::string& at) {
                f.attributes() = footprint_attributes(c, v, at);
                return f.attributes().has_value();
            });
            m.strings("private_layers", f.private_layers());
            m.number("height", f.height());
            m.strings("net_tie_pad_groups", f.net_tie_pad_groups());
            m.boolean("duplicate_pad_numbers_are_jumpers", f.duplicate_pad_numbers_are_jumpers(), /*legacy=*/false);
            m.on("jumper_pad_groups", [&](const List& v, const std::string& at) {
                f.jumper_pad_groups() = jumper_pad_groups(c, v, at);
                return f.jumper_pad_groups().has_value();
            });
            m.number("solder_mask_margin", f.solder_mask_margin());
            m.number("solder_paste_margin", f.solder_paste_margin());
            m.number("solder_paste_margin_ratio", f.solder_paste_margin_ratio());
            m.number("clearance", f.clearance());
            zone_connection(c, m, f.zone_connect());
            m.on("component_classes", [&](const List& v, const std::string& at) {
                f.component_classes() = named_values(c, v, at, "class");
                return f.component_classes().has_value();
            });
            m.boolean("embedded_fonts", f.embedded_fonts(), /*legacy=*/false);
            m.on("stackup", [&](const List& v, const std::string& at) {
                f.stackup() = named_values(c, v, at, "layer");
                return f.stackup().has_value();
            });
            m.on("units", [&](const List& v, const std::string& at) {
                f.units() = footprint_units(c, v, at);
                return f.units().has_value();
            });
            custom_properties(c, m, f.custom_properties());

            // Children: typed where possible, everything else kept in place.
            m.on(
                "property",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, board::FootprintProperty>(c, f.items(), Node(v), [&] { return footprint_property(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "fp_text",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, board::FootprintText>(c, f.items(), Node(v), [&] { return footprint_text(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "pad",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, board::Pad>(c, f.items(), Node(v), [&] { return pad(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "zone",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, board::Zone>(c, f.items(), Node(v), [&] { return zone(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "group",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, Group>(c, f.items(), Node(v), [&] { return group(c, v, at, /*presence_locked=*/false); });
                    return true;
                },
                true);
            m.on(
                "model",
                [&](const List& v, const std::string& at) {
                    if (!v.args.empty() && v.args[0].is_list() && v.args[0].list().head == "type") {
                        // A typed 3D body: `extruded` is typed; a type not yet known
                        // is kept as it is.  Neither is a path model.
                        bind_item<board::FootprintItem, board::ExtrudedBody>(c, f.items(), Node(v), [&] { return extruded_body(c, v, at); });
                        return true;
                    }
                    bind_item<board::FootprintItem, board::Model3D>(c, f.items(), Node(v), [&] { return model(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "point",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, board::ReferencePoint>(c, f.items(), Node(v), [&] { return reference_point(c, v, at); });
                    return true;
                },
                true);
            m.on(
                "variant",
                [&](const List& v, const std::string& at) {
                    bind_item<board::FootprintItem, board::FootprintVariant>(c, f.items(), Node(v), [&] { return footprint_variant(c, v, at); });
                    return true;
                },
                true);
            const auto child = [&](std::string head, auto bind) {
                using T = typename std::invoke_result_t<decltype(bind), const List&, const std::string&>::value_type;
                m.on(
                    std::move(head),
                    [&c, &f, bind](const List& v, const std::string& at) {
                        bind_item<board::FootprintItem, T>(c, f.items(), Node(v), [&] { return bind(v, at); });
                        return true;
                    },
                    true);
            };
            child("fp_text_box", [&c](const List& v, const std::string& at) { return text_box(c, v, at); });
            child("table", [&c](const List& v, const std::string& at) { return table(c, v, at); });
            child("image", [&c](const List& v, const std::string& at) { return image(c, v, at); });
            child("dimension", [&c](const List& v, const std::string& at) { return dimension(c, v, at); });
            m.on("embedded_files", [&](const List& v, const std::string& at) {
                f.embedded_files() = embedded_files(c, v, at);
                return f.embedded_files().has_value();
            });
            static constexpr std::array<std::string_view, 8> kinds = {"line", "rect", "circle", "arc", "poly", "curve", "ellipse", "ellipse_arc"};
            for (const std::string_view kind : kinds) {
                const std::string head = "fp_" + std::string(kind);
                m.on(
                    head,
                    [&c, &f, head](const List& v, const std::string& at) {
                        const auto shape = graphic_shape(head, "fp_");
                        bind_item<board::FootprintItem, board::Graphic>(c, f.items(), Node(v), [&] { return graphic(c, v, at, *shape); });
                        return true;
                    },
                    true);
            }
            // Children no handler claims are kept verbatim at their position.
            m.run(1, [&f](const Node& node) { f.items().push_back(kept_as<board::FootprintItem>(node)); });
            if (!m.valid()) {
                return std::nullopt;
            }
            return instance;
        }

        // --- header forms --------------------------------------------------------------

        /// The members of one stackup section; `first` also accepts the layer's
        /// `type`.
        bool stackup_section(Ctx& c, const List& section, const std::string& path, board::StackupSublayer& out, std::optional<std::string>* type) {
            Members m(c, section, path);
            if (type != nullptr) {
                m.string("type", *type);
            }
            m.string("color", out.color);
            m.on("thickness", [&](const List& v, const std::string& at) {
                if (v.args.size() == 2 && v.args[1].is_atom() && !v.args[1].atom().quoted && v.args[1].atom().value == "locked") {
                    out.thickness = number(c, v.args[0], at);
                    out.thickness_locked = true;
                } else {
                    out.thickness = single_number(c, v, at);
                }
                return out.thickness.has_value();
            });
            m.string("material", out.material);
            m.number("epsilon_r", out.epsilon_r);
            m.number("loss_tangent", out.loss_tangent);
            m.number("spec_frequency", out.spec_frequency);
            m.on("dielectric_model", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                out.dielectric_model = keyword<board::DielectricModel>(
                    c, v.args[0], at, {{"constant", board::DielectricModel::Constant}, {"djordjevic_sarkar", board::DielectricModel::DjordjevicSarkar}});
                return out.dielectric_model.has_value();
            });
            m.run(0, out.extra);
            return m.valid();
        }

        /// `(layer NAME (type TYPE) MEMBER... [addsublayer MEMBER...]...)`
        std::optional<board::StackupLayer> stackup_layer(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a layer name")) {
                return std::nullopt;
            }
            board::StackupLayer layer;
            layer.name = l.args[0].atom().value;
            // Split the members into sections at each bare `addsublayer`.
            std::vector<List> sections(1, List(l.head));
            for (std::size_t i = 1; i < l.args.size(); ++i) {
                const Node& a = l.args[i];
                if (a.is_atom() && !a.atom().quoted && a.atom().value == "addsublayer") {
                    sections.emplace_back(l.head);
                    sections.back().position = a.position();
                    continue;
                }
                sections.back().args.push_back(a);
            }
            sections.front().position = l.position;
            bool ok = stackup_section(c, sections.front(), path, layer.properties, &layer.type);
            for (std::size_t i = 1; i < sections.size(); ++i) {
                board::StackupSublayer sub;
                ok = stackup_section(c, sections[i], path + "/addsublayer[" + std::to_string(i - 1) + "]", sub, nullptr) && ok;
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
                    auto layer = stackup_layer(c, v, at);
                    if (layer) {
                        s.layers.push_back(std::move(*layer));
                    }
                    return layer.has_value();
                },
                /*repeatable=*/true);
            m.string("copper_finish", s.copper_finish);
            m.boolean("dielectric_constraints", s.dielectric_constraints, /*legacy=*/false);
            m.on("edge_connector", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                s.edge_connector = keyword<board::EdgeConnector>(
                    c, v.args[0], at, {{"no", board::EdgeConnector::No}, {"yes", board::EdgeConnector::Yes}, {"bevelled", board::EdgeConnector::Bevelled}});
                return s.edge_connector.has_value();
            });
            m.boolean("castellated_pads", s.castellated_pads, /*legacy=*/false);
            m.boolean("edge_plating", s.edge_plating, /*legacy=*/false);
            m.run(0, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        /// `(tenting (front B) (back B))`, or the older `(tenting [front] [back])`.
        std::optional<board::ViaProtection> via_protection(Ctx& c, const List& l, const std::string& path) {
            board::ViaProtection v;
            if (std::ranges::all_of(l.args, [](const Node& a) { return a.is_atom() && !a.atom().quoted; })) {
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

        std::optional<board::Setup> setup(Ctx& c, const List& l, const std::string& path) {
            board::Setup s;
            Members m(c, l, path);
            m.on("stackup", [&](const List& v, const std::string& at) {
                s.stackup = stackup(c, v, at);
                return s.stackup.has_value();
            });
            m.number("pad_to_mask_clearance", s.pad_to_mask_clearance);
            m.number("solder_mask_min_width", s.solder_mask_min_width);
            m.number("pad_to_paste_clearance", s.pad_to_paste_clearance);
            m.number("pad_to_paste_clearance_ratio", s.pad_to_paste_clearance_ratio);
            m.boolean("allow_soldermask_bridges_in_footprints", s.allow_soldermask_bridges_in_footprints, /*legacy=*/false);
            const auto protection = [&](std::string head, std::optional<board::ViaProtection>& out) {
                m.on(std::move(head), [&c, &out](const List& v, const std::string& at) {
                    out = via_protection(c, v, at);
                    return out.has_value();
                });
            };
            protection("tenting", s.tenting);
            protection("covering", s.covering);
            protection("plugging", s.plugging);
            m.boolean("capping", s.capping, /*legacy=*/false);
            m.boolean("filling", s.filling, /*legacy=*/false);
            m.on("aux_axis_origin", [&](const List& v, const std::string& at) {
                s.aux_axis_origin = point(c, v, at);
                return s.aux_axis_origin.has_value();
            });
            m.on("grid_origin", [&](const List& v, const std::string& at) {
                s.grid_origin = point(c, v, at);
                return s.grid_origin.has_value();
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
            m.boolean("legacy_teardrops", g.legacy_teardrops, /*legacy=*/true);
            m.run(0, g.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return g;
        }

        std::optional<std::vector<board::LayerDefinition>> layer_definitions(Ctx& c, const List& l, const std::string& path) {
            std::vector<board::LayerDefinition> out;
            std::set<std::string> names;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + std::to_string(i);
                if (!n.is_list()) {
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
                        def.display_name = last.value;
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
        void upgrade_arc(Ctx& c, List& arc, const std::string& path) {
            if (child_index(arc, "mid")) {
                c.pc.report(ErrorCode::InvalidValue, where(path, arc.position),
                            "an arc in a board of format " + std::to_string(c.version) + " uses the legacy centre/start/angle layout and has no (mid ...)");
                return;
            }
            const auto si = child_index(arc, "start");
            const auto ei = child_index(arc, "end");
            const auto ai = child_index(arc, "angle");
            if (!si || !ei || !ai) {
                c.pc.report(ErrorCode::MissingRequiredField, where(path, arc.position), "a legacy arc requires (start CX CY), (end SX SY) and (angle A)");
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
            type.symbol("solid");  // legacy width has no dash style
            stroke.add(std::move(type));
            shape.args[*wi] = Node(std::move(stroke));
        }

        /// From font_base_thickness, a bold stroke font's `thickness` is its base
        /// width; the model (and the written format) hold the rendered width: base
        /// width times 1.6, to the nearest integer number of nanometres (internal
        /// board units).  A font without a `face`, or with `KiCad Font` or `Default
        /// Font`, is a stroke font; other faces are outline fonts.
        void rendered_bold_thickness(Ctx& c, List& font, const std::string& path) {
            bool bold = false;
            for (const auto& a : font.args) {
                if (a.is_atom() && !a.atom().quoted && a.atom().value == "bold") {
                    bold = true;
                } else if (a.is_list() && a.list().head == "bold") {
                    bold = a.list().args.empty() ||
                           (a.list().args[0].is_atom() && (a.list().args[0].atom().value == "yes" || a.list().args[0].atom().value == "true"));
                }
            }
            const auto ti = child_index(font, "thickness");
            if (const auto fi = child_index(font, "face")) {
                const List& face = font.args[*fi].list();
                const bool stroke = face.args.size() == 1 && face.args[0].is_atom() &&
                                    (face.args[0].atom().value == "KiCad Font" || face.args[0].atom().value == "Default Font");
                if (!stroke) {
                    return;  // an outline font
                }
            }
            if (!bold || !ti) {
                return;
            }
            List& thickness = std::get<List>(font.args[*ti].value);
            const auto base = single_number(c, thickness, path + "/thickness");
            if (!base) {
                return;
            }
            const auto pos = thickness.position;
            thickness = List("thickness");
            thickness.position = pos;
            thickness.number(std::round(*base * 1.6 * 1e6) / 1e6);
        }

        /// From image_scale an image's scale is relative to its corrected PPI; the
        /// model (and the written format) hold it relative to the legacy PPI: scale
        /// times legacy PPI over corrected PPI.  A missing scale is 1.
        void legacy_image_scale(Ctx& c, List& image, const std::string& path) {
            const auto di = child_index(image, "data");
            if (!di) {
                return;
            }
            std::string base64;
            for (const auto& a : image.args[*di].list().args) {
                if (a.is_atom() && a.atom().value != "|") {
                    base64 += a.atom().value;
                }
            }
            const auto bytes = detail::decode_base64(base64);
            const auto ppi = detail::image_ppi(bytes ? detail::image_resolution(*bytes, /*bmp=*/true) : std::nullopt);
            if (ppi.corrected == ppi.legacy) {
                return;
            }
            double scale = 1.0;
            const auto si = child_index(image, "scale");
            if (si) {
                const auto v = single_number(c, image.args[*si].list(), path + "/scale");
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
        void upgrade_net(Ctx& c, List& net, const std::string& path, bool in_pad) {
            const auto fail = [&](ErrorCode code, const std::string& detail) {
                c.pc.report(code, where(path, net.position), detail);
            };
            const std::string document = c.library ? "footprint file" : "board";
            const std::size_t expected = in_pad ? 2 : 1;
            if (net.args.size() != expected) {
                fail(ErrorCode::InvalidDimensions, std::string("a ") + (in_pad ? "pad" : "non-pad object") + " net reference in a " + document + " of format " +
                                                       std::to_string(c.version) + " is " + (in_pad ? "(net CODE NAME)" : "(net CODE)"));
                return;
            }
            const auto code = integer(c, net.args[0], path);
            if (!code) {
                return;
            }
            if (c.library) {
                // There is no net table: a pad keeps the name it gives, never the
                // code; another object keeps its code, unresolved.
                if (!in_pad) {
                    return;
                }
                if (!net.args[1].is_atom()) {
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
            if (in_pad) {
                if (!net.args[1].is_atom() || net.args[1].atom().value != def->second) {
                    fail(ErrorCode::InvalidValue,
                         "net code " + std::to_string(*code) + " is \"" + def->second + "\" on the board, not " + describe(net.args[1]));
                    return;
                }
            }
            net.args.clear();
            net.string(def->second);
        }

        /// Walk the tree applying the version-selected conversions of nested forms.
        void upgrade_nested(Ctx& c, List& l, const std::string& path, bool is_root) {
            std::map<std::string, std::size_t> counts;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                if (c.pc.failed()) {
                    return;
                }
                Node& child = l.args[i];
                if (!child.is_list()) {
                    continue;
                }
                List& sub = std::get<List>(child.value);
                const std::string at = path + "/" + sub.head + "[" + std::to_string(counts[sub.head]++) + "]";
                if (is_root && sub.head == "footprint") {
                    continue;  // upgraded at its own effective version
                }
                if (sub.head == "net" && !is_root && c.version < board::versions::name_net_references) {
                    upgrade_net(c, sub, at, l.head == "pad");
                    continue;
                }
                if ((sub.head == "gr_arc" || sub.head == "fp_arc") && c.version <= board::versions::last_legacy_arcs) {
                    upgrade_arc(c, sub, at);
                }
                if (c.version < board::versions::graphic_stroke && (graphic_shape(sub.head, "gr_") || graphic_shape(sub.head, "fp_"))) {
                    upgrade_width(c, sub, at);
                }
                if (sub.head == "font" && c.version >= board::versions::font_base_thickness) {
                    rendered_bold_thickness(c, sub, at);
                }
                if (sub.head == "image" && c.version >= board::versions::image_scale) {
                    legacy_image_scale(c, sub, at);
                }
                // Groups begin at group_id_from, but one in earlier content is still
                // accepted, with `id` (or `uuid`) as its identity.
                if (sub.head == "group" && c.version < board::versions::group_id_before) {
                    for (auto& member : sub.args) {
                        if (member.is_list() && member.list().head == "id") {
                            std::get<List>(member.value).head = "uuid";  // the former UUID member
                        }
                    }
                }
                upgrade_nested(c, sub, at, false);
            }
        }

        /// The points of an outline record that a placement maps: an `xy` point,
        /// or the `start`, `mid` and `end` of an `arc`.  std::nullopt for any other
        /// record.
        std::optional<std::vector<List*>> outline_points(Node& record) {
            if (!record.is_list()) {
                return std::vector<List*>{};  // a comment
            }
            List& l = std::get<List>(record.value);
            if (l.head == "xy") {
                return std::vector<List*>{&l};
            }
            if (l.head != "arc") {
                return std::nullopt;
            }
            std::vector<List*> points;
            for (auto& a : l.args) {
                if (a.is_list() && (a.list().head == "start" || a.list().head == "mid" || a.list().head == "end")) {
                    points.push_back(&std::get<List>(a.value));
                }
            }
            return points;
        }

        /// The `pts` lists of a zone's outline and cached fill.
        std::vector<List*> zone_outlines(List& zone) {
            std::vector<List*> out;
            for (auto& z : zone.args) {
                if (!z.is_list() || (z.list().head != "polygon" && z.list().head != "filled_polygon")) {
                    continue;
                }
                List& poly = std::get<List>(z.value);
                if (const auto pi = child_index(poly, "pts")) {
                    out.push_back(&std::get<List>(poly.args[*pi].value));
                }
            }
            return out;
        }

        /// A footprint's own `version`, when it has a valid one.
        std::optional<std::int64_t> own_version(const List& f) {
            for (const auto& n : f.args) {
                if (!n.is_list() || n.list().head != "version" || n.list().args.size() != 1 || !n.list().args[0].is_atom()) {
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
        std::int64_t effective_version(const Ctx& c, const List& f) {
            return std::max(c.version, own_version(f).value_or(c.version));
        }

        /// Sets the context's version for the lifetime of the scope.
        class VersionScope {
        public:
            VersionScope(Ctx& c, std::int64_t version) : c_(c), saved_(c.version) { c_.version = version; }

            ~VersionScope() { c_.version = saved_; }

            VersionScope(const VersionScope&) = delete;
            VersionScope& operator=(const VersionScope&) = delete;

        private:
            Ctx& c_;
            std::int64_t saved_;
        };

        List transform_list(const Point& translate, double rotate, sexpr::Position position) {
            List t("transform");
            t.position = position;
            t.add(point_list("translate", translate, {}));
            List rotate_form("rotate");
            rotate_form.number(rotate);
            t.add(std::move(rotate_form));
            t.add(point_list("scale", Point{1.0, 1.0}, {}));
            return t;
        }

        /// How a footprint's placement was read.
        struct Placed {
            /// Children that cannot be mapped (text boxes, whose legacy frame is
            /// unspecified, and zones with an outline record other than `xy` or
            /// `arc`) are kept as read, under this placement.
            std::optional<board::FootprintTransform> unresolved_frame;
        };

        /// Board coordinates -> the footprint frame: the full inverse transform.
        Point to_footprint_frame(const Point& p, const board::FootprintTransform& t) {
            const Point turned = rotate(Point{p.x - t.translate.x, p.y - t.translate.y}, Point{}, -t.rotate);
            return Point{turned.x / t.scale.x, turned.y / t.scale.y};
        }

        /// Read a legacy footprint's children into its own frame.  `placement` is
        /// the index of its `at` (replaced by the equivalent `transform`) or its
        /// `transform` (kept exactly, scale included).  Children that cannot be
        /// mapped stay as they are, and the placement is recorded in `out`.
        void convert_legacy_children(Ctx& c, List& f, const std::string& path, std::size_t placement, const board::FootprintTransform& t, Placed& out) {
            const Point translate = t.translate;
            const double r = t.rotate;
            // An identity placement leaves every coordinate frame unchanged, so the
            // contents convert exactly whatever their legacy frame.
            const bool identity = translate == Point{} && r == 0.0 && t.scale == Point{1.0, 1.0};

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
                        const auto p = sx::placement(c, text_at, path + "/" + l.head + "/at");
                        if (!p) {
                            return;
                        }
                        const auto pos = text_at.position;
                        text_at = List("at");
                        text_at.position = pos;
                        text_at.number(p->x).number(p->y).number(p->angle.value_or(0.0) - r);
                    }
                }
                // Footprint zone outlines are in board coordinates: map every point
                // into the footprint frame with the full inverse placement.  A zone
                // with another outline record stays as read.
                if (l.head == "zone" && !identity) {
                    std::vector<List*> points;
                    bool mappable = true;
                    for (List* pts : zone_outlines(l)) {
                        for (auto& e : pts->args) {
                            const auto record = outline_points(e);
                            if (!record) {
                                mappable = false;
                                break;
                            }
                            points.insert(points.end(), record->begin(), record->end());
                        }
                    }
                    if (!mappable) {
                        out.unresolved_frame = t;
                        continue;
                    }
                    for (List* xy : points) {
                        const auto p = point(c, *xy, path + "/zone/" + xy->head);
                        if (!p) {
                            return;
                        }
                        *xy = point_list(xy->head, to_footprint_frame(*p, t), xy->position);
                    }
                }
                // Reference points are in board coordinates too.
                if (l.head == "point") {
                    if (const auto ai = child_index(l, "at")) {
                        List& at = std::get<List>(l.args[*ai].value);
                        const auto p = point(c, at, path + "/point/at");
                        if (!p) {
                            return;
                        }
                        at = point_list("at", to_footprint_frame(*p, t), at.position);
                    }
                }
                if (l.head == "fp_text_box" && !identity) {
                    out.unresolved_frame = t;
                }
            }
            if (f.args[placement].list().head == "at") {
                f.args[placement] = Node(transform_list(translate, r, f.args[placement].position()));
            }
        }

        /// Bring a footprint's placement to the `transform` form of the model.  The
        /// version (the footprint's effective one) selects the child-coordinate
        /// interpretation; either placement form is accepted for recovery.
        void place_footprint(Ctx& c, List& f, const std::string& path, Placed& out) {
            const auto ai = child_index(f, "at");
            const auto ti = child_index(f, "transform");
            if (ai && ti) {
                c.pc.report(ErrorCode::DuplicateEntry, where(path, f.args[*ti].position()),
                            "a footprint may have (at ...) or (transform ...) placement, not both");
                return;
            }
            std::optional<board::FootprintTransform> t;
            if (ai) {
                const auto at = sx::placement(c, f.args[*ai].list(), path + "/at");
                if (!at) {
                    return;
                }
                t = board::FootprintTransform{Point{at->x, at->y}, at->angle.value_or(0.0), Point{1.0, 1.0}};
            } else if (ti) {
                t = transform(c, f.args[*ti].list(), path + "/transform");
                if (!t) {
                    return;
                }
            } else {
                return;
            }
            if (c.version >= board::versions::footprint_transform) {
                // Children are already in the footprint frame: an `at` only spells
                // the same placement.
                if (ai) {
                    f.args[*ai] = Node(transform_list(t->translate, t->rotate, f.args[*ai].position()));
                }
                return;
            }
            convert_legacy_children(c, f, path, ai ? *ai : *ti, *t, out);
        }

        /// Convert one board footprint record, at the context's (effective) version.
        void upgrade_footprint(Ctx& c, List& f, const std::string& path, Placed& out) {
            if (const auto own = own_version(f); own && *own > board::versions::newest_readable) {
                c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", f.position),
                            "format version " + std::to_string(*own) + " is newer than the newest supported version " +
                                std::to_string(board::versions::newest_readable));
                if (c.pc.failed()) {
                    return;
                }
            }
            upgrade_nested(c, f, path, false);
            if (!c.pc.failed()) {
                place_footprint(c, f, path, out);
            }
        }

        /// Split atoms at `|` where the governing version makes it a token: the
        /// whole board, or the footprints whose own version does.
        void split_board_bars(Ctx& c, List& root, const std::string& path) {
            if (c.version >= board::versions::bar_delimits_atoms) {
                split_bars(c, root, path);
                return;
            }
            for (auto& child : root.args) {
                if (child.is_list() && (child.list().head == "footprint" || child.list().head == "module")) {
                    List& f = std::get<List>(child.value);
                    if (effective_version(c, f) >= board::versions::bar_delimits_atoms) {
                        split_bars(c, f, path + "/" + f.head);
                    }
                }
            }
        }

        void upgrade(Ctx& c, List& root, const std::string& path, std::map<std::size_t, Placed>& placed) {
            const auto spelling = [&](List& l, std::string_view old_name, std::string_view new_name, std::int64_t from, const std::string& at) {
                if (l.head == old_name) {
                    if (c.version < from) {
                        l.head = std::string(new_name);
                    } else {
                        c.pc.report(ErrorCode::InvalidValue, where(at, l.position),
                                    "(" + std::string(old_name) + " ...) is the spelling before format " + std::to_string(from) + "; this board uses (" +
                                        std::string(new_name) + " ...)");
                    }
                } else if (l.head == new_name && c.version < from) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, l.position),
                                "(" + std::string(new_name) + " ...) begins at format " + std::to_string(from) + "; a board of format " +
                                    std::to_string(c.version) + " uses (" + std::string(old_name) + " ...)");
                }
            };
            for (auto& child : root.args) {
                if (child.is_list()) {
                    List& l = std::get<List>(child.value);
                    const std::string at = path + "/" + l.head;
                    spelling(l, "page", "paper", board::versions::paper_spelling, at);
                    if (l.head == "module") {
                        l.head = "footprint";  // either root spelling is accepted at any version
                    }
                }
            }
            if (c.pc.failed()) {
                return;
            }
            upgrade_nested(c, root, path, true);
            if (c.pc.failed()) {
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
                List& f = std::get<List>(child.value);
                const std::string at = path + "/footprint[" + std::to_string(index++) + "]";
                const VersionScope scope(c, effective_version(c, f));
                upgrade_footprint(c, f, at, placed[i]);
            }
        }

    }  // namespace

    std::optional<Board> bind_board(Ctx& c, const List& root) {
        const std::string path = "kicad_pcb";
        if (root.head != "kicad_pcb") {
            c.pc.report(ErrorCode::InvalidValue, where(path, root.position), "the document must be a (kicad_pcb ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }

        // Pass 1: the version and the net table, which other forms depend on.
        std::optional<std::int64_t> version;
        for (const auto& n : root.args) {
            if (n.is_list() && n.list().head == "version") {
                if (version) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(path + "/version", n.position()), "(version ...) may appear only once");
                    return std::nullopt;
                }
                version = single_integer(c, n.list(), path + "/version");
                if (!version) {
                    return std::nullopt;
                }
            }
        }
        if (!version) {
            version = board::versions::unversioned_board;  // the legacy fallback
        }
        if (*version > board::versions::newest_readable) {
            c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                        "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                            std::to_string(board::versions::newest_readable));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = *version;
        List current = root;
        split_board_bars(c, current, path);
        check_headless(c, current, path);
        if (c.pc.failed()) {
            return std::nullopt;
        }

        auto board = blank<Board>();
        board.version() = *version;
        std::set<std::size_t> accepted_nets;  // indices into current.args
        std::size_t net_index = 0;
        for (std::size_t i = 0; i < current.args.size(); ++i) {
            const Node& n = current.args[i];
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
                c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "net code " + std::to_string(*code) + " is defined more than once");
                continue;
            }
            board.nets().push_back(board::NetDefinition{*code, l.args[1].atom().value});
            accepted_nets.insert(i);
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
        std::set<std::string> header_seen;
        for (std::size_t index = 0; index < current.args.size(); ++index) {
            const Node& n = current.args[index];
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.is_list()) {
                board.items().push_back(kept_as<board::Item>(n));  // comments (and stray atoms) kept in place
                continue;
            }
            const List& l = n.list();
            const std::string at = path + "/" + l.head + "[" + std::to_string(counts[l.head]++) + "]";
            const auto once = [&](std::string_view name) {
                if (!header_seen.insert(std::string(name)).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "(" + std::string(name) + " ...) may appear only once");
                    board.items().push_back(kept_as<board::Item>(n));
                    return false;
                }
                return true;
            };
            const auto keep_if_failed = [&](bool ok) {
                if (!ok && !c.pc.failed()) {
                    board.items().push_back(kept_as<board::Item>(n));
                }
            };

            if (l.head == "version") {
                continue;  // handled in pass 1
            }
            if (l.head == "net") {
                keep_if_failed(accepted_nets.contains(index));  // bound in pass 1
                continue;
            }
            if (l.head == "generator" || l.head == "generator_version") {
                if (!once(l.head)) {
                    continue;
                }
                auto value = single_string(c, l, at);
                (l.head == "generator" ? board.generator() : board.generator_version()) = value;
                keep_if_failed(value.has_value());
                continue;
            }
            if (l.head == "general") {
                if (!once("general")) {
                    continue;
                }
                board.general() = general(c, l, at);
                keep_if_failed(board.general().has_value());
                continue;
            }
            if (l.head == "paper") {
                if (!once("paper")) {
                    continue;
                }
                board.paper() = paper(c, l, at);
                keep_if_failed(board.paper().has_value());
                continue;
            }
            if (l.head == "title_block") {
                if (!once("title_block")) {
                    continue;
                }
                board.title_block() = title_block(c, l, at);
                keep_if_failed(board.title_block().has_value());
                continue;
            }
            if (l.head == "layers") {
                if (!once("layers")) {
                    continue;
                }
                board.layers() = layer_definitions(c, l, at);
                keep_if_failed(board.layers().has_value());
                continue;
            }
            if (l.head == "setup") {
                if (!once("setup")) {
                    continue;
                }
                board.setup() = setup(c, l, at);
                keep_if_failed(board.setup().has_value());
                continue;
            }
            if (l.head == "property") {
                if (arity(c, l, at, 2, 2)) {
                    board.properties().push_back(board::Property{l.args[0].atom().value, l.args[1].atom().value});
                } else {
                    keep_if_failed(false);
                }
                continue;
            }
            if (l.head == "footprint") {
                const Placed& how = placed[index];
                const VersionScope scope(c, effective_version(c, l));
                bind_item<board::Item, board::FootprintInstance>(c, board.items(), n, [&] {
                    auto f = footprint(c, l, at);
                    if (f) {
                        f->unresolved_frame = how.unresolved_frame;
                    }
                    return f;
                });
                continue;
            }
            if (l.head == "segment") {
                bind_item<board::Item, board::Segment>(c, board.items(), n, [&] { return segment(c, l, at); });
                continue;
            }
            if (l.head == "arc") {
                bind_item<board::Item, board::TrackArc>(c, board.items(), n, [&] { return track_arc(c, l, at); });
                continue;
            }
            if (l.head == "via") {
                bind_item<board::Item, board::Via>(c, board.items(), n, [&] { return via(c, l, at); });
                continue;
            }
            if (l.head == "zone") {
                bind_item<board::Item, board::Zone>(c, board.items(), n, [&] { return zone(c, l, at); });
                continue;
            }
            if (l.head == "point") {
                bind_item<board::Item, board::ReferencePoint>(c, board.items(), n, [&] { return reference_point(c, l, at); });
                continue;
            }
            if (l.head == "group") {
                bind_item<board::Item, Group>(c, board.items(), n, [&] { return group(c, l, at, /*presence_locked=*/false); });
                continue;
            }
            if (const auto shape = graphic_shape(l.head, "gr_")) {
                bind_item<board::Item, board::Graphic>(c, board.items(), n, [&] { return graphic(c, l, at, *shape); });
                continue;
            }
            if (l.head == "gr_text") {
                bind_item<board::Item, board::Text>(c, board.items(), n, [&] { return board_text(c, l, at); });
                continue;
            }
            if (l.head == "gr_text_box") {
                bind_item<board::Item, board::TextBox>(c, board.items(), n, [&] { return text_box(c, l, at); });
                continue;
            }
            if (l.head == "table") {
                bind_item<board::Item, board::Table>(c, board.items(), n, [&] { return table(c, l, at); });
                continue;
            }
            if (l.head == "image") {
                bind_item<board::Item, board::Image>(c, board.items(), n, [&] { return image(c, l, at); });
                continue;
            }
            if (l.head == "dimension") {
                bind_item<board::Item, board::Dimension>(c, board.items(), n, [&] { return dimension(c, l, at); });
                continue;
            }
            if (l.head == "target") {
                bind_item<board::Item, board::Target>(c, board.items(), n, [&] { return target(c, l, at); });
                continue;
            }
            if (l.head == "generated") {
                bind_item<board::Item, board::Generated>(c, board.items(), n, [&] { return generated(c, l, at); });
                continue;
            }
            if (l.head == "embedded_fonts") {
                if (!once("embedded_fonts")) {
                    continue;
                }
                board.embedded_fonts() = boolean(c, l, at, /*legacy=*/false);
                keep_if_failed(board.embedded_fonts().has_value());
                continue;
            }
            if (l.head == "embedded_files") {
                if (!once("embedded_files")) {
                    continue;
                }
                board.embedded_files() = embedded_files(c, l, at);
                keep_if_failed(board.embedded_files().has_value());
                continue;
            }
            board.items().push_back(kept_as<board::Item>(n));  // forms this library does not type
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        return board;
    }

    std::optional<Footprint> bind_footprint_file(Ctx& c, const List& root) {
        c.library = true;
        if (root.head != "footprint" && root.head != "module") {
            c.pc.report(ErrorCode::InvalidValue, where(root.head, root.position), "the document must be a (footprint ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }
        const std::string path = "footprint";

        // The declared version selects how older content is read.  A footprint
        // without one predates footprint-file versions.
        std::optional<std::int64_t> version;
        for (const auto& n : root.args) {
            if (n.is_list() && n.list().head == "version") {
                if (version) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(path + "/version", n.position()), "(version ...) may appear only once");
                    return std::nullopt;
                }
                version = single_integer(c, n.list(), path + "/version");
                if (!version) {
                    return std::nullopt;
                }
            }
        }
        if (version && *version > board::footprint_versions::newest_readable) {
            c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                        "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                            std::to_string(board::footprint_versions::newest_readable));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = version.value_or(board::footprint_versions::unversioned);

        // Convert older content to the current format, by the board format's
        // version-gated rules.  The legacy `module` root is accepted at any
        // version.
        List current = root;
        current.head = "footprint";
        if (c.version >= board::versions::bar_delimits_atoms) {
            split_bars(c, current, path);
        }
        check_headless(c, current, path);
        if (c.pc.failed()) {
            return std::nullopt;
        }
        upgrade_nested(c, current, path, false);
        if (c.pc.failed()) {
            return std::nullopt;
        }
        Placed how;
        place_footprint(c, current, path, how);
        if (c.pc.failed()) {
            return std::nullopt;
        }
        auto instance = footprint(c, current, path);
        if (!instance) {
            return std::nullopt;
        }
        // A footprint file holds a definition, which has no placement.  A record
        // copied from a board may still carry one; it is dropped.
        if (how.unresolved_frame) {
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
            const auto& t = instance->transform;
            note(instance->layer && *instance->layer != "F.Cu", "layer");
            note(instance->uuid.has_value(), "uuid");
            note(t && (t->translate != Point{} || t->rotate != 0.0 || t->scale != Point{1.0, 1.0}), "placement");
            note(instance->locked.has_value(), "locked");
            note(instance->placed.has_value(), "placed");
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
        return std::move(instance->footprint);
    }

}  // namespace kicad::detail::pcb
