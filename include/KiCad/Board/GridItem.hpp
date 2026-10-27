// Grid items.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Item.hpp"

namespace kicad::board {

    enum class GridKind {
        Cartesian,  ///< `xy`
        Polar,      ///< `polar`
    };

    /// `(affects (cursor B) (routing B) (placement B))`
    struct GridAffects {
        std::optional<bool> cursor;
        std::optional<bool> routing;
        std::optional<bool> placement;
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
    struct GridItem : kicad::Item {
        GridKind kind = GridKind::Cartesian;
        std::optional<Point2d> at;
        /// Two lengths for a Cartesian grid; a radial length then an angle in
        /// degrees for a polar one.
        std::optional<Vector2d> extent;
        /// As `extent`.
        std::optional<Vector2d> spacing;
        std::optional<Angled> angle;
        std::optional<std::int64_t> priority;
        std::optional<std::int64_t> tickInterval;
        std::optional<GridAffects> affects;
        std::optional<bool> locked;
        std::optional<Uuid> uuid;
        CustomProperties customProperties;
        Extra extra;

        /// The smallest axis-aligned box containing the turned rectangle or
        /// sector.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        /// Whether `point` lies in the turned rectangle or sector.
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const GridItem&, const GridItem&) = default;
    };

}  // namespace kicad::board
