/// @file
/// Schematic rule areas.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "QiCad/Drawing.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"

namespace qicad::schematic {

    /// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
    /// polyline boundary, closed by semantics.
    struct RuleAreaItem : qicad::Item {
        std::optional<bool> excludeFromSimulation;  ///< Whether the symbols in it are left out of simulation.
        std::optional<bool> inBom;                  ///< Whether the symbols in it are in the bill of materials.
        std::optional<bool> onBoard;                ///< Whether the symbols in it are on the board.
        std::optional<bool> dnp;                    ///< Whether the symbols in it are left unpopulated.
        std::optional<bool> locked;                 ///< Whether it is locked.
        ShapeItem boundary;                         ///< The area's outline.
        CustomProperties customProperties;          ///< Its `custom_property` records.

        /// The boundary's bounding box (see Graphic::boundingBox()).
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const RuleAreaItem&, const RuleAreaItem&) = default;
    };

}  // namespace qicad::schematic
