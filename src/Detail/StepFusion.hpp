/// @file
/// Internal: the prisms of a STEP part (see Step.hpp) united into as few solids
/// as hold them.  Every prism is a vertical extrusion, so their union is one
/// too, in slabs between the heights where any begins or ends: each slab's
/// region the union of those over it, found by plane booleans alone.  Pieces
/// of neighbouring slabs that share area are one solid, whose shell is exact:
/// its sides each slab's boundary swept up the slab (one face where an edge
/// runs on through several), its flat faces at each height where the region
/// below differs from the one above, facing up where only the one below has
/// the area and down where only the one above has it.
#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "Detail/Step.hpp"
#include "QiCad/Geometry/BRep.hpp"

namespace qicad::detail::step {

    /// A closed shell: its vertices, edges and faces.
    struct Shell {
        /// A vertex, at a height.
        struct Vertex {
            Point2d at;
            double z = 0.0;
        };

        /// An edge from vertex `start` to vertex `end`: along `curve`, which
        /// runs from the one's point to the other's at their height, or with
        /// a `cone`, the points of the cone over it; or with no curve,
        /// straight from `start` to `end` (up, but where a cut makes it).
        struct Edge {
            std::size_t start = 0;
            std::size_t end = 0;
            std::optional<geo::BRep2d::Edge> curve;
            std::optional<Cone> cone;
        };

        /// An edge as a loop runs it: from its start to its end, or back.
        struct Use {
            std::size_t edge = 0;
            bool forward = true;
        };

        /// A face: with a `side`, the surface that curve sweeps from `bottom`
        /// up to `top`, the solid on its left; with a `cone`, on that cone,
        /// the solid outside it (a countersink's cut, StepCuts.hpp); with
        /// neither, flat at `bottom`, the solid below it when `up` and above
        /// it when not.  Each loop runs anticlockwise seen from outside the
        /// solid, the outer one first.
        struct Face {
            std::optional<geo::BRep2d::Edge> side;
            double bottom = 0.0;
            double top = 0.0;
            bool up = true;
            std::vector<std::vector<Use>> loops;
            std::optional<Cone> cone;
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

    /// `loop` with its edges meeting exactly wherever an offset curve meets
    /// another (Step.cpp): where it meets a line or a Bézier, that edge's
    /// end moved to the offset's; where it meets an arc or another offset,
    /// both run to where their curves cross.  The booleans find such points
    /// only to their tolerance, and an offset, kept exact, cannot be bent to
    /// a vertex off it.
    [[nodiscard]] geo::BRep2d::Loop offsetsJoined(const geo::BRep2d::Loop& loop);

    /// `loop` with each offset that ends where its Bézier stops begun or
    /// finished instead by a line 10 nm long (Step.cpp), as no reader can
    /// take an offset's normal from a vanishing tangent.
    [[nodiscard]] geo::BRep2d::Loop offsetStopsBridged(const geo::BRep2d::Loop& loop);

    /// `edge` run from `from` to `to` (Step.cpp): a line or Bézier moved to
    /// them, an offset retrimmed to where it passes them, an arc as it is.
    [[nodiscard]] geo::BRep2d::Edge throughVertices(const geo::BRep2d::Edge& edge, const geo::Point2d& from, const geo::Point2d& to);

}  // namespace qicad::detail::step
