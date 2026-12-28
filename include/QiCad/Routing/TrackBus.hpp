/// @file
/// What a bus of tracks is made of: which nets go together, tracks side by side, their ends brought together, and corners made round.
/// Plain geometry: it knows nothing of boards. Millimetres, y down.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Geometry/OutlineSide.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Routing/TrackRouting.hpp"

namespace qicad::routing {

    /// Those of `all` that are named as `net` is, it included, in order: the two of a differential pair, as "USB+" and "USB-" are, or "D_P" and
    /// "D_N", or "D_DP" and "D_DM"; or else those that differ only in one number, the last that any differs in, as "Data0" and "Data1" do. Only
    /// `net` when there are none. Names that KiCad made up, and those of voltages, go with no others.
    std::vector<std::string> busNets(const std::string& net, const std::vector<std::string>& all);

    /// The tracks of a bus, each by how far it is to the left of the bus's middle as that goes along, with y down: at (-dy, dx).
    struct BusLanes {
        /// Half of each one's width.
        std::vector<double> half;
        std::vector<double> offsets;
        /// How far apart each two have to be, from edge to edge, by one and then the other.
        std::vector<std::vector<double>> apart;

        std::size_t count() const { return half.size(); }

        /// Half the width of them all.
        double reach() const;
    };

    /// Puts lanes as near together as they can be, in the order that their `starts` are across `way`, the way that the bus sets off.
    void arrange(BusLanes& lanes, const std::vector<Point2d>& starts, const Vector2d& way);
    /// Likewise, in `order`.
    void arrange(BusLanes& lanes, const std::vector<std::size_t>& order);

    /// Where the tracks of a bus come together from what they are on at one end of it, or go apart to it.
    struct BusEnd {
        /// The middle of the lanes there, and which way the bus goes from there: away from what they are on.
        Point2d middle;
        Vector2d way;
        /// A little further on, from which the bus can turn.
        Point2d turn;
        /// From what each is on to its lane; empty for one that stops there.
        std::vector<std::vector<Point2d>> fans;
    };

    /// How `gather` is to bring tracks together.
    struct Gathering {
        /// How long to look for a way for each to its lane: only if it turns but once to that, only if one is found almost at once, or until there is none.
        enum class Effort {
            simple,
            hasty,
            whole
        };

        /// How much further on than where there is just room to.
        double further = 0;
        /// How far on they go before any of them turns, at the least: past what is there.
        double lead = 0;
        /// Whether one that something is in the way of may go across further on than the rest.
        bool slides = true;
        /// Whether it is one of many that are tried: what is found first will do, made alike only once all of them have a way.
        bool isTrial = false;
        Effort effort = Effort::whole;
        /// Whether it is where the bus ends: the lanes are then as the bus has them as it comes the other way.
        bool isLast = false;
        bool isSquare = false;
        /// The radius that corners are to have, if there is room.
        double radius = 0;
        /// What the middle of the bus is to be in line with; without, it is where the tracks have least to go.
        std::optional<Point2d> line = std::nullopt;
        /// Whether the bus goes straight on to its other end, needing no room to turn, or for the whole of it to go any other way.
        bool isStraight = false;
        /// Whether only out of the side of a row of them will do, each turning once into its lane beside it, for a bus that goes along the row: as near that as there
        /// is room for, or with a `line`, about that.
        bool isBesideRow = false;
        /// How far on past the last of a row there is to be room for each to go straight on beside it.
        double onward = 0;
        /// How far it is to each of the joints, if that is known: it then takes less to find that there is no way.
        std::vector<std::shared_ptr<const TrackDistances>> distances = {};
    };

    /// Brings the tracks together going `way` from `joints`, of which there may be none for some. `fields` are what is in each one's way, and
    /// `spine` in that of the whole bus. None if there isn't room.
    std::optional<BusEnd> gather(const std::vector<std::optional<Point2d>>& joints, const BusLanes& lanes, const Vector2d& way, const Gathering& how,
                                 const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& spine);

    /// Gives lanes the places across `way` that `points` have, rather than as near together as they can be; and says where their middle is.
    /// None if any would be too near for that.
    std::optional<Point2d> spread(BusLanes& lanes, const std::vector<Point2d>& points, const Vector2d& way);

    /// The ways worth trying for `gather`, the best first: towards `to`, and across a row of `joints` rather than along it. That `last` found is
    /// better than one about as good.
    std::vector<Vector2d> gatherWays(const std::vector<std::optional<Point2d>>& joints, const Point2d& to, const std::optional<Vector2d>& last, bool isSquare);

    /// A path with corners, some of which may be round.
    struct CornerPath {
        std::vector<Point2d> points;
        /// The radius of the arc in place of each corner; nought for a sharp one. The ends have none.
        std::vector<double> radii;

        /// Each from the end of the one before, the first from the first point.
        std::vector<geo::OutlineSide> sides() const;
        /// Straight between points no further from it than `tolerance`.
        std::vector<Point2d> flattened(double tolerance) const;
    };

