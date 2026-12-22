/// @file
/// The drawings a document's format does not store but its items are drawn
/// with, such as a no-connect flag's cross, and the styles boards and
/// schematics are drawn in: a board's layers, a schematic's kinds of item, and
/// the things a drawing shows beyond the items, such as the background, the
/// grid and DRC markers.
#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Worksheet.hpp"

namespace qicad {

    /// How to draw one kind of thing.
    struct ItemStyle {
        /// Following the library's Color4f convention: red, green and blue
        /// from 0 to 255 and alpha from 0 to 1.
        Color4f color;
        /// In millimetres: an outline's stroke, or a text's strokes.
        double strokeWidth = 0.0;
        board::FillType fill = board::FillType::None;  ///< How it is filled.

        friend bool operator==(const ItemStyle&, const ItemStyle&) = default;
    };

    /// A board layer, by its ID, its canonical name, or else its display
    /// name in the board drawn (unless that is some layer's canonical name).
    using LayerSpecifier = std::variant<std::size_t, std::string>;

    /// Layers drawn together as one group.
    struct LayerStyle {
        /// Drawn in reverse, the last first, so the first is on top.
        std::vector<LayerSpecifier> layers;
        /// The index in `layers` of the group's primary layer, which
        /// annotates the group's drawing (its page's title, say) and does not
        /// change the order.
        std::size_t primaryLayer = 0;

        friend bool operator==(const LayerStyle&, const LayerStyle&) = default;
    };

    /// What to draw of a board, and how.
    struct DrawingSettings {
        /// Refill zones before drawing them, rather than drawing their fills
        /// as the file stores them.
        bool refillZones = false;
        /// The layer groups to draw, in order.
        std::vector<LayerStyle> layers;
        /// From board coordinates (millimetres) to drawing coordinates.
        geo::Matrix3x3d transform = geo::Matrix3x3d::identity();
        /// The name of the board variant to draw, or none for the board as it
        /// is without one.
        std::optional<std::string> variant;
        /// Clip silkscreen away where the solder mask is open.
        bool trimSilkscreenToSolderMask = false;
        /// Draw copper on a net in the net's colour from the environment's
        /// project: its own in `net_colors`, else its net class's
        /// `pcb_color`; a fully transparent colour counts as none.
        bool netColours = false;
        /// Draw the rats nest over each page that has a copper layer: a line for each
        /// connection a net still lacks, whatever layers its ends are on.  On by default.
        bool ratsNest = true;
        /// Draw each page on the board's paper (its `paper`, A4 landscape
        /// without one) at full size, board millimetres (after `transform`)
        /// as the paper's from its top-left corner, with the worksheet
        /// around it, rather than fitting the board to an A4 page without one.
        bool worksheet = false;

        friend bool operator==(const DrawingSettings&, const DrawingSettings&) = default;
    };

    /// The styles a board is drawn in, and the prototypes of what a board's
    /// format leaves to the program drawing it.
    struct BoardStyles {
        /// The marker over a footprint that is not to be placed (DNP), drawn
        /// in the `dnp` style, in units of the footprint's bounding box: the
        /// box's centre at the origin, and its width and height each spanning
        /// -0.5 to 0.5.  By default a cross corner to corner.
        std::vector<geo::BRep2d> dnpMarker;

        /// Each layer's style, by the layer's canonical name (`F.Cu`,
        /// `Edge.Cuts`, ...) or its display name in the board drawn
        /// (`F.Silkscreen`, say), which wins when both are given.  A
        /// display name that is also some layer's canonical name stands
        /// only for that layer.  An item's own stroke and fill, where the file
        /// gives them, win over its layer's.  By default every layer a board
        /// may have, unfilled with no stroke width.
        std::map<std::string, ItemStyle> layers;
        /// The style of a layer missing from `layers`.
        ItemStyle otherLayer;
        /// Styles that replace the front and back silkscreen layers' (`F.SilkS`
        /// and `B.SilkS`) for a footprint's reference designator and its value
        /// drawn there.  None by default: the layer's style applies.
        std::optional<ItemStyle> frontSilkscreenReference;
        std::optional<ItemStyle> backSilkscreenReference;  ///< As `frontSilkscreenReference`, on the back.
        std::optional<ItemStyle> frontSilkscreenValue;     ///< As `frontSilkscreenReference`, for the value.
        std::optional<ItemStyle> backSilkscreenValue;      ///< As `frontSilkscreenReference`, for the value on the back.

