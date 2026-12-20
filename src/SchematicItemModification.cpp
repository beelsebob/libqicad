/// @file
/// The items of a schematic other than placed symbols, as the expressions of
/// Schematic/ItemModification.hpp read and change them: their attributes,
/// fields and languages, and what Schematic::modifyItems() does with them.
///
/// None of this is in the format documents: the attribute names and the
/// conventions are the library's own (see `docs/modify-items-design.md`).

#include "Detail/SchematicItemModification.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/ItemAttributes.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/SymbolModification.hpp"

namespace qicad::schematic {

    namespace {

        using namespace detail::itemAttributes;

        /// What an attribute is read and set with: the item's use, and the
        /// groups whose members are to move.
        struct Context {
            const ItemUse* use = nullptr;
            std::vector<detail::GroupMove>* moves = nullptr;

            [[nodiscard]] const Environment& environment() const {
                static const Environment none;
                return use != nullptr && use->environment != nullptr ? *use->environment : none;
            }
        };

        template <class T>
        using Table = Properties<T, Context>;

        // --- names -------------------------------------------------------------------

        constexpr std::array<std::string_view, 17> typeNames = {"SymbolInstance", "Wire",  "Graphic",  "Junction", "NoConnect", "BusEntry",
                                                                "Text",           "TextBox", "Table",  "Image",    "RuleArea",  "Sheet",
                                                                "Group",          "BusAlias", "NetChain", "Comment", "Unrecognized"};
        static_assert(typeNames.size() == std::variant_size_v<Item>);

        /// FillType's names, in its order.
        constexpr std::array<std::string_view, 7> fillStyles = {"none", "outline", "background", "color", "hatch", "reverseHatch", "crossHatch"};
        /// TextKind's.
        constexpr std::array<std::string_view, 5> textKinds = {"text", "label", "globalLabel", "hierarchicalLabel", "directiveLabel"};
        /// LabelShape's.
        constexpr std::array<std::string_view, 9> labelShapes = {"input", "output", "bidirectional", "triState", "passive",
                                                                 "dot",   "round",  "diamond",       "rectangle"};

        // --- nets --------------------------------------------------------------------

        const ConnectedNet* netOf(const Context& context) {
            const ItemUse& use = *context.use;
            return use.connectivity != nullptr ? use.connectivity->netOf(use.sheetPath, use.index) : nullptr;
        }

        template <class T>
        void addNet(Table<T>& out) {
            out.push_back(fixed<T, Context>("net", optionalTextKind, [](const T&, const Context& context) -> Result<Value> {
                const ConnectedNet* net = netOf(context);
                return net != nullptr && !net->name.empty() ? Value(net->name) : null();
            }));
            out.push_back(fixed<T, Context>("netClass", optionalTextKind, [](const T&, const Context& context) -> Result<Value> {
                const ConnectedNet* net = netOf(context);
                return net != nullptr ? Value(net->netClass) : null();
            }));
        }

        // --- graphic shapes ----------------------------------------------------------

        using GraphicShapes = Shapes<GraphicShape>;

        /// `@shape` of a schematic shape.
        std::string shapeName(const GraphicShape& shape) {
            if (GraphicShapes::line(shape) != nullptr) {
                return "line";
            }
            constexpr std::array<std::string_view, 8> names = {"polyline", "arc", "circle", "rectangle", "rectangle", "bezier", "ellipse", "ellipseArc"};
            return std::string(names[shape.index()]);
        }

        /// The attributes a shape has, by its `@shape` (as Schematic/ItemModification.hpp lists them).
        bool shapeHas(std::string_view shape, std::string_view attribute) {
            static const std::set<std::string_view> every = {"shape",     "centreX",   "centreY",   "width",     "height",   "lineWidth",
                                                             "lineStyle", "lineColor", "type",      "excludeFromBoard", "excludeFromSimulation",
                                                             "excludeFromBoM", "doNotPopulate"};
            if (every.contains(attribute)) {
                return true;
            }
            const bool ends = attribute == "startX" || attribute == "startY" || attribute == "endX" || attribute == "endY";
            const bool fill = attribute == "fillStyle" || attribute == "fillColor";
            if (shape == "line" || shape == "bezier") {
                return ends || attribute == "length";
            }
            if (shape == "arc") {
                return ends || attribute == "length" || attribute == "radius" || attribute == "angle";
            }
            if (shape == "circle") {
                return fill || attribute == "radius";
            }
            if (shape == "rectangle") {
                return ends || fill || attribute == "cornerRadius";
            }
            return false;
        }

