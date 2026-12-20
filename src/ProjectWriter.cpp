/// @file
/// Project -> JSON.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <map>
#include <set>
#include <string>
#include <variant>

#include "Detail/Compatibility.hpp"
#include "Detail/Writer.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/BoardDefaults.hpp"
#include "QiCad/Project/BoardExportSettings.hpp"
#include "QiCad/Project/BoardSettings.hpp"
#include "QiCad/Project/BoardViewSettings.hpp"
#include "QiCad/Project/ComponentClassSettings.hpp"
#include "QiCad/Project/DesignSettings.hpp"
#include "QiCad/Project/ERCSettings.hpp"
#include "QiCad/Project/LegacyEntry.hpp"
#include "QiCad/Project/LibrarySettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "QiCad/Project/PcbnewSettings.hpp"
#include "QiCad/Project/SchematicSettings.hpp"
#include "QiCad/Project/TuningProfiles.hpp"

// Encoders live in qicad::detail (the namespace of WriteContext) so that the
// container templates in Writer.hpp find them through argument-dependent
// lookup.  They are given internal linkage with `static`.
namespace qicad::detail {

    static Json encode(WriteContext& ctx, const std::string& path, const project::LegacyEntry& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::CvpcbSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::TopLevelSheet& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicVariant& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::FieldNameTemplate& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::FieldNames& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicDrawing& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::AnnotationSettings& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::SymbolComparison& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::NgspiceSettings& v);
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
    static Json encode(WriteContext& ctx, const std::string& path, const project::DifferentialPairDimension& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignRules& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::ZoneDefaults& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::DimensionDefaults& v);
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
    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySourcePin& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySource& v);
    static Json encode(WriteContext& ctx, const std::string& path, const project::Workspace& v);
    static Json encode(WriteContext& ctx, const std::string& path, const Project& v);

    // --- root helpers ------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::LegacyEntry& v) {
        return Json::array({encode(ctx, indexPath(path, 0), v.uuid), encode(ctx, indexPath(path, 1), v.name)});
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("pinned_symbol_libs", v.pinnedSymbolLibraries);
        w.optional("pinned_footprint_libs", v.pinnedFootprintLibraries);
        w.optional("pinned_design_block_libs", v.pinnedDesignBlockLibraries);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::CvpcbSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("equivalence_files", v.equivalenceFiles);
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

    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicVariant& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.required("name", v.name);
        w.optional("description", v.description);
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
        return qicad::visit([&](const auto& alternative) { return encode(ctx, path, alternative); }, v);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicDrawing& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("field_names", v.fieldNames);
        w.optional("intersheets_ref_show", v.intersheetsReferenceShow);
        w.optional("intersheets_ref_own_page", v.intersheetsReferenceOwnPage);
        w.optional("intersheets_ref_short", v.intersheetsReferenceShort);
        w.optional("intersheets_ref_prefix", v.intersheetsReferencePrefix);
        w.optional("intersheets_ref_suffix", v.intersheetsReferenceSuffix);
        w.optional("show_dnp_markers", v.showDnpMarkers);
        w.optional("dashed_lines_dash_length_ratio", v.dashedLinesDashLengthRatio);
        w.optional("dashed_lines_gap_length_ratio", v.dashedLinesGapLengthRatio);
        w.optional("default_line_thickness", v.defaultLineThickness);
        w.optional("default_text_size", v.defaultTextSize);
        w.optional("text_offset_ratio", v.textOffsetRatio);
        w.optional("label_size_ratio", v.labelSizeRatio);
        w.optional("overbar_offset_ratio", v.overbarOffsetRatio);
        w.optional("pin_symbol_size", v.pinSymbolSize);
        w.optional("junction_size_choice", v.junctionSizeChoice);
        w.optional("hop_over_size_choice", v.hopOverSizeChoice);
        w.optional("operating_point_overlay_v_precision", v.operatingPointOverlayVPrecision);
        w.optional("operating_point_overlay_v_range", v.operatingPointOverlayVRange);
        w.optional("operating_point_overlay_i_precision", v.operatingPointOverlayIPrecision);
        w.optional("operating_point_overlay_i_range", v.operatingPointOverlayIRange);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::AnnotationSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("sort_order", v.sortOrder);
        w.optional("method", v.method);
        w.optional("reused_sheet_suffixes", v.reusedSheetSuffixes);
        w.optional("increment_pasted_suffix", v.incrementPastedSuffix);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SymbolComparison& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("missing_fields", v.missingFields);
        w.optional("extra_fields", v.extraFields);
        w.optional("field_texts", v.fieldTexts);
        w.optional("field_visibilities", v.fieldVisibilities);
        w.optional("field_styles", v.fieldStyles);
        w.optional("field_positions", v.fieldPositions);
        w.optional("pin_name_number_visibilities", v.pinNameNumberVisibilities);
        w.optional("pin_alt_function_definitions", v.pinAlternateFunctionDefinitions);
        w.optional("exclude_from_board_flags", v.excludeFromBoardFlags);
        w.optional("dnp_flags", v.dnpFlags);
        w.optional("exclude_from_bom_flags", v.excludeFromBomFlags);
        w.optional("exclude_from_position_file_flags", v.excludeFromPositionFileFlags);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::NgspiceSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.metadata);
        w.optional("workbook_filename", v.workbookFilename);
        w.optional("fix_include_paths", v.fixIncludePaths);
        w.optional("model_mode", v.modelMode);
        w.optional("options", v.options);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::SchematicSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.metadata);
        w.optional("top_level_sheets", v.topLevelSheets);
        w.optional("variants", v.variants);
        w.optional("drawing", v.drawing);
        w.optional("bus_aliases", v.busAliases);
        w.optional("legacy_lib_dir", v._legacy.libraryDirectory);
        w.optional("legacy_lib_list", v._legacy.libraryList);
        w.optional("annotate_start_num", v.annotateStartNumber);
        w.optional("annotation", v.annotationSettings);
        w.optional("reuse_designators", v.reuseDesignators);
        w.optional("used_designators", v.usedDesignators);
        w.optional("subpart_id_separator", v.subpartIdSeparator);
        w.optional("subpart_first_id", v.subpartFirstId);
        w.optional("compare_symbols", v.compareSymbols);
        w.optional("connection_grid_size", v.connectionGridSize);
        w.optional("page_layout_descr_file", v.pageLayoutDescriptionFile);
        w.optional("plot_directory", v.plotDirectory);
        w.optional("bom_export_filename", v.bomExportFilename);
        w.optional("bom_settings", v.bomSettings);
        w.optional("bom_presets", v.bomPresets);
        w.optional("bom_fmt_settings", v.bomFormatSettings);
        w.optional("bom_fmt_presets", v.bomFormatPresets);
        w.optional("ngspice", v.ngspiceSettings);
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
        w.optional("meta", v.metadata);
        w.optional("rule_severities", v.ruleSeverities);
        w.optional("erc_exclusions", v.ercExclusions);
        w.optional("pin_map", v.pinMap);
        return w.take();
    }

    // --- net settings ------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::NetClass& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.required("name", v.name);
        w.optional("priority", v.priority);
        w.optional("schematic_color", v.schematicColor);
        w.optional("pcb_color", v.pcbColor);
        w.optional("clearance", v.clearance);
        w.optional("track_width", v.trackWidth);
        w.optional("via_diameter", v.viaDiameter);
        w.optional("via_drill", v.viaDrill);
        w.optional("microvia_diameter", v.microviaDiameter);
        w.optional("microvia_drill", v.microviaDrill);
        w.optional("diff_pair_width", v.differentialPairWidth);
        w.optional("diff_pair_gap", v.differentialPairGap);
        w.optional("diff_pair_via_gap", v.differentialPairViaGap);
        w.optional("wire_width", v.wireWidth);
        w.optional("bus_width", v.busWidth);
        w.optional("line_style", v.lineStyle);
        w.optional("tuning_profile", v.tuningProfile);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::NetClassPattern& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.required("pattern", v.patternText);
        w.required("netclass", v.netclass);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::NetSettings& v) {
        for (const auto& name : v.nullMaps) {
            if (std::ranges::find(project::NetSettings::nullableMaps, name) == project::NetSettings::nullableMaps.end()) {
                ctx.fail(ErrorCode::InvalidValue, childPath(path, name),
                         "null_maps may only name net_colors, netclass_assignments, net_chain_classes or "
                         "net_chain_netclasses");
            }
        }
        ObjectWriter w(ctx, path, v.extra);
        // A map read as null stays null until it gains entries.
        const auto nullable = [&](std::string_view key, const auto& map) {
            if (!map.empty()) {
                w.required(key, map);
            } else if (v.nullMaps.contains(std::string(key))) {
                w.required(key, Json(nullptr));
            }
        };
        w.optional("meta", v.metadata);
        w.optional("classes", v.classes);
        std::map<std::string, std::string> colors;
        for (const auto& [net, c] : v.netColors) {
            colors.emplace(net, std::format("rgba({}, {}, {}, {:.3f})", std::lround(c.r()), std::lround(c.g()), std::lround(c.b()), c.a()));
        }
        nullable("net_colors", colors);
        nullable("netclass_assignments", v.netclassAssignments);
        w.optional("netclass_patterns", v.netclassPatterns);
        nullable("net_chain_classes", v.netChainClasses);
        nullable("net_chain_netclasses", v.netChainNetclasses);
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

    static Json encodeConditions(WriteContext& ctx, const std::string& path, const std::vector<project::ComponentClassCondition>& conditions) {
        Json out = Json::object();
        for (const auto& condition : conditions) {
            const std::string key = condition.key();
            const std::string itemPath = childPath(path, key);
            if (to_string(condition.kind).empty()) {
                ctx.fail(ErrorCode::InvalidValue, path, "condition kind enumerator has no JSON representation");
                continue;
            }
            if (!condition.suffix.empty() && !isDecimalDigits(condition.suffix)) {
                ctx.fail(ErrorCode::InvalidValue, itemPath, "condition suffix \"" + condition.suffix + "\" must be a decimal number");
                continue;
            }
            if (out.contains(key)) {
                ctx.fail(ErrorCode::DuplicateEntry, itemPath, "condition \"" + key + "\" appears more than once; give duplicates distinct suffixes");
                continue;
            }
            ObjectWriter w(ctx, itemPath, condition.extra);
            w.optional("primary", condition.primary);
            w.optional("secondary", condition.secondary);
            out[key] = w.take();
        }
        return out;
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ComponentClassAssignment& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("component_class", v.componentClass);
        w.optional("conditions_operator", v.conditionsOperator);
        if (!v.conditions.empty()) {
            w.required("conditions", encodeConditions(ctx, childPath(path, "conditions"), v.conditions));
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
        w.optional("meta", v.metadata);
        w.optional("sheet_component_classes", v.sheetComponentClasses);
        w.optional("assignments", v.assignments);
        return w.take();
    }

    // --- tuning profiles ---------------------------------------------------------

    static Json encode(WriteContext&, const std::string&, project::TuningProfileType v) {
        return static_cast<std::int64_t>(v);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningLayerEntry& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("signal_layer", v.signalLayer);
        w.optional("top_reference_layer", v.topReferenceLayer);
        w.optional("bottom_reference_layer", v.bottomReferenceLayer);
        w.optional("width", v.width);
        w.optional("diff_pair_gap", v.differentialPairGap);
        w.optional("delay", v.delay);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningViaOverride& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("signal_layer_from", v.signalLayerFrom);
        w.optional("signal_layer_to", v.signalLayerTo);
        w.optional("via_layer_from", v.viaLayerFrom);
        w.optional("via_layer_to", v.viaLayerTo);
        w.optional("delay", v.delay);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ImpedanceProfile& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("profile_name", v.profileName);
        w.optional("type", v.type);
        w.optional("target_impedance", v.targetImpedance);
        w.optional("frequency", v.frequency);
        w.optional("model_solder_mask", v.modelSolderMask);
        w.optional("enable_time_domain_tuning", v.enableTimeDomainTuning);
        w.optional("via_prop_delay", v.viaPropagationDelay);
        w.optional("net_chain_bridge_prop_delay", v.netChainBridgePropagationDelay);
        w.optional("layer_entries", v.layerEntries);
        w.optional("via_overrides", v.viaOverrides);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningProfiles& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.metadata);
        w.optional("tuning_profiles_impedance_geometric", v.tuningProfilesImpedanceGeometric);
        return w.take();
    }

    // --- board -------------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::ViaDimension& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("diameter", v.diameter);
        w.optional("drill", v.drill);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DifferentialPairDimension& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("width", v.width);
        w.optional("gap", v.gap);
        w.optional("via_gap", v.viaGap);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignRules& v) {
        for (const auto& [key, limit] : v.minLimits) {
            if (!key.starts_with("min_") || key == "min_resolved_spokes") {
                ctx.fail(ErrorCode::InvalidValue, childPath(path, key),
                         "min_limits keys must begin with \"min_\" (and min_resolved_spokes has its own member)");
            }
        }
        ObjectWriter w(ctx, path, v.extra);
        w.entries(v.minLimits);
        w.optional("min_resolved_spokes", v.minResolvedSpokes);
        w.optional("max_error", v.maxError);
        w.optional("solder_mask_clearance", v.solderMaskClearance);
        w.optional("solder_mask_min_width", v.solderMaskMinWidth);
        w.optional("solder_mask_to_copper_clearance", v.solderMaskToCopperClearance);
        w.optional("solder_paste_clearance", v.solderPasteClearance);
        w.optional("solder_paste_margin_ratio", v.solderPasteMarginRatio);
        w.optional("use_height_for_length_calcs", v.useHeightForLengthCalculations);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::ZoneDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("min_clearance", v.minClearance);
        w.optional("min_thickness", v.minThickness);
        w.optional("fill_mode", v.fillMode);
        w.optional("hatch_thickness", v.hatchThickness);
        w.optional("hatch_gap", v.hatchGap);
        w.optional("hatch_orientation", v.hatchOrientation);
        w.optional("hatch_smoothing_level", v.hatchSmoothingLevel);
        w.optional("hatch_smoothing_value", v.hatchSmoothingValue);
        w.optional("border_display_style", v.borderDisplayStyle);
        w.optional("border_hatch_pitch", v.borderHatchPitch);
        w.optional("pad_connection", v.padConnection);
        w.optional("thermal_relief_gap", v.thermalReliefGap);
        w.optional("thermal_relief_spoke_width", v.thermalReliefSpokeWidth);
        w.optional("corner_smoothing", v.cornerSmoothing);
        w.optional("corner_radius", v.cornerRadius);
        w.optional("remove_islands", v.removeIslands);
        w.optional("min_island_area", v.minIslandArea);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DimensionDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("units_format", v.unitsFormat);
        w.optional("text_position", v.textPosition);
        w.optional("suppress_zeroes", v.suppressZeroes);
        w.optional("keep_text_aligned", v.keepTextAligned);
        w.optional("arrow_length", v.arrowLength);
        w.optional("extension_offset", v.extensionOffset);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::PadDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("width", v.width);
        w.optional("height", v.height);
        w.optional("drill", v.drill);
        return w.take();
    }

    static void writeTextDefaults(ObjectWriter& w, std::string_view layer, const project::TextDefaults& t) {
        const std::string prefix = std::string(layer) + "_text_";
        w.optional(prefix + "size_h", t.horizontalSize);
        w.optional(prefix + "size_v", t.verticalSize);
        w.optional(prefix + "thickness", t.thickness);
        w.optional(prefix + "italic", t.italic);
        w.optional(prefix + "upright", t.upright);
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::BoardDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("board_outline_line_width", v.boardOutlineLineWidth);
        w.optional("copper_line_width", v.copperLineWidth);
        w.optional("courtyard_line_width", v.courtyardLineWidth);
        w.optional("fab_line_width", v.fabricationLineWidth);
        w.optional("other_line_width", v.otherLineWidth);
        w.optional("silk_line_width", v.silkscreenLineWidth);
        writeTextDefaults(w, "copper", v.copperText);
        writeTextDefaults(w, "fab", v.fabricationText);
        writeTextDefaults(w, "other", v.otherText);
        writeTextDefaults(w, "silk", v.silkscreenText);
        w.optional("apply_defaults_to_fp_fields", v.applyDefaultsToFootprintFields);
        w.optional("apply_defaults_to_fp_text", v.applyDefaultsToFootprintText);
        w.optional("apply_defaults_to_fp_shapes", v.applyDefaultsToFootprintShapes);
        w.optional("apply_defaults_to_fp_dimensions", v.applyDefaultsToFootprintDimensions);
        w.optional("apply_defaults_to_fp_barcodes", v.applyDefaultsToFootprintBarcodes);
        w.optional("pads", v.pads);
        w.optional("zones", v.zones);
        w.optional("dimensions", v.dimensions);
        w.optional("dimension_units", v.dimensionUnits);
        w.optional("dimension_precision", v.dimensionPrecision);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TeardropOptions& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("td_onpthpad", v.onPthPad);
        w.optional("td_onsmdpad", v.onSmdPad);
        w.optional("td_ontrackend", v.onTrackEnd);
        w.optional("td_onvia", v.onVia);
        w.optional("td_onroundshapesonly", v.onRoundShapesOnly);
        w.optional("td_allow_use_two_tracks", v.allowUseTwoTracks);
        w.optional("td_on_pad_in_zone", v.onPadInZone);
        w.optional("td_curve_segcount", v.curveSegmentCount);
        w.optional("td_height_ratio", v.heightRatio);
        w.optional("td_length_ratio", v.lengthRatio);
        w.optional("td_maxheight", v.maxHeight);
        w.optional("td_maxlen", v.maxLength);
        w.optional("td_width_to_size_filter_ratio", v.widthToSizeFilterRatio);
        w.optional("td_target_name", v.targetName);
        w.optional("td_enabled", v.enabled);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningPatternDefaults& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("spacing", v.spacing);
        w.optional("min_amplitude", v.minAmplitude);
        w.optional("max_amplitude", v.maxAmplitude);
        w.optional("corner_radius_percentage", v.cornerRadiusPercentage);
        w.optional("corner_style", v.cornerStyle);
        w.optional("single_sided", v.singleSided);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::TuningPatternSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("single_track_defaults", v.singleTrackDefaults);
        w.optional("diff_pair_defaults", v.differentialPairDefaults);
        w.optional("diff_pair_skew_defaults", v.differentialPairSkewDefaults);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::DesignSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("meta", v.metadata);
        w.optional("track_widths", v.trackWidths);
        w.optional("via_dimensions", v.viaDimensions);
        w.optional("diff_pair_dimensions", v.differentialPairDimensions);
        w.optional("drc_exclusions", v.drcExclusions);
        w.optional("rule_severities", v.ruleSeverities);
        w.optional("rules", v.rules);
        w.optional("defaults", v.defaults);
        w.optional("teardrop_options", v.teardropOptions);
        w.optional("teardrop_parameters", v.teardropParameters);
        w.optional("tuning_pattern_settings", v.tuningPatternSettings);
        w.optional("zones_allow_external_fillets", v.zonesAllowExternalFillets);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LayerPreset& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        w.optional("activeLayer", v.activeLayer);
        w.optional("flipBoard", v.flipBoard);
        w.optional("layers", v.layers);
        w.optional("renderLayers", v.renderLayers);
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
        for (std::size_t i = 0; i < project::Viewport3D::matrixMemberNames.size(); ++i) {
            w.optional(project::Viewport3D::matrixMemberNames[i], v.matrix[i]);
        }
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LayerPair& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("topLayer", v.topLayer);
        w.optional("bottomLayer", v.bottomLayer);
        w.optional("enabled", v.enabled);
        w.optional("name", v.name);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::Ipc2581Settings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("internal_id", v.internalId);
        w.optional("mpn", v.manufacturerPartNumber);
        w.optional("mfg", v.manufacturer);
        w.optional("distpn", v.distributorPartNumber);
        w.optional("dist", v.dist);
        w.optional("bom_rev", v.bomRevision);
        w.optional("sch_revision", v.schematicRevision);
        w.optional("mode", v.mode);
        w.optional("sections", v.sections);
        w.optional("net_names", v.netNames);
        w.optional("ref_des", v.referenceDesignator);
        w.optional("custom_sections", v.customSections);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::IdfExportSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("units", v.units);
        w.optional("origin_mode", v.originMode);
        w.optional("user_origin_x", v.userOriginX);
        w.optional("user_origin_y", v.userOriginY);
        w.optional("include_unspecified", v.includeUnspecified);
        w.optional("include_dnp", v.includeDnp);
        w.optional("calculate_height_from_models", v.calculateHeightFromModels);
        w.optional("part_number_field", v.partNumberField);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::BoardSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("design_settings", v.designSettings);
        w.optional("layer_presets", v.layerPresets);
        w.optional("viewports", v.viewports);
        w.optional("3dviewports", v.viewports3d);
        w.optional("layer_pairs", v.layerPairs);
        w.optional("ipc2581", v.ipc2581Settings);
        w.optional("idf_export", v.idfExportSettings);
        return w.take();
    }

    // --- pcbnew ------------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::FindByProperties& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("recent_queries", v.recentQueries);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::PcbnewLastPaths& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("netlist", v.netlist);
        w.optional("idf", v.idf);
        w.optional("vrml", v.vrml);
        w.optional("specctra_dsn", v.specctraDsn);
        w.optional("plot", v.plot);
        w.optional("step", v.step);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::PcbnewSettings& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("page_layout_descr_file", v.pageLayoutDescriptionFile);
        w.optional("find_by_properties", v.findByProperties);
        w.optional("last_paths", v.lastPaths);
        return w.take();
    }

    // --- root --------------------------------------------------------------------

    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySourcePin& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("token", v.token);
        w.optional("label", v.label);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::LibrarySource& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("id", v.id);
        w.optional("backend_id", v.backendId);
        w.optional("locator", v.locator);
        w.optional("name", v.name);
        w.optional("prefix", v.prefix);
        w.optional("pin", v.pin);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const project::Workspace& v) {
        // Those are the local state's now, and what a project still has of them is stale.
        Json extra = v.extra;
        if (extra.is_object()) {
            extra.erase("items");
            extra.erase("bases");
        }
        ObjectWriter w(ctx, path, extra);
        w.optional("backend", v.backend);
        w.optional("workspace_id", v.workspaceId);
        w.optional("binding", v.binding);
        w.optional("library_sources", v.librarySources);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const Project& v) {
        ObjectWriter w(ctx, path, v.extra());
        w.optional("meta", v.metadata());
        w.optional("sheets", v._legacy().sheets());
        w.optional("boards", v._legacy().boards());
        w.optional("text_variables", v.textVariables());
        w.optional("libraries", v.librarySettings());
        w.optional("cvpcb", v.cvpcbSettings());
        w.optional("schematic", v.schematicSettings());
        w.optional("erc", v.ercSettings());
        w.optional("net_settings", v.netSettings());
        w.optional("component_class_settings", v.componentClassSettings());
        w.optional("tuning_profiles", v.tuningProfiles());
        w.optional("time_domain_parameters", v._legacy().timeDomainParameters());
        w.optional("board", v.boardSettings());
        w.optional("pcbnew", v.pcbnewSettings());
        w.optional("workspace", v.workspace());
        return w.take();
    }

    /// Versioned setting groups: (JSON Pointer of the group's meta, supported version).
    struct GroupVersion {
        const std::optional<Metadata>& metadata;
        std::string_view pointer;
        std::int64_t supported;
    };

    static std::vector<GroupVersion> groupVersions(const Project& p) {
        static const std::optional<Metadata> none;
        const auto metadataOf = [](const auto& group) -> const std::optional<Metadata>& {
            return group ? group->metadata : none;
        };
        const std::optional<Metadata>& design = p.boardSettings() && p.boardSettings()->designSettings ? p.boardSettings()->designSettings->metadata : none;
        const std::optional<Metadata>& ngspice =
            p.schematicSettings() && p.schematicSettings()->ngspiceSettings ? p.schematicSettings()->ngspiceSettings->metadata : none;
        return {
            {metadataOf(p.netSettings()), "/net_settings/meta", project::versions::netSettings},
            {design, "/board/design_settings/meta", project::versions::designSettings},
            {metadataOf(p.schematicSettings()), "/schematic/meta", project::versions::schematic},
            {ngspice, "/schematic/ngspice/meta", project::versions::ngspice},
            {metadataOf(p.ercSettings()), "/erc/meta", project::versions::erc},
            {metadataOf(p.tuningProfiles()), "/tuning_profiles/meta", project::versions::tuningProfiles},
            {metadataOf(p.componentClassSettings()), "/component_class_settings/meta", project::versions::componentClassSettings},
        };
    }

    /// Encode with version handling; returns the document or the first hard error.
    /// `unknownMembers`, when given, collects the path of every member the model
    /// does not interpret, for a compatibility check to report.
    static Result<Json> buildDocument(const Project& project, bool allowDowngrade, bool upgradeVersions, std::vector<std::string>* unknownMembers = nullptr) {
        if (auto error = checkVersion(project.metadata(), project::versions::current, "/meta/version", allowDowngrade)) {
            return std::unexpected(*error);
        }
        for (const auto& group : groupVersions(project)) {
            if (auto error = checkVersion(group.metadata, group.supported, std::string(group.pointer) + "/version", allowDowngrade)) {
                return std::unexpected(*error);
            }
        }

        WriteContext ctx;
        ctx.unknownMembers = unknownMembers;
        Json document = encode(ctx, "", project);
        if (ctx.failed()) {
            return std::unexpected(*ctx.error());
        }

        stampRootVersion(document, project::versions::current, allowDowngrade, upgradeVersions);
        if (allowDowngrade || upgradeVersions) {
            for (const auto& group : groupVersions(project)) {
                // An upgrade stamps every group that has a `meta`; a downgrade
                // replaces only one newer than the supported version.
                if (group.metadata && (upgradeVersions || (group.metadata->version && *group.metadata->version > group.supported))) {
                    document[Json::json_pointer(std::string(group.pointer))]["version"] = group.supported;
                }
            }
        }
        return document;
    }

}  // namespace qicad::detail

