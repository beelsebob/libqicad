/// @file
/// Page numbers: how missing and repeated ones are repaired, and
/// Schematic::renumberPages(), which saves that.
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/PageNumbers.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::schematic::PageNumberChange;
    using qicad::schematic::PageNumberReport;
    using qicad::schematic::SheetItem;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    const std::string rootUuid = "a0000000-0000-4000-8000-000000000001";
    const std::string rootPath = "/" + rootUuid;

    /// The UUID of the sheet symbol tests call `n`.
    std::string id(int n) {
        return "b0000000-0000-4000-8000-0000000000" + std::to_string(10 + n);
    }

    /// A sheet symbol placing `file`, named `S` and `n`, at (n * 10, 10), or at `x`.
    /// `records` are its uses: the path it is on and its page, if it has one.
    std::string sheet(int n, const std::string& file, const std::vector<std::pair<std::string, std::optional<std::string>>>& records,
                      const std::string& project = "demo", std::optional<int> x = std::nullopt) {
        std::string out = "(sheet (at " + std::to_string(x.value_or(n * 10)) + " 10) (size 5 5) (uuid \"" + id(n) + "\") (property \"Sheetname\" \"S" +
                          std::to_string(n) + "\" (at 10 9 0) " + effects + ") (property \"Sheetfile\" \"" + file + "\" (at 10 21 0) " + effects + ")";
        if (!records.empty()) {
            out += " (instances (project \"" + project + "\"";
            for (const auto& [path, page] : records) {
                out += " (path \"" + path + "\"" + (page ? " (page \"" + *page + "\")" : std::string()) + ")";
            }
            out += "))";
        }
        return out + ")";
    }

    qicad::Schematic parsed(const std::string& items, const std::string& uuid = rootUuid, int version = 20261130) {
        auto result = qicad::Schematic::parse(
            "(kicad_sch (version " + std::to_string(version) + ") (generator \"test\") (uuid \"" + uuid + "\") (paper \"A4\") (lib_symbols)" + items + ")",
            qicad::ReadOptions{.projectName = "demo"});
        REQUIRE_OK(result);
        return std::move(result->value);
    }

    /// `(sheet_instances ...)` with the page of the schematic itself.
    std::string ownPage(const std::string& page) {
        return "(sheet_instances (path \"/\" (page \"" + page + "\")))";
    }

    /// For a project `demo` with the files given, none of which is on disk.
    qicad::Environment environment(std::vector<std::pair<std::string, qicad::Schematic>> files = {}) {
        qicad::Environment out;
        out.projectPath = fs::temp_directory_path() / "qicad_page_number_test" / "demo.kicad_pro";
        out.schematicCache = std::make_shared<qicad::SchematicCache>();
        files.emplace_back("leaf.kicad_sch", parsed("", "a0000000-0000-4000-8000-000000000009"));
        for (auto& [file, schematic] : files) {
            out.schematicCache->set(out.projectPath->parent_path() / file, std::make_shared<const qicad::Schematic>(std::move(schematic)));
        }
        return out;
    }

    /// Each page's path and number as plots, ERC and netlists have it.
    std::vector<std::string> numbered(const qicad::Schematic& schematic, const qicad::Environment& environment) {
        std::vector<std::string> out;
        for (const auto& page : qicad::detail::schematicPages(schematic, environment)) {
            out.push_back(page.sheetPath + " " + page.sheet.page.value_or("none"));
        }
        return out;
    }

    std::vector<std::string> changesOf(const PageNumberReport& report) {
        std::vector<std::string> out;
        for (const PageNumberChange& change : report.changes) {
            out.push_back(change.sheetName + " " + change.before.value_or("none") + " -> " + change.after);
        }
        return out;
    }

    using Lines = std::vector<std::string>;

}  // namespace