        /// Adds the attributes of a graphic shape, the one `access` gives of
        /// an item.
        template <class T, class Access>
        void addGraphic(Table<T>& out, Access access) {
            const auto read = [access](const T& item) -> const ShapeItem& { return access(item); };
            const auto write = [access](T& item) -> ShapeItem& { return access(item); };
            addShapeGeometry<T, Context>(out, access, shapeName);
            addStroke<T, Context>(out, [access](auto& item) -> auto& { return access(item).stroke; });
            out.push_back(both<T, Context>(
                "fillStyle", optionalTextKind,
                [read](const T& item, const Context&) -> Result<Value> {
                    const ShapeItem& shape = read(item);
                    if (!GraphicShapes::isRectangle(shape.shape) && !GraphicShapes::isCircle(shape.shape)) {
                        return null();
                    }
                    return nameOf(shape.fill && shape.fill->type ? *shape.fill->type : FillType::None, fillStyles);
                },
                [write](T& item, const Value& value, Context&) -> Result<void> {
                    ShapeItem& shape = write(item);
                    if (!GraphicShapes::isRectangle(shape.shape) && !GraphicShapes::isCircle(shape.shape)) {
                        return failure(std::format("a {} has no fill", shapeName(shape.shape)));
                    }
                    if (isNull(value)) {
                        return failure("@fillStyle cannot be null: set it to 'none'");
                    }
                    auto style = enumOf<FillType>(value, fillStyles, "fillStyle");
                    if (!style) {
                        return std::unexpected(style.error());
                    }
                    shape.fill = shape.fill.value_or(Fill{});
                    shape.fill->type = *style;
                    return {};
                }));
            out.push_back(both<T, Context>(
                "fillColor", optionalTextKind,
                [read](const T& item, const Context&) -> Result<Value> {
                    const ShapeItem& shape = read(item);
                    return shape.fill ? optionalColour(shape.fill->color) : null();
                },
                [write](T& item, const Value& value, Context&) -> Result<void> {
                    ShapeItem& shape = write(item);
                    if (!GraphicShapes::isRectangle(shape.shape) && !GraphicShapes::isCircle(shape.shape)) {
                        return failure(std::format("a {} has no fill", shapeName(shape.shape)));
                    }
                    shape.fill = shape.fill.value_or(Fill{});
                    return setColour(shape.fill->color, value, "fillColor");
                }));
        }

        // --- fills of boxes ----------------------------------------------------------

        /// Adds `@fillStyle` and `@fillColor` of the Fill `access` gives (an
        /// `std::optional<Fill>&` or a `Fill&`).
        template <class T, class Access>
        void addFill(Table<T>& out, Access access, bool style = true) {
            const auto read = [access](const T& item) -> std::optional<Fill> {
                const auto& fill = access(item);
                if constexpr (requires { fill.has_value(); }) {
                    return fill;
                } else {
                    return std::optional(fill);
                }
            };
            const auto write = [access](T& item) -> Fill& {
                auto& fill = access(item);
                if constexpr (requires { fill.has_value(); }) {
                    if (!fill) {
                        fill = Fill{};
                    }
                    return *fill;
                } else {
                    return fill;
                }
            };
            if (style) {
                out.push_back(both<T, Context>(
                    "fillStyle", textKind,
                    [read](const T& item, const Context&) -> Result<Value> {
                        const auto fill = read(item);
                        return nameOf(fill && fill->type ? *fill->type : FillType::None, fillStyles);
                    },
                    [write](T& item, const Value& value, Context&) -> Result<void> {
                        auto made = enumOf<FillType>(value, fillStyles, "fillStyle");
                        if (!made) {
                            return std::unexpected(made.error());
                        }
                        write(item).type = *made;
                        return {};
                    }));
            }
            out.push_back(both<T, Context>(
                "fillColor", optionalTextKind,
                [read](const T& item, const Context&) -> Result<Value> {
                    const auto fill = read(item);
                    return fill ? optionalColour(fill->color) : null();
                },
                [write](T& item, const Value& value, Context&) -> Result<void> { return setColour(write(item).color, value, "fillColor"); }));
        }

        // --- boxes of positioned items -----------------------------------------------

        /// The box of an item at its position, `size` from it in its frame.
        template <class T>
        BoxAccess<T, Context> sizedBox(Vector2d T::* size) {
            return {
                [size](const T& item, const Context&) -> Result<geo::Box2d> { return placed(geo::Box2d{Point2d{0, 0}, item.*size}, item.position()); },
                [](T& item, const Vector2d& delta, Context&) -> Result<void> {
                    item.setPosition(geo::RigidTransform(item.position().position + delta, item.position().angle));
                    return {};
                },
                [size](T& item, const Point2d& end, Context&) -> Result<void> {
                    item.*size = transformPoint(item.position().inverseMatrix(), end);
                    return {};
                },
            };
        }

        // --- the flags of rule areas and sheets --------------------------------------

        /// Adds the four flags of a rule area or sheet: the members `access`
        /// gives of an item (`std::optional<bool>&` or `bool&`), where each
        /// `exclude` flag is the inverse of its member (`in_bom`, `on_board`).
        template <class T>
        void addFlag(Table<T>& out, std::string name, auto access, bool inverse, bool absent) {
            out.push_back(both<T, Context>(
                name, flagKind,
                [access, inverse, absent](const T& item, const Context&) -> Result<Value> {
                    const auto& member = access(item);
                    bool value = absent;
                    if constexpr (requires { member.value_or(false); }) {
                        value = member.value_or(absent);
                    } else {
                        value = member;
                    }
                    return Value(inverse ? !value : value);
                },
                [access, inverse](T& item, const Value& value, Context&) -> Result<void> {
                    access(item) = inverse ? !flagOf(value) : flagOf(value);
                    return {};
                }));
        }

        // --- fields of labels and sheets ---------------------------------------------

        const Property* propertyOf(const std::vector<Property>& properties, std::string_view name) {
            const auto found = std::ranges::find(properties, name, &Property::name);
            return found == properties.end() ? nullptr : &*found;
        }

        /// The size of a new field's text, in millimetres (our convention, as
        /// for a placed symbol's).
        constexpr double newFieldSize = 1.27;

