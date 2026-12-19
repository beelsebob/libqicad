/// @file
/// Format versions of the custom design-rules file (`*.kicad_dru`).
#pragma once

#include <cstdint>

namespace qicad::customRules {

    /// Format versions of the custom design-rules file.
    namespace versions {
        /// The version this library writes.  Later versions are read (their clauses
        /// are still validated against the vocabulary below) but not written back
        /// unless the downgrade is explicit.
        inline constexpr std::int64_t current = 2;
    }  // namespace versions

}  // namespace qicad::customRules
