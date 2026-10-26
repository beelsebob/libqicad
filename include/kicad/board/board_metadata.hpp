// General board settings and board-level properties.  The conventions of
// board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/drawing.hpp"

namespace kicad::board {

    struct GeneralSettings {
        std::optional<double> thickness;
        std::optional<bool> legacy_teardrops;
        Extra extra;

        friend bool operator==(const GeneralSettings&, const GeneralSettings&) = default;
    };

    /// Board-level `(property NAME VALUE)`.
    struct Property {
        std::string name;
        std::string value;

        friend bool operator==(const Property&, const Property&) = default;
    };

}  // namespace kicad::board
