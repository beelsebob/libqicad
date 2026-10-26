// Schema versions of the local project state file (`*.kicad_prl`).
#pragma once

#include <cstdint>

namespace kicad::local_state {

    /// The schema version written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 7;
    }  // namespace versions

}  // namespace kicad::local_state
