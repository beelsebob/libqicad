/// @file
/// The top-level objects of a schematic.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstddef>
#include <variant>

#include "QiCad/Drawing.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic/ItemPtrs.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::schematic {

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).  Typed items are held by pointer, as in
    /// board::Item; Schematic/Items.hpp defines every item.
    using Item = std::variant<SymbolInstanceItemPtr, WireItemPtr, ShapeItemPtr, JunctionItemPtr, NoConnectItemPtr, BusEntryItemPtr, TextItemPtr, TextBoxItemPtr,
                              TableItemPtr, ImageItemPtr, RuleAreaItemPtr, SheetItemPtr, GroupItemPtr, BusAliasItemPtr, NetChainItemPtr, Comment, Unrecognized>;

    /// The alternatives of Item, in the same order: each value is the index of
    /// its alternative.
    enum class ItemType : std::size_t {
        SymbolInstance,  ///< A SymbolInstanceItem.
        Wire,            ///< A wire or a bus.
        Graphic,         ///< A ShapeItem.
        Junction,        ///< A junction.
        NoConnect,       ///< A no-connect flag.
        BusEntry,        ///< A bus entry.
        Text,            ///< A TextItem: text, or a label of any kind.
        TextBox,         ///< A TextBoxItem.
        Table,           ///< A TableItem.
        Image,           ///< An ImageItem.
        RuleArea,        ///< A RuleAreaItem.
        Sheet,           ///< A SheetItem.
        Group,           ///< A group.
        BusAlias,        ///< A BusAliasItem.
        NetChain,        ///< A NetChainItem.
        Comment,         ///< A Comment.
        Unrecognized,    ///< An Unrecognized record.
    };

    static_assert(static_cast<std::size_t>(ItemType::Unrecognized) + 1 == std::variant_size_v<Item>, "ItemType must name every alternative of Item");

    /// The item type that `type` names (the type the alternative of Item
    /// points to).
    template <ItemType type>
    using ItemOfType = Unwrapped<std::variant_alternative_t<static_cast<std::size_t>(type), Item>>;

}  // namespace qicad::schematic
