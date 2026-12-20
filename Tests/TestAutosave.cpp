/// @file
/// Finding what KiCad holds of a project that has not been saved.  The files are
/// made as `docs/Autosave Files.md` describes them, not by KiCad.
#include <git2.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Detail/Autosave.hpp"
#include "Detail/FileTime.hpp"
#include "QiCad/Autosave.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Schematic.hpp"
#include "TestFramework.hpp"

using qicad::autosave::Autosave;
using Storage = Autosave::Storage;

namespace {

    namespace fs = std::filesystem;
    using namespace std::chrono_literals;

    const fs::path data = QICAD_TEST_DATA_DIR;
    /// When the projects here were saved.
    const std::chrono::sys_seconds saved{1'790'000'000s};

    std::string textOf(const fs::path& path) {
        std::ostringstream out;
        out << std::ifstream(path, std::ios::binary).rdbuf();
        return out.str();
    }

    std::string edited(std::string text) { return text.insert(text.rfind(')'), "\n(text \"unsaved\" (at 1 1 0) (uuid \"e0000000-0000-4000-8000-0000000000ff\"))\n"); }

    class Directory {
    public:
        Directory() {
            clear();
            fs::create_directories(project);
        }
        Directory(const Directory&) = delete;
        Directory& operator=(const Directory&) = delete;
        ~Directory() { clear(); }

        /// Writes `text` to `to`, `after` the projects were saved.
        static void write(const fs::path& to, const std::string& text, std::chrono::milliseconds after = 0ms) {
            fs::create_directories(to.parent_path());
            std::ofstream(to, std::ios::binary) << text;
            fs::last_write_time(to, qicad::detail::fileTime(saved + after));
        }

        /// `pair`: two top-level sheets, one with a sheet below it, and a board.
        void pair(const fs::path& to) const {
            const fs::path from = data / "Annotation/TopLevel";
            for (const char* name : {"pair.kicad_pro", "power.kicad_sch", "logic/logic.kicad_sch", "logic/timing.kicad_sch"}) {
                write(to / name, textOf(from / name));
            }
            write(to / "pair.kicad_pcb", textOf(data / "mask_rules.kicad_pcb"));
        }

        fs::path path = fs::weakly_canonical(fs::temp_directory_path()) / "qicad_autosave_test";
        fs::path project = path / "project";
        fs::path settings = path / "settings/10.0";

    private:
        void clear() const {
            std::error_code ignored;
            for (fs::recursive_directory_iterator entry(path, ignored), end; !ignored && entry != end; entry.increment(ignored)) {
                if (entry->is_directory(ignored) && !entry->is_symlink(ignored)) {
                    fs::permissions(entry->path(), fs::perms::owner_all, ignored);
                }
            }
            fs::remove_all(path, ignored);
        }
    };

    qicad::ReadResult<std::vector<Autosave>> looked(const Directory& directory, const fs::path& project) {
        auto found = qicad::autosave::findUnsaved(project, {directory.settings});
        REQUIRE_OK(found);
        return std::move(*found);
    }

    /// As looked(), there being nothing it could not read.
    std::vector<Autosave> found(const Directory& directory, const fs::path& project) {
        auto out = looked(directory, project);
        for (const auto& warning : out.diagnostics) {
            test::fail(__FILE__, __LINE__, warning.message);
        }
        return std::move(out.value);
    }

    /// What findNewestUnsaved() finds, there being nothing it could not read.
    std::vector<Autosave> newest(const Directory& directory, const fs::path& project) {
        auto out = qicad::autosave::findNewestUnsaved(project, {directory.settings});
        REQUIRE_OK(out);
        for (const auto& warning : out->diagnostics) {
            test::fail(__FILE__, __LINE__, warning.message);
        }
        return std::move(out->value);
    }

    std::vector<fs::path> sourcesOf(const std::vector<Autosave>& autosaves) {
        std::vector<fs::path> out;
        for (const auto& each : autosaves) {
            out.push_back(each.source);
        }
        return out;
    }

    using Paths = std::vector<fs::path>;

    /// A repository of a project's history.
    class History {
    public:
        explicit History(const fs::path& directory) {
            git_libgit2_init();
            fs::create_directories(directory);
            REQUIRE(git_repository_init(&_repository, directory.string().c_str(), 0) == 0);
        }
        History(const History&) = delete;
        History& operator=(const History&) = delete;
        ~History() { git_repository_free(_repository); }

        /// Commits `files` alone, `after` the projects were saved.  Nothing
        /// is left in the working tree.
        std::string commit(const std::map<std::string, std::string>& files, std::chrono::seconds after) {
            git_index* index = nullptr;
            REQUIRE(git_repository_index(&index, _repository) == 0);
            git_index_clear(index);
            for (const auto& [name, text] : files) {
                git_index_entry entry{};
                entry.mode = GIT_FILEMODE_BLOB;
                entry.path = name.c_str();
                REQUIRE(git_index_add_from_buffer(index, &entry, text.data(), text.size()) == 0);
            }
            git_oid treeId;
            git_tree* tree = nullptr;
            REQUIRE(git_index_write_tree(&treeId, index) == 0 && git_tree_lookup(&tree, _repository, &treeId) == 0);
            git_signature* by = nullptr;
            REQUIRE(git_signature_new(&by, "t", "t@example.com", (saved + after).time_since_epoch().count(), 0) == 0);
            git_oid id;
            git_commit* parent = nullptr;
            if (git_reference_name_to_id(&id, _repository, "HEAD") == 0) {
                REQUIRE(git_commit_lookup(&parent, _repository, &id) == 0);
            }
            const git_commit* parents[] = {parent};
            REQUIRE(git_commit_create(&id, _repository, "HEAD", by, by, nullptr, "Autosave", tree, parent ? 1 : 0, parents) == 0);
            git_commit_free(parent);
            git_signature_free(by);
            git_tree_free(tree);
            git_index_free(index);
            return git_oid_tostr_s(&id);
        }

        /// The file an object with `text` is in.
        [[nodiscard]] fs::path objectOf(const std::string& text) const {
            git_oid id;
            REQUIRE(git_odb_hash(&id, text.data(), text.size(), GIT_OBJECT_BLOB) == 0);
            const std::string name = git_oid_tostr_s(&id);
            return fs::path(git_repository_path(_repository)) / "objects" / name.substr(0, 2) / name.substr(2);
        }

    private:
        git_repository* _repository = nullptr;
    };

}  // namespace

TEST_CASE("autosave: directories in the settings are named by the project's path") {
    // The examples of `docs/Autosave Files.md`.
    CHECK_EQ(qicad::detail::autosaveKey("/work/Caf\u00e9 Test/Caf\u00e9 Test.kicad_pro"), "Caf\u00e9 Test-c969cf122e17");
    CHECK_EQ(qicad::detail::autosaveKey("/work/Cafe\u0301 Test/Cafe\u0301 Test.kicad_pro"), "Cafe\u0301 Test-dfbc7f9f7627");
    CHECK_EQ(qicad::detail::autosaveKey("/work/A.2/A.2.kicad_pro"), "A.2-4efeff176dfd");
}

TEST_CASE("autosave: a file beside its source counts if it is newer and differs") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    CHECK(found(directory, project).empty());

