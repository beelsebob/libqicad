// The database connection and cache policy of a database library descriptor.
// The conventions of database_library.hpp apply.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "kicad/common.hpp"

namespace kicad {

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

}  // namespace kicad
