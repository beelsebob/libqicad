// Schematic rule areas.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/Graphic.hpp"

namespace kicad::schematic {

    /// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
    /// polyline boundary, closed by semantics.
    struct RuleArea {
        std::optional<bool> excludeFromSimulation;
        std::optional<bool> inBom;
        std::optional<bool> onBoard;
        std::optional<bool> dnp;
        std::optional<bool> locked;
        Graphic boundary;
        CustomProperties customProperties;
        Extra extra;

        /// The boundary's bounding box (see Graphic::boundingBox()).
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const RuleArea&, const RuleArea&) = default;
    };

}  // namespace kicad::schematic
