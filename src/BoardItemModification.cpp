/// @file
/// The items of a board other than placed footprints, as the expressions of
/// Board/ItemModification.hpp read and change them: their attributes and
/// languages, and what Board::modifyItems() does with them.
///
/// None of this is in the format documents: the attribute names and the
/// conventions are the library's own (see `docs/modify-items-design.md`).

#include "Detail/BoardItemModification.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintModification.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Project.hpp"

namespace qicad::board {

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

        constexpr std::array<std::string_view, 23> typeNames = {
            "FootprintInstance", "Graphic",   "Text",           "TextBox", "Table",      "Image", "Dimension",  "Target",   "Generated", "Segment",      "TrackArc",
            "Via",               "Zone",      "Group",          "ReferencePoint", "Barcode", "Constraint", "Grid", "DrillChart", "DrillMap", "StackupTable", "Comment", "Unrecognized"};
        static_assert(typeNames.size() == std::variant_size_v<Item>);

        /// FillType's names, in its order.
        constexpr std::array<std::string_view, 5> fillStyles = {"solid", "none", "hatch", "reverseHatch", "crossHatch"};
        constexpr std::array<std::string_view, 5> dimensionTypes = {"aligned", "orthogonal", "leader", "center", "radial"};
        constexpr std::array<std::string_view, 2> targetShapes = {"plus", "x"};
        constexpr std::array<std::string_view, 4> viaTypes = {"through", "blind", "buried", "micro"};
        constexpr std::array<std::string_view, 5> barcodeTypes = {"code39", "code128", "dataMatrix", "qr", "microQr"};
        constexpr std::array<std::string_view, 19> constraintTypes = {
            "undefined",   "coincident",    "horizontal", "vertical",      "parallel",   "perpendicular", "collinear",
            "symmetric",   "equalLength",   "equalRadius", "pointOnLine",  "midpoint",   "fixedPosition", "fixedLength",
            "concentric",  "fixedRadius",   "angularDimension", "tangent", "arcAngle"};
        constexpr std::array<std::string_view, 2> gridKinds = {"cartesian", "polar"};
        /// PadConnection's names, as a footprint's `@zoneConnection` names them.
        constexpr std::array<std::string_view, 4> padConnections = {"thermal", "solid", "none", "throughHoleThermal"};

        // --- what every item has -----------------------------------------------------

        template <class T>
        Result<void> setLayer(std::string& layer, const Value& value, const Context& context) {
            const std::string& name = textValue(value);
            if (const Board* board = context.use->board; board != nullptr && !board->layers().empty() &&
                                                         std::ranges::find(board->layers(), name, &LayerDefinition::name) == board->layers().end()) {
                return failure(std::format("@layer: the board has no layer {}", name));
            }
            layer = name;
            return {};
        }

