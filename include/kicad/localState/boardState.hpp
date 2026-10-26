// Board view state of the local project state file (`board`).  The conventions
// of project.hpp apply.
#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <string>

#include "kicad/common.hpp"

namespace kicad::localState {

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
        std::optional<bool> lockedItems;  ///< JSON: lockedItems
        std::optional<bool> footprints;
        std::optional<bool> text;
        std::optional<bool> tracks;
        std::optional<bool> vias;
        std::optional<bool> pads;
        std::optional<bool> graphics;
        std::optional<bool> zones;
        std::optional<bool> keepouts;
        std::optional<bool> dimensions;
        std::optional<bool> gridItems;   ///< JSON: gridItems
        std::optional<bool> otherItems;  ///< JSON: otherItems
        Json extra = Json::object();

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
        std::optional<std::int64_t> activeLayer;
        std::optional<std::string> activeLayerPreset;
        std::optional<std::int64_t> highContrastMode;
        std::optional<std::int64_t> netColorMode;
        std::optional<std::int64_t> zoneDisplayMode;
        std::optional<bool> autoTrackWidth;
        std::optional<bool> prototypeZoneFills;
        std::optional<StringList> hiddenNets;
        std::optional<StringList> hiddenNetclasses;
        std::optional<LayerOpacity> opacity;
        std::optional<PcbSelectionFilter> selectionFilter;
        Json extra = Json::object();

        friend bool operator==(const BoardState&, const BoardState&) = default;
    };

}  // namespace kicad::localState
