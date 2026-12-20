/// @file
/// Environments, and the text variables they expand.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <git2.h>

#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/LibraryTable/Kind.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Worksheet.hpp"
#include "TestFramework.hpp"

using qicad::Board;
using qicad::Environment;
using qicad::Project;
using qicad::Schematic;
using qicad::StringMap;
using qicad::TitleBlock;

namespace {

    Project projectWith(StringMap variables) {
        Project project;
        REQUIRE_OK(project.transaction("Set text variables", [&](auto& m) { m.setTextVariables(std::move(variables)); }));
        return project;
    }

    TitleBlock titleBlock() {
        TitleBlock block;
        block.title = "Board title";
        block.revision = "B";
        block.comments[2] = "Second";
        return block;
    }

}  // namespace

TEST_CASE("Project::expandTextVariables substitutes text variables and keeps unknown ones") {
    const Project project = projectWith({{"REV", "A3"}});
    CHECK(project.expandTextVariables("Batch ${REV} ${NOPE}", Environment{}) == "Batch A3 ${NOPE}");
}

TEST_CASE("Project::expandTextVariables looks in the environment's sources first") {
    const Project project = projectWith({{"TITLE", "Project"}, {"OTHER", "x"}});
    Environment environment;
    environment.textVariables = {{{"TITLE", "Item"}}};
    CHECK(project.expandTextVariables("${TITLE} ${OTHER}", environment) == "Item x");
}

TEST_CASE("Project::expandTextVariables expands nested references and values") {
    const Project project = projectWith({{"ROW", "2"}, {"CELL2", "${ROW}b"}, {"SELF", "${SELF}"}});
    CHECK(project.expandTextVariables("${CELL${ROW}}", Environment{}) == "2b");
    CHECK(project.expandTextVariables("${SELF}", Environment{}) == "${SELF}");
}

TEST_CASE("Project::expandTextVariables honours escapes") {
    const Project project = projectWith({{"REV", "A3"}});
    Environment environment;
    environment.expandEnvironmentVariables = true;
    CHECK(project.expandTextVariables("\\${REV} \\@{1+1} @{${REV}}", environment) == "${REV} @{1+1} @{A3}");
}

TEST_CASE("Project::expandTextVariables expands environment variables after text variables") {
    const Project project = projectWith({{"LIB", "project"}});
    Environment environment;
    environment.useProcessEnvironment = false;
    environment.environmentVariables = {{"LIB", "env"}, {"ROOT", "/r"}, {"DIR", "$(ROOT)/d"}, {"LOOP", "$LOOP"}};
    CHECK(project.expandTextVariables("${LIB}", environment) == "project");
    CHECK(project.expandTextVariables("${ROOT}", environment) == "${ROOT}");
    environment.expandEnvironmentVariables = true;
    CHECK(project.expandTextVariables("${LIB}:${DIR}/$ROOT-$(X)", environment) == "project:/r/d//r-$(X)");
    CHECK(project.expandTextVariables("$LOOP", environment) == "$LOOP");
}

TEST_CASE("Board::expandTextVariables looks in the title block, the project, then legacy properties") {
    Board board;
    REQUIRE_OK(board.transaction("Set title block", [](auto& m) {
        m.setTitleBlock(titleBlock());
        m.setProperties({{"REVISION", "old"}, {"OWNER", "legacy"}, {"PART", "legacy"}});
    }));
    const Project project = projectWith({{"REVISION", "project"}, {"PART", "project"}});
    Environment environment;
    environment.project = &project;
    CHECK(board.expandTextVariables("${TITLE} ${REVISION} ${COMMENT2} ${PART} ${OWNER}", environment) == "Board title B Second project legacy");
    CHECK(board.expandTextVariables("${PART}", Environment{}) == "legacy");
}

TEST_CASE("Schematic::expandTextVariables looks in the title block, then the project") {
    Schematic schematic;
    REQUIRE_OK(schematic.transaction("Set title block", [](auto& m) { m.setTitleBlock(titleBlock()); }));
    const Project project = projectWith({{"TITLE", "project"}, {"PART", "project"}});
    Environment environment;
    environment.project = &project;
    CHECK(schematic.expandTextVariables("${TITLE} ${PART}", environment) == "Board title project");
    CHECK(schematic.expandTextVariables("${PART}", Environment{}) == "${PART}");
}

