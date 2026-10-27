// The top-level objects of a board.  The conventions of Board.hpp apply.
#pragma once

#include <cstddef>
#include <variant>

#include "KiCad/Board/Dimension.hpp"
#include "KiCad/Board/FootprintInstance.hpp"
#include "KiCad/Board/Generated.hpp"
#include "KiCad/Board/Graphic.hpp"
#include "KiCad/Board/Image.hpp"
#include "KiCad/Board/ReferencePoint.hpp"
#include "KiCad/Board/Table.hpp"
#include "KiCad/Board/Target.hpp"
#include "KiCad/Board/Text.hpp"
#include "KiCad/Board/Tracks.hpp"
#include "KiCad/Board/Zone.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::board {

    /// A top-level object: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give: barcodes, constraints, grid
    /// items, drill charts and maps, board variants, net chains, ...).
    using Item = std::variant<FootprintInstance, Graphic, TextItem, TextBoxItem, Table, Image, Dimension, Target, Generated, Segment, TrackArc, Via, Zone,
                              Group, ReferencePoint, Comment, Unrecognized>;

    /// A top-level object by its position in Board::items().
    struct ItemId {
        std::size_t index = 0;

        friend bool operator==(const ItemId&, const ItemId&) = default;
        friend auto operator<=>(const ItemId&, const ItemId&) = default;
    };

}  // namespace kicad::board
