// Data model of a KiCad unpacked symbol library: a directory (conventionally
// `NAME.kicad_symdir`) of complete `.kicad_sym` documents that together form
// one library.
//
// The directory is not a document: it has no header, manifest, index,
// library-wide version or UUID, and its name is not the library nickname.
// Its members are the immediate regular files whose names end in exactly
// lower-case `.kicad_sym`, dot-prefixed ones included; subdirectories are not
// searched, and other files are never parsed and are left in place.  Each
// member is a complete symbol library (see SymbolLibrary.hpp) with its own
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
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Symbol.hpp"
#include "KiCad/SymbolLibraryDirectory/Members.hpp"

namespace kicad {

    /// The suffix a symbol-library directory should carry to be discovered by
    /// tools scanning a library location.  Reading accepts any directory.
    inline constexpr std::string_view symbolLibraryDirectorySuffix = ".kicad_symdir";

    /// The extension of a symbol-library directory member file.
    inline constexpr std::string_view symbolLibraryMemberExtension = ".kicad_sym";

    /// The member file name a current writer gives a new symbol: the name with
    /// `/ \ " < > | :`, tab, CR and LF replaced by `{slash}`, `{backslash}`,
    /// `{dblquote}`, `{lt}`, `{gt}`, `{bar}`, `{colon}`, `{tab}` and `{return}`
    /// (CR and LF alike), followed by `.kicad_sym`.  The mapping is not
    /// reversible (literal `{slash}` text is kept as it is) and the result is
    /// storage placement only, never the symbol's identity.
    [[nodiscard]] std::string symbolLibraryMemberFileName(std::string_view symbolName);

    /// The contents of a symbol-library directory.
    class SymbolLibraryDirectory {
    public:
        SymbolLibraryDirectory() = default;

        /// Copying is explicit (`SymbolLibraryDirectory copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit SymbolLibraryDirectory(const SymbolLibraryDirectory&) = default;
        SymbolLibraryDirectory(SymbolLibraryDirectory&&) noexcept = default;
        SymbolLibraryDirectory& operator=(const SymbolLibraryDirectory&) = delete;
        SymbolLibraryDirectory& operator=(SymbolLibraryDirectory&&) noexcept = default;
        ~SymbolLibraryDirectory() = default;

        /// Members sorted by file name (byte order) after a read.  The directory
        /// has no member order of its own, and this order has no meaning.
        [[nodiscard]] const std::vector<symbolLibraryDirectory::Member>& members() const noexcept { return _members; }

        [[nodiscard]] std::vector<symbolLibraryDirectory::Member>& members() noexcept { return _members; }

        void setMembers(std::vector<symbolLibraryDirectory::Member> value) { _members = std::move(value); }

        /// Members that could not be read, sorted by file name.  Always empty
        /// after a strict read, which fails instead.
        [[nodiscard]] const std::vector<symbolLibraryDirectory::MemberFailure>& failures() const noexcept { return _failures; }

        [[nodiscard]] std::vector<symbolLibraryDirectory::MemberFailure>& failures() noexcept { return _failures; }

        void setFailures(std::vector<symbolLibraryDirectory::MemberFailure> value) { _failures = std::move(value); }

        /// File names of members that were read and have since lost their last
        /// symbol (removeSymbol records them).  Writing deletes these files,
        /// unless a member of that name is written instead, after checking that
        /// each still parses and holds nothing but symbols and comments; any
        /// other file is kept unchanged and the save refused.  Writing deletes
        /// no other file.
        [[nodiscard]] const std::vector<std::string>& removedMembers() const noexcept { return _removedMembers; }

        [[nodiscard]] std::vector<std::string>& removedMembers() noexcept { return _removedMembers; }

        void setRemovedMembers(std::vector<std::string> value) { _removedMembers = std::move(value); }

        /// The typed symbol with exactly this name, or nullptr.  With duplicate
        /// definitions, the one in the member with the greatest file name.
        [[nodiscard]] const Symbol* find(std::string_view name) const;
        [[nodiscard]] Symbol* find(std::string_view name);
        /// The member holding find(name), or nullptr.
        [[nodiscard]] const symbolLibraryDirectory::Member* memberOf(std::string_view name) const;
        [[nodiscard]] symbolLibraryDirectory::Member* memberOf(std::string_view name);
        /// The name of every typed symbol in every member, sorted, each once.
        [[nodiscard]] std::vector<std::string> symbolNames() const;

        /// Add a new symbol, in a new member named
        /// symbolLibraryMemberFileName(symbol.lib_id) holding only it.  Fails
        /// with ErrorCode::DuplicateEntry when the library already defines the
        /// name, or when a member or failure already has that file name (the
        /// mapping is not reversible, so an unrelated member could otherwise be
        /// replaced), and with ErrorCode::InvalidFileName when the name cannot be
        /// stored as a file name.
        [[nodiscard]] Result<void> addSymbol(Symbol symbol);
        /// Remove the definition find(name) returns, if any, and return whether
        /// there was one.  A member left with other symbols stays, and writing
        /// rewrites it.  A member left with nothing but comments is removed too,
        /// and its file name recorded in `removedMembers`, so that writing
        /// deletes its file.  Removing the last symbol of a member that also
        /// holds kept material (unknown forms, or symbols kept verbatim) fails
        /// with ErrorCode::InvalidArgument and changes nothing: that material
        /// could be kept neither by deleting the file nor by keeping it
        /// unchanged.
        [[nodiscard]] Result<bool> removeSymbol(std::string_view name);

