/// @file
/// kicad_show: read a KiCad project (.kicad_pro), board (.kicad_pcb),
/// footprint (.kicad_mod), schematic (.kicad_sch), symbol library
/// (.kicad_sym), custom design-rules (.kicad_dru), worksheet (.kicad_wks),
/// jobset (.kicad_jobset) or database library (.kicad_dbl) file, a library table (fp-lib-table, sym-lib-table), a footprint
/// (.pretty) or symbol (.kicad_symdir) library directory, or a design block
/// (.kicad_block) or design-block library (.kicad_blocks) directory, and
/// display its contents.
///
///   kicad_show [--lenient] [--normalized] FILE|DIRECTORY
///
/// The default output is an indented, human-readable listing of every value
/// present in the file, with units and enumeration names.  Members the
/// library does not interpret are listed as "[unknown]" (projects) or shown
/// as compact S-expressions marked "kept verbatim" (boards).  --normalized
/// (or --json for projects) prints the validated document as the library
/// writes it instead.  Warnings and errors are logged on standard error, a
/// line each giving the time, the level, the component (read or write) and
/// the message.
#include <array>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <variant>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/BoardMetadata.hpp"
#include "QiCad/Board/ConstraintItem.hpp"
#include "QiCad/Board/DimensionItem.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/GeneratedItem.hpp"
#include "QiCad/Board/GridItem.hpp"
#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ReferencePointItem.hpp"
#include "QiCad/Board/Setup.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/StackupTableItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TargetItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/Constraint.hpp"
#include "QiCad/CustomRules/Expressions.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlock/Reading.hpp"
#include "QiCad/DesignBlockLibrary.hpp"
#include "QiCad/DesignBlockLibrary/Members.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/Jobset/Job.hpp"
#include "QiCad/Jobset/KeptRecord.hpp"
#include "QiCad/Jobset/Output.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LibraryTable/Options.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/BoardDefaults.hpp"
#include "QiCad/Project/BoardExportSettings.hpp"
#include "QiCad/Project/BoardSettings.hpp"
#include "QiCad/Project/ComponentClassSettings.hpp"
#include "QiCad/Project/DesignSettings.hpp"
#include "QiCad/Project/ERCSettings.hpp"
#include "QiCad/Project/LegacyEntry.hpp"
#include "QiCad/Project/LibrarySettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "QiCad/Project/PcbnewSettings.hpp"
#include "QiCad/Project/SchematicSettings.hpp"
#include "QiCad/Project/TuningProfiles.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ConnectivityItems.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/RuleAreaItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TableItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"
#include "QiCad/Unrecognized.hpp"
#include "QiCad/Worksheet.hpp"
#include "QiCad/Worksheet/Coordinate.hpp"
#include "QiCad/Worksheet/GeometryItem.hpp"
#include "QiCad/Worksheet/ItemBase.hpp"
#include "QiCad/Worksheet/TextItem.hpp"
#include "QiCad/Worksheet/Versions.hpp"

#include "Detail/Logger.hpp"

namespace {

    using qicad::detail::Logger;

    const Logger readLogger("read");
    const Logger writeLogger("write");

    // --- value formatting --------------------------------------------------------

    std::string fmt(const qicad::Generator& g) {
        return std::format("\"{}\"{}", g.name, g.version ? " version \"" + *g.version + "\"" : std::string());
    }

    std::string fmt(bool v) {
        return v ? "yes" : "no";
    }

    std::string fmt(std::int64_t v) {
        return std::to_string(v);
    }

    std::string fmt(double v) {
        return std::format("{}", v);
    }

    std::string fmt(const std::string& v) {
        return qicad::Json(v).dump();
    }  // quoted and escaped

    std::string fmt(const qicad::Json& v) {
        return v.dump();
    }

    std::string fmt(const qicad::Uuid& v) {
        return fmt(v.str());
    }

    std::string fmt(qicad::Severity v) {
        return std::string(qicad::to_string(v));
    }

    std::string fmt(qicad::project::ConditionsOperator v) {
        return v == qicad::project::ConditionsOperator::All ? "ALL" : "ANY";
    }

    std::string fmt(qicad::project::TuningProfileType v) {
        switch (v) {
            case qicad::project::TuningProfileType::SingleEnded:
                return "single-ended";
            case qicad::project::TuningProfileType::Differential:
                return "differential";
        }
        return std::format("{} (undefined)", static_cast<std::int64_t>(v));
    }

    std::string fmt(const qicad::Point2d& p) {
        return std::format("({}, {})", fmt(p.x()), fmt(p.y()));
    }

    /// In degrees, after the value as held when it is held in another unit.
    std::string fmt(const qicad::Angled& a) {
        const std::string degrees = fmt(a.degrees()) + "°";
        return a.unit() == qicad::AngleUnit::Degrees ? degrees : std::format("{} ({})", qicad::to_string(a), degrees);
    }

    std::string fmt(const qicad::geo::RigidTransform& p) {
        return std::format("({}, {}){}", fmt(p.position.x()), fmt(p.position.y()), p.angle != qicad::Angled::degrees(0.0) ? " rotated " + fmt(p.angle) : "");
    }

    std::string fmt(const qicad::Vector3d& v) {
        return std::format("({}, {}, {})", v.x(), v.y(), v.z());
    }

    std::string fmt(const qicad::board::ChamferCorners& c) {
        std::string corners;
        const auto add = [&](bool on, std::string_view name) {
            if (on) {
                corners += (corners.empty() ? "" : ", ") + std::string(name);
            }
        };
        add(c.topLeft, "top_left");
        add(c.topRight, "top_right");
        add(c.bottomLeft, "bottom_left");
        add(c.bottomRight, "bottom_right");
        return corners.empty() ? std::string("(none)") : corners;
    }

    std::string fmt(const qicad::NetName& n) {
        return fmt(n.name);
    }

    std::string fmt(const qicad::Margins& m) {
        return std::format("{} {} {} {}", fmt(m.left), fmt(m.top), fmt(m.right), fmt(m.bottom));
    }

    std::string fmt(const qicad::Color4f& c) {
        return std::format("rgba({}, {}, {}, {})", c.r(), c.g(), c.b(), fmt(c.a()));
    }

    std::string fmt(const qicad::Unrecognized& u) {
        const std::string out = u.text();
        return out.size() > 110 ? out.substr(0, 107) + "..." : out;
    }

    std::string fmt(const qicad::Comment& c) {
        return "#" + c.text;
    }

    std::string fmt(const qicad::PathArc& a) {
        return "arc " + fmt(a.start) + " " + fmt(a.mid) + " " + fmt(a.end);
    }

    std::string fmt(const qicad::ExtraItem& e) {
        return qicad::visit([](const auto& v) { return fmt(v); }, e);
    }

    std::string fmt(const qicad::worksheet::Coordinate& c) {
        return std::format("({}, {}) from {}", fmt(c.x), fmt(c.y), qicad::worksheet::to_string(c.anchor));
    }

    std::string fmt(const qicad::PathElement& e) {
        return qicad::visit([](const auto& v) { return fmt(v); }, e);
    }

