// Schematic rule areas.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>

#include "kicad/drawing.hpp"
#include "kicad/schematic/graphic.hpp"

namespace kicad::schematic {

    /// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
    /// polyline boundary, closed by semantics.
    struct RuleArea {
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> dnp;
        std::optional<bool> locked;
        Graphic boundary;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const RuleArea&, const RuleArea&) = default;
    };

}  // namespace kicad::schematic