        /// Sets field `name` of `properties` to `value`, adding it at `at`,
        /// or removes it when `value` is none.
        void setField(std::vector<Property>& properties, const std::string& name, const std::optional<std::string>& value, const Point2d& at) {
            if (!value) {
                std::erase_if(properties, [&](const Property& property) { return property.name == name; });
                return;
            }
            const auto found = std::ranges::find(properties, name, &Property::name);
            if (found != properties.end()) {
                found->text.text = *value;
                return;
            }
            Property field;
            field.name = name;
            field.position = geo::RigidTransform(at, Angled::degrees(0.0));
            field.text.text = *value;
            field.text.font.height = newFieldSize;
            field.text.font.width = newFieldSize;
            field.text.hidden = true;
            properties.push_back(std::move(field));
        }

        /// The fields of `item`, if it has any.
        const std::vector<Property>* fieldsOf(const Item& item) {
            if (const auto* text = qicad::getIf<TextItem>(&item); text != nullptr && text->kind != TextKind::Text) {
                return &text->properties;
            }
            if (const auto* sheet = qicad::getIf<SheetItem>(&item)) {
                return &sheet->properties;
            }
            return nullptr;
        }

        // --- the types ---------------------------------------------------------------

        /// What the attributes of items of one type are read and set by.
        struct Kind {
            modification::Language language;
            /// Its attributes in order, but `@type`.
            std::vector<std::string> names;
            std::function<Result<Value>(const Item&, std::string_view, const Context&)> get;
            std::function<Result<void>(Item&, std::string_view, const Value&, Context&)> set;
            /// For shapes: the language of each `@shape`.
            std::map<std::string, modification::Language, std::less<>> shapes;
        };

        template <class T>
        Kind kindOf(std::string subject, Table<T> properties, bool fields) {
            auto shared = std::make_shared<Table<T>>(std::move(properties));
            Kind out;
            out.language = languageOf(std::move(subject), *shared, fields);
            for (const auto& property : *shared) {
                out.names.push_back(property.name);
            }
            out.get = [shared](const Item& item, std::string_view name, const Context& context) -> Result<Value> {
                const auto* property = find(*shared, name);
                if (property == nullptr) {
                    return null();
                }
                return property->get(qicad::get<T>(item), context);
            };
            out.set = [shared](Item& item, std::string_view name, const Value& value, Context& context) -> Result<void> {
                const auto* property = find(*shared, name);
                if (property == nullptr || !property->set) {
                    return failure(std::format("@{} cannot be set", name));
                }
                return property->set(qicad::get<T>(item), value, context);
            };
            return out;
        }

        /// The language `kind` gives items of each `@shape`.
        void addShapeLanguages(Kind& kind) {
            for (const std::string_view shape : {"line", "polyline", "arc", "circle", "rectangle", "bezier", "ellipse", "ellipseArc"}) {
                modification::Language language = kind.language;
                language.subject = std::format("{} {}", shape, kind.language.subject);
                std::erase_if(language.attributes, [&](const modification::NamedAttribute& each) {
                    static const std::set<std::string_view> shaped = {"startX", "startY", "endX", "endY", "radius", "cornerRadius",
                                                                      "length", "angle",  "fillStyle", "fillColor"};
                    return shaped.contains(each.name) && !shapeHas(shape, each.name);
                });
                kind.shapes.emplace(std::string(shape), std::move(language));
            }
        }

        Kind symbolKind() {
            Kind out;
            out.language = symbolLanguage();
            for (const auto& attribute : out.language.attributes) {
                if (attribute.name != "type") {
                    out.names.push_back(attribute.name);
                }
            }
            out.get = [](const Item& item, std::string_view name, const Context& context) -> Result<Value> {
                const ItemUse& use = *context.use;
                return SymbolUse(qicad::get<SymbolInstanceItem>(item), use.sheetPath, {}, use.environment).attribute(name);
            };
            out.set = [](Item&, std::string_view, const Value&, Context&) -> Result<void> {
                return failure("a placed symbol is changed as Schematic/SymbolModification.hpp says");
            };
            return out;
        }

        Kind wireKind() {
            Table<WireItem> out;
            out.push_back(fixed<WireItem, Context>("bus", flagKind, [](const WireItem& wire, const Context&) -> Result<Value> { return Value(wire.bus); }));
            addNet(out);
            // Its points, those that are points.
            const auto points = [](const WireItem& wire) {
                std::vector<Point2d> found;
                for (const auto& element : wire.points) {
                    if (const auto* point = qicad::getIf<Point2d>(&element)) {
                        found.push_back(*point);
                    }
                }
                return found;
            };
            const auto pointAt = [](WireItem& wire, bool first) -> Point2d* {
                Point2d* found = nullptr;
                for (auto& element : wire.points) {
                    if (auto* point = qicad::getIf<Point2d>(&element)) {
                        found = point;
                        if (first) {
                            break;
                        }
                    }
                }
                return found;
            };
            for (const bool start : {true, false}) {
                for (const bool x : {true, false}) {
                    out.push_back(both<WireItem, Context>(
                        std::format("{}{}", start ? "start" : "end", x ? "X" : "Y"), optionalNumberKind,
                        [points, start, x](const WireItem& wire, const Context&) -> Result<Value> {
                            const auto all = points(wire);
                            if (all.empty()) {
                                return null();
                            }
                            const Point2d& at = start ? all.front() : all.back();
                            return number(x ? at.x() : at.y());
                        },
                        [pointAt, start, x](WireItem& wire, const Value& value, Context&) -> Result<void> {
                            Point2d* at = pointAt(wire, start);
                            if (at == nullptr) {
                                return failure("the wire has no points");
                            }
                            *at = x ? Point2d{numberOf(value), at->y()} : Point2d{at->x(), numberOf(value)};
                            return {};
                        }));
                }
            }
            out.push_back(both<WireItem, Context>(
                "length", numberKind,
                [points](const WireItem& wire, const Context&) -> Result<Value> {
                    const auto all = points(wire);
                    double length = 0;
                    for (std::size_t i = 1; i < all.size(); ++i) {
                        length += (all[i] - all[i - 1]).magnitude();
                    }
                    return number(length);
                },
                [points, pointAt](WireItem& wire, const Value& value, Context&) -> Result<void> {
                    const auto all = points(wire);
                    if (all.size() != 2) {
                        return failure("only a wire of two points can have its length set");
                    }
                    const Vector2d direction = all[1] - all[0];
                    if (direction.magnitude() == 0) {
                        return failure("the wire has no direction to lengthen it along");
                    }
                    *pointAt(wire, false) = all[0] + direction * (numberOf(value) / direction.magnitude());
                    return {};
                }));
            addStroke<WireItem, Context>(out, [](auto& wire) -> auto& { return wire.stroke; }, {"lineWidth", "wireStyle", "color"});
            return kindOf("wire", std::move(out), false);
        }