TEST_CASE("page numbers: missing and repeated ones are repaired") {
    const auto environment = ::environment();
    const auto root = [](const std::vector<std::optional<std::string>>& pages, const std::string& own) {
        std::string items;
        for (std::size_t n = 0; n < pages.size(); ++n) {
            items += sheet(static_cast<int>(n) + 1, "leaf.kicad_sch", {{rootPath, pages[n]}});
        }
        return parsed(items + own);
    };
    // With none at all, from 1, the root first.
    CHECK((numbered(root({std::nullopt, std::nullopt}, ""), environment) == Lines{"/ 1", "/S1/ 2", "/S2/ 3"}));
    // The first with a number keeps it, and those without come after them all.
    CHECK((numbered(root({"", "1", "1"}, ownPage("1")), environment) == Lines{"/ 1", "/S2/ 2", "/S3/ 3", "/S1/ 4"}));
    CHECK((numbered(root({std::nullopt, "2"}, ownPage("1")), environment) == Lines{"/ 1", "/S2/ 2", "/S1/ 3"}));
    // A gap is filled, and one that is no number is kept but takes none.
    CHECK((numbered(root({"A", "7", "A"}, ownPage("2")), environment) == Lines{"/ 2", "/S3/ 1", "/S2/ 7", "/S1/ A"}));
    // They are taken by the numbers they have, so repeated 2s before a repeated
    // 5, which is first on the sheet.
    CHECK((numbered(root({"5", "5", "2", "2"}, ownPage("1")), environment) == Lines{"/ 1", "/S3/ 2", "/S4/ 3", "/S2/ 4", "/S1/ 5"}));
    // Those with none come after numbers, and before what is no number.
    CHECK((numbered(root({"A", "A", "", "3", "3"}, ownPage("1")), environment) == Lines{"/ 1", "/S5/ 2", "/S4/ 3", "/S3/ 4", "/S2/ 5", "/S1/ A"}));
    // Two that are one number are in the order of their spelling, not of their
    // places: plotted, in the project's order, and for which is repaired first.
    CHECK((numbered(root({"2", "02"}, ownPage("1")), environment) == Lines{"/ 1", "/S2/ 02", "/S1/ 2"}));
    CHECK((numbered(root({"x1", "x01"}, ownPage("1")), environment) == Lines{"/ 1", "/S2/ x01", "/S1/ x1"}));
    const auto ordered = qicad::detail::byPageNumber(qicad::detail::schematicPages(root({"2", "02"}, ownPage("1")), environment));
    REQUIRE(ordered.size() == 3);
    CHECK_EQ(ordered[1].sheetPath, std::string("/S2/"));
    CHECK((numbered(root({"7", "7", "07", "07"}, ownPage("1")), environment) == Lines{"/ 1", "/S4/ 2", "/S2/ 3", "/S3/ 07", "/S1/ 7"}));
    // Numbers are compared as they are written.
    CHECK((numbered(root({"01", "1 "}, ownPage("1")), environment) == Lines{"/ 1", "/S1/ 01", "/S2/ 1 "}));

    // The sheets are taken by X, not as they are in the file; only the plotter's
    // order then follows the numbers.
    const auto reversed = parsed(sheet(1, "leaf.kicad_sch", {{rootPath, "2"}}, "demo", 90) + sheet(2, "leaf.kicad_sch", {{rootPath, "2"}}) + ownPage("1"));
    CHECK((numbered(reversed, environment) == Lines{"/ 1", "/S2/ 2", "/S1/ 3"}));
    // What is recorded is still what hierarchy() has.
    const auto recorded = reversed.hierarchy(environment);
    CHECK(recorded.children[0]->page == "2");
    CHECK(recorded.children[1]->page == "2");
}

TEST_CASE("page numbers: saved in the files of the sheets placing them") {
    const std::string path1 = rootPath + "/" + id(1);
    const std::string path2 = rootPath + "/" + id(2);
    const std::string path3 = rootPath + "/" + id(3);
    // S1 and S2 are one file, placing S4 and S5; S3 is as it should be, and its
    // file, which places S6, too.
    const auto middle = [&] {
        return parsed(sheet(4, "leaf.kicad_sch", {{path1, "3"}, {path2, "3"}}) + sheet(5, "leaf.kicad_sch", {{path1, "8"}}),
                      "a0000000-0000-4000-8000-000000000002");
    };
    const auto other = [&] {
        return parsed(sheet(6, "leaf.kicad_sch", {{path3, "9"}}), "a0000000-0000-4000-8000-000000000003");
    };
    const qicad::Environment where = environment({{"middle.kicad_sch", middle()}, {"other.kicad_sch", other()}});
    const fs::path directory = where.projectPath->parent_path();
    qicad::Schematic root =
        parsed(sheet(1, "middle.kicad_sch", {{rootPath, "2"}}) + sheet(2, "middle.kicad_sch", {}) + sheet(3, "other.kicad_sch", {{rootPath, "7"}}));
    const Lines before = numbered(root, where);
    const auto report = root.renumberPages(where);
    REQUIRE_OK(report);
    CHECK(report->warnings.empty());
    CHECK((changesOf(*report) == Lines{"/ none -> 4", "/S2/ none -> 5", "/S2/S4/ 3 -> 1", "/S2/S5/ none -> 6"}));
    CHECK(report->changes[2].sheetPath == path2 + "/" + id(4));

    // S4's second 3 comes first, so takes the 1 that the root, with none, does not
    // have.  The numbers saved are those shown before, and are then all there.
    CHECK(numbered(root, where) == before);
    const auto recorded = root.hierarchy(where);
    CHECK(recorded.page == "4");
    CHECK(recorded.children[1]->page == "5");
    CHECK(recorded.children[1]->children[0]->page == "1");
    CHECK(recorded.children[0]->children[0]->page == "3");
    REQUIRE(root.sheetInstances().size() == 1);
    CHECK(root.sheetInstances()[0].path == "/");

    // Only the file that changes is copied, with both its uses.
    REQUIRE(report->sheets.size() == 1);
    CHECK(report->sheets[0].path == directory / "middle.kicad_sch");
    const auto& shared = qicad::get<SheetItem>(report->sheets[0].schematic->items()[1]);
    REQUIRE(shared.instances.size() == 1);
    CHECK(shared.instances[0].name == "demo");
    REQUIRE(shared.instances[0].paths.size() == 2);
    CHECK(shared.instances[0].paths[0].page == "8");
    CHECK(shared.instances[0].paths[1].path == path2);
    CHECK(shared.instances[0].paths[1].page == "6");
    CHECK(root.undoName() == "Renumber pages");

    // A second time there is nothing to do.
    const auto again = root.renumberPages(where);
    REQUIRE_OK(again);
    CHECK(again->changes.empty());
    CHECK(again->sheets.empty());

    // Undoing it is one step, and is of this schematic alone.
    REQUIRE(root.undo());
    CHECK(!root.canUndo());
    CHECK(root.sheetInstances().empty());

    // One sheet that cannot be read stops it all.
    qicad::Schematic broken = parsed(sheet(1, "leaf.kicad_sch", {}) + sheet(2, "missing.kicad_sch", {}));
    CHECK(!broken.renumberPages(where));
    CHECK(!broken.canUndo());
}

