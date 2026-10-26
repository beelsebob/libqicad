// General board settings and board-level properties.  The conventions of
// board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/drawing.hpp"

namespace kicad {

    struct GeneralSettings {
        std::optional<double> thickness;
        std::optional<bool> legacy_teardrops;
        Extra extra;

        friend bool operator==(const GeneralSettings&, const GeneralSettings&) = default;
    };

    /// Board-level `(property NAME VALUE)`.
    struct BoardProperty {
        std::string name;
        std::string value;

        friend bool operator==(const BoardProperty&, const BoardProperty&) = default;
    };

}  // namespace kicad
