/// @file
/// The text variables of footprints: see Detail/FootprintVariables.hpp.
#include "Detail/FootprintVariables.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Detail/BoardText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"

namespace qicad {

    namespace {

        /// `value` in general decimal form, to six significant digits.
        std::string generalNumber(double value) {
            char buffer[32];
            std::snprintf(buffer, sizeof buffer, "%g", value);
            return buffer;
        }

        /// `millimetres` as a display length: up to ten decimal places, no
        /// trailing zeroes, and " mm".
        std::string displayLength(double millimetres) {
            char buffer[64];
            std::snprintf(buffer, sizeof buffer, "%.10f", millimetres);
            std::string out = buffer;
            out.erase(out.find_last_not_of('0') + 1);
            if (out.ends_with('.')) {
                out.pop_back();
            }
            if (out == "-0") {
                out = "0";
            }
            return out + " mm";
        }

        /// `name` lowered, ASCII letters only.
        std::string lowered(std::string name) {
            for (char& c : name) {
                if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            return name;
        }

    }  // namespace

    StringMap detail::storedFields(const board::FootprintInstanceItem& footprint, const std::optional<std::string>& variant) {
        StringMap out;
        const board::FootprintVariant* selected = nullptr;
        for (const auto& child : footprint.footprint.items) {
            if (const auto* property = qicad::getIf<board::FootprintProperty>(&child)) {
                out.emplace(property->name, property->attributes.text.text);
            } else if (const auto* candidate = qicad::getIf<board::FootprintVariant>(&child)) {
                if (variant && candidate->name == *variant) {
                    selected = candidate;
                }
            }
        }
        if (selected) {
            for (const VariantField& field : selected->fields) {
                out.insert_or_assign(field.name, field.value);
            }
        }
        return out;
    }

    std::optional<std::string> board::FootprintInstanceItem::field(std::string_view name, const Environment& environment) const {
        const StringMap stored = detail::storedFields(*this, environment.variant);
        const auto found = stored.find(std::string(name));
        if (found == stored.end()) {
            return std::nullopt;
        }
        if (found->second.contains('{')) {
            if (const auto scope = detail::footprintScope(*this, environment)) {
                return scope->shownText(found->second);
            }
        }
        return found->second;
    }

    std::string board::FootprintInstanceItem::reference(const Environment& environment) const { return field("Reference", environment).value_or(""); }

    ComponentProperties board::FootprintInstanceItem::componentProperties(const Environment& environment) const {
        StringMap fields = detail::storedFields(*this, environment.variant);
        if (std::ranges::any_of(fields, [](const auto& field) { return field.second.contains('{'); })) {
            if (const auto scope = detail::footprintScope(*this, environment)) {
                for (auto& [name, value] : fields) {
                    if (value.contains('{')) {
                        value = scope->shownText(value);
                    }
                }
            }
        }
        const auto found = fields.find("Reference");
        std::string reference = found == fields.end() ? std::string() : found->second;
        return {std::move(reference), std::move(fields)};
    }

    std::optional<std::string> detail::footprintValue(const FootprintValues& values, const std::string& name) {
        constexpr std::string_view prefix = "PROPERTY.";
        if (!name.starts_with(prefix)) {
            const auto found = values.variables.find(name);
            return found == values.variables.end() ? std::nullopt : std::optional(found->second);
        }
        std::string key = lowered(name.substr(prefix.size()));
        std::ranges::replace(key, '_', ' ');
        if (key == "component class") {
            return values.componentClass ? values.componentClass() : std::nullopt;
        }
        const auto found = values.properties.find(key);
        return found == values.properties.end() ? std::nullopt : std::optional(found->second);
    }

    std::string detail::shownText(const std::string& text, const Environment& environment, const StringMap& local) {
        if (!environment.board || text.find('{') == std::string::npos) {
            return text;
        }
        return environment.withTextScope(local).shownText(text);
    }

    std::optional<Environment> detail::footprintScope(const board::FootprintInstanceItem& footprint, const Environment& environment) {
        if (!environment.board) {
            return std::nullopt;
        }
        return inFootprintScope(environment, std::make_shared<const FootprintValues>(footprintValues(footprint, *environment.board, environment)));
    }

