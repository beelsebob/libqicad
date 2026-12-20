/// @file
/// Data model of KiCad database library descriptors (`*.kicad_dbl`).
///
/// A descriptor is JSON configuration for a database-backed symbol library: an
/// ODBC connection and, for each database table exposed as a sub-library, the
/// columns that supply the row key, symbol and footprint identifiers, intrinsic
/// symbol properties and ordinary fields.  It holds neither the database nor
/// any symbols, and nothing here connects to a database.
///
/// As in the project model, a scalar member with a documented default is a
/// std::optional: absent means the default and is not written.  `meta.version`
/// is required.  The other members canonical output requires (a table's name,
/// table, key, symbols and footprints columns, a field's column and name) are
/// always written; when absent on reading they are empty.  Unknown members of every object are kept
/// in its `extra`.  An `extra` member that lenient reading rejected (a known
/// member of the wrong JSON type) is written back in place of a typed member
/// still holding its empty or absent value.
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
#include "QiCad/Compatibility.hpp"
#include "QiCad/DatabaseLibrary/Connection.hpp"
#include "QiCad/DatabaseLibrary/TableMapping.hpp"
#include "QiCad/DatabaseLibrary/Versions.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Json.hpp"

namespace qicad {

    namespace databaseLibrary {

        /// The content of a DatabaseLibrary: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// `meta.version` as read (required: strict reading refuses a descriptor
            /// without one); the writer always emits the current version.
            std::int64_t version = databaseLibrary::versions::current;
            /// `meta.filename`: advisory only, kept as read and never updated.
            std::optional<std::string> filename;
            /// Unknown members of `meta`.
            Json metadataExtra = Json::object();
            /// Display name; default "".  Not the library-table nickname.
            std::optional<std::string> name;
            /// Default "".
            std::optional<std::string> description;
            databaseLibrary::Source source;                        ///< How the database is reached.
            std::vector<databaseLibrary::TableMapping> libraries;  ///< The tables exposed as sub-libraries, in file order.
            databaseLibrary::Cache cache;                          ///< How rows read are cached.
            /// Whether a row key alone identifies a symbol across every mapping, so
            /// that keys are not prefixed by the sub-library name.  Default false.
            std::optional<bool> globallyUniqueKeys;
            Json extra = Json::object();  ///< Members this library does not type, kept as read.

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace databaseLibrary

    /// A `.kicad_dbl` document.
    class DatabaseLibrary : public Document<DatabaseLibrary, databaseLibrary::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit DatabaseLibrary(databaseLibrary::Content content) : Document(std::move(content)) {}

        /// A new, empty descriptor at the current schema version.
        DatabaseLibrary() = default;

        /// Copying is explicit (`DatabaseLibrary copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit DatabaseLibrary(const DatabaseLibrary&) = default;
        DatabaseLibrary(DatabaseLibrary&&) noexcept = default;
        DatabaseLibrary& operator=(const DatabaseLibrary&) = delete;
        DatabaseLibrary& operator=(DatabaseLibrary&&) noexcept = default;
        ~DatabaseLibrary() = default;

        /// `meta.version` as read (required: strict reading refuses a descriptor
        /// without one); the writer always emits the current version.
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// `meta.filename`: advisory only, kept as read and never updated.
        [[nodiscard]] const std::optional<std::string>& filename() const noexcept { return content().filename; }

        /// Unknown members of `meta`.
        [[nodiscard]] const Json& metadataExtra() const noexcept { return content().metadataExtra; }

        /// Display name; default "".  Not the library-table nickname.
        [[nodiscard]] const std::optional<std::string>& name() const noexcept { return content().name; }

        /// Default "".
        [[nodiscard]] const std::optional<std::string>& description() const noexcept { return content().description; }

        /// How the database is reached.
        [[nodiscard]] const databaseLibrary::Source& source() const noexcept { return content().source; }

        /// The tables exposed as sub-libraries, in file order.
        [[nodiscard]] const std::vector<databaseLibrary::TableMapping>& libraries() const noexcept { return content().libraries; }

        /// How rows read are cached.
        [[nodiscard]] const databaseLibrary::Cache& cache() const noexcept { return content().cache; }

        /// Whether a row key alone identifies a symbol across every mapping, so
        /// that keys are not prefixed by the sub-library name.  Default false.
        [[nodiscard]] const std::optional<bool>& globallyUniqueKeys() const noexcept { return content().globallyUniqueKeys; }

        /// Members this library does not type, kept as read.
        [[nodiscard]] const Json& extra() const noexcept { return content().extra; }

        /// Whether the descriptor declares a schema newer than this library
        /// understands.  Its material is kept, but it is not rewritten as the
        /// current version unless that is allowed and provably lossless.
        [[nodiscard]] bool isNewerVersion() const noexcept { return version() > databaseLibrary::versions::current; }

        /// The first table mapping with this sub-library name, or nullptr.
        [[nodiscard]] const databaseLibrary::TableMapping* findTable(std::string_view name) const noexcept;

        /// The identifier of each element of `libraries`, by index.
        [[nodiscard]] const std::vector<ItemId>& libraryIds() const { return idsOf(&databaseLibrary::Content::libraries); }

        /// Where in `libraries` the element `id` identifies is, if there is one.
        [[nodiscard]] std::optional<std::size_t> indexOfLibrary(ItemId id) const { return indexIn(&databaseLibrary::Content::libraries, id); }

        /// The element of `libraries` that `id` identifies; null if there is none.
        [[nodiscard]] const databaseLibrary::TableMapping* findLibrary(ItemId id) const { return findIn(&databaseLibrary::Content::libraries, id); }

