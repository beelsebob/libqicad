/// @file
/// Finding ways for the wires of a bus together. Internal to the library.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/WireField.hpp"
#include "QiCad/Routing/TrackBus.hpp"
#include "QiCad/Routing/TrackRouting.hpp"
#include "QiCad/Routing/WireRouter.hpp"

namespace qicad::routing::detail {

    /// The radius that round corners have, where there is room: so many times the wire's width, or that if it is more.
    inline constexpr double curveWidths = 10, leastCurve = 2;

    inline bool isSquare(WireCorners corners) {
        return corners == WireCorners::Square || corners == WireCorners::SquareRound;
    }

    inline bool isRound(WireCorners corners) {
        return corners == WireCorners::SlantedRound || corners == WireCorners::SquareRound;
    }

    inline WireCorners cornersOf(bool isSquare, bool isRound) {
        return isSquare ? (isRound ? WireCorners::SquareRound : WireCorners::Square) : (isRound ? WireCorners::SlantedRound : WireCorners::Slanted);
    }

    /// The points of `routes`, which go on from each other, as one; and which of them are corners to be round, which one between two is if the
    /// second's are.
    std::pair<std::vector<Point2d>, std::vector<char>> joinedPoints(const WireRoutes& routes);

    /// `path` as a finished way for a wire of `net`, which `last` is the end of.
    std::shared_ptr<WireRoute> wireAlong(CornerPath path, double width, const std::string& net, const WireRoute& last);

    /// What the ways of a bus share, from what it starts on.
    struct BusStart {
        std::vector<std::string> nets;
        BusLanes lanes;
        BusEnd end;
        /// Whether its wires are as far apart as what they start or end on, not brought together: it only goes straight on.
        bool isStraight = false;
        /// Whether that is all there is of it: each wire's way, to what it ends on, is what `end` has of it. None for one that ends on nothing.
        bool isWhole = false;
    };

    /// A part that wires of a bus could end on.
    struct BusPart {
        /// Of each net, its pads.
        std::vector<std::vector<Point2d>> pads;
        /// The corners of the box about all of its pads' middles.
        Point2d low, high;
    };

    /// For each of `nets`, what a wire of a bus of them would be on by `point`, on the layer named `layer`: the pad or via of it nearest, or the
    /// end of a track; those like `joint`, and in the same footprint, before others. None for one with nothing near.
    std::vector<std::optional<Point2d>> jointsNear(const RoutedBoard& routed, const Point2d& point, const std::vector<std::string>& nets,
                                                   const WireJoint& joint, const std::string& layer);

    /// What is to be known of the vias that a bus ends on.
    struct ViaGaps {
        /// Each one's net, and how far it is to its edge.
        std::vector<std::string> nets;
        std::vector<double> half;
        /// How far apart the middles of each two have to be.
        std::vector<std::vector<double>> apart;
        /// How far from the edge of each the wire of each net is to be, by the wire and then the via.
        std::vector<std::vector<double>> wire;

        /// Which is of `net`; as many as there are if none is.
        std::size_t of(const std::string& net) const;
    };

    /// Finds ways for the middle of a bus, and makes those of its wires, side by side about it.
    class BusPath : public WirePath {
    public:
        /// What it finds ways for, and what is in the way of those.
        struct Wires {
            std::string layer;
            /// That of what was clicked.
            std::string net;
            std::vector<std::string> nets = {};
            /// What each starts on; and the one clicked, which is among them.
            std::vector<Point2d> joints = {};
            Point2d start = {};
            std::vector<WireField> fields = {};
            /// With no offsets.
            BusLanes lanes = {};
            /// All that is in the way of the bus as a whole, its own nets' too, as it is clear of what they start and end on; and that but for the vias, if there
            /// are any.
            std::shared_ptr<const TrackField> spine = nullptr, openSpine = nullptr;
            /// The biggest radius of its corners, when it isn't what new wires have.
            std::optional<double> radius = std::nullopt;
            /// The parts, other than what it starts from, with pads of two of its nets or more.
            std::vector<BusPart> parts = {};
            /// Finds what is on the board; none if it is only asked for ways to what it is given.
            std::optional<WireRouter> router = std::nullopt;
            std::shared_ptr<const RoutedBoard> board = nullptr;
            /// Whether its ways are no longer wanted, asked from any thread; none for one that is being drawn.
            std::function<bool()> isMoot = nullptr;
        };

        explicit BusPath(Wires wires);

        double width() const override;

        std::vector<std::string> nets() const override { return _nets; }

        bool isBus() const override { return true; }

        std::optional<WireRoutes> finished(const WireRoutes& routes) override;

