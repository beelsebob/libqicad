/// @file
/// Internal: ISO 10303-21 (STEP) files of the AP242 schema (ISO 10303-242):
/// an assembly of parts, each a set of solids extruded from regions of the
/// plane, kept exact, with their appearance (ISO 10303-46) and material; and
/// of components, other STEP files' products copied in and placed.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Detail/StepSource.hpp"
#include "Detail/SurfaceTextures.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Matrix.hpp"

namespace qicad::detail::step {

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

    /// How a part looks as a physically based, metallic and rough surface,
    /// for formats that hold one (glTF): its colour, in sRGB from 0 to 1,
    /// how opaque, how rough and how metallic, each from 0 to 1.
    struct Pbr {
        Rgb albedo;
        double alpha = 1.0;
        double roughness = 0.5;
        double metallic = 0.0;
    };

    /// The images a part's look takes its values from, for formats that map
    /// them onto it (glTF; STEP takes each one's mean, in Pbr and
    /// Appearance), each one copy of it reaching `size` millimetres each way;
    /// and the fine detail such a format makes where they give none.
    struct Textures {
        double size = 10.0;
        /// Colours and alpha: a PBR albedo or a Blinn-Phong diffuse colour.
        std::optional<std::filesystem::path> albedo;
        /// Each the image's first channel.
        std::optional<std::filesystem::path> roughness;
        std::optional<std::filesystem::path> metallic;
        /// Three linear channels: x and y across the surface, z out of it.
        std::optional<std::filesystem::path> normal;
        /// The image's first channel, in millimetres.
        std::optional<std::filesystem::path> height;
        /// A Blinn-Phong specular colour.
        std::optional<std::filesystem::path> specular;
        /// Bumps made where there is no normal or height image, and
        /// roughness strayed from Pbr::roughness where there is no roughness
        /// image, each repeating every `size` (SurfaceTexture).  STEP does
        /// without it.
        std::optional<Surface> surface;
    };

    /// One part of the assembly: each of its solids a body, a product of its
    /// own named for the part.
    struct Part {
        std::string name;
        std::vector<Prism> solids;
        Appearance appearance;
        /// The same, as the material gives it, where one does.
        std::optional<Pbr> pbr;
        /// The images `pbr`'s values come from, where the material gives any.
        std::optional<Textures> textures;
        /// The physical material's name.
        std::optional<std::string> material;
        /// In g/cm³.
        std::optional<double> density;
        /// Whether `solids` are united: each connected piece of their union
        /// written as one solid (see StepFusion.hpp), not each on its own.
        bool fused = false;
        /// The folders (sub-assemblies) it lies in, outermost first; none
        /// for the file's root.
        std::vector<std::string> folder;
        /// Whether its solids, when more than one, are named `name 1`,
        /// `name 2`… (else each is `name`).
        bool numbered = false;
    };

    /// A placement of a component in the assembly.
    struct Instance {
        /// The occurrence's name.
        std::string name;
        /// Its reference designator.
        std::string designator;
        /// Where the component goes: a rotation and a translation, in
        /// millimetres.
        Matrix4x4d placement = Matrix4x4d::identity();
        /// The folders it lies in, as Part::folder.
        std::vector<std::string> folder;
        /// For warnings about it: where its footprint is, in board
        /// coordinates, and the model's path as the footprint gives it.
        Point2d position;
        std::string model;
        /// The footprint it is of, and whether that is on the back.
        ItemId footprint;
        bool back = false;
        /// The file read for it (Located::name() for an embedded one).
        std::filesystem::path resolved;
    };

    /// Another STEP file's products, copied into the file once, with their
    /// units and styles, and placed as many times as `instances` says.
    struct Component {
        std::shared_ptr<const Source> source;
        /// A uniform scale, greater than 0: the copy's length units are
        /// made this many times larger.  Each of the source's length units
        /// must be one Source::Context knows in millimetres unless it is 1.
        double scale = 1.0;
        std::vector<Instance> instances;
    };

    /// A cone round a vertical axis through `centre`: the points at distance r
    /// from the axis at height `apex + gradient · r`.  `reference` is a radius
    /// it has where the file places it.
    struct Cone {
        Point2d centre;
        double apex = 0.0;
        double gradient = 1.0;
        double reference = 1.0;
    };

    /// A countersink's cone, cut from every part's solids after they are
    /// united (StepCuts.hpp): `radius` round `centre` at height `face`,
    /// narrowing by `slope` for each unit of height it runs into the board
    /// (down from the front, up from the back), and stopping at height `deep`,
    /// flat there unless it has come to a point.  What lies beyond `face`
    /// is left to the parts' own prisms, as a cylinder.
    struct Countersink {
        Point2d centre;
        double face = 0.0;
        double radius = 0.0;
        double slope = 1.0;
        double deep = 0.0;
        bool front = true;
    };

    /// A file: an assembly named `name` of `parts` (those with no solids left
    /// out) and `components`, each in its folder, in millimetres.
    struct Model {
        std::string name;
        /// The FILE_NAME header's name and time stamp (ISO 8601).
        std::string fileName;
        std::string timeStamp;
        std::vector<Part> parts;
        std::vector<Component> components;
        /// Cut from every part's solids.
        std::vector<Countersink> countersinks;
    };

    /// The file's text.  With `uncut`, the countersinks (by place in
    /// `model.countersinks`) left uncut in some solid, whose shape this library
    /// cannot cut (StepCuts.hpp).
    [[nodiscard]] std::string write(const Model& model, std::vector<std::size_t>* uncut = nullptr);

    /// `value` as an ISO 10303-21 real.  It is the shortest decimal that reads
    /// back as it, always with a decimal point (`1.`, `0.5`, `1.E-07`).
    [[nodiscard]] std::string real(double value);

    /// `text` (UTF-8) as an ISO 10303-21 string.  It is quoted, `'` and `\`
    /// doubled, and anything beyond printable ASCII is `\X2\`-encoded UTF-16.
    [[nodiscard]] std::string string(std::string_view text);

}  // namespace qicad::detail::step