    const fs::path board = directory.project / "pair.kicad_pcb";
    const fs::path unsaved = directory.project / "_autosave-pair.kicad_pcb";
    const std::string text = textOf(board);
    directory.write(unsaved, text, 60s);
    CHECK(found(directory, project).empty());  // The same.
    directory.write(unsaved, edited(text), -60s);
    CHECK(found(directory, project).empty());  // Older.
    directory.write(unsaved, edited(text), 0s);
    CHECK(found(directory, project).empty());  // As old.
    directory.write(unsaved, edited(text), 1ms);
    CHECK_EQ(found(directory, project).size(), std::size_t{1});
    directory.write(unsaved, text + "\n", 60s);
    CHECK_EQ(found(directory, project).size(), std::size_t{1});  // If only in its white space.

    directory.write(unsaved, edited(text), 60s);
    auto autosaves = found(directory, project);
    REQUIRE(autosaves.size() == 1);
    CHECK(autosaves[0].storage == Storage::File);
    CHECK_EQ(autosaves[0].path, unsaved);
    CHECK_EQ(autosaves[0].source, board);
    CHECK(autosaves[0].sourceExists);
    CHECK(autosaves[0].modified == fs::last_write_time(unsaved));
    CHECK(autosaves[0].commit.empty() && !autosaves[0].contents);

    fs::remove(board);
    directory.write(unsaved, text, -60s);
    autosaves = found(directory, project);
    REQUIRE(autosaves.size() == 1);
    CHECK(!autosaves[0].sourceExists);
}

