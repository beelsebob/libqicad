// Schematic rule areas.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "QiCad/Drawing.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"

namespace qicad::schematic {

    /// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
    /// polyline boundary, closed by semantics.
    struct RuleAreaItem : qicad::Item {
        std::optional<bool> excludeFromSimulation;
        std::optional<bool> inBom;
        std::optional<bool> onBoard;
        std::optional<bool> dnp;
        std::optional<bool> locked;
        ShapeItem boundary;
        CustomProperties customProperties;

        /// The boundary's bounding box (see Graphic::boundingBox()).
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const RuleAreaItem&, const RuleAreaItem&) = default;
    };

}  // namespace qicad::schematic
