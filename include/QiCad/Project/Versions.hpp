/// @file
/// Schema versions of the project file (`*.kicad_pro`) and of its versioned
/// setting groups.
#pragma once

#include <cstdint>

namespace qicad::project {

    /// Current schema versions written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 4;                 ///< The project as a whole.
        inline constexpr std::int64_t netSettings = 5;             ///< Its `net_settings`.
        inline constexpr std::int64_t designSettings = 3;          ///< Its `board.design_settings`.
        inline constexpr std::int64_t schematic = 1;               ///< Its `schematic`.
        inline constexpr std::int64_t ngspice = 0;                 ///< Its `schematic.ngspice`.
        inline constexpr std::int64_t erc = 1;                     ///< Its `erc`.
        inline constexpr std::int64_t tuningProfiles = 2;          ///< Its `tuning_profiles`.
        inline constexpr std::int64_t componentClassSettings = 0;  ///< Its `component_class_settings`.
    }  // namespace versions

}  // namespace qicad::project