TEST_CASE("autosave: sheets in subdirectories are told apart, whatever their names") {
    const Directory directory;
    const std::string name = "H\u00fcb board.v2 \u30ad\u30fc";
    directory.write(directory.project / (name + ".kicad_pro"), "{}");
    const std::string sheet = textOf(data / "Annotation/TopLevel/logic/timing.kicad_sch");
    Paths wanted;
    for (const char* in : {"a", "a/b", "c d"}) {
        directory.write(directory.project / in / ("_autosave-" + name + ".kicad_sch"), sheet);
        wanted.push_back(directory.project / in / (name + ".kicad_sch"));
    }
    directory.write(directory.project / "a/_autosave-x.kicad_sch.kicad-save-12-3", sheet);
    directory.write(directory.project / "a/_autosave-x.kicad_dru", "(version 1)");
    directory.write(directory.project / "p-backups/_autosave-x.kicad_sch", sheet);
    directory.write(directory.project / ".history/_autosave-x.kicad_sch", sheet);
    directory.write(directory.project / "_autosave-other.kicad_pcb", "(kicad_pcb)");  // Not this project's board.
    std::ranges::sort(wanted);
    CHECK(sourcesOf(found(directory, directory.project / (name + ".kicad_pro"))) == wanted);
}

TEST_CASE("autosave: the settings directory's are found by either path of the project") {
    const Directory directory;
    directory.pair(directory.project);
    fs::create_directory_symlink(directory.project, directory.path / "link");
    const fs::path real = directory.project / "pair.kicad_pro";
    const fs::path linked = directory.path / "link/pair.kicad_pro";
    const std::string sheet = textOf(directory.project / "logic/timing.kicad_sch");
    const auto under = [&](const fs::path& project) { return directory.settings / "autosave" / qicad::detail::autosaveKey(test::rooted(project)); };

    directory.write(under(real) / "logic/timing.kicad_sch", edited(sheet), 60s);
    CHECK(sourcesOf(found(directory, real)) == Paths{directory.project / "logic/timing.kicad_sch"});
    CHECK(sourcesOf(found(directory, linked)) == Paths{directory.path / "link/logic/timing.kicad_sch"});
    fs::rename(under(real), under(linked));
    CHECK(found(directory, real).empty());
    CHECK(sourcesOf(found(directory, linked)) == Paths{directory.path / "link/logic/timing.kicad_sch"});

    // Of two for one source, the newest is last.
    directory.write(directory.project / "logic/_autosave-timing.kicad_sch", edited(edited(sheet)), 30s);
    const auto both = found(directory, linked);
    REQUIRE(both.size() == 2);
    CHECK_EQ(both[0].path, directory.path / "link/logic/_autosave-timing.kicad_sch");
    CHECK_EQ(both[1].path, under(linked) / "logic/timing.kicad_sch");
}

TEST_CASE("autosave: work held only in history is found with its contents") {
    for (const bool inSettings : {false, true}) {
        const Directory directory;
        directory.pair(directory.project);
        const fs::path project = directory.project / "pair.kicad_pro";
        const fs::path root = inSettings ? directory.settings / "local_history" / qicad::detail::autosaveKey(project) : directory.project / ".history";
        History history(root);
        CHECK(found(directory, project).empty());  // Nothing has been put in it.

        const std::string board = textOf(directory.project / "pair.kicad_pcb");
        const std::string timing = textOf(directory.project / "logic/timing.kicad_sch");
        const std::string settings = textOf(project);
        std::map<std::string, std::string> files = {{"pair.kicad_pcb", board}, {"logic/timing.kicad_sch", timing}, {"pair.kicad_pro", settings}};
        history.commit(files, 60s);
        CHECK(found(directory, project).empty());

        files["logic/timing.kicad_sch"] = edited(timing);
        history.commit(files, 120s);
        files["logic/new.kicad_sch"] = timing;
        files["pair.kicad_dru"] = "(version 1)";  // Only ever copied from the disk.
        files["other.kicad_pcb"] = board;
        const std::string head = history.commit(files, 180s);
        const auto autosaves = found(directory, project);
        REQUIRE(sourcesOf(autosaves) == (Paths{directory.project / "logic/new.kicad_sch", directory.project / "logic/timing.kicad_sch"}));
        CHECK(!autosaves[0].sourceExists && autosaves[1].sourceExists);
        for (const auto& each : autosaves) {
            CHECK(each.storage == Storage::History);
            CHECK_EQ(each.path, root);
            CHECK_EQ(each.commit, head);
        }
        REQUIRE(autosaves[1].contents != nullptr);
        CHECK(*autosaves[1].contents == edited(timing));
        // Made when its contents were first put there, not with the latest.
        CHECK(autosaves[1].modified == qicad::detail::fileTime(saved + 120s));

        // So a file written since is the newer, though a later commit has the old one.
        directory.write(directory.project / "logic/timing.kicad_sch", timing + "\n", 150s);
        CHECK(sourcesOf(found(directory, project)) == Paths{directory.project / "logic/new.kicad_sch"});
        // One written in the second of the commit may be the older.
        directory.write(directory.project / "logic/timing.kicad_sch", timing + "\n", 120500ms);
        CHECK_EQ(found(directory, project).size(), std::size_t{2});
    }
}

