/// @file
/// Schematic rule areas.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Drawing.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"

namespace qicad::schematic {

    /// `(variant (name STRING) [(dnp B)] [(exclude_from_sim B)] [(in_bom B)])` in a
    /// rule area's instance: the flags that differ in a design variant.  There is
    /// none for `on_board`.
    struct RuleAreaVariant {
        std::string name;                           ///< The variant's name.
        std::optional<bool> dnp;                    ///< Whether the symbols in the area are left unpopulated.
        std::optional<bool> excludeFromSimulation;  ///< Whether the symbols in the area are left out of simulation.
        std::optional<bool> inBom;                  ///< Whether the symbols in the area are in the bill of materials.
        Extra extra;                                ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const RuleAreaVariant&, const RuleAreaVariant&) = default;
    };

    /// `(path UUID-PATH (variant ...)...)` in a rule area's `instances`: the area
    /// in one use of its sheet.
    struct RuleAreaSheetInstance {
        std::string path;                       ///< The UUIDs of the sheets from the root, each after a slash.
        std::vector<RuleAreaVariant> variants;  ///< How it differs in each variant.
        Extra extra;                            ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const RuleAreaSheetInstance&, const RuleAreaSheetInstance&) = default;
    };

    /// The flags a rule area has in one use of its sheet and one variant.
    struct RuleAreaFlags {
        bool excludeFromSimulation = false;  ///< Whether the symbols in it are left out of simulation.
        bool inBom = true;                   ///< Whether the symbols in it are in the bill of materials.
        bool onBoard = true;                 ///< Whether the symbols in it are on the board.
        bool dnp = false;                    ///< Whether the symbols in it are left unpopulated.

        friend bool operator==(const RuleAreaFlags&, const RuleAreaFlags&) = default;
    };

    /// `(rule_area FLAGS... [(locked yes)] [(instances ...)] (polyline ...) ...)`:
    /// exactly one polyline boundary, closed by semantics.
    struct RuleAreaItem : qicad::Item {
        std::optional<bool> excludeFromSimulation;  ///< Whether the symbols in it are left out of simulation.
        std::optional<bool> inBom;                  ///< Whether the symbols in it are in the bill of materials.
        std::optional<bool> onBoard;                ///< Whether the symbols in it are on the board.
        std::optional<bool> dnp;                    ///< Whether the symbols in it are left unpopulated.
        std::optional<bool> locked;                 ///< Whether it is locked.
        ShapeItem boundary;                         ///< The area's outline.
        /// Its flags in each variant, on each use of its sheet, for each project.
        std::vector<InstanceProject<RuleAreaSheetInstance>> instances;
        CustomProperties customProperties;          ///< Its `custom_property` records.

        /// Its flags on the use of its sheet whose instance path is `sheetPath`, in
        /// the project called `project`, with the overrides of `variant` (none for
        /// the base).  A flag no override gives is the area's own.
        [[nodiscard]] RuleAreaFlags flags(std::string_view project, std::string_view sheetPath, std::optional<std::string_view> variant) const;

        /// The boundary's bounding box (see Graphic::boundingBox()).
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const RuleAreaItem&, const RuleAreaItem&) = default;
    };

}  // namespace qicad::schematic