        /// The styles of the things a drawing of a board shows beyond its
        /// items.  By default the background, the board area (inside
        /// Edge.Cuts), courtyard overlaps, the locked-item box, holes and vias
        /// are solid; DRC markers (by severity, and those of excluded
        /// violations), the worksheet's lines, the page border and the grid
        /// are outlines; pad names and track net names are stroked text; the DNP
        /// marker and the rats nest are strokes.
        ItemStyle background;
        ItemStyle boardArea;         ///< What is inside Edge.Cuts.
        ItemStyle courtyardOverlap;  ///< Where courtyards overlap.
        ItemStyle drcError;          ///< The marker of an error design rule checking found.
        ItemStyle drcWarning;        ///< The marker of a warning design rule checking found.
        ItemStyle drcExclusion;      ///< The marker of a violation that is excluded.
        ItemStyle worksheetLines;    ///< The worksheet's lines.
        ItemStyle pageBorder;        ///< The border of the page.
        ItemStyle grid;              ///< The grid.
        ItemStyle gridAxes;          ///< The axes of the grid.
        ItemStyle lockedShadow;      ///< The box about an item that is locked.
        ItemStyle nonPlatedHole;     ///< A hole that is not plated.
        ItemStyle via;               ///< A via.
        ItemStyle padName;           ///< A pad's name, drawn on it.
        ItemStyle trackNetName;      ///< A track's net name, drawn on it.
        ItemStyle viaNetName;        ///< A via's net name, drawn on it.
        ItemStyle dnp;               ///< The marker `dnpMarker`.
        ItemStyle ratsNest;          ///< A line of the rats nest, between copper of a net not yet joined.
        /// Vacuum.  Not drawn yet: read, written and compared only.  By
        /// default the same as `background`.
        ItemStyle vacuum;

        /// What to draw, and how.  By default nothing refilled, trimmed,
        /// transformed or coloured by net, no variant, and no layer groups.
        DrawingSettings drawing;

        /// `layers[layer]`, or `otherLayer` when it has none.
        const ItemStyle& layerStyle(const std::string& layer) const;

        friend bool operator==(const BoardStyles&, const BoardStyles&) = default;
    };

    namespace schematic {
        /// *A behaviour of KiCad's schematic drawing that this library does not follow unless a
        /// stylesheet asks for it: each kept only so that a drawing can be made to match one of
        /// KiCad's own.
        enum class KiCadQuirk {
            /// `(hide yes)` in the effects of a label (local, global, hierarchical or directive)
            /// or sheet pin is ignored, so the whole item is drawn as if it were shown.  Without
            /// it such an item draws nothing at all: no text, flag, frame, stem, mark or field,
            /// and offers no PDF link or outline entry; it still connects.  KiCad's plots and
            /// PDFs draw these items in full (its editor hides a sheet pin's text only).
            VisibleHiddenLabels,
        };

        /// Every quirk, in the order of KiCadQuirk.
        [[nodiscard]] std::span<const KiCadQuirk> allKiCadQuirks() noexcept;
        /// Its name, as stylesheets and the tool take it: `visible-hidden-labels`.
        [[nodiscard]] std::string_view to_string(KiCadQuirk quirk) noexcept;
        /// The quirk that to_string() calls `name`, if any.
        [[nodiscard]] std::optional<KiCadQuirk> kicadQuirk(std::string_view name) noexcept;
    }  // namespace schematic

