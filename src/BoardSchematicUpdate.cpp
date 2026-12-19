/// @file
/// Board::updateFromSchematic() and Board::updateFromNetlist(): forward
/// annotation, as `docs/Schematic and Board Synchronization.md` describes it,
/// with the conventions Board.hpp gives where it leaves the choice.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DesignRules.hpp"
#include "Detail/FootprintPlacement.hpp"
#include "Detail/FootprintReplacement.hpp"
#include "Detail/Netlist.hpp"
#include "Detail/SExpression.hpp"
#include "Detail/Unrecognized.hpp"
#include "Detail/WorksheetDrawing.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"

namespace qicad {

    namespace {

        using board::FootprintInstanceItem;
        using board::FootprintProperty;
        using board::PadItem;
        using board::SchematicUpdateAction;
        using board::SchematicUpdateChange;

        std::unexpected<Error> failure(ErrorCode code, std::string message) {
            return std::unexpected(Error{code, std::move(message)});
        }

        UpdateWarning warning(std::string message, std::string reference = {}) {
            return UpdateWarning{ErrorCode::InvalidArgument, std::move(message), std::move(reference), std::nullopt};
        }

        /// The net, pin function and pin type the netlist gives a pad.
        struct PadNet {
            std::string net;
            std::optional<std::string> pinFunction;
            std::string pinType;
        };

        /// A component of the netlist, and what its footprints are to be.
        struct Wanted {
            const netlist::Component* component = nullptr;
            /// Each unit's full path (sheet path, then UUID), as matching takes them.
            std::vector<std::string> paths;
            /// The path a footprint is given: the first unit's.
            std::string path;
            std::string sheetName;
            std::string sheetFile;
            /// Its library IDs: the base assignment, then each variant's
            /// different one, each once; none without a base assignment.
            std::vector<std::string> footprints;
            /// By pad number.
            std::map<std::string, PadNet> pads;
            /// The footprints matched to it, by index in the board's items.
            std::vector<std::size_t> matched;
        };

        bool hasAtom(const StringList& atoms, std::string_view atom) {
            return std::ranges::find(atoms, atom) != atoms.end();
        }

        void setAtom(StringList& atoms, const std::string& atom, bool set) {
            if (set && !hasAtom(atoms, atom)) {
                atoms.push_back(atom);
            } else if (!set) {
                std::erase(atoms, atom);
            }
        }

        bool hasProperty(const netlist::Component& component, std::string_view name) {
            return std::ranges::any_of(component.properties, [&](const netlist::Property& property) { return property.name == name; });
        }

        std::optional<std::string> propertyValue(const std::vector<netlist::Property>& properties, std::string_view name) {
            for (const auto& property : properties) {
                if (property.name == name) {
                    return property.value.value_or("");
                }
            }
            return std::nullopt;
        }

        std::optional<std::string> fieldText(const FootprintInstanceItem& footprint, std::string_view name) {
            const FootprintProperty* field = detail::footprintField(footprint.footprint, name);
            return field != nullptr ? std::optional(field->attributes.text.text) : std::nullopt;
        }

        std::string referenceOf(const FootprintInstanceItem& footprint) {
            return fieldText(footprint, "Reference").value_or("");
        }

