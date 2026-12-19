/// @file
/// Internal: a countersink's cone cut from the closed shells of a STEP part
/// (StepFusion.hpp), after their prisms are united, so that uniting them
/// needs no curved faces but their vertical sides.
///
/// A shell is all vertical sides and flat faces, so the cone meets it in
/// curves that lie over the plane curves of its sides and over circles: a
/// flat face at a height loses the disc the cone has there; a side keeps what
/// lies below the cone (above it for a countersink from the back), up to
/// where the cone crosses it; an edge up a side is cut short where the cone
/// reaches it; and the cone's own faces close the shell, cut in halves along
/// the line through its axis parallel to x so that none needs a seam.  Where
/// the cone meets a side over a line it runs along a hyperbola, and over an arc
/// round its axis along a circle, both exact; over another arc, an ellipse, a
/// Bézier or an offset, the curve they share has no exact form a STEP file
/// holds, and the file has a B-spline within a ten-millionth of a millimetre
/// of it (Step.cpp).  With a flat end, the cone ends in a flat face where
/// it stops.  Where a circle of the cone's touches an edge without crossing
/// it, as where its flat end is as wide as the slot or land round it, they
/// share a vertex there.
#pragma once

#include <cstddef>
#include <optional>
#include <variant>
#include <vector>

#include "Detail/Step.hpp"
#include "Detail/StepFusion.hpp"
#include "QiCad/Geometry/Box.hpp"

namespace qicad::detail::step {

    /// Whether `sink` can reach anything over `box` from `bottom` to `top`.
    [[nodiscard]] bool mayReach(const Countersink& sink, const geo::Box2d& box, double bottom, double top);

    /// The box `shell` lies over and the heights it spans.
    struct Bounds {
        geo::Box2d box;
        double bottom = 0.0;
        double top = 0.0;
    };

    [[nodiscard]] Bounds boundsOf(const Shell& shell);

    /// `shell` less `sink`'s cone: the closed shells that are left, each in
    /// one piece (none where it takes all of it).  None when this library
    /// cannot cut it: where the cone meets another cone's face or edge, or
    /// the faces fail to meet edge for edge.
    [[nodiscard]] std::optional<std::vector<Shell>> cut(const Shell& shell, const Countersink& sink);

    /// A solid as a writer has it: a shell, or a prism no cut reaches.
    using Solid = std::variant<Shell, Prism>;

    /// `part`'s solids with `sinks` cut from them, in the order a writer
    /// numbers them: where it is fused, the shells of its union, then the
    /// prisms of any piece whose shell could not be built; else its prisms.
    /// A prism a countersink reaches is made a shell and cut.  Each
    /// countersink left uncut in some solid adds its index to `uncut`.
    [[nodiscard]] std::vector<Solid> solidsOf(const Part& part, const std::vector<Countersink>& sinks, std::vector<std::size_t>* uncut);

}  // namespace qicad::detail::step
