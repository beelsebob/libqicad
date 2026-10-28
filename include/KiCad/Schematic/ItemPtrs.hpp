// The items of schematics and symbols, declared, and the pointers documents
// hold them by.  Include an item's own header to use it.
#pragma once

#include "KiCad/Indirect.hpp"

namespace kicad {

    struct GroupItem;

    using GroupItemPtr = Indirect<GroupItem>;

}  // namespace kicad

namespace kicad::schematic {

    struct BusAliasItem;
    struct BusEntryItem;
    struct GraphicItem;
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

    using BusAliasItemPtr = Indirect<BusAliasItem>;
    using BusEntryItemPtr = Indirect<BusEntryItem>;
    using GraphicItemPtr = Indirect<GraphicItem>;
    using ImageItemPtr = Indirect<ImageItem>;
    using JunctionItemPtr = Indirect<JunctionItem>;
    using NetChainItemPtr = Indirect<NetChainItem>;
    using NoConnectItemPtr = Indirect<NoConnectItem>;
    using RuleAreaItemPtr = Indirect<RuleAreaItem>;
    using SheetItemPtr = Indirect<SheetItem>;
    using SymbolInstanceItemPtr = Indirect<SymbolInstanceItem>;
    using TableItemPtr = Indirect<TableItem>;
    using TextBoxItemPtr = Indirect<TextBoxItem>;
    using TextItemPtr = Indirect<TextItem>;
    using WireItemPtr = Indirect<WireItem>;

}  // namespace kicad::schematic
