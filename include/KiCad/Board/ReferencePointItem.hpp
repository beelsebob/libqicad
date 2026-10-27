// Reference points on boards and in footprints.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Item.hpp"

namespace kicad::board {

    /// A reference point, `(point (at X Y) [(size L)] [(layer L)] [(uuid U)]
    /// [(custom_property ...)] ...)`, on a board or in a footprint.
    struct ReferencePointItem : kicad::Item {
        Point2d at;
        std::optional<double> size;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        CustomProperties customProperties;
        Extra extra;

        /// The square of side `size` centred on the point (the point itself
        /// when it has no size).
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const ReferencePointItem&, const ReferencePointItem&) = default;
    };

}  // namespace kicad::board