TEST_CASE("Environment::resolvePath expands variables and finds relative paths from the project") {
    namespace fs = std::filesystem;
    const Project project = projectWith({{"SUB", "parts"}});
    Environment environment = project.environment();
    environment.projectPath = fs::path("/work/demo/demo.kicad_pro");
    environment.useProcessEnvironment = false;
    environment.environmentVariables["LIBS"] = "/opt/libs";
    CHECK(environment.resolvePath("${SUB}/a.kicad_mod") == test::rooted("/work/demo/parts/a.kicad_mod"));
    CHECK(environment.resolvePath("${KIPRJMOD}/../b.kicad_pcb") == test::rooted("/work/b.kicad_pcb"));
    CHECK(environment.resolvePath("${LIBS}/c.kicad_sym") == test::rooted("/opt/libs/c.kicad_sym"));
    CHECK(Environment{}.resolvePath("x/./y.kicad_sch") == fs::path("x/y.kicad_sch"));
}

TEST_CASE("Environment loaders read the resolved file") {
    namespace fs = std::filesystem;
    Environment environment;
    environment.projectPath = fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_pro";
    REQUIRE_OK(environment.loadBoard("full.kicad_pcb"));
    REQUIRE_OK(environment.loadSchematic("${KIPRJMOD}/full.kicad_sch"));
    REQUIRE_OK(environment.loadFootprint("full.kicad_mod"));
    REQUIRE_OK(environment.loadWorksheet("full.kicad_wks"));
    REQUIRE_OK(environment.loadLibraryTable("fp-lib-table", qicad::libraryTable::Kind::Footprint));
    CHECK(!environment.loadBoard("missing.kicad_pcb"));
    // An environment for showing a loaded board knows it and its file.
    const auto board = environment.loadBoard("full.kicad_pcb");
    REQUIRE_OK(board);
    const Environment shown = environment.forBoard(*board, "full.kicad_pcb");
    CHECK(shown.board == &*board);
    CHECK(shown.boardPath == fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
    CHECK(board->expandTextVariables("${FILENAME}", shown) == "full.kicad_pcb");
}

TEST_CASE("Environment::loadImage reads PNG files and rejects others") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_load_image";
    fs::create_directories(directory);
    const unsigned char png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0,    0,    0, 13, 'I', 'H', 'D', 'R', 0,   0,    0,    1,    0,    0,    0,
                                 1,    8,   0,   0,   0,    0,    0x3a, 0x7e, 0x9b, 0x55, 0, 0,  0,   10,  'I', 'D', 'A', 'T',  0x78, 0x9c, 0x63, 0x60, 0,
                                 0,    0,   2,   0,   1,    0x48, 0xaf, 0xa4, 0x71, 0,    0, 0,  0,   'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
    {
        std::ofstream(directory / "dot.png", std::ios::binary).write(reinterpret_cast<const char*>(png), sizeof png);
        std::ofstream(directory / "bad.png", std::ios::binary) << "not an image";
    }
    Environment environment;
    environment.projectPath = directory / "x.kicad_pro";
    const auto image = environment.loadImage("dot.png");
    REQUIRE_OK(image);
    CHECK(image->size() == sizeof png);
    const auto bad = environment.loadImage("bad.png");
    REQUIRE(!bad);
    CHECK(bad.error().code == qicad::ErrorCode::InvalidValue);
    fs::remove_all(directory);
}

TEST_CASE("Board::expandTextVariables supplies the board's built-in names") {
    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.boardPath = std::filesystem::path("/work/demo/demo.kicad_pcb");
    environment.projectPath = std::filesystem::path("/work/demo/demo.kicad_pro");
    environment.variant = "Lite";
    CHECK(board->expandTextVariables("${FILENAME}|${FILEPATH}|${PROJECTNAME}|${VARIANT}", environment) ==
          "demo.kicad_pcb|/work/demo/demo.kicad_pcb|demo|Lite");
    CHECK(board->expandTextVariables("x${VARIANT}x${VARIANT_DESC}x", Environment{}) == "xxx");
    CHECK(board->expandTextVariables("${PROJECTNAME}", Environment{}) == "${PROJECTNAME}");
    // A directory outside any repository has no hash.
    CHECK(board->expandTextVariables("${VCSHASH} ${VCSSHORTHASH}", environment) == "no hash no hash");
    const std::string date = board->expandTextVariables("${CURRENT_DATE}", environment);
    CHECK(date.size() == 10U);
    CHECK(date[4] == '-');
    const std::string time = board->expandTextVariables("${CURRENT_TIME_HH_MM_SS}", environment);
    CHECK(time.size() == 9U);
    CHECK(time[2] == 'h');
    CHECK(time[5] == 'm');
    CHECK(time[8] == 's');
}

