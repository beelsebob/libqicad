// Schematic -> S-expression tree.
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "detail/schematic.hpp"
#include "detail/sexpr_encode.hpp"
#include "kicad/schematic.hpp"
#include "kicad/symbol_library.hpp"

#ifndef KICAD_RW_VERSION
#define KICAD_RW_VERSION "0"
#endif

namespace kicad::detail::sch {

    using sexpr::List;
    using sexpr::Node;

    namespace {

        constexpr std::array<std::string_view, 12> pin_types = {"input",    "output",    "bidirectional",  "tri_state",    "passive", "unspecified",
                                                                "power_in", "power_out", "open_collector", "open_emitter", "free",    "no_connect"};
        constexpr std::array<std::string_view, 9> pin_styles = {"line",      "inverted",   "clock",           "inverted_clock", "input_low",
                                                                "clock_low", "output_low", "edge_clock_high", "non_logic"};
        constexpr std::array<std::string_view, 9> label_shapes = {"input", "output", "bidirectional", "tri_state", "passive",
                                                                  "dot",   "round",  "diamond",       "rectangle"};

        /// Schematic forms on top of the shared list builders.  With `library`,
        /// symbols are written as a symbol library writes them, and library pins
        /// without the members a current writer emits are reported.
        class Encoder : public sx::Encoder {
        public:
            explicit Encoder(std::vector<Error>& violations, bool library = false) : violations_(violations), library_(library) {}

            /// Labels, symbols and library pins must be written with a cardinal angle.
            void require_cardinal(const Placement& at, std::string_view what) {
                const double a = at.angle.value_or(0.0);
                const double normalized = std::fmod(std::fmod(a, 360.0) + 360.0, 360.0);
                if (normalized != 0.0 && normalized != 90.0 && normalized != 180.0 && normalized != 270.0) {
                    violations_.push_back(
                        Error{ErrorCode::InvalidValue, std::string(what) + ": angle " + sexpr::format_number(a) + " must be written as 0, 90, 180 or 270"});
                }
            }

            List at_with_angle(const Placement& p) {
                List l("at");
                num(l, p.x);
                num(l, p.y);
                num(l, p.angle.value_or(0.0));
                return l;
            }

            List at_without_angle(const Placement& p) {
                List l("at");
                num(l, p.x);
                num(l, p.y);
                return l;
            }

            List fill(const schematic::Fill& f) {
                static constexpr std::array<std::string_view, 7> types = {"none", "outline", "background", "color", "hatch", "reverse_hatch", "cross_hatch"};
                List l("fill");
                if (f.type) {
                    List t("type");
                    t.symbol(pick(types, *f.type));
                    l.add(std::move(t));
                }
                if (f.color) {
                    l.add(color(*f.color));
                }
                extra(l, f.extra);
                return l;
            }

            void opt_fill(List& l, const std::optional<schematic::Fill>& f) {
                if (f) {
                    l.add(fill(*f));
                }
            }

            void opt_stroke(List& l, const std::optional<Stroke>& s) {
                if (s) {
                    l.add(stroke(*s));
                }
            }

            void opt_effects(List& l, const std::optional<Effects>& e) {
                if (e) {
                    l.add(effects(*e));
                }
            }

            List property(const schematic::Property& p) {
                List l("property");
                if (p.is_private) {
                    l.symbol("private");
                }
                l.string(p.name);
                l.string(p.value);
                l.add(at_with_angle(p.at));
                opt_bool(l, "hide", p.hide);
                opt_bool(l, "show_name", p.show_name);
                opt_bool(l, "do_not_autoplace", p.do_not_autoplace);
                opt_effects(l, p.effects);
                custom(l, p.custom_properties);
                extra(l, p.extra);
                return l;
            }

            void properties(List& l, const std::vector<schematic::Property>& props) {
                for (const auto& p : props) {
                    l.add(property(p));
                }
            }

            List line_ending(std::string head, const schematic::LineEnding& e) {
                static constexpr std::array<std::string_view, 5> styles = {"arrow", "circle", "square", "arrow_open", "none"};
                List l(std::move(head));
                l.symbol(pick(styles, e.style));
                opt_number(l, "length", e.length);
                opt_number(l, "width", e.width);
                opt_stroke(l, e.stroke);
                extra(l, e.extra);
                return l;
            }