        Kind graphicKind() {
            Table<ShapeItem> out;
            addGraphic(out, [](auto& shape) -> auto& { return shape; });
            Kind kind = kindOf("graphic", std::move(out), false);
            addShapeLanguages(kind);
            return kind;
        }

        Kind junctionKind() {
            Table<JunctionItem> out;
            out.push_back(both<JunctionItem, Context>(
                "diameter", optionalNumberKind, [](const JunctionItem& junction, const Context&) -> Result<Value> { return optionalNumber(junction.diameter); },
                [](JunctionItem& junction, const Value& value, Context&) -> Result<void> {
                    if (!isNull(value) && numberOf(value) < 0) {
                        return failure("@diameter cannot be negative");
                    }
                    junction.diameter = isNull(value) ? std::nullopt : std::optional(numberOf(value));
                    return {};
                }));
            addPosition(out);
            out.push_back(both<JunctionItem, Context>(
                "color", optionalTextKind, [](const JunctionItem& junction, const Context&) -> Result<Value> { return optionalColour(junction.color); },
                [](JunctionItem& junction, const Value& value, Context&) -> Result<void> { return setColour(junction.color, value, "color"); }));
            return kindOf("junction", std::move(out), false);
        }

        Kind noConnectKind() {
            Table<NoConnectItem> out;
            addPosition(out);
            return kindOf("no-connect marker", std::move(out), false);
        }

        Kind busEntryKind() {
            Table<BusEntryItem> out;
            addPosition(out);
            out.push_back(both<BusEntryItem, Context>(
                "flipped", flagKind,
                [](const BusEntryItem& entry, const Context&) -> Result<Value> {
                    const Point2d size = entry.size.value_or(Point2d{});
                    return Value((size.x() < 0) != (size.y() < 0) && size.x() != 0 && size.y() != 0);
                },
                [](BusEntryItem& entry, const Value& value, Context&) -> Result<void> {
                    const Point2d size = entry.size.value_or(Point2d{});
                    const bool flipped = (size.x() < 0) != (size.y() < 0) && size.x() != 0 && size.y() != 0;
                    if (flipped != flagOf(value)) {
                        entry.size = Point2d{size.x(), -size.y()};
                    }
                    return {};
                }));
            addStroke<BusEntryItem, Context>(out, [](auto& entry) -> auto& { return entry.stroke; }, {"lineWidth", "wireStyle", "color"});
            return kindOf("bus entry", std::move(out), false);
        }

        /// The kinds of text: plain text, when `label` is false, else labels.
        Kind textKindOf(bool label) {
            Table<TextItem> out;
            out.push_back(fixed<TextItem, Context>("kind", textKind, [](const TextItem& text, const Context&) -> Result<Value> { return nameOf(text.kind, textKinds); }));
            addPosition(out, true);
            addText<TextItem, Context>(out, [](auto& text) -> auto& { return text.text; });
            if (label) {
                out.push_back(both<TextItem, Context>(
                    "labelShape", optionalTextKind,
                    [](const TextItem& text, const Context&) -> Result<Value> { return text.shape ? nameOf(*text.shape, labelShapes) : null(); },
                    [](TextItem& text, const Value& value, Context&) -> Result<void> {
                        if (text.kind == TextKind::Label) {
                            return failure("a local label has no shape");
                        }
                        if (isNull(value)) {
                            return failure("@labelShape cannot be null on a global, hierarchical or directive label");
                        }
                        auto shape = enumOf<LabelShape>(value, labelShapes, "labelShape");
                        if (!shape) {
                            return std::unexpected(shape.error());
                        }
                        if (text.kind == TextKind::HierarchicalLabel && *shape > LabelShape::Passive) {
                            return failure("a hierarchical label's shape is input, output, bidirectional, triState or passive");
                        }
                        text.shape = *shape;
                        return {};
                    }));
                addNet(out);
            }
            return kindOf(label ? "label" : "text", std::move(out), label);
        }

        Kind textBoxKind() {
            Table<TextBoxItem> out;
            addPosition(out, true);
            addText<TextBoxItem, Context>(out, [](auto& box) -> auto& { return box.text; });
            addBox(out, sizedBox(&TextBoxItem::size));
            addStroke<TextBoxItem, Context>(out, [](auto& box) -> auto& { return box.stroke; });
            addFill(out, [](auto& box) -> auto& { return box.fill; });
            return kindOf("text box", std::move(out), false);
        }

