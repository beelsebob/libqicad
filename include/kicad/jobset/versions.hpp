// Schema versions of jobsets (`*.kicad_jobset`).
#pragma once

#include <cstdint>

namespace kicad::jobset {

    /// The schema version written by this library.
    namespace versions {
        inline constexpr std::int64_t current = 1;
    }  // namespace versions

}  // namespace kicad::jobset
