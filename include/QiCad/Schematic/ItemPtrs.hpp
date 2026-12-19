/// @file
/// The items of schematics and symbols, declared, and the pointers documents
/// hold them by.  Include an item's own header to use it.
#pragma once

#include "QiCad/Indirect.hpp"

namespace qicad {

    struct GroupItem;

    using GroupItemPtr = Indirect<GroupItem>;

}  // namespace qicad

namespace qicad::schematic {

    struct BusAliasItem;
    struct BusEntryItem;
    struct ShapeItem;
    struct ImageItem;
    struct JunctionItem;
    struct NetChainItem;
    struct NoConnectItem;
    struct RuleAreaItem;
    struct SheetItem;
    struct SymbolInstanceItem;
    struct TableItem;
    struct TextBoxItem;
    struct TextItem;
    struct WireItem;

    /// A BusAliasItem held by pointer, copied with what holds it.
    using BusAliasItemPtr = Indirect<BusAliasItem>;
    /// A BusEntryItem held by pointer, copied with what holds it.
    using BusEntryItemPtr = Indirect<BusEntryItem>;
    /// A ShapeItem held by pointer, copied with what holds it.
    using ShapeItemPtr = Indirect<ShapeItem>;
    /// A ImageItem held by pointer, copied with what holds it.
    using ImageItemPtr = Indirect<ImageItem>;
    /// A JunctionItem held by pointer, copied with what holds it.
    using JunctionItemPtr = Indirect<JunctionItem>;
    /// A NetChainItem held by pointer, copied with what holds it.
    using NetChainItemPtr = Indirect<NetChainItem>;
    /// A NoConnectItem held by pointer, copied with what holds it.
    using NoConnectItemPtr = Indirect<NoConnectItem>;
    /// A RuleAreaItem held by pointer, copied with what holds it.
    using RuleAreaItemPtr = Indirect<RuleAreaItem>;
    /// A SheetItem held by pointer, copied with what holds it.
    using SheetItemPtr = Indirect<SheetItem>;
    /// A SymbolInstanceItem held by pointer, copied with what holds it.
    using SymbolInstanceItemPtr = Indirect<SymbolInstanceItem>;
    /// A TableItem held by pointer, copied with what holds it.
    using TableItemPtr = Indirect<TableItem>;
    /// A TextBoxItem held by pointer, copied with what holds it.
    using TextBoxItemPtr = Indirect<TextBoxItem>;
    /// A TextItem held by pointer, copied with what holds it.
    using TextItemPtr = Indirect<TextItem>;
    /// A WireItem held by pointer, copied with what holds it.
    using WireItemPtr = Indirect<WireItem>;

}  // namespace qicad::schematic