        std::string lowered(std::string text) {
            std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        /// The fields "Remove footprint fields not found in symbols" keeps,
        /// and the footprint-filter metadata, which is no field.
        bool protectedField(std::string_view name) {
            return name == "Reference" || name == "Value" || name == "Datasheet" || name == "Description" || name == "ki_fp_filters";
        }

        /// Sets the footprint filters of `footprint`, a bare `(property
        /// "ki_fp_filters" STRING)` without placement, or removes them when
        /// there are none.
        void setFootprintFilters(FootprintInstanceItem& footprint, const std::optional<std::string>& filters) {
            auto& items = footprint.footprint.items;
            if (!filters || filters->empty()) {
                std::erase_if(items, [](const board::FootprintItem& child) {
                    const auto* property = qicad::getIf<FootprintProperty>(&child);
                    return property != nullptr && property->name == "ki_fp_filters";
                });
                return;
            }
            for (auto& child : items) {
                if (auto* property = qicad::getIf<FootprintProperty>(&child); property != nullptr && property->name == "ki_fp_filters") {
                    property->attributes.text.text = *filters;
                    return;
                }
            }
            FootprintProperty made;
            made.name = "ki_fp_filters";
            made.attributes.text.text = *filters;
            // After the last field, as the fields come first.
            std::size_t at = 0;
            for (std::size_t index = 0; index < items.size(); ++index) {
                if (qicad::getIf<FootprintProperty>(&items[index]) != nullptr) {
                    at = index + 1;
                }
            }
            items.insert(items.begin() + static_cast<std::ptrdiff_t>(at), board::FootprintItem(std::move(made)));
        }

        std::string joined(const StringList& list) {
            std::string out;
            for (const auto& each : list) {
                out += (out.empty() ? "" : ",") + each;
            }
            return out;
        }

        std::string unitsText(const std::vector<board::FootprintUnit>& units) {
            std::string out;
            for (const auto& unit : units) {
                out += (out.empty() ? "" : " ") + unit.name + "(" + joined(unit.pins) + ")";
            }
            return out;
        }

        std::string groupsText(const std::vector<StringList>& groups) {
            std::string out;
            for (const auto& group : groups) {
                out += (out.empty() ? "" : " ") + std::string("(") + joined(group) + ")";
            }
            return out;
        }

        std::string variantText(const board::FootprintVariant& variant) {
            std::string out = variant.name;
            const auto flag = [&](const char* name, const std::optional<bool>& value) {
                if (value) {
                    out += std::format(" {}={}", name, *value ? "yes" : "no");
                }
            };
            flag("dnp", variant.dnp);
            flag("exclude_from_bom", variant.excludeFromBom);
            flag("exclude_from_pos_files", variant.excludeFromPositionFiles);
            flag("exclude_from_sim", variant.excludeFromSimulation);
            for (const auto& field : variant.fields) {
                out += std::format(" {}='{}'", field.name, field.value);
            }
            return out;
        }

        std::vector<const board::FootprintVariant*> variantsOf(const FootprintInstanceItem& footprint) {
            std::vector<const board::FootprintVariant*> out;
            for (const auto& child : footprint.footprint.items) {
                if (const auto* variant = qicad::getIf<board::FootprintVariant>(&child)) {
                    out.push_back(variant);
                }
            }
            return out;
        }

        /// Each change between `before` and `after`, a footprint linked to
        /// a component whose reference is `reference`.
        void recordFootprintChanges(const FootprintInstanceItem& before, const FootprintInstanceItem& after, const std::string& reference,
                                    std::vector<SchematicUpdateChange>& changes) {
            const auto note = [&](std::string field, std::optional<std::string> was, std::optional<std::string> is) {
                if (was != is) {
                    changes.push_back({SchematicUpdateAction::Change, "FootprintInstance", after.uuid(), reference, std::move(field), std::move(was), std::move(is)});
                }
            };
            const auto text = [](const std::optional<std::string>& value) { return value && !value->empty() ? value : std::nullopt; };
            note("@path", text(before.path), text(after.path));
            note("@sheetName", text(before.sheetname), text(after.sheetname));
            note("@sheetFile", text(before.sheetfile), text(after.sheetfile));
            constexpr std::pair<std::string_view, std::string_view> flags[] = {
                {"doNotPopulate", "dnp"}, {"excludeFromBoM", "exclude_from_bom"}, {"excludeFromPositionFiles", "exclude_from_pos_files"}};
            for (const auto& [attribute, atom] : flags) {
                const bool was = hasAtom(before.footprint.attributes, atom);
                const bool is = hasAtom(after.footprint.attributes, atom);
                note("@" + std::string(attribute), was ? "true" : "false", is ? "true" : "false");
            }
            note("@componentClasses", joined(before.footprint.componentClasses), joined(after.footprint.componentClasses));
            note("@units", unitsText(before.footprint.units), unitsText(after.footprint.units));
            const auto jumpers = [](const std::optional<bool>& value) { return value ? std::optional(std::string(*value ? "true" : "false")) : std::nullopt; };
            note("@duplicatePadNumbersAreJumpers", jumpers(before.footprint.duplicatePadNumbersAreJumpers), jumpers(after.footprint.duplicatePadNumbersAreJumpers));
            note("@jumperPadGroups", text(groupsText(before.footprint.jumperPadGroups)), text(groupsText(after.footprint.jumperPadGroups)));
            std::vector<std::string> names = detail::footprintFieldNames(before.footprint);
            for (const auto& name : detail::footprintFieldNames(after.footprint)) {
                if (std::ranges::find(names, name) == names.end()) {
                    names.push_back(name);
                }
            }
            for (const auto& name : names) {
                note(name, fieldText(before, name), fieldText(after, name));
            }
            // Variants, by name.
            const auto was = variantsOf(before);
            const auto is = variantsOf(after);
            std::vector<std::string> variantNames;
            for (const auto* list : {&was, &is}) {
                for (const auto* variant : *list) {
                    if (std::ranges::find(variantNames, variant->name) == variantNames.end()) {
                        variantNames.push_back(variant->name);
                    }
                }
            }
            const auto shown = [](const std::vector<const board::FootprintVariant*>& list, const std::string& name) -> std::optional<std::string> {
                const auto found = std::ranges::find(list, name, &board::FootprintVariant::name);
                return found == list.end() ? std::nullopt : std::optional(variantText(**found));
            };
            for (const auto& name : variantNames) {
                note("variant " + name, shown(was, name), shown(is, name));
            }
            // Pads, by UUID.
            std::map<std::string, const PadItem*> old;
            for (const auto& child : before.footprint.items) {
                if (const auto* pad = qicad::getIf<PadItem>(&child)) {
                    if (pad->uuid()) {
                        old.emplace(pad->uuid()->str(), pad);
                    }
                }
            }
            for (const auto& child : after.footprint.items) {
                const auto* pad = qicad::getIf<PadItem>(&child);
                if (pad == nullptr || pad->number.empty()) {
                    continue;
                }
                const PadItem* match = nullptr;
                if (pad->uuid()) {
                    if (const auto found = old.find(pad->uuid()->str()); found != old.end()) {
                        match = found->second;
                    }
                }
                const auto netOf = [](const PadItem* each) -> std::optional<std::string> {
                    return each != nullptr && each->net && !each->net->name.empty() ? std::optional(each->net->name) : std::nullopt;
                };
                const std::string prefix = "pad " + pad->number + " ";
                note(prefix + "@net", netOf(match), netOf(pad));
                note(prefix + "@pinFunction", match != nullptr ? text(match->pinFunction) : std::nullopt, text(pad->pinFunction));
                note(prefix + "@pinType", match != nullptr ? text(match->pinType) : std::nullopt, text(pad->pinType));
            }
        }

        /// The library ID variant `variant` selects for `component`: its
        /// `Footprint` field, else the base assignment.
        std::string selectedFootprint(const netlist::Component& component, const netlist::ComponentVariant* variant) {
            if (variant != nullptr) {
                for (const auto& field : variant->fields) {
                    if (field.name == "Footprint" && !field.text.empty()) {
                        return field.text;
                    }
                }
            }
            return component.footprint;
        }

        /// A footprint's record for a variant, from the component's overrides there.
        board::FootprintVariant variantRecord(const netlist::ComponentVariant& variant) {
            board::FootprintVariant made;
            made.name = variant.name;
            for (const auto& property : variant.properties) {
                const std::optional<bool> value = property.value ? std::optional(*property.value == "1") : std::nullopt;
                if (property.name == "dnp") {
                    made.dnp = value;
                } else if (property.name == "exclude_from_bom") {
                    made.excludeFromBom = value;
                } else if (property.name == "exclude_from_pos_files") {
                    made.excludeFromPositionFiles = value;
                } else if (property.name == "exclude_from_sim") {
                    made.excludeFromSimulation = value;
                }
            }
            for (const auto& field : variant.fields) {
                if (field.name != "Footprint") {
                    made.fields.push_back({field.name, field.text, {}});
                }
            }
            return made;
        }

        bool emptyRecord(const board::FootprintVariant& variant) {
            return !variant.dnp && !variant.excludeFromBom && !variant.excludeFromPositionFiles && !variant.excludeFromSimulation && variant.fields.empty();
        }

        /// `footprint`, of library ID `id` among `wanted`'s, as `wanted` makes
        /// it, as Board.hpp says; `variantNames` the variants there are.
        /// The project's text defaults for the Fab layers, if it gives any.
        project::TextDefaults fabricationText(const Environment& environment) {
            if (environment.project != nullptr) {
                const auto& settings = environment.project->boardSettings();
                if (settings && settings->designSettings && settings->designSettings->defaults) {
                    return settings->designSettings->defaults->fabricationText;
                }
            }
            return {};
        }

        /// Gives the fields of `footprint` not named in `had` the text
        /// defaults `fab`: a new field is hidden on its side's Fab layer, at
        /// the anchor and at no angle to the footprint, as setFootprintField()
        /// makes it, sized as the project's Fab text is.  Keep-upright is on
        /// unless the project turns it off, or there is no project (a
        /// detached board's settings have it off).
        void styleNewFields(FootprintInstanceItem& footprint, const std::vector<std::string>& had, const project::TextDefaults& fab, bool projectLoaded) {
            for (auto& child : footprint.footprint.items) {
                auto* field = qicad::getIf<FootprintProperty>(&child);
                if (field == nullptr || field->name == "ki_fp_filters" || std::ranges::find(had, field->name) != had.end()) {
                    continue;
                }
                auto& font = field->attributes.text.font;
                if (fab.verticalSize) {
                    font.height = *fab.verticalSize;
                }
                if (fab.horizontalSize) {
                    font.width = *fab.horizontalSize;
                }
                if (fab.thickness) {
                    font.thickness = *fab.thickness;
                }
                if (fab.italic.value_or(false)) {
                    font.italic = true;
                }
                if (!fab.upright.value_or(projectLoaded)) {
                    field->attributes.unlocked = true;
                }
            }
        }

        void updatedFootprint(FootprintInstanceItem& footprint, const Wanted& wanted, const std::string& id, const std::vector<std::string>& variantNames,
                              const board::SchematicUpdateOptions& options, const project::TextDefaults& fab, bool projectLoaded) {
            const netlist::Component& component = *wanted.component;
            const std::vector<std::string> fieldsBefore = detail::footprintFieldNames(footprint.footprint);
            const auto variantNamed = [&](const std::string& name) -> const netlist::ComponentVariant* {
                const auto found = std::ranges::find(component.variants, name, &netlist::ComponentVariant::name);
                return found == component.variants.end() ? nullptr : &*found;
            };
            // An alternative takes its base values from the first variant selecting it.
            const bool alternative = !component.footprint.empty() && id != component.footprint &&
                                     std::ranges::find(wanted.footprints, id) != wanted.footprints.end();
            const netlist::ComponentVariant* first = nullptr;
            if (alternative) {
                for (const auto& variant : component.variants) {
                    if (selectedFootprint(component, &variant) == id) {
                        first = &variant;
                        break;
                    }
                }
            }
            const board::FootprintVariant firstRecord = first != nullptr ? variantRecord(*first) : board::FootprintVariant{};

            detail::setFootprintField(footprint, "Reference", component.reference);
            detail::setFootprintField(footprint, "Value", component.value);
            footprint.path = wanted.path;
            footprint.sheetname = wanted.sheetName;
            footprint.sheetfile = wanted.sheetFile;
            setFootprintFilters(footprint, propertyValue(component.libraryProperties, "ki_fp_filters"));
            StringList& atoms = footprint.footprint.attributes;
            setAtom(atoms, "dnp", alternative || hasProperty(component, "dnp"));
            setAtom(atoms, "exclude_from_bom", firstRecord.excludeFromBom.value_or(hasProperty(component, "exclude_from_bom")));
            footprint.footprint.componentClasses = component.componentClasses;

            std::vector<board::FootprintUnit> units;
            for (const auto& unit : component.units) {
                board::FootprintUnit made{unit.name, unit.pins, {}};
                if (const auto found = std::ranges::find(footprint.footprint.units, unit.name, &board::FootprintUnit::name);
                    found != footprint.footprint.units.end()) {
                    made.extra = found->extra;
                }
                units.push_back(std::move(made));
            }
            footprint.footprint.units = std::move(units);

            if (options.updateFields) {
                setAtom(atoms, "exclude_from_pos_files", firstRecord.excludeFromPositionFiles.value_or(hasProperty(component, "exclude_from_pos_files")));
                if (component.duplicatePinNumbersAreJumpers || footprint.footprint.duplicatePadNumbersAreJumpers) {
                    footprint.footprint.duplicatePadNumbersAreJumpers = component.duplicatePinNumbersAreJumpers;
                }
                footprint.footprint.jumperPadGroups = component.jumperPinGroups;
                for (const auto& field : component.fields) {
                    if (field.name == "Footprint") {
                        continue;
                    }
                    const auto over = std::ranges::find(firstRecord.fields, field.name, &VariantField::name);
                    detail::setFootprintField(footprint, field.name, over != firstRecord.fields.end() ? over->value : field.text);
                }
            }
            if (options.removeExtraFields) {
                for (const auto& name : detail::footprintFieldNames(footprint.footprint)) {
                    const bool kept = protectedField(name) ||
                                      std::ranges::any_of(component.fields, [&](const netlist::Field& field) { return field.name == name && name != "Footprint"; });
                    if (!kept) {
                        detail::removeFootprintField(footprint, name);
                    }
                }
            }

            styleNewFields(footprint, fieldsBefore, fab, projectLoaded);

            // Variants: each footprint holds the overrides of the variants
            // that select it, and of a set of alternatives, each is DNP in
            // the variants that do not.
            std::map<std::string, board::FootprintVariant> had;
            auto& items = footprint.footprint.items;
            for (const auto& child : items) {
                if (const auto* variant = qicad::getIf<board::FootprintVariant>(&child)) {
                    had.try_emplace(variant->name, *variant);
                }
            }
            std::erase_if(items, [](const board::FootprintItem& child) { return qicad::getIf<board::FootprintVariant>(&child) != nullptr; });
            const bool alternatives = wanted.footprints.size() > 1;
            const std::string& base = component.footprint;
            for (const auto& name : variantNames) {
                const netlist::ComponentVariant* variant = variantNamed(name);
                board::FootprintVariant made;
                made.name = name;
                const std::string selected = selectedFootprint(component, variant);
                const bool active = selected == id || (!alternative && (selected == base || !alternatives));
                if (active) {
                    if (variant != nullptr) {
                        made = variantRecord(*variant);
                    }
                    if (alternative && !made.dnp) {
                        made.dnp = hasProperty(component, "dnp");
                    }
                } else if (alternatives) {
                    made.dnp = true;
                }
                if (emptyRecord(made)) {
                    continue;
                }
                if (const auto found = had.find(name); found != had.end()) {
                    made.extra = found->second.extra;
                }
                items.emplace_back(std::move(made));
            }

            // Pads.
            for (auto& child : items) {
                auto* pad = qicad::getIf<PadItem>(&child);
                if (pad == nullptr) {
                    continue;
                }
                const auto found = pad->number.empty() ? wanted.pads.end() : wanted.pads.find(pad->number);
                if (found == wanted.pads.end()) {
                    pad->net.reset();
                    pad->pinFunction.reset();
                    pad->pinType.reset();
                    continue;
                }
                pad->pinType = found->second.pinType.empty() ? std::nullopt : std::optional(found->second.pinType);
                if (!detail::padHasCopper(*pad) || found->second.net.empty()) {
                    pad->net.reset();
                    pad->pinFunction.reset();
                    continue;
                }
                pad->net = NetName{found->second.net};
                pad->pinFunction = found->second.pinFunction;
            }
        }

        // --- copper following its pads -------------------------------------------

        std::size_t rootOf(std::vector<std::size_t>& parent, std::size_t at) {
            while (parent[at] != at) {
                parent[at] = parent[parent[at]];
                at = parent[at];
            }
            return at;
        }

        std::string netOf(const board::Item& item) {
            if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                return segment->net ? segment->net->name : std::string();
            }
            if (const auto* arc = qicad::getIf<board::TrackArcItem>(&item)) {
                return arc->net ? arc->net->name : std::string();
            }
            if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                return via->net ? via->net->name : std::string();
            }
            return {};
        }