            /// `library_shape`: a shape in a library symbol, written with the default
            /// stroke when it has none.
            List graphic(const schematic::Graphic& g, bool library_shape = false) {
                static constexpr std::array<std::string_view, 7> heads = {"polyline", "arc", "circle", "rectangle", "bezier", "ellipse", "ellipse_arc"};
                List l(pick(heads, g.shape));
                if (g.is_private) {
                    l.symbol("private");
                }
                if (g.pts) {
                    l.add(pts(*g.pts));
                }
                opt_point(l, "start", g.start);
                opt_point(l, "mid", g.mid);
                opt_point(l, "end", g.end);
                opt_point(l, "center", g.center);
                opt_number(l, "radius", g.radius);
                opt_number(l, "major_radius", g.major_radius);
                opt_number(l, "minor_radius", g.minor_radius);
                opt_number(l, "rotation_angle", g.rotation_angle);
                opt_number(l, "start_angle", g.start_angle);
                opt_number(l, "end_angle", g.end_angle);
                if (library_shape && !g.stroke) {
                    l.add(stroke(Stroke{.width = default_shape_stroke_width, .type = StrokeType::Default, .color = {}, .extra = {}}));
                }
                opt_stroke(l, g.stroke);
                opt_fill(l, g.fill);
                if (g.start_shape) {
                    l.add(line_ending("start_shape", *g.start_shape));
                }
                if (g.end_shape) {
                    l.add(line_ending("end_shape", *g.end_shape));
                }
                uuid(l, g.uuid);
                opt_bool(l, "locked", g.locked);
                custom(l, g.custom_properties);
                extra(l, g.extra);
                return l;
            }

            List wire(const schematic::Wire& w) {
                List l(w.bus ? "bus" : "wire");
                l.add(pts(w.pts));
                opt_stroke(l, w.stroke);
                uuid(l, w.uuid);
                opt_bool(l, "locked", w.locked);
                custom(l, w.custom_properties);
                extra(l, w.extra);
                return l;
            }

            List junction(const schematic::Junction& j) {
                List l("junction");
                l.add(placement(j.at));
                opt_number(l, "diameter", j.diameter);
                if (j.color) {
                    l.add(color(*j.color));
                }
                uuid(l, j.uuid);
                opt_bool(l, "locked", j.locked);
                custom(l, j.custom_properties);
                extra(l, j.extra);
                return l;
            }

            List no_connect(const schematic::NoConnect& n) {
                List l("no_connect");
                l.add(placement(n.at));
                uuid(l, n.uuid);
                opt_bool(l, "locked", n.locked);
                custom(l, n.custom_properties);
                extra(l, n.extra);
                return l;
            }

            List bus_entry(const schematic::BusEntry& b) {
                List l("bus_entry");
                l.add(placement(b.at));
                opt_point(l, "size", b.size);
                opt_stroke(l, b.stroke);
                uuid(l, b.uuid);
                opt_bool(l, "locked", b.locked);
                custom(l, b.custom_properties);
                extra(l, b.extra);
                return l;
            }

            List text(const schematic::Text& t) {
                static constexpr std::array<std::string_view, 5> heads = {"text", "label", "global_label", "hierarchical_label", "directive_label"};
                List l(pick(heads, t.kind));
                if (t.is_private) {
                    l.symbol("private");
                }
                l.string(t.text);
                opt_bool(l, "exclude_from_sim", t.exclude_from_sim);
                opt_number(l, "length", t.length);
                if (t.shape) {
                    List s("shape");
                    s.symbol(pick(label_shapes, *t.shape));
                    l.add(std::move(s));
                }
                l.add(at_with_angle(t.at));
                if (t.kind != schematic::TextKind::Text) {
                    require_cardinal(t.at, "label \"" + t.text + "\"");
                }
                opt_bool(l, "fields_autoplaced", t.fields_autoplaced);
                opt_effects(l, t.effects);
                uuid(l, t.uuid);
                properties(l, t.properties);
                opt_bool(l, "locked", t.locked);
                custom(l, t.custom_properties);
                extra(l, t.extra);
                return l;
            }

            template <class T>
            void box_head(List& l, const T& b) {
                l.string(b.text);
                opt_bool(l, "exclude_from_sim", b.exclude_from_sim);
                l.add(at_with_angle(b.at));
                List size("size");
                num(size, b.size.width);
                num(size, b.size.height);
                l.add(std::move(size));
                if (b.margins) {
                    List m("margins");
                    num(m, b.margins->left);
                    num(m, b.margins->top);
                    num(m, b.margins->right);
                    num(m, b.margins->bottom);
                    l.add(std::move(m));
                }
            }

