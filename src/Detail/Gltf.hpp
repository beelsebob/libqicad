// Internal: a board's 3D model (Step.hpp's Model) as a glTF 2.0 asset (Khronos
// Group, ISO/IEC 12113): each part a mesh of triangles within a given distance
// of its exact solids, with its material as a metallic, rough surface.
#pragma once

#include <cstdint>
#include <vector>

#include "Detail/Step.hpp"

namespace kicad::detail::gltf {

    /// `model`'s parts (not its components) as a glTF asset: a binary `.glb`
    /// file, or with `binary` false a `.gltf` JSON file with its buffer
    /// written into it (base64).  Each part with solids is a node in a tree
    /// of nodes for its folders, under one for the model, which turns the
    /// model's millimetres, z up, into glTF's metres, y up.  Its mesh is one
    /// set of triangles, united where the part is fused, each curve divided
    /// so that no triangle strays more than `maxError` (millimetres) from the
    /// surface it stands for; curved sides have the normals of the surface.
    /// Parts with the same look share a material, named for the physical
    /// material (else the part).  A node's `extras` give the part's physical
    /// material and density (g/cm³) where it has them.
    [[nodiscard]] std::vector<std::uint8_t> write(const step::Model& model, double maxError, bool binary);

}  // namespace kicad::detail::gltf