TEST_CASE("Board::expandTextVariables reads the Git head commit") {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "qicad_vcs_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / ".git" / "refs" / "heads");
    std::filesystem::create_directories(root / ".git" / "objects");
    std::filesystem::create_directories(root / "board");
    std::ofstream(root / ".git" / "HEAD") << "ref: refs/heads/main\n";
    std::ofstream(root / ".git" / "refs" / "heads" / "main") << "0123456789abcdef0123456789abcdef01234567\n";
    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.projectPath = root / "board" / "demo.kicad_pro";
    CHECK(board->expandTextVariables("${VCSHASH} ${VCSSHORTHASH}", environment) == "0123456789abcdef0123456789abcdef01234567 01234567");
    // A packed ref is found too.
    std::filesystem::remove(root / ".git" / "refs" / "heads" / "main");
    std::ofstream(root / ".git" / "packed-refs") << "# pack-refs with: peeled\nfedcba9876543210fedcba9876543210fedcba98 refs/heads/main\n";
    CHECK(board->expandTextVariables("${VCSSHORTHASH}", environment) == "fedcba98");
    std::filesystem::remove_all(root);
}

namespace {

    /// Commits the working tree of `repository` as it is, at `when`, to
    /// `ref` with `parents`.
    git_oid commitTo(git_repository* repository, const char* message, git_time_t when, const char* ref, const std::vector<git_oid>& parentIds) {
        git_index* index = nullptr;
        git_repository_index(&index, repository);
        git_index_add_all(index, nullptr, 0, nullptr, nullptr);
        git_index_update_all(index, nullptr, nullptr, nullptr);
        git_index_write(index);
        git_oid treeId;
        git_index_write_tree(&treeId, index);
        git_index_free(index);
        git_tree* tree = nullptr;
        git_tree_lookup(&tree, repository, &treeId);
        git_signature* author = nullptr;
        git_signature* committer = nullptr;
        git_signature_new(&author, "Ada Author", "ada@example.com", when, 0);
        git_signature_new(&committer, "Cy Committer", "cy@example.com", when, 0);
        std::vector<git_commit*> parents;
        for (const git_oid& parentId : parentIds) {
            git_commit* parent = nullptr;
            REQUIRE(git_commit_lookup(&parent, repository, &parentId) == 0);
            parents.push_back(parent);
        }
        std::vector<const git_commit*> constParents(parents.begin(), parents.end());
        git_oid id;
        REQUIRE(git_commit_create(&id, repository, ref, author, committer, nullptr, message, tree, constParents.size(), constParents.data()) == 0);
        for (git_commit* parent : parents) {
            git_commit_free(parent);
        }
        git_signature_free(author);
        git_signature_free(committer);
        git_tree_free(tree);
        return id;
    }

    /// Commits the working tree of `repository` as it is, at `when`, on top
    /// of its head.
    git_oid commitAll(git_repository* repository, const char* message, git_time_t when) {
        git_oid head;
        const bool hasHead = git_reference_name_to_id(&head, repository, "HEAD") == 0;
        return commitTo(repository, message, when, "HEAD", hasHead ? std::vector{head} : std::vector<git_oid>{});
    }

    std::string hexOf(const git_oid& id) {
        char buffer[GIT_OID_MAX_HEXSIZE + 1] = {};
        git_oid_tostr(buffer, sizeof buffer, &id);
        return buffer;
    }

    void lightweightTag(git_repository* repository, const char* name, const git_oid& commit) {
        git_object* target = nullptr;
        git_object_lookup(&target, repository, &commit, GIT_OBJECT_COMMIT);
        git_oid id;
        git_tag_create_lightweight(&id, repository, name, target, 0);
        git_object_free(target);
    }

}  // namespace

