// Internal: ISO 10303-21 (STEP) files of the AP242 schema (ISO 10303-242):
// an assembly of parts, each a set of solids extruded from regions of the
// plane, kept exact, with their appearance (ISO 10303-46) and material.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Geometry/BRep.hpp"

namespace kicad::detail::step {

    /// A solid: `region`, one outer loop turning from the x axis toward the y
    /// axis and the holes inside it turning the other way (as a component of
    /// geo::BRep::components()), extruded from `bottom` to `top`.
    struct Prism {
        geo::BRep2d region;
        double bottom = 0.0;
        double top = 0.0;
    };

    /// Red, green and blue from 0 to 1.
    struct Rgb {
        double red = 1.0;
        double green = 1.0;
        double blue = 1.0;
    };

    /// How a part looks, as ISO 10303-46 renders a surface: its colour scaled
    /// by the ambient and diffuse reflectances, a specular highlight in
    /// `specularColour` scaled by `specular`, and how much light passes.
    struct Appearance {
        Rgb colour;
        /// From 0 (opaque) to 1.
        double transparency = 0.0;
        double ambient = 1.0;
        double diffuse = 1.0;
        double specular = 0.0;
        double specularExponent = 1.0;
        Rgb specularColour;
    };

    /// One part of the assembly.
    struct Part {
        std::string name;
        std::vector<Prism> solids;
        Appearance appearance;
        /// The physical material's name.
        std::optional<std::string> material;
        /// In g/cm³.
        std::optional<double> density;
    };

    /// A file: an assembly named `name` of `parts` (those with no solids left
    /// out), in millimetres.
    struct Model {
        std::string name;
        /// The FILE_NAME header's name and time stamp (ISO 8601).
        std::string fileName;
        std::string timeStamp;
        std::vector<Part> parts;
    };

    /// The file's text.
    [[nodiscard]] std::string write(const Model& model);

    /// `value` as an ISO 10303-21 real: the shortest decimal that reads back
    /// as it, always with a decimal point (`1.`, `0.5`, `1.E-07`).
    [[nodiscard]] std::string real(double value);

    /// `text` (UTF-8) as an ISO 10303-21 string: quoted, `'` and `\` doubled,
    /// and anything beyond printable ASCII as `\X2\`-encoded UTF-16.
    [[nodiscard]] std::string string(std::string_view text);

}  // namespace kicad::detail::step
