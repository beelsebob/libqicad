// The environment in which items look up the resources they need to be
// measured or drawn (fonts, the stylesheet, ...).
#pragma once

#include <filesystem>
#include <vector>

#include "KiCad/Stylesheet.hpp"

namespace kicad {

    /// Where resources are looked up.
    struct Environment {
        /// Font files, or directories searched with their subdirectories,
        /// looked in first, in order.
        std::vector<std::filesystem::path> fontPaths;
        /// Whether the fonts installed on the system (through Fontconfig) are
        /// looked in after `fontPaths`.
        bool useSystemFonts = true;
        /// The prototype graphics of items whose drawing the file leaves out.
        Stylesheet stylesheet{};
    };

}  // namespace kicad