        /// @name Reading and writing
        ///
        /// C++ comments, of a line or a block, are accepted.  Strict
        /// reading refuses a root that is not an object, a missing `meta` or
        /// `meta.version` (or one that is not a non-negative integer), a `libraries`
        /// that is not an array, a table or field entry that is not an object, a known
        /// member of the wrong JSON type, and two tables sharing a nonempty name
        /// (DuplicateEntry).  Other missing members take their defaults (empty for the
        /// members canonical output requires); databaseMappingProblems() reports
        /// what must still be filled in before a database is used.  Lenient reading
        /// keeps a wrongly typed member in its object's `extra`, keeps duplicate
        /// names, and drops a non-object table or field entry, with diagnostics.  A
        /// version-0 descriptor is upgraded: its `ki_description` and `ki_fp_filters`
        /// field records supply the table properties (the last one wins) and remain
        /// ordinary fields.  A newer version is read and marked (isNewerVersion(),
        /// and a diagnostic in lenient mode).
        ///
        /// Writing produces meta.version databaseLibrary::versions::current, every
        /// table's required members and its properties and fields, and only the
        /// defaulted scalars that are present; tables and fields keep their order, and
        /// no comments are written.  Strict writing refuses what strict reading
        /// refuses, a `/` in a sub-library name and a negative cache value.  A
        /// descriptor read from (or a file declaring) a newer version is refused
        /// unless options allow the downgrade, and even then (ConversionRefused) when
        /// it holds members this library does not interpret.  The stored password is
        /// written unless options omit it.
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<DatabaseLibrary> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<DatabaseLibrary>> parse(std::string_view text, const ReadOptions& options);
        /// Read a descriptor already parsed as JSON.
        [[nodiscard]] static Result<ReadResult<DatabaseLibrary>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_dbl".
        [[nodiscard]] static Result<DatabaseLibrary> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<DatabaseLibrary>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The document as JSON, as write() writes it.
        [[nodiscard]] Result<Json> toJson(const WriteOptions& options = {}) const;
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_dbl".  An existing
        /// file declaring a newer schema version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this descriptor.
        [[nodiscard]] std::vector<Error> validate() const;

        /// What becomes of the descriptor written for `release`: whether it can
        /// connect to the source, which the schema version does not say.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;

        friend bool operator==(const DatabaseLibrary&, const DatabaseLibrary&) = default;
        /// @}
    };

    /// Changes a DatabaseLibrary within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<DatabaseLibrary> : public detail::MutableBase<DatabaseLibrary> {
    public:
        using MutableBase::MutableBase;

        /// Set `version`.
        void setVersion(std::int64_t value) { set(&databaseLibrary::Content::version, std::move(value)); }

        /// Set `filename`.
        void setFilename(std::optional<std::string> value) { set(&databaseLibrary::Content::filename, std::move(value)); }

        /// Set `metadataExtra`.
        void setMetadataExtra(Json value) { set(&databaseLibrary::Content::metadataExtra, std::move(value)); }

        /// Set `name`.
        void setName(std::optional<std::string> value) { set(&databaseLibrary::Content::name, std::move(value)); }

        /// Set `description`.
        void setDescription(std::optional<std::string> value) { set(&databaseLibrary::Content::description, std::move(value)); }

        /// Set `source`.
        void setSource(databaseLibrary::Source value) { set(&databaseLibrary::Content::source, std::move(value)); }

        /// Replace all of `libraries`; every element gets a new identifier.
        void setLibraries(std::vector<databaseLibrary::TableMapping> value) { set(&databaseLibrary::Content::libraries, std::move(value)); }

        /// Set `cache`.
        void setCache(databaseLibrary::Cache value) { set(&databaseLibrary::Content::cache, std::move(value)); }

        /// Set `globallyUniqueKeys`.
        void setGloballyUniqueKeys(std::optional<bool> value) { set(&databaseLibrary::Content::globallyUniqueKeys, std::move(value)); }

        /// Set `extra`.
        void setExtra(Json value) { set(&databaseLibrary::Content::extra, std::move(value)); }

        /// Append to `libraries`, returning the new element's identifier.
        ItemId addLibrary(databaseLibrary::TableMapping value) { return add(&databaseLibrary::Content::libraries, std::move(value)); }

        /// Insert into `libraries` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLibrary(std::size_t index, databaseLibrary::TableMapping value) {
            return insert(&databaseLibrary::Content::libraries, index, std::move(value));
        }

        /// Remove the element of `libraries` that `id` identifies.
        [[nodiscard]] Result<void> removeLibrary(ItemId id) { return remove(&databaseLibrary::Content::libraries, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLibrary(ItemId id, databaseLibrary::TableMapping value) {
            return replace(&databaseLibrary::Content::libraries, id, std::move(value));
        }
    };

    /// A shared pointer to a DatabaseLibrary.
    using DatabaseLibraryPtr = std::shared_ptr<DatabaseLibrary>;

    /// The name, within the descriptor's library-table nickname, of the symbol
    /// for the row with `key` in `table`: the sub-library name, `/` and the
    /// sanitized key, or the sanitized key alone when keys are globally unique.
    [[nodiscard]] std::string databaseSymbolName(const DatabaseLibrary& library, const databaseLibrary::TableMapping& table, std::string_view key);

    /// What must hold before a database is connected or symbols produced, beyond
    /// what reading and writing check: every table has a nonempty name, table,
    /// key, symbols and footprints column, no two tables share a nonempty name,
    /// and every field has a nonempty column and name.  These are mapping errors, distinct from descriptor
    /// parsing, and do not stop the descriptor being read or written.  (That the
    /// named columns exist, and that identifiers and pin maps in the database are
    /// valid, can only be checked against the database.)
    [[nodiscard]] std::vector<Error> databaseMappingProblems(const DatabaseLibrary& library);

}  // namespace qicad
