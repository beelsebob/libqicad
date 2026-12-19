/// @file
/// Changing placed footprints: see Board/FootprintModification.hpp.
#include "QiCad/Board/FootprintModification.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/BoardImages.hpp"
#include "Detail/BoardItemModification.hpp"
#include "Detail/FootprintReplacement.hpp"
#include "Detail/FootprintVariables.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    namespace board {

        namespace {

            using modification::ArrayValue;
            using modification::Attribute;
            using modification::NullValue;
            using modification::Number;
            using modification::Value;
            using modification::ValueType;

            std::unexpected<Error> failure(std::string message) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)});
            }

            // --- fields ------------------------------------------------------------

            /// The first property of `content` named `name`; null without one.
            const FootprintProperty* propertyOf(const FootprintContent& content, std::string_view name) {
                for (const auto& child : content.items) {
                    if (const auto* property = qicad::getIf<FootprintProperty>(&child); property != nullptr && property->name == name) {
                        return property;
                    }
                }
                return nullptr;
            }

            FootprintProperty* propertyOf(FootprintContent& content, std::string_view name) {
                return const_cast<FootprintProperty*>(propertyOf(std::as_const(content), name));
            }

            /// The names of the properties of `content`, each once, in order.
            std::vector<std::string> fieldNames(const FootprintContent& content) {
                std::vector<std::string> out;
                for (const auto& child : content.items) {
                    if (const auto* property = qicad::getIf<FootprintProperty>(&child);
                        property != nullptr && std::ranges::find(out, property->name) == out.end()) {
                        out.push_back(property->name);
                    }
                }
                return out;
            }

            /// The size and stroke of a new field's text, in millimetres (our convention).
            constexpr double newFieldSize = 1.0;
            constexpr double newFieldThickness = 0.15;

            /// Sets the text of `footprint`'s first property named `name` to
            /// `value`, adding the property as FootprintModification.hpp says when
            /// there is none.
            void setField(FootprintInstanceItem& footprint, const std::string& name, std::string value) {
                if (FootprintProperty* found = propertyOf(footprint.footprint, name)) {
                    found->attributes.text.text = std::move(value);
                    return;
                }
                const bool back = footprint.layer() == "B.Cu";
                FootprintProperty field;
                field.name = name;
                field.attributes.text.text = std::move(value);
                field.attributes.text.font.height = newFieldSize;
                field.attributes.text.font.width = newFieldSize;
                field.attributes.text.font.thickness = newFieldThickness;
                field.attributes.text.hidden = true;
                if (back) {
                    field.attributes.text.justification = Justification{.mirror = true};
                }
                field.attributes.layer = back ? "B.Fab" : "F.Fab";
                field.attributes.uuid = newUuid();
                // After the last property, so that the fields stay together.
                auto& items = footprint.footprint.items;
                auto after = items.begin();
                for (auto at = items.begin(); at != items.end(); ++at) {
                    if (qicad::getIf<FootprintProperty>(&*at) != nullptr) {
                        after = at + 1;
                    }
                }
                items.insert(after, FootprintItem(std::move(field)));
            }

            /// Sets `footprint`'s field `name` to null, as FootprintModification.hpp
            /// says.
            void removeField(FootprintInstanceItem& footprint, const std::string& name) {
                if (name == "Datasheet" || name == "Description") {
                    if (FootprintProperty* found = propertyOf(footprint.footprint, name)) {
                        found->attributes.text.text.clear();
                    }
                    return;
                }
                std::erase_if(footprint.footprint.items, [&](const FootprintItem& child) {
                    const auto* property = qicad::getIf<FootprintProperty>(&child);
                    return property != nullptr && property->name == name;
                });
            }

            // --- attributes --------------------------------------------------------

            /// An attribute and its name.
            struct AttributeEntry {
                std::string_view name;
                Attribute attribute;
            };

            constexpr Attribute textAttribute{ValueType::Text};
            constexpr Attribute fixedText{ValueType::Text, false};
            constexpr Attribute removableText{ValueType::Text, true, true};
            constexpr Attribute numberAttribute{ValueType::Number};
            constexpr Attribute optionalNumber{ValueType::Number, true, true, true};
            constexpr Attribute flagAttribute{ValueType::Boolean};
            constexpr Attribute textsAttribute{ValueType::Array, true, false, false, ValueType::Text};

            /// The attributes of a placed footprint, in the order
            /// footprintAttribute() lists them.
            constexpr AttributeEntry attributeTable[] = {
                {"type", fixedText},
                {"footprint", textAttribute},
                {"library", textAttribute},
                {"name", textAttribute},
                {"layer", textAttribute},
                {"positionX", numberAttribute},
                {"positionY", numberAttribute},
                {"orientation", numberAttribute},
                {"scaleX", numberAttribute},
                {"scaleY", numberAttribute},
                {"locked", flagAttribute},
                {"placed", flagAttribute},
                {"smd", flagAttribute},
                {"throughHole", flagAttribute},
                {"boardOnly", flagAttribute},
                {"excludeFromPositionFiles", flagAttribute},
                {"excludeFromBoM", flagAttribute},
                {"excludeFromSimulation", flagAttribute},
                {"doNotPopulate", flagAttribute},
                {"allowMissingCourtyard", flagAttribute},
                {"allowSolderMaskBridges", flagAttribute},
                {"description", removableText},
                {"keywords", removableText},
                {"height", optionalNumber},
                {"clearance", optionalNumber},
                {"solderMaskMargin", optionalNumber},
                {"solderPasteMargin", optionalNumber},
                {"solderPasteMarginRatio", optionalNumber},
                {"zoneConnection", {ValueType::Text, true, true, true}},
                {"componentClasses", textsAttribute},
                {"models", textsAttribute},
                {"uuid", fixedText},
                {"path", fixedText},
                {"sheetName", fixedText},
                {"sheetFile", fixedText},
            };

            /// The `attr` atom of each flag attribute.
            constexpr std::pair<std::string_view, std::string_view> flagAtoms[] = {
                {"smd", "smd"},
                {"throughHole", "through_hole"},
                {"boardOnly", "board_only"},
                {"excludeFromPositionFiles", "exclude_from_pos_files"},
                {"excludeFromBoM", "exclude_from_bom"},
                {"excludeFromSimulation", "exclude_from_sim"},
                {"doNotPopulate", "dnp"},
                {"allowMissingCourtyard", "allow_missing_courtyard"},
                {"allowSolderMaskBridges", "allow_soldermask_bridges"},
            };

            /// The `attr` atoms a replaced footprint keeps from the board (see
            /// Board::modifyItems()).
            constexpr std::string_view boardAtoms[] = {"board_only", "exclude_from_pos_files", "exclude_from_bom", "exclude_from_sim", "dnp"};

            std::optional<std::string_view> atomOf(std::string_view attribute) {
                const auto* found = std::ranges::find(flagAtoms, attribute, &std::pair<std::string_view, std::string_view>::first);
                return found == std::ranges::end(flagAtoms) ? std::nullopt : std::optional(found->second);
            }

            /// The names of `@zoneConnection`'s values, by PadItem::zoneConnect.
            constexpr std::string_view zoneConnections[] = {"none", "thermal", "solid", "throughHoleThermal"};

            /// The override of a footprint by attribute name.
            std::optional<double> FootprintContent::* overrideOf(std::string_view attribute) {
                if (attribute == "height") {
                    return &FootprintContent::height;
                }
                if (attribute == "clearance") {
                    return &FootprintContent::clearance;
                }
                if (attribute == "solderMaskMargin") {
                    return &FootprintContent::solderMaskMargin;
                }
                if (attribute == "solderPasteMargin") {
                    return &FootprintContent::solderPasteMargin;
                }
                if (attribute == "solderPasteMarginRatio") {
                    return &FootprintContent::solderPasteMarginRatio;
                }
                return nullptr;
            }

            /// The two parts of a library ID, split at its first colon: an empty
            /// library when it has none.
            std::pair<std::string, std::string> splitId(std::string_view id) {
                const std::size_t colon = id.find(':');
                if (colon == std::string_view::npos) {
                    return {std::string(), std::string(id)};
                }
                return {std::string(id.substr(0, colon)), std::string(id.substr(colon + 1))};
            }

            Value textArray(const std::vector<std::string>& elements) {
                ArrayValue out;
                for (const auto& element : elements) {
                    out.elements.emplace_back(element);
                }
                return Value(Indirect<ArrayValue>(std::move(out)));
            }

            std::vector<std::string> modelPaths(const FootprintContent& content) {
                std::vector<std::string> out;
                for (const auto& child : content.items) {
                    if (const auto* model = qicad::getIf<Model3D>(&child)) {
                        out.push_back(model->path);
                    }
                }
                return out;
            }

            Result<Value> attributeValue(const FootprintInstanceItem& footprint, std::string_view attribute) {
                const FootprintContent& content = footprint.footprint;
                const auto number = [](double value) {
                    return Value(Number::of(value));
                };
                if (attribute == "type") {
                    return Value(std::string("FootprintInstance"));
                }
                if (attribute == "footprint") {
                    return Value(content.libraryId);
                }
                if (attribute == "library") {
                    return Value(splitId(content.libraryId).first);
                }
                if (attribute == "name") {
                    return Value(splitId(content.libraryId).second);
                }
                if (attribute == "layer") {
                    return Value(footprint.layer());
                }
                if (attribute == "positionX") {
                    return number(footprint.position().position.x());
                }
                if (attribute == "positionY") {
                    return number(footprint.position().position.y());
                }
                if (attribute == "orientation") {
                    return number(footprint.position().angle.degrees());
                }
                if (attribute == "scaleX") {
                    return number(footprint.scale.x());
                }
                if (attribute == "scaleY") {
                    return number(footprint.scale.y());
                }
                if (attribute == "locked") {
                    return Value(footprint.locked());
                }
                if (attribute == "placed") {
                    return Value(footprint.placed);
                }
                if (const auto atom = atomOf(attribute)) {
                    return Value(std::ranges::find(content.attributes, *atom) != content.attributes.end());
                }
                if (attribute == "description") {
                    return Value(content.description.value_or(""));
                }
                if (attribute == "keywords") {
                    return Value(content.tags.value_or(""));
                }
                if (const auto member = overrideOf(attribute)) {
                    const auto& value = content.*member;
                    return value ? number(*value) : Value(NullValue{});
                }
                if (attribute == "zoneConnection") {
                    const auto& value = content.zoneConnect;
                    if (!value || *value < 0) {
                        return Value(NullValue{});
                    }
                    if (*value >= static_cast<std::int64_t>(std::size(zoneConnections))) {
                        return failure(std::format("its zone connection, {}, is none this library knows", *value));
                    }
                    return Value(std::string(zoneConnections[*value]));
                }
                if (attribute == "componentClasses") {
                    return textArray(content.componentClasses);
                }
                if (attribute == "models") {
                    return textArray(modelPaths(content));
                }
                if (attribute == "uuid") {
                    return Value(footprint.uuid() ? footprint.uuid()->str() : std::string());
                }
                if (attribute == "path") {
                    return Value(footprint.path.value_or(""));
                }
                if (attribute == "sheetName") {
                    return Value(footprint.sheetname.value_or(""));
                }
                if (attribute == "sheetFile") {
                    return Value(footprint.sheetfile.value_or(""));
                }
                return failure(std::format("there is no attribute @{}", attribute));
            }

            // --- pads --------------------------------------------------------------

            /// The footprint pad function `function` reads; fails for a subject
            /// that is not one.
            Result<const FootprintUse*> useOf(const modification::Subject& subject, std::string_view function) {
                const auto* use = dynamic_cast<const FootprintUse*>(&subject);
                if (use == nullptr || use->footprint == nullptr) {
                    return failure(std::format("{} reads placed footprints (FootprintUse), and this is not one", function));
                }
                return use;
            }

            /// The first pad of `footprint` numbered `number`.
            Result<const PadItem*> padOf(const FootprintInstanceItem& footprint, const std::string& number, std::string_view function) {
                for (const auto& child : footprint.footprint.items) {
                    if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->number == number) {
                        return pad;
                    }
                }
                return failure(std::format("{}: the footprint has no pad numbered '{}'", function, number));
            }

            modification::LanguageFunction padFunction(std::string name, std::function<Result<Value>(const FootprintUse&, const PadItem&)> give) {
                const std::string function = name;
                return {
                    std::move(name),
                    {ValueType::Text},
                    1,
                    1,
                    ValueType::Text,
                    [function, give = std::move(give)](const modification::Subject& subject, const std::vector<Value>& values, bool) -> Result<Value> {
                        const auto use = useOf(subject, function);
                        if (!use) {
                            return std::unexpected(use.error());
                        }
                        auto pad = padOf(*(*use)->footprint, modification::textOf(values[0]), function);
                        if (!pad) {
                            return std::unexpected(std::move(pad.error()));
                        }
                        return give(**use, **pad);
                    }};
            }

            /// What every pad gives, each once, in pad order, empty ones left out.
            modification::LanguageFunction padsFunction(std::string name, std::string (*give)(const PadItem&)) {
                const std::string function = name;
                return {
                    std::move(name),
                    {ValueType::Text},
                    0,
                    0,
                    ValueType::Array,
                    [function, give](const modification::Subject& subject, const std::vector<Value>&, bool) -> Result<Value> {
                        const auto use = useOf(subject, function);
                        if (!use) {
                            return std::unexpected(use.error());
                        }
                        std::vector<std::string> out;
                        for (const auto& child : (*use)->footprint->footprint.items) {
                            if (const auto* pad = qicad::getIf<PadItem>(&child)) {
                                if (std::string value = give(*pad); !value.empty() && std::ranges::find(out, value) == out.end()) {
                                    out.push_back(std::move(value));
                                }
                            }
                        }
                        return textArray(out);
                    }};
            }

            std::string netOf(const PadItem& pad) {
                return pad.net ? pad.net->name : std::string();
            }

            // --- changing ----------------------------------------------------------

            /// Whether `pad` has copper.
            bool hasCopper(const PadItem& pad) {
                return std::ranges::any_of(pad.layers, [](const std::string& layer) { return layer.find(".Cu") != std::string::npos; });
            }

            /// Gives `child` (of any kind) a new UUID if it has one, recording
            /// the old one's in `remap`.
            template <class T>
            void renewUuid(T& child, std::map<Uuid, Uuid>& remap) {
                const auto renew = [&](std::optional<Uuid>& uuid) {
                    if (uuid) {
                        const Uuid fresh = newUuid();
                        remap[*uuid] = fresh;
                        uuid = fresh;
                    }
                };
                if constexpr (requires { child.uuid(); }) {
                    renew(child.uuid());
                } else if constexpr (requires { child.attributes.uuid; }) {
                    renew(child.attributes.uuid);
                } else if constexpr (requires { child.uuid; }) {
                    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(child.uuid)>, Uuid>) {
                        const Uuid fresh = newUuid();
                        remap[child.uuid] = fresh;
                        child.uuid = fresh;
                    } else {
                        renew(child.uuid);
                    }
                }
            }

            /// The UUID of `child`, if it has one.
            std::optional<Uuid> uuidOf(const FootprintItem& child) {
                return qicad::visit(
                    [](const auto& each) -> std::optional<Uuid> {
                        if constexpr (requires { each.attributes.uuid; }) {
                            return each.attributes.uuid;
                        } else {
                            const Uuid* uuid = detail::uuidOf(each);
                            return uuid != nullptr ? std::optional(*uuid) : std::nullopt;
                        }
                    },
                    child);
            }

            /// Flips `footprint`, which is in no list, to the other side about its
            /// origin, as `board` flips items.
            void flipped(Mutable<Board>& board, FootprintInstanceItem& footprint) {
                footprint.id = ItemId{};
                std::vector<Item> one{Item(FootprintInstanceItemPtr(footprint))};
                board.flipItems(one, Axis::vertical(footprint.position().position));
                footprint = qicad::get<FootprintInstanceItem>(one[0]);
            }

            /// What changing a footprint needs besides it.
            struct Changing {
                Mutable<Board>& board;
                const Environment& environment;
                /// The footprint as messages name it.
                std::string named;
                std::vector<Error>& warnings;
            };

            /// The UUIDs the design rule exclusions of `environment`'s project name.
            std::set<Uuid> excludedItems(const Environment& environment) {
                std::set<Uuid> out;
                const Project* project = environment.project;
                if (project == nullptr || !project->boardSettings() || !project->boardSettings()->designSettings) {
                    return out;
                }
                const auto& exclusions = project->boardSettings()->designSettings->drcExclusions;
                if (!exclusions || !exclusions->is_array()) {
                    return out;
                }
                for (const Json& entry : *exclusions) {
                    if (const auto exclusion = drc::decodeExclusion(entry)) {
                        out.insert(exclusion->marker.items.begin(), exclusion->marker.items.end());
                    }
                }
                return out;
            }

            /// `old`, on the front, with the content of `definition`, library ID
            /// `id`, as Board::modifyItems() replaces it.
            FootprintInstanceItem replacedFootprint(const FootprintInstanceItem& old, const Footprint& definition, const std::string& id,
                                                    const Changing& changing) {
                FootprintInstanceItem out = old;
                FootprintContent content = definition.content();
                const FootprintContent& before = old.footprint;
                content.libraryId = id;
                content.version = before.version;
                content.generator = before.generator;
                content.leadingComments.clear();
                content.trailingComments.clear();
                content.zoneFills.clear();
                content.componentClasses = before.componentClasses;
                const auto boardAtom = [](const std::string& atom) {
                    return std::ranges::find(boardAtoms, atom) != std::ranges::end(boardAtoms);
                };
                std::erase_if(content.attributes, boardAtom);
                for (const auto& atom : before.attributes) {
                    if (boardAtom(atom) && std::ranges::find(content.attributes, atom) == content.attributes.end()) {
                        content.attributes.push_back(atom);
                    }
                }

                // The old pads by number, in order.
                std::map<std::string, std::vector<const PadItem*>> oldPads;
                for (const auto& child : before.items) {
                    if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && !pad->number.empty()) {
                        oldPads[pad->number].push_back(pad);
                    }
                }
                std::map<std::string, std::size_t> taken;
                std::set<const PadItem*> matched;
                std::set<Uuid> kept;
                std::map<Uuid, Uuid> remap;

                std::vector<FootprintItem> fields;
                std::vector<FootprintItem> others;
                std::vector<const FootprintProperty*> libraryFields;
                for (const auto& child : content.items) {
                    if (const auto* property = qicad::getIf<FootprintProperty>(&child)) {
                        libraryFields.push_back(property);
                    }
                }
                std::vector<bool> used(libraryFields.size(), false);
                for (const auto& child : before.items) {
                    const auto* property = qicad::getIf<FootprintProperty>(&child);
                    if (property == nullptr) {
                        continue;
                    }
                    if (property->attributes.uuid) {
                        kept.insert(*property->attributes.uuid);
                    }
                    std::size_t at = 0;
                    while (at < libraryFields.size() && (used[at] || libraryFields[at]->name != property->name)) {
                        ++at;
                    }
                    if (at == libraryFields.size()) {
                        fields.emplace_back(*property);
                        continue;
                    }
                    used[at] = true;
                    FootprintProperty field = *libraryFields[at];
                    field.attributes.text.text = property->attributes.text.text;
                    field.attributes.uuid = property->attributes.uuid;
                    fields.emplace_back(std::move(field));
                }
                for (std::size_t at = 0; at < libraryFields.size(); ++at) {
                    if (!used[at]) {
                        FootprintProperty field = *libraryFields[at];
                        field.attributes.uuid = field.attributes.uuid ? std::optional(newUuid()) : std::nullopt;
                        fields.emplace_back(std::move(field));
                    }
                }
                for (const auto& child : content.items) {
                    if (qicad::getIf<FootprintProperty>(&child) != nullptr || qicad::getIf<FootprintVariant>(&child) != nullptr) {
                        continue;
                    }
                    FootprintItem made = child;
                    if (auto* pad = qicad::getIf<PadItem>(&made)) {
                        const PadItem* match = nullptr;
                        if (!pad->number.empty()) {
                            const auto found = oldPads.find(pad->number);
                            std::size_t& next = taken[pad->number];
                            if (found != oldPads.end() && next < found->second.size()) {
                                match = found->second[next];
                            }
                            ++next;
                        }
                        if (match != nullptr) {
                            matched.insert(match);
                            pad->net = hasCopper(*pad) ? match->net : std::nullopt;
                            pad->pinFunction = match->pinFunction;
                            pad->pinType = match->pinType;
                            if (pad->uuid() && match->uuid()) {
                                remap[*pad->uuid()] = *match->uuid();
                            }
                            pad->uuid() = match->uuid();
                            if (match->uuid()) {
                                kept.insert(*match->uuid());
                            }
                        } else {
                            pad->net.reset();
                            pad->pinFunction.reset();
                            pad->pinType.reset();
                            renewUuid(*pad, remap);
                        }
                    } else {
                        qicad::visit(
                            [&](auto& each) {
                                if constexpr (requires { each.net = std::nullopt; }) {
                                    each.net = std::nullopt;
                                }
                                renewUuid(each, remap);
                            },
                            made);
                    }
                    others.push_back(std::move(made));
                }
                // Groups and constraints follow their members.
                const auto follow = [&](Uuid& uuid) {
                    if (const auto found = remap.find(uuid); found != remap.end()) {
                        uuid = found->second;
                    }
                };
                for (auto& child : others) {
                    if (auto* group = qicad::getIf<GroupItem>(&child)) {
                        std::ranges::for_each(group->members, follow);
                    } else if (auto* constraint = qicad::getIf<ConstraintItem>(&child)) {
                        for (auto& member : constraint->members) {
                            follow(member.item);
                        }
                    }
                }
                content.items = std::move(fields);
                content.items.insert(content.items.end(), std::make_move_iterator(others.begin()), std::make_move_iterator(others.end()));
                for (const auto& child : before.items) {
                    if (qicad::getIf<FootprintVariant>(&child) != nullptr) {
                        content.items.push_back(child);
                    }
                }

                for (const auto& child : before.items) {
                    if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && !matched.contains(pad) && pad->net && !pad->net->name.empty()) {
                        changing.warnings.push_back(Error{
                            ErrorCode::InvalidArgument,
                            std::format("{}: pad '{}', on net {}, has no counterpart in {}, so is gone", changing.named, pad->number, pad->net->name, id)});
                    }
                }
                const std::set<Uuid> excluded = excludedItems(changing.environment);
                for (const auto& child : before.items) {
                    if (const auto uuid = uuidOf(child); uuid && !kept.contains(*uuid) && excluded.contains(*uuid)) {
                        changing.warnings.push_back(Error{
                            ErrorCode::InvalidArgument,
                            std::format("{}: a design rule exclusion names a child replacing the footprint does not keep ({}), so no longer applies",
                                        changing.named, uuid->str())});
                    }
                }

                out.footprint = std::move(content);
                out.unresolvedFrame.reset();
                return out;
            }

            /// `value`, an attribute's value, as a number.
            double numberOf(const Value& value) {
                return std::get<Number>(value).value;
            }

            /// `value`, an array of text.
            std::vector<std::string> textsOf(const Value& value) {
                std::vector<std::string> out;
                for (const auto& element : qicad::get<ArrayValue>(value).elements) {
                    out.push_back(std::get<std::string>(element));
                }
                return out;
            }

            /// Whether the file `path`, a `kicad-embed://NAME` URI, names is
            /// embedded in `content` or `board`; true for another path.
            bool embedded(const std::string& path, const FootprintContent& content, const Board& board) {
                constexpr std::string_view scheme = "kicad-embed://";
                if (!path.starts_with(scheme)) {
                    return true;
                }
                const std::string name = path.substr(scheme.size());
                const auto holds = [&](const std::vector<EmbeddedFileEntry>& files) {
                    return std::ranges::any_of(files, [&](const EmbeddedFileEntry& entry) {
                        const auto* file = std::get_if<EmbeddedFile>(&entry);
                        return file != nullptr && file->name == name;
                    });
                };
                return holds(content.embeddedFiles) || holds(board.embeddedFiles());
            }

            /// Sets the models of `content` to `paths`, as footprintAttribute() says.
            Result<void> setModels(FootprintContent& content, const std::vector<std::string>& paths, const Board& board) {
                for (const auto& path : paths) {
                    if (!embedded(path, content, board)) {
                        return failure(std::format("setting @models: {} names a file neither the footprint nor the board embeds", path));
                    }
                }
                std::size_t at = 0;
                std::size_t last = content.items.size();
                for (std::size_t i = 0; i < content.items.size();) {
                    auto* model = qicad::getIf<Model3D>(&content.items[i]);
                    if (model == nullptr) {
                        ++i;
                        continue;
                    }
                    if (at == paths.size()) {
                        content.items.erase(content.items.begin() + static_cast<std::ptrdiff_t>(i));
                        continue;
                    }
                    model->path = paths[at++];
                    last = ++i;
                }
                for (; at < paths.size(); ++at) {
                    content.items.insert(content.items.begin() + static_cast<std::ptrdiff_t>(last), FootprintItem(Model3D{.path = paths[at]}));
                    ++last;
                }
                return {};
            }

            /// The attribute assignments of `made` that are not the replacement, nor
            /// the side, made on `footprint`.
            Result<void> setAttributes(FootprintInstanceItem& footprint, const modification::Assignments& made, const Board& board) {
                FootprintContent& content = footprint.footprint;
                geo::RigidTransform position = footprint.position();
                bool moved = false;
                for (const auto& [attribute, value] : made.attributes) {
                    const bool null = std::holds_alternative<NullValue>(value);
                    if (attribute == "positionX" || attribute == "positionY") {
                        Point2d at = position.position;
                        at = attribute == "positionX" ? Point2d{numberOf(value), at.y()} : Point2d{at.x(), numberOf(value)};
                        position = geo::RigidTransform(at, position.angle);
                        moved = true;
                    } else if (attribute == "orientation") {
                        position = geo::RigidTransform(position.position, Angled::degrees(numberOf(value)));
                        moved = true;
                    } else if (attribute == "scaleX" || attribute == "scaleY") {
                        const double scale = numberOf(value);
                        if (scale == 0.0) {
                            return failure(std::format("setting @{}: a footprint's scale cannot be 0", attribute));
                        }
                        footprint.scale = attribute == "scaleX" ? Vector2d{scale, footprint.scale.y()} : Vector2d{footprint.scale.x(), scale};
                        moved = true;
                    } else if (attribute == "locked") {
                        footprint.locked() = std::get<bool>(value);
                    } else if (attribute == "placed") {
                        footprint.placed = std::get<bool>(value);
                    } else if (const auto atom = atomOf(attribute)) {
                        const auto found = std::ranges::find(content.attributes, *atom);
                        if (std::get<bool>(value) && found == content.attributes.end()) {
                            content.attributes.emplace_back(*atom);
                        } else if (!std::get<bool>(value)) {
                            std::erase(content.attributes, std::string(*atom));
                        }
                    } else if (attribute == "description" || attribute == "keywords") {
                        (attribute == "description" ? content.description : content.tags) = null ? std::nullopt : std::optional(std::get<std::string>(value));
                    } else if (const auto member = overrideOf(attribute)) {
                        content.*member = null ? std::nullopt : std::optional(numberOf(value));
                    } else if (attribute == "zoneConnection") {
                        if (null) {
                            content.zoneConnect.reset();
                            continue;
                        }
                        const auto& name = std::get<std::string>(value);
                        const auto* found = std::ranges::find(zoneConnections, name);
                        if (found == std::ranges::end(zoneConnections)) {
                            return failure(std::format("setting @zoneConnection: '{}' is none of none, thermal, solid and throughHoleThermal", name));
                        }
                        content.zoneConnect = found - std::ranges::begin(zoneConnections);
                    } else if (attribute == "componentClasses") {
                        std::vector<std::string> classes = textsOf(value);
                        std::ranges::sort(classes);
                        classes.erase(std::ranges::unique(classes).begin(), classes.end());
                        content.componentClasses = std::move(classes);
                    } else if (attribute == "models") {
                        if (auto set = setModels(content, textsOf(value), board); !set) {
                            return set;
                        }
                    }
                }
                if (moved) {
                    if (footprint.unresolvedFrame) {
                        return failure("it holds children read in a legacy frame that cannot be moved, so it cannot be moved, turned or scaled");
                    }
                    const Angled change = position.angle - footprint.position().angle;
                    footprint.setPosition(position);
                    if (change != Angled{} && detail::turnsByQuarters(board.version(), content.version)) {
                        // Each edit turns a picture by quarters, as in KiCad 10: what is over is taken off.
                        const Angled over = change - Angled::degrees(90.0 * detail::pictureTurn(change));
                        for (auto& child : content.items) {
                            if (auto* image = qicad::getIf<ImageItem>(&child)) {
                                image->setPosition(geo::RigidTransform(image->position().position, (image->position().angle - over).normalised()));
                            }
                        }
                    }
                }
                return {};
            }

            /// `old` with `made` made, as Board::modifyItems() makes it.
            Result<FootprintInstanceItem> transformedFootprint(const FootprintInstanceItem& old, const modification::Assignments& made,
                                                               const Changing& changing) {
                const auto valueOf = [&](std::string_view name) -> const Value* {
                    const auto found = std::ranges::find(made.attributes, name, &modification::AttributeAssignment::attribute);
                    return found == made.attributes.end() ? nullptr : &found->value;
                };
                std::optional<std::string> side;
                if (const Value* layer = valueOf("layer")) {
                    side = std::get<std::string>(*layer);
                    if (*side != "F.Cu" && *side != "B.Cu") {
                        return failure(std::format("setting @layer: a footprint is on F.Cu or B.Cu, not {}", *side));
                    }
                }
                FootprintInstanceItem footprint = old;
                const auto [library, name] = splitId(old.footprint.libraryId);
                std::optional<std::string> id;
                if (const Value* whole = valueOf("footprint")) {
                    id = std::get<std::string>(*whole);
                } else if (const Value* first = valueOf("library")) {
                    id = std::get<std::string>(*first) + ":" + name;
                } else if (const Value* second = valueOf("name")) {
                    id = library.empty() ? std::get<std::string>(*second) : library + ":" + std::get<std::string>(*second);
                }
                if (id) {
                    if (!changing.environment.footprintLibraries) {
                        return failure(std::format("replacing it with {} needs footprint libraries, and there are none", *id));
                    }
                    const auto found = changing.environment.footprintLibraries->find(*id);
                    if (!found) {
                        return failure(std::format("replacing it with {}: {}", *id, found.error().message));
                    }
                    const bool back = old.layer() == "B.Cu";
                    if (old.unresolvedFrame && back) {
                        return failure("it holds children read in a legacy frame that cannot be moved, so it cannot be replaced on the back");
                    }
                    FootprintInstanceItem front = old;
                    if (back) {
                        flipped(changing.board, front);
                    }
                    footprint = replacedFootprint(front, **found, *id, changing);
                    if (back) {
                        flipped(changing.board, footprint);
                    }
                }
                if (auto set = setAttributes(footprint, made, changing.board.document()); !set) {
                    return std::unexpected(std::move(set.error()));
                }
                for (const auto& [field, value] : made.fields) {
                    if (value) {
                        setField(footprint, field, *value);
                    } else {
                        removeField(footprint, field);
                    }
                }
                if (side && *side != footprint.layer()) {
                    if (footprint.unresolvedFrame) {
                        return failure("it holds children read in a legacy frame that cannot be moved, so it cannot be flipped");
                    }
                    flipped(changing.board, footprint);
                }
                footprint.id = old.id;
                return footprint;
            }

            /// How a footprint is named in a message: by its reference, else its UUID.
            std::string named(const FootprintInstanceItem& footprint) {
                if (const auto* reference = propertyOf(footprint.footprint, "Reference"); reference != nullptr && !reference->attributes.text.text.empty()) {
                    return reference->attributes.text.text;
                }
                return footprint.uuid() ? "the footprint " + footprint.uuid()->str() : std::string("a footprint without a reference or UUID");
            }

            /// What changed between `before` and `after`, as
            /// ItemModificationReport::changes lists it.
            void recordChanges(const FootprintInstanceItem& before, const FootprintInstanceItem& after, std::vector<ItemChange>& changes) {
                const FootprintUse was(before);
                const FootprintUse is(after);
                const std::string reference = was.field("Reference", true);
                const auto shown = [](const Result<Value>& value) -> std::optional<std::string> {
                    if (!value || std::holds_alternative<NullValue>(*value)) {
                        return std::nullopt;
                    }
                    return modification::textOf(*value);
                };
                for (const AttributeEntry& entry : attributeTable) {
                    auto old = shown(was.attribute(entry.name));
                    auto made = shown(is.attribute(entry.name));
                    if (old != made) {
                        changes.push_back({"FootprintInstance", before.uuid(), reference, "@" + std::string(entry.name), std::move(old), std::move(made)});
                    }
                }
                std::vector<std::string> names = fieldNames(before.footprint);
                for (const auto& name : fieldNames(after.footprint)) {
                    if (std::ranges::find(names, name) == names.end()) {
                        names.push_back(name);
                    }
                }
                for (const auto& name : names) {
                    const auto* old = propertyOf(before.footprint, name);
                    const auto* made = propertyOf(after.footprint, name);
                    auto oldText = old != nullptr ? std::optional(old->attributes.text.text) : std::nullopt;
                    auto madeText = made != nullptr ? std::optional(made->attributes.text.text) : std::nullopt;
                    if (oldText != madeText) {
                        changes.push_back({"FootprintInstance", before.uuid(), reference, name, std::move(oldText), std::move(madeText)});
                    }
                }
            }

        }  // namespace

        std::string FootprintUse::field(std::string_view name, bool literal) const {
            const auto* property = propertyOf(footprint->footprint, name);
            if (property == nullptr) {
                return {};
            }
            const std::string& text = property->attributes.text.text;
            return literal || environment == nullptr ? text : environment->shownText(text);
        }

        Result<Value> FootprintUse::attribute(std::string_view attribute) const {
            if (std::ranges::find(attributeTable, attribute, &AttributeEntry::name) == std::ranges::end(attributeTable)) {
                return Value(NullValue{});
            }
            return attributeValue(*footprint, attribute);
        }

        const modification::Language* FootprintUse::language() const {
            return &footprintLanguage();
        }

        const modification::Language& footprintLanguage() {
            static const modification::Language language = [] {
                modification::Language out;
                out.subject = "footprint";
                for (const AttributeEntry& entry : attributeTable) {
                    out.attributes.push_back({std::string(entry.name), entry.attribute});
                }
                out.functions.push_back(padsFunction("padNumbers", [](const PadItem& pad) { return pad.number; }));
                out.functions.push_back(padsFunction("connectedNets", netOf));
                out.functions.push_back(padFunction("padNet", [](const FootprintUse&, const PadItem& pad) -> Result<Value> { return Value(netOf(pad)); }));
                out.functions.push_back(
                    padFunction("pinFunction", [](const FootprintUse&, const PadItem& pad) -> Result<Value> { return Value(pad.pinFunction.value_or("")); }));
                out.functions.push_back(
                    padFunction("pinType", [](const FootprintUse&, const PadItem& pad) -> Result<Value> { return Value(pad.pinType.value_or("")); }));
                out.functions.push_back(padFunction("netClass", [](const FootprintUse& use, const PadItem& pad) -> Result<Value> {
                    if (use.project == nullptr) {
                        return failure("netClass reads the project's net settings, and there is no project");
                    }
                    return Value(use.project->effectiveNetClassName(pad.net.value_or(NetName{})));
                }));
                out.requiredFields = {"Reference", "Value"};
                out.exclusive.push_back({{"footprint", "library", "name"}, "replace the footprint"});
                return out;
            }();
            return language;
        }

        std::optional<modification::Attribute> footprintAttribute(std::string_view attribute) {
            const auto* found = std::ranges::find(attributeTable, attribute, &AttributeEntry::name);
            return found == std::ranges::end(attributeTable) ? std::nullopt : std::optional(found->attribute);
        }

        Result<Value> evaluate(const modification::Expression& expression, const FootprintUse& use) {
            return modification::evaluate(expression, use, footprintLanguage());
        }

        Result<bool> matches(const modification::Predicate& predicate, const FootprintUse& use) {
            return modification::matches(predicate, use, footprintLanguage());
        }

        Result<modification::Assignments> assignments(const modification::Transform& transform, const FootprintUse& use) {
            return modification::assignments(transform, use, footprintLanguage());
        }

        Result<modification::Predicate> parseFootprintPredicate(std::string_view text) {
            return modification::parsePredicate(text, footprintLanguage());
        }

        Result<modification::Transform> parseFootprintTransform(std::string_view text) {
            return modification::parseTransform(text, footprintLanguage());
        }

    }  // namespace board

    namespace detail {

        Result<board::FootprintInstanceItem> replacedFootprint(Mutable<Board>& board, const Environment& environment, const board::FootprintInstanceItem& old,
                                                               const Footprint& definition, const std::string& id, const std::string& named,
                                                               std::vector<Error>& warnings) {
            const bool back = old.layer() == "B.Cu";
            if (old.unresolvedFrame && back) {
                return std::unexpected(Error{ErrorCode::InvalidArgument,
                                             named + ": it holds children read in a legacy frame that cannot be moved, so it cannot be replaced on the back"});
            }
            const board::Changing changing{board, environment, named, warnings};
            board::FootprintInstanceItem front = old;
            if (back) {
                board::flipped(board, front);
            }
            board::FootprintInstanceItem out = board::replacedFootprint(front, definition, id, changing);
            if (back) {
                board::flipped(board, out);
            }
            out.id = old.id;
            return out;
        }

        const board::FootprintProperty* footprintField(const board::FootprintContent& content, std::string_view name) {
            return board::propertyOf(content, name);
        }

        std::vector<std::string> footprintFieldNames(const board::FootprintContent& content) {
            return board::fieldNames(content);
        }

        void setFootprintField(board::FootprintInstanceItem& footprint, const std::string& name, std::string value) {
            board::setField(footprint, name, std::move(value));
        }

        void removeFootprintField(board::FootprintInstanceItem& footprint, const std::string& name) {
            std::erase_if(footprint.footprint.items, [&](const board::FootprintItem& child) {
                const auto* property = qicad::getIf<board::FootprintProperty>(&child);
                return property != nullptr && property->name == name;
            });
        }

        bool padHasCopper(const board::PadItem& pad) {
            return board::hasCopper(pad);
        }

        std::string footprintName(const board::FootprintInstanceItem& footprint) {
            return board::named(footprint);
        }

    }  // namespace detail


    Result<board::ItemModificationReport> Board::modifyItems(const Environment& environment, const modification::Predicate& predicate,
                                                            const modification::Transform& transform) {
        const auto& language = board::itemLanguage();
        auto test = modification::compile(predicate, language);
        if (!test) {
            return std::unexpected(std::move(test.error()));
        }
        Environment shown = environment;
        shown.board = this;

        // What a message calls the item at `at`.
        const auto describe = [&](const board::Item& item) {
            if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                return board::named(*footprint);
            }
            const std::string type(board::itemTypeName(static_cast<board::ItemType>(item.index())));
            const std::string name = detail::boardItemName(item);
            if (!name.empty()) {
                return std::format("the {} {}", type, name);
            }
            const Uuid* uuid = detail::uuidOf(item);
            return uuid != nullptr ? std::format("the {} {}", type, uuid->str()) : std::format("a {} without a UUID", type);
        };

        // The items chosen, by index among the items.
        struct Chosen {
            std::size_t at;
            modification::Assignments made;
        };

        std::vector<Chosen> chosen;
        // The fields and text of footprints chosen, by the footprint's index.
        struct ChosenChild {
            std::size_t child;
            modification::Assignments made;
        };
        std::map<std::size_t, std::vector<ChosenChild>> children;
        std::size_t childrenMatched = 0;
        for (std::size_t at = 0; at < items().size(); ++at) {
            const board::Item& item = items()[at];
            const auto named = [&](const Error& error) {
                return std::unexpected(Error{error.code, std::format("{}: {}", describe(item), error.message)});
            };
            std::optional<Environment> scope;
            std::unique_ptr<modification::Subject> use;
            if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                scope = detail::footprintScope(*footprint, shown);
                use = std::make_unique<board::FootprintUse>(*footprint, scope ? &*scope : nullptr, environment.project);
            } else {
                auto each = std::make_unique<board::ItemUse>(item, &shown, environment.project);
                each->board = this;
                use = std::move(each);
            }
            auto passes = (*test)(*use);
            if (!passes) {
                return named(passes.error());
            }
            if (*passes) {
                auto made = modification::assignments(transform, *use, language);
                if (!made) {
                    return named(made.error());
                }
                chosen.push_back({at, std::move(*made)});
            }
            // Its fields and text, items of their own.
            const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item);
            if (footprint == nullptr) {
                continue;
            }
            for (std::size_t child = 0; child < footprint->footprint.items.size(); ++child) {
                const auto type = board::footprintChildTypeName(footprint->footprint.items[child]);
                if (!type) {
                    continue;
                }
                const board::FootprintChildUse childUse(*footprint, child, use.get(), this);
                const auto childNamed = [&](const Error& error) {
                    return std::unexpected(Error{error.code, std::format("{}, its {} {}: {}", describe(item), *type == "FootprintField" ? "field" : "text",
                                                                         detail::footprintChildName(footprint->footprint.items[child]), error.message)});
                };
                auto childPasses = (*test)(childUse);
                if (!childPasses) {
                    return childNamed(childPasses.error());
                }
                if (!*childPasses) {
                    continue;
                }
                auto made = modification::assignments(transform, childUse, language);
                if (!made) {
                    return childNamed(made.error());
                }
                children[at].push_back({child, std::move(*made)});
                ++childrenMatched;
            }
        }

        board::ItemModificationReport report;
        report.matched = chosen.size() + childrenMatched;
        std::vector<std::size_t> renamed;
        const std::vector<ItemId> ids = itemIds();
        auto done = transaction("Modify items", [&](Mutable<Board>& m) -> Result<void> {
            std::map<std::size_t, board::Item> results;
            std::vector<detail::GroupMove> moves;
            for (const Chosen& each : chosen) {
                const board::Item& item = items()[each.at];
                const std::string named = describe(item);
                const std::size_t noted = report.changes.size();
                if (const auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    const board::Changing changing{m, environment, named, report.warnings};
                    auto made = board::transformedFootprint(*footprint, each.made, changing);
                    if (!made) {
                        return std::unexpected(Error{made.error().code, std::format("{}: {}", named, made.error().message)});
                    }
                    if (*made == *footprint) {
                        continue;
                    }
                    board::recordChanges(*footprint, *made, report.changes);
                    if (std::ranges::any_of(report.changes.begin() + static_cast<std::ptrdiff_t>(noted), report.changes.end(),
                                            [](const board::ItemChange& change) { return change.field == "Reference"; })) {
                        renamed.push_back(each.at);
                    }
                    ++report.changed;
                    results.insert_or_assign(each.at, board::Item(board::FootprintInstanceItemPtr(std::move(*made))));
                    continue;
                }
                board::ItemUse use(item, &shown, environment.project);
                use.board = this;
                auto made = detail::changedBoardItem(use, each.made);
                if (!made) {
                    return std::unexpected(Error{made.error().code, std::format("{}: {}", named, made.error().message)});
                }
                const Uuid* uuid = detail::uuidOf(item);
                const std::string type(board::itemTypeName(static_cast<board::ItemType>(item.index())));
                const auto note = [&](const std::string& field, std::optional<std::string> before, std::optional<std::string> after) {
                    report.changes.push_back({type, uuid != nullptr ? std::optional(*uuid) : std::nullopt, detail::boardItemName(item), field, std::move(before),
                                              std::move(after)});
                };
                board::ItemUse after(made->item, &shown, environment.project);
                after.board = this;
                detail::boardItemChanges(use, after, note);
                if (!made->moves.empty()) {
                    // A group's box changes as its members move, which they do
                    // later: what it is set to is noted.
                    for (const auto& [attribute, value] : each.made.attributes) {
                        const bool moving = attribute == "startX" || attribute == "startY" || attribute == "centreX" || attribute == "centreY";
                        const auto was = use.attribute(attribute);
                        if (moving && was && !(*was == value)) {
                            note("@" + attribute, modification::textOf(*was), modification::textOf(value));
                        }
                    }
                    moves.insert(moves.end(), made->moves.begin(), made->moves.end());
                }
                if (report.changes.size() > noted) {
                    ++report.changed;
                }
                if (made->item != item) {
                    results.insert_or_assign(each.at, std::move(made->item));
                }
            }

            // Groups' members move, as they are once changed.
            for (const detail::GroupMove& move : moves) {
                std::set<Uuid> visited;
                std::vector<Uuid> pending(move.members.begin(), move.members.end());
                while (!pending.empty()) {
                    const Uuid member = pending.back();
                    pending.pop_back();
                    if (!visited.insert(member).second) {
                        continue;
                    }
                    for (std::size_t at = 0; at < items().size(); ++at) {
                        const Uuid* uuid = detail::uuidOf(items()[at]);
                        if (uuid == nullptr || *uuid != member) {
                            continue;
                        }
                        if (const auto* group = qicad::getIf<GroupItem>(&items()[at])) {
                            pending.insert(pending.end(), group->members.begin(), group->members.end());
                            continue;
                        }
                        if (const auto* generated = qicad::getIf<board::GeneratedItem>(&items()[at])) {
                            pending.insert(pending.end(), generated->members.begin(), generated->members.end());
                            continue;
                        }
                        const auto found = results.find(at);
                        const board::Item& was = found != results.end() ? found->second : items()[at];
                        auto moved = detail::movedBoardItem(was, move.delta);
                        if (!moved) {
                            return std::unexpected(Error{moved.error().code, std::format("{}: {}", describe(items()[at]), moved.error().message)});
                        }
                        results.insert_or_assign(at, std::move(*moved));
                    }
                }
            }

            // Footprints' fields and text, in the footprints as changed: a
            // field found by its name (the nth of that name), text by its UUID
            // or else its place.
            for (const auto& [at, list] : children) {
                const auto& original = qicad::get<board::FootprintInstanceItem>(items()[at]);
                const auto found = results.find(at);
                board::FootprintInstanceItem changed =
                    found != results.end() ? qicad::get<board::FootprintInstanceItem>(found->second) : original;
                const std::string reference = board::FootprintUse(original).field("Reference", true);
                bool any = false;
                for (const ChosenChild& each : list) {
                    const board::FootprintItem& was = original.footprint.items[each.child];
                    std::optional<std::size_t> into;
                    if (const auto* property = std::get_if<board::FootprintProperty>(&was)) {
                        const auto nth = std::ranges::count_if(original.footprint.items.begin(),
                                                               original.footprint.items.begin() + static_cast<std::ptrdiff_t>(each.child), [&](const auto& other) {
                                                                   const auto* p = std::get_if<board::FootprintProperty>(&other);
                                                                   return p != nullptr && p->name == property->name;
                                                               });
                        std::ptrdiff_t seen = 0;
                        for (std::size_t n = 0; n < changed.footprint.items.size() && !into; ++n) {
                            const auto* p = std::get_if<board::FootprintProperty>(&changed.footprint.items[n]);
                            if (p != nullptr && p->name == property->name && seen++ == nth) {
                                into = n;
                            }
                        }
                    } else {
                        const auto& text = std::get<board::FootprintText>(was);
                        for (std::size_t n = 0; n < changed.footprint.items.size() && !into; ++n) {
                            const auto* t = std::get_if<board::FootprintText>(&changed.footprint.items[n]);
                            if (t != nullptr && (text.attributes.uuid ? t->attributes.uuid == text.attributes.uuid
                                                                      : n == each.child && t->role == text.role)) {
                                into = n;
                            }
                        }
                    }
                    const std::string childName = detail::footprintChildName(was);
                    const std::string named = std::format("{}, its {} {}", describe(items()[at]),
                                                          std::holds_alternative<board::FootprintText>(was) &&
                                                                  std::get<board::FootprintText>(was).role == board::TextRole::User
                                                              ? "text"
                                                              : "field",
                                                          childName);
                    if (!into) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::format("{}: it is gone from the footprint as changed", named)});
                    }
                    const board::FootprintChildUse use(changed, *into, nullptr, this);
                    board::FootprintItem made = changed.footprint.items[*into];
                    if (auto set = detail::changeFootprintChild(use, made, each.made); !set) {
                        return std::unexpected(Error{set.error().code, std::format("{}: {}", named, set.error().message)});
                    }
                    if (made == changed.footprint.items[*into]) {
                        continue;
                    }
                    board::FootprintInstanceItem after = changed;
                    after.footprint.items[*into] = made;
                    const auto type = board::footprintChildTypeName(made);
                    const auto& uuid = board::attributesOfChild(made).uuid;
                    detail::footprintChildChanges(use, board::FootprintChildUse(after, *into, nullptr, this),
                                                  [&](const std::string& field, std::optional<std::string> before, std::optional<std::string> is) {
                                                      report.changes.push_back({std::string(*type), uuid, reference + " " + childName, field, std::move(before),
                                                                                std::move(is)});
                                                  });
                    changed = std::move(after);
                    ++report.changed;
                    any = true;
                }
                if (any) {
                    results.insert_or_assign(at, board::Item(board::FootprintInstanceItemPtr(std::move(changed))));
                }
            }

            for (auto& [at, item] : results) {
                if (auto replaced = m.replaceItem(ids[at], std::move(item)); !replaced) {
                    return replaced;
                }
            }
            return {};
        });
        if (!done) {
            return std::unexpected(std::move(done.error()));
        }

        // References made the same as another's.
        for (const std::size_t at : renamed) {
            const auto& footprint = qicad::get<board::FootprintInstanceItem>(items()[at]);
            const board::FootprintUse use(footprint);
            const std::string reference = use.field("Reference", true);
            for (std::size_t other = 0; other < items().size(); ++other) {
                const auto* another = qicad::getIf<board::FootprintInstanceItem>(&items()[other]);
                if (other != at && another != nullptr && board::FootprintUse(*another).field("Reference", true) == reference) {
                    report.warnings.push_back(Error{ErrorCode::InvalidArgument, std::format("{}: another footprint has that reference too", reference)});
                    break;
                }
            }
        }
        return report;
    }

}  // namespace qicad
