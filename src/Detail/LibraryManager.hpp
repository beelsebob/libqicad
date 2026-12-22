/// @file
/// What LibraryManager keeps: see LibraryManager.hpp.  The pieces of install()
/// are here too, so that they can be tried without a network.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "QiCad/LibraryManager.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/SymbolLibraryDirectory.hpp"

namespace qicad::detail {

    /// An installed symbol library, read when it is first asked for.
    struct InstalledSymbolLibraryState {
        std::string name;
        std::filesystem::path path;
        bool directory = false;

        mutable std::once_flag loadedOnce;
        mutable std::variant<std::monostate, SymbolLibrary, SymbolLibraryDirectory> loaded;
        /// In name order.
        mutable std::vector<InstalledSymbol> symbols;
        mutable std::optional<Error> error;

        /// Reads the library, once.
        void load() const;
        /// The stored symbol named `name`, once loaded.
        [[nodiscard]] const Symbol* stored(std::string_view name) const;
        /// The symbol called `name`; null if there is none.
        [[nodiscard]] const InstalledSymbol* find(std::string_view name) const;
    };

    /// An installed footprint library, listed when it is first asked for, its footprints read one by
    /// one.
    struct InstalledFootprintLibraryState {
        std::string name;
        std::filesystem::path path;

        mutable std::once_flag listedOnce;
        /// In name order.
        mutable std::vector<InstalledFootprint> footprints;
        mutable std::optional<Error> error;
        mutable std::mutex readMutex;
        mutable std::map<std::string, Result<std::shared_ptr<const Footprint>>, std::less<>> read;

        /// Lists the library, once.
        void list() const;
        /// The footprint called `name`; null if there is none.
        [[nodiscard]] const InstalledFootprint* find(std::string_view name) const;
        /// The footprint called `name`, read if it has not been.
        [[nodiscard]] Result<std::shared_ptr<const Footprint>> footprint(const std::string& name) const;
    };

    /// What a LibraryManager holds.
    struct LibraryManagerState {
        std::vector<std::filesystem::path> searchPaths;
        std::optional<std::filesystem::path> symbolIndexPath;
        std::vector<InstalledSymbolLibrary> symbolLibraries;
        std::vector<InstalledFootprintLibrary> footprintLibraries;
        std::vector<InstalledModelLibrary> modelLibraries;

        std::mutex mutex;
        std::optional<std::vector<InstalledSymbol>> allSymbols;
        std::optional<std::vector<InstalledFootprint>> allFootprints;
        std::map<std::string, std::vector<InstalledSymbol>, std::less<>> symbolSearches;
        std::map<std::string, std::vector<InstalledFootprint>, std::less<>> footprintSearches;
    };

    /// The libraries found under `root` (itself one, or a directory searched as
    /// LibraryManager's constructor documents), each in path order.
    struct FoundLibraries {
        std::vector<std::filesystem::path> symbolLibraries;
        std::vector<std::filesystem::path> footprintLibraries;
        std::vector<std::filesystem::path> modelLibraries;
    };

    [[nodiscard]] FoundLibraries findLibraries(const std::filesystem::path& root);

    /// What install() makes of a URL.
    enum class InstallSource {
        Archive,
        Repository
    };
    /// Its kind, or ErrorCode::InvalidArgument.
    [[nodiscard]] Result<InstallSource> installSource(std::string_view url);

    /// The name a compressed file that is not an archive unpacks to: the last
    /// segment of `url`'s path, without its compression suffix.
    [[nodiscard]] std::string unpackedName(std::string_view url);

    /// Unpacks `archive` into the directory `into` (which exists), a raw
    /// compressed file as `rawName`.  Only files and directories are unpacked;
    /// an entry whose path is absolute or climbs out of `into` fails it.
    [[nodiscard]] Result<void> unpack(const std::filesystem::path& archive, const std::filesystem::path& into, const std::string& rawName);

    /// Downloads `url` (`http`, `https` or `ftp`) to the file `to`.
    [[nodiscard]] Result<void> download(std::string_view url, const std::filesystem::path& to, const libraryManager::InstallOptions& options);

    /// Clones `url` into the directory `into` (which must not exist).  Any URL
    /// libgit2 accepts, local paths included.
    [[nodiscard]] Result<void> clone(std::string_view url, const std::filesystem::path& into, const libraryManager::InstallOptions& options);

    /// Installs what `fetch` puts in the staging directory it is given (a
    /// sibling of `destination`): checks it holds a library that can be read
    /// (from the single directory it holds, when it holds only one, if
    /// `collapse`), and moves it to `destination`.  The staging directory is
    /// removed whatever happens.
    [[nodiscard]] Result<libraryManager::Installed> installStaged(
        const std::filesystem::path& destination, bool collapse,
        const std::function<Result<std::filesystem::path>(const std::filesystem::path& staging)>& fetch);

}  // namespace qicad::detail
