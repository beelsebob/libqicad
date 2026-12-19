/// @file
/// The database connection and cache policy of a database library descriptor.
/// The conventions of DatabaseLibrary.hpp apply.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::databaseLibrary {

    /// `source`: the database connection.  When `connection_string` is nonempty
    /// it is used; otherwise the DSN data (`dsn`, `username`, `password`) is.
    /// Both may be stored; neither is ever derived from the other.
    struct Source {
        std::optional<std::string> type;      ///< Default "odbc", the only defined mechanism; any string is kept.
        std::optional<std::string> dsn;       ///< ODBC data-source name; default "".
        std::optional<std::string> username;  ///< Default "".
        /// Sensitive.  Kept as read and written back unless
        /// WriteOptions::omitDatabasePassword.  This library never consults a
        /// credential store; a caller that obtains a password from one must not
        /// store it here unless the user asked for it to be saved in the file.
        std::optional<std::string> password;
        std::optional<std::string> connectionString;  ///< Driver-specific; default "".
        std::optional<std::int64_t> timeoutSeconds;   ///< Default 2.
        Json extra = Json::object();                  ///< Members this library does not type, kept as read.

        /// Its `type`, or `odbc` when it gives none.
        [[nodiscard]] std::string typeOrDefault() const { return type.value_or("odbc"); }

        /// Its `timeout_seconds`, or 2 when it gives none.
        [[nodiscard]] std::int64_t timeoutOrDefault() const noexcept { return timeoutSeconds.value_or(2); }

        /// Whether the connection string (rather than the DSN data) is used.
        [[nodiscard]] bool usesConnectionString() const noexcept { return connectionString && !connectionString->empty(); }

        /// The connection string with every exact `${CWD}` replaced by the
        /// lexically normalized directory containing the descriptor, with no
        /// trailing separator.  `descriptorPath` must be absolute (the caller
        /// resolves a relative one); otherwise ErrorCode::InvalidArgument.
        [[nodiscard]] Result<std::string> resolvedConnectionString(const std::filesystem::path& descriptorPath) const;

        friend bool operator==(const Source&, const Source&) = default;
    };

    /// `cache`: the in-memory table-cache policy (performance only).  Zero is an
    /// ordinary value; strict writing refuses negative values.
    struct Cache {
        std::optional<std::int64_t> maxSize;  ///< Cached table result sets; default 256.
        std::optional<std::int64_t> maxAge;   ///< Seconds; default 60.
        Json extra = Json::object();          ///< Members this library does not type, kept as read.

        /// Its `max_size`, or 256 when it gives none.
        [[nodiscard]] std::int64_t maxSizeOrDefault() const noexcept { return maxSize.value_or(256); }

        /// Its `max_age`, or 60 when it gives none.
        [[nodiscard]] std::int64_t maxAgeOrDefault() const noexcept { return maxAge.value_or(60); }

        friend bool operator==(const Cache&, const Cache&) = default;
    };

}  // namespace qicad::databaseLibrary
