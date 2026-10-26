// JSON -> Project, with validation.
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "detail/reader.hpp"
#include "kicad/io.hpp"
#include "kicad/project.hpp"

namespace kicad {
    namespace {

        using namespace detail;

        // --- shared value parsers ----------------------------------------------------

        const BoolParser boolean{};
        const StringParser any_string{};
        const IntegerParser any_integer{};
        const RealParser any_real{};
        const MetaParser meta{};
        const AnyParser any_json{};
        const UuidParser any_uuid{};
        const auto string_list = array_of(StringParser{});
        const auto severity_map = map_of(SeverityParser{});

        // --- root helpers ------------------------------------------------------------

        struct LegacyEntryParser {
            std::optional<project::LegacyEntry> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (!value.is_array()) {
                    ctx.type_mismatch(path, "a [uuid, name] array", value);
                    return std::nullopt;
                }
                if (value.size() != 2) {
                    ctx.report(ErrorCode::InvalidDimensions, path,
                               "expected a two-element [uuid, name] array, found " + std::to_string(value.size()) + " elements");
                    return std::nullopt;
                }
                auto uuid = any_uuid(ctx, value[0], index_path(path, 0));
                auto name = any_string(ctx, value[1], index_path(path, 1));
                if (!uuid || !name) {
                    return std::nullopt;
                }
                return project::LegacyEntry{std::move(*uuid), std::move(*name)};
            }
        };

        const auto library_settings = object_of<project::LibrarySettings>([](ObjectReader& r, project::LibrarySettings& v) {
            r.optional("pinned_symbol_libs", v.pinned_symbol_libs, string_list);
            r.optional("pinned_footprint_libs", v.pinned_footprint_libs, string_list);
            r.optional("pinned_design_block_libs", v.pinned_design_block_libs, string_list);
        });

        const auto cvpcb_settings = object_of<project::CvpcbSettings>(
            [](ObjectReader& r, project::CvpcbSettings& v) { r.optional("equivalence_files", v.equivalence_files, string_list); });

        // --- schematic ---------------------------------------------------------------

        const auto top_level_sheet = object_of<project::TopLevelSheet>([](ObjectReader& r, project::TopLevelSheet& v) {
            r.optional("uuid", v.uuid, any_uuid);
            r.optional("name", v.name, any_string);
            r.optional("filename", v.filename, any_string);
        });

        const auto field_name_template = object_of<project::FieldNameTemplate>([](ObjectReader& r, project::FieldNameTemplate& v) {
            r.optional("name", v.name, any_string);
            r.optional("visible", v.visible, boolean);
            r.optional("url", v.url, boolean);
        });

