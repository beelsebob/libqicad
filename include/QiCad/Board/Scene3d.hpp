/// @file
/// qicad: a board's 3D model as triangles in memory (Board::scene3d()): the
/// parts of its STEP model and its footprints' 3D models, meshed and placed,
/// shaped as a glTF scene is (shared meshes, materials and placed instances),
/// with the facts about the board that its consumers need stated outright.
/// The glTF export (Board::gltfData()) writes this scene.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Nets.hpp"

namespace qicad::board {

    /// The frame everything in a Scene3d is in: millimetres, +z out of the
    /// board's front, x and y as the STEP export has them for
    /// `options.model.origin` (board x less the origin's, and the origin's y
    /// less board y, so that the frame is right-handed).
    struct SceneFrame {
        /// The chosen origin, in board coordinates: the scene's x = y = 0.
        Point2d origin;
        /// Heights of the stackup's outer planes in this frame, as the STEP
        /// export lays the stackup out (docs/STEP Export.md): z = 0 is the
        /// back face of the substrate, which runs between the inner faces
        /// of the outer copper foils; inner foils lie within it.
        double backCopperOuterZ = 0.0;   ///< back copper's outer face (the bottom of the board)
        double frontCopperOuterZ = 0.0;  ///< front copper's outer face
        /// Where footprints' models stand: their mounting plane, each copper
        /// side's outer face moved 0.05 mm outward (docs/STEP Export.md), as
        /// the model's offset adds to.
        double backMountZ = 0.0;
        double frontMountZ = 0.0;  ///< The height of the plane on which models on the front are mounted.
        /// frontCopperOuterZ − backCopperOuterZ.
        double boardThickness = 0.0;
    };

    /// An image a material maps onto its meshes (by their texture
    /// coordinates), as a file's bytes.
    struct SceneTexture {
        std::string mimeType;             ///< `image/png` or `image/jpeg`
        std::vector<std::uint8_t> bytes;  ///< The image file's bytes.
    };

    /// How some triangles look, as a metallic, rough surface (glTF's
    /// metallic-roughness model).
    struct SceneMaterial {
        /// As the glTF material is named: the physical material (else the
        /// part) for a board part; `#RRGGBB` (`unstyled` for a face with no
        /// colour), or with estimated materials `tin (#D2D1C7)`, for a model.
        std::string name;
        /// sRGB, as the library's Color4f has it: red, green and blue from 0
        /// to 255 and alpha from 0 to 1, straight (not premultiplied).  The
        /// material's own colour, also where `baseColourTexture` gives it
        /// point by point.  Alpha below 1 is blended.
        Color4f baseColour{255.0f, 255.0f, 255.0f, 1.0f};
        /// Each from 0 to 1; where `metallicRoughnessTexture` holds it
        /// (`metallicInTexture`, `roughnessInTexture`), the material's own
        /// value that the image strays about.
        double metallic = 0.0;
        double roughness = 0.5;  ///< How rough it is, from 0 to 1; see `metallic`.
        /// True where a model's body is not closed, so is seen from both sides.
        bool doubleSided = false;
        /// The physical material, where known: from the stylesheet for board
        /// parts, and estimated from the colour for models
        /// (MeshOptions::estimateMaterials: `tin`, `gold`, `moulding`...).
        std::optional<std::string> physicalMaterial;
        /// In g/cm³, where the stylesheet gives it.
        std::optional<double> density;

        /// Images (by place in Scene3d::textures), each as glTF takes it: the
        /// base colour (sRGB); roughness in green and metallic in blue; a
        /// normal map (+x across and +y up the image); and the specular
        /// colour (KHR_materials_specular).
        std::optional<std::uint32_t> baseColourTexture;
        /// The image of its roughness, in green, and of how metallic it is, in blue.
        std::optional<std::uint32_t> metallicRoughnessTexture;
        std::optional<std::uint32_t> normalTexture;    ///< Its normal map.
        std::optional<std::uint32_t> specularTexture;  ///< The image of its specular colour.
        bool roughnessInTexture = false;               ///< Whether the image gives its roughness.
        bool metallicInTexture = false;                ///< Whether the image gives how metallic it is.
    };

