// The top-level objects of a schematic.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstddef>
#include <variant>

#include "KiCad/Drawing.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Schematic/ItemPtrs.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::schematic {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).  Typed items are held by pointer, as in
    /// board::Item; Schematic/Items.hpp defines every item.
    using Item = std::variant<SymbolInstanceItemPtr, WireItemPtr, ShapeItemPtr, JunctionItemPtr, NoConnectItemPtr, BusEntryItemPtr, TextItemPtr, TextBoxItemPtr,
                              TableItemPtr, ImageItemPtr, RuleAreaItemPtr, SheetItemPtr, GroupItemPtr, BusAliasItemPtr, NetChainItemPtr, Comment, Unrecognized>;

    /// The alternatives of Item, in the same order: each value is the index of
    /// its alternative.
    enum class ItemType : std::size_t {
        SymbolInstance,
        Wire,
        Graphic,
        Junction,
        NoConnect,
        BusEntry,
        Text,
        TextBox,
        Table,
        Image,
        RuleArea,
        Sheet,
        Group,
        BusAlias,
        NetChain,
        Comment,
        Unrecognized,
    };

    static_assert(static_cast<std::size_t>(ItemType::Unrecognized) + 1 == std::variant_size_v<Item>, "ItemType must name every alternative of Item");

    /// The item type that `type` names (the type the alternative of Item
    /// points to).
    template <ItemType type>
    using ItemOfType = Unwrapped<std::variant_alternative_t<static_cast<std::size_t>(type), Item>>;

}  // namespace kicad::schematic
