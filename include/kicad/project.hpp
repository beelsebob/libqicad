// Data model of the portable KiCad project file (`*.kicad_pro`).
//
// Conventions used throughout the model:
//  * Every member the format declares optional is a std::optional; an absent
//    value has the application's default meaning and is not written.
//  * Every object carries `extra`, a JSON object holding members this library
//    does not interpret.  They are written back unchanged so that documents
//    from newer producers survive a read/write cycle.  Typed members take
//    precedence over an `extra` member of the same name when writing.
//  * Lengths are millimetres unless the member says otherwise; delays are
//    picoseconds.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "kicad/common.hpp"

namespace kicad {

    using StringList = std::vector<std::string>;
    using StringMap = std::map<std::string, std::string>;

    // ---------------------------------------------------------------------------
    // Root-level helpers
    // ---------------------------------------------------------------------------

    /// Legacy project-manager entry (`sheets[]`, `boards[]`): `[uuid, name]`.
    struct LegacyEntry {
        Uuid uuid;
        std::string name;

        friend bool operator==(const LegacyEntry&, const LegacyEntry&) = default;
    };

    /// `libraries`: library nicknames in user-preferred order.
    struct LibrarySettings {
        std::optional<StringList> pinned_symbol_libs;
        std::optional<StringList> pinned_footprint_libs;
        std::optional<StringList> pinned_design_block_libs;
        Json extra = Json::object();

        friend bool operator==(const LibrarySettings&, const LibrarySettings&) = default;
    };

    /// `cvpcb`
    struct CvpcbSettings {
        std::optional<StringList> equivalence_files;
        Json extra = Json::object();