TEST_CASE("autosave: what cannot be read is a warning, not nothing") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    const std::string board = textOf(directory.project / "pair.kicad_pcb");
    const auto warns = [&](const fs::path& of) {
        const auto result = looked(directory, project);
        CHECK(result.value.empty());
        REQUIRE(result.diagnostics.size() == 1);
        CHECK(result.diagnostics[0].message.find(of.string()) != std::string::npos);
    };
    // Half written.
    const fs::path unsaved = directory.project / "_autosave-pair.kicad_pcb";
    for (const std::string& text : {std::string(), board.substr(0, board.size() / 2)}) {
        directory.write(unsaved, text, 60s);
        warns(unsaved);
    }
    fs::remove(unsaved);
    fs::create_symlink(directory.project / "power.kicad_sch", unsaved);
    warns(unsaved);
    fs::remove(unsaved);

    const fs::path history = directory.project / ".history";
    {
        History damaged(history);
        damaged.commit({{"pair.kicad_pcb", edited(board)}}, 60s);
        fs::remove(damaged.objectOf(edited(board)));
    }
    warns(history);
    fs::remove_all(history);
    directory.write(history / ".git", "gitdir: elsewhere");
    warns(history);
    fs::remove_all(history);

#if !defined(_WIN32)  // whose permissions do not stop a directory being read
    if (geteuid() != 0) {
        const fs::path closed = directory.project / "closed";
        fs::create_directory(closed);
        fs::permissions(closed, fs::perms::none);
        warns(closed);
        fs::permissions(closed, fs::perms::owner_all);
        const fs::path stored = directory.settings / "autosave";
        fs::create_directories(stored);
        fs::permissions(stored, fs::perms::none);
        warns(stored);
        fs::permissions(stored, fs::perms::owner_all);
    }
#endif
    CHECK(found(directory, project).empty());
}

TEST_CASE("autosave: a project's own repository is not taken for its history") {
    const Directory directory;
    directory.pair(directory.project);
    History own(directory.project);
    own.commit({{"pair.kicad_pcb", edited(textOf(directory.project / "pair.kicad_pcb"))}}, 60s);
    fs::create_directories(directory.project / ".history");
    CHECK(found(directory, directory.project / "pair.kicad_pro").empty());
}

TEST_CASE("autosave: links are followed neither in circles nor out of the project") {
    const Directory directory;
    directory.pair(directory.project);
    const std::string sheet = textOf(directory.project / "logic/timing.kicad_sch");
    directory.write(directory.project / "logic/_autosave-timing.kicad_sch", edited(sheet), 60s);
    directory.write(directory.path / "outside/_autosave-far.kicad_sch", sheet, 60s);
    fs::create_directory_symlink(directory.project, directory.project / "logic/up");
    fs::create_directory_symlink(directory.project / "logic", directory.project / "a");
    fs::create_directory_symlink(directory.path / "outside", directory.project / "out");
    CHECK(sourcesOf(found(directory, directory.project / "pair.kicad_pro")) == Paths{directory.project / "logic/timing.kicad_sch"});
}

TEST_CASE("autosave: another project's are left out") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    const std::string sheet = textOf(directory.project / "logic/timing.kicad_sch");
    // One whose sheet this one uses, and one with nothing to do with it.
    directory.write(directory.project / "logic/timing.kicad_pro", "{}");
    directory.write(directory.project / "logic/_autosave-timing.kicad_sch", edited(sheet), 60s);
    directory.write(directory.project / "nested/nested.kicad_pro", "{}");
    directory.write(directory.project / "nested/_autosave-nested.kicad_sch", sheet, 60s);
    directory.write(directory.project / "nested/_autosave-nested.kicad_pcb", "(kicad_pcb)", 60s);
    CHECK(sourcesOf(found(directory, project)) == Paths{directory.project / "logic/timing.kicad_sch"});
    CHECK(sourcesOf(found(directory, directory.project / "nested/nested.kicad_pro")) ==
          (Paths{directory.project / "nested/nested.kicad_pcb", directory.project / "nested/nested.kicad_sch"}));

    // If that cannot be told, it is not left out.
    directory.write(directory.project / "power.kicad_sch", "(nonsense");
    const auto unsure = looked(directory, project);
    CHECK_EQ(unsure.value.size(), std::size_t{2});
    CHECK(!unsure.diagnostics.empty());
}

