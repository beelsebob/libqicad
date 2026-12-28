/// @file
/// Choosing a document's items by the text in them: what Schematic::filterItems()
/// and Board::filterItems() read of each item, and what they give.  The
/// conventions of Schematic.hpp and Board.hpp apply.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

#include "QiCad/Schematic.hpp"

namespace qicad {

    /// What some text of an item is.
    enum class ItemTextKind {
        Field,      ///< The value of a field, `ItemText::name`.
        Text,       ///< What an item says: a text's, label's, text box's, table cell's, dimension's or barcode's.
        LibraryId,  ///< The library ID a symbol or footprint is of, `LIBRARY:NAME`.
        Name,       ///< The name of a zone, a group, a bus alias, or anything else but a pin that has one.
        PinName,    ///< The name of a symbol's pin, or of the pin a pad stands for; `ItemText::name` is its number.
    };

    /// Some text of an item.
    struct ItemText {
        ItemTextKind kind = ItemTextKind::Text;  ///< What it is.
        /// A field's name, or a pin's or pad's number; else empty.
        std::string name;
        /// The text, its text variables expanded when the environment shows a
        /// document (Environment::shownText()); names keep escapes such as `{slash}`.
        std::string text;

        friend bool operator==(const ItemText&, const ItemText&) = default;
    };

    /// Whether some text of an item is one looked for.
    using TextFilter = std::function<bool(const ItemText&)>;

}  // namespace qicad

namespace qicad::schematic {

    /// An item that Schematic::filterItems() chose, on one use of its sheet.
    struct TextMatch {
        SchematicSheet sheet;              ///< The use of the sheet it is on.
        std::size_t item = 0;              ///< Its index among the items of that sheet's document.
        std::optional<std::size_t> child;  ///< For a sheet's pin, its index among the sheet's; `item` is the sheet's.
        ItemText text;                     ///< The first of its texts that passed.
    };

}  // namespace qicad::schematic

namespace qicad::board {

    /// An item that Board::filterItems() chose.
    struct TextMatch {
        std::size_t item = 0;              ///< Its index among the board's items.
        std::optional<std::size_t> child;  ///< For a pad, its index among its footprint's items; `item` is the footprint's.
        ItemText text;                     ///< The first of its texts that passed.
    };

}  // namespace qicad::board
