/// @file
/// The environment in which items look up the resources they need to be
/// measured or drawn (fonts, the stylesheet, text variables, ...).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Shared.hpp"
#include "QiCad/Stylesheet.hpp"

namespace qicad {

    class Board;
    class CustomRules;
    class DatabaseLibrary;
    class DesignBlockLibrary;
    class Footprint;
    class FootprintLibrary;
    class Jobset;
    class LibraryManager;
    class LibraryTable;
    class LocalState;
    class Project;
    class Schematic;
    namespace schematic {
        struct Connectivity;
    }
    class SymbolLibrary;
    class SymbolLibraryDirectory;
    class SymbolLibraries;
    class FootprintLibraries;
    class Worksheet;
    struct ProjectContext;

    namespace detail {
        /// What a file on disk was when it was looked at, to tell whether it
        /// has changed since.
        struct FileStamp {
            bool found = false;
            std::filesystem::file_time_type modified{};
            std::uintmax_t size = 0;

            /// `path`'s now.  A file that cannot be looked at counts as found,
            /// so that it is not taken for one that is not there.
            [[nodiscard]] static FileStamp of(const std::filesystem::path& path);

            friend bool operator==(const FileStamp&, const FileStamp&) = default;
        };

        /// A file read in place of another: see ProjectContextOptions::substitutes.
        struct Substitute {
            std::filesystem::path source;     ///< Absolute and normal.
            std::filesystem::path canonical;  ///< `source` without symbolic links, as far as it exists.
            std::filesystem::path file;       ///< Holds the contents, unless `contents` does.  Absolute and normal.
            std::shared_ptr<const std::string> contents{};

            /// The one of `substitutes` for the file at `source`, however it
            /// is spelled, or null.
            [[nodiscard]] static const Substitute* find(const std::vector<Substitute>& substitutes, const std::filesystem::path& source);
        };

        /// What a file, and its substitute if it has one, were when its
        /// contents were looked for.
        struct ContentStamp {
            FileStamp source;
            std::optional<std::filesystem::path> substitute{};
            /// The substitute's, if it is a file.
            std::optional<FileStamp> substituteStamp{};

            [[nodiscard]] static ContentStamp of(const std::filesystem::path& path, const std::vector<Substitute>& substitutes);
            /// Whether either is no longer as it was, the file being at `path`.
            [[nodiscard]] bool changed(const std::filesystem::path& path) const;
            /// Whether there were contents to read.
            [[nodiscard]] bool found() const noexcept { return source.found || substitute.has_value(); }
        };
    }  // namespace detail

    namespace designBlockLibrary {
        struct Item;
    }

    namespace libraryTable {
        enum class Kind;
    }

    /// Schematics read from files, kept by path so that a sheet file used in
    /// several places, or by several calls, is read once.  A failed read is
    /// kept too.  Not safe for use by several threads at once.
    class SchematicCache {
    public:
        /// The schematic in `path`, read strictly with `projectName` (see
        /// ReadOptions::projectName) on the first request for that path, made
        /// absolute and normal; later requests return the same result.  A
        /// ProjectContext's cache reads a file that has a substitute from that
        /// (see ProjectContextOptions::substitutes).
        [[nodiscard]] Result<std::shared_ptr<const Schematic>> get(const std::filesystem::path& path, const std::string& projectName = {});

        /// Keep `schematic` as what `path` holds, which later requests for it
        /// return without reading the file.  A ProjectContext counts the file
        /// as changed once it is written, until told of it
        /// (ProjectContext::markCurrent()).
        void set(const std::filesystem::path& path, std::shared_ptr<const Schematic> schematic);

        /// Forget every schematic read, so that later requests read the files again.
        void clear() noexcept { _schematics.clear(); }

        /// A cache of nothing that reads files as `cache` does, from the same
        /// substitutes, for what must not share `cache`.  Without a `cache`,
        /// an ordinary one.
        [[nodiscard]] static std::shared_ptr<SchematicCache> emptyLike(const std::shared_ptr<SchematicCache>& cache);

    private:
        friend struct ProjectContext;

        struct Entry {
            Result<std::shared_ptr<const Schematic>> schematic;
            detail::ContentStamp stamp;  ///< The file's, from before it was read.
        };

