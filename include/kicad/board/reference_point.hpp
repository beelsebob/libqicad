// Reference points on boards and in footprints.  The conventions of board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// A reference point, `(point (at X Y) [(size L)] [(layer L)] [(uuid U)]
    /// [(custom_property ...)] ...)`, on a board or in a footprint.
    struct ReferencePoint {
        Point at;
        std::optional<double> size;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const ReferencePoint&, const ReferencePoint&) = default;
    };

}  // namespace kicad::board
