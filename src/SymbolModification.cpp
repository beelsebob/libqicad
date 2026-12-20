/// @file
/// Choosing placed symbols by their fields, and changing those fields: the
/// expressions and transforms of Schematic/SymbolModification.hpp,
/// their text forms, and the Schematic members that use them.
///
/// None of this is in the format documents: it is the library's own, and so
/// are its conventions (missing fields read as empty, new fields hidden at the
/// symbol's position, a use's reference read and recorded as annotation does,
/// numbers as below).
#include "QiCad/Schematic/SymbolModification.hpp"

#include "QiCad/Schematic/Connectivity.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/ProjectSheets.hpp"
#include "Detail/SchematicJobs.hpp"
#include "Detail/SchematicItemModification.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibraries.hpp"

namespace qicad {

    namespace schematic {

        namespace {

            // --- fields ------------------------------------------------------------

            /// The text of `symbol`'s first property named `name`, or the empty
            /// string; a view into the symbol.
            std::string_view fieldText(const SymbolInstanceItem& symbol, std::string_view name) {
                const auto found = std::ranges::find(symbol.properties, name, &Property::name);
                return found == symbol.properties.end() ? std::string_view() : std::string_view(found->text.text);
            }

            /// The text of `symbol`'s first property named `name`; none without one.
            std::optional<std::string> propertyText(const SymbolInstanceItem& symbol, std::string_view name) {
                const auto found = std::ranges::find(symbol.properties, name, &Property::name);
                return found == symbol.properties.end() ? std::nullopt : std::optional(found->text.text);
            }

            /// The default font size of a new field, in millimetres (our convention).
            constexpr double newFieldSize = 1.27;

            /// Sets the text of `symbol`'s first property named `name`, which is
            /// not empty, to `value`, adding the property as FieldTransform says
            /// when there is none.
            void setProperty(SymbolInstanceItem& symbol, const std::string& name, std::string value) {
                const auto found = std::ranges::find(symbol.properties, name, &Property::name);
                if (found != symbol.properties.end()) {
                    found->text.text = std::move(value);
                    return;
                }
                Property field;
                field.name = name;
                field.position = geo::RigidTransform(symbol.position().position);
                field.text.text = std::move(value);
                field.text.font.height = newFieldSize;
                field.text.font.width = newFieldSize;
                field.hide = true;
                symbol.properties.push_back(std::move(field));
            }