        struct FieldNamesParser {
            std::optional<project::FieldNames> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (value.is_string()) {
                    auto legacy = any_string(ctx, value, path);
                    if (!legacy) {
                        return std::nullopt;
                    }
                    return project::FieldNames{std::in_place_index<1>, std::move(*legacy)};
                }
                if (value.is_array()) {
                    auto list = array_of(field_name_template)(ctx, value, path);
                    if (!list) {
                        return std::nullopt;
                    }
                    return project::FieldNames{std::in_place_index<0>, std::move(*list)};
                }
                ctx.type_mismatch(path, "an array or a string", value);
                return std::nullopt;
            }
        };

        const auto schematic_drawing = object_of<project::SchematicDrawing>([](ObjectReader& r, project::SchematicDrawing& v) {
            r.optional("field_names", v.field_names, FieldNamesParser{});
            r.optional("intersheets_ref_show", v.intersheets_ref_show, boolean);
            r.optional("intersheets_ref_own_page", v.intersheets_ref_own_page, boolean);
            r.optional("intersheets_ref_short", v.intersheets_ref_short, boolean);
            r.optional("show_dnp_markers", v.show_dnp_markers, boolean);
            r.optional("dashed_lines_dash_length_ratio", v.dashed_lines_dash_length_ratio, any_real);
            r.optional("dashed_lines_gap_length_ratio", v.dashed_lines_gap_length_ratio, any_real);
            r.optional("default_line_thickness", v.default_line_thickness, any_real);
            r.optional("default_text_size", v.default_text_size, any_real);
            r.optional("text_offset_ratio", v.text_offset_ratio, any_real);
            r.optional("label_size_ratio", v.label_size_ratio, any_real);
            r.optional("overbar_offset_ratio", v.overbar_offset_ratio, any_real);
            r.optional("pin_symbol_size", v.pin_symbol_size, any_real);
            r.optional("junction_size_choice", v.junction_size_choice, any_integer);
            r.optional("hop_over_size_choice", v.hop_over_size_choice, any_integer);
            r.optional("operating_point_overlay_v_precision", v.operating_point_overlay_v_precision, any_integer);
            r.optional("operating_point_overlay_v_range", v.operating_point_overlay_v_range, any_string);
            r.optional("operating_point_overlay_i_precision", v.operating_point_overlay_i_precision, any_integer);
            r.optional("operating_point_overlay_i_range", v.operating_point_overlay_i_range, any_string);
        });

        const auto annotation_settings = object_of<project::AnnotationSettings>([](ObjectReader& r, project::AnnotationSettings& v) {
            r.optional("sort_order", v.sort_order, any_integer);
            r.optional("method", v.method, any_integer);
        });

        const auto symbol_comparison = object_of<project::SymbolComparison>([](ObjectReader& r, project::SymbolComparison& v) {
            r.optional("missing_fields", v.missing_fields, boolean);
            r.optional("extra_fields", v.extra_fields, boolean);
            r.optional("field_texts", v.field_texts, boolean);
            r.optional("field_visibilities", v.field_visibilities, boolean);
            r.optional("field_styles", v.field_styles, boolean);
            r.optional("field_positions", v.field_positions, boolean);
            r.optional("pin_name_number_visibilities", v.pin_name_number_visibilities, boolean);
            r.optional("pin_alt_function_definitions", v.pin_alt_function_definitions, boolean);
            r.optional("exclude_from_board_flags", v.exclude_from_board_flags, boolean);
            r.optional("dnp_flags", v.dnp_flags, boolean);
            r.optional("exclude_from_bom_flags", v.exclude_from_bom_flags, boolean);
            r.optional("exclude_from_position_file_flags", v.exclude_from_position_file_flags, boolean);
        });

        const auto schematic_settings = object_of<project::SchematicSettings>([](ObjectReader& r, project::SchematicSettings& v) {
            r.optional("top_level_sheets", v.top_level_sheets, array_of(top_level_sheet));
            r.optional("drawing", v.drawing, schematic_drawing);
            r.optional("bus_aliases", v.bus_aliases, map_of(array_of(StringParser{.format = StringFormat::NonEmpty}), MapKeys::NonEmpty));
            r.optional("legacy_lib_dir", v.legacy_lib_dir, any_json);
            r.optional("legacy_lib_list", v.legacy_lib_list, any_json);
            r.optional("annotate_start_num", v.annotate_start_num, any_integer);
            r.optional("annotation", v.annotation, annotation_settings);
            r.optional("subpart_id_separator", v.subpart_id_separator, any_integer);
            r.optional("subpart_first_id", v.subpart_first_id, any_integer);
            r.optional("compare_symbols", v.compare_symbols, symbol_comparison);
            r.optional("page_layout_descr_file", v.page_layout_descr_file, any_string);
            r.optional("plot_directory", v.plot_directory, any_string);
            r.optional("bom_export_filename", v.bom_export_filename, any_string);
            r.optional("bom_settings", v.bom_settings, any_json);
            r.optional("bom_presets", v.bom_presets, any_json);
            r.optional("bom_fmt_settings", v.bom_fmt_settings, any_json);
            r.optional("bom_fmt_presets", v.bom_fmt_presets, any_json);
        });

        // --- ERC ---------------------------------------------------------------------

        struct PinMapParser {
            std::optional<project::PinMap> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (!value.is_array()) {
                    ctx.type_mismatch(path, "a 12 by 12 array", value);
                    return std::nullopt;
                }
                if (value.size() != project::pin_type_count) {
                    ctx.report(ErrorCode::InvalidDimensions, path, "pin map must have 12 rows, found " + std::to_string(value.size()));
                    return std::nullopt;
                }
                project::PinMap map{};
                bool ok = true;
                for (std::size_t row = 0; row < project::pin_type_count; ++row) {
                    const Json& cells = value[row];
                    const std::string row_path = index_path(path, row);
                    if (!cells.is_array()) {
                        ctx.type_mismatch(row_path, "an array of 12 integers", cells);
                        return std::nullopt;
                    }
                    if (cells.size() != project::pin_type_count) {
                        ctx.report(ErrorCode::InvalidDimensions, row_path, "pin map row must have 12 columns, found " + std::to_string(cells.size()));
                        return std::nullopt;
                    }
                    for (std::size_t column = 0; column < project::pin_type_count; ++column) {
                        const auto cell = any_integer(ctx, cells[column], index_path(row_path, column));
                        if (ctx.failed()) {
                            return std::nullopt;
                        }
                        if (cell) {
                            map[row][column] = static_cast<project::PinConflict>(*cell);
                        } else {
                            ok = false;
                        }
                    }
                }
                if (!ok) {
                    return std::nullopt;
                }
                return map;
            }
        };

        const auto erc_settings = object_of<project::ErcSettings>([](ObjectReader& r, project::ErcSettings& v) {
            r.optional("meta", v.meta, meta);
            r.optional("rule_severities", v.rule_severities, severity_map);
            r.optional("erc_exclusions", v.erc_exclusions, array_of(any_json));
            r.optional("pin_map", v.pin_map, PinMapParser{});
        });

        // --- net settings ------------------------------------------------------------

        const auto net_class = object_of<project::NetClass>([](ObjectReader& r, project::NetClass& v) {
            r.required("name", v.name, any_string);
            r.optional("priority", v.priority, any_integer);
            r.optional("schematic_color", v.schematic_color, any_string);
            r.optional("pcb_color", v.pcb_color, any_string);
            r.optional("clearance", v.clearance, any_real);
            r.optional("track_width", v.track_width, any_real);
            r.optional("via_diameter", v.via_diameter, any_real);
            r.optional("via_drill", v.via_drill, any_real);
            r.optional("microvia_diameter", v.microvia_diameter, any_real);
            r.optional("microvia_drill", v.microvia_drill, any_real);
            r.optional("diff_pair_width", v.diff_pair_width, any_real);
            r.optional("diff_pair_gap", v.diff_pair_gap, any_real);
            r.optional("diff_pair_via_gap", v.diff_pair_via_gap, any_real);
            r.optional("wire_width", v.wire_width, any_real);
            r.optional("bus_width", v.bus_width, any_real);
            r.optional("line_style", v.line_style, any_integer);
            r.optional("tuning_profile", v.tuning_profile, any_string);
        });

        struct NetClassListParser {
            std::optional<std::vector<project::NetClass>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                auto classes = array_of(net_class)(ctx, value, path);
                if (!classes) {
                    return std::nullopt;
                }
                std::set<std::string> seen;
                std::vector<project::NetClass> unique;
                unique.reserve(classes->size());
                for (auto& cls : *classes) {
                    if (!seen.insert(cls.name).second) {
                        ctx.report(ErrorCode::DuplicateEntry, path, "net class \"" + cls.name + "\" is defined more than once");
                        if (ctx.failed()) {
                            return std::nullopt;
                        }
                        continue;
                    }
                    unique.push_back(std::move(cls));
                }
                return unique;
            }
        };

        const auto netclass_pattern = object_of<project::NetClassPattern>([](ObjectReader& r, project::NetClassPattern& v) {
            r.optional("pattern", v.pattern, any_string);
            r.optional("netclass", v.netclass, any_string);
        });

        /// A net_settings map that may also be `null`, meaning empty.  Sets
        /// `was_null` so the original spelling can be preserved.
        template <class P>
        struct NullableMapParser {
            P map_parser;
            bool& was_null;

            std::optional<parsed_t<P>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (value.is_null()) {
                    was_null = true;
                    return parsed_t<P>{};
                }
                return map_parser(ctx, value, path);
            }
        };

        const auto net_string_map = map_of(any_string);

        const auto net_settings = object_of<project::NetSettings>([](ObjectReader& r, project::NetSettings& v) {
            const auto nullable = [&](std::string_view key, auto& out, const auto& map_parser) {
                bool was_null = false;
                r.optional(key, out, NullableMapParser<std::decay_t<decltype(map_parser)>>{map_parser, was_null});
                if (was_null) {
                    v.null_maps.emplace(key);
                }
            };
            r.optional("meta", v.meta, meta);
            r.optional("classes", v.classes, NetClassListParser{});
            nullable("net_colors", v.net_colors, net_string_map);
            nullable("netclass_assignments", v.netclass_assignments, map_of(string_list));
            r.optional("netclass_patterns", v.netclass_patterns, array_of(netclass_pattern));
            nullable("net_chain_classes", v.net_chain_classes, net_string_map);
            nullable("net_chain_netclasses", v.net_chain_netclasses, net_string_map);
        });

        // --- component classes -------------------------------------------------------

        std::optional<project::ConditionKind> condition_kind_from(std::string_view name) {
            for (const auto kind :
                 {project::ConditionKind::Reference, project::ConditionKind::Footprint, project::ConditionKind::Side, project::ConditionKind::Rotation,
                  project::ConditionKind::FootprintField, project::ConditionKind::Custom, project::ConditionKind::SheetName}) {
                if (to_string(kind) == name) {
                    return kind;
                }
            }
            return std::nullopt;
        }

        const auto condition_body = object_of<project::ComponentClassCondition>([](ObjectReader& r, project::ComponentClassCondition& v) {
            r.optional("primary", v.primary, any_string);
            r.optional("secondary", v.secondary, any_string);
        });

        struct ConditionsParser {
            std::optional<std::vector<project::ComponentClassCondition>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (!value.is_object()) {
                    ctx.type_mismatch(path, "an object", value);
                    return std::nullopt;
                }
                std::vector<project::ComponentClassCondition> out;
                for (const auto& [key, body] : value.items()) {
                    const std::string item_path = child_path(path, key);
                    const auto dash = key.find('-');
                    const std::string_view kind_name = std::string_view(key).substr(0, dash);
                    const std::string suffix = dash == std::string::npos ? std::string() : key.substr(dash + 1);
                    const auto kind = condition_kind_from(kind_name);
                    if (!kind) {
                        ctx.report(ErrorCode::InvalidValue, item_path,
                                   "\"" + std::string(kind_name) +
                                       "\" is not a condition kind (expected REFERENCE, FOOTPRINT, SIDE, ROTATION, "
                                       "FOOTPRINT_FIELD, CUSTOM or SHEET_NAME)");
                    } else if (dash != std::string::npos && !is_decimal_digits(suffix)) {
                        ctx.report(ErrorCode::InvalidValue, item_path, "condition suffix \"" + suffix + "\" must be a decimal number");
                    } else {
                        auto condition = condition_body(ctx, body, item_path);
                        if (condition) {
                            condition->kind = *kind;
                            condition->suffix = suffix;
                            out.push_back(std::move(*condition));
                        }
                    }
                    if (ctx.failed()) {
                        return std::nullopt;
                    }
                }
                return out;
            }
        };

        struct ConditionsOperatorParser {
            std::optional<project::ConditionsOperator> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = any_string(ctx, value, path);
                if (!text) {
                    return std::nullopt;
                }
                if (*text == "ALL") {
                    return project::ConditionsOperator::All;
                }
                if (*text == "ANY") {
                    return project::ConditionsOperator::Any;
                }
                ctx.report(ErrorCode::InvalidValue, path, "\"" + *text + "\" is not a conditions operator (expected \"ALL\" or \"ANY\")");
                return std::nullopt;
            }
        };

        const auto component_class_assignment = object_of<project::ComponentClassAssignment>([](ObjectReader& r, project::ComponentClassAssignment& v) {
            r.optional("component_class", v.component_class, any_string);
            r.optional("conditions_operator", v.conditions_operator, ConditionsOperatorParser{});
            r.optional("conditions", v.conditions, ConditionsParser{});
        });

        const auto sheet_component_classes =
            object_of<project::SheetComponentClasses>([](ObjectReader& r, project::SheetComponentClasses& v) { r.optional("enabled", v.enabled, boolean); });

        const auto component_class_settings = object_of<project::ComponentClassSettings>([](ObjectReader& r, project::ComponentClassSettings& v) {
            r.optional("meta", v.meta, meta);
            r.optional("sheet_component_classes", v.sheet_component_classes, sheet_component_classes);
            r.optional("assignments", v.assignments, array_of(component_class_assignment));
        });

        // --- tuning profiles ---------------------------------------------------------

        struct TuningProfileTypeParser {
            std::optional<project::TuningProfileType> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto raw = any_integer(ctx, value, path);
                if (!raw) {
                    return std::nullopt;
                }
                return static_cast<project::TuningProfileType>(*raw);
            }
        };

        const auto tuning_layer_entry = object_of<project::TuningLayerEntry>([](ObjectReader& r, project::TuningLayerEntry& v) {
            r.optional("signal_layer", v.signal_layer, any_string);
            r.optional("top_reference_layer", v.top_reference_layer, any_string);
            r.optional("bottom_reference_layer", v.bottom_reference_layer, any_string);
            r.optional("width", v.width, any_integer);
            r.optional("diff_pair_gap", v.diff_pair_gap, any_integer);
            r.optional("delay", v.delay, any_integer);
        });

        const auto tuning_via_override = object_of<project::TuningViaOverride>([](ObjectReader& r, project::TuningViaOverride& v) {
            r.optional("signal_layer_from", v.signal_layer_from, any_string);
            r.optional("signal_layer_to", v.signal_layer_to, any_string);
            r.optional("via_layer_from", v.via_layer_from, any_string);
            r.optional("via_layer_to", v.via_layer_to, any_string);
            r.optional("delay", v.delay, any_integer);
        });

        const auto impedance_profile = object_of<project::ImpedanceProfile>([](ObjectReader& r, project::ImpedanceProfile& v) {
            r.optional("profile_name", v.profile_name, any_string);
            r.optional("type", v.type, TuningProfileTypeParser{});
            r.optional("target_impedance", v.target_impedance, any_real);
            r.optional("frequency", v.frequency, any_real);
            r.optional("model_solder_mask", v.model_solder_mask, boolean);
            r.optional("enable_time_domain_tuning", v.enable_time_domain_tuning, boolean);
            r.optional("via_prop_delay", v.via_prop_delay, any_integer);
            r.optional("net_chain_bridge_prop_delay", v.net_chain_bridge_prop_delay, any_integer);
            r.optional("layer_entries", v.layer_entries, array_of(tuning_layer_entry));
            r.optional("via_overrides", v.via_overrides, array_of(tuning_via_override));
        });

        const auto tuning_profiles = object_of<project::TuningProfiles>([](ObjectReader& r, project::TuningProfiles& v) {
            r.optional("meta", v.meta, meta);
            r.optional("tuning_profiles_impedance_geometric", v.tuning_profiles_impedance_geometric, array_of(impedance_profile));
        });

        // --- board -------------------------------------------------------------------

        const auto via_dimension = object_of<project::ViaDimension>([](ObjectReader& r, project::ViaDimension& v) {
            r.optional("diameter", v.diameter, any_real);
            r.optional("drill", v.drill, any_real);
        });

        const auto diff_pair_dimension = object_of<project::DiffPairDimension>([](ObjectReader& r, project::DiffPairDimension& v) {
            r.optional("width", v.width, any_real);
            r.optional("gap", v.gap, any_real);
            r.optional("via_gap", v.via_gap, any_real);
        });

        const auto design_rules = object_of<project::DesignRules>([](ObjectReader& r, project::DesignRules& v) {
            // min_resolved_spokes is claimed first so that the "min_" prefix rule
            // below does not treat it as a millimetre limit.
            r.optional("min_resolved_spokes", v.min_resolved_spokes, any_integer);
            r.optional("max_error", v.max_error, any_real);
            r.optional("solder_mask_clearance", v.solder_mask_clearance, any_real);
            r.optional("solder_mask_min_width", v.solder_mask_min_width, any_real);
            r.optional("solder_mask_to_copper_clearance", v.solder_mask_to_copper_clearance, any_real);
            r.optional("solder_paste_clearance", v.solder_paste_clearance, any_real);
            r.optional("solder_paste_margin_ratio", v.solder_paste_margin_ratio, any_real);
            r.optional("use_height_for_length_calcs", v.use_height_for_length_calcs, boolean);
            r.prefixed("min_", v.min_limits, any_real);
        });

        const auto scalar_group = object_of<project::ScalarGroup>([](ObjectReader& r, project::ScalarGroup& v) { r.remaining(v.values, ScalarParser{}); });

        const auto pad_defaults = object_of<project::PadDefaults>([](ObjectReader& r, project::PadDefaults& v) {
            r.optional("width", v.width, any_real);
            r.optional("height", v.height, any_real);
            r.optional("drill", v.drill, any_real);
        });

        void read_text_defaults(ObjectReader& r, std::string_view layer, project::TextDefaults& t) {
            const std::string prefix = std::string(layer) + "_text_";
            r.optional(prefix + "size_h", t.size_h, any_real);
            r.optional(prefix + "size_v", t.size_v, any_real);
            r.optional(prefix + "thickness", t.thickness, any_real);
            r.optional(prefix + "italic", t.italic, boolean);
            r.optional(prefix + "upright", t.upright, boolean);
        }

        const auto board_defaults = object_of<project::BoardDefaults>([](ObjectReader& r, project::BoardDefaults& v) {
            r.optional("board_outline_line_width", v.board_outline_line_width, any_real);
            r.optional("copper_line_width", v.copper_line_width, any_real);
            r.optional("courtyard_line_width", v.courtyard_line_width, any_real);
            r.optional("fab_line_width", v.fab_line_width, any_real);
            r.optional("other_line_width", v.other_line_width, any_real);
            r.optional("silk_line_width", v.silk_line_width, any_real);
            read_text_defaults(r, "copper", v.copper_text);
            read_text_defaults(r, "fab", v.fab_text);
            read_text_defaults(r, "other", v.other_text);
            read_text_defaults(r, "silk", v.silk_text);
            r.optional("apply_defaults_to_fp_fields", v.apply_defaults_to_fp_fields, boolean);
            r.optional("apply_defaults_to_fp_text", v.apply_defaults_to_fp_text, boolean);
            r.optional("apply_defaults_to_fp_shapes", v.apply_defaults_to_fp_shapes, boolean);
            r.optional("apply_defaults_to_fp_dimensions", v.apply_defaults_to_fp_dimensions, boolean);
            r.optional("apply_defaults_to_fp_barcodes", v.apply_defaults_to_fp_barcodes, boolean);
            r.optional("pads", v.pads, pad_defaults);
            r.optional("zones", v.zones, scalar_group);
            r.optional("dimensions", v.dimensions, scalar_group);
        });

        const auto teardrop_options = object_of<project::TeardropOptions>([](ObjectReader& r, project::TeardropOptions& v) {
            r.optional("td_onpthpad", v.td_onpthpad, boolean);
            r.optional("td_onsmdpad", v.td_onsmdpad, boolean);
            r.optional("td_ontrackend", v.td_ontrackend, boolean);
            r.optional("td_onvia", v.td_onvia, boolean);
            r.optional("td_onroundshapesonly", v.td_onroundshapesonly, boolean);
            r.optional("td_allow_use_two_tracks", v.td_allow_use_two_tracks, boolean);
            r.optional("td_on_pad_in_zone", v.td_on_pad_in_zone, boolean);
            r.optional("td_curve_segcount", v.td_curve_segcount, any_integer);
            r.optional("td_height_ratio", v.td_height_ratio, any_real);
            r.optional("td_length_ratio", v.td_length_ratio, any_real);
            r.optional("td_maxheight", v.td_maxheight, any_real);
            r.optional("td_maxlen", v.td_maxlen, any_real);
            r.optional("td_width_to_size_filter_ratio", v.td_width_to_size_filter_ratio, any_real);
            r.optional("td_target_name", v.td_target_name, any_string);
        });

        const auto tuning_pattern_defaults = object_of<project::TuningPatternDefaults>([](ObjectReader& r, project::TuningPatternDefaults& v) {
            r.optional("spacing", v.spacing, any_real);
            r.optional("min_amplitude", v.min_amplitude, any_real);
            r.optional("max_amplitude", v.max_amplitude, any_real);
            r.optional("corner_radius_percentage", v.corner_radius_percentage, any_integer);
            r.optional("corner_style", v.corner_style, any_integer);
            r.optional("single_sided", v.single_sided, boolean);
        });

        const auto tuning_pattern_settings = object_of<project::TuningPatternSettings>([](ObjectReader& r, project::TuningPatternSettings& v) {
            r.optional("single_track_defaults", v.single_track_defaults, tuning_pattern_defaults);
            r.optional("diff_pair_defaults", v.diff_pair_defaults, tuning_pattern_defaults);
            r.optional("diff_pair_skew_defaults", v.diff_pair_skew_defaults, tuning_pattern_defaults);
        });

        const auto design_settings = object_of<project::DesignSettings>([](ObjectReader& r, project::DesignSettings& v) {
            r.optional("meta", v.meta, meta);
            r.optional("track_widths", v.track_widths, array_of(any_real));
            r.optional("via_dimensions", v.via_dimensions, array_of(via_dimension));
            r.optional("diff_pair_dimensions", v.diff_pair_dimensions, array_of(diff_pair_dimension));
            r.optional("drc_exclusions", v.drc_exclusions, any_json);
            r.optional("rule_severities", v.rule_severities, severity_map);
            r.optional("rules", v.rules, design_rules);
            r.optional("defaults", v.defaults, board_defaults);
            r.optional("teardrop_options", v.teardrop_options, array_of(teardrop_options));
            r.optional("teardrop_parameters", v.teardrop_parameters, array_of(teardrop_options));
            r.optional("tuning_pattern_settings", v.tuning_pattern_settings, tuning_pattern_settings);
        });

        const auto layer_preset = object_of<project::LayerPreset>([](ObjectReader& r, project::LayerPreset& v) {
            r.optional("name", v.name, any_string);
            r.optional("activeLayer", v.active_layer, any_integer);
            r.optional("flipBoard", v.flip_board, boolean);
            r.optional("layers", v.layers, array_of(any_integer));
            r.optional("renderLayers", v.render_layers, string_list);
        });

        const auto viewport = object_of<project::Viewport>([](ObjectReader& r, project::Viewport& v) {
            r.optional("name", v.name, any_string);
            r.optional("x", v.x, any_real);
            r.optional("y", v.y, any_real);
            r.optional("w", v.w, any_real);
            r.optional("h", v.h, any_real);
        });

        const auto viewport_3d = object_of<project::Viewport3D>([](ObjectReader& r, project::Viewport3D& v) {
            r.optional("name", v.name, any_string);
            for (std::size_t i = 0; i < project::Viewport3D::matrix_member_names.size(); ++i) {
                r.optional(project::Viewport3D::matrix_member_names[i], v.matrix[i], any_real);
            }
        });

        const auto layer_pair = object_of<project::LayerPair>([](ObjectReader& r, project::LayerPair& v) {
            r.optional("topLayer", v.top_layer, any_integer);
            r.optional("bottomLayer", v.bottom_layer, any_integer);
            r.optional("enabled", v.enabled, boolean);
            r.optional("name", v.name, any_string);
        });

        const auto ipc2581_settings = object_of<project::Ipc2581Settings>([](ObjectReader& r, project::Ipc2581Settings& v) {
            r.optional("internal_id", v.internal_id, any_string);
            r.optional("mpn", v.mpn, any_string);
            r.optional("mfg", v.mfg, any_string);
            r.optional("distpn", v.distpn, any_string);
            r.optional("dist", v.dist, any_string);
            r.optional("bom_rev", v.bom_rev, any_string);
            r.optional("sch_revision", v.sch_revision, any_string);
            r.optional("mode", v.mode, any_string);
            r.optional("sections", v.sections, any_string);
            r.optional("net_names", v.net_names, any_string);
            r.optional("ref_des", v.ref_des, any_string);
            r.optional("custom_sections", v.custom_sections, boolean);
        });

        const auto idf_export_settings = object_of<project::IdfExportSettings>([](ObjectReader& r, project::IdfExportSettings& v) {
            r.optional("units", v.units, any_integer);
            r.optional("origin_mode", v.origin_mode, any_integer);
            r.optional("user_origin_x", v.user_origin_x, any_real);
            r.optional("user_origin_y", v.user_origin_y, any_real);
            r.optional("include_unspecified", v.include_unspecified, boolean);
            r.optional("include_dnp", v.include_dnp, boolean);
            r.optional("calculate_height_from_models", v.calculate_height_from_models, boolean);
            r.optional("part_number_field", v.part_number_field, any_string);
        });

        const auto board_settings = object_of<project::BoardSettings>([](ObjectReader& r, project::BoardSettings& v) {
            r.optional("design_settings", v.design_settings, design_settings);
            r.optional("zones_allow_external_fillets", v.zones_allow_external_fillets, boolean);
            r.optional("layer_presets", v.layer_presets, array_of(layer_preset));
            r.optional("viewports", v.viewports, array_of(viewport));
            r.optional("3dviewports", v.viewports_3d, array_of(viewport_3d));
            r.optional("layer_pairs", v.layer_pairs, array_of(layer_pair));
            r.optional("ipc2581", v.ipc2581, ipc2581_settings);
            r.optional("idf_export", v.idf_export, idf_export_settings);
        });

        // --- pcbnew ------------------------------------------------------------------

        const auto find_by_properties = object_of<project::FindByProperties>(
            [](ObjectReader& r, project::FindByProperties& v) { r.optional("recent_queries", v.recent_queries, string_list); });

        const auto pcbnew_last_paths = object_of<project::PcbnewLastPaths>([](ObjectReader& r, project::PcbnewLastPaths& v) {
            r.optional("netlist", v.netlist, any_string);
            r.optional("idf", v.idf, any_string);
            r.optional("vrml", v.vrml, any_string);
            r.optional("specctra_dsn", v.specctra_dsn, any_string);
            r.optional("plot", v.plot, any_string);
            r.optional("step", v.step, any_string);
        });

        const auto pcbnew_settings = object_of<project::PcbnewSettings>([](ObjectReader& r, project::PcbnewSettings& v) {
            r.optional("page_layout_descr_file", v.page_layout_descr_file, any_string);
            r.optional("find_by_properties", v.find_by_properties, find_by_properties);
            r.optional("last_paths", v.last_paths, pcbnew_last_paths);
        });

        // --- root --------------------------------------------------------------------

        const auto project_document = object_of<Project>([](ObjectReader& r, Project& v) {
            r.optional("meta", v.meta(), meta);
            r.optional("sheets", v.sheets(), array_of(LegacyEntryParser{}));
            r.optional("boards", v.boards(), array_of(LegacyEntryParser{}));
            r.optional("text_variables", v.text_variables(), map_of(any_string));
            r.optional("libraries", v.libraries(), library_settings);
            r.optional("cvpcb", v.cvpcb(), cvpcb_settings);
            r.optional("schematic", v.schematic(), schematic_settings);
            r.optional("erc", v.erc(), erc_settings);
            r.optional("net_settings", v.net_settings(), net_settings);
            r.optional("component_class_settings", v.component_class_settings(), component_class_settings);
            r.optional("tuning_profiles", v.tuning_profiles(), tuning_profiles);
            r.optional("time_domain_parameters", v.time_domain_parameters(), AnyObjectParser{});
            r.optional("board", v.board(), board_settings);
            r.optional("pcbnew", v.pcbnew(), pcbnew_settings);
        });

    }  // namespace

    Result<ReadResult<Project>> project_from_json(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, display_path("") + ": expected an object, found " + describe(document)});
        }
        ParseContext ctx(options.validation);
        auto parsed = project_document(ctx, document, "");
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        // The root object can only be rejected through a reported problem,
        // which in strict mode is caught above.
        return ReadResult<Project>{std::move(parsed).value_or(blank<Project>()), ctx.take_diagnostics()};
    }

}  // namespace kicad
