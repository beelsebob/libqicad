/// @file
/// Opening a project as one: finding its files, telling when they change, and
/// the calls that take its rules.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/LibraryPaths.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibraries.hpp"
#include "TestFramework.hpp"

using qicad::ProjectContext;
using qicad::ProjectContextOptions;
using File = ProjectContext::File;

namespace {

    namespace fs = std::filesystem;

    const fs::path data = QICAD_TEST_DATA_DIR;

    /// An environment variable set until the end of a test.
    class Variable {
    public:
        Variable(std::string name, const std::string& value) : _name(std::move(name)) {
            if (const char* before = std::getenv(_name.c_str())) {
                _before = before;
            }
            set(value.c_str());
        }
        Variable(const Variable&) = delete;
        Variable& operator=(const Variable&) = delete;
        ~Variable() {
            set(_before ? _before->c_str() : nullptr);
        }

    private:
        /// Gives it `value`, or with nullptr none.
        void set(const char* value) const {
#if defined(_WIN32)
            _putenv_s(_name.c_str(), value ? value : "");
#else
            if (value) {
                setenv(_name.c_str(), value, 1);
            } else {
                unsetenv(_name.c_str());
            }
#endif
        }

        std::string _name;
        std::optional<std::string> _before;
    };

    /// A directory for a test's project, removed after it, with KiCad's
    /// settings in it too, so that the machine's own are not read.
    class Directory {
    public:
        Directory() {
            fs::remove_all(path);
            fs::create_directories(path / "config/10.0");
        }
        Directory(const Directory&) = delete;
        Directory& operator=(const Directory&) = delete;
        ~Directory() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }

        void write(const fs::path& name, const std::string& text) const {
            fs::create_directories((path / name).parent_path());
            std::ofstream(path / name, std::ios::binary) << text;
        }
        void copy(const fs::path& from, const fs::path& name) const {
            fs::create_directories((path / name).parent_path());
            fs::copy_file(data / from, path / name);
        }

        /// Writes the board of `drc.kicad_pcb` to `name`, with two zones of
        /// different nets over its tracks.
        void copyWithZones(const fs::path& name) const {
            std::ifstream in(data / "drc.kicad_pcb");
            std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            const auto end = text.rfind(')');
            REQUIRE(end != std::string::npos);
            text.insert(end, "(zone (net \"GND\") (layer \"F.Cu\") (name \"under\") (polygon (pts (xy 0 60) (xy 40 60) (xy 40 130) (xy 0 130))))\n"
                             "(zone (net \"VCC\") (layer \"F.Cu\") (name \"over\") (priority 1) (polygon (pts (xy 20 60) (xy 50 60) (xy 50 90) (xy 20 90))))\n");
            std::ofstream(path / name) << text;
        }

        fs::path path = fs::weakly_canonical(fs::temp_directory_path()) / "qicad_project_context_test";

    private:
        Variable _config{"KICAD_CONFIG_HOME", (path / "config").string()};
    };

    std::string textOf(const fs::path& path) {
        std::ostringstream out;
        out << std::ifstream(path, std::ios::binary).rdbuf();
        return out.str();
    }

    /// `demo`: a board whose rules open its mask, with a schematic.
    void demo(const Directory& directory) {
        directory.copy("Annotation/demo.kicad_pro", "demo.kicad_pro");
        directory.copy("Annotation/demo.kicad_sch", "demo.kicad_sch");
        directory.copy("Annotation/channel.kicad_sch", "channel.kicad_sch");
        directory.copy("mask_rules.kicad_pcb", "demo.kicad_pcb");
        directory.copy("mask_rules.kicad_dru", "demo.kicad_dru");
    }

    /// `pair`: a project of two top-level sheets, one with a sheet below it.
    void pair(const Directory& directory) {
        directory.copy("Annotation/TopLevel/pair.kicad_pro", "pair.kicad_pro");
        directory.copy("Annotation/TopLevel/power.kicad_sch", "power.kicad_sch");
        directory.copy("Annotation/TopLevel/logic/logic.kicad_sch", "logic/logic.kicad_sch");
        directory.copy("Annotation/TopLevel/logic/timing.kicad_sch", "logic/timing.kicad_sch");
    }

    ProjectContext opened(const fs::path& path, const ProjectContextOptions& options = {}) {
        auto context = ProjectContext::open(path, options);
        REQUIRE_OK(context);
        return std::move(*context);
    }

    std::vector<File> sortedFiles(const ProjectContext& context) {
        auto out = context.files();
        std::ranges::sort(out, {}, &File::path);
        return out;
    }

    std::optional<File> fileAt(const ProjectContext& context, const fs::path& path) {
        const auto files = context.files();
        const auto found = std::ranges::find(files, path, &File::path);
        return found == files.end() ? std::nullopt : std::optional(*found);
    }

    void readEverySheet(const ProjectContext& context, std::size_t index) {
        context.schematics[index].schematic->forEachSheet(context.schematicEnvironment(index), [](const auto&, const auto&) {});
    }

    using Paths = std::vector<fs::path>;
    using Substitutes = std::map<fs::path, qicad::FileSubstitute>;

}  // namespace

// --- finding the files -----------------------------------------------------------------------

TEST_CASE("project context: a project, its board and its schematic open the same") {
    const Directory directory;
    demo(directory);
    const ProjectContext project = opened(directory.path / "demo.kicad_pro");
    REQUIRE(project.project && project.board && project.rules);
    REQUIRE(project.schematics.size() == 1);
    CHECK_EQ(project.schematics[0].name, "demo");
    CHECK(project.warnings.empty());
    for (const char* name : {"demo.kicad_pcb", "demo.kicad_sch"}) {
        const ProjectContext other = opened(directory.path / name);
        REQUIRE(other.project && other.board && other.rules && other.schematics.size() == 1);
        CHECK(sortedFiles(other) == sortedFiles(project));
        CHECK(*other.project == *project.project);
        CHECK(*other.board == *project.board);
        CHECK_EQ(other.schematics[0].path, project.schematics[0].path);
        CHECK_EQ(other.environment.projectPath, project.environment.projectPath);
        CHECK_EQ(other.environment.boardPath, project.environment.boardPath);
    }
}

