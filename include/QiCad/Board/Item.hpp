/// @file
/// The top-level objects of a board.  The conventions of Board.hpp apply.
#pragma once

#include <cstddef>
#include <variant>

#include "QiCad/Board/ItemPtrs.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::board {

    /// A top-level object: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give: board variants, net chains,
    /// ...).  Typed items are held by pointer, so that this header need only
    /// declare them: qicad::visit, qicad::getIf, qicad::get and
    /// qicad::holdsAlternative see through the pointer (see Indirect.hpp), and
    /// Board/Items.hpp defines every item.
    using Item = std::variant<FootprintInstanceItemPtr, ShapeItemPtr, TextItemPtr, TextBoxItemPtr, TableItemPtr, ImageItemPtr, DimensionItemPtr, TargetItemPtr,
                              GeneratedItemPtr, SegmentItemPtr, TrackArcItemPtr, ViaItemPtr, ZoneItemPtr, GroupItemPtr, ReferencePointItemPtr, BarcodeItemPtr,
                              ConstraintItemPtr, GridItemPtr, DrillChartItemPtr, DrillMapItemPtr, StackupTableItemPtr, Comment, Unrecognized>;

    /// The alternatives of Item, in the same order: each value is the index of
    /// its alternative.
    enum class ItemType : std::size_t {
        FootprintInstance,  ///< A FootprintInstanceItem.
        Graphic,            ///< A ShapeItem.
        Text,               ///< A TextItem.
        TextBox,            ///< A TextBoxItem.
        Table,              ///< A TableItem.
        Image,              ///< An ImageItem.
        Dimension,          ///< A DimensionItem.
        Target,             ///< A TargetItem.
        Generated,          ///< A GeneratedItem.
        Segment,            ///< A SegmentItem.
        TrackArc,           ///< A TrackArcItem.
        Via,                ///< A ViaItem.
        Zone,               ///< A ZoneItem.
        Group,              ///< A GroupItem.
        ReferencePoint,     ///< A ReferencePointItem.
        Barcode,            ///< A BarcodeItem.
        Constraint,         ///< A ConstraintItem.
        Grid,               ///< A GridItem.
        DrillChart,         ///< A DrillChartItem.
        DrillMap,           ///< A DrillMapItem.
        StackupTable,       ///< A StackupTableItem.
        Comment,            ///< A Comment.
        Unrecognized,       ///< An Unrecognized record.
    };

    static_assert(static_cast<std::size_t>(ItemType::Unrecognized) + 1 == std::variant_size_v<Item>, "ItemType must name every alternative of Item");

    /// The item type that `type` names (the type the alternative of Item
    /// points to).
    template <ItemType type>
    using ItemOfType = Unwrapped<std::variant_alternative_t<static_cast<std::size_t>(type), Item>>;

}  // namespace qicad::board
