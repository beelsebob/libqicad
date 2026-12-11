// Internal: what a 3D model's surface is likely made of, guessed from its
// colour, for the glTF export's --estimate-materials (Gltf.hpp).
#pragma once

#include <optional>
#include <string_view>

#include "Detail/Step.hpp"
#include "Detail/SurfaceTextures.hpp"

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
        /// Its surface's fine detail, repeating every estimatedTextureSize;
        /// none for a smooth one.
        std::optional<Surface> surface;
    };

    /// How far one copy of an estimated material's surface reaches each way,
    /// in millimetres: a size a package's features are seen at.
    inline constexpr double estimatedTextureSize = 1.6;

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
    ///
    /// Moulded bodies (epoxy, 0.75 rough) and other plastic (0.7) have a
    /// fine moulded stipple: bumps 0.025 mm across, 0.5 µm high, roughness
    /// ±0.05.  Metals have a subtle grain: 0.03 mm, 0.3 µm, ±0.04.  Clear
    /// plastic, ceramic and ink have none.  These are this library's own.
    [[nodiscard]] EstimatedMaterial estimatedMaterial(const step::Rgb& colour, double transparency);

}  // namespace kicad::detail
