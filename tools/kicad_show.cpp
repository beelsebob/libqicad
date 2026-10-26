// kicad_show: read a KiCad project (.kicad_pro), board (.kicad_pcb),
// footprint (.kicad_mod), schematic (.kicad_sch), symbol library
// (.kicad_sym), custom design-rules (.kicad_dru), worksheet (.kicad_wks),
// jobset (.kicad_jobset) or database library (.kicad_dbl) file, a library table (fp-lib-table, sym-lib-table), a footprint
// (.pretty) or symbol (.kicad_symdir) library directory, or a design block
// (.kicad_block) or design-block library (.kicad_blocks) directory, and
// display its contents.
//
//   kicad_show [--lenient] [--normalized] FILE|DIRECTORY
//
// The default output is an indented, human-readable listing of every value
// present in the file, with units and enumeration names.  Members the
// library does not interpret are listed as "[unknown]" (projects) or shown
// as compact S-expressions marked "kept verbatim" (boards).  --normalized
// (or --json for projects) prints the validated document as the library
// writes it instead.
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

#include "kicad/kicad.hpp"

namespace {

    // --- value formatting --------------------------------------------------------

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
        return kicad::Json(v).dump();
    }  // quoted and escaped

    std::string fmt(const kicad::Json& v) {
        return v.dump();
    }

    std::string fmt(const kicad::Uuid& v) {
        return fmt(v.str());
    }

    std::string fmt(kicad::Severity v) {
        return std::string(kicad::to_string(v));
    }

    std::string fmt(const kicad::Scalar& v) {
        return std::visit([](const auto& x) { return fmt(x); }, v);
    }

    std::string fmt(kicad::project::ConditionsOperator v) {
        return v == kicad::project::ConditionsOperator::All ? "ALL" : "ANY";
    }

    std::string fmt(kicad::project::TuningProfileType v) {
        switch (v) {
            case kicad::project::TuningProfileType::SingleEnded:
                return "single-ended";
            case kicad::project::TuningProfileType::Differential:
                return "differential";
        }
        return std::format("{} (undefined)", static_cast<std::int64_t>(v));
    }

    std::string fmt(const kicad::Point& p) {
        return std::format("({}, {})", fmt(p.x), fmt(p.y));
    }

    std::string fmt(const kicad::Placement& p) {
        return std::format("({}, {}){}", fmt(p.x), fmt(p.y), p.angle ? std::format(" rotated {}°", fmt(*p.angle)) : "");
    }

    std::string fmt(const kicad::board::Vector3& v) {
        return std::format("({}, {}, {})", v.x, v.y, v.z);
    }

    std::string fmt(const kicad::board::ChamferCorners& c) {
        std::string corners;
        const auto add = [&](bool on, std::string_view name) {
            if (on) {
                corners += (corners.empty() ? "" : ", ") + std::string(name);
            }
        };
        add(c.top_left, "top_left");
        add(c.top_right, "top_right");
        add(c.bottom_left, "bottom_left");
        add(c.bottom_right, "bottom_right");
        return corners.empty() ? std::string("(none)") : corners;
    }

    std::string fmt(const kicad::board::NetRef& n) {
        return n.code ? std::format("code {} (unresolved legacy reference)", *n.code) : fmt(n.name);
    }

    std::string fmt(const kicad::Size& v) {
        return std::format("{} x {}", fmt(v.width), fmt(v.height));
    }

    std::string fmt(const kicad::Margins& m) {
        return std::format("{} {} {} {}", fmt(m.left), fmt(m.top), fmt(m.right), fmt(m.bottom));
    }

    std::string fmt(const kicad::Color& c) {
        return std::format("rgba({}, {}, {}, {})", c.r, c.g, c.b, fmt(c.a));
    }

    std::string fmt(const kicad::Unrecognized& u) {
        const std::string out = u.text();
        return out.size() > 110 ? out.substr(0, 107) + "..." : out;
    }

    std::string fmt(const kicad::Comment& c) {
        return "#" + c.text;
    }

    std::string fmt(const kicad::PathArc& a) {
        return "arc " + fmt(a.start) + " " + fmt(a.mid) + " " + fmt(a.end);
    }

    std::string fmt(const kicad::ExtraItem& e) {
        return std::visit([](const auto& v) { return fmt(v); }, e);
    }

    std::string fmt(const kicad::worksheet::Coordinate& c) {
        return std::format("({}, {}) from {}", fmt(c.x), fmt(c.y), kicad::worksheet::to_string(c.anchor));
    }

    std::string fmt(const kicad::PathElement& e) {
        return std::visit([](const auto& v) { return fmt(v); }, e);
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

    class Printer {
    public:
        explicit Printer(std::ostream& out) : out_(out) {}

        void line(std::string_view text) { out_ << std::string(depth_ * 2, ' ') << text << '\n'; }

        template <class F>
        void section(std::string_view title, F&& body) {
            line(title);
            ++depth_;
            body();
            --depth_;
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
        void unknown(const kicad::Json& extra) {
            if (!extra.is_object()) {
                return;
            }
            for (const auto& [key, value] : extra.items()) {
                line(std::format("[unknown] {}: {}", key, value.dump()));
            }
        }

        void meta(const std::optional<kicad::Meta>& m) {
            if (!m) {
                return;
            }
            field("schema version", m->version);
            field("filename", m->filename);
            unknown(m->extra);
        }

    private:
        std::ostream& out_;
        std::size_t depth_ = 0;
    };

    // --- sections ----------------------------------------------------------------

    void show_schematic(Printer& p, const kicad::project::SchematicSettings& s) {
        if (s.top_level_sheets) {
            p.section("Top-level sheets", [&] {
                for (std::size_t i = 0; i < s.top_level_sheets->size(); ++i) {
                    const auto& sheet = (*s.top_level_sheets)[i];
                    p.section(std::format("Sheet {}", i + 1), [&] {
                        p.field("uuid", sheet.uuid);
                        p.field("name", sheet.name);
                        p.field("filename", sheet.filename);
                        p.unknown(sheet.extra);
                    });
                }
            });
        }
        p.group("Drawing", s.drawing, [&](const kicad::project::SchematicDrawing& d) {
            if (d.field_names) {
                if (std::holds_alternative<std::string>(*d.field_names)) {
                    p.line(std::format("field_names (legacy form): {}", fmt(std::get<std::string>(*d.field_names))));
                } else {
                    p.section("Field name templates", [&] {
                        for (const auto& f : std::get<0>(*d.field_names)) {
                            p.line(std::format("{}  visible: {}  url: {}", f.name ? fmt(*f.name) : "(unnamed)", f.visible ? fmt(*f.visible) : "-",
                                               f.url ? fmt(*f.url) : "-"));
                        }
                    });
                }
            }
            p.field("intersheets_ref_show", d.intersheets_ref_show);
            p.field("intersheets_ref_own_page", d.intersheets_ref_own_page);
            p.field("intersheets_ref_short", d.intersheets_ref_short);
            p.field("show_dnp_markers", d.show_dnp_markers);
            p.field("junction_size_choice", d.junction_size_choice);
            p.field("hop_over_size_choice", d.hop_over_size_choice);
            p.field("dashed_lines_dash_length_ratio", d.dashed_lines_dash_length_ratio);
            p.field("dashed_lines_gap_length_ratio", d.dashed_lines_gap_length_ratio);
            p.field("default_line_thickness", d.default_line_thickness, "mils");
            p.field("default_text_size", d.default_text_size, "mils");
            p.field("text_offset_ratio", d.text_offset_ratio);
            p.field("label_size_ratio", d.label_size_ratio);
            p.field("overbar_offset_ratio", d.overbar_offset_ratio);
            p.field("pin_symbol_size", d.pin_symbol_size, "mils");
            p.field("operating_point_overlay_v_precision", d.operating_point_overlay_v_precision);
            p.field("operating_point_overlay_v_range", d.operating_point_overlay_v_range);
            p.field("operating_point_overlay_i_precision", d.operating_point_overlay_i_precision);
            p.field("operating_point_overlay_i_range", d.operating_point_overlay_i_range);
            p.unknown(d.extra);
        });
        if (s.bus_aliases) {
            p.section("Bus aliases", [&] {
                for (const auto& [alias, members] : *s.bus_aliases) {
                    p.line(std::format("{} = {}", fmt(alias), fmt(members)));
                }
            });
        }
        p.field("legacy_lib_dir", s.legacy_lib_dir);
        p.field("legacy_lib_list", s.legacy_lib_list);
        p.field("annotate_start_num", s.annotate_start_num);
        p.group("Annotation", s.annotation, [&](const kicad::project::AnnotationSettings& a) {
            p.field("sort_order", a.sort_order);
            p.field("method", a.method);
            p.unknown(a.extra);
        });
        p.field("subpart_id_separator", s.subpart_id_separator, "(character code)");
        p.field("subpart_first_id", s.subpart_first_id, "(character code)");
        p.group("Symbol comparison", s.compare_symbols, [&](const kicad::project::SymbolComparison& c) {
            p.field("missing_fields", c.missing_fields);
            p.field("extra_fields", c.extra_fields);
            p.field("field_texts", c.field_texts);
            p.field("field_visibilities", c.field_visibilities);
            p.field("field_styles", c.field_styles);
            p.field("field_positions", c.field_positions);
            p.field("pin_name_number_visibilities", c.pin_name_number_visibilities);
            p.field("pin_alt_function_definitions", c.pin_alt_function_definitions);
            p.field("exclude_from_board_flags", c.exclude_from_board_flags);
            p.field("dnp_flags", c.dnp_flags);
            p.field("exclude_from_bom_flags", c.exclude_from_bom_flags);
            p.field("exclude_from_position_file_flags", c.exclude_from_position_file_flags);
            p.unknown(c.extra);
        });
        p.field("page_layout_descr_file", s.page_layout_descr_file);
        p.field("plot_directory", s.plot_directory);
        p.field("bom_export_filename", s.bom_export_filename);
        p.field("bom_settings", s.bom_settings);
        p.field("bom_presets", s.bom_presets);
        p.field("bom_fmt_settings", s.bom_fmt_settings);
        p.field("bom_fmt_presets", s.bom_fmt_presets);
        p.unknown(s.extra);
    }

    void show_pin_map(Printer& p, const kicad::project::PinMap& map) {
        static constexpr std::array<std::string_view, kicad::project::pin_type_count> names = {
            "input",       "output",      "bidirectional", "tri-state",      "passive",      "not internally connected",
            "unspecified", "power input", "power output",  "open collector", "open emitter", "not connected"};
        p.section("Pin map (. ok, W warning, E error, digits undefined; columns in row order)", [&] {
            std::string header(27, ' ');
            for (std::size_t c = 0; c < kicad::project::pin_type_count; ++c) {
                header += std::format("{:>3}", c + 1);
            }
            p.line(header);
            for (std::size_t r = 0; r < kicad::project::pin_type_count; ++r) {
                std::string row = std::format("{:>2} {:<24}", r + 1, names[r]);
                for (const auto cell : map[r]) {
                    switch (cell) {
                        case kicad::project::PinConflict::Ok:
                            row += "  .";
                            break;
                        case kicad::project::PinConflict::Warning:
                            row += "  W";
                            break;
                        case kicad::project::PinConflict::Error:
                            row += "  E";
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

    void show_erc(Printer& p, const kicad::project::ErcSettings& e) {
        p.meta(e.meta);
        p.entries("Rule severities", e.rule_severities);
        if (e.erc_exclusions) {
            p.section(std::format("Exclusions ({})", e.erc_exclusions->size()), [&] {
                for (const auto& exclusion : *e.erc_exclusions) {
                    p.line(exclusion.dump());
                }
            });
        }
        if (e.pin_map) {
            show_pin_map(p, *e.pin_map);
        }
        p.unknown(e.extra);
    }

    void show_net_settings(Printer& p, const kicad::project::NetSettings& n) {
        p.meta(n.meta);
        if (n.classes) {
            for (const auto& c : *n.classes) {
                p.section(std::format("Net class {}", fmt(c.name)), [&] {
                    p.field("priority", c.priority);
                    p.field("schematic_color", c.schematic_color);
                    p.field("pcb_color", c.pcb_color);
                    p.field("clearance", c.clearance, "mm");
                    p.field("track_width", c.track_width, "mm");
                    p.field("via_diameter", c.via_diameter, "mm");
                    p.field("via_drill", c.via_drill, "mm");
                    p.field("microvia_diameter", c.microvia_diameter, "mm");
                    p.field("microvia_drill", c.microvia_drill, "mm");
                    p.field("diff_pair_width", c.diff_pair_width, "mm");
                    p.field("diff_pair_gap", c.diff_pair_gap, "mm");
                    p.field("diff_pair_via_gap", c.diff_pair_via_gap, "mm");
                    p.field("wire_width", c.wire_width, "mils");
                    p.field("bus_width", c.bus_width, "mils");
                    p.field("line_style", c.line_style);
                    p.field("tuning_profile", c.tuning_profile);
                    p.unknown(c.extra);
                });
            }
        }
        const auto nullable = [&](std::string_view title, std::string_view key, const auto& map) {
            if (map && map->empty() && n.null_maps.contains(std::string(key))) {
                p.line(std::format("{}: (none; written as null)", title));
            } else {
                p.entries(title, map);
            }
        };
        nullable("Net colours", "net_colors", n.net_colors);
        nullable("Net class assignments", "netclass_assignments", n.netclass_assignments);
        if (n.netclass_patterns) {
            p.section("Net class patterns", [&] {
                for (const auto& pattern : *n.netclass_patterns) {
                    p.line(std::format("{} -> {}", pattern.pattern ? fmt(*pattern.pattern) : "(none)", pattern.netclass ? fmt(*pattern.netclass) : "(none)"));
                    p.unknown(pattern.extra);
                }
            });
        }
        nullable("Net chain component classes", "net_chain_classes", n.net_chain_classes);
        nullable("Net chain net classes", "net_chain_netclasses", n.net_chain_netclasses);
        p.unknown(n.extra);
    }

    void show_component_classes(Printer& p, const kicad::project::ComponentClassSettings& c) {
        p.meta(c.meta);
        p.group("Sheet component classes", c.sheet_component_classes, [&](const kicad::project::SheetComponentClasses& s) {
            p.field("enabled", s.enabled);
            p.unknown(s.extra);
        });
        if (c.assignments) {
            for (const auto& a : *c.assignments) {
                p.section(std::format("Assignment {}", a.component_class ? fmt(*a.component_class) : "(unnamed)"), [&] {
                    p.field("conditions_operator", a.conditions_operator);
                    if (a.conditions) {
                        for (const auto& cond : *a.conditions) {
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

    void show_tuning_profiles(Printer& p, const kicad::project::TuningProfiles& t) {
        p.meta(t.meta);
        if (t.tuning_profiles_impedance_geometric) {
            for (const auto& profile : *t.tuning_profiles_impedance_geometric) {
                p.section(std::format("Impedance profile {}", profile.profile_name ? fmt(*profile.profile_name) : "(unnamed)"), [&] {
                    p.field("type", profile.type);
                    p.field("target_impedance", profile.target_impedance, "ohm");
                    p.field("frequency", profile.frequency, "Hz");
                    p.field("model_solder_mask", profile.model_solder_mask);
                    p.field("enable_time_domain_tuning", profile.enable_time_domain_tuning);
                    p.field("via_prop_delay", profile.via_prop_delay, "ps");
                    p.field("net_chain_bridge_prop_delay", profile.net_chain_bridge_prop_delay, "ps");
                    if (profile.layer_entries) {
                        for (const auto& e : *profile.layer_entries) {
                            p.section("Layer entry", [&] {
                                p.field("signal_layer", e.signal_layer);
                                p.field("top_reference_layer", e.top_reference_layer);
                                p.field("bottom_reference_layer", e.bottom_reference_layer);
                                p.field("width", e.width, "internal units");
                                p.field("diff_pair_gap", e.diff_pair_gap, "internal units");
                                p.field("delay", e.delay, "ps");
                                p.unknown(e.extra);
                            });
                        }
                    }
                    if (profile.via_overrides) {
                        for (const auto& o : *profile.via_overrides) {
                            p.section("Via override", [&] {
                                p.field("signal_layer_from", o.signal_layer_from);
                                p.field("signal_layer_to", o.signal_layer_to);
                                p.field("via_layer_from", o.via_layer_from);
                                p.field("via_layer_to", o.via_layer_to);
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

    void show_design_settings(Printer& p, const kicad::project::DesignSettings& d) {
        p.meta(d.meta);
        if (d.track_widths) {
            p.line(std::format("track_widths: {} mm", fmt(*d.track_widths)));
        }
        if (d.via_dimensions) {
            p.section("Via dimensions", [&] {
                for (const auto& v : *d.via_dimensions) {
                    p.line(std::format("diameter {} mm, drill {} mm", v.diameter ? fmt(*v.diameter) : "-", v.drill ? fmt(*v.drill) : "-"));
                    p.unknown(v.extra);
                }
            });
        }
        if (d.diff_pair_dimensions) {
            p.section("Differential pair dimensions", [&] {
                for (const auto& v : *d.diff_pair_dimensions) {
                    p.line(std::format("width {} mm, gap {} mm, via gap {} mm", v.width ? fmt(*v.width) : "-", v.gap ? fmt(*v.gap) : "-",
                                       v.via_gap ? fmt(*v.via_gap) : "-"));
                    p.unknown(v.extra);
                }
            });
        }
        p.field("drc_exclusions", d.drc_exclusions);
        p.entries("Rule severities", d.rule_severities);
        p.group("Rules", d.rules, [&](const kicad::project::DesignRules& r) {
            for (const auto& [key, limit] : r.min_limits) {
                p.line(std::format("{}: {} mm", key, fmt(limit)));
            }
            p.field("min_resolved_spokes", r.min_resolved_spokes);
            p.field("max_error", r.max_error, "mm");
            p.field("solder_mask_clearance", r.solder_mask_clearance, "mm");
            p.field("solder_mask_min_width", r.solder_mask_min_width, "mm");
            p.field("solder_mask_to_copper_clearance", r.solder_mask_to_copper_clearance, "mm");
            p.field("solder_paste_clearance", r.solder_paste_clearance, "mm");
            p.field("solder_paste_margin_ratio", r.solder_paste_margin_ratio);
            p.field("use_height_for_length_calcs", r.use_height_for_length_calcs);
            p.unknown(r.extra);
        });
        p.group("Defaults", d.defaults, [&](const kicad::project::BoardDefaults& b) {
            p.field("board_outline_line_width", b.board_outline_line_width, "mm");
            p.field("copper_line_width", b.copper_line_width, "mm");
            p.field("courtyard_line_width", b.courtyard_line_width, "mm");
            p.field("fab_line_width", b.fab_line_width, "mm");
            p.field("other_line_width", b.other_line_width, "mm");
            p.field("silk_line_width", b.silk_line_width, "mm");
            const auto text = [&](std::string_view layer, const kicad::project::TextDefaults& t) {
                if (t == kicad::project::TextDefaults{}) {
                    return;
                }
                p.section(std::format("{} text", layer), [&] {
                    p.field("size_h", t.size_h, "mm");
                    p.field("size_v", t.size_v, "mm");
                    p.field("thickness", t.thickness, "mm");
                    p.field("italic", t.italic);
                    p.field("upright", t.upright);
                });
            };
            text("Copper", b.copper_text);
            text("Fab", b.fab_text);
            text("Other", b.other_text);
            text("Silk", b.silk_text);
            p.field("apply_defaults_to_fp_fields", b.apply_defaults_to_fp_fields);
            p.field("apply_defaults_to_fp_text", b.apply_defaults_to_fp_text);
            p.field("apply_defaults_to_fp_shapes", b.apply_defaults_to_fp_shapes);
            p.field("apply_defaults_to_fp_dimensions", b.apply_defaults_to_fp_dimensions);
            p.field("apply_defaults_to_fp_barcodes", b.apply_defaults_to_fp_barcodes);
            p.group("Pads", b.pads, [&](const kicad::project::PadDefaults& pad) {
                p.field("width", pad.width, "mm");
                p.field("height", pad.height, "mm");
                p.field("drill", pad.drill, "mm");
                p.unknown(pad.extra);
            });
            const auto scalars = [&](const kicad::project::ScalarGroup& g) {
                for (const auto& [key, value] : g.values) {
                    p.line(std::format("{}: {}", key, fmt(value)));
                }
                p.unknown(g.extra);
            };
            p.group("Zones", b.zones, scalars);
            p.group("Dimensions", b.dimensions, scalars);
            p.unknown(b.extra);
        });
        const auto teardrops = [&](std::string_view title, const std::optional<std::vector<kicad::project::TeardropOptions>>& list) {
            if (!list) {
                return;
            }
            for (const auto& t : *list) {
                p.section(title, [&] {
                    p.field("td_target_name", t.td_target_name);
                    p.field("td_onpthpad", t.td_onpthpad);
                    p.field("td_onsmdpad", t.td_onsmdpad);
                    p.field("td_ontrackend", t.td_ontrackend);
                    p.field("td_onvia", t.td_onvia);
                    p.field("td_onroundshapesonly", t.td_onroundshapesonly);
                    p.field("td_allow_use_two_tracks", t.td_allow_use_two_tracks);
                    p.field("td_on_pad_in_zone", t.td_on_pad_in_zone);
                    p.field("td_curve_segcount", t.td_curve_segcount);
                    p.field("td_height_ratio", t.td_height_ratio);
                    p.field("td_length_ratio", t.td_length_ratio);
                    p.field("td_maxheight", t.td_maxheight, "mm");
                    p.field("td_maxlen", t.td_maxlen, "mm");
                    p.field("td_width_to_size_filter_ratio", t.td_width_to_size_filter_ratio);
                    p.unknown(t.extra);
                });
            }
        };
        teardrops("Teardrop options", d.teardrop_options);
        teardrops("Teardrop parameters", d.teardrop_parameters);
        p.group("Tuning pattern settings", d.tuning_pattern_settings, [&](const kicad::project::TuningPatternSettings& s) {
            const auto defaults = [&](const kicad::project::TuningPatternDefaults& t) {
                p.field("spacing", t.spacing, "mm");
                p.field("min_amplitude", t.min_amplitude, "mm");
                p.field("max_amplitude", t.max_amplitude, "mm");
                p.field("corner_radius_percentage", t.corner_radius_percentage, "%");
                p.field("corner_style", t.corner_style);
                p.field("single_sided", t.single_sided);
                p.unknown(t.extra);
            };
            p.group("Single track", s.single_track_defaults, defaults);
            p.group("Differential pair", s.diff_pair_defaults, defaults);
            p.group("Differential pair skew", s.diff_pair_skew_defaults, defaults);
            p.unknown(s.extra);
        });
        p.unknown(d.extra);
    }

    void show_board(Printer& p, const kicad::project::BoardSettings& b) {
        p.group("Design settings", b.design_settings, [&](const kicad::project::DesignSettings& d) { show_design_settings(p, d); });
        p.field("zones_allow_external_fillets", b.zones_allow_external_fillets);
        if (b.layer_presets) {
            for (const auto& l : *b.layer_presets) {
                p.section(std::format("Layer preset {}", l.name ? fmt(*l.name) : "(unnamed)"), [&] {
                    p.field("activeLayer", l.active_layer);
                    p.field("flipBoard", l.flip_board);
                    p.field("layers", l.layers);
                    p.field("renderLayers", l.render_layers);
                    p.unknown(l.extra);
                });
            }
        }
        if (b.viewports) {
            for (const auto& v : *b.viewports) {
                p.section(std::format("Viewport {}", v.name ? fmt(*v.name) : "(unnamed)"), [&] {
                    p.field("x", v.x);
                    p.field("y", v.y);
                    p.field("w", v.w);
                    p.field("h", v.h);
                    p.unknown(v.extra);
                });
            }
        }
        if (b.viewports_3d) {
            for (const auto& v : *b.viewports_3d) {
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
        if (b.layer_pairs) {
            p.section("Layer pairs", [&] {
                for (const auto& l : *b.layer_pairs) {
                    p.line(std::format("{}: {} / {}, enabled {}", l.name ? fmt(*l.name) : "(unnamed)", l.top_layer ? fmt(*l.top_layer) : "-",
                                       l.bottom_layer ? fmt(*l.bottom_layer) : "-", l.enabled ? fmt(*l.enabled) : "-"));
                    p.unknown(l.extra);
                }
            });
        }
        p.group("IPC-2581", b.ipc2581, [&](const kicad::project::Ipc2581Settings& i) {
            p.field("internal_id", i.internal_id);
            p.field("mpn", i.mpn);
            p.field("mfg", i.mfg);
            p.field("distpn", i.distpn);
            p.field("dist", i.dist);
            p.field("bom_rev", i.bom_rev);
            p.field("sch_revision", i.sch_revision);
            p.field("mode", i.mode);
            p.field("sections", i.sections);
            p.field("net_names", i.net_names);
            p.field("ref_des", i.ref_des);
            p.field("custom_sections", i.custom_sections);
            p.unknown(i.extra);
        });
        p.group("IDF export", b.idf_export, [&](const kicad::project::IdfExportSettings& i) {
            p.field("units", i.units);
            p.field("origin_mode", i.origin_mode);
            p.field("user_origin_x", i.user_origin_x);
            p.field("user_origin_y", i.user_origin_y);
            p.field("include_unspecified", i.include_unspecified);
            p.field("include_dnp", i.include_dnp);
            p.field("calculate_height_from_models", i.calculate_height_from_models);
            p.field("part_number_field", i.part_number_field);
            p.unknown(i.extra);
        });
        p.unknown(b.extra);
    }

    void show_pcbnew(Printer& p, const kicad::project::PcbnewSettings& s) {
        p.field("page_layout_descr_file", s.page_layout_descr_file);
        p.group("Find by properties", s.find_by_properties, [&](const kicad::project::FindByProperties& f) {
            p.field("recent_queries", f.recent_queries);
            p.unknown(f.extra);
        });
        p.group("Last paths", s.last_paths, [&](const kicad::project::PcbnewLastPaths& l) {
            p.field("netlist", l.netlist);
            p.field("idf", l.idf);
            p.field("vrml", l.vrml);
            p.field("specctra_dsn", l.specctra_dsn);
            p.field("plot", l.plot);
            p.field("step", l.step);
            p.unknown(l.extra);
        });
        p.unknown(s.extra);
    }

    void show_project(Printer& p, const std::filesystem::path& file, const kicad::Project& project) {
        p.section(std::format("Project {}", file.filename().string()), [&] {
            p.meta(project.meta());
            const auto legacy = [&](std::string_view title, const std::optional<std::vector<kicad::project::LegacyEntry>>& list) {
                if (list && !list->empty()) {
                    p.section(title, [&] {
                        for (const auto& e : *list) {
                            p.line(std::format("{} {}", e.uuid.str(), fmt(e.name)));
                        }
                    });
                }
            };
            legacy("Legacy sheets", project.sheets());
            legacy("Legacy boards", project.boards());
            p.entries("Text variables", project.text_variables());
            p.group("Libraries", project.libraries(), [&](const kicad::project::LibrarySettings& l) {
                p.field("pinned_symbol_libs", l.pinned_symbol_libs);
                p.field("pinned_footprint_libs", l.pinned_footprint_libs);
                p.field("pinned_design_block_libs", l.pinned_design_block_libs);
                p.unknown(l.extra);
            });
            p.group("CvPcb", project.cvpcb(), [&](const kicad::project::CvpcbSettings& c) {
                p.field("equivalence_files", c.equivalence_files);
                p.unknown(c.extra);
            });
            p.group("Schematic", project.schematic(), [&](const kicad::project::SchematicSettings& s) { show_schematic(p, s); });
            p.group("ERC", project.erc(), [&](const kicad::project::ErcSettings& e) { show_erc(p, e); });
            p.group("Net settings", project.net_settings(), [&](const kicad::project::NetSettings& n) { show_net_settings(p, n); });
            p.group("Component classes", project.component_class_settings(),
                    [&](const kicad::project::ComponentClassSettings& c) { show_component_classes(p, c); });
            p.group("Tuning profiles", project.tuning_profiles(), [&](const kicad::project::TuningProfiles& t) { show_tuning_profiles(p, t); });
            p.field("time_domain_parameters (obsolete)", project.time_domain_parameters());
            p.group("Board", project.board(), [&](const kicad::project::BoardSettings& b) { show_board(p, b); });
            p.group("PCB editor", project.pcbnew(), [&](const kicad::project::PcbnewSettings& s) { show_pcbnew(p, s); });
            p.unknown(project.extra());
        });
    }

    // --- boards --------------------------------------------------------------------

    template <std::size_t N, class E>
    std::string name_of(const std::array<std::string_view, N>& names, E value) {
        const auto i = static_cast<std::size_t>(value);
        return i < N ? std::string(names[i]) : std::format("(undefined {})", i);
    }

    void show_custom(Printer& p, const kicad::CustomProperties& props) {
        for (const auto& c : props) {
            p.line(std::format("custom property {} = {}", fmt(c.name), fmt(c.value)));
        }
    }

    /// Show kept material (a comment or an unrecognized form) held in a
    /// variant, and return whether there was any.
    template <class... Ts>
    bool show_kept(Printer& p, const std::variant<Ts...>& v) {
        if (const auto* c = std::get_if<kicad::Comment>(&v)) {
            p.line(fmt(*c));
            return true;
        }
        if (const auto* u = std::get_if<kicad::Unrecognized>(&v)) {
            p.line("[kept verbatim] " + fmt(*u));
            return true;
        }
        return false;
    }

    void show_verbatim(Printer& p, const kicad::Extra& extra) {
        for (const auto& n : extra) {
            p.line("[kept verbatim] " + fmt(n));
        }
    }

    void show_stackup_section(Printer& p, const kicad::board::StackupSublayer& s) {
        p.field("color", s.color);
        if (s.thickness) {
            p.line(std::format("thickness: {} mm{}", fmt(*s.thickness), s.thickness_locked ? " (locked)" : ""));
        }
        p.field("material", s.material);
        p.field("epsilon_r", s.epsilon_r);
        p.field("loss_tangent", s.loss_tangent);
        p.field("spec_frequency", s.spec_frequency, "Hz");
        if (s.dielectric_model) {
            p.line(std::string("dielectric model: ") + (*s.dielectric_model == kicad::board::DielectricModel::Constant ? "constant" : "djordjevic_sarkar"));
        }
        show_verbatim(p, s.extra);
    }

    void show_setup(Printer& p, const kicad::board::Setup& s) {
        p.group("Stackup", s.stackup, [&](const kicad::board::Stackup& stackup) {
            for (const auto& layer : stackup.layers) {
                p.section(fmt(layer.name) + (layer.type ? " (" + *layer.type + ")" : ""), [&] {
                    show_stackup_section(p, layer.properties);
                    for (std::size_t i = 0; i < layer.sublayers.size(); ++i) {
                        p.section(std::format("sublayer {}", i + 1), [&] { show_stackup_section(p, layer.sublayers[i]); });
                    }
                });
            }
            p.field("copper finish", stackup.copper_finish);
            p.field("dielectric constraints", stackup.dielectric_constraints);
            if (stackup.edge_connector) {
                static constexpr std::array<std::string_view, 3> connectors = {"no", "yes", "bevelled"};
                p.line("edge connector: " + name_of(connectors, *stackup.edge_connector));
            }
            p.field("castellated pads", stackup.castellated_pads);
            p.field("edge plating", stackup.edge_plating);
            show_verbatim(p, stackup.extra);
        });
        p.field("pad to mask clearance", s.pad_to_mask_clearance, "mm");
        p.field("solder mask min width", s.solder_mask_min_width, "mm");
        p.field("pad to paste clearance", s.pad_to_paste_clearance, "mm");
        p.field("pad to paste clearance ratio", s.pad_to_paste_clearance_ratio);
        p.field("allow soldermask bridges in footprints", s.allow_soldermask_bridges_in_footprints);
        const auto protection = [&](std::string_view what, const std::optional<kicad::board::ViaProtection>& v) {
            if (v) {
                p.line(std::format("{}: front {}, back {}", what, v->front ? fmt(*v->front) : "-", v->back ? fmt(*v->back) : "-"));
            }
        };
        protection("tenting", s.tenting);
        protection("covering", s.covering);
        protection("plugging", s.plugging);
        p.field("capping", s.capping);
        p.field("filling", s.filling);
        p.field("aux axis origin", s.aux_axis_origin);
        p.field("grid origin", s.grid_origin);
        show_verbatim(p, s.extra);
    }

    void show_stroke(Printer& p, const std::optional<kicad::Stroke>& s) {
        if (!s) {
            return;
        }
        static constexpr std::array<std::string_view, 6> types = {"solid", "dash", "dot", "dash_dot", "dash_dot_dot", "default"};
        std::string text = "stroke:";
        if (s->width) {
            text += " width " + fmt(*s->width) + " mm";
        }
        if (s->type) {
            text += " " + name_of(types, *s->type);
        }
        if (s->color) {
            text += " " + fmt(*s->color);
        }
        p.line(text);
        show_verbatim(p, s->extra);
    }

    void show_effects(Printer& p, const kicad::Effects& e) {
        std::string text = "font:";
        if (e.font.height || e.font.width) {
            text += std::format(" {} x {} mm", e.font.height ? fmt(*e.font.height) : "-", e.font.width ? fmt(*e.font.width) : "-");
        }
        if (e.font.face) {
            text += " face " + fmt(*e.font.face);
        }
        if (e.font.thickness) {
            text += " thickness " + fmt(*e.font.thickness) + " mm";
        }
        if (e.font.bold.value_or(false)) {
            text += " bold";
        }
        if (e.font.italic.value_or(false)) {
            text += " italic";
        }
        p.line(text);
        if (e.justify) {
            static constexpr std::array<std::string_view, 3> h = {"center", "left", "right"};
            static constexpr std::array<std::string_view, 3> v = {"center", "top", "bottom"};
            p.line(std::format("justify: {} {}{}", name_of(h, e.justify->horizontal), name_of(v, e.justify->vertical), e.justify->mirror ? " mirrored" : ""));
        }
        show_verbatim(p, e.font.extra);
        show_verbatim(p, e.extra);
    }

    void show_text_attributes(Printer& p, const kicad::board::TextAttributes& t) {
        p.field("at", t.at);
        p.field("layer", t.layer);
        p.field("hide", t.hide);
        p.field("locked", t.locked);
        p.field("unlocked", t.unlocked);
        p.field("uuid", t.uuid);
        if (t.effects) {
            show_effects(p, *t.effects);
        }
    }

    void show_line_ending(Printer& p, std::string_view label, const std::optional<kicad::LineEnding>& e) {
        static constexpr std::array<std::string_view, 5> endings = {"arrow", "circle", "square", "arrow_open", "none"};
        if (e) {
            p.line(std::format("{}: {}{}{}", label, name_of(endings, e->style), e->length ? std::format(" length {} mm", fmt(*e->length)) : "",
                               e->width ? std::format(" width {} mm", fmt(*e->width)) : ""));
        }
    }

    void show_graphic(Printer& p, const kicad::board::Graphic& g, std::string_view prefix) {
        static constexpr std::array<std::string_view, 8> kinds = {"line", "rect", "circle", "arc", "poly", "curve", "ellipse", "ellipse_arc"};
        p.section(std::format("{}{}", prefix, name_of(kinds, g.shape)), [&] {
            p.field("start", g.start);
            p.field("mid", g.mid);
            p.field("end", g.end);
            p.field("center", g.center);
            p.field("radius", g.radius, "mm");
            if (g.pts) {
                p.line("pts: " + fmt(*g.pts));
            }
            p.field("major_radius", g.major_radius, "mm");
            p.field("minor_radius", g.minor_radius, "mm");
            p.field("rotation_angle", g.rotation_angle, "°");
            p.field("start_angle", g.start_angle, "°");
            p.field("end_angle", g.end_angle, "°");
            p.field("layer", g.layer);
            p.field("net", g.net);
            show_stroke(p, g.stroke);
            if (g.fill) {
                static constexpr std::array<std::string_view, 5> fills = {"solid", "none", "hatch", "reverse hatch", "cross hatch"};
                p.line("fill: " + (g.fill->type ? name_of(fills, *g.fill->type) : std::string("(unspecified)")));
                show_verbatim(p, g.fill->extra);
            }
            show_line_ending(p, "start_shape", g.start_shape);
            show_line_ending(p, "end_shape", g.end_shape);
            p.field("locked", g.locked);
            p.field("uuid", g.uuid);
            show_verbatim(p, g.extra);
        });
    }

    void show_primitives(Printer& p, const std::vector<kicad::board::PadPrimitive>& items) {
        p.section("Primitives", [&] {
            for (const auto& item : items) {
                if (const auto* g = std::get_if<kicad::board::Graphic>(&item)) {
                    show_graphic(p, *g, "gr_");
                } else {
                    show_kept(p, item);
                }
            }
        });
    }

    void show_embedded_files(Printer& p, const std::vector<kicad::EmbeddedFileEntry>& files);

    void show_board_text(Printer& p, const kicad::board::Text& t) {
        p.section("Text " + fmt(t.text), [&] {
            p.field("at", t.at);
            p.field("layer", t.layer);
            if (t.knockout) {
                p.line("knockout");
            }
            p.field("locked", t.locked);
            p.field("uuid", t.uuid);
            if (t.effects) {
                show_effects(p, *t.effects);
            }
            show_verbatim(p, t.extra);
        });
    }

    template <class T>
    void show_box_geometry(Printer& p, const T& b) {
        p.field("start", b.start);
        p.field("end", b.end);
        if (b.pts) {
            p.line("pts: " + fmt(*b.pts));
        }
        p.field("angle", b.angle, "°");
        p.field("margins", b.margins, "mm");
    }

    void show_pcb_text_box(Printer& p, const kicad::board::TextBox& b) {
        p.section("Text box " + fmt(b.text), [&] {
            show_box_geometry(p, b);
            p.field("layer", b.layer);
            if (b.knockout) {
                p.line("knockout");
            }
            p.field("locked", b.locked);
            p.field("uuid", b.uuid);
            if (b.effects) {
                show_effects(p, *b.effects);
            }
            p.field("border", b.border);
            show_stroke(p, b.stroke);
            show_verbatim(p, b.extra);
        });
    }

    void show_pcb_table(Printer& p, const kicad::board::Table& t) {
        p.section(std::format("Table ({} cells)", t.cells.size()), [&] {
            p.field("column_count", t.column_count);
            p.field("layer", t.layer);
            p.field("locked", t.locked);
            if (t.column_widths) {
                p.line("column widths: " + fmt(*t.column_widths));
            }
            if (t.row_heights) {
                p.line("row heights: " + fmt(*t.row_heights));
            }
            for (const auto& cell : t.cells) {
                p.section("Cell " + fmt(cell.text), [&] {
                    show_box_geometry(p, cell);
                    if (cell.span) {
                        p.line(std::format("span: {} x {}", cell.span->columns, cell.span->rows));
                    }
                    p.field("layer", cell.layer);
                    p.field("knockout", cell.knockout);
                    show_verbatim(p, cell.extra);
                });
            }
            p.field("uuid", t.uuid);
            show_verbatim(p, t.extra);
        });
    }

    void show_pcb_image(Printer& p, const kicad::board::Image& img) {
        std::size_t chars = 0;
        for (const auto& chunk : img.data.value_or(kicad::StringList{})) {
            chars += chunk.size();
        }
        p.section(std::format("Image ({} base64 characters)", chars), [&] {
            p.field("at", img.at);
            p.field("layer", img.layer);
            p.field("scale", img.scale);
            p.field("locked", img.locked);
            p.field("uuid", img.uuid);
            show_custom(p, img.custom_properties);
            show_verbatim(p, img.extra);
        });
    }

    void show_dimension(Printer& p, const kicad::board::Dimension& d) {
        static constexpr std::array<std::string_view, 5> types = {"aligned", "orthogonal", "leader", "center", "radial"};
        p.section(std::format("Dimension ({})", name_of(types, d.type)), [&] {
            p.field("layer", d.layer);
            if (d.pts) {
                p.line("pts: " + fmt(*d.pts));
            }
            p.field("height", d.height, "mm");
            p.field("orientation", d.orientation);
            p.field("leader_length", d.leader_length, "mm");
            if (d.text) {
                show_board_text(p, *d.text);
            }
            if (d.format) {
                p.section("Format", [&] {
                    p.field("prefix", d.format->prefix);
                    p.field("suffix", d.format->suffix);
                    p.field("units", d.format->units);
                    p.field("units_format", d.format->units_format);
                    p.field("precision", d.format->precision);
                    p.field("override_value", d.format->override_value);
                    p.field("suppress_zeroes", d.format->suppress_zeroes);
                    show_verbatim(p, d.format->extra);
                });
            }
            if (d.style) {
                p.section("Style", [&] {
                    p.field("thickness", d.style->thickness, "mm");
                    p.field("arrow_length", d.style->arrow_length, "mm");
                    p.field("text_position_mode", d.style->text_position_mode);
                    if (d.style->arrow_direction) {
                        p.line(std::string("arrow direction: ") + (*d.style->arrow_direction == kicad::board::ArrowDirection::Inward ? "inward" : "outward"));
                    }
                    p.field("extension_height", d.style->extension_height, "mm");
                    p.field("text_frame", d.style->text_frame);
                    p.field("extension_offset", d.style->extension_offset, "mm");
                    p.field("keep_text_aligned", d.style->keep_text_aligned);
                    show_verbatim(p, d.style->extra);
                });
            }
            p.field("locked", d.locked);
            p.field("uuid", d.uuid);
            show_verbatim(p, d.extra);
        });
    }

    void show_target(Printer& p, const kicad::board::Target& t) {
        p.section(std::format("Target ({})", t.shape == kicad::board::TargetShape::Plus ? "plus" : "x"), [&] {
            p.field("at", t.at);
            p.field("size", t.size, "mm");
            p.field("width", t.width, "mm");
            p.field("layer", t.layer);
            p.field("locked", t.locked);
            p.field("uuid", t.uuid);
            show_verbatim(p, t.extra);
        });
    }

    void show_generated(Printer& p, const kicad::board::Generated& g) {
        p.section("Generated " + fmt(g.type), [&] {
            p.field("name", g.name);
            p.field("layer", g.layer);
            p.field("locked", g.locked);
            p.line(std::format("members: {}", g.members.size()));
            p.field("uuid", g.uuid);
            show_verbatim(p, g.extra);
        });
    }

    void show_extruded_body(Printer& p, const kicad::board::ExtrudedBody& b) {
        static constexpr std::array<std::string_view, 4> materials = {"plastic", "matte", "metal", "copper"};
        p.section("Extruded 3D body", [&] {
            p.field("hide", b.hide);
            p.field("overall_height", b.overall_height, "mm");
            p.field("body_pcb_gap", b.body_pcb_gap, "mm");
            p.field("layer", b.layer);
            if (b.material) {
                p.line("material: " + name_of(materials, *b.material));
            }
            if (b.color) {
                p.line("color: " + (b.color->rgba ? fmt(*b.color->rgba) : std::string("unspecified")));
            }
            p.field("offset", b.offset, "mm");
            p.field("scale", b.scale);
            p.field("rotate", b.rotate, "°");
            p.field("uuid", b.uuid);
            show_verbatim(p, b.extra);
        });
    }

    void show_pad(Printer& p, const kicad::board::Pad& pad) {
        static constexpr std::array<std::string_view, 4> types = {"thru_hole", "smd", "connect", "np_thru_hole"};
        static constexpr std::array<std::string_view, 6> shapes = {"circle", "rect", "oval", "trapezoid", "roundrect", "custom"};
        p.section(std::format("Pad {} ({} {})", fmt(pad.number), name_of(types, pad.type), name_of(shapes, pad.shape)), [&] {
            p.field("at", pad.at);
            if (pad.size) {
                p.line(std::format("size: {} x {} mm", fmt(pad.size->width), fmt(pad.size->height)));
            }
            if (pad.drill) {
                if (pad.drill->oval) {
                    p.line(std::format("drill: oval {} x {} mm", fmt(pad.drill->width.value_or(0)), fmt(pad.drill->height.value_or(0))));
                } else if (pad.drill->diameter) {
                    p.line(std::format("drill: {} mm", fmt(*pad.drill->diameter)));
                }
                p.field("drill offset", pad.drill->offset);
                show_verbatim(p, pad.drill->extra);
            }
            p.field("layers", pad.layers);
            p.field("net", pad.net);
            p.field("pinfunction", pad.pinfunction);
            p.field("pintype", pad.pintype);
            p.field("roundrect_rratio", pad.roundrect_rratio);
            p.field("chamfer_ratio", pad.chamfer_ratio);
            p.field("chamfer", pad.chamfer);
            p.field("rect_delta", pad.rect_delta);
            p.field("die_length", pad.die_length, "mm");
            p.field("die_delay", pad.die_delay);
            p.field("die_delay (legacy length, not writable)", pad.legacy_die_delay_length, "mm");
            p.field("clearance", pad.clearance, "mm");
            p.field("solder_mask_margin", pad.solder_mask_margin, "mm");
            p.field("solder_paste_margin", pad.solder_paste_margin, "mm");
            p.field("solder_paste_margin_ratio", pad.solder_paste_margin_ratio);
            p.field("zone_connect", pad.zone_connect);
            p.field("zone_layer_connections", pad.zone_layer_connections);
            p.field("thermal_bridge_width", pad.thermal_bridge_width, "mm");
            p.field("thermal_bridge_angle", pad.thermal_bridge_angle, "°");
            p.field("thermal_gap", pad.thermal_gap, "mm");
            p.field("remove_unused_layers", pad.remove_unused_layers);
            p.field("keep_end_layers", pad.keep_end_layers);
            const auto span = [&](std::string_view name, const std::optional<kicad::board::LayerSpanDrill>& d) {
                if (d) {
                    p.line(std::format("{}: {}{}", name, d->size ? fmt(*d->size) + " mm" : "-",
                                       d->start_layer ? std::format(" {} -> {}", fmt(*d->start_layer), fmt(d->end_layer.value_or(""))) : ""));
                    show_verbatim(p, d->extra);
                }
            };
            span("backdrill", pad.backdrill);
            span("tertiary_drill", pad.tertiary_drill);
            const auto machining = [&](std::string_view name, const std::optional<kicad::board::PostMachining>& m) {
                if (m) {
                    static constexpr std::array<std::string_view, 2> kinds = {"counterbore", "countersink"};
                    p.section(std::format("{}: {}", name, name_of(kinds, m->kind)), [&] {
                        p.field("size", m->size, "mm");
                        p.field("depth", m->depth, "mm");
                        p.field("angle", m->angle, "°");
                        show_verbatim(p, m->extra);
                    });
                }
            };
            machining("front_post_machining", pad.front_post_machining);
            machining("back_post_machining", pad.back_post_machining);
            p.field("locked", pad.locked);
            p.field("uuid", pad.uuid);
            if (pad.property) {
                static constexpr std::array<std::string_view, 8> properties = {"BGA",      "global fiducial", "local fiducial", "test point",
                                                                               "heatsink", "castellated",     "mechanical",     "press-fit"};
                p.line("property: " + name_of(properties, *pad.property));
            }
            show_custom(p, pad.custom_properties);
            if (pad.sim_electrical_type) {
                p.line(std::string("simulation type: ") + (*pad.sim_electrical_type == kicad::board::PadSimulationType::Source ? "source" : "sink"));
            }
            if (pad.primitives) {
                show_primitives(p, *pad.primitives);
            }
            p.group("Padstack", pad.padstack, [&](const kicad::board::Padstack& stack) {
                static constexpr std::array<std::string_view, 3> modes = {"normal", "front_inner_back", "custom"};
                if (stack.mode) {
                    p.line("mode: " + name_of(modes, *stack.mode));
                }
                for (const auto& layer : stack.layers) {
                    p.section("layer " + fmt(layer.name), [&] {
                        if (layer.shape) {
                            p.line("shape: " + name_of(shapes, *layer.shape));
                        }
                        p.field("size", layer.size);
                        p.field("offset", layer.offset);
                        p.field("rect_delta", layer.rect_delta);
                        p.field("roundrect_rratio", layer.roundrect_rratio);
                        p.field("chamfer_ratio", layer.chamfer_ratio);
                        p.field("chamfer", layer.chamfer);
                        p.field("thermal_bridge_width", layer.thermal_bridge_width, "mm");
                        p.field("thermal_bridge_angle", layer.thermal_bridge_angle, "°");
                        p.field("thermal_gap", layer.thermal_gap, "mm");
                        p.field("zone_connect", layer.zone_connect);
                        p.field("clearance", layer.clearance, "mm");
                        if (layer.primitives) {
                            show_primitives(p, *layer.primitives);
                        }
                        show_verbatim(p, layer.extra);
                    });
                }
                show_verbatim(p, stack.extra);
            });
            show_verbatim(p, pad.extra);
        });
    }

    void show_zone(Printer& p, const kicad::board::Zone& z) {
        p.section(std::format("Zone {}", z.name ? fmt(*z.name) : "(unnamed)"), [&] {
            p.field("net", z.net);
            p.field("layers", z.layers);
            p.field("uuid", z.uuid);
            if (z.hatch) {
                static constexpr std::array<std::string_view, 3> styles = {"none", "edge", "full"};
                p.line(std::format("hatch: {} pitch {} mm", name_of(styles, z.hatch->style), fmt(z.hatch->pitch)));
            }
            p.field("priority", z.priority);
            if (z.connect_pads) {
                static constexpr std::array<std::string_view, 3> modes = {"yes", "no", "thru_hole_only"};
                p.line(std::format("connect_pads: {}{}", z.connect_pads->mode ? name_of(modes, *z.connect_pads->mode) : "(default)",
                                   z.connect_pads->clearance ? std::format(" clearance {} mm", fmt(*z.connect_pads->clearance)) : ""));
                show_verbatim(p, z.connect_pads->extra);
            }
            p.field("min_thickness", z.min_thickness, "mm");
            if (z.fill) {
                static constexpr std::array<std::string_view, 4> modes = {"segment", "polygon", "hatch", "thieving"};
                p.line(std::format("fill: {}{}", z.fill->filled ? fmt(*z.fill->filled) : "-", z.fill->mode ? " mode " + name_of(modes, *z.fill->mode) : ""));
                show_verbatim(p, z.fill->extra);
            }
            if (z.keepout) {
                const auto rule = [](const std::optional<kicad::board::KeepoutRule>& r) {
                    return r ? (*r == kicad::board::KeepoutRule::Allowed ? "allowed" : "not allowed") : "-";
                };
                p.line(std::format("keepout: tracks {}, vias {}, pads {}, copperpour {}, footprints {}", rule(z.keepout->tracks), rule(z.keepout->vias),
                                   rule(z.keepout->pads), rule(z.keepout->copperpour), rule(z.keepout->footprints)));
                show_verbatim(p, z.keepout->extra);
            }
            p.field("locked", z.locked);
            for (const auto& poly : z.polygons) {
                p.line(std::format("outline ({} points): {}", poly.pts.size(), fmt(poly.pts)));
            }
            for (const auto& poly : z.filled_polygons) {
                p.line(std::format("cached fill{} ({} points)", poly.layer ? " on " + fmt(*poly.layer) : "", poly.pts.size()));
            }
            show_verbatim(p, z.extra);
        });
    }

    void show_point(Printer& p, const kicad::board::ReferencePoint& pt) {
        p.section(std::format("Point at {}", fmt(pt.at)), [&] {
            p.field("size", pt.size, "mm");
            p.field("layer", pt.layer);
            p.field("uuid", pt.uuid);
            show_custom(p, pt.custom_properties);
            show_verbatim(p, pt.extra);
        });
    }

    void show_group(Printer& p, const kicad::Group& g) {
        p.section(std::format("Group {}", fmt(g.name)), [&] {
            p.field("uuid", g.uuid);
            p.field("locked", g.locked);
            p.field("lib_id", g.lib_id);
            p.line("members: " + fmt(g.members));
            show_verbatim(p, g.extra);
        });
    }

    template <class Track>
    void show_track_tail(Printer& p, const Track& t) {
        p.field("width", t.width, "mm");
        p.field("layer", t.layer);
        p.field("net", t.net);
        p.field("locked", t.locked);
        p.field("uuid", t.uuid);
        show_verbatim(p, t.extra);
    }

    /// A footprint definition, with its placement when it is on a board.
    void show_footprint(Printer& p, const kicad::Footprint& f, const kicad::board::FootprintInstance* placed = nullptr) {
        p.section(std::format("Footprint {}", fmt(f.lib_id())), [&] {
            p.field("version", f.version());
            p.field("generator", f.generator());
            if (placed != nullptr) {
                p.field("layer", placed->layer);
                p.field("uuid", placed->uuid);
                if (placed->transform) {
                    p.line(std::format("transform: translate {} rotate {}° scale {}", fmt(placed->transform->translate), fmt(placed->transform->rotate),
                                       fmt(placed->transform->scale)));
                }
                if (placed->unresolved_frame) {
                    p.line(std::format("text boxes kept in the legacy frame of: translate {} rotate {}°", fmt(placed->unresolved_frame->translate),
                                       fmt(placed->unresolved_frame->rotate)));
                }
                p.field("locked", placed->locked);
                p.field("placed", placed->placed);
            }
            p.field("descr", f.descr());
            p.field("tags", f.tags());
            if (placed != nullptr) {
                p.field("path", placed->path);
                p.field("sheetname", placed->sheetname);
                p.field("sheetfile", placed->sheetfile);
            }
            if (f.attributes()) {
                p.line("attr: " + (f.attributes()->empty() ? std::string("(none)") : [&] {
                           std::string out;
                           for (const auto& a : *f.attributes()) {
                               out += (out.empty() ? "" : " ") + a;
                           }
                           return out;
                       }()));
            }
            p.field("private_layers", f.private_layers());
            p.field("height", f.height(), "mm");
            p.field("net_tie_pad_groups", f.net_tie_pad_groups());
            p.field("duplicate_pad_numbers_are_jumpers", f.duplicate_pad_numbers_are_jumpers());
            if (f.jumper_pad_groups()) {
                for (const auto& g : *f.jumper_pad_groups()) {
                    p.line("jumper pad group: " + fmt(g));
                }
            }
            p.field("solder_mask_margin", f.solder_mask_margin(), "mm");
            p.field("solder_paste_margin", f.solder_paste_margin(), "mm");
            p.field("solder_paste_margin_ratio", f.solder_paste_margin_ratio());
            p.field("clearance", f.clearance(), "mm");
            p.field("zone_connect", f.zone_connect());
            p.field("component_classes", f.component_classes());
            p.field("embedded_fonts", f.embedded_fonts());
            if (f.embedded_files()) {
                show_embedded_files(p, *f.embedded_files());
            }
            p.field("stackup layers", f.stackup());
            if (f.units()) {
                for (const auto& u : *f.units()) {
                    p.section(std::format("Unit {}", fmt(u.name)), [&] {
                        p.line("pins: " + fmt(u.pins));
                        show_verbatim(p, u.extra);
                    });
                }
            }
            show_custom(p, f.custom_properties());
            for (const auto& item : f.items()) {
                std::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, kicad::board::FootprintProperty>) {
                            p.section(std::format("Property {} = {}", fmt(v.name), fmt(v.value)), [&] {
                                show_text_attributes(p, v.attributes);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::board::FootprintText>) {
                            static constexpr std::array<std::string_view, 3> roles = {"reference", "value", "user"};
                            p.section(std::format("Text ({}) {}", name_of(roles, v.role), fmt(v.text)), [&] {
                                show_text_attributes(p, v.attributes);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::board::Graphic>) {
                            show_graphic(p, v, "fp_");
                        } else if constexpr (std::is_same_v<T, kicad::board::Pad>) {
                            show_pad(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Zone>) {
                            show_zone(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::Group>) {
                            show_group(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Model3D>) {
                            p.section(std::format("3D model {}", fmt(v.path)), [&] {
                                p.field("hide", v.hide);
                                p.field("opacity", v.opacity);
                                p.field("offset", v.offset, "mm");
                                p.field("scale", v.scale);
                                p.field("rotate", v.rotate, "°");
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::board::ReferencePoint>) {
                            show_point(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::TextBox>) {
                            show_pcb_text_box(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Table>) {
                            show_pcb_table(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Image>) {
                            show_pcb_image(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Dimension>) {
                            show_dimension(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::ExtrudedBody>) {
                            show_extruded_body(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::FootprintVariant>) {
                            p.section(std::format("Variant {}", fmt(v.name)), [&] {
                                p.field("dnp", v.dnp);
                                p.field("exclude_from_bom", v.exclude_from_bom);
                                p.field("exclude_from_pos_files", v.exclude_from_pos_files);
                                for (const auto& field : v.fields) {
                                    p.line(std::format("field {} = {}", fmt(field.name), fmt(field.value)));
                                    show_verbatim(p, field.extra);
                                }
                                show_verbatim(p, v.extra);
                            });
                        } else {
                            p.line("[kept verbatim] " + fmt(v));
                        }
                    },
                    item);
            }
        });
    }

    void show_footprint_file(Printer& p, const std::filesystem::path& file, const kicad::Footprint& f) {
        for (const auto& c : f.leading_comments()) {
            p.line("#" + c.text);
        }
        const std::int64_t version = f.version().value_or(kicad::board::footprint_versions::unversioned);
        p.line(std::format(
            "Footprint file {}: format version {}{}", file.filename().string(), f.version() ? std::to_string(version) : "none (unversioned legacy)",
            version != kicad::board::footprint_versions::current ? std::format(" (converted; written as {})", kicad::board::footprint_versions::current) : ""));
        show_footprint(p, f);
        for (const auto& c : f.trailing_comments()) {
            p.line("#" + c.text);
        }
    }

    void show_footprint_library(Printer& p, const std::filesystem::path& directory, const kicad::FootprintLibrary& lib) {
        p.section(std::format("Footprint library {}: {} item(s)", directory.string(), lib.items().size()), [&] {
            for (const auto& item : lib.items()) {
                p.section(std::format("Item {}", fmt(item.name)), [&] { show_footprint_file(p, item.path, item.file); });
            }
            for (const auto& failure : lib.failures()) {
                p.line(std::format("Item {} could not be read: {}: {}", fmt(failure.name), kicad::to_string(failure.error.code), failure.error.message));
            }
        });
    }

    void show_board(Printer& p, const std::filesystem::path& file, const kicad::Board& b) {
        for (const auto& c : b.leading_comments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Board {}", file.filename().string()), [&] {
            p.line(
                std::format("format version: {}{}", b.version(),
                            b.version() != kicad::board::versions::current ? std::format(" (converted; written as {})", kicad::board::versions::current) : ""));
            p.field("generator", b.generator());
            p.field("generator_version", b.generator_version());
            p.group("General", b.general(), [&](const kicad::board::GeneralSettings& g) {
                p.field("thickness", g.thickness, "mm");
                p.field("legacy_teardrops", g.legacy_teardrops);
                show_verbatim(p, g.extra);
            });
            if (b.paper()) {
                p.line(std::format("paper: {}{}{}", fmt(b.paper()->name),
                                   b.paper()->width ? std::format(" {} x {} mm", fmt(*b.paper()->width), fmt(b.paper()->height.value_or(0))) : "",
                                   b.paper()->portrait ? " portrait" : ""));
            }
            p.group("Title block", b.title_block(), [&](const kicad::TitleBlock& t) {
                p.field("title", t.title);
                p.field("date", t.date);
                p.field("rev", t.rev);
                p.field("company", t.company);
                for (const auto& [index, text] : t.comments) {
                    p.line(std::format("comment {}: {}", index, fmt(text)));
                }
                show_verbatim(p, t.extra);
            });
            if (b.layers()) {
                static constexpr std::array<std::string_view, 8> types = {"signal", "power", "mixed", "jumper", "auxiliary", "front", "back", "user"};
                p.section(std::format("Layers ({})", b.layers()->size()), [&] {
                    for (const auto& l : *b.layers()) {
                        p.line(std::format("{:>3} {:<12} {}{}{}", l.id, l.name, name_of(types, l.type), l.display_name ? " " + fmt(*l.display_name) : "",
                                           l.hidden ? " hidden" : ""));
                    }
                });
            }
            p.group("Setup", b.setup(), [&](const kicad::board::Setup& setup) { show_setup(p, setup); });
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
                        p.line(std::format("{:>4} {}", n.code, fmt(n.name)));
                    }
                });
            }
            for (const auto& item : b.items()) {
                std::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, kicad::board::FootprintInstance>) {
                            show_footprint(p, v.footprint, &v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Graphic>) {
                            show_graphic(p, v, "gr_");
                        } else if constexpr (std::is_same_v<T, kicad::board::Segment>) {
                            p.section(std::format("Track segment {} -> {}", fmt(v.start), fmt(v.end)), [&] { show_track_tail(p, v); });
                        } else if constexpr (std::is_same_v<T, kicad::board::TrackArc>) {
                            p.section(std::format("Track arc {} via {} -> {}", fmt(v.start), fmt(v.mid), fmt(v.end)), [&] { show_track_tail(p, v); });
                        } else if constexpr (std::is_same_v<T, kicad::board::Via>) {
                            static constexpr std::array<std::string_view, 4> types = {"through", "blind", "buried", "micro"};
                            p.section(std::format("Via ({}) at {}", name_of(types, v.type), fmt(v.at)), [&] {
                                p.field("size", v.size, "mm");
                                p.field("drill", v.drill, "mm");
                                if (v.layers) {
                                    p.line(std::format("layers: {} -> {}", fmt(v.layers->start), fmt(v.layers->end)));
                                }
                                p.field("net", v.net);
                                p.field("free", v.free);
                                p.field("remove_unused_layers", v.remove_unused_layers);
                                p.field("keep_end_layers", v.keep_end_layers);
                                p.field("start_end_only", v.start_end_only);
                                p.field("locked", v.locked);
                                p.field("uuid", v.uuid);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::board::Zone>) {
                            show_zone(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::Group>) {
                            show_group(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::ReferencePoint>) {
                            show_point(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Text>) {
                            show_board_text(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::TextBox>) {
                            show_pcb_text_box(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Table>) {
                            show_pcb_table(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Image>) {
                            show_pcb_image(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Dimension>) {
                            show_dimension(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Target>) {
                            show_target(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::board::Generated>) {
                            show_generated(p, v);
                        } else {
                            p.line("[kept verbatim] " + fmt(v));
                        }
                    },
                    item);
            }
        });
        if (b.embedded_fonts()) {
            p.line("embedded fonts: " + fmt(*b.embedded_fonts()));
        }
        if (b.embedded_files()) {
            show_embedded_files(p, *b.embedded_files());
        }
        for (const auto& c : b.trailing_comments()) {
            p.line("#" + c.text);
        }
    }

    // --- schematics ----------------------------------------------------------------

    void show_sch_fill(Printer& p, const std::optional<kicad::schematic::Fill>& f) {
        if (!f) {
            return;
        }
        static constexpr std::array<std::string_view, 7> types = {"none", "outline", "background", "color", "hatch", "reverse hatch", "cross hatch"};
        p.line(std::format("fill: {}{}", f->type ? name_of(types, *f->type) : std::string("none (default)"), f->color ? " " + fmt(*f->color) : ""));
        show_verbatim(p, f->extra);
    }

    void show_effects_line(Printer& p, const std::optional<kicad::Effects>& e) {
        if (e) {
            show_effects(p, *e);
            p.field("hide", e->hide);
            p.field("href", e->hyperlink);
        }
    }

    void show_sch_property(Printer& p, const kicad::schematic::Property& prop) {
        p.section(std::format("Property {}{} = {}", prop.is_private ? "(private) " : "", fmt(prop.name), fmt(prop.value)), [&] {
            p.line("at: " + fmt(prop.at));
            p.field("hide", prop.hide);
            p.field("show_name", prop.show_name);
            p.field("do_not_autoplace", prop.do_not_autoplace);
            show_effects_line(p, prop.effects);
            show_custom(p, prop.custom_properties);
            show_verbatim(p, prop.extra);
        });
    }

    void show_sch_graphic(Printer& p, const kicad::schematic::Graphic& g) {
        static constexpr std::array<std::string_view, 7> kinds = {"polyline", "arc", "circle", "rectangle", "bezier", "ellipse", "ellipse_arc"};
        p.section(name_of(kinds, g.shape) + (g.is_private ? " (private)" : ""), [&] {
            if (g.pts) {
                p.line("pts: " + fmt(*g.pts));
            }
            p.field("start", g.start);
            p.field("mid", g.mid);
            p.field("end", g.end);
            p.field("center", g.center);
            p.field("radius", g.radius, "mm");
            p.field("major_radius", g.major_radius, "mm");
            p.field("minor_radius", g.minor_radius, "mm");
            p.field("rotation_angle", g.rotation_angle, "°");
            p.field("start_angle", g.start_angle, "°");
            p.field("end_angle", g.end_angle, "°");
            show_stroke(p, g.stroke);
            show_sch_fill(p, g.fill);
            show_line_ending(p, "start_shape", g.start_shape);
            show_line_ending(p, "end_shape", g.end_shape);
            p.field("locked", g.locked);
            p.field("uuid", g.uuid);
            show_custom(p, g.custom_properties);
            show_verbatim(p, g.extra);
        });
    }

    constexpr std::array<std::string_view, 9> label_shapes = {"input", "output", "bidirectional", "tri_state", "passive",
                                                              "dot",   "round",  "diamond",       "rectangle"};

    /// `tenths`: the angle is stored in tenths of a degree (symbol-library text).
    void show_sch_text(Printer& p, const kicad::schematic::Text& t, bool tenths = false) {
        static constexpr std::array<std::string_view, 5> kinds = {"Text", "Label", "Global label", "Hierarchical label", "Directive label"};
        p.section(std::format("{}{} {}", name_of(kinds, t.kind), t.is_private ? " (private)" : "", fmt(t.text)), [&] {
            if (tenths && t.at.angle) {
                p.line(std::format("at: ({}, {}) rotated {} tenths of a degree ({}°)", fmt(t.at.x), fmt(t.at.y), fmt(*t.at.angle), fmt(*t.at.angle / 10.0)));
            } else {
                p.line("at: " + fmt(t.at));
            }
            p.field("exclude_from_sim", t.exclude_from_sim);
            if (t.shape) {
                p.line("shape: " + name_of(label_shapes, *t.shape));
            }
            p.field("length", t.length, "mm");
            p.field("fields_autoplaced", t.fields_autoplaced);
            p.field("uuid", t.uuid);
            show_effects_line(p, t.effects);
            for (const auto& prop : t.properties) {
                show_sch_property(p, prop);
            }
            p.field("locked", t.locked);
            show_custom(p, t.custom_properties);
            show_verbatim(p, t.extra);
        });
    }

    template <class Box>
    void show_box(Printer& p, const Box& b) {
        p.line(std::format("at: {}, size {} x {} mm", fmt(b.at), fmt(b.size.width), fmt(b.size.height)));
        p.field("exclude_from_sim", b.exclude_from_sim);
        if (b.margins) {
            p.line(std::format("margins: {} {} {} {} mm", fmt(b.margins->left), fmt(b.margins->top), fmt(b.margins->right), fmt(b.margins->bottom)));
        }
        show_sch_fill(p, b.fill);
        show_effects_line(p, b.effects);
        p.field("uuid", b.uuid);
    }

    void show_text_box(Printer& p, const kicad::schematic::TextBox& b) {
        p.section(std::string("Text box ") + (b.is_private ? "(private) " : "") + fmt(b.text), [&] {
            show_box(p, b);
            show_stroke(p, b.stroke);
            p.field("locked", b.locked);
            show_custom(p, b.custom_properties);
            show_verbatim(p, b.extra);
        });
    }

    template <class T>
    void show_assembly_flags(Printer& p, const T& t) {
        p.field("exclude_from_sim", t.exclude_from_sim);
        p.field("in_bom", t.in_bom);
        p.field("on_board", t.on_board);
        p.field("dnp", t.dnp);
        if constexpr (requires { t.in_pos_files; }) {
            p.field("in_pos_files", t.in_pos_files);
        }
    }

    void show_assembly_flags(Printer& p, const kicad::Symbol& s) {
        p.field("exclude_from_sim", s.exclude_from_sim());
        p.field("in_bom", s.in_bom());
        p.field("on_board", s.on_board());
        p.field("in_pos_files", s.in_pos_files());
    }

    void show_lib_pin(Printer& p, const kicad::schematic::LibPin& pin) {
        static constexpr std::array<std::string_view, 12> types = {"input",    "output",    "bidirectional",  "tri_state",    "passive", "unspecified",
                                                                   "power_in", "power_out", "open_collector", "open_emitter", "free",    "no_connect"};
        static constexpr std::array<std::string_view, 9> styles = {"line",      "inverted",   "clock",           "inverted_clock", "input_low",
                                                                   "clock_low", "output_low", "edge_clock_high", "non_logic"};
        p.section(std::format("Pin {} {} ({} {})", pin.number ? fmt(pin.number->text) : "-", pin.name ? fmt(pin.name->text) : "-", name_of(types, pin.type),
                              name_of(styles, pin.style)),
                  [&] {
                      p.field("at", pin.at);
                      p.field("length", pin.length, "mm");
                      p.field("hide", pin.hide);
                      for (const auto& alt : pin.alternates) {
                          p.line(std::format("alternate {}: {} {}", fmt(alt.name), name_of(types, alt.type), name_of(styles, alt.style)));
                      }
                      show_custom(p, pin.custom_properties);
                      show_verbatim(p, pin.extra);
                  });
    }

    /// A library symbol's drawing item; its text angles are tenths of a degree
    /// (in symbol libraries and schematic caches alike).
    template <class Item>
    void show_lib_item(Printer& p, const Item& item) {
        std::visit(
            [&](const auto& v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, kicad::schematic::Graphic>) {
                    show_sch_graphic(p, v);
                } else if constexpr (std::is_same_v<T, kicad::schematic::Text>) {
                    show_sch_text(p, v, /*tenths=*/true);
                } else if constexpr (std::is_same_v<T, kicad::schematic::TextBox>) {
                    show_text_box(p, v);
                } else if constexpr (std::is_same_v<T, kicad::schematic::LibPin>) {
                    show_lib_pin(p, v);
                } else if constexpr (std::is_same_v<T, kicad::Unrecognized> || std::is_same_v<T, kicad::Comment>) {
                    p.line("[kept verbatim] " + fmt(v));
                }
            },
            item);
    }

    void show_embedded_files(Printer& p, const std::vector<kicad::EmbeddedFileEntry>& files) {
        static constexpr std::array<std::string_view, 5> types = {"datasheet", "font", "model", "worksheet", "other"};
        p.section(std::format("Embedded files ({})", files.size()), [&] {
            for (const auto& entry : files) {
                if (show_kept(p, entry)) {
                    continue;
                }
                const auto& f = std::get<kicad::EmbeddedFile>(entry);
                std::size_t chars = 0;
                for (const auto& chunk : f.data.value_or(kicad::StringList{})) {
                    chars += chunk.size();
                }
                p.section(
                    std::format("File {} ({}{})", fmt(f.name), name_of(types, f.type), f.data ? std::format(", {} base64 characters", chars) : ", no data"),
                    [&] {
                        p.field("checksum", f.checksum);
                        show_verbatim(p, f.extra);
                    });
            }
        });
    }

    void show_lib_symbol(Printer& p, const kicad::Symbol& lib) {
        p.section(std::format("Library symbol {}", fmt(lib.lib_id())), [&] {
            p.field("extends", lib.extends());
            if (lib.power()) {
                p.line(std::string("power: ") + (*lib.power() == kicad::schematic::PowerKind::Local ? "local" : "global"));
            }
            if (lib.pin_names()) {
                p.line(std::format("pin names:{}{}", lib.pin_names()->offset ? std::format(" offset {} mm", fmt(*lib.pin_names()->offset)) : "",
                                   lib.pin_names()->hide ? " hide " + fmt(*lib.pin_names()->hide) : ""));
            }
            if (lib.pin_numbers() && lib.pin_numbers()->hide) {
                p.line("pin numbers: hide " + fmt(*lib.pin_numbers()->hide));
            }
            if (lib.body_styles()) {
                p.line(std::format("body styles:{} {}", lib.body_styles()->demorgan ? " demorgan" : "", fmt(lib.body_styles()->names)));
            }
            show_assembly_flags(p, lib);
            p.field("duplicate_pin_numbers_are_jumpers", lib.duplicate_pin_numbers_are_jumpers());
            if (lib.jumper_pin_groups()) {
                for (const auto& group : *lib.jumper_pin_groups()) {
                    p.line("jumper pin group: " + fmt(group));
                }
            }
            for (const auto& item : lib.items()) {
                if (std::holds_alternative<kicad::schematic::Property>(item)) {
                    show_sch_property(p, std::get<kicad::schematic::Property>(item));
                } else if (std::holds_alternative<kicad::schematic::SymbolBody>(item)) {
                    const auto& body = std::get<kicad::schematic::SymbolBody>(item);
                    const auto unit_style = kicad::schematic::body_unit_and_style(lib, body);
                    p.section(
                        std::format("Body {}{}", fmt(body.name), unit_style ? std::format(" (unit {}, style {})", unit_style->first, unit_style->second) : ""),
                        [&] {
                            p.field("unit_name", body.unit_name);
                            for (const auto& child : body.items) {
                                show_lib_item(p, child);
                            }
                        });
                } else {
                    show_lib_item(p, item);  // outside any body, or kept verbatim
                }
            }
            if (lib.associated_footprints()) {
                p.section("Associated footprints", [&] {
                    for (const auto& f : lib.associated_footprints()->footprints) {
                        p.line(fmt(f.footprint) + (f.map ? " map " + fmt(*f.map) : std::string()));
                        show_verbatim(p, f.extra);
                    }
                    show_verbatim(p, lib.associated_footprints()->extra);
                });
            }
            if (lib.pin_maps()) {
                for (const auto& map : lib.pin_maps()->maps) {
                    p.section("Pin map " + fmt(map.name), [&] {
                        for (const auto& entry : map.entries) {
                            p.line(std::format("pin {} -> pad {}", fmt(entry.pin), fmt(entry.pad)));
                        }
                        show_verbatim(p, map.extra);
                    });
                }
                show_verbatim(p, lib.pin_maps()->extra);
            }
            p.field("embedded_fonts", lib.embedded_fonts());
            if (lib.embedded_files()) {
                show_embedded_files(p, *lib.embedded_files());
            }
        });
    }

    void show_variants(Printer& p, const std::vector<kicad::schematic::Variant>& variants) {
        for (const auto& v : variants) {
            p.section("Variant " + fmt(v.name), [&] {
                p.field("dnp", v.dnp);
                p.field("exclude_from_sim", v.exclude_from_sim);
                p.field("in_bom", v.in_bom);
                p.field("on_board", v.on_board);
                p.field("in_pos_files", v.in_pos_files);
                for (const auto& f : v.fields) {
                    p.line(std::format("field {} = {}", fmt(f.name), fmt(f.value)));
                }
                p.field("symbol_override", v.symbol_override);
                show_verbatim(p, v.extra);
            });
        }
    }

    template <class Path, class F>
    void show_instances(Printer& p, const std::optional<std::vector<kicad::schematic::InstanceProject<Path>>>& projects, F details) {
        if (!projects) {
            return;
        }
        for (const auto& project : *projects) {
            p.section("Instances for project " + fmt(project.name), [&] {
                for (const auto& entry : project.paths) {
                    p.line(std::format("{}{}", fmt(entry.path), details(entry)));
                    show_variants(p, entry.variants);
                    show_verbatim(p, entry.extra);
                }
                show_verbatim(p, project.extra);
            });
        }
    }

    void show_schematic(Printer& p, const std::filesystem::path& file, const kicad::Schematic& s) {
        for (const auto& c : s.leading_comments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Schematic {}", file.filename().string()), [&] {
            p.line(std::format(
                "format version: {}{}", s.version(),
                s.version() < kicad::schematic::versions::current ? std::format(" (converted; written as {})", kicad::schematic::versions::current) : ""));
            for (const auto& blocker : s.upgrade_blockers()) {
                p.line("[cannot be written] " + blocker.message);
            }
            p.field("generator", s.generator());
            p.field("generator_version", s.generator_version());
            p.field("uuid", s.uuid());
            p.field("embedded_fonts", s.embedded_fonts());
            if (s.paper()) {
                p.line(std::format("paper: {}{}{}", fmt(s.paper()->name),
                                   s.paper()->width ? std::format(" {} x {} mm", fmt(*s.paper()->width), fmt(s.paper()->height.value_or(0))) : "",
                                   s.paper()->portrait ? " portrait" : ""));
            }
            p.group("Title block", s.title_block(), [&](const kicad::TitleBlock& t) {
                p.field("title", t.title);
                p.field("date", t.date);
                p.field("rev", t.rev);
                p.field("company", t.company);
                for (const auto& [index, text] : t.comments) {
                    p.line(std::format("comment {}: {}", index, fmt(text)));
                }
                show_verbatim(p, t.extra);
            });
            if (s.lib_symbols()) {
                p.section(std::format("Library symbols ({})", s.lib_symbols()->size()), [&] {
                    for (const auto& entry : *s.lib_symbols()) {
                        if (std::holds_alternative<kicad::Symbol>(entry)) {
                            show_lib_symbol(p, std::get<kicad::Symbol>(entry));
                        } else {
                            show_kept(p, entry);
                        }
                    }
                });
            }
            for (const auto& item : s.items()) {
                std::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, kicad::schematic::SymbolInstance>) {
                            p.section(std::format("Symbol {} at {}", fmt(v.lib_id), fmt(v.at)), [&] {
                                p.field("lib_name", v.lib_name);
                                p.field("unit", v.unit);
                                p.field("body_style", v.body_style);
                                if (v.mirror) {
                                    p.line(std::format("mirror:{}{}", v.mirror->x ? " x" : "", v.mirror->y ? " y" : ""));
                                }
                                show_assembly_flags(p, v);
                                p.field("fields_autoplaced", v.fields_autoplaced);
                                p.field("uuid", v.uuid);
                                for (const auto& prop : v.properties) {
                                    show_sch_property(p, prop);
                                }
                                for (const auto& pin : v.pins) {
                                    p.line(std::format("pin {} uuid {}{}", fmt(pin.number), pin.uuid ? fmt(*pin.uuid) : "-",
                                                       pin.alternate ? " alternate " + fmt(*pin.alternate) : ""));
                                }
                                show_instances(p, v.instances, [](const kicad::schematic::SymbolSheetInstance& e) {
                                    return std::format("{}{}", e.reference ? " reference " + fmt(*e.reference) : "",
                                                       e.unit ? std::format(" unit {}", *e.unit) : "");
                                });
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Wire>) {
                            p.section(v.bus ? "Bus" : "Wire", [&] {
                                p.line("pts: " + fmt(v.pts));
                                show_stroke(p, v.stroke);
                                p.field("locked", v.locked);
                                p.field("uuid", v.uuid);
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Graphic>) {
                            show_sch_graphic(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Junction>) {
                            p.section("Junction at " + fmt(v.at), [&] {
                                p.field("diameter", v.diameter, "mm");
                                p.field("color", v.color);
                                p.field("uuid", v.uuid);
                                p.field("locked", v.locked);
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::NoConnect>) {
                            p.section("No-connect at " + fmt(v.at), [&] {
                                p.field("uuid", v.uuid);
                                p.field("locked", v.locked);
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::BusEntry>) {
                            p.section("Bus entry at " + fmt(v.at), [&] {
                                p.field("displacement", v.size);
                                show_stroke(p, v.stroke);
                                p.field("uuid", v.uuid);
                                p.field("locked", v.locked);
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Text>) {
                            show_sch_text(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::schematic::TextBox>) {
                            show_text_box(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Table>) {
                            p.section(std::format("Table ({} cells)", v.cells.size()), [&] {
                                p.field("column_count", v.column_count);
                                if (v.column_widths) {
                                    p.line("column widths: " + fmt(*v.column_widths) + " mm");
                                }
                                if (v.row_heights) {
                                    p.line("row heights: " + fmt(*v.row_heights) + " mm");
                                }
                                p.field("uuid", v.uuid);
                                for (const auto& cell : v.cells) {
                                    p.section("Cell " + fmt(cell.text), [&] {
                                        show_box(p, cell);
                                        if (cell.span) {
                                            p.line(std::format("span: {} x {}", cell.span->columns, cell.span->rows));
                                        }
                                        show_verbatim(p, cell.extra);
                                    });
                                }
                                p.field("locked", v.locked);
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Image>) {
                            std::size_t bytes = 0;
                            for (const auto& chunk : v.data) {
                                bytes += chunk.size();
                            }
                            p.section(std::format("Image at {} ({} base64 characters)", fmt(v.at), bytes), [&] {
                                p.field("scale", v.scale);
                                p.field("uuid", v.uuid);
                                p.field("locked", v.locked);
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::RuleArea>) {
                            p.section("Rule area", [&] {
                                show_assembly_flags(p, v);
                                p.field("locked", v.locked);
                                if (v.boundary.pts) {
                                    p.line("boundary: " + fmt(*v.boundary.pts));
                                }
                                show_custom(p, v.custom_properties);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::schematic::Sheet>) {
                            p.section(std::format("Sheet {} -> {}", v.sheet_name() ? fmt(*v.sheet_name()) : "(unnamed)",
                                                  v.sheet_file() ? fmt(*v.sheet_file()) : "(no file)"),
                                      [&] {
                                          p.line(std::format("at {} size {} x {} mm", fmt(v.at), fmt(v.size.width), fmt(v.size.height)));
                                          show_assembly_flags(p, v);
                                          p.field("fields_autoplaced", v.fields_autoplaced);
                                          show_stroke(p, v.stroke);
                                          show_sch_fill(p, v.fill);
                                          p.field("uuid", v.uuid);
                                          for (const auto& prop : v.properties) {
                                              show_sch_property(p, prop);
                                          }
                                          for (const auto& pin : v.pins) {
                                              p.line(std::format("pin {} ({}) at {}", fmt(pin.text), name_of(label_shapes, pin.shape), fmt(pin.at)));
                                          }
                                          show_instances(p, v.instances, [](const kicad::schematic::SheetInstance& e) {
                                              return e.page ? " page " + fmt(*e.page) : std::string();
                                          });
                                          show_custom(p, v.custom_properties);
                                          show_verbatim(p, v.extra);
                                      });
                        } else if constexpr (std::is_same_v<T, kicad::Group>) {
                            show_group(p, v);
                        } else if constexpr (std::is_same_v<T, kicad::schematic::BusAlias>) {
                            p.line(std::format("Bus alias {} = {}", fmt(v.name), fmt(v.members)));
                        } else if constexpr (std::is_same_v<T, kicad::schematic::NetChain>) {
                            p.line(std::format("Net chain {}{}{}{}", fmt(v.name), v.from ? std::format(" from {}.{}", v.from->reference, v.from->pin) : "",
                                               v.to ? std::format(" to {}.{}", v.to->reference, v.to->pin) : "", v.nets ? " nets " + fmt(*v.nets) : ""));
                        } else {
                            p.line("[kept verbatim] " + fmt(v));
                        }
                    },
                    item);
            }
            if (s.sheet_instances()) {
                p.section("Sheet instances", [&] {
                    for (const auto& e : *s.sheet_instances()) {
                        p.line(fmt(e.path) + (e.page ? " page " + fmt(*e.page) : std::string()));
                        show_variants(p, e.variants);
                    }
                });
            }
            if (s.symbol_instances()) {
                p.section("Legacy symbol instances", [&] {
                    for (const auto& e : *s.symbol_instances()) {
                        p.line(fmt(e.path) + (e.reference ? " " + fmt(*e.reference) : std::string()));
                    }
                });
            }
            if (s.embedded_files()) {
                show_embedded_files(p, *s.embedded_files());
            }
        });
        for (const auto& c : s.trailing_comments()) {
            p.line("#" + c.text);
        }
    }

    // --- symbol libraries ----------------------------------------------------------

    void show_symbol_library(Printer& p, const std::filesystem::path& file, const kicad::SymbolLibrary& l) {
        for (const auto& c : l.leading_comments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Symbol library {}", file.filename().string()), [&] {
            p.line(std::format("format version: {}{}", l.version(),
                               l.version() < kicad::symbol_library::versions::current
                                   ? std::format(" (converted; written as {})", kicad::symbol_library::versions::current)
                                   : ""));
            for (const auto& blocker : l.upgrade_blockers()) {
                p.line("[cannot be written] " + blocker.message);
            }
            p.field("generator", l.generator());
            p.field("generator_version", l.generator_version());
            if (l.host()) {
                p.line("host (historical): " + fmt(l.host()->name) + (l.host()->version ? " " + fmt(*l.host()->version) : ""));
            }
            for (const auto& entry : l.symbols()) {
                if (const auto* s = std::get_if<kicad::Symbol>(&entry)) {
                    show_lib_symbol(p, *s);
                } else {
                    show_kept(p, entry);
                }
            }
        });
        for (const auto& c : l.trailing_comments()) {
            p.line("#" + c.text);
        }
    }

    void show_symbol_library_directory(Printer& p, const std::filesystem::path& directory, const kicad::SymbolLibraryDirectory& lib) {
        p.section(std::format("Symbol library directory {}: {} symbol(s) in {} member(s)", directory.string(), lib.symbol_names().size(), lib.members().size()),
                  [&] {
                      for (const auto& member : lib.members()) {
                          show_symbol_library(p, directory / member.file_name, member.library);
                      }
                      for (const auto& failure : lib.failures()) {
                          p.line(std::format("Member {} could not be read: {}: {}", fmt(failure.file_name), kicad::to_string(failure.error.code),
                                             failure.error.message));
                      }
                  });
    }

    // --- custom design rules -------------------------------------------------------

    /// A value expression, its value when it differs from the text, and a note
    /// when the constraint type does not use the clause.
    std::string fmt_drc_value(const std::string& text, bool intended) {
        std::string out = text;
        if (const auto info = kicad::custom_rules::analyze_value(text); info && info->value && info->dimension) {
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

    void show_constraint(Printer& p, const kicad::custom_rules::Constraint& c) {
        for (const auto& comment : c.leading_comments) {
            p.line("#" + comment.text);
        }
        using T = kicad::custom_rules::ConstraintType;
        const std::string type(kicad::custom_rules::to_string(c.type));
        std::string text;
        if (kicad::custom_rules::is_numeric(c.type)) {
            const auto intended = kicad::custom_rules::intended_value_clauses(c.type);
            const std::array<std::tuple<const char*, const std::optional<std::string>*, bool>, 3> values = {
                {{"min", &c.min, intended.min}, {"opt", &c.opt, intended.opt}, {"max", &c.max, intended.max}}};
            for (const auto& [name, value, used] : values) {
                if (*value) {
                    text += std::string(text.empty() ? "" : ", ") + name + " " + fmt_drc_value(**value, used);
                }
            }
            if (c.within_diff_pairs) {
                text += std::string(text.empty() ? "" : ", ") + "within each differential pair";
            }
        } else if (c.type == T::MinResolvedSpokes && c.resolved_spokes) {
            text = std::to_string(*c.resolved_spokes) + " spoke(s)";
        } else if (c.type == T::ZoneConnection && c.zone_connection) {
            text = std::string(kicad::custom_rules::to_string(*c.zone_connection));
        } else if (c.type == T::Disallow) {
            for (const auto kind : c.disallow) {
                text += std::string(text.empty() ? "" : ", ") + std::string(kicad::custom_rules::to_string(kind));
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
        show_verbatim(p, c.extra);
    }

    void show_custom_rules(Printer& p, const std::filesystem::path& file, const kicad::CustomRules& rules) {
        for (const auto& c : rules.leading_comments()) {
            p.line("#" + c.text);
        }
        p.section(std::format("Design rules {}", file.filename().string()), [&] {
            p.line(std::format("format version: {}", rules.version()));
            for (const auto& item : rules.items()) {
                if (show_kept(p, item)) {
                    continue;
                }
                if (const auto* unexpanded = std::get_if<kicad::custom_rules::UnexpandedRule>(&item)) {
                    std::string names;
                    for (const auto& v : unexpanded->variables) {
                        names += (names.empty() ? "${" : ", ${") + v + "}";
                    }
                    p.section("Rule using text variables " + names + " (not validated)", [&] { p.line("[kept verbatim] " + fmt(unexpanded->rule)); });
                    continue;
                }
                const auto& rule = std::get<kicad::custom_rules::Rule>(item);
                p.section("Rule " + fmt(rule.name), [&] {
                    if (rule.condition) {
                        const auto info = kicad::custom_rules::check_expression(*rule.condition);
                        p.line("condition: " + *rule.condition + (info && (info->refers_to_b || info->refers_to_ab) ? " (tests pairs of items)" : ""));
                    } else {
                        p.line("condition: (unconditional)");
                    }
                    if (rule.layer) {
                        switch (rule.layer->kind) {
                            case kicad::custom_rules::LayerKind::Outer:
                                p.line("layer: outer copper layers");
                                break;
                            case kicad::custom_rules::LayerKind::Inner:
                                p.line("layer: inner copper layers");
                                break;
                            case kicad::custom_rules::LayerKind::Named:
                                p.line("layer: " + fmt(rule.layer->name));
                                break;
                        }
                    }
                    p.line(std::format("severity: {}{}", kicad::custom_rules::to_string(rule.severity.value_or(kicad::custom_rules::Severity::Error)),
                                       rule.severity ? "" : " (default)"));
                    for (const auto& c : rule.constraints) {
                        show_constraint(p, c);
                    }
                    show_verbatim(p, rule.extra);
                });
            }
            // Findings KiCad accepts but a strict semantic validator may report.
            if (const auto notes = kicad::diagnose_custom_rules(rules); !notes.empty()) {
                p.section("Notes (accepted by KiCad)", [&] {
                    for (const auto& note : notes) {
                        p.line(note.message);
                    }
                });
            }
        });
    }

    void show_library_table(Printer& p, const std::filesystem::path& file, const kicad::LibraryTable& table) {
        const bool footprints = table.kind() == kicad::library_table::Kind::Footprint;
        p.section(std::format("{} library table {}", footprints ? "Footprint" : "Symbol", file.filename().string()), [&] {
            p.line(table.version() ? std::format("version: {}", *table.version()) : "version: (none)");
            p.line(std::format("{} row(s)", table.rows().size()));
            for (const auto& row : table.rows()) {
                p.section(row.name ? "Library " + fmt(*row.name) : "Library (no name)", [&] {
                    if (row.type) {
                        std::string note;
                        switch (kicad::library_table::backend(table.kind(), *row.type)) {
                            case kicad::library_table::Backend::KiCad:
                                note = " (native)";
                                break;
                            case kicad::library_table::Backend::Table:
                                note = " (nested table)";
                                break;
                            case kicad::library_table::Backend::Other:
                                note = " (not implemented here)";
                                break;
                        }
                        p.line("type: " + fmt(*row.type) + note);
                    }
                    p.field("uri", row.uri);
                    if (!row.options.empty()) {
                        p.section("options " + fmt(row.options), [&] {
                            for (const auto& [name, value] : kicad::library_table::parse_options(row.options)) {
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

    std::string_view worksheet_root_name(kicad::worksheet::Root root) {
        switch (root) {
            case kicad::worksheet::Root::KicadWks:
                return "kicad_wks";
            case kicad::worksheet::Root::DrawingSheet:
                return "drawing_sheet (legacy)";
            case kicad::worksheet::Root::PageLayout:
                return "page_layout (legacy, unversioned)";
        }
        return "";
    }

    void show_worksheet_common(Printer& p, const kicad::worksheet::ItemBase& item) {
        if (!item.name.empty()) {
            p.line("name: " + fmt(item.name));
        }
        p.field("comment", item.comment);
        if (item.pages) {
            p.line(item.pages == kicad::worksheet::Pages::FirstOnly ? "pages: first only" : "pages: all but the first");
        }
        if (item.repeat || item.increment_x || item.increment_y) {
            p.line(std::format("repeat: {} time(s), step ({}, {}) mm", item.repeat.value_or(1), fmt(item.increment_x.value_or(0.0)),
                               fmt(item.increment_y.value_or(0.0))));
        }
    }

    void show_worksheet(Printer& p, const std::filesystem::path& file, const kicad::Worksheet& w) {
        p.section(std::format("Worksheet {}", file.filename().string()), [&] {
            p.line(std::format("root: {}", worksheet_root_name(w.root())));
            p.line(std::format("format version: {}", w.version()));
            p.field("generator", w.generator());
            p.field("generator version", w.generator_version());
            p.section("Setup", [&] {
                const auto& s = w.setup();
                p.line(std::format("text size: {} x {} mm", fmt(s.text_size.width), fmt(s.text_size.height)));
                p.line(std::format("line width: {} mm, text line width: {} mm", fmt(s.line_width), fmt(s.text_line_width)));
                p.line(std::format("margins: left {}, right {}, top {}, bottom {} mm", fmt(s.left_margin), fmt(s.right_margin), fmt(s.top_margin),
                                   fmt(s.bottom_margin)));
                show_verbatim(p, s.extra);
            });
            for (const auto& item : w.items()) {
                std::visit(
                    [&](const auto& v) {
                        using T = std::decay_t<decltype(v)>;
                        if constexpr (std::is_same_v<T, kicad::Unrecognized>) {
                            p.line("[kept verbatim] " + fmt(v));
                        } else if constexpr (std::is_same_v<T, kicad::worksheet::Line> || std::is_same_v<T, kicad::worksheet::Rect>) {
                            constexpr bool line = std::is_same_v<T, kicad::worksheet::Line>;
                            p.section(line ? "Line" : "Rectangle", [&] {
                                show_worksheet_common(p, v);
                                p.field("start", v.start);
                                p.field("end", v.end);
                                p.field("line width", v.line_width, "mm");
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::worksheet::Text>) {
                            p.section("Text " + fmt(v.text), [&] {
                                show_worksheet_common(p, v);
                                p.field("position", v.pos);
                                p.field("font face", v.font.face);
                                if (v.font.size) {
                                    p.line(std::format("font size: {} x {} mm", fmt(v.font.size->width), fmt(v.font.size->height)));
                                }
                                p.field("font line width", v.font.line_width, "mm");
                                if (v.font.bold || v.font.italic) {
                                    p.line(v.font.bold && v.font.italic ? "bold italic" : v.font.bold ? "bold" : "italic");
                                }
                                p.field("colour", v.font.color);
                                show_verbatim(p, v.font.extra);
                                static constexpr std::array<std::string_view, 3> horizontal = {"center", "left", "right"};
                                static constexpr std::array<std::string_view, 3> vertical = {"center", "top", "bottom"};
                                p.line(std::format("justify: {} {}", horizontal.at(static_cast<std::size_t>(v.horizontal)),
                                                   vertical.at(static_cast<std::size_t>(v.vertical))));
                                p.field("rotation", v.rotation, "°");
                                p.field("max length", v.max_length, "mm");
                                p.field("max height", v.max_height, "mm");
                                p.field("label increment", v.increment_label);
                                show_verbatim(p, v.extra);
                            });
                        } else if constexpr (std::is_same_v<T, kicad::worksheet::Polygon>) {
                            p.section(std::format("Polygon with {} contour(s)", v.contours.size()), [&] {
                                show_worksheet_common(p, v);
                                p.field("position", v.pos);
                                p.field("rotation", v.rotation, "°");
                                p.field("outline width", v.line_width, "mm");
                                for (const auto& contour : v.contours) {
                                    p.line("contour: " + fmt(contour));
                                }
                                show_verbatim(p, v.extra);
                            });
                        } else {
                            p.section(std::format("Bitmap ({} bytes)", v.data.size()), [&] {
                                show_worksheet_common(p, v);
                                p.field("position", v.pos);
                                p.field("scale", v.scale);
                                show_verbatim(p, v.extra);
                            });
                        }
                    },
                    item);
            }
        });
    }

    void show_jobset(Printer& p, const std::filesystem::path& file, const kicad::Jobset& j) {
        p.section(std::format("Jobset {}", file.filename().string()), [&] {
            p.line(std::format("schema version: {}", j.version()));
            p.unknown(j.meta_extra());
            p.line(std::format("{} job(s), {} output(s)", j.jobs().size(), j.outputs().size()));
            for (const auto& entry : j.jobs()) {
                if (const auto* kept = std::get_if<kicad::jobset::KeptRecord>(&entry)) {
                    p.line("[kept verbatim] job " + fmt(kept->record));
                    continue;
                }
                const auto& job = std::get<kicad::jobset::Job>(entry);
                std::string note;
                if (!job.is_registered()) {
                    note = " (unavailable: type not registered)";
                } else if (kicad::jobset::is_deprecated_job_type(job.type)) {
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
                if (const auto* kept = std::get_if<kicad::jobset::KeptRecord>(&entry)) {
                    p.line("[kept verbatim] output " + fmt(kept->record));
                    continue;
                }
                const auto& output = std::get<kicad::jobset::Output>(entry);
                const std::string path = output.output_path ? fmt(*output.output_path) : "(no output path)";
                p.section(std::format("Output {} {}", kicad::jobset::to_string(output.type), path), [&] {
                    p.line("id: " + output.id.str() + (output.id_allocated ? " (allocated: the record had none)" : ""));
                    if (!output.description.empty()) {
                        p.line("description: " + fmt(output.description));
                    }
                    if (output.type == kicad::jobset::OutputType::Archive) {
                        p.line("format: " + output.archive_format() + (output.format ? "" : " (default)"));
                    } else {
                        p.field("format", output.format);
                    }
                    p.unknown(output.settings_extra);
                    p.line(output.only.empty() ? "selects: every job" : "selects: " + fmt(output.only));
                    std::string order;
                    for (const auto* job : kicad::selected_jobs(j, output)) {
                        order += (order.empty() ? "" : ", ") + job->type;
                    }
                    p.line("runs: " + (order.empty() ? std::string("(nothing)") : order));
                    p.unknown(output.extra);
                });
            }
            p.unknown(j.extra());
        });
    }

    void show_database_library(Printer& p, const std::filesystem::path& file, const kicad::DatabaseLibrary& d) {
        p.section(std::format("Database library {}", file.filename().string()), [&] {
            p.line(std::format("schema version: {}{}", d.version(), d.is_newer_version() ? " (newer than this library understands)" : ""));
            p.field("filename", d.filename());
            p.unknown(d.meta_extra());
            p.field("name", d.name());
            p.field("description", d.description());
            p.line("globally unique keys: " + fmt(d.globally_unique_keys().value_or(false)));
            const auto& s = d.source();
            p.section("Source " + fmt(s.type_or_default()), [&] {
                p.field("dsn", s.dsn);
                p.field("username", s.username);
                if (s.password) {
                    // Never displayed.
                    p.line(s.password->empty() ? "password: (empty)" : "password: (stored in the file)");
                }
                p.field("connection string", s.connection_string);
                p.line("connects with: " + std::string(s.uses_connection_string() ? "connection string" : "DSN"));
                p.line(std::format("timeout: {} s", s.timeout_or_default()));
                p.unknown(s.extra);
            });
            p.section("Cache", [&] {
                p.line(std::format("max size: {} result set(s)", d.cache().max_size_or_default()));
                p.line(std::format("max age: {} s", d.cache().max_age_or_default()));
                p.unknown(d.cache().extra);
            });
            p.line(std::format("{} table mapping(s)", d.libraries().size()));
            for (const auto& t : d.libraries()) {
                p.section(std::format("Table mapping {} (table {})", fmt(t.name), fmt(t.table)), [&] {
                    p.line("key column: " + fmt(t.key));
                    p.line("symbol names: " + fmt(kicad::database_symbol_name(d, t, "KEY")) + " (KEY sanitized)");
                    p.line("symbols column: " + fmt(t.symbols));
                    p.line("footprints column: " + fmt(t.footprints));
                    p.field("pins column", t.pins);
                    const auto& props = t.properties;
                    p.section("Property columns", [&] {
                        p.field("description", props.description);
                        p.field("footprint filters", props.footprint_filters);
                        p.field("keywords", props.keywords);
                        p.field("exclude from sim", props.exclude_from_sim);
                        p.field("exclude from BOM", props.exclude_from_bom);
                        p.field("exclude from board", props.exclude_from_board);
                        p.unknown(props.extra);
                    });
                    for (const auto& f : t.fields) {
                        const std::string note = t.applies(f) ? "" : " (ignored: the footprints column)";
                        p.section(std::format("Field {} from column {}{}", fmt(f.name), fmt(f.column), note), [&] {
                            p.field("visible on add", f.visible_on_add);
                            p.field("visible in chooser", f.visible_in_chooser);
                            p.field("show name", f.show_name);
                            p.field("inherit properties", f.inherit_properties);
                            p.unknown(f.extra);
                        });
                    }
                    p.unknown(t.extra);
                });
            }
            for (const auto& problem : kicad::database_mapping_problems(d)) {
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

    void print_diagnostics(const std::vector<kicad::Error>& diagnostics) {
        for (const auto& diagnostic : diagnostics) {
            std::cerr << "warning: " << kicad::to_string(diagnostic.code) << ": " << diagnostic.message << '\n';
        }
    }

    int fail(const kicad::Error& error) {
        std::cerr << kicad::to_string(error.code) << ": " << error.message << '\n';
        return EXIT_FAILURE;
    }

    // --- design blocks -------------------------------------------------------------

    void show_design_block(Printer& p, const kicad::design_block_library::Item& item) {
        p.section(std::format("Design block {}", fmt(item.name)), [&] {
            const auto present = [](bool has) {
                return has ? "present" : "absent";
            };
            p.line(std::format("schematic: {}, board: {}, metadata: {}", present(item.has_schematic), present(item.has_board), present(item.has_metadata)));
            const auto& m = item.block.metadata();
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
                p.line(std::format("[{} unavailable] {}: {}", kicad::design_block::to_string(problem.part), kicad::to_string(problem.error.code),
                                   problem.error.message));
            }
            if (item.block.schematic()) {
                show_schematic(p, item.path / (item.name + ".kicad_sch"), *item.block.schematic());
            }
            if (item.block.board()) {
                show_board(p, item.path / (item.name + ".kicad_pcb"), *item.block.board());
            }
        });
    }

    void show_design_block_library(Printer& p, const std::filesystem::path& directory, const kicad::DesignBlockLibrary& lib) {
        p.section(std::format("Design block library {}: {} design block(s)", directory.string(), lib.items().size()), [&] {
            for (const auto& item : lib.items()) {
                show_design_block(p, item);
            }
            for (const auto& failure : lib.failures()) {
                p.line(
                    std::format("Design block {} could not be read: {}: {}", fmt(failure.name), kicad::to_string(failure.error.code), failure.error.message));
            }
        });
    }

    /// Each file of a block as the library writes it.
    int print_normalized_design_block(const kicad::design_block_library::Item& item, const kicad::WriteOptions& options) {
        const std::string prefix = "==> " + item.path.filename().string() + "/" + item.name;
        if (item.block.schematic()) {
            const auto text = kicad::serialize_schematic(*item.block.schematic(), options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << prefix << ".kicad_sch <==\n" << *text;
        }
        if (item.block.board()) {
            const auto text = kicad::serialize_board(*item.block.board(), options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << prefix << ".kicad_pcb <==\n" << *text;
        }
        const auto text = kicad::serialize_design_block_metadata(item.block.metadata(), options);
        if (!text) {
            return fail(text.error());
        }
        std::cout << prefix << ".json <==\n" << *text;
        for (const auto& problem : item.problems) {
            std::cerr << "warning: " << kicad::to_string(problem.error.code) << ": " << problem.error.message << '\n';
        }
        return EXIT_SUCCESS;
    }

}  // namespace

int main(int argc, char* argv[]) {
    // argv is the one place a C pointer array is unavoidable; view it safely.
    const std::span<char*> raw_args(argv, static_cast<std::size_t>(argc));
    kicad::ReadOptions options;
    bool normalized = false;
    std::optional<std::filesystem::path> file;
    for (const std::string_view arg : raw_args.subspan(1)) {
        if (arg == "--lenient") {
            options.validation = kicad::Validation::Lenient;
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
    const kicad::WriteOptions write_options{.validation = options.validation};
    Printer printer(std::cout);

    const auto directory_name = file->has_filename() ? *file : file->parent_path();
    if (std::filesystem::is_directory(*file) && directory_name.extension() == kicad::design_block_suffix) {
        const auto result = kicad::read_design_block(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            return print_normalized_design_block(result->value, write_options);
        }
        show_design_block(printer, result->value);
        return EXIT_SUCCESS;
    }
    if (std::filesystem::is_directory(*file) && directory_name.extension() == kicad::design_block_library_suffix) {
        const auto result = kicad::read_design_block_library(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        print_diagnostics(result->value.portability_warnings());
        if (normalized) {
            for (const auto& item : result->value.items()) {
                if (const int status = print_normalized_design_block(item, write_options); status != EXIT_SUCCESS) {
                    return status;
                }
            }
            for (const auto& failure : result->value.failures()) {
                std::cerr << "warning: " << kicad::to_string(failure.error.code) << ": " << failure.error.message << '\n';
            }
            return EXIT_SUCCESS;
        }
        show_design_block_library(printer, *file, result->value);
        return EXIT_SUCCESS;
    }
    if (std::filesystem::is_directory(*file) && directory_name.extension() == kicad::symbol_library_directory_suffix) {
        const auto result = kicad::read_symbol_library_directory(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            // Each member as the library writes it.
            for (const auto& member : result->value.members()) {
                const auto text = kicad::serialize_symbol_library_member(member.library, write_options);
                if (!text) {
                    return fail(text.error());
                }
                std::cout << "==> " << member.file_name << " <==\n" << *text;
            }
            for (const auto& failure : result->value.failures()) {
                std::cerr << "warning: " << kicad::to_string(failure.error.code) << ": " << failure.error.message << '\n';
            }
            return EXIT_SUCCESS;
        }
        show_symbol_library_directory(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (std::filesystem::is_directory(*file)) {
        const auto result = kicad::read_footprint_library(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            // Each item as the library writes it: named after its file, in
            // library context.
            for (const auto& item : result->value.items()) {
                auto file_copy = item.file;
                file_copy.lib_id() = item.name;
                const auto text = kicad::serialize_footprint(file_copy, write_options);
                if (!text) {
                    return fail(text.error());
                }
                std::cout << "==> " << item.path.filename().string() << " <==\n" << *text;
            }
            for (const auto& failure : result->value.failures()) {
                std::cerr << "warning: " << kicad::to_string(failure.error.code) << ": " << failure.error.message << '\n';
            }
            return EXIT_SUCCESS;
        }
        show_footprint_library(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (const auto kind = kicad::library_table::kind_of(*file)) {
        const auto result = kicad::read_library_table(*file, *kind, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_library_table(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_library_table(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_pcb") {
        const auto result = kicad::read_board(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_board(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_board(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_mod") {
        const auto result = kicad::read_footprint(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            // Shown as read: board-instance members are kept.
            auto library_options = write_options;
            library_options.keep_board_instance_data = true;
            const auto text = kicad::serialize_footprint(result->value, library_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_footprint_file(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_sch") {
        const auto result = kicad::read_schematic(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_schematic(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_schematic(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_sym") {
        const auto result = kicad::read_symbol_library(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_symbol_library(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_symbol_library(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_dru") {
        const auto result = kicad::read_custom_rules(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_custom_rules(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_custom_rules(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_wks") {
        const auto result = kicad::read_worksheet(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_worksheet(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_worksheet(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_jobset") {
        const auto result = kicad::read_jobset(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_jobset(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_jobset(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    if (file->extension() == ".kicad_dbl") {
        const auto result = kicad::read_database_library(*file, options);
        if (!result) {
            return fail(result.error());
        }
        print_diagnostics(result->diagnostics);
        if (normalized) {
            const auto text = kicad::serialize_database_library(result->value, write_options);
            if (!text) {
                return fail(text.error());
            }
            std::cout << *text;
            return EXIT_SUCCESS;
        }
        show_database_library(printer, *file, result->value);
        return EXIT_SUCCESS;
    }

    const auto result = kicad::read_project(*file, options);
    if (!result) {
        return fail(result.error());
    }
    print_diagnostics(result->diagnostics);
    if (normalized) {
        const auto text = kicad::serialize_project(result->value, write_options);
        if (!text) {
            return fail(text.error());
        }
        std::cout << *text;
        return EXIT_SUCCESS;
    }
    show_project(printer, *file, result->value);
    return EXIT_SUCCESS;
}
