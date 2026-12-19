/// @file
/// Finding unsaved work: see Autosave.hpp and `docs/Autosave Files.md`.
#include "QiCad/Autosave.hpp"

#include <git2.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#include "Detail/Autosave.hpp"
#include "Detail/EmbeddedData.hpp"
#include "Detail/Files.hpp"
#include "Detail/Paths.hpp"
#include "Detail/ProjectSheets.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Schematic.hpp"

namespace qicad {

    namespace fs = std::filesystem;

    std::string detail::autosaveKey(const fs::path& projectPath) {
        const std::string text = toUtf8(projectPath);
        const std::string digest = sha256(std::span(reinterpret_cast<const unsigned char*>(text.data()), text.size()));
        return toUtf8(projectPath.stem()) + "-" + digest.substr(0, 12);
    }

    namespace autosave {

        namespace {

            constexpr std::string_view prefix = "_autosave-";

            /// Frees a libgit2 object when it goes out of scope.
            template <class T, void (*free)(T*)>
            struct Owned {
                T* pointer = nullptr;
                Owned() = default;
                Owned(const Owned&) = delete;
                Owned& operator=(const Owned&) = delete;
                ~Owned() { free(pointer); }
            };
            using GitRepository = Owned<git_repository, git_repository_free>;
            using GitCommit = Owned<git_commit, git_commit_free>;
            using GitTree = Owned<git_tree, git_tree_free>;
            using GitEntry = Owned<git_tree_entry, git_tree_entry_free>;
            using GitBlob = Owned<git_blob, git_blob_free>;

            std::string gitProblem() {
                const git_error* error = git_error_last();
                return error && error->message ? error->message : "unknown error";
            }