namespace qicad {

    Result<Json> Project::toJson(const WriteOptions& options) const {
        const auto& project = *this;
        if (auto error = detail::checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        auto document = detail::buildDocument(project, options.allowVersionDowngrade || options.release, options.upgradeVersions);
        if (!document) {
            return document;
        }
        if (options.release) {
            // The release's member conversions; the findings they report are the
            // caller's to enforce, through compatibility() and refusal(): the
            // serialization writes for the release whatever they are.
            Compatibility found;
            detail::downgradeProject(*document, *options.release, found);
        }
        if (auto error = detail::checkRepresentable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            auto reread = Project::fromJson(*document, ReadOptions{.validation = Validation::Strict});
            if (!reread) {
                return std::unexpected(reread.error());
            }
        }
        return document;
    }

    Compatibility Project::compatibility(KiCadRelease release) const {
        Compatibility out;
        if (const auto entry = detail::unverifiedRootVersion(metadata())) {
            out.unverified.push_back(std::move(*entry));
        }
        std::vector<std::string> unknownMembers;
        if (auto document = detail::buildDocument(*this, /*allowDowngrade=*/true, /*upgradeVersions=*/false, &unknownMembers)) {
            detail::recordUnknownMembers(unknownMembers, out);
            detail::downgradeProject(*document, release, out);
        } else {
            out.refused.push_back(std::move(document.error()));
        }
        return out;
    }

    std::vector<Error> Project::validate() const {
        const auto& project = *this;
        std::vector<Error> problems;
        const auto add = [&](Error error) {
            if (std::find(problems.begin(), problems.end(), error) == problems.end()) {
                problems.push_back(std::move(error));
            }
        };
        auto document = detail::buildDocument(project, /*allowDowngrade=*/false, /*upgradeVersions=*/false);
        if (!document) {
            add(document.error());
            // Validate the content regardless of the version problem.
            document = detail::buildDocument(project, /*allowDowngrade=*/true, /*upgradeVersions=*/false);
            if (!document) {
                add(document.error());
                return problems;
            }
        }
        if (auto error = detail::checkRepresentable(*document)) {
            add(*error);
        }
        auto reread = Project::fromJson(*document, ReadOptions{.validation = Validation::Lenient});
        if (!reread) {
            add(reread.error());
        } else {
            for (auto& diagnostic : reread->diagnostics) {
                add(std::move(diagnostic));
            }
        }
        return problems;
    }

}  // namespace qicad