    Environment detail::inFootprintScope(const Environment& environment, std::shared_ptr<const FootprintValues> values, const StringMap& local) {
        StringMap variables = values->variables;
        return environment
            .withTextScope(std::move(variables),
                           [values = std::move(values)](const std::string& name) {
                               return name.starts_with("PROPERTY.") ? footprintValue(*values, name) : std::nullopt;
                           })
            .withTextScope(local);
    }

    detail::FootprintValues detail::footprintValues(const board::FootprintInstanceItem& footprint, const Board& board, const Environment& environment) {
    const board::FootprintContent& content = footprint.footprint;
        FootprintValues out;
        StringMap& variables = out.variables;
        const board::FootprintVariant* variant = nullptr;
        std::vector<std::string> fieldNames;
        for (const auto& child : content.items) {
            if (const auto* property = qicad::getIf<board::FootprintProperty>(&child)) {
                if (variables.emplace(property->name, property->attributes.text.text).second) {
                    fieldNames.push_back(property->name);
                }
            } else if (const auto* candidate = qicad::getIf<board::FootprintVariant>(&child)) {
                if (environment.variant && candidate->name == *environment.variant) {
                    variant = candidate;
                }
            }
        }
        if (variant) {
            for (const VariantField& field : variant->fields) {
                variables.insert_or_assign(field.name, field.value);
            }
        }
        // The fields as stored or overridden, before the tokens below can
        // shadow one of the same name.
        StringMap fields;
        for (const std::string& name : fieldNames) {
            fields.emplace(name, variables.at(name));
        }
        for (const auto& [name, field] : {std::pair{"REFERENCE", "Reference"}, std::pair{"VALUE", "Value"}}) {
            if (auto found = variables.find(field); found != variables.end()) {
                variables.insert_or_assign(name, found->second);
            }
        }
        variables.insert_or_assign("LAYER", footprint.layer());
        const std::size_t colon = content.libraryId.find(':');
        variables.insert_or_assign("FOOTPRINT_LIBRARY", colon == std::string::npos ? std::string{} : content.libraryId.substr(0, colon));
        variables.insert_or_assign("FOOTPRINT_NAME", colon == std::string::npos ? content.libraryId : content.libraryId.substr(colon + 1));
        const auto attribute = [&](const char* name) { return std::ranges::find(content.attributes, name) != content.attributes.end(); };
        const auto overridden = [&](const char* name, std::optional<bool> board::FootprintVariant::* member) {
            return (variant ? variant->*member : std::nullopt).value_or(attribute(name));
        };
        const bool excludedFromBom = overridden("exclude_from_bom", &board::FootprintVariant::excludeFromBom);
        const bool excludedFromPositionFiles = overridden("exclude_from_pos_files", &board::FootprintVariant::excludeFromPositionFiles);
        const bool excludedFromSimulation = overridden("exclude_from_sim", &board::FootprintVariant::excludeFromSimulation);
        const bool notPopulated = overridden("dnp", &board::FootprintVariant::dnp);
        const auto flag = [&](const char* name, bool set, const char* shown) { variables.insert_or_assign(name, set ? shown : ""); };
        flag("EXCLUDE_FROM_BOM", excludedFromBom, "Excluded from BOM");
        flag("EXCLUDE_FROM_POS_FILES", excludedFromPositionFiles, "Excluded from position files");
        flag("EXCLUDE_FROM_SIM", excludedFromSimulation, "Excluded from simulation");
        flag("EXCLUDE_FROM_BOARD", false, "");
        flag("DNP", notPopulated, "DNP");
        for (const auto& child : content.items) {
            const auto* pad = qicad::getIf<board::PadItem>(&child);
            if (!pad) {
                continue;
            }
            const std::string& number = pad->number;
            const NetName net = pad->net.value_or(NetName{});
            const std::size_t slash = net.name.rfind('/');
            variables.emplace("NET_NAME(" + number + ")", net.name);
            variables.emplace("SHORT_NET_NAME(" + number + ")", slash == std::string::npos ? net.name : net.name.substr(slash + 1));
            if (environment.project) {
                variables.emplace("NET_CLASS(" + number + ")", environment.project->effectiveNetClassName(net));
            }
            variables.emplace("PIN_NAME(" + number + ")", pad->pinFunction.value_or(""));
        }

        // The built-in display properties first, then the fields and
        // custom properties under names those leave free.
        StringMap& properties = out.properties;
        const auto property = [&](const char* name, std::optional<std::string> value) {
            if (value) {
                properties.emplace(lowered(name), std::move(*value));
            }
        };
        const auto boolean = [](bool value) { return std::optional<std::string>(value ? "true" : "false"); };
        const auto length = [](const std::optional<double>& value) { return value ? std::optional(displayLength(*value)) : std::nullopt; };
        const geo::RigidTransform position = footprint.position();
        property("Position X", displayLength(position.position.x()));
        property("Position Y", displayLength(position.position.y()));
        property("Layer", footprint.layer());
        property("Locked", boolean(footprint.locked()));
        char orientation[32];
        std::snprintf(orientation, sizeof orientation, "%.1f°", position.angle.normalisedSigned().degrees());
        property("Orientation", std::string(orientation));
        property("Scale X", generalNumber(footprint.scale.x()));
        property("Scale Y", generalNumber(footprint.scale.y()));
        if (auto found = fields.find("Reference"); found != fields.end()) {
            property("Reference", found->second);
        }
        property("Library Link", content.libraryId);
        property("Library Description", content.description);
        property("Keywords", content.tags);
        property("Height", length(content.height));
        // Its effective classes joined by commas, unresolved when they
        // cannot be decided: worked out only when asked for, as they
        // depend on the whole board.
        out.componentClass = [&footprint, &board, &environment]() -> std::optional<std::string> {
            if (auto* inputs = RecordingTextInputs::current()) {
                inputs->componentClasses = true;
            }
            const auto classes = board.componentClasses(footprint, environment);
            if (!classes) {
                return std::nullopt;
            }
            std::string names;
            for (const std::string& name : *classes) {
                names += (names.empty() ? "" : ",") + name;
            }
            return names;
        };
        property("Footprint Type", std::string(attribute("through_hole") ? "Through hole" : attribute("smd") ? "SMD" : "Unspecified"));
        property("Not in Schematic", boolean(attribute("board_only")));
        property("Exclude From Position Files", boolean(excludedFromPositionFiles));
        property("Exclude From Bill of Materials", boolean(excludedFromBom));
        property("Exclude From Simulation", boolean(excludedFromSimulation));
        property("Do not Populate", boolean(notPopulated));
        property("Exempt From Courtyard Requirement", boolean(attribute("allow_missing_courtyard")));
        property("Clearance Override", length(content.clearance));
        property("Solderpaste Margin Override", length(content.solderPasteMargin));
        property("Solderpaste Margin Ratio Override",
                 content.solderPasteMarginRatio ? std::optional(generalNumber(*content.solderPasteMarginRatio)) : std::nullopt);
        static constexpr const char* zoneConnections[] = {"Inherited", "None", "Thermal reliefs", "Solid", "Thermal reliefs for PTH"};
        const std::int64_t zoneConnect = content.zoneConnect.value_or(-1);
        if (zoneConnect >= -1 && zoneConnect <= 3) {
            property("Zone Connection Style", std::string(zoneConnections[zoneConnect + 1]));
        }
        for (const std::string& name : fieldNames) {
            properties.emplace(lowered(name), fields.at(name));
        }
        for (const CustomProperty& custom : content.customProperties) {
            properties.emplace(lowered(custom.name), custom.value);
        }
        // Each field shown in its own context: its layer, then the
        // footprint's values as stored, then the board's.  What it leaves
        // unresolved is left for the text that refers to it.
        const auto raw = std::make_shared<const FootprintValues>(out);
        for (const auto& child : content.items) {
            const auto* field = qicad::getIf<board::FootprintProperty>(&child);
            if (!field || field->attributes.text.text.find('{') == std::string::npos) {
                continue;
            }
            const StringMap local{{"LAYER", field->attributes.layer.value_or(footprint.layer())}};
            const std::string shown = board.expandTextVariables(raw->variables.at(field->name), inFootprintScope(environment, raw, local));
            out.variables.insert_or_assign(field->name, shown);
            if (field->name == "Reference" || field->name == "Value") {
                out.variables.insert_or_assign(field->name == "Reference" ? "REFERENCE" : "VALUE", shown);
            }
        }
        return out;
    }


}  // namespace qicad
