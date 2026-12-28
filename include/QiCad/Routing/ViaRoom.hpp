/// @file
/// Where on a board there is room for vias, and how big those are, by its rules. Millimetres, y down.
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/TrackRouting.hpp"

namespace qicad::routing {

    /// How big a via and its hole are: unless something says otherwise, this.
    struct ViaSize {
        double diameter = 0.6, drill = 0.3;
    };

    /// What is further than this from a via, or than any rule asks, isn't in its way.
    inline constexpr double viaReach = 10;

    /// The limits that the project's design rules set, by their names in its file.
    struct RuleLimits {
        std::map<std::string, double> limits;

        explicit RuleLimits(const ProjectContext& context);

        /// That called `key`; `otherwise` where the project has none.
        double operator()(const std::string& key, double otherwise) const;
        double copperToEdge() const;
        double copperToHole() const;
        /// Whatever their nets.
        double holeToHole() const;
    };

    /// A via of `net`, empty for none, through the board at `point`, as big as its net class has it.
    board::ViaItem throughVia(const ProjectContext& context, const std::string& net, const Point2d& point);

    /// The canonical names of the copper layers of `board` that a via of `type` between `layers` is on.
    std::set<std::string> viaLayerNames(const Board& board, board::ViaType type, const std::optional<board::ViaLayers>& layers);

    /// Where there is room for a via, in part of a board. It doesn't change, so that it can be used from any thread, and stays as it is when the board goes.
    class ViaRoom {
    public:
        /// Whether there is at `point`, which has to be in the region that this was made for.
        bool at(const Point2d& point) const;

    private:
        friend class ViaTrial;
        ViaRoom(double half, double drillHalf, std::vector<TrackObstacle> copper, std::vector<TrackObstacle> holes);

        double _half, _drillHalf;
        /// What the via's copper keeps clear of, and what its hole does.
        TrackField _copper, _holes;
    };

    /// Vias that are only tried on a board, on a copy of it that has them too, for its rules to be asked about them. Each goes by its place among them.
    class ViaTrial {
    public:
        /// `board` and `context` have to outlive it.
        ViaTrial(const RoutedBoard& board, const ProjectContext& context, std::vector<board::ViaItem> vias);

        /// Whether they could be put on it: nothing else can be asked if not.
        bool isValid() const;

        /// How big via `which` is to be, as it is and the rules have it.
        ViaSize size(std::size_t which) const;
        /// Whether the rules keep it out of where it is.
        bool isDisallowed(std::size_t which) const;
        /// How far it is to be from what has no rule of its own on `layer`, if anything says.
        std::optional<double> clearance(std::size_t which, const std::string& layer) const;
        /// The room in `region` for vias like it, but of `size`, among the items of the board but those at `without`. One of no net can be on `start`, if on
        /// anything.
        ViaRoom room(std::size_t which, const ViaSize& size, const geo::Box2d& region, const std::optional<board::ItemReference>& start = std::nullopt,
                     const std::set<std::size_t>& without = {}) const;

    private:
        board::ItemReference reference(std::size_t which) const;

        const RoutedBoard* _routed;
        const ProjectContext* _context;
        RuleLimits _limits;
        std::vector<board::ViaItem> _vias;
        /// Null when they couldn't be put on it.
        std::shared_ptr<const Board> _board;
        std::optional<ClearanceResolver> _resolver;
    };

}  // namespace qicad::routing
