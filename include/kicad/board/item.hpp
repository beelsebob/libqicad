// The top-level objects of a board.  The conventions of board.hpp apply.
#pragma once

#include <variant>

#include "kicad/board/dimension.hpp"
#include "kicad/board/footprint_instance.hpp"
#include "kicad/board/generated.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/image.hpp"
#include "kicad/board/reference_point.hpp"
#include "kicad/board/table.hpp"
#include "kicad/board/target.hpp"
#include "kicad/board/text.hpp"
#include "kicad/board/tracks.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/drawing.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad::board {

    /// A top-level object: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give: barcodes, constraints, grid
    /// items, drill charts and maps, board variants, net chains, ...).
    using Item = std::variant<FootprintInstance, Graphic, Text, TextBox, Table, Image, Dimension, Target, Generated, Segment, TrackArc, Via, Zone, Group,
                              ReferencePoint, Comment, Unrecognized>;

}  // namespace kicad::board
