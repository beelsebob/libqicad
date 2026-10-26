// The top-level objects of a board.  The conventions of Board.hpp apply.
#pragma once

#include <variant>

#include "kicad/Unrecognized.hpp"
#include "kicad/board/Dimension.hpp"
#include "kicad/board/FootprintInstance.hpp"
#include "kicad/board/Generated.hpp"
#include "kicad/board/Graphic.hpp"
#include "kicad/board/Image.hpp"
#include "kicad/board/ReferencePoint.hpp"
#include "kicad/board/Table.hpp"
#include "kicad/board/Target.hpp"
#include "kicad/board/Text.hpp"
#include "kicad/board/Zone.hpp"
#include "kicad/board/tracks.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// A top-level object: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give: barcodes, constraints, grid
    /// items, drill charts and maps, board variants, net chains, ...).
    using Item = std::variant<FootprintInstance, Graphic, Text, TextBox, Table, Image, Dimension, Target, Generated, Segment, TrackArc, Via, Zone, Group,
                              ReferencePoint, Comment, Unrecognized>;

}  // namespace kicad::board
