// Footprint variants.  The conventions of board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/drawing.hpp"

namespace kicad::board {

    /// `(field (name STRING) (value STRING))` inside a footprint variant.
    struct VariantField {
        std::string name;
        std::string value;
        Extra extra;

        friend bool operator==(const VariantField&, const VariantField&) = default;
    };

    /// `(variant (name STRING) [(dnp BOOL)] [(exclude_from_bom BOOL)]
    /// [(exclude_from_pos_files BOOL)] (field ...) ...)`
    struct FootprintVariant {
        std::string name;
        std::optional<bool> dnp;
        std::optional<bool> exclude_from_bom;
        std::optional<bool> exclude_from_pos_files;
        std::vector<VariantField> fields;
        Extra extra;

        friend bool operator==(const FootprintVariant&, const FootprintVariant&) = default;
    };

}  // namespace kicad::board
