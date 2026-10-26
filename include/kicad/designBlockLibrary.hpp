// Data model of KiCad design-block libraries (conventionally
// `LIBRARY.kicad_blocks`): directories of design blocks (see designBlock.hpp).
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
#include "kicad/designBlock.hpp"
#include "kicad/designBlockLibrary/members.hpp"

namespace kicad {

    /// The suffix a design-block library directory normally carries.  Reading
    /// accepts any directory.
    inline constexpr std::string_view designBlockLibrarySuffix = ".kicad_blocks";

    /// The contents of a design-block library directory when it was read.
    class DesignBlockLibrary {
    public:
        DesignBlockLibrary() = default;

        /// Blocks sorted by name (byte order).  The directory has no order of its
        /// own.
        [[nodiscard]] const std::vector<designBlockLibrary::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<designBlockLibrary::Item>& items() noexcept { return _items; }

        void setItems(std::vector<designBlockLibrary::Item> value) { _items = std::move(value); }

        /// Block directories that could not be read, sorted by name.  Always
        /// empty after a strict read, which fails instead.
        [[nodiscard]] const std::vector<designBlockLibrary::Failure>& failures() const noexcept { return _failures; }

        [[nodiscard]] std::vector<designBlockLibrary::Failure>& failures() noexcept { return _failures; }

        void setFailures(std::vector<designBlockLibrary::Failure> value) { _failures = std::move(value); }

        /// One DuplicateEntry warning for every group of block names (failures
        /// included) that differ only in case or Unicode normalization: distinct
        /// blocks that cannot coexist on some host filesystems.  Reported by
        /// strict reading too.
        [[nodiscard]] const std::vector<Error>& portabilityWarnings() const noexcept { return _portabilityWarnings; }

        [[nodiscard]] std::vector<Error>& portabilityWarnings() noexcept { return _portabilityWarnings; }

        void setPortabilityWarnings(std::vector<Error> value) { _portabilityWarnings = std::move(value); }

        /// The block with exactly this name, or nullptr.
        [[nodiscard]] const designBlockLibrary::Item* find(std::string_view name) const;
        [[nodiscard]] designBlockLibrary::Item* find(std::string_view name);

        friend bool operator==(const DesignBlockLibrary&, const DesignBlockLibrary&) = default;

    private:
        explicit DesignBlockLibrary(detail::Blank) {}

        std::vector<designBlockLibrary::Item> _items;
        std::vector<designBlockLibrary::Failure> _failures;
        std::vector<Error> _portabilityWarnings;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
