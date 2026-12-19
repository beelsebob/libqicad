/// @file
/// General board settings and board-level properties.  The conventions of
/// Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Drawing.hpp"

namespace qicad::board {

    /// `(general [(thickness T)] [(legacy_teardrops B)])`: settings of the board as a whole.
    struct GeneralSettings {
        std::optional<double> thickness;      ///< The finished board's thickness, in mm.
        std::optional<bool> legacyTeardrops;  ///< Whether its teardrops are of the older kind.
        Extra extra;                          ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const GeneralSettings&, const GeneralSettings&) = default;
    };

    /// Board-level `(property NAME VALUE)`.
    struct Property {
        std::string name;   ///< The name a text variable gives it by.
        std::string value;  ///< The text it holds.

        friend bool operator==(const Property&, const Property&) = default;
    };

}  // namespace qicad::board