TEST_CASE("Board::expandTextVariables finds the history of a file no longer at the head") {
    git_libgit2_init();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "qicad_vcs_removed_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    git_repository* repository = nullptr;
    REQUIRE(git_repository_init(&repository, root.string().c_str(), 0) == 0);
    std::ofstream(root / "gone.txt") << "a\n";
    std::ofstream(root / "kept.txt") << "a\n";
    const git_oid first = commitAll(repository, "first", 86400 * 10957);
    std::filesystem::remove(root / "gone.txt");
    commitAll(repository, "second", 86400 * 10958);
    git_repository_free(repository);
    char firstHex[GIT_OID_MAX_HEXSIZE + 1] = {};
    git_oid_tostr(firstHex, sizeof firstHex, &first);
    std::ofstream(root / "untracked.txt") << "new\n";
    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.projectPath = root / "demo.kicad_pro";
    CHECK(board->expandTextVariables("@{vcsfileidentifier(\"gone.txt\")} @{vcsfileidentifier(\"untracked.txt\")}", environment) ==
          std::string(firstHex) + " <unknown>");
    std::filesystem::remove_all(root);
}

TEST_CASE("Board::expandTextVariables reports the repository in arithmetic markup") {
    git_libgit2_init();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "qicad_vcs_functions_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "board");
    git_repository* repository = nullptr;
    git_repository_init_options init;
    git_repository_init_options_init(&init, GIT_REPOSITORY_INIT_OPTIONS_VERSION);
    init.initial_head = "main";
    REQUIRE(git_repository_init_ext(&repository, root.string().c_str(), &init) == 0);
    std::ofstream(root / "board" / "demo.kicad_pcb") << "one\n";
    std::ofstream(root / "notes.txt") << "a\n";
    const git_oid first = commitAll(repository, "first", 86400 * 10957);
    // An annotated tag on the first commit, and a lightweight one later.
    git_object* tagged = nullptr;
    git_object_lookup(&tagged, repository, &first, GIT_OBJECT_COMMIT);
    git_signature* tagger = nullptr;
    git_signature_new(&tagger, "Ada Author", "ada@example.com", 86400 * 10957, 0);
    git_oid tagId;
    git_tag_create(&tagId, repository, "v1.0", tagged, tagger, "release", 0);
    git_signature_free(tagger);
    git_object_free(tagged);
    std::ofstream(root / "notes.txt") << "b\n";
    commitAll(repository, "second", 86400 * 10958);
    std::ofstream(root / "notes.txt") << "c\n";
    const git_oid third = commitAll(repository, "third", 86400 * 10959);
    git_object* latest = nullptr;
    git_object_lookup(&latest, repository, &third, GIT_OBJECT_COMMIT);
    git_oid lightId;
    git_tag_create_lightweight(&lightId, repository, "nightly", latest, 0);
    git_object_free(latest);
    char firstHex[GIT_OID_MAX_HEXSIZE + 1] = {};
    git_oid_tostr(firstHex, sizeof firstHex, &first);
    char thirdHex[GIT_OID_MAX_HEXSIZE + 1] = {};
    git_oid_tostr(thirdHex, sizeof thirdHex, &third);
    git_repository_free(repository);

    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.projectPath = root / "board" / "demo.kicad_pro";
    const auto shown = [&](const char* text) { return board->expandTextVariables(text, environment); };
    CHECK(shown("@{vcsidentifier()}") == thirdHex);
    CHECK(shown("@{vcsidentifier(7)} @{vcsbranch()}") == std::string(thirdHex).substr(0, 7) + " main");
    CHECK(shown("@{vcsauthor()} <@{vcsauthoremail()}> @{vcscommitter()} <@{vcscommitteremail()}>") ==
          "Ada Author <ada@example.com> Cy Committer <cy@example.com>");
    // Commit dates are whole epoch days, with no time zone.
    CHECK(shown("@{vcscommitdate()} @{vcscommitdate(\"US\")} @{vcsfilecommitdate(\"demo.kicad_pcb\")}") == "2000-01-03 01/03/2000 2000-01-01");
    CHECK(shown("@{vcsnearestlabel(\"v[[:digit:]]*\", 1)} @{vcsnearestlabel(\"[!v]*\", 1)} @{vcsnearestlabel(\"V*\", 1)}") == "v1.0 nightly <unknown>");
    CHECK(shown("@{vcsidentifier(0)} @{vcsidentifier(5.9)} @{vcsidentifier(99)}") ==
          std::string(thirdHex).substr(0, 4) + " " + std::string(thirdHex).substr(0, 5) + " " + thirdHex);
    CHECK(shown("@{vcsnearestlabel()} @{vcslabeldistance()} @{vcsnearestlabel(\"\", 1)} @{vcslabeldistance(\"\", 1)}") == "v1.0 2 nightly 0");
    CHECK(shown("@{vcsnearestlabel(\"x*\")}") == "<unknown>");
    // A file's last change, relative to the project's directory.
    CHECK(shown("@{vcsfileidentifier(\"demo.kicad_pcb\")} @{vcsfileauthor(\"../notes.txt\")}") == std::string(firstHex) + " Ada Author");
    CHECK(shown("@{vcsfileidentifier(\"../notes.txt\", 4)}") == std::string(thirdHex).substr(0, 4));
    CHECK(shown("@{vcsfileauthor(\"missing.txt\")}") == "<unknown>");
    // A directory has the history of its tree.
    CHECK(shown("@{vcsfileidentifier(\".\")}") == std::string(firstHex));
    CHECK(shown("@{vcsdirty()} [@{vcsdirtysuffix()}]") == "0 []");
    std::ofstream(root / "untracked.txt") << "new\n";
    CHECK(shown("@{vcsdirty()} @{vcsdirty(1)} [@{vcsdirtysuffix(\"+\", 1)}]") == "0 1 [+]");
    std::ofstream(root / "notes.txt") << "changed\n";
    CHECK(shown("@{vcsdirty()} [@{vcsdirtysuffix()}]") == "1 [-dirty]");
    // Without a repository there is nothing to report.
    environment.projectPath = std::filesystem::temp_directory_path() / "qicad_no_repository" / "demo.kicad_pro";
    CHECK(shown("@{vcsauthor()} @{vcsdirty()}") == "<unknown> <unknown>");
    std::filesystem::remove_all(root);
}