        /// Of all its wires, each by itself: what is in its way.
        std::vector<std::shared_ptr<const TrackField>> clearings() const;
        /// The wires of a bus that goes along `points` from `start` to `end`, which is null if it ends on nothing. None if there isn't room.
        std::optional<WireRoutes> finishedAlong(std::vector<Point2d> points, double width, std::shared_ptr<const BusStart> start,
                                                std::shared_ptr<const BusEnd> end, WireCorners corners);
        /// The wires found from what they start on, each to that of `ends` that is its own, and those with none to about `target`, in the order of its nets: along
        /// `guide`, the way that one of those went, whose end is moved a little where they don't fit. None if there isn't room for all of them.
        std::optional<WireRoutes> wiresTo(const std::vector<std::optional<Point2d>>& ends, const Point2d& target, std::vector<Point2d> guide,
                                          WireCorners corners);

        /// Its wires, from the first of `before` on, ending on vias near where `request` ends, and where each of those is.
        std::optional<ViaRow> viaRow(const WireRoutes& before, const WireRequest& request, const std::vector<BusVia>& vias, const ViaGaps& gaps);

    protected:
        WireRoutePtr routeFrom(const WireRequest& request) override;

    private:
        using NewRoute = std::shared_ptr<WireRoute>;
        using Places = std::vector<std::optional<Point2d>>;
        /// What finds the same ways as others, but ending on some vias, by what those are.
        using Endings = std::map<const BusPath*, std::shared_ptr<BusPath>>;

        std::shared_ptr<BusPath> endingOn(const Places& places, const ViaGaps& gaps);
        static WireRoutePtr endingOn(const WireRoutePtr& route, BusPath& from, BusPath& to, const Places& places, const ViaGaps& gaps, Endings& made);
        WireRoutePtr wayOnto(const WireRoutePtr& like, BusPath& from, const WireRequest& request, const Places& places, const ViaGaps& gaps);
        std::vector<Places> viaPlaces(const WireRoutes& before, const WireRoutePtr& route, const WireRequest& request, const std::vector<BusVia>& vias,
                                      const ViaGaps& gaps);

        NewRoute newRoute(std::vector<Point2d> points, bool arrives, std::size_t settled, WireCorners corners) const;
        double radiusFor(WireCorners corners) const;
        std::optional<BusEnd> gatherPastVias(const std::vector<std::optional<Point2d>>& joints, const BusLanes& lanes, const Vector2d& way,
                                             const Gathering& how, double further) const;
        bool stepAsideAt(BusEnd& end, const BusLanes& lanes, WireCorners corners) const;
        /// Where its wires come together to go `way`, that much further on than there is just room to, `lead` past what they are on; null if they can't.
        std::shared_ptr<const BusStart> startGoing(const Vector2d& way, int further, double lead, WireCorners corners);
        std::shared_ptr<const BusStart> startGoing(const Vector2d& way, int further, double lead, const std::vector<std::size_t>& order,
                                                   Gathering::Effort effort, WireCorners corners);
        std::shared_ptr<const BusStart> startTowards(const Point2d& target, const Vector2d& way, int further, WireCorners corners);
        std::shared_ptr<const BusStart> orderlyStartGoing(const Vector2d& way, const Point2d& target, Gathering::Effort effort, WireCorners corners);
        std::shared_ptr<const BusStart> straightStartGoing(const Vector2d& way, const std::vector<Point2d>& places, WireCorners corners);
        std::shared_ptr<const BusStart> startAt(const Point2d& middle, const Vector2d& way, WireCorners corners);
        /// Where the bus of `start` goes apart to `joints`, `way` being that back from them; null if it can't.
        std::shared_ptr<const BusEnd> endOf(const std::shared_ptr<const BusStart>& start, const std::vector<std::optional<Point2d>>& joints,
                                            const Vector2d& way, int further, WireCorners corners);
        std::shared_ptr<const BusEnd> endOf(const std::shared_ptr<const BusStart>& start, const std::vector<std::optional<Point2d>>& joints,
                                            const Vector2d& way, int further, Gathering::Effort effort, WireCorners corners);
        double roomGoing(const Vector2d& way, double most) const;
        std::vector<std::optional<Point2d>> jointsOf(const BusPart& part, const Point2d& point) const;
        std::shared_ptr<const WireWays> waysFrom(const std::vector<Point2d>& starts, const std::vector<std::optional<Point2d>>& ends,
                                                 const std::optional<Vector2d>& heading, double behind, bool square);
        std::shared_ptr<const WireWays> waysTo(const std::vector<std::optional<Point2d>>& ends, bool square);
        std::vector<std::shared_ptr<const TrackDistances>> distances(bool square);
        std::vector<std::shared_ptr<const TrackDistances>> distancesTo(const std::vector<std::optional<Point2d>>& ends, bool square);
        std::shared_ptr<BusPath> pathOf(const std::vector<std::size_t>& own);
        std::shared_ptr<BusPath> openly();
        std::shared_ptr<BusPath> restPast(std::size_t index, const WireWays& ways, bool square);
        std::shared_ptr<const TrackField> spineClearOf(const BusStart& start) const;
        NewRoute ofRest(const WireRoutePtr& route, std::shared_ptr<BusPath> rest, WireRoutePtr ended) const;
        std::vector<std::size_t> partsTowards(const Point2d& target) const;
        std::vector<std::optional<Point2d>> endJointsAt(const Point2d& point) const;
        WireRoutePtr routeOf(const std::shared_ptr<const WireWays>& ways, const Point2d& target, WireCorners corners) const;
        WireRoutePtr routeOfAllFrom(const WireRequest& wanted);
        std::optional<WireRoutes> newlyFinished(const WireRoutes& routes);
        std::optional<WireRoutes> finishedAlong(std::vector<Point2d> points, std::vector<char> curved, const WireRoute& first, const WireRoute& last);

