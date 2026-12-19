/// @file
/// Footprint variants.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Drawing.hpp"

namespace qicad::board {

    /// `(variant (name STRING) [(dnp BOOL)] [(exclude_from_bom BOOL)]
    /// [(exclude_from_pos_files BOOL)] [(exclude_from_sim BOOL)] (field ...) ...)`;
    /// an absent flag inherits the footprint's attribute.
    struct FootprintVariant {
        std::string name;                              ///< The variant's name.
        std::optional<bool> dnp;                       ///< Whether it is left unpopulated in this variant.
        std::optional<bool> excludeFromBom;            ///< Whether it is left out of this variant's bill of materials.
        std::optional<bool> excludeFromPositionFiles;  ///< Whether it is left out of this variant's position files.
        std::optional<bool> excludeFromSimulation;     ///< Whether it is left out of this variant's simulation.
        std::vector<VariantField> fields;              ///< The fields this variant gives other values.
        Extra extra;                                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const FootprintVariant&, const FootprintVariant&) = default;
    };

}  // namespace qicad::board
