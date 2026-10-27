// The environment in which items look up the resources they need to be
// measured or drawn (fonts, the stylesheet, text variables, ...).
#pragma once

#include <filesystem>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Stylesheet.hpp"

namespace kicad {

    class Project;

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

        /// Text-variable sources searched, in order, before a document's own:
        /// an item's values, an enclosing sheet's, built-in names, and so on.
        std::vector<StringMap> textVariables{};
        /// The project whose `text_variables` a board or schematic falls back
        /// on, if any.
        const Project* project = nullptr;
        /// How many levels deep a text variable's value is itself expanded.
        int textVariableDepth = 6;
        /// Whether, after text variables, environment-variable references are
        /// expanded too (as for paths and URIs).
        bool expandEnvironmentVariables = false;
        /// The application's configured environment variables; they supersede
        /// the process environment.
        StringMap environmentVariables{};
        /// Whether the process environment is looked in after
        /// `environmentVariables`.
        bool useProcessEnvironment = true;
    };

}  // namespace kicad
