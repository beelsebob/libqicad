// Data model of the per-user KiCad local project state (`*.kicad_prl`).
// This file is workstation and user specific and should normally not be
// distributed with a shared project.  The conventions of project.hpp apply.
#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/project.hpp"

namespace kicad {

    /// A layer bitset: bit N is layer ID N.
    using LayerSet = std::bitset<128>;

    /// `board.opacity`
    struct LayerOpacity {
        std::optional<double> tracks;
        std::optional<double> vias;
        std::optional<double> pads;
        std::optional<double> zones;
        std::optional<double> images;
        std::optional<double> shapes;
        Json extra = Json::object();

        friend bool operator==(const LayerOpacity&, const LayerOpacity&) = default;
    };

    /// `board.selection_filter`
    struct PcbSelectionFilter {
        std::optional<bool> locked_items;  ///< JSON: lockedItems
        std::optional<bool> footprints;
        std::optional<bool> text;
        std::optional<bool> tracks;
        std::optional<bool> vias;
        std::optional<bool> pads;
        std::optional<bool> graphics;
        std::optional<bool> zones;
        std::optional<bool> keepouts;
        std::optional<bool> dimensions;
        std::optional<bool> grid_items;   ///< JSON: gridItems
        std::optional<bool> other_items;  ///< JSON: otherItems
        Json extra = Json::object();

        friend bool operator==(const PcbSelectionFilter&, const PcbSelectionFilter&) = default;
    };

    /// `schematic.selection_filter`
    struct SchematicSelectionFilter {
        std::optional<bool> locked_items;  ///< JSON: lockedItems
        std::optional<bool> symbols;
        std::optional<bool> text;
        std::optional<bool> wires;
        std::optional<bool> labels;
        std::optional<bool> pins;
        std::optional<bool> graphics;
        std::optional<bool> images;
        std::optional<bool> rule_areas;   ///< JSON: ruleAreas
        std::optional<bool> other_items;  ///< JSON: otherItems
        Json extra = Json::object();

        friend bool operator==(const SchematicSelectionFilter&, const SchematicSelectionFilter&) = default;
    };

    /// `board` view state.
    struct LocalBoardState {
        /// Visible layers.  Read from hexadecimal (either case, underscores
        /// ignored, at most 128 bits); written as 32 lowercase digits in groups
        /// of eight, e.g. "00000000_00000000_00000008_82002663".
        std::optional<LayerSet> visible_layers;
        /// Render-layer names, or the single element "none".
        std::optional<StringList> visible_items;
        std::optional<std::int64_t> active_layer;
        std::optional<std::string> active_layer_preset;
        std::optional<std::int64_t> high_contrast_mode;
        std::optional<std::int64_t> net_color_mode;
        std::optional<std::int64_t> zone_display_mode;
        std::optional<bool> auto_track_width;
        std::optional<bool> prototype_zone_fills;
        std::optional<StringList> hidden_nets;
        std::optional<StringList> hidden_netclasses;
        std::optional<LayerOpacity> opacity;
        std::optional<PcbSelectionFilter> selection_filter;
        Json extra = Json::object();

        friend bool operator==(const LocalBoardState&, const LocalBoardState&) = default;
    };

    struct LocalSchematicState {
        std::optional<SchematicSelectionFilter> selection_filter;
        std::optional<StringList> hierarchy_collapsed;
        Json extra = Json::object();

        friend bool operator==(const LocalSchematicState&, const LocalSchematicState&) = default;
    };

    /// `project.files[].window`
    struct WindowState {
        std::optional<std::int64_t> size_x;
        std::optional<std::int64_t> size_y;
        std::optional<std::int64_t> pos_x;
        std::optional<std::int64_t> pos_y;
        std::optional<std::int64_t> display;
        std::optional<bool> maximized;
        Json extra = Json::object();

        friend bool operator==(const WindowState&, const WindowState&) = default;
    };

    /// `project.files[]`
    struct FileState {
        std::optional<std::string> name;
        std::optional<bool> open;
        std::optional<WindowState> window;
        Json extra = Json::object();

        friend bool operator==(const FileState&, const FileState&) = default;
    };

    struct LocalProjectState {
        std::optional<std::vector<FileState>> files;
        Json extra = Json::object();

        friend bool operator==(const LocalProjectState&, const LocalProjectState&) = default;
    };

    /// `git`: Git integration preferences.  May contain sensitive local
    /// configuration; see WriteOptions::omit_git_settings.
    struct GitSettings {
        /// Every member other than `integration_disabled`: preference strings.
        StringMap preferences;
        std::optional<bool> integration_disabled;
        Json extra = Json::object();

        friend bool operator==(const GitSettings&, const GitSettings&) = default;
    };

    /// A `.kicad_prl` document.
    struct LocalState {
        std::optional<Meta> meta;
        std::optional<LocalBoardState> board;
        std::optional<LocalSchematicState> schematic;
        std::optional<LocalProjectState> project;
        std::optional<StringList> open_jobsets;
        /// UI state with no stable schema; retained verbatim (must be an object).
        std::optional<Json> net_inspector_panel;
        std::optional<GitSettings> git;
        Json extra = Json::object();

        /// A new, empty local state stamped with the current schema version.
        [[nodiscard]] static LocalState make_new();

        friend bool operator==(const LocalState&, const LocalState&) = default;
    };

}  // namespace kicad