        friend bool operator==(const CvpcbSettings&, const CvpcbSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Schematic
    // ---------------------------------------------------------------------------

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

    // ---------------------------------------------------------------------------
    // ERC
    // ---------------------------------------------------------------------------

    /// Pin electrical types in `erc.pin_map` row/column order.
    enum class PinType : std::size_t {
        Input,
        Output,
        Bidirectional,
        TriState,
        Passive,
        NotInternallyConnected,
        Unspecified,
        PowerInput,
        PowerOutput,
        OpenCollector,
        OpenEmitter,
        NotConnected,
    };
    inline constexpr std::size_t pin_type_count = 12;

    /// `erc.pin_map` cell value.  Numbers are read permissively: a value other
    /// than the three defined ones is retained as read (static_cast to and from
    /// std::int64_t) and written back unchanged.
    enum class PinConflict : std::int64_t {
        Ok = 0,       ///< Connection permitted.
        Warning = 1,  ///< Connection produces a warning.
        Error = 2,    ///< Connection produces an error.
    };

    using PinMap = std::array<std::array<PinConflict, pin_type_count>, pin_type_count>;

    struct ErcSettings {
        std::optional<Meta> meta;
        /// Stable ERC rule identifier -> severity.  Unrecognised identifiers are kept.
        std::optional<std::map<std::string, Severity>> rule_severities;
        /// Exclusion records retained verbatim (their representation is not a
        /// stable hand-authored schema).
        std::optional<std::vector<Json>> erc_exclusions;
        std::optional<PinMap> pin_map;
        Json extra = Json::object();

        /// Pin-map lookup.  Precondition: pin_map has a value.
        [[nodiscard]] PinConflict conflict(PinType row, PinType column) const {
            return (*pin_map)[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)];
        }

        friend bool operator==(const ErcSettings&, const ErcSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Net settings
    // ---------------------------------------------------------------------------

    struct NetClass {
        std::string name;  ///< Required.  The class named "Default" is the fallback.
        std::optional<std::int64_t> priority;
        std::optional<std::string> schematic_color;
        std::optional<std::string> pcb_color;
        std::optional<double> clearance;          ///< mm
        std::optional<double> track_width;        ///< mm
        std::optional<double> via_diameter;       ///< mm
        std::optional<double> via_drill;          ///< mm
        std::optional<double> microvia_diameter;  ///< mm
        std::optional<double> microvia_drill;     ///< mm
        std::optional<double> diff_pair_width;    ///< mm
        std::optional<double> diff_pair_gap;      ///< mm
        std::optional<double> diff_pair_via_gap;  ///< mm
        std::optional<double> wire_width;         ///< mils
        std::optional<double> bus_width;          ///< mils
        std::optional<std::int64_t> line_style;
        std::optional<std::string> tuning_profile;
        Json extra = Json::object();

        friend bool operator==(const NetClass&, const NetClass&) = default;
    };

    /// `net_settings.netclass_patterns[]`
    struct NetClassPattern {
        std::optional<std::string> pattern;
        std::optional<std::string> netclass;
        Json extra = Json::object();

        friend bool operator==(const NetClassPattern&, const NetClassPattern&) = default;
    };

    /// `net_settings`.  The four name-to-value maps (`net_colors`,
    /// `netclass_assignments`, `net_chain_classes`, `net_chain_netclasses`) may be
    /// written as `null`, meaning empty.  Such a map is read as an empty map and
    /// its member name recorded in `null_maps`; while it stays empty it is written
    /// back as `null`, and once it has entries it is written as an object.
    struct NetSettings {
        static constexpr std::array<std::string_view, 4> nullable_maps = {"net_colors", "netclass_assignments", "net_chain_classes", "net_chain_netclasses"};

        std::optional<Meta> meta;
        std::optional<std::vector<NetClass>> classes;  ///< Names must be unique.
        std::optional<StringMap> net_colors;           ///< Net name -> colour string.
        /// Net or hierarchical net name -> net-class names.
        std::optional<std::map<std::string, StringList>> netclass_assignments;
        std::optional<std::vector<NetClassPattern>> netclass_patterns;
        std::optional<StringMap> net_chain_classes;     ///< Net chain -> component-class name.
        std::optional<StringMap> net_chain_netclasses;  ///< Net chain -> net-class name.
        /// Map members read as `null` (each one of nullable_maps).
        std::set<std::string> null_maps;
        Json extra = Json::object();

        friend bool operator==(const NetSettings&, const NetSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Component classes
    // ---------------------------------------------------------------------------

    enum class ConditionsOperator {
        All,  ///< "ALL"
        Any,  ///< "ANY"
    };

    enum class ConditionKind {
        Reference,       ///< "REFERENCE"
        Footprint,       ///< "FOOTPRINT"
        Side,            ///< "SIDE"
        Rotation,        ///< "ROTATION"
        FootprintField,  ///< "FOOTPRINT_FIELD"
        Custom,          ///< "CUSTOM"
        SheetName,       ///< "SHEET_NAME"
    };

    [[nodiscard]] std::string_view to_string(ConditionKind kind) noexcept;

    /// One member of an assignment's `conditions` object.  The member name is
    /// the kind, optionally followed by "-" and a decimal suffix used to
    /// distinguish duplicate kinds (e.g. "REFERENCE-1").
    struct ComponentClassCondition {
        ConditionKind kind = ConditionKind::Reference;
        std::string suffix;  ///< Empty, or one or more decimal digits.
        std::optional<std::string> primary;
        std::optional<std::string> secondary;
        Json extra = Json::object();

        /// The JSON member name for this condition.
        [[nodiscard]] std::string key() const;

        friend bool operator==(const ComponentClassCondition&, const ComponentClassCondition&) = default;
    };

    struct ComponentClassAssignment {
        std::optional<std::string> component_class;
        std::optional<ConditionsOperator> conditions_operator;
        /// Member keys (see ComponentClassCondition::key) must be unique.
        std::optional<std::vector<ComponentClassCondition>> conditions;
        Json extra = Json::object();

        friend bool operator==(const ComponentClassAssignment&, const ComponentClassAssignment&) = default;
    };

    struct SheetComponentClasses {
        std::optional<bool> enabled;
        Json extra = Json::object();

        friend bool operator==(const SheetComponentClasses&, const SheetComponentClasses&) = default;
    };

    struct ComponentClassSettings {
        std::optional<Meta> meta;
        std::optional<SheetComponentClasses> sheet_component_classes;
        std::optional<std::vector<ComponentClassAssignment>> assignments;
        Json extra = Json::object();

        friend bool operator==(const ComponentClassSettings&, const ComponentClassSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Tuning profiles
    // ---------------------------------------------------------------------------

    /// Impedance profile type.  As with PinConflict, other values are retained.
    enum class TuningProfileType : std::int64_t {
        SingleEnded = 0,
        Differential = 1,
    };

    /// `layer_entries[]` of an impedance profile.
    struct TuningLayerEntry {
        std::optional<std::string> signal_layer;
        std::optional<std::string> top_reference_layer;
        std::optional<std::string> bottom_reference_layer;
        std::optional<std::int64_t> width;          ///< Internal PCB units
        std::optional<std::int64_t> diff_pair_gap;  ///< Internal PCB units
        std::optional<std::int64_t> delay;          ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningLayerEntry&, const TuningLayerEntry&) = default;
    };

    /// `via_overrides[]` of an impedance profile.
    struct TuningViaOverride {
        std::optional<std::string> signal_layer_from;
        std::optional<std::string> signal_layer_to;
        std::optional<std::string> via_layer_from;
        std::optional<std::string> via_layer_to;
        std::optional<std::int64_t> delay;  ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningViaOverride&, const TuningViaOverride&) = default;
    };

    /// `tuning_profiles.tuning_profiles_impedance_geometric[]`
    struct ImpedanceProfile {
        std::optional<std::string> profile_name;
        std::optional<TuningProfileType> type;
        std::optional<double> target_impedance;
        std::optional<double> frequency;  ///< Hz
        std::optional<bool> model_solder_mask;
        std::optional<bool> enable_time_domain_tuning;
        std::optional<std::int64_t> via_prop_delay;               ///< Picoseconds
        std::optional<std::int64_t> net_chain_bridge_prop_delay;  ///< Picoseconds
        std::optional<std::vector<TuningLayerEntry>> layer_entries;
        std::optional<std::vector<TuningViaOverride>> via_overrides;
        Json extra = Json::object();

        friend bool operator==(const ImpedanceProfile&, const ImpedanceProfile&) = default;
    };

    struct TuningProfiles {
        std::optional<Meta> meta;
        std::optional<std::vector<ImpedanceProfile>> tuning_profiles_impedance_geometric;
        Json extra = Json::object();

        friend bool operator==(const TuningProfiles&, const TuningProfiles&) = default;
    };

    // ---------------------------------------------------------------------------
    // Board
    // ---------------------------------------------------------------------------

    /// `board.design_settings.via_dimensions[]`
    struct ViaDimension {
        std::optional<double> diameter;  ///< mm
        std::optional<double> drill;     ///< mm
        Json extra = Json::object();

        friend bool operator==(const ViaDimension&, const ViaDimension&) = default;
    };

    /// `board.design_settings.diff_pair_dimensions[]`
    struct DiffPairDimension {
        std::optional<double> width;    ///< mm
        std::optional<double> gap;      ///< mm
        std::optional<double> via_gap;  ///< mm
        Json extra = Json::object();

        friend bool operator==(const DiffPairDimension&, const DiffPairDimension&) = default;
    };

    /// `board.design_settings.rules`.  Future rules land in `extra`.
    struct DesignRules {
        /// Members whose names begin with "min_" (except min_resolved_spokes):
        /// millimetre real limits.  Keys must begin with "min_".
        std::map<std::string, double> min_limits;
        std::optional<std::int64_t> min_resolved_spokes;
        std::optional<double> max_error;                        ///< mm
        std::optional<double> solder_mask_clearance;            ///< mm
        std::optional<double> solder_mask_min_width;            ///< mm
        std::optional<double> solder_mask_to_copper_clearance;  ///< mm
        std::optional<double> solder_paste_clearance;           ///< mm
        std::optional<double> solder_paste_margin_ratio;        ///< Dimensionless
        std::optional<bool> use_height_for_length_calcs;
        Json extra = Json::object();

        friend bool operator==(const DesignRules&, const DesignRules&) = default;
    };

    /// An object whose members are all scalars (numbers or booleans), used where
    /// the specification gives value kinds but not member names.
    struct ScalarGroup {
        std::map<std::string, Scalar> values;
        Json extra = Json::object();

        friend bool operator==(const ScalarGroup&, const ScalarGroup&) = default;
    };

    /// `board.design_settings.defaults.pads`
    struct PadDefaults {
        std::optional<double> width;   ///< mm
        std::optional<double> height;  ///< mm
        std::optional<double> drill;   ///< mm
        Json extra = Json::object();

        friend bool operator==(const PadDefaults&, const PadDefaults&) = default;
    };

    /// Text defaults for one layer class, stored flat in `defaults` as
    /// `<layer>_text_size_h`, `<layer>_text_size_v`, `<layer>_text_thickness`,
    /// `<layer>_text_italic` and `<layer>_text_upright`.
    struct TextDefaults {
        std::optional<double> size_h;     ///< mm
        std::optional<double> size_v;     ///< mm
        std::optional<double> thickness;  ///< mm
        std::optional<bool> italic;
        std::optional<bool> upright;

        friend bool operator==(const TextDefaults&, const TextDefaults&) = default;
    };

    /// `board.design_settings.defaults`.  The members of `zones` and
    /// `dimensions` are not individually named by the specification.
    struct BoardDefaults {
        std::optional<double> board_outline_line_width;  ///< mm
        std::optional<double> copper_line_width;         ///< mm
        std::optional<double> courtyard_line_width;      ///< mm
        std::optional<double> fab_line_width;            ///< mm
        std::optional<double> other_line_width;          ///< mm
        std::optional<double> silk_line_width;           ///< mm
        TextDefaults copper_text;                        ///< JSON: copper_text_*
        TextDefaults fab_text;                           ///< JSON: fab_text_*
        TextDefaults other_text;                         ///< JSON: other_text_*
        TextDefaults silk_text;                          ///< JSON: silk_text_*
        std::optional<bool> apply_defaults_to_fp_fields;
        std::optional<bool> apply_defaults_to_fp_text;
        std::optional<bool> apply_defaults_to_fp_shapes;
        std::optional<bool> apply_defaults_to_fp_dimensions;
        std::optional<bool> apply_defaults_to_fp_barcodes;
        std::optional<PadDefaults> pads;
        std::optional<ScalarGroup> zones;       ///< Reals, integer and boolean choices.
        std::optional<ScalarGroup> dimensions;  ///< Integer formats, booleans and lengths.
        Json extra = Json::object();

        friend bool operator==(const BoardDefaults&, const BoardDefaults&) = default;
    };

    /// An element of `teardrop_options` / `teardrop_parameters`.  Unknown
    /// members, including unknown `td_*` members of any type, are kept in `extra`.
    struct TeardropOptions {
        std::optional<bool> td_onpthpad;
        std::optional<bool> td_onsmdpad;
        std::optional<bool> td_ontrackend;
        std::optional<bool> td_onvia;
        std::optional<bool> td_onroundshapesonly;
        std::optional<bool> td_allow_use_two_tracks;
        std::optional<bool> td_on_pad_in_zone;
        std::optional<std::int64_t> td_curve_segcount;
        std::optional<double> td_height_ratio;
        std::optional<double> td_length_ratio;
        std::optional<double> td_maxheight;
        std::optional<double> td_maxlen;
        std::optional<double> td_width_to_size_filter_ratio;
        std::optional<std::string> td_target_name;
        Json extra = Json::object();

        friend bool operator==(const TeardropOptions&, const TeardropOptions&) = default;
    };

    struct TuningPatternDefaults {
        std::optional<double> spacing;        ///< mm
        std::optional<double> min_amplitude;  ///< mm
        std::optional<double> max_amplitude;  ///< mm
        std::optional<std::int64_t> corner_radius_percentage;
        std::optional<std::int64_t> corner_style;
        std::optional<bool> single_sided;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternDefaults&, const TuningPatternDefaults&) = default;
    };

    struct TuningPatternSettings {
        std::optional<TuningPatternDefaults> single_track_defaults;
        std::optional<TuningPatternDefaults> diff_pair_defaults;
        std::optional<TuningPatternDefaults> diff_pair_skew_defaults;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternSettings&, const TuningPatternSettings&) = default;
    };

    /// `board.design_settings`
    struct DesignSettings {
        std::optional<Meta> meta;
        std::optional<std::vector<double>> track_widths;  ///< mm
        std::optional<std::vector<ViaDimension>> via_dimensions;
        std::optional<std::vector<DiffPairDimension>> diff_pair_dimensions;
        std::optional<Json> drc_exclusions;  ///< Legacy data; retained verbatim.
        std::optional<std::map<std::string, Severity>> rule_severities;
        std::optional<DesignRules> rules;
        std::optional<BoardDefaults> defaults;
        std::optional<std::vector<TeardropOptions>> teardrop_options;
        std::optional<std::vector<TeardropOptions>> teardrop_parameters;
        std::optional<TuningPatternSettings> tuning_pattern_settings;
        Json extra = Json::object();

        friend bool operator==(const DesignSettings&, const DesignSettings&) = default;
    };

    /// `board.layer_presets[]`
    struct LayerPreset {
        std::optional<std::string> name;
        std::optional<std::int64_t> active_layer;  ///< JSON: activeLayer
        std::optional<bool> flip_board;            ///< JSON: flipBoard
        std::optional<std::vector<std::int64_t>> layers;
        std::optional<StringList> render_layers;  ///< JSON: renderLayers
        Json extra = Json::object();

        friend bool operator==(const LayerPreset&, const LayerPreset&) = default;
    };

    /// `board.viewports[]`
    struct Viewport {
        std::optional<std::string> name;
        std::optional<double> x;
        std::optional<double> y;
        std::optional<double> w;
        std::optional<double> h;
        Json extra = Json::object();

        friend bool operator==(const Viewport&, const Viewport&) = default;
    };

    /// `board.3dviewports[]`
    struct Viewport3D {
        /// JSON member names of `matrix`, in order (row-major xx..ww).
        static constexpr std::array<std::string_view, 16> matrix_member_names = {"xx", "xy", "xz", "xw", "yx", "yy", "yz", "yw",
                                                                                 "zx", "zy", "zz", "zw", "wx", "wy", "wz", "ww"};

        std::optional<std::string> name;
        std::array<std::optional<double>, 16> matrix{};
        Json extra = Json::object();

        friend bool operator==(const Viewport3D&, const Viewport3D&) = default;
    };

    /// `board.layer_pairs[]`
    struct LayerPair {
        std::optional<std::int64_t> top_layer;     ///< JSON: topLayer
        std::optional<std::int64_t> bottom_layer;  ///< JSON: bottomLayer
        std::optional<bool> enabled;
        std::optional<std::string> name;
        Json extra = Json::object();

        friend bool operator==(const LayerPair&, const LayerPair&) = default;
    };

    /// `board.ipc2581`
    struct Ipc2581Settings {
        std::optional<std::string> internal_id;
        std::optional<std::string> mpn;
        std::optional<std::string> mfg;
        std::optional<std::string> distpn;
        std::optional<std::string> dist;
        std::optional<std::string> bom_rev;
        std::optional<std::string> sch_revision;
        std::optional<std::string> mode;
        std::optional<std::string> sections;
        std::optional<std::string> net_names;
        std::optional<std::string> ref_des;
        std::optional<bool> custom_sections;
        Json extra = Json::object();

        friend bool operator==(const Ipc2581Settings&, const Ipc2581Settings&) = default;
    };

    /// `board.idf_export`
    struct IdfExportSettings {
        std::optional<std::int64_t> units;
        std::optional<std::int64_t> origin_mode;
        std::optional<double> user_origin_x;
        std::optional<double> user_origin_y;
        std::optional<bool> include_unspecified;
        std::optional<bool> include_dnp;
        std::optional<bool> calculate_height_from_models;
        std::optional<std::string> part_number_field;
        Json extra = Json::object();

        friend bool operator==(const IdfExportSettings&, const IdfExportSettings&) = default;
    };

    /// `board`
    struct BoardSettings {
        std::optional<DesignSettings> design_settings;
        std::optional<bool> zones_allow_external_fillets;
        std::optional<std::vector<LayerPreset>> layer_presets;
        std::optional<std::vector<Viewport>> viewports;
        std::optional<std::vector<Viewport3D>> viewports_3d;  ///< JSON: 3dviewports
        std::optional<std::vector<LayerPair>> layer_pairs;
        std::optional<Ipc2581Settings> ipc2581;
        std::optional<IdfExportSettings> idf_export;
        Json extra = Json::object();

        friend bool operator==(const BoardSettings&, const BoardSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // PCB editor
    // ---------------------------------------------------------------------------

    struct FindByProperties {
        std::optional<StringList> recent_queries;
        Json extra = Json::object();

        friend bool operator==(const FindByProperties&, const FindByProperties&) = default;
    };

    /// `pcbnew.last_paths` (convenience state only).
    struct PcbnewLastPaths {
        std::optional<std::string> netlist;
        std::optional<std::string> idf;
        std::optional<std::string> vrml;
        std::optional<std::string> specctra_dsn;
        std::optional<std::string> plot;
        std::optional<std::string> step;
        Json extra = Json::object();

        friend bool operator==(const PcbnewLastPaths&, const PcbnewLastPaths&) = default;
    };

    struct PcbnewSettings {
        std::optional<std::string> page_layout_descr_file;
        std::optional<FindByProperties> find_by_properties;
        std::optional<PcbnewLastPaths> last_paths;
        Json extra = Json::object();

        friend bool operator==(const PcbnewSettings&, const PcbnewSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Document root
    // ---------------------------------------------------------------------------

    /// A `.kicad_pro` document.
    struct Project {
        std::optional<Meta> meta;
        std::optional<std::vector<LegacyEntry>> sheets;  ///< Legacy; retain, need not create.
        std::optional<std::vector<LegacyEntry>> boards;  ///< Legacy; retain, need not create.
        std::optional<StringMap> text_variables;
        std::optional<LibrarySettings> libraries;
        std::optional<CvpcbSettings> cvpcb;
        std::optional<SchematicSettings> schematic;
        std::optional<ErcSettings> erc;
        std::optional<NetSettings> net_settings;
        std::optional<ComponentClassSettings> component_class_settings;
        std::optional<TuningProfiles> tuning_profiles;
        std::optional<Json> time_domain_parameters;  ///< Obsolete; retained verbatim.
        std::optional<BoardSettings> board;
        std::optional<PcbnewSettings> pcbnew;
        Json extra = Json::object();

        /// A new project containing what a minimal writer emits: `meta` with the
        /// current schema version, empty `text_variables`, and `net_settings`.
        [[nodiscard]] static Project make_new();

        friend bool operator==(const Project&, const Project&) = default;
    };

}  // namespace kicad
