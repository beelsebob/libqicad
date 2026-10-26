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
// (is_portable_footprint_item_name) are a write policy: existing members are
// read whatever their names.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/board.hpp"
#include "kicad/common.hpp"

namespace kicad {

    /// The suffix a footprint-library directory should carry to be discovered by
    /// tools scanning a library location.  Reading accepts any directory.
    inline constexpr std::string_view footprint_library_suffix = ".pretty";

    /// The extension of a footprint-library member file.
    inline constexpr std::string_view footprint_item_extension = ".kicad_mod";

    /// Whether `name` is a portable footprint-library item name, i.e. one that
    /// can be written as `name.kicad_mod` on every common host filesystem: valid,
    /// nonempty UTF-8 other than `.` and `..`, without control characters
    /// (NUL included) or any of `/ \ : * ? " < > |`, not a reserved device name
    /// (`CON`, `PRN`, `AUX`, `NUL`, `COM0`-`COM9`, `LPT0`-`LPT9`, in any case,
    /// alone or before a dot), and at most 245 bytes long, so that the member's
    /// file name fits the common 255-byte limit.  This is this library's write
    /// policy for new output, not a format rule: members are read whatever their
    /// names.
    [[nodiscard]] bool is_portable_footprint_item_name(std::string_view name) noexcept;

    /// A member file of a footprint library, as listed (not yet read).
    struct FootprintLibraryMember {
        /// The item name: the file-name stem.
        std::string name;
        std::filesystem::path path;

        friend bool operator==(const FootprintLibraryMember&, const FootprintLibraryMember&) = default;
    };

    /// A member that was read.
    struct FootprintLibraryItem {
        /// The item name: the file-name stem.  `file.footprint.lib_id` keeps the
        /// name written in the record, which may differ; this one is the item's
        /// identity, and the one written when the item is saved.
        std::string name;
        std::filesystem::path path;
        FootprintFile file;

        friend bool operator==(const FootprintLibraryItem&, const FootprintLibraryItem&) = default;
    };

    /// A member that could not be read (best-effort reading only).  It provides
    /// no item: no other footprint stands in for it.
    struct FootprintLibraryFailure {
        std::string name;
        std::filesystem::path path;
        Error error;

        friend bool operator==(const FootprintLibraryFailure&, const FootprintLibraryFailure&) = default;
    };

    /// The contents of a footprint-library directory when it was read.
    struct FootprintLibrary {
        /// Items sorted by name (byte order).  The directory has no item order of
        /// its own.
        std::vector<FootprintLibraryItem> items;
        /// Members that could not be read, sorted by name.  Always empty after a
        /// strict read, which fails instead.
        std::vector<FootprintLibraryFailure> failures;

        /// The item with exactly this name, or nullptr.
        [[nodiscard]] const FootprintLibraryItem* find(std::string_view name) const;
        [[nodiscard]] FootprintLibraryItem* find(std::string_view name);

        friend bool operator==(const FootprintLibrary&, const FootprintLibrary&) = default;
    };

}  // namespace kicad
