// S-expression tree -> Schematic, with validation and version upgrades.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "detail/image_resolution.hpp"
#include "detail/schematic.hpp"
#include "detail/sexpr_bind.hpp"
#include "kicad/schematic.hpp"
#include "kicad/symbol_library.hpp"

namespace kicad {

    std::optional<std::string> schematic::Sheet::sheet_name() const {
        for (const auto& p : properties) {
            if (p.name == "Sheetname") {
                return p.value;
            }
        }
        return std::nullopt;
    }

    std::optional<std::string> schematic::Sheet::sheet_file() const {
        for (const auto& p : properties) {
            if (p.name == "Sheetfile") {
                return p.value;
            }
        }
        return std::nullopt;
    }

    std::optional<std::pair<std::int64_t, std::int64_t>> schematic::body_unit_and_style(const schematic::LibSymbol& symbol,
                                                                                        const schematic::LibSymbolBody& body) {
        // LIBRARY-ID_UNIT_STYLE with decimal UNIT and STYLE.
        const std::string prefix = symbol.lib_id + "_";
        if (!body.name.starts_with(prefix)) {
            return std::nullopt;
        }
        const std::string_view rest = std::string_view(body.name).substr(prefix.size());
        const auto sep = rest.find('_');
        if (sep == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view unit = rest.substr(0, sep);
        const std::string_view style = rest.substr(sep + 1);
        if (!detail::is_decimal_digits(unit) || !detail::is_decimal_digits(style)) {
            return std::nullopt;
        }
        std::int64_t u = 0;
        std::int64_t s = 0;
        if (std::from_chars(unit.data(), unit.data() + unit.size(), u).ec != std::errc{} ||
            std::from_chars(style.data(), style.data() + style.size(), s).ec != std::errc{}) {
            return std::nullopt;
        }
        return std::pair{u, s};
    }

    bool is_canonical_symbol_name(std::string_view name) noexcept {
        return !name.empty() && name.find_first_of("<>\"\\:\t\r\n") == std::string_view::npos;
    }

}  // namespace kicad

namespace kicad::detail::sch {

    using namespace kicad::detail::sx;

    namespace {

        /// Where a uuid is mandatory: on the sheet itself, or optional inside a
        /// library definition / container.
        enum class Context {
            Sheet,
            Library
        };

        // --- shared forms --------------------------------------------------------------

        /// Before 20250318 a literal `~` meant an empty property or pin string.
        std::string untilde(const Ctx& c, std::string text) {
            const std::int64_t literal = c.library ? symbol_library::versions::literal_tilde : schematic::versions::literal_tilde;
            if (c.version < literal && text == "~") {
                return {};
            }
            return text;
        }

        /// The old overbar notation: `~TEXT~` becomes `~{TEXT}`.  An unclosed overbar
        /// is closed at a space, `}`, `)` or the end of the string, and `~~` is one
        /// literal tilde.  A schematic string already beginning `~{` is in the new
        /// notation; in a symbol library, so is one containing `~{` anywhere, and a
        /// string that is exactly `~` is left alone.
        std::string convert_overbar(std::string_view text, bool library) {
            if (text.starts_with("~{") || (library && (text == "~" || text.find("~{") != std::string_view::npos))) {
                return std::string(text);
            }
            std::string out;
            out.reserve(text.size() + 4);
            bool open = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char ch = text[i];
                if (ch == '~') {
                    if (i + 1 < text.size() && text[i + 1] == '~') {
                        out += '~';
                        ++i;
                    } else {
                        out += open ? "}" : "~{";
                        open = !open;
                    }
                    continue;
                }
                if (open && (ch == ' ' || ch == '}' || ch == ')')) {
                    out += '}';
                    open = false;
                }
                out += ch;
            }
            if (open) {
                out += '}';
            }
            return out;
        }

        /// Text that used the old overbar notation before 20210606: in schematics
        /// drawing text, labels, sheet-pin text, pin names and numbers, and Value
        /// fields; in symbol libraries library text, pin names and numbers, and the
        /// Value field (not text boxes, alternate names or other fields).
        std::string overbar_text(const Ctx& c, std::string text) {
            const std::int64_t modern = c.library ? symbol_library::versions::overbar_text : schematic::versions::overbar_text;
            return c.version < modern ? convert_overbar(text, c.library) : text;
        }

        /// Whether a symbol-library primitive begins with the positional bare
        /// `private` flag.
        bool leading_private(const Ctx& c, const List& l) {
            return c.library && !l.args.empty() && l.args[0].is_atom() && !l.args[0].atom().quoted && l.args[0].atom().value == "private";
        }

        /// Historical symbol libraries may spell `/` as `{slash}` in a top-level
        /// symbol name, a body name or an `extends` name (and nowhere else).
        std::string symbol_name(const Ctx& c, std::string name) {
            if (!c.library) {
                return name;
            }
            static constexpr std::string_view slash = "{slash}";
            for (auto at = name.find(slash); at != std::string::npos; at = name.find(slash, at + 1)) {
                name.replace(at, slash.size(), "/");
            }
            return name;
        }

        /// Record a conversion an older file needs that cannot be carried out.
        void block_upgrade(Ctx& c, const std::string& path, sexpr::Position position, const std::string& detail) {
            c.blockers.push_back(Error{ErrorCode::ConversionRefused, where(path, position) + ": " + detail});
        }

        /// A Value field's text from an older file.
        std::string value_text(const Ctx& c, std::string text) {
            return overbar_text(c, untilde(c, std::move(text)));
        }

        /// Set a placed symbol's field, adding a hidden one at the symbol's position
        /// when the symbol has no field of that name.
        void set_field(schematic::Symbol& s, std::string_view name, std::string value) {
            for (auto& p : s.properties) {
                if (p.name == name) {
                    p.value = std::move(value);
                    return;
                }
            }
            schematic::Property p;
            p.name = std::string(name);
            p.value = std::move(value);
            p.at = Placement{s.at.x, s.at.y, 0.0};
            p.hide = true;
            s.properties.push_back(std::move(p));
        }

        /// After the members were read: allocate a UUID for an object that predates
        /// UUIDs for its kind, or report one missing from a newer file.
        void settle_uuid(Ctx& c, Members& m, std::optional<Uuid>& uuid, std::int64_t introduced, const List& l, const std::string& path) {
            if (uuid || c.pc.failed()) {
                return;
            }
            if (c.version < introduced) {
                uuid = new_uuid();  // stable from now on
                return;
            }
            c.pc.report(ErrorCode::MissingRequiredField, where(path, l.position),
                        "(" + l.head + " ...) requires a (uuid ...) member in a file of format " + std::to_string(c.version));
            m.invalidate();
        }

        std::optional<schematic::Fill> sch_fill(Ctx& c, const List& l, const std::string& path) {
            schematic::Fill f;
            Members m(c, l, path);
            m.on("type", [&](const List& t, const std::string& at) {
                if (!arity(c, t, at, 1, 1)) {
                    return false;
                }
                f.type = keyword<schematic::FillType>(c, t.args[0], at,
                                                      {{"none", schematic::FillType::None},
                                                       {"outline", schematic::FillType::Outline},
                                                       {"background", schematic::FillType::Background},
                                                       {"color", schematic::FillType::Color},
                                                       {"hatch", schematic::FillType::Hatch},
                                                       {"reverse_hatch", schematic::FillType::ReverseHatch},
                                                       {"cross_hatch", schematic::FillType::CrossHatch}});
                return f.type.has_value();
            });
            m.on("color", [&](const List& t, const std::string& at) {
                f.color = color(c, t, at);
                return f.color.has_value();
            });
            m.run(0, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        /// `(at X Y ANGLE)` where the layout requires the angle.
        std::optional<Placement> placement_with_angle(Ctx& c, const List& l, const std::string& path) {
            if (!arity(c, l, path, 3, 3)) {
                return std::nullopt;
            }
            return placement(c, l, path);
        }

        /// `(at X Y)` where the layout omits the angle (sheets, images).
        std::optional<Placement> placement_without_angle(Ctx& c, const List& l, const std::string& path) {
            if (!arity(c, l, path, 2, 2)) {
                return std::nullopt;
            }
            return placement(c, l, path);
        }

        void at_member(Ctx& c, Members& m, Placement& out, int angle) {
            m.on("at", [&c, &out, angle](const List& l, const std::string& at) {
                const auto v = angle > 0 ? placement_with_angle(c, l, at) : angle < 0 ? placement_without_angle(c, l, at) : placement(c, l, at);
                if (v) {
                    out = *v;
                }
                return v.has_value();
            });
        }

        constexpr int with_angle = 1;
        constexpr int any_angle = 0;
        constexpr int without_angle = -1;

        void effects_member(Ctx& c, Members& m, std::optional<Effects>& out) {
            m.on("effects", [&c, &out](const List& e, const std::string& at) {
                out = effects(c, e, at, /*schematic=*/true);
                return out.has_value();
            });
        }

        void stroke_member(Ctx& c, Members& m, std::optional<Stroke>& out) {
            m.on("stroke", [&c, &out](const List& s, const std::string& at) {
                out = stroke(c, s, at);
                return out.has_value();
            });
        }

        void fill_member(Ctx& c, Members& m, std::optional<schematic::Fill>& out) {
            m.on("fill", [&c, &out](const List& s, const std::string& at) {
                out = sch_fill(c, s, at);
                return out.has_value();
            });
        }

        void size_member(Ctx& c, Members& m, Size& out) {
            m.on("size", [&c, &out](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    out = Size{p->x, p->y};
                }
                return p.has_value();
            });
        }

        void margins_member(Ctx& c, Members& m, std::optional<schematic::Margins>& out) {
            m.on("margins", [&c, &out](const List& v, const std::string& at) {
                if (!arity(c, v, at, 4, 4)) {
                    return false;
                }
                std::array<double, 4> values{};
                for (std::size_t i = 0; i < 4; ++i) {
                    const auto n = number(c, v.args[i], at);
                    if (!n) {
                        return false;
                    }
                    values[i] = *n;
                }
                out = schematic::Margins{values[0], values[1], values[2], values[3]};
                return true;
            });
        }

        /// The assembly/simulation booleans, always explicit yes/no.
        template <class T>
        void assembly_flags(Members& m, T& t) {
            m.boolean("exclude_from_sim", t.exclude_from_sim, /*legacy=*/false);
            m.boolean("in_bom", t.in_bom, /*legacy=*/false);
            m.boolean("on_board", t.on_board, /*legacy=*/false);
            m.boolean("dnp", t.dnp, /*legacy=*/false);
        }

        std::optional<schematic::Property> property(Ctx& c, const List& l, const std::string& path) {
            schematic::Property p;
            std::size_t first = 0;
            if (!l.args.empty() && l.args[0].is_atom() && !l.args[0].atom().quoted && l.args[0].atom().value == "private") {
                p.is_private = true;
                first = 1;
            }
            if (!positional(c, l, path, first, "a property name") || !positional(c, l, path, first + 1, "a property value")) {
                return std::nullopt;
            }
            p.name = l.args[first].atom().value;
            p.value = untilde(c, l.args[first + 1].atom().value);
            if (p.name == "Value") {
                p.value = overbar_text(c, std::move(p.value));
            }
            Members m(c, l, path);
            at_member(c, m, p.at, with_angle);
            m.boolean("hide", p.hide, /*legacy=*/false);
            m.boolean("show_name", p.show_name, /*legacy=*/true);
            m.boolean("do_not_autoplace", p.do_not_autoplace, /*legacy=*/true);
            effects_member(c, m, p.effects);
            custom_properties(c, m, p.custom_properties);
            m.on("id", [](const List&, const std::string&) { return true; });  // inert historical field id: dropped
            m.run(first + 2, p.extra);
            m.require("at");
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        void property_members(Ctx& c, Members& m, std::vector<schematic::Property>& out) {
            m.on(
                "property",
                [&c, &out](const List& l, const std::string& at) {
                    auto p = property(c, l, at);
                    if (p) {
                        out.push_back(std::move(*p));
                    }
                    return p.has_value();
                },
                /*repeatable=*/true);
        }

        // --- graphics ------------------------------------------------------------------

        std::optional<schematic::Shape> shape_of(std::string_view head) {
            if (head == "polyline")
                return schematic::Shape::Polyline;
            if (head == "arc")
                return schematic::Shape::Arc;
            if (head == "circle")
                return schematic::Shape::Circle;
            if (head == "rectangle")
                return schematic::Shape::Rectangle;
            if (head == "bezier")
                return schematic::Shape::Bezier;
            if (head == "ellipse")
                return schematic::Shape::Ellipse;
            if (head == "ellipse_arc")
                return schematic::Shape::EllipseArc;
            return std::nullopt;
        }

        std::optional<schematic::LineEnding> line_ending(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a line-ending style")) {
                return std::nullopt;
            }
            schematic::LineEnding e;
            const auto style = keyword<schematic::LineEndingStyle>(c, l.args[0], path,
                                                                   {{"arrow", schematic::LineEndingStyle::Arrow},
                                                                    {"circle", schematic::LineEndingStyle::Circle},
                                                                    {"square", schematic::LineEndingStyle::Square},
                                                                    {"arrow_open", schematic::LineEndingStyle::ArrowOpen},
                                                                    {"none", schematic::LineEndingStyle::None}});
            if (!style) {
                return std::nullopt;
            }
            e.style = *style;
            Members m(c, l, path);
            m.number("length", e.length);
            m.number("width", e.width);
            stroke_member(c, m, e.stroke);
            m.run(1, e.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return e;
        }

        std::size_t xy_count(const std::vector<PathElement>& pts) {
            return static_cast<std::size_t>(std::ranges::count_if(pts, [](const PathElement& e) { return std::holds_alternative<Point>(e); }));
        }

        std::optional<schematic::Graphic> graphic(Ctx& c, const List& l, const std::string& path, schematic::Shape shape, Context where_) {
            schematic::Graphic g;
            g.shape = shape;
            g.is_private = leading_private(c, l);
            Members m(c, l, path);
            const auto point_member = [&](std::string name, std::optional<Point>& out) {
                m.on(std::move(name), [&c, &out](const List& p, const std::string& at) {
                    out = point(c, p, at);
                    return out.has_value();
                });
            };
            m.on("pts", [&](const List& p, const std::string& at) {
                g.pts = pts(c, p, at);
                return g.pts.has_value();
            });
            point_member("start", g.start);
            point_member("mid", g.mid);
            point_member("end", g.end);
            point_member("center", g.center);
            m.number("radius", g.radius);
            m.number("major_radius", g.major_radius);
            m.number("minor_radius", g.minor_radius);
            m.number("rotation_angle", g.rotation_angle);
            m.number("start_angle", g.start_angle);
            m.number("end_angle", g.end_angle);
            stroke_member(c, m, g.stroke);
            fill_member(c, m, g.fill);
            m.on("start_shape", [&](const List& v, const std::string& at) {
                g.start_shape = line_ending(c, v, at);
                return g.start_shape.has_value();
            });
            m.on("end_shape", [&](const List& v, const std::string& at) {
                g.end_shape = line_ending(c, v, at);
                return g.end_shape.has_value();
            });
            m.uuid(g.uuid);
            m.boolean("locked", g.locked, /*legacy=*/true);
            custom_properties(c, m, g.custom_properties);
            m.run(g.is_private ? 1 : 0, g.extra);
            switch (shape) {
                case schematic::Shape::Polyline:
                    m.require("pts");
                    if (g.pts && xy_count(*g.pts) < 2) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "a polyline needs two or more points");
                        m.invalidate();
                    }
                    break;
                case schematic::Shape::Bezier:
                    m.require("pts");
                    if (g.pts && xy_count(*g.pts) != 4) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "a bezier has exactly four points (start, two controls, end)");
                        m.invalidate();
                    }
                    break;
                case schematic::Shape::Arc:
                    m.require("start");
                    m.require("mid");
                    m.require("end");
                    break;
                case schematic::Shape::Circle:
                    m.require("center");
                    m.require("radius");
                    break;
                case schematic::Shape::Rectangle:
                    m.require("start");
                    m.require("end");
                    break;
                case schematic::Shape::EllipseArc:
                    m.require("start_angle");
                    m.require("end_angle");
                    [[fallthrough]];
                case schematic::Shape::Ellipse:
                    m.require("center");
                    m.require("major_radius");
                    m.require("minor_radius");
                    m.require("rotation_angle");
                    break;
            }
            if (where_ == Context::Sheet) {
                settle_uuid(c, m, g.uuid, schematic::versions::item_uuids, l, path);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return g;
        }