            List text_box(const schematic::TextBox& b) {
                List l("text_box");
                if (b.is_private) {
                    l.symbol("private");
                }
                box_head(l, b);
                opt_stroke(l, b.stroke);
                opt_fill(l, b.fill);
                opt_effects(l, b.effects);
                uuid(l, b.uuid);
                opt_bool(l, "locked", b.locked);
                custom(l, b.custom_properties);
                extra(l, b.extra);
                return l;
            }

            List table(const schematic::Table& t) {
                List l("table");
                opt_integer(l, "column_count", t.column_count);
                if (t.border) {
                    List b("border");
                    opt_bool(b, "external", t.border->external);
                    opt_bool(b, "header", t.border->header);
                    opt_stroke(b, t.border->stroke);
                    extra(b, t.border->extra);
                    l.add(std::move(b));
                }
                if (t.separators) {
                    List s("separators");
                    opt_bool(s, "rows", t.separators->rows);
                    opt_bool(s, "cols", t.separators->cols);
                    opt_stroke(s, t.separators->stroke);
                    extra(s, t.separators->extra);
                    l.add(std::move(s));
                }
                const auto numbers = [&](std::string head, const std::optional<std::vector<double>>& values) {
                    if (values) {
                        List n(std::move(head));
                        for (const double v : *values) {
                            num(n, v);
                        }
                        l.add(std::move(n));
                    }
                };
                numbers("column_widths", t.column_widths);
                numbers("row_heights", t.row_heights);
                uuid(l, t.uuid);
                List cells("cells");
                for (const auto& cell : t.cells) {
                    List c("table_cell");
                    box_head(c, cell);
                    if (cell.span) {
                        List span("span");
                        span.integer(cell.span->columns);
                        span.integer(cell.span->rows);
                        c.add(std::move(span));
                    }
                    opt_fill(c, cell.fill);
                    opt_effects(c, cell.effects);
                    uuid(c, cell.uuid);
                    extra(c, cell.extra);
                    cells.add(std::move(c));
                }
                l.add(std::move(cells));
                opt_bool(l, "locked", t.locked);
                custom(l, t.custom_properties);
                extra(l, t.extra);
                return l;
            }

            List image(const schematic::Image& img) {
                List l("image");
                l.add(at_without_angle(img.at));
                opt_number(l, "scale", img.scale);
                uuid(l, img.uuid);
                List data("data");
                for (const auto& chunk : img.data) {
                    data.symbol(chunk);
                }
                l.add(std::move(data));
                opt_bool(l, "locked", img.locked);
                custom(l, img.custom_properties);
                extra(l, img.extra);
                return l;
            }

            template <class T>
            static void assembly_flags(List& l, const T& t) {
                opt_bool(l, "exclude_from_sim", t.exclude_from_sim);
                opt_bool(l, "in_bom", t.in_bom);
                opt_bool(l, "on_board", t.on_board);
                opt_bool(l, "dnp", t.dnp);
            }

            List rule_area(const schematic::RuleArea& r) {
                List l("rule_area");
                assembly_flags(l, r);
                opt_bool(l, "locked", r.locked);
                l.add(graphic(r.boundary));
                custom(l, r.custom_properties);
                extra(l, r.extra);
                return l;
            }

            static List bus_alias(const schematic::BusAlias& b) {
                List l("bus_alias");
                l.string(b.name);
                l.add(strings_form("members", b.members));
                extra(l, b.extra);
                return l;
            }

            List net_chain(const schematic::NetChain& n) {
                List l("net_chain");
                l.string(n.name);
                const auto end = [&](std::string head, const std::optional<schematic::NetChainEnd>& e) {
                    if (e) {
                        List v(std::move(head));
                        v.string(e->reference);
                        v.string(e->pin);
                        l.add(std::move(v));
                    }
                };
                end("from", n.from);
                end("to", n.to);
                opt_string(l, "net_class", n.net_class);
                if (n.color) {
                    l.add(color(*n.color));
                }
                if (n.nets) {
                    l.add(strings_form("nets", *n.nets));
                }
                extra(l, n.extra);
                return l;
            }

