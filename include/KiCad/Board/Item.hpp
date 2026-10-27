// The top-level objects of a board.  The conventions of Board.hpp apply.
#pragma once

#include <cstddef>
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

    /// The alternatives of Item, in the same order: each value is the index of
    /// its alternative.
    enum class ItemType : std::size_t {
        footprintInstance,
        graphic,
        text,
        textBox,
        table,
        image,
        dimension,
        target,
        generated,
        segment,
        trackArc,
        via,
        zone,
        group,
        referencePoint,
        barcode,
        constraint,
        grid,
        drillChart,
        drillMap,
        comment,
        unrecognized,
    };

    static_assert(static_cast<std::size_t>(ItemType::unrecognized) + 1 == std::variant_size_v<Item>, "ItemType must name every alternative of Item");

    /// The alternative of Item that `type` names.
    template <ItemType type>
    using ItemOfType = std::variant_alternative_t<static_cast<std::size_t>(type), Item>;

}  // namespace kicad::board
