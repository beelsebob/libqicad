/// @file
/// qicad: the options of a board's manufacturing exports, Gerber plots
/// (Board::exportGerbers, exportGerber), drill files (Board::exportDrill) and
/// STEP models (Board::exportStep).
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad {
    class CustomRules;
}  // namespace qicad

namespace qicad::board {

    /// What a Gerber export does: the settings of a `pcb_export_gerbers`
    /// job, their defaults a fresh job's (see docs/Gerber Export.md).
    struct GerberOptions {
        /// The base layers plotted, by canonical name, display name or the
        /// groups `*`, `*.Cu`, `*In.Cu`, `F&B.Cu`, `*.Adhes`, `*.Paste`,
        /// `*.Mask`, `*.SilkS`, `*.Fab`, `*.CrtYd` (and the aliases
        /// `*.Adhesive`, `*.Silkscreen`, `*.Courtyard`).  For exportGerbers()
        /// none means every layer of the board.
        std::vector<std::string> layers{};
        /// Layers added to every file after its base layer
        /// (`layers_to_include_on_all_layers`); exportGerber() ignores them.
        std::vector<std::string> commonLayers{};
        /// The base name of the files, the board file's name without its
        /// extension.  Required.
        std::string baseName{};

        /// `use_protel_file_extension`: `.gtl` and the like for `.gbr`.
        bool protelExtensions = true;
        /// `use_x2_format`: attributes as X2 commands, else as comments.
        bool x2 = true;
        /// `include_netlist_attributes`: aperture functions and the net, pin
        /// and component of each object.
        bool netlistAttributes = true;
        /// `disable_aperture_macros`.  No aperture macro is ever written, so
        /// this changes nothing.
        bool disableApertureMacros = false;
        /// `create_gerber_job_file`: also write `BASENAME-job.gbrjob`
        /// (exportGerbers() only).
        bool createJobFile = true;
        /// `precision`: decimals of a millimetre, 5 or 6.
        int precision = 5;
        /// `subtract_solder_mask_from_silk`.
        bool subtractMaskFromSilk = false;
        /// `use_drill_origin`: coordinates from the auxiliary origin.
        bool useAuxOrigin = false;
        /// `plot_ref_des`, `plot_footprint_values`.
        bool plotReferences = true;
        bool plotValues = true;  ///< `plot_footprint_values`.
        /// `sketch_pads_on_fab_layers`.
        bool sketchPadsOnFab = false;
        /// `plot_pad_numbers`.  Not drawn yet.
        bool plotPadNumbers = false;
        /// `hide_dnp_footprints_on_fab_layers`,
        /// `sketch_dnp_footprints_on_fab_layers` (not drawn yet: DNP
        /// artwork is plotted as it is) and
        /// `crossout_dnp_footprints_on_fab_layers`.
        bool hideDnpOnFab = false;
        bool sketchDnpOnFab = true;    ///< `sketch_dnp_footprints_on_fab_layers`; not drawn yet.
        bool crossoutDnpOnFab = true;  ///< `crossout_dnp_footprints_on_fab_layers`.
        /// `check_zones`: refill the zones, on a copy, before plotting.
        bool checkZones = false;
        /// `variant`.
        std::optional<std::string> variant{};
        /// The time written as each file's creation date; none for now.
        std::optional<std::chrono::system_clock::time_point> creationDate{};
        /// Custom rules, or null for none, in place of those the export is
        /// given (its argument, or the ProjectContext's); unset for those.
        /// Their `solder_mask_expansion`, `solder_paste_abs_margin` and
        /// `solder_paste_rel_margin` rules set the openings, and `checkZones`
        /// refills under them.  They must outlive the call.
        std::optional<const CustomRules*> rules{};
    };

    /// What a drill export does: the settings of a `pcb_export_drill` job,
    /// their defaults a fresh job's (see docs/Drill Export.md).
    struct DrillOptions {
        /// The format of the files.
        enum class Format {
            Excellon,  ///< Excellon drill files.
            Gerber     ///< Gerber X2 drill files.
        };
        /// Where coordinates are measured from.
        enum class Origin {
            Absolute,  ///< From the board file's own origin.
            Plot       ///< From the drill/place origin.
        };
        /// The unit of an Excellon file.
        enum class Units {
            Millimetres,  ///< Millimetres.
            Inches        ///< Inches.
        };
        /// How an Excellon file writes its coordinates (see excellon::ZeroFormat).
        enum class ZeroFormat {
            Decimal,           ///< With a decimal point.
            SuppressLeading,   ///< As integers, with no leading zeros.
            SuppressTrailing,  ///< As integers, with no trailing zeros.
            Keep               ///< As integers, with every zero.
        };
        /// How an Excellon file cuts a slot (see excellon::SlotMode).
        enum class OvalFormat {
            Alternate,  ///< By the canned slot, G85.
            Route       ///< By routing.
        };