        bool routed(const board::Item& item) {
            return qicad::getIf<board::SegmentItem>(&item) != nullptr || qicad::getIf<board::TrackArcItem>(&item) != nullptr ||
                   qicad::getIf<board::ViaItem>(&item) != nullptr;
        }

        /// A pad of the board as it was, and the net it now has.
        struct PadState {
            /// The footprint's index in the board's items, and the pad's in its items.
            std::size_t footprint = 0;
            std::size_t child = 0;
            std::string before;
            std::string after;
            Point2d where;
            /// Whether it is now free: its pin type `free` and its net's short
            /// name (after the last `/`) beginning `unconnected-(`.  It has no
            /// say in its copper's net.
            bool free = false;
        };

        /// Whether `pad` is free: its pin type `free`, and its net's short name
        /// beginning `unconnected-(`.
        bool freePad(const PadItem& pad) {
            if (pad.pinType != "free" || !pad.net) {
                return false;
            }
            const std::string& name = pad.net->name;
            const std::size_t slash = name.rfind('/');
            return std::string_view(name).substr(slash == std::string::npos ? 0 : slash + 1).starts_with("unconnected-(");
        }

        /// The nets the tracks, vias and zones of `board` (as it was) are to
        /// take, by index in its items, as Board.hpp says: `footprints` its
        /// footprints as they are to be (by the same indices), `deleted` those
        /// to go, and `present` the nets of the netlist.
        std::map<std::size_t, std::string> followingNets(const Board& board, const Environment& environment,
                                                         const std::map<std::size_t, FootprintInstanceItem>& footprints, const std::set<std::size_t>& deleted,
                                                         const std::set<std::string>& present, std::vector<UpdateWarning>& warnings) {
            std::map<std::size_t, std::string> out;
            const auto& items = board.items();

            // Pads as they were and are to be, matched by UUID within their footprint.
            std::vector<PadState> pads;
            std::map<std::pair<std::size_t, std::size_t>, std::size_t> padAt;
            for (std::size_t at = 0; at < items.size(); ++at) {
                const auto* before = qicad::getIf<FootprintInstanceItem>(&items[at]);
                if (before == nullptr || deleted.contains(at)) {
                    continue;
                }
                std::map<std::string, std::pair<std::string, bool>> now;
                const auto after = footprints.find(at);
                if (after != footprints.end()) {
                    for (const auto& child : after->second.footprint.items) {
                        if (const auto* pad = qicad::getIf<PadItem>(&child); pad != nullptr && pad->uuid()) {
                            now.emplace(pad->uuid()->str(), std::make_pair(pad->net ? pad->net->name : std::string(), freePad(*pad)));
                        }
                    }
                }
                const Matrix3x3d frame = detail::footprintFrame(*before);
                for (std::size_t child = 0; child < before->footprint.items.size(); ++child) {
                    const auto* pad = qicad::getIf<PadItem>(&before->footprint.items[child]);
                    if (pad == nullptr) {
                        continue;
                    }
                    PadState state{at, child, pad->net ? pad->net->name : std::string(), std::string(), geo::transformPoint(frame, pad->position().position)};
                    if (after == footprints.end()) {
                        state.after = state.before;
                        state.free = freePad(*pad);
                    } else if (const auto found = pad->uuid() ? now.find(pad->uuid()->str()) : now.end(); found != now.end()) {
                        state.after = found->second.first;
                        state.free = found->second.second;
                    }
                    padAt.emplace(std::make_pair(at, child), pads.size());
                    pads.push_back(std::move(state));
                }
            }
            const bool anyRouted = std::ranges::any_of(items, routed);

            // Each pad's land on a copper layer, by its index in `pads`, made
            // when first needed.
            std::map<std::string, std::map<std::size_t, detail::LayerItem>> lands;
            const auto landsOn = [&](const std::string& layer) -> const std::map<std::size_t, detail::LayerItem>& {
                const auto [found, fresh] = lands.try_emplace(layer);
                if (fresh) {
                    for (std::size_t at = 0; at < items.size(); ++at) {
                        if (qicad::getIf<FootprintInstanceItem>(&items[at]) == nullptr || deleted.contains(at)) {
                            continue;
                        }
                        auto shapes = board.copperShapes(items[at], layer, environment);
                        if (!shapes) {
                            continue;
                        }
                        for (auto& shape : *shapes) {
                            if (!shape.child) {
                                continue;
                            }
                            if (const auto pad = padAt.find(std::make_pair(at, *shape.child)); pad != padAt.end()) {
                                found->second.emplace(pad->second, detail::holeItem(std::move(shape.shape)));
                            }
                        }
                    }
                }
                return found->second;
            };

            // Tracks, vias and pads joined where their copper touches on a
            // layer, whatever their nets.
            std::vector<std::size_t> parent;
            std::map<std::pair<std::size_t, std::optional<std::size_t>>, std::size_t> nodeOf;
            std::vector<std::pair<std::size_t, std::optional<std::size_t>>> keys;
            const auto node = [&](std::size_t item, std::optional<std::size_t> child) {
                const auto [found, fresh] = nodeOf.try_emplace(std::make_pair(item, child), parent.size());
                if (fresh) {
                    parent.push_back(parent.size());
                    keys.emplace_back(item, child);
                }
                return found->second;
            };
            if (anyRouted) {
                for (const auto& layer : detail::copperStack(board)) {
                    struct Placed {
                        std::size_t node = 0;
                        const detail::LayerItem* copper = nullptr;
                    };
                    std::vector<detail::LayerItem> routedCopper;
                    std::vector<std::size_t> routedNodes;
                    for (std::size_t at = 0; at < items.size(); ++at) {
                        if (!routed(items[at])) {
                            continue;
                        }
                        auto shapes = board.copperShapes(items[at], layer, environment);
                        if (!shapes) {
                            continue;
                        }
                        for (auto& shape : *shapes) {
                            routedNodes.push_back(node(at, std::nullopt));
                            routedCopper.push_back(detail::holeItem(std::move(shape.shape)));
                        }
                    }
                    if (routedCopper.empty()) {
                        continue;
                    }
                    std::vector<Placed> on;
                    for (std::size_t each = 0; each < routedCopper.size(); ++each) {
                        on.push_back({routedNodes[each], &routedCopper[each]});
                    }
                    for (const auto& [pad, land] : landsOn(layer)) {
                        on.push_back({node(pads[pad].footprint, pads[pad].child), &land});
                    }
                    std::ranges::sort(on, {}, [](const Placed& each) { return each.copper->box.min().x(); });
                    for (std::size_t i = 0; i < on.size(); ++i) {
                        for (std::size_t j = i + 1; j < on.size() && on[j].copper->box.min().x() <= on[i].copper->box.max().x() + 1e-6; ++j) {
                            if (rootOf(parent, on[i].node) != rootOf(parent, on[j].node) && detail::touching(*on[i].copper, *on[j].copper)) {
                                parent[rootOf(parent, on[i].node)] = rootOf(parent, on[j].node);
                            }
                        }
                    }
                }
            }

            // Each run of copper takes the one net its pads now have; pads
            // with no net, and free ones, have no say.  A run with no pad
            // with a say takes the first net (in the board's order) any of
            // its pads, tracks and vias has.  Free vias keep their nets.
            std::map<std::size_t, std::set<std::string>> padNets;
            std::map<std::size_t, bool> moved;
            std::map<std::size_t, std::string> firstNet;
            for (std::size_t at = 0; at < keys.size(); ++at) {
                const std::size_t root = rootOf(parent, at);
                if (!keys[at].second) {
                    continue;
                }
                const PadState& pad = pads[padAt.at(std::make_pair(keys[at].first, *keys[at].second))];
                if (!pad.after.empty() && !pad.free) {
                    padNets[root].insert(pad.after);
                }
                moved[root] = moved[root] || pad.before != pad.after;
            }
            std::vector<std::size_t> order(keys.size());
            for (std::size_t at = 0; at < keys.size(); ++at) {
                order[at] = at;
            }
            std::ranges::sort(order, {}, [&](std::size_t at) { return keys[at]; });
            for (const std::size_t at : order) {
                const std::string net = keys[at].second ? pads[padAt.at(std::make_pair(keys[at].first, *keys[at].second))].after : netOf(items[keys[at].first]);
                if (!net.empty()) {
                    firstNet.try_emplace(rootOf(parent, at), net);
                }
            }
            std::map<std::size_t, std::string> netNow;
            for (std::size_t at = 0; at < keys.size(); ++at) {
                if (keys[at].second) {
                    continue;
                }
                const std::size_t item = keys[at].first;
                const std::string was = netOf(items[item]);
                netNow[item] = was;
                if (const auto* via = qicad::getIf<board::ViaItem>(&items[item]); via != nullptr && via->free.value_or(false)) {
                    continue;
                }
                const std::size_t root = rootOf(parent, at);
                const auto found = padNets.find(root);
                std::optional<std::string> to;
                if (found == padNets.end()) {
                    if (const auto first = firstNet.find(root); first != firstNet.end()) {
                        to = first->second;
                    }
                } else if (found->second.size() == 1) {
                    to = *found->second.begin();
                } else if (moved[root]) {
                    std::string list;
                    for (const auto& net : found->second) {
                        list += (list.empty() ? "" : ", ") + net;
                    }
                    warnings.push_back(warning(std::format("copper on {} joins pads now on {}, so is left on {}", was.empty() ? "no net" : was, list,
                                                           was.empty() ? "no net" : was)));
                    moved[root] = false;  // Once a run.
                }
                if (to && *to != was) {
                    out[item] = *to;
                    netNow[item] = *to;
                }
            }

            // What each net a pad left became, the last change recorded for it.
            std::map<std::string, std::string> renamed;
            for (const PadState& pad : pads) {
                if (!pad.before.empty() && !pad.after.empty() && pad.before != pad.after) {
                    renamed.insert_or_assign(pad.before, pad.after);
                }
            }
            const auto absent = [&](const std::string& net) { return !net.empty() && !present.contains(net); };
            std::set<std::string> stranded;
            for (std::size_t at = 0; at < items.size(); ++at) {
                if (routed(items[at])) {
                    const auto found = netNow.find(at);
                    const std::string net = found != netNow.end() ? found->second : netOf(items[at]);
                    if (!absent(net)) {
                        continue;
                    }
                    const auto rename = renamed.find(net);
                    if (qicad::getIf<board::ViaItem>(&items[at]) != nullptr && rename != renamed.end()) {
                        out[at] = rename->second;
                    } else {
                        stranded.insert(net);
                    }
                    continue;
                }
                const auto* zone = qicad::getIf<board::ZoneItem>(&items[at]);
                if (zone == nullptr || zone->keepout || !zone->net || !absent(zone->net->name)) {
                    continue;
                }
                const std::string& net = zone->net->name;
                // A name beginning with a present one is taken as that net, suffixed.
                if (std::ranges::any_of(present, [&](const std::string& each) { return !each.empty() && net.starts_with(each); })) {
                    continue;
                }
                // Of the pads (in the board's order) whose land its stored
                // fill touched on a layer they share, the first now on
                // another net gives it; if that one now has none, or there
                // is none, the net's rename does.
                std::optional<std::string> to;
                std::vector<std::pair<std::string, detail::LayerItem>> fills;
                for (const auto& layer : detail::copperStack(board)) {
                    auto shapes = board.copperShapes(items[at], layer, environment);
                    if (!shapes) {
                        continue;
                    }
                    for (auto& shape : *shapes) {
                        if (!shape.shape.loops.empty()) {
                            fills.emplace_back(layer, detail::holeItem(std::move(shape.shape)));
                        }
                    }
                }
                for (std::size_t pad = 0; pad < pads.size() && !fills.empty(); ++pad) {
                    if (pads[pad].after == net) {
                        continue;
                    }
                    const bool touched = std::ranges::any_of(fills, [&](const auto& each) {
                        const auto& on = landsOn(each.first);
                        const auto land = on.find(pad);
                        return land != on.end() && (each.second.shape.windingAt(pads[pad].where) != 0 || detail::touching(each.second, land->second));
                    });
                    if (touched) {
                        if (!pads[pad].after.empty()) {
                            to = pads[pad].after;
                        }
                        break;
                    }
                }
                if (!to) {
                    if (const auto rename = renamed.find(net); rename != renamed.end()) {
                        to = rename->second;
                    }
                }
                if (to) {
                    out[at] = *to;
                } else {
                    warnings.push_back(warning(std::format("a zone on {}, which the schematic no longer has, cannot be given a net, so needs repair", net)));
                }
            }
            for (const auto& net : stranded) {
                warnings.push_back(warning(std::format("tracks or vias on {}, which the schematic no longer has, reach no pad that says what it became", net)));
            }
            return out;
        }

