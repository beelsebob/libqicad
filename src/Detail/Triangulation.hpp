/// @file
/// Internal: regions of the plane bounded by polygons, as triangles, for formats
/// that hold only triangle meshes (glTF).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail {

    /// Triangles covering the region `loops` bound.  Each loop is a closed
    /// polygon, its last point not repeating its first; those turning from the
    /// x axis toward the y axis add area and those turning the other way take
    /// it away, as geo::BRep's loops do, and no two cross.  Each triangle is
    /// three indices into the loops' points counted one loop after another,
    /// turning from the x axis toward the y axis.
    ///
    /// The region is cut into pieces monotone in y by a sweep from the top
    /// down, and each piece triangulated along its two chains, in O(n log n)
    /// time but for the sweep's search of the edges it crosses.  A piece that
    /// does not come out as it should is cut into ears instead.
    ///
    /// Loops may touch: at a point (corners of two loops, or of one loop
    /// twice, there), where a loop's corner lies on another's side, and along
    /// sides both have.  Corners at one point are relinked so that each turns
    /// round one piece of the region there, and sides both ways between two
    /// points dropped.  Where the triangles' areas then add up to other than
    /// the region's, the sweep is made again with each side split at the
    /// corners lying on it; where they still do, again with corners a
    /// rounding error apart taken for one and spikes out along a line and
    /// back cut off (so that a loop of no area goes, and those spikes' sides
    /// are not kept); and where they still do (loops a rounding error from
    /// touching, or crossing), the region is triangulated as
    /// ConstrainedTriangulation does instead, if that comes out better (a
    /// fallback triangulationFallbacks() counts, and the log notes at debug).
    [[nodiscard]] std::vector<std::array<std::uint32_t, 3>> triangulated(const std::vector<std::vector<Point2d>>& loops);

    /// Whether each of `sides` (each a pair of corners, the lesser first;
    /// sorted) is a side of as many of `triangles` as it occurs in `sides`:
    /// so that triangles of a region keep every side of its loops, even
    /// where a loop runs out along a line and back over no area.
    [[nodiscard]] bool keepsSides(const std::vector<std::pair<std::uint32_t, std::uint32_t>>& sides,
                                  const std::vector<std::array<std::uint32_t, 3>>& triangles);

    /// How many times triangulated() has fallen back on the constrained
    /// Delaunay triangulation since the program started.
    [[nodiscard]] std::size_t triangulationFallbacks() noexcept;

    /// A triangulation of a region of the plane that points can be added
    /// inside, kept constrained Delaunay: the region's boundary is made of its
    /// edges, which are never split or flipped, and no other edge has a corner
    /// of a triangle beside it inside the circle through the other's corners.
    class ConstrainedTriangulation {
    public:
        /// A triangle: its corners, turning from the x axis toward the y axis;
        /// for each side (from a corner to the next) the triangle across it, if
        /// any, and whether it is on the boundary.
        struct Triangle {
            std::array<std::uint32_t, 3> corners{};
            std::array<std::int32_t, 3> across{-1, -1, -1};
            std::array<bool, 3> boundary{};
        };

        /// The region `loops` bound, as triangulated() takes them, its points
        /// numbered as there.
        explicit ConstrainedTriangulation(const std::vector<std::vector<Point2d>>& loops);

        /// Picks the constructor below.
        struct Winding {};
        /// The regions `loops` go round, where they may run over themselves
        /// and each other, crossing only at corners they share: each region as
        /// many times as they go round it (a loop turning from the x axis
        /// toward the y axis once, the other way minus once), which windings()
        /// gives for each triangle; regions they go round no times left out.
        /// No triangles where they cross elsewhere, or where rounding defeats
        /// the flips.  Points are not to be inserted into it.
        ConstrainedTriangulation(const std::vector<std::vector<Point2d>>& loops, Winding);

        /// For each triangle of one made with Winding, how many times the
        /// loops go round it (never 0).
        [[nodiscard]] const std::vector<int>& windings() const noexcept { return _windings; }

        /// Adds `point`: the triangle it lies in (or the two beside the edge it
        /// lies on) split at it, then edges flipped until the triangulation is
        /// Delaunay again (or as preferring() says).  Returns its number; none
        /// (adding nothing) when it lies outside the region, on its boundary, or
        /// within `near` of a corner or the boundary.  The search for its
        /// triangle starts beside corner `from` when given (best one near it),
        /// else where the last search ended.
        std::optional<std::uint32_t> insert(const Point2d& point, double near, std::optional<std::uint32_t> from = std::nullopt);

        /// From now on, where insert() adds a point, the edge from corner `a`
        /// to corner `b` between two triangles gives way to the other diagonal
        /// of their four corners, from `c` to `d`, when `rule(a, b, c, d)`
        /// (rather than when the triangulation would be Delaunay so), and the
        /// two triangles it makes turn the right way.  Each such flip must make
        /// some measure of the triangulation smaller, so that flipping ends.
        void preferring(std::function<bool(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d)> rule) { _prefers = std::move(rule); }

        /// The points, those added included.
        [[nodiscard]] const std::vector<Point2d>& points() const noexcept { return _points; }
        /// The triangles.
        [[nodiscard]] const std::vector<Triangle>& triangles() const noexcept { return _triangles; }

    private:
        /// The region as a Delaunay triangulation of its corners inside a
        /// triangle round them all, each loop's sides then made edges by
        /// flips and the triangles outside the loops dropped (where some side
        /// cannot be made, because loops cross, the triangles whose centres lie
        /// inside an odd number of loops kept); false when rounding defeats
        /// the flips.
        bool build(const std::vector<std::vector<Point2d>>& loops);
        /// As build(), keeping the triangles the loops go round as many times
        /// as they do, other than none (in _windings).
        bool buildWinding(const std::vector<std::vector<Point2d>>& loops);
        /// Adds the corners and the triangle round them, then makes each
        /// loop's sides edges: false when that fails, else whether some side
        /// could not be made an edge.  `first` is the first of the corners of
        /// the triangle round everything.
        std::optional<bool> constrained(const std::vector<std::vector<Point2d>>& loops, std::uint32_t& first);
        /// Makes the side from corner `a` to corner `b` an edge (split at
        /// corners lying on it), flipping the edges that cross it.
        bool recover(std::uint32_t a, std::uint32_t b, double near, int depth);
        /// The region as triangulated() cuts it, then flipped to Delaunay.
        void fromSweep(const std::vector<std::vector<Point2d>>& loops);
        /// Whether point `point`, on side `onSide` of triangle `t`, splits it
        /// and the triangle across into four turning the right way.
        [[nodiscard]] bool splits(std::size_t t, std::size_t onSide, const Point2d& point) const;
        /// Splits triangle `t` at point `index` (in three, or with the triangle
        /// across its side `onSide` in four when that is below 3), then flips
        /// edges until the triangulation is Delaunay again.
        void split(std::size_t t, std::size_t onSide, std::uint32_t index);
        /// Flips the edge on `side` of triangle `t` when the corner across it
        /// lies inside its circle, either is a sliver, or `always`, and the two
        /// make a convex quadrilateral: returns whether it did.
        bool flip(std::size_t t, int side, bool always);
        /// Turns the edges in `pending`, and those that turning them upsets, until every triangle is
        /// Delaunay.
        void legalise(std::vector<std::pair<std::size_t, int>> pending);
        /// The triangle `point` is in, sought from `from`; none when it is in none.
        [[nodiscard]] std::optional<std::size_t> locate(const Point2d& point, std::optional<std::uint32_t> from = std::nullopt) const;
        /// Points `t`'s neighbour across `side` back at `to` (it pointed at `from`).
        void repoint(std::int32_t neighbour, std::size_t from, std::size_t to);
        /// Notes triangle `t` as one each of its corners is a corner of.
        void touch(std::size_t t);
        /// The triangle with a side from corner `from` to corner `to`, and which side.
        [[nodiscard]] std::optional<std::pair<std::size_t, int>> sideFrom(std::uint32_t from, std::uint32_t to) const;
        /// Marks the edge between corners `a` and `b` as on the boundary.
        void constrain(std::uint32_t a, std::uint32_t b);

        std::vector<Point2d> _points;
        std::vector<Triangle> _triangles;
        /// For each point a triangle it is a corner of (-1 for none).
        std::vector<std::int32_t> _around;
        std::size_t _last = 0;
        std::function<bool(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t)> _prefers;
        /// While building with Winding: how many of the loops' sides run
        /// along each edge from its first corner to its second (the first
        /// in the key's high half).
        std::optional<std::unordered_map<std::uint64_t, int>> _along;
        std::vector<int> _windings;
    };

}  // namespace qicad::detail
