/// @file
/// Internal, a prototype (docs/SolderReflow.md): the shape molten solder takes
/// on a pad, alone or joined to a component's metal, found as the surface of
/// least energy that holds the solder's volume.
///
/// The solder's free surface is a mesh of triangles.  Its energy, in units of
/// the liquid's surface tension γ, is
///
///     E = A_free − cos θ · A_wet + (1 / ℓ²) · ∫ z dV
///
/// where A_free is the free surface's area, A_wet the area of the component's
/// metal it wets (Young's law, θ the contact angle there), and ℓ the capillary
/// length √(γ / ρg) (z up from the pad, toward which gravity pulls).  The
/// volume is held at its value by a Lagrange multiplier, which at rest is the
/// Laplace pressure over γ: twice the mean curvature, the same everywhere.
/// The pad is wetted to its edge and the solder held there (pinned, as it is
/// where wettable metal ends at solder mask or laminate); on the component's
/// metal its edge slides, coming to rest at the angle θ.  The component's
/// wettable metal is taken as walls standing straight up from the pad's plane
/// (a chip's terminations, a pin), the contact line a height along them (each
/// of its vertices moving up and down where it stands, one at each corner),
/// with the solder in the gap beneath a termination counted apart.  The free
/// surface does not go below the pad's plane, which stops it where a fillet
/// thins to nothing.
///
/// The surface is found on a coarse mesh, then each triangle split in four and
/// found again, until no edge's sagitta (from how much the surface turns along
/// it) is more than a given distance.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail::reflow {

    /// Triangles: each three corners turning anticlockwise seen from outside
    /// the solder; for each point, where given, the way out of the surface.
    struct Surface {
        std::vector<Vector3d> points;
        std::vector<Vector3d> normals;
        std::vector<std::array<std::uint32_t, 3>> triangles;
    };

    /// The liquid and how it is found.
    struct Settings {
        /// The contact angle on the component's metal, in radians.
        double contactAngle = 0.5236;  // 30°
        /// √(γ / ρg) in millimetres; 0 for no gravity.
        double capillaryLength = 0.0;
        /// Whether gravity pulls the solder away from the pad (a board's
        /// underside, upside down when last melted) rather than onto it.
        bool hanging = false;
        /// The largest sagitta allowed of 99% of the edges, in millimetres.
        double maxError = 0.001;
        /// How many times the mesh may be split in four.
        int maxLevels = 6;
        /// Steps allowed at each level.
        int iterations = 4000;
        /// No more splitting once that would make more triangles than this.
        std::size_t maxTriangles = 100000;
    };

    /// A component's wettable metal: walls standing straight up from the pad's
    /// plane along `profile` (seen from above, the solder on its right as it
    /// runs), from `bottom` to `top`, or with `tops`, to each side's own
    /// height (side k from point k to the next; `top` then the greatest): as
    /// where a castellation's plating rises past the land beside it.  Where
    /// two sides meet, the wall rises as high as the higher.  With `closed`
    /// the profile is a loop.  With a `radius`, the wall is instead a round
    /// pin's: the circle of that radius about `centre`, closed.
    struct Wall {
        std::vector<Point2d> profile;
        bool closed = false;
        double bottom = 0.0;
        double top = 0.0;
        std::vector<double> tops;
        double radius = 0.0;
        Point2d centre{0.0, 0.0};
    };

    /// What the found surface measures, to check it by.
    struct Report {
        /// The volume the surface encloses with the pad and walls, and the
        /// volume asked for.
        double volume = 0.0;
        double target = 0.0;
        /// The Lagrange multiplier at rest: the pressure over γ (1/mm).
        double pressure = 0.0;
        /// The greatest height above the pad.
        double height = 0.0;
        /// The angle the surface meets the pad at, along its edge (radians):
        /// smallest, mean and largest.
        double padAngleLow = 0.0;
        double padAngleMean = 0.0;
        double padAngleHigh = 0.0;
        /// The angle it meets the walls at where its edge there is free to
        /// slide (not at a wall's top or bottom): mean and worst error from
        /// Settings::contactAngle.
        double wallAngleMean = 0.0;
        double wallAngleError = 0.0;
        /// How high it climbs the walls: lowest and highest.
        double wallLow = 0.0;
        double wallHigh = 0.0;
        /// The wetted wall area, over the gap.
        double wetted = 0.0;
        /// The sagitta 99% of the edges are within, as the mesh's curvature
        /// gives it, and the greatest (at the wall's corners, where the
        /// solder's edge dips, more than refining takes away).
        double sagitta = 0.0;
        double sagittaMax = 0.0;
        /// The largest force left at a vertex, relative to the mean.
        double residual = 0.0;
        int levels = 0;
        int steps = 0;
    };

    /// Solder as it lies once melted, and how it was worked out.
    struct Joint {
        Surface surface;
        Report report;
    };

    /// Solder of `volume` (mm³) on a pad alone: the pad's outline `pad`, a
    /// closed polygon turning anticlockwise in the plane z = 0, as fine as the
    /// outline should be followed (its corners kept), wetted to its edge.  The
    /// outline must be star-shaped about its centroid.
    [[nodiscard]] Joint dome(const std::vector<Point2d>& pad, double volume, const Settings& settings);

    /// Solder joining a pad to a component's `wall`, of `volume` (mm³) above
    /// the plane of the pad's top beside the wall (the gap's solder beneath a
    /// termination, and a hole's, counted apart).
    ///
    /// The pad's edge the solder is held on is `pad` (z = 0), from its first
    /// point to its last, running round the wall at a distance; with the wall
    /// `closed`, it is a loop too (a ring round a pin).  Otherwise the solder
    /// ends at each end in a plane through the wall's ends: from the pad's
    /// first point to the wall's first along the pad's edge, then up the
    /// wall's edge (and its last alike), pinned where the metal ends.  The
    /// pad's points and the wall's are paired by how far along each they lie.
    [[nodiscard]] Joint fillet(const std::vector<Point2d>& pad, const Wall& wall, double volume, const Settings& settings);

    /// Solder of `volume` (mm³) on the region of the plane z = 0 that `loops`
    /// bound, as triangulated() takes them (outer loops anticlockwise, holes
    /// clockwise), as finely as their edges should be followed: wetting it to
    /// its edge and held there, but for where that edge runs along `wall`,
    /// which it climbs, its edge there sliding up and down to rest at the
    /// contact angle.
    ///
    /// The wall is given whole: its `profile` a closed polygon turning
    /// anticlockwise (or a round pin's circle), from `bottom` to `top`.  The
    /// region is what of the pad it leaves, so the wall stands on the region's
    /// edge along those of the loops' sides that lie on it: all of a hole (the
    /// solder a ring round the wall), or runs of the loops' sides (the wall
    /// crossing the pad's edge, at each run's two crossings the solder's edge
    /// rising from the pad straight up to the wall; more than one where the
    /// pad's edge comes between, as an open via's hole breaking in at the
    /// wall).  Wall sides anywhere else give none.  Slits of no width in the
    /// loops (out and straight back along one line, as a cut along an edge
    /// the pad and wall share can leave) are taken out first.  The volume is
    /// what stands on the region (the gap's beneath a termination, and a
    /// hole's, counted apart).
    ///
    /// The surface is found from a constrained Delaunay triangulation of the
    /// region, refined as for dome() but until 99% of its edges are within
    /// the tolerance (the solder's edge dips at a wall's convex corners more
    /// than refining takes away).  Its points within the region move only up
    /// and down, the surface a height over the pad, never below it (where
    /// there is too little solder to stand clear of the pad, it lies pressed
    /// onto it).  The joint's surface is closed: the free surface, its
    /// normals smooth; the pad beneath it, flat; and the wall from the pad's
    /// plane up to the solder's edge, in flat strips.  None when the region
    /// or wall is not as described, or the solder does not settle (its volume
    /// not held, or more than a sliver of its surface folding over).
    [[nodiscard]] std::optional<Joint> joint(const std::vector<std::vector<Point2d>>& loops, const std::optional<Wall>& wall, double volume,
                                             const Settings& settings);

    /// The same, the solder meeting any of `walls` (none touching another):
    /// as several leads standing on one pad, each climbed as `wall` is.
    /// `loops` may hold more than one piece of region (outer loops and their
    /// holes): one liquid, joined elsewhere, at one pressure.
    [[nodiscard]] std::optional<Joint> joint(const std::vector<std::vector<Point2d>>& loops, const std::vector<Wall>& walls, double volume,
                                             const Settings& settings);

    /// The volume of a spherical cap on a circle of `radius` that rises to
    /// `height`, and the height of the one of `volume`.
    [[nodiscard]] double capVolume(double radius, double height);
    [[nodiscard]] double capHeight(double radius, double volume);

    /// The meridian of the axisymmetric solution of Young–Laplace's equation
    /// for a fillet round a pin of radius `pin` standing in a ring of radius
    /// `ring`, holding `volume` above the ring's plane, meeting the pin at
    /// `contactAngle`, without gravity: the height it climbs the pin to, the
    /// angle it meets the ring at, and the pressure over γ (1/mm).  Found by
    /// integrating the meridian's equation from the pin outward and shooting
    /// on the pressure.  None if it finds none.
    struct Meridian {
        double climb = 0.0;
        double ringAngle = 0.0;
        double pressure = 0.0;
        std::vector<Point2d> points;  ///< (r, z)
    };
    [[nodiscard]] std::optional<Meridian> axisymmetricFillet(double pin, double ring, double volume, double contactAngle);

}  // namespace qicad::detail::reflow
