/// @file
/// JSON -> Project, with validation.
#include <cstddef>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Compatibility.hpp"
#include "Detail/Reader.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Indirect.hpp"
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

namespace qicad {
    namespace {

        using namespace detail;

        // --- shared value parsers ----------------------------------------------------

        const BoolParser boolean{};
        const StringParser anyString{};
        const IntegerParser anyInteger{};
        const RealParser anyReal{};
        const DegreesParser degrees{};
        const MetadataParser metadata{};
        const AnyParser anyJson{};
        const UuidParser anyUuid{};
        const auto stringList = arrayOf(StringParser{});
        const auto severityMap = mapOf(SeverityParser{});

        /// A board's `rule_severities`: as an ERC's, but for the legacy Booleans that migrate to the
        /// courtyard checks, `true` to error and `false` to ignore, and are then gone, written over
        /// the check's own key if it has one too.
        struct BoardSeverityParser {
            std::optional<std::map<std::string, Severity>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                static const std::map<std::string, std::string> legacy{{"legacy_no_courtyard_defined", "missing_courtyard"},
                                                                       {"legacy_courtyards_overlap", "courtyards_overlap"}};
                if (!value.is_object()) {
                    return severityMap(ctx, value, path);
                }
                Json current = Json::object();
                std::map<std::string, Severity> migrated;
                for (const auto& [key, item] : value.items()) {
                    const auto into = legacy.find(key);
                    if (into != legacy.end() && item.is_boolean()) {
                        migrated.emplace(into->second, item.get<bool>() ? Severity::Error : Severity::Ignore);
                    } else {
                        current[key] = item;
                    }
                }
                auto out = severityMap(ctx, current, path);
                if (out) {
                    for (const auto& [key, severity] : migrated) {
                        out->insert_or_assign(key, severity);
                    }
                }
                return out;
            }
        };

        // --- root helpers ------------------------------------------------------------

