// Data model of a KiCad unpacked symbol library: a directory (conventionally
// `NAME.kicad_symdir`) of complete `.kicad_sym` documents that together form
// one library.
//
// The directory is not a document: it has no header, manifest, index,
// library-wide version or UUID, and its name is not the library nickname.
// Its members are the immediate regular files whose names end in exactly
// lower-case `.kicad_sym`, dot-prefixed ones included; subdirectories are not
// searched, and other files are never parsed and are left in place.  Each
// member is a complete symbol library (see symbol_library.hpp) with its own
// header and version, holding one symbol or several.
//
// Symbol identity comes only from the symbol names inside the members, never
// from member file names, and is exact: names are compared byte for byte,
// without case folding.  The members' symbols form one namespace, in which
// inheritance may cross member boundaries: a derived symbol's parent may be
// in another member, but where both are in the same member the parent comes
// first.
//
// Duplicate definitions across members are ambiguous.  Strict reading fails
// on them; lenient reading keeps every definition in its member (so writing
// back loses none) and resolves the name to the definition in the member
// whose file name sorts last by Unicode scalar values (UTF-8 byte order),
// without case folding or normalization, as the historical load order
// replaced earlier definitions with later ones.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/schematic/lib_symbol.hpp"
#include "kicad/symbol_library_directory/members.hpp"

namespace kicad {

    /// The suffix a symbol-library directory should carry to be discovered by
    /// tools scanning a library location.  Reading accepts any directory.
    inline constexpr std::string_view symbol_library_directory_suffix = ".kicad_symdir";

    /// The extension of a symbol-library directory member file.
    inline constexpr std::string_view symbol_library_member_extension = ".kicad_sym";

    /// The member file name a current writer gives a new symbol: the name with
    /// `/ \ " < > | :`, tab, CR and LF replaced by `{slash}`, `{backslash}`,
    /// `{dblquote}`, `{lt}`, `{gt}`, `{bar}`, `{colon}`, `{tab}` and `{return}`
    /// (CR and LF alike), followed by `.kicad_sym`.  The mapping is not
    /// reversible (literal `{slash}` text is kept as it is) and the result is
    /// storage placement only, never the symbol's identity.
    [[nodiscard]] std::string symbol_library_member_file_name(std::string_view symbol_name);

    /// The contents of a symbol-library directory.
    class SymbolLibraryDirectory {
    public:
        SymbolLibraryDirectory() = default;

        /// Members sorted by file name (byte order) after a read.  The directory
        /// has no member order of its own, and this order has no meaning.
        [[nodiscard]] const std::vector<symbol_library_directory::Member>& members() const noexcept { return members_; }

        [[nodiscard]] std::vector<symbol_library_directory::Member>& members() noexcept { return members_; }

        void set_members(std::vector<symbol_library_directory::Member> value) { members_ = std::move(value); }

        /// Members that could not be read, sorted by file name.  Always empty
        /// after a strict read, which fails instead.
        [[nodiscard]] const std::vector<symbol_library_directory::MemberFailure>& failures() const noexcept { return failures_; }

        [[nodiscard]] std::vector<symbol_library_directory::MemberFailure>& failures() noexcept { return failures_; }

        void set_failures(std::vector<symbol_library_directory::MemberFailure> value) { failures_ = std::move(value); }

        /// File names of members that were read and have since lost their last
        /// symbol (remove_symbol records them).  Writing deletes these files,
        /// unless a member of that name is written instead, after checking that
        /// each still parses and holds nothing but symbols and comments; any
        /// other file is kept unchanged and the save refused.  Writing deletes
        /// no other file.
        [[nodiscard]] const std::vector<std::string>& removed_members() const noexcept { return removed_members_; }

        [[nodiscard]] std::vector<std::string>& removed_members() noexcept { return removed_members_; }

        void set_removed_members(std::vector<std::string> value) { removed_members_ = std::move(value); }

        /// The typed symbol with exactly this name, or nullptr.  With duplicate
        /// definitions, the one in the member with the greatest file name.
        [[nodiscard]] const schematic::LibSymbol* find(std::string_view name) const;
        [[nodiscard]] schematic::LibSymbol* find(std::string_view name);
        /// The member holding find(name), or nullptr.
        [[nodiscard]] const symbol_library_directory::Member* member_of(std::string_view name) const;
        [[nodiscard]] symbol_library_directory::Member* member_of(std::string_view name);
        /// The name of every typed symbol in every member, sorted, each once.
        [[nodiscard]] std::vector<std::string> symbol_names() const;

        /// Add a new symbol, in a new member named
        /// symbol_library_member_file_name(symbol.lib_id) holding only it.  Fails
        /// with ErrorCode::DuplicateEntry when the library already defines the
        /// name, or when a member or failure already has that file name (the
        /// mapping is not reversible, so an unrelated member could otherwise be
        /// replaced), and with ErrorCode::InvalidFileName when the name cannot be
        /// stored as a file name.
        [[nodiscard]] Result<void> add_symbol(schematic::LibSymbol symbol);
        /// Remove the definition find(name) returns, if any, and return whether
        /// there was one.  A member left with other symbols stays, and writing
        /// rewrites it.  A member left with nothing but comments is removed too,
        /// and its file name recorded in `removed_members`, so that writing
        /// deletes its file.  Removing the last symbol of a member that also
        /// holds kept material (unknown forms, or symbols kept verbatim) fails
        /// with ErrorCode::InvalidArgument and changes nothing: that material
        /// could be kept neither by deleting the file nor by keeping it
        /// unchanged.
        [[nodiscard]] Result<bool> remove_symbol(std::string_view name);

        friend bool operator==(const SymbolLibraryDirectory&, const SymbolLibraryDirectory&) = default;

    private:
        explicit SymbolLibraryDirectory(detail::Blank) {}

        std::vector<symbol_library_directory::Member> members_;
        std::vector<symbol_library_directory::MemberFailure> failures_;
        std::vector<std::string> removed_members_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
