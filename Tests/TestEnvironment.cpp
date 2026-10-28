#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include "KiCad/Board.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/LibraryTable/Kind.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Worksheet.hpp"
#include "TestFramework.hpp"

using kicad::Board;
using kicad::Environment;
using kicad::Project;
using kicad::Schematic;
using kicad::StringMap;
using kicad::TitleBlock;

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
    CHECK(environment.resolvePath("${SUB}/a.kicad_mod") == fs::path("/work/demo/parts/a.kicad_mod"));
    CHECK(environment.resolvePath("${KIPRJMOD}/../b.kicad_pcb") == fs::path("/work/b.kicad_pcb"));
    CHECK(environment.resolvePath("${LIBS}/c.kicad_sym") == fs::path("/opt/libs/c.kicad_sym"));
    CHECK(Environment{}.resolvePath("x/./y.kicad_sch") == fs::path("x/y.kicad_sch"));
}

TEST_CASE("Environment loaders read the resolved file") {
    namespace fs = std::filesystem;
    Environment environment;
    environment.projectPath = fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pro";
    REQUIRE_OK(environment.loadBoard("full.kicad_pcb"));
    REQUIRE_OK(environment.loadSchematic("${KIPRJMOD}/full.kicad_sch"));
    REQUIRE_OK(environment.loadFootprint("full.kicad_mod"));
    REQUIRE_OK(environment.loadWorksheet("full.kicad_wks"));
    REQUIRE_OK(environment.loadLibraryTable("fp-lib-table", kicad::libraryTable::Kind::Footprint));
    CHECK(!environment.loadBoard("missing.kicad_pcb"));
}

TEST_CASE("Environment::loadImage reads PNG files and rejects others") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_load_image";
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
    CHECK(bad.error().code == kicad::ErrorCode::InvalidValue);
    fs::remove_all(directory);
}
