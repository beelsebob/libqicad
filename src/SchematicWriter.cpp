/// @file
/// Schematic -> S-expression tree.
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "Detail/SExpressionEncode.hpp"
#include "Detail/Schematic.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ConnectivityItems.hpp"
#include "QiCad/Schematic/FootprintAssociation.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/RuleAreaItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TableItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary.hpp"

namespace qicad::detail::sch {

    using sexpr::List;
    using sexpr::Node;

    namespace {

        constexpr std::array<std::string_view, 12> pinTypes = {"input",    "output",    "bidirectional",  "tri_state",    "passive", "unspecified",
                                                               "power_in", "power_out", "open_collector", "open_emitter", "free",    "no_connect"};
        constexpr std::array<std::string_view, 9> pinStyles = {"line",      "inverted",   "clock",           "inverted_clock", "input_low",
                                                               "clock_low", "output_low", "edge_clock_high", "non_logic"};
        constexpr std::array<std::string_view, 9> labelShapes = {"input", "output", "bidirectional", "tri_state", "passive",
                                                                 "dot",   "round",  "diamond",       "rectangle"};

        /// Schematic forms on top of the shared list builders.  With `library`,
        /// symbols are written as a symbol library writes them, and library pins
        /// without the members a current writer emits are reported.
        class Encoder : public sx::Encoder {
        public:
            explicit Encoder(std::vector<Error>& violations, bool library = false) : _violations(violations), _library(library) {}

            /// Labels, symbols and library pins must be written with a cardinal angle.
            void requireCardinal(const geo::RigidTransform& at, std::string_view what) {
                const Angled a = at.angle;
                if (!a.isCardinal()) {
                    _violations.push_back(Error{
                        ErrorCode::InvalidValue, std::string(what) + ": angle " + sexpr::formatNumber(a.degrees()) + " must be written as 0, 90, 180 or 270"});
                }
            }

            /// `(at X Y ANGLE)`, the angle written in `unit`.
            List atWithAngle(const geo::RigidTransform& p, AngleUnit unit = AngleUnit::Degrees) {
                List l("at");
                num(l, p.position.x());
                num(l, p.position.y());
                num(l, p.angle.in(unit));
                return l;
            }

