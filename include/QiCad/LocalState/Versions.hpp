/// @file
/// Schema versions of the local project state file (`*.kicad_prl`).
#pragma once

#include <cstdint>

namespace qicad::localState {

    /// The schema version written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 7;  ///< The version this library writes.
    }  // namespace versions

}  // namespace qicad::localState