    std::string fmt(const qicad::geo::BRep2d::Edge& e) {
        return qicad::visit(
            [](const auto& v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, qicad::geo::Line2d>) {
                    return "line " + fmt(v.start) + " " + fmt(v.end);
                } else if constexpr (std::is_same_v<T, qicad::geo::Arc2d>) {
                    return "arc " + fmt(v.startPoint()) + " " + fmt(v.midPoint()) + " " + fmt(v.endPoint());
                } else if constexpr (std::is_same_v<T, qicad::geo::EllipseArc2d>) {
                    return "ellipse arc " + fmt(v.startPoint()) + " " + fmt(v.endPoint());
                } else if constexpr (std::is_same_v<T, qicad::geo::OffsetCurve2d>) {
                    return "offset " + std::to_string(v.distance) + " " + fmt(v.startPoint()) + " " + fmt(v.endPoint());
                } else {
                    return "bezier " + fmt(v.start) + " " + fmt(v.control1) + " " + fmt(v.control2) + " " + fmt(v.end);
                }
            },
            e);
    }

    template <class T>
    std::string fmt(const std::vector<T>& values) {
        if (values.empty()) {
            return "(none)";
        }
        std::string out;
        for (const auto& v : values) {
            out += (out.empty() ? "" : ", ") + fmt(v);
        }
        return out;
    }

    // --- indented output ---------------------------------------------------------

    /// Prints indented lines, in sections.
    class Printer {
    public:
        explicit Printer(std::ostream& out) : _out(out) {}

        void line(std::string_view text) { _out << std::string(_depth * 2, ' ') << text << '\n'; }

        template <class F>
        void section(std::string_view title, F&& body) {
            line(title);
            ++_depth;
            body();
            --_depth;
        }

        /// A section shown only when the optional group is present.
        template <class T, class F>
        void group(std::string_view title, const std::optional<T>& value, F&& body) {
            if (value) {
                section(title, [&] { body(*value); });
            }
        }

        template <class T>
        void field(std::string_view label, const std::optional<T>& value, std::string_view unit = {}) {
            if (value) {
                line(std::format("{}: {}{}{}", label, fmt(*value), unit.empty() ? "" : " ", unit));
            }
        }

        /// A plain member, shown always; a flag only when set, and a string only
        /// when not empty.
        template <class T>
        void field(std::string_view label, const T& value, std::string_view unit = {}) {
            line(std::format("{}: {}{}{}", label, fmt(value), unit.empty() ? "" : " ", unit));
        }

        void field(std::string_view label, bool value) {
            if (value) {
                line(std::format("{}: {}", label, fmt(value)));
            }
        }

        void field(std::string_view label, const std::string& value) {
            if (!value.empty()) {
                line(std::format("{}: {}", label, value));
            }
        }

        /// A list, shown only when it has entries.
        template <class T>
        void field(std::string_view label, const std::vector<T>& value) {
            if (!value.empty()) {
                line(std::format("{}: {}", label, fmt(value)));
            }
        }

        template <class T>
        void entries(std::string_view title, const std::optional<std::map<std::string, T>>& map) {
            if (!map) {
                return;
            }
            if (map->empty()) {
                line(std::format("{}: (none)", title));
                return;
            }
            section(title, [&] {
                for (const auto& [key, value] : *map) {
                    line(std::format("{} = {}", fmt(key), fmt(value)));
                }
            });
        }

        /// Members preserved but not interpreted by the library.
        void unknown(const qicad::Json& extra) {
            if (!extra.is_object()) {
                return;
            }
            for (const auto& [key, value] : extra.items()) {
                line(std::format("[unknown] {}: {}", key, value.dump()));
            }
        }

        void metadata(const std::optional<qicad::Metadata>& m) {
            if (!m) {
                return;
            }
            field("schema version", m->version);
            field("filename", m->filename);
            unknown(m->extra);
        }

    private:
        std::ostream& _out;
        std::size_t _depth = 0;
    };

    // --- sections ----------------------------------------------------------------

    void showSchematic(Printer& p, const qicad::project::SchematicSettings& s) {
        if (s.topLevelSheets) {
            p.section("Top-level sheets", [&] {
                for (std::size_t i = 0; i < s.topLevelSheets->size(); ++i) {
                    const auto& sheet = (*s.topLevelSheets)[i];
                    p.section(std::format("Sheet {}", i + 1), [&] {
                        p.field("uuid", sheet.uuid);
                        p.field("name", sheet.name);
                        p.field("filename", sheet.filename);
                        p.unknown(sheet.extra);
                    });
                }
            });
        }
        p.group("Drawing", s.drawing, [&](const qicad::project::SchematicDrawing& d) {
            if (d.fieldNames) {
                if (qicad::holdsAlternative<std::string>(*d.fieldNames)) {
                    p.line(std::format("field_names (legacy form): {}", fmt(qicad::get<std::string>(*d.fieldNames))));
                } else {
                    p.section("Field name templates", [&] {
                        for (const auto& f : std::get<0>(*d.fieldNames)) {
                            p.line(std::format("{}  visible: {}  url: {}", f.name ? fmt(*f.name) : "(unnamed)", f.visible ? fmt(*f.visible) : "-",
                                               f.url ? fmt(*f.url) : "-"));
                        }
                    });
                }
            }
            p.field("intersheets_ref_show", d.intersheetsReferenceShow);
            p.field("intersheets_ref_own_page", d.intersheetsReferenceOwnPage);
            p.field("intersheets_ref_short", d.intersheetsReferenceShort);
            p.field("intersheets_ref_prefix", d.intersheetsReferencePrefix);
            p.field("intersheets_ref_suffix", d.intersheetsReferenceSuffix);
            p.field("show_dnp_markers", d.showDnpMarkers);
            p.field("junction_size_choice", d.junctionSizeChoice);
            p.field("hop_over_size_choice", d.hopOverSizeChoice);
            p.field("dashed_lines_dash_length_ratio", d.dashedLinesDashLengthRatio);
            p.field("dashed_lines_gap_length_ratio", d.dashedLinesGapLengthRatio);
            p.field("default_line_thickness", d.defaultLineThickness, "mils");
            p.field("default_text_size", d.defaultTextSize, "mils");
            p.field("text_offset_ratio", d.textOffsetRatio);
            p.field("label_size_ratio", d.labelSizeRatio);
            p.field("overbar_offset_ratio", d.overbarOffsetRatio);
            p.field("pin_symbol_size", d.pinSymbolSize, "mils");
            p.field("operating_point_overlay_v_precision", d.operatingPointOverlayVPrecision);
            p.field("operating_point_overlay_v_range", d.operatingPointOverlayVRange);
            p.field("operating_point_overlay_i_precision", d.operatingPointOverlayIPrecision);
            p.field("operating_point_overlay_i_range", d.operatingPointOverlayIRange);
            p.unknown(d.extra);
        });
        if (s.busAliases) {
            p.section("Bus aliases", [&] {
                for (const auto& [alias, members] : *s.busAliases) {
                    p.line(std::format("{} = {}", fmt(alias), fmt(members)));
                }
            });
        }
        p.field("legacy_lib_dir", s._legacy.libraryDirectory);
        p.field("legacy_lib_list", s._legacy.libraryList);
        p.field("annotate_start_num", s.annotateStartNumber);
        p.group("Annotation", s.annotationSettings, [&](const qicad::project::AnnotationSettings& a) {
            p.field("sort_order", a.sortOrder);
            p.field("method", a.method);
            p.field("reused_sheet_suffixes", a.reusedSheetSuffixes);
            p.field("increment_pasted_suffix", a.incrementPastedSuffix);
            p.unknown(a.extra);
        });
        p.field("reuse_designators", s.reuseDesignators);
        p.field("used_designators", s.usedDesignators);
        p.field("subpart_id_separator", s.subpartIdSeparator, "(character code)");
        p.field("subpart_first_id", s.subpartFirstId, "(character code)");
        p.group("Symbol comparison", s.compareSymbols, [&](const qicad::project::SymbolComparison& c) {
            p.field("missing_fields", c.missingFields);
            p.field("extra_fields", c.extraFields);
            p.field("field_texts", c.fieldTexts);
            p.field("field_visibilities", c.fieldVisibilities);
            p.field("field_styles", c.fieldStyles);
            p.field("field_positions", c.fieldPositions);
            p.field("pin_name_number_visibilities", c.pinNameNumberVisibilities);
            p.field("pin_alt_function_definitions", c.pinAlternateFunctionDefinitions);
            p.field("exclude_from_board_flags", c.excludeFromBoardFlags);
            p.field("dnp_flags", c.dnpFlags);
            p.field("exclude_from_bom_flags", c.excludeFromBomFlags);
            p.field("exclude_from_position_file_flags", c.excludeFromPositionFileFlags);
            p.unknown(c.extra);
        });
        p.field("connection_grid_size", s.connectionGridSize, "mils");
        p.field("page_layout_descr_file", s.pageLayoutDescriptionFile);
        p.field("plot_directory", s.plotDirectory);
        p.field("bom_export_filename", s.bomExportFilename);
        p.field("bom_settings", s.bomSettings);
        p.field("bom_presets", s.bomPresets);
        p.field("bom_fmt_settings", s.bomFormatSettings);
        p.field("bom_fmt_presets", s.bomFormatPresets);
        p.unknown(s.extra);
    }

    void showPinMap(Printer& p, const qicad::project::PinMap& map) {
        static constexpr std::array<std::string_view, qicad::project::pinTypeCount> names = {
            "input",       "output",      "bidirectional", "tri-state",      "passive",      "not internally connected",
            "unspecified", "power input", "power output",  "open collector", "open emitter", "not connected"};
        p.section("Pin map (. ok, W warning, E error, U unconnected, digits undefined; columns in row order)", [&] {
            std::string header(27, ' ');
            for (std::size_t c = 0; c < qicad::project::pinTypeCount; ++c) {
                header += std::format("{:>3}", c + 1);
            }
            p.line(header);
            for (std::size_t r = 0; r < qicad::project::pinTypeCount; ++r) {
                std::string row = std::format("{:>2} {:<24}", r + 1, names[r]);
                for (const auto cell : map[r]) {
                    switch (cell) {
                        case qicad::project::PinConflict::Ok:
                            row += "  .";
                            break;
                        case qicad::project::PinConflict::Warning:
                            row += "  W";
                            break;
                        case qicad::project::PinConflict::Error:
                            row += "  E";
                            break;
                        case qicad::project::PinConflict::Unconnected:
                            row += "  U";
                            break;
                        default:
                            row += std::format("{:>3}", static_cast<std::int64_t>(cell));
                            break;
                    }
                }
                p.line(row);
            }
        });
    }

    void showErc(Printer& p, const qicad::project::ErcSettings& e) {
        p.metadata(e.metadata);
        p.entries("Rule severities", e.ruleSeverities);
        if (!e.ercExclusions.empty()) {
            p.section(std::format("Exclusions ({})", e.ercExclusions.size()), [&] {
                for (const auto& exclusion : e.ercExclusions) {
                    p.line(exclusion.dump());
                }
            });
        }
        if (e.pinMap) {
            showPinMap(p, *e.pinMap);
        }
        p.unknown(e.extra);
    }

    void showNetSettings(Printer& p, const qicad::project::NetSettings& n) {
        p.metadata(n.metadata);
        if (!n.classes.empty()) {
            for (const auto& c : n.classes) {
                p.section(std::format("Net class {}", fmt(c.name)), [&] {
                    p.field("priority", c.priority);
                    p.field("schematic_color", c.schematicColor);
                    p.field("pcb_color", c.pcbColor);
                    p.field("clearance", c.clearance, "mm");
                    p.field("track_width", c.trackWidth, "mm");
                    p.field("via_diameter", c.viaDiameter, "mm");
                    p.field("via_drill", c.viaDrill, "mm");
                    p.field("microvia_diameter", c.microviaDiameter, "mm");
                    p.field("microvia_drill", c.microviaDrill, "mm");
                    p.field("diff_pair_width", c.differentialPairWidth, "mm");
                    p.field("diff_pair_gap", c.differentialPairGap, "mm");
                    p.field("diff_pair_via_gap", c.differentialPairViaGap, "mm");
                    p.field("wire_width", c.wireWidth, "mils");
                    p.field("bus_width", c.busWidth, "mils");
                    p.field("line_style", c.lineStyle);
                    p.field("tuning_profile", c.tuningProfile);
                    p.unknown(c.extra);
                });
            }
        }
        const auto nullable = [&](std::string_view title, std::string_view key, const auto& map) {
            if (map.empty() && n.nullMaps.contains(std::string(key))) {
                p.line(std::format("{}: (none; written as null)", title));
            } else if (!map.empty()) {
                p.entries(title, std::optional(map));
            }
        };
        nullable("Net colours", "net_colors", n.netColors);
        nullable("Net class assignments", "netclass_assignments", n.netclassAssignments);
        if (!n.netclassPatterns.empty()) {
            p.section("Net class patterns", [&] {
                for (const auto& pattern : n.netclassPatterns) {
                    p.line(std::format("{} -> {}", fmt(pattern.patternText), fmt(pattern.netclass)));
                    p.unknown(pattern.extra);
                }
            });
        }
        nullable("Net chain component classes", "net_chain_classes", n.netChainClasses);
        nullable("Net chain net classes", "net_chain_netclasses", n.netChainNetclasses);
        p.unknown(n.extra);
    }

    void showComponentClasses(Printer& p, const qicad::project::ComponentClassSettings& c) {
        p.metadata(c.metadata);
        p.group("Sheet component classes", c.sheetComponentClasses, [&](const qicad::project::SheetComponentClasses& s) {
            p.field("enabled", s.enabled);
            p.unknown(s.extra);
        });
        if (!c.assignments.empty()) {
            for (const auto& a : c.assignments) {
                p.section(std::format("Assignment {}", a.componentClass ? fmt(*a.componentClass) : "(unnamed)"), [&] {
                    p.field("conditions_operator", a.conditionsOperator);
                    if (!a.conditions.empty()) {
                        for (const auto& cond : a.conditions) {
                            p.line(std::format("{}: primary {} secondary {}", cond.key(), cond.primary ? fmt(*cond.primary) : "-",
                                               cond.secondary ? fmt(*cond.secondary) : "-"));
                            p.unknown(cond.extra);
                        }
                    }
                    p.unknown(a.extra);
                });
            }
        }
        p.unknown(c.extra);
    }

    void showTuningProfiles(Printer& p, const qicad::project::TuningProfiles& t) {
        p.metadata(t.metadata);
        if (!t.tuningProfilesImpedanceGeometric.empty()) {
            for (const auto& profile : t.tuningProfilesImpedanceGeometric) {
                p.section(std::format("Impedance profile {}", profile.profileName ? fmt(*profile.profileName) : "(unnamed)"), [&] {
                    p.field("type", profile.type);
                    p.field("target_impedance", profile.targetImpedance, "ohm");
                    p.field("frequency", profile.frequency, "Hz");
                    p.field("model_solder_mask", profile.modelSolderMask);
                    p.field("enable_time_domain_tuning", profile.enableTimeDomainTuning);
                    p.field("via_prop_delay", profile.viaPropagationDelay, "ps");
                    p.field("net_chain_bridge_prop_delay", profile.netChainBridgePropagationDelay, "ps");
                    if (!profile.layerEntries.empty()) {
                        for (const auto& e : profile.layerEntries) {
                            p.section("Layer entry", [&] {
                                p.field("signal_layer", e.signalLayer);
                                p.field("top_reference_layer", e.topReferenceLayer);
                                p.field("bottom_reference_layer", e.bottomReferenceLayer);
                                p.field("width", e.width, "internal units");
                                p.field("diff_pair_gap", e.differentialPairGap, "internal units");
                                p.field("delay", e.delay, "ps");
                                p.unknown(e.extra);
                            });
                        }
                    }
                    if (!profile.viaOverrides.empty()) {
                        for (const auto& o : profile.viaOverrides) {
                            p.section("Via override", [&] {
                                p.field("signal_layer_from", o.signalLayerFrom);
                                p.field("signal_layer_to", o.signalLayerTo);
                                p.field("via_layer_from", o.viaLayerFrom);
                                p.field("via_layer_to", o.viaLayerTo);
                                p.field("delay", o.delay, "ps");
                                p.unknown(o.extra);
                            });
                        }
                    }
                    p.unknown(profile.extra);
                });
            }
        }
        p.unknown(t.extra);
    }

    void showDesignSettings(Printer& p, const qicad::project::DesignSettings& d) {
        p.metadata(d.metadata);
        if (!d.trackWidths.empty()) {
            p.line(std::format("track_widths: {} mm", fmt(d.trackWidths)));
        }
        if (!d.viaDimensions.empty()) {
            p.section("Via dimensions", [&] {
                for (const auto& v : d.viaDimensions) {
                    p.line(std::format("diameter {} mm, drill {} mm", v.diameter ? fmt(*v.diameter) : "-", v.drill ? fmt(*v.drill) : "-"));
                    p.unknown(v.extra);
                }
            });
        }
        if (!d.differentialPairDimensions.empty()) {
            p.section("Differential pair dimensions", [&] {
                for (const auto& v : d.differentialPairDimensions) {
                    p.line(std::format("width {} mm, gap {} mm, via gap {} mm", v.width ? fmt(*v.width) : "-", v.gap ? fmt(*v.gap) : "-",
                                       v.viaGap ? fmt(*v.viaGap) : "-"));
                    p.unknown(v.extra);
                }
            });
        }
        p.field("drc_exclusions", d.drcExclusions);
        p.entries("Rule severities", d.ruleSeverities);
        p.group("Rules", d.rules, [&](const qicad::project::DesignRules& r) {
            for (const auto& [key, limit] : r.minLimits) {
                p.line(std::format("{}: {} mm", key, fmt(limit)));
            }
            p.field("min_resolved_spokes", r.minResolvedSpokes);
            p.field("max_error", r.maxError, "mm");
            p.field("solder_mask_clearance", r.solderMaskClearance, "mm");
            p.field("solder_mask_min_width", r.solderMaskMinWidth, "mm");
            p.field("solder_mask_to_copper_clearance", r.solderMaskToCopperClearance, "mm");
            p.field("solder_paste_clearance", r.solderPasteClearance, "mm");
            p.field("solder_paste_margin_ratio", r.solderPasteMarginRatio);
            p.field("use_height_for_length_calcs", r.useHeightForLengthCalculations);
            p.unknown(r.extra);
        });
        p.group("Defaults", d.defaults, [&](const qicad::project::BoardDefaults& b) {
            p.field("board_outline_line_width", b.boardOutlineLineWidth, "mm");
            p.field("copper_line_width", b.copperLineWidth, "mm");
            p.field("courtyard_line_width", b.courtyardLineWidth, "mm");
            p.field("fab_line_width", b.fabricationLineWidth, "mm");
            p.field("other_line_width", b.otherLineWidth, "mm");
            p.field("silk_line_width", b.silkscreenLineWidth, "mm");
            const auto text = [&](std::string_view layer, const qicad::project::TextDefaults& t) {
                if (t == qicad::project::TextDefaults{}) {
                    return;
                }
                p.section(std::format("{} text", layer), [&] {
                    p.field("size_h", t.horizontalSize, "mm");
                    p.field("size_v", t.verticalSize, "mm");
                    p.field("thickness", t.thickness, "mm");
                    p.field("italic", t.italic);
                    p.field("upright", t.upright);
                });
            };
            text("Copper", b.copperText);
            text("Fab", b.fabricationText);
            text("Other", b.otherText);
            text("Silk", b.silkscreenText);
            p.field("apply_defaults_to_fp_fields", b.applyDefaultsToFootprintFields);
            p.field("apply_defaults_to_fp_text", b.applyDefaultsToFootprintText);
            p.field("apply_defaults_to_fp_shapes", b.applyDefaultsToFootprintShapes);
            p.field("apply_defaults_to_fp_dimensions", b.applyDefaultsToFootprintDimensions);
            p.field("apply_defaults_to_fp_barcodes", b.applyDefaultsToFootprintBarcodes);
            p.group("Pads", b.pads, [&](const qicad::project::PadDefaults& pad) {
                p.field("width", pad.width, "mm");
                p.field("height", pad.height, "mm");
                p.field("drill", pad.drill, "mm");
                p.unknown(pad.extra);
            });
            p.group("Zones", b.zones, [&](const qicad::project::ZoneDefaults& z) {
                p.field("min_clearance", z.minClearance, "mm");
                p.field("min_thickness", z.minThickness, "mm");
                p.field("fill_mode", z.fillMode);
                p.field("hatch_thickness", z.hatchThickness, "mm");
                p.field("hatch_gap", z.hatchGap, "mm");
                p.field("hatch_orientation", z.hatchOrientation);
                p.field("hatch_smoothing_level", z.hatchSmoothingLevel);
                p.field("hatch_smoothing_value", z.hatchSmoothingValue);
                p.field("border_display_style", z.borderDisplayStyle);
                p.field("border_hatch_pitch", z.borderHatchPitch, "mm");
                p.field("pad_connection", z.padConnection);
                p.field("thermal_relief_gap", z.thermalReliefGap, "mm");
                p.field("thermal_relief_spoke_width", z.thermalReliefSpokeWidth, "mm");
                p.field("corner_smoothing", z.cornerSmoothing);
                p.field("corner_radius", z.cornerRadius, "mm");
                p.field("remove_islands", z.removeIslands);
                p.field("min_island_area", z.minIslandArea, "mm²");
                p.unknown(z.extra);
            });
            p.group("Dimensions", b.dimensions, [&](const qicad::project::DimensionDefaults& dim) {
                p.field("units_format", dim.unitsFormat);
                p.field("text_position", dim.textPosition);
                p.field("suppress_zeroes", dim.suppressZeroes);
                p.field("keep_text_aligned", dim.keepTextAligned);
                p.field("arrow_length", dim.arrowLength, "nm");
                p.field("extension_offset", dim.extensionOffset, "nm");
                p.unknown(dim.extra);
            });
            p.field("dimension_units", b.dimensionUnits);
            p.field("dimension_precision", b.dimensionPrecision);
            p.unknown(b.extra);
        });
        const auto teardrops = [&](std::string_view title, const std::optional<std::vector<qicad::project::TeardropOptions>>& list) {
            if (!list) {
                return;
            }
            for (const auto& t : *list) {
                p.section(title, [&] {
                    p.field("td_target_name", t.targetName);
                    p.field("td_onpthpad", t.onPthPad);
                    p.field("td_onsmdpad", t.onSmdPad);
                    p.field("td_ontrackend", t.onTrackEnd);
                    p.field("td_onvia", t.onVia);
                    p.field("td_onroundshapesonly", t.onRoundShapesOnly);
                    p.field("td_allow_use_two_tracks", t.allowUseTwoTracks);
                    p.field("td_on_pad_in_zone", t.onPadInZone);
                    p.field("td_curve_segcount", t.curveSegmentCount);
                    p.field("td_height_ratio", t.heightRatio);
                    p.field("td_length_ratio", t.lengthRatio);
                    p.field("td_maxheight", t.maxHeight, "mm");
                    p.field("td_maxlen", t.maxLength, "mm");
                    p.field("td_width_to_size_filter_ratio", t.widthToSizeFilterRatio);
                    p.unknown(t.extra);
                });
            }
        };
        teardrops("Teardrop options", d.teardropOptions);
        teardrops("Teardrop parameters", d.teardropParameters);
        p.group("Tuning pattern settings", d.tuningPatternSettings, [&](const qicad::project::TuningPatternSettings& s) {
            const auto defaults = [&](const qicad::project::TuningPatternDefaults& t) {
                p.field("spacing", t.spacing, "mm");
                p.field("min_amplitude", t.minAmplitude, "mm");
                p.field("max_amplitude", t.maxAmplitude, "mm");
                p.field("corner_radius_percentage", t.cornerRadiusPercentage, "%");
                p.field("corner_style", t.cornerStyle);
                p.field("single_sided", t.singleSided);
                p.unknown(t.extra);
            };
            p.group("Single track", s.singleTrackDefaults, defaults);
            p.group("Differential pair", s.differentialPairDefaults, defaults);
            p.group("Differential pair skew", s.differentialPairSkewDefaults, defaults);
            p.unknown(s.extra);
        });
        p.field("zones_allow_external_fillets", d.zonesAllowExternalFillets);
        p.unknown(d.extra);
    }

    void showBoard(Printer& p, const qicad::project::BoardSettings& b) {
        p.group("Design settings", b.designSettings, [&](const qicad::project::DesignSettings& d) { showDesignSettings(p, d); });
        if (!b.layerPresets.empty()) {
            for (const auto& l : b.layerPresets) {
                p.section(std::format("Layer preset {}", l.name ? fmt(*l.name) : "(unnamed)"), [&] {
                    p.field("activeLayer", l.activeLayer);
                    p.field("flipBoard", l.flipBoard);
                    p.field("layers", l.layers);
                    p.field("renderLayers", l.renderLayers);
                    p.unknown(l.extra);
                });
            }
        }
        if (!b.viewports.empty()) {
            for (const auto& v : b.viewports) {
                p.section(std::format("Viewport {}", v.name ? fmt(*v.name) : "(unnamed)"), [&] {
                    p.field("x", v.x);
                    p.field("y", v.y);
                    p.field("w", v.w);
                    p.field("h", v.h);
                    p.unknown(v.extra);
                });
            }
        }
        if (!b.viewports3d.empty()) {
            for (const auto& v : b.viewports3d) {
                p.section(std::format("3D viewport {}", v.name ? fmt(*v.name) : "(unnamed)"), [&] {
                    for (std::size_t row = 0; row < 4; ++row) {
                        std::string text;
                        for (std::size_t col = 0; col < 4; ++col) {
                            const auto& cell = v.matrix[row * 4 + col];
                            text += std::format("{:>10}", cell ? fmt(*cell) : "-");
                        }
                        p.line(text);
                    }
                    p.unknown(v.extra);
                });
            }
        }
        if (!b.layerPairs.empty()) {
            p.section("Layer pairs", [&] {
                for (const auto& l : b.layerPairs) {
                    p.line(std::format("{}: {} / {}, enabled {}", l.name ? fmt(*l.name) : "(unnamed)", l.topLayer ? fmt(*l.topLayer) : "-",
                                       l.bottomLayer ? fmt(*l.bottomLayer) : "-", l.enabled ? fmt(*l.enabled) : "-"));
                    p.unknown(l.extra);
                }
            });
        }
        p.group("IPC-2581", b.ipc2581Settings, [&](const qicad::project::Ipc2581Settings& i) {
            p.field("internal_id", i.internalId);
            p.field("mpn", i.manufacturerPartNumber);
            p.field("mfg", i.manufacturer);
            p.field("distpn", i.distributorPartNumber);
            p.field("dist", i.dist);
            p.field("bom_rev", i.bomRevision);
            p.field("sch_revision", i.schematicRevision);
            p.field("mode", i.mode);
            p.field("sections", i.sections);
            p.field("net_names", i.netNames);
            p.field("ref_des", i.referenceDesignator);
            p.field("custom_sections", i.customSections);
            p.unknown(i.extra);
        });
        p.group("IDF export", b.idfExportSettings, [&](const qicad::project::IdfExportSettings& i) {
            p.field("units", i.units);
            p.field("origin_mode", i.originMode);
            p.field("user_origin_x", i.userOriginX);
            p.field("user_origin_y", i.userOriginY);
            p.field("include_unspecified", i.includeUnspecified);
            p.field("include_dnp", i.includeDnp);
            p.field("calculate_height_from_models", i.calculateHeightFromModels);
            p.field("part_number_field", i.partNumberField);
            p.unknown(i.extra);
        });
        p.unknown(b.extra);
    }

    void showPcbnew(Printer& p, const qicad::project::PcbnewSettings& s) {
        p.field("page_layout_descr_file", s.pageLayoutDescriptionFile);
        p.group("Find by properties", s.findByProperties, [&](const qicad::project::FindByProperties& f) {
            p.field("recent_queries", f.recentQueries);
            p.unknown(f.extra);
        });
        p.group("Last paths", s.lastPaths, [&](const qicad::project::PcbnewLastPaths& l) {
            p.field("netlist", l.netlist);
            p.field("idf", l.idf);
            p.field("vrml", l.vrml);
            p.field("specctra_dsn", l.specctraDsn);
            p.field("plot", l.plot);
            p.field("step", l.step);
            p.unknown(l.extra);
        });
        p.unknown(s.extra);
    }

    void showProject(Printer& p, const std::filesystem::path& file, const qicad::Project& project) {
        p.section(std::format("Project {}", file.filename().string()), [&] {
            p.metadata(project.metadata());
            const auto legacy = [&](std::string_view title, const std::optional<std::vector<qicad::project::LegacyEntry>>& list) {
                if (list && !list->empty()) {
                    p.section(title, [&] {
                        for (const auto& e : *list) {
                            p.line(std::format("{} {}", e.uuid.str(), fmt(e.name)));
                        }
                    });
                }
            };
            legacy("Legacy sheets", project._legacy().sheets());
            legacy("Legacy boards", project._legacy().boards());
            p.entries("Text variables", project.textVariables());
            p.group("Libraries", project.librarySettings(), [&](const qicad::project::LibrarySettings& l) {
                p.field("pinned_symbol_libs", l.pinnedSymbolLibraries);
                p.field("pinned_footprint_libs", l.pinnedFootprintLibraries);
                p.field("pinned_design_block_libs", l.pinnedDesignBlockLibraries);
                p.unknown(l.extra);
            });
            p.group("CvPcb", project.cvpcbSettings(), [&](const qicad::project::CvpcbSettings& c) {
                p.field("equivalence_files", c.equivalenceFiles);
                p.unknown(c.extra);
            });
            p.group("Schematic", project.schematicSettings(), [&](const qicad::project::SchematicSettings& s) { showSchematic(p, s); });
            p.group("ERC", project.ercSettings(), [&](const qicad::project::ErcSettings& e) { showErc(p, e); });
            p.group("Net settings", project.netSettings(), [&](const qicad::project::NetSettings& n) { showNetSettings(p, n); });
            p.group("Component classes", project.componentClassSettings(),
                    [&](const qicad::project::ComponentClassSettings& c) { showComponentClasses(p, c); });
            p.group("Tuning profiles", project.tuningProfiles(), [&](const qicad::project::TuningProfiles& t) { showTuningProfiles(p, t); });
            p.field("time_domain_parameters (obsolete)", project._legacy().timeDomainParameters());
            p.group("Board", project.boardSettings(), [&](const qicad::project::BoardSettings& b) { showBoard(p, b); });
            p.group("PCB editor", project.pcbnewSettings(), [&](const qicad::project::PcbnewSettings& s) { showPcbnew(p, s); });
            p.group("Workspace", project.workspace(), [&](const qicad::project::Workspace& w) {
                p.field("backend", w.backend);
                p.field("workspace_id", w.workspaceId);
                p.field("binding", w.binding);
                if (w.librarySources) {
                    for (const auto& source : *w.librarySources) {
                        p.section("Library source " + fmt(source.name.value_or("")), [&] {
                            p.field("id", source.id);
                            p.field("backend_id", source.backendId);
                            p.field("locator", source.locator);
                            p.field("prefix", source.prefix);
                            p.group("Pin", source.pin, [&](const qicad::project::LibrarySourcePin& held) {
                                p.field("token", held.token);
                                p.field("label", held.label);
                                p.unknown(held.extra);
                            });
                            p.unknown(source.extra);
                        });
                    }
                }
                p.unknown(w.extra);
            });
            p.unknown(project.extra());
        });
    }

    // --- boards --------------------------------------------------------------------

    template <std::size_t N, class E>
    std::string nameOf(const std::array<std::string_view, N>& names, E value) {
        const auto i = static_cast<std::size_t>(value);
        return i < N ? std::string(names[i]) : std::format("(undefined {})", i);
    }

    void showCustom(Printer& p, const qicad::CustomProperties& props) {
        for (const auto& c : props) {
            p.line(std::format("custom property {} = {}", fmt(c.name), fmt(c.value)));
        }
    }

    /// Show kept material (a comment or an unrecognized form) held in a
    /// variant, and return whether there was any.
    template <class... Ts>
    bool showKept(Printer& p, const std::variant<Ts...>& v) {
        if (const auto* c = qicad::getIf<qicad::Comment>(&v)) {
            p.line(fmt(*c));
            return true;
        }
        if (const auto* u = qicad::getIf<qicad::Unrecognized>(&v)) {
            p.line("[kept verbatim] " + fmt(*u));
            return true;
        }
        return false;
    }

    void showVerbatim(Printer& p, const qicad::Extra& extra) {
        for (const auto& n : extra) {
            p.line("[kept verbatim] " + fmt(n));
        }
    }

    void showStackupSection(Printer& p, const qicad::board::StackupSublayer& s) {
        p.field("color", s.color);
        if (s.thickness) {
            p.line(std::format("thickness: {} mm{}", fmt(*s.thickness), s.thicknessLocked ? " (locked)" : ""));
        }
        p.field("material", s.material);
        p.field("epsilon_r", s.epsilonR);
        p.field("loss_tangent", s.lossTangent);
        p.field("spec_frequency", s.specificationFrequency, "Hz");
        if (s.dielectricModel) {
            p.line(std::string("dielectric model: ") + (*s.dielectricModel == qicad::board::DielectricModel::Constant ? "constant" : "djordjevic_sarkar"));
        }
        showVerbatim(p, s.extra);
    }

    void showSetup(Printer& p, const qicad::board::Setup& s) {
        p.group("Stackup", s.stackup, [&](const qicad::board::Stackup& stackup) {
            for (const auto& layer : stackup.layers) {
                p.section(fmt(layer.name) + (layer.type ? " (" + *layer.type + ")" : ""), [&] {
                    showStackupSection(p, layer.properties);
                    for (std::size_t i = 0; i < layer.sublayers.size(); ++i) {
                        p.section(std::format("sublayer {}", i + 1), [&] { showStackupSection(p, layer.sublayers[i]); });
                    }
                });
            }
            p.field("copper finish", stackup.copperFinish);
            p.field("dielectric constraints", stackup.dielectricConstraints);
            if (stackup.edgeConnector) {
                static constexpr std::array<std::string_view, 3> connectors = {"no", "yes", "bevelled"};
                p.line("edge connector: " + nameOf(connectors, *stackup.edgeConnector));
            }
            p.field("castellated pads", stackup.castellatedPads);
            p.field("edge plating", stackup.edgePlating);
            showVerbatim(p, stackup.extra);
        });
        p.field("pad to mask clearance", s.padToMaskClearance, "mm");
        p.field("solder mask min width", s.solderMaskMinWidth, "mm");
        p.field("solder mask to copper clearance", s.solderMaskToCopperClearance, "mm");
        p.field("pad to paste clearance", s.padToPasteClearance, "mm");
        p.field("pad to paste clearance ratio", s.padToPasteClearanceRatio);
        p.field("allow soldermask bridges in footprints", s.allowSoldermaskBridgesInFootprints);
        const auto protection = [&](std::string_view what, const std::optional<qicad::board::ViaProtection>& v) {
            if (v) {
                p.line(std::format("{}: front {}, back {}", what, v->front ? fmt(*v->front) : "-", v->back ? fmt(*v->back) : "-"));
            }
        };
        protection("tenting", s.tenting);
        protection("covering", s.covering);
        protection("plugging", s.plugging);
        p.field("capping", s.capping);
        p.field("filling", s.filling);
        p.field("aux axis origin", s.auxiliaryAxisOrigin);
        p.field("grid origin", s.gridOrigin);
        showVerbatim(p, s.extra);
    }

    void showStroke(Printer& p, const std::optional<qicad::Stroke>& s) {
        if (!s) {
            return;
        }
        static constexpr std::array<std::string_view, 6> types = {"solid", "dash", "dot", "dash_dot", "dash_dot_dot", "default"};
        std::string text = "stroke:";
        if (s->width) {
            text += " width " + fmt(*s->width) + " mm";
        }
        if (s->type) {
            text += " " + nameOf(types, *s->type);
        }
        if (s->color) {
            text += " " + fmt(*s->color);
        }
        p.line(text);
        showVerbatim(p, s->extra);
    }

    /// The effects of `t`: its font and justification, and with `schematic` its
    /// `hide` and `href`.
    void showEffects(Printer& p, const qicad::Text& t, const qicad::Extra& effectsExtra, bool schematic) {
        const auto& f = t.font;
        std::string text = "font:";
        if (f.height || f.width) {
            text += std::format(" {} x {} mm", f.height ? fmt(*f.height) : "-", f.width ? fmt(*f.width) : "-");
        }
        if (f.face) {
            text += " face " + fmt(*f.face);
        }
        if (f.thickness) {
            text += " thickness " + fmt(*f.thickness) + " mm";
        }
        if (f.bold.value_or(false)) {
            text += " bold";
        }
        if (f.italic.value_or(false)) {
            text += " italic";
        }
        p.line(text);
        if (t.justification) {
            static constexpr std::array<std::string_view, 3> h = {"center", "left", "right"};
            static constexpr std::array<std::string_view, 3> v = {"center", "top", "bottom"};
            p.line(std::format("justify: {} {}{}", nameOf(h, t.justification->horizontal), nameOf(v, t.justification->vertical),
                               t.justification->mirror ? " mirrored" : ""));
        }
        if (schematic) {
            p.field("hide", t.hidden);
            p.field("href", t.hyperlink);
        }
        showVerbatim(p, f.extra);
        showVerbatim(p, effectsExtra);
    }

    void showTextAttributes(Printer& p, const qicad::geo::RigidTransform& position, const qicad::board::TextAttributes& t) {
        p.line("at: " + fmt(position));
        p.field("layer", t.layer);
        p.field("hide", t.text.hidden);
        p.field("locked", t.locked);
        p.field("unlocked", t.unlocked);
        p.field("uuid", t.uuid);
        showEffects(p, t.text, t.effectsExtra, /*schematic=*/false);
    }

    void showLineEnding(Printer& p, std::string_view label, const std::optional<qicad::LineEnding>& e) {
        static constexpr std::array<std::string_view, 5> endings = {"arrow", "circle", "square", "arrow_open", "none"};
        if (e) {
            p.line(std::format("{}: {}{}{}", label, nameOf(endings, e->style), e->length ? std::format(" length {} mm", fmt(*e->length)) : "",
                               e->width ? std::format(" width {} mm", fmt(*e->width)) : ""));
        }
    }

    void showGraphic(Printer& p, const qicad::board::ShapeItem& g, std::string_view prefix) {
        static constexpr std::array<std::string_view, 9> kinds = {"line", "rect", "rect", "circle", "arc", "poly", "curve", "ellipse", "ellipse_arc"};
        p.section(std::format("{}{}", prefix, kinds[g.shape.index()]), [&] {
            qicad::visit(
                [&](const auto& shape) {
                    using T = std::decay_t<decltype(shape)>;
                    if constexpr (std::is_same_v<T, qicad::geo::Line2d> || std::is_same_v<T, qicad::geo::Box2d>) {
                        p.line("start: " + fmt(shape.start));
                        p.line("end: " + fmt(shape.end));
                    } else if constexpr (std::is_same_v<T, qicad::geo::RoundBox2d>) {
                        p.line("start: " + fmt(shape.box.start));
                        p.line("end: " + fmt(shape.box.end));
                        p.line("radius: " + fmt(shape.radius) + " mm");
                    } else if constexpr (std::is_same_v<T, qicad::geo::Circle2d>) {
                        p.line("center: " + fmt(shape.center));
                        p.line("radius: " + fmt(shape.radius) + " mm");
                    } else if constexpr (std::is_same_v<T, qicad::geo::Arc2d>) {
                        p.line("start: " + fmt(shape.startPoint()));
                        p.line("mid: " + fmt(shape.midPoint()));
                        p.line("end: " + fmt(shape.endPoint()));
                    } else if constexpr (std::is_same_v<T, qicad::geo::BRep2d>) {
                        for (const auto& loop : shape.loops) {
                            p.field("edges", loop.edges);
                        }
                    } else if constexpr (std::is_same_v<T, qicad::geo::Bezier2d>) {
                        p.line("pts: " + fmt(std::vector{shape.start, shape.control1, shape.control2, shape.end}));
                    } else {
                        p.line("center: " + fmt(shape.center));
                        p.line("major_radius: " + fmt(shape.radii.x()) + " mm");
                        p.line("minor_radius: " + fmt(shape.radii.y()) + " mm");
                        p.line("rotation_angle: " + fmt(shape.rotation));
                        if constexpr (std::is_same_v<T, qicad::geo::EllipseArc2d>) {
                            p.line("start_angle: " + fmt(shape.start));
                            p.line("end_angle: " + fmt(shape.end()));
                        }
                    }
                },
                g.shape);
            p.field("layer", g.layer());
            if (g.maskLayer) {
                p.field("mask layer", *g.maskLayer);
            }
            p.field("solder mask margin", g.solderMaskMargin, "mm");
            p.field("net", g.net);
            showStroke(p, g.stroke);
            if (g.fill) {
                static constexpr std::array<std::string_view, 5> fills = {"solid", "none", "hatch", "reverse hatch", "cross hatch"};
                p.line("fill: " + (g.fill->type ? nameOf(fills, *g.fill->type) : std::string("(unspecified)")));
                showVerbatim(p, g.fill->extra);
            }
            showLineEnding(p, "start_shape", g.startShape);
            showLineEnding(p, "end_shape", g.endShape);
            p.field("locked", g.locked());
            p.field("uuid", g.uuid());
            showVerbatim(p, g.extra);
        });
    }

    void showPrimitives(Printer& p, const std::vector<qicad::board::PadPrimitive>& items) {
        p.section("Primitives", [&] {
            for (const auto& item : items) {
                if (const auto* g = qicad::getIf<qicad::board::ShapeItem>(&item)) {
                    showGraphic(p, *g, "gr_");
                } else {
                    showKept(p, item);
                }
            }
        });
    }

    void showEmbeddedFiles(Printer& p, const std::vector<qicad::EmbeddedFileEntry>& files);

    void showBoardText(Printer& p, const qicad::board::TextItem& t) {
        p.section("Text " + fmt(t.text.text), [&] {
            p.line("at: " + fmt(t.position()));
            p.field("layer", t.layer());
            if (t.knockout) {
                p.line("knockout");
            }
            p.field("locked", t.locked());
            p.field("uuid", t.uuid());
            showEffects(p, t.text, t.effectsExtra, /*schematic=*/false);
            showVerbatim(p, t.extra);
        });
    }

    template <class T>
    void showBoxGeometry(Printer& p, const T& b) {
        if (b.points.empty()) {
            p.line("start: " + fmt(b.position().position));
        }
        p.field("end", b.end);
        if (!b.points.empty()) {
            p.line("pts: " + fmt(b.points));
        }
        if (b.position().angle != qicad::Angled::degrees(0.0)) {
            p.field("angle", b.position().angle);
        }
        p.field("margins", b.margins, "mm");
        showEffects(p, b.text, b.effectsExtra, /*schematic=*/false);
    }

    void showPcbTextBox(Printer& p, const qicad::board::TextBoxItem& b) {
        p.section("Text box " + fmt(b.text.text), [&] {
            showBoxGeometry(p, b);
            p.field("layer", b.layer());
            if (b.knockout) {
                p.line("knockout");
            }
            p.field("locked", b.locked());
            p.field("uuid", b.uuid());
            p.field("border", b.border);
            showStroke(p, b.stroke);
            showVerbatim(p, b.extra);
        });
    }

    void showPcbTable(Printer& p, const qicad::board::TableItem& t) {
        p.section(std::format("Table ({} cells)", t.cells.size()), [&] {
            p.field("column_count", t.columnCount);
            p.field("layer", t.layer);
            p.field("locked", t.locked);
            if (!t.columnWidths.empty()) {
                p.line("column widths: " + fmt(t.columnWidths));
            }
            if (!t.rowHeights.empty()) {
                p.line("row heights: " + fmt(t.rowHeights));
            }
            for (const auto& cell : t.cells) {
                p.section("Cell " + fmt(cell.text.text), [&] {
                    showBoxGeometry(p, cell);
                    if (cell.span) {
                        p.line(std::format("span: {} x {}", cell.span->columns, cell.span->rows));
                    }
                    p.field("layer", cell.layer());
                    p.field("knockout", cell.knockout);
                    showVerbatim(p, cell.extra);
                });
            }
            p.field("uuid", t.uuid);
            showVerbatim(p, t.extra);
        });
    }

    void showPcbImage(Printer& p, const qicad::board::ImageItem& img) {
        std::size_t chars = 0;
        for (const auto& chunk : img.data) {
            chars += chunk.size();
        }
        p.section(std::format("Image ({} base64 characters)", chars), [&] {
            p.field("at", img.position().position);
            p.field("layer", img.layer());
            if (img.position().angle != qicad::Angled{}) {
                p.field("rotate", img.position().angle);
            }
            p.field("scale", img.scale);
            p.field("opacity", img.opacity);
            p.field("locked", img.locked());
            p.field("uuid", img.uuid());
            showCustom(p, img.customProperties);
            showVerbatim(p, img.extra);
        });
    }

    void showDimension(Printer& p, const qicad::board::DimensionItem& d) {
        static constexpr std::array<std::string_view, 5> types = {"aligned", "orthogonal", "leader", "center", "radial"};
        p.section(std::format("Dimension ({})", nameOf(types, d.type)), [&] {
            p.field("layer", d.layer);
            if (!d.points.empty()) {
                p.line("pts: " + fmt(d.points));
            }
            p.field("height", d.height, "mm");
            p.field("orientation", d.orientation);
            p.field("leader_length", d.leaderLength, "mm");
            if (d.text) {
                showBoardText(p, *d.text);
            }
            if (d.format) {
                p.section("Format", [&] {
                    p.field("prefix", d.format->prefix);
                    p.field("suffix", d.format->suffix);
                    p.field("units", d.format->units);
                    p.field("units_format", d.format->unitsFormat);
                    p.field("precision", d.format->precision);
                    p.field("override_value", d.format->overrideValue);
                    p.field("suppress_zeroes", d.format->suppressZeroes);
                    showVerbatim(p, d.format->extra);
                });
            }
            if (d.style) {
                p.section("Style", [&] {
                    p.field("thickness", d.style->thickness, "mm");
                    p.field("arrow_length", d.style->arrowLength, "mm");
                    p.field("text_position_mode", d.style->textPositionMode);
                    if (d.style->arrowDirection) {
                        p.line(std::string("arrow direction: ") + (*d.style->arrowDirection == qicad::board::ArrowDirection::Inward ? "inward" : "outward"));
                    }
                    p.field("extension_height", d.style->extensionHeight, "mm");
                    p.field("text_frame", d.style->textFrame);
                    p.field("extension_offset", d.style->extensionOffset, "mm");
                    p.field("keep_text_aligned", d.style->keepTextAligned);
                    showVerbatim(p, d.style->extra);
                });
            }
            p.field("locked", d.locked);
            p.field("uuid", d.uuid);
            showVerbatim(p, d.extra);
        });
    }

    void showTarget(Printer& p, const qicad::board::TargetItem& t) {
        p.section(std::format("Target ({})", t.shape == qicad::board::TargetShape::Plus ? "plus" : "x"), [&] {
            p.field("at", t.position().position);
            p.field("size", t.size, "mm");
            p.field("width", t.width, "mm");
            p.field("layer", t.layer());
            p.field("locked", t.locked());
            p.field("uuid", t.uuid());
            showVerbatim(p, t.extra);
        });
    }

    void showVector(Printer& p, std::string_view label, const std::optional<qicad::Vector2d>& v, std::string_view unit = "mm") {
        if (v) {
            p.line(std::format("{}: {} x {} {}", label, fmt(v->x()), fmt(v->y()), unit));
        }
    }

    void showBarcode(Printer& p, const qicad::board::BarcodeItem& b) {
        static constexpr std::array<std::string_view, 5> types = {"code39", "code128", "datamatrix", "qr", "microqr"};
        static constexpr std::array<std::string_view, 4> levels = {"L", "M", "Q", "H"};
        p.section(std::format("Barcode ({}) {}", nameOf(types, b.type), b.text ? fmt(*b.text) : std::string()), [&] {
            p.field("at", b.position());
            p.field("layer", b.layer());
            showVector(p, "size", b.size);
            p.field("text_height", b.textHeight, "mm");
            p.line("ecc_level: " + nameOf(levels, b.eccLevel));
            p.field("hide", b.hide);
            p.field("knockout", b.knockout);
            showVector(p, "margins", b.margins);
            p.field("locked", b.locked());
            p.field("uuid", b.uuid());
            showCustom(p, b.customProperties);
            showVerbatim(p, b.extra);
        });
    }

    void showConstraint(Printer& p, const qicad::board::ConstraintItem& k) {
        static constexpr std::array<std::string_view, 19> types = {"undefined",     "coincident",        "horizontal",     "vertical",     "parallel",
                                                                   "perpendicular", "collinear",         "symmetric",      "equal_length", "equal_radius",
                                                                   "point_on_line", "midpoint",          "fixed_position", "fixed_length", "concentric",
                                                                   "fixed_radius",  "angular_dimension", "tangent",        "arc_angle"};
        static constexpr std::array<std::string_view, 7> anchors = {"whole", "start", "end", "mid", "center", "radius", "vertex"};
        p.section("Constraint " + nameOf(types, k.type), [&] {
            for (const auto& m : k.members) {
                p.line(std::format("member: {} {}{}", fmt(m.item), nameOf(anchors, m.anchor), m.vertexIndex ? " " + std::to_string(*m.vertexIndex) : ""));
            }
            p.field("value", k.value);
            p.field("driving", k.driving);
            p.field("uuid", k.uuid);
            showCustom(p, k.customProperties);
            showVerbatim(p, k.extra);
        });
    }

    void showGridItem(Printer& p, const qicad::board::GridItem& g) {
        p.section(std::format("Grid item ({})", g.kind == qicad::board::GridKind::Cartesian ? "xy" : "polar"), [&] {
            p.field("at", g.position().position);
            showVector(p, "extent", g.extent, "");
            showVector(p, "spacing", g.spacing, "");
            p.field("angle", g.angle);
            p.field("priority", g.priority);
            p.field("tick_interval", g.tickInterval);
            if (g.affects) {
                p.line("affects cursor: " + fmt(g.affects->cursor));
                p.line("affects routing: " + fmt(g.affects->routing));
                p.line("affects placement: " + fmt(g.affects->placement));
            }
            p.field("locked", g.locked());
            p.field("uuid", g.uuid());
            showCustom(p, g.customProperties);
            showVerbatim(p, g.extra);
        });
    }

    void showDrillMap(Printer& p, const qicad::board::DrillMapItem& d) {
        p.section("Drill map", [&] {
            p.field("layer", d.layer());
            p.field("offset", d.position().position);
            p.field("size", d.size, "mm");
            p.line(std::format("span: {}{}{}", d.span.startLayer ? *d.span.startLayer + " .. " + d.span.endLayer.value_or("") : std::string("all"),
                               d.span.backdrill ? " backdrill" : "", d.span.npth ? " npth" : ""));
            p.field("outline_slots", d.outlineSlots);
            p.field("guide_cross", d.guideCross);
            p.field("locked", d.locked());
            p.field("uuid", d.uuid());
            showVerbatim(p, d.extra);
        });
    }

    void showGenerated(Printer& p, const qicad::board::GeneratedItem& g) {
        p.section("Generated " + fmt(g.type), [&] {
            p.field("name", g.name);
            p.field("layer", g.layer);
            p.field("locked", g.locked);
            p.line(std::format("members: {}", g.members.size()));
            p.field("uuid", g.uuid);
            showVerbatim(p, g.extra);
        });
    }

    void showExtrudedBody(Printer& p, const qicad::board::ExtrudedBody& b) {
        static constexpr std::array<std::string_view, 4> materials = {"plastic", "matte", "metal", "copper"};
        p.section("Extruded 3D body", [&] {
            p.field("hide", b.hide);
            p.field("overall_height", b.overallHeight, "mm");
            p.field("body_pcb_gap", b.bodyPcbGap, "mm");
            p.field("layer", b.layer);
            if (b.material) {
                p.line("material: " + nameOf(materials, *b.material));
            }
            if (b.color) {
                p.line("color: " + (b.color->rgba ? fmt(*b.color->rgba) : std::string("unspecified")));
            }
            p.field("offset", b.offset, "mm");
            p.field("scale", b.scale);
            p.field("rotate", b.rotate, "°");
            p.field("uuid", b.uuid);
            showVerbatim(p, b.extra);
        });
    }

    void showPad(Printer& p, const qicad::board::PadItem& pad) {
        static constexpr std::array<std::string_view, 5> types = {"thru_hole", "smd", "connect", "np_thru_hole", "non_component"};
        static constexpr std::array<std::string_view, 6> shapes = {"circle", "rect", "oval", "trapezoid", "roundrect", "custom"};
        p.section(std::format("Pad {} ({} {})", fmt(pad.number), nameOf(types, pad.type), nameOf(shapes, pad.shape)), [&] {
            p.field("at", pad.position());
            if (pad.size) {
                p.line(std::format("size: {} x {} mm", fmt(pad.size->x()), fmt(pad.size->y())));
            }
            if (pad.drill) {
                if (pad.drill->oval) {
                    p.line(std::format("drill: oval {} x {} mm", fmt(pad.drill->width.value_or(0)), fmt(pad.drill->height.value_or(0))));
                } else if (pad.drill->diameter) {
                    p.line(std::format("drill: {} mm", fmt(*pad.drill->diameter)));
                }
                p.field("drill offset", pad.drill->offset);
                showVerbatim(p, pad.drill->extra);
            }
            p.field("layers", pad.layers);
            p.field("net", pad.net);
            p.field("pinfunction", pad.pinFunction);
            p.field("pintype", pad.pinType);
            p.field("roundrect_rratio", pad.roundrectRratio);
            p.field("chamfer_ratio", pad.chamferRatio);
            p.field("chamfer", pad.chamfer);
            p.field("rect_delta", pad.rectangleDelta);
            p.field("die_length", pad.dieLength, "mm");
            p.field("die_delay", pad.dieDelay);
            p.field("die_delay (legacy length, not writable)", pad._legacy.dieDelayLength, "mm");
            p.field("clearance", pad.clearance, "mm");
            p.field("solder_mask_margin", pad.solderMaskMargin, "mm");
            p.field("solder_paste_margin", pad.solderPasteMargin, "mm");
            p.field("solder_paste_margin_ratio", pad.solderPasteMarginRatio);
            p.field("zone_connect", pad.zoneConnect);
            p.field("zone_layer_connections", pad.zoneLayerConnections);
            p.field("thermal_bridge_width", pad.thermalBridgeWidth, "mm");
            p.field("thermal_bridge_angle", pad.thermalBridgeAngle);
            p.field("thermal_gap", pad.thermalGap, "mm");
            p.field("remove_unused_layers", pad.removeUnusedLayers);
            p.field("keep_end_layers", pad.keepEndLayers);
            const auto span = [&](std::string_view name, const std::optional<qicad::board::LayerSpanDrill>& d) {
                if (d) {
                    p.line(std::format("{}: {}{}", name, d->size ? fmt(*d->size) + " mm" : "-",
                                       d->startLayer ? std::format(" {} -> {}", fmt(*d->startLayer), fmt(d->endLayer.value_or(""))) : ""));
                    showVerbatim(p, d->extra);
                }
            };
            span("backdrill", pad.backdrill);
            span("tertiary_drill", pad.tertiaryDrill);
            const auto machining = [&](std::string_view name, const std::optional<qicad::board::PostMachining>& m) {
                if (m) {
                    static constexpr std::array<std::string_view, 2> kinds = {"counterbore", "countersink"};
                    p.section(std::format("{}: {}", name, nameOf(kinds, m->kind)), [&] {
                        p.field("size", m->size, "mm");
                        p.field("depth", m->depth, "mm");
                        p.field("angle", m->angle);
                        showVerbatim(p, m->extra);
                    });
                }
            };
            machining("front_post_machining", pad.frontPostMachining);
            machining("back_post_machining", pad.backPostMachining);
            p.field("locked", pad.locked());
            p.field("uuid", pad.uuid());
            if (pad.property) {
                static constexpr std::array<std::string_view, 8> properties = {"BGA",      "global fiducial", "local fiducial", "test point",
                                                                               "heatsink", "castellated",     "mechanical",     "press-fit"};
                p.line("property: " + nameOf(properties, *pad.property));
            }
            showCustom(p, pad.customProperties);
            if (pad.simulationElectricalType) {
                p.line(std::string("simulation type: ") + (*pad.simulationElectricalType == qicad::board::PadSimulationType::Source ? "source" : "sink"));
            }
            if (!pad.primitives.empty()) {
                showPrimitives(p, pad.primitives);
            }
            p.group("Padstack", pad.padstack, [&](const qicad::board::Padstack& stack) {
                static constexpr std::array<std::string_view, 3> modes = {"normal", "front_inner_back", "custom"};
                if (stack.mode) {
                    p.line("mode: " + nameOf(modes, *stack.mode));
                }
                for (const auto& layer : stack.layers) {
                    p.section("layer " + fmt(layer.name), [&] {
                        if (layer.shape) {
                            p.line("shape: " + nameOf(shapes, *layer.shape));
                        }
                        if (layer.size) {
                            p.line(std::format("size: {} x {}", fmt(layer.size->x()), fmt(layer.size->y())));
                        }
                        p.field("offset", layer.offset);
                        p.field("rect_delta", layer.rectangleDelta);
                        p.field("roundrect_rratio", layer.roundrectRratio);
                        p.field("chamfer_ratio", layer.chamferRatio);
                        p.field("chamfer", layer.chamfer);
                        p.field("thermal_bridge_width", layer.thermalBridgeWidth, "mm");
                        p.field("thermal_bridge_angle", layer.thermalBridgeAngle);
                        p.field("thermal_gap", layer.thermalGap, "mm");
                        p.field("zone_connect", layer.zoneConnect);
                        p.field("clearance", layer.clearance, "mm");
                        if (!layer.primitives.empty()) {
                            showPrimitives(p, layer.primitives);
                        }
                        showVerbatim(p, layer.extra);
                    });
                }
                showVerbatim(p, stack.extra);
            });
            showVerbatim(p, pad.extra);
        });
    }

    /// The fill `fills` holds for the item at `index`; null when it has none.
    const qicad::board::StoredZoneFill* storedFill(const std::vector<qicad::board::StoredZoneFill>& fills, std::size_t index) {
        const auto found = std::ranges::find(fills, index, &qicad::board::StoredZoneFill::item);
        return found == fills.end() ? nullptr : &*found;
    }

    /// `stored`: the zone's fill, if it has one.
    void showZone(Printer& p, const qicad::board::ZoneItem& z, const qicad::board::StoredZoneFill* stored) {
        p.section(std::format("Zone {}", !z.name.empty() ? fmt(z.name) : "(unnamed)"), [&] {
            p.field("net", z.net);
            p.field("layers", z.layers);
            p.field("uuid", z.uuid());
            if (z.hatch) {
                static constexpr std::array<std::string_view, 3> styles = {"none", "edge", "full"};
                p.line(std::format("hatch: {} pitch {} mm", nameOf(styles, z.hatch->style), fmt(z.hatch->pitch)));
            }
            p.field("priority", z.priority);
            if (z.connectPads) {
                static constexpr std::array<std::string_view, 4> modes = {"thermal_reliefs", "yes", "no", "thru_hole_only"};
                p.line(std::format("connect_pads: {}{}", nameOf(modes, z.connectPads->mode),
                                   z.connectPads->clearance ? std::format(" clearance {} mm", fmt(*z.connectPads->clearance)) : ""));
                showVerbatim(p, z.connectPads->extra);
            }
            p.field("min_thickness", z.minThickness, "mm");
            if (z.fill) {
                static constexpr std::array<std::string_view, 4> modes = {"segment", "polygon", "hatch", "thieving"};
                p.line(std::format("fill: {} mode {}", fmt(stored && stored->filled), nameOf(modes, z.fill->mode)));
                showVerbatim(p, z.fill->extra);
            }
            if (z.keepout) {
                const auto rule = [](qicad::board::KeepoutRule r) {
                    return r == qicad::board::KeepoutRule::Allowed ? "allowed" : "not allowed";
                };
                p.line(std::format("keepout: tracks {}, vias {}, pads {}, copperpour {}, footprints {}", rule(z.keepout->tracks), rule(z.keepout->vias),
                                   rule(z.keepout->pads), rule(z.keepout->copperpour), rule(z.keepout->footprints)));
                showVerbatim(p, z.keepout->extra);
            }
            p.field("locked", z.locked());
            for (const auto& polygon : z.polygons) {
                for (const auto& loop : polygon.shape.loops) {
                    p.line(std::format("outline ({} edges): {}", loop.edges.size(), fmt(loop.edges)));
                }
            }
            if (stored) {
                for (const auto& polygon : stored->polygons) {
                    const std::size_t edges = polygon.shape.loops.empty() ? 0 : polygon.shape.loops.front().edges.size();
                    p.line(std::format("cached fill{} ({} edges)", !polygon.layer.empty() ? " on " + fmt(polygon.layer) : "", edges));
                }
            }
            showVerbatim(p, z.extra);
        });
    }

    void showPoint(Printer& p, const qicad::board::ReferencePointItem& pt) {
        p.section(std::format("Point at {}", fmt(pt.position().position)), [&] {
            p.field("size", pt.size, "mm");
            p.field("layer", pt.layer());
            p.field("uuid", pt.uuid());
            showCustom(p, pt.customProperties);
            showVerbatim(p, pt.extra);
        });
    }

    void showGroup(Printer& p, const qicad::GroupItem& g) {
        p.section(std::format("Group {}", fmt(g.name)), [&] {
            p.field("uuid", g.uuid);
            p.field("locked", g.locked);
            p.field("lib_id", g.libraryId);
            p.line("members: " + fmt(g.members));
            showVerbatim(p, g.extra);
        });
    }

    template <class Track>
    void showTrackTail(Printer& p, const Track& t) {
        p.field("width", t.width, "mm");
        p.field("layer", t.layer());
        if (t.maskLayer) {
            p.field("mask layer", *t.maskLayer);
        }
        p.field("solder mask margin", t.solderMaskMargin, "mm");
        p.field("net", t.net);
        p.field("locked", t.locked());
        p.field("uuid", t.uuid());
        showVerbatim(p, t.extra);
    }

    /// A footprint definition, with its placement when it is on a board.
    void showFootprint(Printer& p, const qicad::Footprint& f, const qicad::board::FootprintInstanceItem* placed = nullptr) {
        p.section(std::format("Footprint {}", fmt(f.libraryId())), [&] {
            p.field("version", f.version());
            p.field("generator", f.generator());
            if (placed != nullptr) {
                p.field("layer", placed->layer());
                p.field("uuid", placed->uuid());
                const auto transform = placed->transform();
                p.line(std::format("transform: translate {} rotate {} scale {}", fmt(transform.position), fmt(transform.angle), fmt(transform.scale)));
                if (placed->unresolvedFrame) {
                    p.line(std::format("text boxes kept in the legacy frame of: translate {} rotate {}", fmt(placed->unresolvedFrame->position),
                                       fmt(placed->unresolvedFrame->angle)));
                }
                p.field("locked", placed->locked());
                p.field("placed", placed->placed);
            }
            p.field("descr", f.description());
            p.field("tags", f.tags());
            if (placed != nullptr) {
                p.field("path", placed->path);
                p.field("sheetname", placed->sheetname);
                p.field("sheetfile", placed->sheetfile);
            }
            if (!f.attributes().empty()) {
                p.line("attr: " + (f.attributes().empty() ? std::string("(none)") : [&] {
                           std::string out;
                           for (const auto& a : f.attributes()) {
                               out += (out.empty() ? "" : " ") + a;
                           }
                           return out;
                       }()));
            }
            p.field("private_layers", f.privateLayers());
            p.field("height", f.height(), "mm");
            p.field("net_tie_pad_groups", f.netTiePadGroups());
            p.field("duplicate_pad_numbers_are_jumpers", f.duplicatePadNumbersAreJumpers());
            if (!f.jumperPadGroups().empty()) {
                for (const auto& g : f.jumperPadGroups()) {
                    p.line("jumper pad group: " + fmt(g));
                }
            }
            p.field("solder_mask_margin", f.solderMaskMargin(), "mm");
            p.field("solder_paste_margin", f.solderPasteMargin(), "mm");
            p.field("solder_paste_margin_ratio", f.solderPasteMarginRatio());
            p.field("clearance", f.clearance(), "mm");
            p.field("zone_connect", f.zoneConnect());
            p.field("component_classes", f.componentClasses());
            p.field("embedded_fonts", f.embeddedFonts());
            if (!f.embeddedFiles().empty()) {
                showEmbeddedFiles(p, f.embeddedFiles());
            }
            p.field("stackup layers", f.stackup());
            if (!f.units().empty()) {
                for (const auto& u : f.units()) {
                    p.section(std::format("Unit {}", fmt(u.name)), [&] {
                        p.line("pins: " + fmt(u.pins));
                        showVerbatim(p, u.extra);
                    });
                }
            }
            showCustom(p, f.customProperties());
            for (std::size_t index = 0; index < f.items().size(); ++index) {
                const auto& item = f.items()[index];
                qicad::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, qicad::board::FootprintProperty>) {
                            p.section(std::format("Property {} = {}", fmt(v.name), fmt(v.attributes.text.text)), [&] {
                                showTextAttributes(p, v.position, v.attributes);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::board::FootprintText>) {
                            static constexpr std::array<std::string_view, 3> roles = {"reference", "value", "user"};
                            p.section(std::format("Text ({}) {}", nameOf(roles, v.role), fmt(v.attributes.text.text)), [&] {
                                showTextAttributes(p, v.position, v.attributes);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::board::ShapeItem>) {
                            showGraphic(p, v, "fp_");
                        } else if constexpr (std::is_same_v<T, qicad::board::PadItem>) {
                            showPad(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ZoneItem>) {
                            showZone(p, v, storedFill(f.content().zoneFills, index));
                        } else if constexpr (std::is_same_v<T, qicad::GroupItem>) {
                            showGroup(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::Model3D>) {
                            p.section(std::format("3D model {}", fmt(v.path)), [&] {
                                p.field("hide", v.hide);
                                p.field("opacity", v.opacity);
                                p.field("offset", v.offset, "mm");
                                p.field("scale", v.scale);
                                p.field("rotate", v.rotate, "°");
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::board::ReferencePointItem>) {
                            showPoint(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::TextBoxItem>) {
                            showPcbTextBox(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::TableItem>) {
                            showPcbTable(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ImageItem>) {
                            showPcbImage(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::DimensionItem>) {
                            showDimension(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ExtrudedBody>) {
                            showExtrudedBody(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::BarcodeItem>) {
                            showBarcode(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ConstraintItem>) {
                            showConstraint(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::FootprintVariant>) {
                            p.section(std::format("Variant {}", fmt(v.name)), [&] {
                                p.field("dnp", v.dnp);
                                p.field("exclude_from_bom", v.excludeFromBom);
                                p.field("exclude_from_pos_files", v.excludeFromPositionFiles);
                                for (const auto& field : v.fields) {
                                    p.line(std::format("field {} = {}", fmt(field.name), fmt(field.value)));
                                    showVerbatim(p, field.extra);
                                }
                                showVerbatim(p, v.extra);
                            });
                        } else {
                            p.line("[kept verbatim] " + fmt(v));
                        }
                    },
                    item);
            }
        });
    }

    void showFootprintFile(Printer& p, const std::filesystem::path& file, const qicad::Footprint& f) {
        for (const auto& c : f.leadingComments()) {
            p.line("#" + c.text);
        }
        const std::int64_t version = f.version().value_or(qicad::board::footprintVersions::unversioned);
        p.line(std::format(
            "Footprint file {}: format version {}{}", file.filename().string(), f.version() ? std::to_string(version) : "none (unversioned legacy)",
            version != qicad::board::footprintVersions::current ? std::format(" (converted; written as {})", qicad::board::footprintVersions::current) : ""));
        showFootprint(p, f);
        for (const auto& c : f.trailingComments()) {
            p.line("#" + c.text);
        }
    }

    void showFootprintLibrary(Printer& p, const std::filesystem::path& directory, const qicad::FootprintLibrary& library) {
        p.section(std::format("Footprint library {}: {} item(s)", directory.string(), library.items().size()), [&] {
            for (const auto& item : library.items()) {
                p.section(std::format("Item {}", fmt(item.name)), [&] { showFootprintFile(p, item.path, qicad::Footprint(item.file)); });
            }
            for (const auto& failure : library.failures()) {
                p.line(std::format("Item {} could not be read: {}: {}", fmt(failure.name), qicad::to_string(failure.error.code), failure.error.message));
            }
        });
    }

    void showBoard(Printer& p, const std::filesystem::path& file, const qicad::Board& b) {
        for (const auto& c : b.leadingComments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Board {}", file.filename().string()), [&] {
            p.line(
                std::format("format version: {}{}", b.version(),
                            b.version() != qicad::board::versions::current ? std::format(" (converted; written as {})", qicad::board::versions::current) : ""));
            p.field("generator", b.generator());
            p.group("General", b.generalSettings(), [&](const qicad::board::GeneralSettings& g) {
                p.field("thickness", g.thickness, "mm");
                p.field("legacy_teardrops", g.legacyTeardrops);
                showVerbatim(p, g.extra);
            });
            if (b.pageSetup()) {
                const auto* size = qicad::getIf<qicad::Vector2d>(&b.pageSetup()->size);
                p.line(std::format("paper: {}{}",
                                   size ? std::format("User {} x {} mm", fmt(size->x()), fmt(size->y())) : fmt(qicad::get<std::string>(b.pageSetup()->size)),
                                   b.pageSetup()->portrait ? " portrait" : ""));
            }
            p.group("Title block", b.titleBlock(), [&](const qicad::TitleBlock& t) {
                p.field("title", t.title);
                p.field("date", t.date);
                p.field("rev", t.revision);
                p.field("company", t.company);
                for (const auto& [index, text] : t.comments) {
                    p.line(std::format("comment {}: {}", index, fmt(text)));
                }
                showVerbatim(p, t.extra);
            });
            if (!b.layers().empty()) {
                static constexpr std::array<std::string_view, 8> types = {"signal", "power", "mixed", "jumper", "auxiliary", "front", "back", "user"};
                p.section(std::format("Layers ({})", b.layers().size()), [&] {
                    for (const auto& l : b.layers()) {
                        p.line(std::format("{:>3} {:<12} {}{}{}", l.id, l.name, nameOf(types, l.type), l.displayName ? " " + fmt(*l.displayName) : "",
                                           l.hidden ? " hidden" : ""));
                    }
                });
            }
            p.group("Setup", b.setup(), [&](const qicad::board::Setup& setup) { showSetup(p, setup); });
            if (!b.properties().empty()) {
                p.section("Properties", [&] {
                    for (const auto& prop : b.properties()) {
                        p.line(std::format("{} = {}", fmt(prop.name), fmt(prop.value)));
                    }
                });
            }
            if (!b.nets().empty()) {
                p.section(std::format("Nets ({})", b.nets().size()), [&] {
                    for (const auto& n : b.nets()) {
                        p.line(fmt(n));
                    }
                });
            }
            const qicad::board::Content withFills = b.contentWithFills();
            for (std::size_t index = 0; index < withFills.items.size(); ++index) {
                const auto& item = withFills.items[index];
                qicad::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, qicad::board::FootprintInstanceItem>) {
                            showFootprint(p, qicad::Footprint(v.footprint), &v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ShapeItem>) {
                            showGraphic(p, v, "gr_");
                        } else if constexpr (std::is_same_v<T, qicad::board::SegmentItem>) {
                            const auto start = v.position().position;
                            p.section(std::format("Track segment {} -> {}", fmt(start), fmt(start + v.end)), [&] { showTrackTail(p, v); });
                        } else if constexpr (std::is_same_v<T, qicad::board::TrackArcItem>) {
                            const auto mid = v.position().position;
                            p.section(std::format("Track arc {} via {} -> {}", fmt(mid + v.arc.startPoint()), fmt(mid), fmt(mid + v.arc.endPoint())),
                                      [&] { showTrackTail(p, v); });
                        } else if constexpr (std::is_same_v<T, qicad::board::ViaItem>) {
                            static constexpr std::array<std::string_view, 4> types = {"through", "blind", "buried", "micro"};
                            p.section(std::format("Via ({}) at {}", nameOf(types, v.type), fmt(v.position().position)), [&] {
                                p.field("size", v.size, "mm");
                                p.field("drill", v.drill, "mm");
                                if (v.layers) {
                                    p.line(std::format("layers: {} -> {}", fmt(v.layers->start), fmt(v.layers->end)));
                                }
                                p.field("net", v.net);
                                p.field("free", v.free);
                                p.field("remove_unused_layers", v.removeUnusedLayers);
                                p.field("keep_end_layers", v.keepEndLayers);
                                p.field("start_end_only", v.startEndOnly);
                                p.field("locked", v.locked());
                                p.field("uuid", v.uuid());
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::board::ZoneItem>) {
                            showZone(p, v, storedFill(withFills.zoneFills, index));
                        } else if constexpr (std::is_same_v<T, qicad::GroupItem>) {
                            showGroup(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ReferencePointItem>) {
                            showPoint(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::TextItem>) {
                            showBoardText(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::TextBoxItem>) {
                            showPcbTextBox(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::TableItem>) {
                            showPcbTable(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ImageItem>) {
                            showPcbImage(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::DimensionItem>) {
                            showDimension(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::TargetItem>) {
                            showTarget(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::GeneratedItem>) {
                            showGenerated(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::BarcodeItem>) {
                            showBarcode(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::ConstraintItem>) {
                            showConstraint(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::GridItem>) {
                            showGridItem(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::DrillChartItem>) {
                            p.line("Drill chart:");
                            showPcbTable(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::DrillMapItem>) {
                            showDrillMap(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::board::StackupTableItem>) {
                            p.line("Stackup table:");
                            for (const auto& column : v.columns) {
                                p.line("column " + column.id + (column.hidden ? " (hidden)" : ""));
                            }
                            showPcbTable(p, v);
                        } else {
                            p.line("[kept verbatim] " + fmt(v));
                        }
                    },
                    item);
            }
        });
        if (b.embeddedFonts()) {
            p.line("embedded fonts: " + fmt(*b.embeddedFonts()));
        }
        if (!b.embeddedFiles().empty()) {
            showEmbeddedFiles(p, b.embeddedFiles());
        }
        for (const auto& c : b.trailingComments()) {
            p.line("#" + c.text);
        }
    }

    // --- schematics ----------------------------------------------------------------

    void showSchematicFill(Printer& p, const std::optional<qicad::schematic::Fill>& f) {
        if (!f) {
            return;
        }
        static constexpr std::array<std::string_view, 7> types = {"none", "outline", "background", "color", "hatch", "reverse hatch", "cross hatch"};
        p.line(std::format("fill: {}{}", f->type ? nameOf(types, *f->type) : std::string("none (default)"), f->color ? " " + fmt(*f->color) : ""));
        showVerbatim(p, f->extra);
    }

    void showSchematicProperty(Printer& p, const qicad::schematic::Property& prop) {
        p.section(std::format("Property {}{} = {}", prop.isPrivate ? "(private) " : "", fmt(prop.name), fmt(prop.text.text)), [&] {
            p.line("at: " + fmt(prop.position));
            p.field("hide", prop.hide);
            p.field("show_name", prop.showName);
            p.field("do_not_autoplace", prop.doNotAutoplace);
            showEffects(p, prop.text, prop.effectsExtra, /*schematic=*/true);
            showCustom(p, prop.customProperties);
            showVerbatim(p, prop.extra);
        });
    }

    void showSchematicGraphic(Printer& p, const qicad::schematic::ShapeItem& g) {
        static constexpr std::array<std::string_view, 8> kinds = {"polyline", "arc", "circle", "rectangle", "rectangle", "bezier", "ellipse", "ellipse_arc"};
        p.section(std::string(kinds[g.shape.index()]) + (g.isPrivate ? " (private)" : ""), [&] {
            qicad::visit(
                [&](const auto& shape) {
                    using T = std::decay_t<decltype(shape)>;
                    if constexpr (std::is_same_v<T, qicad::geo::BRep2d>) {
                        for (const auto& loop : shape.loops) {
                            p.field("edges", loop.edges);
                        }
                    } else if constexpr (std::is_same_v<T, qicad::geo::Arc2d>) {
                        p.line("start: " + fmt(shape.startPoint()));
                        p.line("mid: " + fmt(shape.midPoint()));
                        p.line("end: " + fmt(shape.endPoint()));
                    } else if constexpr (std::is_same_v<T, qicad::geo::Circle2d>) {
                        p.line("center: " + fmt(shape.center));
                        p.line("radius: " + fmt(shape.radius) + " mm");
                    } else if constexpr (std::is_same_v<T, qicad::geo::Box2d>) {
                        p.line("start: " + fmt(shape.start));
                        p.line("end: " + fmt(shape.end));
                    } else if constexpr (std::is_same_v<T, qicad::geo::RoundBox2d>) {
                        p.line("start: " + fmt(shape.box.start));
                        p.line("end: " + fmt(shape.box.end));
                        p.line("radius: " + fmt(shape.radius) + " mm");
                    } else if constexpr (std::is_same_v<T, qicad::geo::Bezier2d>) {
                        p.line("pts: " + fmt(std::vector{shape.start, shape.control1, shape.control2, shape.end}));
                    } else {
                        p.line("center: " + fmt(shape.center));
                        p.line("major_radius: " + fmt(shape.radii.x()) + " mm");
                        p.line("minor_radius: " + fmt(shape.radii.y()) + " mm");
                        p.line("rotation_angle: " + fmt(shape.rotation));
                        if constexpr (std::is_same_v<T, qicad::geo::EllipseArc2d>) {
                            p.line("start_angle: " + fmt(shape.start));
                            p.line("end_angle: " + fmt(shape.end()));
                        }
                    }
                },
                g.shape);
            showStroke(p, g.stroke);
            showSchematicFill(p, g.fill);
            showLineEnding(p, "start_shape", g.startShape);
            showLineEnding(p, "end_shape", g.endShape);
            p.field("locked", g.locked());
            p.field("uuid", g.uuid());
            showCustom(p, g.customProperties);
            showVerbatim(p, g.extra);
        });
    }

    constexpr std::array<std::string_view, 9> labelShapes = {"input", "output", "bidirectional", "tri_state", "passive",
                                                             "dot",   "round",  "diamond",       "rectangle"};

    void showSchematicText(Printer& p, const qicad::schematic::TextItem& t) {
        static constexpr std::array<std::string_view, 5> kinds = {"Text", "Label", "Global label", "Hierarchical label", "Directive label"};
        const auto& at = t.position();
        p.section(std::format("{}{} {}", nameOf(kinds, t.kind), t.isPrivate ? " (private)" : "", fmt(t.text.text)), [&] {
            p.line("at: " + fmt(at));
            p.field("exclude_from_sim", t.excludeFromSimulation);
            if (t.shape) {
                p.line("shape: " + nameOf(labelShapes, *t.shape));
            }
            p.field("length", t.length, "mm");
            p.field("fields_autoplaced", t.fieldsAutoplaced);
            p.field("uuid", t.uuid());
            showEffects(p, t.text, t.effectsExtra, /*schematic=*/true);
            for (const auto& prop : t.properties) {
                showSchematicProperty(p, prop);
            }
            p.field("locked", t.locked());
            showCustom(p, t.customProperties);
            showVerbatim(p, t.extra);
        });
    }

    template <class Box>
    void showBox(Printer& p, const Box& b) {
        p.line(std::format("at: {}, size {} x {} mm", fmt(b.position()), fmt(b.size.x()), fmt(b.size.y())));
        p.field("exclude_from_sim", b.excludeFromSimulation);
        if (b.margins) {
            p.line(std::format("margins: {} {} {} {} mm", fmt(b.margins->left), fmt(b.margins->top), fmt(b.margins->right), fmt(b.margins->bottom)));
        }
        showSchematicFill(p, b.fill);
        showEffects(p, b.text, b.effectsExtra, /*schematic=*/true);
        p.field("uuid", b.uuid());
    }

    void showTextBox(Printer& p, const qicad::schematic::TextBoxItem& b) {
        p.section(std::string("Text box ") + (b.isPrivate ? "(private) " : "") + fmt(b.text.text), [&] {
            showBox(p, b);
            showStroke(p, b.stroke);
            p.field("locked", b.locked());
            showCustom(p, b.customProperties);
            showVerbatim(p, b.extra);
        });
    }

    template <class T>
    void showAssemblyFlags(Printer& p, const T& t) {
        p.field("exclude_from_sim", t.excludeFromSimulation);
        p.field("in_bom", t.inBom);
        p.field("on_board", t.onBoard);
        if constexpr (requires { t.doNotPopulate; }) {
            p.field("dnp", t.doNotPopulate);
        } else {
            p.field("dnp", t.dnp);
        }
        if constexpr (requires { t.inPositionFiles; }) {
            p.field("in_pos_files", t.inPositionFiles);
        }
    }

    void showAssemblyFlags(Printer& p, const qicad::Symbol& s) {
        p.field("exclude_from_sim", s.excludeFromSimulation());
        p.field("in_bom", s.inBom());
        p.field("on_board", s.onBoard());
        p.field("in_pos_files", s.inPositionFiles());
    }

    void showLibraryPin(Printer& p, const qicad::schematic::LibraryPin& pin) {
        static constexpr std::array<std::string_view, 12> types = {"input",    "output",    "bidirectional",  "tri_state",    "passive", "unspecified",
                                                                   "power_in", "power_out", "open_collector", "open_emitter", "free",    "no_connect"};
        static constexpr std::array<std::string_view, 9> styles = {"line",      "inverted",   "clock",           "inverted_clock", "input_low",
                                                                   "clock_low", "output_low", "edge_clock_high", "non_logic"};
        p.section(std::format("Pin {} {} ({} {})", pin.number ? fmt(pin.number->text.text) : "-", pin.name ? fmt(pin.name->text.text) : "-",
                              nameOf(types, pin.type), nameOf(styles, pin.style)),
                  [&] {
                      p.field("at", pin.at);
                      p.field("length", pin.length, "mm");
                      p.field("hide", pin.hide);
                      if (pin.numberDisplay != qicad::schematic::PinNumberDisplay::All) {
                          static constexpr std::array<std::string_view, 5> displays = {"all", "first", "first_and_icon", "first_and_count", "icon_only"};
                          p.line("number display: " + nameOf(displays, pin.numberDisplay));
                      }
                      if (pin.stackIconOnName) {
                          p.line("stack icon on name: yes");
                      }
                      for (const auto& alt : pin.alternates) {
                          p.line(std::format("alternate {}: {} {}", fmt(alt.name), nameOf(types, alt.type), nameOf(styles, alt.style)));
                      }
                      showCustom(p, pin.customProperties);
                      showVerbatim(p, pin.extra);
                  });
    }

    /// A library symbol's drawing item.
    template <class Item>
    void showLibraryItem(Printer& p, const Item& item) {
        qicad::visit(
            [&](const auto& v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, qicad::schematic::ShapeItem>) {
                    showSchematicGraphic(p, v);
                } else if constexpr (std::is_same_v<T, qicad::schematic::TextItem>) {
                    showSchematicText(p, v);
                } else if constexpr (std::is_same_v<T, qicad::schematic::TextBoxItem>) {
                    showTextBox(p, v);
                } else if constexpr (std::is_same_v<T, qicad::schematic::LibraryPin>) {
                    showLibraryPin(p, v);
                } else if constexpr (std::is_same_v<T, qicad::Unrecognized> || std::is_same_v<T, qicad::Comment>) {
                    p.line("[kept verbatim] " + fmt(v));
                }
            },
            item);
    }

    void showEmbeddedFiles(Printer& p, const std::vector<qicad::EmbeddedFileEntry>& files) {
        static constexpr std::array<std::string_view, 5> types = {"datasheet", "font", "model", "worksheet", "other"};
        p.section(std::format("Embedded files ({})", files.size()), [&] {
            for (const auto& entry : files) {
                if (showKept(p, entry)) {
                    continue;
                }
                const auto& f = qicad::get<qicad::EmbeddedFile>(entry);
                std::size_t chars = 0;
                for (const auto& chunk : f.data.value_or(qicad::StringList{})) {
                    chars += chunk.size();
                }
                p.section(
                    std::format("File {} ({}{})", fmt(f.name), nameOf(types, f.type), f.data ? std::format(", {} base64 characters", chars) : ", no data"),
                    [&] {
                        p.field("checksum", f.checksum);
                        showVerbatim(p, f.extra);
                    });
            }
        });
    }

    void showLibrarySymbol(Printer& p, const qicad::Symbol& library) {
        p.section(std::format("Library symbol {}", fmt(library.libraryId())), [&] {
            p.field("extends", library.extends());
            if (library.power()) {
                p.line(std::string("power: ") + (*library.power() == qicad::schematic::PowerKind::Local ? "local" : "global"));
            }
            if (library.pinNames()) {
                p.line(std::format("pin names:{}{}", library.pinNames()->offset ? std::format(" offset {} mm", fmt(*library.pinNames()->offset)) : "",
                                   library.pinNames()->hide ? " hide " + fmt(*library.pinNames()->hide) : ""));
            }
            if (library.pinNumbers() && library.pinNumbers()->hide) {
                p.line("pin numbers: hide " + fmt(*library.pinNumbers()->hide));
            }
            if (library.bodyStyles()) {
                p.line(std::format("body styles:{} {}", library.bodyStyles()->demorgan ? " demorgan" : "", fmt(library.bodyStyles()->names)));
            }
            showAssemblyFlags(p, library);
            p.field("duplicate_pin_numbers_are_jumpers", library.duplicatePinNumbersAreJumpers());
            if (!library.jumperPinGroups().empty()) {
                for (const auto& group : library.jumperPinGroups()) {
                    p.line("jumper pin group: " + fmt(group));
                }
            }
            for (const auto& item : library.items()) {
                if (qicad::holdsAlternative<qicad::schematic::Property>(item)) {
                    showSchematicProperty(p, qicad::get<qicad::schematic::Property>(item));
                } else if (qicad::holdsAlternative<qicad::schematic::SymbolBody>(item)) {
                    const auto& body = qicad::get<qicad::schematic::SymbolBody>(item);
                    const auto unitStyle = qicad::schematic::bodyUnitAndStyle(library, body);
                    p.section(
                        std::format("Body {}{}", fmt(body.name), unitStyle ? std::format(" (unit {}, style {})", unitStyle->first, unitStyle->second) : ""),
                        [&] {
                            p.field("unit_name", body.unitName);
                            for (const auto& child : body.items) {
                                showLibraryItem(p, child);
                            }
                        });
                } else {
                    showLibraryItem(p, item);  // outside any body, or kept verbatim
                }
            }
            if (library.associatedFootprints()) {
                p.section("Associated footprints", [&] {
                    for (const auto& f : library.associatedFootprints()->footprints) {
                        p.line(fmt(f.footprint) + (f.map ? " map " + fmt(*f.map) : std::string()));
                        showVerbatim(p, f.extra);
                    }
                    showVerbatim(p, library.associatedFootprints()->extra);
                });
            }
            if (library.pinMaps()) {
                for (const auto& map : library.pinMaps()->maps) {
                    p.section("Pin map " + fmt(map.name), [&] {
                        for (const auto& entry : map.entries) {
                            p.line(std::format("pin {} -> pad {}", fmt(entry.pin), fmt(entry.pad)));
                        }
                        showVerbatim(p, map.extra);
                    });
                }
                showVerbatim(p, library.pinMaps()->extra);
            }
            p.field("embedded_fonts", library.embeddedFonts());
            if (!library.embeddedFiles().empty()) {
                showEmbeddedFiles(p, library.embeddedFiles());
            }
        });
    }

    void showVariants(Printer& p, const std::vector<qicad::schematic::Variant>& variants) {
        for (const auto& v : variants) {
            p.section("Variant " + fmt(v.name), [&] {
                p.field("dnp", v.dnp);
                p.field("exclude_from_sim", v.excludeFromSimulation);
                p.field("in_bom", v.inBom);
                p.field("on_board", v.onBoard);
                p.field("in_pos_files", v.inPositionFiles);
                for (const auto& f : v.fields) {
                    p.line(std::format("field {} = {}", fmt(f.name), fmt(f.value)));
                }
                p.field("symbol_override", v.symbolOverride);
                showVerbatim(p, v.extra);
            });
        }
    }

    template <class Path, class F>
    void showInstances(Printer& p, const std::vector<qicad::schematic::InstanceProject<Path>>& projects, F details) {
        for (const auto& project : projects) {
            p.section("Instances for project " + fmt(project.name), [&] {
                for (const auto& entry : project.paths) {
                    p.line(std::format("{}{}", fmt(entry.path), details(entry)));
                    showVariants(p, entry.variants);
                    showVerbatim(p, entry.extra);
                }
                showVerbatim(p, project.extra);
            });
        }
    }

    void showSchematic(Printer& p, const std::filesystem::path& file, const qicad::Schematic& s) {
        for (const auto& c : s.leadingComments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Schematic {}", file.filename().string()), [&] {
            p.line(std::format(
                "format version: {}{}", s.version(),
                s.version() < qicad::schematic::versions::current ? std::format(" (converted; written as {})", qicad::schematic::versions::current) : ""));
            p.field("generator", s.generator());
            p.field("uuid", s.rootSheetId());
            p.field("embedded_fonts", s.embeddedFonts());
            if (s.pageSetup()) {
                const auto* size = qicad::getIf<qicad::Vector2d>(&s.pageSetup()->size);
                p.line(std::format("paper: {}{}",
                                   size ? std::format("User {} x {} mm", fmt(size->x()), fmt(size->y())) : fmt(qicad::get<std::string>(s.pageSetup()->size)),
                                   s.pageSetup()->portrait ? " portrait" : ""));
            }
            p.group("Title block", s.titleBlock(), [&](const qicad::TitleBlock& t) {
                p.field("title", t.title);
                p.field("date", t.date);
                p.field("rev", t.revision);
                p.field("company", t.company);
                for (const auto& [index, text] : t.comments) {
                    p.line(std::format("comment {}: {}", index, fmt(text)));
                }
                showVerbatim(p, t.extra);
            });
            if (!s.librarySymbols().empty()) {
                p.section(std::format("Library symbols ({})", s.librarySymbols().size()), [&] {
                    for (const auto& entry : s.librarySymbols()) {
                        if (qicad::holdsAlternative<qicad::Symbol>(entry)) {
                            showLibrarySymbol(p, qicad::get<qicad::Symbol>(entry));
                        } else {
                            showKept(p, entry);
                        }
                    }
                });
            }
            for (const auto& item : s.items()) {
                qicad::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, qicad::schematic::SymbolInstanceItem>) {
                            p.section(std::format("Symbol {} at {}", fmt(v.libraryId), fmt(v.position())), [&] {
                                p.field("lib_name", v.libraryName);
                                p.field("unit", v.unit);
                                p.field("body_style", v.bodyStyle);
                                if (v.mirror) {
                                    p.line(std::format("mirror:{}{}", v.mirror->x ? " x" : "", v.mirror->y ? " y" : ""));
                                }
                                showAssemblyFlags(p, v);
                                p.field("fields_autoplaced", v.fieldsAutoplaced);
                                p.field("uuid", v.uuid());
                                for (const auto& prop : v.properties) {
                                    showSchematicProperty(p, prop);
                                }
                                for (const auto& pin : v.pins) {
                                    p.line(std::format("pin {} uuid {}{}", fmt(pin.number), pin.uuid ? fmt(*pin.uuid) : "-",
                                                       pin.alternate ? " alternate " + fmt(*pin.alternate) : ""));
                                    showCustom(p, pin.customProperties);
                                }
                                showInstances(p, v.instances, [](const qicad::schematic::SymbolSheetInstance& e) {
                                    return std::format("{}{}", e.reference ? " reference " + fmt(*e.reference) : "",
                                                       e.unit ? std::format(" unit {}", *e.unit) : "");
                                });
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::WireItem>) {
                            p.section(v.bus ? "Bus" : "Wire", [&] {
                                p.line("pts: " + fmt(v.points));
                                showStroke(p, v.stroke);
                                p.field("locked", v.locked);
                                p.field("uuid", v.uuid);
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::ShapeItem>) {
                            showSchematicGraphic(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::schematic::JunctionItem>) {
                            p.section("Junction at " + fmt(v.position()), [&] {
                                p.field("diameter", v.diameter, "mm");
                                p.field("color", v.color);
                                p.field("uuid", v.uuid());
                                p.field("locked", v.locked());
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::NoConnectItem>) {
                            p.section("No-connect at " + fmt(v.position()), [&] {
                                p.field("uuid", v.uuid());
                                p.field("locked", v.locked());
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::BusEntryItem>) {
                            p.section("Bus entry at " + fmt(v.position()), [&] {
                                p.field("displacement", v.size);
                                showStroke(p, v.stroke);
                                p.field("uuid", v.uuid());
                                p.field("locked", v.locked());
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::TextItem>) {
                            showSchematicText(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::schematic::TextBoxItem>) {
                            showTextBox(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::schematic::TableItem>) {
                            p.section(std::format("Table ({} cells)", v.cells.size()), [&] {
                                p.field("column_count", v.columnCount);
                                if (!v.columnWidths.empty()) {
                                    p.line("column widths: " + fmt(v.columnWidths) + " mm");
                                }
                                if (!v.rowHeights.empty()) {
                                    p.line("row heights: " + fmt(v.rowHeights) + " mm");
                                }
                                p.field("uuid", v.uuid);
                                for (const auto& cell : v.cells) {
                                    p.section("Cell " + fmt(cell.text.text), [&] {
                                        showBox(p, cell);
                                        if (cell.span) {
                                            p.line(std::format("span: {} x {}", cell.span->columns, cell.span->rows));
                                        }
                                        showVerbatim(p, cell.extra);
                                    });
                                }
                                p.field("locked", v.locked);
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::ImageItem>) {
                            std::size_t bytes = 0;
                            for (const auto& chunk : v.data) {
                                bytes += chunk.size();
                            }
                            p.section(std::format("Image at {} ({} base64 characters)", fmt(v.position()), bytes), [&] {
                                p.field("scale", v.scale);
                                if (v.position().angle.degrees() != 0.0) {
                                    p.line(std::format("rotate: {}°", fmt(v.position().angle.degrees())));
                                }
                                p.field("opacity", v.opacity);
                                p.field("uuid", v.uuid());
                                p.field("locked", v.locked());
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::RuleAreaItem>) {
                            p.section("Rule area", [&] {
                                showAssemblyFlags(p, v);
                                p.field("locked", v.locked);
                                if (const auto* boundary = qicad::getIf<qicad::geo::BRep2d>(&v.boundary.shape); boundary && !boundary->loops.empty()) {
                                    p.line("boundary: " + fmt(boundary->loops.front().edges));
                                }
                                for (const auto& owner : v.instances) {
                                    p.section("Instances for project " + fmt(owner.name), [&] {
                                        for (const auto& use : owner.paths) {
                                            for (const auto& variant : use.variants) {
                                                p.section(std::format("{} variant {}", use.path, fmt(variant.name)), [&] {
                                                    p.field("dnp", variant.dnp);
                                                    p.field("exclude_from_sim", variant.excludeFromSimulation);
                                                    p.field("in_bom", variant.inBom);
                                                    showVerbatim(p, variant.extra);
                                                });
                                            }
                                            showVerbatim(p, use.extra);
                                        }
                                        showVerbatim(p, owner.extra);
                                    });
                                }
                                showCustom(p, v.customProperties);
                                showVerbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, qicad::schematic::SheetItem>) {
                            p.section(
                                std::format("Sheet {} -> {}", v.sheetName() ? fmt(*v.sheetName()) : "(unnamed)",
                                            v.sheetFile() ? fmt(*v.sheetFile()) : "(no file)"),
                                [&] {
                                    p.line(std::format("at {} size {} x {} mm", fmt(v.position()), fmt(v.size.x()), fmt(v.size.y())));
                                    showAssemblyFlags(p, v);
                                    p.field("fields_autoplaced", v.fieldsAutoplaced);
                                    showStroke(p, v.stroke);
                                    showSchematicFill(p, v.fill);
                                    p.field("uuid", v.uuid());
                                    for (const auto& prop : v.properties) {
                                        showSchematicProperty(p, prop);
                                    }
                                    for (const auto& pin : v.pins) {
                                        p.line(std::format("pin {} ({}) at {}", fmt(pin.text.text), nameOf(labelShapes, pin.shape), fmt(pin.position())));
                                        showCustom(p, pin.customProperties);
                                    }
                                    showInstances(p, v.instances,
                                                  [](const qicad::schematic::SheetInstance& e) { return e.page ? " page " + fmt(*e.page) : std::string(); });
                                    showCustom(p, v.customProperties);
                                    showVerbatim(p, v.extra);
                                });
                        } else if constexpr (std::is_same_v<T, qicad::GroupItem>) {
                            showGroup(p, v);
                        } else if constexpr (std::is_same_v<T, qicad::schematic::BusAliasItem>) {
                            p.line(std::format("Bus alias {} = {}", fmt(v.name), fmt(v.members)));
                        } else if constexpr (std::is_same_v<T, qicad::schematic::NetChainItem>) {
                            p.line(std::format("Net chain {}{}{}{}", fmt(v.name), v.from ? std::format(" from {}.{}", v.from->reference, v.from->pin) : "",
                                               v.to ? std::format(" to {}.{}", v.to->reference, v.to->pin) : "",
                                               !v.nets.empty() ? " nets " + fmt(v.nets) : ""));
                        } else {
                            p.line("[kept verbatim] " + fmt(v));
                        }
                    },
                    item);
            }
            if (!s.sheetInstances().empty()) {
                p.section("Sheet instances", [&] {
                    for (const auto& e : s.sheetInstances()) {
                        p.line(fmt(e.path) + (e.page ? " page " + fmt(*e.page) : std::string()));
                        showVariants(p, e.variants);
                    }
                });
            }
            if (!s._legacy().symbolInstances().empty()) {
                p.section("Legacy symbol instances", [&] {
                    for (const auto& e : s._legacy().symbolInstances()) {
                        p.line(fmt(e.path) + (e.reference ? " " + fmt(*e.reference) : std::string()));
                    }
                });
            }
            if (!s.embeddedFiles().empty()) {
                showEmbeddedFiles(p, s.embeddedFiles());
            }
        });
        for (const auto& c : s.trailingComments()) {
            p.line("#" + c.text);
        }
    }

    // --- symbol libraries ----------------------------------------------------------

    void showSymbolLibrary(Printer& p, const std::filesystem::path& file, const qicad::SymbolLibrary& l) {
        for (const auto& c : l.leadingComments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Symbol library {}", file.filename().string()), [&] {
            p.line(std::format("format version: {}{}", l.version(),
                               l.version() < qicad::symbolLibrary::versions::current
                                   ? std::format(" (converted; written as {})", qicad::symbolLibrary::versions::current)
                                   : ""));
            p.field("generator", l.generator());
            if (l._legacy().host()) {
                p.line("host (historical): " + fmt(l._legacy().host()->name) + (l._legacy().host()->version ? " " + fmt(*l._legacy().host()->version) : ""));
            }
            for (const auto& entry : l.symbols()) {
                if (const auto* s = qicad::getIf<qicad::Symbol>(&entry)) {
                    showLibrarySymbol(p, *s);
                } else {
                    showKept(p, entry);
                }
            }
        });
        for (const auto& c : l.trailingComments()) {
            p.line("#" + c.text);
        }
    }

    void showSymbolLibraryDirectory(Printer& p, const std::filesystem::path& directory, const qicad::SymbolLibraryDirectory& library) {
        p.section(std::format("Symbol library directory {}: {} symbol(s) in {} member(s)", directory.string(), library.symbolNames().size(),
                              library.members().size()),
                  [&] {
                      for (const auto& member : library.members()) {
                          showSymbolLibrary(p, directory / member.fileName, qicad::SymbolLibrary(member.library));
                      }
                      for (const auto& failure : library.failures()) {
                          p.line(std::format("Member {} could not be read: {}: {}", fmt(failure.fileName), qicad::to_string(failure.error.code),
                                             failure.error.message));
                      }
                  });
    }

    // --- custom design rules -------------------------------------------------------

    /// A value expression, its value when it differs from the text, and a note
    /// when the constraint type does not use the clause.
    std::string formatDrcValue(const std::string& text, bool intended) {
        std::string out = text;
        if (const auto info = qicad::customRules::analyzeValue(text); info && info->value && info->dimension) {
            static constexpr std::array<std::string_view, 4> units = {"", " mm", " ps", "°"};
            const std::string shown = fmt(*info->value) + std::string(units.at(static_cast<std::size_t>(*info->dimension)));
            std::string compact = shown;
            std::erase(compact, ' ');
            if (shown != text && compact != text) {
                out += " (= " + shown + ")";
            }
        }
        return intended ? out : out + " [ineffective for this constraint]";
    }

    void showConstraint(Printer& p, const qicad::customRules::Constraint& c) {
        for (const auto& comment : c.leadingComments) {
            p.line("#" + comment.text);
        }
        using T = qicad::customRules::ConstraintType;
        const std::string type(qicad::customRules::to_string(c.type));
        std::string text;
        if (qicad::customRules::isNumeric(c.type)) {
            const auto intended = qicad::customRules::intendedValueClauses(c.type);
            const std::array<std::tuple<const char*, const std::optional<std::string>*, bool>, 3> values = {
                {{"min", &c.min, intended.min}, {"opt", &c.opt, intended.opt}, {"max", &c.max, intended.max}}};
            for (const auto& [name, value, used] : values) {
                if (*value) {
                    text += std::string(text.empty() ? "" : ", ") + name + " " + formatDrcValue(**value, used);
                }
            }
            if (c.withinDifferentialPairs) {
                text += std::string(text.empty() ? "" : ", ") + "within each differential pair";
            }
        } else if (c.type == T::MinResolvedSpokes && c.resolvedSpokes) {
            text = std::to_string(*c.resolvedSpokes) + " spoke(s)";
        } else if (c.type == T::ZoneConnection && c.zoneConnection) {
            text = std::string(qicad::customRules::to_string(*c.zoneConnection));
        } else if (c.type == T::Disallow) {
            for (const auto kind : c.disallow) {
                text += std::string(text.empty() ? "" : ", ") + std::string(qicad::customRules::to_string(kind));
            }
        } else if (c.type == T::Assertion && c.expression) {
            text = *c.expression;
        } else if (c.type == T::ReturnPath) {
            text = c.layer ? "reference layer " + fmt(*c.layer) : "no reference layer";
            if (c.net) {
                text += ", nets " + fmt(*c.net);
            }
        } else {
            text = "present";
        }
        p.line(std::format("{}: {}", type, text.empty() ? "(no values)" : text));
        showVerbatim(p, c.extra);
    }

    void showCustomRules(Printer& p, const std::filesystem::path& file, const qicad::CustomRules& rules) {
        for (const auto& c : rules.leadingComments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Design rules {}", file.filename().string()), [&] {
            p.line(std::format("format version: {}", rules.version()));
            for (const auto& item : rules.items()) {
                if (showKept(p, item)) {
                    continue;
                }
                if (const auto* unexpanded = qicad::getIf<qicad::customRules::UnexpandedRuleItem>(&item)) {
                    std::string names;
                    for (const auto& v : unexpanded->variables) {
                        names += (names.empty() ? "${" : ", ${") + v + "}";
                    }
                    p.section("Rule using text variables " + names + " (not validated)", [&] { p.line("[kept verbatim] " + fmt(unexpanded->rule)); });
                    continue;
                }
                const auto& rule = qicad::get<qicad::customRules::RuleItem>(item);
                p.section("Rule " + fmt(rule.name), [&] {
                    if (rule.condition) {
                        const auto info = qicad::customRules::checkExpression(*rule.condition);
                        p.line("condition: " + *rule.condition + (info && (info->refersToB || info->refersToAb) ? " (tests pairs of items)" : ""));
                    } else {
                        p.line("condition: (unconditional)");
                    }
                    if (rule.layer) {
                        switch (rule.layer->kind) {
                            case qicad::customRules::LayerKind::Outer:
                                p.line("layer: outer copper layers");
                                break;
                            case qicad::customRules::LayerKind::Inner:
                                p.line("layer: inner copper layers");
                                break;
                            case qicad::customRules::LayerKind::Named:
                                p.line("layer: " + fmt(rule.layer->name));
                                break;
                        }
                    }
                    p.line(std::format("severity: {}{}", qicad::customRules::to_string(rule.severity.value_or(qicad::customRules::Severity::Error)),
                                       rule.severity ? "" : " (default)"));
                    for (const auto& c : rule.constraints) {
                        showConstraint(p, c);
                    }
                    showVerbatim(p, rule.extra);
                });
            }
            // Findings KiCad accepts but a strict semantic validator may report.
            if (const auto notes = qicad::diagnoseCustomRules(rules); !notes.empty()) {
                p.section("Notes (accepted by KiCad)", [&] {
                    for (const auto& note : notes) {
                        p.line(note.message);
                    }
                });
            }
        });
    }

    void showLibraryTable(Printer& p, const std::filesystem::path& file, const qicad::LibraryTable& table) {
        const bool footprints = table.kind() == qicad::libraryTable::Kind::Footprint;
        p.section(std::format("{} library table {}", footprints ? "Footprint" : "Symbol", file.filename().string()), [&] {
            p.line(table.version() ? std::format("version: {}", *table.version()) : "version: (none)");
            p.line(std::format("{} row(s)", table.rows().size()));
            for (const auto& row : table.rows()) {
                p.section(row.name ? "Library " + fmt(*row.name) : "Library (no name)", [&] {
                    if (row.type) {
                        std::string note;
                        switch (qicad::libraryTable::backend(table.kind(), *row.type)) {
                            case qicad::libraryTable::Backend::KiCad:
                                note = " (native)";
                                break;
                            case qicad::libraryTable::Backend::Table:
                                note = " (nested table)";
                                break;
                            case qicad::libraryTable::Backend::Other:
                                note = " (not implemented here)";
                                break;
                        }
                        p.line("type: " + fmt(*row.type) + note);
                    }
                    p.field("uri", row.uri);
                    if (!row.options.empty()) {
                        p.section("options " + fmt(row.options), [&] {
                            for (const auto& [name, value] : qicad::libraryTable::parseOptions(row.options)) {
                                p.line(std::format("{} = {}", fmt(name), fmt(value)));
                            }
                        });
                    }
                    if (!row.description.empty()) {
                        p.line("description: " + fmt(row.description));
                    }
                    if (row.disabled) {
                        p.line("disabled");
                    }
                    if (row.hidden) {
                        p.line("hidden");
                    }
                });
            }
        });
    }

    std::string_view worksheetRootName(qicad::worksheet::Root root) {
        switch (root) {
            case qicad::worksheet::Root::KicadWorksheet:
                return "kicad_wks";
            case qicad::worksheet::Root::DrawingSheet:
                return "drawing_sheet (legacy)";
            case qicad::worksheet::Root::PageLayout:
                return "page_layout (legacy, unversioned)";
        }
        return "";
    }

    void showWorksheetCommon(Printer& p, const qicad::worksheet::ItemBase& item) {
        if (!item.name.empty()) {
            p.line("name: " + fmt(item.name));
        }
        p.field("comment", item.comment);
        if (item.pages) {
            p.line(item.pages == qicad::worksheet::Pages::FirstOnly ? "pages: first only" : "pages: all but the first");
        }
        if (item.repeat || item.incrementX || item.incrementY) {
            p.line(std::format("repeat: {} time(s), step ({}, {}) mm", item.repeat.value_or(1), fmt(item.incrementX.value_or(0.0)),
                               fmt(item.incrementY.value_or(0.0))));
        }
    }

    void showWorksheetGeometry(Printer& p, const qicad::worksheet::GeometryItem& item) {
        const auto at = [](const std::optional<qicad::Vector2d>& position, qicad::worksheet::Anchor anchor) {
            std::optional<qicad::worksheet::Coordinate> out;
            if (position) {
                out = qicad::worksheet::Coordinate{position->x(), position->y(), anchor};
            }
            return out;
        };
        qicad::visit(
            [&](const auto& g) {
                using T = std::decay_t<decltype(g)>;
                if constexpr (std::is_same_v<T, qicad::Line> || std::is_same_v<T, qicad::Rectangle>) {
                    constexpr bool line = std::is_same_v<T, qicad::Line>;
                    p.section(line ? "Line" : "Rectangle", [&] {
                        showWorksheetCommon(p, item);
                        const auto& ends = [&]() -> const auto& {
                            if constexpr (line) {
                                return g.line;
                            } else {
                                return g.box;
                            }
                        }();
                        p.field("start", at(ends.start, item.anchor));
                        p.field("end", at(ends.end, item.endAnchor));
                        p.field("line width", g.lineWidth, "mm");
                        showVerbatim(p, item.extra);
                    });
                } else if constexpr (std::is_same_v<T, qicad::Polygon>) {
                    p.section(std::format("Polygon with {} contour(s)", g.contours.size()), [&] {
                        showWorksheetCommon(p, item);
                        if (g.placement) {
                            p.field("position", at(g.placement->position, item.anchor));
                            p.field("rotation", g.placement->angle);
                        }
                        p.field("outline width", g.lineWidth, "mm");
                        for (const auto& contour : g.contours) {
                            p.line("contour: " + fmt(contour.points));
                        }
                        showVerbatim(p, item.extra);
                    });
                } else {
                    p.section(std::format("Bitmap ({} bytes)", g.data.size()), [&] {
                        showWorksheetCommon(p, item);
                        p.field("position", at(g.position, item.anchor));
                        p.field("scale", g.scale);
                        showVerbatim(p, item.extra);
                    });
                }
            },
            item.geometry);
    }

    void showWorksheet(Printer& p, const std::filesystem::path& file, const qicad::Worksheet& w) {
        p.section(std::format("Worksheet {}", file.filename().string()), [&] {
            p.line(std::format("root: {}", worksheetRootName(w.root())));
            p.line(std::format("format version: {}", w.version()));
            p.field("generator", w.generator());
            p.section("Setup", [&] {
                const auto& s = w.setup();
                p.line(std::format("text size: {} x {} mm", fmt(s.textSize.x()), fmt(s.textSize.y())));
                p.line(std::format("line width: {} mm, text line width: {} mm", fmt(s.lineWidth), fmt(s.textLineWidth)));
                p.line(std::format("margins: left {}, right {}, top {}, bottom {} mm", fmt(s.leftMargin), fmt(s.rightMargin), fmt(s.topMargin),
                                   fmt(s.bottomMargin)));
                showVerbatim(p, s.extra);
            });
            for (const auto& item : w.items()) {
                qicad::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, qicad::Unrecognized>) {
                            p.line("[kept verbatim] " + fmt(v));
                        } else if constexpr (std::is_same_v<T, qicad::worksheet::GeometryItem>) {
                            showWorksheetGeometry(p, v);
                        } else {
                            const auto& text = v.text;
                            p.section("Text " + fmt(text.text), [&] {
                                showWorksheetCommon(p, v);
                                p.line("position: " + fmt(qicad::worksheet::Coordinate{v.placement.position.x(), v.placement.position.y(), v.anchor}));
                                p.field("font face", text.font.face);
                                if (text.font.width || text.font.height) {
                                    p.line(std::format("font size: {} x {} mm", text.font.width ? fmt(*text.font.width) : "(setup)",
                                                       text.font.height ? fmt(*text.font.height) : "(setup)"));
                                }
                                p.field("font line width", text.font.thickness, "mm");
                                const bool bold = text.font.bold.value_or(false);
                                const bool italic = text.font.italic.value_or(false);
                                if (bold || italic) {
                                    p.line(bold && italic ? "bold italic" : bold ? "bold" : "italic");
                                }
                                p.field("colour", text.font.color);
                                showVerbatim(p, text.font.extra);
                                static constexpr std::array<std::string_view, 3> horizontal = {"center", "left", "right"};
                                static constexpr std::array<std::string_view, 3> vertical = {"center", "top", "bottom"};
                                const auto justification = text.justification.value_or(
                                    qicad::Justification{qicad::HorizontalJustification::Left, qicad::VerticalJustification::Center});
                                p.line(std::format("justify: {} {}", horizontal.at(static_cast<std::size_t>(justification.horizontal)),
                                                   vertical.at(static_cast<std::size_t>(justification.vertical))));
                                p.field("rotation", v.placement.angle);
                                p.field("max length", v.maxLength, "mm");
                                p.field("max height", v.maxHeight, "mm");
                                p.field("label increment", v.incrementLabel);
                                showVerbatim(p, v.extra);
                            });
                        }
                    },
                    item);
            }
        });
    }

    void showJobset(Printer& p, const std::filesystem::path& file, const qicad::Jobset& j) {
        p.section(std::format("Jobset {}", file.filename().string()), [&] {
            p.line(std::format("schema version: {}", j.version()));
            p.unknown(j.metadataExtra());
            p.line(std::format("{} job(s), {} output(s)", j.jobs().size(), j.outputs().size()));
            for (const auto& entry : j.jobs()) {
                if (const auto* kept = qicad::getIf<qicad::jobset::KeptRecord>(&entry)) {
                    p.line("[kept verbatim] job " + fmt(kept->record));
                    continue;
                }
                const auto& job = qicad::get<qicad::jobset::Job>(entry);
                std::string note;
                if (!job.isRegistered()) {
                    note = " (unavailable: type not registered)";
                } else if (qicad::jobset::isDeprecatedJobType(job.type)) {
                    note = " (deprecated)";
                }
                p.section("Job " + fmt(job.type) + note, [&] {
                    p.line("id: " + job.id.str());
                    if (!job.description.empty()) {
                        p.line("description: " + fmt(job.description));
                    }
                    p.section("settings", [&] {
                        for (const auto& [key, value] : job.settings.items()) {
                            p.line(std::format("{}: {}", key, value.dump()));
                        }
                    });
                    p.unknown(job.extra);
                });
            }
            for (const auto& entry : j.outputs()) {
                if (const auto* kept = qicad::getIf<qicad::jobset::KeptRecord>(&entry)) {
                    p.line("[kept verbatim] output " + fmt(kept->record));
                    continue;
                }
                const auto& output = qicad::get<qicad::jobset::Output>(entry);
                const std::string path = output.outputPath ? fmt(*output.outputPath) : "(no output path)";
                p.section(std::format("Output {} {}", qicad::jobset::to_string(output.type), path), [&] {
                    p.line("id: " + output.id.str() + (output.idAllocated ? " (allocated: the record had none)" : ""));
                    if (!output.description.empty()) {
                        p.line("description: " + fmt(output.description));
                    }
                    if (output.type == qicad::jobset::OutputType::Archive) {
                        p.line("format: " + output.archiveFormat() + (output.format ? "" : " (default)"));
                    } else {
                        p.field("format", output.format);
                    }
                    p.unknown(output.settingsExtra);
                    p.line(output.only.empty() ? "selects: every job" : "selects: " + fmt(output.only));
                    std::string order;
                    for (const auto* job : qicad::selectedJobs(j, output)) {
                        order += (order.empty() ? "" : ", ") + job->type;
                    }
                    p.line("runs: " + (order.empty() ? std::string("(nothing)") : order));
                    p.unknown(output.extra);
                });
            }
            p.unknown(j.extra());
        });
    }

    void showDatabaseLibrary(Printer& p, const std::filesystem::path& file, const qicad::DatabaseLibrary& d) {
        p.section(std::format("Database library {}", file.filename().string()), [&] {
            p.line(std::format("schema version: {}{}", d.version(), d.isNewerVersion() ? " (newer than this library understands)" : ""));
            p.field("filename", d.filename());
            p.unknown(d.metadataExtra());
            p.field("name", d.name());
            p.field("description", d.description());
            p.line("globally unique keys: " + fmt(d.globallyUniqueKeys().value_or(false)));
            const auto& s = d.source();
            p.section("Source " + fmt(s.typeOrDefault()), [&] {
                if (!s.knownType()) {
                    p.line("(a type of source this library does not know)");
                }
                p.field("path", s.path);
                p.field("dsn", s.dsn);
                p.field("username", s.username);
                if (s.password) {
                    // Never displayed.
                    p.line(s.password->empty() ? "password: (empty)" : "password: (stored in the file)");
                }
                p.field("connection string", s.connectionString);
                p.line("connects with: " + std::string(s.isFile() ? "the file" : s.usesConnectionString() ? "connection string" : "DSN"));
                p.line(std::format("timeout: {} s", s.timeoutOrDefault()));
                p.unknown(s.extra);
            });
            p.section("Cache", [&] {
                p.line(std::format("max size: {} result set(s)", d.cache().maxSizeOrDefault()));
                p.line(std::format("max age: {} s", d.cache().maxAgeOrDefault()));
                p.unknown(d.cache().extra);
            });
            p.line(std::format("{} table mapping(s)", d.libraries().size()));
            for (const auto& t : d.libraries()) {
                p.section(std::format("Table mapping {} (table {})", fmt(t.name), fmt(t.table)), [&] {
                    p.line("key column: " + fmt(t.key));
                    p.line("symbol names: " + fmt(qicad::databaseSymbolName(d, t, "KEY")) + " (KEY sanitized)");
                    p.line("symbols column: " + fmt(t.symbols));
                    p.line("footprints column: " + fmt(t.footprints));
                    p.field("pins column", t.pins);
                    const auto& props = t.properties;
                    p.section("Property columns", [&] {
                        p.field("description", props.description);
                        p.field("footprint filters", props.footprintFilters);
                        p.field("keywords", props.keywords);
                        p.field("exclude from sim", props.excludeFromSimulation);
                        p.field("exclude from BOM", props.excludeFromBom);
                        p.field("exclude from board", props.excludeFromBoard);
                        p.unknown(props.extra);
                    });
                    for (const auto& f : t.fields) {
                        const std::string note = t.applies(f) ? "" : " (ignored: the footprints column)";
                        p.section(std::format("Field {} from column {}{}", fmt(f.name), fmt(f.column), note), [&] {
                            p.field("visible on add", f.visibleOnAdd);
                            p.field("visible in chooser", f.visibleInChooser);
                            p.field("show name", f.showName);
                            p.field("inherit properties", f.inheritProperties);
                            p.unknown(f.extra);
                        });
                    }
                    p.unknown(t.extra);
                });
            }
            for (const auto& problem : qicad::databaseMappingProblems(d)) {
                p.line("[mapping problem] " + problem.message);
            }
            p.unknown(d.extra());
        });
    }

    int usage() {
        std::cerr << "usage: kicad_show [--lenient] [--normalized] "
                     "FILE.kicad_pro|FILE.kicad_pcb|FILE.kicad_mod|FILE.kicad_sch|FILE.kicad_sym|FILE.kicad_dru|FILE.kicad_wks|"
                     "FILE.kicad_jobset|FILE.kicad_dbl|"
                     "fp-lib-table|sym-lib-table|DIRECTORY.pretty|DIRECTORY.kicad_symdir|DIRECTORY.kicad_block|"
                     "DIRECTORY.kicad_blocks\n";
        return 2;
    }

    void logDiagnostics(const std::vector<qicad::Error>& diagnostics) {
        for (const auto& diagnostic : diagnostics) {
            readLogger.warning("{}: {}", qicad::to_string(diagnostic.code), diagnostic.message);
        }
    }

    /// Logs `error` from `logger`, and returns the failing exit status.
    int fail(const Logger& logger, const qicad::Error& error) {
        logger.error("{}: {}", qicad::to_string(error.code), error.message);
        return EXIT_FAILURE;
    }

    // --- design blocks -------------------------------------------------------------

    void showDesignBlock(Printer& p, const qicad::designBlockLibrary::Item& item) {
        p.section(std::format("Design block {}", fmt(item.name)), [&] {
            const auto present = [](bool has) {
                return has ? "present" : "absent";
            };
            p.line(std::format("schematic: {}, board: {}, metadata: {}", present(item.hasSchematic), present(item.hasBoard), present(item.hasMetadata)));
            const auto& m = item.block.metadata;
            p.line("description: " + fmt(m.description));
            p.line("keywords: " + fmt(m.keywords));
            if (m.fields.empty()) {
                p.line("fields: (none)");
            } else {
                p.section("Fields (in order)", [&] {
                    for (const auto& field : m.fields) {
                        p.line(std::format("{} = {}", fmt(field.name), fmt(field.value)));
                    }
                });
            }
            for (const auto& [key, value] : m.extra.items()) {
                p.line(std::format("[unknown] {}: {}", key, value.dump()));
            }
            for (const auto& problem : item.problems) {
                p.line(std::format("[{} unavailable] {}: {}", qicad::designBlock::to_string(problem.part), qicad::to_string(problem.error.code),
                                   problem.error.message));
            }
            if (item.block.schematic) {
                showSchematic(p, item.path / (item.name + ".kicad_sch"), qicad::Schematic(*item.block.schematic));
            }
            if (item.block.board) {
                showBoard(p, item.path / (item.name + ".kicad_pcb"), qicad::Board(*item.block.board));
            }
        });
    }

    void showDesignBlockLibrary(Printer& p, const std::filesystem::path& directory, const qicad::DesignBlockLibrary& library) {
        p.section(std::format("Design block library {}: {} design block(s)", directory.string(), library.items().size()), [&] {
            for (const auto& item : library.items()) {
                showDesignBlock(p, item);
            }
            for (const auto& failure : library.failures()) {
                p.line(
                    std::format("Design block {} could not be read: {}: {}", fmt(failure.name), qicad::to_string(failure.error.code), failure.error.message));
            }
        });
    }

    /// Each file of a block as the library writes it.
    int printNormalizedDesignBlock(const qicad::designBlockLibrary::Item& item, const qicad::WriteOptions& options) {
        const std::string prefix = "==> " + item.path.filename().string() + "/" + item.name;
        if (item.block.schematic) {
            const auto text = qicad::Schematic(*item.block.schematic).serialize(options);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << prefix << ".kicad_sch <==\n" << *text;
        }
        if (item.block.board) {
            const auto text = qicad::Board(*item.block.board).serialize(options);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << prefix << ".kicad_pcb <==\n" << *text;
        }
        const auto text = item.block.metadata.serialize(options);
        if (!text) {
            return fail(writeLogger, text.error());
        }
        std::cout << prefix << ".json <==\n" << *text;
        for (const auto& problem : item.problems) {
            readLogger.warning("{}: {}", qicad::to_string(problem.error.code), problem.error.message);
        }
        return EXIT_SUCCESS;
    }

}  // namespace

int main(int argc, char* argv[]) {
    // argv is the one place a C pointer array is unavoidable; view it safely.
    const std::span<char*> rawArgs(argv, static_cast<std::size_t>(argc));
    qicad::ReadOptions options;
    bool normalized = false;
    std::optional<std::filesystem::path> file;
    for (const std::string_view arg : rawArgs.subspan(1)) {
        if (arg == "--lenient") {
            options.validation = qicad::Validation::Lenient;
        } else if (arg == "--normalized" || arg == "--json") {
            normalized = true;
        } else if (arg.starts_with("-") || file) {
            return usage();
        } else {
            file = std::filesystem::path(arg);
        }
    }
    if (!file) {
        return usage();
    }
    const qicad::WriteOptions writeOptions{.validation = options.validation};
    Printer printer(std::cout);

    const auto directoryName = file->has_filename() ? *file : file->parent_path();
    if (std::filesystem::is_directory(*file) && directoryName.extension() == qicad::designBlockSuffix) {
        const auto result = qicad::DesignBlock::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            return printNormalizedDesignBlock(result->value, writeOptions);
        }
        showDesignBlock(printer, result->value);
        return EXIT_SUCCESS;
    }
    if (std::filesystem::is_directory(*file) && directoryName.extension() == qicad::designBlockLibrarySuffix) {
        const auto result = qicad::DesignBlockLibrary::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        logDiagnostics(result->value.portabilityWarnings());
        if (normalized) {
            for (const auto& item : result->value.items()) {
                if (const int status = printNormalizedDesignBlock(item, writeOptions); status != EXIT_SUCCESS) {
                    return status;
                }
            }
            for (const auto& failure : result->value.failures()) {
                readLogger.warning("{}: {}", qicad::to_string(failure.error.code), failure.error.message);
            }
            return EXIT_SUCCESS;
        }
        showDesignBlockLibrary(printer, *file, result->value);
        return EXIT_SUCCESS;
    }
    if (std::filesystem::is_directory(*file) && directoryName.extension() == qicad::symbolLibraryDirectorySuffix) {
        const auto result = qicad::SymbolLibraryDirectory::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            // Each member as the library writes it.
            for (const auto& member : result->value.members()) {
                const auto text = qicad::SymbolLibrary(member.library).serializeAsMember(writeOptions);
                if (!text) {
                    return fail(writeLogger, text.error());
                }
                std::cout << "==> " << member.fileName << " <==\n" << *text;
            }
            for (const auto& failure : result->value.failures()) {
                readLogger.warning("{}: {}", qicad::to_string(failure.error.code), failure.error.message);
            }
            return EXIT_SUCCESS;
        }
        showSymbolLibraryDirectory(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (std::filesystem::is_directory(*file)) {
        const auto result = qicad::FootprintLibrary::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            // Each item as the library writes it: named after its file, in
            // library context.
            for (const auto& item : result->value.items()) {
                auto fileCopy = item.file;
                fileCopy.libraryId = item.name;
                const auto text = qicad::Footprint(std::move(fileCopy)).serialize(writeOptions);
                if (!text) {
                    return fail(writeLogger, text.error());
                }
                std::cout << "==> " << item.path.filename().string() << " <==\n" << *text;
            }
            for (const auto& failure : result->value.failures()) {
                readLogger.warning("{}: {}", qicad::to_string(failure.error.code), failure.error.message);
            }
            return EXIT_SUCCESS;
        }
        showFootprintLibrary(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (const auto kind = qicad::libraryTable::kindOf(*file)) {
        const auto result = qicad::LibraryTable::read(*file, *kind, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showLibraryTable(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_pcb") {
        const auto result = qicad::Board::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showBoard(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_mod") {
        const auto result = qicad::Footprint::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            // Shown as read: board-instance members are kept.
            auto libraryOptions = writeOptions;
            libraryOptions.keepBoardInstanceData = true;
            const auto text = result->value.serialize(libraryOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showFootprintFile(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_sch") {
        const auto result = qicad::Schematic::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showSchematic(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_sym") {
        const auto result = qicad::SymbolLibrary::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showSymbolLibrary(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_dru") {
        const auto result = qicad::CustomRules::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showCustomRules(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_wks") {
        const auto result = qicad::Worksheet::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showWorksheet(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_jobset") {
        const auto result = qicad::Jobset::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showJobset(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_dbl") {
        const auto result = qicad::DatabaseLibrary::read(*file, options);
        if (!result) {
            return fail(readLogger, result.error());
        }
        logDiagnostics(result->diagnostics);
        if (normalized) {
            const auto text = result->value.serialize(writeOptions);
            if (!text) {
                return fail(writeLogger, text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        showDatabaseLibrary(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    const auto result = qicad::Project::read(*file, options);
    if (!result) {
        return fail(readLogger, result.error());
    }
    logDiagnostics(result->diagnostics);
    if (normalized) {
        const auto text = result->value.serialize(writeOptions);
        if (!text) {
            return fail(writeLogger, text.error());
        }
        std::cout << *text;
        return EXIT_SUCCESS;
    }
    showProject(printer, *file, result->value);
    return EXIT_SUCCESS;
}
