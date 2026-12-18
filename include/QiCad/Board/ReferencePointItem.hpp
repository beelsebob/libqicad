// Reference points on boards and in footprints.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// A reference point, `(point (at X Y) [(size L)] [(layer L)] [(uuid U)]
    /// [(custom_property ...)] ...)`, on a board or in a footprint.
    struct ReferencePointItem : PlacedItem, ParentedItem {
    public:
        explicit ReferencePointItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        std::optional<double> size;
        CustomProperties customProperties;

        /// A copy in board coordinates with no parent(), its size
        /// kept.
        [[nodiscard]] ReferencePointItem toBoardSpace() const;

    private:
        /// The square of side `size` centred on the point (the point itself
        /// when it has no size).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const ReferencePointItem&, const ReferencePointItem&) = default;
    };

}  // namespace qicad::board
