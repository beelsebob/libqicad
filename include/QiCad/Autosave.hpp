/// @file
/// Finding what KiCad holds of a project that has not been saved, as
/// `docs/Autosave Files.md` describes it.
///
///     auto unsaved = qicad::autosave::findNewestUnsaved("Keyboard Hub.kicad_pro");
///     ProjectContextOptions options;
///     for (const auto& each : unsaved->value) {
///         options.substitutes[each.source] = each.substitute();
///     }
///     auto context = ProjectContext::open("Keyboard Hub.kicad_pro", options);
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/FileSubstitute.hpp"

namespace qicad::autosave {

    /// A newer version of one of a project's files than the file itself.
    struct Autosave {
        /// How an autosave is kept.
        enum class Storage {
            File,     ///< A file of its own.
            History,  ///< A commit of the Git repository KiCad keeps a project's history in.
        };
        Storage storage = Storage::File;  ///< How this one is kept.
        /// The file, or the directory the repository is in.
        std::filesystem::path path;
        /// The commit it was read from, by its full hash; empty for a File.
        /// Those of one commit were held together.
        std::string commit{};
        /// The file it stands for, beside the project as that was spelled,
        /// made absolute and normal.
        std::filesystem::path source;
        /// False for one never saved, or removed since.
        bool sourceExists = false;
        /// When the file was written, or when the first commit with these
        /// contents was made (to the second).
        std::filesystem::file_time_type modified{};
        /// What it holds, for one in History; null for a File.
        std::shared_ptr<const std::string> contents{};

        /// What to give ProjectContextOptions::substitutes for `source`.
        [[nodiscard]] FileSubstitute substitute() const { return {path, contents}; }
    };

    /// Where findUnsaved() looks.
    struct FindOptions {
        /// KiCad's settings directory, its version included, which can hold
        /// autosaves; by default libraryPaths::userSettingsDirectory().  Each
        /// version of KiCad has its own, and only this one is looked in.
        std::optional<std::filesystem::path> settingsDirectory{};
    };

    /// The autosaves of the project at `projectPath` (a `.kicad_pro`, which
    /// need not be there, though its directory must) holding work its files do
    /// not, for its board, its schematics and the project itself.  They are
    /// sorted by source, and those of one source by when they were made, so
    /// that the last is the newest.
    ///
    ///  * One counts if its source is not there, or is older and differs in
    ///    any byte.  The files cannot say whether the work is still wanted, or
    ///    was discarded, or only differs in how it is written.
    ///  * Every place KiCad 10 can be set to keep them is looked in, whatever
    ///    it is set to now, as those from before a change of the settings stay:
    ///    beside the project's files and in the settings directory, as files
    ///    and in history.  ZIP backups hold what was saved, so are not looked in.
    ///  * Those in the settings directory are kept by the project's path, so
    ///    are found only if KiCad opened it by `projectPath` or by the path
    ///    that has without symbolic links.
    ///  * Sheets outside the project's directory, and documents never given a
    ///    name, are not among what KiCad keeps there.
    ///  * Where another project is beside a schematic, whether it belongs to
    ///    this one is told by reading this one's hierarchy.
    ///
    /// Whatever is there but cannot be read, or is not complete, is a
    /// diagnostic naming it: only without any does an empty result mean that
    /// nothing unsaved was found.  Nothing is written, locked or removed.
    [[nodiscard]] Result<ReadResult<std::vector<Autosave>>> findUnsaved(const std::filesystem::path& projectPath, const FindOptions& options = {});

    /// What to open the project at `projectPath` with to have its unsaved work:
    /// of what findUnsaved() finds, the newest for each source, and only for
    /// those the project uses.  They are sorted by source.
    ///
    ///  * The project and its board are always used.  A schematic is if it is
    ///    in the hierarchy as it is with all of the unsaved work: so a sheet
    ///    only just added counts, and one only just removed does not, nor does
    ///    one that KiCad's history still has from before it was renamed.
    ///  * If the project cannot be read, or a sheet that is there cannot, what
    ///    is below it is not known.  Schematics not found to be used are then
    ///    kept, each with a diagnostic, rather than work being lost.
    ///
    /// All else is as for findUnsaved().  It reads the project's sheets, so
    /// takes longer if any schematic has unsaved work.
    [[nodiscard]] Result<ReadResult<std::vector<Autosave>>> findNewestUnsaved(const std::filesystem::path& projectPath, const FindOptions& options = {});

}  // namespace qicad::autosave
