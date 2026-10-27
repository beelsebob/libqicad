// The environment in which items look up the resources they need to be
// measured or drawn (fonts, the stylesheet, text variables, ...).
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Stylesheet.hpp"

namespace kicad {

    class Project;
    class Schematic;

    /// Schematics read from files, kept by path so that a sheet file used in
    /// several places, or by several calls, is read once.  A failed read is
    /// kept too.  Not safe for use by several threads at once.
    class SchematicCache {
    public:
        /// The schematic in `path`, read strictly with `projectName` (see
        /// ReadOptions::projectName) on the first request for that path, made
        /// absolute and normal; later requests return the same result.
        [[nodiscard]] Result<std::shared_ptr<const Schematic>> get(const std::filesystem::path& path, const std::string& projectName = {});

        /// Forget every schematic read, so that later requests read the files again.
        void clear() noexcept { _schematics.clear(); }

    private:
        std::map<std::filesystem::path, Result<std::shared_ptr<const Schematic>>> _schematics;
    };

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
        /// The project file (`.kicad_pro`).  Its directory holds the root
        /// schematic, is the base of the root's relative sheet files, and is
        /// the value of `KIPRJMOD` when no other source defines it; its stem is
        /// the project name sheet instances are looked up under.
        std::optional<std::filesystem::path> projectPath{};
        /// Where documents read on the way are kept; copies of an Environment
        /// share it.  Null reads every file afresh.
        std::shared_ptr<SchematicCache> schematicCache = std::make_shared<SchematicCache>();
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