        /// Where a whole bus goes: its middle, which of the corners of that are to be round, and where its wires come together to it and go apart from it. Those of
        /// the end are empty if it ends on nothing.
        struct BusCourse {
            CornerPath spine;
            std::vector<char> curved;
            WireWays startFans, endFans;
            /// Whether the corners of the wires where they come together are to be round.
            bool isStartRound = false;
        };

        /// Where a bus is to go beside a row that its wires leave or come to.
        enum class Beside {
            Forwards,
            Backwards,
            AsItGoes
        };

        /// How the corners of a whole bus are round.
        enum class Corners {
            /// As Shared, but for those that would leave the innermost of its wires hardly round, where each goes round by itself.
            EachWhereTight,
            /// About one centre, leaving room for its wires to turn into and out of their lanes.
            Shared,
            /// About one centre, with all the room there is between where it starts and ends, which may leave none for those.
            WholeFirst
        };

        std::optional<BusCourse> turnedAtOnce(const BusCourse& course, const BusStart& start, bool isLast, Beside where, bool isPast,
                                              WireCorners corners) const;
        bool leaveRoomToTurn(CornerPath& spine, const BusCourse& course, const BusLanes& lanes, bool isEndRound, const TrackField& room) const;
        std::optional<WireRoutes> laidAlong(const BusCourse& course, const BusStart& start, const WireRoute& last, const TrackField& room) const;
        std::optional<WireRoutes> laidAlong(const BusCourse& course, const BusStart& start, const WireRoute& last, const TrackField& room, Corners how,
                                            bool& isTight) const;

        /// What tells it from any other.
        std::uint64_t _id;
        std::string _layer, _net;
        std::optional<WireRouter> _router;
        std::shared_ptr<const RoutedBoard> _board;
        Point2d _start;
        std::vector<std::string> _nets;
        std::vector<Point2d> _joints;
        std::vector<WireField> _fields;
        BusLanes _lanes;
        std::shared_ptr<const TrackField> _spine;
        std::function<bool()> _isMoot;
        /// What finds the ways that its wires would go but for the vias, for them then to step aside for those; none if there are none.
        std::shared_ptr<BusPath> _openly;
        std::shared_ptr<const TrackField> _openSpine;
        /// For that itself: what is in the way of each of its wires, the vias too.
        std::vector<std::shared_ptr<const TrackField>> _whole;
        std::shared_ptr<const TrackField> _wholeSpine;
        std::optional<double> _radius;
        std::vector<BusPart> _parts;
        /// What it is to end on, wherever it is asked to go, if that is known.
        std::optional<std::vector<std::optional<Point2d>>> _given;
        std::mutex _lock;
        /// The ways of each wire by itself: by whether they are square, which way they come, and from where to where each goes.
        std::map<std::vector<double>, std::shared_ptr<const WireWays>> _separateWays;
        /// The ways to what each net ends on: by where those are, and whether they are square.
        std::map<std::pair<std::vector<std::pair<double, double>>, bool>, std::shared_ptr<const WireWays>> _ways;
        /// What finds the ways of the wires that go on past each of `_parts`, clear of those that end there; and whether those are square.
        std::map<std::pair<std::size_t, bool>, std::shared_ptr<BusPath>> _rests;
        /// Whether its wires are known not to come together near what they start from.
        bool _isFar = false;
        /// By whether they are square.
        std::map<bool, std::vector<std::shared_ptr<const TrackDistances>>> _distances;
        std::mutex _endsLock;
        /// Likewise to what they end on, by where those are too.
        std::map<std::vector<double>, std::vector<std::shared_ptr<const TrackDistances>>> _endDistances;
        /// What finds the ways of only some of its wires, by which those are.
        std::map<std::vector<std::size_t>, std::shared_ptr<BusPath>> _partsOf;
        /// Those worked out so far: by which way the bus goes, which corners it has, and how much further on it comes together.
        std::map<std::tuple<std::vector<std::size_t>, int, int, int, int, int, int>, std::shared_ptr<const BusStart>> _starts;
        /// Likewise the ends, of a bus that starts from the first.
        std::map<std::tuple<std::vector<double>, int, std::vector<std::pair<double, double>>, int, int, int, int>, std::shared_ptr<const BusEnd>> _ends;
    };

}  // namespace qicad::routing::detail
