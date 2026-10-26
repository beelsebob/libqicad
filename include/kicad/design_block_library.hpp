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
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/design_block.hpp"
#include "kicad/design_block_library/members.hpp"

namespace kicad {

    /// The suffix a design-block library directory normally carries.  Reading
    /// accepts any directory.
    inline constexpr std::string_view design_block_library_suffix = ".kicad_blocks";

    /// The contents of a design-block library directory when it was read.
    class DesignBlockLibrary {
    public:
        DesignBlockLibrary() = default;

        /// Blocks sorted by name (byte order).  The directory has no order of its
        /// own.
        [[nodiscard]] const std::vector<design_block_library::Item>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<design_block_library::Item>& items() noexcept { return items_; }

        void set_items(std::vector<design_block_library::Item> value) { items_ = std::move(value); }

        /// Block directories that could not be read, sorted by name.  Always
        /// empty after a strict read, which fails instead.
        [[nodiscard]] const std::vector<design_block_library::Failure>& failures() const noexcept { return failures_; }

        [[nodiscard]] std::vector<design_block_library::Failure>& failures() noexcept { return failures_; }

        void set_failures(std::vector<design_block_library::Failure> value) { failures_ = std::move(value); }

        /// One DuplicateEntry warning for every group of block names (failures
        /// included) that differ only in case or Unicode normalization: distinct
        /// blocks that cannot coexist on some host filesystems.  Reported by
        /// strict reading too.
        [[nodiscard]] const std::vector<Error>& portability_warnings() const noexcept { return portability_warnings_; }

        [[nodiscard]] std::vector<Error>& portability_warnings() noexcept { return portability_warnings_; }

        void set_portability_warnings(std::vector<Error> value) { portability_warnings_ = std::move(value); }

        /// The block with exactly this name, or nullptr.
        [[nodiscard]] const design_block_library::Item* find(std::string_view name) const;
        [[nodiscard]] design_block_library::Item* find(std::string_view name);

        friend bool operator==(const DesignBlockLibrary&, const DesignBlockLibrary&) = default;

    private:
        explicit DesignBlockLibrary(detail::Blank) {}

        std::vector<design_block_library::Item> items_;
        std::vector<design_block_library::Failure> failures_;
        std::vector<Error> portability_warnings_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
