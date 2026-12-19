/// @file
/// Schematic view state of the local project state file (`schematic`).  The
/// conventions of Project.hpp apply.
#pragma once

#include <optional>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::localState {

    /// `schematic.selection_filter`
    struct SchematicSelectionFilter {
        std::optional<bool> lockedItems;  ///< JSON: lockedItems
        std::optional<bool> symbols;      ///< `symbols`: whether symbols can be selected.
        std::optional<bool> text;         ///< `text`: whether text can be selected.
        std::optional<bool> wires;        ///< `wires`: whether wires can be selected.
        std::optional<bool> labels;       ///< `labels`: whether labels can be selected.
        std::optional<bool> pins;         ///< `pins`: whether pins can be selected.
        std::optional<bool> graphics;     ///< `graphics`: whether graphics can be selected.
        std::optional<bool> images;       ///< `images`: whether images can be selected.
        std::optional<bool> ruleAreas;    ///< JSON: ruleAreas
        std::optional<bool> otherItems;   ///< JSON: otherItems
        Json extra = Json::object();      ///< Members this library does not type, kept as read.

        friend bool operator==(const SchematicSelectionFilter&, const SchematicSelectionFilter&) = default;
    };

    /// `schematic`: how schematics are shown.
    struct SchematicState {
        std::optional<SchematicSelectionFilter> selectionFilter;  ///< `selection_filter`: what can be selected.
        StringList hierarchyCollapsed;                            ///< `hierarchy_collapsed`: the entries folded away in the hierarchy.
        Json extra = Json::object();                              ///< Members this library does not type, kept as read.

        friend bool operator==(const SchematicState&, const SchematicState&) = default;
    };

}  // namespace qicad::localState