TEST_CASE("project context: a board is opened without a project, and a project without a board") {
    const Directory directory;
    directory.copy("mask_rules.kicad_pcb", "alone.kicad_pcb");
    const ProjectContext board = opened(directory.path / "alone.kicad_pcb");
    CHECK(board.board && !board.project && !board.rules && board.schematics.empty());
    CHECK(board.warnings.empty());
    CHECK(fileAt(board, directory.path / "alone.kicad_pro") == (File{File::Kind::Project, directory.path / "alone.kicad_pro", false}));
    CHECK(fileAt(board, directory.path / "alone.kicad_dru") == (File{File::Kind::CustomRules, directory.path / "alone.kicad_dru", false}));

    directory.copy("Annotation/demo.kicad_pro", "bare.kicad_pro");
    const ProjectContext project = opened(directory.path / "bare.kicad_pro");
    CHECK(project.project && !project.board && project.schematics.empty());
    CHECK(project.boardEnvironment().board == nullptr);
    CHECK(project.schematicEnvironment().schematic == nullptr);
}

TEST_CASE("project context: several top-level schematics come in the project's order") {
    const Directory directory;
    pair(directory);
    const ProjectContext context = opened(directory.path / "pair.kicad_pro");
    REQUIRE(context.schematics.size() == 2);
    CHECK_EQ(context.schematics[0].name, "Power");
    CHECK_EQ(context.schematics[1].name, "Logic");
    const auto shown = context.schematicEnvironment(1);
    CHECK(shown.schematic == context.schematics[1].schematic.get());
    CHECK_EQ(shown.schematicPath, directory.path / "logic/logic.kicad_sch");
    CHECK(context.schematicEnvironment(2).schematic == nullptr);

    // One not there is left out, and said to be.
    fs::remove(directory.path / "power.kicad_sch");
    const ProjectContext without = opened(directory.path / "pair.kicad_pro");
    REQUIRE(without.schematics.size() == 1);
    CHECK_EQ(without.schematics[0].name, "Logic");
    REQUIRE(without.warnings.size() == 1);
    CHECK_EQ(without.warnings[0].file, directory.path / "power.kicad_sch");
}

