// Schematic view state of the local project state file (`schematic`).  The
// conventions of Project.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"

namespace kicad::localState {

    /// `schematic.selection_filter`
    struct SchematicSelectionFilter {
        std::optional<bool> lockedItems;  ///< JSON: lockedItems
        std::optional<bool> symbols;
        std::optional<bool> text;
        std::optional<bool> wires;
        std::optional<bool> labels;
        std::optional<bool> pins;
        std::optional<bool> graphics;
        std::optional<bool> images;
        std::optional<bool> ruleAreas;   ///< JSON: ruleAreas
        std::optional<bool> otherItems;  ///< JSON: otherItems
        Json extra = Json::object();

        friend bool operator==(const SchematicSelectionFilter&, const SchematicSelectionFilter&) = default;
    };

    struct SchematicState {
        std::optional<SchematicSelectionFilter> selectionFilter;
        StringList hierarchyCollapsed;
        Json extra = Json::object();

        friend bool operator==(const SchematicState&, const SchematicState&) = default;
    };

}  // namespace kicad::localState
