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

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/symbol_library.hpp"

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

    /// A member file of a symbol-library directory, as listed (not yet read).
    struct SymbolLibraryMemberFile {
        /// The file name, extension included (`passives.kicad_sym`).
        std::string file_name;
        std::filesystem::path path;

        friend bool operator==(const SymbolLibraryMemberFile&, const SymbolLibraryMemberFile&) = default;
    };

    /// The file a member was read from, and what was read from it.
    struct SymbolLibraryMemberSource {
        std::filesystem::path path;
        SymbolLibrary library;

        friend bool operator==(const SymbolLibraryMemberSource&, const SymbolLibraryMemberSource&) = default;
    };

    /// A member: one complete symbol-library document and where it is stored.
    struct SymbolLibraryMember {
        /// The file name inside the directory, extension included.  Writing
        /// stores `library` under this name.
        std::string file_name;
        SymbolLibrary library;
        /// Set when the member was read (a copy of the document as read), unset
        /// for a new one.  Writing leaves a member's file alone while `library`
        /// still equals the source's and the file to write is the source file.
        std::optional<SymbolLibraryMemberSource> source;

        /// Whether writing into `directory` would leave this member's file alone.
        [[nodiscard]] bool unchanged_in(const std::filesystem::path& directory) const;

        friend bool operator==(const SymbolLibraryMember&, const SymbolLibraryMember&) = default;
    };

    /// A member that could not be read (lenient reading only).  Its file is never
    /// rewritten or deleted by write_symbol_library_directory, and no other
    /// member may be stored under its name.
    struct SymbolLibraryMemberFailure {
        std::string file_name;
        Error error;

        friend bool operator==(const SymbolLibraryMemberFailure&, const SymbolLibraryMemberFailure&) = default;
    };

    /// The contents of a symbol-library directory.
    struct SymbolLibraryDirectory {
        /// Members sorted by file name (byte order) after a read.  The directory
        /// has no member order of its own, and this order has no meaning.
        std::vector<SymbolLibraryMember> members;
        /// Members that could not be read, sorted by file name.  Always empty
        /// after a strict read, which fails instead.
        std::vector<SymbolLibraryMemberFailure> failures;
        /// File names of members that were read and have since lost their last
        /// symbol (remove_symbol records them).  Writing deletes these files,
        /// unless a member of that name is written instead, after checking that
        /// each still parses and holds nothing but symbols and comments; any
        /// other file is kept unchanged and the save refused.  Writing deletes
        /// no other file.
        std::vector<std::string> removed_members;

        /// The typed symbol with exactly this name, or nullptr.  With duplicate
        /// definitions, the one in the member with the greatest file name.
        [[nodiscard]] const LibSymbol* find(std::string_view name) const;
        [[nodiscard]] LibSymbol* find(std::string_view name);
        /// The member holding find(name), or nullptr.
        [[nodiscard]] const SymbolLibraryMember* member_of(std::string_view name) const;
        [[nodiscard]] SymbolLibraryMember* member_of(std::string_view name);
        /// The name of every typed symbol in every member, sorted, each once.
        [[nodiscard]] std::vector<std::string> symbol_names() const;

        /// Add a new symbol, in a new member named
        /// symbol_library_member_file_name(symbol.lib_id) holding only it.  Fails
        /// with ErrorCode::DuplicateEntry when the library already defines the
        /// name, or when a member or failure already has that file name (the
        /// mapping is not reversible, so an unrelated member could otherwise be
        /// replaced), and with ErrorCode::InvalidFileName when the name cannot be
        /// stored as a file name.
        [[nodiscard]] Result<void> add_symbol(LibSymbol symbol);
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
    };

}  // namespace kicad
