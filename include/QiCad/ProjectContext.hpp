/// @file
/// A project opened as one: the board, its custom rules, its schematics and the
/// environment to show them in, found from any one of its files.
///
///     auto context = ProjectContext::open("Keyboard Hub.kicad_pcb");
///     auto mask = context->board->layerShape("F.Mask", *context);
///
/// What custom rules can change (the openings of masks, zones' fills, drawings
/// that refill them, design rule checks, manufacturing files and 3D models)
/// takes a ProjectContext, so that the rules are not forgotten.  Everything else
/// takes an Environment: boardEnvironment() or schematicEnvironment().
#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FileSubstitute.hpp"

namespace qicad {

    /// What ProjectContext::open() reads, and from where.
    struct ProjectContextOptions {
        /// Whether the board is read.  Without it, its rules still are.
        bool board = true;
        /// Whether the top-level schematics are read.
        bool schematics = true;
        /// Whether the library tables are read, and the installed libraries
        /// found (see Environment::installedLibraries).  Libraries' contents
        /// are read when they are first wanted.
        bool libraries = true;
        /// The project (`.kicad_pro`); none for the one ProjectContext::open() finds.
        std::optional<std::filesystem::path> project{};
        /// The custom rules (`.kicad_dru`); none for the board's namesake.
        std::optional<std::filesystem::path> rules{};
        /// What files are read from in place of themselves: from a file of the
        /// project's to the one holding the contents it is to be taken to have,
        /// or to the contents, such as an autosave (see
        /// autosave::findNewestUnsaved()) or what an editor has not saved.
        ///
        ///  * The project, board, custom rules and schematics can have one,
        ///    with the sheets read later through `environment.schematicCache`.
        ///    One for any other kind of file is not used, which is a warning.
        ///    One for a file that nothing reads does nothing:
        ///    ProjectContext::files() says which were used.
        ///  * Only the contents come from it.  Every path, and what is found
        ///    or named by one, is the source's.
        ///  * The source need not be there, and may be spelled in any way.
        ///  * One that cannot be read fails open(), and later fails the sheet
        ///    read from it.  The source is never read instead.
        ///  * Documents read from one count as modified, as their own files do
        ///    not hold their contents.  Nothing is written by itself: writing
        ///    one to its source's path leaves the substitute as it is.
        ///
        /// The loaders of Environment (Environment::loadBoard(), say) read the
        /// file they are given.
        std::map<std::filesystem::path, FileSubstitute> substitutes{};
        /// Path variables that win over KiCad's own (libraryPaths::pathVariables()),
        /// and in library tables over the project's text variables.
        StringMap environmentVariables{};
        /// Environment::variant.
        std::optional<std::string> variant{};
        /// How the files are read.  Without a `projectName`, schematics are
        /// given the project's.  Library tables are read leniently whatever
        /// this says.
        ReadOptions read{};
    };

    /// A project's documents, and what they are shown under.
    ///
    /// It is moved, not copied.  The documents stay where they are when it is,
    /// so every Environment it has given stays valid until the context, or the
    /// document it refers to, is destroyed or replaced.
    ///
    /// Nothing is read again by itself: when changedFiles() is not empty, open
    /// a new context.
    struct ProjectContext {
        /// A schematic at the top of the hierarchy.
        struct TopLevelSchematic {
            /// The name the project gives it, else its file's stem.
            std::string name;
            std::filesystem::path path;  ///< Its file.
            /// Shared with `environment.schematicCache`, so not to be changed:
            /// edit a copy (`Schematic copy{*schematic};`), shown by
            /// Environment::forSchematic(), and write that.
            std::shared_ptr<const Schematic> schematic;
        };

        /// A file looked for on opening, or read since (a sheet, say).
        struct File {
            /// What a file is of the project.
            enum class Kind {
                Project,      ///< Its project file.
                Board,        ///< Its board.
                CustomRules,  ///< Its custom rules.
                Schematic,    ///< A schematic of it.
                LibraryTable  ///< A library table.
            };
            Kind kind = Kind::Project;  ///< What it is of the project.
            /// Absolute and normal.
            std::filesystem::path path;
            /// Whether it was there.  One that was not would count if it appeared.
            bool found = false;
            /// What its contents are read from instead, if anything (see
            /// ProjectContextOptions::substitutes).
            std::optional<std::filesystem::path> substitute{};

            friend bool operator==(const File&, const File&) = default;
        };

        /// What was passed over in reading `file`, or not found.
        struct Warning {
            std::filesystem::path file;  ///< The file.
            Error error;                 ///< What is wrong.

            friend bool operator==(const Warning&, const Warning&) = default;
        };

