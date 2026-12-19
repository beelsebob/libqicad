/// @file
/// Data model of KiCad design-block libraries (conventionally
/// `LIBRARY.kicad_blocks`): directories of design blocks (see DesignBlock.hpp).
///
/// A library is a directory whose immediate child directories (or links to
/// them) named `NAME.kicad_block`, with exactly that suffix, are its blocks.
/// Only those children are looked at: nothing is searched recursively.  The
/// block name is the directory name with the final suffix removed once, and is
/// compared exactly, byte for byte, with no case folding or Unicode
/// normalization, so two entries never share a name.  Names that differ only
/// in case or normalization are distinct blocks, with a portability warning.
/// The library-table nickname is not stored anywhere in the library.
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlockLibrary/Members.hpp"
#include "QiCad/Document.hpp"

namespace qicad {

    /// The suffix a design-block library directory normally carries.  Reading
    /// accepts any directory.
    inline constexpr std::string_view designBlockLibrarySuffix = ".kicad_blocks";

    namespace designBlockLibrary {

        /// The content of a DesignBlockLibrary: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// Blocks sorted by name (byte order).  The directory has no order of its
            /// own.
            std::vector<designBlockLibrary::Item> items;
            /// Block directories that could not be read, sorted by name.  Always
            /// empty after a strict read, which fails instead.
            std::vector<designBlockLibrary::Failure> failures;
            /// One DuplicateEntry warning for every group of block names (failures
            /// included) that differ only in case or Unicode normalization: distinct
            /// blocks that cannot coexist on some host filesystems.  Reported by
            /// strict reading too.
            std::vector<Error> portabilityWarnings;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace designBlockLibrary

    /// The contents of a design-block library directory when it was read.
    class DesignBlockLibrary : public Document<DesignBlockLibrary, designBlockLibrary::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit DesignBlockLibrary(designBlockLibrary::Content content) : Document(std::move(content)) {}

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
        [[nodiscard]] const std::vector<designBlockLibrary::Item>& items() const noexcept { return content().items; }

        /// Block directories that could not be read, sorted by name.  Always
        /// empty after a strict read, which fails instead.
        [[nodiscard]] const std::vector<designBlockLibrary::Failure>& failures() const noexcept { return content().failures; }

        /// One DuplicateEntry warning for every group of block names (failures
        /// included) that differ only in case or Unicode normalization: distinct
        /// blocks that cannot coexist on some host filesystems.  Reported by
        /// strict reading too.
        [[nodiscard]] const std::vector<Error>& portabilityWarnings() const noexcept { return content().portabilityWarnings; }

