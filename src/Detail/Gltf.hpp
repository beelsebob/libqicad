/// @file
/// Internal: a board's 3D model (Step.hpp's Model) as a glTF 2.0 asset (Khronos
/// Group, ISO/IEC 12113): each part and each component's bodies a mesh of
/// triangles within a given distance of their exact solids, with materials as
/// metallic, rough surfaces.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Detail/SolderJoints.hpp"
#include "Detail/Step.hpp"
#include "QiCad/Board/Scene3d.hpp"
#include "QiCad/Geometry/Matrix.hpp"

namespace qicad::detail::gltf {

    /// Solder paste to melt in place of the parts' prisms that are its paste
    /// (SolderJoints.hpp).
    struct Melting {
        std::vector<reflow::Deposit> deposits;
        reflow::Physics physics;
    };

    /// A deposit (by place in Melting::deposits) left as printed, and why; or
    /// melted, with something to tell of it.
    struct Unmelted {
        std::size_t deposit = 0;
        std::string problem;
        /// Melted after all, `problem` saying how (Melted::notice).
        bool melted = false;
    };

    /// Something in one of a model's components (by place in
    /// `Model::components`) that could not be meshed and is left out, as
    /// StepWarning::problem words it.
    struct ComponentProblem {
        std::size_t component = 0;
        std::string problem;
    };

    /// A node of the glTF file's tree: a folder, a part, a model's
    /// instance, or a product or body placed in its file's assembly.
    struct SceneNode {
        /// A node called `named`, with nothing in it.
        explicit SceneNode(std::string named) : name(std::move(named)) {}

        std::string name;
        /// Its frame in its parent's; none for the same.
        std::optional<Matrix4x4d> matrix;
        std::optional<std::uint32_t> mesh;
        std::vector<std::size_t> children;
        /// A part's physical material and density, its node's `extras`.
        std::optional<std::string> material;
        std::optional<double> density;
    };

    /// A model meshed (build()), as the scene a glTF file holds: the
    /// scene's meshes, materials and images, and the tree of nodes placing
    /// them, `nodes[0]` the model's (in millimetres, z up).  `scene`'s frame
    /// is left for the caller, which knows the board.
    struct Scene {
        board::Scene3d scene;
        std::vector<SceneNode> nodes;
        /// Each material's colour (sRGB) and alpha as exactly as it was
        /// given, for the file, which Color4f's floats would round.
        std::vector<std::array<double, 4>> colours;
    };

    /// `model` meshed, as write() describes, without writing the file.
    [[nodiscard]] Scene build(const step::Model& model, double maxError, bool estimateMaterials = false, std::vector<std::size_t>* uncut = nullptr,
                              std::vector<ComponentProblem>* problems = nullptr, const Melting* melting = nullptr,
                              std::vector<Unmelted>* unmelted = nullptr, std::vector<std::string>* textureProblems = nullptr,
                              const std::filesystem::path* imageCache = nullptr);

    /// Whether `mesh`'s triangles close up: each edge, its ends taken by
    /// where they are, run as often one way as the other.  build() marks a
    /// mesh closed where its source says so; this finds whether it is.
    [[nodiscard]] bool closes(const board::SceneMesh& mesh);

    /// `scene` as a glTF file (binary, or JSON with its buffer in it), its
    /// root node turning millimetres, z up, into glTF's metres, y up.  Its
    /// meshes are emptied as they are written.
    [[nodiscard]] std::vector<std::uint8_t> serialise(Scene&& scene, bool binary);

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
    /// suggests (ModelMaterials.hpp), named for it and the colour, with its
    /// surface's images (below) one copy reaching estimatedTextureSize; or
    /// sheet metal, where its colour is one that some closed body of its
    /// file is mostly of and sheetMetal() takes that body for sheet metal.
    ///
    /// With `melting`, each deposit's paste (solids of a part) is melted
    /// (reflow::melt()): in its place in its part's mesh, the molten
    /// solder's surface, with its normals, and the film beneath a
    /// termination as a prism.  The metal the solder wets is the
    /// components' faces whose colours suggest a metal (as
    /// `estimateMaterials` takes them), or all of a component's faces when
    /// none do, and their sheet metal (as above) either way.  A deposit
    /// that cannot be melted keeps its paste, and adds to `unmelted`.
    ///
    /// A part with `textures` has its images in the file, mapped onto it with
    /// coordinates each point has (TEXCOORD_0): one copy of each image
    /// reaches the textures' `size` each way, tiled, on a flat face as seen
    /// from above (x across, y up the image), on a side along its length as
    /// seen from outside and up its height; elsewhere (countersinks' cones,
    /// molten solder, models' faces) each triangle as seen along the axis
    /// its own face lies nearest, its points copied where triangles meeting
    /// there are seen along different axes.  An albedo or diffuse image is
    /// the base colour's (a JPEG as it is, a PNG made sRGB); roughness and
    /// metallic images make one image, roughness its green and metallic its
    /// blue, each image's first channel; a normal image is the normal
    /// texture, +y up the image, with a height image (millimetres) worked
    /// into it as the slopes it gives; a Blinn-Phong specular image is the
    /// specular colour of KHR_materials_specular.  The textures' `surface`
    /// makes the images they do not give: its roughness, strayed about the
    /// part's, the green of that one image where there is no roughness image,
    /// and its bumps' slopes the normal image where there is no normal or
    /// height image (SurfaceTextures.hpp; each made once, and kept for later
    /// exports, in this process and, where `imageCache` names a directory,
    /// there for later processes too).  A texture's factor is then 1.  An image that cannot be read
    /// keeps the part's single value for it and adds a message to
    /// `textureProblems`.
    [[nodiscard]] std::vector<std::uint8_t> write(const step::Model& model, double maxError, bool binary, bool estimateMaterials = false,
                                                  std::vector<std::size_t>* uncut = nullptr, std::vector<ComponentProblem>* problems = nullptr,
                                                  const Melting* melting = nullptr, std::vector<Unmelted>* unmelted = nullptr,
                                                  std::vector<std::string>* textureProblems = nullptr,
                                                  const std::filesystem::path* imageCache = nullptr);

    /// The image kept in `cache` for `key` by keepImage(), a PNG's bytes:
    /// none where there is none, or the one there was kept for another key
    /// or by a version of this library that made such images differently.
    [[nodiscard]] std::optional<std::string> cachedImage(const std::filesystem::path& cache, const std::string& key);

    /// Keep `png`, the image made for `key`, in `cache` (created if missing),
    /// for cachedImage() to find; false when it cannot be written.
    bool keepImage(const std::filesystem::path& cache, const std::string& key, const std::string& png);

}  // namespace qicad::detail::gltf
