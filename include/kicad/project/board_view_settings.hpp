// Saved board views of the project file: layer presets, viewports and layer
// pairs.  The conventions of project.hpp apply.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad::project {

    /// `board.layer_presets[]`
    struct LayerPreset {
        std::optional<std::string> name;
        std::optional<std::int64_t> active_layer;  ///< JSON: activeLayer
        std::optional<bool> flip_board;            ///< JSON: flipBoard
        std::optional<std::vector<std::int64_t>> layers;
        std::optional<StringList> render_layers;  ///< JSON: renderLayers
        Json extra = Json::object();

        friend bool operator==(const LayerPreset&, const LayerPreset&) = default;
    };

    /// `board.viewports[]`
    struct Viewport {
        std::optional<std::string> name;
        std::optional<double> x;
        std::optional<double> y;
        std::optional<double> w;
        std::optional<double> h;
        Json extra = Json::object();

        friend bool operator==(const Viewport&, const Viewport&) = default;
    };

    /// `board.3dviewports[]`
    struct Viewport3D {
        /// JSON member names of `matrix`, in order (row-major xx..ww).
        static constexpr std::array<std::string_view, 16> matrix_member_names = {"xx", "xy", "xz", "xw", "yx", "yy", "yz", "yw",
                                                                                 "zx", "zy", "zz", "zw", "wx", "wy", "wz", "ww"};

        std::optional<std::string> name;
        std::array<std::optional<double>, 16> matrix{};
        Json extra = Json::object();

        friend bool operator==(const Viewport3D&, const Viewport3D&) = default;
    };

    /// `board.layer_pairs[]`
    struct LayerPair {
        std::optional<std::int64_t> top_layer;     ///< JSON: topLayer
        std::optional<std::int64_t> bottom_layer;  ///< JSON: bottomLayer
        std::optional<bool> enabled;
        std::optional<std::string> name;
        Json extra = Json::object();

        friend bool operator==(const LayerPair&, const LayerPair&) = default;
    };

}  // namespace kicad::project
