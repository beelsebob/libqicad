// The top-level objects of a schematic.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstddef>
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

    /// The alternatives of Item, in the same order: each value is the index of
    /// its alternative.
    enum class ItemType : std::size_t {
        symbolInstance,
        wire,
        graphic,
        junction,
        noConnect,
        busEntry,
        text,
        textBox,
        table,
        image,
        ruleArea,
        sheet,
        group,
        busAlias,
        netChain,
        comment,
        unrecognized,
    };

    static_assert(static_cast<std::size_t>(ItemType::unrecognized) + 1 == std::variant_size_v<Item>, "ItemType must name every alternative of Item");

    /// The alternative of Item that `type` names.
    template <ItemType type>
    using ItemOfType = std::variant_alternative_t<static_cast<std::size_t>(type), Item>;

}  // namespace kicad::schematic
