/// @file
/// S-expression tree -> Schematic, with validation and version upgrades.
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

#include "Detail/DocumentAccess.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/PinNumbers.hpp"
#include "Detail/SExpressionBind.hpp"
#include "Detail/Schematic.hpp"
#include "Detail/Shapes.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ConnectivityItems.hpp"
#include "QiCad/Schematic/FootprintAssociation.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Item.hpp"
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
#include "QiCad/SymbolLibrary/Entry.hpp"
#include "QiCad/SymbolLibrary/LegacyHost.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    std::optional<std::string> schematic::SheetItem::sheetName() const {
        for (const auto& p : properties) {
            if (p.name == "Sheetname") {
                return p.text.text;
            }
        }
        return std::nullopt;
    }

    std::optional<std::string> schematic::SheetItem::sheetFile() const {
        for (const auto& p : properties) {
            if (p.name == "Sheetfile") {
                return p.text.text;
            }
        }
        return std::nullopt;
    }

    std::optional<std::pair<std::int64_t, std::int64_t>> schematic::bodyUnitAndStyle(const Symbol& symbol, const schematic::SymbolBody& body) {
        // ITEM-NAME_UNIT_STYLE with decimal UNIT and STYLE, ITEM-NAME the
        // library ID without its library nickname and first `:`.  A body
        // named after the full cached ID is malformed and names no unit.
        const std::string& id = symbol.libraryId();
        const auto colon = id.find(':');
        const std::string prefix = (colon == std::string::npos ? id : id.substr(colon + 1)) + "_";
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
        if (!detail::isDecimalDigits(unit) || !detail::isDecimalDigits(style)) {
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

    bool isCanonicalSymbolName(std::string_view name) noexcept {
        return !name.empty() && name.find_first_of("<>\"\\:\t\r\n") == std::string_view::npos;
    }

}  // namespace qicad

namespace qicad::detail::sch {

    using namespace qicad::detail::sx;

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
            const std::int64_t literal = c.library ? symbolLibrary::versions::literalTilde : schematic::versions::literalTilde;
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
        std::string convertOverbar(std::string_view text, bool library) {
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
        std::string overbarText(const Ctx& c, std::string text) {
            const std::int64_t modern = c.library ? symbolLibrary::versions::overbarText : schematic::versions::overbarText;
            return c.version < modern ? convertOverbar(text, c.library) : text;
        }

        /// Whether a symbol-library primitive begins with the positional bare
        /// `private` flag.
        bool leadingPrivate(const Ctx& c, const List& l) {
            return c.library && !l.args.empty() && l.args[0].isAtom() && !l.args[0].atom().quoted && l.args[0].atom().value == "private";
        }

        /// Historical symbol libraries may spell `/` as `{slash}` in a top-level
        /// symbol name, a body name or an `extends` name (and nowhere else).
        std::string symbolName(const Ctx& c, std::string name) {
            if (!c.library) {
                return name;
            }
            static constexpr std::string_view slash = "{slash}";
            for (auto at = name.find(slash); at != std::string::npos; at = name.find(slash, at + 1)) {
                name.replace(at, slash.size(), "/");
            }
            return name;
        }

        /// A Value field's text from an older file.
        std::string valueText(const Ctx& c, std::string text) {
            return overbarText(c, untilde(c, std::move(text)));
        }

        /// Set a placed symbol's field, adding a hidden one at the symbol's position
        /// when the symbol has no field of that name.
        void setField(schematic::SymbolInstanceItem& s, std::string_view name, std::string value) {
            for (auto& p : s.properties) {
                if (p.name == name) {
                    p.text.text = std::move(value);
                    return;
                }
            }
            schematic::Property p;
            p.name = std::string(name);
            p.text.text = std::move(value);
            p.position = geo::RigidTransform{s.position().position, Angled::degrees(0.0)};
            p.hide = true;
            s.properties.push_back(std::move(p));
        }

        /// The text of a placed symbol's field; empty without one of that name.
        std::string fieldText(const schematic::SymbolInstanceItem& s, std::string_view name) {
            const auto field = std::ranges::find(s.properties, name, &schematic::Property::name);
            return field == s.properties.end() ? std::string() : field->text.text;
        }

        schematic::Property* propertyIn(schematic::Property& property) {
            return &property;
        }

        const schematic::Property* propertyIn(const schematic::Property& property) {
            return &property;
        }

        schematic::Property* propertyIn(schematic::SymbolItem& item) {
            return qicad::getIf<schematic::Property>(&item);
        }

        const schematic::Property* propertyIn(const schematic::SymbolItem& item) {
            return qicad::getIf<schematic::Property>(&item);
        }

        /// After the members were read: allocate a UUID for an object that predates
        /// UUIDs for its kind, or report one missing from a newer file.
        void settleUuid(Ctx& c, Members& m, std::optional<Uuid>& uuid, std::int64_t introduced, const List& l, const std::string& path) {
            if (uuid || c.pc.failed()) {
                return;
            }
            if (c.version < introduced) {
                uuid = newUuid();  // stable from now on
                return;
            }
            c.pc.report(ErrorCode::MissingRequiredField, where(path, l.position),
                        "(" + l.head + " ...) requires a (uuid ...) member in a file of format " + std::to_string(c.version));
            m.invalidate();
        }

        std::optional<schematic::Fill> schematicFill(Ctx& c, const List& l, const std::string& path) {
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

        /// `(at X Y ANGLE)` where the layout requires the angle, held in `unit`.
        std::optional<geo::RigidTransform> placementWithAngle(Ctx& c, const List& l, const std::string& path, AngleUnit unit = AngleUnit::Degrees) {
            if (!arity(c, l, path, 3, 3)) {
                return std::nullopt;
            }
            return placement(c, l, path, unit);
        }

        /// `(at X Y)` where the layout omits the angle (sheets, images).
        std::optional<geo::RigidTransform> placementWithoutAngle(Ctx& c, const List& l, const std::string& path) {
            if (!arity(c, l, path, 2, 2)) {
                return std::nullopt;
            }
            return placement(c, l, path);
        }

        /// `(at X Y [ANGLE])` as `angle` (one of the constants below) allows,
        /// the angle being held in `unit`.
        void atMember(Ctx& c, Members& m, geo::RigidTransform& out, int angle, AngleUnit unit = AngleUnit::Degrees) {
            m.on("at", [&c, &out, angle, unit](const List& l, const std::string& at) {
                const auto v = angle > 0 ? placementWithAngle(c, l, at, unit) : angle < 0 ? placementWithoutAngle(c, l, at) : placement(c, l, at, unit);
                if (v) {
                    out = *v;
                }
                return v.has_value();
            });
        }

        /// `(at ...)` as `item`'s position.
        void atMember(Ctx& c, Members& m, PositionedItem& item, int angle, AngleUnit unit = AngleUnit::Degrees) {
            m.on("at", [&c, &item, angle, unit](const List& l, const std::string& at) {
                const auto v = angle > 0 ? placementWithAngle(c, l, at, unit) : angle < 0 ? placementWithoutAngle(c, l, at) : placement(c, l, at, unit);
                if (v) {
                    item.setPosition(*v);
                }
                return v.has_value();
            });
        }

        constexpr int withAngle = 1;
        constexpr int anyAngle = 0;
        constexpr int withoutAngle = -1;

        /// `(effects ...)`: `bareHide` accepts the historical bare `hide` there.
        void effectsMember(Ctx& c, Members& m, Text& text, Extra& extra, bool bareHide = false) {
            m.on("effects",
                 [&c, &text, &extra, bareHide](const List& e, const std::string& at) { return effects(c, e, at, text, extra, /*schematic=*/true, bareHide); });
        }

        void strokeMember(Ctx& c, Members& m, std::optional<Stroke>& out) {
            m.on("stroke", [&c, &out](const List& s, const std::string& at) {
                out = stroke(c, s, at);
                return out.has_value();
            });
        }

        void strokeMember(Ctx& c, Members& m, Stroke& out) {
            m.on("stroke", [&c, &out](const List& s, const std::string& at) {
                auto v = stroke(c, s, at);
                if (v) {
                    out = std::move(*v);
                }
                return v.has_value();
            });
        }

        void fillMember(Ctx& c, Members& m, schematic::Fill& out) {
            m.on("fill", [&c, &out](const List& s, const std::string& at) {
                auto v = schematicFill(c, s, at);
                if (v) {
                    out = std::move(*v);
                }
                return v.has_value();
            });
        }

        void fillMember(Ctx& c, Members& m, std::optional<schematic::Fill>& out) {
            m.on("fill", [&c, &out](const List& s, const std::string& at) {
                out = schematicFill(c, s, at);
                return out.has_value();
            });
        }

        void sizeMember(Ctx& c, Members& m, Vector2d& out) {
            m.on("size", [&c, &out](const List& v, const std::string& at) {
                const auto p = point(c, v, at);
                if (p) {
                    out = Vector2d{p->x(), p->y()};
                }
                return p.has_value();
            });
        }

        void marginsMember(Ctx& c, Members& m, std::optional<Margins>& out) {
            m.on("margins", [&c, &out](const List& v, const std::string& at) {
                out = margins(c, v, at);
                return out.has_value();
            });
        }

        /// The assembly/simulation booleans, always explicit yes/no.
        template <class Flag>
        void assemblyFlags(Members& m, Flag& excludeFromSimulation, Flag& inBom, Flag& onBoard, Flag& doNotPopulate) {
            m.boolean("exclude_from_sim", excludeFromSimulation, /*legacy=*/false);
            m.boolean("in_bom", inBom, /*legacy=*/false);
            m.boolean("on_board", onBoard, /*legacy=*/false);
            m.boolean("dnp", doNotPopulate, /*legacy=*/false);
        }

        template <class T>
        void assemblyFlags(Members& m, T& t) {
            if constexpr (requires { t.doNotPopulate; }) {
                assemblyFlags(m, t.excludeFromSimulation, t.inBom, t.onBoard, t.doNotPopulate);
            } else {
                assemblyFlags(m, t.excludeFromSimulation, t.inBom, t.onBoard, t.dnp);
            }
        }

        std::optional<schematic::Property> property(Ctx& c, const List& l, const std::string& path) {
            schematic::Property p;
            std::size_t first = 0;
            if (!l.args.empty() && l.args[0].isAtom() && !l.args[0].atom().quoted && l.args[0].atom().value == "private") {
                p.isPrivate = true;
                first = 1;
            }
            if (!positional(c, l, path, first, "a property name") || !positional(c, l, path, first + 1, "a property value")) {
                return std::nullopt;
            }
            p.name = l.args[first].atom().value;
            p.text.text = untilde(c, l.args[first + 1].atom().value);
            if (p.name == "Value") {
                p.text.text = overbarText(c, std::move(p.text.text));
            }
            Members m(c, l, path);
            atMember(c, m, p.position, withAngle);
            m.boolean("hide", p.hide, /*legacy=*/false);
            m.boolean("show_name", p.showName, /*legacy=*/true);
            m.boolean("do_not_autoplace", p.doNotAutoplace, /*legacy=*/true);
            effectsMember(c, m, p.text, p.effectsExtra);
            customProperties(c, m, p.customProperties);
            m.on("id", [](const List&, const std::string&) { return true; });  // inert historical field id: dropped
            m.run(first + 2, p.extra);
            m.require("at");
            if (!m.valid()) {
                return std::nullopt;
            }
            return p;
        }

        void propertyMembers(Ctx& c, Members& m, std::vector<schematic::Property>& out) {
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

        /// The record a graphic shape is drawn with.
        enum class ShapeKind {
            Polyline,
            Arc,
            Circle,
            Rectangle,
            Bezier,
            Ellipse,
            EllipseArc
        };

        std::optional<ShapeKind> shapeOf(std::string_view head) {
            if (head == "polyline")
                return ShapeKind::Polyline;
            if (head == "arc")
                return ShapeKind::Arc;
            if (head == "circle")
                return ShapeKind::Circle;
            if (head == "rectangle")
                return ShapeKind::Rectangle;
            if (head == "bezier")
                return ShapeKind::Bezier;
            if (head == "ellipse")
                return ShapeKind::Ellipse;
            if (head == "ellipse_arc")
                return ShapeKind::EllipseArc;
            return std::nullopt;
        }

        std::size_t xyCount(const std::vector<PathElement>& points) {
            return static_cast<std::size_t>(std::ranges::count_if(points, [](const PathElement& e) { return qicad::holdsAlternative<Point2d>(e); }));
        }

        std::optional<schematic::ShapeItem> graphic(Ctx& c, const List& l, const std::string& path, ShapeKind shape, Context _where) {
            schematic::ShapeItem g;
            g.isPrivate = leadingPrivate(c, l);
            Members m(c, l, path);
            const auto pointMember = [&](std::string name, std::optional<Point2d>& out) {
                m.on(std::move(name), [&c, &out](const List& p, const std::string& at) {
                    out = point(c, p, at);
                    return out.has_value();
                });
            };
            std::vector<PathElement> points;
            std::optional<Point2d> start;
            std::optional<Point2d> mid;
            std::optional<Point2d> end;
            std::optional<Point2d> center;
            std::optional<double> radius;
            std::optional<double> majorRadius;
            std::optional<double> minorRadius;
            std::optional<Angled> rotationAngle;
            std::optional<Angled> startAngle;
            std::optional<Angled> endAngle;
            m.on("pts", [&](const List& p, const std::string& at) { return assign(points, sx::points(c, p, at)); });
            pointMember("start", start);
            pointMember("mid", mid);
            pointMember("end", end);
            pointMember("center", center);
            m.number("radius", radius);
            m.number("major_radius", majorRadius);
            m.number("minor_radius", minorRadius);
            m.angle("rotation_angle", rotationAngle);
            m.angle("start_angle", startAngle);
            m.angle("end_angle", endAngle);
            strokeMember(c, m, g.stroke);
            fillMember(c, m, g.fill);
            m.on("start_shape", [&](const List& v, const std::string& at) {
                g.startShape = lineEnding(c, v, at);
                return g.startShape.has_value();
            });
            m.on("end_shape", [&](const List& v, const std::string& at) {
                g.endShape = lineEnding(c, v, at);
                return g.endShape.has_value();
            });
            m.uuid(g.uuid());
            m.boolean("locked", g.locked(), /*legacy=*/true);
            customProperties(c, m, g.customProperties);
            m.run(g.isPrivate ? 1 : 0, g.extra);
            switch (shape) {
                case ShapeKind::Polyline:
                    m.require("pts");
                    if (!points.empty() && xyCount(points) < 2) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "a polyline needs two or more points");
                        m.invalidate();
                    }
                    break;
                case ShapeKind::Bezier:
                    m.require("pts");
                    if (!points.empty() && xyCount(points) != 4) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "a bezier has exactly four points (start, two controls, end)");
                        m.invalidate();
                    }
                    break;
                case ShapeKind::Arc:
                    m.require("start");
                    m.require("mid");
                    m.require("end");
                    break;
                case ShapeKind::Circle:
                    m.require("center");
                    m.require("radius");
                    break;
                case ShapeKind::Rectangle:
                    m.require("start");
                    m.require("end");
                    break;
                case ShapeKind::EllipseArc:
                    m.require("start_angle");
                    m.require("end_angle");
                    [[fallthrough]];
                case ShapeKind::Ellipse:
                    m.require("center");
                    m.require("major_radius");
                    m.require("minor_radius");
                    m.require("rotation_angle");
                    break;
            }
            if (_where == Context::Sheet) {
                settleUuid(c, m, g.uuid(), schematic::versions::itemUuids, l, path);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            switch (shape) {
                case ShapeKind::Polyline:
                    g.shape = geo::BRep2d{{detail::pathLoop(points)}};
                    break;
                case ShapeKind::Bezier: {
                    std::vector<Point2d> controls;
                    for (const auto& element : points) {
                        if (const auto* p = qicad::getIf<Point2d>(&element)) {
                            controls.push_back(*p);
                        }
                    }
                    g.shape = geo::Bezier2d{controls[0], controls[1], controls[2], controls[3]};
                    break;
                }
                case ShapeKind::Arc: {
                    const auto arc = detail::arcThrough(*start, *mid, *end);
                    if (!arc) {
                        c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "an arc's start, mid and end are on a line");
                        return std::nullopt;
                    }
                    g.shape = *arc;
                    break;
                }
                case ShapeKind::Circle:
                    g.shape = geo::Circle2d{*center, *radius};
                    break;
                case ShapeKind::Rectangle:
                    if (radius) {
                        g.shape = geo::RoundBox2d{{*start, *end}, *radius};
                    } else {
                        g.shape = geo::Box2d{*start, *end};
                    }
                    break;
                case ShapeKind::Ellipse:
                    g.shape = geo::Ellipse2d{*center, Vector2d{*majorRadius, *minorRadius}, *rotationAngle};
                    break;
                case ShapeKind::EllipseArc:
                    g.shape = geo::EllipseArc2d{*center, Vector2d{*majorRadius, *minorRadius}, *rotationAngle, *startAngle, *endAngle - *startAngle};
                    break;
            }
            return g;
        }

        // --- connectivity --------------------------------------------------------------

        std::optional<schematic::WireItem> wire(Ctx& c, const List& l, const std::string& path) {
            schematic::WireItem w;
            w.bus = l.head == "bus";
            Members m(c, l, path);
            m.on("pts", [&](const List& p, const std::string& at) {
                auto v = points(c, p, at);
                if (!v) {
                    return false;
                }
                if (xyCount(*v) < 2) {
                    c.pc.report(ErrorCode::InvalidDimensions, where(at, p.position),
                                "a " + l.head + " needs two xy points, found " + std::to_string(xyCount(*v)));
                    return false;
                }
                w.points = std::move(*v);
                return true;
            });
            strokeMember(c, m, w.stroke);
            m.uuid(w.uuid);
            m.boolean("locked", w.locked, /*legacy=*/true);
            customProperties(c, m, w.customProperties);
            m.run(0, w.extra);
            m.require("pts");
            settleUuid(c, m, w.uuid, schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return w;
        }

        std::optional<schematic::JunctionItem> junction(Ctx& c, const List& l, const std::string& path) {
            schematic::JunctionItem j;
            Members m(c, l, path);
            atMember(c, m, j, anyAngle);
            m.number("diameter", j.diameter);
            m.on("color", [&](const List& v, const std::string& at) {
                j.color = color(c, v, at);
                return j.color.has_value();
            });
            m.uuid(j.uuid());
            m.boolean("locked", j.locked(), /*legacy=*/true);
            customProperties(c, m, j.customProperties);
            m.run(0, j.extra);
            m.require("at");
            settleUuid(c, m, j.uuid(), schematic::versions::junctionUuid, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return j;
        }

        std::optional<schematic::NoConnectItem> noConnect(Ctx& c, const List& l, const std::string& path) {
            schematic::NoConnectItem n;
            Members m(c, l, path);
            atMember(c, m, n, anyAngle);
            m.uuid(n.uuid());
            m.boolean("locked", n.locked(), /*legacy=*/true);
            customProperties(c, m, n.customProperties);
            m.run(0, n.extra);
            m.require("at");
            settleUuid(c, m, n.uuid(), schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return n;
        }

        std::optional<schematic::BusEntryItem> busEntry(Ctx& c, const List& l, const std::string& path) {
            schematic::BusEntryItem b;
            Members m(c, l, path);
            atMember(c, m, b, anyAngle);
            m.on("size", [&](const List& v, const std::string& at) {
                b.size = point(c, v, at);
                return b.size.has_value();
            });
            strokeMember(c, m, b.stroke);
            m.uuid(b.uuid());
            m.boolean("locked", b.locked(), /*legacy=*/true);
            customProperties(c, m, b.customProperties);
            m.run(0, b.extra);
            m.require("at");
            settleUuid(c, m, b.uuid(), schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        std::optional<schematic::TextKind> textKind(std::string_view head) {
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

        std::optional<schematic::LabelShape> labelShape(Ctx& c, const Node& n, const std::string& path, bool extended) {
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

        std::optional<schematic::TextItem> text(Ctx& c, const List& l, const std::string& path, schematic::TextKind kind, Context _where) {
            const std::size_t first = leadingPrivate(c, l) ? 1 : 0;
            if (!positional(c, l, path, first, "the text")) {
                return std::nullopt;
            }
            schematic::TextItem t;
            t.kind = kind;
            t.isPrivate = first == 1;
            t.text.text = overbarText(c, l.args[first].atom().value);
            const bool shaped =
                kind == schematic::TextKind::GlobalLabel || kind == schematic::TextKind::HierarchicalLabel || kind == schematic::TextKind::DirectiveLabel;
            Members m(c, l, path);
            m.boolean("exclude_from_sim", t.excludeFromSimulation, /*legacy=*/false);
            // Library text stores its angle in tenths of a degree.
            atMember(c, m, t, withAngle, _where == Context::Library ? AngleUnit::TenthsOfDegree : AngleUnit::Degrees);
            if (shaped) {
                m.on("shape", [&](const List& s, const std::string& at) {
                    if (!arity(c, s, at, 1, 1)) {
                        return false;
                    }
                    t.shape = labelShape(c, s.args[0], at, /*extended=*/true);
                    return t.shape.has_value();
                });
            }
            if (kind == schematic::TextKind::DirectiveLabel) {
                m.number("length", t.length);
            }
            m.boolean("fields_autoplaced", t.fieldsAutoplaced, /*legacy=*/true);
            // In library text a historical bare `hide` in the effects means hidden.
            effectsMember(c, m, t.text, t.effectsExtra, /*bareHide=*/_where == Context::Library);
            m.uuid(t.uuid());
            propertyMembers(c, m, t.properties);
            m.boolean("locked", t.locked(), /*legacy=*/true);
            customProperties(c, m, t.customProperties);
            m.run(first + 1, t.extra);
            m.require("at");
            if (shaped) {
                m.require("shape");
            }
            if (_where == Context::Sheet) {
                settleUuid(c, m, t.uuid(), schematic::versions::itemUuids, l, path);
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
        void boxMembers(Ctx& c, Members& m, T& b, std::optional<Point2d>& legacyStart, std::optional<Point2d>& legacyEnd) {
            m.boolean("exclude_from_sim", b.excludeFromSimulation, /*legacy=*/false);
            atMember(c, m, b, withAngle);
            sizeMember(c, m, b.size);
            marginsMember(c, m, b.margins);
            fillMember(c, m, b.fill);
            effectsMember(c, m, b.text, b.effectsExtra);
            m.uuid(b.uuid());
            if (c.version < (c.library ? symbolLibrary::versions::textBoxAtSize : schematic::versions::textBoxAtSize)) {
                m.on("start", [&c, &legacyStart](const List& v, const std::string& at) {
                    legacyStart = point(c, v, at);
                    return legacyStart.has_value();
                });
                m.on("end", [&c, &legacyEnd](const List& v, const std::string& at) {
                    legacyEnd = point(c, v, at);
                    return legacyEnd.has_value();
                });
            }
        }

        template <class T>
        bool settleBoxGeometry(Ctx& c, Members& m, T& b, const std::optional<Point2d>& start, const std::optional<Point2d>& end) {
            if (start && end) {
                b.setPosition(geo::RigidTransform{*start, Angled::degrees(0.0)});
                b.size = Vector2d{end->x() - start->x(), end->y() - start->y()};
                return true;
            }
            (void)c;
            m.require("at");
            m.require("size");
            return m.valid();
        }

        std::optional<schematic::TextBoxItem> textBox(Ctx& c, const List& l, const std::string& path, Context _where) {
            const std::size_t first = leadingPrivate(c, l) ? 1 : 0;
            if (!positional(c, l, path, first, "the text")) {
                return std::nullopt;
            }
            schematic::TextBoxItem b;
            b.isPrivate = first == 1;
            b.text.text = l.args[first].atom().value;
            Members m(c, l, path);
            std::optional<Point2d> start;
            std::optional<Point2d> end;
            boxMembers(c, m, b, start, end);
            strokeMember(c, m, b.stroke);
            m.boolean("locked", b.locked(), /*legacy=*/true);
            customProperties(c, m, b.customProperties);
            m.run(first + 1, b.extra);
            settleBoxGeometry(c, m, b, start, end);
            if (_where == Context::Sheet) {
                settleUuid(c, m, b.uuid(), schematic::versions::itemUuids, l, path);
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        std::optional<schematic::TableCell> tableCell(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            schematic::TableCell cell;
            cell.text.text = l.args[0].atom().value;
            Members m(c, l, path);
            std::optional<Point2d> start;
            std::optional<Point2d> end;
            boxMembers(c, m, cell, start, end);
            m.on("span", [&](const List& v, const std::string& at) {
                cell.span = cellSpan(c, v, at);
                return cell.span.has_value();
            });
            m.run(1, cell.extra);
            settleBoxGeometry(c, m, cell, start, end);
            settleUuid(c, m, cell.uuid(), schematic::versions::tableCellUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return cell;
        }

        std::optional<schematic::TableItem> table(Ctx& c, const List& l, const std::string& path) {
            schematic::TableItem t;
            Members m(c, l, path);
            m.integer("column_count", t.columnCount);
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
            m.uuid(t.uuid);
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
            m.boolean("locked", t.locked, /*legacy=*/true);
            customProperties(c, m, t.customProperties);
            m.run(0, t.extra);
            m.require("cells");
            settleUuid(c, m, t.uuid, schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// The factor that preserves the displayed size of an image read from a file
        /// before 20260623, from the horizontal resolution its decoder reports:
        /// P / 300 through 20230121, P / Pold after.  std::nullopt when no decoder
        /// can read the image, whose stored scale is then kept.  A PNG `pHYs` with
        /// unit 0 (aspect ratio only) has no resolution, so P = Pold = 300.
        std::optional<double> imageScaleFactor(std::int64_t version, const StringList& data) {
            std::string base64;
            for (const auto& chunk : data) {
                base64 += chunk;
            }
            const auto bytes = detail::decodeBase64(base64);
            if (!bytes) {
                return std::nullopt;
            }
            const auto resolution = detail::imageResolution(*bytes);
            if (!resolution) {
                return std::nullopt;
            }
            // P is the corrected PPI; Pold the historical one, which truncated the
            // decoder's value to an integer before converting and rounding.
            const auto [ppi, oldPpi] = detail::imagePpi(resolution);
            if (version <= schematic::versions::imageFixedPpi) {
                return static_cast<double>(ppi) / 300.0;
            }
            return static_cast<double>(ppi) / static_cast<double>(oldPpi);
        }

        std::optional<schematic::ImageItem> image(Ctx& c, const List& l, const std::string& path) {
            schematic::ImageItem img;
            Members m(c, l, path);
            geo::RigidTransform position;
            atMember(c, m, position, withoutAngle);
            std::optional<Angled> rotation;
            m.angle("rotate", rotation);
            m.number("scale", img.scale);
            m.number("opacity", img.opacity);
            m.uuid(img.uuid());
            m.on("data", [&](const List& v, const std::string& at) {
                StringList chunks;
                for (const auto& a : v.args) {
                    if (!a.isAtom() || a.atom().quoted || !isBase64(a.atom().value)) {
                        c.pc.report(ErrorCode::InvalidValue, where(at, a.position()), "image data is unquoted base64 chunks, found " + describe(a));
                        return false;
                    }
                    chunks.push_back(a.atom().value);
                }
                img.data = std::move(chunks);
                return true;
            });
            m.boolean("locked", img.locked(), /*legacy=*/true);
            customProperties(c, m, img.customProperties);
            m.run(0, img.extra);
            m.require("at");
            m.require("data");
            settleUuid(c, m, img.uuid(), schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            position.angle = rotation.value_or(Angled{});
            img.setPosition(position);
            if (img.opacity) {
                img.opacity = std::clamp(*img.opacity, 0.0, 1.0);
            }
            if (c.version < schematic::versions::imageScale) {
                // A missing scale is 1, and a converted scale of exactly 1 is omitted.
                if (const auto factor = imageScaleFactor(c.version, img.data)) {
                    const double converted = img.scale.value_or(1.0) * *factor;
                    img.scale = converted == 1.0 ? std::nullopt : std::optional(converted);
                }
            }
            return img;
        }

        std::optional<schematic::BusAliasItem> busAlias(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "an alias name")) {
                return std::nullopt;
            }
            // Bus aliases kept the old overbar notation until 20210621.
            const bool oldOverbar = c.version < schematic::versions::overbarBusAlias;
            schematic::BusAliasItem b;
            b.name = l.args[0].atom().value;
            if (oldOverbar) {
                b.name = convertOverbar(b.name, /*library=*/false);
            }
            Members m(c, l, path);
            m.on("members", [&](const List& v, const std::string& at) {
                auto list = stringList(c, v, at);
                if (list) {
                    b.members = std::move(*list);
                    if (oldOverbar) {
                        for (auto& member : b.members) {
                            member = convertOverbar(member, /*library=*/false);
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

        std::optional<schematic::NetChainItem> netChain(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a chain name")) {
                return std::nullopt;
            }
            schematic::NetChainItem n;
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
            m.string("net_class", n.netClass);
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

        bool validInstancePath(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a UUID path")) {
                return false;
            }
            if (!l.args[0].atom().value.starts_with("/")) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.args[0].position()), "instance path \"" + l.args[0].atom().value + "\" must begin with '/'");
                return false;
            }
            return true;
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

        /// `(pin_map_override (mode MODE) [(map NAME)] [(edit PIN PAD)]...)`, its
        /// children in any order: a repeated mode or map keeps the last value.
        std::optional<schematic::PinMapOverride> pinMapOverride(Ctx& c, const List& l, const std::string& path) {
            schematic::PinMapOverride o;
            Members m(c, l, path);
            m.on(
                "mode",
                [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 1, 1)) {
                        return false;
                    }
                    const auto mode = keyword<schematic::PinMapMode>(c, v.args[0], at,
                                                                     {{"library_default", schematic::PinMapMode::LibraryDefault},
                                                                      {"named_map", schematic::PinMapMode::NamedMap},
                                                                      {"identity", schematic::PinMapMode::Identity},
                                                                      {"delegate", schematic::PinMapMode::Delegate}});
                    if (mode) {
                        o.mode = *mode;
                    }
                    return mode.has_value();
                },
                /*repeatable=*/true);
            m.on(
                "map",
                [&](const List& v, const std::string& at) {
                    auto name = singleString(c, v, at);
                    if (name) {
                        o.map = std::move(*name);
                    }
                    return name.has_value();
                },
                /*repeatable=*/true);
            m.on(
                "edit",
                [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 2, 2)) {
                        return false;
                    }
                    o.edits.push_back(schematic::PinMapEdit{v.args[0].atom().value, v.args[1].atom().value});
                    return true;
                },
                /*repeatable=*/true);
            m.run(0, o.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return o;
        }

        void pinMapOverrideMember(Ctx& c, Members& m, std::optional<schematic::PinMapOverride>& out) {
            m.on("pin_map_override", [&c, &out](const List& v, const std::string& at) {
                out = pinMapOverride(c, v, at);
                return out.has_value();
            });
        }

        /// `(variant (name STRING) ...)`.  Before 20260306 the stored `in_bom` bit
        /// had the inverse meaning: it is inverted.
        std::optional<schematic::Variant> instanceVariant(Ctx& c, const List& l, const std::string& path) {
            schematic::Variant v;
            std::optional<std::string> name;
            Members m(c, l, path);
            m.string("name", name);
            m.boolean("dnp", v.dnp, /*legacy=*/false);
            m.boolean("exclude_from_sim", v.excludeFromSimulation, /*legacy=*/false);
            m.boolean("in_bom", v.inBom, /*legacy=*/false);
            m.boolean("on_board", v.onBoard, /*legacy=*/false);
            m.boolean("in_pos_files", v.inPositionFiles, /*legacy=*/false);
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
            m.string("symbol_override", v.symbolOverride);
            pinMapOverrideMember(c, m, v.pinMapOverride);
            m.run(0, v.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            v.name = std::move(name).value_or(std::string());
            if (v.inBom && c.version < schematic::versions::variantBomSemantics) {
                v.inBom = !*v.inBom;
            }
            return v;
        }

        void variantMembers(Ctx& c, Members& m, std::vector<schematic::Variant>& out) {
            m.on(
                "variant",
                [&c, &out](const List& v, const std::string& at) {
                    auto variant = instanceVariant(c, v, at);
                    if (variant && !variant->name.empty()) {  // one without a name is no variant's
                        out.push_back(std::move(*variant));
                    }
                    return variant.has_value();
                },
                /*repeatable=*/true);
        }

        std::optional<schematic::SymbolSheetInstance> symbolInstance(Ctx& c, const List& l, const std::string& path) {
            if (!validInstancePath(c, l, path)) {
                return std::nullopt;
            }
            schematic::SymbolSheetInstance s;
            s.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.string("reference", s.reference);
            m.integer("unit", s.unit);
            variantMembers(c, m, s.variants);
            m.run(1, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        std::optional<schematic::SheetInstance> sheetInstance(Ctx& c, const List& l, const std::string& path) {
            if (!validInstancePath(c, l, path)) {
                return std::nullopt;
            }
            schematic::SheetInstance s;
            s.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.string("page", s.page);
            variantMembers(c, m, s.variants);
            m.run(1, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        template <class Path, class Parse>
        std::optional<std::vector<schematic::InstanceProject<Path>>> instances(Ctx& c, const List& l, const std::string& path, Parse parsePath) {
            std::vector<schematic::InstanceProject<Path>> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (!n.isList() || n.list().head != "project") {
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
                        auto entry = parsePath(c, v, vp);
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

        std::optional<schematic::RuleAreaSheetInstance> ruleAreaInstance(Ctx& c, const List& l, const std::string& path) {
            if (!validInstancePath(c, l, path)) {
                return std::nullopt;
            }
            schematic::RuleAreaSheetInstance s;
            s.path = l.args[0].atom().value;
            Members m(c, l, path);
            m.on(
                "variant",
                [&](const List& v, const std::string& at) {
                    schematic::RuleAreaVariant variant;
                    std::optional<std::string> name;
                    Members members(c, v, at);
                    members.string("name", name);
                    members.boolean("dnp", variant.dnp, /*legacy=*/false);
                    members.boolean("exclude_from_sim", variant.excludeFromSimulation, /*legacy=*/false);
                    members.boolean("in_bom", variant.inBom, /*legacy=*/false);
                    members.run(0, variant.extra);
                    if (!members.valid()) {
                        return false;
                    }
                    if (name && !name->empty()) {
                        variant.name = std::move(*name);
                        s.variants.push_back(std::move(variant));
                    }
                    return true;
                },
                /*repeatable=*/true);
            m.run(1, s.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        std::optional<schematic::RuleAreaItem> ruleArea(Ctx& c, const List& l, const std::string& path) {
            schematic::RuleAreaItem r;
            Members m(c, l, path);
            assemblyFlags(m, r);
            m.boolean("locked", r.locked, /*legacy=*/true);
            m.on("polyline", [&](const List& v, const std::string& at) {
                auto g = graphic(c, v, at, ShapeKind::Polyline, Context::Library);
                if (g) {
                    r.boundary = std::move(*g);
                }
                return g.has_value();
            });
            // What a variant that leaves a flag out takes: the area's own as far as it is read.
            schematic::RuleAreaFlags inherited;
            m.on("instances", [&](const List& v, const std::string& at) {
                inherited = r.flags({}, {}, std::nullopt);
                return assign(r.instances, instances<schematic::RuleAreaSheetInstance>(c, v, at, ruleAreaInstance));
            });
            customProperties(c, m, r.customProperties);
            m.run(0, r.extra);
            m.require("polyline");  // exactly one: a second is a duplicate entry
            if (!m.valid()) {
                return std::nullopt;
            }
            // A flag of the area's own read after its variants changes none of theirs.
            const schematic::RuleAreaFlags own = r.flags({}, {}, std::nullopt);
            const auto keep = [](std::optional<bool>& flag, bool before, bool after) {
                if (!flag && before != after) {
                    flag = before;
                }
            };
            for (auto& project : r.instances) {
                for (auto& use : project.paths) {
                    for (auto& variant : use.variants) {
                        keep(variant.dnp, inherited.dnp, own.dnp);
                        keep(variant.excludeFromSimulation, inherited.excludeFromSimulation, own.excludeFromSimulation);
                        keep(variant.inBom, inherited.inBom, own.inBom);
                    }
                }
            }
            return r;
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

        std::optional<DefaultInstance> defaultInstance(Ctx& c, const List& l, const std::string& path) {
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
        /// `footprint`: they move to the symbol's Value and Footprint fields, an
        /// empty one leaving its field as it is.  The symbol has one field for all
        /// its instances, so where they need different texts they keep theirs, and
        /// cannot be written in the current format.
        void moveInstanceFields(Ctx& c, schematic::SymbolInstanceItem& s, const std::string& path) {
            const auto textIn = [&](const ExtraItem& item, std::string_view member) -> std::optional<std::string> {
                const auto* u = qicad::getIf<Unrecognized>(&item);
                if (!u || !nodeOf(*u).isList() || u->name() != member) {
                    return std::nullopt;
                }
                auto text = singleString(c, nodeOf(*u).list(), path + "/instances/" + std::string(member));
                if (text) {
                    *text = member == "value" ? valueText(c, std::move(*text)) : untilde(c, std::move(*text));
                }
                return text;
            };
            for (const auto& [member, name] : {std::pair{"value", "Value"}, std::pair{"footprint", "Footprint"}}) {
                const std::string local = fieldText(s, name);
                std::set<std::string> texts;
                for (const auto& project : s.instances) {
                    for (const auto& entry : project.paths) {
                        std::string text;
                        for (const auto& item : entry.extra) {
                            text = textIn(item, member).value_or(text);
                        }
                        texts.insert(text.empty() ? local : text);
                    }
                }
                if (texts.size() != 1) {
                    continue;
                }
                if (*texts.begin() != local) {
                    setField(s, name, *texts.begin());
                }
                for (auto& project : s.instances) {
                    for (auto& entry : project.paths) {
                        std::erase_if(entry.extra, [&](const ExtraItem& item) { return textIn(item, member).has_value(); });
                    }
                }
            }
        }

        /// Before 20230620 the Description field was also `ki_description`, which
        /// gives that field its text and nothing else.  Of the two the last in the
        /// file counts.
        template <class Item, class Added>
        void renameDescription(std::vector<Item>& items, const Added& added) {
            const auto named = [&items](std::string_view name) {
                return std::ranges::find_if(items, [name](const Item& item) {
                    const auto* property = propertyIn(item);
                    return property && property->name == name;
                });
            };
            for (auto old = named("ki_description"); old != items.end(); old = named("ki_description")) {
                const auto current = named("Description");
                if (current == items.end()) {
                    *old = added(propertyIn(*old)->text.text);
                    continue;
                }
                if (current < old) {
                    propertyIn(*current)->text.text = propertyIn(*old)->text.text;
                }
                items.erase(old);
            }
        }

        /// A field that has nothing but its text, hidden.
        schematic::Property hiddenField(std::string_view name, std::string text, const Point2d& position) {
            schematic::Property p;
            p.name = std::string(name);
            p.text.text = std::move(text);
            p.position = geo::RigidTransform{position, Angled::degrees(0.0)};
            p.hide = true;
            return p;
        }

        std::optional<schematic::SymbolInstancePin> symbolPin(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a pin number")) {
                return std::nullopt;
            }
            schematic::SymbolInstancePin pin;
            pin.number = l.args[0].atom().value;
            Members m(c, l, path);
            m.uuid(pin.uuid);
            m.string("alternate", pin.alternate);
            customProperties(c, m, pin.customProperties);
            std::vector<Node> unexpected;
            m.run(1, [&unexpected](const Node& n) { unexpected.push_back(n); });
            if (!unexpected.empty() && m.valid()) {
                c.pc.report(
                    ErrorCode::InvalidValue, where(path, unexpected.front().position()),
                    "a placed pin is exactly (pin NUMBER (uuid U) [(custom_property KEY VALUE)]... [(alternate NAME)]); found " + describe(unexpected.front()));
                m.invalidate();
            }
            if (c.version == schematic::versions::untrustedPinUuids) {
                // This version duplicated the parent symbol's UUID into its pins: the
                // placed pin gets a fresh identity of its own (not a library-pin UUID).
                pin.uuid = newUuid();
            }
            settleUuid(c, m, pin.uuid, schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return pin;
        }

        std::optional<schematic::SymbolInstanceItem> symbol(Ctx& c, const List& l, const std::string& path) {
            schematic::SymbolInstanceItem s;
            Members m(c, l, path);
            m.string("lib_name", s.libraryName);
            m.on("lib_id", [&](const List& v, const std::string& at) {
                auto id = singleString(c, v, at);
                if (id) {
                    s.libraryId = std::move(*id);
                }
                return id.has_value();
            });
            atMember(c, m, s, withAngle);
            m.integer("unit", s.unit);
            m.integer("body_style", s.bodyStyle);
            std::optional<std::int64_t> convert;
            if (c.version < schematic::versions::bodyStyle) {
                m.integer("convert", convert);  // its name before
            }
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
            assemblyFlags(m, s);
            m.boolean("in_pos_files", s.inPositionFiles, /*legacy=*/false);
            m.boolean("fields_autoplaced", s.fieldsAutoplaced, /*legacy=*/true);
            m.uuid(s.uuid());
            propertyMembers(c, m, s.properties);
            m.on(
                "pin",
                [&](const List& v, const std::string& at) {
                    auto pin = symbolPin(c, v, at);
                    if (pin) {
                        s.pins.push_back(std::move(*pin));
                    }
                    return pin.has_value();
                },
                /*repeatable=*/true);
            pinMapOverrideMember(c, m, s.pinMapOverride);
            m.on("instances", [&](const List& v, const std::string& at) {
                return assign(s.instances, instances<schematic::SymbolSheetInstance>(c, v, at, symbolInstance));
            });
            std::optional<DefaultInstance> defaultInst;
            if (c.version < schematic::versions::requiredMembers) {
                m.on("default_instance", [&](const List& v, const std::string& at) {
                    defaultInst = defaultInstance(c, v, at);
                    return defaultInst.has_value();
                });
            }
            customProperties(c, m, s.customProperties);
            m.run(0, s.extra);
            m.require("lib_id");
            m.require("at");
            if (defaultInst) {
                // Copied to the symbol's own fields; not written in the current format.
                if (defaultInst->reference) {
                    setField(s, "Reference", untilde(c, *defaultInst->reference));
                }
                if (defaultInst->unit) {
                    s.unit = defaultInst->unit;
                }
                if (defaultInst->value) {
                    setField(s, "Value", valueText(c, *defaultInst->value));
                }
                if (defaultInst->footprint) {
                    setField(s, "Footprint", untilde(c, *defaultInst->footprint));
                }
            }
            if (c.version < schematic::versions::instanceValueFootprint && !s.instances.empty()) {
                moveInstanceFields(c, s, path);
            }
            if (c.version < schematic::versions::requiredMembers) {
                // Absent, each is the first.
                if (!s.bodyStyle) {
                    s.bodyStyle = convert.value_or(1);
                }
                if (!s.unit) {
                    s.unit = 1;
                }
            }
            if (c.version < schematic::versions::descriptionField) {
                renameDescription(s.properties, [&s](std::string text) { return hiddenField("Description", std::move(text), s.position().position); });
            }
            if (c.version < schematic::versions::simulationFlag && fieldText(s, "Sim.Enable") == "0") {
                s.excludeFromSimulation = true;
                std::erase_if(s.properties, [](const schematic::Property& property) { return property.name == "Sim.Enable"; });
            }
            if (c.version >= schematic::versions::requiredMembers) {
                // Required in current writer output.
                static constexpr std::array<std::string_view, 7> required = {"unit",         "body_style", "exclude_from_sim", "in_bom", "on_board",
                                                                             "in_pos_files", "dnp"};
                for (const std::string_view member : required) {
                    m.require(member);
                }
            }
            settleUuid(c, m, s.uuid(), schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        std::optional<schematic::SheetPin> sheetPin(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the pin text") || !positional(c, l, path, 1, "a pin shape")) {
                return std::nullopt;
            }
            schematic::SheetPin pin;
            pin.text.text = overbarText(c, l.args[0].atom().value);
            const auto shape = labelShape(c, l.args[1], path, /*extended=*/false);
            if (!shape) {
                return std::nullopt;
            }
            pin.shape = *shape;
            Members m(c, l, path);
            atMember(c, m, pin, withAngle);
            m.uuid(pin.uuid());
            effectsMember(c, m, pin.text, pin.effectsExtra);
            customProperties(c, m, pin.customProperties);
            m.run(2, pin.extra);
            m.require("at");
            settleUuid(c, m, pin.uuid(), schematic::versions::itemUuids, l, path);
            if (!m.valid()) {
                return std::nullopt;
            }
            return pin;
        }

        std::optional<schematic::SheetItem> sheet(Ctx& c, const List& l, const std::string& path) {
            schematic::SheetItem s;
            Members m(c, l, path);
            atMember(c, m, s, withoutAngle);
            sizeMember(c, m, s.size);
            assemblyFlags(m, s);
            m.boolean("fields_autoplaced", s.fieldsAutoplaced, /*legacy=*/true);
            strokeMember(c, m, s.stroke);
            fillMember(c, m, s.fill);
            m.uuid(s.uuid());
            propertyMembers(c, m, s.properties);
            m.on(
                "pin",
                [&](const List& v, const std::string& at) {
                    auto pin = sheetPin(c, v, at);
                    if (pin) {
                        s.pins.push_back(std::move(*pin));
                    }
                    return pin.has_value();
                },
                /*repeatable=*/true);
            m.on("instances",
                 [&](const List& v, const std::string& at) { return assign(s.instances, instances<schematic::SheetInstance>(c, v, at, sheetInstance)); });
            customProperties(c, m, s.customProperties);
            m.run(0, s.extra);
            m.require("at");
            m.require("size");
            settleUuid(c, m, s.uuid(), schematic::versions::itemUuids, l, path);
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
            if (c.version < schematic::versions::requiredMembers) {
                for (const auto& [old, name] : {std::pair{"sheet name", "Sheetname"}, std::pair{"sheet file", "Sheetfile"}}) {
                    const auto field =
                        std::ranges::find_if(s.properties, [old](const schematic::Property& property) { return asciiLowered(property.name) == old; });
                    if (field != s.properties.end() && std::ranges::find(s.properties, name, &schematic::Property::name) == s.properties.end()) {
                        field->name = name;
                    }
                }
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            return s;
        }

        // --- library symbols -----------------------------------------------------------

        std::optional<schematic::PinElectricalType> pinType(Ctx& c, const Node& n, const std::string& path) {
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

        std::optional<schematic::PinGraphicStyle> pinStyle(Ctx& c, const Node& n, const std::string& path) {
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

        std::optional<schematic::PinText> pinText(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "the text")) {
                return std::nullopt;
            }
            schematic::PinText t;
            t.text.text = overbarText(c, untilde(c, l.args[0].atom().value));
            Members m(c, l, path);
            effectsMember(c, m, t.text, t.effectsExtra);
            m.run(1, t.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            return t;
        }

        /// Bare `hide` is the historical form in pin_names, pin_numbers and library
        /// pins before 20241004.
        bool legacyHide(const Ctx& c) {
            return c.version < (c.library ? symbolLibrary::versions::normalizedHide : schematic::versions::normalizedHide);
        }

        /// Pin numbers are opaque when read, but an older `[...]` number the current
        /// stacked-pin notation would read differently is respelled with its
        /// escapes: before 20250901 it is one literal number, which becomes a
        /// one-item stacked list with `[`, `]`, `,`, `-` and `\` escaped; before
        /// 20260622 a backslash in it was literal, and is escaped.
        std::string upgradePinNumber(const Ctx& c, const std::string& number) {
            if (c.version >= symbolLibrary::versions::stackedPinEscapes || number.size() < 2 || !number.starts_with('[') || !number.ends_with(']')) {
                return number;
            }
            return detail::respelledPinNumber(number, c.version < symbolLibrary::versions::stackedPins);
        }

        std::optional<schematic::LibraryPin> libraryPin(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "an electrical type") || !positional(c, l, path, 1, "a graphical style")) {
                return std::nullopt;
            }
            schematic::LibraryPin pin;
            const auto type = pinType(c, l.args[0], path);
            const auto style = pinStyle(c, l.args[1], path);
            if (!type || !style) {
                return std::nullopt;
            }
            pin.type = *type;
            pin.style = *style;
            Members m(c, l, path);
            m.on("at", [&](const List& v, const std::string& at) {
                pin.at = placementWithAngle(c, v, at);
                return pin.at.has_value();
            });
            m.number("length", pin.length);
            m.on("name", [&](const List& v, const std::string& at) {
                pin.name = pinText(c, v, at);
                return pin.name.has_value();
            });
            m.on("number", [&](const List& v, const std::string& at) {
                pin.number = pinText(c, v, at);
                return pin.number.has_value();
            });
            m.on("number_display", [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 1, 1)) {
                    return false;
                }
                const auto display = keyword<schematic::PinNumberDisplay>(c, v.args[0], at,
                                                                          {{"all", schematic::PinNumberDisplay::All},
                                                                           {"first", schematic::PinNumberDisplay::First},
                                                                           {"first_and_icon", schematic::PinNumberDisplay::FirstAndIcon},
                                                                           {"first_and_count", schematic::PinNumberDisplay::FirstAndCount},
                                                                           {"icon_only", schematic::PinNumberDisplay::IconOnly}});
                pin.numberDisplay = display.value_or(schematic::PinNumberDisplay::All);
                return display.has_value();
            });
            m.boolean("stack_icon_on_name", pin.stackIconOnName, /*legacy=*/false);
            m.boolean("hide", pin.hide, legacyHide(c));
            m.on(
                "alternate",
                [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 3, 3)) {
                        return false;
                    }
                    const auto atType = pinType(c, v.args[1], at);
                    const auto atStyle = pinStyle(c, v.args[2], at);
                    if (!atType || !atStyle) {
                        return false;
                    }
                    pin.alternates.push_back(schematic::PinAlternate{v.args[0].atom().value, *atType, *atStyle});
                    return true;
                },
                /*repeatable=*/true);
            customProperties(c, m, pin.customProperties);  // library pins have no UUID: one is kept as unknown
            m.run(2, pin.extra);
            if (!m.valid()) {
                return std::nullopt;
            }
            if (c.library && pin.number) {
                std::string read = std::move(pin.number->text.text);
                pin.number->text.text = upgradePinNumber(c, read);
                if (pin.number->text.text != read) {
                    pin.originalNumber = std::move(read);
                }
            }
            return pin;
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

        /// Whether a symbol-library `arc` uses the representation before 20211014:
        /// `(radius (at CX CY) (length R) (angles START END))` with the endpoints,
        /// identified by `length` or `angles`; in a schematic's cache, at any
        /// version.
        bool legacyArc(const Ctx& c, const List& l) {
            // A library is selected by its version; a schematic's cache by the form.
            if (l.head != "arc" || (c.library && c.version >= symbolLibrary::versions::modernArcs)) {
                return false;
            }
            const auto ri = childIndex(l, "radius");
            if (!ri) {
                return false;
            }
            const List& radius = l.args[*ri].list();
            return childIndex(radius, "length").has_value() || childIndex(radius, "angles").has_value();
        }

        /// `(HEAD X Y)` among the children of `l`, without reporting.
        std::optional<Point2d> quietPoint(const List& l, std::string_view head) {
            const auto i = childIndex(l, head);
            if (!i) {
                return std::nullopt;
            }
            const List& p = l.args[*i].list();
            if (p.args.size() != 2 || !p.args[0].isAtom() || !p.args[1].isAtom() || p.args[0].atom().quoted || p.args[1].atom().quoted ||
                !sexpr::isNumber(p.args[0].atom().value) || !sexpr::isNumber(p.args[1].atom().value)) {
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
            return Point2d{*x, *y};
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
        std::optional<List> upgradeLegacyArc(const List& arc) {
            const auto round = [](double v) {
                return std::round(v * 1e6) / 1e6;
            };
            const auto ri = childIndex(arc, "radius");
            const auto s = quietPoint(arc, "start");
            const auto e = quietPoint(arc, "end");
            const auto centre = quietPoint(arc.args[*ri].list(), "at");
            if (!s || !e || !centre) {
                return std::nullopt;
            }
            const Point2d c{round(centre->x()), round(centre->y())};
            const Point2d start{round(s->x()), round(s->y())};
            const Point2d end{round(e->x()), round(e->y())};
            const double sx = start.x() - c.x();
            const double sy = start.y() - c.y();
            const double ex = end.x() - c.x();
            const double ey = end.y() - c.y();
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
            const auto setPoint = [&out](std::string_view head, const Point2d& p) {
                List& l = qicad::get<List>(out.args[*childIndex(out, head)].value);
                List rounded(l.head);
                rounded.position = l.position;
                rounded.number(p.x());
                rounded.number(p.y());
                l = std::move(rounded);
            };
            setPoint("start", start);
            setPoint("end", end);
            List mid("mid");
            mid.position = arc.args[*ri].position();
            mid.number(round(c.x() + r * mx));
            mid.number(round(c.y() + r * my));
            out.args[*ri] = Node(std::move(mid));
            return out;
        }

        /// A library-symbol shape, in a library or a schematic's cache: one without
        /// a stroke has the stored default (width 0, type default).
        std::optional<schematic::ShapeItem> libraryShape(Ctx& c, const List& l, const std::string& path, ShapeKind shape) {
            auto g = graphic(c, l, path, shape, Context::Library);
            if (g && !g->stroke) {
                g->stroke = Stroke{.width = 0.0, .type = StrokeType::Default, .color = {}, .extra = {}};
            }
            return g;
        }

        /// Graphics, text, text boxes and pins, appended to `items` in order.  A
        /// legacy library arc is converted to the current representation; one whose
        /// centre and endpoints define no arc is dropped.
        template <class Item>
        void drawItemMembers(Ctx& c, Members& m, std::vector<Item>& items) {
            static constexpr std::array<std::string_view, 7> shapes = {"polyline", "arc", "circle", "rectangle", "bezier", "ellipse", "ellipse_arc"};
            for (const std::string_view head : shapes) {
                m.on(
                    std::string(head),
                    [&c, &items](const List& v, const std::string& at) {
                        if (legacyArc(c, v)) {
                            const auto upgraded = upgradeLegacyArc(v);
                            if (!upgraded) {
                                return true;  // KiCad could not draw it either
                            }
                            bindItem<Item, schematic::ShapeItem>(c, items, Node(v), [&] { return libraryShape(c, *upgraded, at, ShapeKind::Arc); });
                            return true;
                        }
                        bindItem<Item, schematic::ShapeItem>(c, items, Node(v), [&] { return libraryShape(c, v, at, *shapeOf(v.head)); });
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
                    if (std::ranges::any_of(extensions, [&v](std::string_view h) { return childIndex(v, h).has_value(); })) {
                        items.push_back(keptAs<Item>(Node(v)));
                        return true;
                    }
                    bindItem<Item, schematic::TextItem>(c, items, Node(v), [&] { return text(c, v, at, schematic::TextKind::Text, Context::Library); });
                    return true;
                },
                true);
            m.on(
                "text_box",
                [&c, &items](const List& v, const std::string& at) {
                    bindItem<Item, schematic::TextBoxItem>(c, items, Node(v), [&] { return textBox(c, v, at, Context::Library); });
                    return true;
                },
                true);
            m.on(
                "pin",
                [&c, &items](const List& v, const std::string& at) {
                    bindItem<Item, schematic::LibraryPin>(c, items, Node(v), [&] { return libraryPin(c, v, at); });
                    return true;
                },
                true);
        }

        std::optional<schematic::SymbolBody> body(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a body name")) {
                return std::nullopt;
            }
            schematic::SymbolBody b;
            b.name = symbolName(c, l.args[0].atom().value);
            Members m(c, l, path);
            // Read in a schematic's lib_symbols cache too.  The schematic
            // document's body syntax omits it, but KiCad writes it there
            // (seen in a user's KiCad 10 schematic) and the document's unit
            // suffix rule relies on it.  Our reading, pending the document.
            m.string("unit_name", b.unitName);
            drawItemMembers(c, m, b.items);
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
            m.run(1, [&b](const Node& n) { b.items.push_back(keptAs<schematic::SymbolBodyItem>(n)); });
            if (!m.valid()) {
                return std::nullopt;
            }
            return b;
        }

        /// `(jumper_pin_groups (PIN-NUMBER ...) ...)`.  The groups are lists without
        /// a head keyword: a group beginning with a quoted pin number is read with an
        /// empty head, one beginning with an unquoted pin number has it as its head.
        std::optional<std::vector<StringList>> jumperPinGroups(Ctx& c, const List& l, const std::string& path) {
            std::vector<StringList> out;
            for (std::size_t i = 0; i < l.args.size(); ++i) {
                const Node& n = l.args[i];
                const std::string at = path + "/" + std::to_string(i);
                if (!n.isList()) {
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

        std::optional<schematic::AssociatedFootprints> associatedFootprints(Ctx& c, const List& l, const std::string& path) {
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

        std::optional<schematic::SymbolPinMaps> pinMaps(Ctx& c, const List& l, const std::string& path) {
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

        /// The members only the symbol-library specification gives layouts for.
        /// A derived symbol's canonical members are only the associations, pin maps
        /// and embedded resources among them.
        void libraryMembers(Ctx& c, Members& m, Symbol& s, bool derived) {
            m.on("associated_footprints", [&](const List& v, const std::string& at) {
                s.associatedFootprints() = associatedFootprints(c, v, at);
                return s.associatedFootprints().has_value();
            });
            m.on("pin_maps", [&](const List& v, const std::string& at) {
                s.pinMaps() = pinMaps(c, v, at);
                return s.pinMaps().has_value();
            });
            m.boolean("embedded_fonts", s.embeddedFonts(), /*legacy=*/false);
            m.on("embedded_files", [&](const List& v, const std::string& at) {
                return assign(s.embeddedFiles(), embeddedFiles(c, v, at));  // old checksums are kept verbatim
            });
            if (derived) {
                return;
            }
            m.on("jumper_pin_groups", [&](const List& v, const std::string& at) { return assign(s.jumperPinGroups(), jumperPinGroups(c, v, at)); });
        }

        /// Validate a local symbol name: nonempty, without `<`, `>`, `"`, `\`, `:`,
        /// tab, CR or LF.
        bool checkSymbolName(Ctx& c, const std::string& name, std::string_view what, const List& l, const std::string& path) {
            if (isCanonicalSymbolName(name)) {
                return true;
            }
            c.pc.report(ErrorCode::InvalidValue, where(path, l.position),
                        std::string(what) + " \"" + name + "\" is not a valid symbol name (nonempty, without < > \" \\ : tab, CR or LF)");
            return false;
        }

        std::optional<Symbol> librarySymbol(Ctx& c, const List& l, const std::string& path) {
            if (!positional(c, l, path, 0, "a library identifier")) {
                return std::nullopt;
            }
            Symbol s;
            s.libraryId() = symbolName(c, l.args[0].atom().value);
            // A library reads a qualified `Lib:Part` as its local name `Part`; `Lib:`
            // is an external lookup nickname.  Bodies named after the qualified name
            // are renamed with it.
            std::string qualified;
            if (const auto colon = s.libraryId().find(':'); c.library && colon != std::string::npos) {
                qualified = s.libraryId();
                s.libraryId().erase(0, colon + 1);
            }
            if (c.library && !checkSymbolName(c, s.libraryId(), "symbol name", l, path)) {
                return std::nullopt;
            }
            const bool derived = c.library && childIndex(l, "extends").has_value();
            Members m(c, l, path);
            m.on("extends", [&](const List& v, const std::string& at) {
                s.extends() = singleString(c, v, at);
                if (s.extends()) {
                    s.extends() = symbolName(c, std::move(*s.extends()));
                    if (c.library && !checkSymbolName(c, *s.extends(), "the parent name", v, at)) {
                        return false;
                    }
                }
                return s.extends().has_value();
            });
            m.on(
                "property",
                [&c, &s](const List& v, const std::string& at) {
                    bindItem<schematic::SymbolItem, schematic::Property>(c, s.items(), Node(v), [&] { return property(c, v, at); });
                    return true;
                },
                true);
            // The assembly and simulation flags have their ordinary meaning on a
            // derived symbol too.
            m.boolean("exclude_from_sim", s.excludeFromSimulation(), /*legacy=*/false);
            m.boolean("in_bom", s.inBom(), /*legacy=*/false);
            m.boolean("on_board", s.onBoard(), /*legacy=*/false);
            m.boolean("in_pos_files", s.inPositionFiles(), /*legacy=*/false);
            std::vector<schematic::SymbolBodyItem> rootItems;
            if (c.library) {
                libraryMembers(c, m, s, derived);
            } else {
                // A schematic's cache lists footprint associations and pin maps
                // among its members, in the symbol library's layout.
                m.on("associated_footprints", [&](const List& v, const std::string& at) {
                    s.associatedFootprints() = associatedFootprints(c, v, at);
                    return s.associatedFootprints().has_value();
                });
                m.on("pin_maps", [&](const List& v, const std::string& at) {
                    s.pinMaps() = pinMaps(c, v, at);
                    return s.pinMaps().has_value();
                });
                // The cache's outer definitions own their font-embedding flag
                // and resource records too, as the symbol library documents
                // them, from the schematic format's 20240620; placed symbol
                // instances and nested bodies have no such member, and this
                // parser reads only the outer definitions.
                m.boolean("embedded_fonts", s.embeddedFonts(), /*legacy=*/false);
                m.on("embedded_files", [&](const List& v, const std::string& at) {
                    return assign(s.embeddedFiles(), embeddedFiles(c, v, at));  // old checksums are kept verbatim
                });
            }
            // A derived symbol's other members are non-canonical extension material:
            // kept verbatim in place, never applied.
            if (!derived) {
                m.on("power", [&](const List& v, const std::string& at) {
                    if (!arity(c, v, at, 0, 1)) {
                        return false;
                    }
                    if (v.args.empty()) {
                        s.power() = schematic::PowerKind::Global;  // (power) with no value means global
                        return true;
                    }
                    s.power() =
                        keyword<schematic::PowerKind>(c, v.args[0], at, {{"global", schematic::PowerKind::Global}, {"local", schematic::PowerKind::Local}});
                    return s.power().has_value();
                });
                m.on("pin_names", [&](const List& v, const std::string& at) {
                    schematic::PinNames pn;
                    Members pm(c, v, at);
                    pm.number("offset", pn.offset);
                    pm.boolean("hide", pn.hide, legacyHide(c));
                    pm.run(0, pn.extra);
                    if (!pm.valid()) {
                        return false;
                    }
                    s.pinNames() = std::move(pn);
                    return true;
                });
                m.on("pin_numbers", [&](const List& v, const std::string& at) {
                    schematic::PinNumbers pn;
                    Members pm(c, v, at);
                    pm.boolean("hide", pn.hide, legacyHide(c));
                    pm.run(0, pn.extra);
                    if (!pm.valid()) {
                        return false;
                    }
                    s.pinNumbers() = std::move(pn);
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
                    s.bodyStyles() = std::move(styles);
                    return true;
                });
                m.boolean("duplicate_pin_numbers_are_jumpers", s.duplicatePinNumbersAreJumpers(), /*legacy=*/false);
                drawItemMembers(c, m, rootItems);  // compatible input: items outside any body
                m.on(
                    "symbol",
                    [&c, &s](const List& v, const std::string& at) {
                        bindItem<schematic::SymbolItem, schematic::SymbolBody>(c, s.items(), Node(v), [&] { return body(c, v, at); });
                        return true;
                    },
                    true);
            }
            m.run(1, [&s](const Node& n) { s.items().push_back(keptAs<schematic::SymbolItem>(n)); });
            if (c.version < (c.library ? symbolLibrary::versions::descriptionField : schematic::versions::descriptionField)) {
                renameDescription(s.items(), [](std::string text) { return hiddenField("Description", std::move(text), {}); });
            }
            if (!m.valid()) {
                return std::nullopt;
            }
            if (derived) {
                return s;  // a derived symbol's bodies are kept verbatim
            }
            if (!qualified.empty()) {
                for (auto& item : s.items()) {
                    if (auto* b = qicad::getIf<schematic::SymbolBody>(&item); b && b->name.starts_with(qualified + "_")) {
                        schematic::SymbolBody renamed = *b;
                        renamed.name = s.libraryId() + b->name.substr(qualified.size());
                        if (schematic::bodyUnitAndStyle(s, renamed)) {
                            b->name = std::move(renamed.name);
                        }
                    }
                }
            }
            // Drawing items and pins outside any body belong to unit 1, style 1, in
            // libraries and caches: they move into that body (created after the
            // others when missing).
            if (!rootItems.empty()) {
                const auto colon = s.libraryId().find(':');
                const std::string name = (colon == std::string::npos ? s.libraryId() : s.libraryId().substr(colon + 1)) + "_1_1";
                auto it = std::ranges::find_if(s.items(), [&](const schematic::SymbolItem& item) {
                    const auto* b = qicad::getIf<schematic::SymbolBody>(&item);
                    return b != nullptr && b->name == name;
                });
                if (it == s.items().end()) {
                    s.items().emplace_back(schematic::SymbolBody{name, std::nullopt, {}});
                    it = std::prev(s.items().end());
                }
                auto& unit = qicad::get<schematic::SymbolBody>(*it);
                unit.items.insert(unit.items.end(), std::make_move_iterator(rootItems.begin()), std::make_move_iterator(rootItems.end()));
            }
            // Before 20250827 body styles were not reliably declared: an actual
            // alternate (style 2) body declares the De Morgan style.
            if (c.library && c.version < symbolLibrary::versions::explicitBodyStyles && !s.bodyStyles() &&
                std::ranges::any_of(
                    s.items(),
                    [&s](const schematic::SymbolItem& item) {
                        const auto* b = qicad::getIf<schematic::SymbolBody>(&item);
                        const auto unitStyle = b ? schematic::bodyUnitAndStyle(s, *b) : std::nullopt;
                        return unitStyle && unitStyle->second == 2;
                    })) {
                s.bodyStyles() = schematic::BodyStyles{.demorgan = true, .names = {}};
            }
            return s;
        }

        std::optional<std::vector<schematic::LibraryEntry>> librarySymbols(Ctx& c, const List& l, const std::string& path) {
            std::vector<schematic::LibraryEntry> out;
            std::set<std::string> ids;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return std::nullopt;
                }
                if (!n.isList() || n.list().head != "symbol") {
                    out.push_back(keptAs<schematic::LibraryEntry>(n));
                    continue;
                }
                const std::string at = path + "/symbol[" + std::to_string(index++) + "]";
                auto s = librarySymbol(c, n.list(), at);
                if (!s) {
                    if (!c.pc.failed()) {
                        out.push_back(keptAs<schematic::LibraryEntry>(n));
                    }
                    continue;
                }
                if (!ids.insert(s->libraryId()).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, n.position()), "library symbol \"" + s->libraryId() + "\" is defined more than once");
                    out.push_back(keptAs<schematic::LibraryEntry>(n));
                    continue;
                }
                out.emplace_back(std::move(*s));
            }
            return out;
        }

        std::optional<schematic::LegacySymbolSheetInstance> legacySymbolInstance(Ctx& c, const List& l, const std::string& path) {
            if (!validInstancePath(c, l, path)) {
                return std::nullopt;
            }
            schematic::LegacySymbolSheetInstance s;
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
        std::optional<std::vector<T>> pathList(Ctx& c, const List& l, const std::string& path, Parse parse) {
            std::vector<T> out;
            std::size_t index = 0;
            for (const auto& n : l.args) {
                if (!n.isList() || n.list().head != "path") {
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

        /// From 20240620 `|` may not appear in an unquoted atom, except as the
        /// literal delimiter atoms of embedded-file data (checked when it is bound).
        void checkSchematicBars(Ctx& c, const List& root, const std::string& path) {
            List outside(root.head);
            outside.position = root.position;
            for (const auto& n : root.args) {
                if (!n.isList()) {
                    outside.args.push_back(n);
                } else if (n.list().head != "embedded_files") {
                    checkBars(c, n.list(), path, schematic::versions::barDelimitsAtoms);
                } else {
                    List files(n.list().head);
                    for (const auto& f : n.list().args) {
                        if (!f.isList() || f.list().head != "file") {
                            files.args.push_back(f);
                            continue;
                        }
                        List file(f.list().head);
                        file.position = f.list().position;
                        for (const auto& member : f.list().args) {
                            if (!member.isList() || member.list().head != "data") {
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
            checkBars(c, outside, path, schematic::versions::barDelimitsAtoms);
        }

        // --- upgrading older schematics ------------------------------------------------

        /// The last UUID of an instance path.
        std::string_view finalUuid(std::string_view path) {
            const auto slash = path.rfind('/');
            return slash == std::string_view::npos ? path : path.substr(slash + 1);
        }

        template <class T>
        T* itemWithUuid(schematic::Content& s, std::string_view uuid) {
            if (uuid.empty()) {
                return nullptr;
            }
            for (auto& item : s.items) {
                if (auto* v = qicad::getIf<T>(&item)) {
                    const std::optional<Uuid>& id = [&]() -> const std::optional<Uuid>& {
                        if constexpr (std::derived_from<T, PositionedItem>) {
                            return v->uuid();
                        } else {
                            return v->uuid;
                        }
                    }();
                    if (id && id->str() == uuid) {
                        return v;
                    }
                }
            }
            return nullptr;
        }

        /// The entry for `path` in project `name` of an `instances` list, created
        /// (with project and list) when missing.
        template <class Path>
        Path& instanceEntry(std::vector<schematic::InstanceProject<Path>>& projects, const std::string& name, const std::string& path) {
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

        /// Move what a historical root records of the uses of its own sheets and
        /// symbols to them, each under the path of the sheet it is on: that of the
        /// root.  What it records of others, in the files below it, stays, with
        /// those paths starting with the root UUID too (they omitted it before
        /// 20221002); Schematic::upgradeInstances() moves it.
        void upgradeInstances(Ctx& c, schematic::Content& s) {
            if (!s.rootSheetId || c.version >= schematic::versions::perSheetInstances) {
                return;
            }
            const std::string root = "/" + s.rootSheetId->str();
            const auto fullPath = [&](std::string path) {
                if (c.version >= schematic::versions::perSymbolInstances) {
                    return path;
                }
                return path == "/" ? root : root + path;
            };
            // The UUID of what is on the root sheet itself, else none.
            const auto onRoot = [&root](std::string_view path) {
                const std::string_view id = finalUuid(path);
                return path.size() == root.size() + 1 + id.size() && path.starts_with(root) ? id : std::string_view();
            };
            std::vector<schematic::SheetInstance> sheets;
            for (auto& entry : s.sheetInstances) {
                entry.path = fullPath(std::move(entry.path));
                if (entry.path == root) {
                    entry.path = "/";
                }
                auto* sheet = itemWithUuid<schematic::SheetItem>(s, onRoot(entry.path));
                if (!sheet) {
                    sheets.push_back(std::move(entry));
                    continue;
                }
                auto& target = instanceEntry(sheet->instances, c.projectName, root);
                if (entry.page) {
                    target.page = std::move(entry.page);
                }
                target.extra.insert(target.extra.end(), entry.extra.begin(), entry.extra.end());
            }
            s.sheetInstances = std::move(sheets);
            // Ones this library does not know the meaning of any more stay as they are.
            if (c.version >= schematic::versions::perSymbolInstances) {
                return;
            }
            std::vector<schematic::LegacySymbolSheetInstance> symbols;
            for (auto& entry : s._legacy.symbolInstances()) {
                entry.path = fullPath(std::move(entry.path));
                if (entry.value) {
                    entry.value = valueText(c, std::move(*entry.value));
                }
                if (entry.footprint) {
                    entry.footprint = untilde(c, std::move(*entry.footprint));
                }
                auto* symbol = itemWithUuid<schematic::SymbolInstanceItem>(s, onRoot(entry.path));
                if (!symbol) {
                    symbols.push_back(std::move(entry));
                    continue;
                }
                auto& target = instanceEntry(symbol->instances, c.projectName, root);
                if (entry.reference) {
                    target.reference = std::move(entry.reference);
                }
                if (entry.unit) {
                    target.unit = entry.unit;
                }
                target.extra.insert(target.extra.end(), entry.extra.begin(), entry.extra.end());
                if (!entry.value.value_or("").empty()) {
                    setField(*symbol, "Value", std::move(*entry.value));
                }
                if (!entry.footprint.value_or("").empty()) {
                    setField(*symbol, "Footprint", std::move(*entry.footprint));
                }
            }
            s._legacy.symbolInstances() = std::move(symbols);
        }

        void upgradeSpellings(Ctx& c, List& root, const std::string& path) {
            for (auto& child : root.args) {
                if (!child.isList()) {
                    continue;
                }
                List& l = qicad::get<List>(child.value);
                if (l.head == "page") {
                    if (c.version < schematic::versions::paperSpelling) {
                        l.head = "paper";
                    } else {
                        c.pc.report(ErrorCode::InvalidValue, where(path + "/page", l.position),
                                    "(page ...) is the spelling before format " + std::to_string(schematic::versions::paperSpelling) +
                                        "; this schematic uses (paper ...)");
                    }
                } else if (l.head == "paper" && c.version < schematic::versions::paperSpelling) {
                    c.pc.report(ErrorCode::InvalidValue, where(path + "/paper", l.position),
                                "(paper ...) begins at format " + std::to_string(schematic::versions::paperSpelling) + "; a schematic of format " +
                                    std::to_string(c.version) + " uses (page ...)");
                }
            }
        }

        // --- symbol libraries ----------------------------------------------------------

        /// From 20240529 `|` may not appear in an unquoted atom of a symbol library,
        /// except as the literal delimiter atoms of embedded-file data (checked when
        /// it is bound).
        void checkLibraryBars(Ctx& c, const List& l, const std::string& path, bool embeddedFile = false) {
            List atoms(l.head);
            atoms.position = l.position;
            for (const auto& n : l.args) {
                if (c.pc.failed()) {
                    return;
                }
                if (!n.isList()) {
                    atoms.args.push_back(n);
                    continue;
                }
                const List& child = n.list();
                if (embeddedFile && child.head == "data") {
                    continue;
                }
                checkLibraryBars(c, child, path + "/" + child.head, l.head == "embedded_files" && child.head == "file");
            }
            checkBars(c, atoms, path, symbolLibrary::versions::barDelimitsAtoms);
        }

        /// Before 20260826 a bold stroke font's `thickness` was its rendered width;
        /// the current format stores the base width, which bold text renders at 1.6
        /// times.  The stored width is rounded to a whole internal unit (1e-4 mm),
        /// then divided by 1.6 and rounded to the nearest unit again.  A font without a `face`, or with `KiCad
        /// Font` or `Default Font`, is a stroke font; other faces are outline fonts.
        void baseBoldThickness(Ctx& c, List& font, const std::string& path) {
            bool bold = false;
            for (const auto& a : font.args) {
                if (a.isAtom() && !a.atom().quoted && a.atom().value == "bold") {
                    bold = true;
                } else if (a.isList() && a.list().head == "bold") {
                    bold = a.list().args.empty() ||
                           (a.list().args[0].isAtom() && (a.list().args[0].atom().value == "yes" || a.list().args[0].atom().value == "true"));
                }
            }
            if (const auto fi = childIndex(font, "face")) {
                const List& face = font.args[*fi].list();
                const bool stroke = face.args.size() == 1 && face.args[0].isAtom() &&
                                    (face.args[0].atom().value == "KiCad Font" || face.args[0].atom().value == "Default Font");
                if (!stroke) {
                    return;  // an outline font
                }
            }
            const auto ti = childIndex(font, "thickness");
            if (!bold || !ti) {
                return;
            }
            List& thickness = qicad::get<List>(font.args[*ti].value);
            const auto rendered = singleNumber(c, thickness, path + "/thickness");
            if (!rendered) {
                return;
            }
            const auto position = thickness.position;
            thickness = List("thickness");
            thickness.position = position;
            // In internal units the base is exactly rendered * 5 / 8: rounded to the
            // nearest unit (an exact half away from zero), then at least two units.
            const auto units = static_cast<std::int64_t>(std::llround(*rendered * 1e4));
            const std::int64_t base = units > 0 ? (units * 5 + 4) / 8 : 0;
            thickness.number(static_cast<double>(std::max<std::int64_t>(base, 2)) / 1e4);
        }

        /// Apply baseBoldThickness() to every font in the tree.
        void upgradeFonts(Ctx& c, List& l, const std::string& path) {
            for (auto& n : l.args) {
                if (c.pc.failed()) {
                    return;
                }
                if (!n.isList()) {
                    continue;
                }
                List& child = qicad::get<List>(n.value);
                const std::string at = path + "/" + child.head;
                if (child.head == "font") {
                    baseBoldThickness(c, child, at);
                }
                upgradeFonts(c, child, at);
            }
        }

    }  // namespace

    std::string modernOverbar(std::string_view text) {
        return convertOverbar(text, false);
    }

    std::optional<schematic::Content> bindSchematic(Ctx& c, const List& root) {
        const std::string path = "kicad_sch";
        if (root.head != "kicad_sch") {
            c.pc.report(ErrorCode::InvalidValue, where(path, root.position), "the document must be a (kicad_sch ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }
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
        if (c.version >= schematic::versions::barDelimitsAtoms) {
            checkSchematicBars(c, root, path);
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        List current = root;
        upgradeSpellings(c, current, path);
        if (c.version < schematic::versions::fontBaseThickness) {
            upgradeFonts(c, current, path);
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }

        schematic::Content s;
        s.version = *version;
        std::map<std::string, std::size_t> counts;
        std::set<std::string> headerSeen;
        for (const auto& n : current.args) {
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.isList()) {
                s.items.push_back(keptAs<schematic::Item>(n));
                continue;
            }
            const List& l = n.list();
            const std::string at = path + "/" + l.head + "[" + std::to_string(counts[l.head]++) + "]";
            const auto once = [&](std::string_view name) {
                if (!headerSeen.insert(std::string(name)).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "(" + std::string(name) + " ...) may appear only once");
                    s.items.push_back(keptAs<schematic::Item>(n));
                    return false;
                }
                return true;
            };
            const auto keepIfFailed = [&](bool ok) {
                if (!ok && !c.pc.failed()) {
                    s.items.push_back(keptAs<schematic::Item>(n));
                }
            };
            if (l.head == "version") {
                continue;
            }
            if (l.head == "generator" || l.head == "generator_version") {
                if (!once(l.head)) {
                    continue;
                }
                auto value = singleString(c, l, at);
                if (value) {
                    generatorMember(s.generator, l.head, std::move(*value));
                }
                keepIfFailed(value.has_value());
                continue;
            }
            if (l.head == "uuid") {
                if (once("uuid")) {
                    s.rootSheetId = singleUuid(c, l, at);
                    keepIfFailed(s.rootSheetId.has_value());
                }
                continue;
            }
            if (l.head == "paper") {
                if (once("paper")) {
                    s.pageSetup = pageSetup(c, l, at);
                    keepIfFailed(s.pageSetup.has_value());
                }
                continue;
            }
            if (l.head == "title_block") {
                if (once("title_block")) {
                    s.titleBlock = titleBlock(c, l, at);
                    keepIfFailed(s.titleBlock.has_value());
                }
                continue;
            }
            if (l.head == "lib_symbols") {
                if (once("lib_symbols")) {
                    keepIfFailed(assign(s.librarySymbols, librarySymbols(c, l, at)));
                }
                continue;
            }
            if (l.head == "sheet_instances") {
                if (once("sheet_instances")) {
                    keepIfFailed(assign(s.sheetInstances, pathList<schematic::SheetInstance>(c, l, at, sheetInstance)));
                }
                continue;
            }
            if (l.head == "symbol_instances") {
                if (once("symbol_instances")) {
                    keepIfFailed(assign(s._legacy.symbolInstances(), pathList<schematic::LegacySymbolSheetInstance>(c, l, at, legacySymbolInstance)));
                }
                continue;
            }
            if (l.head == "embedded_fonts") {
                if (once("embedded_fonts")) {
                    s.embeddedFonts = boolean(c, l, at, /*legacy=*/false);
                    keepIfFailed(s.embeddedFonts.has_value());
                }
                continue;
            }
            if (l.head == "embedded_files") {
                if (once("embedded_files")) {
                    keepIfFailed(assign(s.embeddedFiles, embeddedFiles(c, l, at)));
                }
                continue;
            }
            if (l.head == "symbol") {
                bindItem<schematic::Item, schematic::SymbolInstanceItem>(c, s.items, n, [&] { return symbol(c, l, at); });
            } else if (l.head == "wire" || l.head == "bus") {
                bindItem<schematic::Item, schematic::WireItem>(c, s.items, n, [&] { return wire(c, l, at); });
            } else if (const auto shape = shapeOf(l.head)) {
                bindItem<schematic::Item, schematic::ShapeItem>(c, s.items, n, [&] { return graphic(c, l, at, *shape, Context::Sheet); });
            } else if (l.head == "junction") {
                bindItem<schematic::Item, schematic::JunctionItem>(c, s.items, n, [&] { return junction(c, l, at); });
            } else if (l.head == "no_connect") {
                bindItem<schematic::Item, schematic::NoConnectItem>(c, s.items, n, [&] { return noConnect(c, l, at); });
            } else if (l.head == "bus_entry") {
                bindItem<schematic::Item, schematic::BusEntryItem>(c, s.items, n, [&] { return busEntry(c, l, at); });
            } else if (const auto kind = textKind(l.head)) {
                bindItem<schematic::Item, schematic::TextItem>(c, s.items, n, [&] { return text(c, l, at, *kind, Context::Sheet); });
            } else if (l.head == "text_box") {
                bindItem<schematic::Item, schematic::TextBoxItem>(c, s.items, n, [&] { return textBox(c, l, at, Context::Sheet); });
            } else if (l.head == "table") {
                bindItem<schematic::Item, schematic::TableItem>(c, s.items, n, [&] { return table(c, l, at); });
            } else if (l.head == "image") {
                bindItem<schematic::Item, schematic::ImageItem>(c, s.items, n, [&] { return image(c, l, at); });
            } else if (l.head == "rule_area") {
                bindItem<schematic::Item, schematic::RuleAreaItem>(c, s.items, n, [&] { return ruleArea(c, l, at); });
            } else if (l.head == "sheet") {
                bindItem<schematic::Item, schematic::SheetItem>(c, s.items, n, [&] { return sheet(c, l, at); });
            } else if (l.head == "group") {
                bindItem<schematic::Item, GroupItem>(c, s.items, n, [&]() -> std::optional<GroupItem> {
                    auto g = group(c, l, at);
                    if (g && !g->uuid) {
                        Members m(c, l, at);
                        settleUuid(c, m, g->uuid, schematic::versions::itemUuids, l, at);
                        if (!m.valid()) {
                            return std::nullopt;
                        }
                    }
                    return g;
                });
            } else if (l.head == "bus_alias") {
                bindItem<schematic::Item, schematic::BusAliasItem>(c, s.items, n, [&] { return busAlias(c, l, at); });
            } else if (l.head == "net_chain") {
                bindItem<schematic::Item, schematic::NetChainItem>(c, s.items, n, [&] { return netChain(c, l, at); });
            } else {
                s.items.push_back(keptAs<schematic::Item>(n));  // forms this library does not type
            }
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        // The root UUID: allocated for files that predate it.
        if (!s.rootSheetId) {
            if (c.version < schematic::versions::rootUuid) {
                s.rootSheetId = newUuid();
            } else {
                c.pc.report(ErrorCode::MissingRequiredField, where(path, root.position),
                            "(kicad_sch ...) requires a root (uuid ...) in a file of format " + std::to_string(c.version));
                if (c.pc.failed()) {
                    return std::nullopt;
                }
            }
        }
        // Instance stores are moved once the root UUID is known.
        upgradeInstances(c, s);
        return s;
    }

    std::optional<symbolLibrary::Content> bindSymbolLibrary(Ctx& c, const List& root) {
        const std::string path = "kicad_symbol_lib";
        if (root.head != "kicad_symbol_lib") {
            c.pc.report(ErrorCode::InvalidValue, where(path, root.position),
                        "the document must be a (kicad_symbol_lib ...) list, found (" + root.head + " ...)");
            return std::nullopt;
        }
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
            c.pc.report(ErrorCode::MissingRequiredField, where(path, root.position), "(kicad_symbol_lib ...) requires a (version ...) member");
            return std::nullopt;
        }
        if (*version > symbolLibrary::versions::current) {
            c.pc.report(ErrorCode::UnsupportedVersion, where(path + "/version", root.position),
                        "format version " + std::to_string(*version) + " is newer than the newest supported version " +
                            std::to_string(symbolLibrary::versions::current));
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }
        c.version = *version;
        checkHeadless(c, root, path, "jumper_pin_groups");
        if (c.version >= symbolLibrary::versions::barDelimitsAtoms) {
            checkLibraryBars(c, root, path);
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        List current = root;
        if (c.version < symbolLibrary::versions::fontBaseThickness) {
            upgradeFonts(c, current, path);
            if (c.pc.failed()) {
                return std::nullopt;
            }
        }

        symbolLibrary::Content library;
        library.version = *version;
        std::set<std::string> headerSeen;
        std::set<std::string> names;  // symbols defined so far
        std::size_t index = 0;
        for (const auto& n : current.args) {
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.isList()) {
                library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));  // comments
                continue;
            }
            const List& l = n.list();
            if (l.head == "version") {
                continue;
            }
            if (l.head == "generator" || l.head == "generator_version" || l.head == "host") {
                const std::string at = path + "/" + l.head;
                if (!headerSeen.insert(l.head).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "(" + l.head + " ...) may appear only once");
                    library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));
                    continue;
                }
                if (l.head == "host") {
                    // (host eeschema [HOST-VERSION]): kept, not written
                    if (!arity(c, l, at, 1, 2)) {
                        if (!c.pc.failed()) {
                            library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));
                        }
                        continue;
                    }
                    library._legacy.host() = symbolLibrary::LegacyHost{l.args[0].atom().value, std::nullopt};
                    if (l.args.size() == 2) {
                        library._legacy.host()->version = l.args[1].atom().value;
                    }
                    continue;
                }
                auto value = singleString(c, l, at);
                if (!value) {
                    if (!c.pc.failed()) {
                        library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));
                    }
                    continue;
                }
                generatorMember(library.generator, l.head, std::move(*value));
                continue;
            }
            if (l.head != "symbol") {
                library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));  // forms this library does not type
                continue;
            }
            const std::string at = path + "/symbol[" + std::to_string(index++) + "]";
            auto s = librarySymbol(c, l, at);
            if (!s) {
                if (!c.pc.failed()) {
                    library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));
                }
                continue;
            }
            if (names.contains(s->libraryId())) {
                c.pc.report(ErrorCode::DuplicateEntry, where(at, l.position), "symbol \"" + s->libraryId() + "\" is defined more than once");
                library.symbols.push_back(keptAs<symbolLibrary::Entry>(n));
                continue;
            }
            if (s->extends() && !names.contains(*s->extends()) && !c.directoryMember) {
                // Kept typed (leniently): the relationship is data, not something to repair.
                c.pc.report(ErrorCode::InvalidValue, where(at + "/extends", l.position),
                            "symbol \"" + s->libraryId() + "\" extends \"" + *s->extends() + "\", which is not defined before it in this library");
            }
            names.insert(s->libraryId());
            library.symbols.emplace_back(std::move(*s));
        }
        if (c.pc.failed()) {
            return std::nullopt;
        }
        return library;
    }

}  // namespace qicad::detail::sch
