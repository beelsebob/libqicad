/// @file
/// The fields of placed symbols, labels and sheets, items of their own to the
/// expressions of Schematic/ItemModification.hpp: their attributes and
/// languages, and changing them as Schematic::modifyItems() does.
///
/// None of this is in the format documents: the attribute names and the
/// conventions are the library's own (see `docs/modify-items-design.md`).

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Detail/ItemAttributes.hpp"
#include "Detail/SchematicItemModification.hpp"
#include "QiCad/Schematic/ItemModification.hpp"

namespace qicad::schematic {

    namespace {

        using namespace detail::itemAttributes;

        /// What the attributes of a field are read in.
        struct Context {
            const FieldUse* use = nullptr;
        };

        using Table = Properties<Property, Context>;

        /// Sets an optional flag, leaving it unset when it is to be false and was.
        void setFlag(std::optional<bool>& flag, bool value) {
            if (value || flag) {
                flag = value;
            }
        }

        Table fieldTable() {
            Table out;
            out.push_back(fixed<Property, Context>("name", textKind, [](const Property& property, const Context&) -> Result<Value> { return Value(property.name); }));
            // Hidden by its own `hide`, or the one in its effects; a private
            // field is never drawn.
            out.push_back(both<Property, Context>(
                "hidden", flagKind,
                [](const Property& property, const Context&) -> Result<Value> {
                    return Value(property.isPrivate || property.hide.value_or(false) || property.text.hidden.value_or(false));
                },
                [](Property& property, const Value& value, Context&) -> Result<void> {
                    if (property.isPrivate && !flagOf(value)) {
                        return failure("a private field is never drawn");
                    }
                    setFlag(property.hide, flagOf(value));
                    if (!flagOf(value)) {
                        property.text.hidden.reset();
                    }
                    return {};
                }));
            out.push_back(both<Property, Context>(
                "showName", flagKind, [](const Property& property, const Context&) -> Result<Value> { return Value(property.showName.value_or(false)); },
                [](Property& property, const Value& value, Context&) -> Result<void> {
                    setFlag(property.showName, flagOf(value));
                    return {};
                }));
            for (const bool x : {true, false}) {
                out.push_back(both<Property, Context>(
                    x ? "positionX" : "positionY", numberKind,
                    [x](const Property& property, const Context&) -> Result<Value> {
                        const Point2d& at = property.position.position;
                        return number(x ? at.x() : at.y());
                    },
                    [x](Property& property, const Value& value, Context&) -> Result<void> {
                        Point2d& at = property.position.position;
                        at = x ? Point2d{numberOf(value), at.y()} : Point2d{at.x(), numberOf(value)};
                        return {};
                    }));
            }
            out.push_back(both<Property, Context>(
                "orientation", numberKind, [](const Property& property, const Context&) -> Result<Value> { return number(property.position.angle.degrees()); },
                [](Property& property, const Value& value, Context&) -> Result<void> {
                    property.position.angle = Angled::degrees(numberOf(value));
                    return {};
                }));
            addText<Property, Context>(out, [](auto& property) -> auto& { return property.text; }, TextOptions{true, false, false});
            // Its text is its owner's field, as the owner reads it as stored
            // (a symbol's reference is that of the use).
            auto* text = const_cast<detail::itemAttributes::Property<schematic::Property, Context>*>(find(out, "text"));
            text->get = [](const schematic::Property& property, const Context& context) -> Result<Value> {
                const modification::Subject* owner = context.use->owner;
                return Value(owner != nullptr ? owner->field(property.name, true) : property.text.text);
            };
            return out;
        }

        const Table& table() {
            static const Table out = fieldTable();
            return out;
        }

        const modification::Language& ownerLanguage(ItemType owner) {
            return itemLanguage(owner);
        }

        modification::Language languageFor(std::string subject, const modification::Language& (*owner)()) {
            modification::Language out = languageOf(std::move(subject), table(), false);
            out.objects.push_back({"owner", owner});
            return out;
        }

    }  // namespace

    std::optional<std::string_view> fieldTypeName(ItemType owner) {
        switch (owner) {
            case ItemType::SymbolInstance:
                return "SymbolField";
            case ItemType::Text:
                return "LabelField";
            case ItemType::Sheet:
                return "SheetField";
            default:
                return std::nullopt;
        }
    }

    const modification::Language& fieldLanguage(ItemType owner) {
        static const modification::Language symbol =
            languageFor("symbol field", []() -> const modification::Language& { return ownerLanguage(ItemType::SymbolInstance); });
        static const modification::Language label =
            languageFor("label field", []() -> const modification::Language& { return ownerLanguage(ItemType::Text); });
        static const modification::Language sheet =
            languageFor("sheet field", []() -> const modification::Language& { return ownerLanguage(ItemType::Sheet); });
        return owner == ItemType::SymbolInstance ? symbol : owner == ItemType::Text ? label : sheet;
    }

    std::string FieldUse::field(std::string_view, bool) const {
        return {};
    }

    Result<modification::Value> FieldUse::attribute(std::string_view attribute) const {
        if (attribute == "type") {
            return Value(std::string(*fieldTypeName(ownerType)));
        }
        const auto* entry = find(table(), attribute);
        if (entry == nullptr) {
            return null();
        }
        return entry->get(*property, Context{this});
    }

    const modification::Subject* FieldUse::object(std::string_view name) const {
        return name == "owner" ? owner : nullptr;
    }

    const modification::Language* FieldUse::language() const {
        return &fieldLanguage(ownerType);
    }

}  // namespace qicad::schematic

namespace qicad::detail {

    using namespace qicad::schematic;

    Result<void> changeField(const FieldUse& use, schematic::Property& property, const modification::Assignments& made) {
        using detail::itemAttributes::failure;
        if (!made.fields.empty()) {
            return failure(std::format("setting {}: it has no fields (its owner's are @owner's)", made.fields.front().field));
        }
        Context context{&use};
        for (const auto& [attribute, value] : made.attributes) {
            const auto* entry = itemAttributes::find(table(), attribute);
            if (entry == nullptr || !entry->set) {
                return failure(std::format("setting @{}: it cannot be set", attribute));
            }
            if (auto set = entry->set(property, value, context); !set) {
                return std::unexpected(Error{set.error().code, std::format("setting @{}: {}", attribute, set.error().message)});
            }
        }
        return {};
    }

    void fieldChanges(const FieldUse& before, const FieldUse& after,
                      const std::function<void(const std::string&, std::optional<std::string>, std::optional<std::string>)>& note) {
        const auto shown = [](const Result<modification::Value>& value) -> std::optional<std::string> {
            if (!value || std::holds_alternative<modification::NullValue>(*value)) {
                return std::nullopt;
            }
            return modification::textOf(*value);
        };
        for (const auto& entry : table()) {
            auto was = shown(before.attribute(entry.name));
            auto is = shown(after.attribute(entry.name));
            if (was != is) {
                note("@" + entry.name, std::move(was), std::move(is));
            }
        }
    }

}  // namespace qicad::detail
