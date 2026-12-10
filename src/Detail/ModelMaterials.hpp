// Internal: what a 3D model's surface is likely made of, guessed from its
// colour, for the glTF export's --estimate-materials (Gltf.hpp).
#pragma once

#include <optional>
#include <string_view>

#include "Detail/Step.hpp"

namespace kicad::detail {

    /// A material guessed for a surface: what it is called, and how it takes
    /// light as glTF's metallic-roughness model has it.
    struct EstimatedMaterial {
        std::string_view name;
        double metallic = 0.0;
        double roughness = 0.5;
        /// The colour to show it in instead of the model's, where the model's
        /// is a tint the material does not have (a maker's grey-blue for
        /// steel); none to keep the model's.
        std::optional<step::Rgb> colour;
    };

    /// The material a model's surface of `colour` is likely made of.
    ///
    /// STEP models say nothing of materials, only colours (KiCad's library's
    /// do not), but most of KiCad's library is made by scripts drawing from
    /// a few colours, each kept for one thing: the light grey of tinned
    /// leads, the gold of plated contacts, the near black of moulded bodies.
    /// Those colours, matched to within 2/255 a channel, give metals (tin,
    /// gold, copper, brass, nickel, steel) and some others (epoxy, ceramic,
    /// ink); any other colour is plastic, clear when it lets light through
    /// (`transparency` above 0).  The table is this library's own, made from
    /// where those colours lie in the library's models, and a few makers'
    /// models' colours that the library's do not use, each shown in its
    /// material's own colour where its tint is the maker's; a colour used
    /// for more than one thing (a mid grey both cans and housings) is left
    /// out.
    [[nodiscard]] EstimatedMaterial estimatedMaterial(const step::Rgb& colour, double transparency);

}  // namespace kicad::detail
