/// @file
/// The items of boards and footprints, declared, and the pointers documents
/// hold them by.  Include an item's own header to use it.
#pragma once

#include "QiCad/Indirect.hpp"

namespace qicad {

    struct GroupItem;

    /// A GroupItem held by pointer, copied with what holds it.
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

    /// A BarcodeItem held by pointer, copied with what holds it.
    using BarcodeItemPtr = Indirect<BarcodeItem>;
    /// A ConstraintItem held by pointer, copied with what holds it.
    using ConstraintItemPtr = Indirect<ConstraintItem>;
    /// A DimensionItem held by pointer, copied with what holds it.
    using DimensionItemPtr = Indirect<DimensionItem>;
    /// A DrillChartItem held by pointer, copied with what holds it.
    using DrillChartItemPtr = Indirect<DrillChartItem>;
    /// A DrillMapItem held by pointer, copied with what holds it.
    using DrillMapItemPtr = Indirect<DrillMapItem>;
    /// A FootprintInstanceItem held by pointer, copied with what holds it.
    using FootprintInstanceItemPtr = Indirect<FootprintInstanceItem>;
    /// A GeneratedItem held by pointer, copied with what holds it.
    using GeneratedItemPtr = Indirect<GeneratedItem>;
    /// A ShapeItem held by pointer, copied with what holds it.
    using ShapeItemPtr = Indirect<ShapeItem>;
    /// A GridItem held by pointer, copied with what holds it.
    using GridItemPtr = Indirect<GridItem>;
    /// A ImageItem held by pointer, copied with what holds it.
    using ImageItemPtr = Indirect<ImageItem>;
    /// A ReferencePointItem held by pointer, copied with what holds it.
    using ReferencePointItemPtr = Indirect<ReferencePointItem>;
    /// A SegmentItem held by pointer, copied with what holds it.
    using SegmentItemPtr = Indirect<SegmentItem>;
    /// A StackupTableItem held by pointer, copied with what holds it.
    using StackupTableItemPtr = Indirect<StackupTableItem>;
    /// A TableItem held by pointer, copied with what holds it.
    using TableItemPtr = Indirect<TableItem>;
    /// A TargetItem held by pointer, copied with what holds it.
    using TargetItemPtr = Indirect<TargetItem>;
    /// A TextBoxItem held by pointer, copied with what holds it.
    using TextBoxItemPtr = Indirect<TextBoxItem>;
    /// A TextItem held by pointer, copied with what holds it.
    using TextItemPtr = Indirect<TextItem>;
    /// A TrackArcItem held by pointer, copied with what holds it.
    using TrackArcItemPtr = Indirect<TrackArcItem>;
    /// A ViaItem held by pointer, copied with what holds it.
    using ViaItemPtr = Indirect<ViaItem>;
    /// A ZoneItem held by pointer, copied with what holds it.
    using ZoneItemPtr = Indirect<ZoneItem>;

}  // namespace qicad::board
