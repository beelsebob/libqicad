// Internal: the prisms of a STEP part (see Step.hpp) united into as few solids
// as hold them.  Every prism is a vertical extrusion, so their union is one
// too, in slabs between the heights where any begins or ends: each slab's
// region the union of those over it, found by plane booleans alone.  Pieces
// of neighbouring slabs that share area are one solid, whose shell is exact:
// its sides each slab's boundary swept up the slab (one face where an edge
// runs on through several), its flat faces at each height where the region
// below differs from the one above, facing up where only the one below has
// the area and down where only the one above has it.
#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "Detail/Step.hpp"
#include "KiCad/Geometry/BRep.hpp"

namespace kicad::detail::step {

    /// A closed shell: its vertices, edges and faces.
    struct Shell {
        struct Vertex {
            Point2d at;
            double z = 0.0;
        };

        /// An edge from vertex `start` to vertex `end`: along `curve`, which
        /// runs from the one's point to the other's at their height, or with
        /// none, straight up from `start` to `end`.
        struct Edge {
            std::size_t start = 0;
            std::size_t end = 0;
            std::optional<geo::BRep2d::Edge> curve;
        };

        /// An edge as a loop runs it: from its start to its end, or back.
        struct Use {
            std::size_t edge = 0;
            bool forward = true;
        };

        /// A face: with a `side`, the surface that curve sweeps from `bottom`
        /// up to `top`, the solid on its left; without one, flat at `bottom`,
        /// the solid below it when `up` and above it when not.  Each loop runs
        /// anticlockwise seen from outside the solid, the outer one first.
        struct Face {
            std::optional<geo::BRep2d::Edge> side;
            double bottom = 0.0;
            double top = 0.0;
            bool up = true;
            std::vector<std::vector<Use>> loops;
        };

        std::vector<Vertex> vertices;
        std::vector<Edge> edges;
        std::vector<Face> faces;
    };

    /// The solids `prisms` make together.
    struct Fused {
        /// Each connected piece of their union, as one shell.  Prisms are
        /// connected where they share area one above another, or overlap in
        /// height side by side; prisms that only touch along an edge or at a
        /// point are not.
        std::vector<Shell> shells;
        /// The slabs of a piece whose shell could not be built (this
        /// library's safeguard), as prisms that only touch.
        std::vector<Prism> prisms;
    };

    [[nodiscard]] Fused fused(const std::vector<Prism>& prisms);

}  // namespace kicad::detail::step
