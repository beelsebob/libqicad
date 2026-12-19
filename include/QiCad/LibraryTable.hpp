/// @file
/// Data model of KiCad library tables: `fp-lib-table` (footprint libraries)
/// and `sym-lib-table` (symbol libraries).
///
/// A library table is configuration, not library content: each row maps a
/// nickname to a backend type and a location (URI), with a backend option
/// string, a description and two flags.  Both kinds share one grammar and
/// differ only in their root record and in how backend types are matched
/// (case-insensitively for footprint tables, exactly for symbol tables).
///
/// A project table lives in the project directory and a global one in the
/// user's configuration; an application combines the two at run time, and a
/// row of type `Table` includes another table of the same kind.
/// LibraryTable::resolve performs that combination.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LibraryTable/Options.hpp"
#include "QiCad/LibraryTable/Resolution.hpp"
#include "QiCad/LibraryTable/Row.hpp"
#include "QiCad/LibraryTable/Variables.hpp"
#include "QiCad/LibraryTable/Versions.hpp"

namespace qicad {

    namespace libraryTable {

        /// The content of a LibraryTable: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            libraryTable::Kind kind = libraryTable::Kind::Footprint;  ///< What kind of library it lists.
            /// The declared version, or nothing when it is missing or not an integer
            /// (accepted for compatibility).  The writer always declares
            /// libraryTable::versions::current.
            std::optional<std::int64_t> version;
            /// Rows in file order, which the writer keeps.
            std::vector<libraryTable::Row> rows;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace libraryTable

    /// A library table document.
    class LibraryTable : public Document<LibraryTable, libraryTable::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit LibraryTable(libraryTable::Content content) : Document(std::move(content)) {}

        /// An empty table of `kind` at the current version.
        explicit LibraryTable(libraryTable::Kind kind);

        /// Copying is explicit (`LibraryTable copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit LibraryTable(const LibraryTable&) = default;
        LibraryTable(LibraryTable&&) noexcept = default;
        LibraryTable& operator=(const LibraryTable&) = delete;
        LibraryTable& operator=(LibraryTable&&) noexcept = default;
        ~LibraryTable() = default;

        /// See libraryTable::Content::kind.
        [[nodiscard]] const libraryTable::Kind& kind() const noexcept { return content().kind; }

        /// The declared version, or nothing when it is missing or not an integer
        /// (accepted for compatibility).  The writer always declares
        /// libraryTable::versions::current.
        [[nodiscard]] const std::optional<std::int64_t>& version() const noexcept { return content().version; }

        /// Rows in file order, which the writer keeps.
        [[nodiscard]] const std::vector<libraryTable::Row>& rows() const noexcept { return content().rows; }

        /// The row with exactly this nickname, or nullptr.  When a (non-canonical)
        /// table defines it more than once, the last definition is the one used.
        [[nodiscard]] const libraryTable::Row* find(std::string_view nickname) const;
        /// As above, to change.
        [[nodiscard]] libraryTable::Row* find(std::string_view nickname);

        /// The identifier of each element of `rows`, by index.
        [[nodiscard]] const std::vector<ItemId>& rowIds() const { return idsOf(&libraryTable::Content::rows); }

        /// The index in `rows` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfRow(ItemId id) const { return indexIn(&libraryTable::Content::rows, id); }

        /// The element of `rows` with this identifier, or nullptr.
        [[nodiscard]] const libraryTable::Row* findRow(ItemId id) const { return findIn(&libraryTable::Content::rows, id); }

