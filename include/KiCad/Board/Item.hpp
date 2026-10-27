// The top-level objects of a board.  The conventions of Board.hpp apply.
#pragma once

#include <variant>

#include "KiCad/Board/BarcodeItem.hpp"
#include "KiCad/Board/ConstraintItem.hpp"
#include "KiCad/Board/DimensionItem.hpp"
#include "KiCad/Board/DrillItems.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/GeneratedItem.hpp"
#include "KiCad/Board/GraphicItem.hpp"
#include "KiCad/Board/GridItem.hpp"
#include "KiCad/Board/ImageItem.hpp"
#include "KiCad/Board/ReferencePointItem.hpp"
#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Board/TargetItem.hpp"
#include "KiCad/Board/TextItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::board {

    /// A top-level object: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give: board variants, net chains,
    /// ...).
    using Item = std::variant<FootprintInstanceItem, GraphicItem, TextItem, TextBoxItem, TableItem, ImageItem, DimensionItem, TargetItem, GeneratedItem, SegmentItem, TrackArcItem, ViaItem, ZoneItem,
                              GroupItem, ReferencePointItem, BarcodeItem, ConstraintItem, GridItem, DrillChartItem, DrillMapItem, Comment, Unrecognized>;

}  // namespace kicad::board
