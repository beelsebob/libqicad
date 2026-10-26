// Data model of KiCad design-block libraries (conventionally
// `LIBRARY.kicad_blocks`): directories of design blocks (see design_block.hpp).
//
// A library is a directory whose immediate child directories (or links to
// them) named `NAME.kicad_block`, with exactly that suffix, are its blocks.
// Only those children are looked at: nothing is searched recursively.  The
// block name is the directory name with the final suffix removed once, and is
// compared exactly, byte for byte, with no case folding or Unicode
// normalization, so two entries never share a name.  Names that differ only
// in case or normalization are distinct blocks, with a portability warning.
// The library-table nickname is not stored anywhere in the library.
#pragma once

#include <string_view>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/design_block.hpp"
#include "kicad/design_block_library/members.hpp"

namespace kicad {

    /// The suffix a design-block library directory normally carries.  Reading
    /// accepts any directory.
    inline constexpr std::string_view design_block_library_suffix = ".kicad_blocks";

    /// The contents of a design-block library directory when it was read.
    struct DesignBlockLibrary {
        /// Blocks sorted by name (byte order).  The directory has no order of its
        /// own.
        std::vector<design_block_library::Item> items;
        /// Block directories that could not be read, sorted by name.  Always
        /// empty after a strict read, which fails instead.
        std::vector<design_block_library::Failure> failures;
        /// One DuplicateEntry warning for every group of block names (failures
        /// included) that differ only in case or Unicode normalization: distinct
        /// blocks that cannot coexist on some host filesystems.  Reported by
        /// strict reading too.
        std::vector<Error> portability_warnings;

        /// The block with exactly this name, or nullptr.
        [[nodiscard]] const design_block_library::Item* find(std::string_view name) const;
        [[nodiscard]] design_block_library::Item* find(std::string_view name);

        friend bool operator==(const DesignBlockLibrary&, const DesignBlockLibrary&) = default;
    };

}  // namespace kicad
