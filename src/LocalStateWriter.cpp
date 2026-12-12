// LocalState -> JSON.
#include <algorithm>
#include <string>
#include <vector>

#include "Detail/Writer.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/LocalState/BoardState.hpp"
#include "QiCad/LocalState/GitSettings.hpp"
#include "QiCad/LocalState/ProjectState.hpp"
#include "QiCad/LocalState/SchematicState.hpp"

// See ProjectWriter.cpp for why encoders live in qicad::detail.
namespace qicad::detail {

    static Json encode(WriteContext& ctx, const std::string& path, const localState::LayerSet& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::LayerOpacity& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::PcbSelectionFilter& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::SchematicSelectionFilter& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::BoardState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::SchematicState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::WindowState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::FileState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::ProjectState& v);
    static Json encode(WriteContext& ctx, const std::string& path, const localState::GitSettings& v);

    // 32 lowercase hexadecimal digits, most significant first, with an
    // underscore every eight digits counting from the right.
    static Json encode(WriteContext&, const std::string&, const localState::LayerSet& v) {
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

    static Json encode(WriteContext& ctx, const std::string& path, const localState::LayerOpacity& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("tracks", v.tracks);
        w.optional("vias", v.vias);
        w.optional("pads", v.pads);
        w.optional("zones", v.zones);
        w.optional("images", v.images);
        w.optional("shapes", v.shapes);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::PcbSelectionFilter& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("lockedItems", v.lockedItems);
        w.optional("footprints", v.footprints);
        w.optional("text", v.text);
        w.optional("tracks", v.tracks);
        w.optional("vias", v.vias);
        w.optional("pads", v.pads);
        w.optional("graphics", v.graphics);
        w.optional("zones", v.zones);
        w.optional("keepouts", v.keepouts);
        w.optional("dimensions", v.dimensions);
        w.optional("gridItems", v.gridItems);
        w.optional("otherItems", v.otherItems);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::SchematicSelectionFilter& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("lockedItems", v.lockedItems);
        w.optional("symbols", v.symbols);
        w.optional("text", v.text);
        w.optional("wires", v.wires);
        w.optional("labels", v.labels);
        w.optional("pins", v.pins);
        w.optional("graphics", v.graphics);
        w.optional("images", v.images);
        w.optional("ruleAreas", v.ruleAreas);
        w.optional("otherItems", v.otherItems);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::BoardState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("visible_layers", v.visibleLayers);
        w.optional("visible_items", v.visibleItems);
        w.optional("active_layer", v.activeLayer);
        w.optional("active_layer_preset", v.activeLayerPreset);
        w.optional("high_contrast_mode", v.highContrastMode);
        w.optional("net_color_mode", v.netColorMode);
        w.optional("zone_display_mode", v.zoneDisplayMode);
        w.optional("auto_track_width", v.autoTrackWidth);
        w.optional("prototype_zone_fills", v.prototypeZoneFills);
        w.optional("hidden_nets", v.hiddenNets);
        w.optional("hidden_netclasses", v.hiddenNetclasses);
        w.optional("opacity", v.opacity);
        w.optional("selection_filter", v.selectionFilter);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::SchematicState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("selection_filter", v.selectionFilter);
        w.optional("hierarchy_collapsed", v.hierarchyCollapsed);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::WindowState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("size_x", v.sizeX);
        w.optional("size_y", v.sizeY);
        w.optional("pos_x", v.positionX);
        w.optional("pos_y", v.positionY);
        w.optional("display", v.display);
        w.optional("maximized", v.maximized);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::FileState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("name", v.name);
        w.optional("open", v.open);
        w.optional("window", v.window);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::ProjectState& v) {
        ObjectWriter w(ctx, path, v.extra);
        w.optional("files", v.files);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const localState::GitSettings& v) {
        if (v.preferences.contains("integration_disabled")) {
            ctx.fail(ErrorCode::InvalidValue, childPath(path, "integration_disabled"), "integration_disabled is a boolean member, not a preference string");
        }
        ObjectWriter w(ctx, path, v.extra);
        w.entries(v.preferences);
        w.optional("integration_disabled", v.integrationDisabled);
        return w.take();
    }

    static Json encode(WriteContext& ctx, const std::string& path, const LocalState& v, bool omitGit) {
        ObjectWriter w(ctx, path, v.extra());
        w.optional("meta", v.metadata());
        w.optional("board", v.board());
        w.optional("schematic", v.schematic());
        w.optional("project", v.project());
        w.optional("open_jobsets", v.openJobsets());
        w.optional("net_inspector_panel", v.netInspectorPanel());
        w.optional("git", v.gitSettings());
        Json document = w.take();
        if (omitGit) {
            document.erase("git");
        }
        return document;
    }

    static Result<Json> buildDocument(const LocalState& state, bool allowDowngrade, bool upgradeVersions, bool omitGit) {
        if (auto error = checkVersion(state.metadata(), localState::versions::current, "/meta/version", allowDowngrade)) {
            return std::unexpected(*error);
        }
        WriteContext ctx;
        Json document = encode(ctx, "", state, omitGit);
        if (ctx.failed()) {
            return std::unexpected(*ctx.error());
        }
        stampRootVersion(document, localState::versions::current, allowDowngrade, upgradeVersions);
        return document;
    }

}  // namespace qicad::detail

namespace qicad {

    Result<Json> LocalState::toJson(const WriteOptions& options) const {
        const auto& state = *this;
        if (auto error = detail::checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        auto document = detail::buildDocument(state, options.allowVersionDowngrade, options.upgradeVersions, options.omitGitSettings);
        if (!document) {
            return document;
        }
        if (auto error = detail::checkRepresentable(*document)) {
            return std::unexpected(*error);
        }
        if (options.validation == Validation::Strict) {
            auto reread = LocalState::fromJson(*document, ReadOptions{.validation = Validation::Strict});
            if (!reread) {
                return std::unexpected(reread.error());
            }
        }
        return document;
    }

    std::vector<Error> LocalState::validate() const {
        const auto& state = *this;
        std::vector<Error> problems;
        const auto add = [&](Error error) {
            if (std::find(problems.begin(), problems.end(), error) == problems.end()) {
                problems.push_back(std::move(error));
            }
        };
        auto document = detail::buildDocument(state, /*allowDowngrade=*/false, /*upgradeVersions=*/false, /*omitGit=*/false);
        if (!document) {
            add(document.error());
            document = detail::buildDocument(state, /*allowDowngrade=*/true, /*upgradeVersions=*/false, /*omitGit=*/false);
            if (!document) {
                add(document.error());
                return problems;
            }
        }
        if (auto error = detail::checkRepresentable(*document)) {
            add(*error);
        }
        auto reread = LocalState::fromJson(*document, ReadOptions{.validation = Validation::Lenient});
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
