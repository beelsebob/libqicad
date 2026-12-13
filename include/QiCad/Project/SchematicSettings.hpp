// Schematic settings of the project file (`schematic`).  The conventions of
// Project.hpp apply.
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
        Json extra = Json::object();

        friend bool operator==(const TopLevelSheet&, const TopLevelSheet&) = default;
    };

    /// `schematic.variants[]`: a declared variant.  With the variant names
    /// that sheet and symbol instances record, these make up a schematic's
    /// variants; a repeated name takes the last entry's description.
    struct SchematicVariant {
        std::string name;  ///< Required.
        std::optional<std::string> description;
        Json extra = Json::object();

        friend bool operator==(const SchematicVariant&, const SchematicVariant&) = default;
    };

    /// `schematic.drawing.field_names[]`
    struct FieldNameTemplate {
        std::optional<std::string> name;
        std::optional<bool> visible;
        std::optional<bool> url;
        Json extra = Json::object();

        friend bool operator==(const FieldNameTemplate&, const FieldNameTemplate&) = default;
    };

    /// Current list form, or the single-string form written by older producers.
    using FieldNames = std::variant<std::vector<FieldNameTemplate>, std::string>;

    /// `schematic.drawing`
    struct SchematicDrawing {
        std::optional<FieldNames> fieldNames;
        std::optional<bool> intersheetsReferenceShow;
        std::optional<bool> intersheetsReferenceOwnPage;
        std::optional<bool> intersheetsReferenceShort;
        std::optional<std::string> intersheetsReferencePrefix;
        std::optional<std::string> intersheetsReferenceSuffix;
        std::optional<bool> showDnpMarkers;
        std::optional<double> dashedLinesDashLengthRatio;
        std::optional<double> dashedLinesGapLengthRatio;
        std::optional<double> defaultLineThickness;  ///< mils
        std::optional<double> defaultTextSize;       ///< mils
        std::optional<double> textOffsetRatio;
        std::optional<double> labelSizeRatio;
        std::optional<double> overbarOffsetRatio;
        std::optional<double> pinSymbolSize;             ///< mils
        std::optional<std::int64_t> junctionSizeChoice;  ///< Defined choices are 0..5.
        std::optional<std::int64_t> hopOverSizeChoice;   ///< Defined choices are 0..5.
        std::optional<std::int64_t> operatingPointOverlayVPrecision;
        std::optional<std::string> operatingPointOverlayVRange;
        std::optional<std::int64_t> operatingPointOverlayIPrecision;
        std::optional<std::string> operatingPointOverlayIRange;
        Json extra = Json::object();

        friend bool operator==(const SchematicDrawing&, const SchematicDrawing&) = default;
    };

    /// `schematic.annotation`
    struct AnnotationSettings {
        std::optional<std::int64_t> sortOrder;
        std::optional<std::int64_t> method;
        Json extra = Json::object();

        friend bool operator==(const AnnotationSettings&, const AnnotationSettings&) = default;
    };

    /// `schematic.compare_symbols`: what lib_symbol_mismatch compares.  Unset,
    /// `missing_fields`, `field_texts`, `pin_alt_function_definitions`,
    /// `exclude_from_board_flags` and `exclude_from_position_file_flags` are on,
    /// the others off.
    struct SymbolComparison {
        std::optional<bool> missingFields;
        std::optional<bool> extraFields;
        std::optional<bool> fieldTexts;
        std::optional<bool> fieldVisibilities;
        std::optional<bool> fieldStyles;
        std::optional<bool> fieldPositions;
        std::optional<bool> pinNameNumberVisibilities;
        std::optional<bool> pinAlternateFunctionDefinitions;
        std::optional<bool> excludeFromBoardFlags;
        std::optional<bool> dnpFlags;
        std::optional<bool> excludeFromBomFlags;
        std::optional<bool> excludeFromPositionFileFlags;
        Json extra = Json::object();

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
        std::optional<Metadata> metadata;
        /// Simulator workbook to open, resolved from the project directory when
        /// relative; empty by default.
        std::optional<std::string> workbookFilename;
        /// The simulator option to add full paths to SPICE `.include` library
        /// directives; true by default.
        std::optional<bool> fixIncludePaths;
        /// Simulator compatibility mode, 0 through 5, default 4.
        std::optional<std::int64_t> modelMode;
        Json extra = Json::object();

        friend bool operator==(const NgspiceSettings&, const NgspiceSettings&) = default;
    };

    /// `schematic`.  The simulation preferences are `ngspice`, with their own
    /// schema; any other members not listed here are kept in `extra`.
    struct SchematicSettings {
        std::optional<Metadata> metadata;
        std::optional<std::vector<TopLevelSheet>> topLevelSheets;
        std::optional<std::vector<SchematicVariant>> variants;
        std::optional<SchematicDrawing> drawing;
        /// Non-empty alias name -> non-empty bus member names.
        std::optional<std::map<std::string, StringList>> busAliases;

        std::optional<std::int64_t> annotateStartNumber;
        std::optional<AnnotationSettings> annotationSettings;
        /// Whether annotating may give a reference in `usedDesignators` that no
        /// symbol has any more; true if unset.
        std::optional<bool> reuseDesignators;
        /// Every reference annotating has given, as `C1-3,R2,R5-7`.
        std::optional<std::string> usedDesignators;
        std::optional<std::int64_t> subpartIdSeparator;  ///< Historical integer character code.
        std::optional<std::int64_t> subpartFirstId;      ///< Historical integer character code.

        std::optional<SymbolComparison> compareSymbols;
        /// `connection_grid_size`, in mils (50 if unset): the grid endpoint_off_grid
        /// checks connection points against.  Kept as read; the check uses 50 mil
        /// for a value outside 25 to 10000 mil once rounded to 100 nm.
        std::optional<double> connectionGridSize;

        std::optional<std::string> pageLayoutDescriptionFile;
        std::optional<std::string> plotDirectory;
        std::optional<std::string> bomExportFilename;
        std::optional<Json> bomSettings;        ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bomPresets;         ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bomFormatSettings;  ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bomFormatPresets;   ///< BOM-dialog persistence; retained verbatim.
        std::optional<NgspiceSettings> ngspiceSettings;
        /// Kept only for older files; the leading underscore marks it as legacy.
        SchematicSettingsLegacy _legacy;
        Json extra = Json::object();

        friend bool operator==(const SchematicSettings&, const SchematicSettings&) = default;
    };

}  // namespace qicad::project