        /// Adds `@uuid`, `@locked` and `@layer` as `T` has them.
        template <class T>
        void addCommon(Table<T>& out) {
            if constexpr (requires(const T& t) { t.uuid(); }) {
                out.push_back(fixed<T, Context>("uuid", textKind, [](const T& item, const Context&) -> Result<Value> {
                    return Value(item.uuid() ? item.uuid()->str() : std::string());
                }));
            } else if constexpr (requires(const T& t) { t.uuid; }) {
                out.push_back(fixed<T, Context>("uuid", textKind, [](const T& item, const Context&) -> Result<Value> {
                    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(item.uuid)>, Uuid>) {
                        return Value(item.uuid.str());
                    } else {
                        return Value(item.uuid ? item.uuid->str() : std::string());
                    }
                }));
            }
            if constexpr (requires(T& t) { t.locked() = true; }) {
                out.push_back(both<T, Context>(
                    "locked", flagKind, [](const T& item, const Context&) -> Result<Value> { return Value(item.locked()); },
                    [](T& item, const Value& value, Context&) -> Result<void> {
                        item.locked() = flagOf(value);
                        return {};
                    }));
            } else if constexpr (requires(T& t) { t.locked; }) {
                out.push_back(both<T, Context>(
                    "locked", flagKind,
                    [](const T& item, const Context&) -> Result<Value> {
                        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(item.locked)>, bool>) {
                            return Value(item.locked);
                        } else {
                            return Value(item.locked.value_or(false));
                        }
                    },
                    [](T& item, const Value& value, Context&) -> Result<void> {
                        item.locked = flagOf(value);
                        return {};
                    }));
            }
            if constexpr (std::derived_from<T, PlacedItem>) {
                out.push_back(both<T, Context>(
                    "layer", textKind, [](const T& item, const Context&) -> Result<Value> { return Value(item.layer()); },
                    [](T& item, const Value& value, Context& context) -> Result<void> { return setLayer<T>(item.layer(), value, context); }));
            } else if constexpr (requires(T& t) { t.layer; }) {
                out.push_back(both<T, Context>(
                    "layer", optionalTextKind,
                    [](const T& item, const Context&) -> Result<Value> {
                        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(item.layer)>, std::string>) {
                            return Value(item.layer);
                        } else {
                            return optionalText(item.layer);
                        }
                    },
                    [](T& item, const Value& value, Context& context) -> Result<void> {
                        if (isNull(value)) {
                            return failure("@layer cannot be null");
                        }
                        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(item.layer)>, std::string>) {
                            return setLayer<T>(item.layer, value, context);
                        } else {
                            std::string layer;
                            auto set = setLayer<T>(layer, value, context);
                            item.layer = layer;
                            return set;
                        }
                    }));
            }
        }

        /// Adds `@net` and `@netClass`, of the `std::optional<NetName>`
        /// member `net`.
        template <class T>
        void addNet(Table<T>& out) {
            out.push_back(both<T, Context>(
                "net", optionalTextKind,
                [](const T& item, const Context&) -> Result<Value> { return item.net && !item.net->name.empty() ? Value(item.net->name) : null(); },
                [](T& item, const Value& value, Context&) -> Result<void> {
                    item.net = isNull(value) || textValue(value).empty() ? std::nullopt : std::optional(NetName{textValue(value)});
                    return {};
                }));
            out.push_back(fixed<T, Context>("netClass", optionalTextKind, [](const T& item, const Context& context) -> Result<Value> {
                if (context.use->project == nullptr || !item.net || item.net->name.empty()) {
                    return null();
                }
                return Value(context.use->project->effectiveNetClassName(*item.net));
            }));
        }

        /// Adds a member, an `std::optional<double>`, as an attribute that
        /// reads as null without one; set, never negative, and to null when
        /// `nullable`.
        template <class T, class Access>
        void addOptionalNumber(Table<T>& out, std::string name, Access access, bool nullable = true) {
            out.push_back(both<T, Context>(
                name, nullable ? optionalNumberKind : Attribute{ValueType::Number, true, false, true},
                [access](const T& item, const Context&) -> Result<Value> { return optionalNumber(access(item)); },
                [access, name](T& item, const Value& value, Context&) -> Result<void> {
                    if (isNull(value)) {
                        access(item).reset();
                        return {};
                    }
                    if (numberOf(value) < 0) {
                        return failure(std::format("@{} cannot be negative", name));
                    }
                    access(item) = numberOf(value);
                    return {};
                }));
        }

        template <class T>
        BoxAccess<T, Context> movingOnly(std::function<Result<geo::Box2d>(const T&, const Context&)> box) {
            return {std::move(box),
                    [](T& item, const Vector2d& delta, Context&) -> Result<void> {
                        item.setPosition(geo::RigidTransform(item.position().position + delta, item.position().angle));
                        return {};
                    },
                    {}};
        }

        // --- graphic shapes ----------------------------------------------------------

        using GraphicShapes = Shapes<GraphicShape>;

        std::string shapeName(const GraphicShape& shape) {
            if (GraphicShapes::line(shape) != nullptr) {
                return "line";
            }
            constexpr std::array<std::string_view, 9> names = {"line", "rectangle", "rectangle", "circle", "arc", "polygon", "bezier", "ellipse", "ellipseArc"};
            return std::string(names[shape.index()]);
        }

        bool filled(const GraphicShape& shape) {
            return GraphicShapes::isRectangle(shape) || GraphicShapes::isCircle(shape) || std::holds_alternative<geo::BRep2d>(shape);
        }

        bool shapeHas(std::string_view shape, std::string_view attribute) {
            const bool ends = attribute == "startX" || attribute == "startY" || attribute == "endX" || attribute == "endY";
            if (shape == "line" || shape == "bezier") {
                return ends || attribute == "length";
            }
            if (shape == "arc") {
                return ends || attribute == "length" || attribute == "radius" || attribute == "angle";
            }
            if (shape == "circle") {
                return attribute == "fillStyle" || attribute == "radius";
            }
            if (shape == "rectangle") {
                return ends || attribute == "fillStyle" || attribute == "cornerRadius";
            }
            if (shape == "polygon") {
                return attribute == "fillStyle";
            }
            return false;
        }

        Table<ShapeItem> graphicTable() {
            Table<ShapeItem> out;
            addCommon(out);
            addShapeGeometry<ShapeItem, Context>(out, [](auto& shape) -> auto& { return shape; }, shapeName);
            addStroke<ShapeItem, Context>(out, [](auto& shape) -> auto& { return shape.stroke; }, {"lineWidth", "lineStyle", ""});
            out.push_back(both<ShapeItem, Context>(
                "fillStyle", optionalTextKind,
                [](const ShapeItem& shape, const Context&) -> Result<Value> {
                    if (!filled(shape.shape)) {
                        return null();
                    }
                    return nameOf(shape.fill && shape.fill->type ? *shape.fill->type : FillType::None, fillStyles);
                },
                [](ShapeItem& shape, const Value& value, Context&) -> Result<void> {
                    if (!filled(shape.shape)) {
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
            addNet(out);
            return out;
        }

        // --- text --------------------------------------------------------------------

        template <class T>
        void addBoardText(Table<T>& out) {
            addText<T, Context>(out, [](auto& item) -> auto& { return item.text; }, TextOptions{false, false, true});
            out.push_back(both<T, Context>(
                "mirrored", flagKind,
                [](const T& item, const Context&) -> Result<Value> { return Value(item.text.justification.value_or(Justification{}).mirror); },
                [](T& item, const Value& value, Context&) -> Result<void> {
                    Justification justification = item.text.justification.value_or(Justification{});
                    justification.mirror = flagOf(value);
                    item.text.justification = justification;
                    return {};
                }));
            out.push_back(both<T, Context>(
                "knockout", flagKind, [](const T& item, const Context&) -> Result<Value> { return Value(item.knockout); },
                [](T& item, const Value& value, Context&) -> Result<void> {
                    item.knockout = flagOf(value);
                    return {};
                }));
        }

        Table<TextItem> textTable() {
            Table<TextItem> out;
            addCommon(out);
            addPosition(out, true);
            addBoardText(out);
            return out;
        }

        /// The box of a text box or cell: from its start to its end, or round
        /// its corner points.
        template <class T>
        geo::Box2d frameBox(const T& item) {
            std::optional<geo::Box2d> out;
            for (const auto& element : item.points) {
                if (const auto* point = qicad::getIf<Point2d>(&element)) {
                    out = out ? united(*out, geo::Box2d{*point, *point}) : geo::Box2d{*point, *point};
                }
            }
            if (out) {
                return *out;
            }
            const Point2d start = item.position().position;
            return {start, item.end.value_or(start)};
        }

        /// `item`, a text box or cell, moved by `delta`.
        template <class T>
        void moveFrame(T& item, const Vector2d& delta) {
            item.setPosition(geo::RigidTransform(item.position().position + delta, item.position().angle));
            if (item.end) {
                item.end = *item.end + delta;
            }
            for (auto& element : item.points) {
                if (auto* point = qicad::getIf<Point2d>(&element)) {
                    *point = *point + delta;
                }
            }
        }

        Table<TextBoxItem> textBoxTable() {
            Table<TextBoxItem> out;
            addCommon(out);
            addBoardText(out);
            addBox(out, BoxAccess<TextBoxItem, Context>{
                            [](const TextBoxItem& box, const Context&) -> Result<geo::Box2d> { return frameBox(box); },
                            [](TextBoxItem& box, const Vector2d& delta, Context&) -> Result<void> {
                                moveFrame(box, delta);
                                return {};
                            },
                            [](TextBoxItem& box, const Point2d& end, Context&) -> Result<void> {
                                if (!box.points.empty()) {
                                    return failure("a text box with corner points cannot be resized");
                                }
                                box.end = end;
                                return {};
                            }});
            addStroke<TextBoxItem, Context>(out, [](auto& box) -> auto& { return box.stroke; }, {"lineWidth", "lineStyle", ""});
            out.push_back(both<TextBoxItem, Context>(
                "border", flagKind, [](const TextBoxItem& box, const Context&) -> Result<Value> { return Value(box.border.value_or(true)); },
                [](TextBoxItem& box, const Value& value, Context&) -> Result<void> {
                    box.border = flagOf(value);
                    return {};
                }));
            return out;
        }

        // --- tables ------------------------------------------------------------------

        template <class T>
        Table<T> tableTable() {
            Table<T> out;
            addCommon(out);
            addBox(out, BoxAccess<T, Context>{
                            [](const T& table, const Context&) -> Result<geo::Box2d> {
                                std::optional<geo::Box2d> box;
                                for (const auto& cell : table.cells) {
                                    const geo::Box2d each = frameBox(cell);
                                    box = box ? united(*box, each) : geo::Box2d{each.min(), each.max()};
                                }
                                if (!box) {
                                    return failure("the table has no cells");
                                }
                                return *box;
                            },
                            [](T& table, const Vector2d& delta, Context&) -> Result<void> {
                                for (auto& cell : table.cells) {
                                    moveFrame(cell, delta);
                                }
                                return {};
                            },
                            {}});
            addStroke<T, Context>(
                out,
                [](auto& table) -> auto& {
                    if constexpr (std::is_const_v<std::remove_reference_t<decltype(table)>>) {
                        static const std::optional<Stroke> none;
                        return table.border ? table.border->stroke : none;
                    } else {
                        if (!table.border) {
                            table.border = TableBorder{};
                        }
                        return table.border->stroke;
                    }
                },
                {"lineWidth", "lineStyle", ""});
            out.push_back(fixed<T, Context>("rowCount", numberKind, [](const T& table, const Context&) -> Result<Value> {
                const auto columns = table.columnCount.value_or(1);
                if (!table.rowHeights.empty()) {
                    return number(static_cast<double>(table.rowHeights.size()));
                }
                return number(columns > 0 ? std::ceil(static_cast<double>(table.cells.size()) / static_cast<double>(columns)) : 0.0);
            }));
            out.push_back(fixed<T, Context>("columnCount", numberKind, [](const T& table, const Context&) -> Result<Value> {
                return number(static_cast<double>(table.columnCount.value_or(static_cast<std::int64_t>(table.columnWidths.size()))));
            }));
            return out;
        }

        Table<ImageItem> imageTable() {
            Table<ImageItem> out;
            addCommon(out);
            addBox(out, movingOnly<ImageItem>([](const ImageItem& image, const Context& context) -> Result<geo::Box2d> {
                       return image.boundingBox(context.environment());
                   }));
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
                    geo::RigidTransform position = image.position();
                    position.angle = Angled::degrees(numberOf(value));
                    image.setPosition(position);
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
            return out;
        }

        // --- dimensions and markers --------------------------------------------------

        /// The `index`th point of `points` that is one.
        template <class Points>
        auto* pointOf(Points& points, std::size_t index) {
            using P = std::conditional_t<std::is_const_v<Points>, const Point2d, Point2d>;
            P* found = nullptr;
            for (auto& element : points) {
                if (auto* point = qicad::getIf<Point2d>(&element)) {
                    if (index-- == 0) {
                        found = point;
                        break;
                    }
                }
            }
            return found;
        }

        Table<DimensionItem> dimensionTable() {
            Table<DimensionItem> out;
            addCommon(out);
            out.push_back(fixed<DimensionItem, Context>("dimensionType", textKind, [](const DimensionItem& dimension, const Context&) -> Result<Value> {
                return nameOf(dimension.type, dimensionTypes);
            }));
            for (const bool start : {true, false}) {
                for (const bool x : {true, false}) {
                    out.push_back(both<DimensionItem, Context>(
                        std::format("{}{}", start ? "start" : "end", x ? "X" : "Y"), optionalNumberKind,
                        [start, x](const DimensionItem& dimension, const Context&) -> Result<Value> {
                            const Point2d* at = pointOf(dimension.points, start ? 0 : 1);
                            return at != nullptr ? number(x ? at->x() : at->y()) : null();
                        },
                        [start, x](DimensionItem& dimension, const Value& value, Context&) -> Result<void> {
                            Point2d* at = pointOf(dimension.points, start ? 0 : 1);
                            if (at == nullptr) {
                                return failure(std::format("the dimension has no {} point", start ? "start" : "end"));
                            }
                            *at = x ? Point2d{numberOf(value), at->y()} : Point2d{at->x(), numberOf(value)};
                            return {};
                        }));
                }
            }
            out.push_back(fixed<DimensionItem, Context>("length", optionalNumberKind, [](const DimensionItem& dimension, const Context&) -> Result<Value> {
                const Point2d* start = pointOf(dimension.points, 0);
                const Point2d* end = pointOf(dimension.points, 1);
                return start != nullptr && end != nullptr ? number((*end - *start).magnitude()) : null();
            }));
            out.push_back(both<DimensionItem, Context>(
                "height", optionalNumberKind, [](const DimensionItem& dimension, const Context&) -> Result<Value> { return optionalNumber(dimension.height); },
                [](DimensionItem& dimension, const Value& value, Context&) -> Result<void> {
                    dimension.height = isNull(value) ? std::nullopt : std::optional(numberOf(value));
                    return {};
                }));
            addOptionalNumber(out, "lineWidth", [](auto& dimension) -> auto& {
                if constexpr (std::is_const_v<std::remove_reference_t<decltype(dimension)>>) {
                    static const std::optional<double> none;
                    return dimension.style ? dimension.style->thickness : none;
                } else {
                    if (!dimension.style) {
                        dimension.style = DimensionStyle{};
                    }
                    return dimension.style->thickness;
                }
            });
            // The members of its format.
            const auto formatText = [&out](std::string name, std::optional<std::string> DimensionFormat::* member) {
                out.push_back(both<DimensionItem, Context>(
                    std::move(name), optionalTextKind,
                    [member](const DimensionItem& dimension, const Context&) -> Result<Value> {
                        return dimension.format ? optionalText((*dimension.format).*member) : null();
                    },
                    [member](DimensionItem& dimension, const Value& value, Context&) -> Result<void> {
                        dimension.format = dimension.format.value_or(DimensionFormat{});
                        (*dimension.format).*member = isNull(value) ? std::nullopt : std::optional(textValue(value));
                        return {};
                    }));
            };
            formatText("prefix", &DimensionFormat::prefix);
            formatText("suffix", &DimensionFormat::suffix);
            formatText("overrideValue", &DimensionFormat::overrideValue);
            out.push_back(both<DimensionItem, Context>(
                "precision", optionalNumberKind,
                [](const DimensionItem& dimension, const Context&) -> Result<Value> {
                    return dimension.format && dimension.format->precision ? number(static_cast<double>(*dimension.format->precision)) : null();
                },
                [](DimensionItem& dimension, const Value& value, Context&) -> Result<void> {
                    dimension.format = dimension.format.value_or(DimensionFormat{});
                    if (isNull(value)) {
                        dimension.format->precision.reset();
                        return {};
                    }
                    auto whole = wholeOf(value, "precision");
                    if (!whole) {
                        return std::unexpected(whole.error());
                    }
                    dimension.format->precision = *whole;
                    return {};
                }));
            return out;
        }

        Table<TargetItem> targetTable() {
            Table<TargetItem> out;
            addCommon(out);
            addPosition(out);
            out.push_back(both<TargetItem, Context>(
                "shape", textKind, [](const TargetItem& target, const Context&) -> Result<Value> { return nameOf(target.shape, targetShapes); },
                [](TargetItem& target, const Value& value, Context&) -> Result<void> {
                    auto shape = enumOf<TargetShape>(value, targetShapes, "shape");
                    if (!shape) {
                        return std::unexpected(shape.error());
                    }
                    target.shape = *shape;
                    return {};
                }));
            addOptionalNumber(out, "size", [](auto& target) -> auto& { return target.size; });
            addOptionalNumber(out, "lineWidth", [](auto& target) -> auto& { return target.width; });
            return out;
        }

        // --- groups ------------------------------------------------------------------

        /// The items of `board` whose UUIDs are among `members`, and of the
        /// groups and generated items among them, each once.
        std::vector<const Item*> membersOf(const Board& board, const UuidList& members, std::set<Uuid>& seen) {
            std::vector<const Item*> out;
            for (const Uuid& member : members) {
                if (!seen.insert(member).second) {
                    continue;
                }
                for (const Item& item : board.items()) {
                    const Uuid* uuid = detail::uuidOf(item);
                    if (uuid == nullptr || *uuid != member) {
                        continue;
                    }
                    if (const auto* group = qicad::getIf<GroupItem>(&item)) {
                        auto inner = membersOf(board, group->members, seen);
                        out.insert(out.end(), inner.begin(), inner.end());
                    } else if (const auto* generated = qicad::getIf<GeneratedItem>(&item)) {
                        auto inner = membersOf(board, generated->members, seen);
                        out.insert(out.end(), inner.begin(), inner.end());
                    } else {
                        out.push_back(&item);
                    }
                }
            }
            return out;
        }

        /// Adds the box around the members of a group or generated item.
        template <class T>
        void addMembersBox(Table<T>& out) {
            addBox(out, BoxAccess<T, Context>{
                            [](const T& group, const Context& context) -> Result<geo::Box2d> {
                                const Board* board = context.use->board;
                                if (board == nullptr) {
                                    return failure("its members are not known here");
                                }
                                std::set<Uuid> seen;
                                if (group.uuid) {
                                    seen.insert(*group.uuid);
                                }
                                std::optional<geo::Box2d> box;
                                for (const Item* member : membersOf(*board, group.members, seen)) {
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
                                    return failure("it has no members with a place on the board");
                                }
                                return *box;
                            },
                            [](T& group, const Vector2d& delta, Context& context) -> Result<void> {
                                if (context.moves == nullptr) {
                                    return failure("its members cannot be moved here");
                                }
                                context.moves->push_back({group.members, delta});
                                return {};
                            },
                            {}});
        }

        Table<GeneratedItem> generatedTable() {
            Table<GeneratedItem> out;
            addCommon(out);
            out.push_back(fixed<GeneratedItem, Context>("generatorType", textKind,
                                                        [](const GeneratedItem& generated, const Context&) -> Result<Value> { return Value(generated.type); }));
            out.push_back(both<GeneratedItem, Context>(
                "name", optionalTextKind, [](const GeneratedItem& generated, const Context&) -> Result<Value> { return optionalText(generated.name); },
                [](GeneratedItem& generated, const Value& value, Context&) -> Result<void> {
                    generated.name = isNull(value) ? std::nullopt : std::optional(textValue(value));
                    return {};
                }));
            addMembersBox(out);
            return out;
        }

        Table<GroupItem> groupTable() {
            Table<GroupItem> out;
            addCommon(out);
            out.push_back(both<GroupItem, Context>(
                "name", textKind, [](const GroupItem& group, const Context&) -> Result<Value> { return Value(group.name); },
                [](GroupItem& group, const Value& value, Context&) -> Result<void> {
                    group.name = textValue(value);
                    return {};
                }));
            addMembersBox(out);
            return out;
        }

        // --- tracks ------------------------------------------------------------------

        Table<SegmentItem> segmentTable() {
            Table<SegmentItem> out;
            addCommon(out);
            addNet(out);
            const auto endOf = [](const SegmentItem& segment) { return transformPoint(segment.position().matrix(), segment.end); };
            for (const bool start : {true, false}) {
                for (const bool x : {true, false}) {
                    out.push_back(both<SegmentItem, Context>(
                        std::format("{}{}", start ? "start" : "end", x ? "X" : "Y"), numberKind,
                        [start, x, endOf](const SegmentItem& segment, const Context&) -> Result<Value> {
                            const Point2d at = start ? segment.position().position : endOf(segment);
                            return number(x ? at.x() : at.y());
                        },
                        [start, x, endOf](SegmentItem& segment, const Value& value, Context&) -> Result<void> {
                            Point2d begin = segment.position().position;
                            Point2d finish = endOf(segment);
                            Point2d& at = start ? begin : finish;
                            at = x ? Point2d{numberOf(value), at.y()} : Point2d{at.x(), numberOf(value)};
                            segment.setPosition(geo::RigidTransform(begin, segment.position().angle));
                            segment.end = transformPoint(segment.position().inverseMatrix(), finish);
                            return {};
                        }));
                }
            }
            out.push_back(both<SegmentItem, Context>(
                "length", numberKind, [](const SegmentItem& segment, const Context&) -> Result<Value> { return number(segment.end.magnitude()); },
                [](SegmentItem& segment, const Value& value, Context&) -> Result<void> {
                    if (segment.end.magnitude() == 0) {
                        return failure("the segment has no direction to lengthen it along");
                    }
                    segment.end = segment.end * (numberOf(value) / segment.end.magnitude());
                    return {};
                }));
            addOptionalNumber(out, "lineWidth", [](auto& segment) -> auto& { return segment.width; });
            return out;
        }

        /// A track arc's arc on the board.
        geo::Arc2d boardArc(const TrackArcItem& track) {
            const geo::RigidTransform& at = track.position();
            return geo::Arc2d{transformPoint(at.matrix(), track.arc.center), track.arc.radius, track.arc.start + at.angle, track.arc.sweep};
        }

        /// Sets `track`'s arc to `arc`, on the board: its middle its position.
        void setBoardArc(TrackArcItem& track, const geo::Arc2d& arc) {
            const Angled turn = track.position().angle;
            track.setPosition(geo::RigidTransform(arc.midPoint(), turn));
            track.arc = geo::Arc2d{transformPoint(track.position().inverseMatrix(), arc.center), arc.radius, arc.start - turn, arc.sweep};
        }

        Table<TrackArcItem> trackArcTable() {
            Table<TrackArcItem> out;
            addCommon(out);
            addNet(out);
            for (const bool start : {true, false}) {
                for (const bool x : {true, false}) {
                    out.push_back(both<TrackArcItem, Context>(
                        std::format("{}{}", start ? "start" : "end", x ? "X" : "Y"), numberKind,
                        [start, x](const TrackArcItem& track, const Context&) -> Result<Value> {
                            const geo::Arc2d arc = boardArc(track);
                            const Point2d at = start ? arc.startPoint() : arc.endPoint();
                            return number(x ? at.x() : at.y());
                        },
                        [start, x](TrackArcItem& track, const Value& value, Context&) -> Result<void> {
                            const geo::Arc2d arc = boardArc(track);
                            Point2d at = start ? arc.startPoint() : arc.endPoint();
                            at = x ? Point2d{numberOf(value), at.y()} : Point2d{at.x(), numberOf(value)};
                            const auto made = detail::arcThrough(start ? at : arc.startPoint(), arc.midPoint(), start ? arc.endPoint() : at);
                            if (!made) {
                                return failure("the arc's ends and middle would be on a line");
                            }
                            setBoardArc(track, *made);
                            return {};
                        }));
                }
            }
            for (const bool x : {true, false}) {
                out.push_back(both<TrackArcItem, Context>(
                    x ? "centreX" : "centreY", numberKind,
                    [x](const TrackArcItem& track, const Context&) -> Result<Value> {
                        const Point2d at = boardArc(track).center;
                        return number(x ? at.x() : at.y());
                    },
                    [x](TrackArcItem& track, const Value& value, Context&) -> Result<void> {
                        geo::Arc2d arc = boardArc(track);
                        arc.center = x ? Point2d{numberOf(value), arc.center.y()} : Point2d{arc.center.x(), numberOf(value)};
                        setBoardArc(track, arc);
                        return {};
                    }));
            }
            out.push_back(both<TrackArcItem, Context>(
                "radius", numberKind, [](const TrackArcItem& track, const Context&) -> Result<Value> { return number(track.arc.radius); },
                [](TrackArcItem& track, const Value& value, Context&) -> Result<void> {
                    if (numberOf(value) <= 0) {
                        return failure("@radius must be more than 0");
                    }
                    geo::Arc2d arc = boardArc(track);
                    arc.radius = numberOf(value);
                    setBoardArc(track, arc);
                    return {};
                }));
            out.push_back(both<TrackArcItem, Context>(
                "angle", numberKind, [](const TrackArcItem& track, const Context&) -> Result<Value> { return number(track.arc.sweep.degrees()); },
                [](TrackArcItem& track, const Value& value, Context&) -> Result<void> {
                    geo::Arc2d arc = boardArc(track);
                    arc.sweep = Angled::degrees(numberOf(value));
                    setBoardArc(track, arc);
                    return {};
                }));
            out.push_back(
                fixed<TrackArcItem, Context>("length", numberKind, [](const TrackArcItem& track, const Context&) -> Result<Value> { return number(track.arc.length()); }));
            addOptionalNumber(out, "lineWidth", [](auto& track) -> auto& { return track.width; });
            return out;
        }

        Table<ViaItem> viaTable() {
            Table<ViaItem> out;
            addCommon(out);
            addNet(out);
            addPosition(out);
            addOptionalNumber(out, "diameter", [](auto& via) -> auto& { return via.size; });
            addOptionalNumber(out, "drill", [](auto& via) -> auto& { return via.drill; });
            out.push_back(both<ViaItem, Context>(
                "viaType", textKind, [](const ViaItem& via, const Context&) -> Result<Value> { return nameOf(via.type, viaTypes); },
                [](ViaItem& via, const Value& value, Context&) -> Result<void> {
                    auto type = enumOf<ViaType>(value, viaTypes, "viaType");
                    if (!type) {
                        return std::unexpected(type.error());
                    }
                    via.type = *type;
                    return {};
                }));
            for (const bool start : {true, false}) {
                out.push_back(both<ViaItem, Context>(
                    start ? "startLayer" : "endLayer", optionalTextKind,
                    [start](const ViaItem& via, const Context&) -> Result<Value> {
                        return via.layers ? Value(start ? via.layers->start : via.layers->end) : null();
                    },
                    [start](ViaItem& via, const Value& value, Context& context) -> Result<void> {
                        if (isNull(value)) {
                            via.layers.reset();
                            return {};
                        }
                        ViaLayers layers = via.layers.value_or(ViaLayers{"F.Cu", "B.Cu"});
                        auto set = setLayer<ViaItem>(start ? layers.start : layers.end, value, context);
                        if (!set) {
                            return set;
                        }
                        via.layers = layers;
                        return {};
                    }));
            }
            out.push_back(both<ViaItem, Context>(
                "free", flagKind, [](const ViaItem& via, const Context&) -> Result<Value> { return Value(via.free.value_or(false)); },
                [](ViaItem& via, const Value& value, Context&) -> Result<void> {
                    via.free = flagOf(value);
                    return {};
                }));
            return out;
        }

        // --- zones -------------------------------------------------------------------

        Table<ZoneItem> zoneTable() {
            Table<ZoneItem> out;
            addCommon(out);
            addNet(out);
            out.push_back(both<ZoneItem, Context>(
                "name", textKind, [](const ZoneItem& zone, const Context&) -> Result<Value> { return Value(zone.name); },
                [](ZoneItem& zone, const Value& value, Context&) -> Result<void> {
                    zone.name = textValue(value);
                    return {};
                }));
            out.push_back(both<ZoneItem, Context>(
                "layers", textsKind, [](const ZoneItem& zone, const Context&) -> Result<Value> { return texts(zone.layers); },
                [](ZoneItem& zone, const Value& value, Context& context) -> Result<void> {
                    std::vector<std::string> layers = textsOf(value);
                    if (layers.empty()) {
                        return failure("a zone is on at least one layer");
                    }
                    for (std::string& layer : layers) {
                        std::string checked;
                        if (auto set = setLayer<ZoneItem>(checked, Value(layer), context); !set) {
                            return set;
                        }
                    }
                    zone.layers = std::move(layers);
                    return {};
                }));
            out.push_back(both<ZoneItem, Context>(
                "priority", optionalNumberKind,
                [](const ZoneItem& zone, const Context&) -> Result<Value> { return zone.priority ? number(static_cast<double>(*zone.priority)) : null(); },
                [](ZoneItem& zone, const Value& value, Context&) -> Result<void> {
                    if (isNull(value)) {
                        zone.priority.reset();
                        return {};
                    }
                    auto whole = wholeOf(value, "priority");
                    if (!whole) {
                        return std::unexpected(whole.error());
                    }
                    if (*whole < 0) {
                        return failure("@priority cannot be negative");
                    }
                    zone.priority = *whole;
                    return {};
                }));
            addOptionalNumber(out, "clearance", [](auto& zone) -> auto& {
                if constexpr (std::is_const_v<std::remove_reference_t<decltype(zone)>>) {
                    static const std::optional<double> none;
                    return zone.connectPads ? zone.connectPads->clearance : none;
                } else {
                    if (!zone.connectPads) {
                        zone.connectPads = ZoneConnectPads{};
                    }
                    return zone.connectPads->clearance;
                }
            });
            addOptionalNumber(out, "minThickness", [](auto& zone) -> auto& { return zone.minThickness; });
            out.push_back(both<ZoneItem, Context>(
                "padConnection", textKind,
                [](const ZoneItem& zone, const Context&) -> Result<Value> {
                    return nameOf(zone.connectPads ? zone.connectPads->mode : PadConnection::ThermalReliefs, padConnections);
                },
                [](ZoneItem& zone, const Value& value, Context&) -> Result<void> {
                    auto mode = enumOf<PadConnection>(value, padConnections, "padConnection");
                    if (!mode) {
                        return std::unexpected(mode.error());
                    }
                    zone.connectPads = zone.connectPads.value_or(ZoneConnectPads{});
                    zone.connectPads->mode = *mode;
                    return {};
                }));
            const auto fillMember = [&out](std::string name, std::optional<double> ZoneFill::* member) {
                out.push_back(both<ZoneItem, Context>(
                    name, optionalNumberKind, [member](const ZoneItem& zone, const Context&) -> Result<Value> {
                        return zone.fill ? optionalNumber((*zone.fill).*member) : null();
                    },
                    [member, name](ZoneItem& zone, const Value& value, Context&) -> Result<void> {
                        if (!isNull(value) && numberOf(value) < 0) {
                            return failure(std::format("@{} cannot be negative", name));
                        }
                        zone.fill = zone.fill.value_or(ZoneFill{});
                        (*zone.fill).*member = isNull(value) ? std::nullopt : std::optional(numberOf(value));
                        return {};
                    }));
            };
            fillMember("thermalGap", &ZoneFill::thermalGap);
            fillMember("thermalBridgeWidth", &ZoneFill::thermalBridgeWidth);
            out.push_back(fixed<ZoneItem, Context>("keepout", flagKind,
                                                   [](const ZoneItem& zone, const Context&) -> Result<Value> { return Value(zone.keepout.has_value()); }));
            addBox(out, BoxAccess<ZoneItem, Context>{
                            [](const ZoneItem& zone, const Context&) -> Result<geo::Box2d> {
                                std::optional<geo::Box2d> box;
                                for (const auto& polygon : zone.polygons) {
                                    if (polygon.shape.loops.empty()) {
                                        continue;
                                    }
                                    const auto bounds = polygon.shape.boundingBox();
                                    const geo::Box2d each = placed(geo::Box2d{bounds.min(), bounds.max()}, zone.position());
                                    box = box ? united(*box, each) : geo::Box2d{each.min(), each.max()};
                                }
                                if (!box) {
                                    return failure("the zone has no outline");
                                }
                                return *box;
                            },
                            [](ZoneItem& zone, const Vector2d& delta, Context&) -> Result<void> {
                                const Matrix3x3d inverse = zone.position().inverseMatrix();
                                const Vector2d local = transformPoint(inverse, zone.position().position + delta) - transformPoint(inverse, zone.position().position);
                                const Matrix3x3d by = geo::RigidTransform(local, Angled::degrees(0.0)).matrix();
                                for (auto& polygon : zone.polygons) {
                                    polygon.shape = polygon.shape.transformed(by);
                                }
                                return {};
                            },
                            {}});
            return out;
        }

        // --- the rest ----------------------------------------------------------------

        Table<ReferencePointItem> referencePointTable() {
            Table<ReferencePointItem> out;
            addCommon(out);
            addPosition(out);
            addOptionalNumber(out, "size", [](auto& point) -> auto& { return point.size; });
            return out;
        }

        Table<BarcodeItem> barcodeTable() {
            Table<BarcodeItem> out;
            addCommon(out);
            out.push_back(both<BarcodeItem, Context>(
                "text", optionalTextKind, [](const BarcodeItem& barcode, const Context&) -> Result<Value> { return optionalText(barcode.text); },
                [](BarcodeItem& barcode, const Value& value, Context&) -> Result<void> {
                    barcode.text = isNull(value) ? std::nullopt : std::optional(textValue(value));
                    return {};
                }));
            out.push_back(both<BarcodeItem, Context>(
                "barcodeType", textKind, [](const BarcodeItem& barcode, const Context&) -> Result<Value> { return nameOf(barcode.type, barcodeTypes); },
                [](BarcodeItem& barcode, const Value& value, Context&) -> Result<void> {
                    auto type = enumOf<BarcodeType>(value, barcodeTypes, "barcodeType");
                    if (!type) {
                        return std::unexpected(type.error());
                    }
                    barcode.type = *type;
                    return {};
                }));
            addPosition(out, true);
            for (const bool width : {true, false}) {
                out.push_back(both<BarcodeItem, Context>(
                    width ? "width" : "height", numberKind,
                    [width](const BarcodeItem& barcode, const Context&) -> Result<Value> { return number(width ? barcode.size.x() : barcode.size.y()); },
                    [width](BarcodeItem& barcode, const Value& value, Context&) -> Result<void> {
                        if (numberOf(value) <= 0) {
                            return failure(std::format("@{} must be more than 0", width ? "width" : "height"));
                        }
                        barcode.size = width ? Vector2d{numberOf(value), barcode.size.y()} : Vector2d{barcode.size.x(), numberOf(value)};
                        return {};
                    }));
            }
            out.push_back(both<BarcodeItem, Context>(
                "knockout", flagKind, [](const BarcodeItem& barcode, const Context&) -> Result<Value> { return Value(barcode.knockout.value_or(false)); },
                [](BarcodeItem& barcode, const Value& value, Context&) -> Result<void> {
                    barcode.knockout = flagOf(value);
                    return {};
                }));
            return out;
        }

        Table<ConstraintItem> constraintTable() {
            Table<ConstraintItem> out;
            addCommon(out);
            out.push_back(fixed<ConstraintItem, Context>("constraintType", textKind, [](const ConstraintItem& constraint, const Context&) -> Result<Value> {
                return nameOf(constraint.type, constraintTypes);
            }));
            out.push_back(both<ConstraintItem, Context>(
                "value", optionalNumberKind, [](const ConstraintItem& constraint, const Context&) -> Result<Value> { return optionalNumber(constraint.value); },
                [](ConstraintItem& constraint, const Value& value, Context&) -> Result<void> {
                    constraint.value = isNull(value) ? std::nullopt : std::optional(numberOf(value));
                    return {};
                }));
            out.push_back(both<ConstraintItem, Context>(
                "driving", flagKind, [](const ConstraintItem& constraint, const Context&) -> Result<Value> { return Value(constraint.driving.value_or(true)); },
                [](ConstraintItem& constraint, const Value& value, Context&) -> Result<void> {
                    constraint.driving = flagOf(value);
                    return {};
                }));
            return out;
        }

        Table<GridItem> gridTable() {
            Table<GridItem> out;
            addCommon(out);
            out.push_back(fixed<GridItem, Context>("gridKind", textKind, [](const GridItem& grid, const Context&) -> Result<Value> { return nameOf(grid.kind, gridKinds); }));
            addPosition(out);
            for (const bool x : {true, false}) {
                out.push_back(both<GridItem, Context>(
                    x ? "spacingX" : "spacingY", optionalNumberKind,
                    [x](const GridItem& grid, const Context&) -> Result<Value> { return grid.spacing ? number(x ? grid.spacing->x() : grid.spacing->y()) : null(); },
                    [x](GridItem& grid, const Value& value, Context&) -> Result<void> {
                        if (isNull(value)) {
                            grid.spacing.reset();
                            return {};
                        }
                        if (numberOf(value) <= 0) {
                            return failure(std::format("@spacing{} must be more than 0", x ? "X" : "Y"));
                        }
                        const Vector2d was = grid.spacing.value_or(Vector2d{numberOf(value), numberOf(value)});
                        grid.spacing = x ? Vector2d{numberOf(value), was.y()} : Vector2d{was.x(), numberOf(value)};
                        return {};
                    }));
            }
            out.push_back(both<GridItem, Context>(
                "angle", numberKind, [](const GridItem& grid, const Context&) -> Result<Value> { return number(grid.angle ? grid.angle->degrees() : 0.0); },
                [](GridItem& grid, const Value& value, Context&) -> Result<void> {
                    grid.angle = Angled::degrees(numberOf(value));
                    return {};
                }));
            out.push_back(both<GridItem, Context>(
                "priority", optionalNumberKind,
                [](const GridItem& grid, const Context&) -> Result<Value> { return grid.priority ? number(static_cast<double>(*grid.priority)) : null(); },
                [](GridItem& grid, const Value& value, Context&) -> Result<void> {
                    if (isNull(value)) {
                        grid.priority.reset();
                        return {};
                    }
                    auto whole = wholeOf(value, "priority");
                    if (!whole) {
                        return std::unexpected(whole.error());
                    }
                    grid.priority = *whole;
                    return {};
                }));
            return out;
        }

        Table<DrillMapItem> drillMapTable() {
            Table<DrillMapItem> out;
            addCommon(out);
            addPosition(out);
            out.push_back(both<DrillMapItem, Context>(
                "size", numberKind, [](const DrillMapItem& map, const Context&) -> Result<Value> { return number(map.size); },
                [](DrillMapItem& map, const Value& value, Context&) -> Result<void> {
                    if (numberOf(value) <= 0) {
                        return failure("@size must be more than 0");
                    }
                    map.size = numberOf(value);
                    return {};
                }));
            return out;
        }

        // --- the types ---------------------------------------------------------------

        /// What the attributes of items of one type are read and set by.
        struct Kind {
            modification::Language language;
            /// Its attributes in order, but `@type`.
            std::vector<std::string> names;
            std::function<Result<Value>(const Item&, std::string_view, const Context&)> get;
            std::function<Result<void>(Item&, std::string_view, const Value&, Context&)> set;
            /// For graphics: the language of each `@shape`.
            std::map<std::string, modification::Language, std::less<>> shapes;
        };

        template <class T>
        Kind kindOf(std::string subject, Table<T> properties) {
            auto shared = std::make_shared<Table<T>>(std::move(properties));
            Kind out;
            out.language = languageOf(std::move(subject), *shared, false);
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

        Kind footprintKind() {
            Kind out;
            out.language = footprintLanguage();
            for (const auto& attribute : out.language.attributes) {
                if (attribute.name != "type") {
                    out.names.push_back(attribute.name);
                }
            }
            out.get = [](const Item& item, std::string_view name, const Context& context) -> Result<Value> {
                return FootprintUse(qicad::get<FootprintInstanceItem>(item), context.use->environment, context.use->project).attribute(name);
            };
            out.set = [](Item&, std::string_view, const Value&, Context&) -> Result<void> {
                return failure("a placed footprint is changed as Board/FootprintModification.hpp says");
            };
            return out;
        }

        Kind graphicKind() {
            Kind kind = kindOf("graphic", graphicTable());
            for (const std::string_view shape : {"line", "rectangle", "circle", "arc", "polygon", "bezier", "ellipse", "ellipseArc"}) {
                modification::Language language = kind.language;
                language.subject = std::format("{} graphic", shape);
                std::erase_if(language.attributes, [&](const modification::NamedAttribute& each) {
                    static const std::set<std::string_view> shaped = {"startX", "startY", "endX", "endY", "radius", "cornerRadius", "length", "angle", "fillStyle"};
                    return shaped.contains(each.name) && !shapeHas(shape, each.name);
                });
                kind.shapes.emplace(std::string(shape), std::move(language));
            }
            return kind;
        }

        Kind bareKind(std::string subject) {
            Kind out;
            out.language = languageOf(std::move(subject), Table<GroupItem>{}, false);
            out.get = [](const Item&, std::string_view, const Context&) -> Result<Value> { return null(); };
            out.set = [](Item&, std::string_view name, const Value&, Context&) -> Result<void> { return failure(std::format("@{} cannot be set", name)); };
            return out;
        }

        /// Every type's, by ItemType.
        const std::vector<Kind>& kinds() {
            static const std::vector<Kind> all = [] {
                std::vector<Kind> out;
                out.push_back(footprintKind());
                out.push_back(graphicKind());
                out.push_back(kindOf("text", textTable()));
                out.push_back(kindOf("text box", textBoxTable()));
                out.push_back(kindOf("table", tableTable<TableItem>()));
                out.push_back(kindOf("image", imageTable()));
                out.push_back(kindOf("dimension", dimensionTable()));
                out.push_back(kindOf("target", targetTable()));
                out.push_back(kindOf("generated item", generatedTable()));
                out.push_back(kindOf("segment", segmentTable()));
                out.push_back(kindOf("track arc", trackArcTable()));
                out.push_back(kindOf("via", viaTable()));
                out.push_back(kindOf("zone", zoneTable()));
                out.push_back(kindOf("group", groupTable()));
                out.push_back(kindOf("reference point", referencePointTable()));
                out.push_back(kindOf("barcode", barcodeTable()));
                out.push_back(kindOf("constraint", constraintTable()));
                out.push_back(kindOf("grid", gridTable()));
                out.push_back(kindOf("drill chart", tableTable<DrillChartItem>()));
                out.push_back(kindOf("drill map", drillMapTable()));
                out.push_back(kindOf("stackup table", tableTable<StackupTableItem>()));
                out.push_back(bareKind("comment"));
                out.push_back(bareKind("unrecognized item"));
                return out;
            }();
            return all;
        }

        const Kind& kindOf(const Item& item) {
            return kinds()[item.index()];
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
            all.push_back(&fieldLanguage());
            all.push_back(&footprintTextLanguage());
            return modification::merged("item", all);
        }();
        return language;
    }

    const modification::Language& itemLanguage(ItemType type) {
        return kinds()[static_cast<std::size_t>(type)].language;
    }

    std::string ItemUse::field(std::string_view, bool) const {
        return {};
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
        if (const auto* shape = qicad::getIf<ShapeItem>(item)) {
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

}  // namespace qicad::board

namespace qicad::detail {

    using namespace qicad::board;

    Result<ChangedBoardItem> changedBoardItem(const board::ItemUse& use, const modification::Assignments& made) {
        if (!made.fields.empty()) {
            return detail::itemAttributes::failure(std::format("setting {}: it has no fields", made.fields.front().field));
        }
        ChangedBoardItem out{*use.item, {}};
        Context context{&use, &out.moves};
        const Kind& kind = kindOf(*use.item);
        for (const auto& [attribute, value] : made.attributes) {
            if (auto set = kind.set(out.item, attribute, value, context); !set) {
                return std::unexpected(Error{set.error().code, std::format("setting @{}: {}", attribute, set.error().message)});
            }
        }
        return out;
    }

    Result<board::Item> movedBoardItem(const board::Item& item, const Vector2d& delta) {
        board::Item out = item;
        const auto shift = [&delta](auto& positioned) {
            positioned.setPosition(geo::RigidTransform(positioned.position().position + delta, positioned.position().angle));
        };
        const auto shiftPoints = [&delta](std::vector<PathElement>& points) {
            for (auto& element : points) {
                if (auto* point = qicad::getIf<Point2d>(&element)) {
                    *point = *point + delta;
                } else if (auto* arc = qicad::getIf<PathArc>(&element)) {
                    arc->start = arc->start + delta;
                    arc->mid = arc->mid + delta;
                    arc->end = arc->end + delta;
                }
            }
        };
        bool refused = false;
        qicad::visit(
            [&](auto& each) {
                using T = std::remove_cvref_t<decltype(each)>;
                if constexpr (std::is_same_v<T, FootprintInstanceItem>) {
                    if (each.unresolvedFrame) {
                        refused = true;
                        return;
                    }
                    shift(each);
                } else if constexpr (std::is_same_v<T, TextBoxItem>) {
                    moveFrame(each, delta);
                } else if constexpr (std::is_base_of_v<TableItem, T>) {
                    for (auto& cell : each.cells) {
                        moveFrame(cell, delta);
                    }
                } else if constexpr (std::is_same_v<T, DimensionItem>) {
                    shiftPoints(each.points);
                } else if constexpr (std::is_same_v<T, ZoneItem>) {
                    const Matrix3x3d inverse = each.position().inverseMatrix();
                    const Vector2d local = transformPoint(inverse, each.position().position + delta) - transformPoint(inverse, each.position().position);
                    const Matrix3x3d by = geo::RigidTransform(local, Angled::degrees(0.0)).matrix();
                    for (auto& polygon : each.polygons) {
                        polygon.shape = polygon.shape.transformed(by);
                    }
                } else if constexpr (std::derived_from<T, qicad::PositionedItem>) {
                    shift(each);
                }
            },
            out);
        if (refused) {
            return detail::itemAttributes::failure("it holds children read in a legacy frame that cannot be moved, so it cannot be moved with its group");
        }
        return out;
    }

    void boardItemChanges(const board::ItemUse& before, const board::ItemUse& after,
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
    }

    std::string boardItemName(const board::Item& item) {
        return qicad::visit(
            [](const auto& each) -> std::string {
                using T = std::remove_cvref_t<decltype(each)>;
                if constexpr (std::is_same_v<T, TextItem> || std::is_same_v<T, TextBoxItem>) {
                    return each.text.text;
                } else if constexpr (std::is_same_v<T, ZoneItem> || std::is_same_v<T, GroupItem>) {
                    return each.name;
                } else if constexpr (std::is_same_v<T, GeneratedItem>) {
                    return each.name.value_or("");
                } else if constexpr (std::is_same_v<T, SegmentItem> || std::is_same_v<T, TrackArcItem> || std::is_same_v<T, ViaItem>) {
                    return each.net ? each.net->name : std::string();
                } else {
                    return {};
                }
            },
            item);
    }

}  // namespace qicad::detail
