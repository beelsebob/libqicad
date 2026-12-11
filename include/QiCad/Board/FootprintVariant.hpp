// Footprint variants.  The conventions of Board.hpp apply.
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
        std::string name;
        std::optional<bool> dnp;
        std::optional<bool> excludeFromBom;
        std::optional<bool> excludeFromPositionFiles;
        std::optional<bool> excludeFromSimulation;
        std::vector<VariantField> fields;
        Extra extra;

        friend bool operator==(const FootprintVariant&, const FootprintVariant&) = default;
    };

}  // namespace qicad::board
