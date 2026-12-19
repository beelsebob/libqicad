/// @file
/// The attributes of items of every kind that Schematic::modifyItems() and
/// Board::modifyItems() read and set, shared by the two: tables of attributes,
/// the names enumerations are read and written by, and the attributes of
/// strokes, text and graphic shapes.  None of this is in the format documents:
/// the names and conventions are the library's own (see
/// `docs/modify-items-design.md`).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Shapes.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Modification.hpp"

namespace qicad::detail {

    /// Members of a group (or generated item) to move by `delta`.
    struct GroupMove {
        UuidList members;
        Vector2d delta;
    };

}  // namespace qicad::detail

namespace qicad::detail::itemAttributes {

    using modification::ArrayValue;
    using modification::Attribute;
    using modification::NullValue;
    using modification::Number;
    using modification::Value;
    using modification::ValueType;

    /// An Error of ErrorCode::InvalidArgument saying `message`, to return.
    inline std::unexpected<Error> failure(std::string message) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)});
    }

    /// @name Tables
    /// @{

    /// An attribute of items of type `T`, read and set in context `C`: its
    /// value, and setting it (none when it cannot be set).
    template <class T, class C>
    struct Property {
        std::string name;
        Attribute attribute;
        std::function<Result<Value>(const T&, const C&)> get;
        std::function<Result<void>(T&, const Value&, C&)> set;
    };

    template <class T, class C>
    using Properties = std::vector<Property<T, C>>;

    /// Attribute kinds: `optional` ones read as null when the item has no
    /// value, `nullable` ones may be set to null.
    constexpr Attribute numberKind{ValueType::Number};
    constexpr Attribute optionalNumberKind{ValueType::Number, true, true, true};
    constexpr Attribute flagKind{ValueType::Boolean};
    constexpr Attribute textKind{ValueType::Text};
    constexpr Attribute optionalTextKind{ValueType::Text, true, true, true};
    constexpr Attribute textsKind{ValueType::Array, true, false, false, ValueType::Text};

    /// `kind`, settable or not.
    constexpr Attribute settable(Attribute kind, bool can) {
        kind.settable = can;
        if (!can) {
            kind.nullable = false;
        }
        return kind;
    }

    /// A property that is read and cannot be set.
    template <class T, class C, class Get>
    Property<T, C> fixed(std::string name, Attribute kind, Get get) {
        return {std::move(name), settable(kind, false), std::move(get), {}};
    }

    /// A property that is read and set.
    template <class T, class C, class Get, class Set>
    Property<T, C> both(std::string name, Attribute kind, Get get, Set set) {
        return {std::move(name), settable(kind, true), std::move(get), std::move(set)};
    }

    /// The language of items of type `T`, as `subject`: `@type` and
    /// `properties`, with fields when `fields`.
    template <class T, class C>
    modification::Language languageOf(std::string subject, const Properties<T, C>& properties, bool fields) {
        modification::Language out;
        out.subject = std::move(subject);
        out.attributes.push_back({"type", settable(textKind, false)});
        for (const auto& property : properties) {
            out.attributes.push_back({property.name, property.attribute});
        }
        out.fields = fields;
        return out;
    }

    /// The property called `name`; null if there is none.
    template <class T, class C>
    const Property<T, C>* find(const Properties<T, C>& properties, std::string_view name) {
        const auto found = std::ranges::find(properties, name, &Property<T, C>::name);
        return found == properties.end() ? nullptr : &*found;
    }
    /// @}

    /// @name Values
    /// @{

    /// `value` as a modification::Value.
    inline Value number(double value) {
        return Value(Number::of(value));
    }

    /// The null value.
    inline Value null() {
        return Value(NullValue{});
    }

    /// Whether `value` is null.
    inline bool isNull(const Value& value) {
        return std::holds_alternative<NullValue>(value);
    }

    /// The number `value` holds.
    inline double numberOf(const Value& value) {
        return std::get<Number>(value).value;
    }

    /// The text `value` holds.
    inline const std::string& textValue(const Value& value) {
        return std::get<std::string>(value);
    }

    /// The truth `value` holds.
    inline bool flagOf(const Value& value) {
        return std::get<bool>(value);
    }

    /// `value` as a modification::Value, null for none.
    inline Value optionalNumber(const std::optional<double>& value) {
        return value ? number(*value) : null();
    }

    /// `value` as a modification::Value, null for none.
    inline Value optionalText(const std::optional<std::string>& value) {
        return value ? Value(*value) : null();
    }

    /// `elements` as an array of text.
    inline Value texts(const std::vector<std::string>& elements) {
        ArrayValue out;
        for (const auto& element : elements) {
            out.elements.emplace_back(element);
        }
        return Value(Indirect<ArrayValue>(std::move(out)));
    }

    /// The text of each element of the array `value`.
    inline std::vector<std::string> textsOf(const Value& value) {
        std::vector<std::string> out;
        for (const auto& element : qicad::get<ArrayValue>(value).elements) {
            out.push_back(std::get<std::string>(element));
        }
        return out;
    }

    /// A whole number, or a failure naming `attribute`.
    inline Result<std::int64_t> wholeOf(const Value& value, std::string_view attribute) {
        const double v = numberOf(value);
        if (std::round(v) != v) {
            return failure(std::format("@{} is a whole number, not {}", attribute, modification::textOf(value)));
        }
        return static_cast<std::int64_t>(v);
    }
    /// @}

    /// @name Enumerations
    /// @{

    /// The name of `value`, an enumerator of `names`' order.
    template <class E, std::size_t N>
    Value nameOf(E value, const std::array<std::string_view, N>& names) {
        const auto at = static_cast<std::size_t>(value);
        return Value(std::string(at < N ? names[at] : std::string_view("unknown")));
    }

    /// The enumerator `value` names, or a failure listing the names.
    template <class E, std::size_t N>
    Result<E> enumOf(const Value& value, const std::array<std::string_view, N>& names, std::string_view attribute) {
        const std::string& name = textValue(value);
        const auto found = std::ranges::find(names, name);
        if (found == names.end()) {
            std::string listed;
            for (std::size_t i = 0; i < N; ++i) {
                listed += (i == 0 ? "" : i + 1 == N ? " or " : ", ") + std::string(names[i]);
            }
            return failure(std::format("@{} is {}, not '{}'", attribute, listed, name));
        }
        return static_cast<E>(found - names.begin());
    }

    /// StrokeType's names, in its order.
    constexpr std::array<std::string_view, 6> strokeStyles = {"solid", "dash", "dot", "dashDot", "dashDotDot", "default"};
    /// HorizontalJustification's and VerticalJustification's.
    constexpr std::array<std::string_view, 3> horizontalJustifications = {"center", "left", "right"};
    constexpr std::array<std::string_view, 3> verticalJustifications = {"center", "top", "bottom"};
    /// @}

    /// @name Colours
    /// @{

    /// `colour` (red, green and blue 0 to 255, alpha 0 to 1) as `#RRGGBBAA`.
    inline std::string colourText(const Color4f& colour) {
        const auto byte = [](double value) {
            return static_cast<unsigned>(std::clamp(std::lround(value), 0L, 255L));
        };
        return std::format("#{:02X}{:02X}{:02X}{:02X}", byte(colour.r()), byte(colour.g()), byte(colour.b()), byte(colour.a() * 255.0));
    }

    /// `colour` as text, null for none.
    inline Value optionalColour(const std::optional<Color4f>& colour) {
        return colour ? Value(colourText(*colour)) : null();
    }

    /// `#RRGGBB` or `#RRGGBBAA` (hexadecimal, either case) as a colour.
    inline Result<Color4f> colourOf(const Value& value, std::string_view attribute) {
        const std::string& text = textValue(value);
        const auto bad = [&] {
            return failure(std::format("@{} is a colour, #RRGGBB or #RRGGBBAA, not '{}'", attribute, text));
        };
        if (!text.starts_with('#') || (text.size() != 7 && text.size() != 9)) {
            return bad();
        }
        std::array<unsigned, 4> parts{0, 0, 0, 255};
        for (std::size_t i = 0; i * 2 + 1 < text.size(); ++i) {
            unsigned part = 0;
            for (const char c : text.substr(1 + i * 2, 2)) {
                const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (digit < 0) {
                    return bad();
                }
                part = part * 16 + static_cast<unsigned>(digit);
            }
            parts[i] = part;
        }
        return Color4f{static_cast<float>(parts[0]), static_cast<float>(parts[1]), static_cast<float>(parts[2]), static_cast<float>(parts[3]) / 255.0F};
    }

    /// Sets `colour` to `value`, a colour or null for none.
    inline Result<void> setColour(std::optional<Color4f>& colour, const Value& value, std::string_view attribute) {
        if (isNull(value)) {
            colour.reset();
            return {};
        }
        auto made = colourOf(value, attribute);
        if (!made) {
            return std::unexpected(made.error());
        }
        colour = *made;
        return {};
    }
    /// @}

    /// @name Strokes
    /// @{

    /// The names a kind of item gives its stroke's attributes; an empty one
    /// it does not have.
    struct StrokeNames {
        std::string_view width = "lineWidth";
        std::string_view style = "lineStyle";
        std::string_view colour = "lineColor";
    };

    /// Adds the attributes of the stroke `access` gives of an item (an
    /// `std::optional<Stroke>&`, or a `Stroke&`): its width and colour, null
    /// when it has none (the default), and its style, `default` when it has
    /// none.
    template <class T, class C, class Access>
    void addStroke(Properties<T, C>& out, Access access, StrokeNames names = {}) {
        // The stroke of `item`, which may be optional.
        const auto strokeOf = [access](auto& item) -> decltype(auto) { return access(item); };
        const auto read = [strokeOf](const T& item) -> const Stroke* {
            const auto& stroke = strokeOf(item);
            if constexpr (requires { stroke.has_value(); }) {
                return stroke ? &*stroke : nullptr;
            } else {
                return &stroke;
            }
        };
        const auto write = [strokeOf](T& item) -> Stroke& {
            auto& stroke = strokeOf(item);
            if constexpr (requires { stroke.has_value(); }) {
                if (!stroke) {
                    stroke = Stroke{};
                }
                return *stroke;
            } else {
                return stroke;
            }
        };
        if (!names.width.empty()) {
            out.push_back(both<T, C>(
                std::string(names.width), optionalNumberKind,
                [read](const T& item, const C&) -> Result<Value> {
                    const Stroke* stroke = read(item);
                    return stroke != nullptr ? optionalNumber(stroke->width) : null();
                },
                [write, name = names.width](T& item, const Value& value, C&) -> Result<void> {
                    if (!isNull(value) && numberOf(value) < 0) {
                        return failure(std::format("@{} cannot be negative", name));
                    }
                    write(item).width = isNull(value) ? std::nullopt : std::optional(numberOf(value));
                    return {};
                }));
        }
        if (!names.style.empty()) {
            out.push_back(both<T, C>(
                std::string(names.style), textKind,
                [read](const T& item, const C&) -> Result<Value> {
                    const Stroke* stroke = read(item);
                    return nameOf(stroke != nullptr && stroke->type ? *stroke->type : StrokeType::Default, strokeStyles);
                },
                [write, name = names.style](T& item, const Value& value, C&) -> Result<void> {
                    auto style = enumOf<StrokeType>(value, strokeStyles, name);
                    if (!style) {
                        return std::unexpected(style.error());
                    }
                    write(item).type = *style;
                    return {};
                }));
        }
        if (!names.colour.empty()) {
            out.push_back(both<T, C>(
                std::string(names.colour), optionalTextKind,
                [read](const T& item, const C&) -> Result<Value> {
                    const Stroke* stroke = read(item);
                    return stroke != nullptr ? optionalColour(stroke->color) : null();
                },
                [write, name = names.colour](T& item, const Value& value, C&) -> Result<void> { return setColour(write(item).color, value, name); }));
        }
    }
    /// @}

    /// @name Text
    /// @{

    /// What a kind of item's text has besides what every text has.
    struct TextOptions {
        bool colour = true;
        bool hyperlink = true;
        /// Whether `@text` can be set.
        bool settableText = true;
    };

    /// The stroke a text is given when its thickness stops being automatic,
    /// as a share of its height (our convention).
    constexpr double thicknessShare = 0.15;

    /// Adds the attributes of the text (a qicad::Text) `access` gives of an
    /// item: `@text`, `@fontFace` (null for the default font), `@fontSize`
    /// (its height; null when it has none, and set, its height and width),
    /// `@autoThickness`, `@thickness` (null when automatic), `@italic`,
    /// `@bold`, `@horizontalJustification`, `@verticalJustification`, and as
    /// `options` says `@color` and `@hyperlinkTarget`.
    template <class T, class C, class Access>
    void addText(Properties<T, C>& out, Access access, TextOptions options = {}) {
        const auto read = [access](const T& item) -> const Text& { return access(item); };
        const auto write = [access](T& item) -> Text& { return access(item); };
        const auto textGet = [read](const T& item, const C&) -> Result<Value> { return Value(read(item).text); };
        if (options.settableText) {
            out.push_back(both<T, C>("text", textKind, textGet, [write](T& item, const Value& value, C&) -> Result<void> {
                write(item).text = textValue(value);
                return {};
            }));
        } else {
            out.push_back(fixed<T, C>("text", textKind, textGet));
        }
        out.push_back(both<T, C>(
            "fontFace", optionalTextKind, [read](const T& item, const C&) -> Result<Value> { return optionalText(read(item).font.face); },
            [write](T& item, const Value& value, C&) -> Result<void> {
                write(item).font.face = isNull(value) ? std::nullopt : std::optional(textValue(value));
                return {};
            }));
        out.push_back(both<T, C>(
            "fontSize", optionalNumberKind, [read](const T& item, const C&) -> Result<Value> { return optionalNumber(read(item).font.height); },
            [write](T& item, const Value& value, C&) -> Result<void> {
                if (isNull(value)) {
                    write(item).font.height.reset();
                    write(item).font.width.reset();
                    return {};
                }
                if (numberOf(value) <= 0) {
                    return failure("@fontSize must be more than 0");
                }
                write(item).font.height = numberOf(value);
                write(item).font.width = numberOf(value);
                return {};
            }));
        out.push_back(both<T, C>(
            "autoThickness", flagKind, [read](const T& item, const C&) -> Result<Value> { return Value(!read(item).font.thickness.has_value()); },
            [write](T& item, const Value& value, C&) -> Result<void> {
                Font& font = write(item).font;
                if (flagOf(value)) {
                    font.thickness.reset();
                } else if (!font.thickness) {
                    font.thickness = font.height.value_or(1.27) * thicknessShare;
                }
                return {};
            }));
        out.push_back(both<T, C>(
            "thickness", optionalNumberKind, [read](const T& item, const C&) -> Result<Value> { return optionalNumber(read(item).font.thickness); },
            [write](T& item, const Value& value, C&) -> Result<void> {
                if (!isNull(value) && numberOf(value) < 0) {
                    return failure("@thickness cannot be negative");
                }
                write(item).font.thickness = isNull(value) ? std::nullopt : std::optional(numberOf(value));
                return {};
            }));
        for (const bool italic : {true, false}) {
            out.push_back(both<T, C>(
                italic ? "italic" : "bold", flagKind,
                [read, italic](const T& item, const C&) -> Result<Value> {
                    const Font& font = read(item).font;
                    return Value((italic ? font.italic : font.bold).value_or(false));
                },
                [write, italic](T& item, const Value& value, C&) -> Result<void> {
                    Font& font = write(item).font;
                    (italic ? font.italic : font.bold) = flagOf(value);
                    return {};
                }));
        }
        out.push_back(both<T, C>(
            "horizontalJustification", textKind,
            [read](const T& item, const C&) -> Result<Value> {
                return nameOf(read(item).justification.value_or(Justification{}).horizontal, horizontalJustifications);
            },
            [write](T& item, const Value& value, C&) -> Result<void> {
                auto made = enumOf<HorizontalJustification>(value, horizontalJustifications, "horizontalJustification");
                if (!made) {
                    return std::unexpected(made.error());
                }
                Justification justification = write(item).justification.value_or(Justification{});
                justification.horizontal = *made;
                write(item).justification = justification;
                return {};
            }));
        out.push_back(both<T, C>(
            "verticalJustification", textKind,
            [read](const T& item, const C&) -> Result<Value> {
                return nameOf(read(item).justification.value_or(Justification{}).vertical, verticalJustifications);
            },
            [write](T& item, const Value& value, C&) -> Result<void> {
                auto made = enumOf<VerticalJustification>(value, verticalJustifications, "verticalJustification");
                if (!made) {
                    return std::unexpected(made.error());
                }
                Justification justification = write(item).justification.value_or(Justification{});
                justification.vertical = *made;
                write(item).justification = justification;
                return {};
            }));
        if (options.colour) {
            out.push_back(both<T, C>(
                "color", optionalTextKind, [read](const T& item, const C&) -> Result<Value> { return optionalColour(read(item).font.color); },
                [write](T& item, const Value& value, C&) -> Result<void> { return setColour(write(item).font.color, value, "color"); }));
        }
        if (options.hyperlink) {
            out.push_back(both<T, C>(
                "hyperlinkTarget", optionalTextKind, [read](const T& item, const C&) -> Result<Value> { return optionalText(read(item).hyperlink); },
                [write](T& item, const Value& value, C&) -> Result<void> {
                    write(item).hyperlink = isNull(value) || textValue(value).empty() ? std::nullopt : std::optional(textValue(value));
                    return {};
                }));
        }
    }
    /// @}

    /// @name Placement
    /// @{

    /// Adds `@positionX` and `@positionY` (millimetres, y down), and when
    /// `orientation` `@orientation` (degrees), of a PositionedItem's
    /// position.
    template <class T, class C>
    void addPosition(Properties<T, C>& out, bool orientation = false) {
        for (const bool x : {true, false}) {
            out.push_back(both<T, C>(
                x ? "positionX" : "positionY", numberKind,
                [x](const T& item, const C&) -> Result<Value> {
                    const Point2d& at = item.position().position;
                    return number(x ? at.x() : at.y());
                },
                [x](T& item, const Value& value, C&) -> Result<void> {
                    geo::RigidTransform position = item.position();
                    position.position = x ? Point2d{numberOf(value), position.position.y()} : Point2d{position.position.x(), numberOf(value)};
                    item.setPosition(position);
                    return {};
                }));
        }
        if (orientation) {
            out.push_back(both<T, C>(
                "orientation", numberKind, [](const T& item, const C&) -> Result<Value> { return number(item.position().angle.degrees()); },
                [](T& item, const Value& value, C&) -> Result<void> {
                    item.setPosition(geo::RigidTransform(item.position().position, Angled::degrees(numberOf(value))));
                    return {};
                }));
        }
    }
    /// @}

    /// @name Boxes
    /// @{

    /// The box attributes of an item: `@startX`, `@startY`, `@endX`,
    /// `@endY`, `@centreX`, `@centreY`, `@width` and `@height`, from the
    /// corners `box` gives (in document millimetres, the start the corner the
    /// item is drawn from; width and height `end - start`, so signed).
    /// Setting a start or the centre moves the item by `move`; setting an end,
    /// a width or a height resizes it by `resize` (given the new end), when
    /// it can be.
    template <class T, class C>
    struct BoxAccess {
        std::function<Result<geo::Box2d>(const T&, const C&)> box;
        std::function<Result<void>(T&, const Vector2d&, C&)> move;
        /// None when the item cannot be resized.
        std::function<Result<void>(T&, const Point2d&, C&)> resize;
    };

    /// Adds the properties of a box, reached by `access`: its place and its size.
    template <class T, class C>
    void addBox(Properties<T, C>& out, BoxAccess<T, C> access) {
        const auto box = access.box;
        enum class Part { StartX, StartY, EndX, EndY, CentreX, CentreY, Width, Height };
        constexpr std::array<std::pair<std::string_view, Part>, 8> parts = {{
            {"startX", Part::StartX},
            {"startY", Part::StartY},
            {"endX", Part::EndX},
            {"endY", Part::EndY},
            {"centreX", Part::CentreX},
            {"centreY", Part::CentreY},
            {"width", Part::Width},
            {"height", Part::Height},
        }};
        for (const auto& [name, part] : parts) {
            const auto get = [box, part](const T& item, const C& context) -> Result<Value> {
                auto made = box(item, context);
                if (!made) {
                    return std::unexpected(made.error());
                }
                const geo::Box2d& b = *made;
                switch (part) {
                    case Part::StartX:
                        return number(b.start.x());
                    case Part::StartY:
                        return number(b.start.y());
                    case Part::EndX:
                        return number(b.end.x());
                    case Part::EndY:
                        return number(b.end.y());
                    case Part::CentreX:
                        return number((b.start.x() + b.end.x()) / 2);
                    case Part::CentreY:
                        return number((b.start.y() + b.end.y()) / 2);
                    case Part::Width:
                        return number(b.end.x() - b.start.x());
                    case Part::Height:
                        return number(b.end.y() - b.start.y());
                }
                return null();
            };
            const bool moves = part == Part::StartX || part == Part::StartY || part == Part::CentreX || part == Part::CentreY;
            if (!moves && !access.resize) {
                out.push_back(fixed<T, C>(std::string(name), numberKind, get));
                continue;
            }
            out.push_back(both<T, C>(std::string(name), numberKind, get, [access, part](T& item, const Value& value, C& context) -> Result<void> {
                auto made = access.box(item, context);
                if (!made) {
                    return std::unexpected(made.error());
                }
                const geo::Box2d& b = *made;
                const double v = numberOf(value);
                switch (part) {
                    case Part::StartX:
                        return access.move(item, Vector2d{v - b.start.x(), 0.0}, context);
                    case Part::StartY:
                        return access.move(item, Vector2d{0.0, v - b.start.y()}, context);
                    case Part::CentreX:
                        return access.move(item, Vector2d{v - (b.start.x() + b.end.x()) / 2, 0.0}, context);
                    case Part::CentreY:
                        return access.move(item, Vector2d{0.0, v - (b.start.y() + b.end.y()) / 2}, context);
                    case Part::EndX:
                        return access.resize(item, Point2d{v, b.end.y()}, context);
                    case Part::EndY:
                        return access.resize(item, Point2d{b.end.x(), v}, context);
                    case Part::Width:
                        return access.resize(item, Point2d{b.start.x() + v, b.end.y()}, context);
                    case Part::Height:
                        return access.resize(item, Point2d{b.end.x(), b.start.y() + v}, context);
                }
                return {};
            }));
        }
    }

    /// The smallest box holding `a` and `b`, start its least corner.
    inline geo::Box2d united(const geo::Box2d& a, const geo::Box2d& b) {
        return {Point2d{std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                Point2d{std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
    }

    /// `box`'s corners placed by `position`, bounded on the axes: `box`
    /// itself, its corners in order, when `position` does not turn it.
    inline geo::Box2d placed(const geo::Box2d& box, const geo::RigidTransform& position) {
        const Matrix3x3d matrix = position.matrix();
        const Point2d start = transformPoint(matrix, box.start);
        const Point2d end = transformPoint(matrix, box.end);
        if (std::fmod(position.angle.degrees(), 360.0) == 0.0) {
            return {start, end};
        }
        geo::Box2d out{start, start};
        for (const Point2d& corner : {end, Point2d{box.start.x(), box.end.y()}, Point2d{box.end.x(), box.start.y()}}) {
            const Point2d at = transformPoint(matrix, corner);
            out = united(out, geo::Box2d{at, at});
        }
        return out;
    }
    /// @}

    /// @name Shapes
    ///
    /// The geometry of graphic shapes, schematic and board (whose variants hold
    /// alike types), in their own frames.
    /// @{

    /// The length of `curve`, to within about a millionth of it: its chords
    /// summed, halved until they agree.
    inline double bezierLength(const geo::Bezier2d& curve) {
        double last = -1.0;
        for (int pieces = 16; pieces <= 65536; pieces *= 2) {
            double sum = 0.0;
            Point2d previous = curve.start;
            for (int i = 1; i <= pieces; ++i) {
                const Point2d next = curve.pointAt(static_cast<double>(i) / pieces);
                sum += (next - previous).magnitude();
                previous = next;
            }
            if (last >= 0.0 && std::abs(sum - last) <= 1e-7 * std::max(sum, 1.0)) {
                return sum;
            }
            last = sum;
        }
        return last;
    }

    /// The smallest axis-aligned box holding the ellipse (arc) `shape`: an
    /// ellipse's exactly, an arc's from many points along it.
    inline geo::Box2d ellipseBox(const geo::Ellipse2d& shape) {
        const double c = std::cos(shape.rotation.radians());
        const double s = std::sin(shape.rotation.radians());
        const double a = shape.radii.x();
        const double b = shape.radii.y();
        const Vector2d half{std::hypot(a * c, b * s), std::hypot(a * s, b * c)};
        return {shape.center - half, shape.center + half};
    }

    /// The smallest box containing `shape`.
    inline geo::Box2d ellipseArcBox(const geo::EllipseArc2d& shape) {
        constexpr int samples = 720;
        std::optional<geo::Box2d> out;
        for (int i = 0; i <= samples; ++i) {
            const Point2d at = shape.pointAt(shape.start + shape.sweep * (static_cast<double>(i) / samples));
            out = out ? united(*out, geo::Box2d{at, at}) : geo::Box2d{at, at};
        }
        return *out;
    }

    /// Whether `T` is an alternative of the variant `V`.
    template <class T, class V>
    struct IsAlternative : std::false_type {};

    template <class T, class... Ts>
    struct IsAlternative<T, std::variant<Ts...>> : std::bool_constant<(std::is_same_v<T, Ts> || ...)> {};

    /// The shape alternatives' geometry.  A shape is a line when it is a
    /// Line2d, or a BRep2d of one line and no more.
    template <class Shape>
    struct Shapes {
        /// The line `shape` is; null if it is none.
        static const geo::Line2d* line(const Shape& shape) {
            if constexpr (IsAlternative<geo::Line2d, Shape>::value) {
                if (const auto* line = std::get_if<geo::Line2d>(&shape)) {
                    return line;
                }
            }
            if (const auto* brep = std::get_if<geo::BRep2d>(&shape); brep != nullptr && brep->loops.size() == 1 && brep->loops[0].edges.size() == 1) {
                return std::get_if<geo::Line2d>(&brep->loops[0].edges[0]);
            }
            return nullptr;
        }

        /// As above, to change.
        static geo::Line2d* line(Shape& shape) { return const_cast<geo::Line2d*>(line(std::as_const(shape))); }

        /// Whether `shape` is a rectangle.
        static bool isRectangle(const Shape& shape) {
            return std::holds_alternative<geo::Box2d>(shape) || std::holds_alternative<geo::RoundBox2d>(shape);
        }

        /// Whether `shape` is a circle.
        static bool isCircle(const Shape& shape) { return std::holds_alternative<geo::Circle2d>(shape); }

        /// Whether `shape` is an arc.
        static bool isArc(const Shape& shape) { return std::holds_alternative<geo::Arc2d>(shape); }

        /// Whether `shape` is a Bézier curve.
        static bool isBezier(const Shape& shape) { return std::holds_alternative<geo::Bezier2d>(shape); }

        /// The box the shape lies in, its own start and end where it has them.
        static geo::Box2d box(const Shape& shape) {
            return std::visit(
                [](const auto& s) -> geo::Box2d {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Box2d>) {
                        return s;
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                        return s.box;
                    } else if constexpr (std::is_same_v<S, geo::Line2d>) {
                        return {s.start, s.end};
                    } else if constexpr (std::is_same_v<S, geo::Circle2d>) {
                        return {s.center - Vector2d{s.radius, s.radius}, s.center + Vector2d{s.radius, s.radius}};
                    } else if constexpr (std::is_same_v<S, geo::Ellipse2d>) {
                        return ellipseBox(s);
                    } else if constexpr (std::is_same_v<S, geo::EllipseArc2d>) {
                        return ellipseArcBox(s);
                    } else if constexpr (std::is_same_v<S, geo::BRep2d>) {
                        const auto box = s.boundingBox();
                        return {box.min(), box.max()};
                    } else {
                        const auto box = s.boundingBox();
                        return {box.min(), box.max()};
                    }
                },
                shape);
        }

        /// The start and end the shape has: a line's, rectangle's, arc's or
        /// curve's; none for others.
        static std::optional<std::pair<Point2d, Point2d>> ends(const Shape& shape) {
            if (const auto* l = line(shape)) {
                return std::pair{l->start, l->end};
            }
            return std::visit(
                [](const auto& s) -> std::optional<std::pair<Point2d, Point2d>> {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Box2d>) {
                        return std::pair{s.start, s.end};
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                        return std::pair{s.box.start, s.box.end};
                    } else if constexpr (std::is_same_v<S, geo::Arc2d>) {
                        return std::pair{s.startPoint(), s.endPoint()};
                    } else if constexpr (std::is_same_v<S, geo::Bezier2d>) {
                        return std::pair{s.start, s.end};
                    } else {
                        return std::nullopt;
                    }
                },
                shape);
        }

        /// Moves the shape's start (or end) to `point`: a line's or curve's
        /// alone, a rectangle's corner, and an arc's, through its middle and
        /// other end.  Fails for an arc whose three points would be on a line.
        static Result<void> setEnd(Shape& shape, bool start, const Point2d& point) {
            if (auto* l = line(shape)) {
                (start ? l->start : l->end) = point;
                return {};
            }
            return std::visit(
                [&](auto& s) -> Result<void> {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Box2d>) {
                        (start ? s.start : s.end) = point;
                        return {};
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                        (start ? s.box.start : s.box.end) = point;
                        return {};
                    } else if constexpr (std::is_same_v<S, geo::Arc2d>) {
                        const auto made = detail::arcThrough(start ? point : s.startPoint(), s.midPoint(), start ? s.endPoint() : point);
                        if (!made) {
                            return failure("the arc's ends and middle would be on a line");
                        }
                        s = *made;
                        return {};
                    } else if constexpr (std::is_same_v<S, geo::Bezier2d>) {
                        (start ? s.start : s.end) = point;
                        return {};
                    } else {
                        return failure("the shape has no start or end");
                    }
                },
                shape);
        }

        /// The shape moved by `delta`.
        static void translate(Shape& shape, const Vector2d& delta) {
            const Matrix3x3d matrix = geo::RigidTransform(delta, Angled::degrees(0.0)).matrix();
            std::visit(
                [&](auto& s) {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Box2d>) {
                        s.start = s.start + delta;
                        s.end = s.end + delta;
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                        s.box.start = s.box.start + delta;
                        s.box.end = s.box.end + delta;
                    } else if constexpr (std::is_same_v<S, geo::Line2d>) {
                        s.start = s.start + delta;
                        s.end = s.end + delta;
                    } else if constexpr (std::is_same_v<S, geo::Bezier2d>) {
                        s.start = s.start + delta;
                        s.control1 = s.control1 + delta;
                        s.control2 = s.control2 + delta;
                        s.end = s.end + delta;
                    } else if constexpr (std::is_same_v<S, geo::BRep2d>) {
                        s = s.transformed(matrix);
                    } else {
                        s.center = s.center + delta;
                    }
                },
                shape);
        }

        /// The centre the shape is about: an arc's, circle's or ellipse's,
        /// else its box's.
        static Point2d centre(const Shape& shape) {
            return std::visit(
                [&](const auto& s) -> Point2d {
                    if constexpr (requires { s.center; }) {
                        return s.center;
                    } else {
                        const geo::Box2d b = box(shape);
                        return (b.start + b.end) * 0.5;
                    }
                },
                shape);
        }

        /// Maps each point that defines the shape by `f`: a line's ends, a
        /// rectangle's corners, a curve's ends and controls, and a polyline's
        /// or polygon's points.  False, changing nothing, for a circle, arc
        /// or ellipse (arc), and a polygon with edges of other kinds, which
        /// mapping their points would not keep what they are.
        template <class F>
        static bool mapPoints(Shape& shape, F f) {
            const auto curve = [&](geo::Bezier2d& c) {
                c.start = f(c.start);
                c.control1 = f(c.control1);
                c.control2 = f(c.control2);
                c.end = f(c.end);
            };
            return std::visit(
                [&](auto& s) -> bool {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Line2d>) {
                        s.start = f(s.start);
                        s.end = f(s.end);
                        return true;
                    } else if constexpr (std::is_same_v<S, geo::Box2d>) {
                        s.start = f(s.start);
                        s.end = f(s.end);
                        return true;
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                        s.box.start = f(s.box.start);
                        s.box.end = f(s.box.end);
                        return true;
                    } else if constexpr (std::is_same_v<S, geo::Bezier2d>) {
                        curve(s);
                        return true;
                    } else if constexpr (std::is_same_v<S, geo::BRep2d>) {
                        for (const auto& loop : s.loops) {
                            for (const auto& edge : loop.edges) {
                                if (!std::holds_alternative<geo::Line2d>(edge) && !std::holds_alternative<geo::Bezier2d>(edge)) {
                                    return false;
                                }
                            }
                        }
                        for (auto& loop : s.loops) {
                            for (auto& edge : loop.edges) {
                                if (auto* l = std::get_if<geo::Line2d>(&edge)) {
                                    l->start = f(l->start);
                                    l->end = f(l->end);
                                } else {
                                    curve(std::get<geo::Bezier2d>(edge));
                                }
                            }
                        }
                        return true;
                    } else {
                        return false;
                    }
                },
                shape);
        }

        /// The length along it of a line, arc or curve; none for others.
        static std::optional<double> length(const Shape& shape) {
            if (const auto* l = line(shape)) {
                return l->length();
            }
            if (const auto* arc = std::get_if<geo::Arc2d>(&shape)) {
                return arc->length();
            }
            if (const auto* curve = std::get_if<geo::Bezier2d>(&shape)) {
                return bezierLength(*curve);
            }
            return std::nullopt;
        }
    };
    /// @}


