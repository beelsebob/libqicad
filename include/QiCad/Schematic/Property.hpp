/// @file
/// Properties (fields) of schematic objects and library symbols.  The
/// conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"

namespace qicad::schematic {

    /// `(property [private] NAME VALUE (at X Y ANGLE) ...)`.  Names are opaque,
    /// except that sheets use "Sheetname" and "Sheetfile".  `text` holds the
    /// value and its effects (see qicad::Text); `text.hidden` is the `hide`
    /// inside the effects, and `hide` the sibling one.
    struct Property {
        bool isPrivate = false;  ///< Whether it is the library's alone, not copied to a placed symbol.
        std::string name;        ///< The field's name.
        /// `(at X Y ANGLE)`: required, with an angle.
        geo::RigidTransform position;
        qicad::Text text;  ///< The field's value and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> hide;            ///< Whether it is hidden.
        std::optional<bool> showName;        ///< Whether its name is shown beside its value.
        std::optional<bool> doNotAutoplace;  ///< Whether it is left where it is when fields are placed automatically.
        CustomProperties customProperties;   ///< Its `custom_property` records.
        Extra extra;                         ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Property&, const Property&) = default;
    };

}  // namespace qicad::schematic
