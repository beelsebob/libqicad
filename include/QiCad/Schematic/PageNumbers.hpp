/// @file
/// What Schematic::renumberPages() returns.  The conventions of Schematic.hpp
/// apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"

namespace qicad::schematic {

    /// The page number of one use of a sheet, changed.
    struct PageNumberChange {
        /// Its instance path (SchematicSheet::path), and its path as people read
        /// it: `/`, then each sheet's name followed by `/`, starting with that
        /// of the top-level sheet if the project has several (the stem of its
        /// file's name if it has none).
        std::string sheetPath;
        std::string sheetName;  ///< The sheet's path as people read it.
        /// None, or empty, if it had no number; else one another sheet has.
        std::optional<std::string> before;
        std::string after;  ///< The page number after the change.

        friend bool operator==(const PageNumberChange&, const PageNumberChange&) = default;
    };

    /// What Schematic::renumberPages() did.
    struct PageNumberReport {
        /// Every page number changed, in the order the sheets are plotted, a
        /// top-level sheet's hierarchy at a time.
        std::vector<PageNumberChange> changes;
        /// The documents changed, other than that of the schematic itself.
        std::vector<ChangedSheet> sheets;
        std::vector<Error> warnings;  ///< What was read past, or could not be done.
    };

}  // namespace qicad::schematic
