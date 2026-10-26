// The member files of a symbol-library directory.  The conventions of
// symbol_library_directory.hpp apply.
#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "kicad/common.hpp"
#include "kicad/symbol_library.hpp"

namespace kicad {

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

}  // namespace kicad
