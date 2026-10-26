// Schematic settings of the project file (`schematic`).  The conventions of
// project.hpp apply.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/common.hpp"

namespace kicad::project {

    /// `schematic.top_level_sheets[]`
    struct TopLevelSheet {
        std::optional<Uuid> uuid;             ///< UUID, kept opaque.
        std::optional<std::string> name;      ///< May be empty for the root sheet.
        std::optional<std::string> filename;  ///< Normally project-relative.
        Json extra = Json::object();

        friend bool operator==(const TopLevelSheet&, const TopLevelSheet&) = default;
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

    /// `schematic.drawing`.  The intersheet-reference prefix and suffix strings,
    /// whose member names the format specification does not give, are kept in
    /// `extra`.
    struct SchematicDrawing {
        std::optional<FieldNames> field_names;
        std::optional<bool> intersheets_ref_show;
        std::optional<bool> intersheets_ref_own_page;
        std::optional<bool> intersheets_ref_short;
        std::optional<bool> show_dnp_markers;
        std::optional<double> dashed_lines_dash_length_ratio;
        std::optional<double> dashed_lines_gap_length_ratio;
        std::optional<double> default_line_thickness;  ///< mils
        std::optional<double> default_text_size;       ///< mils
        std::optional<double> text_offset_ratio;
        std::optional<double> label_size_ratio;
        std::optional<double> overbar_offset_ratio;
        std::optional<double> pin_symbol_size;             ///< mils
        std::optional<std::int64_t> junction_size_choice;  ///< Defined choices are 0..5.
        std::optional<std::int64_t> hop_over_size_choice;  ///< Defined choices are 0..5.
        std::optional<std::int64_t> operating_point_overlay_v_precision;
        std::optional<std::string> operating_point_overlay_v_range;
        std::optional<std::int64_t> operating_point_overlay_i_precision;
        std::optional<std::string> operating_point_overlay_i_range;
        Json extra = Json::object();

        friend bool operator==(const SchematicDrawing&, const SchematicDrawing&) = default;
    };

    /// `schematic.annotation`
    struct AnnotationSettings {
        std::optional<std::int64_t> sort_order;
        std::optional<std::int64_t> method;
        Json extra = Json::object();

        friend bool operator==(const AnnotationSettings&, const AnnotationSettings&) = default;
    };

    /// `schematic.compare_symbols`
    struct SymbolComparison {
        std::optional<bool> missing_fields;
        std::optional<bool> extra_fields;
        std::optional<bool> field_texts;
        std::optional<bool> field_visibilities;
        std::optional<bool> field_styles;
        std::optional<bool> field_positions;
        std::optional<bool> pin_name_number_visibilities;
        std::optional<bool> pin_alt_function_definitions;
        std::optional<bool> exclude_from_board_flags;
        std::optional<bool> dnp_flags;
        std::optional<bool> exclude_from_bom_flags;
        std::optional<bool> exclude_from_position_file_flags;
        Json extra = Json::object();

        friend bool operator==(const SymbolComparison&, const SymbolComparison&) = default;
    };

    /// `schematic`.  Simulation settings (e.g. `ngspice`) are kept in `extra`, as
    /// are any other members not listed here.
    struct SchematicSettings {
        std::optional<std::vector<TopLevelSheet>> top_level_sheets;
        std::optional<SchematicDrawing> drawing;
        /// Non-empty alias name -> non-empty bus member names.
        std::optional<std::map<std::string, StringList>> bus_aliases;
        std::optional<Json> legacy_lib_dir;   ///< Migration-only; retained uninterpreted.
        std::optional<Json> legacy_lib_list;  ///< Migration-only; retained uninterpreted.

        std::optional<std::int64_t> annotate_start_num;
        std::optional<AnnotationSettings> annotation;
        std::optional<std::int64_t> subpart_id_separator;  ///< Historical integer character code.
        std::optional<std::int64_t> subpart_first_id;      ///< Historical integer character code.

        std::optional<SymbolComparison> compare_symbols;

        std::optional<std::string> page_layout_descr_file;
        std::optional<std::string> plot_directory;
        std::optional<std::string> bom_export_filename;
        std::optional<Json> bom_settings;      ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bom_presets;       ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bom_fmt_settings;  ///< BOM-dialog persistence; retained verbatim.
        std::optional<Json> bom_fmt_presets;   ///< BOM-dialog persistence; retained verbatim.
        Json extra = Json::object();

        friend bool operator==(const SchematicSettings&, const SchematicSettings&) = default;
    };

}  // namespace kicad::project
