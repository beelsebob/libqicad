// Internal: a board's solder paste melted, for the glTF export
// (docs/SolderReflow.md).  Each deposit of paste is the exposed metal it
// lies on and the solder it holds; the components' metal standing on that
// metal is found among their models' triangles; and the shape the molten
// solder takes is found (SolderReflow.hpp), once for each distinct joint.
//
// A deposit is solved in its own frame: its metal's face the plane z = 0,
// the solder above it, on either side of the board alike (gravity pulling
// it onto the pad).  A component's metal there is taken as a termination
// standing on the pad: vertical rays cast up through the metal's triangles
// give where it stands (the convex hull of where it comes down to within
// 0.1 mm of its lowest), how high above the pad it starts (the gap beneath
// it, which the solder fills first, as a film) and how high it rises (where
// the rays leave it).  The solder climbs its sides as walls (joint()).  With
// no metal low enough for the solder to reach, the solder is a dome on its
// pad.
//
// Joints alike but for where they are, or for a quarter turn, are found
// once: each deposit's pad and metal are turned and moved into a frame
// chosen from its pad's shape alone, and compared there to 10 nm.
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/SolderReflow.hpp"
#include "Detail/Step.hpp"
#include "KiCad/Geometry/BRep.hpp"

namespace kicad::detail::reflow {

    /// Solder paste to melt, in the model's frame (millimetres).
    struct Deposit {
        /// The exposed metal it melts onto: one piece, maybe with holes.
        geo::BRep2d region;
        /// The height of the metal's face, and whether the solder stands up
        /// from it (on the board's front) or down (on its back).
        double face = 0.0;
        bool front = true;
        /// The solder's volume (mm³).
        double volume = 0.0;
        /// Its paste: (part, solid) pairs, by place in Model::parts and in
        /// the part's solids.  The molten solder goes in the first's part.
        std::vector<std::pair<std::size_t, std::size_t>> paste;
        /// For warnings: its footprint's reference (empty for none), where it
        /// is on the board, and what it lies on (`pad 1`).
        std::string reference;
        Point2d position;
        std::string pads;
    };

    /// How the solder melts.
    struct Physics {
        /// √(γ/ρg) of the molten solder (mm); 0 for no gravity.
        double capillaryLength = 0.0;
        /// The angle it meets component metal at (radians).
        double contactAngle = 0.5236;
        /// How far its surface may stray from the shape found (mm).
        double maxError = 0.005;
    };

    /// A triangle of the components' wettable metal, in the model's frame,
    /// turning anticlockwise seen from outside the metal.
    using Facet = std::array<Vector3d, 3>;

    /// Which deposits each of the components' facets comes near enough to
    /// matter: within 0.05 mm of a deposit's metal seen from above, and from
    /// just below its face to 1 mm above it.
    class Neighbourhoods {
    public:
        explicit Neighbourhoods(const std::vector<Deposit>& deposits);

        /// The deposits (by place) `facet` comes near, added to `out`.
        void near(const Facet& facet, std::vector<std::size_t>& out) const;

    private:
        struct Zone {
            Point2d low;
            Point2d high;
            double bottom = 0.0;
            double top = 0.0;
        };
        std::vector<Zone> _zones;
        Point2d _origin;
        double _cell = 1.0;
        std::size_t _columns = 0;
        std::size_t _rows = 0;
        std::vector<std::vector<std::size_t>> _grid;
    };

    /// A deposit melted, in the model's frame: closed surfaces of triangles,
    /// with normals, and prisms (the film in the gap beneath a termination);
    /// or why it could not be, to be left as printed.
    struct Melted {
        std::vector<Surface> surfaces;
        std::vector<step::Prism> prisms;
        std::optional<std::string> problem;
    };

    /// Each of `deposits` melted, `metal[i]` the facets near deposit i
    /// (Neighbourhoods), the deposits and joints worked on side by side.
    [[nodiscard]] std::vector<Melted> melt(const std::vector<Deposit>& deposits, const std::vector<std::vector<Facet>>& metal, const Physics& physics);

}  // namespace kicad::detail::reflow