        /// @name Reading and writing
        ///
        /// The kind is always given by the caller: a table
        /// whose root record is that of the other kind is refused (InvalidValue).
        /// Reading is lexically strict in both modes: malformed text, a misplaced or
        /// repeated version, an unknown top-level list or row member, and a row with
        /// no members fail (InvalidSyntax), since the format has no opaque extensions.
        /// A repeated row property is accepted and the last one is used.  Strict
        /// reading also refuses a row without name, type or uri
        /// (MissingRequiredField) and a nickname defined twice (DuplicateEntry);
        /// lenient reading keeps such rows and reports them as diagnostics.
        ///
        /// Writing produces the canonical form: the applicable root, `(version 7)`,
        /// one row per line with name, type, uri, options and descr (all quoted) in
        /// that order, then `(disabled)` and `(hidden)` when set; footprint types
        /// `KiCad` and `Table` in their canonical spelling (other types as spelled);
        /// backslashes in URIs written as forward slashes; rows in model order.
        /// Strict writing refuses what strict reading refuses and a nickname that is
        /// not canonical (libraryTable::isCanonicalNickname); lenient writing omits a
        /// missing property.  A table read from (or a file declaring) a version newer
        /// than libraryTable::versions::current is refused unless options allow the
        /// downgrade.  WriteOptions::indent does not apply.
        /// @{

        /// Read `text`, a whole table's text, strictly, as a table of `kind`.
        [[nodiscard]] static Result<LibraryTable> parse(std::string_view text, libraryTable::Kind kind);
        /// As parse(text, kind), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<LibraryTable>> parse(std::string_view text, libraryTable::Kind kind, const ReadOptions& options);

        /// Read a library table file.  Any file name is accepted (a nested table
        /// may have any name); see libraryTable::kindOf for the conventional ones.
        [[nodiscard]] static Result<LibraryTable> read(const std::filesystem::path& path, libraryTable::Kind kind);
        /// As read(path, kind), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<LibraryTable>> read(const std::filesystem::path& path, libraryTable::Kind kind, const ReadOptions& options);
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically.  An existing file declaring a newer version is not
        /// overwritten unless options allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this table.
        [[nodiscard]] std::vector<Error> validate() const;

        /// Combine a global and a project table of one kind (either may be absent)
        /// into the libraries an application sees.  Global rows come first, then
        /// project rows; a project library replaces the global library with the
        /// same nickname, even when it is disabled or unavailable.  A row of type
        /// Table includes the table its URI names (variables expanded, relative to
        /// the including table's directory) in its place, which must be a table of
        /// the same kind: a disabled one contributes nothing, any other all its rows,
        /// disabled ones included (so they mask libraries of the same nickname), and
        /// a hidden one marks them hidden; its own nickname names no library.  Within one scope a nickname appearing again
        /// keeps its first position.  Diagnostics, and errors from a nested table,
        /// name the table file concerned.
        [[nodiscard]] static Result<ReadResult<libraryTable::ResolvedLibraries>> resolve(libraryTable::Kind kind,
                                                                                         const std::optional<std::filesystem::path>& globalTable,
                                                                                         const std::optional<std::filesystem::path>& projectTable,
                                                                                         const libraryTable::ResolveOptions& options = {});

        friend bool operator==(const LibraryTable&, const LibraryTable&) = default;
        /// @}
    };

    /// Changes a LibraryTable within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<LibraryTable> : public detail::MutableBase<LibraryTable> {
    public:
        using MutableBase::MutableBase;

        /// Set libraryTable::Content::kind.
        void setKind(libraryTable::Kind value) { set(&libraryTable::Content::kind, std::move(value)); }

        /// Set libraryTable::Content::version.
        void setVersion(std::optional<std::int64_t> value) { set(&libraryTable::Content::version, std::move(value)); }

        /// Replace all of `rows`; every element gets a new identifier.
        void setRows(std::vector<libraryTable::Row> value) { set(&libraryTable::Content::rows, std::move(value)); }

        /// Append to `rows`, returning the new element's identifier.
        ItemId addRow(libraryTable::Row value) { return add(&libraryTable::Content::rows, std::move(value)); }

        /// Insert into `rows` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertRow(std::size_t index, libraryTable::Row value) {
            return insert(&libraryTable::Content::rows, index, std::move(value));
        }

        /// Remove the element of `rows` with this identifier.
        [[nodiscard]] Result<void> removeRow(ItemId id) { return remove(&libraryTable::Content::rows, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceRow(ItemId id, libraryTable::Row value) { return replace(&libraryTable::Content::rows, id, std::move(value)); }
    };

    /// A shared LibraryTable.
    using LibraryTablePtr = std::shared_ptr<LibraryTable>;

}  // namespace qicad