            template <class Path, class F>
            static List instances(const std::vector<schematic::InstanceProject<Path>>& projects, F path_members) {
                List l("instances");
                for (const auto& project : projects) {
                    List p("project");
                    p.string(project.name);
                    for (const auto& entry : project.paths) {
                        List path("path");
                        path.string(entry.path);
                        path_members(path, entry);
                        extra(path, entry.extra);
                        p.add(std::move(path));
                    }
                    extra(p, project.extra);
                    l.add(std::move(p));
                }
                return l;
            }

            List symbol(const schematic::Symbol& s) {
                List l("symbol");
                opt_string(l, "lib_name", s.lib_name);
                l.add(string_form("lib_id", s.lib_id));
                l.add(at_with_angle(s.at));
                require_cardinal(s.at, "symbol \"" + s.lib_id + "\"");
                opt_integer(l, "unit", s.unit);
                opt_integer(l, "body_style", s.body_style);
                if (s.mirror && (s.mirror->x || s.mirror->y)) {
                    List m("mirror");
                    if (s.mirror->x) {
                        m.symbol("x");
                    }
                    if (s.mirror->y) {
                        m.symbol("y");
                    }
                    l.add(std::move(m));
                }
                opt_bool(l, "exclude_from_sim", s.exclude_from_sim);
                opt_bool(l, "in_bom", s.in_bom);
                opt_bool(l, "on_board", s.on_board);
                opt_bool(l, "in_pos_files", s.in_pos_files);
                opt_bool(l, "dnp", s.dnp);
                opt_bool(l, "fields_autoplaced", s.fields_autoplaced);
                uuid(l, s.uuid);
                properties(l, s.properties);
                for (const auto& pin : s.pins) {
                    List p("pin");
                    p.string(pin.number);
                    uuid(p, pin.uuid);
                    opt_string(p, "alternate", pin.alternate);
                    l.add(std::move(p));
                }
                if (s.instances) {
                    l.add(instances(*s.instances, [](List& path, const schematic::SymbolInstance& e) {
                        opt_string(path, "reference", e.reference);
                        opt_integer(path, "unit", e.unit);
                    }));
                }
                custom(l, s.custom_properties);
                extra(l, s.extra);
                return l;
            }

            List sheet(const schematic::Sheet& s) {
                List l("sheet");
                l.add(at_without_angle(s.at));
                List size("size");
                num(size, s.size.width);
                num(size, s.size.height);
                l.add(std::move(size));
                assembly_flags(l, s);
                opt_bool(l, "fields_autoplaced", s.fields_autoplaced);
                opt_stroke(l, s.stroke);
                opt_fill(l, s.fill);
                uuid(l, s.uuid);
                properties(l, s.properties);
                for (const auto& pin : s.pins) {
                    List p("pin");
                    p.string(pin.text);
                    p.symbol(pick(label_shapes, pin.shape));
                    p.add(at_with_angle(pin.at));
                    uuid(p, pin.uuid);
                    opt_effects(p, pin.effects);
                    extra(p, pin.extra);
                    l.add(std::move(p));
                }
                if (s.instances) {
                    l.add(instances(*s.instances, [](List& path, const schematic::SheetInstance& e) { opt_string(path, "page", e.page); }));
                }
                custom(l, s.custom_properties);
                extra(l, s.extra);
                return l;
            }

            List pin_text(std::string head, const schematic::PinText& t) {
                List l(std::move(head));
                l.string(t.text);
                opt_effects(l, t.effects);
                extra(l, t.extra);
                return l;
            }

            List lib_pin(const schematic::LibPin& pin) {
                if (library_ && (!pin.at || !pin.length || !pin.name || !pin.number)) {
                    violations_.push_back(Error{
                        ErrorCode::MissingRequiredField, "symbol \"" + symbol_ + "\": a library pin (number " +
                                                             (pin.number ? "\"" + pin.number->text + "\"" : std::string("missing")) +
                                                             ") is written with (at ...), (length ...), (name ...) and (number ...)"});
                }
                List l("pin");
                l.symbol(pick(pin_types, pin.type));
                l.symbol(pick(pin_styles, pin.style));
                if (pin.at) {
                    l.add(at_with_angle(*pin.at));
                    require_cardinal(*pin.at, "library pin");
                }
                opt_number(l, "length", pin.length);
                opt_bool(l, "hide", pin.hide);
                if (pin.name) {
                    l.add(pin_text("name", *pin.name));
                }
                if (pin.number) {
                    l.add(pin_text("number", *pin.number));
                }
                for (const auto& alt : pin.alternates) {
                    List a("alternate");
                    a.string(alt.name);
                    a.symbol(pick(pin_types, alt.type));
                    a.symbol(pick(pin_styles, alt.style));
                    l.add(std::move(a));
                }
                custom(l, pin.custom_properties);
                extra(l, pin.extra);
                return l;
            }

