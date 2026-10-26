// Properties (fields) of schematic objects and library symbols.  The
// conventions of schematic.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/drawing.hpp"

namespace kicad::schematic {

    /// `(property [private] NAME VALUE (at X Y ANGLE) ...)`.  Names are opaque,
    /// except that sheets use "Sheetname" and "Sheetfile".
    struct Property {
        bool is_private = false;
        std::string name;
        std::string value;
        Placement at;  ///< Required, with an angle.
        std::optional<bool> hide;
        std::optional<bool> show_name;
        std::optional<bool> do_not_autoplace;
        std::optional<Effects> effects;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const Property&, const Property&) = default;
    };

}  // namespace kicad::schematic
