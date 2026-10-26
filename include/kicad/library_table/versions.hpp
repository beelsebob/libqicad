// Versions of library tables (`fp-lib-table`, `sym-lib-table`).
#pragma once

#include <cstdint>

namespace kicad::library_table {

    /// The version written by this library.  The version is metadata: reading
    /// does not depend on it.
    namespace versions {
        inline constexpr std::int64_t current = 7;
    }  // namespace versions

}  // namespace kicad::library_table
