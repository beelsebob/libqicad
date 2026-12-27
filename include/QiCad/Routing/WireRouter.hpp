/// @file
/// Draws wires on a board: from what is on it to wherever a pointer goes, one alone or all those of a bus, clear of the rest of it by its rules.
/// Millimetres, y down. Layers go by their canonical names.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Clearances.hpp"
#include "QiCad/Geometry/OutlineSide.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/TrackBus.hpp"

namespace qicad::routing {

    namespace detail {
        struct BusStart;
        class BusPath;
    }  // namespace detail

    /// How a wire turns: by 45 degrees, or where there is no other way, 90; or only along the axes; and at sharp corners, or round ones, as big as there
    /// is room for up to ten times the wire's width, or two millimetres if that is more.
    enum class WireCorners {
        Slanted,
        Square,
        SlantedRound,
        SquareRound
    };

    /// Somewhere that a wire can start from, or go to: the middle of a pad or via, or a place on a track, its end if that is near.
    struct WireJoint {
        Point2d point;
        /// Empty for none.
        std::string net;
        /// Which of the copper layers asked for it is on, in that order.
        std::vector<std::string> layers;
        board::ItemReference reference;
        /// Whether it is a pad's or via's, rather than on a track.
        bool isLand = false;
    };

    struct WireRoute;
    using WireRoutePtr = std::shared_ptr<const WireRoute>;
    using WireRoutes = std::vector<WireRoutePtr>;

    /// A way for a wire on one layer; or, from a path that is a bus's, for the middle of its wires. It is straight between its points, until it is finished: then
    /// those that are round corners are where its sides would meet.
    struct WireRoute {
        /// Both ends included. Fewer than two when there is no way on from the start.
        std::vector<Point2d> points;
        double width = 0;
        std::string layer;
        /// Empty for none.
        std::string net;
        /// Whether it gets to where it was asked to; else it goes as near as it can.
        bool arrives = false;
        /// How many of its stretches, from its start, are settled, as TrackRoute has it.
        std::size_t settledCount = 0;
        WireCorners corners = WireCorners::Slanted;
        /// Its shape, when that isn't just straight between its points.
        std::optional<CornerPath> path = std::nullopt;
        /// Whether it is one of the wires of a bus.
        bool isOfBus = false;

        /// Which way it is going at its end; nought if it goes nowhere.
        Vector2d heading() const;
        /// For the middle of a bus: whether its wires go apart at its end, to what they are to be on.
        bool endsOnJoints() const;
        /// Each from the end of the one before, the first from the first point.
        std::vector<geo::OutlineSide> sides() const;
        /// Its points, with more along what is round, for it to be shown by.
        std::vector<Point2d> shownPoints() const;

    private:
        friend class detail::BusPath;

        /// For the middle of a bus: what it starts from, on each of its ways; and what it ends at, on the last, if that is on anything.
        std::shared_ptr<const detail::BusStart> _busStart;
        std::shared_ptr<const BusEnd> _busEnd;
        /// Where some wires of a bus end on a part that it goes past: those; and what finds the ways of the rest, and the way it found, which this is
        /// otherwise like.
        WireRoutePtr _ended;
        std::shared_ptr<detail::BusPath> _rest;
        WireRoutePtr _ofRest;
        /// What it goes on from, if that has to be known.
        WireRoutePtr _before;
        /// The wires of it alone, once they have been found, none if there isn't room for them; and which path found them, nought for none yet.
        mutable std::optional<WireRoutes> _finished;
        mutable std::uint64_t _finisher = 0;
    };

    /// What a path is to find a way for.
    struct WireRequest {
        Point2d start;
        /// Which way what it goes on from arrives at `start`; nought if it does from nothing. That of `after`, if there is one.
        Vector2d heading{0, 0};
        /// The way that it goes on from.
        WireRoutePtr after = nullptr;
        /// Any way at all that it is to set off; nought for none.
        Vector2d tangent{0, 0};
        Point2d end;
        /// The way the pointer went from `start` to `end`, as `extendGuide` has it, and how exactly it was moved.
        std::vector<Point2d> guide = {};
        double tolerance = 1;
        WireCorners corners = WireCorners::Slanted;
        /// The way last found from `start`, to an end near this one, which is kept to where it can be.
        WireRoutePtr previous = nullptr;
    };

    /// Finds ways for one wire, or for all those of a bus together, on one layer from what they start on. It stays right only while the board does.
    class WirePath {
    public:
        virtual ~WirePath() = default;

        /// How wide its wire is, where there is room; or all those of a bus side by side.
        virtual double width() const = 0;
        /// The nets of its wires; an empty one for a wire of none.
        virtual std::vector<std::string> nets() const = 0;
        virtual bool isBus() const = 0;

        /// Never null.
        WireRoutePtr route(WireRequest request);
        /// The wires that `routes`, each of which goes on from the one before, make: with their corners round, if they are to be; and of a bus, each of its own.
        /// None if there isn't room for those.
        virtual std::optional<WireRoutes> finished(const WireRoutes& routes) = 0;

    protected:
        virtual WireRoutePtr routeFrom(const WireRequest& request) = 0;
    };

    /// Finds what wires on a board can start from, and the paths that find their ways from there.
    class WireRouter {
    public:
        WireRouter(std::shared_ptr<const ProjectContext> context, std::shared_ptr<const RoutedBoard> board);

        /// The nets of the board that go in a bus with `net`, it included, as `busNets` has them.
        std::vector<std::string> busNets(const std::string& net) const;

        /// What is nearest to `point`, `reach` from it at the most, on any of `layers`: on the first of those before others, and pads and vias before tracks. With
        /// `net`, only what is of that.
        std::optional<WireJoint> jointNear(const Point2d& point, double reach, const std::vector<std::string>& layers,
                                           const std::optional<std::string>& net = std::nullopt) const;

        /// For a wire from `joint` on `layer`. Null if there is no such layer, or it can't be told what is in the way.
        std::shared_ptr<WirePath> path(const WireJoint& joint, const std::string& layer) const;
        /// For the wires of the bus that the net of `joint` is of, each from what is like that near it: null if there are no two.
        std::shared_ptr<WirePath> busPath(const WireJoint& joint, const std::string& layer) const;

    private:
        std::shared_ptr<const ProjectContext> _context;
        std::shared_ptr<const RoutedBoard> _board;
    };

}  // namespace qicad::routing
