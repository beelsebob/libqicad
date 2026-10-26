// Versions of library tables (`fp-lib-table`, `sym-lib-table`).
#pragma once

#include <cstdint>

namespace kicad {

    /// The version written by this library.  The version is metadata: reading
    /// does not depend on it.
    namespace lib_table_versions {
        inline constexpr std::int64_t current = 7;
    }  // namespace lib_table_versions

}  // namespace kicad
