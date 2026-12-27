/// @file
/// Routes a track between two points of a copper layer, at multiples of 45 or 90 degrees, clear of what is there, and roughly the way
/// a pointer went. Plain geometry: it knows nothing of boards. Millimetres, y down.
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::routing {

    /// Something a track keeps clear of: all that its edges, which close, go round an odd number of times.
    struct TrackObstacle {
        std::vector<std::pair<Point2d, Point2d>> edges;  ///< Its edges, by their ends.
        /// How far from it a track's edge has to be.
        double clearance = 0;
        /// Whether it is only its edges, which then needn't close.
        bool isOpen = false;
    };

    namespace detail {

        /// Boxes, to find those that overlap another without looking at them all. Those next to each other in the order given are taken to be near each other, as the
        /// edges of an outline or of a wire are, or else are put in such an order first: so it is made in hardly longer than it takes to look at each once,
        /// for a field to be made for only a few questions.
        class BoxRuns {
        public:
            struct Bounds {
                std::array<double, 2> low, high;
            };

            BoxRuns() = default;
            BoxRuns(std::vector<Bounds> boxes, bool isInOrder);

            /// Whether `isIt`, asked of the index of each that overlaps `region`, in no particular order, says so of any.
            template <class Asked>
            bool any(const Bounds& region, const Asked& isIt) const;

        private:
            /// The boxes; then one round each eight of them in turn, and one round each eight of those, to the one round them all.
            std::vector<Bounds> _boxes;
            /// Where each of those rows starts, and the last ends.
            std::vector<std::size_t> _rows;
            /// Which each of the first row was given as, unless they are as given.
            std::vector<std::size_t> _indices;
        };

    }  // namespace detail

    class TrackNearby;

    /// What is in the way on a layer. Never changes once made, so that it can be used from any thread.
    class TrackField {
    public:
        /// With `base`, all that is in the way in that is too.
        explicit TrackField(std::vector<TrackObstacle> obstacles, std::shared_ptr<const TrackField> base = nullptr);

        /// Half the width of the widest track there is room for at `point`, or `most` if that is less; negative for none.
        double room(const Point2d& point, double most) const;
        /// The same, but for what is in the way in the base, which isn't looked at.
        double roomBesidesBase(const Point2d& point, double most) const;
        /// Whether a track from `a` to `b`, `half` wide to each side, is clear of everything. Which it isn't told of a track wholly inside
        /// an obstacle, far from its edges: one end has to be known to have room.
        bool isClear(const Point2d& a, const Point2d& b, double half) const;
        /// Whether `path` goes round anything, rather than straight from its first point to its last: any corner of something bigger than
        /// `small`, or the middle of something that isn't, unless `path` goes over that, as if it weren't minded.
        bool isAnythingRounded(const std::vector<Point2d>& path, double small) const;

    private:
        friend class TrackNearby;
        /// Adds what of it is anywhere near the box from `low` to `high`.
        void gather(const Point2d& low, const Point2d& high, TrackNearby& near) const;

        struct Edge {
            Point2d a, b;
            double clearance;
            /// The wider or higher of what it is an edge of.
            double size;
        };

        std::vector<TrackObstacle> _obstacles;
        std::vector<Edge> _edges;
        /// Of the edges, each box grown by its clearance; and of the obstacles.
        detail::BoxRuns _edgeTree, _obstacleTree;
        std::shared_ptr<const TrackField> _base;
    };

    /// What of some fields is near a place, for asking many times whether there is room there.
    class TrackNearby {
    public:
        /// Has it be what of `fields` is in the way of a track `half` wide to each side, anywhere in the box round the points of `round`.
        void gather(const std::vector<const TrackField*>& fields, std::span<const Point2d> round, double half);
        /// Whether there is room at `point`, which is in that box.
        [[nodiscard]] bool hasRoom(const Point2d& point) const;
        /// Whether there is all the way from `a` to `b`, which are too.
        [[nodiscard]] bool isClear(const Point2d& a, const Point2d& b) const;

    private:
        friend class TrackField;
        std::vector<const TrackField::Edge*> _edges;
        std::vector<const TrackObstacle*> _obstacles;
        double _half = 0;
    };

    /// About how far it is to one place from all those round it, for a track round what is in the way in a field: so that ways there are found without
    /// looking where there is none. Never changes once made.
    class TrackDistances {
    public:
        /// To `to`, for a track `half` wide to each side, from everywhere between `low` and `high` without going outside those. It is never more than it is,
        /// so that some gaps a little too narrow count as ways; or when `isExact`, none does, nor do some that there is only just room in.
        TrackDistances(const TrackField& field, const Point2d& to, double half, const Point2d& low, const Point2d& high, bool isSquare, bool isExact = false);

        /// From `point`: infinite if there is no way, and nought outside where it is known.
        double from(const Point2d& point) const;

    private:
        friend class TrackSurvey;

        /// `room` says how much there is at each place of its grid, by its index and where it is.
        TrackDistances(const std::function<double(std::size_t, const Point2d&)>& room, const Point2d& to, double half, const Point2d& low, const Point2d& high,
                       bool isSquare, bool isExact);

        Point2d _low;
        int _columns = 0, _rows = 0;
        std::vector<float> _far;
    };

    /// Finds distances in a field, and in others that it is the base of, looking at each place in it only once however often those are asked for. It can be
    /// used from any thread.
    class TrackSurvey {
    public:
        explicit TrackSurvey(std::shared_ptr<const TrackField> field);
        ~TrackSurvey();

        /// Those in the field itself, which are kept.
        std::shared_ptr<const TrackDistances> distances(const Point2d& to, double half, const Point2d& low, const Point2d& high, bool isSquare) const;
        /// Those in `field`, which has that as its base.
        TrackDistances distances(const TrackField& field, const Point2d& to, double half, const Point2d& low, const Point2d& high, bool isSquare,
                                 bool isExact) const;

    private:
        struct Kept;
        std::shared_ptr<const TrackField> _field;
        std::unique_ptr<Kept> _kept;
    };

    /// What `routeTrack` is to find a way for.
    struct TrackRequest {
        /// Where it goes from, and to.
        Point2d start, end;
        /// Half the track's width.
        double half = 0.1;
        /// Which way what it goes on from arrives at `start`, if it does from anything: it turns back from that no more than squarely.
        std::optional<Vector2d> heading;
        /// The way the pointer went from `start` to `end`.
        std::vector<Point2d> guide;
        /// How far from `guide` is as good as on it: how exactly the pointer was moved.
        double tolerance = 1;
        /// The way last found from `start`, to an end near this one, if it is shown: it is kept to, but for its last corners, unless another
        /// is better by enough to be worth the change.
        std::vector<Point2d> previous;
        /// How many stretches of that, from its start, are settled, as TrackRoute has it.
        std::size_t settled = 0;
        /// Whether it goes only along the axes, turning at right angles, rather than on slants too.
        bool isSquare = false;
        /// Any way at all that it is to set off, before it goes at those angles; `heading` and `previous` then don't matter.
        std::optional<Vector2d> tangent = std::nullopt;
        /// Whether it is one of many to be tried, so that one which takes long to find isn't worth it.
        bool isQuick = false;
        /// Whether, more than that, only one that is found almost at once will do.
        bool isHasty = false;
        /// How far it is to `end`, if that is known, for a quick one.
        const TrackDistances* distances = nullptr;
        /// Whether one that doesn't arrive is no use, so that it needn't be found how near it gets.
        bool isAllOrNothing = false;
        /// The ways of the tracks beside it, up to two of them, from the same end: it goes the way that they do where it can, turning as they turn.
        std::vector<std::vector<Point2d>> alike = {};
    };

    /// The way that `routeTrack` found.
    struct TrackRoute {
        /// Its corners, its ends included. Empty when there is no room at the start.
        std::vector<Point2d> points;
        /// Whether it gets to the end asked for; else it goes as near as it can.
        bool arrives = false;
        /// How many of its stretches, from its start, are settled: which way they go stays, and how long all but the last of those are, as the
        /// pointer goes on.
        std::size_t settled = 0;
        /// Whether it doesn't get even to the nearest place to the end that there is room at.
        bool isStuck = false;
    };

    /// The way for a track. It is always clear of everything in `field`. Of those that are, it is the one that is best by, together, how
    /// short it is, how few corners it has, how little of it is further than `tolerance` from the guide less its wobbles, how much of the way the guide
    /// goes round it goes round too, rather than cutting across, and whether it bends where the guide does. With a way before, it is the last of that which changes: two stretches, and how
    /// long the one before them is. The rest is settled: changing it costs more the further back it is, so that it is done only for a way that
    /// is much better, or when there is no other; until the pointer goes back past it.
    TrackRoute routeTrack(const TrackField& field, const TrackRequest& request);

    /// Whether there is surely no way at all for `routeTrack` to arrive by, which takes much less to find than looking for one does.
    bool isShutIn(const TrackField& field, const TrackRequest& request);

    /// `path` with `point`, where the pointer has got to, at its end: less any loop that closes, and what it has gone back
    /// past, even well to one side, so that going back takes it back.
    void extendGuide(std::vector<Point2d>& path, const Point2d& point, double tolerance);

}  // namespace qicad::routing
