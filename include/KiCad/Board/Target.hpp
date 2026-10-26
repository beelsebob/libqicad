// Alignment targets.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::board {

    enum class TargetShape {
        Plus,  ///< `plus`
        X,     ///< `x`
    };

    /// `(target plus|x (at X Y) (size S) (width W) (layer L) (uuid U))`: a
    /// layer-alignment target, a construction aid that is not copper.
    struct Target {
        TargetShape shape = TargetShape::Plus;
        std::optional<Point2d> at;
        std::optional<double> size;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<bool> locked;
        std::optional<Uuid> uuid;
        Extra extra;

        /// The square of side `size` centred on the position, widened on every
        /// side by half the line width.
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const Target&, const Target&) = default;
    };

}  // namespace kicad::board