            std::string lowered(std::string text) {
                std::ranges::transform(text, text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
                return text;
            }

            /// What a file is, by its name.
            enum class Document { None, Project, Board, Schematic };

            Document documentAt(const fs::path& path) {
                const std::string extension = lowered(path.extension().string());
                return extension == ".kicad_pro"   ? Document::Project
                       : extension == ".kicad_pcb" ? Document::Board
                       : extension == ".kicad_sch" ? Document::Schematic
                                                   : Document::None;
            }

            /// Looks for one project's.
            class Finder {
            public:
                explicit Finder(fs::path project) : _project(std::move(project)), _directory(_project.parent_path()) {}

                void lookInFiles(const fs::path& root, bool besideSources) {
                    std::error_code error;
                    const fs::path canonical = fs::canonical(root, error);
                    if (error) {
                        if (error != std::errc::no_such_file_or_directory) {
                            warn(root, "could not be looked in for autosaves: " + error.message());
                        }
                        return;
                    }
                    std::set<fs::path> visited;
                    lookInDirectory(root, {}, canonical, besideSources, visited);
                }

                void lookInHistory(const fs::path& directory, bool besideSources);

                /// Those found; with `newestInUse`, only the newest of each
                /// source's, and only of the sources the project uses.
                ReadResult<std::vector<Autosave>> take(bool newestInUse) {
                    if (newestInUse) {
                        _found = newest();
                        for (const Autosave& each : _found) {
                            if (documentAt(each.source) == Document::Schematic) {
                                _unsettled.insert(each.source);
                            }
                        }
                    }
                    settleUse(newestInUse ? "its unsaved version may be of a file the project does not use" : "its autosave may be another project's");
                    std::ranges::stable_sort(_found, {}, [](const Autosave& each) { return std::tie(each.source, each.modified); });
                    return {std::move(_found), std::move(_warnings)};
                }

            private:
                /// What is known of the file a copy was made from.
                struct Source {
                    bool found = false;
                    fs::file_time_type modified{};
                    std::uintmax_t size = 0;
                };

                void warn(const fs::path& file, const std::string& problem) {
                    _warnings.push_back(Error{ErrorCode::IoError, detail::quoted(file) + ": " + problem});
                }

                void lookInDirectory(const fs::path& directory, const fs::path& relative, const fs::path& root, bool besideSources, std::set<fs::path>& visited) {
                    std::error_code error;
                    const fs::path canonical = fs::canonical(directory, error);
                    if (error) {
                        warn(directory, "could not be looked in for autosaves: " + error.message());
                        return;
                    }
                    // Not out of the project by a link, nor round in a circle.
                    const fs::path within = canonical.lexically_relative(root);
                    if (within.empty() || *within.begin() == ".." || !visited.insert(canonical).second) {
                        return;
                    }
                    std::vector<fs::path> directories;
                    fs::directory_iterator entry(directory, error);
                    for (const fs::directory_iterator end; !error && entry != end; entry.increment(error)) {
                        const fs::path& path = entry->path();
                        const std::string name = detail::toUtf8(path.filename());
                        std::error_code failed;
                        if (entry->is_directory(failed)) {
                            const bool skipped = besideSources && (name == ".history" || name == ".git" || name.ends_with("-backups"));
                            if (!skipped) {
                                directories.push_back(path);
                            }
                            continue;
                        }
                        if (besideSources && !name.starts_with(prefix)) {
                            continue;
                        }
                        const fs::path source = relative / (besideSources ? detail::fromUtf8(std::string_view(name).substr(prefix.size())) : path.filename());
                        if (const Document kind = documentAt(source); kind == Document::Board || kind == Document::Schematic) {
                            considerFile(path, source, besideSources);
                        }
                    }
                    if (error) {
                        warn(directory, "could not be looked in for autosaves: " + error.message());
                    }
                    // Real directories first, so that what can be reached by a
                    // link too is known by its own path.
                    std::ranges::sort(directories);
                    std::ranges::stable_partition(directories, [](const fs::path& path) {
                        std::error_code failed;
                        return !fs::is_symlink(path, failed);
                    });
                    for (const fs::path& each : directories) {
                        lookInDirectory(each, relative / each.filename(), root, besideSources, visited);
                    }
                }

                /// Whether the file at `source` can be this project's: its own
                /// board and settings, or any schematic.
                [[nodiscard]] bool canOwn(const fs::path& source) const {
                    switch (documentAt(source)) {
                        case Document::Project:
                            return detail::sameFile(source, _project);
                        case Document::Board:
                            return detail::sameFile(source, fs::path(_project).replace_extension(".kicad_pcb"));
                        case Document::Schematic:
                            return true;
                        case Document::None:
                            break;
                    }
                    return false;
                }

                /// How `source` is now, or none, with a warning, if that cannot be told.
                std::optional<Source> look(const fs::path& source, const fs::path& autosave) {
                    std::error_code error;
                    const auto status = fs::status(source, error);
                    if (status.type() == fs::file_type::not_found) {
                        return Source{};
                    }
                    Source out{true, {}, 0};
                    if (!error) {
                        out.modified = fs::last_write_time(source, error);
                    }
                    if (!error) {
                        out.size = fs::file_size(source, error);
                    }
                    if (error) {
                        warn(source, "could not be compared with its autosave " + detail::quoted(autosave) + ": " + error.message());
                        return std::nullopt;
                    }
                    return out;
                }

                /// Whether `contents` are those of `source`, or none, with a
                /// warning, if that cannot be told.
                std::optional<bool> holds(const fs::path& source, const Source& seen, std::string_view contents, const fs::path& autosave) {
                    if (seen.size != contents.size()) {
                        return false;
                    }
                    const auto text = detail::readFile(source);
                    if (!text) {
                        warn(source, "could not be compared with its autosave " + detail::quoted(autosave) + ": " + text.error().message);
                        return std::nullopt;
                    }
                    return *text == contents;
                }

                void considerFile(const fs::path& path, const fs::path& relative, bool besideSources) {
                    const fs::path source = _directory / relative;
                    if (!canOwn(source)) {
                        return;
                    }
                    std::error_code error;
                    if (fs::symlink_status(path, error).type() != fs::file_type::regular) {
                        warn(path, "is named as an autosave, but is not a regular file");
                        return;
                    }
                    const auto before = detail::FileStamp::of(path);
                    const auto seen = look(source, path);
                    if (!seen || (seen->found && before.modified <= seen->modified)) {
                        return;
                    }
                    const auto text = detail::readFile(path);
                    if (!text) {
                        _warnings.push_back(text.error());
                        return;
                    }
                    // KiCad 10 writes them in place, so one can be met half written.
                    const auto last = text->find_last_not_of(" \t\r\n");
                    if (last == std::string::npos || (*text)[last] != ')' || detail::FileStamp::of(path) != before) {
                        warn(path, "the autosave is not complete: it may be being written");
                        return;
                    }
                    if (seen->found && holds(source, *seen, *text, path).value_or(true)) {
                        return;
                    }
                    add({Autosave::Storage::File, path, {}, source, seen->found, before.modified, nullptr}, besideSources);
                }

                void considerBlob(const fs::path& directory, const git_commit* head, const std::string& inTree, const git_tree_entry* entry, bool besideSources);

                void add(Autosave autosave, bool besideSources) {
                    // Those in the settings are kept by project.
                    if (besideSources && documentAt(autosave.source) == Document::Schematic && besideOther(autosave.source.parent_path())) {
                        _unsettled.insert(autosave.source);
                    }
                    _found.push_back(std::move(autosave));
                }

                /// Whether `directory` has a project other than this one in it.
                bool besideOther(const fs::path& directory) {
                    const auto [known, added] = _besideOther.try_emplace(directory, false);
                    if (added) {
                        std::error_code error;
                        for (fs::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
                            if (documentAt(entry->path()) == Document::Project && !detail::sameFile(entry->path(), _project)) {
                                known->second = true;
                            }
                        }
                    }
                    return known->second;
                }

                /// The newest of each source's, however the source is spelled.
                [[nodiscard]] std::vector<Autosave> newest() const {
                    std::vector<Autosave> out;
                    for (const Autosave& each : _found) {
                        const auto other = std::ranges::find_if(out, [&](const Autosave& kept) { return detail::sameFile(kept.source, each.source); });
                        if (other == out.end()) {
                            out.push_back(each);
                        } else if (each.modified >= other->modified) {
                            *other = each;
                        }
                    }
                    return out;
                }

                /// Drops those of the `_unsettled` schematics that are not in
                /// the project's hierarchy, as it is with the newest of
                /// everything.  If that cannot be told, they are kept, with
                /// `doubt` as a warning.
                void settleUse(const std::string& doubt);

                fs::path _project;
                fs::path _directory;
                std::vector<Autosave> _found;
                std::vector<Error> _warnings;
                std::set<fs::path> _unsettled;  ///< Schematics that count only if the project uses them.
                std::map<fs::path, bool> _besideOther;
            };

            void Finder::lookInHistory(const fs::path& directory, bool besideSources) {
                const fs::path repositoryPath = directory / ".git";
                std::error_code error;
                const auto status = fs::status(repositoryPath, error);
                if (status.type() == fs::file_type::not_found) {
                    return;
                }
                const auto failed = [&](const std::string& problem) { warn(directory, "could not be looked in for unsaved work: " + problem); };
                if (error || status.type() != fs::file_type::directory) {
                    failed(error ? error.message() : "its .git is not a directory");
                    return;
                }
                static std::once_flag once;
                std::call_once(once, [] { git_libgit2_init(); });
                // That one, not one that a directory above is in.
                GitRepository repository;
                if (git_repository_open_ext(&repository.pointer, detail::toUtf8(repositoryPath).c_str(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr) != 0) {
                    failed(gitProblem());
                    return;
                }
                if (git_repository_head_unborn(repository.pointer) == 1) {
                    return;  // Nothing has been put in it.
                }
                git_oid id;
                GitCommit head;
                GitTree tree;
                if (git_reference_name_to_id(&id, repository.pointer, "HEAD") != 0 || git_commit_lookup(&head.pointer, repository.pointer, &id) != 0 ||
                    git_commit_tree(&tree.pointer, head.pointer) != 0) {
                    failed(gitProblem());
                    return;
                }
                struct Visit {
                    Finder& finder;
                    const fs::path& directory;
                    const git_commit* head;
                    bool besideSources;
                } visit{*this, directory, head.pointer, besideSources};
                const auto each = [](const char* root, const git_tree_entry* entry, void* payload) {
                    const Visit& to = *static_cast<const Visit*>(payload);
                    to.finder.considerBlob(to.directory, to.head, std::string(root) + git_tree_entry_name(entry), entry, to.besideSources);
                    return 0;
                };
                if (git_tree_walk(tree.pointer, GIT_TREEWALK_PRE, each, &visit) != 0) {
                    failed(gitProblem());
                }
            }

            void Finder::considerBlob(const fs::path& directory, const git_commit* head, const std::string& inTree, const git_tree_entry* entry,
                                      bool besideSources) {
                const fs::path relative = detail::fromUtf8(inTree);
                const git_filemode_t mode = git_tree_entry_filemode(entry);
                if (documentAt(relative) == Document::None || (mode != GIT_FILEMODE_BLOB && mode != GIT_FILEMODE_BLOB_EXECUTABLE)) {
                    return;
                }
                if (relative.is_absolute() || std::ranges::any_of(relative, [](const fs::path& part) { return part == ".."; })) {
                    return;
                }
                const fs::path source = _directory / relative;
                if (!canOwn(source)) {
                    return;
                }
                const auto failed = [&] { warn(directory, "its copy of " + detail::quoted(relative) + " could not be read: " + gitProblem()); };
                GitBlob blob;
                if (git_blob_lookup(&blob.pointer, git_commit_owner(head), git_tree_entry_id(entry)) != 0) {
                    failed();
                    return;
                }
                const std::string_view contents(static_cast<const char*>(git_blob_rawcontent(blob.pointer)), static_cast<std::size_t>(git_blob_rawsize(blob.pointer)));
                const auto seen = look(source, directory);
                if (!seen || (seen->found && holds(source, *seen, contents, directory).value_or(true))) {
                    return;
                }
                // The first of the commits up to the head that all have these
                // contents: a file that is not being edited stays in each
                // commit made for another.
                git_time_t made = git_commit_time(head);
                GitCommit current;
                if (git_commit_dup(&current.pointer, const_cast<git_commit*>(head)) != 0) {
                    failed();
                    return;
                }
                while (git_commit_parentcount(current.pointer) > 0) {
                    GitCommit parent;
                    GitTree tree;
                    GitEntry before;
                    // History is trimmed, so a parent need not be there.
                    if (git_commit_parent(&parent.pointer, current.pointer, 0) != 0 || git_commit_tree(&tree.pointer, parent.pointer) != 0 ||
                        git_tree_entry_bypath(&before.pointer, tree.pointer, inTree.c_str()) != 0 ||
                        !git_oid_equal(git_tree_entry_id(before.pointer), git_tree_entry_id(entry))) {
                        break;
                    }
                    made = git_commit_time(parent.pointer);
                    std::swap(current.pointer, parent.pointer);
                }
                const std::chrono::sys_seconds time{std::chrono::seconds(made)};
                // Commits' times are in whole seconds, so one of the second the
                // source was written in may be from after it.
                if (seen->found && time < std::chrono::floor<std::chrono::seconds>(fs::file_time_type::clock::to_sys(seen->modified))) {
                    return;
                }
                char commit[GIT_OID_MAX_HEXSIZE + 1] = {};
                git_oid_tostr(commit, sizeof commit, git_commit_id(head));
                add({Autosave::Storage::History, directory, commit, source, seen->found,
                     std::chrono::time_point_cast<fs::file_time_type::duration>(fs::file_time_type::clock::from_sys(time)),
                     std::make_shared<const std::string>(contents)},
                    besideSources);
            }

            void Finder::settleUse(const std::string& doubt) {
                if (_unsettled.empty()) {
                    return;
                }
                ProjectContextOptions options;
                options.board = options.libraries = false;
                options.read.validation = Validation::Lenient;
                for (const Autosave& each : newest()) {
                    options.substitutes[each.source] = each.substitute();
                }
                const auto context = ProjectContext::open(_project, options);
                // Why sheets could not be read: what is below those is not known.
                std::set<std::string> problems;
                if (context) {
                    for (std::size_t i = 0; i < context->schematics.size(); ++i) {
                        context->schematics[i].schematic->forEachSheet(
                            context->schematicEnvironment(i), [](const Schematic&, const SchematicSheet&) {},
                            [&](const std::string&, const Error& error) { problems.insert(error.message); });
                    }
                    for (const auto& file : context->files()) {
                        std::erase_if(_unsettled, [&](const fs::path& source) { return detail::sameFile(source, file.path); });
                        // Nothing is below a sheet that is not there.
                        if (file.kind == ProjectContext::File::Kind::Schematic && !file.found && !file.substitute) {
                            if (const auto missing = context->environment.schematicCache->get(file.path); !missing) {
                                problems.erase(missing.error().message);
                            }
                        }
                    }
                } else {
                    problems.insert(context.error().message);
                }
                if (_unsettled.empty()) {
                    return;
                }
                if (problems.empty()) {
                    std::erase_if(_found, [&](const Autosave& each) { return _unsettled.contains(each.source); });
                    return;
                }
                // Too many rather than too few.
                for (const fs::path& source : _unsettled) {
                    warn(source, doubt + ", as not all of the project's sheets could be read: " + *problems.begin());
                }
            }

            Result<ReadResult<std::vector<Autosave>>> find(const fs::path& projectPath, const FindOptions& options, bool newestInUse) {
                if (projectPath.extension() != ".kicad_pro") {
                    return std::unexpected(Error{ErrorCode::InvalidFileName, detail::quoted(projectPath) + ": file name must end in \".kicad_pro\""});
                }
                std::error_code error;
                fs::path project = fs::absolute(projectPath, error).lexically_normal();
                if (error) {
                    return std::unexpected(Error{ErrorCode::IoError, detail::quoted(projectPath) + ": " + error.message()});
                }
                const fs::path directory = project.parent_path();
                if (auto problem = detail::checkDirectory(directory)) {
                    return std::unexpected(std::move(*problem));
                }
                Finder finder(project);
                finder.lookInFiles(directory, true);
                finder.lookInHistory(directory / ".history", true);
                if (const auto settings = options.settingsDirectory ? options.settingsDirectory : libraryPaths::userSettingsDirectory()) {
                    std::set<std::string> keys{detail::autosaveKey(project)};
                    if (const fs::path canonical = fs::weakly_canonical(project, error); !error) {
                        keys.insert(detail::autosaveKey(canonical));
                    }
                    for (const std::string& key : keys) {
                        finder.lookInFiles(*settings / "autosave" / detail::fromUtf8(key), false);
                        finder.lookInHistory(*settings / "local_history" / detail::fromUtf8(key), false);
                    }
                }
                return finder.take(newestInUse);
            }

        }  // namespace

        Result<ReadResult<std::vector<Autosave>>> findUnsaved(const fs::path& projectPath, const FindOptions& options) {
            return find(projectPath, options, false);
        }

        Result<ReadResult<std::vector<Autosave>>> findNewestUnsaved(const fs::path& projectPath, const FindOptions& options) {
            return find(projectPath, options, true);
        }

    }  // namespace autosave

}  // namespace qicad
