/// @file
/// Internal: what a 3D model's surface is likely made of, guessed from its
/// colour, for the glTF export's --estimate-materials (Gltf.hpp).
#pragma once

#include <optional>
#include <string_view>

#include "Detail/Step.hpp"
#include "Detail/SurfaceTextures.hpp"

namespace qicad::detail {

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
    /// ink).  Two more, the library's greys for TO packages' cans (102/255)
    /// and round crystals' cans (63/255), are steel matched exactly, as
    /// makers draw insulators, ferrite and chips 64/255.  Any other grey
    /// (channels within 8/255 of each other) from the darkest moulding the
    /// table knows, 21/255, to 111/255 is moulding (epoxy) shown in the
    /// library's near black: a maker's MOSFET drawn mid grey is near black.
    /// Any other colour is plastic, clear when it lets light through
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

    /// A closed body's shape, in millimetres: how much of its surface its
    /// commonest colour covers (0 to 1), how thick its walls are on average
    /// (twice its volume over its area: a sheet's own thickness however it
    /// is folded), and the least extent of its box in its own axes.
    struct BodyShape {
        double share = 0.0;
        double wall = 0.0;
        double least = 0.0;
    };

    /// Whether a closed body of `shape`, mostly of `colour`, is sheet metal
    /// though its colour says plastic: a shield, a can or a stamped contact
    /// drawn in a light grey or white that estimatedMaterial() does not know.
    ///
    /// A moulding's walls are thicker than a sheet's.  Among KiCad's
    /// library's models and a few makers', every light body mostly of one
    /// colour that is folded, with walls 0.4 mm thick or less, is metal (a
    /// module's shield, a jack's shell, connectors' contacts, lead frames),
    /// and no light plastic's walls are thinner than 0.48 mm (a toroid's
    /// base).  So a body is sheet metal when at least 90% of its surface is
    /// one opaque colour that the table does not know, light (no channel
    /// under 170/255) and unsaturated (its channels within 45/255 of each
    /// other); its walls are 0.4 mm thick or less on average; and its box is
    /// at least 3.15 walls deep each way.  So not a flat plate, whose
    /// thickness says nothing of what it is made of (a label, a pad), nor a
    /// small solid: a solid box, cylinder or ball is three walls deep at
    /// most, and the folded sheets among those models 3.2 or more.  These
    /// are this library's own.
    [[nodiscard]] bool sheetMetal(const step::Rgb& colour, double transparency, const BodyShape& shape);

    /// The material of sheet metal (sheetMetal()): metallic, 0.35 rough,
    /// with the metals' grain, in the model's own colour (an aluminium
    /// shield's white a bright silver).
    [[nodiscard]] EstimatedMaterial sheetMetalMaterial();

}  // namespace qicad::detail
