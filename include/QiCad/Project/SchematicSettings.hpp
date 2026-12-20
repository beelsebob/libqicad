/// @file
/// Schematic settings of the project file (`schematic`).  The conventions of
/// Project.hpp apply.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `schematic.topLevelSheets[]`
    struct TopLevelSheet {
        std::optional<Uuid> uuid;             ///< UUID, kept opaque.
        std::optional<std::string> name;      ///< May be empty for the root sheet.
        std::optional<std::string> filename;  ///< Normally project-relative.
        Json extra = Json::object();          ///< Members this library does not type, kept as read.

        friend bool operator==(const TopLevelSheet&, const TopLevelSheet&) = default;
    };

    /// `schematic.variants[]`: a declared variant.  With the variant names
    /// that sheet and symbol instances record, these make up a schematic's
    /// variants; a repeated name takes the last entry's description.
    struct SchematicVariant {
        std::string name;                        ///< Required.
        std::optional<std::string> description;  ///< `description`: what the variant is, for a person to read.
        Json extra = Json::object();             ///< Members this library does not type, kept as read.

        friend bool operator==(const SchematicVariant&, const SchematicVariant&) = default;
    };

    /// `schematic.drawing.field_names[]`
    struct FieldNameTemplate {
        std::optional<std::string> name;  ///< `name`: the field's name.
        std::optional<bool> visible;      ///< `visible`: whether the field is shown.
        std::optional<bool> url;          ///< `url`: whether the field holds a URL.
        Json extra = Json::object();      ///< Members this library does not type, kept as read.

        friend bool operator==(const FieldNameTemplate&, const FieldNameTemplate&) = default;
    };

    /// Current list form, or the single-string form written by older producers.
    using FieldNames = std::variant<std::vector<FieldNameTemplate>, std::string>;

    /// `schematic.drawing`
    struct SchematicDrawing {
        std::optional<FieldNames> fieldNames;                   ///< `field_names`: the fields offered for every symbol.
        std::optional<bool> intersheetsReferenceShow;           ///< `intersheets_ref_show`: whether a global label lists the pages it is on.
        std::optional<bool> intersheetsReferenceOwnPage;        ///< `intersheets_ref_own_page`: whether that list has the label's own page.
        std::optional<bool> intersheetsReferenceShort;          ///< `intersheets_ref_short`: whether that list is shortened.
        std::optional<std::string> intersheetsReferencePrefix;  ///< `intersheets_ref_prefix`: what that list starts with.
        std::optional<std::string> intersheetsReferenceSuffix;  ///< `intersheets_ref_suffix`: what that list ends with.
        std::optional<bool> showDnpMarkers;                     ///< `show_dnp_markers`: whether symbols marked do not populate are crossed out.
        /// `dashed_lines_dash_length_ratio`: how long a dash is, as a multiple of the line's width.
        std::optional<double> dashedLinesDashLengthRatio;
        /// `dashed_lines_gap_length_ratio`: how long a gap between dashes is, as a multiple of the
        /// line's width.
        std::optional<double> dashedLinesGapLengthRatio;
        std::optional<double> defaultLineThickness;  ///< mils
        std::optional<double> defaultTextSize;       ///< mils
        std::optional<double> textOffsetRatio;       ///< `text_offset_ratio`: how far text is from what it labels, as a part of its size.
        /// `label_size_ratio`: how far a global label's outline is from its text, as a part of its
        /// size.
        std::optional<double> labelSizeRatio;
        std::optional<double> overbarOffsetRatio;        ///< `overbar_offset_ratio`: how far an overbar is above its text, as a part of its size.
        std::optional<double> pinSymbolSize;             ///< mils
        std::optional<std::int64_t> junctionSizeChoice;  ///< Defined choices are 0..5.
        std::optional<std::int64_t> hopOverSizeChoice;   ///< Defined choices are 0..5.
        /// `operating_point_overlay_v_precision`: how many digits a voltage is shown to.
        std::optional<std::int64_t> operatingPointOverlayVPrecision;
        std::optional<std::string> operatingPointOverlayVRange;  ///< `operating_point_overlay_v_range`: the range a voltage is shown in.
        /// `operating_point_overlay_i_precision`: how many digits a current is shown to.
        std::optional<std::int64_t> operatingPointOverlayIPrecision;
        std::optional<std::string> operatingPointOverlayIRange;  ///< `operating_point_overlay_i_range`: the range a current is shown in.
        Json extra = Json::object();                             ///< Members this library does not type, kept as read.

        friend bool operator==(const SchematicDrawing&, const SchematicDrawing&) = default;
    };

    /// `schematic.annotation`
    struct AnnotationSettings {
        std::optional<std::int64_t> sortOrder;  ///< `sort_order`: the code of the order symbols are numbered in.
        std::optional<std::int64_t> method;     ///< `method`: the code of how numbers are chosen.
        /// `reused_sheet_suffixes`: whether the uses of a sheet share its symbols' numbers, their
        /// sheets' reference suffixes telling them apart (`R1_A`, `R1_B`); false if unset.
        std::optional<bool> reusedSheetSuffixes;
        /// `increment_pasted_suffix`: whether pasting a sheet gives it the next suffix; true if unset.
        std::optional<bool> incrementPastedSuffix;
        Json extra = Json::object();            ///< Members this library does not type, kept as read.

        friend bool operator==(const AnnotationSettings&, const AnnotationSettings&) = default;
    };

    /// `schematic.compare_symbols`: what lib_symbol_mismatch compares.  Unset,
    /// `missing_fields`, `field_texts`, `pin_alt_function_definitions`,
    /// `exclude_from_board_flags` and `exclude_from_position_file_flags` are on,
    /// the others off.
    struct SymbolComparison {
        std::optional<bool> missingFields;      ///< `missing_fields`: whether a field the library has and the symbol lacks counts.
        std::optional<bool> extraFields;        ///< `extra_fields`: whether a field the symbol has and the library lacks counts.
        std::optional<bool> fieldTexts;         ///< `field_texts`: whether fields' text counts.
        std::optional<bool> fieldVisibilities;  ///< `field_visibilities`: whether fields being shown or hidden counts.
        std::optional<bool> fieldStyles;        ///< `field_styles`: whether how fields are drawn counts.
        std::optional<bool> fieldPositions;     ///< `field_positions`: whether where fields are counts.
        /// `pin_name_number_visibilities`: whether pins' names and numbers being shown or hidden
        /// counts.
        std::optional<bool> pinNameNumberVisibilities;
        std::optional<bool> pinAlternateFunctionDefinitions;  ///< `pin_alt_function_definitions`: whether pins' alternate functions count.
        std::optional<bool> excludeFromBoardFlags;            ///< `exclude_from_board_flags`: whether being excluded from the board counts.
        std::optional<bool> dnpFlags;                         ///< `dnp_flags`: whether being marked do not populate counts.
        std::optional<bool> excludeFromBomFlags;              ///< `exclude_from_bom_flags`: whether being excluded from the bill of materials counts.
        /// `exclude_from_position_file_flags`: whether being excluded from position files counts.
        std::optional<bool> excludeFromPositionFileFlags;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const SymbolComparison&, const SymbolComparison&) = default;
    };

    /// The legacy members of SchematicSettings (SchematicSettings::_legacy).
    struct SchematicSettingsLegacy {
        std::optional<Json> libraryDirectory;  ///< `legacy_lib_dir`: migration-only; retained uninterpreted.
        std::optional<Json> libraryList;       ///< `legacy_lib_list`: migration-only; retained uninterpreted.

        friend bool operator==(const SchematicSettingsLegacy&, const SchematicSettingsLegacy&) = default;
    };

    /// `schematic.ngspice`: the simulator preferences, its own schema 0, with
    /// the same meanings and defaults in KiCad 10.0.0 and the current schema.
    struct NgspiceSettings {
        std::optional<Metadata> metadata;  ///< `meta`: the version of the schema it is in.
        /// Simulator workbook to open, resolved from the project directory when
        /// relative; empty by default.
        std::optional<std::string> workbookFilename;
        /// The simulator option to add full paths to SPICE `.include` library
        /// directives; true by default.
        std::optional<bool> fixIncludePaths;
        /// Simulator compatibility mode, 0 through 5, default 4.
        std::optional<std::int64_t> modelMode;
        /// `options`: what the simulator's `.options` are given, by name: `method`
        /// (`trap` or `gear`), `itl1` and `itl4` (positive integers), and `reltol`,
        /// `abstol`, `vntol`, `chgtol`, `trtol`, `gmin`, `gshunt`, `rshunt`, `temp` and
        /// `tnom` (SPICE numbers).  Others are kept, and not used.
        std::optional<StringMap> options;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const NgspiceSettings&, const NgspiceSettings&) = default;
    };

    /// `schematic`.  The simulation preferences are `ngspice`, with their own
    /// schema; any other members not listed here are kept in `extra`.
    struct SchematicSettings {
        std::optional<Metadata> metadata;                          ///< `meta`: the version of the schema it is in.
        std::optional<std::vector<TopLevelSheet>> topLevelSheets;  ///< `top_level_sheets`: the project's top-level schematics.
        std::optional<std::vector<SchematicVariant>> variants;     ///< `variants`: the project's variants.
        std::optional<SchematicDrawing> drawing;                   ///< `drawing`: how schematics are drawn.
        /// Non-empty alias name -> non-empty bus member names.
        std::optional<std::map<std::string, StringList>> busAliases;

        std::optional<std::int64_t> annotateStartNumber;       ///< `annotate_start_num`: the number annotation starts from.
        std::optional<AnnotationSettings> annotationSettings;  ///< `annotation`: how symbols are annotated.
        /// Whether annotating may give a reference in `usedDesignators` that no
        /// symbol has any more; true if unset.
        std::optional<bool> reuseDesignators;
        /// Every reference annotating has given, as `C1-3,R2,R5-7`.
        std::optional<std::string> usedDesignators;
        std::optional<std::int64_t> subpartIdSeparator;  ///< Historical integer character code.
        std::optional<std::int64_t> subpartFirstId;      ///< Historical integer character code.

        std::optional<SymbolComparison> compareSymbols;  ///< `compare_symbols`: what counts as a symbol differing from its library's.
        /// `connection_grid_size`, in mils (50 if unset): the grid endpoint_off_grid
        /// checks connection points against.  Kept as read; the check uses 50 mil
        /// for a value outside 25 to 10000 mil once rounded to 100 nm.
        std::optional<double> connectionGridSize;

        std::optional<std::string> pageLayoutDescriptionFile;  ///< `page_layout_descr_file`: the worksheet its pages are drawn on.
        std::optional<std::string> plotDirectory;              ///< `plot_directory`: where plots are written.
        std::optional<std::string> bomExportFilename;          ///< `bom_export_filename`: the file a bill of materials is written to.
        std::optional<Json> bomSettings;                       ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bomPresets;                        ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bomFormatSettings;                 ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bomFormatPresets;                  ///< BOM-dialog persistence; retained verbatim.
        std::optional<NgspiceSettings> ngspiceSettings;        ///< `ngspice`: the simulator's preferences.
        /// Kept only for older files; the leading underscore marks it as legacy.
        SchematicSettingsLegacy _legacy;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const SchematicSettings&, const SchematicSettings&) = default;
    };

}  // namespace qicad::project
