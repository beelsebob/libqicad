/// @file
/// A project's top-level sheets and the hierarchies below them: found for
/// recordedPages(), and read to be changed together for Schematic::annotate()
/// and Schematic::renumberPages().
#pragma once

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project/SchematicSettings.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ChangedSheet.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/Legacy.hpp"

namespace qicad::detail {

    /// Whether `a` and `b` are one file.
    [[nodiscard]] bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b);

    /// The entry for `root` in `environment.project`'s list of top-level sheets:
    /// that whose file is `environment.schematicPath`, or without one that with
    /// its root UUID.  Null when the project lists no more than one, or not this.
    [[nodiscard]] const project::TopLevelSheet* topLevelEntry(const Schematic& root, const Environment& environment);

    /// The UUID the instance paths below `root` start with: that of its
    /// topLevelEntry(), unless it is all zeros, else its file's.
    [[nodiscard]] std::optional<Uuid> leadingUuid(const Schematic& root, const Environment& environment);

    /// The file of `root`, if it has a topLevelEntry(), normal: its sheets' files
    /// are found from there, as it need not be in the project's directory.
    [[nodiscard]] std::optional<std::filesystem::path> topLevelFile(const Schematic& root, const Environment& environment);

    /// Whether `record`, of the `sheet_instances` of `document`, is that of
    /// `document` itself as the top-level sheet at `path`.
    [[nodiscard]] bool isOwnRecord(const schematic::SheetInstance& record, const Schematic& document, const std::string& path);

    /// A top-level sheet of a project, and the hierarchy below it.
    struct ProjectTree {
        const Schematic* root = nullptr;
        /// Its name, when the project has others; else empty.
        std::string name;
        /// Where it was read from, and what holds it; none for the schematic
        /// itself.
        std::optional<std::filesystem::path> path;
        std::shared_ptr<const Schematic> document;
        /// For reading the sheets below it.
        Environment environment;
    };

    /// The top-level sheets of the project `schematic` is one of, in the order
    /// the project lists them: `schematic` itself, and the others read from their
    /// files, through one cache.  It is alone when the project lists no others, or
    /// does not list it.  Each other that cannot be read is left out, and passed
    /// to `onError`.  `warnings` gets what is odd in the project's list.
    ///
    /// Our conventions: a sheet with no name takes the stem of its file's, or
    /// `Root` without one, and a file listed twice counts once.
    [[nodiscard]] std::vector<ProjectTree> projectTrees(const Schematic& schematic, const Environment& environment, std::vector<Error>& warnings,
                                                        const std::function<void(const Error& error)>& onError);

    /// The pages of each of `trees` in turn, each tree's as recordedPages() has
    /// them.  The root of one with a name has that as its sheet's name and starts
    /// its readable path (`/Logic/`), and of one that was read, its file and
    /// document.
    [[nodiscard]] std::vector<SchematicPage> joinedPages(const std::vector<ProjectTree>& trees, const UnreadSheet& onError);

    /// The schematic files of the project a schematic is a top-level sheet of:
    /// its own, those of the project's other top-level sheets, and those below
    /// them, with the changes to be made to each.  Nothing is changed until
    /// commit().
    struct ProjectSheets {
        /// A document, and its items as they are to be.
        struct File {
            const Schematic* document = nullptr;
            /// Where it was read from; none for the schematic itself.
            std::optional<std::filesystem::path> path;
            /// The items to be replaced, by index.
            std::map<std::size_t, schematic::Item> edited;
            /// Its `sheet_instances`, if they are to be replaced.
            std::optional<std::vector<schematic::SheetInstance>> sheetInstances;
            /// Its legacy members, if they are to be replaced.
            std::optional<schematic::Legacy> legacy;
            /// Items to be added after the others.
            std::vector<schematic::Item> added;
            /// Its `lib_symbols`, if they are to be replaced.
            std::optional<std::vector<schematic::LibraryEntry>> librarySymbols;

            /// Whether anything is to change.
            [[nodiscard]] bool changes() const { return !edited.empty() || sheetInstances || legacy || !added.empty() || librarySymbols; }
        };

        /// Reads them, through `from`, whose schematic is replaced by `schematic`.
        /// A sheet that cannot be read fails it: what is on it would be unknown.
        [[nodiscard]] static Result<ProjectSheets> read(Schematic& schematic, const Environment& from);

        /// The item of `file` at `index`, to be changed.
        [[nodiscard]] schematic::Item& editable(File& file, std::size_t index);
        /// The item of `file` at `index` as it is to be.
        [[nodiscard]] const schematic::Item& itemOf(const File& file, std::size_t index) const;

        /// The indices in `projects`, and in that project's paths, of what it
        /// records of the use of a sheet that `isUse` accepts: under this project,
        /// or without one where it is recorded.  With no such record, an empty one
        /// is made, for `path`.
        template <class Path, class IsUse>
        [[nodiscard]] std::pair<std::size_t, std::size_t> recordOf(std::vector<schematic::InstanceProject<Path>>& projects, const std::string& path,
                                                                   const IsUse& isUse) const {
            const auto records = [&isUse](const auto& project) {
                return std::ranges::any_of(project.paths, isUse);
            };
            auto own = std::ranges::find_if(projects, [&](const auto& project) { return project.name == projectName && records(project); });
            if (own == projects.end() && !environment.projectPath) {
                own = std::ranges::find_if(projects, records);
            }
            if (own == projects.end()) {
                own = std::ranges::find(projects, projectName, &schematic::InstanceProject<Path>::name);
                if (own == projects.end()) {
                    schematic::InstanceProject<Path> project;
                    project.name = projectName;
                    own = projects.insert(projects.end(), std::move(project));
                }
                Path record;
                record.path = path;
                own->paths.push_back(std::move(record));
                return {static_cast<std::size_t>(own - projects.begin()), own->paths.size() - 1};
            }
            return {static_cast<std::size_t>(own - projects.begin()), static_cast<std::size_t>(std::ranges::find_if(own->paths, isUse) - own->paths.begin())};
        }

        /// Makes the changes, by one transaction called `name` in each document:
        /// in copies of the others', which it returns and puts in the cache, and
        /// then, once those are made, in the schematic itself.
        [[nodiscard]] Result<std::vector<schematic::ChangedSheet>> commit(const std::string& name);

        Schematic* schematic = nullptr;
        Environment environment;
        std::string projectName;
        /// The project's top-level sheets, in its order.
        std::vector<ProjectTree> trees;
        /// The pages of them all, as they are plotted, their numbers repaired; and
        /// the number recorded for each.
        std::vector<SchematicPage> pages;
        std::vector<std::optional<std::string>> recordedNumbers;
        /// In the order the walk first meets them, and the index of each.
        std::vector<File> files;
        std::map<const Schematic*, std::size_t> fileOf;
        /// The path of each page as people read it, by its instance path.
        StringMap sheetNames;
        std::vector<Error> warnings;
    };

}  // namespace qicad::detail