        /// The block with exactly this name, or nullptr.
        [[nodiscard]] const designBlockLibrary::Item* find(std::string_view name) const;

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&designBlockLibrary::Content::items); }

        /// The index in `items` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&designBlockLibrary::Content::items, id); }

        /// The element of `items` with this identifier, or nullptr.
        [[nodiscard]] const designBlockLibrary::Item* find(ItemId id) const { return findIn(&designBlockLibrary::Content::items, id); }

        /// The identifier of each element of `failures`, by index.
        [[nodiscard]] const std::vector<ItemId>& failureIds() const { return idsOf(&designBlockLibrary::Content::failures); }

        /// The index in `failures` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfFailure(ItemId id) const { return indexIn(&designBlockLibrary::Content::failures, id); }

        /// The element of `failures` with this identifier, or nullptr.
        [[nodiscard]] const designBlockLibrary::Failure* findFailure(ItemId id) const { return findIn(&designBlockLibrary::Content::failures, id); }

        /// The identifier of each element of `portabilityWarnings`, by index.
        [[nodiscard]] const std::vector<ItemId>& portabilityWarningIds() const { return idsOf(&designBlockLibrary::Content::portabilityWarnings); }

        /// The index in `portabilityWarnings` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfPortabilityWarning(ItemId id) const {
            return indexIn(&designBlockLibrary::Content::portabilityWarnings, id);
        }

        /// The element of `portabilityWarnings` with this identifier, or nullptr.
        [[nodiscard]] const Error* findPortabilityWarning(ItemId id) const { return findIn(&designBlockLibrary::Content::portabilityWarnings, id); }

        /// @name Reading and writing
        /// @{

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
        /// As read(), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<DesignBlockLibrary>> read(const std::filesystem::path& directory, const ReadOptions& options,
                                                                         designBlock::Parts parts = {});

        /// Read the block named exactly `name`.  A missing block is an
        /// ErrorCode::IoError; a name that cannot denote a child directory (empty or
        /// containing a path separator or NUL) is an ErrorCode::InvalidArgument.
        [[nodiscard]] static Result<designBlockLibrary::Item> readItem(const std::filesystem::path& directory, std::string_view name);
        /// As readItem(), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<designBlockLibrary::Item>> readItem(const std::filesystem::path& directory, std::string_view name,
                                                                                   const ReadOptions& options, designBlock::Parts parts = {});

        /// Delete the block named exactly `name`, found as by
        /// DesignBlockLibrary::readItem.  Unless `removeUnrelated` is set, a block
        /// directory that also holds anything other than its payload and metadata
        /// files is left untouched and the call fails with
        /// ErrorCode::InvalidArgument listing those entries.
        [[nodiscard]] static Result<void> deleteItem(const std::filesystem::path& directory, std::string_view name, bool removeUnrelated = false);

        friend bool operator==(const DesignBlockLibrary&, const DesignBlockLibrary&) = default;
        /// @}
    };

    /// Changes a DesignBlockLibrary within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<DesignBlockLibrary> : public detail::MutableBase<DesignBlockLibrary> {
    public:
        using MutableBase::MutableBase;

        /// Replace all of `items`; every element gets a new identifier.
        void setItems(std::vector<designBlockLibrary::Item> value) { set(&designBlockLibrary::Content::items, std::move(value)); }

        /// Replace all of `failures`; every element gets a new identifier.
        void setFailures(std::vector<designBlockLibrary::Failure> value) { set(&designBlockLibrary::Content::failures, std::move(value)); }

        /// Replace all of `portabilityWarnings`; every element gets a new identifier.
        void setPortabilityWarnings(std::vector<Error> value) { set(&designBlockLibrary::Content::portabilityWarnings, std::move(value)); }

        /// Append to `items`, returning the new element's identifier.
        ItemId addItem(designBlockLibrary::Item value) { return add(&designBlockLibrary::Content::items, std::move(value)); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, designBlockLibrary::Item value) {
            return insert(&designBlockLibrary::Content::items, index, std::move(value));
        }

        /// Remove the element of `items` with this identifier.
        [[nodiscard]] Result<void> removeItem(ItemId id) { return remove(&designBlockLibrary::Content::items, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, designBlockLibrary::Item value) {
            return replace(&designBlockLibrary::Content::items, id, std::move(value));
        }

        /// Append to `failures`, returning the new element's identifier.
        ItemId addFailure(designBlockLibrary::Failure value) { return add(&designBlockLibrary::Content::failures, std::move(value)); }

        /// Insert into `failures` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertFailure(std::size_t index, designBlockLibrary::Failure value) {
            return insert(&designBlockLibrary::Content::failures, index, std::move(value));
        }

        /// Remove the element of `failures` with this identifier.
        [[nodiscard]] Result<void> removeFailure(ItemId id) { return remove(&designBlockLibrary::Content::failures, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceFailure(ItemId id, designBlockLibrary::Failure value) {
            return replace(&designBlockLibrary::Content::failures, id, std::move(value));
        }

        /// Append to `portabilityWarnings`, returning the new element's identifier.
        ItemId addPortabilityWarning(Error value) { return add(&designBlockLibrary::Content::portabilityWarnings, std::move(value)); }

        /// Insert into `portabilityWarnings` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertPortabilityWarning(std::size_t index, Error value) {
            return insert(&designBlockLibrary::Content::portabilityWarnings, index, std::move(value));
        }

        /// Remove the element of `portabilityWarnings` with this identifier.
        [[nodiscard]] Result<void> removePortabilityWarning(ItemId id) { return remove(&designBlockLibrary::Content::portabilityWarnings, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replacePortabilityWarning(ItemId id, Error value) {
            return replace(&designBlockLibrary::Content::portabilityWarnings, id, std::move(value));
        }
    };

    /// A shared DesignBlockLibrary.
    using DesignBlockLibraryPtr = std::shared_ptr<DesignBlockLibrary>;

}  // namespace qicad
