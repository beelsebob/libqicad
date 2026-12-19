/// @file
/// The fields and text of placed footprints, items of their own to the
/// expressions of Board/ItemModification.hpp: their attributes and languages,
/// and changing them as Board::modifyItems() does.
///
/// None of this is in the format documents: the attribute names and the
/// conventions are the library's own (see `docs/modify-items-design.md`).

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Detail/BoardItemModification.hpp"
#include "Detail/ItemAttributes.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintModification.hpp"
#include "QiCad/Board/ItemModification.hpp"

namespace qicad::board {

    namespace {

        using namespace detail::itemAttributes;

        /// What the attributes of a footprint's item are read in.
        struct Context {
            const FootprintChildUse* use = nullptr;
        };

        using Table = Properties<FootprintItem, Context>;

        const TextAttributes& attributesOf(const FootprintItem& child) {
            if (const auto* property = std::get_if<FootprintProperty>(&child)) {
                return property->attributes;
            }
            return std::get<FootprintText>(child).attributes;
        }

        TextAttributes& attributesOf(FootprintItem& child) {
            if (auto* property = std::get_if<FootprintProperty>(&child)) {
                return property->attributes;
            }
            return std::get<FootprintText>(child).attributes;
        }

        const geo::RigidTransform& positionOf(const FootprintItem& child) {
            if (const auto* property = std::get_if<FootprintProperty>(&child)) {
                return property->position;
            }
            return std::get<FootprintText>(child).position;
        }

        geo::RigidTransform& positionOf(FootprintItem& child) {
            if (auto* property = std::get_if<FootprintProperty>(&child)) {
                return property->position;
            }
            return std::get<FootprintText>(child).position;
        }

        /// A field's name: its property's, or its text's role's.
        std::string fieldNameOf(const FootprintItem& child) {
            if (const auto* property = std::get_if<FootprintProperty>(&child)) {
                return property->name;
            }
            return std::get<FootprintText>(child).role == TextRole::Reference ? "Reference" : "Value";
        }

        /// Sets an optional flag, leaving it unset when it is to be false and was.
        void setFlag(std::optional<bool>& flag, bool value) {
            if (value || flag) {
                flag = value;
            }
        }

        Table childTable(bool field) {
            Table out;
            if (field) {
                out.push_back(
                    fixed<FootprintItem, Context>("name", textKind, [](const FootprintItem& child, const Context&) -> Result<Value> { return Value(fieldNameOf(child)); }));
            }
            out.push_back(fixed<FootprintItem, Context>("uuid", textKind, [](const FootprintItem& child, const Context&) -> Result<Value> {
                const auto& uuid = attributesOf(child).uuid;
                return Value(uuid ? uuid->str() : std::string());
            }));
            out.push_back(both<FootprintItem, Context>(
                "locked", flagKind, [](const FootprintItem& child, const Context&) -> Result<Value> { return Value(attributesOf(child).locked.value_or(false)); },
                [](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                    setFlag(attributesOf(child).locked, flagOf(value));
                    return {};
                }));
            out.push_back(both<FootprintItem, Context>(
                "hidden", flagKind,
                [](const FootprintItem& child, const Context&) -> Result<Value> { return Value(attributesOf(child).text.hidden.value_or(false)); },
                [](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                    setFlag(attributesOf(child).text.hidden, flagOf(value));
                    return {};
                }));
            out.push_back(both<FootprintItem, Context>(
                "layer", optionalTextKind, [](const FootprintItem& child, const Context&) -> Result<Value> { return optionalText(attributesOf(child).layer); },
                [](FootprintItem& child, const Value& value, Context& context) -> Result<void> {
                    if (isNull(value)) {
                        return failure("@layer cannot be null");
                    }
                    const std::string& name = textValue(value);
                    if (const Board* board = context.use->board; board != nullptr && !board->layers().empty() &&
                                                                 std::ranges::find(board->layers(), name, &LayerDefinition::name) == board->layers().end()) {
                        return failure(std::format("@layer: the board has no layer {}", name));
                    }
                    attributesOf(child).layer = name;
                    return {};
                }));
            for (const bool x : {true, false}) {
                out.push_back(both<FootprintItem, Context>(
                    x ? "positionX" : "positionY", numberKind,
                    [x](const FootprintItem& child, const Context&) -> Result<Value> {
                        const Point2d& at = positionOf(child).position;
                        return number(x ? at.x() : at.y());
                    },
                    [x](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                        Point2d& at = positionOf(child).position;
                        at = x ? Point2d{numberOf(value), at.y()} : Point2d{at.x(), numberOf(value)};
                        return {};
                    }));
            }
            out.push_back(both<FootprintItem, Context>(
                "orientation", numberKind, [](const FootprintItem& child, const Context&) -> Result<Value> { return number(positionOf(child).angle.degrees()); },
                [](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                    positionOf(child).angle = Angled::degrees(numberOf(value));
                    return {};
                }));
            addText<FootprintItem, Context>(out, [](auto& child) -> auto& { return attributesOf(child).text; }, TextOptions{false, false, !field});
            out.push_back(both<FootprintItem, Context>(
                "mirrored", flagKind,
                [](const FootprintItem& child, const Context&) -> Result<Value> {
                    return Value(attributesOf(child).text.justification.value_or(Justification{}).mirror);
                },
                [](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                    Text& text = attributesOf(child).text;
                    Justification justification = text.justification.value_or(Justification{});
                    justification.mirror = flagOf(value);
                    text.justification = justification;
                    return {};
                }));
            out.push_back(both<FootprintItem, Context>(
                "knockout", flagKind, [](const FootprintItem& child, const Context&) -> Result<Value> { return Value(attributesOf(child).knockout); },
                [](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                    attributesOf(child).knockout = flagOf(value);
                    return {};
                }));
            out.push_back(both<FootprintItem, Context>(
                "keepUpright", flagKind,
                [](const FootprintItem& child, const Context&) -> Result<Value> { return Value(!attributesOf(child).unlocked.value_or(false)); },
                [](FootprintItem& child, const Value& value, Context&) -> Result<void> {
                    setFlag(attributesOf(child).unlocked, !flagOf(value));
                    return {};
                }));
            return out;
        }