TEST_CASE("page numbers: what else the files record is kept") {
    const qicad::Environment where = environment();
    const auto record = [](const qicad::Schematic& schematic, std::size_t item) {
        return qicad::get<SheetItem>(schematic.items()[item]).instances;
    };
    {
        // Another project's number is read, and is left to it.
        qicad::Schematic root =
            parsed(sheet(1, "leaf.kicad_sch", {{rootPath, "2"}}, "other") + sheet(2, "leaf.kicad_sch", {{rootPath, "2"}}, "other") + ownPage("1"));
        const auto report = root.renumberPages(where);
        REQUIRE_OK(report);
        CHECK((changesOf(*report) == Lines{"/S2/ 2 -> 3"}));
        CHECK(record(root, 0).size() == 1);
        const auto changed = record(root, 1);
        REQUIRE(changed.size() == 2);
        CHECK(changed[0].paths[0].page == "2");
        CHECK(changed[1].name == "demo");
        CHECK(changed[1].paths[0].page == "3");
    }
    {
        // One sheet symbol copied with its UUID is one use, with one number.
        qicad::Schematic root = parsed(sheet(1, "leaf.kicad_sch", {}) + sheet(1, "leaf.kicad_sch", {}, "demo", 50) + sheet(2, "leaf.kicad_sch", {}));
        const auto report = root.renumberPages(where);
        REQUIRE_OK(report);
        CHECK((changesOf(*report) == Lines{"/ none -> 1", "/S1/ none -> 2", "/S2/ none -> 3"}));
    }
    {
        // An older file has all the numbers at its root: those of the sheets in
        // other files stay there.
        const qicad::Environment below =
            environment({{"middle.kicad_sch", parsed(sheet(4, "leaf.kicad_sch", {}), "a0000000-0000-4000-8000-000000000002", 20211123)}});
        const auto old = [&](const std::string& page) {
            return parsed(sheet(1, "middle.kicad_sch", {}) + "(sheet_instances (path \"/\" (page \"1\")) (path \"/" + id(1) + "\" (page \"" + page +
                              "\")) (path \"/" + id(1) + "/" + id(4) + "\" (page \"3\")))",
                          rootUuid, 20211123);
        };
        qicad::Schematic sound = old("2");
        CHECK((numbered(sound, below) == Lines{"/ 1", "/S1/ 2", "/S1/S4/ 3"}));
        const auto nothing = sound.renumberPages(below);
        REQUIRE_OK(nothing);
        CHECK(nothing->changes.empty());
        qicad::Schematic repeated = old("1");
        const auto report = repeated.renumberPages(below);
        REQUIRE_OK(report);
        CHECK((changesOf(*report) == Lines{"/S1/ 1 -> 2"}));
        const auto changed = record(repeated, 0);
        REQUIRE(changed.size() == 1);
        REQUIRE(changed[0].paths.size() == 1);
        CHECK(changed[0].paths[0].path == rootPath);
        CHECK(changed[0].paths[0].page == "2");
    }
}

