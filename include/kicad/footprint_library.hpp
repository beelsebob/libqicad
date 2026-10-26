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

#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/footprint_library/members.hpp"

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

    /// The contents of a footprint-library directory when it was read.
    class FootprintLibrary {
    public:
        FootprintLibrary() = default;

        /// Items sorted by name (byte order).  The directory has no item order of
        /// its own.
        [[nodiscard]] const std::vector<footprint_library::Item>& items() const noexcept { return items_; }

        [[nodiscard]] std::vector<footprint_library::Item>& items() noexcept { return items_; }

        void set_items(std::vector<footprint_library::Item> value) { items_ = std::move(value); }

        /// Members that could not be read, sorted by name.  Always empty after a
        /// strict read, which fails instead.
        [[nodiscard]] const std::vector<footprint_library::Failure>& failures() const noexcept { return failures_; }

        [[nodiscard]] std::vector<footprint_library::Failure>& failures() noexcept { return failures_; }

        void set_failures(std::vector<footprint_library::Failure> value) { failures_ = std::move(value); }

        /// The item with exactly this name, or nullptr.
        [[nodiscard]] const footprint_library::Item* find(std::string_view name) const;
        [[nodiscard]] footprint_library::Item* find(std::string_view name);

        friend bool operator==(const FootprintLibrary&, const FootprintLibrary&) = default;

    private:
        explicit FootprintLibrary(detail::Blank) {}

        std::vector<footprint_library::Item> items_;
        std::vector<footprint_library::Failure> failures_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
