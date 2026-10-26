// JSON -> LocalState, with validation.
#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "detail/reader.hpp"
#include "kicad/io.hpp"
#include "kicad/local_state.hpp"

namespace kicad {
    namespace {

        using namespace detail;

        const BoolParser boolean{};
        const StringParser any_string{};
        const IntegerParser any_integer{};
        const RealParser any_real{};
        const auto string_list = array_of(StringParser{});

        /// Hexadecimal layer bitset: underscores are grouping separators and are
        /// ignored; the rightmost digit holds layers 0-3, least-significant bit first.
        struct LayerSetParser {
            std::optional<local_state::LayerSet> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = StringParser{}(ctx, value, path);
                if (!text) {
                    return std::nullopt;
                }
                local_state::LayerSet bits;
                std::size_t digit = 0;  // counted from the right
                bool any_digit = false;
                for (auto it = text->rbegin(); it != text->rend(); ++it) {
                    const char ch = *it;
                    if (ch == '_') {
                        continue;
                    }
                    unsigned nibble = 0;
                    if (ch >= '0' && ch <= '9') {
                        nibble = static_cast<unsigned>(ch - '0');
                    } else if (ch >= 'a' && ch <= 'f') {
                        nibble = static_cast<unsigned>(ch - 'a' + 10);
                    } else if (ch >= 'A' && ch <= 'F') {
                        nibble = static_cast<unsigned>(ch - 'A' + 10);
                    } else {
                        ctx.report(ErrorCode::InvalidValue, path,
                                   "\"" + *text +
                                       "\" is not a hexadecimal layer set (only hexadecimal digits and "
                                       "underscores are allowed, with no 0x prefix)");
                        return std::nullopt;
                    }
                    any_digit = true;
                    for (unsigned bit = 0; bit < 4; ++bit) {
                        if ((nibble & (1U << bit)) == 0) {
                            continue;
                        }
                        const std::size_t index = digit * 4 + bit;
                        if (index >= bits.size()) {
                            ctx.report(ErrorCode::OutOfRange, path, "\"" + *text + "\" sets a layer bit beyond the 128 supported");
                            return std::nullopt;
                        }
                        bits.set(index);
                    }
                    ++digit;
                }
                if (!any_digit) {
                    ctx.report(ErrorCode::InvalidValue, path, "a layer set needs at least one hexadecimal digit");
                    return std::nullopt;
                }
                return bits;
            }
        };