    /// Takes out the points of `path` that are no corner, being straight on from the one before to the one after, and what `wanted` has for them: what
    /// is left has all the room there is to be round in.
    void joinStraights(CornerPath& path, std::vector<char>& wanted);

    /// Makes one corner of any two of `path` that turn the same way, squarely at most between them, and are too near each other for both to be round with
    /// a radius of `least`, if both are `wanted` to be: that can then be round instead of them.
    void joinCorners(CornerPath& path, std::vector<char>& wanted, double least);

    /// Rounds those corners of `path` that are `wanted`, with arcs up to `most` in radius, as big as there is room for beside each other and for a
    /// track `half` wide to each side in `field`. None is less than `least`, but for those left sharp. The rest stay as they are.
    void roundCorners(CornerPath& path, const std::vector<char>& wanted, double most, double least, double half, const TrackField& field);

    /// The path `offset` to the left of `path`, its arcs about the same centres. None when it would turn back on itself.
    std::optional<CornerPath> besides(const CornerPath& path, double offset);

    /// The path that goes from `start` along `sides`, lines and arcs, its arcs as round corners; none if they are no such thing, as of more than half a
    /// turn or so.
    std::optional<CornerPath> cornerPath(const Point2d& start, const std::vector<geo::OutlineSide>& sides);

    /// How the wires of a bus run side by side.
    struct BusLayout {
        /// Whether each goes the other way from the bus.
        std::vector<char> reversed;
        /// Which wires they are from the right of the bus to its left, as BusLanes has it, and how far from its middle.
        std::vector<std::size_t> order;
        std::vector<double> offsets;
        /// The middle of the stretch that all are side by side along, from where the first of them is to where the last is.
        std::vector<Point2d> spine;
        /// The radius of its corners, or if it has none that are round, of those where they come together: at the inside edge of the whole; nought for sharp ones.
        double radius = 0;
        /// Whether it goes only at right angles.
        bool isSquare = true;
        /// Which stretch of each wire, as `reversed` has it, is along the first of `spine`: those after it are along the rest.
        std::vector<std::size_t> stretches = {};

        /// How far apart they are, each from the next in `order`, from edge to edge.
        std::vector<double> gaps(const std::vector<double>& half) const;
    };

    /// How `wires`, `half` as wide to each side, run side by side: along the stretch where they are nearest together, and all that go on with it as
    /// far apart. None if there is none that all of them share.
    std::optional<BusLayout> layoutOf(const std::vector<CornerPath>& wires, const std::vector<double>& half);

    /// How near any two of `wires`, `half` as wide to each side, come to each other, from edge to edge.
    double leastGap(const std::vector<CornerPath>& wires, const std::vector<double>& half);
    /// How near the edges of each two of them come; `most` for those no nearer than that, which are the quicker to tell the less it is.
    std::vector<std::vector<double>> gapsBetween(const std::vector<CornerPath>& wires, const std::vector<double>& half, double most);

    /// How much `wires` couple to each other: for how long each two go the same way, each millimetre of that by one over the square of how far apart they are
    /// there, from middle to middle, in millimetres. Three apart or more, they don't at all.
    double coupling(const std::vector<CornerPath>& wires);

    /// How long `path` is, along its arcs.
    double lengthOf(const CornerPath& path);

    /// Has `path`, `half` wide to each side, turn off where it first can, wherever it goes on past there and comes back beside itself. Whether it did.
    /// If it `isAllTheWay`, also where it comes back past where it turned on to that, which it then doesn't at all.
    bool cutBack(CornerPath& path, double half, bool isAllTheWay = false);

    /// Where a wire is among some that have meanders as if they were one: how far to the side of the middle of them, and how far they reach to each side of that.
    struct Among {
        double offset, reach;
    };

    /// Takes the meanders that `balance` makes out of `path`, `half` wide to each side, with `least` that of their shape, and `longest` too if they are
    /// `Interleaved`; nought if not. With `among`, those that it has with others as one, instead of its own. Whether it had any.
    bool straighten(CornerPath& path, double half, double least, double longest = 0, const std::optional<Among>& among = std::nullopt);

    /// Where a wire goes straight on again that had been moved aside.
    struct ClosedWire {
        std::size_t wire;
        Point2d from, to;
    };

    /// Has `wires`, which have no meanders any more, go straight on where `balance` opened them out. Where they do.
    std::vector<ClosedWire> closeUp(std::vector<CornerPath>& wires);

    /// Where along the bus the meanders of `balance` are to go, as far as there is room there: near where each wire gets shorter than the longest; as near the start
    /// or the end of the bus, or the middle of the wire, as they can; or where they have
    /// the wires next to each other couple least.
    enum class MeanderMode {
        AtError,
        FromStart,
        FromEnd,
        Centred,
        Interleaved
    };

