// Data model of KiCad database library descriptors (`*.kicad_dbl`).
//
// A descriptor is JSON configuration for a database-backed symbol library: an
// ODBC connection and, for each database table exposed as a sub-library, the
// columns that supply the row key, symbol and footprint identifiers, intrinsic
// symbol properties and ordinary fields.  It holds neither the database nor
// any symbols, and nothing here connects to a database.
//
// As in the project model, a scalar member with a documented default is a
// std::optional: absent means the default and is not written.  `meta.version`
// is required.  The other members canonical output requires (a table's name,
// table, key, symbols and footprints columns, a field's column and name) are
// always written; when absent on reading they are empty.  Unknown members of every object are kept
// in its `extra`.  An `extra` member that lenient reading rejected (a known
// member of the wrong JSON type) is written back in place of a typed member
// still holding its empty or absent value.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/DatabaseLibrary/Connection.hpp"
#include "KiCad/DatabaseLibrary/TableMapping.hpp"
#include "KiCad/DatabaseLibrary/Versions.hpp"

namespace kicad {

    /// A `.kicad_dbl` document.
    class DatabaseLibrary {
    public:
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
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// `meta.filename`: advisory only, kept as read and never updated.
        [[nodiscard]] const std::optional<std::string>& filename() const noexcept { return _filename; }

        [[nodiscard]] std::optional<std::string>& filename() noexcept { return _filename; }

        void setFilename(std::optional<std::string> value) { _filename = std::move(value); }

        /// Unknown members of `meta`.
        [[nodiscard]] const Json& metadataExtra() const noexcept { return _metadataExtra; }

        [[nodiscard]] Json& metadataExtra() noexcept { return _metadataExtra; }

        void setMetadataExtra(Json value) { _metadataExtra = std::move(value); }

        /// Display name; default "".  Not the library-table nickname.
        [[nodiscard]] const std::optional<std::string>& name() const noexcept { return _name; }

        [[nodiscard]] std::optional<std::string>& name() noexcept { return _name; }

        void setName(std::optional<std::string> value) { _name = std::move(value); }

        /// Default "".
        [[nodiscard]] const std::optional<std::string>& description() const noexcept { return _description; }

        [[nodiscard]] std::optional<std::string>& description() noexcept { return _description; }

        void setDescription(std::optional<std::string> value) { _description = std::move(value); }

        [[nodiscard]] const databaseLibrary::Source& source() const noexcept { return _source; }

        [[nodiscard]] databaseLibrary::Source& source() noexcept { return _source; }

        void setSource(databaseLibrary::Source value) { _source = std::move(value); }

        [[nodiscard]] const std::vector<databaseLibrary::TableMapping>& libraries() const noexcept { return _libraries; }

        [[nodiscard]] std::vector<databaseLibrary::TableMapping>& libraries() noexcept { return _libraries; }

        void setLibraries(std::vector<databaseLibrary::TableMapping> value) { _libraries = std::move(value); }

        [[nodiscard]] const databaseLibrary::Cache& cache() const noexcept { return _cache; }

        [[nodiscard]] databaseLibrary::Cache& cache() noexcept { return _cache; }

        void setCache(databaseLibrary::Cache value) { _cache = std::move(value); }

        /// Whether a row key alone identifies a symbol across every mapping, so
        /// that keys are not prefixed by the sub-library name.  Default false.
        [[nodiscard]] const std::optional<bool>& globallyUniqueKeys() const noexcept { return _globallyUniqueKeys; }

        [[nodiscard]] std::optional<bool>& globallyUniqueKeys() noexcept { return _globallyUniqueKeys; }

        void setGloballyUniqueKeys(std::optional<bool> value) { _globallyUniqueKeys = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return _extra; }

        [[nodiscard]] Json& extra() noexcept { return _extra; }

        void setExtra(Json value) { _extra = std::move(value); }

        /// Whether the descriptor declares a schema newer than this library
        /// understands.  Its material is kept, but it is not rewritten as the
        /// current version unless that is allowed and provably lossless.
        [[nodiscard]] bool isNewerVersion() const noexcept { return version() > databaseLibrary::versions::current; }

        /// The first table mapping with this sub-library name, or nullptr.
        [[nodiscard]] const databaseLibrary::TableMapping* findTable(std::string_view name) const noexcept;

        // --- reading and writing --------------------------------------------------
        //
        // `//` and `/* */` comments are accepted.  Strict
        // reading refuses a root that is not an object, a missing `meta` or
        // `meta.version` (or one that is not a non-negative integer), a `libraries`
        // that is not an array, a table or field entry that is not an object, a known
        // member of the wrong JSON type, and two tables sharing a nonempty name
        // (DuplicateEntry).  Other missing members take their defaults (empty for the
        // members canonical output requires); databaseMappingProblems() reports
        // what must still be filled in before a database is used.  Lenient reading
        // keeps a wrongly typed member in its object's `extra`, keeps duplicate
        // names, and drops a non-object table or field entry, with diagnostics.  A
        // version-0 descriptor is upgraded: its `ki_description` and `ki_fp_filters`
        // field records supply the table properties (the last one wins) and remain
        // ordinary fields.  A newer version is read and marked (isNewerVersion(),
        // and a diagnostic in lenient mode).
        //
        // Writing produces meta.version databaseLibrary::versions::current, every
        // table's required members and its properties and fields, and only the
        // defaulted scalars that are present; tables and fields keep their order, and
        // no comments are written.  Strict writing refuses what strict reading
        // refuses, a `/` in a sub-library name and a negative cache value.  A
        // descriptor read from (or a file declaring) a newer version is refused
        // unless options allow the downgrade, and even then (ConversionRefused) when
        // it holds members this library does not interpret.  The stored password is
        // written unless options omit it.

        [[nodiscard]] static Result<DatabaseLibrary> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<DatabaseLibrary>> parse(std::string_view text, const ReadOptions& options);
        [[nodiscard]] static Result<ReadResult<DatabaseLibrary>> fromJson(const Json& document, const ReadOptions& options = {});

        /// Read a file whose name ends in ".kicad_dbl".
        [[nodiscard]] static Result<DatabaseLibrary> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<DatabaseLibrary>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<Json> toJson(const WriteOptions& options = {}) const;
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_dbl".  An existing
        /// file declaring a newer schema version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this descriptor.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const DatabaseLibrary&, const DatabaseLibrary&) = default;

    private:
        explicit DatabaseLibrary(detail::Blank) {}

        std::int64_t _version = databaseLibrary::versions::current;
        std::optional<std::string> _filename;
        Json _metadataExtra = Json::object();
        std::optional<std::string> _name;
        std::optional<std::string> _description;
        databaseLibrary::Source _source;
        std::vector<databaseLibrary::TableMapping> _libraries;
        databaseLibrary::Cache _cache;
        std::optional<bool> _globallyUniqueKeys;
        Json _extra = Json::object();

        friend struct detail::DocumentAccess;
    };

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

}  // namespace kicad
