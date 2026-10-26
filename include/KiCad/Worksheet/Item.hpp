// The items of a worksheet.  The conventions of Worksheet.hpp apply.
#pragma once

#include <variant>

#include "KiCad/Unrecognized.hpp"
#include "KiCad/Worksheet/GeometryItem.hpp"
#include "KiCad/Worksheet/TextItem.hpp"

namespace kicad::worksheet {

    /// A typed item, or (when read leniently) an unknown root child kept as it is.
    using Item = std::variant<GeometryItem, TextItem, Unrecognized>;

}  // namespace kicad::worksheet
