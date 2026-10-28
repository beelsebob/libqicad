// The items of boards and footprints, declared, and the pointers documents
// hold them by.  Include an item's own header to use it.
#pragma once

#include "KiCad/Indirect.hpp"

namespace kicad {

    struct GroupItem;

    using GroupItemPtr = Indirect<GroupItem>;

}  // namespace kicad

namespace kicad::board {

    struct BarcodeItem;
    struct ConstraintItem;
    struct DimensionItem;
    struct DrillChartItem;
    struct DrillMapItem;
    struct FootprintInstanceItem;
    struct GeneratedItem;
    struct GraphicItem;
    struct GridItem;
    struct ImageItem;
    struct ReferencePointItem;
    struct SegmentItem;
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
    using GraphicItemPtr = Indirect<GraphicItem>;
    using GridItemPtr = Indirect<GridItem>;
    using ImageItemPtr = Indirect<ImageItem>;
    using ReferencePointItemPtr = Indirect<ReferencePointItem>;
    using SegmentItemPtr = Indirect<SegmentItem>;
    using TableItemPtr = Indirect<TableItem>;
    using TargetItemPtr = Indirect<TargetItem>;
    using TextBoxItemPtr = Indirect<TextBoxItem>;
    using TextItemPtr = Indirect<TextItem>;
    using TrackArcItemPtr = Indirect<TrackArcItem>;
    using ViaItemPtr = Indirect<ViaItem>;
    using ZoneItemPtr = Indirect<ZoneItem>;

}  // namespace kicad::board