TEST_CASE("autosave: files that only the history remembers are not the newest in use") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    const std::string empty = "(kicad_sch (version 20250114) (generator \"eeschema\") (uuid \"e0000000-0000-4000-8000-000000000001\") (paper \"A4\"))";
    // The project's namesake, which is not among the sheets it lists, and a
    // sheet since renamed.
    std::map<std::string, std::string> files = {{"pair.kicad_sch", empty}, {"logic/old.kicad_sch", empty}};
    History history(directory.project / ".history");
    history.commit(files, 60s);
    CHECK_EQ(found(directory, project).size(), std::size_t{2});
    CHECK(newest(directory, project).empty());

    files["logic/timing.kicad_sch"] = edited(textOf(directory.project / "logic/timing.kicad_sch"));
    files["pair.kicad_pcb"] = edited(textOf(directory.project / "pair.kicad_pcb"));
    history.commit(files, 120s);
    CHECK(sourcesOf(newest(directory, project)) == (Paths{directory.project / "logic/timing.kicad_sch", directory.project / "pair.kicad_pcb"}));

    // Nothing can be below a sheet that is not there.
    fs::remove(directory.project / "logic/logic.kicad_sch");
    CHECK(sourcesOf(newest(directory, project)) == Paths{directory.project / "pair.kicad_pcb"});
    directory.write(directory.project / "power.kicad_sch",
                    edited(empty).replace(edited(empty).rfind(')'), 1,
                                          "(sheet (at 10 10) (size 10 10) (uuid \"e0000000-0000-4000-8000-000000000002\") "
                                          "(property \"Sheetname\" \"Gone\" (at 0 0 0)) "
                                          "(property \"Sheetfile\" \"gone.kicad_sch\" (at 0 0 0))))"));
    CHECK(sourcesOf(newest(directory, project)) == Paths{directory.project / "pair.kicad_pcb"});
}

TEST_CASE("autosave: the sheets in use are those of the unsaved work") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    const fs::path logic = directory.project / "logic";
    const std::string timing = textOf(logic / "timing.kicad_sch");
    // timing.kicad_sch is replaced by new.kicad_sch, which was never saved.
    std::string parent = textOf(logic / "logic.kicad_sch");
    parent.replace(parent.find("timing.kicad_sch"), 16, "new.kicad_sch");
    directory.write(logic / "_autosave-logic.kicad_sch", parent, 60s);
    directory.write(logic / "_autosave-new.kicad_sch", timing, 60s);
    directory.write(logic / "_autosave-timing.kicad_sch", edited(timing), 60s);
    CHECK_EQ(found(directory, project).size(), std::size_t{3});
    CHECK(sourcesOf(newest(directory, project)) == (Paths{logic / "logic.kicad_sch", logic / "new.kicad_sch"}));

    // An older version of the parent does not bring its sheet back.
    directory.write(directory.settings / "autosave" / qicad::detail::autosaveKey(project) / "logic/logic.kicad_sch", edited(textOf(logic / "logic.kicad_sch")),
                    30s);
    CHECK(sourcesOf(newest(directory, project)) == (Paths{logic / "logic.kicad_sch", logic / "new.kicad_sch"}));

    // Nor does the project as saved, if the unsaved one lists other sheets.
    std::string settings = textOf(project);
    settings.replace(settings.find("logic/logic.kicad_sch"), 21, "logic/timing.kicad_sch");
    History(directory.project / ".history").commit({{"pair.kicad_pro", settings}}, 60s);
    CHECK(sourcesOf(newest(directory, project)) == (Paths{logic / "timing.kicad_sch", project}));
}

