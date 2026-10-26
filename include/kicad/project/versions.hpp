// Schema versions of the project file (`*.kicad_pro`) and of its versioned
// setting groups.
#pragma once

#include <cstdint>

namespace kicad::project {

    /// Current schema versions written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 4;
        inline constexpr std::int64_t net_settings = 5;
        inline constexpr std::int64_t design_settings = 3;
        inline constexpr std::int64_t erc = 1;
        inline constexpr std::int64_t tuning_profiles = 2;
        inline constexpr std::int64_t component_class_settings = 0;
    }  // namespace versions

}  // namespace kicad::project
