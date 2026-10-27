#include <string>
#include <utility>

#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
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
    CHECK(board.expandTextVariables("${TITLE} ${REVISION} ${COMMENT2} ${PART} ${OWNER}", environment)
          == "Board title B Second project legacy");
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