        /// Render-layer names, or the single element "none".
        struct VisibleItemsParser {
            std::optional<StringList> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                auto items = string_list(ctx, value, path);
                if (!items) {
                    return std::nullopt;
                }
                if (items->size() > 1 && std::find(items->begin(), items->end(), "none") != items->end()) {
                    ctx.report(ErrorCode::InvalidValue, path, "\"none\" must be the only element of visible_items when present");
                    return std::nullopt;
                }
                return items;
            }
        };

        const auto layer_opacity = object_of<local_state::LayerOpacity>([](ObjectReader& r, local_state::LayerOpacity& v) {
            r.optional("tracks", v.tracks, any_real);
            r.optional("vias", v.vias, any_real);
            r.optional("pads", v.pads, any_real);
            r.optional("zones", v.zones, any_real);
            r.optional("images", v.images, any_real);
            r.optional("shapes", v.shapes, any_real);
        });

        const auto pcb_selection_filter = object_of<local_state::PcbSelectionFilter>([](ObjectReader& r, local_state::PcbSelectionFilter& v) {
            r.optional("lockedItems", v.locked_items, boolean);
            r.optional("footprints", v.footprints, boolean);
            r.optional("text", v.text, boolean);
            r.optional("tracks", v.tracks, boolean);
            r.optional("vias", v.vias, boolean);
            r.optional("pads", v.pads, boolean);
            r.optional("graphics", v.graphics, boolean);
            r.optional("zones", v.zones, boolean);
            r.optional("keepouts", v.keepouts, boolean);
            r.optional("dimensions", v.dimensions, boolean);
            r.optional("gridItems", v.grid_items, boolean);
            r.optional("otherItems", v.other_items, boolean);
        });

        const auto schematic_selection_filter = object_of<local_state::SchematicSelectionFilter>([](ObjectReader& r, local_state::SchematicSelectionFilter& v) {
            r.optional("lockedItems", v.locked_items, boolean);
            r.optional("symbols", v.symbols, boolean);
            r.optional("text", v.text, boolean);
            r.optional("wires", v.wires, boolean);
            r.optional("labels", v.labels, boolean);
            r.optional("pins", v.pins, boolean);
            r.optional("graphics", v.graphics, boolean);
            r.optional("images", v.images, boolean);
            r.optional("ruleAreas", v.rule_areas, boolean);
            r.optional("otherItems", v.other_items, boolean);
        });

        const auto board_state = object_of<local_state::BoardState>([](ObjectReader& r, local_state::BoardState& v) {
            r.optional("visible_layers", v.visible_layers, LayerSetParser{});
            r.optional("visible_items", v.visible_items, VisibleItemsParser{});
            r.optional("active_layer", v.active_layer, any_integer);
            r.optional("active_layer_preset", v.active_layer_preset, any_string);
            r.optional("high_contrast_mode", v.high_contrast_mode, any_integer);
            r.optional("net_color_mode", v.net_color_mode, any_integer);
            r.optional("zone_display_mode", v.zone_display_mode, any_integer);
            r.optional("auto_track_width", v.auto_track_width, boolean);
            r.optional("prototype_zone_fills", v.prototype_zone_fills, boolean);
            r.optional("hidden_nets", v.hidden_nets, string_list);
            r.optional("hidden_netclasses", v.hidden_netclasses, string_list);
            r.optional("opacity", v.opacity, layer_opacity);
            r.optional("selection_filter", v.selection_filter, pcb_selection_filter);
        });

        const auto schematic_state = object_of<local_state::SchematicState>([](ObjectReader& r, local_state::SchematicState& v) {
            r.optional("selection_filter", v.selection_filter, schematic_selection_filter);
            r.optional("hierarchy_collapsed", v.hierarchy_collapsed, string_list);
        });

        const auto window_state = object_of<local_state::WindowState>([](ObjectReader& r, local_state::WindowState& v) {
            r.optional("size_x", v.size_x, any_integer);
            r.optional("size_y", v.size_y, any_integer);
            r.optional("pos_x", v.pos_x, any_integer);
            r.optional("pos_y", v.pos_y, any_integer);
            r.optional("display", v.display, any_integer);
            r.optional("maximized", v.maximized, boolean);
        });

        const auto file_state = object_of<local_state::FileState>([](ObjectReader& r, local_state::FileState& v) {
            r.optional("name", v.name, any_string);
            r.optional("open", v.open, boolean);
            r.optional("window", v.window, window_state);
        });

        const auto local_project_state =
            object_of<local_state::ProjectState>([](ObjectReader& r, local_state::ProjectState& v) { r.optional("files", v.files, array_of(file_state)); });

        const auto git_settings = object_of<local_state::GitSettings>([](ObjectReader& r, local_state::GitSettings& v) {
            r.optional("integration_disabled", v.integration_disabled, boolean);
            r.remaining(v.preferences, any_string);
        });

        const auto local_state_document = object_of<LocalState>([](ObjectReader& r, LocalState& v) {
            r.optional("meta", v.meta(), MetaParser{});
            r.optional("board", v.board(), board_state);
            r.optional("schematic", v.schematic(), schematic_state);
            r.optional("project", v.project(), local_project_state);
            r.optional("open_jobsets", v.open_jobsets(), string_list);
            r.optional("net_inspector_panel", v.net_inspector_panel(), AnyObjectParser{});
            r.optional("git", v.git(), git_settings);
        });

    }  // namespace

    Result<ReadResult<LocalState>> local_state_from_json(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, display_path("") + ": expected an object, found " + describe(document)});
        }
        ParseContext ctx(options.validation);
        auto parsed = local_state_document(ctx, document, "");
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        return ReadResult<LocalState>{std::move(parsed).value_or(blank<LocalState>()), ctx.take_diagnostics()};
    }

}  // namespace kicad