        template <class T>
        board::Item withNet(const T& item, const std::string& net) {
            T out = item;
            out.net = net.empty() ? std::nullopt : std::optional(NetName{net});
            return board::Item(Indirect<T>(std::move(out)));
        }

        // --- groups and variants ---------------------------------------------------

        /// The board's list of variants, as the netlist gives it; none when it has none.
        std::optional<Unrecognized> variantList(const netlist::Netlist& netlist) {
            if (netlist.variants.empty()) {
                return std::nullopt;
            }
            sexpr::List list("variants");
            for (const auto& variant : netlist.variants) {
                sexpr::List each("variant");
                each.add(sexpr::List("name").string(variant.name));
                if (!variant.description.empty()) {
                    each.add(sexpr::List("description").string(variant.description));
                }
                list.add(std::move(each));
            }
            return detail::unrecognized(sexpr::Node(std::move(list)));
        }

        std::string variantListText(const std::optional<Unrecognized>& list) {
            if (!list) {
                return {};
            }
            std::string out;
            for (const sexpr::Node& variant : detail::nodeOf(*list).list().args) {
                if (!variant.isList()) {
                    continue;
                }
                for (const sexpr::Node& member : variant.list().args) {
                    if (member.isList() && member.list().head == "name" && member.list().args.size() == 1 && member.list().args[0].isAtom()) {
                        out += (out.empty() ? "" : ",") + member.list().args[0].atom().value;
                    }
                }
            }
            return out;
        }

