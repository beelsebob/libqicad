// Properties (fields) of schematic objects and library symbols.  The
// conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/drawing.hpp"

namespace kicad::schematic {

    /// `(property [private] NAME VALUE (at X Y ANGLE) ...)`.  Names are opaque,
    /// except that sheets use "Sheetname" and "Sheetfile".
    struct Property {
        bool isPrivate = false;
        std::string name;
        std::string value;
        Placement at;  ///< Required, with an angle.
        std::optional<bool> hide;
        std::optional<bool> showName;
        std::optional<bool> doNotAutoplace;
        std::optional<Effects> effects;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const Property&, const Property&) = default;
    };

}  // namespace kicad::schematic
