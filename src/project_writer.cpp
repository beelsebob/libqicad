// Project -> JSON.
#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <variant>

#include "detail/writer.hpp"
#include "kicad/io.hpp"
#include "kicad/project.hpp"

// Encoders live in kicad::detail (the namespace of WriteContext) so that the
// container templates in writer.hpp find them through argument-dependent
// lookup.  They are given internal linkage with `static`.
namespace kicad::detail {

    static Json encode(WriteContext& ctx, const std::string& path, const project::LegacyEntry& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::CvpcbSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TopLevelSheet& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::FieldNameTemplate& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::FieldNames& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicDrawing& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::AnnotationSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SymbolComparison& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, project::PinConflict v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ErcSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::NetClass& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::NetClassPattern& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::NetSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, project::ConditionsOperator v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ComponentClassAssignment& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SheetComponentClasses& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ComponentClassSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, project::TuningProfileType v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningLayerEntry& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningViaOverride& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ImpedanceProfile& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningProfiles& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ViaDimension& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::DiffPairDimension& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignRules& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ScalarGroup& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::PadDefaults& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::BoardDefaults& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TeardropOptions& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningPatternDefaults& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningPatternSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::LayerPreset& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::Viewport& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::Viewport3D& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::LayerPair& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::Ipc2581Settings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::IdfExportSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::BoardSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::FindByProperties& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::PcbnewLastPaths& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::PcbnewSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const Project& v);

