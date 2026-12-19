/// @file
/// The member files of a symbol-library directory.  The conventions of
/// SymbolLibraryDirectory.hpp apply.
#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/SymbolLibrary.hpp"

namespace qicad::symbolLibraryDirectory {

    /// A member file of a symbol-library directory, as listed (not yet read).
    struct MemberFile {
        /// The file name, extension included (`passives.kicad_sym`).
        std::string fileName;
        std::filesystem::path path;  ///< The file's path.

        friend bool operator==(const MemberFile&, const MemberFile&) = default;
    };

    /// The file a member was read from, and what was read from it.
    struct MemberSource {
        std::filesystem::path path;      ///< The file's path.
        symbolLibrary::Content library;  ///< What was read from it.

        friend bool operator==(const MemberSource&, const MemberSource&) = default;
    };

    /// A member: one complete symbol-library document and where it is stored.
    struct Member {
        /// The file name inside the directory, extension included.  Writing
        /// stores `library` under this name.
        std::string fileName;
        symbolLibrary::Content library;  ///< The symbol library it holds.
        /// Set when the member was read (a copy of the document as read), unset
        /// for a new one.  Writing leaves a member's file alone while `library`
        /// still equals the source's and the file to write is the source file.
        std::optional<MemberSource> source;

        /// Whether writing into `directory` would leave this member's file alone.
        [[nodiscard]] bool unchangedIn(const std::filesystem::path& directory) const;

        friend bool operator==(const Member&, const Member&) = default;
    };

    /// A member that could not be read (lenient reading only).  Its file is never
    /// rewritten or deleted by SymbolLibraryDirectory::write, and no other
    /// member may be stored under its name.
    struct MemberFailure {
        std::string fileName;  ///< The file's name, extension included.
        Error error;           ///< Why it could not be read.

        friend bool operator==(const MemberFailure&, const MemberFailure&) = default;
    };

}  // namespace qicad::symbolLibraryDirectory
