/// @file
/// 3D models of footprints: external model files and typed (extruded)
/// bodies.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::board {

    /// An external 3D model, `(model PATH [(hide BOOL)] [(opacity NUMBER)]
    /// [(offset (xyz X Y Z))] [(scale (xyz X Y Z))] [(rotate (xyz X Y Z))])`.
    /// A legacy `(at (xyz ...))` offset in inches is read into `offset` in mm.
    struct Model3D {
        std::string path;               ///< The model's file, which may start with a variable or name an embedded file.
        std::optional<bool> hide;       ///< Whether it is hidden.
        std::optional<double> opacity;  ///< How opaque it is, from 0 to 1.
        /// `(offset (xyz X Y Z))`, `(scale (xyz X Y Z))`, `(rotate (xyz X Y Z))`:
        /// model-space vectors.
        std::optional<Vector3d> offset;
        std::optional<Vector3d> scale;   ///< How much it is scaled along each axis.
        std::optional<Vector3d> rotate;  ///< How it is turned about each axis, in degrees.
        Extra extra;                     ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Model3D&, const Model3D&) = default;
    };

    /// What a body looks to be made of.
    enum class BodyMaterial {
        Plastic,  ///< `plastic`.
        Matte,    ///< `matte`.
        Metal,    ///< `metal`.
        Copper,   ///< `copper`.
    };

    /// `(color unspecified)` or `(color R G B A)` of a typed body.
    struct BodyColor {
        std::optional<Color4f> rgba;  ///< std::nullopt: `unspecified`.

        friend bool operator==(const BodyColor&, const BodyColor&) = default;
    };

    /// A typed 3D body, `(model (type extruded) MEMBER...)`: the footprint's
    /// outline extruded to a height.  `layer` is `auto`, `pad_bbox` or a layer
    /// name.  Typed bodies begin at board::versions::extrudedBodies (their
    /// `uuid` later still) and are refused by the written format.  A model whose
    /// `type` is unknown is kept as an Unrecognized form.
    struct ExtrudedBody {
        std::optional<bool> hide;              ///< Whether it is hidden.
        std::optional<double> overallHeight;   ///< How high its top is above the board.
        std::optional<double> bodyPcbGap;      ///< The gap between its underside and the board.
        std::optional<std::string> layer;      ///< Where its outline comes from: `auto`, `pad_bbox` or a layer's name.
        std::optional<BodyMaterial> material;  ///< What it looks to be made of.
        std::optional<BodyColor> color;        ///< Its colour.
        std::optional<Vector3d> offset;        ///< How far it is moved along each axis.
        std::optional<Vector3d> scale;         ///< How much it is scaled along each axis.
        std::optional<Vector3d> rotate;        ///< How it is turned about each axis, in degrees.
        std::optional<Uuid> uuid;              ///< Its UUID, if it has one.
        Extra extra;                           ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ExtrudedBody&, const ExtrudedBody&) = default;
    };

}  // namespace qicad::board