        /// Where the footprints an update adds go.
        struct Anchor {
            Point2d at;
            /// Whether they are centred on it, else hung below it, centred across.
            bool centred = false;
        };

        /// Where the footprints added go: centred on the middle of the page
        /// of an empty board (one with no items but groups); else hung 10 mm
        /// below the middle of the bottom of the box round the board's edges,
        /// if it has width and height; else hung below the origin.
        Anchor initialAnchor(const Board& board) {
            const bool empty = std::ranges::all_of(board.items(), [](const board::Item& item) {
                return qicad::getIf<Unrecognized>(&item) != nullptr || qicad::getIf<GroupItem>(&item) != nullptr;
            });
            if (empty) {
                if (const auto paper = detail::paperSize(board.pageSetup())) {
                    return {Point2d(paper->x() / 2.0, paper->y() / 2.0), true};
                }
                return {Point2d(0.0, 0.0), true};
            }
            std::optional<geo::Box2d> bounds;
            for (const auto& cut : detail::edgeCuts(board)) {
                for (const auto& loop : cut.edges.loops) {
                    if (loop.edges.empty()) {
                        continue;
                    }
                    const geo::Box2d box = cut.edges.boundingBox();
                    bounds = bounds ? geo::Box2d{Point2d(std::min(bounds->min().x(), box.min().x()), std::min(bounds->min().y(), box.min().y())),
                                                 Point2d(std::max(bounds->max().x(), box.max().x()), std::max(bounds->max().y(), box.max().y()))}
                                    : box;
                    break;
                }
            }
            constexpr double below = 10.0;
            if (bounds && bounds->size().x() > 0.0 && bounds->size().y() > 0.0) {
                return {Point2d((bounds->min().x() + bounds->max().x()) / 2.0, bounds->max().y() + below), false};
            }
            return {Point2d(0.0, 0.0), false};
        }

        /// What `footprint` takes up in being laid out, relative to its
        /// position (it is not turned): its pads and drawings, but nothing on
        /// a silkscreen and no text, so that parts may sit close.  A drawing
        /// whose size cannot be told is left out, warned of; a footprint with
        /// nothing, a 1 mm square.
        geo::Box2d placementExtent(const FootprintInstanceItem& footprint, const Environment& environment, std::vector<UpdateWarning>& warnings) {
            std::optional<geo::Box2d> out;
            const auto add = [&](const Result<geo::Box2d>& box) {
                if (!box) {
                    warnings.push_back(warning(std::format("{}: the size of a drawing cannot be told ({}), so it is laid out as if it had none",
                                                           referenceOf(footprint), box.error().message),
                                               referenceOf(footprint)));
                    return;
                }
                out = out ? geo::Box2d{Point2d(std::min(out->min().x(), box->min().x()), std::min(out->min().y(), box->min().y())),
                                       Point2d(std::max(out->max().x(), box->max().x()), std::max(out->max().y(), box->max().y()))}
                          : *box;
            };
            for (const auto& item : footprint.footprint.items) {
                if (const auto* pad = qicad::getIf<PadItem>(&item)) {
                    add(pad->boundingBox(environment));
                } else if (const auto* shape = qicad::getIf<board::ShapeItem>(&item)) {
                    if (!shape->layer().ends_with(".SilkS")) {
                        add(shape->boundingBox(environment));
                    }
                }
            }
            constexpr double least = 0.5;
            return out ? *out : geo::Box2d{Point2d(-least, -least), Point2d(least, least)};
        }

