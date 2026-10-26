// 3D models of footprints: external model files and typed (extruded)
// bodies.  The conventions of board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/common.hpp"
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

    enum class BodyMaterial {
        Plastic,
        Matte,
        Metal,
        Copper,
    };

    /// `(color unspecified)` or `(color R G B A)` of a typed body.
    struct BodyColor {
        std::optional<Color> rgba;  ///< std::nullopt: `unspecified`.

        friend bool operator==(const BodyColor&, const BodyColor&) = default;
    };

    /// A typed 3D body, `(model (type extruded) MEMBER...)`: the footprint's
    /// outline extruded to a height.  `layer` is `auto`, `pad_bbox` or a layer
    /// name.  Typed bodies begin at board::versions::extruded_bodies (their
    /// `uuid` later still) and are refused by the written format.  A model whose
    /// `type` is unknown is kept as an Unrecognized form.
    struct ExtrudedBody {
        std::optional<bool> hide;
        std::optional<double> overall_height;
        std::optional<double> body_pcb_gap;
        std::optional<std::string> layer;
        std::optional<BodyMaterial> material;
        std::optional<BodyColor> color;
        std::optional<Vector3> offset;
        std::optional<Vector3> scale;
        std::optional<Vector3> rotate;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const ExtrudedBody&, const ExtrudedBody&) = default;
    };

}  // namespace kicad::board