        /// The box of a table's cells, on the page.
        std::optional<geo::Box2d> cellsBox(const TableItem& table) {
            std::optional<geo::Box2d> out;
            for (const auto& cell : table.cells) {
                const geo::Box2d box = placed(geo::Box2d{Point2d{0, 0}, cell.size}, cell.position());
                out = out ? united(*out, box) : geo::Box2d{box.min(), box.max()};
            }
            return out;
        }

        Kind tableKind() {
            Table<TableItem> out;
            addBox(out, BoxAccess<TableItem, Context>{
                            [](const TableItem& table, const Context&) -> Result<geo::Box2d> {
                                const auto box = cellsBox(table);
                                if (!box) {
                                    return failure("the table has no cells");
                                }
                                return *box;
                            },
                            [](TableItem& table, const Vector2d& delta, Context&) -> Result<void> {
                                for (auto& cell : table.cells) {
                                    cell.setPosition(geo::RigidTransform(cell.position().position + delta, cell.position().angle));
                                }
                                return {};
                            },
                            {}});
            addStroke<TableItem, Context>(out, [](auto& table) -> auto& {
                if constexpr (std::is_const_v<std::remove_reference_t<decltype(table)>>) {
                    static const std::optional<Stroke> none;
                    return table.border ? table.border->stroke : none;
                } else {
                    if (!table.border) {
                        table.border = TableBorder{};
                    }
                    return table.border->stroke;
                }
            });
            // The cells' fill: theirs when they agree, else null.
            const auto common = [](const TableItem& table) -> std::optional<std::optional<Fill>> {
                if (table.cells.empty()) {
                    return std::nullopt;
                }
                const std::optional<Fill>& first = table.cells.front().fill;
                for (const auto& cell : table.cells) {
                    if (cell.fill != first) {
                        return std::nullopt;
                    }
                }
                return first;
            };
            out.push_back(both<TableItem, Context>(
                "fillStyle", optionalTextKind,
                [common](const TableItem& table, const Context&) -> Result<Value> {
                    const auto fill = common(table);
                    if (!fill) {
                        return null();
                    }
                    return nameOf(*fill && (*fill)->type ? *(*fill)->type : FillType::None, fillStyles);
                },
                [](TableItem& table, const Value& value, Context&) -> Result<void> {
                    if (isNull(value)) {
                        return failure("@fillStyle cannot be null: set it to 'none'");
                    }
                    auto style = enumOf<FillType>(value, fillStyles, "fillStyle");
                    if (!style) {
                        return std::unexpected(style.error());
                    }
                    for (auto& cell : table.cells) {
                        cell.fill = cell.fill.value_or(Fill{});
                        cell.fill->type = *style;
                    }
                    return {};
                }));
            out.push_back(both<TableItem, Context>(
                "fillColor", optionalTextKind,
                [common](const TableItem& table, const Context&) -> Result<Value> {
                    const auto fill = common(table);
                    return fill && *fill ? optionalColour((*fill)->color) : null();
                },
                [](TableItem& table, const Value& value, Context&) -> Result<void> {
                    for (auto& cell : table.cells) {
                        cell.fill = cell.fill.value_or(Fill{});
                        if (auto set = setColour(cell.fill->color, value, "fillColor"); !set) {
                            return set;
                        }
                    }
                    return {};
                }));
            out.push_back(fixed<TableItem, Context>("rowCount", numberKind, [](const TableItem& table, const Context&) -> Result<Value> {
                const auto columns = table.columnCount.value_or(1);
                if (!table.rowHeights.empty()) {
                    return number(static_cast<double>(table.rowHeights.size()));
                }
                return number(columns > 0 ? std::ceil(static_cast<double>(table.cells.size()) / static_cast<double>(columns)) : 0.0);
            }));
            out.push_back(fixed<TableItem, Context>("columnCount", numberKind, [](const TableItem& table, const Context&) -> Result<Value> {
                return number(static_cast<double>(table.columnCount.value_or(static_cast<std::int64_t>(table.columnWidths.size()))));
            }));
            return kindOf("table", std::move(out), false);
        }

        Kind imageKind() {
            Table<ImageItem> out;
            addBox(out, BoxAccess<ImageItem, Context>{
                            [](const ImageItem& image, const Context& context) -> Result<geo::Box2d> { return image.boundingBox(context.environment()); },
                            [](ImageItem& image, const Vector2d& delta, Context&) -> Result<void> {
                                image.setPosition(geo::RigidTransform(image.position().position + delta, image.position().angle));
                                return {};
                            },
                            {}});
            out.push_back(both<ImageItem, Context>(
                "scale", numberKind, [](const ImageItem& image, const Context&) -> Result<Value> { return number(image.scale.value_or(1.0)); },
                [](ImageItem& image, const Value& value, Context&) -> Result<void> {
                    if (numberOf(value) <= 0) {
                        return failure("@scale must be more than 0");
                    }
                    image.scale = numberOf(value);
                    return {};
                }));
            out.push_back(both<ImageItem, Context>(
                "orientation", numberKind, [](const ImageItem& image, const Context&) -> Result<Value> { return number(image.position().angle.degrees()); },
                [](ImageItem& image, const Value& value, Context&) -> Result<void> {
                    image.setPosition(geo::RigidTransform(image.position().position, geo::Angled::degrees(numberOf(value))));
                    return {};
                }));
            out.push_back(both<ImageItem, Context>(
                "opacity", numberKind, [](const ImageItem& image, const Context&) -> Result<Value> { return number(image.opacity.value_or(1.0)); },
                [](ImageItem& image, const Value& value, Context&) -> Result<void> {
                    if (numberOf(value) < 0 || numberOf(value) > 1) {
                        return failure("@opacity must be from 0 to 1");
                    }
                    image.opacity = numberOf(value) == 1 ? std::nullopt : std::optional(numberOf(value));
                    return {};
                }));
            return kindOf("image", std::move(out), false);
        }

