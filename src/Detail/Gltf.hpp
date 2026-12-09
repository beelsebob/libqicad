// Internal: a board's 3D model (Step.hpp's Model) as a glTF 2.0 asset (Khronos
// Group, ISO/IEC 12113): each part and each component's bodies a mesh of
// triangles within a given distance of their exact solids, with materials as
// metallic, rough surfaces.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "Detail/Step.hpp"

namespace kicad::detail::gltf {

    /// Something in one of a model's components (by place in
    /// `Model::components`) that could not be meshed and is left out, as
    /// StepWarning::problem words it.
    struct ComponentProblem {
        std::size_t component = 0;
        std::string problem;
    };

    /// `model` as a glTF asset: a binary `.glb` file, or with `binary` false a
    /// `.gltf` JSON file with its buffer written into it (base64).  Each part
    /// with solids is a node in a tree of nodes for its folders, under one for
    /// the model, which turns the model's millimetres, z up, into glTF's
    /// metres, y up.  Its mesh is one set of triangles, united where the part
    /// is fused, each curve divided so that no triangle strays more than
    /// `maxError` (millimetres) from the surface it stands for; curved sides
    /// have the normals of the surface.  Countersinks are cut as the STEP file
    /// cuts them (StepCuts.hpp), their cones divided the same way and with the
    /// cones' normals; each one left uncut in some solid adds its index to
    /// `uncut`.  Parts with the same look share a material, named for the
    /// physical material (else the part).  A node's `extras` give the part's
    /// physical material and density (g/cm³) where it has them.
    ///
    /// Each component's file is meshed once (StepMeshing.hpp), to the same
    /// `maxError` once scaled: a mesh for each of its bodies, with a set of
    /// triangles for each colour its faces have (a face's own, else its
    /// body's, else a neutral grey).  Each instance is a node in its folder
    /// placed by its placement and the component's scale, with a node beneath
    /// it for each shape placed in the file's assembly, so that the meshes are
    /// shared.  Faces of the same colour share a material, named for it; one
    /// that lets light through is blended; a body with open shells is seen
    /// from both sides.  What a component's file holds that cannot be meshed
    /// is left out, each problem once in `problems`.  With
    /// `estimateMaterials`, a styled face's material is the one its colour
    /// suggests (ModelMaterials.hpp), named for it and the colour.
    [[nodiscard]] std::vector<std::uint8_t> write(const step::Model& model, double maxError, bool binary, bool estimateMaterials = false,
                                                  std::vector<std::size_t>* uncut = nullptr, std::vector<ComponentProblem>* problems = nullptr);

}  // namespace kicad::detail::gltf