    /// What to draw of a schematic, and how.
    struct SchematicDrawingSettings {
        /// Draw the colours schematic items carry themselves (a stroke's,
        /// fill's, text's or junction's); otherwise every item is drawn in its
        /// kind's style.
        bool itemColours = true;
        /// The face text that names none of its own (or an empty one) is set
        /// in, looked for as Font::measureText() looks for a face; the
        /// library's default font when empty, or when no face of this name
        /// is found.  By default Lucida Grande, our choice.
        std::string font = "Lucida Grande";
        /// From schematic coordinates (millimetres) to drawing coordinates.
        geo::Matrix3x3d transform = geo::Matrix3x3d::identity();
        /// The name of the variant to draw, or none for the schematic as it
        /// is without one.
        std::optional<std::string> variant;
        /// Draw the worksheet on each page: the project's schematic drawing
        /// sheet (none for `empty.kicad_wks`), else the stylesheet's.
        bool worksheet = true;
        /// Draw hop-over bridges where wires and buses cross, sized by the
        /// project's `drawing.hop_over_size_choice` (none without a project
        /// or with choice 0).  On by default, as KiCad's interactive plotting
        /// does; a plot job's `show_hop_over` would turn it off.
        bool hopOvers = true;
        /// *KiCad's behaviours to reproduce (`kicad_quirks`, by name); none by default.
        std::set<schematic::KiCadQuirk> kicadQuirks;

        friend bool operator==(const SchematicDrawingSettings&, const SchematicDrawingSettings&) = default;
    };

    /// The styles a schematic (and a library symbol) is drawn in, by kind of
    /// item, and the prototypes of what a schematic's format leaves to the
    /// program drawing it.
    ///
    /// A style's `strokeWidth` is the width of the kind's strokes where the
    /// item gives none (or 0), and of text's strokes; its `fill` is unused,
    /// since a schematic item says itself whether it is filled.  Where an
    /// item stores a colour of its own (and `drawing.itemColours` is on) that
    /// colour wins; see colour().
    struct SchematicStyles {
        /// A no-connect flag, in millimetres about the flag's position before
        /// it is turned by the flag's angle, drawn in the `noConnect` style.
        /// By default a cross 1.2 mm across.
        std::vector<schematic::ShapeItem> noConnect;
        /// A sheet pin's shape by its LabelShape, in units of the pin's text
        /// height, in the frame of the pin text's placement: the pin's
        /// position at the origin and x along the text's angle.  By default
        /// each shape spans x from 0 to 1 and y from -0.5 to 0.5: an arrow
        /// pointing toward the origin for input, away from it for output, a
        /// point at each end for bidirectional and tri-state, and a square for
        /// passive.
        std::map<schematic::LabelShape, std::vector<schematic::ShapeItem>> sheetPins;

        /// @name The page
        /// @{

        ItemStyle background;      ///< What is behind everything.
        ItemStyle worksheetLines;  ///< The worksheet's lines.
        ItemStyle pageBorder;      ///< The border of the page.
        ItemStyle grid;            ///< The grid.
        /// @}

        /// @name Connections
        /// @{

        ItemStyle wire;      ///< A wire.
        ItemStyle bus;       ///< A bus.
        ItemStyle busEntry;  ///< A bus entry.
        ItemStyle junction;  ///< A junction.
        /// A junction touching a bus (the fallback when its net class gives no colour).
        ItemStyle busJunction;
        ItemStyle noConnectFlag;  ///< The mark `noConnect`.
        /// @}

        /// @name Text and labels
        /// @{

        ItemStyle text;               ///< Text that is no label.
        ItemStyle localLabel;         ///< A local label.
        ItemStyle globalLabel;        ///< A global label.
        ItemStyle hierarchicalLabel;  ///< A hierarchical label.
        ItemStyle directiveLabel;     ///< A directive label.
        /// @}

        /// @name Symbols
        /// @{

        ItemStyle bodyOutline;  ///< The outlines of a symbol's shapes.
        /// The fill of a symbol's shapes filled with the `background` type.
        ItemStyle bodyFill;
        ItemStyle pin;        ///< A symbol's pin.
        ItemStyle pinName;    ///< The name of a symbol's pin.
        ItemStyle pinNumber;  ///< The number of a symbol's pin.
        ItemStyle reference;  ///< A symbol's reference designator.
        ItemStyle value;      ///< A symbol's value.
        /// A symbol's other fields.
        ItemStyle field;
        /// Hidden fields and pins, when they are drawn at all.
        ItemStyle hiddenItem;
        /// @}

        /// @name Sheets
        /// @{

