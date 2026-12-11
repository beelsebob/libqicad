// Board settings of the project file (`board`).  The conventions of Project.hpp
// apply.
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
        std::optional<DesignSettings> designSettings;
        std::optional<bool> zonesAllowExternalFillets;
        std::vector<LayerPreset> layerPresets;
        std::vector<Viewport> viewports;
        std::vector<Viewport3D> viewports3d;  ///< JSON: 3dviewports
        std::vector<LayerPair> layerPairs;
        std::optional<Ipc2581Settings> ipc2581Settings;
        std::optional<IdfExportSettings> idfExportSettings;
        Json extra = Json::object();

        friend bool operator==(const BoardSettings&, const BoardSettings&) = default;
    };

}  // namespace qicad::project
