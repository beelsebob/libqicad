// Data model of a KiCad footprint library directory (conventionally
// `NAME.pretty`).
//
// A footprint library is not a document: it is a directory whose immediate
// regular files named `ITEM.kicad_mod` are its members, one footprint each.
// There is no header, manifest, index or library-wide version.  The item name
// is the file-name stem (the extension removed once: `A.B.kicad_mod` is item
// `A.B`), never the name written inside the footprint record.  Other files and
// subdirectories are not members: they are never parsed, and are left in place
// when items are written or deleted.
//
// Item identity is exact and case-sensitive: names are compared as text,
// byte for byte, with no case folding, and the extension must be exactly
// lower-case `.kicad_mod`.  Every such file is a candidate member, dot-prefixed
// ones (`._NAME.kicad_mod`) included.  Names that differ only by case are
// distinct items; lenient reading warns that such a library is not portable
// to case-insensitive filesystems.  Portability rules on names
// (isPortableFootprintItemName) are a write policy: existing members are
// read whatever their names.
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/FootprintLibrary/Members.hpp"

namespace kicad {

    /// The suffix a footprint-library directory should carry to be discovered by
    /// tools scanning a library location.  Reading accepts any directory.
    inline constexpr std::string_view footprintLibrarySuffix = ".pretty";

    /// The extension of a footprint-library member file.
    inline constexpr std::string_view footprintItemExtension = ".kicad_mod";

    /// Whether `name` is a portable footprint-library item name, i.e. one that
    /// can be written as `name.kicad_mod` on every common host filesystem: valid,
    /// nonempty UTF-8 other than `.` and `..`, without control characters
    /// (NUL included) or any of `/ \ : * ? " < > |`, not a reserved device name
    /// (`CON`, `PRN`, `AUX`, `NUL`, `COM0`-`COM9`, `LPT0`-`LPT9`, in any case,
    /// alone or before a dot), and at most 245 bytes long, so that the member's
    /// file name fits the common 255-byte limit.  This is this library's write
    /// policy for new output, not a format rule: members are read whatever their
    /// names.
    [[nodiscard]] bool isPortableFootprintItemName(std::string_view name) noexcept;

    /// The contents of a footprint-library directory when it was read.
    class FootprintLibrary {
    public:
        FootprintLibrary() = default;

        /// Copying is explicit (`FootprintLibrary copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit FootprintLibrary(const FootprintLibrary&) = default;
        FootprintLibrary(FootprintLibrary&&) noexcept = default;
        FootprintLibrary& operator=(const FootprintLibrary&) = delete;
        FootprintLibrary& operator=(FootprintLibrary&&) noexcept = default;
        ~FootprintLibrary() = default;

        /// Items sorted by name (byte order).  The directory has no item order of
        /// its own.
        [[nodiscard]] const std::vector<footprintLibrary::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<footprintLibrary::Item>& items() noexcept { return _items; }

        void setItems(std::vector<footprintLibrary::Item> value) { _items = std::move(value); }

        /// Members that could not be read, sorted by name.  Always empty after a
        /// strict read, which fails instead.
        [[nodiscard]] const std::vector<footprintLibrary::Failure>& failures() const noexcept { return _failures; }

        [[nodiscard]] std::vector<footprintLibrary::Failure>& failures() noexcept { return _failures; }

        void setFailures(std::vector<footprintLibrary::Failure> value) { _failures = std::move(value); }

        /// The item with exactly this name, or nullptr.
        [[nodiscard]] const footprintLibrary::Item* find(std::string_view name) const;
        [[nodiscard]] footprintLibrary::Item* find(std::string_view name);

        // --- reading and writing --------------------------------------------------
        //
        // Every member is read and written as a
        // standalone .kicad_mod file, with the rules of Footprint.  `name` arguments are item
        // names (file-name stems), never paths: a name that is empty, `.`, `..`, or
        // contains a path separator or NUL fails with ErrorCode::InvalidArgument.

        /// Create an empty library directory (and any missing parents).  The name
        /// must end in ".pretty".  An existing directory is accepted as it is.
        [[nodiscard]] static Result<void> create(const std::filesystem::path& directory);

        /// The members of a library directory, sorted by name, without reading them.
        [[nodiscard]] static Result<std::vector<footprintLibrary::Member>> list(const std::filesystem::path& directory);

        /// Read every member.  Strictly, the first member that cannot be read fails
        /// the whole read, with an error naming it.  In lenient mode reading is
        /// best-effort: such members are reported in FootprintLibrary::failures,
        /// and the diagnostics hold those of the members read (each naming its
        /// file) plus a DuplicateEntry portability warning for every group of member
        /// names that differ only in the case of ASCII letters (valid, distinct
        /// items that cannot coexist on a case-insensitive filesystem).
        [[nodiscard]] static Result<FootprintLibrary> read(const std::filesystem::path& directory);
        [[nodiscard]] static Result<ReadResult<FootprintLibrary>> read(const std::filesystem::path& directory, const ReadOptions& options);

        /// Read the item named exactly `name` (case-sensitively).  A missing item is
        /// an ErrorCode::IoError.
        [[nodiscard]] static Result<Footprint> readItem(const std::filesystem::path& directory, std::string_view name);
        [[nodiscard]] static Result<ReadResult<Footprint>> readItem(const std::filesystem::path& directory, std::string_view name, const ReadOptions& options);

        /// Delete one item's member file, found as by FootprintLibrary::readItem.
        [[nodiscard]] static Result<void> deleteItem(const std::filesystem::path& directory, std::string_view name);

        /// Delete a library directory with its members.  Unless
        /// `removeNonMembers` is set, a directory that also holds anything other
        /// than member files (subdirectories, other files, links to either) is left
        /// untouched and the call fails with ErrorCode::InvalidArgument listing them.
        [[nodiscard]] static Result<void> deleteLibrary(const std::filesystem::path& directory, bool removeNonMembers = false);

        friend bool operator==(const FootprintLibrary&, const FootprintLibrary&) = default;

    private:
        explicit FootprintLibrary(detail::Blank) {}

        std::vector<footprintLibrary::Item> _items;
        std::vector<footprintLibrary::Failure> _failures;

        friend struct detail::DocumentAccess;
    };

    using FootprintLibraryPtr = std::shared_ptr<FootprintLibrary>;

}  // namespace kicad