TEST_CASE("Board::expandTextVariables resolves footprint cross-references") {
    const auto board = Board::parse(
        "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (31 \"B.Cu\" signal))\n"
        "  (footprint \"Lib:R\" (layer \"F.Cu\") (uuid \"aaaaaaaa-0000-0000-0000-000000000001\") (at 0 0)\n"
        "    (property \"Reference\" \"R1\" (at 0 0) (layer \"F.Cu\")) (property \"Value\" \"10k\" (at 0 0) (layer \"F.Cu\"))\n"
        "    (property \"Note\" \"on ${LAYER}\" (at 0 0) (layer \"F.Cu\")) (property \"Self\" \"${R1:Self}\" (at 0 0) (layer \"F.Cu\")))\n"
        "  (footprint \"Lib:C\" (layer \"B.Cu\") (at 0 0 270)\n"
        "    (property \"Reference\" \"r1\" (at 0 0) (layer \"B.Cu\")) (property \"Value\" \"1u\" (at 0 0) (layer \"B.Cu\"))))");
    REQUIRE_OK(board);
    const Environment environment;
    // By reference without regard to case, the first footprint winning; by UUID.
    CHECK(board->expandTextVariables("${R1:VALUE} ${r1:Value} ${aaaaaaaa-0000-0000-0000-000000000001:FOOTPRINT_NAME}", environment) ==
          "10k 10k R");
    // A field is shown in its own footprint's context.
    CHECK(board->expandTextVariables("${R1:Note} ${R1:PROPERTY.Library_Link}", environment) == "on F.Cu Lib:R");
    // Unknown targets and members, and self-reference, stay unresolved.
    CHECK(board->expandTextVariables("${R9:VALUE} ${r1:NOPE}", environment) == "<Unresolved: R9:VALUE> <Unresolved: r1:NOPE>");
    // By UUID, the marker names the footprint's reference.
    CHECK(board->expandTextVariables("${aaaaaaaa-0000-0000-0000-000000000001:NOPE}", environment) == "<Unresolved: R1:NOPE>");
    CHECK(board->expandTextVariables("${R1:Self}", environment).find("${R1:Self}") != std::string::npos);
}

