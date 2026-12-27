/// @file
/// What of a board is in the way of its tracks, as the routing takes it: flat outlines, each with how far it is to be kept from.
/// Millimetres, y down.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Routing/TrackRouting.hpp"

namespace qicad::routing {

    /// A board that tracks are routed on, as it stands. Neither it nor the board changes once anything has been asked of it, so that it can be used from any thread.
    struct RoutedBoard {
        std::shared_ptr<const Board> board;
        Environment environment;

        /// Each item's box, found the first time that they are asked for; none for one without.
        const std::vector<std::optional<geo::Box2d>>& boxes() const;

    private:
        mutable std::once_flag _boxed;
        mutable std::vector<std::optional<geo::Box2d>> _boxes;
    };

    /// How far flat sides may be from the curves that they are in place of.
    inline constexpr double flatness = 0.001;

    /// `shape`, to be kept `clearance` from.
    TrackObstacle flatObstacle(const geo::BRep2d& shape, double clearance);

    /// What `drilled` drills out, in board coordinates.
    geo::BRep2d drillShape(const board::DrilledHole& drilled);

    /// The first and last of `copperLayers` that `drilled` passes.
    std::pair<std::int32_t, std::int32_t> drilledLayers(const board::DrilledHole& drilled, const std::vector<board::LayerDefinition>& copperLayers);

    /// The canonical names of the copper layers `zone` is on.
    std::set<std::string> copperLayersOf(const Board& board, const board::ZoneItem& zone);

    /// What `zone`'s outlines enclose: the first less the rest.
    geo::BRep2d zoneRegion(const board::ZoneItem& zone);

    /// Whether `shape` covers `point`, or comes within `tolerance` of it. A `solid` one is taken without its holes, as a pad or via is.
    bool covers(const geo::BRep2d& shape, const Point2d& point, double tolerance, bool solid = false);

}  // namespace qicad::routing