TEST_CASE("autosave: the newest of a file's versions is one, wherever it is") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    const std::string timing = textOf(directory.project / "logic/timing.kicad_sch");
    const std::string second = edited(edited(timing));
    directory.write(directory.project / "logic/_autosave-timing.kicad_sch", edited(timing), 60s);
    const bool ignoresCase = fs::exists(directory.project / "LOGIC");
    // On a disk that ignores case, history can spell it as it once was.
    History(directory.project / ".history").commit({{ignoresCase ? "Logic/Timing.kicad_sch" : "logic/timing.kicad_sch", second}}, 120s);
    CHECK_EQ(found(directory, project).size(), std::size_t{2});
    auto only = newest(directory, project);
    REQUIRE(only.size() == 1);
    CHECK(only[0].storage == Storage::History);
    CHECK(only[0].contents && *only[0].contents == second);

    directory.write(directory.project / "logic/_autosave-timing.kicad_sch", edited(timing), 180s);
    only = newest(directory, project);
    REQUIRE(only.size() == 1);
    CHECK(only[0].storage == Storage::File);
}

TEST_CASE("autosave: what may be in use is kept, with a warning") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    const std::string sheet = textOf(directory.project / "logic/timing.kicad_sch");
    directory.write(directory.project / "_autosave-stray.kicad_sch", sheet, 60s);
    directory.write(directory.project / "_autosave-pair.kicad_pcb", edited(textOf(directory.project / "pair.kicad_pcb")), 60s);
    CHECK(sourcesOf(newest(directory, project)) == Paths{directory.project / "pair.kicad_pcb"});

    // A sheet below the top level, then one at it.
    for (const char* broken : {"logic/timing.kicad_sch", "power.kicad_sch"}) {
        directory.write(directory.project / broken, "(nonsense");
        const auto unsure = qicad::autosave::findNewestUnsaved(project, {directory.settings});
        REQUIRE_OK(unsure);
        CHECK(sourcesOf(unsure->value) == (Paths{directory.project / "pair.kicad_pcb", directory.project / "stray.kicad_sch"}));
        REQUIRE(unsure->diagnostics.size() == 1);
        CHECK(unsure->diagnostics[0].message.find("stray.kicad_sch") != std::string::npos);
    }
}

TEST_CASE("autosave: a project is opened with what was found, and nothing is written") {
    const Directory directory;
    directory.pair(directory.project);
    const fs::path project = directory.project / "pair.kicad_pro";
    std::string board = textOf(directory.project / "pair.kicad_pcb");
    board.replace(board.find("(size 1 2)"), 10, "(size 3 2)");
    std::string timing = textOf(directory.project / "logic/timing.kicad_sch");
    timing.replace(timing.find("\"10k\""), 5, "\"47k\"");
    directory.write(directory.project / "_autosave-pair.kicad_pcb", board, 60s);
    History(directory.project / ".history").commit({{"logic/timing.kicad_sch", timing}}, 60s);
    // (Windows brings the times a directory lists up to date late, so each file is asked.)
    const auto everything = [&] {
        std::vector<std::tuple<fs::path, std::string, fs::file_time_type>> out;
        for (const auto& entry : fs::recursive_directory_iterator(directory.path)) {
            out.emplace_back(entry.path(), entry.is_regular_file() ? textOf(entry.path()) : std::string(), fs::last_write_time(entry.path()));
        }
        std::ranges::sort(out);
        return out;
    };
    const auto before = everything();

    qicad::ProjectContextOptions options;
    for (const auto& each : newest(directory, project)) {
        options.substitutes[each.source] = each.substitute();
    }
    const auto opened = qicad::ProjectContext::open(project, options);
    REQUIRE_OK(opened);
    CHECK(*opened->board == *qicad::Board::parse(board));
    const auto sheet = opened->environment.schematicCache->get(directory.project / "logic/timing.kicad_sch", "pair");
    REQUIRE_OK(sheet);
    CHECK(**sheet == *qicad::Schematic::parse(timing));
    CHECK(everything() == before);
}

TEST_CASE("autosave: a project that cannot be looked for is an error") {
    const Directory directory;
    CHECK(!qicad::autosave::findUnsaved(directory.project / "a.kicad_pcb", {directory.settings}).has_value());
    CHECK(!qicad::autosave::findUnsaved(directory.path / "none/a.kicad_pro", {directory.settings}).has_value());
    CHECK(found(directory, directory.project / "a.kicad_pro").empty());
    CHECK(!qicad::autosave::findNewestUnsaved(directory.project / "a.kicad_pcb", {directory.settings}).has_value());
    CHECK(newest(directory, directory.project / "a.kicad_pro").empty());
}