        /// The base name of the files, the board file's name without its
        /// extension.  Required.
        std::string baseName{};
        Format format = Format::Excellon;  ///< The format of the files.
        Origin origin = Origin::Absolute;  ///< Where their coordinates are measured from.
        /// Excellon only, as are the rest down to `ovalFormat`.
        Units units = Units::Inches;
        ZeroFormat zeros = ZeroFormat::Decimal;  ///< How coordinates are written.
        bool mirrorY = false;                    ///< Whether y is mirrored.
        bool minimalHeader = false;              ///< Whether the header is cut down to what a drill needs.
        /// `excellon.combine_pth_npth`.
        bool combinePlatedAndNonPlated = true;
        OvalFormat ovalFormat = OvalFormat::Alternate;  ///< How slots are cut.
        /// Gerber only: decimals of a millimetre, 5 or 6.
        int gerberPrecision = 6;
        /// `generate_report`: also write the drill report.
        bool generateReport = false;
        /// `report_filename`: where; none for `BASENAME-drill.rpt` in the
        /// output directory.
        std::optional<std::string> reportFilename{};
        /// The time written as each file's creation date; none for now.
        std::optional<std::chrono::system_clock::time_point> creationDate{};
    };

    /// A footprint's 3D model that a STEP export (Board::stepData()) left out,
    /// and why: one for each footprint whose model fails.  Or a footprint
    /// with no model to place: then no model, and the problem `the footprint
    /// <library:name> has no 3D model`.  Or a countersink
    /// the export left uncut in some solid (Detail/StepCuts.hpp says which it
    /// cannot cut): then no model, the countersink's centre, and its pad's
    /// footprint's reference (none for a via's).
    struct StepWarning {
        /// The footprint's reference (empty when it has none, or for a via).
        std::string reference;
        /// Where the footprint (or countersink) is, in board coordinates.
        Point2d position;
        /// The model's path as the footprint gives it; empty for a countersink
        /// or a footprint with no model.
        std::string model;
        /// Why it was left out: `was not found`, `is an IGES file, ...`; for a
        /// countersink, the whole of it: `the front countersink of pad 1 at
        /// (x, y) is left uncut ...`.
        std::string problem;

        /// `<reference>: the 3D model <model> <problem>` (`a footprint` for
        /// one with no reference); for a countersink, `<reference>: <problem>`,
        /// or the problem alone with no reference.
        [[nodiscard]] std::string message() const {
            if (model.empty()) {
                return reference.empty() ? problem : reference + ": " + problem;
            }
            return (reference.empty() ? std::string("a footprint") : reference) + ": the 3D model " + model + " " + problem;
        }

        friend bool operator==(const StepWarning&, const StepWarning&) = default;
    };

    /// What a STEP export does: the settings of a `pcb_export_3d` job with
    /// `format` `step` (see docs/STEP Export.md), their defaults a fresh
    /// job's, and this library's own beyond them.
    struct StepOptions {
        /// Where the model's origin is: the setup's auxiliary (drill/place)
        /// origin, else its grid origin, else `userOrigin`.
        enum class Origin {
            User,       ///< At `userOrigin`.
            Auxiliary,  ///< At the drill/place origin.
            Grid,       ///< At the grid origin.
        };

        /// `export_board_body`: the dielectrics.
        bool boardBody = true;
        /// `export_tracks`: tracks, routed arcs, via lands and barrels, and
        /// copper graphics and text.
        bool tracks = false;
        /// `export_pads`: pad lands and plated pad barrels.
        bool pads = false;
        /// `export_zones`: zones' stored fills.
        bool zones = false;
        /// `export_inner_copper`: make inner copper layers eligible.
        bool innerCopper = false;
        /// `export_silkscreen`: both sides' silkscreen.
        bool silkscreen = false;
        /// `export_soldermask`: both sides' solder mask.
        bool solderMask = false;
        /// `net_filter`: copper on a net any of these wildcard patterns
        /// (`*` and `?`, case-sensitive, the whole name) matches; none for
        /// all copper.
        std::vector<std::string> netFilter{};
        /// `cut_vias_in_body`: drill vias through the dielectrics, and model
        /// their plating and fill.
        bool cutViasInBody = false;
        /// `fill_all_vias`: treat every via as filled; and, this library's
        /// addition, every via in a pad (thermal vias in an exposed pad:
        /// a plated through-hole pad numbered as one of its footprint's
        /// surface-mount pads is), filled and plated over, the paste and its
        /// solder running on over it.  Open, a via in a pad draws the molten
        /// solder down its barrel (docs/SolderReflow.md §10).
        bool fillAllVias = false;
        /// `extra_pad_thickness`: outer pad copper 0.005 mm thicker outward.
        bool extraPadThickness = true;
        /// `fuse_shapes`: each part's touching bodies united, every connected
        /// piece of copper (foils, pads and barrels, across layers) one solid
        /// in one `Copper` part.  On by default, unlike KiCad's, which unites
        /// copper by net and leaves it off.
        bool fuseShapes = true;
        Origin origin = Origin::User;  ///< Where the model's origin is.
        /// `user_origin`, in board millimetres.
        Point2d userOrigin{};
        /// `variant`.
        std::optional<std::string> variant{};
        /// Gzip the file (`stpz`).
        bool compressed = false;
        /// `export_components`: footprints' 3D models.
        bool components = true;
        /// `board_only`: no footprint models, whatever `components` says.
        bool boardOnly = false;
        /// `include_unspecified`: the models of footprints with neither the
        /// `smd` nor the `through_hole` attribute.
        bool includeUnspecified = true;
        /// `include_dnp`: the models of footprints not populated (`dnp`, as
        /// `variant` overrides it).
        bool includeDnp = true;
        /// `subst_models`: in place of a VRML model, the STEP model beside it
        /// with its basename (`kicad-cli` leaves this off unless asked).
        bool substituteModels = true;
        /// `component_filter`: the models of footprints whose stored
        /// Reference any of these wildcard patterns (`*` and `?`,
        /// case-sensitive, the whole text) matches; none for every footprint.
        std::vector<std::string> componentFilter{};