        // --- connectivity --------------------------------------------------------------

        std::optional<schematic::Wire> wire(Ctx& c, const List& l, const std::string& path) {
            schematic::Wire w;
            w.bus = l.head == "bus";
            Members m(c, l, path);
            m.on("pts", [&](const List& p, const std::string& at) {
                auto v = pts(c, p, at);
                if (!v) {
                    return false;
                }
                if (xy_count(*v) < 2) {
                    c.pc.report(ErrorCode::InvalidDimensions, where(at, p.position),
                                "a " + l.head + " needs two xy points, found " + std::to_string(xy_count(*v)));
                    return false;
                }
                w.pts = std::move(*v);
                return true;
            });
            stroke_member(c, m, w.stroke);
            m.uuid(w.uuid);
            m.boolean("locked", w.locked, /*legacy=*/true);
            custom_properties(c, m, w.custom_properties);
            m.run(0, w.extra);
            m.require("pts");
            settle_uuid(c, m, w.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return w;
        }

        std::optional<schematic::Junction> junction(Ctx& c, const List& l, const std::string& path) {
            schematic::Junction j;
            Members m(c, l, path);
            at_member(c, m, j.at, any_angle);
            m.number("diameter", j.diameter);
            m.on("color", [&](const List& v, const std::string& at) {
                j.color = color(c, v, at);
                return j.color.has_value();
            });
            m.uuid(j.uuid);
            m.boolean("locked", j.locked, /*legacy=*/true);
            custom_properties(c, m, j.custom_properties);
            m.run(0, j.extra);
            m.require("at");
            settle_uuid(c, m, j.uuid, schematic::versions::junction_uuid, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return j;
        }

        std::optional<schematic::NoConnect> no_connect(Ctx& c, const List& l, const std::string& path) {
            schematic::NoConnect n;
            Members m(c, l, path);
            at_member(c, m, n.at, any_angle);
            m.uuid(n.uuid);
            m.boolean("locked", n.locked, /*legacy=*/true);
            custom_properties(c, m, n.custom_properties);
            m.run(0, n.extra);
            m.require("at");
            settle_uuid(c, m, n.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return n;
        }

        std::optional<schematic::BusEntry> bus_entry(Ctx& c, const List& l, const std::string& path) {
            schematic::BusEntry b;
            Members m(c, l, path);
            at_member(c, m, b.at, any_angle);
            m.on("size", [&](const List& v, const std::string& at) {
                b.size = point(c, v, at);
                return b.size.has_value();
            });
            stroke_member(c, m, b.stroke);
            m.uuid(b.uuid);
            m.boolean("locked", b.locked, /*legacy=*/true);
            custom_properties(c, m, b.custom_properties);
            m.run(0, b.extra);
            m.require("at");
            settle_uuid(c, m, b.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        std::optional<schematic::TextKind> text_kind(std::string_view head) {
            if (head == "text")
                return schematic::TextKind::Text;
            if (head == "label")
                return schematic::TextKind::Label;
            if (head == "global_label")
                return schematic::TextKind::GlobalLabel;
            if (head == "hierarchical_label")
                return schematic::TextKind::HierarchicalLabel;
            if (head == "directive_label")
                return schematic::TextKind::DirectiveLabel;
            return std::nullopt;
        }

        std::optional<schematic::LabelShape> label_shape(Ctx& c, const Node& n, const std::string& path, bool extended) {
            if (extended) {
                return keyword<schematic::LabelShape>(c, n, path,
                                                      {{"input", schematic::LabelShape::Input},
                                                       {"output", schematic::LabelShape::Output},
                                                       {"bidirectional", schematic::LabelShape::Bidirectional},
                                                       {"tri_state", schematic::LabelShape::TriState},
                                                       {"passive", schematic::LabelShape::Passive},
                                                       {"dot", schematic::LabelShape::Dot},
                                                       {"round", schematic::LabelShape::Round},
                                                       {"diamond", schematic::LabelShape::Diamond},
                                                       {"rectangle", schematic::LabelShape::Rectangle}});
            }
            return keyword<schematic::LabelShape>(c, n, path,
                                                  {{"input", schematic::LabelShape::Input},
                                                   {"output", schematic::LabelShape::Output},
                                                   {"bidirectional", schematic::LabelShape::Bidirectional},
                                                   {"tri_state", schematic::LabelShape::TriState},
                                                   {"passive", schematic::LabelShape::Passive}});
        }

        std::optional<schematic::Text> text(Ctx& c, const List& l, const std::string& path, schematic::TextKind kind, Context where_) {
            const std::size_t first = leading_private(c, l) ? 1 : 0;
            if (!positional(c, l, path, first, "the text")) {
                return std::nullopt;
            }
            schematic::Text t;
            t.kind = kind;
            t.is_private = first == 1;
            t.text = overbar_text(c, l.args[first].atom().value);
            const bool shaped =
                kind == schematic::TextKind::GlobalLabel || kind == schematic::TextKind::HierarchicalLabel || kind == schematic::TextKind::DirectiveLabel;
            Members m(c, l, path);
            m.boolean("exclude_from_sim", t.exclude_from_sim, /*legacy=*/false);
            at_member(c, m, t.at, with_angle);
            if (shaped) {
                m.on("shape", [&](const List& s, const std::string& at) {
                    if (!arity(c, s, at, 1, 1)) {
                        return false;
                    }
                    t.shape = label_shape(c, s.args[0], at, /*extended=*/true);
                    return t.shape.has_value();
                });
            }
            if (kind == schematic::TextKind::DirectiveLabel) {
                m.number("length", t.length);
            }
            m.boolean("fields_autoplaced", t.fields_autoplaced, /*legacy=*/true);
            m.on("effects", [&](const List& e, const std::string& at) {
                // In library text a historical bare `hide` in the effects means hidden.
                t.effects = effects(c, e, at, /*schematic=*/true, /*bare_hide=*/where_ == Context::Library);
                return t.effects.has_value();
            });
            m.uuid(t.uuid);
            property_members(c, m, t.properties);
            m.boolean("locked", t.locked, /*legacy=*/true);
            custom_properties(c, m, t.custom_properties);
            m.run(first + 1, t.extra);
            m.require("at");
            if (shaped) {
                m.require("shape");
            }
            if (where_ == Context::Sheet) {
                settle_uuid(c, m, t.uuid, schematic::versions::item_uuids, l, path);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// Text boxes and table cells share most members.  Before 20220328 a text
        /// box used (start X Y) (end X Y); it becomes at = start with angle 0 (the
        /// legacy form has no rotation), size = end - start.
        template <class T>
        void box_members(Ctx& c, Members& m, T& b, std::optional<Point>& legacy_start, std::optional<Point>& legacy_end) {
            m.boolean("exclude_from_sim", b.exclude_from_sim, /*legacy=*/false);
            at_member(c, m, b.at, with_angle);
            size_member(c, m, b.size);
            margins_member(c, m, b.margins);
            fill_member(c, m, b.fill);
            effects_member(c, m, b.effects);
            m.uuid(b.uuid);
            if (c.version < (c.library ? symbol_library::versions::text_box_at_size : schematic::versions::text_box_at_size)) {
                m.on("start", [&c, &legacy_start](const List& v, const std::string& at) {
                    legacy_start = point(c, v, at);
                    return legacy_start.has_value();
                });
                m.on("end", [&c, &legacy_end](const List& v, const std::string& at) {
                    legacy_end = point(c, v, at);
                    return legacy_end.has_value();
                });
            }
        }

        template <class T>
        bool settle_box_geometry(Ctx& c, Members& m, T& b, const std::optional<Point>& start, const std::optional<Point>& end) {
            if (start && end) {
                b.at = Placement{start->x, start->y, 0.0};
                b.size = Size{end->x - start->x, end->y - start->y};
                return true;
            }
            (void)c;
            m.require("at");
            m.require("size");
            return m.valid();
        }

        std::optional<schematic::TextBox> text_box(Ctx& c, const List& l, const std::string& path, Context where_) {
            const std::size_t first = leading_private(c, l) ? 1 : 0;
            if (!positional(c, l, path, first, "the text")) {
                return std::nullopt;
            }
            schematic::TextBox b;
            b.is_private = first == 1;
            b.text = l.args[first].atom().value;
            Members m(c, l, path);
            std::optional<Point> start;
            std::optional<Point> end;
            box_members(c, m, b, start, end);
            stroke_member(c, m, b.stroke);
            m.boolean("locked", b.locked, /*legacy=*/true);
            custom_properties(c, m, b.custom_properties);
            m.run(first + 1, b.extra);
            settle_box_geometry(c, m, b, start, end);
            if (where_ == Context::Sheet) {
                settle_uuid(c, m, b.uuid, schematic::versions::item_uuids, l, path);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        std::optional<schematic::TableCell> table_cell(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            schematic::TableCell cell;
            cell.text = l.args[0].atom().value;
            Members m(c, l, path);
            std::optional<Point> start;
            std::optional<Point> end;
            box_members(c, m, cell, start, end);
            m.on("span", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 2, 2)) {
                    return false;
                }
                const auto cols = integer(c, v.args[0], at);
                const auto rows = integer(c, v.args[1], at);
                if (!cols || !rows) {
                    return false;
                }
                cell.span = schematic::CellSpan{*cols, *rows};
                return true;
            });
            m.run(1, cell.extra);
            settle_box_geometry(c, m, cell, start, end);
            settle_uuid(c, m, cell.uuid, schematic::versions::table_cell_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return cell;
        }

        std::optional<schematic::Table> table(Ctx& c, const List& l, const std::string& path) {
            schematic::Table t;
            Members m(c, l, path);
            m.integer("column_count", t.column_count);
            m.on("border", [&](const List& v, const std::string& at) {
                schematic::TableBorder b;
                Members bm(c, v, at);
                bm.boolean("external", b.external, /*legacy=*/false);
                bm.boolean("header", b.header, /*legacy=*/false);
                stroke_member(c, bm, b.stroke);
                bm.run(0, b.extra);
                if (!bm.valid()) {
                    return false;
                }
                t.border = std::move(b);
                return true;
            });
            m.on("separators", [&](const List& v, const std::string& at) {
                schematic::TableSeparators s;
                Members sm(c, v, at);
                sm.boolean("rows", s.rows, /*legacy=*/false);
                sm.boolean("cols", s.cols, /*legacy=*/false);
                stroke_member(c, sm, s.stroke);
                sm.run(0, s.extra);
                if (!sm.valid()) {
                    return false;
                }
                t.separators = std::move(s);
                return true;
            });
            const auto numbers = [&](std::string name, std::optional<std::vector<double>>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    std::vector<double> values;
                    for (const auto& a : v.args) {
                        const auto n = number(c, a, at);
                        if (!n) {
                            return false;
                        }
                        values.push_back(*n);
                    }
                    out = std::move(values);
                    return true;
                });
            };
            numbers("column_widths", t.column_widths);
            numbers("row_heights", t.row_heights);
            m.uuid(t.uuid);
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
            m.boolean("locked", t.locked, /*legacy=*/true);
            custom_properties(c, m, t.custom_properties);
            m.run(0, t.extra);
            m.require("cells");
            settle_uuid(c, m, t.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        bool is_base64(std::string_view text) {
            return !text.empty() && std::ranges::all_of(text, [](char ch) {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/' || ch == '=';
            });
        }

        /// The factor that preserves the displayed size of an image read from a file
        /// before 20260623, from the horizontal resolution its decoder reports:
        /// P / 300 through 20230121, P / Pold after.  std::nullopt when no decoder
        /// can read the image, whose stored scale is then kept.  A PNG `pHYs` with
        /// unit 0 (aspect ratio only) has no resolution, so P = Pold = 300.
        std::optional<double> image_scale_factor(std::int64_t version, const StringList& data) {
            std::string base64;
            for (const auto& chunk : data) {
                base64 += chunk;
            }
            const auto bytes = detail::decode_base64(base64);
            if (!bytes) {
                return std::nullopt;
            }
            const auto resolution = detail::image_resolution(*bytes);
            if (!resolution) {
                return std::nullopt;
            }
            // P is the corrected PPI; Pold the historical one, which truncated the
            // decoder's value to an integer before converting and rounding.
            const auto [ppi, old_ppi] = detail::image_ppi(resolution);
            if (version <= schematic::versions::image_fixed_ppi) {
                return static_cast<double>(ppi) / 300.0;
            }
            return static_cast<double>(ppi) / static_cast<double>(old_ppi);
        }

        std::optional<schematic::Image> image(Ctx& c, const List& l, const std::string& path) {
            schematic::Image img;
            Members m(c, l, path);
            at_member(c, m, img.at, without_angle);
            m.number("scale", img.scale);
            m.uuid(img.uuid);
            m.on("data", [&](const List& v, const std::string& at) {
                StringList chunks;
                for (const auto& a : v.args) {
                    if (!a.is_atom() || a.atom().quoted || !is_base64(a.atom().value)) {
                        c.pc.report(ErrorCode::InvalidValue, where(at, a.position()), "image data is unquoted base64 chunks, found " + describe(a));
                        return false;
                    }
                    chunks.push_back(a.atom().value);
                }
                img.data = std::move(chunks);
                return true;
            });
            m.boolean("locked", img.locked, /*legacy=*/true);
            custom_properties(c, m, img.custom_properties);
            m.run(0, img.extra);
            m.require("at");
            m.require("data");
            settle_uuid(c, m, img.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            if (c.version < schematic::versions::image_scale) {
                // A missing scale is 1, and a converted scale of exactly 1 is omitted.
                if (const auto factor = image_scale_factor(c.version, img.data)) {
                    const double converted = img.scale.value_or(1.0) * *factor;
                    img.scale = converted == 1.0 ? std::nullopt : std::optional(converted);
                }
            }
            return img;
        }

        std::optional<schematic::RuleArea> rule_area(Ctx& c, const List& l, const std::string& path) {
            schematic::RuleArea r;
            Members m(c, l, path);
            assembly_flags(m, r);
            m.boolean("locked", r.locked, /*legacy=*/true);
            m.on("polyline", [&](const List& v, const std::string& at) {
                auto g = graphic(c, v, at, schematic::Shape::Polyline, Context::Library);
                if (g) {
                    r.boundary = std::move(*g);
                }
                return g.has_value();
            });
            custom_properties(c, m, r.custom_properties);
            m.run(0, r.extra);
            m.require("polyline");  // exactly one: a second is a duplicate entry
            if (!m.valid()) {
                return std::nullopt;
            }
            return r;
        }

        std::optional<schematic::BusAlias> bus_alias(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "an alias name")) {
                return std::nullopt;
            }
            // Bus aliases kept the old overbar notation until 20210621.
            const bool old_overbar = c.version < schematic::versions::overbar_bus_alias;
            schematic::BusAlias b;
            b.name = l.args[0].atom().value;
            if (old_overbar) {
                b.name = convert_overbar(b.name, /*library=*/false);
            }
            Members m(c, l, path);
            m.on("members", [&](const List& v, const std::string& at) {
                auto list = string_list(c, v, at);
                if (list) {
                    b.members = std::move(*list);
                    if (old_overbar) {
                        for (auto& member : b.members) {
                            member = convert_overbar(member, /*library=*/false);
                        }
                    }
                }
                return list.has_value();
            });
            m.run(1, b.extra);
            m.require("members");
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        std::optional<schematic::NetChain> net_chain(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a chain name")) {
                return std::nullopt;
            }
            schematic::NetChain n;
            n.name = l.args[0].atom().value;
            Members m(c, l, path);
            const auto end = [&](std::string name, std::optional<schematic::NetChainEnd>& out) {
                m.on(std::move(name), [&c, &out](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 2, 2)) {
                        return false;
                    }
                    out = schematic::NetChainEnd{v.args[0].atom().value, v.args[1].atom().value};
                    return true;
                });
            };
            end("from", n.from);
            end("to", n.to);
            m.string("net_class", n.net_class);
            m.on("color", [&](const List& v, const std::string& at) {
                n.color = color(c, v, at);
                return n.color.has_value();
            });
            m.strings("nets", n.nets);
            m.run(1, n.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return n;
        }

        // --- instances -----------------------------------------------------------------

        bool valid_instance_path(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a UUID path")) {
                return false;
            }
            if (!l.args[0].atom().value.starts_with("/")) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.args[0].position()), "instance path \"" + l.args[0].atom().value + "\" must begin with '/'");
                return false;
            }
            return true;
        }

        /// A variant list under an instance path is kept verbatim, except that
        /// before 20260306 its `in_bom` bit had the inverse meaning: it is inverted.
        void variant_members(Ctx& c, Members& m, Extra& extra) {
            m.on(
                "variant",
                [&c, &extra](const List& v, const std::string& at) {
                    if (c.version >= schematic::versions::variant_bom_semantics) {
                        extra.push_back(Node(v));
                        return true;
                    }
                    List converted = v;
                    for (auto& member : converted.args) {
                        if (member.is_list() && member.list().head == "in_bom") {
                            auto& flag = std::get<List>(member.value);
                            const auto old = boolean(c, flag, at + "/in_bom", /*legacy=*/false);
                            if (!old) {
                                return false;
                            }
                            flag.args[0] = Node(sexpr::Atom::symbol(*old ? "no" : "yes"));
                        }
                    }
                    extra.push_back(Node(std::move(converted)));
                    return true;
                },
                /*repeatable=*/true);
        }

        std::optional<schematic::SymbolInstance> symbol_instance(Ctx& c, const List& l, const std::string& path) {
            if (!valid_instance_path(c, l, path)) {
                return std::nullopt;
            }
            schematic::SymbolInstance s;
            s.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.string("reference", s.reference);
            m.integer("unit", s.unit);
            variant_members(c, m, s.extra);
            m.run(1, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        std::optional<schematic::SheetInstance> sheet_instance(Ctx& c, const List& l, const std::string& path) {
            if (!valid_instance_path(c, l, path)) {
                return std::nullopt;
            }
            schematic::SheetInstance s;
            s.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.string("page", s.page);
            variant_members(c, m, s.extra);
            m.run(1, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        template <class Path, class Parse>
        std::optional<std::vector<schematic::InstanceProject<Path>>> instances(Ctx& c, const List& l, const std::string& path, Parse parse_path) {
            std::vector<schematic::InstanceProject<Path>> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (!n.is_list() || n.list().head != "project") {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()), "(instances ...) contains (project ...) records, found " + describe(n));
                    return std::nullopt;
                }
                const List& p = n.list();
                const std::string at = path + "/project[" + std::to_string(index++) + "]";
                if (!positional(c, p, at, 0, "a project name")) {
                    return std::nullopt;
                }
                schematic::InstanceProject<Path> project;
                project.name = p.args[0].atom().value;
                Members m(c, p, at);
                m.on(
                    "path",
                    [&](const List& v, const std::string& vp) {
                        auto entry = parse_path(c, v, vp);
                        if (entry) {
                            project.paths.push_back(std::move(*entry));
                        }
                        return entry.has_value();
                    },
                    /*repeatable=*/true);
                m.run(1, project.extra);
                if (!m.valid()) {
                    return std::nullopt;
                }
                out.push_back(std::move(project));
            }
            return out;
        }

        // --- symbols and sheets --------------------------------------------------------

        /// `(default_instance (reference R) (unit N) (value V) (footprint F))` on a
        /// placed symbol from 20220404.
        struct DefaultInstance {
            std::optional<std::string> reference;
            std::optional<std::int64_t> unit;
            std::optional<std::string> value;
            std::optional<std::string> footprint;
        };

        std::optional<DefaultInstance> default_instance(Ctx& c, const List& l, const std::string& path) {
            DefaultInstance d;
            Members m(c, l, path);
            m.string("reference", d.reference);
            m.integer("unit", d.unit);
            m.string("value", d.value);
            m.string("footprint", d.footprint);
            Extra unexpected;
            m.run(0, unexpected);
            if (!m.valid()) {
                return std::nullopt;
            }
            return d;
        }

        /// Before 20221126 a symbol's instance entries also carried `value` and
        /// `footprint`: they move to the symbol's Value and Footprint fields.
        void move_instance_fields(Ctx& c, schematic::Symbol& s, const std::string& path) {
            for (auto& project : *s.instances) {
                for (auto& entry : project.paths) {
                    Extra kept;
                    for (auto& node : entry.extra) {
                        if (node.is_list() && (node.list().head == "value" || node.list().head == "footprint")) {
                            const List& field = node.list();
                            if (auto text = single_string(c, field, path + "/instances/" + field.head)) {
                                if (field.head == "value") {
                                    set_field(s, "Value", value_text(c, std::move(*text)));
                                } else {
                                    set_field(s, "Footprint", untilde(c, std::move(*text)));
                                }
                                continue;
                            }
                        }
                        kept.push_back(std::move(node));
                    }
                    entry.extra = std::move(kept);
                }
            }
        }

        std::optional<schematic::SymbolPin> symbol_pin(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a pin number")) {
                return std::nullopt;
            }
            schematic::SymbolPin pin;
            pin.number = l.args[0].atom().value;
            Members m(c, l, path);
            m.uuid(pin.uuid);
            m.string("alternate", pin.alternate);
            Extra unexpected;
            m.run(1, unexpected);
            if (!unexpected.empty() && m.valid()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, unexpected.front().position()),
                            "a placed pin is exactly (pin NUMBER (uuid U) [(alternate NAME)]); found " + describe(unexpected.front()));
                m.invalidate();
            }
            if (c.version == schematic::versions::untrusted_pin_uuids) {
                // This version duplicated the parent symbol's UUID into its pins: the
                // placed pin gets a fresh identity of its own (not a library-pin UUID).
                pin.uuid = new_uuid();
            }
            settle_uuid(c, m, pin.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return pin;
        }