        Kind ruleAreaKind() {
            Table<RuleAreaItem> out;
            addGraphic(out, [](auto& area) -> auto& { return area.boundary; });
            addFlag(out, "excludeFromBoard", [](auto& area) -> auto& { return area.onBoard; }, true, true);
            addFlag(out, "excludeFromSimulation", [](auto& area) -> auto& { return area.excludeFromSimulation; }, false, false);
            addFlag(out, "excludeFromBoM", [](auto& area) -> auto& { return area.inBom; }, true, true);
            addFlag(out, "doNotPopulate", [](auto& area) -> auto& { return area.dnp; }, false, false);
            Kind kind = kindOf("rule area", std::move(out), false);
            addShapeLanguages(kind);
            return kind;
        }

        Kind sheetKind() {
            Table<SheetItem> out;
            addBox(out, sizedBox(&SheetItem::size));
            addStroke<SheetItem, Context>(out, [](auto& sheet) -> auto& { return sheet.stroke; });
            addFill(out, [](auto& sheet) -> auto& { return sheet.fill; }, false);
            addFlag(out, "excludeFromBoard", [](auto& sheet) -> auto& { return sheet.onBoard; }, true, true);
            addFlag(out, "excludeFromSimulation", [](auto& sheet) -> auto& { return sheet.excludeFromSimulation; }, false, false);
            addFlag(out, "excludeFromBoM", [](auto& sheet) -> auto& { return sheet.inBom; }, true, true);
            addFlag(out, "doNotPopulate", [](auto& sheet) -> auto& { return sheet.doNotPopulate; }, false, false);
            Kind kind = kindOf("sheet", std::move(out), true);
            kind.language.requiredFields = {"Sheetname", "Sheetfile"};
            return kind;
        }

        /// The items of `document` whose UUIDs are among `members`, and of
        /// the groups among them, each once.
        std::vector<const Item*> membersOf(const Schematic& document, const UuidList& members, std::set<Uuid>& seen) {
            std::vector<const Item*> out;
            for (const Uuid& member : members) {
                if (!seen.insert(member).second) {
                    continue;
                }
                for (const Item& item : document.items()) {
                    const Uuid* uuid = detail::uuidOf(item);
                    if (uuid == nullptr || *uuid != member) {
                        continue;
                    }
                    if (const auto* group = qicad::getIf<GroupItem>(&item)) {
                        auto inner = membersOf(document, group->members, seen);
                        out.insert(out.end(), inner.begin(), inner.end());
                    } else {
                        out.push_back(&item);
                    }
                }
            }
            return out;
        }

        Kind groupKind() {
            Table<GroupItem> out;
            out.push_back(both<GroupItem, Context>(
                "name", textKind, [](const GroupItem& group, const Context&) -> Result<Value> { return Value(group.name); },
                [](GroupItem& group, const Value& value, Context&) -> Result<void> {
                    group.name = textValue(value);
                    return {};
                }));
            addBox(out, BoxAccess<GroupItem, Context>{
                            [](const GroupItem& group, const Context& context) -> Result<geo::Box2d> {
                                const Schematic* document = context.use->document;
                                if (document == nullptr) {
                                    return failure("the group's members are not known here");
                                }
                                std::set<Uuid> seen;
                                if (group.uuid) {
                                    seen.insert(*group.uuid);
                                }
                                std::optional<geo::Box2d> box;
                                for (const Item* member : membersOf(*document, group.members, seen)) {
                                    const auto bounds = qicad::visit(
                                        [&](const auto& each) -> std::optional<Result<geo::Box2d>> {
                                            if constexpr (std::derived_from<std::remove_cvref_t<decltype(each)>, qicad::Item>) {
                                                return each.boundingBox(context.environment());
                                            } else {
                                                return std::nullopt;
                                            }
                                        },
                                        *member);
                                    if (!bounds) {
                                        continue;
                                    }
                                    if (!*bounds) {
                                        return std::unexpected(bounds->error());
                                    }
                                    box = box ? united(*box, **bounds) : geo::Box2d{(*bounds)->min(), (*bounds)->max()};
                                }
                                if (!box) {
                                    return failure("the group has no members with a place on the page");
                                }
                                return *box;
                            },
                            [](GroupItem& group, const Vector2d& delta, Context& context) -> Result<void> {
                                if (context.moves == nullptr) {
                                    return failure("the group's members cannot be moved here");
                                }
                                context.moves->push_back({group.members, delta});
                                return {};
                            },
                            {}});
            return kindOf("group", std::move(out), false);
        }

        Kind busAliasKind() {
            Table<BusAliasItem> out;
            out.push_back(both<BusAliasItem, Context>(
                "name", textKind, [](const BusAliasItem& alias, const Context&) -> Result<Value> { return Value(alias.name); },
                [](BusAliasItem& alias, const Value& value, Context&) -> Result<void> {
                    alias.name = textValue(value);
                    return {};
                }));
            out.push_back(both<BusAliasItem, Context>(
                "members", textsKind, [](const BusAliasItem& alias, const Context&) -> Result<Value> { return texts(alias.members); },
                [](BusAliasItem& alias, const Value& value, Context&) -> Result<void> {
                    alias.members = textsOf(value);
                    return {};
                }));
            return kindOf("bus alias", std::move(out), false);
        }