            /// Sets the reference of `use`'s symbol, `symbol`, as transformed() says.
            Result<void> setReference(SymbolInstanceItem& symbol, const SymbolUse& use, const std::string& value) {
                std::size_t uses = 0;
                bool recorded = false;
                for (auto& project : symbol.instances) {
                    for (auto& instance : project.paths) {
                        if (use.sheetPath.empty() || instance.path == use.sheetPath) {
                            instance.reference = value;
                            recorded = true;
                        }
                        uses += use.sheetPath.empty() || instance.path != use.sheetPath ? 1U : 0U;
                    }
                }
                if (use.sheetPath.empty()) {
                    if (uses > 1) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("the symbol records {} uses of its sheet, which should each have their own reference, so give the use", uses)});
                    }
                    setProperty(symbol, "Reference", value);
                    return {};
                }
                if (uses == 0) {
                    setProperty(symbol, "Reference", value);
                } else if (!recorded) {
                    // Its other uses are recorded, so this one is too.
                    auto own = std::ranges::find(symbol.instances, use.project, &InstanceProject<SymbolSheetInstance>::name);
                    if (own == symbol.instances.end()) {
                        own = symbol.instances.insert(symbol.instances.end(), InstanceProject<SymbolSheetInstance>{.name = use.project});
                    }
                    own->paths.push_back(SymbolSheetInstance{.path = use.sheetPath, .reference = value});
                }
                return {};
            }

            /// How a symbol is named in an error: by `reference`, else its UUID.
            std::string named(const SymbolInstanceItem& symbol, std::string_view reference) {
                if (!reference.empty()) {
                    return std::string(reference);
                }
                return symbol.uuid() ? "the symbol " + symbol.uuid()->str() : std::string("a symbol without a reference or UUID");
            }

            // --- attributes --------------------------------------------------------

            /// An attribute and its name.
            struct AttributeEntry {
                std::string_view name;
                SymbolAttribute attribute;
            };

            /// The function `connectedNets` on `use`.
            Result<SymbolValue> connectedNets(const SymbolUse& use) {
                if (use.connectivity == nullptr) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument, "connectedNets has no nets to read: the symbol's use was given no connectivity (SymbolUse::connectivity)"});
                }
                const SheetConnections* sheet = use.connectivity->sheet(use.sheetPath);
                if (sheet == nullptr) {
                    return std::unexpected(Error{
                        ErrorCode::InvalidArgument, std::format("connectedNets has no nets to read: the connectivity given has no sheet '{}'", use.sheetPath)});
                }
                // Each net once, in the order of the pins, its unit's own as it is
                // placed.
                SymbolArray out;
                std::set<std::size_t> seen;
                for (auto at = sheet->symbolPins.lower_bound({use.item, 0}); at != sheet->symbolPins.end() && at->first.first == use.item; ++at) {
                    const std::string& name = use.connectivity->nets[at->second].name;
                    if (!name.empty() && seen.insert(at->second).second) {
                        out.elements.emplace_back(name);
                    }
                }
                return out;
            }

            constexpr AttributeEntry attributeTable[] = {
                {"symbol", {SymbolValueType::Text, true}},
                {"library", {SymbolValueType::Text, true}},
                {"name", {SymbolValueType::Text, true}},
                {"sheetPath", {SymbolValueType::Text, false}},
                {"unit", {SymbolValueType::Number, true}},
                {"bodyStyle", {SymbolValueType::Number, true}},
                {"showsPinNumbers", {SymbolValueType::Boolean, true}},
                {"showsPinNames", {SymbolValueType::Boolean, true}},
                {"pinNamePositionOffset", {SymbolValueType::Number, true}},
                {"positionX", {SymbolValueType::Number, true}},
                {"positionY", {SymbolValueType::Number, true}},
                {"orientation", {SymbolValueType::Number, true}},
                {"mirrorX", {SymbolValueType::Boolean, true}},
                {"mirrorY", {SymbolValueType::Boolean, true}},
                {"excludeFromSimulation", {SymbolValueType::Boolean, true}},
                {"excludeFromBoM", {SymbolValueType::Boolean, true}},
                {"excludeFromBoard", {SymbolValueType::Boolean, true}},
                {"excludeFromPositionFiles", {SymbolValueType::Boolean, true}},
                {"doNotPopulate", {SymbolValueType::Boolean, true}},
            };

            /// Whether setting `attribute` replaces the symbol.
            bool replaces(std::string_view attribute) {
                return attribute == "symbol" || attribute == "library" || attribute == "name";
            }

            /// Whether `attribute` may be set to null: those the definition
            /// gives.
            bool nullable(std::string_view attribute) {
                return attribute.starts_with("exclude") || attribute == "showsPinNumbers" || attribute == "showsPinNames" ||
                       attribute == "pinNamePositionOffset";
            }

            /// Whether `attribute` is of the symbol's definition.
            bool ofDefinition(std::string_view attribute) {
                return attribute == "showsPinNumbers" || attribute == "showsPinNames" || attribute == "pinNamePositionOffset";
            }

            /// The pin-name offset of a definition that gives none, in
            /// millimetres (our convention).
            constexpr double defaultPinNameOffset = 0.508;

            /// The unit `symbol` shows on the use whose instance path is
            /// `sheetPath`: the one recorded for it, else its own, else 1.
            std::int64_t unitOn(const SymbolInstanceItem& symbol, std::string_view sheetPath) {
                for (const auto& project : symbol.instances) {
                    for (const auto& instance : project.paths) {
                        if (instance.path == sheetPath && instance.unit) {
                            return *instance.unit;
                        }
                    }
                }
                return symbol.unit.value_or(1);
            }

            /// `degrees` turned into [0, 360).
            double normalisedDegrees(double degrees) {
                double out = std::fmod(degrees, 360.0);
                if (out < 0.0) {
                    out += 360.0;
                }
                return out == 360.0 ? 0.0 : out;
            }

            /// The value of attribute `attribute`, which exists, on `use`.
            Result<SymbolValue> attributeValue(const SymbolUse& use, std::string_view attribute) {
                const SymbolInstanceItem& symbol = *use.symbol;
                const auto split = [&symbol] { return symbolLibraries::splitLibraryId(symbol.libraryId); };
                if (attribute == "type") {
                    return std::string("SymbolInstance");
                }
                if (attribute == "symbol") {
                    return symbol.libraryId;
                }
                if (attribute == "library") {
                    return split().nickname;
                }
                if (attribute == "name") {
                    return split().item;
                }
                if (attribute == "sheetPath") {
                    return use.sheetPath;
                }
                if (attribute == "unit") {
                    return Number{static_cast<double>(unitOn(symbol, use.sheetPath)), 0};
                }
                if (attribute == "bodyStyle") {
                    return Number{static_cast<double>(symbol.bodyStyle.value_or(1)), 0};
                }
                if (attribute == "positionX") {
                    return Number::of(symbol.position().position.x());
                }
                if (attribute == "positionY") {
                    return Number::of(symbol.position().position.y());
                }
                if (attribute == "orientation") {
                    return Number::of(normalisedDegrees(symbol.position().angle.degrees()));
                }
                const Mirror mirror = symbol.mirror.value_or(Mirror{});
                if (attribute == "mirrorX") {
                    return mirror.x;
                }
                if (attribute == "mirrorY") {
                    return mirror.y;
                }
                if (attribute == "excludeFromSimulation") {
                    return symbol.excludeFromSimulation;
                }
                if (attribute == "excludeFromBoM") {
                    return !symbol.inBom;
                }
                if (attribute == "excludeFromBoard") {
                    return !symbol.onBoard;
                }
                if (attribute == "excludeFromPositionFiles") {
                    return !symbol.inPositionFiles;
                }
                if (attribute == "doNotPopulate") {
                    return symbol.doNotPopulate;
                }
                if (use.definition == nullptr) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidArgument, std::format("@{} is of the symbol's definition, and it has none", attribute)});
                }
                const Symbol& definition = *use.definition;
                if (attribute == "showsPinNumbers") {
                    return !(definition.pinNumbers() && definition.pinNumbers()->hide.value_or(false));
                }
                if (attribute == "showsPinNames") {
                    return !(definition.pinNames() && definition.pinNames()->hide.value_or(false));
                }
                const auto offset = definition.pinNames() ? definition.pinNames()->offset : std::nullopt;
                return Number::of(offset.value_or(defaultPinNameOffset));
            }

            // --- applying assignments ------------------------------------------------

            /// `symbol`'s mirror, in page axes about its anchor.
            Matrix3x3d mirrorAbout(const SymbolInstanceItem& symbol) {
                const Mirror mirror = symbol.mirror.value_or(Mirror{});
                return geo::aboutPoint(geo::scaleMatrix(Vector2d(mirror.y ? -1.0 : 1.0, mirror.x ? -1.0 : 1.0)), symbol.position().position);
            }

            /// Page coordinates relative to `symbol` unplaced to where it puts
            /// them: its rotation, then its mirror, as the format orders them.
            Matrix3x3d pagePlacement(const SymbolInstanceItem& symbol) {
                return mirrorAbout(symbol) * symbol.position().matrix();
            }

            /// The inverse of pagePlacement() (a mirror is its own).
            Matrix3x3d pagePlacementInverse(const SymbolInstanceItem& symbol) {
                return symbol.position().inverseMatrix() * mirrorAbout(symbol);
            }

            /// Library coordinates (y up) to page coordinates, as `symbol` is
            /// placed: the rotation, then the mirror in page axes about the
            /// anchor, then the move to its position.
            Matrix3x3d libraryToPage(const SymbolInstanceItem& symbol) {
                return pagePlacement(symbol) * geo::scaleMatrix(Vector2d(1.0, -1.0));
            }

            /// The definition's field `name`, placed as `symbol` is; none when
            /// it has none.
            std::optional<Property> placedField(const Symbol& definition, const SymbolInstanceItem& symbol, std::string_view name) {
                for (const auto& item : definition.items()) {
                    const auto* property = qicad::getIf<Property>(&item);
                    if (property != nullptr && property->name == name) {
                        Property out = *property;
                        out.position.position = transformPoint(libraryToPage(symbol), out.position.position);
                        return out;
                    }
                }
                return std::nullopt;
            }

            /// Whether `stored`, a body's unit or style, is selected by `wanted`.
            bool selects(std::int64_t stored, std::int64_t wanted) {
                return stored == 0 || wanted == 0 || stored == wanted;
            }

            /// Whether `definition` has artwork of unit `unit` (or common
            /// artwork alone, for unit 1), and of body style `style`.
            bool hasUnit(const Symbol& definition, std::int64_t unit) {
                if (unit == 0) {
                    return true;
                }
                bool numbered = false;
                for (const auto& item : definition.items()) {
                    const auto* body = qicad::getIf<SymbolBody>(&item);
                    const auto unitAndStyle = body != nullptr ? bodyUnitAndStyle(definition, *body) : std::nullopt;
                    if (unitAndStyle && unitAndStyle->first == unit) {
                        return true;
                    }
                    numbered = numbered || (unitAndStyle && unitAndStyle->first > 0);
                }
                return unit == 1 && !numbered;
            }

            bool hasBodyStyle(const Symbol& definition, std::int64_t style) {
                if (style == 0 || style == 1) {
                    return true;
                }
                for (const auto& item : definition.items()) {
                    const auto* body = qicad::getIf<SymbolBody>(&item);
                    const auto unitAndStyle = body != nullptr ? bodyUnitAndStyle(definition, *body) : std::nullopt;
                    if (unitAndStyle && unitAndStyle->second == style) {
                        return true;
                    }
                }
                return false;
            }

            /// Fails unless `definition` has unit `unit`.
            Result<void> checkUnit(const Symbol& definition, std::int64_t unit) {
                if (!hasUnit(definition, unit)) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidArgument, std::format("{} has no unit {}", definition.libraryId(), unit)});
                }
                return {};
            }

            /// The placed pins of `definition`'s body style `style`, every unit,
            /// keeping the identities of `old` as transformed() says.
            std::vector<SymbolInstancePin> remadePins(const Symbol& definition, std::int64_t style, const std::vector<SymbolInstancePin>& old) {
                std::vector<const LibraryPin*> pins;
                for (const auto& item : definition.items()) {
                    const auto* body = qicad::getIf<SymbolBody>(&item);
                    const auto unitAndStyle = body != nullptr ? bodyUnitAndStyle(definition, *body) : std::nullopt;
                    if (!unitAndStyle || !selects(unitAndStyle->second, style)) {
                        continue;
                    }
                    for (const auto& bodyItem : body->items) {
                        const auto* pin = qicad::getIf<LibraryPin>(&bodyItem);
                        if (pin != nullptr && pin->number && !pin->number->text.text.empty()) {
                            pins.push_back(pin);
                        }
                    }
                }
                std::vector<SymbolInstancePin> out(pins.size());
                std::vector<bool> taken(old.size(), false);
                std::vector<bool> matched(pins.size(), false);
                for (std::size_t n = 0; n < pins.size(); ++n) {
                    const std::string& number = pins[n]->number->text.text;
                    out[n].number = number;
                    for (std::size_t o = 0; o < old.size(); ++o) {
                        if (!taken[o] && old[o].number == number) {
                            taken[o] = true;
                            matched[n] = true;
                            out[n].uuid = old[o].uuid;
                            // The properties belong to the placed pin, so they
                            // follow its identity, not the library pin's.
                            out[n].customProperties = old[o].customProperties;
                            if (old[o].alternate && std::ranges::any_of(pins[n]->alternates, [&](const auto& each) { return each.name == *old[o].alternate; })) {
                                out[n].alternate = old[o].alternate;
                            }
                            break;
                        }
                    }
                }
                std::size_t next = 0;
                for (std::size_t n = 0; n < pins.size(); ++n) {
                    if (matched[n]) {
                        continue;
                    }
                    while (next < old.size() && (taken[next] || !old[next].uuid)) {
                        ++next;
                    }
                    if (next < old.size()) {
                        taken[next] = true;
                        out[n].uuid = old[next].uuid;
                        out[n].customProperties = old[next].customProperties;
                        ++next;
                    } else {
                        out[n].uuid = newUuid();
                    }
                }
                return out;
            }

            /// `value`, an assignment's number, as a whole number, for `@what`.
            Result<std::int64_t> wholeNumber(const SymbolValue& value, std::string_view what) {
                const double number = std::get<Number>(value).value;
                const double whole = std::round(number);
                if (std::abs(number - whole) > 1e-9 || std::abs(whole) > 1e15) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidArgument, std::format("@{} must be a whole number, but it is {}", what, modification::textOf(value))});
                }
                return static_cast<std::int64_t>(whole);
            }

            /// Sets the unit shown on `use` of `symbol`, as setReference() sets its
            /// reference: the record of the use, and the symbol's own unit when
            /// it records no other.
            Result<void> setUnit(SymbolInstanceItem& symbol, const SymbolUse& use, std::int64_t unit) {
                std::size_t others = 0;
                bool recorded = false;
                for (auto& project : symbol.instances) {
                    for (auto& instance : project.paths) {
                        if (use.sheetPath.empty() || instance.path == use.sheetPath) {
                            instance.unit = unit;
                            recorded = true;
                        }
                        others += use.sheetPath.empty() || instance.path != use.sheetPath ? 1U : 0U;
                    }
                }
                if (use.sheetPath.empty()) {
                    if (others > 1) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidArgument,
                            std::format("the symbol records {} uses of its sheet, which may each show their own unit, so give the use", others)});
                    }
                    symbol.unit = unit;
                    return {};
                }
                if (others == 0) {
                    symbol.unit = unit;
                } else if (!recorded) {
                    auto own = std::ranges::find(symbol.instances, use.project, &InstanceProject<SymbolSheetInstance>::name);
                    if (own == symbol.instances.end()) {
                        own = symbol.instances.insert(symbol.instances.end(), InstanceProject<SymbolSheetInstance>{.name = use.project});
                    }
                    own->paths.push_back(
                        SymbolSheetInstance{.path = use.sheetPath, .reference = std::string(fieldText(symbol, "Reference")), .unit = unit});
                }
                return {};
            }

            /// The library ID that `attribute` (`symbol`, `library` or `name`)
            /// set to `value` gives `symbol`.
            std::string replacementId(const SymbolInstanceItem& symbol, std::string_view attribute, const std::string& value) {
                if (attribute == "symbol") {
                    return value;
                }
                const auto id = symbolLibraries::splitLibraryId(symbol.libraryId);
                if (attribute == "library") {
                    return value + ":" + id.item;
                }
                return id.nickname.empty() ? value : id.nickname + ":" + value;
            }

            /// What applying assignments to a symbol needs, besides them.
            struct Applying {
                /// The definition the symbol used; null for none.
                const Symbol* definition = nullptr;
                SymbolDefinitions definitions;
            };

            /// Makes `made`'s attribute and field assignments but `@unit` and
            /// `Reference` on `symbol`, as transformed() says.  Returns the
            /// definition the symbol is to use when it is not `applying`'s.
            Result<std::shared_ptr<const Symbol>> applyShared(SymbolInstanceItem& symbol, const SymbolAssignments& made, const Applying& applying) {
                std::shared_ptr<const Symbol> replacement;
                const Symbol* definition = applying.definition;
                const auto failing = [](std::string_view what, const Error& error) {
                    return std::unexpected(Error{error.code, std::format("setting {}: {}", what, error.message)});
                };

                // The symbol replaced first, so that what follows reads its new
                // definition.
                bool remakePins = false;
                for (const auto& [attribute, value] : made.attributes) {
                    if (!replaces(attribute)) {
                        continue;
                    }
                    const std::string id = replacementId(symbol, attribute, std::get<std::string>(value));
                    if (!applying.definitions) {
                        return failing("@" + attribute, Error{ErrorCode::InvalidArgument, "replacing a symbol needs its symbol libraries, and there are none"});
                    }
                    auto found = applying.definitions(id);
                    if (!found) {
                        return failing("@" + attribute, found.error());
                    }
                    replacement = std::move(*found);
                    definition = replacement.get();
                    symbol.libraryId = id;
                    symbol.libraryName.reset();
                    remakePins = true;
                }

                // Where it is, its fields moving with it.
                geo::RigidTransform position = symbol.position();
                Mirror mirror = symbol.mirror.value_or(Mirror{});
                bool moved = false;
                for (const auto& [attribute, value] : made.attributes) {
                    if (attribute == "positionX" || attribute == "positionY") {
                        const double at = std::get<Number>(value).value;
                        position.position = attribute == "positionX" ? Point2d(at, position.position.y()) : Point2d(position.position.x(), at);
                    } else if (attribute == "orientation") {
                        position.angle = Angled(std::get<Number>(value).value, AngleUnit::Degrees);
                    } else if (attribute == "mirrorX") {
                        mirror.x = std::get<bool>(value);
                    } else if (attribute == "mirrorY") {
                        mirror.y = std::get<bool>(value);
                    } else {
                        continue;
                    }
                    moved = true;
                }
                if (moved) {
                    const Matrix3x3d back = pagePlacementInverse(symbol);
                    symbol.setPosition(position);
                    symbol.mirror = mirror.x || mirror.y ? std::optional(mirror) : std::nullopt;
                    const Matrix3x3d move = pagePlacement(symbol) * back;
                    for (auto& field : symbol.properties) {
                        field.position.position = transformPoint(move, field.position.position);
                    }
                }

                // Its flags and body style.
                for (const auto& [attribute, value] : made.attributes) {
                    const bool reset = std::holds_alternative<SymbolNull>(value);
                    if (reset && definition == nullptr && attribute.starts_with("exclude")) {
                        return failing("@" + attribute, Error{ErrorCode::InvalidArgument, "the symbol has no definition to reset it from"});
                    }
                    if (attribute == "excludeFromSimulation") {
                        symbol.excludeFromSimulation = reset ? definition->excludeFromSimulation().value_or(false) : std::get<bool>(value);
                    } else if (attribute == "excludeFromBoM") {
                        symbol.inBom = reset ? definition->inBom().value_or(true) : !std::get<bool>(value);
                    } else if (attribute == "excludeFromBoard") {
                        symbol.onBoard = reset ? definition->onBoard().value_or(true) : !std::get<bool>(value);
                    } else if (attribute == "excludeFromPositionFiles") {
                        symbol.inPositionFiles = reset ? definition->inPositionFiles().value_or(true) : !std::get<bool>(value);
                    } else if (attribute == "doNotPopulate") {
                        symbol.doNotPopulate = std::get<bool>(value);
                    } else if (attribute == "bodyStyle") {
                        auto whole = wholeNumber(value, attribute);
                        if (!whole) {
                            return failing("@bodyStyle", whole.error());
                        }
                        const std::int64_t style = *whole;
                        if (definition != nullptr && !hasBodyStyle(*definition, style)) {
                            return failing("@bodyStyle", Error{ErrorCode::InvalidArgument, std::format("{} has no body style {}", definition->libraryId(), style)});
                        }
                        symbol.bodyStyle = style;
                        remakePins = true;
                    }
                }

                if (replacement) {
                    // Its unit and body style kept, which must be the new
                    // definition's.
                    if (!hasBodyStyle(*replacement, symbol.bodyStyle.value_or(1))) {
                        return failing("@symbol", Error{ErrorCode::InvalidArgument, std::format("{} has no body style {}", replacement->libraryId(),
                                                                                                symbol.bodyStyle.value_or(1))});
                    }
                    std::vector<std::int64_t> units{symbol.unit.value_or(1)};
                    for (const auto& project : symbol.instances) {
                        for (const auto& instance : project.paths) {
                            if (instance.unit) {
                                units.push_back(*instance.unit);
                            }
                        }
                    }
                    const bool unitSet = std::ranges::any_of(made.attributes, [](const AttributeAssignment& each) { return each.attribute == "unit"; });
                    for (const std::int64_t unit : units) {
                        if (auto checked = checkUnit(*replacement, unit); !checked && !unitSet) {
                            return failing("@symbol", checked.error());
                        }
                    }
                }
                if (remakePins && definition != nullptr) {
                    symbol.pins = remadePins(*definition, symbol.bodyStyle.value_or(1), symbol.pins);
                }

                // Its fields, set or reset where it now is.
                for (const auto& [field, value] : made.fields) {
                    if (field == "Reference") {
                        continue;
                    }
                    if (value) {
                        setProperty(symbol, field, *value);
                        continue;
                    }
                    if (definition == nullptr) {
                        return failing(field, Error{ErrorCode::InvalidArgument, "the symbol has no definition to reset it from"});
                    }
                    auto from = placedField(*definition, symbol, field);
                    const auto found = std::ranges::find(symbol.properties, field, &Property::name);
                    if (!from) {
                        if (found != symbol.properties.end()) {
                            symbol.properties.erase(found);
                        }
                    } else if (found != symbol.properties.end()) {
                        *found = std::move(*from);
                    } else {
                        symbol.properties.push_back(std::move(*from));
                    }
                }
                if (replacement) {
                    for (const auto& item : replacement->items()) {
                        const auto* property = qicad::getIf<Property>(&item);
                        if (property != nullptr && std::ranges::find(symbol.properties, property->name, &Property::name) == symbol.properties.end()) {
                            symbol.properties.push_back(*placedField(*replacement, symbol, property->name));
                        }
                    }
                }

                // Its definition's pin display.
                std::shared_ptr<Symbol> own;
                for (const auto& [attribute, value] : made.attributes) {
                    if (!ofDefinition(attribute)) {
                        continue;
                    }
                    if (definition == nullptr) {
                        return failing("@" + attribute, Error{ErrorCode::InvalidArgument, "it is of the symbol's definition, and it has none"});
                    }
                    if (std::holds_alternative<SymbolNull>(value)) {
                        // Already the definition's.
                        continue;
                    }
                    if (!own) {
                        own = std::make_shared<Symbol>(*definition);
                    }
                    if (attribute == "showsPinNumbers") {
                        auto numbers = own->pinNumbers().value_or(PinNumbers{});
                        numbers.hide = !std::get<bool>(value);
                        own->setPinNumbers(std::move(numbers));
                    } else {
                        auto names = own->pinNames().value_or(PinNames{});
                        if (attribute == "showsPinNames") {
                            names.hide = !std::get<bool>(value);
                        } else {
                            names.offset = std::get<Number>(value).value;
                        }
                        own->setPinNames(std::move(names));
                    }
                }
                if (own) {
                    if (*own == *definition) {
                        return replacement;
                    }
                    return std::shared_ptr<const Symbol>(std::move(own));
                }
                return replacement;
            }

        }  // namespace

        std::string SymbolUse::field(std::string_view name, bool literal) const {
            std::string text;
            const SymbolSheetInstance* recorded = nullptr;
            if (name == "Reference" && !sheetPath.empty()) {
                // As annotation reads it: this project's record, else the first.
                for (const auto& each : symbol->instances) {
                    for (const auto& instance : each.paths) {
                        if (instance.path == sheetPath && (recorded == nullptr || each.name == project)) {
                            recorded = &instance;
                        }
                    }
                }
            }
            text = recorded != nullptr && recorded->reference ? *recorded->reference : std::string(fieldText(*symbol, name));
            return literal || environment == nullptr ? text : environment->shownText(text);
        }

        Result<SymbolValue> SymbolUse::attribute(std::string_view attribute) const {
            if (!symbolLanguage().attribute(attribute)) {
                return SymbolValue(SymbolNull{});
            }
            return attributeValue(*this, attribute);
        }

        const modification::Language* SymbolUse::language() const {
            return &symbolLanguage();
        }

        const modification::Language& symbolLanguage() {
            static const modification::Language language = [] {
                modification::Language out;
                out.subject = "symbol";
                out.attributes.push_back({"type", SymbolAttribute{SymbolValueType::Text, false}});
                for (const AttributeEntry& entry : attributeTable) {
                    SymbolAttribute attribute = entry.attribute;
                    attribute.nullable = nullable(entry.name);
                    out.attributes.push_back({std::string(entry.name), attribute});
                }
                out.functions.push_back(modification::LanguageFunction{
                    "connectedNets",
                    {SymbolValueType::Text},
                    0,
                    0,
                    SymbolValueType::Array,
                    [](const modification::Subject& subject, const std::vector<SymbolValue>&, bool) -> Result<SymbolValue> {
                        const auto* use = dynamic_cast<const SymbolUse*>(&subject);
                        if (use == nullptr) {
                            return std::unexpected(Error{ErrorCode::InvalidArgument, "connectedNets reads placed symbols (SymbolUse), and this is not one"});
                        }
                        return connectedNets(*use);
                    }});
                out.requiredFields = {"Reference", "Value"};
                out.exclusive.push_back({{"symbol", "library", "name"}, "replace the symbol"});
                return out;
            }();
            return language;
        }

        Result<SymbolValueType> typeOf(const SymbolExpression& expression) {
            return modification::typeOf(expression, symbolLanguage());
        }

        Result<SymbolTest> compile(const SymbolPredicate& predicate) {
            return modification::compile(predicate, symbolLanguage());
        }

        Result<bool> matches(const SymbolPredicate& predicate, const SymbolUse& use) {
            return modification::matches(predicate, use, symbolLanguage());
        }

        Result<SymbolValue> evaluate(const SymbolExpression& expression, const SymbolUse& use) {
            return modification::evaluate(expression, use, symbolLanguage());
        }

        Result<SymbolAssignments> assignments(const SymbolTransform& transform, const SymbolUse& use) {
            return modification::assignments(transform, use, symbolLanguage());
        }

        Result<SymbolPredicate> parseSymbolPredicate(std::string_view text) {
            return modification::parsePredicate(text, symbolLanguage());
        }

        Result<SymbolTransform> parseSymbolTransform(std::string_view text) {
            return modification::parseTransform(text, symbolLanguage());
        }

        std::optional<SymbolAttribute> symbolAttribute(std::string_view attribute) {
            const auto* found = std::ranges::find(attributeTable, attribute, &AttributeEntry::name);
            return found == std::ranges::end(attributeTable) ? std::nullopt : std::optional(found->attribute);
        }

        Result<TransformedSymbol> transformed(const SymbolTransform& transform, const SymbolUse& use, const SymbolDefinitions& definitions) {
            auto made = assignments(transform, use);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            TransformedSymbol out{*use.symbol, nullptr};
            auto definition = applyShared(out.symbol, *made, Applying{use.definition, definitions});
            if (!definition) {
                return std::unexpected(std::move(definition.error()));
            }
            out.definition = std::move(*definition);
            const Symbol* current = out.definition ? out.definition.get() : use.definition;
            for (const auto& [attribute, value] : made->attributes) {
                if (attribute != "unit") {
                    continue;
                }
                auto whole = wholeNumber(value, attribute);
                if (!whole) {
                    return std::unexpected(Error{whole.error().code, "setting @unit: " + whole.error().message});
                }
                const std::int64_t unit = *whole;
                if (current != nullptr) {
                    if (auto checked = checkUnit(*current, unit); !checked) {
                        return std::unexpected(Error{checked.error().code, "setting @unit: " + checked.error().message});
                    }
                }
                if (auto set = setUnit(out.symbol, use, unit); !set) {
                    return std::unexpected(Error{set.error().code, "setting @unit: " + set.error().message});
                }
            }
            for (const auto& [field, value] : made->fields) {
                if (field != "Reference") {
                    continue;
                }
                if (auto set = setReference(out.symbol, use, *value); !set) {
                    return std::unexpected(Error{set.error().code, "setting Reference: " + set.error().message});
                }
            }
            return out;
        }

    }  // namespace schematic

    namespace {

        using schematic::FieldAssignment;
        using schematic::SymbolInstanceItem;
        using schematic::SymbolUse;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        /// Which of `project`'s pages `scope` takes.
        Result<std::vector<bool>> pagesInScope(const detail::ProjectSheets& project, const schematic::ItemScope& scope) {
            using Extent = schematic::ItemScope::Extent;
            std::vector<bool> out(project.pages.size(), scope.extent == Extent::Project);
            if (scope.extent == Extent::Project) {

                return out;
            }
            std::set<const Schematic*> documents;
            if (scope.files.empty()) {
                documents.insert(project.schematic);
            }
            for (const auto& path : scope.files) {
                const auto found = std::ranges::find_if(project.files, [&](const detail::ProjectSheets::File& file) {
                    if (file.path) {
                        return detail::sameFile(*file.path, path);
                    }
                    return project.environment.schematicPath && detail::sameFile(*project.environment.schematicPath, path);
                });
                if (found == project.files.end()) {
                    return failure(ErrorCode::InvalidArgument, std::format("{} is not a sheet of the project", path.string()));
                }
                documents.insert(found->document);
            }
            for (std::size_t page = 0; page < project.pages.size(); ++page) {
                out[page] = documents.contains(project.pages[page].document);
            }
            if (scope.extent == Extent::Hierarchy) {
                // A parent is before its descendants.
                for (std::size_t page = 0; page < project.pages.size(); ++page) {
                    if (project.pages[page].parent && out[*project.pages[page].parent]) {
                        out[page] = true;
                    }
                }
            }
            return out;
        }

        /// Records `reference` for the use of `symbol`'s sheet at `path`, as
        /// annotation does: under the project, where the first record of the use
        /// read is then its.
        void record(const detail::ProjectSheets& project, SymbolInstanceItem& symbol, const std::string& path, const std::string& reference) {
            auto& projects = symbol.instances;
            const auto isUse = [&path](const schematic::SymbolSheetInstance& instance) {
                return instance.path == path;
            };
            const auto [own, at] = project.recordOf(projects, path, isUse);
            projects[own].paths[at].reference = reference;
            const auto first = std::ranges::find_if(projects, [&isUse](const auto& each) { return std::ranges::any_of(each.paths, isUse); });
            const auto there = projects.begin() + static_cast<std::ptrdiff_t>(own);
            if (first < there) {
                std::rotate(first, there, there + 1);
            }
        }

        /// A use of an item's sheet on which it passed the predicate.
        struct ChosenUse {
            std::size_t page = 0;
            /// A symbol's reference there, as stored; another's name.
            std::string reference;
            /// What the transform sets there.
            schematic::SymbolAssignments assignments;
        };

        /// An item that passed the predicate, and where.
        struct ChosenSymbol {
            std::size_t file = 0;
            std::size_t item = 0;
            /// In page order.
            std::vector<ChosenUse> uses;
        };

        /// The cache name a placed symbol looks its definition up by.
        const std::string& cacheKey(const SymbolInstanceItem& symbol) {
            return symbol.libraryName && !symbol.libraryName->empty() ? *symbol.libraryName : symbol.libraryId;
        }

        /// `definition` cached under `name`: its library ID `name`, its bodies
        /// named after it.
        Symbol cachedAs(const Symbol& definition, const std::string& name) {
            Symbol out = definition;
            const std::string item = symbolLibraries::splitLibraryId(name).item;
            for (auto& child : out.items()) {
                auto* body = qicad::getIf<schematic::SymbolBody>(&child);
                if (body == nullptr) {
                    continue;
                }
                if (const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body)) {
                    body->name = std::format("{}_{}_{}", item, unitAndStyle->first, unitAndStyle->second);
                }
            }
            out.setLibraryId(name);
            return out;
        }

        /// The cache of `document` once the placed symbols at the indices of
        /// `replacements` are replaced with theirs, those at the indices of
        /// `definitions` using the definitions there (under their library
        /// IDs), whose `lib_name`s it sets: a definition goes in under its
        /// library ID when no other symbol uses another under that name, else
        /// under the first free `NAME_1`, `NAME_2` and on (as
        /// `docs/Schematic File Format.md` gives), and an equivalent cached one
        /// is shared.  Definitions no symbol uses any more are dropped; those
        /// none used before are kept.  None when nothing changes.
        std::optional<std::vector<schematic::LibraryEntry>> cacheAfter(const Schematic& document, std::map<std::size_t, SymbolInstanceItem>& replacements,
                                                                       const std::map<std::size_t, std::shared_ptr<const Symbol>>& definitions) {
            if (definitions.empty()) {
                return std::nullopt;
            }
            std::vector<schematic::LibraryEntry> cache = document.librarySymbols();
            const auto& items = document.items();
            // The key each symbol uses, none for those yet to be given one.
            std::map<std::size_t, std::optional<std::string>> keys;
            std::set<std::string> usedBefore;
            for (std::size_t item = 0; item < items.size(); ++item) {
                if (const auto* symbol = qicad::getIf<SymbolInstanceItem>(&items[item])) {
                    usedBefore.insert(cacheKey(*symbol));
                    const auto replaced = replacements.find(item);
                    keys[item] = definitions.contains(item) ? std::nullopt : std::optional(cacheKey(replaced != replacements.end() ? replaced->second : *symbol));
                }
            }
            const auto entryNamed = [&cache](std::string_view name) {
                return std::ranges::find_if(cache, [name](const schematic::LibraryEntry& entry) {
                    const auto* definition = qicad::getIf<Symbol>(&entry);
                    return definition != nullptr && definition->libraryId() == name;
                });
            };
            const auto used = [&keys](const std::string& name) {
                return std::ranges::any_of(keys, [&name](const auto& each) { return each.second == name; });
            };
            for (const auto& [item, definition] : definitions) {
                SymbolInstanceItem& symbol = replacements.at(item);
                const std::string& id = symbol.libraryId;
                const Symbol wanted = cachedAs(*definition, id);
                std::optional<std::string> name;
                for (const auto& entry : cache) {
                    const auto* cached = qicad::getIf<Symbol>(&entry);
                    if (cached != nullptr && cachedAs(*cached, id) == wanted) {
                        name = cached->libraryId();
                        break;
                    }
                }
                if (!name) {
                    if (!used(id)) {
                        name = id;
                    } else {
                        const std::string stem = symbolLibraries::splitLibraryId(id).item;
                        for (std::size_t n = 1;; ++n) {
                            std::string candidate = std::format("{}_{}", stem, n);
                            if (entryNamed(candidate) == cache.end() && !used(candidate)) {
                                name = std::move(candidate);
                                break;
                            }
                        }
                    }
                    if (const auto at = entryNamed(*name); at != cache.end()) {
                        *at = cachedAs(*definition, *name);
                    } else {
                        cache.emplace_back(cachedAs(*definition, *name));
                    }
                }
                symbol.libraryName = *name == id ? std::nullopt : std::optional(*name);
                keys[item] = *name;
            }
            std::erase_if(cache, [&](const schematic::LibraryEntry& entry) {
                const auto* definition = qicad::getIf<Symbol>(&entry);
                return definition != nullptr && usedBefore.contains(definition->libraryId()) && !used(definition->libraryId());
            });
            return cache;
        }

        /// What a message calls `item`, other than a placed symbol: its type,
        /// and its name if `name` is one, else its UUID.
        std::string itemLabel(const schematic::Item& item, const std::string& name) {
            const std::string_view type = schematic::itemTypeName(static_cast<schematic::ItemType>(item.index()));
            if (!name.empty()) {
                return std::format("{} '{}'", type, name);
            }
            const Uuid* uuid = detail::uuidOf(item);
            return uuid != nullptr ? std::format("{} {}", type, uuid->str()) : std::format("a {} without a UUID", type);
        }

        /// Replaces the placed symbols of `document` at the indices of
        /// `replacements` with theirs, its other items at the indices of
        /// `others` with theirs, and its cache with `cache` if given, in one
        /// transaction.
        Result<void> replaceItems(Schematic& document, std::map<std::size_t, SymbolInstanceItem>& replacements, std::map<std::size_t, schematic::Item>& others,
                                  std::optional<std::vector<schematic::LibraryEntry>> cache) {
            const std::vector<ItemId> ids = document.itemIds();
            return document.transaction("Modify items", [&](Mutable<Schematic>& m) -> Result<void> {
                for (auto& [item, symbol] : replacements) {
                    if (auto replaced = m.replaceItem(ids[item], schematic::Item(schematic::SymbolInstanceItemPtr(std::move(symbol)))); !replaced) {
                        return replaced;
                    }
                }
                for (auto& [item, other] : others) {
                    if (auto replaced = m.replaceItem(ids[item], std::move(other)); !replaced) {
                        return replaced;
                    }
                }
                if (cache) {
                    m.setLibrarySymbols(std::move(*cache));
                }
                return {};
            });
        }

    }  // namespace

    Result<std::size_t> Schematic::mapSymbols(const SymbolMap& transform) {
        return mapSymbols(transform, filterSymbols([](const schematic::SymbolInstanceItem& /*symbol*/) { return true; }));
    }

    Result<std::size_t> Schematic::_mapSymbols(const SymbolMap& transform, const std::vector<const schematic::SymbolInstanceItem*>& symbols) {
        // Each symbol is found by where it is held, as it is not to be a copy.
        std::map<const schematic::SymbolInstanceItem*, ItemId> idOf;
        const auto& list = items();
        const auto& ids = itemIds();
        for (std::size_t at = 0; at < list.size(); ++at) {
            if (const auto* symbol = qicad::getIf<schematic::SymbolInstanceItem>(&list[at])) {
                idOf.emplace(symbol, ids[at]);
            }
        }
        std::vector<ItemId> chosen;
        chosen.reserve(symbols.size());
        std::set<ItemId> seen;
        for (const schematic::SymbolInstanceItem* symbol : symbols) {
            const auto found = idOf.find(symbol);
            if (found == idOf.end()) {
                return failure(ErrorCode::InvalidArgument, std::format("{} is not a placed symbol of this schematic (a copy of one is not)",
                                                                       schematic::named(*symbol, schematic::fieldText(*symbol, "Reference"))));
            }
            if (seen.insert(found->second).second) {
                chosen.push_back(found->second);
            }
        }
        std::size_t changed = 0;
        auto done = transaction("Modify symbols", [&](Mutable<Schematic>& m) -> Result<void> {
            for (const ItemId id : chosen) {
                const auto& symbol = qicad::get<schematic::SymbolInstanceItem>(*m.document().find(id));
                schematic::SymbolInstanceItem replacement = transform(symbol);
                if (replacement == symbol) {
                    continue;
                }
                if (auto replaced = m.replaceItem(id, schematic::Item(schematic::SymbolInstanceItemPtr(std::move(replacement)))); !replaced) {
                    return replaced;
                }
                ++changed;
            }
            return {};
        });
        if (!done) {
            return std::unexpected(std::move(done.error()));
        }
        return changed;
    }

    Result<schematic::ItemModificationReport> Schematic::modifyItems(const Environment& environment, const modification::Predicate& predicate,
                                                                     const modification::Transform& transform, const schematic::ItemScope& scope) {
        const modification::Language& language = schematic::itemLanguage();
        auto test = modification::compile(predicate, language);
        if (!test) {
            return std::unexpected(std::move(test.error()));
        }
        auto read = detail::ProjectSheets::read(*this, environment);
        if (!read) {
            return std::unexpected(std::move(read.error()));
        }
        const detail::ProjectSheets& project = *read;
        // The nets, derived only when an expression reads them.
        std::optional<schematic::Connectivity> nets;
        if (modification::calls(predicate, "connectedNets") || modification::calls(transform, "connectedNets") ||
            detail::readsAttribute(predicate, transform, "net") || detail::readsAttribute(predicate, transform, "netClass")) {
            auto made = detail::schematicConnectivity(project.pages, project.environment);
            if (!made) {
                return std::unexpected(std::move(made.error()));
            }
            nets = std::move(*made);
        }
        const auto inScope = pagesInScope(project, scope);
        if (!inScope) {
            return std::unexpected(inScope.error());
        }
        schematic::ItemModificationReport report;
        report.warnings = project.warnings;

        // Every use in scope is tested, and the transform evaluated on those
        // that pass, before anything changes.  A sheet placed twice with one
        // UUID is one use of its symbols.
        std::vector<ChosenSymbol> chosen;
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> chosenAt;
        std::set<std::pair<const Schematic*, std::string>> seen;
        // The fields chosen, by file, item and place among its properties:
        // each use's page, its owner's name there, and what it sets.
        struct ChosenField {
            std::size_t page;
            std::string owner;
            modification::Assignments made;
        };
        std::map<std::tuple<std::size_t, std::size_t, std::size_t>, std::vector<ChosenField>> chosenFields;
        // Tests the fields of an owner of type `type` on a use of its sheet.
        const auto testFields = [&](const std::vector<schematic::Property>& properties, schematic::ItemType type, const modification::Subject& owner,
                                    const std::string& ownerName, std::size_t file, std::size_t item, std::size_t page) -> Result<void> {
            for (std::size_t n = 0; n < properties.size(); ++n) {
                const schematic::FieldUse use(properties[n], type, &owner);
                const auto named = [&](const Error& error) {
                    return failure(error.code, std::format("{}, its field {}, on {}: {}", ownerName, properties[n].name, project.pages[page].sheetPath, error.message));
                };
                const auto passes = (*test)(use);
                if (!passes) {
                    return named(Error{passes.error().code, "testing it: " + passes.error().message});
                }
                if (!*passes) {
                    continue;
                }
                auto made = modification::assignments(transform, use, language);
                if (!made) {
                    return named(made.error());
                }
                chosenFields[{file, item, n}].push_back({page, ownerName, std::move(*made)});
            }
            return {};
        };
        for (std::size_t page = 0; page < project.pages.size(); ++page) {
            const detail::SchematicPage& here = project.pages[page];
            if (!(*inScope)[page] || !seen.emplace(here.document, here.sheet.path).second) {
                continue;
            }
            const Environment sheetScope = detail::inSheetScope(project.environment, project.pages, page);
            const detail::SheetStatus status = detail::effectiveStatus(project.pages, page, project.environment, project.environment.variant);
            const std::size_t file = project.fileOf.at(here.document);
            const auto& list = here.document->items();
            for (std::size_t item = 0; item < list.size(); ++item) {
                const auto* symbol = qicad::getIf<SymbolInstanceItem>(&list[item]);
                if (symbol == nullptr) {
                    // Another item: shared by every use of the sheet.
                    const auto* label = qicad::getIf<schematic::TextItem>(&list[item]);
                    const Environment itemScope =
                        label != nullptr && !label->properties.empty() ? detail::inFieldScope(sheetScope, label->properties) : sheetScope;
                    schematic::ItemUse use(list[item], item, here.sheet.path, &itemScope);
                    use.connectivity = nets ? &*nets : nullptr;
                    use.document = here.document;
                    const auto named = [&](const Error& error) {
                        return failure(error.code, std::format("{} on {}: {}", itemLabel(list[item], detail::schematicItemName(list[item])), here.sheetPath, error.message));
                    };
                    const auto passes = (*test)(use);
                    if (!passes) {
                        return named(Error{passes.error().code, "testing it: " + passes.error().message});
                    }
                    if ((label != nullptr && label->kind != schematic::TextKind::Text) || qicad::getIf<schematic::SheetItem>(&list[item]) != nullptr) {
                        const auto type = label != nullptr ? schematic::ItemType::Text : schematic::ItemType::Sheet;
                        const auto& properties = label != nullptr ? label->properties : qicad::get<schematic::SheetItem>(list[item]).properties;
                        if (auto fields = testFields(properties, type, use, itemLabel(list[item], detail::schematicItemName(list[item])), file, item, page); !fields) {
                            return std::unexpected(std::move(fields.error()));
                        }
                    }
                    if (!*passes) {
                        continue;
                    }
                    auto made = modification::assignments(transform, use, language);
                    if (!made) {
                        return named(made.error());
                    }
                    ChosenUse passed{page, detail::schematicItemName(list[item]), std::move(*made)};
                    const auto [at, added] = chosenAt.try_emplace({file, item}, chosen.size());
                    if (added) {
                        chosen.push_back({file, item, {}});
                    }
                    chosen[at->second].uses.push_back(std::move(passed));
                    continue;
                }
                const Environment symbolScope = detail::inSymbolScope(sheetScope, *here.document, *symbol, here.sheet.path, status);
                SymbolUse use(*symbol, here.sheet.path, project.projectName, &symbolScope);
                use.connectivity = nets ? &*nets : nullptr;
                use.item = item;
                use.definition = here.document->librarySymbol(*symbol);
                const auto passes = (*test)(use);
                if (!passes) {
                    return failure(passes.error().code, std::format("{} on {}: testing it: {}", schematic::named(*symbol, use.field("Reference", true)),
                                                                    here.sheetPath, passes.error().message));
                }
                if (auto fields = testFields(symbol->properties, schematic::ItemType::SymbolInstance, use, use.field("Reference", true), file, item, page); !fields) {
                    return std::unexpected(std::move(fields.error()));
                }
                if (!*passes) {
                    continue;
                }
                ChosenUse passed{page, use.field("Reference", true), {}};
                auto made = modification::assignments(transform, use, language);
                if (!made) {
                    return failure(made.error().code,
                                   std::format("{} on {}: {}", schematic::named(*symbol, passed.reference), here.sheetPath, made.error().message));
                }
                passed.assignments = std::move(*made);
                const auto [at, added] = chosenAt.try_emplace({file, item}, chosen.size());
                if (added) {
                    chosen.push_back({file, item, {}});
                }
                chosen[at->second].uses.push_back(std::move(passed));
            }
        }
        report.matched = chosen.size() + chosenFields.size();

        // Replaced symbols' definitions come from the libraries.
        schematic::SymbolDefinitions definitions;
        if (environment.symbolLibraries) {
            definitions = [libraries = environment.symbolLibraries](std::string_view id) -> Result<std::shared_ptr<const Symbol>> {
                auto found = libraries->find(id);
                if (!found) {
                    return failure(ErrorCode::InvalidArgument, found.error().message);
                }
                return *found;
            };
        }

        // What each is to be, by file and item, and the definitions they are
        // to use when those change.
        std::map<std::size_t, std::map<std::size_t, SymbolInstanceItem>> replacements;
        std::map<std::size_t, std::map<std::size_t, schematic::Item>> others;
        std::map<std::size_t, std::map<std::size_t, std::shared_ptr<const Symbol>>> newDefinitions;
        // The groups' members to move, by file.
        std::map<std::size_t, std::vector<detail::GroupMove>> moves;
        const auto shown = [](const std::optional<std::string>& value) { return value ? "'" + *value + "'" : std::string("null"); };
        for (const ChosenSymbol& each : chosen) {
            const Schematic& document = *project.files[each.file].document;
            const schematic::Item& item = document.items()[each.item];
            if (qicad::getIf<SymbolInstanceItem>(&item) == nullptr) {
                const ChosenUse& first = each.uses.front();
                const std::string type(schematic::itemTypeName(static_cast<schematic::ItemType>(item.index())));
                const std::string named = itemLabel(item, first.reference);
                const std::string& sheetName = project.pages[first.page].sheetPath;
                // What every use sets must agree.
                for (const ChosenUse& other : each.uses) {
                    for (std::size_t n = 0; n < first.assignments.fields.size(); ++n) {
                        if (other.assignments.fields[n].value != first.assignments.fields[n].value) {
                            return failure(ErrorCode::InvalidArgument,
                                           std::format("{}: {} would be {} on {} and {} on {}, but it is one field, shared by every use of the sheet", named,
                                                       first.assignments.fields[n].field, shown(first.assignments.fields[n].value), sheetName,
                                                       shown(other.assignments.fields[n].value), project.pages[other.page].sheetPath));
                        }
                    }
                    for (std::size_t n = 0; n < first.assignments.attributes.size(); ++n) {
                        if (!(other.assignments.attributes[n].value == first.assignments.attributes[n].value)) {
                            return failure(ErrorCode::InvalidArgument,
                                           std::format("{}: @{} would be {} on {} and {} on {}, but it is one attribute, shared by every use of the sheet", named,
                                                       first.assignments.attributes[n].attribute, modification::textOf(first.assignments.attributes[n].value),
                                                       sheetName, modification::textOf(other.assignments.attributes[n].value),
                                                       project.pages[other.page].sheetPath));
                        }
                    }
                }
                const detail::SchematicPage& page = project.pages[first.page];
                const Environment sheetScope = detail::inSheetScope(project.environment, project.pages, first.page);
                schematic::ItemUse use(item, each.item, page.sheet.path, &sheetScope);
                use.connectivity = nets ? &*nets : nullptr;
                use.document = &document;
                auto made = detail::changedSchematicItem(use, first.assignments);
                if (!made) {
                    return failure(made.error().code, std::format("{} on {}: {}", named, sheetName, made.error().message));
                }
                const Uuid* uuid = detail::uuidOf(item);
                const auto note = [&](const std::string& field, std::optional<std::string> before, std::optional<std::string> after) {
                    report.changes.push_back({project.files[each.file].path, type, uuid != nullptr ? std::optional(*uuid) : std::nullopt, page.sheet.path,
                                              page.sheetPath, first.reference, field, std::move(before), std::move(after)});
                };
                schematic::ItemUse after(made->item, each.item, page.sheet.path, &sheetScope);
                after.connectivity = use.connectivity;
                after.document = &document;
                const std::size_t noted = report.changes.size();
                detail::schematicItemChanges(use, after, note);
                if (!made->moves.empty()) {
                    // A group's box changes as its members move, which they do
                    // later: what it is set to is noted.
                    for (const auto& [attribute, value] : first.assignments.attributes) {
                        const bool moving = attribute == "startX" || attribute == "startY" || attribute == "centreX" || attribute == "centreY";
                        const auto was = use.attribute(attribute);
                        if (moving && was && !(*was == value)) {
                            note("@" + attribute, modification::textOf(*was), modification::textOf(value));
                        }
                    }
                    auto& here = moves[each.file];
                    here.insert(here.end(), made->moves.begin(), made->moves.end());
                }
                if (made->item != item) {
                    others[each.file].emplace(each.item, std::move(made->item));
                }
                if (report.changes.size() > noted) {
                    ++report.changed;
                }
                continue;
            }
            const auto& original = qicad::get<SymbolInstanceItem>(item);
            const Symbol* definition = document.librarySymbol(original);
            SymbolInstanceItem changed = original;
            const ChosenUse& first = each.uses.front();
            const std::string& firstPath = project.pages[first.page].sheet.path;
            const auto note = [&](const ChosenUse& use, const std::string& field, std::optional<std::string> before, std::optional<std::string> after) {
                const detail::SchematicPage& page = project.pages[use.page];
                report.changes.push_back({project.files[each.file].path, "SymbolInstance", original.uuid(), page.sheet.path, page.sheetPath, use.reference,
                                          field, std::move(before), std::move(after)});
            };
            const auto disagree = [&](const std::string& what, const std::string& one, const ChosenUse& other, const std::string& another) {
                return failure(ErrorCode::InvalidArgument,
                               std::format("{}: {} would be {} on {} and {} on {}, but it is one {}, shared by every use of the sheet",
                                           schematic::named(original, first.reference), what, one, project.pages[first.page].sheetPath, another,
                                           project.pages[other.page].sheetPath, what.starts_with('@') ? "attribute" : "field"));
            };

            // What every use shares must agree.
            std::optional<std::size_t> reference;
            for (std::size_t n = 0; n < first.assignments.fields.size(); ++n) {
                const auto& [field, value] = first.assignments.fields[n];
                if (field == "Reference") {
                    reference = n;
                    continue;
                }
                for (const ChosenUse& other : each.uses) {
                    if (other.assignments.fields[n].value != value) {
                        return disagree(field, shown(value), other, shown(other.assignments.fields[n].value));
                    }
                }
            }
            std::optional<std::size_t> unit;
            for (std::size_t n = 0; n < first.assignments.attributes.size(); ++n) {
                const auto& [attribute, value] = first.assignments.attributes[n];
                if (attribute == "unit") {
                    unit = n;
                    continue;
                }
                for (const ChosenUse& other : each.uses) {
                    if (!(other.assignments.attributes[n].value == value)) {
                        return disagree("@" + attribute, modification::textOf(value), other, modification::textOf(other.assignments.attributes[n].value));
                    }
                }
            }

            auto own = schematic::applyShared(changed, first.assignments, schematic::Applying{definition, definitions});
            if (!own) {
                return failure(own.error().code, std::format("{} on {}: {}", schematic::named(original, first.reference), project.pages[first.page].sheetPath,
                                                             own.error().message));
            }
            const Symbol* now = *own ? own->get() : definition;
            if (*own) {
                newDefinitions[each.file].emplace(each.item, *own);
            }

            // What changed, as the first use shows it: attributes in their
            // order, then fields.
            {
                SymbolUse before(original, firstPath, project.projectName);
                SymbolUse after(changed, firstPath, project.projectName);
                before.definition = definition;
                after.definition = now;
                for (const auto& entry : schematic::attributeTable) {
                    if (!entry.attribute.settable || entry.name == "unit" || entry.name == "name" || entry.name == "library") {
                        continue;
                    }
                    if (schematic::ofDefinition(entry.name) && (definition == nullptr || now == nullptr)) {
                        continue;
                    }
                    const auto was = schematic::attributeValue(before, entry.name);
                    const auto is = schematic::attributeValue(after, entry.name);
                    if (was && is && !(*was == *is)) {
                        note(first, "@" + std::string(entry.name), modification::textOf(*was), modification::textOf(*is));
                    }
                }
                std::vector<std::string> fields;
                for (const SymbolInstanceItem* symbol : {&original, static_cast<const SymbolInstanceItem*>(&changed)}) {
                    for (const auto& property : symbol->properties) {
                        if (property.name != "Reference" && std::ranges::find(fields, property.name) == fields.end()) {
                            fields.push_back(property.name);
                        }
                    }
                }
                for (const std::string& field : fields) {
                    auto was = schematic::propertyText(original, field);
                    auto is = schematic::propertyText(changed, field);
                    if (was != is) {
                        note(first, field, std::move(was), std::move(is));
                    }
                }
            }

            // The units and references of the uses.
            if (unit) {
                for (const ChosenUse& use : each.uses) {
                    const std::string& path = project.pages[use.page].sheet.path;
                    const SymbolUse at(original, path, project.projectName);
                    const auto& value = use.assignments.attributes[*unit].value;
                    auto whole = schematic::wholeNumber(value, "unit");
                    if (!whole) {
                        return failure(whole.error().code, std::format("{} on {}: setting @unit: {}", schematic::named(original, use.reference),
                                                                       project.pages[use.page].sheetPath, whole.error().message));
                    }
                    const std::int64_t wanted = *whole;
                    if (now != nullptr) {
                        if (auto checked = schematic::checkUnit(*now, wanted); !checked) {
                            return failure(checked.error().code, std::format("{} on {}: setting @unit: {}", schematic::named(original, use.reference),
                                                                             project.pages[use.page].sheetPath, checked.error().message));
                        }
                    }
                    const std::int64_t was = schematic::unitOn(original, path);
                    if (wanted == was) {
                        continue;
                    }
                    if (auto set = schematic::setUnit(changed, at, wanted); !set) {
                        return failure(set.error().code, std::format("{} on {}: setting @unit: {}", schematic::named(original, use.reference),
                                                                     project.pages[use.page].sheetPath, set.error().message));
                    }
                    note(use, "@unit", std::to_string(was), std::to_string(wanted));
                }
            }
            const auto differs = [&reference](const ChosenUse& use) {
                return use.assignments.fields[*reference].value != use.reference;
            };
            if (reference && std::ranges::any_of(each.uses, differs)) {
                // The symbol records every use of it then, as annotation leaves
                // it, and its property is that of the first by page number.
                for (const ChosenUse& use : each.uses) {
                    if (differs(use)) {
                        note(use, "Reference", use.reference, use.assignments.fields[*reference].value);
                    }
                }
                std::set<std::string> paths;
                std::optional<std::size_t> firstPage;
                std::string firstReference;
                for (std::size_t page = 0; page < project.pages.size(); ++page) {
                    const std::string& path = project.pages[page].sheet.path;
                    if (project.pages[page].document != &document || !paths.insert(path).second) {
                        continue;
                    }
                    std::string after = SymbolUse(original, path, project.projectName).field("Reference", true);
                    for (const ChosenUse& use : each.uses) {
                        if (project.pages[use.page].sheet.path == path) {
                            after = *use.assignments.fields[*reference].value;
                        }
                    }
                    record(project, changed, path, after);
                    if (!firstPage || detail::isFirstUse(project.pages, page, *firstPage)) {
                        firstPage = page;
                        firstReference = std::move(after);
                    }
                }
                schematic::setProperty(changed, "Reference", std::move(firstReference));
            }
            if (changed != original || *own) {
                replacements[each.file].emplace(each.item, std::move(changed));
                ++report.changed;
            }
        }

        // The fields, in their owners as changed, each found by its name (the
        // nth of that name).  What every use sets must agree.
        for (const auto& [key, uses] : chosenFields) {
            const auto& [file, item, n] = key;
            const Schematic& document = *project.files[file].document;
            const schematic::Item& original = document.items()[item];
            const ChosenField& first = uses.front();
            const auto& properties = [](const schematic::Item& owner) -> const std::vector<schematic::Property>& {
                if (const auto* symbol = qicad::getIf<SymbolInstanceItem>(&owner)) {
                    return symbol->properties;
                }
                if (const auto* label = qicad::getIf<schematic::TextItem>(&owner)) {
                    return label->properties;
                }
                return qicad::get<schematic::SheetItem>(owner).properties;
            };
            const schematic::Property& was = properties(original)[n];
            const std::string& sheetName = project.pages[first.page].sheetPath;
            const std::string named = std::format("{}, its field {}", first.owner, was.name);
            for (const ChosenField& other : uses) {
                for (std::size_t a = 0; a < first.made.attributes.size(); ++a) {
                    if (!(other.made.attributes[a].value == first.made.attributes[a].value)) {
                        return failure(ErrorCode::InvalidArgument,
                                       std::format("{}: @{} would be {} on {} and {} on {}, but it is one attribute, shared by every use of the sheet", named,
                                                   first.made.attributes[a].attribute, modification::textOf(first.made.attributes[a].value), sheetName,
                                                   modification::textOf(other.made.attributes[a].value), project.pages[other.page].sheetPath));
                    }
                }
            }
            const auto nth = std::ranges::count_if(properties(original).begin(), properties(original).begin() + static_cast<std::ptrdiff_t>(n),
                                                   [&](const schematic::Property& other) { return other.name == was.name; });
            const auto type = static_cast<schematic::ItemType>(original.index());
            const auto apply = [&](std::vector<schematic::Property>& list) -> Result<bool> {
                std::ptrdiff_t sameNamed = 0;
                for (auto& property : list) {
                    if (property.name != was.name || sameNamed++ != nth) {
                        continue;
                    }
                    const schematic::FieldUse use(property, type);
                    schematic::Property made = property;
                    if (auto set = detail::changeField(use, made, first.made); !set) {
                        return failure(set.error().code, std::format("{} on {}: {}", named, sheetName, set.error().message));
                    }
                    if (made == property) {
                        return false;
                    }
                    detail::fieldChanges(use, schematic::FieldUse(made, type), [&](const std::string& field, std::optional<std::string> before, std::optional<std::string> after) {
                        report.changes.push_back({project.files[file].path, std::string(*schematic::fieldTypeName(type)), std::nullopt,
                                                  project.pages[first.page].sheet.path, sheetName, first.owner + " " + was.name, field, std::move(before),
                                                  std::move(after)});
                    });
                    property = std::move(made);
                    return true;
                }
                return failure(ErrorCode::InvalidArgument, std::format("{} on {}: it is gone from its owner as changed", named, sheetName));
            };
            Result<bool> changed = false;
            if (type == schematic::ItemType::SymbolInstance) {
                auto [at, added] = replacements[file].try_emplace(item, qicad::get<SymbolInstanceItem>(original));
                changed = apply(at->second.properties);
                if (added && changed && !*changed) {
                    replacements[file].erase(at);
                }
            } else {
                auto [at, added] = others[file].try_emplace(item, original);
                if (auto* label = qicad::getIf<schematic::TextItem>(&at->second)) {
                    changed = apply(label->properties);
                } else {
                    changed = apply(qicad::get<schematic::SheetItem>(at->second).properties);
                }
                if (added && changed && !*changed) {
                    others[file].erase(at);
                }
            }
            if (!changed) {
                return std::unexpected(std::move(changed.error()));
            }
            if (*changed) {
                ++report.changed;
            }
        }

        // Groups' members move, as they are once changed.
        for (const auto& [file, list] : moves) {
            const Schematic& document = *project.files[file].document;
            const auto& items = document.items();
            for (const detail::GroupMove& move : list) {
                std::set<Uuid> visited;
                std::vector<Uuid> pending(move.members.begin(), move.members.end());
                while (!pending.empty()) {
                    const Uuid member = pending.back();
                    pending.pop_back();
                    if (!visited.insert(member).second) {
                        continue;
                    }
                    for (std::size_t at = 0; at < items.size(); ++at) {
                        const Uuid* uuid = detail::uuidOf(items[at]);
                        if (uuid == nullptr || *uuid != member) {
                            continue;
                        }
                        if (const auto* group = qicad::getIf<GroupItem>(&items[at])) {
                            pending.insert(pending.end(), group->members.begin(), group->members.end());
                            continue;
                        }
                        if (auto symbol = replacements[file].find(at); symbol != replacements[file].end()) {
                            symbol->second = qicad::get<SymbolInstanceItem>(detail::movedSchematicItem(
                                schematic::Item(schematic::SymbolInstanceItemPtr(symbol->second)), move.delta));
                            continue;
                        }
                        auto other = others[file].find(at);
                        const schematic::Item& was = other != others[file].end() ? other->second : items[at];
                        schematic::Item moved = detail::movedSchematicItem(was, move.delta);
                        if (const auto* symbol = qicad::getIf<SymbolInstanceItem>(&moved)) {
                            replacements[file].emplace(at, *symbol);
                        } else {
                            others[file].insert_or_assign(at, std::move(moved));
                        }
                    }
                }
            }
        }

        // The other sheets' documents are copied and changed before this one,
        // and only then put in the cache, so that a failure changes nothing.
        std::set<std::size_t> changedFiles;
        for (const auto& [file, list] : replacements) {
            changedFiles.insert(file);
        }
        for (const auto& [file, list] : others) {
            changedFiles.insert(file);
        }
        std::optional<std::size_t> own;
        for (const std::size_t at : changedFiles) {
            const detail::ProjectSheets::File& file = project.files[at];
            if (file.document == this) {
                own = at;
                continue;
            }
            if (!file.path) {
                continue;
            }
            auto document = std::make_shared<Schematic>(*file.document);
            auto cache = cacheAfter(*document, replacements[at], newDefinitions[at]);
            if (auto done = replaceItems(*document, replacements[at], others[at], std::move(cache)); !done) {
                return std::unexpected(std::move(done.error()));
            }
            report.sheets.push_back({*file.path, std::move(document)});
        }
        if (own) {
            auto cache = cacheAfter(*this, replacements[*own], newDefinitions[*own]);
            if (auto done = replaceItems(*this, replacements[*own], others[*own], std::move(cache)); !done) {
                return std::unexpected(std::move(done.error()));
            }
        }
        for (const auto& sheet : report.sheets) {
            project.environment.schematicCache->set(sheet.path, sheet.schematic);
        }
        return report;
    }

}  // namespace qicad