        // Beyond KiCad's.
        /// Exposed outer copper's surface finish.
        bool copperFinish = false;
        /// Solder on the paste layers' openings.
        bool solder = false;
        /// Solder on plated through-hole pads, on the side of the board
        /// opposite their component, where a wave or hand-soldered joint
        /// forms: on the plated through-hole pads of a footprint whose models
        /// these options select.  All of them if the footprint has the
        /// `through_hole` attribute.  If it has the `smd` attribute (as some
        /// libraries give connectors whose pins pass through the board), each
        /// that shares its number with none of its surface-mount pads: the
        /// rest are vias in those pads, as thermal vias are.  None if it has
        /// neither (a mounting hole, say).  Here it is a washer on the pad's
        /// exposed metal on that side, as thick as the stencil (the
        /// stylesheet's `3d.solder`), which marks where the joint is but not
        /// how much solder it holds: that depends on the pin standing in the
        /// hole, which a glTF export finds and melts the solder onto
        /// (GltfOptions::meltSolder).
        bool solderThroughHole = false;
        /// The radial thickness of plating in a hole.
        double platingThickness = 0.025;
        /// The product name, the destination's basename in exportStep();
        /// none for `board`.
        std::optional<std::string> name{};
        /// The time written as the file's time stamp; none for now.
        std::optional<std::chrono::system_clock::time_point> creationDate{};
        /// Custom rules, or null for none, in place of those the export is
        /// given, as GerberOptions::rules: they set the solder mask's openings
        /// and the paste's.  They must outlive the call.
        std::optional<const CustomRules*> rules{};
    };

    /// The settings of a board's 3D scene of triangles (Board::scene3d()),
    /// this library's own, and so of a glTF export, which writes that scene.
    struct MeshOptions {
        /// What the model holds and where it lies, footprints' models included,
        /// as for a STEP export.  Its file compression and time stamp are not
        /// used.
        StepOptions model{};
        /// How far a triangle may stray from the curved surface it stands for,
        /// in millimetres; greater than 0.
        double maxError = 0.001;
        /// Whether footprints' models' materials are guessed from their
        /// colours (metals metallic, and each as rough as it is likely to
        /// be, a maker's tinted metal in the metal's own colour), as their
        /// files name no materials; else each is its colour, not metallic and
        /// half rough.
        bool estimateMaterials = false;
        /// Whether the solder paste (`model.solder`) is shown melted: each
        /// deposit as the shape its molten solder takes on the exposed metal
        /// it lies on, wetting the components' metal standing there (found by
        /// their models' colours), or a dome where none does
        /// (docs/SolderReflow.md).  The stylesheet's `materials.reflow`
        /// says how it melts.  Paste that joins two pieces of metal, or lies
        /// on none, or that cannot be melted (a pin through its hole, say),
        /// is left as printed, with a warning.
        ///
        /// The through-hole solder (`model.solderThroughHole`) melts the same
        /// way: it fills the hole's barrel round the pin, and the rest is a
        /// fillet from the pad's edge up the part of the pin that pokes
        /// through; with no pin in the hole, it fills the barrel and domes
        /// over the pad.  It holds the barrel's gap round the pin and a
        /// fillet of the pad's mean width (docs/SolderReflow.md, §11), and any
        /// paste printed on the pad on that side.  A pad whose pin ends inside
        /// its hole, crosses its edge or runs off its pad, or whose metal
        /// joins another pad's, keeps its washer, with a warning.
        bool meltSolder = true;
        /// How far the molten solder's surface may stray from the shape
        /// found, in millimetres; greater than 0.  Coarser than `maxError`,
        /// as finding the shape costs more than meshing a known one.
        double solderMaxError = 0.005;
        /// A directory to keep the images the export makes from materials'
        /// numbers alone (a surface's roughness and bumps), each read back by
        /// later exports rather than made again; created if missing.  None
        /// keeps them only while the process runs.  Failing to keep one there
        /// is not an error.
        std::optional<std::filesystem::path> imageCache{};
    };

    /// The settings of a glTF export (Board::gltfData()): the scene's, and
    /// the file's format.
    struct GltfOptions : MeshOptions {
        /// A binary file (`.glb`), else JSON (`.gltf`) with its data in it.
        bool binary = true;
    };

}  // namespace qicad::board
