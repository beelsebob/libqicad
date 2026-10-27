// Schematic rule areas.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/GraphicItem.hpp"
#include "KiCad/Item.hpp"

namespace kicad::schematic {

    /// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
    /// polyline boundary, closed by semantics.
    struct RuleAreaItem : kicad::Item {
        std::optional<bool> excludeFromSimulation;
        std::optional<bool> inBom;
        std::optional<bool> onBoard;
        std::optional<bool> dnp;
        std::optional<bool> locked;
        GraphicItem boundary;
        CustomProperties customProperties;
        Extra extra;

        /// The boundary's bounding box (see Graphic::boundingBox()).
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const RuleAreaItem&, const RuleAreaItem&) = default;
    };

}  // namespace kicad::schematic