        ItemStyle sheetBorder;  ///< A sheet's outline.
        /// A sheet's fill where the sheet gives no colour of its own.
        ItemStyle sheetFill;
        ItemStyle sheetName;      ///< A sheet's name.
        ItemStyle sheetFileName;  ///< A sheet's file name.
        /// A sheet's other fields.
        ItemStyle sheetField;
        ItemStyle sheetPin;  ///< A pin of a sheet.
        /// @}

        /// @name Everything else
        /// @{

        /// Graphic lines, shapes and text boxes outside symbols.
        ItemStyle notes;
        ItemStyle ruleArea;  ///< A rule area.
        /// The marker over a symbol that is not to be placed (DNP).
        ItemStyle dnp;
        ItemStyle ercError;      ///< The marker of an error electrical rule checking found.
        ItemStyle ercWarning;    ///< The marker of a warning electrical rule checking found.
        ItemStyle ercExclusion;  ///< The marker of a violation that is excluded.
        /// Vacuum.  Not drawn yet: read, written and compared only.  By
        /// default the same as `background`.
        ItemStyle vacuum;

        /// What to draw, and how.  By default items' own colours, no
        /// transform and no variant.
        SchematicDrawingSettings drawing;

        /// The colour to draw an item of `kind` in: `own`, the colour the item
        /// stores, if it has one, it is not all zeros (red, green, blue and
        /// alpha 0, which the format means as unspecified) and
        /// `drawing.itemColours` is on; otherwise `kind`'s.  (A wire's or
        /// bus's net class comes between the two; that is the caller's to
        /// resolve, once connectivity has found the net class.)
        [[nodiscard]] Color4f colour(const std::optional<Color4f>& own, const ItemStyle& kind) const;

        friend bool operator==(const SchematicStyles&, const SchematicStyles&) = default;
        /// @}
    };

    /// An image a 3D material takes a colour or a value from.  Read from a
    /// stylesheet file, a relative path is taken from the file's directory
    /// (from the working directory when the stylesheet is parsed from text).
    struct TextureMap {
        std::filesystem::path file;  ///< The image's file.

        friend bool operator==(const TextureMap&, const TextureMap&) = default;
    };

    /// A colour, or an image of colours.  An image's colour space is the one
    /// its file declares, sRGB when it declares none.
    using ColourSource = std::variant<Color4f, TextureMap>;
    /// A number, or an image of numbers: its first channel, taken as linear.
    using ValueSource = std::variant<double, TextureMap>;

    /// A physically based appearance, metallic and rough.
    struct PbrAppearance {
        ColourSource albedo = Color4f(255, 255, 255, 1.0f);  ///< The surface's own colour.
        /// Three linear channels.
        std::optional<TextureMap> normal;
        /// In millimetres.
        ValueSource height = 0.0;
        /// From 0 (a mirror) to 1.
        ValueSource roughness = 0.5;
        /// From 0 (a dielectric) to 1 (a metal).
        ValueSource metallic = 0.0;

        friend bool operator==(const PbrAppearance&, const PbrAppearance&) = default;
    };

    /// A Blinn-Phong appearance.
    struct PhongAppearance {
        ColourSource ambient = Color4f(0, 0, 0, 1.0f);        ///< The colour it has in no light but what comes from everywhere.
        ColourSource diffuse = Color4f(255, 255, 255, 1.0f);  ///< The colour of the light it scatters.
        ColourSource specular = Color4f(0, 0, 0, 1.0f);       ///< The colour of its highlights.
        /// Three linear channels.
        std::optional<TextureMap> normal;
        double specularPower = 1.0;  ///< How tight its highlights are.

        friend bool operator==(const PhongAppearance&, const PhongAppearance&) = default;
    };

    /// Fine detail on a material's surface, which an export that maps images
    /// onto parts (glTF) makes itself where the material's own images give
    /// none: bumps (a normal map) where it has no normal map or height
    /// image, and roughness strayed either side of its own where its
    /// roughness is a number.  Each repeats every Material3d::textureSize, so
    /// that it tiles.  The patterns are this library's own.  STEP, which
    /// holds no images, does without it.
    struct SurfaceTexture {
        /// What the detail looks like.
        enum class Pattern {
            /// Random bumps about `featureSize` across, finer ones on them.
            Noise,
            /// Glass cloth: yarns `featureSize` apart each way, each going
            /// over and under those across it in turn.
            Weave,
        };
        Pattern pattern = Pattern::Noise;  ///< What the detail looks like.
        /// In millimetres, more than 0; rounded so that a power of two of
        /// them (2 to 64; 32 for a weave) span the texture's size.
        double featureSize = 0.05;
        /// In millimetres, at least 0: how high the bumps stand (the
        /// standard deviation of their heights).
        double bumpHeight = 0.001;
        /// From 0 to 1: how far the roughness strays from the material's
        /// (its standard deviation), held from 0 to 1.
        double roughnessVariation = 0.05;