        std::map<std::filesystem::path, Entry> _schematics;
        std::vector<detail::Substitute> _substitutes;
    };

    /// A source of text variables: the value of a name, or none.
    using TextResolver = std::function<std::optional<std::string>(const std::string& name)>;

    /// Where resources are looked up.
    struct Environment {
        /// Font files, or directories searched with their subdirectories,
        /// looked in first, in order.
        std::vector<std::filesystem::path> fontPaths;
        /// Whether the fonts installed on the system (through Fontconfig) are
        /// looked in after `fontPaths`.
        bool useSystemFonts = true;
        /// The prototype graphics of items whose drawing the file leaves out,
        /// and the styles to draw in.  Copies of an Environment share it until
        /// one changes its own: read it as `stylesheet->pcb`, and change it as
        /// `stylesheet.edit().pcb` or by assigning a Stylesheet.
        Shared<Stylesheet> stylesheet{};

        /// Text-variable sources searched first, in order: each gives a
        /// name's value, or none to pass it on.
        std::vector<TextResolver> textResolvers{};
        /// Text-variable sources searched, in order, before a document's own:
        /// an item's values, an enclosing sheet's, built-in names, and so on.
        std::vector<StringMap> textVariables{};
        /// The project whose `text_variables` a board or schematic falls back
        /// on, if any.
        const Project* project = nullptr;
        /// The project file (`.kicad_pro`).  Its directory holds the root
        /// schematic, is the base of the root's relative sheet files, and is
        /// the value of `KIPRJMOD` unless `environmentVariables` sets it (the
        /// process environment's is not used); its stem is
        /// the project name sheet instances are looked up under.
        std::optional<std::filesystem::path> projectPath{};
        /// Where documents read on the way are kept; copies of an Environment
        /// share it.  Null reads every file afresh, and from where it is even
        /// if a ProjectContext was given a substitute for it.
        std::shared_ptr<SchematicCache> schematicCache = std::make_shared<SchematicCache>();
        /// The symbol libraries placed symbols' library IDs name (see
        /// SymbolLibraries.hpp), which the electrical rule check compares their
        /// cached definitions with; none skips the checks that need them.
        /// Copies share it.
        std::shared_ptr<const SymbolLibraries> symbolLibraries{};
        /// The footprint libraries placed symbols' Footprint fields and
        /// footprint associations name (see FootprintLibraries.hpp), which the
        /// electrical rule check looks their footprints and pads up in; none
        /// skips the checks that need them.  Copies share it.
        std::shared_ptr<const FootprintLibraries> footprintLibraries{};
        /// The installed libraries (see LibraryManager.hpp) whose 3D model
        /// libraries footprints' models are looked for in last, by the
        /// `NAME.3dshapes/FILE` their paths end in (see Board::stepData());
        /// none looks in none.  Copies share it.
        std::shared_ptr<const LibraryManager> installedLibraries{};
        /// The board whose text variables items show their text with when
        /// measured, hit-tested or drawn (Board::expandTextVariables, with
        /// the item's own and its footprint's values first); none shows text
        /// as stored.  The board must outlive the environment's use.
        const Board* board = nullptr;
        /// The board file (`.kicad_pcb`), for its `FILENAME` and `FILEPATH`
        /// text variables.
        std::optional<std::filesystem::path> boardPath{};
        /// The schematic whose text variables items show their text with
        /// when drawn (Schematic::expandTextVariables): the root of the
        /// hierarchy, whose symbols cross-references find; none shows text as
        /// stored.  It must outlive the environment's use.
        const Schematic* schematic = nullptr;
        /// The connectivity of `schematic`'s hierarchy, for the net values
        /// symbols give their text and cross-references (`NET_NAME(PIN)`
        /// and the like); none gives them empty.  It must outlive the
        /// environment's use.
        const schematic::Connectivity* connectivity = nullptr;
        /// The root schematic file (`.kicad_sch`), for the root page's
        /// `FILENAME`.
        std::optional<std::filesystem::path> schematicPath{};
        /// The board or schematic variant text is shown for, by name; none (or a name a
        /// footprint has no variant of) shows the footprint's own values.
        std::optional<std::string> variant{};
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

