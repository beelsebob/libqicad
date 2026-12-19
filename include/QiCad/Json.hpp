/// @file
/// What the JSON documents share: the JSON value types defined (Common.hpp
/// only declares them), and the `meta` object.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "QiCad/Common.hpp"

namespace qicad {

    /// The `meta` object present at the root of a document and in versioned
    /// setting groups.
    struct Metadata {
        std::optional<std::int64_t> version;  ///< The version of the schema it is in.
        /// Non-semantic; only meaningful in a document root.
        std::optional<std::string> filename;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const Metadata&, const Metadata&) = default;
    };

}  // namespace qicad
