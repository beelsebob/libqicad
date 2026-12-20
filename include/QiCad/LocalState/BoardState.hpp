/// @file
/// Board view state of the local project state file (`board`).  The conventions
/// of Project.hpp apply.
#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::localState {

    /// A layer bitset: bit N is layer ID N.
    using LayerSet = std::bitset<128>;

    /// `board.opacity`
    struct LayerOpacity {
        std::optional<double> tracks;  ///< `tracks`: how opaque tracks are, from 0 to 1.
        std::optional<double> vias;    ///< `vias`: how opaque vias are, from 0 to 1.
        std::optional<double> pads;    ///< `pads`: how opaque pads are, from 0 to 1.
        std::optional<double> zones;   ///< `zones`: how opaque zones are, from 0 to 1.
        std::optional<double> images;  ///< `images`: how opaque images are, from 0 to 1.
        std::optional<double> shapes;  ///< `shapes`: how opaque filled shapes are, from 0 to 1.
        /// `outside_group`: how opaque what is outside the group entered is, from 0 to 1; 1 if unset.
        std::optional<double> outsideGroup;
        Json extra = Json::object();   ///< Members this library does not type, kept as read.

        friend bool operator==(const LayerOpacity&, const LayerOpacity&) = default;
    };

    /// `board.selection_filter`
    struct PcbSelectionFilter {
        std::optional<bool> lockedItems;  ///< JSON: lockedItems
        std::optional<bool> footprints;   ///< `footprints`: whether footprints can be selected.
        std::optional<bool> text;         ///< `text`: whether text can be selected.
        std::optional<bool> tracks;       ///< `tracks`: whether tracks can be selected.
        std::optional<bool> vias;         ///< `vias`: whether vias can be selected.
        std::optional<bool> pads;         ///< `pads`: whether pads can be selected.
        std::optional<bool> graphics;     ///< `graphics`: whether graphics can be selected.
        std::optional<bool> zones;        ///< `zones`: whether zones can be selected.
        std::optional<bool> keepouts;     ///< `keepouts`: whether keepout areas can be selected.
        std::optional<bool> dimensions;   ///< `dimensions`: whether dimensions can be selected.
        std::optional<bool> gridItems;    ///< JSON: gridItems
        std::optional<bool> otherItems;   ///< JSON: otherItems
        Json extra = Json::object();      ///< Members this library does not type, kept as read.

        friend bool operator==(const PcbSelectionFilter&, const PcbSelectionFilter&) = default;
    };

    /// `board` view state.
    struct BoardState {
        /// Visible layers.  Read from hexadecimal (either case, underscores
        /// ignored, at most 128 bits); written as 32 lowercase digits in groups
        /// of eight, e.g. "00000000_00000000_00000008_82002663".
        std::optional<LayerSet> visibleLayers;
        /// Render-layer names, or the single element "none".
        std::optional<StringList> visibleItems;
        std::optional<std::int64_t> activeLayer;            ///< `active_layer`: the number of the layer drawn on.
        std::optional<std::string> activeLayerPreset;       ///< `active_layer_preset`: the layer preset in use.
        std::optional<std::int64_t> highContrastMode;       ///< `high_contrast_mode`: the code of how the layers not drawn on are shown.
        std::optional<std::int64_t> netColorMode;           ///< `net_color_mode`: the code of where nets' colours are shown.
        std::optional<std::int64_t> zoneDisplayMode;        ///< `zone_display_mode`: the code of how zones are shown.
        std::optional<bool> autoTrackWidth;                 ///< `auto_track_width`: whether the width of new tracks is chosen automatically.
        std::optional<bool> prototypeZoneFills;             ///< `prototype_zone_fills`: whether prototype zone fills are on.
        StringList hiddenNets;                              ///< `hidden_nets`: the nets hidden.
        StringList hiddenNetclasses;                        ///< `hidden_netclasses`: the net classes hidden.
        std::optional<LayerOpacity> opacity;                ///< `opacity`: how opaque each kind of item is.
        std::optional<PcbSelectionFilter> selectionFilter;  ///< `selection_filter`: what can be selected.
        Json extra = Json::object();                        ///< Members this library does not type, kept as read.

        friend bool operator==(const BoardState&, const BoardState&) = default;
    };

}  // namespace qicad::localState