        /// Null without one.
        std::unique_ptr<Project> project;
        /// Null without one, or if it was not asked for.
        std::unique_ptr<Board> board;
        /// Null without any.  Rules that are there but cannot be read fail
        /// open(), so null always means that there are none.
        std::unique_ptr<CustomRules> rules;
        /// The project's, in its order, less those whose files are not there
        /// (which `warnings` says).  A schematic given to open() that is not
        /// among them, being a sheet below one, comes after them.
        std::vector<TopLevelSchematic> schematics;
        std::vector<Warning> warnings;  ///< What was passed over, or not found, on opening.

        /// What every document here is shown under: the project, path
        /// variables, libraries and schematic cache, and where the project and
        /// board files are, or would be.  It shows no document itself.
        /// Changes to it (a stylesheet, say) are in each Environment given
        /// after.
        Environment environment;

        /// A context of nothing, whose members can be given.
        ProjectContext();
        ProjectContext(const ProjectContext&) = delete;
        ProjectContext(ProjectContext&&) noexcept;
        ProjectContext& operator=(const ProjectContext&) = delete;
        ProjectContext& operator=(ProjectContext&&) noexcept;
        ~ProjectContext();

        /// Opens the project that the file at `path` (a `.kicad_pro`,
        /// `.kicad_pcb` or `.kicad_sch`) belongs to:
        ///
        ///  * the project is the one `options` names, else the file's namesake
        ///    beside it, else for a schematic, the one project beside it that
        ///    lists it as a top-level sheet (failing with
        ///    ErrorCode::InvalidArgument if several do);
        ///  * the board is the project's namesake, unless it is `path`, and the
        ///    rules are those `options` names, else the board's namesake;
        ///  * the schematics are the project's `top_level_sheets`, else its
        ///    namesake.
        ///
        /// Without a project, the namesakes of the file itself are taken.
        ///
        /// `path`, and the files `options` names, must be there.  Any other may
        /// be missing, which leaves its member empty.  A file that is there but
        /// cannot be read fails, the error naming it, but for a library table
        /// that another includes, which is a warning.
        ///
        /// Paths in the environment and `schematics` are as `path` and
        /// `options` spell them, so one relative to the working directory is
        /// taken from wherever that is when it is used.
        [[nodiscard]] static Result<ProjectContext> open(const std::filesystem::path& path, const ProjectContextOptions& options = {});

        /// `environment`, showing `shown` as the project's board.  `shown`
        /// must outlive the result's use.
        [[nodiscard]] Environment boardEnvironment(const Board& shown) const;
        /// `environment`, showing `board`, if there is one.
        [[nodiscard]] Environment boardEnvironment() const;
        /// `environment`, showing the top-level schematic `index` of
        /// `schematics`; showing none if there is no such one.
        [[nodiscard]] Environment schematicEnvironment(std::size_t index = 0) const;

        /// @name Changes on disk
        ///
        /// Files are told apart by whether they are there, when they were last
        /// written and their sizes, without reading them.  The files of
        /// libraries themselves are not among them, only the tables'.  These
        /// read `environment.schematicCache`, so are not to be called while
        /// another thread uses it; checking rules and filling zones do not.
        /// @{

        /// The files looked for, each once: on opening, and the sheets read
        /// through `environment.schematicCache` since.
        [[nodiscard]] std::vector<File> files() const;
        /// Those changed, added or removed on disk since they were looked for,
        /// or whose substitutes were, each by its own path and not the
        /// substitute's.
        [[nodiscard]] std::vector<std::filesystem::path> changedFiles() const;
        /// Takes the file at `path` as it now is to be what this context
        /// holds, after the program has written it.  From then on it has no
        /// substitute.
        void markCurrent(const std::filesystem::path& path);
        /// @}

    private:
        struct Tracked {
            File file;
            detail::ContentStamp stamp;
        };

        /// The files looked for, with those of the schematic cache's that are
        /// not among them.
        [[nodiscard]] std::vector<Tracked> tracked() const;
        /// Takes `given` (ProjectContextOptions::substitutes) as the substitutes
        /// to read from, unless one cannot be read.
        [[nodiscard]] Result<void> setSubstitutes(const std::map<std::filesystem::path, FileSubstitute>& given);
        /// Whether there is a file of `kind` at `path`, or a substitute for it,
        /// from now on among `files()`.
        bool lookFor(File::Kind kind, const std::filesystem::path& path);
        void warn(const std::filesystem::path& file, std::vector<Error> errors);

        [[nodiscard]] Result<void> readSchematics(const std::filesystem::path& opened, const ProjectContextOptions& options);
        [[nodiscard]] Result<void> openLibraries(const ProjectContextOptions& options, const std::optional<std::filesystem::path>& settingsDirectory);

        std::vector<Tracked> _files;
        std::vector<detail::Substitute> _substitutes;
    };

}  // namespace qicad