        /// A kind of item: its attributes, and its language.
        struct Kind {
            Table table;
            modification::Language language;
        };

        const Kind& fieldKind() {
            static const Kind kind = [] {
                Kind out{childTable(true), {}};
                out.language = languageOf("footprint field", out.table, false);
                out.language.objects.push_back({"owner", &footprintLanguage});
                return out;
            }();
            return kind;
        }

        const Kind& textKindOf() {
            static const Kind kind = [] {
                Kind out{childTable(false), {}};
                out.language = languageOf("footprint text", out.table, false);
                out.language.objects.push_back({"owner", &footprintLanguage});
                return out;
            }();
            return kind;
        }

        const Kind& kindOf(const FootprintItem& child) {
            if (const auto* text = std::get_if<FootprintText>(&child); text != nullptr && text->role == TextRole::User) {
                return textKindOf();
            }
            return fieldKind();
        }

    }  // namespace

    std::optional<std::string_view> footprintChildTypeName(const FootprintItem& child) {
        if (const auto* property = std::get_if<FootprintProperty>(&child)) {
            return property->drawn() ? std::optional<std::string_view>("FootprintField") : std::nullopt;
        }
        if (const auto* text = std::get_if<FootprintText>(&child)) {
            return text->role == TextRole::User ? "FootprintText" : "FootprintField";
        }
        return std::nullopt;
    }

    const modification::Language& fieldLanguage() {
        return fieldKind().language;
    }

    const modification::Language& footprintTextLanguage() {
        return textKindOf().language;
    }

    const TextAttributes& attributesOfChild(const FootprintItem& child) {
        return attributesOf(child);
    }

    const FootprintItem& FootprintChildUse::item() const {
        return footprint->footprint.items[child];
    }

    std::string FootprintChildUse::field(std::string_view, bool) const {
        return {};
    }

    Result<modification::Value> FootprintChildUse::attribute(std::string_view attribute) const {
        if (attribute == "type") {
            return Value(std::string(*footprintChildTypeName(item())));
        }
        const auto* property = find(kindOf(item()).table, attribute);
        if (property == nullptr) {
            return null();
        }
        return property->get(item(), Context{this});
    }

    const modification::Subject* FootprintChildUse::object(std::string_view name) const {
        return name == "owner" ? owner : nullptr;
    }

    const modification::Language* FootprintChildUse::language() const {
        return &kindOf(item()).language;
    }

}  // namespace qicad::board

namespace qicad::detail {

    using namespace qicad::board;
    using board::find;

    Result<void> changeFootprintChild(const FootprintChildUse& use, FootprintItem& child, const modification::Assignments& made) {
        using detail::itemAttributes::failure;
        if (!made.fields.empty()) {
            return failure(std::format("setting {}: it has no fields (its footprint's are @owner's)", made.fields.front().field));
        }
        const auto& table = kindOf(use.item()).table;
        Context context{&use};
        for (const auto& [attribute, value] : made.attributes) {
            const auto* property = find(table, attribute);
            if (property == nullptr || !property->set) {
                return failure(std::format("setting @{}: it cannot be set", attribute));
            }
            if (auto set = property->set(child, value, context); !set) {
                return std::unexpected(Error{set.error().code, std::format("setting @{}: {}", attribute, set.error().message)});
            }
        }
        return {};
    }

    void footprintChildChanges(const FootprintChildUse& before, const FootprintChildUse& after,
                               const std::function<void(const std::string&, std::optional<std::string>, std::optional<std::string>)>& note) {
        const auto shown = [](const Result<modification::Value>& value) -> std::optional<std::string> {
            if (!value || std::holds_alternative<modification::NullValue>(*value)) {
                return std::nullopt;
            }
            return modification::textOf(*value);
        };
        for (const auto& property : kindOf(before.item()).table) {
            auto was = shown(before.attribute(property.name));
            auto is = shown(after.attribute(property.name));
            if (was != is) {
                note("@" + property.name, std::move(was), std::move(is));
            }
        }
    }

    std::string footprintChildName(const FootprintItem& child) {
        if (const auto* text = std::get_if<FootprintText>(&child); text != nullptr && text->role == TextRole::User) {
            return text->attributes.text.text;
        }
        return fieldNameOf(child);
    }

}  // namespace qicad::detail