TEST_CASE("project context: a schematic finds the project of another name that lists it") {
    const Directory directory;
    pair(directory);
    const ProjectContext listed = opened(directory.path / "power.kicad_sch");
    REQUIRE(listed.project != nullptr);
    CHECK_EQ(listed.environment.projectPath, directory.path / "pair.kicad_pro");
    CHECK_EQ(listed.schematics.size(), std::size_t{2});

    // Below a top-level sheet, it is not listed: with the project named, it comes last.
    ProjectContextOptions options;
    options.project = directory.path / "pair.kicad_pro";
    const ProjectContext below = opened(directory.path / "logic/timing.kicad_sch", options);
    REQUIRE(below.schematics.size() == 3);
    CHECK_EQ(below.schematics[2].path, directory.path / "logic/timing.kicad_sch");

    // Two that list it leave no telling which.
    directory.copy("Annotation/TopLevel/pair.kicad_pro", "other.kicad_pro");
    const auto ambiguous = ProjectContext::open(directory.path / "power.kicad_sch");
    REQUIRE(!ambiguous.has_value());
    CHECK(ambiguous.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK(ProjectContext::open(directory.path / "power.kicad_sch", options).has_value());
}

TEST_CASE("project context: what is asked for, and no more, is read") {
    const Directory directory;
    demo(directory);
    ProjectContextOptions options;
    options.board = options.schematics = options.libraries = false;
    options.variant = "Lite";
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb", options);
    CHECK(context.project && context.rules && !context.board && context.schematics.empty());
    CHECK(!context.environment.symbolLibraries && !context.environment.footprintLibraries && !context.environment.installedLibraries);
    CHECK_EQ(context.boardEnvironment().variant, std::optional<std::string>("Lite"));
}

TEST_CASE("project context: a file that is there but cannot be read fails, named") {
    const Directory directory;
    demo(directory);
    const std::vector<std::string> names = {"demo.kicad_dru", "demo.kicad_pro", "demo.kicad_pcb", "demo.kicad_sch", "sym-lib-table"};
    for (const std::string& name : names) {
        const fs::path file = directory.path / name;
        const std::string kept = fs::exists(file) ? textOf(file) : std::string();
        directory.write(name, "(nonsense");
        for (const char* from : {"demo.kicad_pro", "demo.kicad_pcb", "demo.kicad_sch"}) {
            const auto context = ProjectContext::open(directory.path / from);
            CHECK(!context.has_value());
            CHECK(context.has_value() || context.error().message.find(file.string()) != std::string::npos);
        }
        kept.empty() ? void(fs::remove(file)) : directory.write(name, kept);
    }
    // Nor is a directory taken for no rules.
    fs::remove(directory.path / "demo.kicad_dru");
    CHECK(opened(directory.path / "demo.kicad_pcb").rules == nullptr);
    fs::create_directory(directory.path / "demo.kicad_dru");
    CHECK(!ProjectContext::open(directory.path / "demo.kicad_pcb").has_value());
}

TEST_CASE("project context: the files named must be there") {
    const Directory directory;
    demo(directory);
    const fs::path board = directory.path / "demo.kicad_pcb";
    ProjectContextOptions options;
    options.rules = directory.path / "none.kicad_dru";
    const auto rules = ProjectContext::open(board, options);
    REQUIRE(!rules.has_value());
    CHECK(rules.error().message.find("none.kicad_dru") != std::string::npos);
    options = {};
    options.project = directory.path / "none.kicad_pro";
    CHECK(!ProjectContext::open(board, options).has_value());
    for (const char* name : {"none.kicad_pro", "none.kicad_pcb", "none.kicad_sch"}) {
        options = {};
        CHECK(!ProjectContext::open(directory.path / name).has_value());
        options.board = options.schematics = false;
        CHECK(!ProjectContext::open(directory.path / name, options).has_value());
    }
    const auto other = ProjectContext::open(directory.path / "demo.kicad_dru");
    REQUIRE(!other.has_value());
    CHECK(other.error().code == qicad::ErrorCode::InvalidFileName);
}

// --- changes on disk ---------------------------------------------------------------------------

TEST_CASE("project context: files created, edited and deleted since are told") {
    const Directory directory;
    demo(directory);
    fs::remove(directory.path / "demo.kicad_dru");
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb");
    CHECK(context.changedFiles().empty());

    directory.copy("mask_rules.kicad_dru", "demo.kicad_dru");
    CHECK(context.changedFiles() == Paths{directory.path / "demo.kicad_dru"});
    directory.write("demo.kicad_pcb", textOf(directory.path / "demo.kicad_pcb") + "\n");
    fs::remove(directory.path / "demo.kicad_pro");
    Paths changed = context.changedFiles();
    std::ranges::sort(changed);
    CHECK(changed == (Paths{directory.path / "demo.kicad_dru", directory.path / "demo.kicad_pcb", directory.path / "demo.kicad_pro"}));

    // An edit that leaves the size alone is told by its time.
    const ProjectContext again = opened(directory.path / "demo.kicad_pcb");
    fs::last_write_time(directory.path / "demo.kicad_pcb", fs::last_write_time(directory.path / "demo.kicad_pcb") + std::chrono::seconds(2));
    CHECK(again.changedFiles() == Paths{directory.path / "demo.kicad_pcb"});
}

TEST_CASE("project context: a sheet read later is among the files") {
    const Directory directory;
    pair(directory);
    const fs::path timing = directory.path / "logic/timing.kicad_sch";
    const ProjectContext context = opened(directory.path / "pair.kicad_pro");
    CHECK(!fileAt(context, timing).has_value());
    readEverySheet(context, 1);
    CHECK(fileAt(context, timing) == (File{File::Kind::Schematic, timing, true}));
    CHECK(context.changedFiles().empty());
    directory.write("logic/timing.kicad_sch", textOf(timing) + "\n");
    CHECK(context.changedFiles() == Paths{timing});

    // One not there when it was wanted counts once it appears.
    const std::string text = textOf(timing);
    fs::remove(timing);
    const ProjectContext without = opened(directory.path / "pair.kicad_pro");
    readEverySheet(without, 1);
    CHECK(fileAt(without, timing) == (File{File::Kind::Schematic, timing, false}));
    CHECK(without.changedFiles().empty());
    directory.write("logic/timing.kicad_sch", text);
    CHECK(without.changedFiles() == Paths{timing});
}

TEST_CASE("project context: a file the program has written is marked current") {
    const Directory directory;
    pair(directory);
    directory.copy("mask_rules.kicad_pcb", "pair.kicad_pcb");
    ProjectContext context = opened(directory.path / "pair.kicad_pro");
    readEverySheet(context, 1);
    const fs::path board = directory.path / "pair.kicad_pcb";
    const fs::path timing = directory.path / "logic/timing.kicad_sch";
    const fs::path rules = directory.path / "pair.kicad_dru";
    directory.write("pair.kicad_pcb", textOf(board) + "\n");
    directory.write("logic/timing.kicad_sch", textOf(timing) + "\n");
    directory.copy("mask_rules.kicad_dru", "pair.kicad_dru");
    CHECK_EQ(context.changedFiles().size(), std::size_t{3});
    context.markCurrent(board);
    context.markCurrent(directory.path / "logic/../logic/timing.kicad_sch");
    CHECK(context.changedFiles() == Paths{rules});
    context.markCurrent(rules);
    CHECK(context.changedFiles().empty());
    CHECK(fileAt(context, rules)->found);
    // And a later change is told again.
    fs::remove(rules);
    CHECK(context.changedFiles() == Paths{rules});
}

// --- substitutes -----------------------------------------------------------------------------------

namespace {

    std::string replaced(std::string text, const std::string& from, const std::string& to) {
        REQUIRE(text.find(from) != std::string::npos);
        return text.replace(text.find(from), from.size(), to);
    }

    /// Every file below `directory`, with its contents and when it was written.
    std::vector<std::tuple<fs::path, std::string, fs::file_time_type>> everyFile(const fs::path& directory) {
        std::vector<std::tuple<fs::path, std::string, fs::file_time_type>> out;
        for (const auto& entry : fs::recursive_directory_iterator(directory)) {
            // (Windows brings the times a directory lists up to date late, so each file is asked.)
            out.emplace_back(entry.path(), entry.is_regular_file() ? textOf(entry.path()) : std::string(), fs::last_write_time(entry.path()));
        }
        std::ranges::sort(out);
        return out;
    }

    std::string netlistOf(const ProjectContext& context, std::size_t index) {
        const auto netlist = context.schematics[index].schematic->netlist(context.schematicEnvironment(index));
        REQUIRE_OK(netlist);
        std::string out;
        for (const auto& component : netlist->components) {
            out += component.reference + "=" + component.value + " ";
        }
        return out;
    }

    /// What a project's files come to, for comparing one read with another.
    struct Outcome {
        double mask = 0.0;
        std::string shown;
        std::vector<std::uint8_t> model;
        std::vector<std::string> modelWarnings;
        std::string netlist;
        std::optional<fs::path> projectPath;
        std::optional<fs::path> boardPath;

        friend bool operator==(const Outcome&, const Outcome&) = default;
    };

    Outcome outcomeOf(const ProjectContext& context) {
        REQUIRE(context.project && context.board && !context.schematics.empty());
        Outcome out;
        const auto mask = context.board->layerShape("F.Mask", context);
        REQUIRE_OK(mask);
        out.mask = std::abs(mask->signedArea());
        out.shown = context.boardEnvironment().shownText("${FILENAME} ${FILEPATH} ${PROJECTNAME} ${KIPRJMOD} ${REVISION}");
        qicad::board::StepOptions options;
        options.creationDate = std::chrono::system_clock::time_point{};
        std::vector<qicad::board::StepWarning> warnings;
        auto model = context.board->stepData(context, options, &warnings);
        REQUIRE_OK(model);
        out.model = std::move(*model);
        for (const auto& warning : warnings) {
            out.modelWarnings.push_back(warning.message());
        }
        out.netlist = netlistOf(context, 0);
        out.projectPath = context.project->path();
        out.boardPath = context.environment.boardPath;
        return out;
    }

    /// `demo` with text, a path variable and a model on its board, and beside
    /// it in `unsaved`, under names of their own, newer contents for its files.
    Substitutes unsavedDemo(const Directory& directory) {
        demo(directory);
        directory.copy("Step/Models/pin.step", "models/pin.step");
        directory.copy("Step/Models/cone.step", "models/cone.step");
        const std::string board = textOf(directory.path / "demo.kicad_pcb");
        directory.write("unsaved/board", replaced(replaced(board, "(size 1 2)", "(size 3 2)"), "(pad \"1\"",
                                                  "(fp_text user \"${FILENAME} ${PROJECTNAME} ${REVISION}\" (at 0 4) (layer \"F.Mask\") (effects (font (size 1 1) "
                                                  "(thickness 0.15))))\n(model \"${KIPRJMOD}/models/pin.step\")\n"
                                                  "(model \"${KIPRJMOD}/models/none.step\")\n(pad \"1\""));
        directory.write("unsaved/rules~", replaced(textOf(directory.path / "demo.kicad_dru"), "0.23mm", "0.41mm"));
        directory.write("unsaved/project.bak", replaced(textOf(directory.path / "demo.kicad_pro"), "{", "{ \"text_variables\": { \"REVISION\": \"unsaved\" },"));
        directory.write("unsaved/sheet", replaced(textOf(directory.path / "channel.kicad_sch"), "\"Value\" \"Amp\"", "\"Value\" \"47k\""));
        return {{directory.path / "demo.kicad_pcb", directory.path / "unsaved/board"},
                {directory.path / "demo.kicad_dru", directory.path / "unsaved/rules~"},
                {directory.path / "demo.kicad_pro", directory.path / "unsaved/project.bak"},
                {directory.path / "channel.kicad_sch", directory.path / "unsaved/sheet"}};
    }

}  // namespace

TEST_CASE("project context: substitutes give what saving them over their sources does") {
    const Directory directory;
    const auto substitutes = unsavedDemo(directory);
    const fs::path opening = directory.path / "demo.kicad_pro";
    const auto before = everyFile(directory.path);
    const Outcome saved = outcomeOf(opened(opening));

    // Each alone, then all.
    std::vector<Substitutes> trials;
    for (const auto& each : substitutes) {
        trials.push_back({each});
    }
    trials.push_back(substitutes);
    for (const auto& trial : trials) {
        ProjectContextOptions options;
        options.substitutes = trial;
        const ProjectContext context = opened(opening, options);
        const Outcome substituted = outcomeOf(context);
        CHECK(!(substituted == saved));
        CHECK(context.warnings.empty());
        for (const auto& [source, substitute] : trial) {
            const fs::path& file = substitute.path;
            const auto found = fileAt(context, source);
            REQUIRE(found.has_value());
            CHECK(found->found);
            CHECK_EQ(found->substitute, std::optional(file));
        }
        CHECK(everyFile(directory.path) == before);

        std::map<fs::path, std::string> kept;
        for (const auto& [source, substitute] : trial) {
            kept[source] = textOf(source);
            directory.write(source, textOf(substitute.path));
        }
        CHECK(outcomeOf(opened(opening)) == substituted);
        for (const auto& [source, text] : kept) {
            directory.write(source, text);
            fs::last_write_time(source, std::get<2>(*std::ranges::find(before, source, [](const auto& file) { return std::get<0>(file); })));
        }
    }
}

TEST_CASE("project context: a document read from a substitute counts as modified") {
    const Directory directory;
    ProjectContextOptions options;
    options.substitutes = unsavedDemo(directory);
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb", options);
    CHECK(context.board->documentModificationState());
    CHECK(context.project->documentModificationState());
    CHECK(context.rules->documentModificationState());
    CHECK(!context.schematics[0].schematic->documentModificationState());
}

TEST_CASE("project context: files there only as substitutes are opened") {
    const Directory directory;
    const auto substitutes = unsavedDemo(directory);
    for (const auto& [source, substitute] : substitutes) {
        fs::remove(source);
    }
    CHECK(!ProjectContext::open(directory.path / "demo.kicad_pcb").has_value());
    ProjectContextOptions options;
    options.substitutes = substitutes;
    for (const char* from : {"demo.kicad_pro", "demo.kicad_pcb", "demo.kicad_sch"}) {
        const ProjectContext context = opened(directory.path / from, options);
        CHECK(context.project && context.board && context.rules);
        CHECK(netlistOf(context, 0).find("47k") != std::string::npos);
        CHECK(fileAt(context, directory.path / "demo.kicad_pcb") ==
              (File{File::Kind::Board, directory.path / "demo.kicad_pcb", false, directory.path / "unsaved/board"}));
        CHECK(context.changedFiles().empty());
    }
    options.project = directory.path / "demo.kicad_pro";
    options.rules = directory.path / "demo.kicad_dru";
    CHECK(opened(directory.path / "demo.kicad_pcb", options).rules != nullptr);
}

TEST_CASE("project context: sheets in subdirectories, and the project listing one, are substituted") {
    const Directory directory;
    pair(directory);
    const fs::path timing = directory.path / "logic/timing.kicad_sch";
    directory.write("elsewhere/a", replaced(textOf(timing), "\"10k\"", "\"47k\""));
    ProjectContextOptions options;
    options.substitutes = {{timing, directory.path / "elsewhere/a"}};
    CHECK(netlistOf(opened(directory.path / "pair.kicad_pro", options), 1).find("47k") != std::string::npos);

    // A top-level sheet's own sheets are found from its source's directory.
    const fs::path logic = directory.path / "logic/logic.kicad_sch";
    fs::rename(logic, directory.path / "elsewhere/b");
    options.substitutes[logic] = directory.path / "elsewhere/b";
    const ProjectContext moved = opened(logic, options);
    REQUIRE(moved.project == nullptr);  // Its project is not beside it.
    const ProjectContext whole = opened(directory.path / "pair.kicad_pro", options);
    REQUIRE(whole.schematics.size() == 2);
    CHECK_EQ(whole.schematics[1].path, logic);
    CHECK(netlistOf(whole, 1).find("47k") != std::string::npos);

    // The project that lists a sheet only does so in its substitute, or is not there.
    const std::string project = textOf(directory.path / "pair.kicad_pro");
    directory.write("elsewhere/c", project);
    options.substitutes[directory.path / "pair.kicad_pro"] = directory.path / "elsewhere/c";
    directory.write("pair.kicad_pro", "{}");
    CHECK_EQ(opened(directory.path / "power.kicad_sch", options).environment.projectPath, std::optional(directory.path / "pair.kicad_pro"));
    fs::remove(directory.path / "pair.kicad_pro");
    CHECK_EQ(opened(directory.path / "power.kicad_sch", options).environment.projectPath, std::optional(directory.path / "pair.kicad_pro"));
    directory.write("elsewhere/c", "nonsense");
    CHECK(!ProjectContext::open(directory.path / "power.kicad_sch", options).has_value());
}

TEST_CASE("project context: a source is known however it is spelled") {
    const Directory directory;
    const std::string name = "H\u00fcb board \u30ad\u30fc";
    demo(directory);
    fs::create_directories(directory.path / "real");
    for (const char* extension : {".kicad_pro", ".kicad_pcb", ".kicad_sch", ".kicad_dru"}) {
        fs::rename(directory.path / (std::string("demo") + extension), directory.path / "real" / (name + extension));
    }
    fs::rename(directory.path / "channel.kicad_sch", directory.path / "real/channel.kicad_sch");
    fs::create_directory_symlink(directory.path / "real", directory.path / "link");
    const std::string board = name + ".kicad_pcb";
    directory.write("unsaved", replaced(textOf(directory.path / "real" / board), "(size 1 2)", "(size 3 2)"));
    const auto width = [](const ProjectContext& context) {
        const auto shape = context.board->layerShape("F.Cu", context);
        REQUIRE_OK(shape);
        return std::abs(shape->signedArea());
    };
    const bool there[] = {true, false};
    for (const bool found : there) {
        if (!found) {
            fs::remove(directory.path / "real" / board);
        }
        const Paths spellings = {directory.path / "real" / board, directory.path / "link" / board, directory.path / "link/." / board,
                                 fs::relative(directory.path / "real" / board)};
        for (const fs::path& given : spellings) {
            for (const fs::path& from : spellings) {
                ProjectContextOptions options;
                options.substitutes = {{given, directory.path / "unsaved"}};
                const ProjectContext context = opened(from, options);
                CHECK(std::abs(width(context) - 6.0) < 1e-9);
                CHECK_EQ(context.environment.boardPath, std::optional(from));
            }
        }
    }

    // Two for one file leave no telling which, unless they are the same.
    ProjectContextOptions options;
    options.substitutes = {{directory.path / "real" / board, directory.path / "unsaved"}, {directory.path / "link" / board, directory.path / "unsaved"}};
    CHECK(ProjectContext::open(directory.path / "real" / board, options).has_value());
    directory.write("other", textOf(directory.path / "unsaved"));
    options.substitutes[directory.path / "link" / board] = directory.path / "other";
    const auto both = ProjectContext::open(directory.path / "real" / board, options);
    REQUIRE(!both.has_value());
    CHECK(both.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("project context: a substitute that cannot be read fails, naming both files") {
    const Directory directory;
    const auto substitutes = unsavedDemo(directory);
    const auto failsNaming = [&](const qicad::Error& error, const fs::path& source, const fs::path& file) {
        CHECK(error.message.find(test::rooted(source).string()) != std::string::npos);
        CHECK(error.message.find(test::rooted(file).string()) != std::string::npos);
    };
    for (const auto& [source, substitute] : substitutes) {
        const fs::path& file = substitute.path;
        ProjectContextOptions options;
        for (const fs::path& missing : {directory.path / "none", directory.path / "models"}) {
            options.substitutes = {{source, missing}};
            const auto context = ProjectContext::open(directory.path / "demo.kicad_pro", options);
            REQUIRE(!context.has_value());
            failsNaming(context.error(), source, missing);
        }
        options.substitutes = {{source, file}};
        directory.write(file, "(nonsense");
        const auto context = ProjectContext::open(directory.path / "demo.kicad_pro", options);
        if (source.filename() != "channel.kicad_sch") {
            REQUIRE(!context.has_value());
            failsNaming(context.error(), source, file);
            continue;
        }
        // A sheet is read when it is wanted, by jobs on caches of their own too.
        REQUIRE_OK(context);
        const auto environment = context->schematicEnvironment();
        std::optional<qicad::Error> unread;
        context->schematics[0].schematic->forEachSheet(
            environment, [](const auto&, const auto&) {}, [&](const std::string&, const qicad::Error& error) { unread = error; });
        REQUIRE(unread.has_value());
        failsNaming(*unread, source, file);
        const auto netlist = context->schematics[0].schematic->netlist(environment);
        REQUIRE(!netlist.has_value());
        failsNaming(netlist.error(), source, file);
        const auto cache = qicad::SchematicCache::emptyLike(environment.schematicCache);
        const auto again = cache->get(source, "demo");
        REQUIRE(!again.has_value());
        failsNaming(again.error(), source, file);
        CHECK(qicad::SchematicCache::emptyLike(nullptr)->get(source, "demo").has_value());
    }
}

TEST_CASE("project context: contents held in memory are read in place of files") {
    const Directory directory;
    const auto files = unsavedDemo(directory);
    ProjectContextOptions options;
    options.substitutes = files;
    const Outcome wanted = outcomeOf(opened(directory.path / "demo.kicad_pro", options));
    for (auto& [source, substitute] : options.substitutes) {
        substitute = {"the editor", std::make_shared<const std::string>(textOf(substitute.path))};
    }
    const ProjectContext context = opened(directory.path / "demo.kicad_pro", options);
    CHECK(outcomeOf(context) == wanted);
    CHECK(context.changedFiles().empty());
    const fs::path board = directory.path / "demo.kicad_pcb";
    directory.write("demo.kicad_pcb", textOf(board) + "\n");
    CHECK(context.changedFiles() == Paths{board});

    options.substitutes[board] = {"the editor", std::make_shared<const std::string>("(nonsense")};
    const auto unread = ProjectContext::open(board, options);
    REQUIRE(!unread.has_value());
    CHECK(unread.error().message.find(board.string()) != std::string::npos);
    CHECK(unread.error().message.find("the editor") != std::string::npos);
}

TEST_CASE("project context: a substitute for another kind of file is warned of") {
    const Directory directory;
    demo(directory);
    ProjectContextOptions options;
    options.substitutes = {{directory.path / "fp-lib-table", directory.path / "demo.kicad_pcb"}};
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb", options);
    REQUIRE(context.warnings.size() == 1);
    CHECK_EQ(context.warnings[0].file, directory.path / "fp-lib-table");
}

TEST_CASE("project context: a change to a file or its substitute is told by the file's path") {
    const Directory directory;
    ProjectContextOptions options;
    options.substitutes = unsavedDemo(directory);
    for (const auto& [source, substitute] : options.substitutes) {
        const fs::path& file = substitute.path;
        ProjectContext context = opened(directory.path / "demo.kicad_pro", options);
        readEverySheet(context, 0);
        CHECK(context.changedFiles().empty());
        const std::string text = textOf(file);
        directory.write(file, text + "\n");
        CHECK(context.changedFiles() == Paths{source});
        context = opened(directory.path / "demo.kicad_pro", options);
        readEverySheet(context, 0);
        directory.write(source, textOf(source) + "\n");
        CHECK(context.changedFiles() == Paths{source});
        fs::remove(file);
        CHECK(context.changedFiles() == Paths{source});

        // Once the program has written the source, that is what it holds.
        directory.write(source, text);
        context.markCurrent(source);
        CHECK(context.changedFiles().empty());
        CHECK(fileAt(context, source)->substitute == std::nullopt);
        directory.write(file, text);
        CHECK(context.changedFiles().empty());
        context.environment.schematicCache->clear();
        CHECK(netlistOf(context, 0).find(source.filename() == "channel.kicad_sch" ? "47k" : "k") != std::string::npos);
    }
}

// --- what documents are shown under ---------------------------------------------------------------

TEST_CASE("project context: KIPRJMOD and path variables need no more setting up") {
    const Directory directory;
    demo(directory);
    directory.write("config/10.0/kicad_common.json", R"({"environment": {"vars": {"PARTS": "/configured"}}})");
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb");
    const auto environment = context.boardEnvironment();
    CHECK_EQ(environment.resolvePath("${KIPRJMOD}/a.step"), directory.path / "a.step");
    CHECK_EQ(environment.resolvePath("${PARTS}/a.step"), test::rooted("/configured/a.step"));
    const auto stock = qicad::libraryPaths::pathVariables().at("KICAD10_3DMODEL_DIR");
    CHECK_EQ(environment.resolvePath("${KICAD10_3DMODEL_DIR}/a.step"), fs::path(stock) / "a.step");

    ProjectContextOptions options;
    options.environmentVariables = {{"PARTS", "/given"}};
    CHECK_EQ(opened(directory.path / "demo.kicad_pcb", options).environment.resolvePath("${PARTS}"), test::rooted("/given"));

    // Nor does a board with no project.
    directory.copy("mask_rules.kicad_pcb", "alone.kicad_pcb");
    CHECK_EQ(opened(directory.path / "alone.kicad_pcb").boardEnvironment().resolvePath("${KIPRJMOD}/a.step"), directory.path / "a.step");
}

TEST_CASE("project context: library tables are read, with those they include") {
    const Directory directory;
    demo(directory);
    const auto table = [](const std::string& kind, const std::string& name, const std::string& type, const std::string& uri) {
        return "(" + kind + "_lib_table (version 7) (lib (name \"" + name + "\") (type \"" + type + "\") (uri \"" + uri + "\") (options \"\") (descr \"\")))";
    };
    directory.write("config/10.0/fp-lib-table", table("fp", "Global", "KiCad", "${PARTS}/Global.pretty"));
    directory.write("fp-lib-table", table("fp", "Shared", "Table", "${KIPRJMOD}/shared/fp-lib-table"));
    directory.write("shared/fp-lib-table", table("fp", "Own", "KiCad", "${KIPRJMOD}/Own.pretty"));
    ProjectContextOptions options;
    options.environmentVariables = {{"PARTS", "/parts"}};
    const ProjectContext context = opened(directory.path / "demo.kicad_sch", options);
    REQUIRE(context.environment.footprintLibraries && context.environment.symbolLibraries && context.environment.installedLibraries);
    const auto& libraries = context.environment.footprintLibraries->libraries();
    REQUIRE(libraries.find("Global") != nullptr && libraries.find("Own") != nullptr);
    CHECK_EQ(libraries.find("Global")->uri.text, "/parts/Global.pretty");
    CHECK_EQ(libraries.find("Own")->uri.text, (directory.path / "Own.pretty").generic_string());

    CHECK(fileAt(context, directory.path / "sym-lib-table") == (File{File::Kind::LibraryTable, directory.path / "sym-lib-table", false}));
    CHECK(context.changedFiles().empty());
    directory.write("shared/fp-lib-table", table("fp", "Renamed", "KiCad", "${KIPRJMOD}/Own.pretty"));
    CHECK(context.changedFiles() == Paths{directory.path / "shared/fp-lib-table"});
}

TEST_CASE("project context: moving it leaves the environments it gave valid") {
    const Directory directory;
    demo(directory);
    auto first = std::make_unique<ProjectContext>(opened(directory.path / "demo.kicad_pcb"));
    const auto board = first->boardEnvironment();
    const auto schematic = first->schematicEnvironment();
    ProjectContext second(std::move(*first));
    first.reset();
    ProjectContext third;
    third = std::move(second);
    CHECK(board.board == third.board.get());
    CHECK(board.project == third.project.get());
    CHECK(schematic.schematic == third.schematics[0].schematic.get());
    CHECK_EQ(board.shownText("${FILENAME}"), "demo.kicad_pcb");
    CHECK(board.project->metadata().has_value());
    CHECK(third.board->layerShape("F.Mask", board, third.rules.get()).has_value());
    readEverySheet(third, 0);
}

// --- what takes the rules ----------------------------------------------------------------------------

TEST_CASE("project context: shapes, Gerber files and models open the mask by the context's rules") {
    const Directory directory;
    demo(directory);
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb");
    // The rules open the mask by 0.23 mm, where the board says 0.05 mm.  A
    // board that says 0.23 mm, with no rules, is made the same.
    std::string text = textOf(directory.path / "demo.kicad_pcb");
    const std::string margin = "(pad_to_mask_clearance 0.05)";
    REQUIRE(text.find(margin) != std::string::npos);
    text.replace(text.find(margin), margin.size(), "(pad_to_mask_clearance 0.23)");
    const auto stored = qicad::Board::parse(text);
    REQUIRE_OK(stored);
    const qicad::Board& board = *context.board;
    const auto environment = context.boardEnvironment();
    const auto storedEnvironment = context.boardEnvironment(*stored);

    const auto area = [](const qicad::Result<qicad::geo::BRep2d>& shape) {
        REQUIRE_OK(shape);
        return std::abs(shape->signedArea());
    };
    const double wanted = area(stored->layerShape("F.Mask", storedEnvironment, nullptr));
    CHECK(std::abs(area(board.layerShape("F.Mask", context)) - wanted) < 1e-9);
    CHECK(area(board.layerShape("F.Mask", environment, nullptr)) < wanted - 0.1);
    double items = 0.0;
    for (const auto& item : board.items()) {
        const auto shapes = board.layerShapes(item, "F.Mask", context);
        REQUIRE_OK(shapes);
        for (const auto& shape : *shapes) {
            items += std::abs(shape.shape.signedArea());
        }
    }
    CHECK(std::abs(items - wanted) < 1e-9);

    qicad::board::GerberOptions gerber;
    gerber.creationDate = std::chrono::system_clock::time_point{};
    gerber.baseName = "demo";
    const auto same = stored->gerberData("F.Mask", storedEnvironment, nullptr, gerber);
    REQUIRE_OK(same);
    CHECK(board.gerberData("F.Mask", context, gerber) == same);
    CHECK(board.gerberData("F.Mask", environment, nullptr, gerber) != same);
    REQUIRE_OK(board.exportGerbers(directory.path / "gerbers", context, gerber));
    gerber.layers = {"F.Mask"};
    REQUIRE_OK(board.exportGerber(directory.path / "mask.gbr", context, gerber));
    CHECK(textOf(directory.path / "mask.gbr") == *same);

    qicad::board::MeshOptions mesh;
    mesh.maxError = 0.01;
    qicad::board::StepOptions& step = mesh.model;
    step.boardOnly = true;
    step.pads = step.solderMask = true;
    step.creationDate = std::chrono::system_clock::time_point{};
    const auto model = stored->stepData(storedEnvironment, nullptr, step);
    REQUIRE_OK(model);
    CHECK(board.stepData(context, step) == model);
    CHECK(board.stepData(environment, nullptr, step) != model);
    qicad::board::GltfOptions gltf;
    static_cast<qicad::board::MeshOptions&>(gltf) = mesh;
    const auto binary = stored->gltfData(storedEnvironment, nullptr, gltf);
    REQUIRE_OK(binary);
    CHECK(board.gltfData(context, gltf) == binary);
    CHECK(board.gltfData(environment, nullptr, gltf) != binary);
    REQUIRE_OK(board.scene3d(context, mesh));

    // The options' own rules, or none, win over the context's.
    step.rules = nullptr;
    CHECK(board.stepData(context, step) == board.stepData(environment, nullptr, step));
    gerber.rules = context.rules.get();
    CHECK(board.gerberData("F.Mask", environment, nullptr, gerber) == same);
}

TEST_CASE("project context: the board a call is made on is the one used") {
    const Directory directory;
    demo(directory);
    const ProjectContext context = opened(directory.path / "demo.kicad_pcb");
    const char* const shown = "(gr_text \"${VERSION}\" (at 30 30) (layer \"F.Mask\") (effects (font (size 1 1) (thickness 0.15))))\n)";
    const auto with = [&](const std::string& version) {
        std::string text = textOf(directory.path / "demo.kicad_pcb");
        text.replace(text.rfind(')'), 1, "(property \"VERSION\" \"" + version + "\")\n" + shown);
        auto board = qicad::Board::parse(text);
        REQUIRE_OK(board);
        return std::move(*board);
    };
    const auto area = [&](const qicad::Board& board) {
        const auto shape = board.layerShape("F.Mask", context);
        REQUIRE_OK(shape);
        return std::abs(shape->signedArea());
    };
    CHECK(area(with("MMMMMMMM")) > area(with("i")) + 0.1);
}

TEST_CASE("project context: drawings that refill zones fill them under the context's rules") {
    const Directory directory;
    directory.copyWithZones("drc.kicad_pcb");
    directory.copy("drc.kicad_pro", "drc.kicad_pro");
    std::ofstream(directory.path / "drc.kicad_dru") << "(version 1)\n(rule \"wide\" (constraint clearance (min 1.3mm)))\n";
    auto context = opened(directory.path / "drc.kicad_pcb");
    REQUIRE(context.board && context.rules);
    const qicad::Board& board = *context.board;

    // What is wanted is the stored fills of a board refilled under the rules.
    qicad::Board refilled{board};
    std::size_t zones = 0;
    for (const auto& zone : board.zones()) {
        zones += zone.keepout || (zone.placement && zone.placement->enabled) ? 0U : 1U;
    }
    REQUIRE(zones > 0);
    struct Fills {
        std::promise<void> done;
        std::vector<qicad::Result<qicad::board::ZoneFillResult>> results;
    };
    const auto fills = std::make_shared<Fills>();
    refilled.refillZones(context, [fills, zones](qicad::Result<qicad::board::ZoneFillResult> result) {
        fills->results.push_back(std::move(result));
        if (fills->results.size() == zones) {
            fills->done.set_value();
        }
    });
    fills->done.get_future().wait();
    for (const auto& fill : fills->results) {
        REQUIRE_OK(fill);
        REQUIRE_OK(refilled.applyZoneFill(*fill));
    }
    const auto stored = context.boardEnvironment(refilled);
    const auto wantedPdf = refilled.pdfData(stored, nullptr);
    const auto wantedPostScript = refilled.postScriptData(stored, nullptr);
    const auto wantedSvg = refilled.svgData(stored, nullptr);
    const auto wantedPng = refilled.pngData(stored, nullptr, 0, 50);

    context.environment.stylesheet.edit().pcb.drawing.refillZones = true;
    const auto environment = context.boardEnvironment();
    const auto same = [](const auto& drawn, const auto& wanted) {
        REQUIRE_OK(drawn);
        REQUIRE_OK(wanted);
        return *drawn == *wanted;
    };
    CHECK(same(board.pdfData(context), wantedPdf));
    CHECK(same(board.postScriptData(context), wantedPostScript));
    CHECK(same(board.svgData(context), wantedSvg));
    CHECK(same(board.pngData(context, 0, 50), wantedPng));
    CHECK(!same(board.pdfData(environment, nullptr), wantedPdf));
    CHECK(!same(board.postScriptData(environment, nullptr), wantedPostScript));
    CHECK(!same(board.svgData(environment, nullptr), wantedSvg));
    CHECK(!same(board.pngData(environment, nullptr, 0, 50), wantedPng));

    const auto written = [&](const char* name, const auto& write, const auto& wanted) {
        const fs::path path = directory.path / name;
        REQUIRE_OK(write(path));
        std::ifstream in(path, std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        return bytes == *wanted;
    };
    CHECK(written("a.pdf", [&](const fs::path& path) { return board.exportPdf(path, context); }, wantedPdf));
    CHECK(written("a.ps", [&](const fs::path& path) { return board.exportPostScript(path, context); }, wantedPostScript));
    CHECK(written("a.svg", [&](const fs::path& path) { return board.exportSvg(path, context); }, wantedSvg));
    CHECK(written("a.png", [&](const fs::path& path) { return board.exportPng(path, context, 0, 50); }, wantedPng));
}

TEST_CASE("project context: checks, fills and clearances are made under the context's rules") {
    const Directory directory;
    directory.copyWithZones("drc.kicad_pcb");
    directory.copy("drc.kicad_pro", "drc.kicad_pro");
    directory.copy("drc.kicad_dru", "drc.kicad_dru");
    auto context = std::make_optional(opened(directory.path / "drc.kicad_pcb"));
    REQUIRE(context->project && context->rules);
    const qicad::Board board{*context->board};
    const auto environment = context->boardEnvironment(board);
    const auto described = [&](const qicad::Result<qicad::drc::Report>& report) {
        REQUIRE_OK(report);
        return qicad::drc::encode(*report, board).dump();
    };
    const std::string wanted = described(board.checkDesignRulesAndWait(environment, context->rules.get()));
    CHECK(described(board.checkDesignRulesAndWait(environment, nullptr)) != wanted);
    CHECK_EQ(described(board.checkDesignRulesAndWait(*context)), wanted);
    CHECK(board.designRules(*context).customRules == std::optional(qicad::CustomRules{*context->rules}));
    const qicad::ClearanceResolver clearances(board, *context);
    CHECK_EQ(clearances.largestClearance(), qicad::ClearanceResolver(board, environment, context->rules.get()).largestClearance());

    qicad::Board jobs{board};
    jobs.setStandardInputs(*context);
    jobs.startJob<qicad::board::JobKind::DesignRules>();
    jobs.waitForJobs();
    REQUIRE(jobs.designRuleReport() != nullptr);

    // A check or fill begun needs the context no more.
    std::size_t zones = 0;
    for (const auto& zone : board.zones()) {
        zones += zone.keepout ? 0U : 1U;
    }
    REQUIRE(zones > 0);
    struct Fills {
        std::promise<void> done;
        std::size_t left = 0;
        std::size_t failed = 0;
    };
    const auto fills = std::make_shared<Fills>();
    fills->left = zones;
    const auto report = std::make_shared<std::promise<qicad::Result<qicad::drc::Report>>>();
    board.checkDesignRules(*context, [report](qicad::Result<qicad::drc::Report> result) { report->set_value(std::move(result)); });
    board.refillZones(*context, [fills](const qicad::Result<qicad::board::ZoneFillResult>& result) {
        fills->failed += result ? 0U : 1U;
        if (--fills->left == 0) {
            fills->done.set_value();
        }
    });
    context.reset();
    CHECK_EQ(described(report->get_future().get()), wanted);
    fills->done.get_future().wait();
    CHECK_EQ(fills->failed, 0U);
}
