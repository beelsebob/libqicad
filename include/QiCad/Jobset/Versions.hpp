/// @file
/// Schema versions of jobsets (`*.kicad_jobset`).
#pragma once

#include <cstdint>

namespace qicad::jobset {

    /// The schema version written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 1;  ///< The version this library writes.
    }  // namespace versions

}  // namespace qicad::jobset