TEST_CASE("Board::expandTextVariables describes the selected variant and counts drills") {
    const auto board = Board::parse(
        "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (31 \"B.Cu\" signal))\n"
        "  (variants (variant (name \"Lite\") (description \"Cut down\")) (variant (name \"Bare\")))\n"
        "  (via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\"))\n"
        "  (via (at 1 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\"))\n"
        "  (via (at 2 0) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\"))\n"
        "  (via (at 2 0) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\")))");
    REQUIRE_OK(board);
    Environment environment;
    environment.variant = "lite";
    CHECK(board->expandTextVariables("${VARIANT_DESC}", environment) == "Cut down");
    environment.variant = "Bare";
    CHECK(board->expandTextVariables("x${VARIANT_DESC}x", environment) == "xx");
    CHECK(board->expandTextVariables("${DRILL_OPERATIONS} ${DRILL_SITES} ${DRILL_GROUPS}", environment) == "4 3 2");
    // The board is written back with its variants as read.
    const auto written = board->serialize();
    REQUIRE_OK(written);
    CHECK(written->find("Cut down") != std::string::npos);
}

TEST_CASE("Board::expandTextVariables calculates arithmetic markup") {
    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.textVariables = {{{"N", "4"}, {"W", "0.25"}}};
    const auto shown = [&](const std::string& text) { return board->expandTextVariables(text, environment); };
    CHECK(shown("@{${N} * 2 + 1}") == "9");
    CHECK(shown("@{${W} * 3}") == "0.75");
    CHECK(shown("@{2 ^ 3 ^ 2} @{-2 ^ 2} @{7 % 4} @{1 + 2 < 4}") == "512 -4 3 1");
    CHECK(shown("@{1in} @{10mil + 1mm} @{90deg}") == "25.4 1.254 90");
    CHECK(shown("@{'R' + ${N}} @{upper(\"ab\")} @{concat(1, \"-\", 2)}") == "R4 AB 1-2");
    CHECK(shown("@{round(3.14159, 2)} @{fixed(2)} @{currency(3.5)} @{if(${N} > 3, \"big\", \"small\")}") == "3.14 2.00 $3.50 big");
    CHECK(shown("@{max(1, 5, 3)} @{avg(2, 4)} @{shunt(100, 100)} @{db(100)}") == "5 3 50 20");
    CHECK(shown("@{replace(\"a-b-c\", \"-\", \"+\")} @{afterlast(\"x.y.z\", \".\")}") == "a+b+c z");
    CHECK(shown("@{dateformat(0)} @{weekdayname(0)} @{datestring(\"2000-01-01\")}") == "1970-01-01 Thursday 10957");
    // A failure leaves the markup, its references expanded; an escape is literal.
    CHECK(shown("@{1 / 0} @{nope(1)} @{${N} +}") == "@{1 / 0} @{nope(1)} @{4 +}");
    CHECK(shown("\\@{1 + 1}") == "@{1 + 1}");
    // Case mapping is Unicode's, the same on every host.
    CHECK(shown("@{upper(\"straße é\")} @{lower(\"ÀÉΣ\")}") == "STRASSE É àéς");
    // Time and delay suffixes leave the number as written.
    CHECK(shown("@{1ps} @{2fs} @{3ps/mm} @{4ps/in}") == "1 2 3 4");
    // Text equality is byte-wise; numeric text compares as a number;
    // ordering text fails.
    CHECK(shown("@{\"a\" == \"a\"} @{\"a\" == \"A\"} @{\"1.0\" == 1} @{\"b\" > \"a\"}") == "1 0 1 @{\"b\" > \"a\"}");
    CHECK(shown("@{\"a\\x41\\x\\q\\'\"}") == "aA\\x\\q'");
    CHECK(shown("@{enearest(4.6)} @{enearest(4600, \"E6\")} @{eup(4.7)} @{edown(1)} @{eup(9.5, \"E12\")} @{enearest(0.0123)}") ==
          "4.7 4700 5.1 0.91 10 0.012");
    CHECK(shown("@{beforefirst(\"a.b\", \"x\")}|@{afterlast(\"a.b\", \"x\")}|@{afterfirst(\"a b\", \"\")}") == "a.b||b");
    CHECK(shown("@{dateformat(10957, \"US\")} @{dateformat(10957, \"eu\")} @{dateformat(10957, \"long\")} @{dateformat(10957, \"short\")}") ==
          "01/01/2000 01/01/2000 January 1, 2000 Jan 1, 2000");
    CHECK(shown("@{dateformat(10957, \"CN\")} @{dateformat(10957, \"kr\")}") == "2000年01月01日 2000년 01월 01일");
    CHECK(shown("@{datestring(\"20000101\")} @{datestring(\"2000\")} @{datestring(\"2000.2\")} @{datestring(\"2000年1月1日\")}") ==
          "10957 10957 10988 10957");
    CHECK(shown("@{datestring(\"02/01/2000\")} @{datestring(\"13/01/2000\")} @{datestring(\"2000/02/30\")}") ==
          "10988 10969 @{datestring(\"2000/02/30\")}");
    // Unknown and wrongly cased date styles are ISO; parts need no padding.
    CHECK(shown("@{dateformat(10957, \"Us\")} @{dateformat(10957, \"cn\")} @{datestring(\" 2000-1-2\")}") == "2000-01-01 2000年01月01日 10958");
    // Only complete decimal literals are numbers.
    CHECK(shown("@{\"1e3\" == 1000} @{\"1e3\" * 1} @{\" 1\" * 1} @{\"1mm\" * 1} @{if(\"x\", 1, 2)}") ==
          "1 1000 @{\" 1\" * 1} @{\"1mm\" * 1} @{if(\"x\", 1, 2)}");
    CHECK(shown("@{round(1234, -2)} @{round(2.5)} @{currency(-3.5)} @{-7 % 3} @{fixed(1, -1)}") == "1200 3 $-3.50 -1 @{fixed(1, -1)}");
    CHECK(shown("@{enearest(4.6, \"e6\")} @{enearest(4.6, 24)} @{enearest(4.6, \"e24 \")}") == "4.7 @{enearest(4.6, 24)} @{enearest(4.6, \"e24 \")}");
    // A project expansion, as for paths, does not calculate.
    const Project project = projectWith({});
    CHECK(project.expandTextVariables("@{1 + 1}", Environment{}) == "@{1 + 1}");
}

