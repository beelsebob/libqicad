// Board settings of the project file (`board`).  The conventions of project.hpp
// apply.
#pragma once

#include <optional>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/boardExportSettings.hpp"
#include "kicad/project/boardViewSettings.hpp"
#include "kicad/project/designSettings.hpp"

namespace kicad::project {

    /// `board`
    struct BoardSettings {
        std::optional<DesignSettings> designSettings;
        std::optional<bool> zonesAllowExternalFillets;
        std::optional<std::vector<LayerPreset>> layerPresets;
        std::optional<std::vector<Viewport>> viewports;
        std::optional<std::vector<Viewport3D>> viewports3d;  ///< JSON: 3dviewports
        std::optional<std::vector<LayerPair>> layerPairs;
        std::optional<Ipc2581Settings> ipc2581;
        std::optional<IdfExportSettings> idfExport;
        Json extra = Json::object();

        friend bool operator==(const BoardSettings&, const BoardSettings&) = default;
    };

}  // namespace kicad::project