/// Adds the geometry of a graphic shape, the one `access` gives of an
/// item (an object with a `shape` of the variant `Shape`, placed by its
/// position): `@shape`, as `name` names it, `@startX`, `@startY`,
/// `@endX`, `@endY`, `@centreX`, `@centreY`, `@radius`, `@width`,
/// `@height`, `@cornerRadius`, `@length` and `@angle`, as
/// Schematic/ItemModification.hpp describes them.
template <class T, class C, class Access, class Name>
void addShapeGeometry(Properties<T, C>& out, Access access, Name name) {
    const auto read = [access](const T& item) -> const auto& { return access(item); };
    const auto write = [access](T& item) -> auto& { return access(item); };
    using Shape = std::remove_cvref_t<decltype(access(std::declval<T&>()).shape)>;
    using GraphicShapes = Shapes<Shape>;
    const auto shapeName = name;
    // The point `local`, in the shape's frame, on the page, and back.
    const auto onPage = [](const auto& shape, const Point2d& local) { return transformPoint(shape.position().matrix(), local); };
    const auto inFrame = [](const auto& shape, const Point2d& page) { return transformPoint(shape.position().inverseMatrix(), page); };
        out.push_back(fixed<T, C>("shape", textKind, [read, shapeName](const T& item, const C&) -> Result<Value> { return Value(shapeName(read(item).shape)); }));
        for (const bool start : {true, false}) {
            for (const bool x : {true, false}) {
                out.push_back(both<T, C>(
                    std::format("{}{}", start ? "start" : "end", x ? "X" : "Y"), optionalNumberKind,
                    [read, start, x, onPage](const T& item, const C&) -> Result<Value> {
                        const auto& shape = read(item);
                        const auto ends = GraphicShapes::ends(shape.shape);
                        if (!ends) {
                            return null();
                        }
                        const Point2d at = onPage(shape, start ? ends->first : ends->second);
                        return number(x ? at.x() : at.y());
                    },
                    [write, start, x, onPage, inFrame, shapeName](T& item, const Value& value, C&) -> Result<void> {
                        auto& shape = write(item);
                        const auto ends = GraphicShapes::ends(shape.shape);
                        if (!ends) {
                            return failure(std::format("a {} has no start or end", shapeName(shape.shape)));
                        }
                        Point2d at = onPage(shape, start ? ends->first : ends->second);
                        at = x ? Point2d{numberOf(value), at.y()} : Point2d{at.x(), numberOf(value)};
                        return GraphicShapes::setEnd(shape.shape, start, inFrame(shape, at));
                    }));
            }
        }
        for (const bool x : {true, false}) {
            out.push_back(both<T, C>(
                x ? "centreX" : "centreY", numberKind,
                [read, x, onPage](const T& item, const C&) -> Result<Value> {
                    const auto& shape = read(item);
                    const Point2d at = onPage(shape, GraphicShapes::centre(shape.shape));
                    return number(x ? at.x() : at.y());
                },
                [write, x, onPage, inFrame](T& item, const Value& value, C&) -> Result<void> {
                    auto& shape = write(item);
                    const Point2d was = onPage(shape, GraphicShapes::centre(shape.shape));
                    const Point2d now = x ? Point2d{numberOf(value), was.y()} : Point2d{was.x(), numberOf(value)};
                    GraphicShapes::translate(shape.shape, inFrame(shape, now) - inFrame(shape, was));
                    return {};
                }));
        }
        out.push_back(both<T, C>(
            "radius", optionalNumberKind,
            [read](const T& item, const C&) -> Result<Value> {
                const Shape& shape = read(item).shape;
                if (const auto* arc = std::get_if<geo::Arc2d>(&shape)) {
                    return number(arc->radius);
                }
                if (const auto* circle = std::get_if<geo::Circle2d>(&shape)) {
                    return number(circle->radius);
                }
                return null();
            },
            [write, shapeName](T& item, const Value& value, C&) -> Result<void> {
                Shape& shape = write(item).shape;
                if (numberOf(value) <= 0) {
                    return failure("@radius must be more than 0");
                }
                if (auto* arc = std::get_if<geo::Arc2d>(&shape)) {
                    arc->radius = numberOf(value);
                } else if (auto* circle = std::get_if<geo::Circle2d>(&shape)) {
                    circle->radius = numberOf(value);
                } else {
                    return failure(std::format("a {} has no radius", shapeName(shape)));
                }
                return {};
            }));
        for (const bool width : {true, false}) {
            out.push_back(both<T, C>(
                width ? "width" : "height", numberKind,
                [read, width](const T& item, const C&) -> Result<Value> {
                    const auto& shape = read(item);
                    const geo::Box2d box = placed(GraphicShapes::box(shape.shape), shape.position());
                    return number(std::abs(width ? box.end.x() - box.start.x() : box.end.y() - box.start.y()));
                },
                [write, width, onPage, inFrame, shapeName](T& item, const Value& value, C&) -> Result<void> {
                    auto& shape = write(item);
                    const std::string_view what = width ? "width" : "height";
                    const double v = numberOf(value);
                    if (v < 0) {
                        return failure(std::format("@{} cannot be negative", what));
                    }
                    // On the page: the box's least corner stays, and the shape
                    // is stretched (or shrunk) along the one axis from it.
                    const geo::Box2d box = placed(GraphicShapes::box(shape.shape), shape.position());
                    const Point2d least{std::min(box.start.x(), box.end.x()), std::min(box.start.y(), box.end.y())};
                    const double from = width ? least.x() : least.y();
                    const double extent = std::abs(width ? box.end.x() - box.start.x() : box.end.y() - box.start.y());
                    const auto along = [width](const Point2d& p, double a) { return width ? Point2d{a, p.y()} : Point2d{p.x(), a}; };
                    const auto on = [width](const Point2d& p) { return width ? p.x() : p.y(); };
                    if (auto* circle = std::get_if<geo::Circle2d>(&shape.shape)) {
                        if (v == 0) {
                            return failure("a circle's size must be more than 0");
                        }
                        circle->radius = v / 2;
                        circle->center = inFrame(shape, least + Vector2d{v / 2, v / 2});
                        return {};
                    }
                    if constexpr (IsAlternative<geo::Ellipse2d, Shape>::value) {
                        if (auto* ellipse = std::get_if<geo::Ellipse2d>(&shape.shape)) {
                            const double turn = std::fmod(std::abs(ellipse->rotation.degrees() + shape.position().angle.degrees()), 180.0);
                            const bool level = std::abs(turn) < 1e-9 || std::abs(turn - 180.0) < 1e-9;
                            const bool upright = std::abs(turn - 90.0) < 1e-9;
                            if (!level && !upright) {
                                return failure(std::format("a turned ellipse's {} cannot be set on its own: it would no longer be an ellipse", what));
                            }
                            if (v == 0) {
                                return failure("an ellipse's size must be more than 0");
                            }
                            const Point2d centre = onPage(shape, ellipse->center);
                            ((width == level) ? ellipse->radii[0] : ellipse->radii[1]) = v / 2;
                            ellipse->center = inFrame(shape, along(centre, from + v / 2));
                            return {};
                        }
                    }
                    const bool stretchable = std::holds_alternative<geo::BRep2d>(shape.shape) || GraphicShapes::isRectangle(shape.shape) ||
                                             (GraphicShapes::ends(shape.shape).has_value() && !GraphicShapes::isArc(shape.shape));
                    if (!stretchable) {
                        return failure(std::format("a {}'s {} cannot be set on its own: stretched along one axis, it would no longer be one{}", shapeName(shape.shape),
                                                   what, GraphicShapes::isArc(shape.shape) ? " (set @radius)" : ""));
                    }
                    if (extent == 0) {
                        // Nothing to stretch: a line or rectangle flat on this
                        // axis has its end moved, from its start.
                        if (GraphicShapes::line(shape.shape) == nullptr && !GraphicShapes::isRectangle(shape.shape)) {
                            return failure(std::format("its {} is 0, so there is nothing to stretch", what));
                        }
                        const auto ends = *GraphicShapes::ends(shape.shape);
                        const Point2d start = onPage(shape, ends.first);
                        return GraphicShapes::setEnd(shape.shape, false, inFrame(shape, along(onPage(shape, ends.second), on(start) + v)));
                    }
                    const double factor = v / extent;
                    const bool mapped = GraphicShapes::mapPoints(shape.shape, [&](const Point2d& p) {
                        const Point2d page = onPage(shape, p);
                        return inFrame(shape, along(page, from + (on(page) - from) * factor));
                    });
                    if (!mapped) {
                        return failure(std::format("a {} with curved edges cannot be stretched along one axis", shapeName(shape.shape)));
                    }
                    return {};
                }));
        }
        out.push_back(both<T, C>(
            "cornerRadius", optionalNumberKind,
            [read](const T& item, const C&) -> Result<Value> {
                const Shape& shape = read(item).shape;
                if (std::holds_alternative<geo::Box2d>(shape)) {
                    return number(0.0);
                }
                if (const auto* round = std::get_if<geo::RoundBox2d>(&shape)) {
                    return number(round->radius);
                }
                return null();
            },
            [write, shapeName](T& item, const Value& value, C&) -> Result<void> {
                Shape& shape = write(item).shape;
                if (!GraphicShapes::isRectangle(shape)) {
                    return failure(std::format("a {} has no corners", shapeName(shape)));
                }
                const double v = numberOf(value);
                if (v < 0) {
                    return failure("@cornerRadius cannot be negative");
                }
                const geo::Box2d box = std::holds_alternative<geo::Box2d>(shape) ? std::get<geo::Box2d>(shape) : std::get<geo::RoundBox2d>(shape).box;
                shape = v == 0 ? Shape(box) : Shape(geo::RoundBox2d{box, v});
                return {};
            }));
        out.push_back(both<T, C>(
            "length", optionalNumberKind,
            [read](const T& item, const C&) -> Result<Value> {
                const auto length = GraphicShapes::length(read(item).shape);
                return length ? number(*length) : null();
            },
            [write, shapeName](T& item, const Value& value, C&) -> Result<void> {
                Shape& shape = write(item).shape;
                const double v = numberOf(value);
                if (v < 0) {
                    return failure("@length cannot be negative");
                }
                if (auto* line = GraphicShapes::line(shape)) {
                    // Along its direction, from its start.
                    const Vector2d direction = line->direction();
                    if (direction.magnitude() == 0) {
                        return failure("the line has no direction to lengthen it along");
                    }
                    line->end = line->start + direction * (v / direction.magnitude());
                    return {};
                }
                if (auto* arc = std::get_if<geo::Arc2d>(&shape)) {
                    // Swept further, or less far, the same way round from its
                    // start, about its centre.
                    if (arc->radius <= 0) {
                        return failure("the arc has no radius to sweep it along");
                    }
                    const double turn = v / arc->radius * 180.0 / std::numbers::pi;
                    arc->sweep = Angled::degrees(arc->sweep.degrees() < 0 ? -turn : turn);
                    return {};
                }
                if (auto* curve = std::get_if<geo::Bezier2d>(&shape)) {
                    // Scaled evenly about its start.
                    const double was = bezierLength(*curve);
                    if (was == 0) {
                        return failure("the curve has no length to scale");
                    }
                    const Point2d start = curve->start;
                    GraphicShapes::mapPoints(shape, [&](const Point2d& p) { return start + (p - start) * (v / was); });
                    return {};
                }
                return failure(std::format("a {} has no length", shapeName(shape)));
            }));
        out.push_back(both<T, C>(
            "angle", optionalNumberKind,
            [read](const T& item, const C&) -> Result<Value> {
                const auto* arc = std::get_if<geo::Arc2d>(&read(item).shape);
                return arc != nullptr ? number(arc->sweep.degrees()) : null();
            },
            [write, shapeName](T& item, const Value& value, C&) -> Result<void> {
                auto* arc = std::get_if<geo::Arc2d>(&write(item).shape);
                if (arc == nullptr) {
                    return failure(std::format("a {} has no angle", shapeName(write(item).shape)));
                }
                arc->sweep = Angled::degrees(numberOf(value));
                return {};
            }));
    }

}  // namespace qicad::detail::itemAttributes
