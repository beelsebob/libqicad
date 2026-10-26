// Library settings of the project file (`libraries`, `cvpcb`).  The conventions
// of project.hpp apply.
#pragma once

#include <optional>

#include "kicad/common.hpp"

namespace kicad::project {

    /// `libraries`: library nicknames in user-preferred order.
    struct LibrarySettings {
        std::optional<StringList> pinned_symbol_libs;
        std::optional<StringList> pinned_footprint_libs;
        std::optional<StringList> pinned_design_block_libs;
        Json extra = Json::object();

        friend bool operator==(const LibrarySettings&, const LibrarySettings&) = default;
    };

    /// `cvpcb`
    struct CvpcbSettings {
        std::optional<StringList> equivalence_files;
        Json extra = Json::object();

        friend bool operator==(const CvpcbSettings&, const CvpcbSettings&) = default;
    };

}  // namespace kicad::project
