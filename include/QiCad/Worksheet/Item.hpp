// The items of a worksheet.  The conventions of Worksheet.hpp apply.
#pragma once

#include <variant>

#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::worksheet {

    struct GeometryItem;
    struct TextItem;

    using GeometryItemPtr = Indirect<GeometryItem>;
    using TextItemPtr = Indirect<TextItem>;

    /// A typed item, or (when read leniently) an unknown root child kept as it
    /// is.  Typed items are held by pointer, as in board::Item;
    /// Worksheet/Items.hpp defines every item.
    using Item = std::variant<GeometryItemPtr, TextItemPtr, Unrecognized>;

}  // namespace qicad::worksheet
