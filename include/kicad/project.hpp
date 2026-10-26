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

    template <class T>
    using Opt = std::optional<T>;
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
        Opt<StringList> pinned_symbol_libs;
        Opt<StringList> pinned_footprint_libs;
        Opt<StringList> pinned_design_block_libs;
        Json extra = Json::object();

        friend bool operator==(const LibrarySettings&, const LibrarySettings&) = default;
    };

    /// `cvpcb`
    struct CvpcbSettings {
        Opt<StringList> equivalence_files;
        Json extra = Json::object();

        friend bool operator==(const CvpcbSettings&, const CvpcbSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Schematic
    // ---------------------------------------------------------------------------

    /// `schematic.top_level_sheets[]`
    struct TopLevelSheet {
        Opt<Uuid> uuid;             ///< UUID, kept opaque.
        Opt<std::string> name;      ///< May be empty for the root sheet.
        Opt<std::string> filename;  ///< Normally project-relative.
        Json extra = Json::object();

        friend bool operator==(const TopLevelSheet&, const TopLevelSheet&) = default;
    };

    /// `schematic.drawing.field_names[]`
    struct FieldNameTemplate {
        Opt<std::string> name;
        Opt<bool> visible;
        Opt<bool> url;
        Json extra = Json::object();

        friend bool operator==(const FieldNameTemplate&, const FieldNameTemplate&) = default;
    };

    /// Current list form, or the single-string form written by older producers.
    using FieldNames = std::variant<std::vector<FieldNameTemplate>, std::string>;

    /// `schematic.drawing`.  The intersheet-reference prefix and suffix strings,
    /// whose member names the format specification does not give, are kept in
    /// `extra`.
    struct SchematicDrawing {
        Opt<FieldNames> field_names;
        Opt<bool> intersheets_ref_show;
        Opt<bool> intersheets_ref_own_page;
        Opt<bool> intersheets_ref_short;
        Opt<bool> show_dnp_markers;
        Opt<double> dashed_lines_dash_length_ratio;
        Opt<double> dashed_lines_gap_length_ratio;
        Opt<double> default_line_thickness;  ///< mils
        Opt<double> default_text_size;       ///< mils
        Opt<double> text_offset_ratio;
        Opt<double> label_size_ratio;
        Opt<double> overbar_offset_ratio;
        Opt<double> pin_symbol_size;             ///< mils
        Opt<std::int64_t> junction_size_choice;  ///< Defined choices are 0..5.
        Opt<std::int64_t> hop_over_size_choice;  ///< Defined choices are 0..5.
        Opt<std::int64_t> operating_point_overlay_v_precision;
        Opt<std::string> operating_point_overlay_v_range;
        Opt<std::int64_t> operating_point_overlay_i_precision;
        Opt<std::string> operating_point_overlay_i_range;
        Json extra = Json::object();

        friend bool operator==(const SchematicDrawing&, const SchematicDrawing&) = default;
    };

    /// `schematic.annotation`
    struct AnnotationSettings {
        Opt<std::int64_t> sort_order;
        Opt<std::int64_t> method;
        Json extra = Json::object();

        friend bool operator==(const AnnotationSettings&, const AnnotationSettings&) = default;
    };

    /// `schematic.compare_symbols`
    struct SymbolComparison {
        Opt<bool> missing_fields;
        Opt<bool> extra_fields;
        Opt<bool> field_texts;
        Opt<bool> field_visibilities;
        Opt<bool> field_styles;
        Opt<bool> field_positions;
        Opt<bool> pin_name_number_visibilities;
        Opt<bool> pin_alt_function_definitions;
        Opt<bool> exclude_from_board_flags;
        Opt<bool> dnp_flags;
        Opt<bool> exclude_from_bom_flags;
        Opt<bool> exclude_from_position_file_flags;
        Json extra = Json::object();

        friend bool operator==(const SymbolComparison&, const SymbolComparison&) = default;
    };

    /// `schematic`.  Simulation settings (e.g. `ngspice`) are kept in `extra`, as
    /// are any other members not listed here.
    struct SchematicSettings {
        Opt<std::vector<TopLevelSheet>> top_level_sheets;
        Opt<SchematicDrawing> drawing;
        /// Non-empty alias name -> non-empty bus member names.
        Opt<std::map<std::string, StringList>> bus_aliases;
        Opt<Json> legacy_lib_dir;   ///< Migration-only; retained uninterpreted.
        Opt<Json> legacy_lib_list;  ///< Migration-only; retained uninterpreted.

        Opt<std::int64_t> annotate_start_num;
        Opt<AnnotationSettings> annotation;
        Opt<std::int64_t> subpart_id_separator;  ///< Historical integer character code.
        Opt<std::int64_t> subpart_first_id;      ///< Historical integer character code.

        Opt<SymbolComparison> compare_symbols;

        Opt<std::string> page_layout_descr_file;
        Opt<std::string> plot_directory;
        Opt<std::string> bom_export_filename;
        Opt<Json> bom_settings;      ///< BOM-dialog persistence; retained verbatim.
        Opt<Json> bom_presets;       ///< BOM-dialog persistence; retained verbatim.
        Opt<Json> bom_fmt_settings;  ///< BOM-dialog persistence; retained verbatim.
        Opt<Json> bom_fmt_presets;   ///< BOM-dialog persistence; retained verbatim.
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
        Opt<Meta> meta;
        /// Stable ERC rule identifier -> severity.  Unrecognised identifiers are kept.
        Opt<std::map<std::string, Severity>> rule_severities;
        /// Exclusion records retained verbatim (their representation is not a
        /// stable hand-authored schema).
        Opt<std::vector<Json>> erc_exclusions;
        Opt<PinMap> pin_map;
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
        Opt<std::int64_t> priority;
        Opt<std::string> schematic_color;
        Opt<std::string> pcb_color;
        Opt<double> clearance;          ///< mm
        Opt<double> track_width;        ///< mm
        Opt<double> via_diameter;       ///< mm
        Opt<double> via_drill;          ///< mm
        Opt<double> microvia_diameter;  ///< mm
        Opt<double> microvia_drill;     ///< mm
        Opt<double> diff_pair_width;    ///< mm
        Opt<double> diff_pair_gap;      ///< mm
        Opt<double> diff_pair_via_gap;  ///< mm
        Opt<double> wire_width;         ///< mils
        Opt<double> bus_width;          ///< mils
        Opt<std::int64_t> line_style;
        Opt<std::string> tuning_profile;
        Json extra = Json::object();

        friend bool operator==(const NetClass&, const NetClass&) = default;
    };

    /// `net_settings.netclass_patterns[]`
    struct NetClassPattern {
        Opt<std::string> pattern;
        Opt<std::string> netclass;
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

        Opt<Meta> meta;
        Opt<std::vector<NetClass>> classes;  ///< Names must be unique.
        Opt<StringMap> net_colors;           ///< Net name -> colour string.
        /// Net or hierarchical net name -> net-class names.
        Opt<std::map<std::string, StringList>> netclass_assignments;
        Opt<std::vector<NetClassPattern>> netclass_patterns;
        Opt<StringMap> net_chain_classes;     ///< Net chain -> component-class name.
        Opt<StringMap> net_chain_netclasses;  ///< Net chain -> net-class name.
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
        Opt<std::string> primary;
        Opt<std::string> secondary;
        Json extra = Json::object();

        /// The JSON member name for this condition.
        [[nodiscard]] std::string key() const;

        friend bool operator==(const ComponentClassCondition&, const ComponentClassCondition&) = default;
    };

    struct ComponentClassAssignment {
        Opt<std::string> component_class;
        Opt<ConditionsOperator> conditions_operator;
        /// Member keys (see ComponentClassCondition::key) must be unique.
        Opt<std::vector<ComponentClassCondition>> conditions;
        Json extra = Json::object();

        friend bool operator==(const ComponentClassAssignment&, const ComponentClassAssignment&) = default;
    };

    struct SheetComponentClasses {
        Opt<bool> enabled;
        Json extra = Json::object();

        friend bool operator==(const SheetComponentClasses&, const SheetComponentClasses&) = default;
    };

    struct ComponentClassSettings {
        Opt<Meta> meta;
        Opt<SheetComponentClasses> sheet_component_classes;
        Opt<std::vector<ComponentClassAssignment>> assignments;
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
        Opt<std::string> signal_layer;
        Opt<std::string> top_reference_layer;
        Opt<std::string> bottom_reference_layer;
        Opt<std::int64_t> width;          ///< Internal PCB units
        Opt<std::int64_t> diff_pair_gap;  ///< Internal PCB units
        Opt<std::int64_t> delay;          ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningLayerEntry&, const TuningLayerEntry&) = default;
    };

    /// `via_overrides[]` of an impedance profile.
    struct TuningViaOverride {
        Opt<std::string> signal_layer_from;
        Opt<std::string> signal_layer_to;
        Opt<std::string> via_layer_from;
        Opt<std::string> via_layer_to;
        Opt<std::int64_t> delay;  ///< Picoseconds
        Json extra = Json::object();

        friend bool operator==(const TuningViaOverride&, const TuningViaOverride&) = default;
    };

    /// `tuning_profiles.tuning_profiles_impedance_geometric[]`
    struct ImpedanceProfile {
        Opt<std::string> profile_name;
        Opt<TuningProfileType> type;
        Opt<double> target_impedance;
        Opt<double> frequency;  ///< Hz
        Opt<bool> model_solder_mask;
        Opt<bool> enable_time_domain_tuning;
        Opt<std::int64_t> via_prop_delay;               ///< Picoseconds
        Opt<std::int64_t> net_chain_bridge_prop_delay;  ///< Picoseconds
        Opt<std::vector<TuningLayerEntry>> layer_entries;
        Opt<std::vector<TuningViaOverride>> via_overrides;
        Json extra = Json::object();

        friend bool operator==(const ImpedanceProfile&, const ImpedanceProfile&) = default;
    };

    struct TuningProfiles {
        Opt<Meta> meta;
        Opt<std::vector<ImpedanceProfile>> tuning_profiles_impedance_geometric;
        Json extra = Json::object();

        friend bool operator==(const TuningProfiles&, const TuningProfiles&) = default;
    };

    // ---------------------------------------------------------------------------
    // Board
    // ---------------------------------------------------------------------------

    /// `board.design_settings.via_dimensions[]`
    struct ViaDimension {
        Opt<double> diameter;  ///< mm
        Opt<double> drill;     ///< mm
        Json extra = Json::object();

        friend bool operator==(const ViaDimension&, const ViaDimension&) = default;
    };

    /// `board.design_settings.diff_pair_dimensions[]`
    struct DiffPairDimension {
        Opt<double> width;    ///< mm
        Opt<double> gap;      ///< mm
        Opt<double> via_gap;  ///< mm
        Json extra = Json::object();

        friend bool operator==(const DiffPairDimension&, const DiffPairDimension&) = default;
    };

    /// `board.design_settings.rules`.  Future rules land in `extra`.
    struct DesignRules {
        /// Members whose names begin with "min_" (except min_resolved_spokes):
        /// millimetre real limits.  Keys must begin with "min_".
        std::map<std::string, double> min_limits;
        Opt<std::int64_t> min_resolved_spokes;
        Opt<double> max_error;                        ///< mm
        Opt<double> solder_mask_clearance;            ///< mm
        Opt<double> solder_mask_min_width;            ///< mm
        Opt<double> solder_mask_to_copper_clearance;  ///< mm
        Opt<double> solder_paste_clearance;           ///< mm
        Opt<double> solder_paste_margin_ratio;        ///< Dimensionless
        Opt<bool> use_height_for_length_calcs;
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
        Opt<double> width;   ///< mm
        Opt<double> height;  ///< mm
        Opt<double> drill;   ///< mm
        Json extra = Json::object();

        friend bool operator==(const PadDefaults&, const PadDefaults&) = default;
    };

    /// Text defaults for one layer class, stored flat in `defaults` as
    /// `<layer>_text_size_h`, `<layer>_text_size_v`, `<layer>_text_thickness`,
    /// `<layer>_text_italic` and `<layer>_text_upright`.
    struct TextDefaults {
        Opt<double> size_h;     ///< mm
        Opt<double> size_v;     ///< mm
        Opt<double> thickness;  ///< mm
        Opt<bool> italic;
        Opt<bool> upright;

        friend bool operator==(const TextDefaults&, const TextDefaults&) = default;
    };

    /// `board.design_settings.defaults`.  The members of `zones` and
    /// `dimensions` are not individually named by the specification.
    struct BoardDefaults {
        Opt<double> board_outline_line_width;  ///< mm
        Opt<double> copper_line_width;         ///< mm
        Opt<double> courtyard_line_width;      ///< mm
        Opt<double> fab_line_width;            ///< mm
        Opt<double> other_line_width;          ///< mm
        Opt<double> silk_line_width;           ///< mm
        TextDefaults copper_text;              ///< JSON: copper_text_*
        TextDefaults fab_text;                 ///< JSON: fab_text_*
        TextDefaults other_text;               ///< JSON: other_text_*
        TextDefaults silk_text;                ///< JSON: silk_text_*
        Opt<bool> apply_defaults_to_fp_fields;
        Opt<bool> apply_defaults_to_fp_text;
        Opt<bool> apply_defaults_to_fp_shapes;
        Opt<bool> apply_defaults_to_fp_dimensions;
        Opt<bool> apply_defaults_to_fp_barcodes;
        Opt<PadDefaults> pads;
        Opt<ScalarGroup> zones;       ///< Reals, integer and boolean choices.
        Opt<ScalarGroup> dimensions;  ///< Integer formats, booleans and lengths.
        Json extra = Json::object();

        friend bool operator==(const BoardDefaults&, const BoardDefaults&) = default;
    };

    /// An element of `teardrop_options` / `teardrop_parameters`.  Unknown
    /// members, including unknown `td_*` members of any type, are kept in `extra`.
    struct TeardropOptions {
        Opt<bool> td_onpthpad;
        Opt<bool> td_onsmdpad;
        Opt<bool> td_ontrackend;
        Opt<bool> td_onvia;
        Opt<bool> td_onroundshapesonly;
        Opt<bool> td_allow_use_two_tracks;
        Opt<bool> td_on_pad_in_zone;
        Opt<std::int64_t> td_curve_segcount;
        Opt<double> td_height_ratio;
        Opt<double> td_length_ratio;
        Opt<double> td_maxheight;
        Opt<double> td_maxlen;
        Opt<double> td_width_to_size_filter_ratio;
        Opt<std::string> td_target_name;
        Json extra = Json::object();

        friend bool operator==(const TeardropOptions&, const TeardropOptions&) = default;
    };

    struct TuningPatternDefaults {
        Opt<double> spacing;        ///< mm
        Opt<double> min_amplitude;  ///< mm
        Opt<double> max_amplitude;  ///< mm
        Opt<std::int64_t> corner_radius_percentage;
        Opt<std::int64_t> corner_style;
        Opt<bool> single_sided;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternDefaults&, const TuningPatternDefaults&) = default;
    };

    struct TuningPatternSettings {
        Opt<TuningPatternDefaults> single_track_defaults;
        Opt<TuningPatternDefaults> diff_pair_defaults;
        Opt<TuningPatternDefaults> diff_pair_skew_defaults;
        Json extra = Json::object();

        friend bool operator==(const TuningPatternSettings&, const TuningPatternSettings&) = default;
    };

    /// `board.design_settings`
    struct DesignSettings {
        Opt<Meta> meta;
        Opt<std::vector<double>> track_widths;  ///< mm
        Opt<std::vector<ViaDimension>> via_dimensions;
        Opt<std::vector<DiffPairDimension>> diff_pair_dimensions;
        Opt<Json> drc_exclusions;  ///< Legacy data; retained verbatim.
        Opt<std::map<std::string, Severity>> rule_severities;
        Opt<DesignRules> rules;
        Opt<BoardDefaults> defaults;
        Opt<std::vector<TeardropOptions>> teardrop_options;
        Opt<std::vector<TeardropOptions>> teardrop_parameters;
        Opt<TuningPatternSettings> tuning_pattern_settings;
        Json extra = Json::object();

        friend bool operator==(const DesignSettings&, const DesignSettings&) = default;
    };

    /// `board.layer_presets[]`
    struct LayerPreset {
        Opt<std::string> name;
        Opt<std::int64_t> active_layer;  ///< JSON: activeLayer
        Opt<bool> flip_board;            ///< JSON: flipBoard
        Opt<std::vector<std::int64_t>> layers;
        Opt<StringList> render_layers;  ///< JSON: renderLayers
        Json extra = Json::object();

        friend bool operator==(const LayerPreset&, const LayerPreset&) = default;
    };

    /// `board.viewports[]`
    struct Viewport {
        Opt<std::string> name;
        Opt<double> x;
        Opt<double> y;
        Opt<double> w;
        Opt<double> h;
        Json extra = Json::object();

        friend bool operator==(const Viewport&, const Viewport&) = default;
    };

    /// `board.3dviewports[]`
    struct Viewport3D {
        /// JSON member names of `matrix`, in order (row-major xx..ww).
        static constexpr std::array<std::string_view, 16> matrix_member_names = {"xx", "xy", "xz", "xw", "yx", "yy", "yz", "yw",
                                                                                 "zx", "zy", "zz", "zw", "wx", "wy", "wz", "ww"};

        Opt<std::string> name;
        std::array<Opt<double>, 16> matrix{};
        Json extra = Json::object();

        friend bool operator==(const Viewport3D&, const Viewport3D&) = default;
    };

    /// `board.layer_pairs[]`
    struct LayerPair {
        Opt<std::int64_t> top_layer;     ///< JSON: topLayer
        Opt<std::int64_t> bottom_layer;  ///< JSON: bottomLayer
        Opt<bool> enabled;
        Opt<std::string> name;
        Json extra = Json::object();

        friend bool operator==(const LayerPair&, const LayerPair&) = default;
    };

    /// `board.ipc2581`
    struct Ipc2581Settings {
        Opt<std::string> internal_id;
        Opt<std::string> mpn;
        Opt<std::string> mfg;
        Opt<std::string> distpn;
        Opt<std::string> dist;
        Opt<std::string> bom_rev;
        Opt<std::string> sch_revision;
        Opt<std::string> mode;
        Opt<std::string> sections;
        Opt<std::string> net_names;
        Opt<std::string> ref_des;
        Opt<bool> custom_sections;
        Json extra = Json::object();

        friend bool operator==(const Ipc2581Settings&, const Ipc2581Settings&) = default;
    };

    /// `board.idf_export`
    struct IdfExportSettings {
        Opt<std::int64_t> units;
        Opt<std::int64_t> origin_mode;
        Opt<double> user_origin_x;
        Opt<double> user_origin_y;
        Opt<bool> include_unspecified;
        Opt<bool> include_dnp;
        Opt<bool> calculate_height_from_models;
        Opt<std::string> part_number_field;
        Json extra = Json::object();

        friend bool operator==(const IdfExportSettings&, const IdfExportSettings&) = default;
    };

    /// `board`
    struct BoardSettings {
        Opt<DesignSettings> design_settings;
        Opt<bool> zones_allow_external_fillets;
        Opt<std::vector<LayerPreset>> layer_presets;
        Opt<std::vector<Viewport>> viewports;
        Opt<std::vector<Viewport3D>> viewports_3d;  ///< JSON: 3dviewports
        Opt<std::vector<LayerPair>> layer_pairs;
        Opt<Ipc2581Settings> ipc2581;
        Opt<IdfExportSettings> idf_export;
        Json extra = Json::object();

        friend bool operator==(const BoardSettings&, const BoardSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // PCB editor
    // ---------------------------------------------------------------------------

    struct FindByProperties {
        Opt<StringList> recent_queries;
        Json extra = Json::object();

        friend bool operator==(const FindByProperties&, const FindByProperties&) = default;
    };

    /// `pcbnew.last_paths` (convenience state only).
    struct PcbnewLastPaths {
        Opt<std::string> netlist;
        Opt<std::string> idf;
        Opt<std::string> vrml;
        Opt<std::string> specctra_dsn;
        Opt<std::string> plot;
        Opt<std::string> step;
        Json extra = Json::object();

        friend bool operator==(const PcbnewLastPaths&, const PcbnewLastPaths&) = default;
    };

    struct PcbnewSettings {
        Opt<std::string> page_layout_descr_file;
        Opt<FindByProperties> find_by_properties;
        Opt<PcbnewLastPaths> last_paths;
        Json extra = Json::object();

        friend bool operator==(const PcbnewSettings&, const PcbnewSettings&) = default;
    };

    // ---------------------------------------------------------------------------
    // Document root
    // ---------------------------------------------------------------------------

    /// A `.kicad_pro` document.
    struct Project {
        Opt<Meta> meta;
        Opt<std::vector<LegacyEntry>> sheets;  ///< Legacy; retain, need not create.
        Opt<std::vector<LegacyEntry>> boards;  ///< Legacy; retain, need not create.
        Opt<StringMap> text_variables;
        Opt<LibrarySettings> libraries;
        Opt<CvpcbSettings> cvpcb;
        Opt<SchematicSettings> schematic;
        Opt<ErcSettings> erc;
        Opt<NetSettings> net_settings;
        Opt<ComponentClassSettings> component_class_settings;
        Opt<TuningProfiles> tuning_profiles;
        Opt<Json> time_domain_parameters;  ///< Obsolete; retained verbatim.
        Opt<BoardSettings> board;
        Opt<PcbnewSettings> pcbnew;
        Json extra = Json::object();

        /// A new project containing what a minimal writer emits: `meta` with the
        /// current schema version, empty `text_variables`, and `net_settings`.
        [[nodiscard]] static Project make_new();

        friend bool operator==(const Project&, const Project&) = default;
    };

}  // namespace kicad