        friend bool operator==(const SurfaceTexture&, const SurfaceTexture&) = default;
    };

    /// What one part of a board's 3D model is made of, and how it looks.
    struct Material3d {
        std::variant<PbrAppearance, PhongAppearance> appearance;  ///< How it looks.
        /// Whether the board's stackup colour for the part, where its stackup
        /// gives one, replaces the appearance's colour (PBR albedo, Phong
        /// diffuse).
        bool stackupColour = false;
        /// The physical material, by name ("Nan Ya NP-140F").
        std::optional<std::string> material;
        /// In g/cm³.
        std::optional<double> density;
        /// In millimetres, for the parts whose thickness the board does not
        /// give (mask, silkscreen, surface finish and solder); the stackup
        /// gives the others'.
        std::optional<double> thickness;
        /// In millimetres, more than 0: how far one copy of each of the
        /// appearance's images reaches each way, tiled across the part, where
        /// an export maps images onto it (glTF); none for defaultTextureSize.
        std::optional<double> textureSize;
        /// The detail an export mapping images adds to the part; none for a
        /// surface as smooth as its appearance's values say.
        std::optional<SurfaceTexture> surface;

        /// The size an image is mapped at when `textureSize` gives none.
        static constexpr double defaultTextureSize = 10.0;

        friend bool operator==(const Material3d&, const Material3d&) = default;
    };

    /// How a board's solder paste melts, where an export melts it
    /// (board::GltfOptions::meltSolder; docs/SolderReflow.md).  The defaults
    /// are this library's own choice, for SAC305 paste under flux: half its
    /// volume metal, all of it printed; molten, 0.45 N/m and 7.0 g/cm³; and
    /// meeting components' metal at 30°.
    struct SolderReflow {
        /// The share of the paste's volume that is metal, more than 0 and at
        /// most 1: what is left when its flux has gone.
        double metalFraction = 0.51;
        /// The share of the stencil's aperture the printing leaves on the
        /// board (0 to 1).
        double transfer = 1.0;
        /// The molten solder's surface tension (N/m, more than 0) and
        /// density (g/cm³; 0 for none, the solder then shaped by its surface
        /// alone).
        double surfaceTension = 0.45;
        double liquidDensity = 7.0;  ///< The molten solder's density, as above.
        /// The angle the molten solder meets components' metal at (degrees,
        /// 0 to 89).  It wets the board's exposed metal to its edges.
        double contactAngle = 30.0;

        friend bool operator==(const SolderReflow&, const SolderReflow&) = default;
    };

