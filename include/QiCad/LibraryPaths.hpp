/// @file
/// Where KiCad's libraries are, as `docs/Library Table File Format.md`
/// describes it: the user's settings directory (which holds the global library
/// tables and `kicad_common.json`), the user's documents directory, the
/// installation's stock libraries, and the path variables library-table URIs
/// are expanded with.
///
/// Nothing here is consulted implicitly: an application that wants KiCad's own
/// libraries asks for these and passes them on (to LibraryTable::resolve, or
/// SymbolLibraries::open), with historicalAlias as the resolution's
/// `fallbackName`.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::libraryPaths {

    /// The KiCad version whose settings and path variables these are: the
    /// directory `10.0`, and `KICAD10_SYMBOL_DIR` and its kin.
    inline constexpr std::string_view settingsVersion = "10.0";
    inline constexpr std::string_view variablePrefix = "KICAD10_";  ///< What the names of that version's path variables start with.

    /// KiCad's versioned user settings directory, which holds the global
    /// `sym-lib-table` and `fp-lib-table` and `kicad_common.json`:
    /// `KICAD_CONFIG_HOME/10.0` when that is set (and not empty), else
    /// `~/Library/Preferences/kicad/10.0` on macOS,
    /// `$XDG_CONFIG_HOME/kicad/10.0` (else `~/.config/kicad/10.0`) on Linux
    /// and `%APPDATA%\kicad\10.0` on Windows.  None when the home or
    /// application-data directory it needs is not known.  It need not exist.
    [[nodiscard]] std::optional<std::filesystem::path> userSettingsDirectory();

    /// KiCad's versioned user documents directory, which `KICAD10_3RD_PARTY`
    /// defaults under: `KICAD_DOCUMENTS_HOME/10.0` when that is set (and not
    /// empty), else `KiCad/10.0` in the documents directory on macOS and
    /// Windows (`~/Documents`; `%USERPROFILE%\Documents`, not following a
    /// redirected Documents folder) and `kicad/10.0` in the XDG user data
    /// directory on Linux (`$XDG_DATA_HOME`, else `~/.local/share`).  None
    /// when the home directory it needs is not known.  It need not exist.
    [[nodiscard]] std::optional<std::filesystem::path> userDocumentsDirectory();

    /// KiCad's versioned user cache directory, which holds (in `embed`) the
    /// embedded files a SPICE export extracts: `kicad/10.0` (Linux) or
    /// `KiCad/10.0` (macOS and Windows) under `KICAD_CACHE_HOME` when that
    /// is set (and not empty), else under the platform's user cache
    /// directory: `$XDG_CACHE_HOME` (else `~/.cache`) on Linux,
    /// `~/Library/Caches` on macOS and `%LOCALAPPDATA%` on Windows.  None
    /// when the directory it needs is not known.  It need not exist.
    [[nodiscard]] std::optional<std::filesystem::path> userCacheDirectory();

    /// Where an installation keeps its stock libraries (the directory holding
    /// `symbols`, `footprints` and `3dmodels`), by default:
    /// `/Applications/KiCad/KiCad.app/Contents/SharedSupport` on macOS,
    /// `/usr/share/kicad` on Linux, and on Windows `KICAD_STOCK_DATA_HOME`
    /// when that is set (and not empty), else `share\kicad` under the usual
    /// installation root, `%ProgramFiles%\KiCad\10.0`.  It need not exist.
    [[nodiscard]] std::optional<std::filesystem::path> defaultStockLibraryRoot();

    /// The current name a historical path-variable name falls back on, when
    /// it has no value of its own: `KICAD10_SYMBOL_DIR` for `KICAD_SYMBOL_DIR`
    /// and for `KICAD` followed by any decimal digits and `_SYMBOL_DIR`
    /// (`KICAD6_SYMBOL_DIR`, `KICAD11_SYMBOL_DIR`); likewise for the versioned
    /// forms of `_FOOTPRINT_DIR`, `_3DMODEL_DIR` and `_3RD_PARTY`; and
    /// `KICAD10_3DMODEL_DIR` for `KISYS3DMOD`.  None for any other name, the
    /// current names included.  Pass it as ResolveOptions::fallbackName.
    [[nodiscard]] std::optional<std::string> historicalAlias(std::string_view name);

    /// What sets up the path variables.
    struct VariableOptions {
        /// The user settings directory whose `kicad_common.json` gives the
        /// paths configured in KiCad (its `environment.vars`); none reads none.
        std::optional<std::filesystem::path> settingsDirectory = userSettingsDirectory();
        /// The stock library root the built-in `KICAD10_SYMBOL_DIR`,
        /// `KICAD10_FOOTPRINT_DIR` and `KICAD10_3DMODEL_DIR` default to under
        /// it (`symbols`, `footprints`, `3dmodels`); none gives them no default.
        std::optional<std::filesystem::path> stockLibraryRoot = defaultStockLibraryRoot();
        /// The versioned documents directory `KICAD10_3RD_PARTY` defaults to
        /// under it (`3rdparty`); none gives it no default.
        std::optional<std::filesystem::path> documentsDirectory = userDocumentsDirectory();
        /// Whether the process environment is consulted.
        bool useProcessEnvironment = true;
        /// Values given explicitly (a tool's options): they win over all else.
        StringMap overrides{};
    };

    /// The path variables library-table URIs are expanded with, as KiCad
    /// would set them up:
    ///
    ///  * a built-in name (one beginning `KICAD10_`) takes its value from the
    ///    process environment when it is set there and not empty, else from
    ///    `kicad_common.json`, else its default;
    ///  * any other name `kicad_common.json` configures takes that value;
    ///  * `overrides` win over all of these.
    ///
    /// Names found nowhere are left out: pass `useProcessEnvironment` on to
    /// the expansion for the rest of the process environment, and
    /// historicalAlias for the historical names.  A `kicad_common.json` that
    /// cannot be read, or is not JSON, adds nothing, and says so in
    /// `warnings` when one is given.
    [[nodiscard]] StringMap pathVariables(const VariableOptions& options = {}, std::vector<Error>* warnings = nullptr);

}  // namespace qicad::libraryPaths
