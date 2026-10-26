// Schematic view state of the local project state file (`schematic`).  The
// conventions of project.hpp apply.
#pragma once

#include <optional>

#include "kicad/common.hpp"

namespace kicad::local_state {

    /// `schematic.selection_filter`
    struct SchematicSelectionFilter {
        std::optional<bool> locked_items;  ///< JSON: lockedItems
        std::optional<bool> symbols;
        std::optional<bool> text;
        std::optional<bool> wires;
        std::optional<bool> labels;
        std::optional<bool> pins;
        std::optional<bool> graphics;
        std::optional<bool> images;
        std::optional<bool> rule_areas;   ///< JSON: ruleAreas
        std::optional<bool> other_items;  ///< JSON: otherItems
        Json extra = Json::object();

        friend bool operator==(const SchematicSelectionFilter&, const SchematicSelectionFilter&) = default;
    };

    struct SchematicState {
        std::optional<SchematicSelectionFilter> selection_filter;
        std::optional<StringList> hierarchy_collapsed;
        Json extra = Json::object();

        friend bool operator==(const SchematicState&, const SchematicState&) = default;
    };

}  // namespace kicad::local_state
