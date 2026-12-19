/// @file
/// Board settings of the project file (`board`).  The conventions of Project.hpp
/// apply.
#pragma once

#include <optional>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project/BoardExportSettings.hpp"
#include "QiCad/Project/BoardViewSettings.hpp"
#include "QiCad/Project/DesignSettings.hpp"

namespace qicad::project {

    /// `board`
    struct BoardSettings {
        std::optional<DesignSettings> designSettings;        ///< `design_settings`: design rules, and the defaults of new items.
        std::vector<LayerPreset> layerPresets;               ///< `layer_presets`: sets of layers to show, by name.
        std::vector<Viewport> viewports;                     ///< `viewports`: views of the board, by name.
        std::vector<Viewport3D> viewports3d;                 ///< JSON: 3dviewports
        std::vector<LayerPair> layerPairs;                   ///< `layer_pairs`: the pairs of layers offered for routing.
        std::optional<Ipc2581Settings> ipc2581Settings;      ///< `ipc2581`: what an IPC-2581 export starts from.
        std::optional<IdfExportSettings> idfExportSettings;  ///< `idf_export`: what an IDF export starts from.
        Json extra = Json::object();                         ///< Members this library does not type, kept as read.

        friend bool operator==(const BoardSettings&, const BoardSettings&) = default;
    };

}  // namespace qicad::project
