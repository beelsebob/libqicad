/// @file
/// Library settings of the project file (`libraries`, `cvpcb`).  The conventions
/// of Project.hpp apply.
#pragma once

#include <optional>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `libraries`: library nicknames in user-preferred order.
    struct LibrarySettings {
        StringList pinnedSymbolLibraries;  ///< `pinned_symbol_libs`: the nicknames of the symbol libraries pinned, in the user's order.
        /// `pinned_footprint_libs`: the nicknames of the footprint libraries pinned, in the user's
        /// order.
        StringList pinnedFootprintLibraries;
        /// `pinned_design_block_libs`: the nicknames of the design block libraries pinned, in the
        /// user's order.
        StringList pinnedDesignBlockLibraries;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const LibrarySettings&, const LibrarySettings&) = default;
    };

    /// `cvpcb`
    struct CvpcbSettings {
        StringList equivalenceFiles;  ///< `equivalence_files`: the equivalence files CvPcb reads.
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const CvpcbSettings&, const CvpcbSettings&) = default;
    };

}  // namespace qicad::project
