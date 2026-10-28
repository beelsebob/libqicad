// Board settings of the project file (`board`).  The conventions of Project.hpp
// apply.
#pragma once

#include <optional>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"
#include "KiCad/Project/BoardExportSettings.hpp"
#include "KiCad/Project/BoardViewSettings.hpp"
#include "KiCad/Project/DesignSettings.hpp"

namespace kicad::project {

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

}  // namespace kicad::project