        Kind netChainKind() {
            Table<NetChainItem> out;
            out.push_back(both<NetChainItem, Context>(
                "name", textKind, [](const NetChainItem& chain, const Context&) -> Result<Value> { return Value(chain.name); },
                [](NetChainItem& chain, const Value& value, Context&) -> Result<void> {
                    chain.name = textValue(value);
                    return {};
                }));
            out.push_back(both<NetChainItem, Context>(
                "netClass", optionalTextKind, [](const NetChainItem& chain, const Context&) -> Result<Value> { return optionalText(chain.netClass); },
                [](NetChainItem& chain, const Value& value, Context&) -> Result<void> {
                    chain.netClass = isNull(value) ? std::nullopt : std::optional(textValue(value));
                    return {};
                }));
            out.push_back(both<NetChainItem, Context>(
                "color", optionalTextKind, [](const NetChainItem& chain, const Context&) -> Result<Value> { return optionalColour(chain.color); },
                [](NetChainItem& chain, const Value& value, Context&) -> Result<void> { return setColour(chain.color, value, "color"); }));
            return kindOf("net chain", std::move(out), false);
        }

        Kind bareKind(std::string subject) {
            Kind out;
            out.language = languageOf(std::move(subject), Table<GroupItem>{}, false);
            out.get = [](const Item&, std::string_view, const Context&) -> Result<Value> { return null(); };
            out.set = [](Item&, std::string_view name, const Value&, Context&) -> Result<void> { return failure(std::format("@{} cannot be set", name)); };
            return out;
        }

        /// Every type's, by ItemType, then plain text's.
        const std::vector<Kind>& kinds() {
            static const std::vector<Kind> all = [] {
                std::vector<Kind> out;
                out.push_back(symbolKind());
                out.push_back(wireKind());
                out.push_back(graphicKind());
                out.push_back(junctionKind());
                out.push_back(noConnectKind());
                out.push_back(busEntryKind());
                out.push_back(textKindOf(true));
                out.push_back(textBoxKind());
                out.push_back(tableKind());
                out.push_back(imageKind());
                out.push_back(ruleAreaKind());
                out.push_back(sheetKind());
                out.push_back(groupKind());
                out.push_back(busAliasKind());
                out.push_back(netChainKind());
                out.push_back(bareKind("comment"));
                out.push_back(bareKind("unrecognized item"));
                out.push_back(textKindOf(false));
                return out;
            }();
            return all;
        }

        /// The kind of `item`.
        const Kind& kindOf(const Item& item) {
            if (const auto* text = qicad::getIf<TextItem>(&item); text != nullptr && text->kind == TextKind::Text) {
                return kinds().back();
            }
            return kinds()[item.index()];
        }

        /// The shape of a graphic or rule area, if it is one.
        const ShapeItem* shapeOf(const Item& item) {
            if (const auto* shape = qicad::getIf<ShapeItem>(&item)) {
                return shape;
            }
            if (const auto* area = qicad::getIf<RuleAreaItem>(&item)) {
                return &area->boundary;
            }
            return nullptr;
        }

    }  // namespace

    std::string_view itemTypeName(ItemType type) {
        return typeNames[static_cast<std::size_t>(type)];
    }

    const modification::Language& itemLanguage() {
        static const modification::Language language = [] {
            std::vector<const modification::Language*> all;
            for (const Kind& kind : kinds()) {
                all.push_back(&kind.language);
            }
            for (const ItemType owner : {ItemType::SymbolInstance, ItemType::Text, ItemType::Sheet}) {
                all.push_back(&fieldLanguage(owner));
            }
            return modification::merged("item", all);
        }();
        return language;
    }

    const modification::Language& itemLanguage(ItemType type) {
        return kinds()[static_cast<std::size_t>(type)].language;
    }

    const modification::Language& textLanguage() {
        return kinds().back().language;
    }

    std::string ItemUse::field(std::string_view name, bool literal) const {
        const auto* fields = fieldsOf(*item);
        const Property* property = fields != nullptr ? propertyOf(*fields, name) : nullptr;
        if (property == nullptr) {
            return {};
        }
        return literal || environment == nullptr ? property->text.text : environment->shownText(property->text.text);
    }

    Result<modification::Value> ItemUse::attribute(std::string_view attribute) const {
        if (attribute == "type") {
            return Value(std::string(itemTypeName(static_cast<ItemType>(item->index()))));
        }
        const modification::Language* own = language();
        if (own != nullptr && !own->attribute(attribute)) {
            return null();
        }
        return kindOf(*item).get(*item, attribute, Context{this, nullptr});
    }

    const modification::Language* ItemUse::language() const {
        const Kind& kind = kindOf(*item);
        if (const ShapeItem* shape = shapeOf(*item)) {
            const auto found = kind.shapes.find(shapeName(shape->shape));
            if (found != kind.shapes.end()) {
                return &found->second;
            }
        }
        return &kind.language;
    }

    Result<modification::Predicate> parseItemPredicate(std::string_view text) {
        return modification::parsePredicate(text, itemLanguage());
    }

    Result<modification::Transform> parseItemTransform(std::string_view text) {
        return modification::parseTransform(text, itemLanguage());
    }

}  // namespace qicad::schematic

namespace qicad::detail {

    using namespace qicad::schematic;
    using detail::itemAttributes::failure;

