// External 3D models of footprints.  The conventions of board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/drawing.hpp"

namespace kicad::board {

    /// `(xyz X Y Z)`: a model-space vector.
    struct Vector3 {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;

        friend bool operator==(const Vector3&, const Vector3&) = default;
    };

    /// An external 3D model, `(model PATH [(hide BOOL)] [(opacity NUMBER)]
    /// [(offset (xyz X Y Z))] [(scale (xyz X Y Z))] [(rotate (xyz X Y Z))])`.
    /// A legacy `(at (xyz ...))` offset in inches is read into `offset` in mm.
    struct Model3D {
        std::string path;
        std::optional<bool> hide;
        std::optional<double> opacity;
        std::optional<Vector3> offset;
        std::optional<Vector3> scale;
        std::optional<Vector3> rotate;
        Extra extra;

        friend bool operator==(const Model3D&, const Model3D&) = default;
    };

}  // namespace kicad::board