        // --- reading and writing --------------------------------------------------
        //
        // Every member is read and written as a
        // complete .kicad_sym file with the rules of SymbolLibrary, except that a derived
        // symbol's parent is looked up in the whole library rather than in its
        // member.  Across the library, every parent must be defined, a parent in
        // the same member must precede the symbols extending it, inheritance must
        // not form a cycle, and a symbol name must be defined in one member only:
        // strict reading and writing fail on the first violation (DuplicateEntry for
        // duplicates, InvalidValue otherwise), lenient reading reports each one as a
        // diagnostic, and lenient writing does not check them.

        /// Create an empty library directory (and any missing parents).  The name
        /// must end in ".kicad_symdir".  An existing directory is accepted as it is.
        [[nodiscard]] static Result<void> create(const std::filesystem::path& directory);

        /// The member files of a library directory, sorted by file name, without
        /// reading them.
        [[nodiscard]] static Result<std::vector<symbolLibraryDirectory::MemberFile>> list(const std::filesystem::path& directory);

        /// Read every member and check the library as a whole.  Strictly, the first
        /// member that cannot be read fails the whole read, with an error naming it.
        /// In lenient mode reading is best-effort: such members are reported in
        /// SymbolLibraryDirectory::failures (and their symbols are missing, so
        /// symbols extending them are reported as unresolved), and the diagnostics
        /// hold those of the members read, each naming its file, followed by the
        /// library-wide ones.  An empty directory is an empty library.
        [[nodiscard]] static Result<SymbolLibraryDirectory> read(const std::filesystem::path& directory);
        [[nodiscard]] static Result<ReadResult<SymbolLibraryDirectory>> read(const std::filesystem::path& directory, const ReadOptions& options);

        /// Save a library into an existing directory.  Each member is written
        /// atomically as a complete document under its file name, except one that
        /// is unchanged since it was read from that very file
        /// (symbolLibraryDirectory::Member::unchangedIn), whose file is left as it is; the
        /// files of `library.removedMembers` are then deleted.  Nothing else is changed: the
        /// files of `library.failures` are left as they are, and so are member files
        /// the model does not know about and non-member files.  Member file names
        /// (and removed ones) must end in ".kicad_sym" and name a file directly in
        /// the directory (ErrorCode::InvalidFileName); member names must be unique
        /// among members and failures, and a failure's file must not be removed
        /// (ErrorCode::DuplicateEntry).  A member whose file the host filesystem
        /// resolves to that of another existing or written member (as a
        /// case-insensitive one does for names differing only by case) fails with
        /// ErrorCode::DuplicateEntry rather than replace it.  A removed member's
        /// file that cannot be read, or that holds anything but symbols and comments
        /// (unknown forms, symbols kept verbatim), is not deleted: the save fails
        /// with ErrorCode::InvalidArgument.  All of this is checked, every member to
        /// write is serialized, and every existing file it would replace is checked
        /// for a newer format version (refused unless options allow the downgrade),
        /// before any file is changed.  The library-wide checks cover every member,
        /// written or not.  The model is not updated: a member written once is
        /// written again by the next save unless the directory is read afresh.
        [[nodiscard]] Result<void> write(const std::filesystem::path& directory, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this library: each
        /// member's, prefixed with its file name, then the library-wide ones.
        [[nodiscard]] std::vector<Error> validate() const;

        /// The library as one packed document: every member's entries, in member
        /// order and within it in file order, except that a derived symbol is moved
        /// after its parent when that is in a later member.  Members' comments
        /// outside the root are kept outside it, and the version is the newest any
        /// member was read from (so writing a library read from a newer format still
        /// needs the downgrade allowed).  Refused, with ErrorCode::ConversionRefused,
        /// when a member could not be read; and with the error strict reading gives
        /// when the library has a library-wide violation, since a packed document
        /// cannot hold duplicate, unresolved or cyclic definitions faithfully.
        [[nodiscard]] Result<SymbolLibrary> pack() const;

        friend bool operator==(const SymbolLibraryDirectory&, const SymbolLibraryDirectory&) = default;

    private:
        explicit SymbolLibraryDirectory(detail::Blank) {}

        std::vector<symbolLibraryDirectory::Member> _members;
        std::vector<symbolLibraryDirectory::MemberFailure> _failures;
        std::vector<std::string> _removedMembers;

        friend struct detail::DocumentAccess;
    };

    using SymbolLibraryDirectoryPtr = std::shared_ptr<SymbolLibraryDirectory>;

}  // namespace kicad