            List embedded_files(const std::vector<schematic::EmbeddedFileEntry>& files) {
                static constexpr std::array<std::string_view, 5> types = {"datasheet", "font", "model", "worksheet", "other"};
                List l("embedded_files");
                for (const auto& entry : files) {
                    if (std::holds_alternative<Node>(entry)) {
                        l.add(std::get<Node>(entry));
                        continue;
                    }
                    const auto& f = std::get<schematic::EmbeddedFile>(entry);
                    List file("file");
                    file.add(string_form("name", f.name));
                    List type("type");
                    type.symbol(pick(types, f.type));
                    file.add(std::move(type));
                    if (f.data) {
                        List data("data");
                        data.symbol("|");
                        for (const auto& chunk : *f.data) {
                            data.symbol(chunk);
                        }
                        data.symbol("|");
                        file.add(std::move(data));
                    }
                    opt_string(file, "checksum", f.checksum);
                    extra(file, f.extra);
                    l.add(std::move(file));
                }
                return l;
            }

            void body_item(List& l, const schematic::LibBodyItem& item) {
                std::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, schematic::Graphic>) {
                            l.add(graphic(v, /*library_shape=*/true));
                        } else if constexpr (std::is_same_v<T, schematic::Text>) {
                            l.add(text(v));
                        } else if constexpr (std::is_same_v<T, schematic::TextBox>) {
                            l.add(text_box(v));
                        } else if constexpr (std::is_same_v<T, schematic::LibPin>) {
                            l.add(lib_pin(v));
                        } else {
                            l.add(v);
                        }
                    },
                    item);
            }

            static List associated_footprints(const schematic::AssociatedFootprints& a) {
                List l("associated_footprints");
                for (const auto& f : a.footprints) {
                    List fp("footprint");
                    fp.string(f.footprint);
                    opt_string(fp, "map", f.map);
                    extra(fp, f.extra);
                    l.add(std::move(fp));
                }
                extra(l, a.extra);
                return l;
            }

            static List pin_maps(const schematic::SymbolPinMaps& p) {
                List l("pin_maps");
                for (const auto& map : p.maps) {
                    List m("pin_map");
                    m.string(map.name);
                    for (const auto& entry : map.entries) {
                        List e("entry");
                        e.string(entry.pin);
                        e.string(entry.pad);
                        m.add(std::move(e));
                    }
                    extra(m, map.extra);
                    l.add(std::move(m));
                }
                extra(l, p.extra);
                return l;
            }

            /// Symbol-library policy: local canonical names, and a derived symbol
            /// whose typed members are only its canonical ones.
            void check_library_symbol(const schematic::LibSymbol& s) {
                const auto refuse = [&](ErrorCode code, const std::string& detail) {
                    violations_.push_back(Error{code, "symbol \"" + s.lib_id + "\": " + detail});
                };
                if (!is_canonical_symbol_name(s.lib_id)) {
                    refuse(ErrorCode::InvalidValue, "not a canonical symbol name (nonempty, without < > \" \\ : tab, CR or LF)");
                }
                if (!s.extends) {
                    return;
                }
                if (!is_canonical_symbol_name(*s.extends)) {
                    refuse(ErrorCode::InvalidValue, "the parent name \"" + *s.extends + "\" is not a canonical local name");
                }
                // The assembly and simulation flags are recognized overrides.
                const bool typed_extension = s.power || s.pin_names || s.pin_numbers || s.body_styles || s.duplicate_pin_numbers_are_jumpers ||
                                             s.jumper_pin_groups || std::ranges::any_of(s.items, [](const schematic::LibSymbolItem& item) {
                                                 return !std::holds_alternative<schematic::Property>(item) && !std::holds_alternative<sexpr::Node>(item);
                                             });
                if (typed_extension) {
                    refuse(ErrorCode::InvalidValue,
                           "a derived symbol holds only extends, fields, assembly flags, footprint associations, pin maps "
                           "and embedded resources (keep other material verbatim)");
                }
            }

            List lib_symbol(const schematic::LibSymbol& s) {
                symbol_ = s.lib_id;
                if (library_) {
                    check_library_symbol(s);
                }
                List l("symbol");
                l.string(s.lib_id);
                opt_string(l, "extends", s.extends);
                if (s.power) {
                    List p("power");
                    if (*s.power == schematic::PowerKind::Local) {
                        p.symbol("local");  // empty (power) already means global
                    }
                    l.add(std::move(p));
                }
                if (s.pin_numbers) {
                    List p("pin_numbers");
                    opt_bool(p, "hide", s.pin_numbers->hide);
                    extra(p, s.pin_numbers->extra);
                    l.add(std::move(p));
                }
                if (s.pin_names) {
                    List p("pin_names");
                    opt_number(p, "offset", s.pin_names->offset);
                    opt_bool(p, "hide", s.pin_names->hide);
                    extra(p, s.pin_names->extra);
                    l.add(std::move(p));
                }
                if (s.body_styles) {
                    List b("body_styles");
                    if (s.body_styles->demorgan) {
                        b.symbol("demorgan");
                    }
                    for (const auto& name : s.body_styles->names) {
                        b.string(name);
                    }
                    l.add(std::move(b));
                }
                opt_bool(l, "exclude_from_sim", s.exclude_from_sim);
                opt_bool(l, "in_bom", s.in_bom);
                opt_bool(l, "on_board", s.on_board);
                opt_bool(l, "in_pos_files", s.in_pos_files);
                opt_bool(l, "duplicate_pin_numbers_are_jumpers", s.duplicate_pin_numbers_are_jumpers);
                if (s.jumper_pin_groups) {
                    List groups("jumper_pin_groups");
                    for (const auto& group : *s.jumper_pin_groups) {
                        List g;  // a list without a head: ("1" "2")
                        for (const auto& pin : group) {
                            g.string(pin);
                        }
                        groups.add(std::move(g));
                    }
                    l.add(std::move(groups));
                }
                // Footprint associations and pin maps follow the fields and precede
                // the bodies.
                bool associations_written = false;
                const auto write_associations = [&] {
                    if (associations_written) {
                        return;
                    }
                    associations_written = true;
                    if (s.associated_footprints) {
                        l.add(associated_footprints(*s.associated_footprints));
                    }
                    if (s.pin_maps) {
                        l.add(pin_maps(*s.pin_maps));
                    }
                };
                for (const auto& item : s.items) {
                    std::visit(
                        [&](const auto& v) {
                            using T = std::decay_t<decltype(v)>;
                            if constexpr (std::is_same_v<T, schematic::Property>) {
                                l.add(property(v));
                            } else if constexpr (std::is_same_v<T, schematic::LibSymbolBody>) {
                                write_associations();
                                List body("symbol");
                                body.string(v.name);
                                opt_string(body, "unit_name", v.unit_name);
                                for (const auto& child : v.items) {
                                    body_item(body, child);
                                }
                                l.add(std::move(body));
                            } else {
                                l.add(v);
                            }
                        },
                        item);
                }
                write_associations();
                if (s.embedded_fonts) {
                    l.add(bool_form("embedded_fonts", *s.embedded_fonts));
                }
                if (s.embedded_files) {
                    l.add(embedded_files(*s.embedded_files));
                }
                return l;
            }

        private:
            std::vector<Error>& violations_;
            bool library_ = false;
            std::string symbol_;  ///< The library symbol being written, for messages.
        };

    }  // namespace

    Result<sexpr::List> encode_schematic(const Schematic& schematic, std::int64_t version, std::vector<Error>& violations) {
        Encoder e(violations);
        List root("kicad_sch");
        {
            List v("version");
            v.integer(version);
            root.add(std::move(v));
        }
        Encoder::opt_string(root, "generator", schematic.generator);
        Encoder::opt_string(root, "generator_version", schematic.generator_version);
        Encoder::uuid(root, schematic.uuid);
        if (schematic.paper) {
            root.add(e.paper(*schematic.paper));
        }
        if (schematic.title_block) {
            root.add(Encoder::title_block(*schematic.title_block));
        }
        if (schematic.embedded_fonts) {
            root.add(Encoder::bool_form("embedded_fonts", *schematic.embedded_fonts));
        }
        if (schematic.lib_symbols) {
            List libs("lib_symbols");
            for (const auto& entry : *schematic.lib_symbols) {
                if (std::holds_alternative<schematic::LibSymbol>(entry)) {
                    libs.add(e.lib_symbol(std::get<schematic::LibSymbol>(entry)));
                } else {
                    libs.add(std::get<Node>(entry));
                }
            }
            root.add(std::move(libs));
        }
        for (const auto& item : schematic.items) {
            std::visit(
                [&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, schematic::Symbol>) {
                        root.add(e.symbol(v));
                    } else if constexpr (std::is_same_v<T, schematic::Wire>) {
                        root.add(e.wire(v));
                    } else if constexpr (std::is_same_v<T, schematic::Graphic>) {
                        root.add(e.graphic(v));
                    } else if constexpr (std::is_same_v<T, schematic::Junction>) {
                        root.add(e.junction(v));
                    } else if constexpr (std::is_same_v<T, schematic::NoConnect>) {
                        root.add(e.no_connect(v));
                    } else if constexpr (std::is_same_v<T, schematic::BusEntry>) {
                        root.add(e.bus_entry(v));
                    } else if constexpr (std::is_same_v<T, schematic::Text>) {
                        root.add(e.text(v));
                    } else if constexpr (std::is_same_v<T, schematic::TextBox>) {
                        root.add(e.text_box(v));
                    } else if constexpr (std::is_same_v<T, schematic::Table>) {
                        root.add(e.table(v));
                    } else if constexpr (std::is_same_v<T, schematic::Image>) {
                        root.add(e.image(v));
                    } else if constexpr (std::is_same_v<T, schematic::RuleArea>) {
                        root.add(e.rule_area(v));
                    } else if constexpr (std::is_same_v<T, schematic::Sheet>) {
                        root.add(e.sheet(v));
                    } else if constexpr (std::is_same_v<T, Group>) {
                        root.add(Encoder::group(v));
                    } else if constexpr (std::is_same_v<T, schematic::BusAlias>) {
                        root.add(Encoder::bus_alias(v));
                    } else if constexpr (std::is_same_v<T, schematic::NetChain>) {
                        root.add(e.net_chain(v));
                    } else {
                        root.add(v);
                    }
                },
                item);
        }
        if (schematic.sheet_instances) {
            List si("sheet_instances");
            for (const auto& entry : *schematic.sheet_instances) {
                List path("path");
                path.string(entry.path);
                Encoder::opt_string(path, "page", entry.page);
                Encoder::extra(path, entry.extra);
                si.add(std::move(path));
            }
            root.add(std::move(si));
        }
        if (schematic.symbol_instances) {
            List si("symbol_instances");
            for (const auto& entry : *schematic.symbol_instances) {
                List path("path");
                path.string(entry.path);
                Encoder::opt_string(path, "reference", entry.reference);
                Encoder::opt_integer(path, "unit", entry.unit);
                Encoder::opt_string(path, "value", entry.value);
                Encoder::opt_string(path, "footprint", entry.footprint);
                Encoder::extra(path, entry.extra);
                si.add(std::move(path));
            }
            root.add(std::move(si));
        }
        if (schematic.embedded_files) {
            root.add(e.embedded_files(*schematic.embedded_files));
        }
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return root;
    }

    Result<sexpr::List> encode_symbol_library(const SymbolLibrary& library, std::int64_t version, std::vector<Error>& violations) {
        Encoder e(violations, /*library=*/true);
        List root("kicad_symbol_lib");
        {
            List v("version");
            v.integer(version);
            root.add(std::move(v));
        }
        // A current writer identifies itself; this library does when no other
        // producer is recorded.
        root.add(Encoder::string_form("generator", library.generator.value_or("kicad_rw")));
        if (library.generator_version) {
            root.add(Encoder::string_form("generator_version", *library.generator_version));
        } else if (!library.generator) {
            root.add(Encoder::string_form("generator_version", KICAD_RW_VERSION));
        }
        for (const auto& entry : library.symbols) {
            if (const auto* s = std::get_if<schematic::LibSymbol>(&entry)) {
                root.add(e.lib_symbol(*s));
            } else {
                root.add(std::get<Node>(entry));
            }
        }
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return root;
    }

}  // namespace kicad::detail::sch