    /// The materials of a board's 3D model (Board::exportStep()), by part.
    /// The defaults are this library's own choice, PBR appearances all: an
    /// FR-4 core (`substrate`) and prepreg, 1.85 g/cm³; copper, 8.96 g/cm³;
    /// epoxy via fill, 1.5 g/cm³; green solder mask, 1.5 g/cm³, as thick as
    /// the stackup says, else 0.02 mm (no `thickness` of its own by default);
    /// gold surface finish 0.005 mm thick, named by the stackup's
    /// `copper_finish`, for a finish whose layers the export does not know
    /// (Board::stepData() says which it does), and for every finish once
    /// changed from this default; SAC305 solder 0.12 mm thick (the stencil),
    /// 7.38 g/cm³, printed as the paste layer's openings are; and white
    /// silkscreen 0.015 mm thick, 1.5 g/cm³.  The dielectrics, masks and
    /// silkscreen take the stackup's colours where it gives them.  Each has a
    /// subtle SurfaceTexture, the surfaces kept near their polish: the
    /// dielectrics their glass cloth's weave, 0.5 mm apart (8 mm textures,
    /// 3 µm high, roughness ±0.05); copper a fine grain (0.03 mm in 0.96 mm,
    /// 0.3 µm, ±0.04); via fill (0.05 mm in 1.6 mm, 0.5 µm, ±0.05); the
    /// masks a gentle orange peel (0.25 mm in 8 mm, 1.5 µm, ±0.03); the
    /// finish (0.02 mm in 0.64 mm, 0.2 µm, ±0.03); solder (0.1 mm in 3.2 mm,
    /// 1 µm, ±0.04); and silkscreen a matte grain (0.04 mm in 1.28 mm, 1 µm,
    /// ±0.06).
    struct BoardMaterials {
        Material3d substrate;  ///< The FR-4 core.
        Material3d copper;     ///< The copper.
        Material3d prepreg;    ///< The prepreg between the cores.
        Material3d viaFill;    ///< What fills the vias that are filled.
        Material3d maskFront;  ///< The solder mask on the front.
        Material3d maskBack;   ///< The solder mask on the back.
        /// Exposed copper's finish: HASL, ENIG and the like.
        Material3d copperSurface;
        /// The solder paste, as thick as the stencil that prints it.
        Material3d solder;
        Material3d silkscreen;  ///< The silkscreen, front and back.
        /// How far the stencil's apertures reach past the paste layer's
        /// openings, in millimetres (negative: short of them): the paste the
        /// 3D model prints, not the layer the board's plots draw.  A positive
        /// margin prints paste onto the mask round each pad, which melting
        /// pulls back onto the pad (GltfOptions::meltSolder), as an overprint
        /// gives a joint more solder.  Openings it brings together print as
        /// one.  None by default: the paste layer's openings already follow
        /// the board's, footprints' and pads' paste margins, which are where
        /// a board says how its stencil prints, and one margin for every pad
        /// would give a small pad far more solder, for its size, than a large
        /// one.
        double pasteMargin = 0.0;
        /// How the solder paste melts.
        SolderReflow reflow;

        /// The defaults described above.
        BoardMaterials();

        friend bool operator==(const BoardMaterials&, const BoardMaterials&) = default;
    };

    /// Prototype graphics for items whose shape the file leaves to the
    /// program drawing it, and the styles to draw boards and schematics in.
    /// Each prototype is drawn in the item's own frame, as the item's member
    /// docs describe, and then placed with the item.
    ///
    /// The defaults are this library's own choice (the file formats do not
    /// describe these drawings or a palette): light colours on a dark
    /// background for boards, and dark ink on pale paper for schematics.
    /// Replace them to match another program.
    struct Stylesheet {
        /// The worksheet drawn around a document that names none of its own,
        /// in its document's `worksheetLines` style.  By default the format's
        /// built-in standard worksheet: a framed border with a coordinate band
        /// and the standard title block.
        worksheet::Content worksheet;

        BoardStyles pcb;            ///< What a board is drawn with.
        SchematicStyles schematic;  ///< What a schematic is drawn with.
        /// The materials of a board's 3D model.
        BoardMaterials materials;

        /// The defaults described above.
        Stylesheet();

