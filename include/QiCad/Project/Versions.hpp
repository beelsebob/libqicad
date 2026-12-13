// Schema versions of the project file (`*.kicad_pro`) and of its versioned
// setting groups.
#pragma once

#include <cstdint>

namespace qicad::project {

    /// Current schema versions written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 4;
        inline constexpr std::int64_t netSettings = 5;
        inline constexpr std::int64_t designSettings = 3;
        inline constexpr std::int64_t schematic = 1;
        inline constexpr std::int64_t ngspice = 0;
        inline constexpr std::int64_t erc = 1;
        inline constexpr std::int64_t tuningProfiles = 2;
        inline constexpr std::int64_t componentClassSettings = 0;
    }  // namespace versions

}  // namespace qicad::project