    Result<ChangedItem> changedSchematicItem(const ItemUse& use, const modification::Assignments& made) {
        ChangedItem out{*use.item, {}};
        Context context{&use, &out.moves};
        const Kind& kind = kindOf(*use.item);
        for (const auto& [attribute, value] : made.attributes) {
            if (auto set = kind.set(out.item, attribute, value, context); !set) {
                return std::unexpected(Error{set.error().code, std::format("setting @{}: {}", attribute, set.error().message)});
            }
        }
        if (made.fields.empty()) {
            return out;
        }
        std::vector<schematic::Property>* fields = nullptr;
        Point2d at;
        if (auto* text = qicad::getIf<TextItem>(&out.item); text != nullptr && text->kind != TextKind::Text) {
            fields = &text->properties;
            at = text->position().position;
        } else if (auto* sheet = qicad::getIf<SheetItem>(&out.item)) {
            fields = &sheet->properties;
            at = sheet->position().position;
        }
        if (fields == nullptr) {
            return failure(std::format("setting {}: it has no fields", made.fields.front().field));
        }
        for (const auto& [field, value] : made.fields) {
            if (field == detail::referenceSuffixField && value && qicad::getIf<SheetItem>(&out.item) != nullptr) {
                if (value->find_first_of(" ?,\t\r\n") != std::string::npos || (!value->empty() && value->front() >= '0' && value->front() <= '9')) {
                    return failure(
                        std::format("setting {}: \"{}\" must not start with a digit, nor have a space, a question mark or a comma in it", field, *value));
                }
            }
            setField(*fields, field, value, at);
        }
        return out;
    }

    schematic::Item movedSchematicItem(const schematic::Item& item, const Vector2d& delta) {
        schematic::Item out = item;
        const auto shift = [&delta](auto& positioned) {
            positioned.setPosition(geo::RigidTransform(positioned.position().position + delta, positioned.position().angle));
        };
        const auto shiftFields = [&delta](std::vector<schematic::Property>& properties) {
            for (auto& property : properties) {
                property.position.position = property.position.position + delta;
            }
        };
        qicad::visit(
            [&](auto& each) {
                using T = std::remove_cvref_t<decltype(each)>;
                if constexpr (std::is_same_v<T, WireItem>) {
                    for (auto& element : each.points) {
                        if (auto* point = qicad::getIf<Point2d>(&element)) {
                            *point = *point + delta;
                        } else if (auto* arc = qicad::getIf<PathArc>(&element)) {
                            arc->start = arc->start + delta;
                            arc->mid = arc->mid + delta;
                            arc->end = arc->end + delta;
                        }
                    }
                } else if constexpr (std::is_same_v<T, SymbolInstanceItem>) {
                    shift(each);
                    shiftFields(each.properties);
                } else if constexpr (std::is_same_v<T, TextItem>) {
                    shift(each);
                    shiftFields(each.properties);
                } else if constexpr (std::is_same_v<T, SheetItem>) {
                    shift(each);
                    shiftFields(each.properties);
                    for (auto& pin : each.pins) {
                        shift(pin);
                    }
                } else if constexpr (std::is_same_v<T, TableItem>) {
                    for (auto& cell : each.cells) {
                        shift(cell);
                    }
                } else if constexpr (std::is_same_v<T, RuleAreaItem>) {
                    shift(each.boundary);
                } else if constexpr (std::derived_from<T, qicad::PositionedItem>) {
                    shift(each);
                }
            },
            out);
        return out;
    }

    void schematicItemChanges(const ItemUse& before, const ItemUse& after,
                              const std::function<void(const std::string&, std::optional<std::string>, std::optional<std::string>)>& note) {
        const Kind& kind = kindOf(*before.item);
        const auto shown = [](const Result<modification::Value>& value) -> std::optional<std::string> {
            if (!value || std::holds_alternative<modification::NullValue>(*value)) {
                return std::nullopt;
            }
            return modification::textOf(*value);
        };
        for (const std::string& name : kind.names) {
            auto was = shown(before.attribute(name));
            auto is = shown(after.attribute(name));
            if (was != is) {
                note("@" + name, std::move(was), std::move(is));
            }
        }
        const auto* old = fieldsOf(*before.item);
        const auto* made = fieldsOf(*after.item);
        if (old == nullptr || made == nullptr) {
            return;
        }
        std::vector<std::string> names;
        for (const auto* fields : {old, made}) {
            for (const auto& property : *fields) {
                if (std::ranges::find(names, property.name) == names.end()) {
                    names.push_back(property.name);
                }
            }
        }
        for (const auto& name : names) {
            const schematic::Property* was = propertyOf(*old, name);
            const schematic::Property* is = propertyOf(*made, name);
            auto wasText = was != nullptr ? std::optional(was->text.text) : std::nullopt;
            auto isText = is != nullptr ? std::optional(is->text.text) : std::nullopt;
            if (wasText != isText) {
                note(name, std::move(wasText), std::move(isText));
            }
        }
    }

    std::string schematicItemName(const schematic::Item& item) {
        return qicad::visit(
            [](const auto& each) -> std::string {
                using T = std::remove_cvref_t<decltype(each)>;
                if constexpr (std::is_same_v<T, TextItem> || std::is_same_v<T, TextBoxItem>) {
                    return each.text.text;
                } else if constexpr (std::is_same_v<T, SheetItem>) {
                    return each.sheetName().value_or("");
                } else if constexpr (std::is_same_v<T, GroupItem> || std::is_same_v<T, BusAliasItem> || std::is_same_v<T, NetChainItem>) {
                    return each.name;
                } else {
                    return {};
                }
            },
            item);
    }

    bool readsAttribute(const modification::Predicate& predicate, const modification::Transform& transform, std::string_view attribute) {
        return modification::reads(predicate, attribute) || modification::reads(transform, attribute);
    }

}  // namespace qicad::detail
