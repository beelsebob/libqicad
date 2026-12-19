/// @file
/// Saved board views of the project file: layer presets, viewports and layer
/// pairs.  The conventions of Project.hpp apply.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `board.layer_presets[]`
    struct LayerPreset {
        std::optional<std::string> name;          ///< `name`: the preset's name.
        std::optional<std::int64_t> activeLayer;  ///< JSON: activeLayer
        std::optional<bool> flipBoard;            ///< JSON: flipBoard
        std::vector<std::int64_t> layers;         ///< `layers`: the numbers of the layers shown.
        StringList renderLayers;                  ///< JSON: renderLayers
        Json extra = Json::object();              ///< Members this library does not type, kept as read.

        friend bool operator==(const LayerPreset&, const LayerPreset&) = default;
    };

    /// `board.viewports[]`
    struct Viewport {
        std::optional<std::string> name;  ///< `name`: the view's name.
        std::optional<double> x;          ///< `x`: the x of the area shown.
        std::optional<double> y;          ///< `y`: the y of the area shown.
        std::optional<double> w;          ///< `w`: how wide the area shown is.
        std::optional<double> h;          ///< `h`: how high the area shown is.
        Json extra = Json::object();      ///< Members this library does not type, kept as read.

        friend bool operator==(const Viewport&, const Viewport&) = default;
    };

    /// `board.3dviewports[]`
    struct Viewport3D {
        /// JSON member names of `matrix`, in order (row-major xx..ww).
        static constexpr std::array<std::string_view, 16> matrixMemberNames = {"xx", "xy", "xz", "xw", "yx", "yy", "yz", "yw",
                                                                               "zx", "zy", "zz", "zw", "wx", "wy", "wz", "ww"};

        std::optional<std::string> name;                 ///< `name`: the view's name.
        std::array<std::optional<double>, 16> matrix{};  ///< The matrix of the view, its elements `xx`, `xy` and so on to `ww`.
        Json extra = Json::object();                     ///< Members this library does not type, kept as read.

        friend bool operator==(const Viewport3D&, const Viewport3D&) = default;
    };

    /// `board.layer_pairs[]`
    struct LayerPair {
        std::optional<std::int64_t> topLayer;     ///< JSON: topLayer
        std::optional<std::int64_t> bottomLayer;  ///< JSON: bottomLayer
        std::optional<bool> enabled;              ///< `enabled`: whether it is offered.
        std::optional<std::string> name;          ///< `name`: the pair's name.
        Json extra = Json::object();              ///< Members this library does not type, kept as read.

        friend bool operator==(const LayerPair&, const LayerPair&) = default;
    };

}  // namespace qicad::project
