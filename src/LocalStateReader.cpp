/// @file
/// JSON -> LocalState, with validation.
#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "Detail/Compatibility.hpp"
#include "Detail/Reader.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/LocalState/BoardState.hpp"
#include "QiCad/LocalState/GitSettings.hpp"
#include "QiCad/LocalState/ProjectState.hpp"
#include "QiCad/LocalState/SchematicState.hpp"

namespace qicad {
    namespace {

        using namespace detail;

        const BoolParser boolean{};
        const StringParser anyString{};
        const IntegerParser anyInteger{};
        const RealParser anyReal{};
        const auto stringList = arrayOf(StringParser{});

        /// Hexadecimal layer bitset: underscores are grouping separators and are
        /// ignored; the rightmost digit holds layers 0-3, least-significant bit first.
        struct LayerSetParser {
            std::optional<localState::LayerSet> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                const auto text = StringParser{}(ctx, value, path);
                if (!text) {
                    return std::nullopt;
                }
                localState::LayerSet bits;
                std::size_t digit = 0;  // counted from the right
                bool anyDigit = false;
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
                    anyDigit = true;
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
                if (!anyDigit) {
                    ctx.report(ErrorCode::InvalidValue, path, "a layer set needs at least one hexadecimal digit");
                    return std::nullopt;
                }
                return bits;
            }
        };