namespace {

    /// A fresh repository at a new directory `name` under the temporary
    /// directory.
    std::pair<std::filesystem::path, git_repository*> freshRepository(const char* name) {
        git_libgit2_init();
        const std::filesystem::path root = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        git_repository* repository = nullptr;
        REQUIRE(git_repository_init(&repository, root.string().c_str(), 0) == 0);
        return {root, repository};
    }

}  // namespace

TEST_CASE("Board::expandTextVariables walks merged history in time order") {
    // A changes nothing yet; B, on the main line, changes y; C, on a newer
    // side branch from A, changes x; M merges them.
    auto [root, repository] = freshRepository("qicad_vcs_merge_test");
    std::ofstream(root / "x.txt") << "a\n";
    std::ofstream(root / "y.txt") << "1\n";
    const git_oid a = commitAll(repository, "A", 86400 * 10957);
    git_object* tagged = nullptr;
    git_object_lookup(&tagged, repository, &a, GIT_OBJECT_COMMIT);
    git_signature* tagger = nullptr;
    git_signature_new(&tagger, "Ada Author", "ada@example.com", 86400 * 10957, 0);
    git_oid tagId;
    git_tag_create(&tagId, repository, "v1", tagged, tagger, "release", 0);
    git_signature_free(tagger);
    git_object_free(tagged);
    std::ofstream(root / "y.txt") << "2\n";
    const git_oid b = commitAll(repository, "B", 86400 * 10958);
    std::ofstream(root / "x.txt") << "b\n";
    std::ofstream(root / "y.txt") << "1\n";
    const git_oid c = commitTo(repository, "C", 86400 * 10961, "refs/heads/side", {a});
    std::ofstream(root / "y.txt") << "2\n";
    const git_oid m = commitTo(repository, "M", 86400 * 10962, "HEAD", {b, c});
    // Several lightweight tags on the merge.
    for (const char* name : {"m-tag", "a-tag", "z-tag"}) {
        lightweightTag(repository, name, m);
    }
    // Of those, the last the library lists is the one reported.
    git_strarray names{};
    REQUIRE(git_tag_list_match(&names, "*", repository) == 0);
    std::string lastOnMerge;
    for (std::size_t i = 0; i < names.count; ++i) {
        if (std::string(names.strings[i]) != "v1") {
            lastOnMerge = names.strings[i];
        }
    }
    git_strarray_dispose(&names);
    git_repository_free(repository);

    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.projectPath = root / "demo.kicad_pro";
    const auto shown = [&](const char* text) { return board->expandTextVariables(text, environment); };
    // x's current copy came in with C, the next commit met after M.
    CHECK(shown("@{vcsfileidentifier(\"x.txt\")}") == hexOf(c));
    // y's copy matches B's, but C, met before B, has the older copy, so the
    // run ends at M: the walk is in time order, not first-parent.
    CHECK(shown("@{vcsfileidentifier(\"y.txt\")}") == hexOf(m));
    // The annotated tag on A, past M, C and B.
    CHECK(shown("@{vcsnearestlabel()} @{vcslabeldistance()}") == "v1 3");
    CHECK(shown("@{vcsnearestlabel(\"*\", 1)} @{vcslabeldistance(\"*\", 1)}") == lastOnMerge + " 0");
    CHECK(shown("@{vcsnearestlabel(\"[am]-*\", 1)}") == (lastOnMerge == "z-tag" ? std::string("m-tag") : lastOnMerge));
    std::filesystem::remove_all(root);
}

