// The top-level objects of a schematic.  The conventions of Schematic.hpp apply.
#pragma once

#include <variant>

#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/ConnectivityItems.hpp"
#include "KiCad/Schematic/GraphicItem.hpp"
#include "KiCad/Schematic/ImageItem.hpp"
#include "KiCad/Schematic/RuleAreaItem.hpp"
#include "KiCad/Schematic/SheetItem.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"
#include "KiCad/Schematic/TableItem.hpp"
#include "KiCad/Schematic/TextItem.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::schematic {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).
    using Item = std::variant<SymbolInstanceItem, WireItem, GraphicItem, JunctionItem, NoConnectItem, BusEntryItem, TextItem, TextBoxItem, TableItem, ImageItem, RuleAreaItem, SheetItem, GroupItem,
                              BusAliasItem, NetChainItem, Comment, Unrecognized>;

}  // namespace kicad::schematic
