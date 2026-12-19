/// @file
/// The historical producer record of symbol library files.  The conventions of
/// SymbolLibrary.hpp apply.
#pragma once

#include <optional>
#include <string>

namespace qicad::symbolLibrary {

    /// `(host eeschema [HOST-VERSION])`: the producer record of files before
    /// 20200827.
    struct LegacyHost {
        std::string name;                    ///< The program's name.
        std::optional<std::string> version;  ///< The program's version.

        friend bool operator==(const LegacyHost&, const LegacyHost&) = default;
    };

}  // namespace qicad::symbolLibrary
