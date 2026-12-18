// The items of boards and footprints, declared, and the pointers documents
// hold them by.  Include an item's own header to use it.
#pragma once

#include "QiCad/Indirect.hpp"

namespace qicad {

    struct GroupItem;

    using GroupItemPtr = Indirect<GroupItem>;

}  // namespace qicad

namespace qicad::board {

    struct BarcodeItem;
    struct ConstraintItem;
    struct DimensionItem;
    struct DrillChartItem;
    struct DrillMapItem;
    struct FootprintInstanceItem;
    struct GeneratedItem;
    struct ShapeItem;
    struct GridItem;
    struct ImageItem;
    struct ReferencePointItem;
    struct SegmentItem;
    struct StackupTableItem;
    struct TableItem;
    struct TargetItem;
    struct TextBoxItem;
    struct TextItem;
    struct TrackArcItem;
    struct ViaItem;
    struct ZoneItem;

    using BarcodeItemPtr = Indirect<BarcodeItem>;
    using ConstraintItemPtr = Indirect<ConstraintItem>;
    using DimensionItemPtr = Indirect<DimensionItem>;
    using DrillChartItemPtr = Indirect<DrillChartItem>;
    using DrillMapItemPtr = Indirect<DrillMapItem>;
    using FootprintInstanceItemPtr = Indirect<FootprintInstanceItem>;
    using GeneratedItemPtr = Indirect<GeneratedItem>;
    using ShapeItemPtr = Indirect<ShapeItem>;
    using GridItemPtr = Indirect<GridItem>;
    using ImageItemPtr = Indirect<ImageItem>;
    using ReferencePointItemPtr = Indirect<ReferencePointItem>;
    using SegmentItemPtr = Indirect<SegmentItem>;
    using StackupTableItemPtr = Indirect<StackupTableItem>;
    using TableItemPtr = Indirect<TableItem>;
    using TargetItemPtr = Indirect<TargetItem>;
    using TextBoxItemPtr = Indirect<TextBoxItem>;
    using TextItemPtr = Indirect<TextItem>;
    using TrackArcItemPtr = Indirect<TrackArcItem>;
    using ViaItemPtr = Indirect<ViaItem>;
    using ZoneItemPtr = Indirect<ZoneItem>;

}  // namespace qicad::board