TEST_CASE("Board::expandTextVariables keeps what history it found before a gap") {
    // Three commits with the same file, its copy unchanged since A.
    auto [root, repository] = freshRepository("qicad_vcs_shallow_test");
    std::ofstream(root / "x.txt") << "a\n";
    const git_oid a = commitAll(repository, "A", 86400 * 10957);
    std::ofstream(root / "y.txt") << "1\n";
    const git_oid b = commitAll(repository, "B", 86400 * 10958);
    std::ofstream(root / "y.txt") << "2\n";
    const git_oid c = commitAll(repository, "C", 86400 * 10959);
    git_repository_free(repository);
    const auto board = Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal)))");
    REQUIRE_OK(board);
    Environment environment;
    environment.projectPath = root / "demo.kicad_pro";
    const auto shown = [&](const char* text) { return board->expandTextVariables(text, environment); };
    REQUIRE(shown("@{vcsfileidentifier(\"x.txt\")}") == hexOf(a));
    // A shallow clone whose history stops at B: B is the oldest found.
    const std::string aHex = hexOf(a);
    const std::filesystem::path object = root / ".git" / "objects" / aHex.substr(0, 2) / aHex.substr(2);
    REQUIRE(std::filesystem::exists(object));
    std::filesystem::rename(object, root / "a.object");
    std::ofstream(root / ".git" / "shallow", std::ios::binary) << hexOf(b) << "\n";
    CHECK(shown("@{vcsfileidentifier(\"x.txt\")} @{vcsidentifier()}") == hexOf(b) + " " + hexOf(c));
    // Without the shallow boundary, A's commit is simply missing; what was
    // found before it is kept rather than lost.
    std::filesystem::remove(root / ".git" / "shallow");
    CHECK(shown("@{vcsfileidentifier(\"x.txt\")}") == hexOf(b));
    std::filesystem::remove_all(root);
}

TEST_CASE("Environment: KIPRJMOD is the project's directory, whatever the process environment says") {
    namespace fs = std::filesystem;
    const char* saved = std::getenv("KIPRJMOD");
    const std::optional<std::string> before = saved ? std::optional<std::string>(saved) : std::nullopt;
#if defined(_WIN32)
    _putenv_s("KIPRJMOD", "/elsewhere");
#else
    setenv("KIPRJMOD", "/elsewhere", 1);
#endif
    Environment environment;
    environment.projectPath = fs::path("/work/demo/demo.kicad_pro");
    environment.useProcessEnvironment = true;
    const fs::path resolved = environment.resolvePath("${KIPRJMOD}/b.kicad_sch");
    // Set explicitly, it wins.
    environment.environmentVariables["KIPRJMOD"] = "/chosen";
    const fs::path chosen = environment.resolvePath("${KIPRJMOD}/b.kicad_sch");
#if defined(_WIN32)
    _putenv_s("KIPRJMOD", before ? before->c_str() : "");
#else
    if (before) {
        setenv("KIPRJMOD", before->c_str(), 1);
    } else {
        unsetenv("KIPRJMOD");
    }
#endif
    CHECK(resolved == test::rooted("/work/demo/b.kicad_sch"));
    CHECK(chosen == test::rooted("/chosen/b.kicad_sch"));
}
