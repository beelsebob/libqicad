/// @file
/// Schema versions of database library descriptors (`*.kicad_dbl`).
#pragma once

#include <cstdint>

namespace qicad::databaseLibrary {

    /// The schema versions this library knows.
    namespace versions {
        /// Written by this library.
        inline constexpr std::int64_t current = 1;
        /// The historical schema, upgraded on reading: the columns of its
        /// `ki_description` and `ki_fp_filters` field records become table properties.
        inline constexpr std::int64_t legacy = 0;
    }  // namespace versions

}  // namespace qicad::databaseLibrary