        std::optional<schematic::Symbol> symbol(Ctx& c, const List& l, const std::string& path) {
            schematic::Symbol s;
            Members m(c, l, path);
            m.string("lib_name", s.lib_name);
            m.on("lib_id", [&](const List& v, const std::string& at) {
                auto id = single_string(c, v, at);
                if (id) {
                    s.lib_id = std::move(*id);
                }
                return id.has_value();
            });
            at_member(c, m, s.at, with_angle);
            m.integer("unit", s.unit);
            m.integer("body_style", s.body_style);
            m.on("mirror", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 2)) {
                    return false;
                }
                schematic::Mirror mirror;
                for (const auto& a : v.args) {
                    const auto axis = keyword<char>(c, a, at, {{"x", 'x'}, {"y", 'y'}});
                    if (!axis) {
                        return false;
                    }
                    bool& flag = *axis == 'x' ? mirror.x : mirror.y;
                    if (flag) {
                        c.pc.report(ErrorCode::DuplicateEntry, where(at, v.position), "a mirror axis is given twice");
                        return false;
                    }
                    flag = true;
                }
                s.mirror = mirror;
                return true;
            });
            assembly_flags(m, s);
            m.boolean("in_pos_files", s.in_pos_files, /*legacy=*/false);
            m.boolean("fields_autoplaced", s.fields_autoplaced, /*legacy=*/true);
            m.uuid(s.uuid);
            property_members(c, m, s.properties);
            m.on(
                "pin",
                [&](const List& v, const std::string& at) {
                    auto pin = symbol_pin(c, v, at);
                    if (pin) {
                        s.pins.push_back(std::move(*pin));
                    }
                    return pin.has_value();
                },
                /*repeatable=*/true);
            m.on("instances", [&](const List& v, const std::string& at) {
                s.instances = instances<schematic::SymbolInstance>(c, v, at, symbol_instance);
                return s.instances.has_value();
            });
            std::optional<DefaultInstance> default_inst;
            if (c.version < schematic::versions::current) {
                m.on("default_instance", [&](const List& v, const std::string& at) {
                    default_inst = default_instance(c, v, at);
                    return default_inst.has_value();
                });
            }
            custom_properties(c, m, s.custom_properties);
            m.run(0, s.extra);
            m.require("lib_id");
            m.require("at");
            if (default_inst) {
                // Copied to the symbol's own fields; not written in the current format.
                if (default_inst->reference) {
                    set_field(s, "Reference", untilde(c, *default_inst->reference));
                }
                if (default_inst->unit) {
                    s.unit = default_inst->unit;
                }
                if (default_inst->value) {
                    set_field(s, "Value", value_text(c, *default_inst->value));
                }
                if (default_inst->footprint) {
                    set_field(s, "Footprint", untilde(c, *default_inst->footprint));
                }
            }
            if (c.version < schematic::versions::instance_value_footprint && s.instances) {
                move_instance_fields(c, s, path);
            }
            if (c.version >= schematic::versions::current) {
                // Required in current writer output.
                static constexpr std::array<std::string_view, 7> required = {"unit",         "body_style", "exclude_from_sim", "in_bom", "on_board",
                                                                             "in_pos_files", "dnp"};
                for (const std::string_view member : required) {
                    m.require(member);
                }
            }
            settle_uuid(c, m, s.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        std::optional<schematic::SheetPin> sheet_pin(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the pin text") || !positional(c, l, path, 1, "a pin shape")) {
                return std::nullopt;
            }
            schematic::SheetPin pin;
            pin.text = overbar_text(c, l.args[0].atom().value);
            const auto shape = label_shape(c, l.args[1], path, /*extended=*/false);
            if (!shape) {
                return std::nullopt;
            }
            pin.shape = *shape;
            Members m(c, l, path);
            at_member(c, m, pin.at, with_angle);
            m.uuid(pin.uuid);
            effects_member(c, m, pin.effects);
            m.run(2, pin.extra);
            m.require("at");
            settle_uuid(c, m, pin.uuid, schematic::versions::item_uuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return pin;
        }

        std::optional<schematic::Sheet> sheet(Ctx& c, const List& l, const std::string& path) {
            schematic::Sheet s;
            Members m(c, l, path);
            at_member(c, m, s.at, without_angle);
            size_member(c, m, s.size);
            assembly_flags(m, s);
            m.boolean("fields_autoplaced", s.fields_autoplaced, /*legacy=*/true);
            stroke_member(c, m, s.stroke);
            fill_member(c, m, s.fill);
            m.uuid(s.uuid);
            property_members(c, m, s.properties);
            m.on(
                "pin",
                [&](const List& v, const std::string& at) {
                    auto pin = sheet_pin(c, v, at);
                    if (pin) {
                        s.pins.push_back(std::move(*pin));
                    }
                    return pin.has_value();
                },
                /*repeatable=*/true);
            m.on("instances", [&](const List& v, const std::string& at) {
                s.instances = instances<schematic::SheetInstance>(c, v, at, sheet_instance);
                return s.instances.has_value();
            });
            custom_properties(c, m, s.custom_properties);
            m.run(0, s.extra);
            m.require("at");
            m.require("size");
            settle_uuid(c, m, s.uuid, schematic::versions::item_uuids, l, path);
            if (c.version == schematic::versions::oldest) {
                // The first format wrote incorrect field ids: its first two fields
                // are the sheet name and file.
                if (!s.properties.empty()) {
                    s.properties[0].name = "Sheetname";
                }
                if (s.properties.size() > 1) {
                    s.properties[1].name = "Sheetfile";
                }
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        // --- library symbols -----------------------------------------------------------

        std::optional<schematic::PinElectricalType> pin_type(Ctx& c, const Node& n, const std::string& path) {
            return keyword<schematic::PinElectricalType>(c, n, path,
                                                         {{"input", schematic::PinElectricalType::Input},
                                                          {"output", schematic::PinElectricalType::Output},
                                                          {"bidirectional", schematic::PinElectricalType::Bidirectional},
                                                          {"tri_state", schematic::PinElectricalType::TriState},
                                                          {"passive", schematic::PinElectricalType::Passive},
                                                          {"unspecified", schematic::PinElectricalType::Unspecified},
                                                          {"power_in", schematic::PinElectricalType::PowerIn},
                                                          {"power_out", schematic::PinElectricalType::PowerOut},
                                                          {"open_collector", schematic::PinElectricalType::OpenCollector},
                                                          {"open_emitter", schematic::PinElectricalType::OpenEmitter},
                                                          {"free", schematic::PinElectricalType::Free},
                                                          {"no_connect", schematic::PinElectricalType::NoConnect},
                                                          {"unconnected", schematic::PinElectricalType::NoConnect}});  // legacy spelling
        }

        std::optional<schematic::PinGraphicStyle> pin_style(Ctx& c, const Node& n, const std::string& path) {
            return keyword<schematic::PinGraphicStyle>(c, n, path,
                                                       {{"line", schematic::PinGraphicStyle::Line},
                                                        {"inverted", schematic::PinGraphicStyle::Inverted},
                                                        {"clock", schematic::PinGraphicStyle::Clock},
                                                        {"inverted_clock", schematic::PinGraphicStyle::InvertedClock},
                                                        {"input_low", schematic::PinGraphicStyle::InputLow},
                                                        {"clock_low", schematic::PinGraphicStyle::ClockLow},
                                                        {"output_low", schematic::PinGraphicStyle::OutputLow},
                                                        {"edge_clock_high", schematic::PinGraphicStyle::EdgeClockHigh},
                                                        {"non_logic", schematic::PinGraphicStyle::NonLogic}});
        }

        std::optional<schematic::PinText> pin_text(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            schematic::PinText t;
            t.text = overbar_text(c, untilde(c, l.args[0].atom().value));
            Members m(c, l, path);
            effects_member(c, m, t.effects);
            m.run(1, t.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// Bare `hide` is the historical form in pin_names, pin_numbers and library
        /// pins before 20241004.
        bool legacy_hide(const Ctx& c) {
            return c.version < (c.library ? symbol_library::versions::normalized_hide : schematic::versions::normalized_hide);
        }

        /// Pin numbers are opaque when read, but an older `[...]` number the current
        /// stacked-pin notation would read differently is respelled with its
        /// escapes: before 20250901 it is one literal number, which becomes a
        /// one-item stacked list with `[`, `]`, `,`, `-` and `\` escaped; before
        /// 20260622 a backslash in it was literal, and is escaped.
        std::string upgrade_pin_number(const Ctx& c, std::string number) {
            if (c.version >= symbol_library::versions::stacked_pin_escapes || number.size() < 2 || !number.starts_with('[') || !number.ends_with(']')) {
                return number;
            }
            const bool literal = c.version < symbol_library::versions::stacked_pins;
            std::string out;
            out.reserve(number.size() + 4);
            if (literal) {
                out += '[';
            }
            for (const char ch : number) {
                if (ch == '\\' || (literal && std::string_view("[],-").find(ch) != std::string_view::npos)) {
                    out += '\\';
                }
                out += ch;
            }
            if (literal) {
                out += ']';
            }
            return out;
        }

        std::optional<schematic::LibPin> lib_pin(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "an electrical type") || !positional(c, l, path, 1, "a graphical style")) {
                return std::nullopt;
            }
            schematic::LibPin pin;
            const auto type = pin_type(c, l.args[0], path);
            const auto style = pin_style(c, l.args[1], path);
            if (!type || !style) {
                return std::nullopt;
            }
            pin.type = *type;
            pin.style = *style;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) {
                pin.at = placement_with_angle(c, v, at);
                return pin.at.has_value();
            });
            m.number("length", pin.length);
            m.on("name", [&](const List& v, const std::string& at) {
                pin.name = pin_text(c, v, at);
                return pin.name.has_value();
            });
            m.on("number", [&](const List& v, const std::string& at) {
                pin.number = pin_text(c, v, at);
                return pin.number.has_value();
            });
            m.boolean("hide", pin.hide, legacy_hide(c));
            m.on(
                "alternate",
                [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 3, 3)) {
                        return false;
                    }
                    const auto at_type = pin_type(c, v.args[1], at);
                    const auto at_style = pin_style(c, v.args[2], at);
                    if (!at_type || !at_style) {
                        return false;
                    }
                    pin.alternates.push_back(schematic::PinAlternate{v.args[0].atom().value, *at_type, *at_style});
                    return true;
                },
                /*repeatable=*/true);
            custom_properties(c, m, pin.custom_properties);  // library pins have no UUID: one is kept as unknown
            m.run(2, pin.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            if (c.library && pin.number) {
                pin.number->text = upgrade_pin_number(c, std::move(pin.number->text));
            }
            return pin;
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

        /// Whether a symbol-library `arc` uses the representation before 20211014:
        /// `(radius (at CX CY) (length R) (angles START END))` with the endpoints,
        /// identified by `length` or `angles`; in a schematic's cache, at any
        /// version.
        bool legacy_arc(const Ctx& c, const List& l) {
            // A library is selected by its version; a schematic's cache by the form.
            if (l.head != "arc" || (c.library && c.version >= symbol_library::versions::modern_arcs)) {
                return false;
            }
            const auto ri = child_index(l, "radius");
            if (!ri) {
                return false;
            }
            const List& radius = l.args[*ri].list();
            return child_index(radius, "length").has_value() || child_index(radius, "angles").has_value();
        }

        /// `(HEAD X Y)` among the children of `l`, without reporting.
        std::optional<Point> quiet_point(const List& l, std::string_view head) {
            const auto i = child_index(l, head);
            if (!i) {
                return std::nullopt;
            }
            const List& p = l.args[*i].list();
            if (p.args.size() != 2 || !p.args[0].is_atom() || !p.args[1].is_atom() || p.args[0].atom().quoted || p.args[1].atom().quoted ||
                !sexpr::is_number(p.args[0].atom().value) || !sexpr::is_number(p.args[1].atom().value)) {
                return std::nullopt;
            }
            const auto value = [](const std::string& text) {
                double v = 0.0;
                const std::string_view t = text.front() == '+' ? std::string_view(text).substr(1) : std::string_view(text);
                const auto r = std::from_chars(t.data(), t.data() + t.size(), v);
                return r.ec == std::errc{} && std::isfinite(v) ? std::optional(v) : std::nullopt;
            };
            const auto x = value(p.args[0].atom().value);
            const auto y = value(p.args[1].atom().value);
            if (!x || !y) {
                return std::nullopt;
            }
            return Point{*x, *y};
        }

        /// A legacy library arc in the current representation.  The coordinates are
        /// first rounded to 1e-6 mm.  On the circle about C with radius |CE|, in the
        /// positive (counter-clockwise, Y-up) direction, the sweep from E to S is
        /// selected, or the sweep from S to E when that one exceeds 180 degrees (at
        /// exactly 180 degrees E to S is kept); the midpoint lies halfway along it,
        /// rounded to 1e-6 mm.  `start` and `end` keep their rounded values; `length`
        /// and `angles` play no part, and the radii are not compared.  std::nullopt
        /// when C, S or E is missing, C equals S or E, or S and E have the same
        /// radial direction (a zero sweep).
        std::optional<List> upgrade_legacy_arc(const List& arc) {
            const auto round = [](double v) {
                return std::round(v * 1e6) / 1e6;
            };
            const auto ri = child_index(arc, "radius");
            const auto s = quiet_point(arc, "start");
            const auto e = quiet_point(arc, "end");
            const auto centre = quiet_point(arc.args[*ri].list(), "at");
            if (!s || !e || !centre) {
                return std::nullopt;
            }
            const Point c{round(centre->x), round(centre->y)};
            const Point start{round(s->x), round(s->y)};
            const Point end{round(e->x), round(e->y)};
            const double sx = start.x - c.x;
            const double sy = start.y - c.y;
            const double ex = end.x - c.x;
            const double ey = end.y - c.y;
            const double rs = std::hypot(sx, sy);
            const double r = std::hypot(ex, ey);
            if (r == 0.0 || rs == 0.0) {
                return std::nullopt;
            }
            const double cross = ex * sy - ey * sx;  // > 0: the sweep from E to S is under 180 degrees
            const double dot = ex * sx + ey * sy;
            double mx = 0.0;
            double my = 0.0;
            if (cross == 0.0) {
                if (dot > 0.0) {
                    return std::nullopt;  // a zero sweep
                }
                mx = -ey / r;  // exactly 180 degrees: E to S, a quarter turn on from E
                my = ex / r;
            } else {
                // Either way the selected sweep is under 180 degrees, bisected by
                // the sum of the two unit vectors.
                mx = sx / rs + ex / r;
                my = sy / rs + ey / r;
                const double n = std::hypot(mx, my);
                mx /= n;
                my /= n;
            }
            List out = arc;
            const auto set_point = [&out](std::string_view head, const Point& p) {
                List& l = std::get<List>(out.args[*child_index(out, head)].value);
                List rounded(l.head);
                rounded.position = l.position;
                rounded.number(p.x);
                rounded.number(p.y);
                l = std::move(rounded);
            };
            set_point("start", start);
            set_point("end", end);
            List mid("mid");
            mid.position = arc.args[*ri].position();
            mid.number(round(c.x + r * mx));
            mid.number(round(c.y + r * my));
            out.args[*ri] = Node(std::move(mid));
            return out;
        }

        /// A library-symbol shape, in a library or a schematic's cache: one without
        /// a stroke has the default stroke (0.1524 mm, type default).
        std::optional<schematic::Graphic> library_shape(Ctx& c, const List& l, const std::string& path, schematic::Shape shape) {
            auto g = graphic(c, l, path, shape, Context::Library);
            if (g && !g->stroke) {
                g->stroke = Stroke{.width = default_shape_stroke_width, .type = StrokeType::Default, .color = {}, .extra = {}};
            }
            return g;
        }

        /// Graphics, text, text boxes and pins, appended to `items` in order.  A
        /// legacy library arc is converted to the current representation; one that
        /// cannot be is kept verbatim and blocks writing.
        template <class Item>
        void draw_item_members(Ctx& c, Members& m, std::vector<Item>& items) {
            static constexpr std::array<std::string_view, 7> shapes = {"polyline", "arc", "circle", "rectangle", "bezier", "ellipse", "ellipse_arc"};
            for (const std::string_view head : shapes) {
                m.on(
                    std::string(head),
                    [&c, &items](const List& v, const std::string& at) {
                        if (legacy_arc(c, v)) {
                            const auto upgraded = upgrade_legacy_arc(v);
                            if (!upgraded) {
                                block_upgrade(c, at, v.position,
                                              "a legacy arc (before format " + std::to_string(symbol_library::versions::modern_arcs) +
                                                  ") whose centre and endpoints define no arc");
                                items.emplace_back(Node(v));
                                return true;
                            }
                            bind_item<Item, schematic::Graphic>(c, items, Node(v), [&] { return library_shape(c, *upgraded, at, schematic::Shape::Arc); });
                            return true;
                        }
                        bind_item<Item, schematic::Graphic>(c, items, Node(v), [&] { return library_shape(c, v, at, *shape_of(v.head)); });
                        return true;
                    },
                    true);
            }
            m.on(
                "text",
                [&c, &items](const List& v, const std::string& at) {
                    // Graphic text does not validly carry these: such a text is kept
                    // whole, never partially typed.
                    static constexpr std::array<std::string_view, 5> extensions = {"uuid", "locked", "exclude_from_sim", "fields_autoplaced", "property"};
                    if (std::ranges::any_of(extensions, [&v](std::string_view h) { return child_index(v, h).has_value(); })) {
                        items.emplace_back(Node(v));
                        return true;
                    }
                    bind_item<Item, schematic::Text>(c, items, Node(v), [&] { return text(c, v, at, schematic::TextKind::Text, Context::Library); });
                    return true;
                },
                true);
            m.on(
                "text_box",
                [&c, &items](const List& v, const std::string& at) {
                    bind_item<Item, schematic::TextBox>(c, items, Node(v), [&] { return text_box(c, v, at, Context::Library); });
                    return true;
                },
                true);
            m.on(
                "pin",
                [&c, &items](const List& v, const std::string& at) {
                    bind_item<Item, schematic::LibPin>(c, items, Node(v), [&] { return lib_pin(c, v, at); });
                    return true;
                },
                true);
        }

        std::optional<schematic::LibSymbolBody> body(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a body name")) {
                return std::nullopt;
            }
            schematic::LibSymbolBody b;
            b.name = symbol_name(c, l.args[0].atom().value);
            Members m(c, l, path);
            if (c.library) {
                m.string("unit_name", b.unit_name);
            }
            draw_item_members(c, m, b.items);
            if (c.library) {
                // Fields are symbol-level: one in a body is invalid (kept leniently).
                m.on(
                    "property",
                    [&c](const List& v, const std::string& at) {
                        c.pc.report(ErrorCode::InvalidValue, where(at, v.position),
                                    "a field (property) is not valid inside a body; fields belong to the symbol");
                        return false;
                    },
                    true);
            }
            m.run(1, [&b](const Node& n) { b.items.emplace_back(n); });
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        /// `(jumper_pin_groups (PIN-NUMBER ...) ...)`.  The groups are lists without
        /// a head keyword: a group beginning with a quoted pin number is read with an
        /// empty head, one beginning with an unquoted pin number has it as its head.
        std::optional<std::vector<StringList>> jumper_pin_groups(Ctx& c, const List& l, const std::string& path) {
            std::vector<StringList> out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + std::to_string(i);
                if (!n.is_list()) {
                    c.pc.report(ErrorCode::InvalidValue, where(at, n.position()),
                                "(jumper_pin_groups ...) contains lists of pin numbers, found " + describe(n));
                    return std::nullopt;
                }
                const List& g = n.list();
                if (!arity(c, g, at, 0, g.args.size())) {
                    return std::nullopt;
                }
                StringList group;
                if (!g.head.empty()) {
                    group.push_back(g.head);
                }
                for (const auto& a : g.args) {
                    group.push_back(a.atom().value);
                }
                if (group.empty()) {
                    c.pc.report(ErrorCode::InvalidDimensions, where(at, g.position), "a jumper pin group lists one or more pin numbers");
                    return std::nullopt;
                }
                out.push_back(std::move(group));
            }
            return out;
        }

        std::optional<schematic::AssociatedFootprints> associated_footprints(Ctx& c, const List& l, const std::string& path) {
            schematic::AssociatedFootprints out;
            Members m(c, l, path);
            m.on(
                "footprint",
                [&](const List& v, const std::string& at) {
                    if (!positional(c, v, at, 0, "a footprint library identifier")) {
                        return false;
                    }
                    schematic::AssociatedFootprint f;
                    f.footprint = v.args[0].atom().value;
                    Members fm(c, v, at);
                    fm.string("map", f.map);
                    fm.run(1, f.extra);
                    if (!fm.valid()) {
                        return false;
                    }
                    out.footprints.push_back(std::move(f));
                    return true;
                },
                /*repeatable=*/true);
            m.run(0, out.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return out;
        }

        std::optional<schematic::SymbolPinMaps> pin_maps(Ctx& c, const List& l, const std::string& path) {
            schematic::SymbolPinMaps out;
            Members m(c, l, path);
            m.on(
                "pin_map",
                [&](const List& v, const std::string& at) {
                    if (!positional(c, v, at, 0, "a pin map name")) {
                        return false;
                    }
                    schematic::SymbolPinMap map;
                    map.name = v.args[0].atom().value;
                    Members mm(c, v, at);
                    mm.on(
                        "entry",
                        [&](const List& e, const std::string& eat) {
                            if (!arity(c, e, eat, 2, 2)) {
                                return false;
                            }
                            map.entries.push_back(schematic::SymbolPinMapEntry{e.args[0].atom().value, e.args[1].atom().value});
                            return true;
                        },
                        /*repeatable=*/true);
                    mm.run(1, map.extra);
                    if (!mm.valid()) {
                        return false;
                    }
                    // Map names are unique: a later list of the same name replaces
                    // the earlier one's contents, in the earlier one's place.
                    const auto earlier = std::ranges::find(out.maps, map.name, &schematic::SymbolPinMap::name);
                    if (earlier != out.maps.end()) {
                        *earlier = std::move(map);
                    } else {
                        out.maps.push_back(std::move(map));
                    }
                    return true;
                },
                /*repeatable=*/true);
            m.run(0, out.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return out;
        }

        std::optional<std::vector<schematic::EmbeddedFileEntry>> embedded_files(Ctx& c, const List& l, const std::string& path);

        /// The members only the symbol-library specification gives layouts for.
        /// A derived symbol's canonical members are only the associations, pin maps
        /// and embedded resources among them.
        void library_members(Ctx& c, Members& m, schematic::LibSymbol& s, bool derived) {
            m.on("associated_footprints", [&](const List& v, const std::string& at) {
                s.associated_footprints = associated_footprints(c, v, at);
                return s.associated_footprints.has_value();
            });
            m.on("pin_maps", [&](const List& v, const std::string& at) {
                s.pin_maps = pin_maps(c, v, at);
                return s.pin_maps.has_value();
            });
            m.boolean("embedded_fonts", s.embedded_fonts, /*legacy=*/false);
            m.on("embedded_files", [&](const List& v, const std::string& at) {
                s.embedded_files = embedded_files(c, v, at);  // old checksums are kept verbatim
                return s.embedded_files.has_value();
            });
            if (derived) {
                return;
            }
            m.on("jumper_pin_groups", [&](const List& v, const std::string& at) {
                s.jumper_pin_groups = jumper_pin_groups(c, v, at);
                return s.jumper_pin_groups.has_value();
            });
        }

        /// Validate a local symbol name: nonempty, without `<`, `>`, `"`, `\`, `:`,
        /// tab, CR or LF.
        bool check_symbol_name(Ctx& c, const std::string& name, std::string_view what, const List& l, const std::string& path) {
            if (is_canonical_symbol_name(name)) {
                return true;
            }
            c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                        std::string(what) + " \"" + name + "\" is not a valid symbol name (nonempty, without < > \" \\ : tab, CR or LF)");
            return false;
        }

        std::optional<schematic::LibSymbol> lib_symbol(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a library identifier")) {
                return std::nullopt;
            }
            schematic::LibSymbol s;
            s.lib_id = symbol_name(c, l.args[0].atom().value);
            // A library reads a qualified `Lib:Part` as its local name `Part`; `Lib:`
            // is an external lookup nickname.  Bodies named after the qualified name
            // are renamed with it.
            std::string qualified;
            if (const auto colon = s.lib_id.find(':'); c.library && colon != std::string::npos) {
                qualified = s.lib_id;
                s.lib_id.erase(0, colon + 1);
            }
            if (c.library && !check_symbol_name(c, s.lib_id, "symbol name", l, path)) {
                return std::nullopt;
            }
            const bool derived = c.library && child_index(l, "extends").has_value();
            Members m(c, l, path);
            m.on("extends", [&](const List& v, const std::string& at) {
                s.extends = single_string(c, v, at);
                if (s.extends) {
                    s.extends = symbol_name(c, std::move(*s.extends));
                    if (c.library && !check_symbol_name(c, *s.extends, "the parent name", v, at)) {
                        return false;
                    }
                }
                return s.extends.has_value();
            });
            m.on(
                "property",
                [&c, &s](const List& v, const std::string& at) {
                    bind_item<schematic::LibSymbolItem, schematic::Property>(c, s.items, Node(v), [&] { return property(c, v, at); });
                    return true;
                },
                true);
            // The assembly and simulation flags have their ordinary meaning on a
            // derived symbol too.
            m.boolean("exclude_from_sim", s.exclude_from_sim, /*legacy=*/false);
            m.boolean("in_bom", s.in_bom, /*legacy=*/false);
            m.boolean("on_board", s.on_board, /*legacy=*/false);
            m.boolean("in_pos_files", s.in_pos_files, /*legacy=*/false);
            std::vector<schematic::LibBodyItem> root_items;
            if (c.library) {
                library_members(c, m, s, derived);
            }
            // A derived symbol's other members are non-canonical extension material:
            // kept verbatim in place, never applied.
            if (!derived) {
                m.on("power", [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 0, 1)) {
                        return false;
                    }
                    if (v.args.empty()) {
                        s.power = schematic::PowerKind::Global;  // (power) with no value means global
                        return true;
                    }
                    s.power =
                        keyword<schematic::PowerKind>(c, v.args[0], at, {{"global", schematic::PowerKind::Global}, {"local", schematic::PowerKind::Local}});
                    return s.power.has_value();
                });
                m.on("pin_names", [&](const List& v, const std::string& at) {
                    schematic::PinNames pn;
                    Members pm(c, v, at);
                    pm.number("offset", pn.offset);
                    pm.boolean("hide", pn.hide, legacy_hide(c));
                    pm.run(0, pn.extra);
                    if (!pm.valid()) {
                        return false;
                    }
                    s.pin_names = std::move(pn);
                    return true;
                });
                m.on("pin_numbers", [&](const List& v, const std::string& at) {
                    schematic::PinNumbers pn;
                    Members pm(c, v, at);
                    pm.boolean("hide", pn.hide, legacy_hide(c));
                    pm.run(0, pn.extra);
                    if (!pm.valid()) {
                        return false;
                    }
                    s.pin_numbers = std::move(pn);
                    return true;
                });
                m.on("body_styles", [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 0, v.args.size())) {
                        return false;
                    }
                    schematic::BodyStyles styles;
                    std::size_t first = 0;
                    if (!v.args.empty() && !v.args[0].atom().quoted && v.args[0].atom().value == "demorgan") {
                        styles.demorgan = true;
                        first = 1;
                    }
                    for (std::size_t i = first; i < v.args.size(); ++i) {
                        styles.names.push_back(v.args[i].atom().value);
                    }
                    s.body_styles = std::move(styles);
                    return true;
                });
                m.boolean("duplicate_pin_numbers_are_jumpers", s.duplicate_pin_numbers_are_jumpers, /*legacy=*/false);
                draw_item_members(c, m, root_items);  // compatible input: items outside any body
                m.on(
                    "symbol",
                    [&c, &s](const List& v, const std::string& at) {
                        bind_item<schematic::LibSymbolItem, schematic::LibSymbolBody>(c, s.items, Node(v), [&] { return body(c, v, at); });
                        return true;
                    },
                    true);
            }
            m.run(1, [&s](const Node& n) { s.items.emplace_back(n); });
            if (!m.valid()) {
                return std::nullopt;
            }
            if (derived) {
                return s;  // a derived symbol's bodies are kept verbatim
            }
            if (!qualified.empty()) {
                for (auto& item : s.items) {
                    if (auto* b = std::get_if<schematic::LibSymbolBody>(&item); b && b->name.starts_with(qualified + "_")) {
                        schematic::LibSymbolBody renamed = *b;
                        renamed.name = s.lib_id + b->name.substr(qualified.size());
                        if (schematic::body_unit_and_style(s, renamed)) {
                            b->name = std::move(renamed.name);
                        }
                    }
                }
            }
            // Drawing items and pins outside any body belong to unit 1, style 1, in
            // libraries and caches: they move into that body (created after the
            // others when missing).
            if (!root_items.empty()) {
                const std::string name = s.lib_id + "_1_1";
                auto it = std::ranges::find_if(s.items, [&](const schematic::LibSymbolItem& item) {
                    const auto* b = std::get_if<schematic::LibSymbolBody>(&item);
                    return b != nullptr && b->name == name;
                });
                if (it == s.items.end()) {
                    s.items.emplace_back(schematic::LibSymbolBody{name, std::nullopt, {}});
                    it = std::prev(s.items.end());
                }
                auto& unit = std::get<schematic::LibSymbolBody>(*it);
                unit.items.insert(unit.items.end(), std::make_move_iterator(root_items.begin()), std::make_move_iterator(root_items.end()));
            }
            // Before 20250827 body styles were not reliably declared: an actual
            // alternate (style 2) body declares the De Morgan style.
            if (c.library && c.version < symbol_library::versions::explicit_body_styles && !s.body_styles &&
                std::ranges::any_of(
                    s.items,
                    [&s](const schematic::LibSymbolItem& item) {
                        const auto* b = std::get_if<schematic::LibSymbolBody>(&item);
                        const auto unit_style = b ? schematic::body_unit_and_style(s, *b) : std::nullopt;
                        return unit_style && unit_style->second == 2;
                    })) {
                s.body_styles = schematic::BodyStyles{.demorgan = true, .names = {}};
            }
            return s;
        }

        std::optional<std::vector<schematic::LibraryEntry>> lib_symbols(Ctx& c, const List& l, const std::string& path) {
            std::vector<schematic::LibraryEntry> out;
            std::set<std::string> ids;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return std::nullopt;
                }
                if (!n.is_list() || n.list().head != "symbol") {
                    out.emplace_back(n);
                    continue;
                }
                const std::string at = path + "/symbol[" + std::to_string(index++) + "]";
                auto s = lib_symbol(c, n.list(), at);
                if (!s) {
                    if (!c.pc.failed()) {
                        out.emplace_back(n);
                    }
                    continue;
                }
                if (!ids.insert(s->lib_id).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, n.position()), "library symbol \"" + s->lib_id + "\" is defined more than once");
                    out.emplace_back(n);
                    continue;
                }
                out.emplace_back(std::move(*s));
            }
            return out;
        }

        std::optional<schematic::LegacySymbolInstance> legacy_symbol_instance(Ctx& c, const List& l, const std::string& path) {
            if (!valid_instance_path(c, l, path)) {
                return std::nullopt;
            }
            schematic::LegacySymbolInstance s;
            s.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.string("reference", s.reference);
            m.integer("unit", s.unit);
            m.string("value", s.value);
            m.string("footprint", s.footprint);
            m.run(1, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        template <class T, class Parse>
        std::optional<std::vector<T>> path_list(Ctx& c, const List& l, const std::string& path, Parse parse) {
            std::vector<T> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (!n.is_list() || n.list().head != "path") {
                    c.pc.report(ErrorCode::InvalidValue, where(path, n.position()), "(" + l.head + " ...) contains (path ...) records, found " + describe(n));
                    return std::nullopt;
                }
                auto entry = parse(c, n.list(), path + "/path[" + std::to_string(index++) + "]");
                if (!entry) {
                    return std::nullopt;
                }
                out.push_back(std::move(*entry));
            }
            return out;
        }

        // --- embedded files ------------------------------------------------------------

        std::optional<schematic::EmbeddedFileType> embedded_file_type(std::string_view text) {
            if (text == "datasheet")
                return schematic::EmbeddedFileType::Datasheet;
            if (text == "font")
                return schematic::EmbeddedFileType::Font;
            if (text == "model")
                return schematic::EmbeddedFileType::Model;
            if (text == "worksheet")
                return schematic::EmbeddedFileType::Worksheet;
            if (text == "other")
                return schematic::EmbeddedFileType::Other;
            return std::nullopt;
        }

        /// A file record this library types: one with a name and a known type.
        /// Anything else is preserved byte-for-byte.
        bool supported_file(const List& l) {
            if (l.head != "file") {
                return false;
            }
            const auto name = child_index(l, "name");
            const auto type = child_index(l, "type");
            if (!name || !type) {
                return false;
            }
            const List& t = l.args[*type].list();
            return t.args.size() == 1 && t.args[0].is_atom() && embedded_file_type(t.args[0].atom().value);
        }

        /// `(data | CHUNK... |)`: the chunks between the literal vertical bars.  A
        /// bar is its own atom from 20240620; earlier text may join it to a chunk.
        std::optional<StringList> embedded_data(Ctx& c, const List& l, const std::string& path) {
            std::vector<std::string> tokens;
            for (const auto& a : l.args) {
                if (!a.is_atom() || a.atom().quoted) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()),
                                "embedded file data is unquoted base64 between | atoms, found " + describe(a));
                    return std::nullopt;
                }
                std::string_view text = a.atom().value;
                while (!text.empty()) {
                    const auto bar = text.find('|');
                    if (bar != 0) {
                        tokens.emplace_back(text.substr(0, bar));
                    }
                    if (bar == std::string_view::npos) {
                        break;
                    }
                    tokens.emplace_back("|");
                    text.remove_prefix(bar + 1);
                }
            }
            if (tokens.size() < 2 || tokens.front() != "|" || tokens.back() != "|") {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "embedded file data must be delimited by | atoms: (data | CHUNK... |)");
                return std::nullopt;
            }
            StringList chunks;
            for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
                if (!is_base64(tokens[i])) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "embedded file data chunk \"" + tokens[i] + "\" is not base64");
                    return std::nullopt;
                }
                chunks.push_back(std::move(tokens[i]));
            }
            return chunks;
        }

        std::optional<schematic::EmbeddedFile> embedded_file(Ctx& c, const List& l, const std::string& path) {
            schematic::EmbeddedFile f;
            Members m(c, l, path);
            m.on("name", [&](const List& v, const std::string& at) {
                auto name = single_string(c, v, at);
                if (name) {
                    f.name = std::move(*name);
                }
                return name.has_value();
            });
            m.on("type", [&](const List& v, const std::string&) {
                f.type = *embedded_file_type(v.args[0].atom().value);  // checked by supported_file()
                return true;
            });
            m.on("data", [&](const List& v, const std::string& at) {
                f.data = embedded_data(c, v, at);
                return f.data.has_value();
            });
            m.string("checksum", f.checksum);
            m.run(0, f.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return f;
        }

        std::optional<std::vector<schematic::EmbeddedFileEntry>> embedded_files(Ctx& c, const List& l, const std::string& path) {
            std::vector<schematic::EmbeddedFileEntry> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return std::nullopt;
                }
                if (!n.is_list() || !supported_file(n.list())) {
                    out.emplace_back(n);  // unsupported records and comments, verbatim
                    continue;
                }
                bind_item<schematic::EmbeddedFileEntry, schematic::EmbeddedFile>(
                    c, out, n, [&] { return embedded_file(c, n.list(), path + "/file[" + std::to_string(index++) + "]"); });
            }
            return out;
        }

        /// From 20240620 `|` may not appear in an unquoted atom, except as the
        /// literal delimiter atoms of embedded-file data (checked when it is bound).
        void check_schematic_bars(Ctx& c, const List& root, const std::string& path) {
            List outside(root.head);
            outside.position = root.position;
            for (const auto& n : root.args) {
                if (!n.is_list()) {
                    outside.args.push_back(n);
                } else if (n.list().head != "embedded_files") {
                    check_bars(c, n.list(), path, schematic::versions::bar_delimits_atoms);
                } else {
                    List files(n.list().head);
                    for (const auto& f : n.list().args) {
                        if (!f.is_list() || f.list().head != "file") {
                            files.args.push_back(f);
                            continue;
                        }
                        List file(f.list().head);
                        file.position = f.list().position;
                        for (const auto& member : f.list().args) {
                            if (!member.is_list() || member.list().head != "data") {
                                file.args.push_back(member);
                            }
                        }
                        files.args.emplace_back(std::move(file));
                    }
                    outside.args.emplace_back(std::move(files));
                }
                if (c.pc.failed()) {
                    return;
                }
            }
            check_bars(c, outside, path, schematic::versions::bar_delimits_atoms);
        }

        // --- upgrading older schematics ------------------------------------------------

        /// The last UUID of an instance path.
        std::string_view final_uuid(std::string_view path) {
            const auto slash = path.rfind('/');
            return slash == std::string_view::npos ? path : path.substr(slash + 1);
        }

        template <class T>
        T* item_with_uuid(Schematic& s, std::string_view uuid) {
            if (uuid.empty()) {
                return nullptr;
            }
            for (auto& item : s.items) {
                if (auto* v = std::get_if<T>(&item); v && v->uuid && v->uuid->str() == uuid) {
                    return v;
                }
            }
            return nullptr;
        }

        /// The entry for `path` in project `name` of an `instances` list, created
        /// (with project and list) when missing.
        template <class Path>
        Path& instance_entry(std::optional<std::vector<schematic::InstanceProject<Path>>>& instances, const std::string& name, const std::string& path) {
            auto& projects = instances ? *instances : instances.emplace();
            auto project = std::ranges::find_if(projects, [&](const auto& p) { return p.name == name; });
            if (project == projects.end()) {
                projects.push_back(schematic::InstanceProject<Path>{name, {}, {}});
                project = std::prev(projects.end());
            }
            auto entry = std::ranges::find_if(project->paths, [&](const Path& e) { return e.path == path; });
            if (entry == project->paths.end()) {
                Path fresh;
                fresh.path = path;
                project->paths.push_back(std::move(fresh));
                entry = std::prev(project->paths.end());
            }
            return *entry;
        }

        /// Move historical root instance stores to the sheets and symbols they name.
        /// Entries for objects in other files of the hierarchy stay at the root.
        void upgrade_instances(Ctx& c, Schematic& s) {
            if (s.sheet_instances && c.version < schematic::versions::per_sheet_instances) {
                std::vector<schematic::SheetInstance> kept;
                for (auto& entry : *s.sheet_instances) {
                    if (c.version < schematic::versions::per_symbol_instances && s.uuid) {
                        entry.path = "/" + s.uuid->str() + (entry.path == "/" ? "" : entry.path);
                    }
                    auto* sheet = item_with_uuid<schematic::Sheet>(s, final_uuid(entry.path));
                    if (!sheet) {
                        kept.push_back(std::move(entry));
                        continue;
                    }
                    auto& target = instance_entry(sheet->instances, c.project_name, entry.path);
                    if (entry.page) {
                        target.page = std::move(entry.page);
                    }
                    target.extra.insert(target.extra.end(), entry.extra.begin(), entry.extra.end());
                }
                s.sheet_instances = kept.empty() ? std::nullopt : std::optional(std::move(kept));
            }
            if (s.symbol_instances && c.version < schematic::versions::current) {
                std::vector<schematic::LegacySymbolInstance> kept;
                for (auto& entry : *s.symbol_instances) {
                    auto* symbol = item_with_uuid<schematic::Symbol>(s, final_uuid(entry.path));
                    if (!symbol) {
                        kept.push_back(std::move(entry));
                        continue;
                    }
                    auto& target = instance_entry(symbol->instances, c.project_name, entry.path);
                    if (entry.reference) {
                        target.reference = std::move(entry.reference);
                    }
                    if (entry.unit) {
                        target.unit = entry.unit;
                    }
                    target.extra.insert(target.extra.end(), entry.extra.begin(), entry.extra.end());
                    if (entry.value) {
                        set_field(*symbol, "Value", value_text(c, std::move(*entry.value)));
                    }
                    if (entry.footprint) {
                        set_field(*symbol, "Footprint", untilde(c, std::move(*entry.footprint)));
                    }
                }
                s.symbol_instances = kept.empty() ? std::nullopt : std::optional(std::move(kept));
            }
        }

        void upgrade_spellings(Ctx& c, List& root, const std::string& path) {
            for (auto& child : root.args) {
                if (!child.is_list()) {
                    continue;
                }
                List& l = std::get<List>(child.value);
                if (l.head == "page") {
                    if (c.version < schematic::versions::paper_spelling) {
                        l.head = "paper";
                    } else {
                        c.pc.report(ErrorCode::InvalidValue, where(path + "/page", l.position),
                                    "(page ...) is the spelling before format " + std::to_string(schematic::versions::paper_spelling) +
                                        "; this schematic uses (paper ...)");
                    }
                } else if (l.head == "paper" && c.version < schematic::versions::paper_spelling) {
                    c.pc.report(ErrorCode::InvalidValue, where(path + "/paper", l.position),
                                "(paper ...) begins at format " + std::to_string(schematic::versions::paper_spelling) + "; a schematic of format " +
                                    std::to_string(c.version) + " uses (page ...)");
                }
            }
        }

        // --- symbol libraries ----------------------------------------------------------

        /// From 20240529 `|` may not appear in an unquoted atom of a symbol library,
        /// except as the literal delimiter atoms of embedded-file data (checked when
        /// it is bound).
        void check_library_bars(Ctx& c, const List& l, const std::string& path, bool embedded_file = false) {
            List atoms(l.head);
            atoms.position = l.position;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return;
                }
                if (!n.is_list()) {
                    atoms.args.push_back(n);
                    continue;
                }
                const List& child = n.list();
                if (embedded_file && child.head == "data") {
                    continue;
                }
                check_library_bars(c, child, path + "/" + child.head, l.head == "embedded_files" && child.head == "file");
            }
            check_bars(c, atoms, path, symbol_library::versions::bar_delimits_atoms);
        }

        /// Before 20260826 a bold stroke font's `thickness` was its rendered width;
        /// the current format stores the base width, which bold text renders at 1.6
        /// times.  The stored width is rounded to a whole internal unit (1e-6 mm),
        /// then divided by 1.6 and rounded to the nearest unit again.  A font without a `face`, or with `KiCad
        /// Font` or `Default Font`, is a stroke font; other faces are outline fonts.
        void base_bold_thickness(Ctx& c, List& font, const std::string& path) {
            bool bold = false;
            for (const auto& a : font.args) {
                if (a.is_atom() && !a.atom().quoted && a.atom().value == "bold") {
                    bold = true;
                } else if (a.is_list() && a.list().head == "bold") {
                    bold = a.list().args.empty() ||
                           (a.list().args[0].is_atom() && (a.list().args[0].atom().value == "yes" || a.list().args[0].atom().value == "true"));
                }
            }
            if (const auto fi = child_index(font, "face")) {
                const List& face = font.args[*fi].list();
                const bool stroke = face.args.size() == 1 && face.args[0].is_atom() &&
                                    (face.args[0].atom().value == "KiCad Font" || face.args[0].atom().value == "Default Font");
                if (!stroke) {
                    return;  // an outline font
                }
            }
            const auto ti = child_index(font, "thickness");
            if (!bold || !ti) {
                return;
            }
            List& thickness = std::get<List>(font.args[*ti].value);
            const auto rendered = single_number(c, thickness, path + "/thickness");
            if (!rendered) {
                return;
            }
            const auto pos = thickness.position;
            thickness = List("thickness");
            thickness.position = pos;
            // In internal units the base is exactly rendered * 5 / 8: rounded to the
            // nearest unit (an exact half away from zero), then at least two units.
            const auto units = static_cast<std::int64_t>(std::llround(*rendered * 1e6));
            const std::int64_t base = units > 0 ? (units * 5 + 4) / 8 : 0;
            thickness.number(static_cast<double>(std::max<std::int64_t>(base, 2)) / 1e6);
        }

        /// Apply base_bold_thickness() to every font in the tree.
        void upgrade_fonts(Ctx& c, List& l, const std::string& path) {
            for (auto& n : l.args) {
                if (c.pc.failed()) {
                    return;
                }
                if (!n.is_list()) {
                    continue;
                }
                List& child = std::get<List>(n.value);
                const std::string at = path + "/" + child.head;
                if (child.head == "font") {
                    base_bold_thickness(c, child, at);
                }
                upgrade_fonts(c, child, at);
            }
        }

    }  // namespace

    std::optional<Schematic> bind_schematic(Ctx& c, const List& root) {
        const std::string path = "kicad_sch";
        if (root.head != "kicad_sch") {
            c.pc.report(ErrorCode::InvalidValue, where(path, root.position), "the document must be a (kicad_sch ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }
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
            c.pc.report(ErrorCode::MissingRequiredField, where(path, root.position), "(kicad_sch ...) requires a (version ...) member");
            return std::nullopt;
        }
        if (*version > schematic::versions::current) {
            c.pc.report(
                ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                "format version " + std::to_string(*version) + " is newer than the newest supported version " + std::to_string(schematic::versions::current));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = *version;
        if (c.version >= schematic::versions::bar_delimits_atoms) {
            check_schematic_bars(c, root, path);
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        List current = root;
        upgrade_spellings(c, current, path);
        if (c.pc.failed()) {
            return std::nullopt;
        }

        Schematic s;
        s.version = *version;
        std::map<std::string, std::size_t> counts;
        std::set<std::string> header_seen;
        for (const auto& n : current.args) {
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.is_list()) {
                s.items.emplace_back(n);
                continue;
            }
            const List& l = n.list();
            const std::string at = path + "/" + l.head + "[" + std::to_string(counts[l.head]++) + "]";
            const auto once = [&](std::string_view name) {
                if (!header_seen.insert(std::string(name)).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "(" + std::string(name) + " ...) may appear only once");
                    s.items.emplace_back(n);
                    return false;
                }
                return true;
            };
            const auto keep_if_failed = [&](bool ok) {
                if (!ok && !c.pc.failed()) {
                    s.items.emplace_back(n);
                }
            };
            if (l.head == "version") {
                continue;
            }
            if (l.head == "generator" || l.head == "generator_version") {
                if (!once(l.head)) {
                    continue;
                }
                auto value = single_string(c, l, at);
                (l.head == "generator" ? s.generator : s.generator_version) = value;
                keep_if_failed(value.has_value());
                continue;
            }
            if (l.head == "uuid") {
                if (once("uuid")) {
                    s.uuid = single_uuid(c, l, at);
                    keep_if_failed(s.uuid.has_value());
                }
                continue;
            }
            if (l.head == "paper") {
                if (once("paper")) {
                    s.paper = paper(c, l, at);
                    keep_if_failed(s.paper.has_value());
                }
                continue;
            }
            if (l.head == "title_block") {
                if (once("title_block")) {
                    s.title_block = title_block(c, l, at);
                    keep_if_failed(s.title_block.has_value());
                }
                continue;
            }
            if (l.head == "lib_symbols") {
                if (once("lib_symbols")) {
                    s.lib_symbols = lib_symbols(c, l, at);
                    keep_if_failed(s.lib_symbols.has_value());
                }
                continue;
            }
            if (l.head == "sheet_instances") {
                if (once("sheet_instances")) {
                    s.sheet_instances = path_list<schematic::SheetInstance>(c, l, at, sheet_instance);
                    keep_if_failed(s.sheet_instances.has_value());
                }
                continue;
            }
            if (l.head == "symbol_instances") {
                if (once("symbol_instances")) {
                    s.symbol_instances = path_list<schematic::LegacySymbolInstance>(c, l, at, legacy_symbol_instance);
                    keep_if_failed(s.symbol_instances.has_value());
                }
                continue;
            }
            if (l.head == "embedded_fonts") {
                if (once("embedded_fonts")) {
                    s.embedded_fonts = boolean(c, l, at, /*legacy=*/false);
                    keep_if_failed(s.embedded_fonts.has_value());
                }
                continue;
            }
            if (l.head == "embedded_files") {
                if (once("embedded_files")) {
                    s.embedded_files = embedded_files(c, l, at);
                    keep_if_failed(s.embedded_files.has_value());
                }
                continue;
            }
            if (l.head == "symbol") {
                bind_item<schematic::Item, schematic::Symbol>(c, s.items, n, [&] { return symbol(c, l, at); });
            } else if (l.head == "wire" || l.head == "bus") {
                bind_item<schematic::Item, schematic::Wire>(c, s.items, n, [&] { return wire(c, l, at); });
            } else if (const auto shape = shape_of(l.head)) {
                bind_item<schematic::Item, schematic::Graphic>(c, s.items, n, [&] { return graphic(c, l, at, *shape, Context::Sheet); });
            } else if (l.head == "junction") {
                bind_item<schematic::Item, schematic::Junction>(c, s.items, n, [&] { return junction(c, l, at); });
            } else if (l.head == "no_connect") {
                bind_item<schematic::Item, schematic::NoConnect>(c, s.items, n, [&] { return no_connect(c, l, at); });
            } else if (l.head == "bus_entry") {
                bind_item<schematic::Item, schematic::BusEntry>(c, s.items, n, [&] { return bus_entry(c, l, at); });
            } else if (const auto kind = text_kind(l.head)) {
                bind_item<schematic::Item, schematic::Text>(c, s.items, n, [&] { return text(c, l, at, *kind, Context::Sheet); });
            } else if (l.head == "text_box") {
                bind_item<schematic::Item, schematic::TextBox>(c, s.items, n, [&] { return text_box(c, l, at, Context::Sheet); });
            } else if (l.head == "table") {
                bind_item<schematic::Item, schematic::Table>(c, s.items, n, [&] { return table(c, l, at); });
            } else if (l.head == "image") {
                bind_item<schematic::Item, schematic::Image>(c, s.items, n, [&] { return image(c, l, at); });
            } else if (l.head == "rule_area") {
                bind_item<schematic::Item, schematic::RuleArea>(c, s.items, n, [&] { return rule_area(c, l, at); });
            } else if (l.head == "sheet") {
                bind_item<schematic::Item, schematic::Sheet>(c, s.items, n, [&] { return sheet(c, l, at); });
            } else if (l.head == "group") {
                bind_item<schematic::Item, Group>(c, s.items, n, [&]() -> std::optional<Group> {
                    auto g = group(c, l, at);
                    if (g && !g->uuid) {
                        Members m(c, l, at);
                        settle_uuid(c, m, g->uuid, schematic::versions::item_uuids, l, at);
                        if (!m.valid()) {
                            return std::nullopt;
                        }
                    }
                    return g;
                });
            } else if (l.head == "bus_alias") {
                bind_item<schematic::Item, schematic::BusAlias>(c, s.items, n, [&] { return bus_alias(c, l, at); });
            } else if (l.head == "net_chain") {
                bind_item<schematic::Item, schematic::NetChain>(c, s.items, n, [&] { return net_chain(c, l, at); });
            } else {
                s.items.emplace_back(n);  // forms this library does not type
            }
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        // The root UUID: allocated for files that predate it.
        if (!s.uuid) {
            if (c.version < schematic::versions::root_uuid) {
                s.uuid = new_uuid();
            } else {
                c.pc.report(ErrorCode::MissingRequiredField, where(path, root.position),
                            "(kicad_sch ...) requires a root (uuid ...) in a file of format " + std::to_string(c.version));
                if (c.pc.failed()) {
                    return std::nullopt;
                }
            }
        }
        // Instance stores are moved once the root UUID is known.
        upgrade_instances(c, s);
        s.upgrade_blockers = std::move(c.blockers);
        return s;
    }

    std::optional<SymbolLibrary> bind_symbol_library(Ctx& c, const List& root) {
        const std::string path = "kicad_symbol_lib";
        if (root.head != "kicad_symbol_lib") {
            c.pc.report(ErrorCode::InvalidValue, where(path, root.position),
                        "the document must be a (kicad_symbol_lib ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }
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
            c.pc.report(ErrorCode::MissingRequiredField, where(path, root.position), "(kicad_symbol_lib ...) requires a (version ...) member");
            return std::nullopt;
        }
        if (*version > symbol_library::versions::current) {
            c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                        "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                            std::to_string(symbol_library::versions::current));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = *version;
        check_headless(c, root, path, "jumper_pin_groups");
        if (c.version >= symbol_library::versions::bar_delimits_atoms) {
            check_library_bars(c, root, path);
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        List current = root;
        if (c.version < symbol_library::versions::font_base_thickness) {
            upgrade_fonts(c, current, path);
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }

        SymbolLibrary lib;
        lib.version = *version;
        std::set<std::string> header_seen;
        std::set<std::string> names;  // symbols defined so far
        std::size_t index = 0;
        for (const auto& n : current.args) {
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.is_list()) {
                lib.symbols.emplace_back(n);  // comments
                continue;
            }
            const List& l = n.list();
            if (l.head == "version") {
                continue;
            }
            if (l.head == "generator" || l.head == "generator_version" || l.head == "host") {
                const std::string at = path + "/" + l.head;
                if (!header_seen.insert(l.head).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "(" + l.head + " ...) may appear only once");
                    lib.symbols.emplace_back(n);
                    continue;
                }
                if (l.head == "host") {
                    // (host eeschema [HOST-VERSION]): kept, not written
                    if (!arity(c, l, at, 1, 2)) {
                        if (!c.pc.failed()) {
                            lib.symbols.emplace_back(n);
                        }
                        continue;
                    }
                    lib.host = symbol_library::LegacyHost{l.args[0].atom().value, std::nullopt};
                    if (l.args.size() == 2) {
                        lib.host->version = l.args[1].atom().value;
                    }
                    continue;
                }
                auto value = single_string(c, l, at);
                if (!value) {
                    if (!c.pc.failed()) {
                        lib.symbols.emplace_back(n);
                    }
                    continue;
                }
                (l.head == "generator" ? lib.generator : lib.generator_version) = std::move(value);
                continue;
            }
            if (l.head != "symbol") {
                lib.symbols.emplace_back(n);  // forms this library does not type
                continue;
            }
            const std::string at = path + "/symbol[" + std::to_string(index++) + "]";
            auto s = lib_symbol(c, l, at);
            if (!s) {
                if (!c.pc.failed()) {
                    lib.symbols.emplace_back(n);
                }
                continue;
            }
            if (names.contains(s->lib_id)) {
                c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "symbol \"" + s->lib_id + "\" is defined more than once");
                lib.symbols.emplace_back(n);
                continue;
            }
            if (s->extends && !names.contains(*s->extends) && !c.directory_member) {
                // Kept typed (leniently): the relationship is data, not something to repair.
                c.pc.report(ErrorCode::InvalidValue, where(at + "/extends", l.position),
                            "symbol \"" + s->lib_id + "\" extends \"" + *s->extends + "\", which is not defined before it in this library");
            }
            names.insert(s->lib_id);
            lib.symbols.emplace_back(std::move(*s));
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        lib.upgrade_blockers = std::move(c.blockers);
        return lib;
    }

}  // namespace kicad::detail::sch
