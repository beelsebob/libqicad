// Library settings of the project file (`libraries`, `cvpcb`).  The conventions
// of project.hpp apply.
#pragma once

#include <optional>

#include "kicad/common.hpp"

namespace kicad::project {

    /// `libraries`: library nicknames in user-preferred order.
    struct LibrarySettings {
        StringList pinnedSymbolLibs;
        StringList pinnedFootprintLibs;
        StringList pinnedDesignBlockLibs;
        Json extra = Json::object();

        friend bool operator==(const LibrarySettings&, const LibrarySettings&) = default;
    };

    /// `cvpcb`
    struct CvpcbSettings {
        StringList equivalenceFiles;
        Json extra = Json::object();

        friend bool operator==(const CvpcbSettings&, const CvpcbSettings&) = default;
    };

}  // namespace kicad::project
