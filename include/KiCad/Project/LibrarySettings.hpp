// Library settings of the project file (`libraries`, `cvpcb`).  The conventions
// of Project.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Common.hpp"
#include "KiCad/Json.hpp"

namespace kicad::project {

    /// `libraries`: library nicknames in user-preferred order.
    struct LibrarySettings {
        StringList pinnedSymbolLibraries;
        StringList pinnedFootprintLibraries;
        StringList pinnedDesignBlockLibraries;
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
