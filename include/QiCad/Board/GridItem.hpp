/// @file
/// Grid items.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// How a grid is laid out.
    enum class GridKind {
        Cartesian,  ///< `xy`: rows and columns.
        Polar,      ///< `polar`: rings and spokes.
    };

    /// `(affects (cursor B) (routing B) (placement B))`
    struct GridAffects {
        bool cursor = false;     ///< Whether the cursor snaps to it.
        bool routing = false;    ///< Whether routing snaps to it.
        bool placement = false;  ///< Whether placement snaps to it.
        Extra extra;             ///< What else it holds: comments, and members this library does not type.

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
        /// A grid at `position`, on `layer`.
        explicit GridItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        GridKind kind = GridKind::Cartesian;  ///< How it is laid out.
        /// Two lengths for a Cartesian grid; a radial length then an angle in
        /// degrees for a polar one.
        std::optional<Vector2d> extent;
        /// As `extent`.
        std::optional<Vector2d> spacing;
        std::optional<Angled> angle;               ///< How it is turned about its position.
        std::optional<std::int64_t> priority;      ///< Its priority among the grids.
        std::optional<std::int64_t> tickInterval;  ///< Its `tick_interval`, a whole number.
        std::optional<GridAffects> affects;        ///< What snaps to it.
        CustomProperties customProperties;         ///< Its `custom_property` records.
        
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
