// The items of a worksheet.  The conventions of Worksheet.hpp apply.
#pragma once

#include <variant>

#include "kicad/Unrecognized.hpp"
#include "kicad/worksheet/Text.hpp"
#include "kicad/worksheet/shapes.hpp"

namespace kicad::worksheet {

    /// A typed item, or (when read leniently) an unknown root child kept as it is.
    using Item = std::variant<Line, Rectangle, Polygon, Bitmap, Text, Unrecognized>;

}  // namespace kicad::worksheet
