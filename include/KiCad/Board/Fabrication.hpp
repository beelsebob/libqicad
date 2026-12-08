// kicad_rw: the options of a board's manufacturing exports, Gerber plots
// (Board::exportGerbers, exportGerber) and drill files (Board::exportDrill).
#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace kicad::board {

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
        bool plotValues = true;
        /// `sketch_pads_on_fab_layers`.
        bool sketchPadsOnFab = false;
        /// `plot_pad_numbers`.  Not drawn yet.
        bool plotPadNumbers = false;
        /// `hide_dnp_footprints_on_fab_layers`,
        /// `sketch_dnp_footprints_on_fab_layers` (not drawn yet: DNP
        /// artwork is plotted as it is) and
        /// `crossout_dnp_footprints_on_fab_layers`.
        bool hideDnpOnFab = false;
        bool sketchDnpOnFab = true;
        bool crossoutDnpOnFab = true;
        /// `check_zones`: refill the zones, on a copy, before plotting.
        bool checkZones = false;
        /// `variant`.
        std::optional<std::string> variant{};
        /// The time written as each file's creation date; none for now.
        std::optional<std::chrono::system_clock::time_point> creationDate{};
    };

    /// What a drill export does: the settings of a `pcb_export_drill` job,
    /// their defaults a fresh job's (see docs/Drill Export.md).
    struct DrillOptions {
        enum class Format {
            Excellon,
            Gerber
        };
        enum class Origin {
            Absolute,
            Plot
        };
        enum class Units {
            Millimetres,
            Inches
        };
        enum class ZeroFormat {
            Decimal,
            SuppressLeading,
            SuppressTrailing,
            Keep
        };
        enum class OvalFormat {
            Alternate,
            Route
        };

        /// The base name of the files, the board file's name without its
        /// extension.  Required.
        std::string baseName{};
        Format format = Format::Excellon;
        Origin origin = Origin::Absolute;
        /// Excellon only, as are the rest down to `ovalFormat`.
        Units units = Units::Inches;
        ZeroFormat zeros = ZeroFormat::Decimal;
        bool mirrorY = false;
        bool minimalHeader = false;
        /// `excellon.combine_pth_npth`.
        bool combinePlatedAndNonPlated = true;
        OvalFormat ovalFormat = OvalFormat::Alternate;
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

}  // namespace kicad::board