TEST_CASE("page numbers: across a project's top-level sheets") {
    const std::string otherUuid = "a0000000-0000-4000-8000-000000000005";
    const std::string listedUuid = "a0000000-0000-4000-8000-000000000006";
    const auto project = [&](const std::string& uuid) {
        auto out =
            qicad::Project::parse(R"({"schematic": {"top_level_sheets": [{"uuid": ")" + rootUuid + R"(", "name": "A", "filename": "a.kicad_sch"}, {"uuid": ")" +
                                  uuid + R"(", "name": "B", "filename": "b.kicad_sch"}]}})");
        REQUIRE_OK(out);
        return std::move(*out);
    };
    const auto other = [&](const std::string& path, const std::string& page) {
        return parsed(sheet(2, "leaf.kicad_sch", {{path, page}}) + ownPage("1"), otherUuid);
    };
    {
        // Each file has numbers of its own, so B's are repeated.
        const qicad::Project settings = project(otherUuid);
        qicad::Environment where = environment({{"b.kicad_sch", other("/" + otherUuid, "2")}});
        where.project = &settings;
        where.schematicPath = where.projectPath->parent_path() / "a.kicad_sch";
        qicad::Schematic root = parsed(sheet(1, "leaf.kicad_sch", {{rootPath, "2"}}) + ownPage("1"));
        const auto report = root.renumberPages(where);
        REQUIRE_OK(report);
        CHECK(report->warnings.empty());
        CHECK((changesOf(*report) == Lines{"/B/ 1 -> 3", "/B/S2/ 2 -> 4"}));
        CHECK(!root.canUndo());
        REQUIRE(report->sheets.size() == 1);
        CHECK(report->sheets[0].path == where.projectPath->parent_path() / "b.kicad_sch");
        CHECK(report->sheets[0].schematic->sheetInstances()[0].page == "3");

        // From B it is the same: the project's list gives the order, not which
        // sheet is asked.
        qicad::Environment from = environment({{"a.kicad_sch", parsed(sheet(1, "leaf.kicad_sch", {{rootPath, "2"}}) + ownPage("1"))}});
        from.project = &settings;
        from.schematicPath = from.projectPath->parent_path() / "b.kicad_sch";
        qicad::Schematic second = other("/" + otherUuid, "2");
        const auto same = second.renumberPages(from);
        REQUIRE_OK(same);
        CHECK(same->changes == report->changes);
        CHECK(same->sheets.empty());
        CHECK(second.sheetInstances()[0].page == "3");
    }
    {
        // B, first in its own walk, keeps the number that S1, second in A's, has
        // too, though the project lists A first.
        const qicad::Project settings = project(otherUuid);
        qicad::Environment where = environment({{"b.kicad_sch", other("/" + otherUuid, "8")}});
        where.project = &settings;
        where.schematicPath = where.projectPath->parent_path() / "a.kicad_sch";
        const qicad::Schematic root = parsed(sheet(1, "leaf.kicad_sch", {{rootPath, "1"}}) + ownPage("7"));
        CHECK((numbered(root, where) == Lines{"/B/ 1", "/B/S2/ 8", "/A/ 7", "/A/S1/ 2"}));
    }
    {
        // The project has another UUID for B than its file, so the paths below it
        // start with that: the number recorded there is found and kept, by plots
        // of it too.
        const qicad::Project settings = project(listedUuid);
        const auto file = [&] {
            return other("/" + listedUuid, "8");
        };
        qicad::Environment where = environment({{"b.kicad_sch", file()}});
        where.project = &settings;
        where.schematicPath = where.projectPath->parent_path() / "a.kicad_sch";
        qicad::Schematic root = parsed(ownPage("1"));
        const auto report = root.renumberPages(where);
        REQUIRE_OK(report);
        CHECK((changesOf(*report) == Lines{"/B/ 1 -> 2"}));
        CHECK(report->changes[0].sheetPath == "/" + listedUuid);
        CHECK(report->warnings.size() == 1);
        // Its own record is at `/`, whatever its UUID.
        CHECK(report->sheets[0].schematic->sheetInstances()[0].path == "/");

        where.schematicPath = where.projectPath->parent_path() / "b.kicad_sch";
        where.schematicCache->set(where.projectPath->parent_path() / "a.kicad_sch", std::make_shared<const qicad::Schematic>(parsed(ownPage("1"))));
        const qicad::Schematic alone = file();
        CHECK((numbered(alone, where) == Lines{"/A/ 1", "/B/ 2", "/B/S2/ 8"}));
        CHECK(alone.hierarchy(where).path == "/" + listedUuid);
        // Outside the project, or where that lists no other, the file's counts.
        where.schematicPath = where.projectPath->parent_path() / "copy.kicad_sch";
        CHECK(alone.hierarchy(where).path == "/" + otherUuid);
        CHECK((numbered(alone, where) == Lines{"/ 1", "/S2/ 2"}));
        where.schematicPath = std::nullopt;
        CHECK(alone.hierarchy(where).path == "/" + otherUuid);
    }
}
