// Data model of KiCad design-block libraries (conventionally
// `LIBRARY.kicad_blocks`): directories of design blocks (see DesignBlock.hpp).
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

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/DesignBlock.hpp"
#include "KiCad/DesignBlockLibrary/Members.hpp"

namespace kicad {

    /// The suffix a design-block library directory normally carries.  Reading
    /// accepts any directory.
    inline constexpr std::string_view designBlockLibrarySuffix = ".kicad_blocks";

    /// The contents of a design-block library directory when it was read.
    class DesignBlockLibrary {
    public:
        DesignBlockLibrary() = default;

        /// Copying is explicit (`DesignBlockLibrary copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit DesignBlockLibrary(const DesignBlockLibrary&) = default;
        DesignBlockLibrary(DesignBlockLibrary&&) noexcept = default;
        DesignBlockLibrary& operator=(const DesignBlockLibrary&) = delete;
        DesignBlockLibrary& operator=(DesignBlockLibrary&&) noexcept = default;
        ~DesignBlockLibrary() = default;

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

        // --- reading and writing --------------------------------------------------

        /// Create an empty library directory (and any missing parents).  The name
        /// must end in ".kicad_blocks".  An existing directory is accepted as it is.
        [[nodiscard]] static Result<void> create(const std::filesystem::path& directory);

        /// The blocks of a library directory, sorted by name, without reading them.
        /// Blocks with invalid names are listed too.
        [[nodiscard]] static Result<std::vector<designBlockLibrary::Member>> list(const std::filesystem::path& directory);

        /// Read every block.  Strictly, the first block that cannot be read fails the
        /// whole read, with an error naming it.  In lenient mode reading is
        /// best-effort: a block whose name is invalid is reported in
        /// DesignBlockLibrary::failures, and other problems are recorded on the
        /// block.  In both modes, names that differ only in case or Unicode
        /// normalization are distinct blocks, reported in
        /// DesignBlockLibrary::portabilityWarnings.
        [[nodiscard]] static Result<DesignBlockLibrary> read(const std::filesystem::path& directory);
        [[nodiscard]] static Result<ReadResult<DesignBlockLibrary>> read(const std::filesystem::path& directory, const ReadOptions& options,
                                                                         designBlock::Parts parts = {});

        /// Read the block named exactly `name`.  A missing block is an
        /// ErrorCode::IoError; a name that cannot denote a child directory (empty or
        /// containing a path separator or NUL) is an ErrorCode::InvalidArgument.
        [[nodiscard]] static Result<designBlockLibrary::Item> readItem(const std::filesystem::path& directory, std::string_view name);
        [[nodiscard]] static Result<ReadResult<designBlockLibrary::Item>> readItem(const std::filesystem::path& directory, std::string_view name,
                                                                                   const ReadOptions& options, designBlock::Parts parts = {});

        /// Delete the block named exactly `name`, found as by
        /// DesignBlockLibrary::readItem.  Unless `removeUnrelated` is set, a block
        /// directory that also holds anything other than its payload and metadata
        /// files is left untouched and the call fails with
        /// ErrorCode::InvalidArgument listing those entries.
        [[nodiscard]] static Result<void> deleteItem(const std::filesystem::path& directory, std::string_view name, bool removeUnrelated = false);

        friend bool operator==(const DesignBlockLibrary&, const DesignBlockLibrary&) = default;

    private:
        explicit DesignBlockLibrary(detail::Blank) {}

        std::vector<designBlockLibrary::Item> _items;
        std::vector<designBlockLibrary::Failure> _failures;
        std::vector<Error> _portabilityWarnings;

        friend struct detail::DocumentAccess;
    };

    using DesignBlockLibraryPtr = std::shared_ptr<DesignBlockLibrary>;

}  // namespace kicad