            List atWithoutAngle(const geo::RigidTransform& p) {
                List l("at");
                num(l, p.position.x());
                num(l, p.position.y());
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

            void optFill(List& l, const std::optional<schematic::Fill>& f) {
                if (f) {
                    l.add(fill(*f));
                }
            }

            /// A required boolean member: always written.
            static List flag(std::string head, bool v) { return boolForm(std::move(head), v); }

            void optStroke(List& l, const std::optional<Stroke>& s) {
                if (s) {
                    l.add(stroke(*s));
                }
            }

            void optEffects(List& l, const Text& text, const Extra& effectsExtra) { sx::Encoder::optEffects(l, text, effectsExtra, /*schematic=*/true); }

            List property(const schematic::Property& p) {
                List l("property");
                if (p.isPrivate) {
                    l.symbol("private");
                }
                l.string(p.name);
                l.string(p.text.text);
                l.add(atWithAngle(p.position));
                optBool(l, "hide", p.hide);
                optBool(l, "show_name", p.showName);
                optBool(l, "do_not_autoplace", p.doNotAutoplace);
                optEffects(l, p.text, p.effectsExtra);
                custom(l, p.customProperties);
                extra(l, p.extra);
                return l;
            }

            void properties(List& l, const std::vector<schematic::Property>& props) {
                for (const auto& p : props) {
                    l.add(property(p));
                }
            }

            /// `libraryShape`: a shape in a library symbol, written with the default
            /// stroke when it has none.
            List graphic(const schematic::ShapeItem& g, bool libraryShape = false) {
                static constexpr std::array<std::string_view, 8> heads = {"polyline",  "arc",    "circle",  "rectangle",
                                                                          "rectangle", "bezier", "ellipse", "ellipse_arc"};
                List l{std::string(heads[g.shape.index()])};
                if (g.isPrivate) {
                    l.symbol("private");
                }
                qicad::visit(
                    [&](const auto& shape) {
                        using T = std::decay_t<decltype(shape)>;
                        if constexpr (std::is_same_v<T, geo::BRep2d>) {
                            std::vector<PathElement> path;
                            for (const auto& loop : shape.loops) {
                                const auto drawn = loopPath(loop);
                                path.insert(path.end(), drawn.begin(), drawn.end());
                            }
                            l.add(points(path));
                        } else if constexpr (std::is_same_v<T, geo::Arc2d>) {
                            const PathArc points = arcPoints(shape);
                            l.add(pointForm("start", points.start));
                            l.add(pointForm("mid", points.mid));
                            l.add(pointForm("end", points.end));
                        } else if constexpr (std::is_same_v<T, geo::Circle2d>) {
                            l.add(pointForm("center", shape.center));
                            optNumber(l, "radius", shape.radius);
                        } else if constexpr (std::is_same_v<T, geo::Box2d>) {
                            l.add(pointForm("start", shape.start));
                            l.add(pointForm("end", shape.end));
                        } else if constexpr (std::is_same_v<T, geo::RoundBox2d>) {
                            l.add(pointForm("start", shape.box.start));
                            l.add(pointForm("end", shape.box.end));
                            optNumber(l, "radius", shape.radius);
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
                if (libraryShape && !g.stroke) {
                    l.add(stroke(Stroke{.width = 0.0, .type = StrokeType::Default, .color = {}, .extra = {}}));
                }
                const bool ellipseArc = qicad::holdsAlternative<geo::EllipseArc2d>(g.shape);
                optStroke(l, g.stroke);
                if (!ellipseArc) {  // whose fill is after its line endings
                    optFill(l, g.fill);
                }
                if (g.startShape) {
                    l.add(lineEnding("start_shape", *g.startShape));
                }
                if (g.endShape) {
                    l.add(lineEnding("end_shape", *g.endShape));
                }
                if (ellipseArc) {
                    optFill(l, g.fill);
                }
                uuid(l, g.uuid());
                optBool(l, "locked", g.locked());
                custom(l, g.customProperties);
                extra(l, g.extra);
                return l;
            }

            List wire(const schematic::WireItem& w) {
                List l(w.bus ? "bus" : "wire");
                l.add(points(w.points));
                optStroke(l, w.stroke);
                uuid(l, w.uuid);
                optBool(l, "locked", w.locked);
                custom(l, w.customProperties);
                extra(l, w.extra);
                return l;
            }

            List junction(const schematic::JunctionItem& j) {
                List l("junction");
                l.add(placement(j.position()));
                optNumber(l, "diameter", j.diameter);
                if (j.color) {
                    l.add(color(*j.color));
                }
                uuid(l, j.uuid());
                optBool(l, "locked", j.locked());
                custom(l, j.customProperties);
                extra(l, j.extra);
                return l;
            }

            List noConnect(const schematic::NoConnectItem& n) {
                List l("no_connect");
                l.add(placement(n.position()));
                uuid(l, n.uuid());
                optBool(l, "locked", n.locked());
                custom(l, n.customProperties);
                extra(l, n.extra);
                return l;
            }

            List busEntry(const schematic::BusEntryItem& b) {
                List l("bus_entry");
                l.add(placement(b.position()));
                optPoint(l, "size", b.size);
                optStroke(l, b.stroke);
                uuid(l, b.uuid());
                optBool(l, "locked", b.locked());
                custom(l, b.customProperties);
                extra(l, b.extra);
                return l;
            }

            /// `library`: text in a library symbol, whose angle is written in tenths
            /// of a degree.  `exclude_from_sim` is required of `text` on a sheet,
            /// so always written there; elsewhere it is written when set.
            List text(const schematic::TextItem& t, bool library = false) {
                static constexpr std::array<std::string_view, 5> heads = {"text", "label", "global_label", "hierarchical_label", "directive_label"};
                List l(pick(heads, t.kind));
                if (t.isPrivate) {
                    l.symbol("private");
                }
                l.string(t.text.text);
                if (!library && t.kind == schematic::TextKind::Text) {
                    l.add(flag("exclude_from_sim", t.excludeFromSimulation));
                } else {
                    optBool(l, "exclude_from_sim", t.excludeFromSimulation);
                }
                optNumber(l, "length", t.length);
                if (t.shape) {
                    List s("shape");
                    s.symbol(pick(labelShapes, *t.shape));
                    l.add(std::move(s));
                }
                l.add(atWithAngle(t.position(), library ? AngleUnit::TenthsOfDegree : AngleUnit::Degrees));
                if (t.kind != schematic::TextKind::Text) {
                    requireCardinal(t.position(), "label \"" + t.text.text + "\"");
                }
                optBool(l, "fields_autoplaced", t.fieldsAutoplaced);
                optEffects(l, t.text, t.effectsExtra);
                uuid(l, t.uuid());
                properties(l, t.properties);
                optBool(l, "locked", t.locked());
                custom(l, t.customProperties);
                extra(l, t.extra);
                return l;
            }

            /// `required`: a plain `exclude_from_sim` is always written.
            template <class T>
            void boxHead(List& l, const T& b, bool required = false) {
                l.string(b.text.text);
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(b.excludeFromSimulation)>, bool>) {
                    if (required) {
                        l.add(flag("exclude_from_sim", b.excludeFromSimulation));
                    } else {
                        optBool(l, "exclude_from_sim", b.excludeFromSimulation);
                    }
                } else {
                    optBool(l, "exclude_from_sim", b.excludeFromSimulation);
                }
                l.add(atWithAngle(b.position()));
                List size("size");
                num(size, b.size.x());
                num(size, b.size.y());
                l.add(std::move(size));
                if (b.margins) {
                    l.add(margins(*b.margins));
                }
            }

            /// `library`: a text box in a library symbol, which has no
            /// `exclude_from_sim` unless it is set (on a sheet it is required).
            List textBox(const schematic::TextBoxItem& b, bool library = false) {
                List l("text_box");
                if (b.isPrivate) {
                    l.symbol("private");
                }
                boxHead(l, b, !library);
                optStroke(l, b.stroke);
                optFill(l, b.fill);
                optEffects(l, b.text, b.effectsExtra);
                uuid(l, b.uuid());
                optBool(l, "locked", b.locked());
                custom(l, b.customProperties);
                extra(l, b.extra);
                return l;
            }

            List table(const schematic::TableItem& t) {
                List l("table");
                optInteger(l, "column_count", t.columnCount);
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
                uuid(l, t.uuid);
                List cells("cells");
                for (const auto& cell : t.cells) {
                    List c("table_cell");
                    boxHead(c, cell);
                    if (cell.span) {
                        c.add(span(*cell.span));
                    }
                    optFill(c, cell.fill);
                    optEffects(c, cell.text, cell.effectsExtra);
                    uuid(c, cell.uuid());
                    extra(c, cell.extra);
                    cells.add(std::move(c));
                }
                l.add(std::move(cells));
                optBool(l, "locked", t.locked);
                custom(l, t.customProperties);
                extra(l, t.extra);
                return l;
            }

            List image(const schematic::ImageItem& img) {
                List l("image");
                l.add(atWithoutAngle(img.position()));
                if (const Angled rotation = img.position().angle; rotation != Angled{}) {
                    optAngle(l, "rotate", rotation);
                }
                optNumber(l, "scale", img.scale);
                if (img.opacity && *img.opacity != 1.0) {
                    optNumber(l, "opacity", std::clamp(*img.opacity, 0.0, 1.0));
                }
                uuid(l, img.uuid());
                List data("data");
                for (const auto& chunk : img.data) {
                    data.symbol(chunk);
                }
                l.add(std::move(data));
                optBool(l, "locked", img.locked());
                custom(l, img.customProperties);
                extra(l, img.extra);
                return l;
            }

            static void assemblyFlags(List& l, const schematic::RuleAreaItem& r) {
                optBool(l, "exclude_from_sim", r.excludeFromSimulation);
                optBool(l, "in_bom", r.inBom);
                optBool(l, "on_board", r.onBoard);
                optBool(l, "dnp", r.dnp);
            }

            /// Required on sheets: always written.
            static void assemblyFlags(List& l, const schematic::SheetItem& s) {
                l.add(flag("exclude_from_sim", s.excludeFromSimulation));
                l.add(flag("in_bom", s.inBom));
                l.add(flag("on_board", s.onBoard));
                l.add(flag("dnp", s.doNotPopulate));
            }

            /// The area's variants, each with the flags that differ from the area's
            /// own, leaving out those that then have nothing, and what holds only those.
            static void ruleAreaInstances(List& l, const schematic::RuleAreaItem& r) {
                const schematic::RuleAreaFlags own = r.flags({}, {}, std::nullopt);
                List out("instances");
                for (const auto& project : r.instances) {
                    List p("project");
                    p.string(project.name);
                    for (const auto& entry : project.paths) {
                        List path("path");
                        path.string(entry.path);
                        for (const auto& variant : entry.variants) {
                            List v("variant");
                            v.add(stringForm("name", variant.name));
                            const auto differing = [&v](std::string_view head, std::optional<bool> flag, bool base) {
                                if (flag && *flag != base) {
                                    optBool(v, std::string(head), flag);
                                }
                            };
                            differing("dnp", variant.dnp, own.dnp);
                            differing("exclude_from_sim", variant.excludeFromSimulation, own.excludeFromSimulation);
                            differing("in_bom", variant.inBom, own.inBom);
                            extra(v, variant.extra);
                            if (!variant.name.empty() && v.args.size() > 1) {
                                path.add(std::move(v));
                            }
                        }
                        extra(path, entry.extra);
                        if (path.args.size() > 1) {
                            p.add(std::move(path));
                        }
                    }
                    extra(p, project.extra);
                    if (p.args.size() > 1) {
                        out.add(std::move(p));
                    }
                }
                if (!out.args.empty()) {
                    l.add(std::move(out));
                }
            }

            List ruleArea(const schematic::RuleAreaItem& r) {
                List l("rule_area");
                optBool(l, "locked", r.locked);
                assemblyFlags(l, r);
                ruleAreaInstances(l, r);
                l.add(graphic(r.boundary));
                custom(l, r.customProperties);
                extra(l, r.extra);
                return l;
            }

            static List busAlias(const schematic::BusAliasItem& b) {
                List l("bus_alias");
                l.string(b.name);
                l.add(stringsForm("members", b.members));
                extra(l, b.extra);
                return l;
            }

            List netChain(const schematic::NetChainItem& n) {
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
                optString(l, "net_class", n.netClass);
                if (n.color) {
                    l.add(color(*n.color));
                }
                if (!n.nets.empty()) {
                    l.add(stringsForm("nets", n.nets));
                }
                extra(l, n.extra);
                return l;
            }

            /// Omitted when library default with no edits (and nothing unknown).
            static void pinMapOverride(List& parent, const std::optional<schematic::PinMapOverride>& o) {
                if (!o || (o->isDefault() && o->extra.empty())) {
                    return;
                }
                static constexpr std::array<std::string_view, 4> modes = {"library_default", "named_map", "identity", "delegate"};
                List l("pin_map_override");
                List mode("mode");
                mode.symbol(std::string(modes[static_cast<std::size_t>(o->mode)]));
                l.add(std::move(mode));
                if (o->mode == schematic::PinMapMode::NamedMap) {
                    optString(l, "map", o->map);
                }
                for (const auto& e : o->edits) {
                    List edit("edit");
                    edit.string(e.pin);
                    edit.string(e.pad);
                    l.add(std::move(edit));
                }
                extra(l, o->extra);
                parent.add(std::move(l));
            }

            static List variant(const schematic::Variant& v) {
                List l("variant");
                l.add(stringForm("name", v.name));
                optBool(l, "dnp", v.dnp);
                optBool(l, "exclude_from_sim", v.excludeFromSimulation);
                optBool(l, "in_bom", v.inBom);
                optBool(l, "on_board", v.onBoard);
                optBool(l, "in_pos_files", v.inPositionFiles);
                for (const auto& f : v.fields) {
                    List field("field");
                    field.add(stringForm("name", f.name));
                    field.add(stringForm("value", f.value));
                    extra(field, f.extra);
                    l.add(std::move(field));
                }
                optString(l, "symbol_override", v.symbolOverride);
                pinMapOverride(l, v.pinMapOverride);
                extra(l, v.extra);
                return l;
            }

            static void variants(List& path, const std::vector<schematic::Variant>& vs) {
                for (const auto& v : vs) {
                    if (!v.name.empty()) {  // one without a name is no variant's
                        path.add(variant(v));
                    }
                }
            }

            template <class Path, class F>
            static List instances(const std::vector<schematic::InstanceProject<Path>>& projects, F pathMembers) {
                List l("instances");
                for (const auto& project : projects) {
                    List p("project");
                    p.string(project.name);
                    for (const auto& entry : project.paths) {
                        List path("path");
                        path.string(entry.path);
                        pathMembers(path, entry);
                        extra(path, entry.extra);
                        p.add(std::move(path));
                    }
                    extra(p, project.extra);
                    l.add(std::move(p));
                }
                return l;
            }

            List symbol(const schematic::SymbolInstanceItem& s) {
                List l("symbol");
                optString(l, "lib_name", s.libraryName);
                l.add(stringForm("lib_id", s.libraryId));
                l.add(atWithAngle(s.position()));
                requireCardinal(s.position(), "symbol \"" + s.libraryId + "\"");
                optInteger(l, "unit", s.unit);
                optInteger(l, "body_style", s.bodyStyle);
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
                l.add(flag("exclude_from_sim", s.excludeFromSimulation));
                l.add(flag("in_bom", s.inBom));
                l.add(flag("on_board", s.onBoard));
                l.add(flag("in_pos_files", s.inPositionFiles));
                l.add(flag("dnp", s.doNotPopulate));
                pinMapOverride(l, s.pinMapOverride);
                optBool(l, "fields_autoplaced", s.fieldsAutoplaced);
                uuid(l, s.uuid());
                properties(l, s.properties);
                for (const auto& pin : s.pins) {
                    List p("pin");
                    p.string(pin.number);
                    uuid(p, pin.uuid);
                    custom(p, pin.customProperties);
                    optString(p, "alternate", pin.alternate);
                    l.add(std::move(p));
                }
                if (!s.instances.empty()) {
                    l.add(instances(s.instances, [](List& path, const schematic::SymbolSheetInstance& e) {
                        optString(path, "reference", e.reference);
                        optInteger(path, "unit", e.unit);
                        variants(path, e.variants);
                    }));
                }
                custom(l, s.customProperties);
                extra(l, s.extra);
                return l;
            }

            List sheet(const schematic::SheetItem& s) {
                List l("sheet");
                l.add(atWithoutAngle(s.position()));
                List size("size");
                num(size, s.size.x());
                num(size, s.size.y());
                l.add(std::move(size));
                assemblyFlags(l, s);
                optBool(l, "fields_autoplaced", s.fieldsAutoplaced);
                l.add(stroke(s.stroke));
                l.add(fill(s.fill));
                uuid(l, s.uuid());
                properties(l, s.properties);
                for (const auto& pin : s.pins) {
                    List p("pin");
                    p.string(pin.text.text);
                    p.symbol(pick(labelShapes, pin.shape));
                    p.add(atWithAngle(pin.position()));
                    uuid(p, pin.uuid());
                    optEffects(p, pin.text, pin.effectsExtra);
                    custom(p, pin.customProperties);
                    extra(p, pin.extra);
                    l.add(std::move(p));
                }
                if (!s.instances.empty()) {
                    l.add(instances(s.instances, [](List& path, const schematic::SheetInstance& e) {
                        optString(path, "page", e.page);
                        variants(path, e.variants);
                    }));
                }
                custom(l, s.customProperties);
                extra(l, s.extra);
                return l;
            }

            List pinText(std::string head, const schematic::PinText& t) {
                List l(std::move(head));
                l.string(t.text.text);
                optEffects(l, t.text, t.effectsExtra);
                extra(l, t.extra);
                return l;
            }

            List libraryPin(const schematic::LibraryPin& pin) {
                if (_library && (!pin.at || !pin.length || !pin.name || !pin.number)) {
                    _violations.push_back(Error{
                        ErrorCode::MissingRequiredField, "symbol \"" + _symbol + "\": a library pin (number " +
                                                             (pin.number ? "\"" + pin.number->text.text + "\"" : std::string("missing")) +
                                                             ") is written with (at ...), (length ...), (name ...) and (number ...)"});
                }
                List l("pin");
                l.symbol(pick(pinTypes, pin.type));
                l.symbol(pick(pinStyles, pin.style));
                if (pin.at) {
                    l.add(atWithAngle(*pin.at));
                    requireCardinal(*pin.at, "library pin");
                }
                optNumber(l, "length", pin.length);
                optBool(l, "hide", pin.hide);
                if (pin.name) {
                    l.add(pinText("name", *pin.name));
                }
                if (pin.number) {
                    l.add(pinText("number", *pin.number));
                }
                if (pin.numberDisplay != schematic::PinNumberDisplay::All) {
                    static constexpr std::array<std::string_view, 5> displays = {"all", "first", "first_and_icon", "first_and_count", "icon_only"};
                    List display("number_display");
                    display.symbol(pick(displays, pin.numberDisplay));
                    l.add(std::move(display));
                }
                if (pin.stackIconOnName) {
                    l.add(flag("stack_icon_on_name", true));
                }
                for (const auto& alt : pin.alternates) {
                    List a("alternate");
                    a.string(alt.name);
                    a.symbol(pick(pinTypes, alt.type));
                    a.symbol(pick(pinStyles, alt.style));
                    l.add(std::move(a));
                }
                custom(l, pin.customProperties);
                extra(l, pin.extra);
                return l;
            }

            void bodyItem(List& l, const schematic::SymbolBodyItem& item) {
                qicad::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, schematic::ShapeItem>) {
                            l.add(graphic(v, /*libraryShape=*/true));
                        } else if constexpr (std::is_same_v<T, schematic::TextItem>) {
                            l.add(text(v, /*library=*/true));
                        } else if constexpr (std::is_same_v<T, schematic::TextBoxItem>) {
                            l.add(textBox(v, /*library=*/true));
                        } else if constexpr (std::is_same_v<T, schematic::LibraryPin>) {
                            l.add(libraryPin(v));
                        } else {
                            l.add(nodeOf(v));
                        }
                    },
                    item);
            }

