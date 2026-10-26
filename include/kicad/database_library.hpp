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
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad {

    /// The schema versions this library knows.
    namespace database_library_versions {
        /// Written by this library.
        inline constexpr std::int64_t current = 1;
        /// The historical schema, upgraded on reading: the columns of its
        /// `ki_description` and `ki_fp_filters` field records become table properties.
        inline constexpr std::int64_t legacy = 0;
    }  // namespace database_library_versions

    /// `source`: the database connection.  When `connection_string` is nonempty
    /// it is used; otherwise the DSN data (`dsn`, `username`, `password`) is.
    /// Both may be stored; neither is ever derived from the other.
    struct DatabaseSource {
        std::optional<std::string> type;      ///< Default "odbc", the only defined mechanism; any string is kept.
        std::optional<std::string> dsn;       ///< ODBC data-source name; default "".
        std::optional<std::string> username;  ///< Default "".
        /// Sensitive.  Kept as read and written back unless
        /// WriteOptions::omit_database_password.  This library never consults a
        /// credential store; a caller that obtains a password from one must not
        /// store it here unless the user asked for it to be saved in the file.
        std::optional<std::string> password;
        std::optional<std::string> connection_string;  ///< Driver-specific; default "".
        std::optional<std::int64_t> timeout_seconds;   ///< Default 2.
        Json extra = Json::object();

        [[nodiscard]] std::string type_or_default() const { return type.value_or("odbc"); }

        [[nodiscard]] std::int64_t timeout_or_default() const noexcept { return timeout_seconds.value_or(2); }

        /// Whether the connection string (rather than the DSN data) is used.
        [[nodiscard]] bool uses_connection_string() const noexcept { return connection_string && !connection_string->empty(); }

        /// The connection string with every exact `${CWD}` replaced by the
        /// lexically normalized directory containing the descriptor, with no
        /// trailing separator.  `descriptor_path` must be absolute (the caller
        /// resolves a relative one); otherwise ErrorCode::InvalidArgument.
        [[nodiscard]] Result<std::string> resolved_connection_string(const std::filesystem::path& descriptor_path) const;

        friend bool operator==(const DatabaseSource&, const DatabaseSource&) = default;
    };

    /// `cache`: the in-memory table-cache policy (performance only).  Zero is an
    /// ordinary value; strict writing refuses negative values.
    struct DatabaseCache {
        std::optional<std::int64_t> max_size;  ///< Cached table result sets; default 256.
        std::optional<std::int64_t> max_age;   ///< Seconds; default 60.
        Json extra = Json::object();

        [[nodiscard]] std::int64_t max_size_or_default() const noexcept { return max_size.value_or(256); }

        [[nodiscard]] std::int64_t max_age_or_default() const noexcept { return max_age.value_or(60); }

        friend bool operator==(const DatabaseCache&, const DatabaseCache&) = default;
    };

    /// A table's `properties`: each present member names the column that
    /// populates an intrinsic symbol property.  The values are column names,
    /// never literal property values.
    struct DatabaseProperties {
        std::optional<std::string> description;
        std::optional<std::string> footprint_filters;  ///< Additional footprint filters.
        std::optional<std::string> keywords;
        std::optional<std::string> exclude_from_sim;    ///< Column of boolean-like values.
        std::optional<std::string> exclude_from_bom;    ///< Column of boolean-like values.
        std::optional<std::string> exclude_from_board;  ///< Column of boolean-like values.
        Json extra = Json::object();

        friend bool operator==(const DatabaseProperties&, const DatabaseProperties&) = default;
    };

    /// One `fields[]` record: a database column shown as a KiCad symbol field.
    /// The version-0 `ki_description` and `ki_fp_filters` records remain ordinary
    /// field mappings after their columns are transferred to the properties.
    struct DatabaseFieldMapping {
        std::string column;                      ///< Source column; written even when empty.
        std::string name;                        ///< Destination field name; written even when empty.
        std::optional<bool> visible_on_add;      ///< Default false.
        std::optional<bool> visible_in_chooser;  ///< Default false.
        std::optional<bool> show_name;           ///< Default false.
        /// Keep the cached symbol field's presentation instead of applying the
        /// three flags above.  Default false.
        std::optional<bool> inherit_properties;
        Json extra = Json::object();

        friend bool operator==(const DatabaseFieldMapping&, const DatabaseFieldMapping&) = default;
    };

    /// One `libraries[]` record: a database table exposed as a sub-library.
    struct DatabaseTableMapping {
        /// Sub-library name; strict writing refuses a `/`.  A nonempty name must be
        /// unique among the tables: strict reading refuses a repeated one.
        std::string name;
        std::string table;       ///< Database table.
        std::string key;         ///< Column of the row's unique key.
        std::string symbols;     ///< Column of symbol-library identifiers (see split_database_list).
        std::string footprints;  ///< Column of footprint identifiers (see split_database_list).
        /// Column of pin-to-pad mapping JSON text; absent or empty means none.
        std::optional<std::string> pins;
        DatabaseProperties properties;
        std::vector<DatabaseFieldMapping> fields;  ///< Applied, and ordered, as listed.
        Json extra = Json::object();

        /// Whether `field` is applied as a symbol field: every mapping is, except
        /// a `Footprint` mapping of the `footprints` column (which the table
        /// mapping already processes).
        [[nodiscard]] bool applies(const DatabaseFieldMapping& field) const noexcept;

        friend bool operator==(const DatabaseTableMapping&, const DatabaseTableMapping&) = default;
    };

    /// A `.kicad_dbl` document.
    struct DatabaseLibrary {
        /// `meta.version` as read (required: strict reading refuses a descriptor
        /// without one); the writer always emits the current version.
        std::int64_t version = database_library_versions::current;
        /// `meta.filename`: advisory only, kept as read and never updated.
        std::optional<std::string> filename;
        Json meta_extra = Json::object();        ///< Unknown members of `meta`.
        std::optional<std::string> name;         ///< Display name; default "".  Not the library-table nickname.
        std::optional<std::string> description;  ///< Default "".
        DatabaseSource source;
        std::vector<DatabaseTableMapping> libraries;
        DatabaseCache cache;
        /// Whether a row key alone identifies a symbol across every mapping, so
        /// that keys are not prefixed by the sub-library name.  Default false.
        std::optional<bool> globally_unique_keys;
        Json extra = Json::object();

        /// A new, empty descriptor at the current schema version.
        [[nodiscard]] static DatabaseLibrary make_new() { return DatabaseLibrary{}; }

        /// Whether the descriptor declares a schema newer than this library
        /// understands.  Its material is kept, but it is not rewritten as the
        /// current version unless that is allowed and provably lossless.
        [[nodiscard]] bool is_newer_version() const noexcept { return version > database_library_versions::current; }

        /// The first table mapping with this sub-library name, or nullptr.
        [[nodiscard]] const DatabaseTableMapping* find_table(std::string_view name) const noexcept;

        friend bool operator==(const DatabaseLibrary&, const DatabaseLibrary&) = default;
    };

    /// The items of a database `symbols` or `footprints` column value, which are
    /// separated by semicolons, tabs, carriage returns or line feeds.  Empty items
    /// are dropped; nothing is trimmed.
    [[nodiscard]] std::vector<std::string> split_database_list(std::string_view value);

    /// A database key with each `<`, `>`, `"`, backslash, colon, tab, line feed
    /// and carriage return replaced by one underscore; everything else (spaces
    /// and `/` included) is unchanged.
    [[nodiscard]] std::string sanitize_database_key(std::string_view key);

    /// The name, within the descriptor's library-table nickname, of the symbol
    /// for the row with `key` in `table`: the sub-library name, `/` and the
    /// sanitized key, or the sanitized key alone when keys are globally unique.
    [[nodiscard]] std::string database_symbol_name(const DatabaseLibrary& library, const DatabaseTableMapping& table, std::string_view key);

    /// What must hold before a database is connected or symbols produced, beyond
    /// what reading and writing check: every table has a nonempty name, table,
    /// key, symbols and footprints column, no two tables share a nonempty name,
    /// and every field has a nonempty column and name.  These are mapping errors, distinct from descriptor
    /// parsing, and do not stop the descriptor being read or written.  (That the
    /// named columns exist, and that identifiers and pin maps in the database are
    /// valid, can only be checked against the database.)
    [[nodiscard]] std::vector<Error> database_mapping_problems(const DatabaseLibrary& library);

}  // namespace kicad
