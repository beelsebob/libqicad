// Alignment targets.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    enum class TargetShape {
        Plus,  ///< `plus`
        X,     ///< `x`
    };

    /// `(target plus|x (at X Y) (size S) (width W) (layer L) (uuid U))`: a
    /// layer-alignment target, a construction aid that is not copper.
    struct Target {
        TargetShape shape = TargetShape::Plus;
        std::optional<Point> at;
        std::optional<double> size;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<bool> locked;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const Target&, const Target&) = default;
    };

}  // namespace kicad::board
