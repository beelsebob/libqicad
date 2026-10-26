// Reference points on boards and in footprints.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::board {

    /// A reference point, `(point (at X Y) [(size L)] [(layer L)] [(uuid U)]
    /// [(custom_property ...)] ...)`, on a board or in a footprint.
    struct ReferencePoint {
        Point2d at;
        std::optional<double> size;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        CustomProperties customProperties;
        Extra extra;

        /// The square of side `size` centred on the point (the point itself
        /// when it has no size).
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const ReferencePoint&, const ReferencePoint&) = default;
    };

}  // namespace kicad::board
