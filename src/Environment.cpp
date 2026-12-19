/// @file
/// What documents are shown under: see Environment.hpp.
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Files.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Paths.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DatabaseLibrary.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlockLibrary.hpp"
#include "QiCad/DesignBlockLibrary/Members.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/Jobset.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"
#include "QiCad/Worksheet.hpp"

namespace qicad {

    std::filesystem::path Environment::resolvePath(std::string_view path) const {
        Environment environment = *this;
        environment.expandEnvironmentVariables = true;
        std::optional<std::filesystem::path> projectDirectory;
        if (projectPath) {
            std::error_code ec;
            const auto absolute = std::filesystem::absolute(projectPath->parent_path(), ec);
            projectDirectory = (ec ? projectPath->parent_path() : absolute).lexically_normal();
            // The project's directory, not the process environment's KIPRJMOD.
            environment.environmentVariables.try_emplace("KIPRJMOD", projectDirectory->string());
        }
        const std::string expanded = project ? project->expandTextVariables(path, environment) : Project().expandTextVariables(path, environment);
        auto resolved = detail::fromUtf8(expanded);
        if (resolved.is_relative() && projectDirectory) {
            resolved = *projectDirectory / resolved;
        }
        return resolved.lexically_normal();
    }

    Result<Board> Environment::loadBoard(std::string_view path) const {
        return Board::read(resolvePath(path));
    }

    Environment Environment::forBoard(const Board& shown, std::string_view path) const {
        Environment out = *this;
        out.board = &shown;
        out.boardPath = resolvePath(path);
        return out;
    }

    Environment Environment::forSchematic(const Schematic& shown, std::string_view path) const {
        Environment out = *this;
        out.schematic = &shown;
        out.schematicPath = resolvePath(path);
        return out;
    }

    Result<Schematic> Environment::loadSchematic(std::string_view path) const {
        ReadOptions options;
        if (projectPath) {
            options.projectName = projectPath->stem().string();
        }
        return Schematic::read(resolvePath(path), options).transform([](ReadResult<Schematic>&& result) { return std::move(result.value); });
    }

    Result<Footprint> Environment::loadFootprint(std::string_view path) const {
        return Footprint::read(resolvePath(path));
    }

    Result<FootprintLibrary> Environment::loadFootprintLibrary(std::string_view path) const {
        return FootprintLibrary::read(resolvePath(path));
    }

    Result<SymbolLibrary> Environment::loadSymbolLibrary(std::string_view path) const {
        return SymbolLibrary::read(resolvePath(path));
    }

    Result<SymbolLibraryDirectory> Environment::loadSymbolLibraryDirectory(std::string_view path) const {
        return SymbolLibraryDirectory::read(resolvePath(path));
    }

    Result<designBlockLibrary::Item> Environment::loadDesignBlock(std::string_view path) const {
        return DesignBlock::read(resolvePath(path));
    }

    Result<DesignBlockLibrary> Environment::loadDesignBlockLibrary(std::string_view path) const {
        return DesignBlockLibrary::read(resolvePath(path));
    }

    Result<DatabaseLibrary> Environment::loadDatabaseLibrary(std::string_view path) const {
        return DatabaseLibrary::read(resolvePath(path));
    }

    Result<LibraryTable> Environment::loadLibraryTable(std::string_view path, libraryTable::Kind kind) const {
        return LibraryTable::read(resolvePath(path), kind);
    }

    Result<CustomRules> Environment::loadCustomRules(std::string_view path) const {
        return CustomRules::read(resolvePath(path));
    }

    Result<LocalState> Environment::loadLocalState(std::string_view path) const {
        return LocalState::read(resolvePath(path));
    }

    Result<Worksheet> Environment::loadWorksheet(std::string_view path) const {
        return Worksheet::read(resolvePath(path));
    }

    Result<Jobset> Environment::loadJobset(std::string_view path) const {
        return Jobset::read(resolvePath(path));
    }

    Result<std::vector<std::uint8_t>> Environment::loadImage(std::string_view path) const {
        const auto file = resolvePath(path);
        auto text = detail::readFile(file);
        if (!text) {
            return std::unexpected(text.error());
        }
        std::vector<std::uint8_t> bytes(text->begin(), text->end());
        if (!detail::decodeImage(bytes)) {
            return std::unexpected(Error{ErrorCode::InvalidValue, detail::quoted(file) + ": not a PNG or JPEG image that decodes completely"});
        }
        return bytes;
    }

}  // namespace qicad