            static List associatedFootprints(const schematic::AssociatedFootprints& a) {
                List l("associated_footprints");
                for (const auto& f : a.footprints) {
                    List footprint("footprint");
                    footprint.string(f.footprint);
                    optString(footprint, "map", f.map);
                    extra(footprint, f.extra);
                    l.add(std::move(footprint));
                }
                extra(l, a.extra);
                return l;
            }

            static List pinMaps(const schematic::SymbolPinMaps& p) {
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
            void checkLibrarySymbol(const Symbol& s) {
                const auto refuse = [&](ErrorCode code, const std::string& detail) {
                    _violations.push_back(Error{code, "symbol \"" + s.libraryId() + "\": " + detail});
                };
                if (!isCanonicalSymbolName(s.libraryId())) {
                    refuse(ErrorCode::InvalidValue, "not a canonical symbol name (nonempty, without < > \" \\ : tab, CR or LF)");
                }
                if (!s.extends()) {
                    return;
                }
                if (!isCanonicalSymbolName(*s.extends())) {
                    refuse(ErrorCode::InvalidValue, "the parent name \"" + *s.extends() + "\" is not a canonical local name");
                }
                // The assembly and simulation flags are recognized overrides.
                const bool typedExtension = s.power() || s.pinNames() || s.pinNumbers() || s.bodyStyles() || s.duplicatePinNumbersAreJumpers() ||
                                            !s.jumperPinGroups().empty() || std::ranges::any_of(s.items(), [](const schematic::SymbolItem& item) {
                                                return !qicad::holdsAlternative<schematic::Property>(item) && !isKept(item);
                                            });
                if (typedExtension) {
                    refuse(ErrorCode::InvalidValue,
                           "a derived symbol holds only extends, fields, assembly flags, footprint associations, pin maps "
                           "and embedded resources (keep other material verbatim)");
                }
            }

            List librarySymbol(const Symbol& s) {
                _symbol = s.libraryId();
                if (_library) {
                    checkLibrarySymbol(s);
                }
                List l("symbol");
                l.string(s.libraryId());
                optString(l, "extends", s.extends());
                if (s.power()) {
                    List p("power");
                    if (*s.power() == schematic::PowerKind::Local) {
                        p.symbol("local");  // empty (power) already means global
                    }
                    l.add(std::move(p));
                }
                if (s.pinNumbers()) {
                    List p("pin_numbers");
                    optBool(p, "hide", s.pinNumbers()->hide);
                    extra(p, s.pinNumbers()->extra);
                    l.add(std::move(p));
                }
                if (s.pinNames()) {
                    List p("pin_names");
                    optNumber(p, "offset", s.pinNames()->offset);
                    optBool(p, "hide", s.pinNames()->hide);
                    extra(p, s.pinNames()->extra);
                    l.add(std::move(p));
                }
                if (s.bodyStyles()) {
                    List b("body_styles");
                    if (s.bodyStyles()->demorgan) {
                        b.symbol("demorgan");
                    }
                    for (const auto& name : s.bodyStyles()->names) {
                        b.string(name);
                    }
                    l.add(std::move(b));
                }
                optBool(l, "exclude_from_sim", s.excludeFromSimulation());
                optBool(l, "in_bom", s.inBom());
                optBool(l, "on_board", s.onBoard());
                optBool(l, "in_pos_files", s.inPositionFiles());
                optBool(l, "duplicate_pin_numbers_are_jumpers", s.duplicatePinNumbersAreJumpers());
                if (!s.jumperPinGroups().empty()) {
                    List groups("jumper_pin_groups");
                    for (const auto& group : s.jumperPinGroups()) {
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
                bool associationsWritten = false;
                const auto writeAssociations = [&] {
                    if (associationsWritten) {
                        return;
                    }
                    associationsWritten = true;
                    if (s.associatedFootprints()) {
                        l.add(associatedFootprints(*s.associatedFootprints()));
                    }
                    if (s.pinMaps()) {
                        l.add(pinMaps(*s.pinMaps()));
                    }
                };
                for (const auto& item : s.items()) {
                    qicad::visit(
                        [&](const auto& v) {
                            using T = std::decay_t<decltype(v)>;
                            if constexpr (std::is_same_v<T, schematic::Property>) {
                                l.add(property(v));
                            } else if constexpr (std::is_same_v<T, schematic::SymbolBody>) {
                                writeAssociations();
                                List body("symbol");
                                body.string(v.name);
                                optString(body, "unit_name", v.unitName);
                                for (const auto& child : v.items) {
                                    bodyItem(body, child);
                                }
                                l.add(std::move(body));
                            } else {
                                l.add(nodeOf(v));
                            }
                        },
                        item);
                }
                writeAssociations();
                if (s.embeddedFonts()) {
                    l.add(boolForm("embedded_fonts", *s.embeddedFonts()));
                }
                if (!s.embeddedFiles().empty()) {
                    l.add(embeddedFiles(s.embeddedFiles()));
                }
                return l;
            }

        private:
            std::vector<Error>& _violations;
            bool _library = false;
            std::string _symbol;  ///< The library symbol being written, for messages.
        };

    }  // namespace

    Result<sexpr::List> encodeSchematic(const Schematic& schematic, std::int64_t version, std::vector<Error>& violations) {
        Encoder e(violations);
        List root("kicad_sch");
        {
            List v("version");
            v.integer(version);
            root.add(std::move(v));
        }
        Encoder::generator(root, schematic.generator());
        Encoder::uuid(root, schematic.rootSheetId());
        if (schematic.pageSetup()) {
            root.add(e.pageSetup(*schematic.pageSetup()));
        }
        if (schematic.titleBlock()) {
            root.add(Encoder::titleBlock(*schematic.titleBlock()));
        }
        if (schematic.embeddedFonts()) {
            root.add(Encoder::boolForm("embedded_fonts", *schematic.embeddedFonts()));
        }
        if (!schematic.librarySymbols().empty()) {
            List libs("lib_symbols");
            for (const auto& entry : schematic.librarySymbols()) {
                if (qicad::holdsAlternative<Symbol>(entry)) {
                    libs.add(e.librarySymbol(qicad::get<Symbol>(entry)));
                } else {
                    libs.add(nodeOf(entry));
                }
            }
            root.add(std::move(libs));
        }
        for (const auto& item : schematic.items()) {
            qicad::visit(
                [&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, schematic::SymbolInstanceItem>) {
                        root.add(e.symbol(v));
                    } else if constexpr (std::is_same_v<T, schematic::WireItem>) {
                        root.add(e.wire(v));
                    } else if constexpr (std::is_same_v<T, schematic::ShapeItem>) {
                        root.add(e.graphic(v));
                    } else if constexpr (std::is_same_v<T, schematic::JunctionItem>) {
                        root.add(e.junction(v));
                    } else if constexpr (std::is_same_v<T, schematic::NoConnectItem>) {
                        root.add(e.noConnect(v));
                    } else if constexpr (std::is_same_v<T, schematic::BusEntryItem>) {
                        root.add(e.busEntry(v));
                    } else if constexpr (std::is_same_v<T, schematic::TextItem>) {
                        root.add(e.text(v));
                    } else if constexpr (std::is_same_v<T, schematic::TextBoxItem>) {
                        root.add(e.textBox(v));
                    } else if constexpr (std::is_same_v<T, schematic::TableItem>) {
                        root.add(e.table(v));
                    } else if constexpr (std::is_same_v<T, schematic::ImageItem>) {
                        root.add(e.image(v));
                    } else if constexpr (std::is_same_v<T, schematic::RuleAreaItem>) {
                        root.add(e.ruleArea(v));
                    } else if constexpr (std::is_same_v<T, schematic::SheetItem>) {
                        root.add(e.sheet(v));
                    } else if constexpr (std::is_same_v<T, GroupItem>) {
                        root.add(Encoder::group(v));
                    } else if constexpr (std::is_same_v<T, schematic::BusAliasItem>) {
                        root.add(Encoder::busAlias(v));
                    } else if constexpr (std::is_same_v<T, schematic::NetChainItem>) {
                        root.add(e.netChain(v));
                    } else {
                        root.add(nodeOf(v));
                    }
                },
                item);
        }
        if (!schematic.sheetInstances().empty()) {
            List si("sheet_instances");
            for (const auto& entry : schematic.sheetInstances()) {
                List path("path");
                path.string(entry.path);
                Encoder::optString(path, "page", entry.page);
                Encoder::variants(path, entry.variants);
                Encoder::extra(path, entry.extra);
                si.add(std::move(path));
            }
            root.add(std::move(si));
        }
        if (!schematic._legacy().symbolInstances().empty()) {
            List si("symbol_instances");
            for (const auto& entry : schematic._legacy().symbolInstances()) {
                List path("path");
                path.string(entry.path);
                Encoder::optString(path, "reference", entry.reference);
                Encoder::optInteger(path, "unit", entry.unit);
                Encoder::optString(path, "value", entry.value);
                Encoder::optString(path, "footprint", entry.footprint);
                Encoder::extra(path, entry.extra);
                si.add(std::move(path));
            }
            root.add(std::move(si));
        }
        if (!schematic.embeddedFiles().empty()) {
            root.add(e.embeddedFiles(schematic.embeddedFiles()));
        }
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return root;
    }

    Result<sexpr::List> encodeSymbolLibrary(const SymbolLibrary& library, std::int64_t version, std::vector<Error>& violations) {
        Encoder e(violations, /*library=*/true);
        List root("kicad_symbol_lib");
        {
            List v("version");
            v.integer(version);
            root.add(std::move(v));
        }
        // A current writer identifies itself; this library does when no other
        // producer is recorded.
        Encoder::generator(root, library.generator().value_or(Generator::currentLibQiCad));
        for (const auto& entry : library.symbols()) {
            if (const auto* s = qicad::getIf<Symbol>(&entry)) {
                root.add(e.librarySymbol(*s));
            } else {
                root.add(nodeOf(entry));
            }
        }
        if (e.error()) {
            return std::unexpected(*e.error());
        }
        return root;
    }

}  // namespace qicad::detail::sch
