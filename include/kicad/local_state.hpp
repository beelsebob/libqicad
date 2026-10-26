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
        Opt<double> tracks;
        Opt<double> vias;
        Opt<double> pads;
        Opt<double> zones;
        Opt<double> images;
        Opt<double> shapes;
        Json extra = Json::object();

        friend bool operator==(const LayerOpacity&, const LayerOpacity&) = default;
    };

    /// `board.selection_filter`
    struct PcbSelectionFilter {
        Opt<bool> locked_items;  ///< JSON: lockedItems
        Opt<bool> footprints;
        Opt<bool> text;
        Opt<bool> tracks;
        Opt<bool> vias;
        Opt<bool> pads;
        Opt<bool> graphics;
        Opt<bool> zones;
        Opt<bool> keepouts;
        Opt<bool> dimensions;
        Opt<bool> grid_items;   ///< JSON: gridItems
        Opt<bool> other_items;  ///< JSON: otherItems
        Json extra = Json::object();

        friend bool operator==(const PcbSelectionFilter&, const PcbSelectionFilter&) = default;
    };

    /// `schematic.selection_filter`
    struct SchematicSelectionFilter {
        Opt<bool> locked_items;  ///< JSON: lockedItems
        Opt<bool> symbols;
        Opt<bool> text;
        Opt<bool> wires;
        Opt<bool> labels;
        Opt<bool> pins;
        Opt<bool> graphics;
        Opt<bool> images;
        Opt<bool> rule_areas;   ///< JSON: ruleAreas
        Opt<bool> other_items;  ///< JSON: otherItems
        Json extra = Json::object();

        friend bool operator==(const SchematicSelectionFilter&, const SchematicSelectionFilter&) = default;
    };

    /// `board` view state.
    struct LocalBoardState {
        /// Visible layers.  Read from hexadecimal (either case, underscores
        /// ignored, at most 128 bits); written as 32 lowercase digits in groups
        /// of eight, e.g. "00000000_00000000_00000008_82002663".
        Opt<LayerSet> visible_layers;
        /// Render-layer names, or the single element "none".
        Opt<StringList> visible_items;
        Opt<std::int64_t> active_layer;
        Opt<std::string> active_layer_preset;
        Opt<std::int64_t> high_contrast_mode;
        Opt<std::int64_t> net_color_mode;
        Opt<std::int64_t> zone_display_mode;
        Opt<bool> auto_track_width;
        Opt<bool> prototype_zone_fills;
        Opt<StringList> hidden_nets;
        Opt<StringList> hidden_netclasses;
        Opt<LayerOpacity> opacity;
        Opt<PcbSelectionFilter> selection_filter;
        Json extra = Json::object();

        friend bool operator==(const LocalBoardState&, const LocalBoardState&) = default;
    };

    struct LocalSchematicState {
        Opt<SchematicSelectionFilter> selection_filter;
        Opt<StringList> hierarchy_collapsed;
        Json extra = Json::object();

        friend bool operator==(const LocalSchematicState&, const LocalSchematicState&) = default;
    };

    /// `project.files[].window`
    struct WindowState {
        Opt<std::int64_t> size_x;
        Opt<std::int64_t> size_y;
        Opt<std::int64_t> pos_x;
        Opt<std::int64_t> pos_y;
        Opt<std::int64_t> display;
        Opt<bool> maximized;
        Json extra = Json::object();

        friend bool operator==(const WindowState&, const WindowState&) = default;
    };

    /// `project.files[]`
    struct FileState {
        Opt<std::string> name;
        Opt<bool> open;
        Opt<WindowState> window;
        Json extra = Json::object();

        friend bool operator==(const FileState&, const FileState&) = default;
    };

    struct LocalProjectState {
        Opt<std::vector<FileState>> files;
        Json extra = Json::object();

        friend bool operator==(const LocalProjectState&, const LocalProjectState&) = default;
    };

    /// `git`: Git integration preferences.  May contain sensitive local
    /// configuration; see WriteOptions::omit_git_settings.
    struct GitSettings {
        /// Every member other than `integration_disabled`: preference strings.
        StringMap preferences;
        Opt<bool> integration_disabled;
        Json extra = Json::object();

        friend bool operator==(const GitSettings&, const GitSettings&) = default;
    };

    /// A `.kicad_prl` document.
    struct LocalState {
        Opt<Meta> meta;
        Opt<LocalBoardState> board;
        Opt<LocalSchematicState> schematic;
        Opt<LocalProjectState> project;
        Opt<StringList> open_jobsets;
        /// UI state with no stable schema; retained verbatim (must be an object).
        Opt<Json> net_inspector_panel;
        Opt<GitSettings> git;
        Json extra = Json::object();

        /// A new, empty local state stamped with the current schema version.
        [[nodiscard]] static LocalState make_new();

        friend bool operator==(const LocalState&, const LocalState&) = default;
    };

}  // namespace kicad
