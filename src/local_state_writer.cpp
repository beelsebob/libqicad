// LocalState -> JSON.
#include <algorithm>
#include <string>
#include <vector>

#include "detail/writer.hpp"
#include "kicad/io.hpp"
#include "kicad/local_state.hpp"

// See project_writer.cpp for why encoders live in kicad::detail.
namespace kicad::detail {

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::LayerSet& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::LayerOpacity& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::PcbSelectionFilter& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::SchematicSelectionFilter& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::BoardState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::SchematicState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::WindowState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::FileState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::ProjectState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const local_state::GitSettings& v);

    // 32 lowercase hexadecimal digits, most significant first, with an
    // underscore every eight digits counting from the right.
    static Json encode(WriteContext&, const std::string&, const local_state::LayerSet& v) {
        static constexpr std::string_view digits = "0123456789abcdef";
        std::string out;
        for (std::size_t digit = v.size() / 4; digit-- > 0;) {
            unsigned nibble = 0;
            for (unsigned bit = 0; bit < 4; ++bit) {
                nibble |= v.test(digit * 4 + bit) ? (1U << bit) : 0U;
            }
            out.push_back(digits[nibble]);
            if (digit % 8 == 0 && digit != 0) {
                out.push_back('_');
            }
        }
        return out;
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::LayerOpacity& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("tracks", v.tracks);
        w.optional("vias", v.vias);
        w.optional("pads", v.pads);
        w.optional("zones", v.zones);
        w.optional("images", v.images);
        w.optional("shapes", v.shapes);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::PcbSelectionFilter& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("lockedItems", v.locked_items);
        w.optional("footprints", v.footprints);
        w.optional("text", v.text);
        w.optional("tracks", v.tracks);
        w.optional("vias", v.vias);
        w.optional("pads", v.pads);
        w.optional("graphics", v.graphics);
        w.optional("zones", v.zones);
        w.optional("keepouts", v.keepouts);
        w.optional("dimensions", v.dimensions);
        w.optional("gridItems", v.grid_items);
        w.optional("otherItems", v.other_items);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::SchematicSelectionFilter& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("lockedItems", v.locked_items);
        w.optional("symbols", v.symbols);
        w.optional("text", v.text);
        w.optional("wires", v.wires);
        w.optional("labels", v.labels);
        w.optional("pins", v.pins);
        w.optional("graphics", v.graphics);
        w.optional("images", v.images);
        w.optional("ruleAreas", v.rule_areas);
        w.optional("otherItems", v.other_items);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::BoardState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("visible_layers", v.visible_layers);
        w.optional("visible_items", v.visible_items);
        w.optional("active_layer", v.active_layer);
        w.optional("active_layer_preset", v.active_layer_preset);
        w.optional("high_contrast_mode", v.high_contrast_mode);
        w.optional("net_color_mode", v.net_color_mode);
        w.optional("zone_display_mode", v.zone_display_mode);
        w.optional("auto_track_width", v.auto_track_width);
        w.optional("prototype_zone_fills", v.prototype_zone_fills);
        w.optional("hidden_nets", v.hidden_nets);
        w.optional("hidden_netclasses", v.hidden_netclasses);
        w.optional("opacity", v.opacity);
        w.optional("selection_filter", v.selection_filter);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::SchematicState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("selection_filter", v.selection_filter);
        w.optional("hierarchy_collapsed", v.hierarchy_collapsed);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::WindowState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("size_x", v.size_x);
        w.optional("size_y", v.size_y);
        w.optional("pos_x", v.pos_x);
        w.optional("pos_y", v.pos_y);
        w.optional("display", v.display);
        w.optional("maximized", v.maximized);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::FileState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        w.optional("open", v.open);
        w.optional("window", v.window);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::ProjectState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("files", v.files);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const local_state::GitSettings& v) {
        if (v.preferences.contains("integration_disabled")) {
            ctx.fail(ErrorCode::InvalidValue, child_path(path, "integration_disabled"), "integration_disabled is a boolean member, not a preference string");
        }
        ObjectWriter w(ctx, path, v.extra);
        w.entries(v.preferences);
        w.optional("integration_disabled", v.integration_disabled);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const LocalState& v, bool omit_git) {
        ObjectWriter w(ctx, path, v.extra());
        w.optional("meta", v.meta());
        w.optional("board", v.board());
        w.optional("schematic", v.schematic());
        w.optional("project", v.project());
        w.optional("open_jobsets", v.open_jobsets());
        w.optional("net_inspector_panel", v.net_inspector_panel());
        w.optional("git", v.git());
        Json document = w.take();
        if (omit_git) {
            document.erase("git");
        }
        return document;
    }

    static Result<Json> build_document(const LocalState& state, bool allow_downgrade, bool omit_git) {
        if (auto error = check_version(state.meta(), local_state::versions::current, "/meta/version", allow_downgrade)) {
            return std::unexpected(*error);
        }
        WriteContext ctx;
        Json document = encode(ctx, "", state, omit_git);
        if (ctx.failed()) {
            return std::unexpected(*ctx.error());
        }
        stamp_root_version(document, local_state::versions::current, allow_downgrade);
        return document;
    }

}  // namespace kicad::detail

namespace kicad {

    Result<Json> local_state_to_json(const LocalState& state, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        auto document = detail::build_document(state, options.allow_version_downgrade, options.omit_git_settings);
        if (!document) {
            return document;
        }
        if (auto error = detail::check_representable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            auto reread = local_state_from_json(*document, ReadOptions{.validation = Validation::Strict});
            if (!reread) {
                return std::unexpected(reread.error());
            }
        }
        return document;
    }

    std::vector<Error> validate_local_state(const LocalState& state) {
        std::vector<Error> problems;
        const auto add = [&](Error error) {
            if (std::find(problems.begin(), problems.end(), error) == problems.end()) {
                problems.push_back(std::move(error));
            }
        };
        auto document = detail::build_document(state, /*allow_downgrade=*/false, /*omit_git=*/false);
        if (!document) {
            add(document.error());
            document = detail::build_document(state, /*allow_downgrade=*/true, /*omit_git=*/false);
            if (!document) {
                add(document.error());
                return problems;
            }
        }
        if (auto error = detail::check_representable(*document)) {
            add(*error);
        }
        auto reread = local_state_from_json(*document, ReadOptions{.validation = Validation::Lenient});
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