        /// Arranges `added`, all at `anchor`, as detail::laidOutParts() lays
        /// them out from `netlist` and `design` (when known): the whole, by
        /// all its footprints draw, centred on `anchor` across, and below it
        /// (or centred on it).
        void arrangeAdded(std::vector<FootprintInstanceItem>& added, const Anchor& anchor, const Environment& environment, const netlist::Netlist& netlist,
                          const detail::NetlistDesign* design, std::vector<UpdateWarning>& warnings) {
            if (added.empty()) {
                return;
            }
            std::vector<detail::PlacementPart> parts;
            for (const auto& footprint : added) {
                detail::PlacementPart part;
                part.reference = referenceOf(footprint);
                part.extent = placementExtent(footprint, environment, warnings);
                for (const auto& item : footprint.footprint.items) {
                    if (const auto* shape = qicad::getIf<board::ShapeItem>(&item); shape != nullptr && shape->layer().ends_with(".CrtYd")) {
                        part.courtyard = true;
                    }
                    if (const auto* pad = qicad::getIf<PadItem>(&item)) {
                        ++part.padCount;
                        const Point2d at = pad->position().position;
                        part.padBox = part.padBox ? geo::Box2d{Point2d(std::min(part.padBox->min().x(), at.x()), std::min(part.padBox->min().y(), at.y())),
                                                               Point2d(std::max(part.padBox->max().x(), at.x()), std::max(part.padBox->max().y(), at.y()))}
                                                  : geo::Box2d{at, at};
                        if (pad->net && !pad->net->name.empty()) {
                            part.pads.emplace_back(pad->net->name, pad->position().position);
                        }
                    }
                }
                parts.push_back(std::move(part));
            }
            const std::vector<detail::PartPlace> places = detail::laidOutParts(parts, netlist, design);
            // Each turned as placed, about its position.
            for (std::size_t each = 0; each < added.size(); ++each) {
                geo::RigidTransform position = added[each].position();
                position.angle = Angled::degrees(position.angle.degrees() + places[each].turn);
                added[each].setPosition(position);
            }
            std::vector<Point2d> at;
            for (const auto& place : places) {
                at.push_back(place.position);
            }
            // The whole is placed by everything its footprints draw, text and
            // silkscreen included, so that none of it crosses the anchor's line.
            std::optional<geo::Box2d> whole;
            for (std::size_t each = 0; each < parts.size(); ++each) {
                const Point2d from = added[each].position().position;
                const auto drawn = added[each].boundingBox(environment);
                const geo::Box2d extent = drawn ? geo::Box2d{Point2d(drawn->min().x() - from.x(), drawn->min().y() - from.y()),
                                                             Point2d(drawn->max().x() - from.x(), drawn->max().y() - from.y())}
                                                : parts[each].extent;
                const geo::Box2d box{Point2d(at[each].x() + extent.min().x(), at[each].y() + extent.min().y()),
                                     Point2d(at[each].x() + extent.max().x(), at[each].y() + extent.max().y())};
                whole = whole ? geo::Box2d{Point2d(std::min(whole->min().x(), box.min().x()), std::min(whole->min().y(), box.min().y())),
                                           Point2d(std::max(whole->max().x(), box.max().x()), std::max(whole->max().y(), box.max().y()))}
                              : box;
            }
            const Point2d shift(anchor.at.x() - (whole->min().x() + whole->max().x()) / 2.0,
                                anchor.centred ? anchor.at.y() - (whole->min().y() + whole->max().y()) / 2.0 : anchor.at.y() - whole->min().y());
            // To the nanometre, as KiCad holds positions.
            const auto snapped = [](double length) { return std::round(length * 1e6) / 1e6; };
            for (std::size_t each = 0; each < added.size(); ++each) {
                geo::RigidTransform position = added[each].position();
                position.position = Point2d(snapped(at[each].x() + shift.x()), snapped(at[each].y() + shift.y()));
                added[each].setPosition(position);
            }
        }

    }  // namespace

    namespace detail {

        std::vector<UpdateWarning> updateWarnings(const std::vector<Error>& warnings, const std::string& reference) {
            std::vector<UpdateWarning> out;
            for (const auto& each : warnings) {
                out.push_back(UpdateWarning{each.code, each.message, reference, std::nullopt});
            }
            return out;
        }

        void placeWarnings(std::vector<UpdateWarning>& warnings, const Board& board) {
            // Each reference's footprint, or none where two share it.
            std::map<std::string, std::optional<Point2d>> positions;
            for (const auto& item : board.items()) {
                if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item)) {
                    const auto [found, added] = positions.try_emplace(referenceOf(*footprint), footprint->position().position);
                    if (!added) {
                        found->second.reset();
                    }
                }
            }
            for (auto& warning : warnings) {
                if (const auto found = positions.find(warning.reference); !warning.reference.empty() && found != positions.end()) {
                    warning.position = found->second;
                }
            }
        }

    }  // namespace detail

    namespace {

        /// Board::updateFromNetlist() of `board`, footprints added laid out by
        /// what `design` (the schematic the netlist was made from, if known)
        /// says of them.
        Result<board::SchematicUpdateReport> updatedBoard(Board& board, const netlist::Netlist& netlist, const Environment& environment,
                                                          const board::SchematicUpdateOptions& options, const detail::NetlistDesign* design) {
            if (!netlist.boardTransfer) {
                return failure(ErrorCode::InvalidArgument, "updating a board needs a native board-transfer netlist, not a generic one");
            }
            if (options.dryRun) {
                Board copy{board};
                board::SchematicUpdateOptions applied = options;
                applied.dryRun = false;
                auto report = updatedBoard(copy, netlist, environment, applied, design);
                if (report) {
                    report->applied = false;
                }
                return report;
            }

            board::SchematicUpdateReport report;
            Environment shown = environment;
            shown.board = &board;

            // What each component is to have.
            std::vector<Wanted> wanted;
            std::map<std::string, std::size_t> byReference;
            std::set<std::string> sharedReferences;
            for (const auto& component : netlist.components) {
                Wanted each;
                each.component = &component;
                for (const auto& uuid : component.uuids) {
                    each.paths.push_back(component.sheetPath + uuid);
                }
                if (each.paths.empty()) {
                    continue;
                }
                each.path = each.paths.front();
                each.sheetName = component.sheetNames.empty() ? propertyValue(component.properties, "Sheetname").value_or("") : component.sheetNames;
                each.sheetFile = propertyValue(component.properties, "Sheetfile").value_or("");
                if (!component.footprint.empty()) {
                    each.footprints.push_back(component.footprint);
                    for (const auto& variant : component.variants) {
                        const std::string id = selectedFootprint(component, &variant);
                        if (std::ranges::find(each.footprints, id) == each.footprints.end()) {
                            each.footprints.push_back(id);
                        }
                    }
                }
                if (!byReference.emplace(lowered(component.reference), wanted.size()).second) {
                    sharedReferences.insert(lowered(component.reference));
                }
                wanted.push_back(std::move(each));
            }
            std::map<std::string, std::size_t> byPath;
            for (std::size_t at = 0; at < wanted.size(); ++at) {
                for (const auto& path : wanted[at].paths) {
                    byPath.try_emplace(path, at);
                }
            }
            std::map<std::string, std::size_t> byExactReference;
            for (std::size_t at = 0; at < wanted.size(); ++at) {
                byExactReference.try_emplace(wanted[at].component->reference, at);
            }
            for (const auto& net : netlist.nets) {
                for (const auto& node : net.nodes) {
                    const auto found = byExactReference.find(node.reference);
                    if (found == byExactReference.end() || sharedReferences.contains(lowered(node.reference))) {
                        continue;
                    }
                    wanted[found->second].pads.try_emplace(node.pin, PadNet{net.name, node.pinFunction, node.pinType});
                }
            }
            // A reference two components share gives each its own pads only by
            // path: the nodes name references alone, so neither gets them.
            for (const auto& reference : sharedReferences) {
                report.warnings.push_back(warning(std::format("{}: more than one component has this reference, so their pads take no nets", reference), reference));
            }
            std::set<std::string> present;
            for (const auto& net : netlist.nets) {
                present.insert(net.name);
            }
            const project::TextDefaults fabText = fabricationText(environment);
            // The variants there are: the declared ones, then any other a component names.
            std::vector<std::string> variantNames;
            for (const auto& variant : netlist.variants) {
                variantNames.push_back(variant.name);
            }
            for (const auto& component : netlist.components) {
                for (const auto& variant : component.variants) {
                    if (std::ranges::find(variantNames, variant.name) == variantNames.end()) {
                        variantNames.push_back(variant.name);
                    }
                }
            }

            // Footprints matched to components.
            const auto& list = board.items();
            std::vector<std::size_t> unused;
            std::map<std::string, std::size_t> footprintReferences;
            std::set<std::string> sharedFootprintReferences;
            for (std::size_t at = 0; at < list.size(); ++at) {
                if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&list[at])) {
                    if (!footprintReferences.emplace(lowered(referenceOf(*footprint)), at).second) {
                        sharedFootprintReferences.insert(lowered(referenceOf(*footprint)));
                    }
                }
            }
            std::set<std::string> ambiguous;
            for (std::size_t at = 0; at < list.size(); ++at) {
                const auto* footprint = qicad::getIf<FootprintInstanceItem>(&list[at]);
                if (footprint == nullptr) {
                    continue;
                }
                std::optional<std::size_t> component;
                if (options.relinkByReference) {
                    const std::string reference = lowered(referenceOf(*footprint));
                    const auto found = byReference.find(reference);
                    if (found != byReference.end() && (sharedReferences.contains(reference) || sharedFootprintReferences.contains(reference))) {
                        if (ambiguous.insert(reference).second) {
                            report.warnings.push_back(
                                warning(std::format("{}: the reference is not unique, so its footprints are not relinked", referenceOf(*footprint)),
                                        referenceOf(*footprint)));
                        }
                    } else if (found != byReference.end()) {
                        component = found->second;
                    }
                } else if (footprint->path) {
                    if (const auto found = byPath.find(*footprint->path); found != byPath.end()) {
                        component = found->second;
                    }
                }
                if (component) {
                    wanted[*component].matched.push_back(at);
                } else {
                    unused.push_back(at);
                }
            }

            const auto locked = [&](const FootprintInstanceItem& footprint, std::string_view doing) {
                if (footprint.locked() && !options.overrideLocks) {
                    report.warnings.push_back(
                        warning(std::format("{}: the footprint is locked, so is not {}", detail::footprintName(footprint), doing), referenceOf(footprint)));
                    return true;
                }
                return false;
            };
            const auto definition = [&](const std::string& id, const std::string& reference) -> std::shared_ptr<const Footprint> {
                if (!environment.footprintLibraries) {
                    report.warnings.push_back(warning(std::format("{}: there are no footprint libraries to find {} in", reference, id), reference));
                    return nullptr;
                }
                auto found = environment.footprintLibraries->find(id);
                if (!found) {
                    report.warnings.push_back(warning(std::format("{}: {}: {}", reference, id, found.error().message), reference));
                    return nullptr;
                }
                return *found;
            };
            const Anchor anchor = initialAnchor(board);

            std::vector<SchematicUpdateChange> addedChanges;
            std::vector<SchematicUpdateChange> otherChanges;
            auto done = board.transaction("Update PCB from schematic", [&](Mutable<Board>& m) -> Result<void> {
                std::map<std::size_t, FootprintInstanceItem> results;
                std::set<std::size_t> deleted;
                std::vector<FootprintInstanceItem> added;
                std::map<std::size_t, std::vector<SchematicUpdateChange>> footprintChanges;
                /// Each component's footprints: by index in the board's items, or in `added` (negated, less one).
                std::vector<std::vector<std::size_t>> linkedItems(wanted.size());
                std::vector<std::vector<std::size_t>> linkedAdded(wanted.size());

                for (std::size_t component = 0; component < wanted.size(); ++component) {
                    const Wanted& each = wanted[component];
                    const std::string& reference = each.component->reference;
                    const std::string& base = each.component->footprint;
                    if (each.footprints.empty()) {
                        report.warnings.push_back(warning(std::format("{}: no footprint is assigned", reference), reference));
                    }
                    std::vector<std::size_t> remaining = each.matched;
                    std::vector<std::pair<std::size_t, std::string>> keep;
                    std::vector<std::string> missing;
                    for (const auto& id : each.footprints) {
                        const auto found = std::ranges::find_if(remaining, [&](std::size_t at) {
                            return qicad::get<FootprintInstanceItem>(list[at]).footprint.libraryId == id;
                        });
                        if (found != remaining.end()) {
                            keep.emplace_back(*found, id);
                            remaining.erase(found);
                        } else {
                            missing.push_back(id);
                        }
                    }
                    // A linked footprint of another ID serves for a missing base
                    // assignment: exchanged for it when replacing, else as it is.
                    if (!base.empty() && std::ranges::find(missing, base) != missing.end() && !remaining.empty()) {
                        std::erase(missing, base);
                        const std::size_t at = remaining.front();
                        remaining.erase(remaining.begin());
                        const auto& old = qicad::get<FootprintInstanceItem>(list[at]);
                        if (!options.replaceFootprints || locked(old, "replaced")) {
                            keep.emplace_back(at, base);
                        } else if (const auto found = definition(base, reference); !found) {
                            keep.emplace_back(at, base);
                        } else {
                            std::vector<Error> replacing;
                            auto replaced = detail::replacedFootprint(m, shown, old, *found, base, reference, replacing);
                            if (!replaced) {
                                return std::unexpected(std::move(replaced.error()));
                            }
                            std::ranges::move(detail::updateWarnings(replacing, reference), std::back_inserter(report.warnings));
                            footprintChanges[at].push_back({SchematicUpdateAction::Replace, "FootprintInstance", old.uuid(), reference, "@footprint",
                                                            old.footprint.libraryId, base});
                            results.insert_or_assign(at, std::move(*replaced));
                            keep.emplace_back(at, base);
                        }
                    }
                    // Footprints left over: stale alternatives, or duplicates.
                    for (const std::size_t at : remaining) {
                        const auto& old = qicad::get<FootprintInstanceItem>(list[at]);
                        const bool protectedFootprint = hasAtom(old.footprint.attributes, "board_only");
                        if ((options.replaceFootprints || options.deleteUnusedFootprints) && !protectedFootprint && !locked(old, "deleted")) {
                            deleted.insert(at);
                            footprintChanges[at].push_back({SchematicUpdateAction::Delete, "FootprintInstance", old.uuid(), referenceOf(old), {}, old.footprint.libraryId, {}});
                        } else {
                            keep.emplace_back(at, base.empty() ? old.footprint.libraryId : base);
                        }
                    }
                    for (const auto& [at, id] : keep) {
                        const auto& old = qicad::get<FootprintInstanceItem>(list[at]);
                        auto [found, fresh] = results.try_emplace(at, old);
                        updatedFootprint(found->second, each, id, variantNames, options, fabText, environment.project != nullptr);
                        recordFootprintChanges(old, found->second, reference, footprintChanges[at]);
                        linkedItems[component].push_back(at);
                    }
                    for (const auto& id : missing) {
                        const auto found = definition(id, reference);
                        if (!found) {
                            continue;
                        }
                        FootprintInstanceItem blank({}, "F.Cu");
                        blank.setPosition(geo::RigidTransform(anchor.at));
                        blank.uuid() = newUuid();
                        std::vector<Error> replacing;
                        auto made = detail::replacedFootprint(m, shown, blank, *found, id, reference, replacing);
                        if (!made) {
                            return std::unexpected(std::move(made.error()));
                        }
                        std::ranges::move(detail::updateWarnings(replacing, reference), std::back_inserter(report.warnings));
                        updatedFootprint(*made, each, id, variantNames, options, fabText, environment.project != nullptr);
                        addedChanges.push_back({SchematicUpdateAction::Add, "FootprintInstance", made->uuid(), reference, "@footprint", std::nullopt, id});
                        report.added.push_back(*made->uuid());
                        linkedAdded[component].push_back(added.size());
                        added.push_back(std::move(*made));
                    }
                }

                arrangeAdded(added, anchor, shown, netlist, design, report.warnings);

                // Footprints no component matched keep all but their link.
                for (const std::size_t at : unused) {
                    const auto& old = qicad::get<FootprintInstanceItem>(list[at]);
                    if (options.deleteUnusedFootprints && !hasAtom(old.footprint.attributes, "board_only") && !locked(old, "deleted")) {
                        deleted.insert(at);
                        footprintChanges[at].push_back({SchematicUpdateAction::Delete, "FootprintInstance", old.uuid(), referenceOf(old), {}, old.footprint.libraryId, {}});
                    } else if (old.path && !old.path->empty()) {
                        FootprintInstanceItem kept = old;
                        kept.path.reset();
                        footprintChanges[at].push_back({SchematicUpdateAction::Unlink, "FootprintInstance", old.uuid(), referenceOf(old), "@path", *old.path, {}});
                        results.insert_or_assign(at, std::move(kept));
                    }
                }

                // Copper follows the pads, the board still as it was.
                std::map<std::size_t, FootprintInstanceItem> remaining;
                for (const auto& [at, footprint] : results) {
                    if (!deleted.contains(at)) {
                        remaining.emplace(at, footprint);
                    }
                }
                const std::map<std::size_t, std::string> nets = followingNets(m.document(), shown, remaining, deleted, present, report.warnings);
                std::map<std::size_t, board::Item> renetted;
                for (const auto& [at, net] : nets) {
                    const board::Item& item = list[at];
                    const auto note = [&](std::string type, const std::optional<NetName>& was, const std::optional<Uuid>& uuid) {
                        otherChanges.push_back({SchematicUpdateAction::Change, std::move(type), uuid, was ? was->name : std::string(), "@net",
                                                was ? std::optional(was->name) : std::nullopt, net.empty() ? std::nullopt : std::optional(net)});
                    };
                    if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
                        note("Segment", segment->net, segment->uuid());
                        renetted.emplace(at, withNet(*segment, net));
                    } else if (const auto* arc = qicad::getIf<board::TrackArcItem>(&item)) {
                        note("Arc", arc->net, arc->uuid());
                        renetted.emplace(at, withNet(*arc, net));
                    } else if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                        note("Via", via->net, via->uuid());
                        renetted.emplace(at, withNet(*via, net));
                    } else if (const auto* zone = qicad::getIf<board::ZoneItem>(&item)) {
                        note("Zone", zone->net, zone->uuid());
                        renetted.emplace(at, withNet(*zone, net));
                    }
                }

                // Groups: each linked footprint joins the group its symbol is in,
                // by the group's UUID, leaving any other.
                std::map<std::size_t, GroupItem> groups;
                std::vector<GroupItem> newGroups;
                std::set<std::size_t> emptiedGroups;
                if (options.groupFootprints) {
                    const auto uuidOf = [&](std::size_t component, std::size_t index, bool isAdded) {
                        (void)component;
                        return isAdded ? *added[index].uuid() : *(results.contains(index) ? results.at(index).uuid() : qicad::get<FootprintInstanceItem>(list[index]).uuid());
                    };
                    // Each linked footprint, and the group (by UUID) it is to be in.
                    std::map<std::string, std::size_t> componentOfPath;
                    for (std::size_t component = 0; component < wanted.size(); ++component) {
                        for (const auto& path : wanted[component].paths) {
                            componentOfPath.try_emplace(path, component);
                        }
                    }
                    std::set<Uuid> linked;
                    for (std::size_t component = 0; component < wanted.size(); ++component) {
                        for (const std::size_t at : linkedItems[component]) {
                            if (!deleted.contains(at)) {
                                linked.insert(uuidOf(component, at, false));
                            }
                        }
                        for (const std::size_t index : linkedAdded[component]) {
                            linked.insert(uuidOf(component, index, true));
                        }
                    }
                    // A group's board UUID: a bare UUID as it is; a path, the
                    // version 5 UUID of its canonical form.  A nested group is
                    // named by its path, and one element of it is taken as a
                    // bare UUID, as the guide says KiCad takes it (so a nested
                    // group of the root sheet is not found).
                    const Uuid space("8b8b58e2-3d21-4a24-9dcf-42e0f14001a2");
                    const auto canonicalPath = [](const std::string& path) {
                        std::string out = lowered(path);
                        if (!out.starts_with('/')) {
                            out.insert(out.begin(), '/');
                        }
                        while (out.size() > 1 && out.ends_with('/')) {
                            out.pop_back();
                        }
                        return out;
                    };
                    const auto groupUuid = [&](const std::string& identity) {
                        if (identity.find('/') == std::string::npos) {
                            return Uuid(identity);
                        }
                        return nameBasedUuid(space, canonicalPath(identity)).value_or(Uuid(identity));
                    };
                    const auto nestedUuid = [&](const std::string& path) {
                        const std::string canonical = canonicalPath(path);
                        if (canonical.find('/', 1) == std::string::npos) {
                            return Uuid(canonical.substr(1));
                        }
                        return groupUuid(canonical);
                    };
                    std::vector<std::pair<Uuid, const netlist::Group*>> incoming;
                    std::set<Uuid> seen;
                    std::set<std::string> groupPaths;
                    for (const auto& group : netlist.groups) {
                        const Uuid uuid = groupUuid(group.uuid);
                        if (!seen.insert(uuid).second) {
                            report.warnings.push_back(warning(std::format("group {}: another group has its UUID, so it is left out", group.name)));
                            continue;
                        }
                        incoming.emplace_back(uuid, &group);
                        groupPaths.insert(canonicalPath(group.uuid));
                    }
                    std::set<Uuid> groupsThere = seen;
                    for (const auto& item : list) {
                        if (const auto* group = qicad::getIf<GroupItem>(&item); group != nullptr && group->uuid) {
                            groupsThere.insert(*group->uuid);
                        }
                    }
                    std::map<Uuid, std::vector<Uuid>> members;
                    for (const auto& [uuid, group] : incoming) {
                        auto& into = members[uuid];
                        for (const auto& member : group->members) {
                            if (const auto found = componentOfPath.find(member); found != componentOfPath.end()) {
                                for (const std::size_t at : linkedItems[found->second]) {
                                    if (!deleted.contains(at)) {
                                        into.push_back(uuidOf(found->second, at, false));
                                    }
                                }
                                for (const std::size_t index : linkedAdded[found->second]) {
                                    into.push_back(uuidOf(found->second, index, true));
                                }
                            } else if (groupPaths.contains(canonicalPath(member))) {
                                const Uuid nested = nestedUuid(member);
                                if (groupsThere.contains(nested) && nested != uuid) {
                                    into.push_back(nested);
                                    linked.insert(nested);
                                }
                            }
                        }
                    }
                    std::set<Uuid> matched;
                    for (std::size_t at = 0; at < list.size(); ++at) {
                        const auto* group = qicad::getIf<GroupItem>(&list[at]);
                        if (group == nullptr) {
                            continue;
                        }
                        GroupItem made = *group;
                        std::erase_if(made.members, [&](const Uuid& member) { return linked.contains(member); });
                        const auto found = group->uuid ? members.find(*group->uuid) : members.end();
                        if (found != members.end()) {
                            matched.insert(*group->uuid);
                            for (const Uuid& member : found->second) {
                                if (std::ranges::find(made.members, member) == made.members.end()) {
                                    made.members.push_back(member);
                                }
                            }
                        } else if (made.members.size() < 2 && made.members.size() < group->members.size()) {
                            emptiedGroups.insert(at);
                            otherChanges.push_back({SchematicUpdateAction::Delete, "Group", group->uuid, group->name, "@members", std::to_string(group->members.size()), {}});
                            continue;
                        }
                        if (made != *group) {
                            otherChanges.push_back({SchematicUpdateAction::Change, "Group", group->uuid, group->name, "@members",
                                                    std::to_string(group->members.size()), std::to_string(made.members.size())});
                            groups.emplace(at, std::move(made));
                        }
                    }
                    for (const auto& [uuid, group] : incoming) {
                        const auto& into = members[uuid];
                        if (into.empty() || matched.contains(uuid)) {
                            continue;
                        }
                        GroupItem made;
                        made.name = group->name;
                        made.uuid = uuid;
                        if (!group->libraryId.empty()) {
                            made.libraryId = group->libraryId;
                        }
                        made.members = into;
                        otherChanges.push_back({SchematicUpdateAction::Add, "Group", made.uuid, made.name, "@members", std::nullopt, std::to_string(into.size())});
                        newGroups.push_back(std::move(made));
                    }
                }

                // The list of variants.
                const std::optional<Unrecognized> variants = variantList(netlist);
                std::optional<std::size_t> variantsAt;
                for (std::size_t at = 0; at < list.size(); ++at) {
                    if (const auto* kept = qicad::getIf<Unrecognized>(&list[at]); kept != nullptr && kept->name() == "variants") {
                        variantsAt = at;
                        break;
                    }
                }
                const std::optional<Unrecognized> had = variantsAt ? std::optional(qicad::get<Unrecognized>(list[*variantsAt])) : std::nullopt;
                const bool variantsChange = had.has_value() != variants.has_value() ||
                                            (had && variants && !(detail::nodeOf(*had) == detail::nodeOf(*variants)));
                if (variantsChange) {
                    const std::string before = variantListText(had);
                    const std::string after = variantListText(variants);
                    otherChanges.push_back({SchematicUpdateAction::Change, "Variants", std::nullopt, std::string(), "@names",
                                            before.empty() ? std::nullopt : std::optional(before), after.empty() ? std::nullopt : std::optional(after)});
                }

                // The report, footprint by footprint in board order.
                for (auto& [at, changes] : footprintChanges) {
                    report.changes.insert(report.changes.end(), changes.begin(), changes.end());
                }
                report.changes.insert(report.changes.end(), addedChanges.begin(), addedChanges.end());
                report.changes.insert(report.changes.end(), otherChanges.begin(), otherChanges.end());

                // The board.
                const std::vector<ItemId> ids = m.document().itemIds();
                for (auto& [at, footprint] : results) {
                    if (deleted.contains(at) || footprint == qicad::get<FootprintInstanceItem>(list[at])) {
                        continue;
                    }
                    if (auto replaced = m.replaceItem(ids[at], board::Item(board::FootprintInstanceItemPtr(std::move(footprint)))); !replaced) {
                        return replaced;
                    }
                }
                for (auto& [at, item] : renetted) {
                    if (auto replaced = m.replaceItem(ids[at], std::move(item)); !replaced) {
                        return replaced;
                    }
                }
                for (auto& [at, group] : groups) {
                    if (auto replaced = m.replaceItem(ids[at], board::Item(GroupItemPtr(std::move(group)))); !replaced) {
                        return replaced;
                    }
                }
                if (variantsChange) {
                    if (variantsAt && variants) {
                        if (auto replaced = m.replaceItem(ids[*variantsAt], board::Item(*variants)); !replaced) {
                            return replaced;
                        }
                    } else if (variantsAt) {
                        if (auto removed = m.removeItem(ids[*variantsAt]); !removed) {
                            return removed;
                        }
                    } else if (auto inserted = m.insertItem(0, board::Item(*variants)); !inserted) {
                        // The header's, ahead of the board's items.
                        return std::unexpected(inserted.error());
                    }
                }
                for (const std::size_t at : deleted) {
                    if (auto removed = m.removeItem(ids[at]); !removed) {
                        return removed;
                    }
                }
                for (const std::size_t at : emptiedGroups) {
                    if (auto removed = m.removeItem(ids[at]); !removed) {
                        return removed;
                    }
                }
                for (auto& footprint : added) {
                    m.addItem(board::Item(board::FootprintInstanceItemPtr(std::move(footprint))));
                }
                for (auto& group : newGroups) {
                    m.addItem(board::Item(GroupItemPtr(std::move(group))));
                }
                return {};
            });
            if (!done) {
                return std::unexpected(std::move(done.error()));
            }
            report.applied = !report.changes.empty();
            detail::placeWarnings(report.warnings, board);
            return report;
        }

    }  // namespace

    Result<board::SchematicUpdateReport> Board::updateFromSchematic(const Schematic& schematic, const Environment& environment,
                                                                    const board::SchematicUpdateOptions& options) {
        netlist::Options chosen;
        chosen.format = netlist::Format::KiCad;
        chosen.variant = environment.variant;
        Environment shown = environment;
        shown.schematic = &schematic;
        // The design is kept for laying out the footprints added.
        auto design = detail::netlistDesign(schematic, shown, chosen);
        if (!design) {
            return std::unexpected(std::move(design.error()));
        }
        const netlist::Netlist made = detail::netlistTree(**design, true, false);
        auto report = updatedBoard(*this, made, environment, options, design->get());
        if (report) {
            const auto netlistWarnings = detail::updateWarnings(made.warnings);
            report->warnings.insert(report->warnings.begin(), netlistWarnings.begin(), netlistWarnings.end());
        }
        return report;
    }

    Result<board::SchematicUpdateReport> Board::updateFromNetlist(const netlist::Netlist& netlist, const Environment& environment,
                                                                  const board::SchematicUpdateOptions& options) {
        return updatedBoard(*this, netlist, environment, options, nullptr);
    }

}  // namespace qicad
