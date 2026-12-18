// Grid items.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    enum class GridKind {
        Cartesian,
        Polar,
    };

    /// `(affects (cursor B) (routing B) (placement B))`
    struct GridAffects {
        bool cursor = false;
        bool routing = false;
        bool placement = false;
        Extra extra;

        friend bool operator==(const GridAffects&, const GridAffects&) = default;
    };

    /// `(grid_item xy|polar (at X Y) (extent A B) (spacing A B) [(angle D)]
    /// (priority N) (tick_interval N) (affects ...) [(locked B)] (uuid U) ...)`,
    /// from board::versions::gridItems: a construction aid.  A Cartesian grid
    /// covers the rectangle reaching `extent` either side of `at`; a polar grid
    /// the sector with its apex at `at`, of radius `extent.x()`, sweeping
    /// positively from angle zero through `extent.y()` degrees.  Either is
    /// then turned about `at` by `angle`.
    struct GridItem : public PlacedItem, ParentedItem {
    public:
        explicit GridItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        GridKind kind = GridKind::Cartesian;
        /// Two lengths for a Cartesian grid; a radial length then an angle in
        /// degrees for a polar one.
        std::optional<Vector2d> extent;
        /// As `extent`.
        std::optional<Vector2d> spacing;
        std::optional<Angled> angle;
        std::optional<std::int64_t> priority;
        std::optional<std::int64_t> tickInterval;
        std::optional<GridAffects> affects;
        CustomProperties customProperties;
        
        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] GridItem toBoardSpace() const { return *this; }

        friend bool operator==(const GridItem&, const GridItem&) = default;

    private:
        /// The smallest axis-aligned box containing the turned rectangle or
        /// sector.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// Whether `point` lies in the turned rectangle or sector.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
