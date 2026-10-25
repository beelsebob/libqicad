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
// latest in `members` order (file-name byte order after a read), as the
// historical load order replaced earlier definitions with later ones.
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

/// A member: one complete symbol-library document and where it is stored.
struct SymbolLibraryMember {
    /// The file name inside the directory, extension included.  Writing
    /// stores `library` under this name.
    std::string file_name;
    SymbolLibrary library;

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
    /// has no member order of its own; this order only decides which of
    /// several duplicate definitions a name resolves to.
    std::vector<SymbolLibraryMember> members;
    /// Members that could not be read, sorted by file name.  Always empty
    /// after a strict read, which fails instead.
    std::vector<SymbolLibraryMemberFailure> failures;

    /// The typed symbol with exactly this name, or nullptr.  With duplicate
    /// definitions, the one in the member latest in `members`.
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
    /// Remove the definition find(name) returns.  A member left with no
    /// entries but comments is removed too, so that writing deletes its file;
    /// one still holding other symbols or kept material stays.  Returns
    /// whether a definition was removed.
    bool remove_symbol(std::string_view name);

    friend bool operator==(const SymbolLibraryDirectory&, const SymbolLibraryDirectory&) = default;
};

} // namespace kicad
