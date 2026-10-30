// Properties (fields) of schematic objects and library symbols.  The
// conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"

namespace kicad::schematic {

    /// `(property [private] NAME VALUE (at X Y ANGLE) ...)`.  Names are opaque,
    /// except that sheets use "Sheetname" and "Sheetfile".  `text` holds the
    /// value and its effects (see kicad::Text); `text.hidden` is the `hide`
    /// inside the effects, and `hide` the sibling one.
    struct Property {
        bool isPrivate = false;
        std::string name;
        /// `(at X Y ANGLE)`: required, with an angle.
        geometry::RigidTransform position;
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> hide;
        std::optional<bool> showName;
        std::optional<bool> doNotAutoplace;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const Property&, const Property&) = default;
    };

}  // namespace kicad::schematic
