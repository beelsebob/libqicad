// Schema versions of jobsets (`*.kicad_jobset`).
#pragma once

#include <cstdint>

namespace kicad {

    /// The schema version written by this library.
    namespace jobset_versions {
        inline constexpr std::int64_t current = 1;
    }  // namespace jobset_versions

}  // namespace kicad