        /// This environment with `variables`, then `resolver` when given,
        /// searched before its other text-variable sources: the scope of an
        /// item, a footprint, a symbol or a sheet.
        [[nodiscard]] Environment withTextScope(StringMap variables, TextResolver resolver = {}) const;

        /// `text` as the shown document shows it: its text variables
        /// expanded as `board->expandTextVariables`, else
        /// `schematic->expandTextVariables`, expands them with this
        /// environment, or as stored when no document is shown.
        [[nodiscard]] std::string shownText(std::string_view text) const;

        /// The file `path` names: its text variables expanded (as by
        /// `project->expandTextVariables`, when there is a project), then its
        /// environment variables, with `KIPRJMOD` the directory of
        /// `projectPath` unless `environmentVariables` sets it.  A relative result
        /// is found from that directory (left relative without a
        /// `projectPath`).  The result is normal.
        [[nodiscard]] std::filesystem::path resolvePath(std::string_view path) const;

        /// @name Loading files
        ///
        /// Each loader reads, strictly, the file resolvePath(path) names with
        /// the class's `read`.  A schematic is read with the stem of
        /// `projectPath` as its ReadOptions::projectName.
        /// @{

        /// Read the board at `path`.
        [[nodiscard]] Result<Board> loadBoard(std::string_view path) const;
        /// This environment for showing `shown`, read from `path`: its
        /// `board`, and its `boardPath` resolvePath(path), as loadBoard
        /// reads it.  `shown` must outlive the result's use.
        [[nodiscard]] Environment forBoard(const Board& shown, std::string_view path) const;
        /// Read the schematic at `path`, one sheet's file.
        [[nodiscard]] Result<Schematic> loadSchematic(std::string_view path) const;
        /// This environment for showing `shown`, the root of a hierarchy read
        /// from `path`: its `schematic`, and its `schematicPath`
        /// resolvePath(path).  `shown` must outlive the result's use.
        [[nodiscard]] Environment forSchematic(const Schematic& shown, std::string_view path) const;
        /// Read the footprint at `path`.
        [[nodiscard]] Result<Footprint> loadFootprint(std::string_view path) const;
        /// Read the footprint library, a directory, at `path`.
        [[nodiscard]] Result<FootprintLibrary> loadFootprintLibrary(std::string_view path) const;
        /// Read the symbol library at `path`.
        [[nodiscard]] Result<SymbolLibrary> loadSymbolLibrary(std::string_view path) const;
        /// Read the symbol library, a directory, at `path`.
        [[nodiscard]] Result<SymbolLibraryDirectory> loadSymbolLibraryDirectory(std::string_view path) const;
        /// Read the design block, a directory, at `path`.
        [[nodiscard]] Result<designBlockLibrary::Item> loadDesignBlock(std::string_view path) const;
        /// Read the design block library, a directory, at `path`.
        [[nodiscard]] Result<DesignBlockLibrary> loadDesignBlockLibrary(std::string_view path) const;
        /// Read the database library at `path`.
        [[nodiscard]] Result<DatabaseLibrary> loadDatabaseLibrary(std::string_view path) const;
        /// Read the library table at `path`, which lists libraries of kind `kind`.
        [[nodiscard]] Result<LibraryTable> loadLibraryTable(std::string_view path, libraryTable::Kind kind) const;
        /// Read the custom design rules at `path`.
        [[nodiscard]] Result<CustomRules> loadCustomRules(std::string_view path) const;
        /// Read the local state at `path`.
        [[nodiscard]] Result<LocalState> loadLocalState(std::string_view path) const;
        /// Read the worksheet at `path`.
        [[nodiscard]] Result<Worksheet> loadWorksheet(std::string_view path) const;
        /// Read the jobset at `path`.
        [[nodiscard]] Result<Jobset> loadJobset(std::string_view path) const;

        /// The bytes of the image file resolvePath(path) names, which must be
        /// a PNG or JPEG image (JPEG when built with libjpeg) that decodes
        /// completely (ErrorCode::InvalidValue otherwise), as a worksheet
        /// bitmap holds them.
        [[nodiscard]] Result<std::vector<std::uint8_t>> loadImage(std::string_view path) const;
        /// @}
    };

}  // namespace qicad
