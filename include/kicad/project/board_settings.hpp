// Board settings of the project file (`board`).  The conventions of project.hpp
// apply.
#pragma once

#include <optional>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/project/board_export_settings.hpp"
#include "kicad/project/board_view_settings.hpp"
#include "kicad/project/design_settings.hpp"

namespace kicad::project {

    /// `board`
    struct BoardSettings {
        std::optional<DesignSettings> design_settings;
        std::optional<bool> zones_allow_external_fillets;
        std::optional<std::vector<LayerPreset>> layer_presets;
        std::optional<std::vector<Viewport>> viewports;
        std::optional<std::vector<Viewport3D>> viewports_3d;  ///< JSON: 3dviewports
        std::optional<std::vector<LayerPair>> layer_pairs;
        std::optional<Ipc2581Settings> ipc2581;
        std::optional<IdfExportSettings> idf_export;
        Json extra = Json::object();

        friend bool operator==(const BoardSettings&, const BoardSettings&) = default;
    };

}  // namespace kicad::project