    // --- root helpers ------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::LegacyEntry& v) {
        return Json::array({encode(ctx, index_path(path, 0), v.uuid), encode(ctx, index_path(path, 1), v.name)});
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("pinned_symbol_libs", v.pinned_symbol_libs);
        w.optional("pinned_footprint_libs", v.pinned_footprint_libs);
        w.optional("pinned_design_block_libs", v.pinned_design_block_libs);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::CvpcbSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("equivalence_files", v.equivalence_files);
        return w.take();
    }

    // --- schematic ---------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::TopLevelSheet& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("uuid", v.uuid);
        w.optional("name", v.name);
        w.optional("filename", v.filename);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::FieldNameTemplate& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        w.optional("visible", v.visible);
        w.optional("url", v.url);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::FieldNames& v) {
        return std::visit([&](const auto& alternative) { return encode(ctx, path, alternative); }, v);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicDrawing& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("field_names", v.field_names);
        w.optional("intersheets_ref_show", v.intersheets_ref_show);
        w.optional("intersheets_ref_own_page", v.intersheets_ref_own_page);
        w.optional("intersheets_ref_short", v.intersheets_ref_short);
        w.optional("show_dnp_markers", v.show_dnp_markers);
        w.optional("dashed_lines_dash_length_ratio", v.dashed_lines_dash_length_ratio);
        w.optional("dashed_lines_gap_length_ratio", v.dashed_lines_gap_length_ratio);
        w.optional("default_line_thickness", v.default_line_thickness);
        w.optional("default_text_size", v.default_text_size);
        w.optional("text_offset_ratio", v.text_offset_ratio);
        w.optional("label_size_ratio", v.label_size_ratio);
        w.optional("overbar_offset_ratio", v.overbar_offset_ratio);
        w.optional("pin_symbol_size", v.pin_symbol_size);
        w.optional("junction_size_choice", v.junction_size_choice);
        w.optional("hop_over_size_choice", v.hop_over_size_choice);
        w.optional("operating_point_overlay_v_precision", v.operating_point_overlay_v_precision);
        w.optional("operating_point_overlay_v_range", v.operating_point_overlay_v_range);
        w.optional("operating_point_overlay_i_precision", v.operating_point_overlay_i_precision);
        w.optional("operating_point_overlay_i_range", v.operating_point_overlay_i_range);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::AnnotationSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("sort_order", v.sort_order);
        w.optional("method", v.method);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SymbolComparison& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("missing_fields", v.missing_fields);
        w.optional("extra_fields", v.extra_fields);
        w.optional("field_texts", v.field_texts);
        w.optional("field_visibilities", v.field_visibilities);
        w.optional("field_styles", v.field_styles);
        w.optional("field_positions", v.field_positions);
        w.optional("pin_name_number_visibilities", v.pin_name_number_visibilities);
        w.optional("pin_alt_function_definitions", v.pin_alt_function_definitions);
        w.optional("exclude_from_board_flags", v.exclude_from_board_flags);
        w.optional("dnp_flags", v.dnp_flags);
        w.optional("exclude_from_bom_flags", v.exclude_from_bom_flags);
        w.optional("exclude_from_position_file_flags", v.exclude_from_position_file_flags);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("top_level_sheets", v.top_level_sheets);
        w.optional("drawing", v.drawing);
        w.optional("bus_aliases", v.bus_aliases);
        w.optional("legacy_lib_dir", v.legacy_lib_dir);
        w.optional("legacy_lib_list", v.legacy_lib_list);
        w.optional("annotate_start_num", v.annotate_start_num);
        w.optional("annotation", v.annotation);
        w.optional("subpart_id_separator", v.subpart_id_separator);
        w.optional("subpart_first_id", v.subpart_first_id);
        w.optional("compare_symbols", v.compare_symbols);
        w.optional("page_layout_descr_file", v.page_layout_descr_file);
        w.optional("plot_directory", v.plot_directory);
        w.optional("bom_export_filename", v.bom_export_filename);
        w.optional("bom_settings", v.bom_settings);
        w.optional("bom_presets", v.bom_presets);
        w.optional("bom_fmt_settings", v.bom_fmt_settings);
        w.optional("bom_fmt_presets", v.bom_fmt_presets);
        return w.take();
    }

    // --- ERC ---------------------------------------------------------------------

    // Numeric enumerations are written as their underlying value, including
    // values outside the defined set that were retained when reading.
    static Json encode(WriteContext&, const std::string&, project::PinConflict v) {
        return static_cast<std::int64_t>(v);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ErcSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.meta);
        w.optional("rule_severities", v.rule_severities);
        w.optional("erc_exclusions", v.erc_exclusions);
        w.optional("pin_map", v.pin_map);
        return w.take();
    }

    // --- net settings ------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::NetClass& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.required("name", v.name);
        w.optional("priority", v.priority);
        w.optional("schematic_color", v.schematic_color);
        w.optional("pcb_color", v.pcb_color);
        w.optional("clearance", v.clearance);
        w.optional("track_width", v.track_width);
        w.optional("via_diameter", v.via_diameter);
        w.optional("via_drill", v.via_drill);
        w.optional("microvia_diameter", v.microvia_diameter);
        w.optional("microvia_drill", v.microvia_drill);
        w.optional("diff_pair_width", v.diff_pair_width);
        w.optional("diff_pair_gap", v.diff_pair_gap);
        w.optional("diff_pair_via_gap", v.diff_pair_via_gap);
        w.optional("wire_width", v.wire_width);
        w.optional("bus_width", v.bus_width);
        w.optional("line_style", v.line_style);
        w.optional("tuning_profile", v.tuning_profile);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::NetClassPattern& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("pattern", v.pattern);
        w.optional("netclass", v.netclass);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::NetSettings& v) {
        for (const auto& name : v.null_maps) {
            if (std::ranges::find(project::NetSettings::nullable_maps, name) == project::NetSettings::nullable_maps.end()) {
                ctx.fail(ErrorCode::InvalidValue, child_path(path, name),
                         "null_maps may only name net_colors, netclass_assignments, net_chain_classes or "
                         "net_chain_netclasses");
            }
        }
        ObjectWriter w(ctx, path, v.extra);
        // A map read as null stays null until it gains entries.
        const auto nullable = [&](std::string_view key, const auto& map) {
            if (map && map->empty() && v.null_maps.contains(std::string(key))) {
                w.required(key, Json(nullptr));
            } else {
                w.optional(key, map);
            }
        };
        w.optional("meta", v.meta);
        w.optional("classes", v.classes);
        nullable("net_colors", v.net_colors);
        nullable("netclass_assignments", v.netclass_assignments);
        w.optional("netclass_patterns", v.netclass_patterns);
        nullable("net_chain_classes", v.net_chain_classes);
        nullable("net_chain_netclasses", v.net_chain_netclasses);
        return w.take();
    }

    // --- component classes -------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, project::ConditionsOperator v) {
        switch (v) {
            case project::ConditionsOperator::All:
                return "ALL";
            case project::ConditionsOperator::Any:
                return "ANY";
        }
        ctx.fail(ErrorCode::InvalidValue, path, "conditions operator enumerator has no JSON representation");
        return nullptr;
    }

    static Json encode_conditions(WriteContext& ctx, const std::string& path, const std::vector<project::ComponentClassCondition>& conditions) {
        Json out = Json::object();
        for (const auto& condition : conditions) {
            const std::string key = condition.key();
            const std::string item_path = child_path(path, key);
            if (to_string(condition.kind).empty()) {
                ctx.fail(ErrorCode::InvalidValue, path, "condition kind enumerator has no JSON representation");
                continue;
            }
            if (!condition.suffix.empty() && !is_decimal_digits(condition.suffix)) {
                ctx.fail(ErrorCode::InvalidValue, item_path, "condition suffix \"" + condition.suffix + "\" must be a decimal number");
                continue;
            }
            if (out.contains(key)) {
                ctx.fail(ErrorCode::DuplicateEntry, item_path, "condition \"" + key + "\" appears more than once; give duplicates distinct suffixes");
                continue;
            }
            ObjectWriter w(ctx, item_path, condition.extra);
            w.optional("primary", condition.primary);
            w.optional("secondary", condition.secondary);
            out[key] = w.take();
        }
        return out;
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ComponentClassAssignment& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("component_class", v.component_class);
        w.optional("conditions_operator", v.conditions_operator);
        if (v.conditions) {
            w.required("conditions", encode_conditions(ctx, child_path(path, "conditions"), *v.conditions));
        }
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SheetComponentClasses& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("enabled", v.enabled);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ComponentClassSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.meta);
        w.optional("sheet_component_classes", v.sheet_component_classes);
        w.optional("assignments", v.assignments);
        return w.take();
    }

    // --- tuning profiles ---------------------------------------------------------

    static Json encode(WriteContext&, const std::string&, project::TuningProfileType v) {
        return static_cast<std::int64_t>(v);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningLayerEntry& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("signal_layer", v.signal_layer);
        w.optional("top_reference_layer", v.top_reference_layer);
        w.optional("bottom_reference_layer", v.bottom_reference_layer);
        w.optional("width", v.width);
        w.optional("diff_pair_gap", v.diff_pair_gap);
        w.optional("delay", v.delay);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningViaOverride& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("signal_layer_from", v.signal_layer_from);
        w.optional("signal_layer_to", v.signal_layer_to);
        w.optional("via_layer_from", v.via_layer_from);
        w.optional("via_layer_to", v.via_layer_to);
        w.optional("delay", v.delay);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ImpedanceProfile& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("profile_name", v.profile_name);
        w.optional("type", v.type);
        w.optional("target_impedance", v.target_impedance);
        w.optional("frequency", v.frequency);
        w.optional("model_solder_mask", v.model_solder_mask);
        w.optional("enable_time_domain_tuning", v.enable_time_domain_tuning);
        w.optional("via_prop_delay", v.via_prop_delay);
        w.optional("net_chain_bridge_prop_delay", v.net_chain_bridge_prop_delay);
        w.optional("layer_entries", v.layer_entries);
        w.optional("via_overrides", v.via_overrides);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningProfiles& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.meta);
        w.optional("tuning_profiles_impedance_geometric", v.tuning_profiles_impedance_geometric);
        return w.take();
    }

    // --- board -------------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::ViaDimension& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("diameter", v.diameter);
        w.optional("drill", v.drill);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DiffPairDimension& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("width", v.width);
        w.optional("gap", v.gap);
        w.optional("via_gap", v.via_gap);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignRules& v) {
        for (const auto& [key, limit] : v.min_limits) {
            if (!key.starts_with("min_") || key == "min_resolved_spokes") {
                ctx.fail(ErrorCode::InvalidValue, child_path(path, key),
                         "min_limits keys must begin with \"min_\" (and min_resolved_spokes has its own member)");
            }
        }
        ObjectWriter w(ctx, path, v.extra);
        w.entries(v.min_limits);
        w.optional("min_resolved_spokes", v.min_resolved_spokes);
        w.optional("max_error", v.max_error);
        w.optional("solder_mask_clearance", v.solder_mask_clearance);
        w.optional("solder_mask_min_width", v.solder_mask_min_width);
        w.optional("solder_mask_to_copper_clearance", v.solder_mask_to_copper_clearance);
        w.optional("solder_paste_clearance", v.solder_paste_clearance);
        w.optional("solder_paste_margin_ratio", v.solder_paste_margin_ratio);
        w.optional("use_height_for_length_calcs", v.use_height_for_length_calcs);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ScalarGroup& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.entries(v.values);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::PadDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("width", v.width);
        w.optional("height", v.height);
        w.optional("drill", v.drill);
        return w.take();
    }

    static void write_text_defaults(ObjectWriter& w, std::string_view layer, const project::TextDefaults& t) {
        const std::string prefix = std::string(layer) + "_text_";
        w.optional(prefix + "size_h", t.size_h);
        w.optional(prefix + "size_v", t.size_v);
        w.optional(prefix + "thickness", t.thickness);
        w.optional(prefix + "italic", t.italic);
        w.optional(prefix + "upright", t.upright);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::BoardDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("board_outline_line_width", v.board_outline_line_width);
        w.optional("copper_line_width", v.copper_line_width);
        w.optional("courtyard_line_width", v.courtyard_line_width);
        w.optional("fab_line_width", v.fab_line_width);
        w.optional("other_line_width", v.other_line_width);
        w.optional("silk_line_width", v.silk_line_width);
        write_text_defaults(w, "copper", v.copper_text);
        write_text_defaults(w, "fab", v.fab_text);
        write_text_defaults(w, "other", v.other_text);
        write_text_defaults(w, "silk", v.silk_text);
        w.optional("apply_defaults_to_fp_fields", v.apply_defaults_to_fp_fields);
        w.optional("apply_defaults_to_fp_text", v.apply_defaults_to_fp_text);
        w.optional("apply_defaults_to_fp_shapes", v.apply_defaults_to_fp_shapes);
        w.optional("apply_defaults_to_fp_dimensions", v.apply_defaults_to_fp_dimensions);
        w.optional("apply_defaults_to_fp_barcodes", v.apply_defaults_to_fp_barcodes);
        w.optional("pads", v.pads);
        w.optional("zones", v.zones);
        w.optional("dimensions", v.dimensions);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TeardropOptions& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("td_onpthpad", v.td_onpthpad);
        w.optional("td_onsmdpad", v.td_onsmdpad);
        w.optional("td_ontrackend", v.td_ontrackend);
        w.optional("td_onvia", v.td_onvia);
        w.optional("td_onroundshapesonly", v.td_onroundshapesonly);
        w.optional("td_allow_use_two_tracks", v.td_allow_use_two_tracks);
        w.optional("td_on_pad_in_zone", v.td_on_pad_in_zone);
        w.optional("td_curve_segcount", v.td_curve_segcount);
        w.optional("td_height_ratio", v.td_height_ratio);
        w.optional("td_length_ratio", v.td_length_ratio);
        w.optional("td_maxheight", v.td_maxheight);
        w.optional("td_maxlen", v.td_maxlen);
        w.optional("td_width_to_size_filter_ratio", v.td_width_to_size_filter_ratio);
        w.optional("td_target_name", v.td_target_name);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningPatternDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("spacing", v.spacing);
        w.optional("min_amplitude", v.min_amplitude);
        w.optional("max_amplitude", v.max_amplitude);
        w.optional("corner_radius_percentage", v.corner_radius_percentage);
        w.optional("corner_style", v.corner_style);
        w.optional("single_sided", v.single_sided);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningPatternSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("single_track_defaults", v.single_track_defaults);
        w.optional("diff_pair_defaults", v.diff_pair_defaults);
        w.optional("diff_pair_skew_defaults", v.diff_pair_skew_defaults);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.meta);
        w.optional("track_widths", v.track_widths);
        w.optional("via_dimensions", v.via_dimensions);
        w.optional("diff_pair_dimensions", v.diff_pair_dimensions);
        w.optional("drc_exclusions", v.drc_exclusions);
        w.optional("rule_severities", v.rule_severities);
        w.optional("rules", v.rules);
        w.optional("defaults", v.defaults);
        w.optional("teardrop_options", v.teardrop_options);
        w.optional("teardrop_parameters", v.teardrop_parameters);
        w.optional("tuning_pattern_settings", v.tuning_pattern_settings);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LayerPreset& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        w.optional("activeLayer", v.active_layer);
        w.optional("flipBoard", v.flip_board);
        w.optional("layers", v.layers);
        w.optional("renderLayers", v.render_layers);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::Viewport& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        w.optional("x", v.x);
        w.optional("y", v.y);
        w.optional("w", v.w);
        w.optional("h", v.h);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::Viewport3D& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        for (std::size_t i = 0; i < project::Viewport3D::matrix_member_names.size(); ++i) {
            w.optional(project::Viewport3D::matrix_member_names[i], v.matrix[i]);
        }
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LayerPair& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("topLayer", v.top_layer);
        w.optional("bottomLayer", v.bottom_layer);
        w.optional("enabled", v.enabled);
        w.optional("name", v.name);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::Ipc2581Settings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("internal_id", v.internal_id);
        w.optional("mpn", v.mpn);
        w.optional("mfg", v.mfg);
        w.optional("distpn", v.distpn);
        w.optional("dist", v.dist);
        w.optional("bom_rev", v.bom_rev);
        w.optional("sch_revision", v.sch_revision);
        w.optional("mode", v.mode);
        w.optional("sections", v.sections);
        w.optional("net_names", v.net_names);
        w.optional("ref_des", v.ref_des);
        w.optional("custom_sections", v.custom_sections);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::IdfExportSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("units", v.units);
        w.optional("origin_mode", v.origin_mode);
        w.optional("user_origin_x", v.user_origin_x);
        w.optional("user_origin_y", v.user_origin_y);
        w.optional("include_unspecified", v.include_unspecified);
        w.optional("include_dnp", v.include_dnp);
        w.optional("calculate_height_from_models", v.calculate_height_from_models);
        w.optional("part_number_field", v.part_number_field);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::BoardSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("design_settings", v.design_settings);
        w.optional("zones_allow_external_fillets", v.zones_allow_external_fillets);
        w.optional("layer_presets", v.layer_presets);
        w.optional("viewports", v.viewports);
        w.optional("3dviewports", v.viewports_3d);
        w.optional("layer_pairs", v.layer_pairs);
        w.optional("ipc2581", v.ipc2581);
        w.optional("idf_export", v.idf_export);
        return w.take();
    }

    // --- pcbnew ------------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::FindByProperties& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("recent_queries", v.recent_queries);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::PcbnewLastPaths& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("netlist", v.netlist);
        w.optional("idf", v.idf);
        w.optional("vrml", v.vrml);
        w.optional("specctra_dsn", v.specctra_dsn);
        w.optional("plot", v.plot);
        w.optional("step", v.step);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::PcbnewSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("page_layout_descr_file", v.page_layout_descr_file);
        w.optional("find_by_properties", v.find_by_properties);
        w.optional("last_paths", v.last_paths);
        return w.take();
    }

    // --- root --------------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const Project& v) {
        ObjectWriter w(ctx, path, v.extra());
        w.optional("meta", v.meta());
        w.optional("sheets", v.sheets());
        w.optional("boards", v.boards());
        w.optional("text_variables", v.text_variables());
        w.optional("libraries", v.libraries());
        w.optional("cvpcb", v.cvpcb());
        w.optional("schematic", v.schematic());
        w.optional("erc", v.erc());
        w.optional("net_settings", v.net_settings());
        w.optional("component_class_settings", v.component_class_settings());
        w.optional("tuning_profiles", v.tuning_profiles());
        w.optional("time_domain_parameters", v.time_domain_parameters());
        w.optional("board", v.board());
        w.optional("pcbnew", v.pcbnew());
        return w.take();
    }

    /// Versioned setting groups: (JSON Pointer of the group's meta, supported version).
    struct GroupVersion {
        const std::optional<Meta>& meta;
        std::string_view pointer;
        std::int64_t supported;
    };

    static std::vector<GroupVersion> group_versions(const Project& p) {
        static const std::optional<Meta> none;
        const auto meta_of = [](const auto& group) -> const std::optional<Meta>& {
            return group ? group->meta : none;
        };
        const std::optional<Meta>& design = p.board() && p.board()->design_settings ? p.board()->design_settings->meta : none;
        return {
            {meta_of(p.net_settings()), "/net_settings/meta", project::versions::net_settings},
            {design, "/board/design_settings/meta", project::versions::design_settings},
            {meta_of(p.erc()), "/erc/meta", project::versions::erc},
            {meta_of(p.tuning_profiles()), "/tuning_profiles/meta", project::versions::tuning_profiles},
            {meta_of(p.component_class_settings()), "/component_class_settings/meta", project::versions::component_class_settings},
        };
    }

    /// Encode with version handling; returns the document or the first hard error.
    static Result<Json> build_document(const Project& project, bool allow_downgrade) {
        if (auto error = check_version(project.meta(), project::versions::current, "/meta/version", allow_downgrade)) {
            return std::unexpected(*error);
        }
        for (const auto& group : group_versions(project)) {
            if (auto error = check_version(group.meta, group.supported, std::string(group.pointer) + "/version", allow_downgrade)) {
                return std::unexpected(*error);
            }
        }

        WriteContext ctx;
        Json document = encode(ctx, "", project);
        if (ctx.failed()) {
            return std::unexpected(*ctx.error());
        }

        stamp_root_version(document, project::versions::current, allow_downgrade);
        if (allow_downgrade) {
            for (const auto& group : group_versions(project)) {
                if (group.meta && group.meta->version && *group.meta->version > group.supported) {
                    document[Json::json_pointer(std::string(group.pointer))]["version"] = group.supported;
                }
            }
        }
        return document;
    }

}  // namespace kicad::detail

