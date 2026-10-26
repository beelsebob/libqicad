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
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/database_library/connection.hpp"
#include "kicad/database_library/table_mapping.hpp"
#include "kicad/database_library/versions.hpp"

namespace kicad {

    /// A `.kicad_dbl` document.
    class DatabaseLibrary {
    public:
        /// A new, empty descriptor at the current schema version.
        DatabaseLibrary() = default;

        /// `meta.version` as read (required: strict reading refuses a descriptor
        /// without one); the writer always emits the current version.
        [[nodiscard]] std::int64_t version() const noexcept { return version_; }

        [[nodiscard]] std::int64_t& version() noexcept { return version_; }

        void set_version(std::int64_t value) noexcept { version_ = value; }

        /// `meta.filename`: advisory only, kept as read and never updated.
        [[nodiscard]] const std::optional<std::string>& filename() const noexcept { return filename_; }

        [[nodiscard]] std::optional<std::string>& filename() noexcept { return filename_; }

        void set_filename(std::optional<std::string> value) { filename_ = std::move(value); }

        /// Unknown members of `meta`.
        [[nodiscard]] const Json& meta_extra() const noexcept { return meta_extra_; }

        [[nodiscard]] Json& meta_extra() noexcept { return meta_extra_; }

        void set_meta_extra(Json value) { meta_extra_ = std::move(value); }

        /// Display name; default "".  Not the library-table nickname.
        [[nodiscard]] const std::optional<std::string>& name() const noexcept { return name_; }

        [[nodiscard]] std::optional<std::string>& name() noexcept { return name_; }

        void set_name(std::optional<std::string> value) { name_ = std::move(value); }

        /// Default "".
        [[nodiscard]] const std::optional<std::string>& description() const noexcept { return description_; }

        [[nodiscard]] std::optional<std::string>& description() noexcept { return description_; }

        void set_description(std::optional<std::string> value) { description_ = std::move(value); }

        [[nodiscard]] const database_library::Source& source() const noexcept { return source_; }

        [[nodiscard]] database_library::Source& source() noexcept { return source_; }

        void set_source(database_library::Source value) { source_ = std::move(value); }

        [[nodiscard]] const std::vector<database_library::TableMapping>& libraries() const noexcept { return libraries_; }

        [[nodiscard]] std::vector<database_library::TableMapping>& libraries() noexcept { return libraries_; }

        void set_libraries(std::vector<database_library::TableMapping> value) { libraries_ = std::move(value); }

        [[nodiscard]] const database_library::Cache& cache() const noexcept { return cache_; }

        [[nodiscard]] database_library::Cache& cache() noexcept { return cache_; }

        void set_cache(database_library::Cache value) { cache_ = std::move(value); }

        /// Whether a row key alone identifies a symbol across every mapping, so
        /// that keys are not prefixed by the sub-library name.  Default false.
        [[nodiscard]] const std::optional<bool>& globally_unique_keys() const noexcept { return globally_unique_keys_; }

        [[nodiscard]] std::optional<bool>& globally_unique_keys() noexcept { return globally_unique_keys_; }

        void set_globally_unique_keys(std::optional<bool> value) { globally_unique_keys_ = std::move(value); }

        [[nodiscard]] const Json& extra() const noexcept { return extra_; }

        [[nodiscard]] Json& extra() noexcept { return extra_; }

        void set_extra(Json value) { extra_ = std::move(value); }

        /// Whether the descriptor declares a schema newer than this library
        /// understands.  Its material is kept, but it is not rewritten as the
        /// current version unless that is allowed and provably lossless.
        [[nodiscard]] bool is_newer_version() const noexcept { return version() > database_library::versions::current; }

        /// The first table mapping with this sub-library name, or nullptr.
        [[nodiscard]] const database_library::TableMapping* find_table(std::string_view name) const noexcept;

        friend bool operator==(const DatabaseLibrary&, const DatabaseLibrary&) = default;

    private:
        explicit DatabaseLibrary(detail::Blank) {}

        std::int64_t version_ = database_library::versions::current;
        std::optional<std::string> filename_;
        Json meta_extra_ = Json::object();
        std::optional<std::string> name_;
        std::optional<std::string> description_;
        database_library::Source source_;
        std::vector<database_library::TableMapping> libraries_;
        database_library::Cache cache_;
        std::optional<bool> globally_unique_keys_;
        Json extra_ = Json::object();

        friend struct detail::DocumentAccess;
    };

    /// The name, within the descriptor's library-table nickname, of the symbol
    /// for the row with `key` in `table`: the sub-library name, `/` and the
    /// sanitized key, or the sanitized key alone when keys are globally unique.
    [[nodiscard]] std::string database_symbol_name(const DatabaseLibrary& library, const database_library::TableMapping& table, std::string_view key);

    /// What must hold before a database is connected or symbols produced, beyond
    /// what reading and writing check: every table has a nonempty name, table,
    /// key, symbols and footprints column, no two tables share a nonempty name,
    /// and every field has a nonempty column and name.  These are mapping errors, distinct from descriptor
    /// parsing, and do not stop the descriptor being read or written.  (That the
    /// named columns exist, and that identifiers and pin maps in the database are
    /// valid, can only be checked against the database.)
    [[nodiscard]] std::vector<Error> database_mapping_problems(const DatabaseLibrary& library);

}  // namespace kicad