        /// Reads a LegacyEntry: `[UUID, NAME]`.
        struct LegacyEntryParser {
            std::optional<project::LegacyEntry> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (!value.is_array()) {
                    ctx.typeMismatch(path, "a [uuid, name] array", value);
                    return std::nullopt;
                }
                if (value.size() != 2) {
                    ctx.report(ErrorCode::InvalidDimensions, path,
                               "expected a two-element [uuid, name] array, found " + std::to_string(value.size()) + " elements");
                    return std::nullopt;
                }
                auto uuid = anyUuid(ctx, value[0], indexPath(path, 0));
                auto name = anyString(ctx, value[1], indexPath(path, 1));
                if (!uuid || !name) {
                    return std::nullopt;
                }
                return project::LegacyEntry{std::move(*uuid), std::move(*name)};
            }
        };

        const auto librarySettings = objectOf<project::LibrarySettings>([](ObjectReader& r, project::LibrarySettings& v) {
            r.optional("pinned_symbol_libs", v.pinnedSymbolLibraries, stringList);
            r.optional("pinned_footprint_libs", v.pinnedFootprintLibraries, stringList);
            r.optional("pinned_design_block_libs", v.pinnedDesignBlockLibraries, stringList);
        });

        const auto cvpcbSettings = objectOf<project::CvpcbSettings>(
            [](ObjectReader& r, project::CvpcbSettings& v) { r.optional("equivalence_files", v.equivalenceFiles, stringList); });

        // --- schematic ---------------------------------------------------------------

        const auto topLevelSheet = objectOf<project::TopLevelSheet>([](ObjectReader& r, project::TopLevelSheet& v) {
            r.optional("uuid", v.uuid, anyUuid);
            r.optional("name", v.name, anyString);
            r.optional("filename", v.filename, anyString);
        });

        const auto schematicVariant = objectOf<project::SchematicVariant>([](ObjectReader& r, project::SchematicVariant& v) {
            r.required("name", v.name, anyString);
            r.optional("description", v.description, anyString);
        });

        const auto fieldNameTemplate = objectOf<project::FieldNameTemplate>([](ObjectReader& r, project::FieldNameTemplate& v) {
            r.optional("name", v.name, anyString);
            r.optional("visible", v.visible, boolean);
            r.optional("url", v.url, boolean);
        });

        /// Reads field names: an object, or the text an older file holds.
        struct FieldNamesParser {
            std::optional<project::FieldNames> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (value.is_string()) {
                    auto legacy = anyString(ctx, value, path);
                    if (!legacy) {
                        return std::nullopt;
                    }
                    return project::FieldNames{std::in_place_index<1>, std::move(*legacy)};
                }
                if (value.is_array()) {
                    auto list = arrayOf(fieldNameTemplate)(ctx, value, path);
                    if (!list) {
                        return std::nullopt;
                    }
                    return project::FieldNames{std::in_place_index<0>, std::move(*list)};
                }
                ctx.typeMismatch(path, "an array or a string", value);
                return std::nullopt;
            }
        };

        const auto schematicDrawing = objectOf<project::SchematicDrawing>([](ObjectReader& r, project::SchematicDrawing& v) {
            r.optional("field_names", v.fieldNames, FieldNamesParser{});
            r.optional("intersheets_ref_show", v.intersheetsReferenceShow, boolean);
            r.optional("intersheets_ref_own_page", v.intersheetsReferenceOwnPage, boolean);
            r.optional("intersheets_ref_short", v.intersheetsReferenceShort, boolean);
            r.optional("intersheets_ref_prefix", v.intersheetsReferencePrefix, anyString);
            r.optional("intersheets_ref_suffix", v.intersheetsReferenceSuffix, anyString);
            r.optional("show_dnp_markers", v.showDnpMarkers, boolean);
            r.optional("dashed_lines_dash_length_ratio", v.dashedLinesDashLengthRatio, anyReal);
            r.optional("dashed_lines_gap_length_ratio", v.dashedLinesGapLengthRatio, anyReal);
            r.optional("default_line_thickness", v.defaultLineThickness, anyReal);
            r.optional("default_text_size", v.defaultTextSize, anyReal);
            r.optional("text_offset_ratio", v.textOffsetRatio, anyReal);
            r.optional("label_size_ratio", v.labelSizeRatio, anyReal);
            r.optional("overbar_offset_ratio", v.overbarOffsetRatio, anyReal);
            r.optional("pin_symbol_size", v.pinSymbolSize, anyReal);
            r.optional("junction_size_choice", v.junctionSizeChoice, anyInteger);
            r.optional("hop_over_size_choice", v.hopOverSizeChoice, anyInteger);
            r.optional("operating_point_overlay_v_precision", v.operatingPointOverlayVPrecision, anyInteger);
            r.optional("operating_point_overlay_v_range", v.operatingPointOverlayVRange, anyString);
            r.optional("operating_point_overlay_i_precision", v.operatingPointOverlayIPrecision, anyInteger);
            r.optional("operating_point_overlay_i_range", v.operatingPointOverlayIRange, anyString);
        });

        const auto annotationSettings = objectOf<project::AnnotationSettings>([](ObjectReader& r, project::AnnotationSettings& v) {
            r.optional("sort_order", v.sortOrder, anyInteger);
            r.optional("method", v.method, anyInteger);
            r.optional("reused_sheet_suffixes", v.reusedSheetSuffixes, boolean);
            r.optional("increment_pasted_suffix", v.incrementPastedSuffix, boolean);
        });

        const auto symbolComparison = objectOf<project::SymbolComparison>([](ObjectReader& r, project::SymbolComparison& v) {
            r.optional("missing_fields", v.missingFields, boolean);
            r.optional("extra_fields", v.extraFields, boolean);
            r.optional("field_texts", v.fieldTexts, boolean);
            r.optional("field_visibilities", v.fieldVisibilities, boolean);
            r.optional("field_styles", v.fieldStyles, boolean);
            r.optional("field_positions", v.fieldPositions, boolean);
            r.optional("pin_name_number_visibilities", v.pinNameNumberVisibilities, boolean);
            r.optional("pin_alt_function_definitions", v.pinAlternateFunctionDefinitions, boolean);
            r.optional("exclude_from_board_flags", v.excludeFromBoardFlags, boolean);
            r.optional("dnp_flags", v.dnpFlags, boolean);
            r.optional("exclude_from_bom_flags", v.excludeFromBomFlags, boolean);
            r.optional("exclude_from_position_file_flags", v.excludeFromPositionFileFlags, boolean);
        });

        /// `schematic.ngspice`: the simulator preferences, schema 0, with the
        /// same meanings and defaults in KiCad 10.0.0 and the current schema.
        const auto ngspiceSettings = objectOf<project::NgspiceSettings>([](ObjectReader& r, project::NgspiceSettings& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("workbook_filename", v.workbookFilename, anyString);
            r.optional("fix_include_paths", v.fixIncludePaths, boolean);
            r.optional("model_mode", v.modelMode, anyInteger);
            r.optional("options", v.options, mapOf(anyString));
        });

        const auto schematicSettings = objectOf<project::SchematicSettings>([](ObjectReader& r, project::SchematicSettings& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("top_level_sheets", v.topLevelSheets, arrayOf(topLevelSheet));
            r.optional("variants", v.variants, arrayOf(schematicVariant));
            r.optional("drawing", v.drawing, schematicDrawing);
            r.optional("bus_aliases", v.busAliases, mapOf(arrayOf(StringParser{.format = StringFormat::NonEmpty}), MapKeys::NonEmpty));
            r.optional("legacy_lib_dir", v._legacy.libraryDirectory, anyJson);
            r.optional("legacy_lib_list", v._legacy.libraryList, anyJson);
            r.optional("annotate_start_num", v.annotateStartNumber, anyInteger);
            r.optional("annotation", v.annotationSettings, annotationSettings);
            r.optional("reuse_designators", v.reuseDesignators, boolean);
            r.optional("used_designators", v.usedDesignators, anyString);
            r.optional("subpart_id_separator", v.subpartIdSeparator, anyInteger);
            r.optional("subpart_first_id", v.subpartFirstId, anyInteger);
            r.optional("compare_symbols", v.compareSymbols, symbolComparison);
            r.optional("connection_grid_size", v.connectionGridSize, anyReal);
            r.optional("page_layout_descr_file", v.pageLayoutDescriptionFile, anyString);
            r.optional("plot_directory", v.plotDirectory, anyString);
            r.optional("bom_export_filename", v.bomExportFilename, anyString);
            r.optional("bom_settings", v.bomSettings, anyJson);
            r.optional("bom_presets", v.bomPresets, anyJson);
            r.optional("bom_fmt_settings", v.bomFormatSettings, anyJson);
            r.optional("bom_fmt_presets", v.bomFormatPresets, anyJson);
            r.optional("ngspice", v.ngspiceSettings, ngspiceSettings);
        });

        // --- ERC ---------------------------------------------------------------------

        /// Reads a PinMap: an array of 12 arrays of 12.
        struct PinMapParser {
            std::optional<project::PinMap> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (!value.is_array()) {
                    ctx.typeMismatch(path, "a 12 by 12 array", value);
                    return std::nullopt;
                }
                if (value.size() != project::pinTypeCount) {
                    ctx.report(ErrorCode::InvalidDimensions, path, "pin map must have 12 rows, found " + std::to_string(value.size()));
                    return std::nullopt;
                }
                project::PinMap map{};
                bool ok = true;
                for (std::size_t row = 0; row < project::pinTypeCount; ++row) {
                    const Json& cells = value[row];
                    const std::string rowPath = indexPath(path, row);
                    if (!cells.is_array()) {
                        ctx.typeMismatch(rowPath, "an array of 12 integers", cells);
                        return std::nullopt;
                    }
                    if (cells.size() != project::pinTypeCount) {
                        ctx.report(ErrorCode::InvalidDimensions, rowPath, "pin map row must have 12 columns, found " + std::to_string(cells.size()));
                        return std::nullopt;
                    }
                    for (std::size_t column = 0; column < project::pinTypeCount; ++column) {
                        const auto cell = anyInteger(ctx, cells[column], indexPath(rowPath, column));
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

        const auto ercSettings = objectOf<project::ErcSettings>([](ObjectReader& r, project::ErcSettings& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("rule_severities", v.ruleSeverities, severityMap);
            r.optional("erc_exclusions", v.ercExclusions, arrayOf(anyJson));
            r.optional("pin_map", v.pinMap, PinMapParser{});
        });

        // --- net settings ------------------------------------------------------------

        const auto netClass = objectOf<project::NetClass>([](ObjectReader& r, project::NetClass& v) {
            r.required("name", v.name, anyString);
            r.optional("priority", v.priority, anyInteger);
            r.optional("schematic_color", v.schematicColor, anyString);
            r.optional("pcb_color", v.pcbColor, anyString);
            r.optional("clearance", v.clearance, anyReal);
            r.optional("track_width", v.trackWidth, anyReal);
            r.optional("via_diameter", v.viaDiameter, anyReal);
            r.optional("via_drill", v.viaDrill, anyReal);
            r.optional("microvia_diameter", v.microviaDiameter, anyReal);
            r.optional("microvia_drill", v.microviaDrill, anyReal);
            r.optional("diff_pair_width", v.differentialPairWidth, anyReal);
            r.optional("diff_pair_gap", v.differentialPairGap, anyReal);
            r.optional("diff_pair_via_gap", v.differentialPairViaGap, anyReal);
            r.optional("wire_width", v.wireWidth, anyReal);
            r.optional("bus_width", v.busWidth, anyReal);
            r.optional("line_style", v.lineStyle, anyInteger);
            r.optional("tuning_profile", v.tuningProfile, anyString);
        });

        /// Reads the net classes, keeping the first of each name.
        struct NetClassListParser {
            std::optional<std::vector<project::NetClass>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                auto classes = arrayOf(netClass)(ctx, value, path);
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

        const auto netclassPattern = objectOf<project::NetClassPattern>([](ObjectReader& r, project::NetClassPattern& v) {
            r.required("pattern", v.patternText, anyString);
            r.required("netclass", v.netclass, anyString);
            v.pattern = project::NetClassPattern::compile(v.patternText);
        });

        /// A net_settings map that may also be `null`, meaning empty.  Sets
        /// `wasNull` so the original spelling can be preserved.
        template <class P>
        struct NullableMapParser {
            P mapParser;
            bool& wasNull;

            std::optional<parsedT<P>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (value.is_null()) {
                    wasNull = true;
                    return parsedT<P>{};
                }
                return mapParser(ctx, value, path);
            }
        };

        const auto netStringMap = mapOf(anyString);

        /// A net colour string, `rgba(R, G, B, A)` or `rgb(R, G, B)`.
        struct NetColorParser {
            std::optional<Color4f> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = anyString(ctx, value, path);
                if (!text) {
                    return std::nullopt;
                }
                static const std::regex form(R"(\s*rgb(a?)\(\s*([0-9.]+)\s*,\s*([0-9.]+)\s*,\s*([0-9.]+)\s*(?:,\s*([0-9.]+)\s*)?\)\s*)");
                std::smatch m;
                if (std::regex_match(*text, m, form) && (m[1].length() == 1) == m[5].matched) {
                    try {
                        return Color4f(std::stof(m[2].str()), std::stof(m[3].str()), std::stof(m[4].str()), m[5].matched ? std::stof(m[5].str()) : 1.0f);
                    } catch (const std::exception&) {}
                }
                ctx.report(ErrorCode::InvalidValue, path, "\"" + *text + "\" is not a colour of the form rgba(R, G, B, A)");
                return std::nullopt;
            }
        };

        const auto netSettings = objectOf<project::NetSettings>([](ObjectReader& r, project::NetSettings& v) {
            const auto nullable = [&](std::string_view key, auto& out, const auto& mapParser) {
                bool wasNull = false;
                std::optional<std::decay_t<decltype(out)>> parsed;
                r.optional(key, parsed, NullableMapParser<std::decay_t<decltype(mapParser)>>{mapParser, wasNull});
                if (parsed) {
                    out = std::move(*parsed);
                }
                if (wasNull) {
                    v.nullMaps.emplace(key);
                }
            };
            r.optional("meta", v.metadata, metadata);
            r.optional("classes", v.classes, NetClassListParser{});
            nullable("net_colors", v.netColors, mapOf(NetColorParser{}));
            nullable("netclass_assignments", v.netclassAssignments, mapOf(stringList));
            r.optional("netclass_patterns", v.netclassPatterns, arrayOf(netclassPattern));
            nullable("net_chain_classes", v.netChainClasses, netStringMap);
            nullable("net_chain_netclasses", v.netChainNetclasses, netStringMap);
        });

        // --- component classes -------------------------------------------------------

        std::optional<project::ConditionKind> conditionKindFrom(std::string_view name) {
            for (const auto kind :
                 {project::ConditionKind::Reference, project::ConditionKind::Footprint, project::ConditionKind::Side, project::ConditionKind::Rotation,
                  project::ConditionKind::FootprintField, project::ConditionKind::Custom, project::ConditionKind::SheetName}) {
                if (to_string(kind) == name) {
                    return kind;
                }
            }
            return std::nullopt;
        }

        const auto conditionBody = objectOf<project::ComponentClassCondition>([](ObjectReader& r, project::ComponentClassCondition& v) {
            r.optional("primary", v.primary, anyString);
            r.optional("secondary", v.secondary, anyString);
        });

        /// Reads the conditions of a component class.
        struct ConditionsParser {
            std::optional<std::vector<project::ComponentClassCondition>> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                if (!value.is_object()) {
                    ctx.typeMismatch(path, "an object", value);
                    return std::nullopt;
                }
                std::vector<project::ComponentClassCondition> out;
                for (const auto& [key, body] : value.items()) {
                    const std::string itemPath = childPath(path, key);
                    const auto dash = key.find('-');
                    const std::string_view kindName = std::string_view(key).substr(0, dash);
                    const std::string suffix = dash == std::string::npos ? std::string() : key.substr(dash + 1);
                    const auto kind = conditionKindFrom(kindName);
                    if (!kind) {
                        ctx.report(ErrorCode::InvalidValue, itemPath,
                                   "\"" + std::string(kindName) +
                                       "\" is not a condition kind (expected REFERENCE, FOOTPRINT, SIDE, ROTATION, "
                                       "FOOTPRINT_FIELD, CUSTOM or SHEET_NAME)");
                    } else if (dash != std::string::npos && !isDecimalDigits(suffix)) {
                        ctx.report(ErrorCode::InvalidValue, itemPath, "condition suffix \"" + suffix + "\" must be a decimal number");
                    } else {
                        auto condition = conditionBody(ctx, body, itemPath);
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

        /// Reads whether all conditions or any must hold.
        struct ConditionsOperatorParser {
            std::optional<project::ConditionsOperator> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = anyString(ctx, value, path);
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

        const auto componentClassAssignment = objectOf<project::ComponentClassAssignment>([](ObjectReader& r, project::ComponentClassAssignment& v) {
            r.optional("component_class", v.componentClass, anyString);
            r.optional("conditions_operator", v.conditionsOperator, ConditionsOperatorParser{});
            r.optional("conditions", v.conditions, ConditionsParser{});
        });

        const auto sheetComponentClasses =
            objectOf<project::SheetComponentClasses>([](ObjectReader& r, project::SheetComponentClasses& v) { r.optional("enabled", v.enabled, boolean); });

        const auto componentClassSettings = objectOf<project::ComponentClassSettings>([](ObjectReader& r, project::ComponentClassSettings& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("sheet_component_classes", v.sheetComponentClasses, sheetComponentClasses);
            r.optional("assignments", v.assignments, arrayOf(componentClassAssignment));
        });

        // --- tuning profiles ---------------------------------------------------------

        /// Reads the type of a tuning profile.
        struct TuningProfileTypeParser {
            std::optional<project::TuningProfileType> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto raw = anyInteger(ctx, value, path);
                if (!raw) {
                    return std::nullopt;
                }
                return static_cast<project::TuningProfileType>(*raw);
            }
        };

        const auto tuningLayerEntry = objectOf<project::TuningLayerEntry>([](ObjectReader& r, project::TuningLayerEntry& v) {
            r.optional("signal_layer", v.signalLayer, anyString);
            r.optional("top_reference_layer", v.topReferenceLayer, anyString);
            r.optional("bottom_reference_layer", v.bottomReferenceLayer, anyString);
            r.optional("width", v.width, anyInteger);
            r.optional("diff_pair_gap", v.differentialPairGap, anyInteger);
            r.optional("delay", v.delay, anyInteger);
        });

        const auto tuningViaOverride = objectOf<project::TuningViaOverride>([](ObjectReader& r, project::TuningViaOverride& v) {
            r.optional("signal_layer_from", v.signalLayerFrom, anyString);
            r.optional("signal_layer_to", v.signalLayerTo, anyString);
            r.optional("via_layer_from", v.viaLayerFrom, anyString);
            r.optional("via_layer_to", v.viaLayerTo, anyString);
            r.optional("delay", v.delay, anyInteger);
        });

        const auto impedanceProfile = objectOf<project::ImpedanceProfile>([](ObjectReader& r, project::ImpedanceProfile& v) {
            r.optional("profile_name", v.profileName, anyString);
            r.optional("type", v.type, TuningProfileTypeParser{});
            r.optional("target_impedance", v.targetImpedance, anyReal);
            r.optional("frequency", v.frequency, anyReal);
            r.optional("model_solder_mask", v.modelSolderMask, boolean);
            r.optional("enable_time_domain_tuning", v.enableTimeDomainTuning, boolean);
            r.optional("via_prop_delay", v.viaPropagationDelay, anyInteger);
            r.optional("net_chain_bridge_prop_delay", v.netChainBridgePropagationDelay, anyInteger);
            r.optional("layer_entries", v.layerEntries, arrayOf(tuningLayerEntry));
            r.optional("via_overrides", v.viaOverrides, arrayOf(tuningViaOverride));
        });

        const auto tuningProfiles = objectOf<project::TuningProfiles>([](ObjectReader& r, project::TuningProfiles& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("tuning_profiles_impedance_geometric", v.tuningProfilesImpedanceGeometric, arrayOf(impedanceProfile));
        });

        // --- board -------------------------------------------------------------------

        const auto viaDimension = objectOf<project::ViaDimension>([](ObjectReader& r, project::ViaDimension& v) {
            r.optional("diameter", v.diameter, anyReal);
            r.optional("drill", v.drill, anyReal);
        });

        const auto differentialPairDimension = objectOf<project::DifferentialPairDimension>([](ObjectReader& r, project::DifferentialPairDimension& v) {
            r.optional("width", v.width, anyReal);
            r.optional("gap", v.gap, anyReal);
            r.optional("via_gap", v.viaGap, anyReal);
        });

        const auto designRules = objectOf<project::DesignRules>([](ObjectReader& r, project::DesignRules& v) {
            // min_resolved_spokes is claimed first so that the "min_" prefix rule
            // below does not treat it as a millimetre limit.
            r.optional("min_resolved_spokes", v.minResolvedSpokes, anyInteger);
            r.optional("max_error", v.maxError, anyReal);
            r.optional("solder_mask_clearance", v.solderMaskClearance, anyReal);
            r.optional("solder_mask_min_width", v.solderMaskMinWidth, anyReal);
            r.optional("solder_mask_to_copper_clearance", v.solderMaskToCopperClearance, anyReal);
            r.optional("solder_paste_clearance", v.solderPasteClearance, anyReal);
            r.optional("solder_paste_margin_ratio", v.solderPasteMarginRatio, anyReal);
            r.optional("use_height_for_length_calcs", v.useHeightForLengthCalculations, boolean);
            r.prefixed("min_", v.minLimits, anyReal);
        });

        const auto zoneDefaults = objectOf<project::ZoneDefaults>([](ObjectReader& r, project::ZoneDefaults& v) {
            r.optional("min_clearance", v.minClearance, anyReal);
            r.optional("min_thickness", v.minThickness, anyReal);
            r.optional("fill_mode", v.fillMode, anyInteger);
            r.optional("hatch_thickness", v.hatchThickness, anyReal);
            r.optional("hatch_gap", v.hatchGap, anyReal);
            r.optional("hatch_orientation", v.hatchOrientation, degrees);
            r.optional("hatch_smoothing_level", v.hatchSmoothingLevel, anyInteger);
            r.optional("hatch_smoothing_value", v.hatchSmoothingValue, anyReal);
            r.optional("border_display_style", v.borderDisplayStyle, anyInteger);
            r.optional("border_hatch_pitch", v.borderHatchPitch, anyReal);
            r.optional("pad_connection", v.padConnection, anyInteger);
            r.optional("thermal_relief_gap", v.thermalReliefGap, anyReal);
            r.optional("thermal_relief_spoke_width", v.thermalReliefSpokeWidth, anyReal);
            r.optional("corner_smoothing", v.cornerSmoothing, anyInteger);
            r.optional("corner_radius", v.cornerRadius, anyReal);
            r.optional("remove_islands", v.removeIslands, anyInteger);
            r.optional("min_island_area", v.minIslandArea, anyReal);
        });

        const auto dimensionDefaults = objectOf<project::DimensionDefaults>([](ObjectReader& r, project::DimensionDefaults& v) {
            r.optional("units_format", v.unitsFormat, anyInteger);
            r.optional("text_position", v.textPosition, anyInteger);
            r.optional("suppress_zeroes", v.suppressZeroes, boolean);
            r.optional("keep_text_aligned", v.keepTextAligned, boolean);
            r.optional("arrow_length", v.arrowLength, anyInteger);
            r.optional("extension_offset", v.extensionOffset, anyInteger);
        });

        const auto padDefaults = objectOf<project::PadDefaults>([](ObjectReader& r, project::PadDefaults& v) {
            r.optional("width", v.width, anyReal);
            r.optional("height", v.height, anyReal);
            r.optional("drill", v.drill, anyReal);
        });

        void readTextDefaults(ObjectReader& r, std::string_view layer, project::TextDefaults& t) {
            const std::string prefix = std::string(layer) + "_text_";
            r.optional(prefix + "size_h", t.horizontalSize, anyReal);
            r.optional(prefix + "size_v", t.verticalSize, anyReal);
            r.optional(prefix + "thickness", t.thickness, anyReal);
            r.optional(prefix + "italic", t.italic, boolean);
            r.optional(prefix + "upright", t.upright, boolean);
        }

        const auto boardDefaults = objectOf<project::BoardDefaults>([](ObjectReader& r, project::BoardDefaults& v) {
            r.optional("board_outline_line_width", v.boardOutlineLineWidth, anyReal);
            r.optional("copper_line_width", v.copperLineWidth, anyReal);
            r.optional("courtyard_line_width", v.courtyardLineWidth, anyReal);
            r.optional("fab_line_width", v.fabricationLineWidth, anyReal);
            r.optional("other_line_width", v.otherLineWidth, anyReal);
            r.optional("silk_line_width", v.silkscreenLineWidth, anyReal);
            readTextDefaults(r, "copper", v.copperText);
            readTextDefaults(r, "fab", v.fabricationText);
            readTextDefaults(r, "other", v.otherText);
            readTextDefaults(r, "silk", v.silkscreenText);
            r.optional("apply_defaults_to_fp_fields", v.applyDefaultsToFootprintFields, boolean);
            r.optional("apply_defaults_to_fp_text", v.applyDefaultsToFootprintText, boolean);
            r.optional("apply_defaults_to_fp_shapes", v.applyDefaultsToFootprintShapes, boolean);
            r.optional("apply_defaults_to_fp_dimensions", v.applyDefaultsToFootprintDimensions, boolean);
            r.optional("apply_defaults_to_fp_barcodes", v.applyDefaultsToFootprintBarcodes, boolean);
            r.optional("pads", v.pads, padDefaults);
            r.optional("zones", v.zones, zoneDefaults);
            r.optional("dimensions", v.dimensions, dimensionDefaults);
            r.optional("dimension_units", v.dimensionUnits, anyInteger);
            r.optional("dimension_precision", v.dimensionPrecision, anyInteger);
        });

        const auto teardropOptions = objectOf<project::TeardropOptions>([](ObjectReader& r, project::TeardropOptions& v) {
            r.optional("td_onpthpad", v.onPthPad, boolean);
            r.optional("td_onsmdpad", v.onSmdPad, boolean);
            r.optional("td_ontrackend", v.onTrackEnd, boolean);
            r.optional("td_onvia", v.onVia, boolean);
            r.optional("td_onroundshapesonly", v.onRoundShapesOnly, boolean);
            r.optional("td_allow_use_two_tracks", v.allowUseTwoTracks, boolean);
            r.optional("td_on_pad_in_zone", v.onPadInZone, boolean);
            r.optional("td_curve_segcount", v.curveSegmentCount, anyInteger);
            r.optional("td_height_ratio", v.heightRatio, anyReal);
            r.optional("td_length_ratio", v.lengthRatio, anyReal);
            r.optional("td_maxheight", v.maxHeight, anyReal);
            r.optional("td_maxlen", v.maxLength, anyReal);
            r.optional("td_width_to_size_filter_ratio", v.widthToSizeFilterRatio, anyReal);
            r.optional("td_target_name", v.targetName, anyString);
            r.optional("td_enabled", v.enabled, boolean);
        });

        const auto tuningPatternDefaults = objectOf<project::TuningPatternDefaults>([](ObjectReader& r, project::TuningPatternDefaults& v) {
            r.optional("spacing", v.spacing, anyReal);
            r.optional("min_amplitude", v.minAmplitude, anyReal);
            r.optional("max_amplitude", v.maxAmplitude, anyReal);
            r.optional("corner_radius_percentage", v.cornerRadiusPercentage, anyInteger);
            r.optional("corner_style", v.cornerStyle, anyInteger);
            r.optional("single_sided", v.singleSided, boolean);
        });

        const auto tuningPatternSettings = objectOf<project::TuningPatternSettings>([](ObjectReader& r, project::TuningPatternSettings& v) {
            r.optional("single_track_defaults", v.singleTrackDefaults, tuningPatternDefaults);
            r.optional("diff_pair_defaults", v.differentialPairDefaults, tuningPatternDefaults);
            r.optional("diff_pair_skew_defaults", v.differentialPairSkewDefaults, tuningPatternDefaults);
        });

        const auto designSettings = objectOf<project::DesignSettings>([](ObjectReader& r, project::DesignSettings& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("track_widths", v.trackWidths, arrayOf(anyReal));
            r.optional("via_dimensions", v.viaDimensions, arrayOf(viaDimension));
            r.optional("diff_pair_dimensions", v.differentialPairDimensions, arrayOf(differentialPairDimension));
            r.optional("drc_exclusions", v.drcExclusions, anyJson);
            if (v.drcExclusions && v.drcExclusions->is_array()) {
                for (auto& entry : *v.drcExclusions) {
                    if (const auto decoded = entry.is_object() ? std::nullopt : drc::decodeExclusion(entry)) {
                        entry = drc::encode(*decoded);
                    }
                }
            }
            r.optional("rule_severities", v.ruleSeverities, BoardSeverityParser{});
            r.optional("rules", v.rules, designRules);
            r.optional("defaults", v.defaults, boardDefaults);
            r.optional("teardrop_options", v.teardropOptions, arrayOf(teardropOptions));
            r.optional("teardrop_parameters", v.teardropParameters, arrayOf(teardropOptions));
            r.optional("tuning_pattern_settings", v.tuningPatternSettings, tuningPatternSettings);
            // KiCad 10.0.0 and the current schema keep it here; a member of the
            // same name directly under `board` has no effect, and nothing moves
            // it, as moving it would activate it.
            r.optional("zones_allow_external_fillets", v.zonesAllowExternalFillets, boolean);
        });

        const auto layerPreset = objectOf<project::LayerPreset>([](ObjectReader& r, project::LayerPreset& v) {
            r.optional("name", v.name, anyString);
            r.optional("activeLayer", v.activeLayer, anyInteger);
            r.optional("flipBoard", v.flipBoard, boolean);
            r.optional("layers", v.layers, arrayOf(anyInteger));
            r.optional("renderLayers", v.renderLayers, stringList);
        });

        const auto viewport = objectOf<project::Viewport>([](ObjectReader& r, project::Viewport& v) {
            r.optional("name", v.name, anyString);
            r.optional("x", v.x, anyReal);
            r.optional("y", v.y, anyReal);
            r.optional("w", v.w, anyReal);
            r.optional("h", v.h, anyReal);
        });

        const auto viewport3d = objectOf<project::Viewport3D>([](ObjectReader& r, project::Viewport3D& v) {
            r.optional("name", v.name, anyString);
            for (std::size_t i = 0; i < project::Viewport3D::matrixMemberNames.size(); ++i) {
                r.optional(project::Viewport3D::matrixMemberNames[i], v.matrix[i], anyReal);
            }
        });

        const auto layerPair = objectOf<project::LayerPair>([](ObjectReader& r, project::LayerPair& v) {
            r.optional("topLayer", v.topLayer, anyInteger);
            r.optional("bottomLayer", v.bottomLayer, anyInteger);
            r.optional("enabled", v.enabled, boolean);
            r.optional("name", v.name, anyString);
        });

        const auto ipc2581Settings = objectOf<project::Ipc2581Settings>([](ObjectReader& r, project::Ipc2581Settings& v) {
            r.optional("internal_id", v.internalId, anyString);
            r.optional("mpn", v.manufacturerPartNumber, anyString);
            r.optional("mfg", v.manufacturer, anyString);
            r.optional("distpn", v.distributorPartNumber, anyString);
            r.optional("dist", v.dist, anyString);
            r.optional("bom_rev", v.bomRevision, anyString);
            r.optional("sch_revision", v.schematicRevision, anyString);
            r.optional("mode", v.mode, anyString);
            r.optional("sections", v.sections, anyString);
            r.optional("net_names", v.netNames, anyString);
            r.optional("ref_des", v.referenceDesignator, anyString);
            r.optional("custom_sections", v.customSections, boolean);
        });

        const auto idfExportSettings = objectOf<project::IdfExportSettings>([](ObjectReader& r, project::IdfExportSettings& v) {
            r.optional("units", v.units, anyInteger);
            r.optional("origin_mode", v.originMode, anyInteger);
            r.optional("user_origin_x", v.userOriginX, anyReal);
            r.optional("user_origin_y", v.userOriginY, anyReal);
            r.optional("include_unspecified", v.includeUnspecified, boolean);
            r.optional("include_dnp", v.includeDnp, boolean);
            r.optional("calculate_height_from_models", v.calculateHeightFromModels, boolean);
            r.optional("part_number_field", v.partNumberField, anyString);
        });

        const auto boardSettings = objectOf<project::BoardSettings>([](ObjectReader& r, project::BoardSettings& v) {
            r.optional("design_settings", v.designSettings, designSettings);
            r.optional("layer_presets", v.layerPresets, arrayOf(layerPreset));
            r.optional("viewports", v.viewports, arrayOf(viewport));
            r.optional("3dviewports", v.viewports3d, arrayOf(viewport3d));
            r.optional("layer_pairs", v.layerPairs, arrayOf(layerPair));
            r.optional("ipc2581", v.ipc2581Settings, ipc2581Settings);
            r.optional("idf_export", v.idfExportSettings, idfExportSettings);
        });

        // --- pcbnew ------------------------------------------------------------------

        const auto findByProperties = objectOf<project::FindByProperties>(
            [](ObjectReader& r, project::FindByProperties& v) { r.optional("recent_queries", v.recentQueries, stringList); });

        const auto pcbnewLastPaths = objectOf<project::PcbnewLastPaths>([](ObjectReader& r, project::PcbnewLastPaths& v) {
            r.optional("netlist", v.netlist, anyString);
            r.optional("idf", v.idf, anyString);
            r.optional("vrml", v.vrml, anyString);
            r.optional("specctra_dsn", v.specctraDsn, anyString);
            r.optional("plot", v.plot, anyString);
            r.optional("step", v.step, anyString);
        });

        const auto pcbnewSettings = objectOf<project::PcbnewSettings>([](ObjectReader& r, project::PcbnewSettings& v) {
            r.optional("page_layout_descr_file", v.pageLayoutDescriptionFile, anyString);
            r.optional("find_by_properties", v.findByProperties, findByProperties);
            r.optional("last_paths", v.lastPaths, pcbnewLastPaths);
        });

        // --- workspace ---------------------------------------------------------------

        const auto librarySourcePin = objectOf<project::LibrarySourcePin>([](ObjectReader& r, project::LibrarySourcePin& v) {
            r.optional("token", v.token, anyString);
            r.optional("label", v.label, anyString);
        });

        const auto librarySource = objectOf<project::LibrarySource>([](ObjectReader& r, project::LibrarySource& v) {
            r.optional("id", v.id, anyString);
            r.optional("backend_id", v.backendId, anyString);
            r.optional("locator", v.locator, anyString);
            r.optional("name", v.name, anyString);
            r.optional("prefix", v.prefix, anyString);
            r.optional("pin", v.pin, librarySourcePin);
        });

        const auto workspace = objectOf<project::Workspace>([](ObjectReader& r, project::Workspace& v) {
            r.optional("backend", v.backend, anyString);
            r.optional("workspace_id", v.workspaceId, anyString);
            r.optional("binding", v.binding, anyString);
            r.optional("library_sources", v.librarySources, arrayOf(librarySource));
        });

        // --- root --------------------------------------------------------------------

        const auto projectDocument = objectOf<project::Content>([](ObjectReader& r, project::Content& v) {
            r.optional("meta", v.metadata, metadata);
            r.optional("sheets", v._legacy.sheets(), arrayOf(LegacyEntryParser{}));
            r.optional("boards", v._legacy.boards(), arrayOf(LegacyEntryParser{}));
            r.optional("text_variables", v.textVariables, mapOf(anyString));
            r.optional("libraries", v.librarySettings, librarySettings);
            r.optional("cvpcb", v.cvpcbSettings, cvpcbSettings);
            r.optional("schematic", v.schematicSettings, schematicSettings);
            r.optional("erc", v.ercSettings, ercSettings);
            r.optional("net_settings", v.netSettings, netSettings);
            r.optional("component_class_settings", v.componentClassSettings, componentClassSettings);
            r.optional("tuning_profiles", v.tuningProfiles, tuningProfiles);
            r.optional("time_domain_parameters", v._legacy.timeDomainParameters(), AnyObjectParser{});
            r.optional("board", v.boardSettings, boardSettings);
            r.optional("pcbnew", v.pcbnewSettings, pcbnewSettings);
            r.optional("workspace", v.workspace, workspace);
        });

    }  // namespace

    project::NetClassPattern::NetClassPattern(std::string text, std::string theNetclass, Json theExtra)
        : patternText(std::move(text)), pattern(compile(patternText)), netclass(std::move(theNetclass)), extra(std::move(theExtra)) {}

    namespace {

        /// The length of a numeric repetition count at the start of `text`, `{m}`, `{m,}` or
        /// `{m,n}`, or 0 if it does not start with one.
        std::size_t countAt(std::string_view text) {
            std::size_t at = 1;
            const auto digits = [&] {
                const std::size_t from = at;
                while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
                    ++at;
                }
                return at > from;
            };
            if (!digits()) {
                return 0;
            }
            if (at < text.size() && text[at] == ',') {
                ++at;
                (void)digits();
            }
            return at < text.size() && text[at] == '}' ? at + 1 : 0;
        }

        /// `text`, a regular expression in KiCad's advanced dialect, as one in the dialect
        /// std::regex takes: braces that do not form a numeric repetition count are literal
        /// there, and escaped here.  *Its other differences from ECMAScript are not taken in.
        std::string withLiteralBraces(std::string_view text) {
            std::string out;
            bool inBrackets = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (c == '\\' && i + 1 < text.size()) {
                    out += c;
                    out += text[++i];
                } else if (inBrackets) {
                    out += c;
                    inBrackets = c != ']';
                } else if (c == '[') {
                    out += c;
                    inBrackets = true;
                    // A `]` straight after the opening, or after a `^` there, is one of the set.
                    if (i + 1 < text.size() && text[i + 1] == '^') {
                        out += text[++i];
                    }
                    if (i + 1 < text.size() && text[i + 1] == ']') {
                        out += text[++i];
                    }
                } else if (c == '{') {
                    if (const std::size_t count = countAt(text.substr(i)); count > 0) {
                        out += text.substr(i, count);
                        i += count - 1;
                    } else {
                        out += "\\{";
                    }
                } else if (c == '}') {
                    out += "\\}";
                } else {
                    out += c;
                }
            }
            return out;
        }

    }  // namespace

    std::regex project::NetClassPattern::compile(const std::string& text) {
        std::string wildcard;
        for (const char c : text) {
            if (c == '*') {
                wildcard += ".*";
            } else if (c == '?') {
                wildcard += '.';
            } else {
                if (std::string_view("\\^$.|+()[]{}").find(c) != std::string_view::npos) {
                    wildcard += '\\';
                }
                wildcard += c;
            }
        }
        // Either form, each matched against the whole name; a regular expression that is not
        // one leaves the wildcard alone.
        try {
            return std::regex("(?:" + wildcard + ")|(?:" + withLiteralBraces(text) + ")");
        } catch (const std::regex_error&) {
            return std::regex(wildcard);
        }
    }

    Result<ReadResult<Project>> Project::fromJson(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, displayPath("") + ": expected an object, found " + describe(document)});
        }
        if (options.upgradeSettings) {
            Json current = document;
            std::vector<Error> kept;
            if (auto done = detail::upgradeProject(current, kept); !done) {
                return std::unexpected(std::move(done.error()));
            }
            ReadOptions plain = options;
            plain.upgradeSettings = false;
            auto read = Project::fromJson(current, plain);
            if (read) {
                read->diagnostics.insert(read->diagnostics.begin(), kept.begin(), kept.end());
            }
            return read;
        }
        ParseContext ctx(options.validation);
        auto parsed = projectDocument(ctx, document, "");
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        // The root object can only be rejected through a reported problem,
        // which in strict mode is caught above.
        return ReadResult<Project>{Project(std::move(parsed).value_or(project::Content{})), ctx.takeDiagnostics()};
    }

}  // namespace qicad
