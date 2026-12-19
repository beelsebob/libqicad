/// @file
/// Internal: colours written as text in project and board settings.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::detail {

    /// A colour string as `rgba(R, G, B, A)`, `rgb(R, G, B)`, `#RRGGBB` or
    /// `#RRGGBBAA`, as a Color4f; none for another form or a fully
    /// transparent colour (a convention of this library).
    std::optional<Color4f> parseColour(const std::string& text);

}  // namespace qicad::detail