    /// What the meanders of `balance` are to be like.
    struct MeanderShape {
        /// How far from the line of a wire they go at the most, and how far along it each does.
        double furthest = 4, longest = 5;
        /// How far along it each does at the least, and the wire along its own line from one to the next; nought for as short as its width has them.
        double least = 0;
        /// Which sides of a wire they can go to, with y down as it is shown: of those, each wire's all to one of them, or in turn where there is room.
        bool isLeft = true, isRight = true, isOneSided = false;
        /// Whether they turn at right angles, or by half of that; and whether on arcs.
        bool isSquare = true, isRound = true;
        MeanderMode mode = MeanderMode::AtError;

        /// The least that `longest` can be but for `least`, for a wire `half` as wide to each side.
        double shortest(double half) const;
    };

    /// How long `balance` is to make wires, and what else is in their way.
    struct BalanceTo {
        /// How much shorter each can be than what they are to be as long as.
        double within = 0;
        /// That at the least; or as long as the longest of them, if that is longer.
        std::optional<double> length = std::nullopt;
        /// How much longer one made longer can be than it has to be; without, as much as `within`.
        std::optional<double> over = std::nullopt;
        /// How much longer each is than its path, as where that is only some of it; none for not at all.
        std::vector<double> extra = {};
        /// More that is in the way of each; none for nothing.
        std::vector<std::vector<std::shared_ptr<const TrackField>>> also = {};
    };

    /// Makes those of `wires` that are more than `within` shorter than the longest longer, with meanders of the `shape` asked for on their straight stretches,
    /// where those have room: `half` as wide to each side as they are, `apart` from each other, and clear of `fields`, what is in each one's way, and of `whole`,
    /// all that is there, their own pads too. They have none before. `isBack` is which of them come the other way from the bus, for its left and right, and `isFromEnd` which go
    /// from its end to its start.
    /// Where there isn't, and it `canOpen` the bus, its wires go further apart along the longest stretches that all of them are straight and side by side on, to
    /// make some, and together again at the end of those. Otherwise they stay as they are, and it is false; as it is soon after `isMoot`, asked from any thread, is true.
    bool balance(std::vector<CornerPath>& wires, const std::vector<double>& half, const std::vector<std::vector<double>>& apart, double within,
                 const MeanderShape& shape, const std::vector<char>& isBack, const std::vector<char>& isFromEnd,
                 const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& whole, bool canOpen,
                 const std::function<bool()>& isMoot = nullptr);

    /// Likewise, as long as `to` says.
    bool balance(std::vector<CornerPath>& wires, const std::vector<double>& half, const std::vector<std::vector<double>>& apart, const BalanceTo& to,
                 const MeanderShape& shape, const std::vector<char>& isBack, const std::vector<char>& isFromEnd,
                 const std::vector<std::shared_ptr<const TrackField>>& fields, const TrackField& whole, bool canOpen,
                 const std::function<bool()>& isMoot = nullptr);

    /// The ways of the wires of a bus from where they start to where they end; empty for those with none.
    using WireWays = std::vector<std::vector<Point2d>>;

    /// How much of `a` and `b`, which go from the same end, is no part of a shape that both have: the length of the stretches of either that the other has none in
    /// place of that goes the same way.
    double unlikeness(const std::vector<Point2d>& a, const std::vector<Point2d>& b);

    /// Those of `ways` that the wire from `start` to `end`, the one at `own`, goes beside, the nearest first: one, or two if they are about as near.
    std::vector<std::size_t> besideOf(const WireWays& ways, std::size_t own, const Point2d& start, const Point2d& end);

    /// What `ways` take together, less being better: how long they are, how many corners they have, and how unlike those beside them they are.
    double costOfWays(const WireWays& ways);

    /// Has those of `ways` that aren't like the ones beside them go another way that is, where there is one. `route` finds the way for a wire clear of the ways of
    /// all the others, like those that it is given; empty if there is none.
    void makeAlike(WireWays& ways,
                   const std::function<std::vector<Point2d>(std::size_t, const WireWays& ways, std::vector<std::vector<Point2d>> alike)>& route);

    /// The way for `request` that goes as `alike` do, the ways of those beside it, if there is one; else any, if it `isAny`. Empty if there is none.
    std::vector<Point2d> likeOthers(const TrackField& field, TrackRequest request, std::vector<std::vector<Point2d>> alike, bool isAny);

    /// Has those of `wires` that something in `fields`, what is in each one's way, is in the way of go round it and straight back to where they were, the least that they
    /// can to whichever side is nearer; and those beside them make room, as far from each other as `apart` has them. `half` is half of each one's width, and `order`
    /// which they are from one side of the bus to the other. `wanted` says which of their corners are to be round, as those that this makes are if they are
    /// `isRound`, and any round one that is in the way of it is made sharp and put there. False if that can't be done.
    bool wobble(std::vector<CornerPath>& wires, std::vector<std::vector<char>>& wanted, const std::vector<double>& half,
                const std::vector<std::vector<double>>& apart, const std::vector<std::size_t>& order,
                const std::vector<std::shared_ptr<const TrackField>>& fields, bool isSquare, bool isRound);

    /// What keeps other tracks from one along `points`, `half` wide to each side, by `clearance`.
    TrackObstacle trackObstacle(const std::vector<Point2d>& points, double half, double clearance);

}  // namespace qicad::routing