namespace kicad {

    Result<Json> project_to_json(const Project& project, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        auto document = detail::build_document(project, options.allow_version_downgrade);
        if (!document) {
            return document;
        }
        if (auto error = detail::check_representable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            auto reread = project_from_json(*document, ReadOptions{.validation = Validation::Strict});
            if (!reread) {
                return std::unexpected(reread.error());
            }
        }
        return document;
    }

    std::vector<Error> validate_project(const Project& project) {
        std::vector<Error> problems;
        const auto add = [&](Error error) {
            if (std::find(problems.begin(), problems.end(), error) == problems.end()) {
                problems.push_back(std::move(error));
            }
        };
        auto document = detail::build_document(project, /*allow_downgrade=*/false);
        if (!document) {
            add(document.error());
            // Validate the content regardless of the version problem.
            document = detail::build_document(project, /*allow_downgrade=*/true);
            if (!document) {
                add(document.error());
                return problems;
            }
        }
        if (auto error = detail::check_representable(*document)) {
            add(*error);
        }
        auto reread = project_from_json(*document, ReadOptions{.validation = Validation::Lenient});
        if (!reread) {
            add(reread.error());
        } else {
            for (auto& diagnostic : reread->diagnostics) {
                add(std::move(diagnostic));
            }
        }
        return problems;
    }

}  // namespace kicad