        /// @name Reading and writing
        ///
        /// A stylesheet file is JSON written for people to edit (this
        /// library's own format; KiCad has none).  It holds only what differs
        /// from the defaults: reading starts from Stylesheet() and applies each
        /// member given, so an empty object `{}` is the default stylesheet.
        /// C++ comments, of a line or a block, are allowed.  A member the format does
        /// not know (a misspelling, say) or a value of the wrong kind fails
        /// strict reading and is skipped with a diagnostic by lenient reading.
        /// Writing produces the members that differ from the defaults, in the
        /// order below.  Lengths are millimetres.
        ///
        ///   {
        ///     "version": 2,
        ///     "worksheet": { "file": "frame.kicad_wks" },
        ///     "pcb": {
        ///       "layers": { "F.Cu": "#e6463c", "F.Mask": { "color": "rgba(170, 60, 170, 0.4)" }, "User.9": null },
        ///       "other_layer": "#a0a0a0",
        ///       "styles": { "background": "#14161c", "drc_error": { "stroke_width": 0.3 }, ... },
        ///       "silkscreen": { "front_reference": "#ffff00", "back_value": null },
        ///       "drawing": {
        ///         "refill_zones": true,
        ///         "layer_groups": [ { "layers": ["F.Cu", "F.Mask", 31], "primary": "F.Cu" } ],
        ///         "transform": [[1, 0, 0], [0, 1, 0], [0, 0, 1]],
        ///         "variant": "Lite",
        ///         "trim_silkscreen_to_solder_mask": true,
        ///         "net_colours": true,
        ///         "rats_nest": false,
        ///         "worksheet": true
        ///       },
        ///       "prototypes": { "dnp_marker": [ { "paths": [[[-0.5, -0.5], [0.5, 0.5]]] } ] }
        ///     },
        ///     "schematic": {
        ///       "styles": { "background": "#ffffff", "wire": { "color": "#008000", "stroke_width": 0.2 }, ... },
        ///       "drawing": { "item_colours": false, "transform": [...], "variant": "Lite", "hop_overs": false, "worksheet": false },
        ///       "prototypes": {
        ///         "no_connect": [ { "paths": [[[-0.6, -0.6], [0.6, 0.6]]], "stroke_width": 0.15 } ],
        ///         "sheet_pins": { "input": [ ... ], ... }
        ///       }
        ///     }
        ///   }
        ///
        ///  * `version`: the format's version, 2; any other is refused.
        ///    (Version 1 kept the board's members at the top level.)
        ///  * A colour is `"#RRGGBB"`, `"#RRGGBBAA"` or `"rgba(R, G, B, A)"`
        ///    (`"rgb(R, G, B)"`), red, green and blue 0 to 255 and A 0 to 1.
        ///  * A style is a colour, which changes only the colour, or an object
        ///    of any of `color`, `stroke_width` and, for a board's styles only,
        ///    `fill` (`"solid"`, `"none"`, `"hatch"`, `"reverse_hatch"` or
        ///    `"cross_hatch"`), which change only those.  Either applies on top
        ///    of the style it replaces: the default's, or for a silkscreen
        ///    override the silkscreen layer's.
        ///  * `worksheet`: `{"file": PATH}`, a `.kicad_wks` file (relative to
        ///    the stylesheet's directory when read from a file, else to the
        ///    working directory), or `{"kicad_wks": TEXT}`, the worksheet
        ///    itself; writing gives the latter.
        ///  * `pcb.layers`: styles by canonical (or display) layer name; null
        ///    removes a layer's, so it is drawn in `other_layer`.
        ///  * `pcb.styles`: `background`, `board_area`, `courtyard_overlap`,
        ///    `drc_error`, `drc_warning`, `drc_exclusion`, `worksheet_lines`,
        ///    `page_border`, `grid`, `grid_axes`, `locked_shadow`,
        ///    `non_plated_hole`, `via`, `pad_name`, `track_net_name`,
        ///    `via_net_name`, `dnp`, `rats_nest` and `vacuum`.
        ///  * `pcb.silkscreen`: `front_reference`, `back_reference`,
        ///    `front_value` and `back_value`; null for none.
        ///  * `pcb.drawing`, `schematic.drawing`: the drawing settings, each
        ///    member on its own.  A layer is a canonical name, display name or
        ///    layer ID; `primary` is one of the group's `layers` as written
        ///    there (the first by default).  `transform` is three rows of three
        ///    numbers.  `variant` null is none.
        ///  * `schematic.styles`: `background`, `worksheet_lines`,
        ///    `page_border`, `grid`, `wire`, `bus`, `bus_entry`, `junction`,
        ///    `bus_junction`, `no_connect`, `text`, `local_label`, `global_label`,
        ///    `hierarchical_label`, `directive_label`, `body_outline`,
        ///    `body_fill`, `pin`, `pin_name`, `pin_number`, `reference`,
        ///    `value`, `field`, `hidden_item`, `sheet_border`, `sheet_fill`,
        ///    `sheet_name`, `sheet_file_name`, `sheet_field`, `sheet_pin`,
        ///    `notes`, `rule_area`, `dnp`, `erc_error`, `erc_warning`,
        ///    `erc_exclusion` and `vacuum`.
        ///  * `prototypes`: each replaces the whole prototype.  A shape is an
        ///    object of `paths` and, for `no_connect` and `sheet_pins`,
        ///    `stroke_width` and `fill` (`"none"`, `"outline"`,
        ///    `"background"`, `"color"`, `"hatch"`, `"reverse_hatch"` or
        ///    `"cross_hatch"`).  A path is a list beginning with a point
        ///    `[x, y]`, then each a point (a line to it) or
        ///    `{"arc": [[mid x, mid y], [end x, end y]]}` (an arc through the
        ///    first point to the second); a path ending where it began is
        ///    closed.  `sheet_pins` is keyed by `input`, `output`,
        ///    `bidirectional`, `tri_state`, `passive`, `dot`, `round`,
        ///    `diamond` and `rectangle`, null removing a shape's.  Writing
        ///    refuses a prototype with any other kind of shape or edge.
        ///  * `3d`: the materials of a board's 3D model, by part:
        ///    `substrate`, `copper`, `prepreg`, `via_fill`, `mask_front`,
        ///    `mask_back`, `copper_surface`, `solder` and `silkscreen`, e.g.
        ///
        ///      "3d": {
        ///        "substrate": { "albedo": "#aabbccdd", "normal": "normal.png", "roughness": "rough.png",
        ///                       "material": "Nan Ya NP-140F", "density": 1.85 },
        ///        "copper": { "albedo": "copper.jpg", "height": 0.0, "roughness": 0.1, "metallic": 1.0 },
        ///        "prepreg": { "ambient": "#111111", "diffuse": "texture.jpg", "specular": "texture.jpg",
        ///                     "normal": "normal.jpg", "specularPower": 1.3 },
        ///        "mask_front": { "thickness": 0.03,
        ///                        "surface": { "pattern": "noise", "feature_size": 0.25, "bump_height": 0.0015,
        ///                                     "roughness_variation": 0.03 } },
        ///        "solder": { "surface": null }
        ///      }
        ///
        ///    A material is PBR (`albedo`, `normal`, `height`, `roughness`
        ///    and `metallic`, also read as `metalic`) or Blinn-Phong
        ///    (`ambient`, `diffuse`, `specular`, `normal` and
        ///    `specularPower`), never both; either with `material` (a name),
        ///    `density` (g/cm³), `stackup_colour`, `texture_size` (mm, more
        ///    than 0: how far one copy of each of its images reaches each way,
        ///    where an export maps them), `surface` (SurfaceTexture: `pattern`
        ///    "noise" or "weave", `feature_size` and `bump_height` in mm,
        ///    `roughness_variation`, each member on top of the material's
        ///    own surface; null for none) and, but for `substrate`, `prepreg`,
        ///    `copper` and `via_fill`, `thickness` (mm).  Members
        ///    of the material's own kind apply on top of its default; one of
        ///    the other kind starts from that kind's defaults (white albedo,
        ///    0 height and metallic, 0.5 roughness; black ambient and
        ///    specular, white diffuse, power 1).  A colour member is a colour
        ///    or an image file's name, a number member a number or an image
        ///    file's name, `normal` an image file's name.  Giving `albedo` or
        ///    `diffuse` without `stackup_colour` turns the stackup's colour
        ///    off.
        ///
        ///    `3d.paste_margin` is how far the stencil's apertures reach past
        ///    the paste layer's openings, in millimetres (-1 to 1):
        ///
        ///      "paste_margin": 0.05
        ///
        ///    `3d.reflow` says how the solder paste melts (SolderReflow):
        ///
        ///      "reflow": { "metal_fraction": 0.51, "transfer": 1.0, "surface_tension": 0.45,
        ///                  "liquid_density": 7.0, "contact_angle": 30 }
        ///
        ///    Each member on its own; `contact_angle` in degrees.
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<Stylesheet> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Stylesheet>> parse(std::string_view text, const ReadOptions& options);
        /// Read the file at `path`, strictly.
        [[nodiscard]] static Result<Stylesheet> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Stylesheet>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The file's text; only `options.indent` applies.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;
        /// Write serialize() atomically to `path`.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        friend bool operator==(const Stylesheet&, const Stylesheet&) = default;
        /// @}
    };

}  // namespace qicad
