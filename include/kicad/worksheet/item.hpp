// The items of a worksheet.  The conventions of worksheet.hpp apply.
#pragma once

#include <variant>

#include "kicad/unrecognized.hpp"
#include "kicad/worksheet/shapes.hpp"
#include "kicad/worksheet/text.hpp"

namespace kicad::worksheet {

    /// A typed item, or (when read leniently) an unknown root child kept as it is.
    using Item = std::variant<Line, Rect, Polygon, Bitmap, Text, Unrecognized>;

}  // namespace kicad::worksheet
