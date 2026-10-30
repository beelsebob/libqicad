// Reference points on boards and in footprints.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PlacedItem.hpp"

namespace kicad::board {

    /// A reference point, `(point (at X Y) [(size L)] [(layer L)] [(uuid U)]
    /// [(custom_property ...)] ...)`, on a board or in a footprint.
    struct ReferencePointItem : PlacedItem {
    public:
        explicit ReferencePointItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        std::optional<double> size;
        CustomProperties customProperties;

    private:
        /// The square of side `size` centred on the point (the point itself
        /// when it has no size).
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const ReferencePointItem&, const ReferencePointItem&) = default;
    };

}  // namespace kicad::board