        /// Render-layer names, or the single element "none".
        struct VisibleItemsParser {
            std::optional<StringList> operator()(ParseContext& ctx, const Json& value, const std::string& path) const {
                auto items = stringList(ctx, value, path);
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

        const auto layerOpacity = objectOf<localState::LayerOpacity>([](ObjectReader& r, localState::LayerOpacity& v) {
            r.optional("tracks", v.tracks, anyReal);
            r.optional("vias", v.vias, anyReal);
            r.optional("pads", v.pads, anyReal);
            r.optional("zones", v.zones, anyReal);
            r.optional("images", v.images, anyReal);
            r.optional("shapes", v.shapes, anyReal);
            r.optional("outside_group", v.outsideGroup, anyReal);
        });

        const auto pcbSelectionFilter = objectOf<localState::PcbSelectionFilter>([](ObjectReader& r, localState::PcbSelectionFilter& v) {
            r.optional("lockedItems", v.lockedItems, boolean);
            r.optional("footprints", v.footprints, boolean);
            r.optional("text", v.text, boolean);
            r.optional("tracks", v.tracks, boolean);
            r.optional("vias", v.vias, boolean);
            r.optional("pads", v.pads, boolean);
            r.optional("graphics", v.graphics, boolean);
            r.optional("zones", v.zones, boolean);
            r.optional("keepouts", v.keepouts, boolean);
            r.optional("dimensions", v.dimensions, boolean);
            r.optional("gridItems", v.gridItems, boolean);
            r.optional("otherItems", v.otherItems, boolean);
        });

        const auto schematicSelectionFilter = objectOf<localState::SchematicSelectionFilter>([](ObjectReader& r, localState::SchematicSelectionFilter& v) {
            r.optional("lockedItems", v.lockedItems, boolean);
            r.optional("symbols", v.symbols, boolean);
            r.optional("text", v.text, boolean);
            r.optional("wires", v.wires, boolean);
            r.optional("labels", v.labels, boolean);
            r.optional("pins", v.pins, boolean);
            r.optional("graphics", v.graphics, boolean);
            r.optional("images", v.images, boolean);
            r.optional("ruleAreas", v.ruleAreas, boolean);
            r.optional("otherItems", v.otherItems, boolean);
        });

        const auto boardState = objectOf<localState::BoardState>([](ObjectReader& r, localState::BoardState& v) {
            r.optional("visible_layers", v.visibleLayers, LayerSetParser{});
            r.optional("visible_items", v.visibleItems, VisibleItemsParser{});
            r.optional("active_layer", v.activeLayer, anyInteger);
            r.optional("active_layer_preset", v.activeLayerPreset, anyString);
            r.optional("high_contrast_mode", v.highContrastMode, anyInteger);
            r.optional("net_color_mode", v.netColorMode, anyInteger);
            r.optional("zone_display_mode", v.zoneDisplayMode, anyInteger);
            r.optional("auto_track_width", v.autoTrackWidth, boolean);
            r.optional("prototype_zone_fills", v.prototypeZoneFills, boolean);
            r.optional("hidden_nets", v.hiddenNets, stringList);
            r.optional("hidden_netclasses", v.hiddenNetclasses, stringList);
            r.optional("opacity", v.opacity, layerOpacity);
            r.optional("selection_filter", v.selectionFilter, pcbSelectionFilter);
        });

        const auto schematicState = objectOf<localState::SchematicState>([](ObjectReader& r, localState::SchematicState& v) {
            r.optional("selection_filter", v.selectionFilter, schematicSelectionFilter);
            r.optional("hierarchy_collapsed", v.hierarchyCollapsed, stringList);
        });

        const auto windowState = objectOf<localState::WindowState>([](ObjectReader& r, localState::WindowState& v) {
            r.optional("size_x", v.sizeX, anyInteger);
            r.optional("size_y", v.sizeY, anyInteger);
            r.optional("pos_x", v.positionX, anyInteger);
            r.optional("pos_y", v.positionY, anyInteger);
            r.optional("display", v.display, anyInteger);
            r.optional("maximized", v.maximized, boolean);
        });

        const auto fileState = objectOf<localState::FileState>([](ObjectReader& r, localState::FileState& v) {
            r.optional("name", v.name, anyString);
            r.optional("open", v.open, boolean);
            r.optional("window", v.window, windowState);
        });

        const auto localProjectState =
            objectOf<localState::ProjectState>([](ObjectReader& r, localState::ProjectState& v) { r.optional("files", v.files, arrayOf(fileState)); });

        const auto gitSettings = objectOf<localState::GitSettings>([](ObjectReader& r, localState::GitSettings& v) {
            r.optional("integration_disabled", v.integrationDisabled, boolean);
            r.remaining(v.preferences, anyString);
        });

        const auto workspaceBinding = objectOf<localState::WorkspaceBinding>([](ObjectReader& r, localState::WorkspaceBinding& v) {
            r.optional("backend", v.backend, anyString);
            r.optional("workspace_id", v.workspaceId, anyString);
            r.optional("binding", v.binding, anyString);
        });

        const auto workspaceBase = objectOf<localState::WorkspaceBase>([](ObjectReader& r, localState::WorkspaceBase& v) {
            r.optional("revision_id", v.revisionId, anyString);
            r.optional("revision_label", v.revisionLabel, anyString);
        });

        const auto workspaceState = objectOf<localState::WorkspaceState>([](ObjectReader& r, localState::WorkspaceState& v) {
            r.optional("disabled_here", v.disabledHere, boolean);
            r.optional("items", v.items, mapOf(anyString));
            r.optional("accounts", v.accounts, mapOf(anyString));
            r.optional("login_endpoint", v.loginEndpoint, anyString);
            r.optional("items_binding", v.itemsBinding, workspaceBinding);
            r.optional("bases", v.bases, mapOf(workspaceBase));
        });

        const auto localStateDocument = objectOf<localState::Content>([](ObjectReader& r, localState::Content& v) {
            r.optional("meta", v.metadata, MetadataParser{});
            r.optional("board", v.board, boardState);
            r.optional("schematic", v.schematic, schematicState);
            r.optional("project", v.project, localProjectState);
            r.optional("open_jobsets", v.openJobsets, stringList);
            r.optional("net_inspector_panel", v.netInspectorPanel, AnyObjectParser{});
            r.optional("git", v.gitSettings, gitSettings);
            r.optional("workspace", v.workspace, workspaceState);
        });

    }  // namespace

    Result<ReadResult<LocalState>> LocalState::fromJson(const Json& document, const ReadOptions& options) {
        if (!document.is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, displayPath("") + ": expected an object, found " + describe(document)});
        }
        if (options.upgradeSettings) {
            Json current = document;
            if (auto done = detail::upgradeLocalState(current); !done) {
                return std::unexpected(std::move(done.error()));
            }
            ReadOptions plain = options;
            plain.upgradeSettings = false;
            return LocalState::fromJson(current, plain);
        }
        ParseContext ctx(options.validation);
        auto parsed = localStateDocument(ctx, document, "");
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        return ReadResult<LocalState>{LocalState(std::move(parsed).value_or(localState::Content{})), ctx.takeDiagnostics()};
    }

}  // namespace qicad