    /// One mesh, in its own frame (millimetres), shared by every instance
    /// that places it.
    struct SceneMesh {
        /// As the glTF mesh is named: the part's, or the model's body's.
        std::string name;
        std::vector<Point3f> positions;  ///< The corners of its triangles.
        /// One for each position, of unit length.
        std::vector<Vector3f> normals;
        /// One for each position where any of its materials maps images (in
        /// copies of the image, which repeats); empty otherwise.
        std::vector<Point2f> texcoords;
        /// Triangles, three corners each, counter-clockwise seen from outside.
        std::vector<std::uint32_t> indices;
        /// Runs of triangles sharing a material: triangles [first, first +
        /// count), that is `indices` [3 first, 3 (first + count)).
        struct Primitive {
            std::uint32_t firstTriangle = 0;  ///< The run's first triangle.
            std::uint32_t triangleCount = 0;  ///< How many triangles the run has.
            std::uint32_t material = 0;       ///< by place in Scene3d::materials
        };
        std::vector<Primitive> primitives;  ///< Its triangles, by material.
        /// Whether the triangles bound closed solids, so that inside is well
        /// defined: each edge, its corners taken by where they are (a point
        /// is repeated where its normals or texture coordinates differ),
        /// run as often one way as the other.  Found from the triangles, so
        /// false for a model's body with a face that could not be meshed;
        /// false too for one its file gives as an open shell.
        bool closed = false;
    };

    /// One mesh placed.
    struct MeshInstance {
        std::uint32_t mesh = 0;  ///< by place in Scene3d::meshes
        /// The mesh's frame to the scene's, columns first, in millimetres.
        Matrix4x4d transform = Matrix4x4d::identity();
        /// The STEP body's or product's name, as its glTF node is named.
        std::string name;
    };

    /// One of a footprint's 3D models, placed.
    struct ComponentModel {
        /// The footprint, which its reference cannot always tell apart (one
        /// may repeat, be empty or be `REF**`).
        ItemId footprint;
        std::string reference;  ///< The footprint's reference.
        /// The model's path as the footprint gives it.
        std::string modelPath;
        /// The file read: the path found, after variables are expanded and
        /// a VRML file's STEP stand-in substituted; `kicad-embed://<name>`
        /// for an embedded one.
        std::filesystem::path resolvedPath;
        /// The footprint's side (its layer), not a guess from the geometry.
        BoardSide side = BoardSide::Front;
        /// The model file's frame (its millimetres) to the scene's: its
        /// scale, rotation and offset, the standoff, the side, and the
        /// footprint's place.
        Matrix4x4d placement = Matrix4x4d::identity();
        /// The file's assembly flattened: each body of each product it
        /// places, the transform taking the body's mesh to the scene.
        std::vector<MeshInstance> parts;
    };

    /// A part of the board (dielectric, copper, finish, mask, silkscreen,
    /// solder...), as the options ask for them.
    struct BoardPart {
        /// As its STEP body is named.
        std::string name;
        /// The folders it lies in, joined by `/`: `PCB`, `PCB/Nets/<net>`,
        /// `PCB/Components/<reference>`.
        std::string folder;
        /// The net its copper is on, for a part in `PCB/Nets/<net>`.
        std::optional<NetName> net;
        /// Its physical material and density (g/cm³), where the stylesheet
        /// gives them.
        std::optional<std::string> physicalMaterial;
        std::optional<double> density;  ///< Its density, in g/cm³.
        /// Its meshes, in the scene's frame (one, at present, untransformed).
        std::vector<MeshInstance> meshes;
    };

    /// A board's 3D model as triangles (Board::scene3d()).
    struct Scene3d {
        /// The model's name: `options.model.name`, else `board`.
        std::string name;
        SceneFrame frame;                        ///< Where the scene's origin and mounting planes are.
        std::vector<SceneMesh> meshes;           ///< Every mesh, each once however often it is placed.
        std::vector<SceneMaterial> materials;    ///< Every material.
        std::vector<SceneTexture> textures;      ///< Every image the materials use.
        std::vector<ComponentModel> components;  ///< The footprints' models.
        std::vector<BoardPart> boardParts;       ///< The parts of the board itself.
    };

    /// A triangle in the scene's frame, and its material (by place in
    /// Scene3d::materials).
    struct PlacedTriangle {
        Point3f a;                   ///< Its first corner.
        Point3f b;                   ///< Its second corner.
        Point3f c;                   ///< Its third corner.
        std::uint32_t material = 0;  ///< Its material.
    };

    /// Each triangle of `component`, of `part`, or of the whole scene
    /// (board parts, then components), placed in the scene's frame.
    void forEachTriangle(const Scene3d& scene, const ComponentModel& component, const std::function<void(const PlacedTriangle&)>& visit);
    /// As above, for each triangle of `part`.
    void forEachTriangle(const Scene3d& scene, const BoardPart& part, const std::function<void(const PlacedTriangle&)>& visit);
    /// As above, for each triangle of the whole scene.
    void forEachTriangle(const Scene3d& scene, const std::function<void(const PlacedTriangle&)>& visit);

}  // namespace qicad::board
