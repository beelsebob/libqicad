// The top-level objects of a board.  The conventions of board.hpp apply.
#pragma once

#include <variant>

#include "kicad/board/footprint.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/reference_point.hpp"
#include "kicad/board/tracks.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/drawing.hpp"
#include "kicad/sexpr.hpp"

namespace kicad::board {

    /// A top-level object: typed, or kept verbatim (board text, dimensions,
    /// tables, images, targets, constraints, generated objects, variants, net
    /// chains, embedded resources, comments, ...).
    using Item = std::variant<Footprint, Graphic, Segment, TrackArc, Via, Zone, Group, ReferencePoint, sexpr::Node>;

}  // namespace kicad::board
