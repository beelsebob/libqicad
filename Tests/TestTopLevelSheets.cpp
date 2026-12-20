/// @file
/// A project with several top-level sheets, as plots, connectivity, the
/// electrical rules and netlists take it: as one design, the same from any of
/// them.  Annotation and page numbers have tests of their own.
#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Drawing.hpp"
#include "Detail/SchematicDrawing.hpp"
#include "Detail/SchematicJobs.hpp"
#include "Detail/SchematicText.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Netlist.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    namespace erc = qicad::erc;
    using Lines = std::vector<std::string>;

    const std::string effects = "(effects (font (size 1.27 1.27)))";
    const std::string powerUuid = "a0000000-0000-4000-8000-000000000001";
    const std::string logicUuid = "a0000000-0000-4000-8000-000000000002";
    const std::string timingUuid = "b0000000-0000-4000-8000-000000000001";
    const std::string powerPath = "/" + powerUuid;
    const std::string logicPath = "/" + logicUuid;
    const std::string timingPath = logicPath + "/" + timingUuid;

    /// A project `demo` whose list is Power, then `Logic/IO`, which places Timing.
    /// By page number they are `Logic/IO` (1), Timing (2) and Power (3).  The file
    /// of `Logic/IO` is in a directory of its own, with Timing's.
    ///
    /// Each sheet has a resistor, R1 on Power, R2 on `Logic/IO` and R3 on Timing,
    /// its pin 1 on the local label X and pin 2 on the global label G.  Both
    /// top-level sheets have a hierarchical label, which nothing can connect, and
    /// declare the net chain Both, and `Logic/IO` Other too.  Power has a text
    /// showing R3's value, and each sheet one showing the number of sheets.
    struct TopLevelSheets {
        fs::path directory = fs::temp_directory_path() / "qicad_top_level_sheets_test";
        qicad::Project project;
        qicad::Schematic power;
        qicad::Schematic logic;
        std::shared_ptr<const qicad::Schematic> timing;

        explicit TopLevelSheets(const std::string& logicName = "Logic/IO", const std::string& pageOfPower = "3", const std::string& pageOfLogic = "1") {
            auto settings = qicad::Project::parse(R"({"schematic": {"top_level_sheets": [{"uuid": ")" + powerUuid +
                                                  R"(", "name": "Power", "filename": "power.kicad_sch"}, {"uuid": ")" + logicUuid + R"(", "name": ")" +
                                                  logicName + R"(", "filename": "logic/logic.kicad_sch"}]}})");
            REQUIRE_OK(settings);
            project = std::move(*settings);
            const std::string out = "(hierarchical_label \"OUT\" (shape input) (at 150 10 0) " + effects + " " + uuid() + ")";
            power = schematic(powerUuid, resistor("R1", powerPath) + out + text("R3 is ${R3:VALUE}", 50) + chain("Both", "/Power/X") + ownPage(pageOfPower));
            logic = schematic(logicUuid, resistor("R2", logicPath) + out + chain("Both", "/Logic{slash}IO/X") + chain("Other", "G") +
                                             "(sheet (at 50 100) (size 20 10) (uuid \"" + timingUuid + "\")" + property("Sheetname", "Timing") +
                                             property("Sheetfile", "timing.kicad_sch") + " (instances (project \"demo\" (path \"" + logicPath +
                                             "\" (page \"2\")))))" + ownPage(pageOfLogic));
            timing = std::make_shared<const qicad::Schematic>(schematic("a0000000-0000-4000-8000-000000000003", resistor("R3", timingPath, "on Timing")));
        }

        TopLevelSheets(const TopLevelSheets&) = delete;
        TopLevelSheets& operator=(const TopLevelSheets&) = delete;

        /// What either is to be looked at with: the files are in its cache, all but
        /// those `missing`, and none is on disk.
        [[nodiscard]] qicad::Environment from(const std::string& file, const std::string& missing = "") const {
            qicad::Environment out;
            out.project = &project;
            out.projectPath = directory / "demo.kicad_pro";
            out.schematicPath = directory / file;
            const auto add = [&](const std::string& name, std::shared_ptr<const qicad::Schematic> schematic) {
                if (name != missing) {
                    out.schematicCache->set(directory / name, std::move(schematic));
                }
            };
            add("power.kicad_sch", std::make_shared<const qicad::Schematic>(power));
            add("logic/logic.kicad_sch", std::make_shared<const qicad::Schematic>(logic));
            add("logic/timing.kicad_sch", timing);
            return out;
        }

        [[nodiscard]] qicad::Environment fromPower() const { return from("power.kicad_sch"); }

        [[nodiscard]] qicad::Environment fromLogic() const { return from("logic/logic.kicad_sch"); }

    private:
        int _nextId = 100000;

        std::string uuid() { return "(uuid \"e0000000-0000-4000-8000-000000" + std::to_string(_nextId++) + "\")"; }

        static std::string property(const std::string& name, const std::string& value) {
            return " (property \"" + name + "\" \"" + value + "\" (at 0 0 0) " + effects + ")";
        }

        static std::string ownPage(const std::string& page) { return page.empty() ? std::string() : "(sheet_instances (path \"/\" (page \"" + page + "\")))"; }

        static std::string chain(const std::string& name, const std::string& net) { return "(net_chain \"" + name + "\" (nets \"" + net + "\"))"; }

        std::string text(const std::string& shown, int y) {
            return "(text \"" + shown + "\" (at 100 " + std::to_string(y) + " 0) " + effects + " " + uuid() + ")";
        }

        /// A resistor with its labels, and the text every sheet has.
        std::string resistor(const std::string& reference, const std::string& path, const std::string& value = "1k") {
            return "(symbol (lib_id \"L:R\") (at 10 10 0) (unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp "
                   "no) " +
                   uuid() + property("Reference", reference) + property("Value", value) + property("Footprint", "R:R_0603") +
                   " (instances (project \"demo\" (path \"" + path + "\" (reference \"" + reference + "\") (unit 1)))))" + "(label \"X\" (at 7.46 10 0) " +
                   effects + " " + uuid() + ")(global_label \"G\" (shape input) (at 12.54 10 0) " + effects + " " + uuid() +
                   " (property \"Intersheetrefs\" \"${INTERSHEET_REFS}\" (at 20 10 0) " + effects + "))" +
                   text("${#} of ${##}, ${SHEETNAME} in ${FILENAME}", 30);
        }

        static qicad::Schematic schematic(const std::string& uuid, const std::string& items) {
            const std::string pins = "(pin passive line (at -2.54 0 0) (length 1) (name \"\" " + effects + ") (number \"1\" " + effects +
                                     ")) (pin passive line (at 2.54 0 180) (length 1) (name \"\" " + effects + ") (number \"2\" " + effects + "))";
            auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + uuid +
                                                  "\") (paper \"A4\") (lib_symbols (symbol \"L:R\" (exclude_from_sim no) (in_bom yes) (on_board yes)"
                                                  " (in_pos_files yes)" +
                                                  property("Reference", "R") + property("Value", "R") + " (symbol \"R_1_1\" " + pins + ")))" + items + ")");
            REQUIRE_OK(parsed);
            return std::move(*parsed);
        }
    };

    /// Whether `page` shows `text`.
    bool shows(const qicad::detail::DrawnPage& page, const std::string& text) {
        return std::ranges::any_of(page.operations, [&](const auto& operation) {
            const auto* line = std::get_if<qicad::detail::DrawnPage::Text>(&operation);
            return line && line->text == text;
        });
    }

    /// The titles of the outline's entries for sheets, each after its depth.
    void sheetEntries(const std::vector<qicad::detail::Drawing::OutlineEntry>& entries, std::size_t depth, Lines& out) {
        for (const auto& entry : entries) {
            if (entry.title.contains(" (Page ")) {
                out.push_back(std::string(depth, '>') + entry.title);
                sheetEntries(entry.children, depth + 1, out);
            }
        }
    }

    Lines namesOf(const std::vector<erc::ReportSheet>& sheets) {
        Lines out;
        for (const auto& sheet : sheets) {
            out.push_back(sheet.name + " " + sheet.page.value_or("none"));
        }
        return out;
    }

}  // namespace

TEST_CASE("top-level sheets: all are plotted, by page number, the same from any of them") {
    const TopLevelSheets sheets;
    const qicad::Environment environment = sheets.fromPower().forSchematic(sheets.power, "power.kicad_sch");
    const auto drawing = qicad::detail::drawSchematic(sheets.power, environment);
    REQUIRE_OK(drawing);
    Lines titles;
    Lines names;
    for (const auto& page : drawing->pages) {
        titles.push_back(page.title);
        names.push_back(page.name);
    }
    CHECK((titles == Lines{"/Logic/IO/", "/Logic/IO/Timing/", "/Power/"}));
    CHECK((names == Lines{logicPath, timingPath, powerPath}));
    CHECK(shows(drawing->pages[0], "1 of 3, Logic/IO in logic.kicad_sch"));
    CHECK(shows(drawing->pages[1], "2 of 3, Timing in timing.kicad_sch"));
    CHECK(shows(drawing->pages[2], "3 of 3, Power in power.kicad_sch"));
    // Below another top-level sheet, a symbol and a global label are found.
    CHECK(shows(drawing->pages[2], "R3 is on Timing"));
    CHECK(shows(drawing->pages[2], "[1,2,3]"));
    Lines outline;
    sheetEntries(drawing->outline, 0, outline);
    CHECK((outline == Lines{"Logic/IO (Page 1)", ">Timing (Page 2)", "Power (Page 3)"}));
    // Timing's sheet symbol leads to it; nothing leads between top-level sheets.
    REQUIRE(drawing->pages[0].annotations.size() == 1);
    CHECK(std::get<qicad::detail::DrawnPage::PageLink>(drawing->pages[0].annotations[0]).page == timingPath);
    CHECK(drawing->pages[2].annotations.empty());

    const auto fromPower = sheets.power.pdfData(sheets.fromPower());
    const auto fromLogic = sheets.logic.pdfData(sheets.fromLogic());
    REQUIRE_OK(fromPower);
    REQUIRE_OK(fromLogic);
    CHECK(*fromPower == *fromLogic);

    // One that cannot be read fails it, rather than its pages being left out.
    for (const char* missing : {"logic/logic.kicad_sch", "logic/timing.kicad_sch"}) {
        CHECK(!sheets.power.pdfData(sheets.from("power.kicad_sch", missing)));
    }
    CHECK(!sheets.logic.pdfData(sheets.from("logic/logic.kicad_sch", "power.kicad_sch")));
}

TEST_CASE("top-level sheets: a schematic that is the only one, or not in the project's list, is by itself") {
    const TopLevelSheets sheets;
    const auto pagesOf = [&](const qicad::Environment& environment) {
        Lines out;
        for (const auto& page : qicad::detail::schematicPages(sheets.logic, environment)) {
            out.push_back(page.sheetPath + " " + page.sheet.page.value_or("none"));
        }
        return out;
    };
    const Lines alone{"/ 1", "/Timing/ 2"};
    const Lines together{"/Logic/IO/ 1", "/Logic/IO/Timing/ 2", "/Power/ 3"};
    qicad::Environment environment = sheets.fromLogic();
    CHECK(pagesOf(environment) == together);
    // By its UUID, when its file is not known.
    environment.schematicPath = std::nullopt;
    CHECK(pagesOf(environment) == together);
    // Timing's file is found from where a copy is said to be only by the list, so
    // is looked for beside the project.
    environment.schematicPath = sheets.directory / "copy.kicad_sch";
    environment.schematicCache->set(sheets.directory / "timing.kicad_sch", sheets.timing);
    CHECK(pagesOf(environment) == alone);
    const auto report = sheets.logic.checkElectricalRulesAndWait(environment);
    REQUIRE_OK(report);
    CHECK((namesOf(report->sheets) == Lines{"/ 1", "/Timing/ 2"}));
    REQUIRE(!report->warnings.empty());
    CHECK(report->warnings[0].message.contains("this schematic is not one of them"));

    environment.project = nullptr;
    CHECK(pagesOf(environment) == alone);
}

TEST_CASE("top-level sheets: nets are named below them, and global labels join them") {
    const TopLevelSheets sheets;
    const auto names = [](const qicad::schematic::Connectivity& nets) {
        Lines out;
        for (const auto& net : nets.nets) {
            out.push_back(net.name);
        }
        std::ranges::sort(out);
        return out;
    };
    // A `/` in a name is spelled out, as below.
    const Lines expected{"/Logic{slash}IO/OUT", "/Logic{slash}IO/Timing/X", "/Logic{slash}IO/X", "/Power/OUT", "/Power/X", "G"};
    const auto pages = qicad::detail::schematicPages(sheets.power, sheets.fromPower());
    const auto nets = qicad::detail::schematicConnectivity(pages, sheets.fromPower().forSchematic(sheets.power, "power.kicad_sch"));
    REQUIRE_OK(nets);
    CHECK(names(*nets) == expected);
    // Pin 2 of each resistor is on the one net G.
    for (const std::string& path : {powerPath, logicPath, timingPath}) {
        const auto* sheet = nets->sheet(path);
        REQUIRE(sheet != nullptr);
        CHECK(nets->nets[sheet->symbolPins.at({0, 1})].name == "G");
    }

    // The names alone, sheet by sheet in the order of the list.
    Lines listed;
    for (const auto& net : sheets.power.nets(sheets.fromPower())) {
        listed.push_back(net.name);
    }
    CHECK((listed == Lines{"/Power/X", "G", "/Power/OUT", "/Logic{slash}IO/X", "/Logic{slash}IO/OUT", "/Logic{slash}IO/Timing/X"}));

    // The background job has them all, and again when another's sheet is replaced.
    qicad::Schematic root(sheets.logic);
    qicad::Environment environment = sheets.fromLogic();
    root.setStandardInputs(environment);
    root.startJob<qicad::schematic::JobKind::Connectivity>();
    root.waitForJobs();
    REQUIRE(root.connectivity() != nullptr);
    CHECK(names(*root.connectivity()) == expected);
    qicad::Schematic renamed(sheets.power);
    REQUIRE_OK(renamed.transaction("Remove everything", [](auto& m) {
        for (const qicad::ItemId id : std::vector<qicad::ItemId>(m.document().itemIds())) {
            REQUIRE_OK(m.removeItem(id));
        }
    }));
    environment.schematicCache->set(sheets.directory / "power.kicad_sch", std::make_shared<const qicad::Schematic>(std::move(renamed)));
    root.startJob<qicad::schematic::JobKind::Connectivity>();
    root.commitJobs();
    root.waitForJobs();
    REQUIRE(root.connectivity() != nullptr);
    CHECK((names(*root.connectivity()) == Lines{"/Logic{slash}IO/OUT", "/Logic{slash}IO/Timing/X", "/Logic{slash}IO/X", "G"}));

    // A label naming a symbol below another top-level sheet finds it, though no
    // file is on disk for the job's own thread to read.
    qicad::Schematic crossing(sheets.power);
    const auto label = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (generator test) (uuid \"a0000000-0000-4000-8000-00000000000f\") (paper \"A4\") (label \"${R3:VALUE}\" (at 200 100 0) " +
        effects + " (uuid \"e0000000-0000-4000-8000-00000000000f\")))");
    REQUIRE_OK(label);
    REQUIRE_OK(crossing.transaction("Add a label", [&](auto& m) { m.addItem(label->items()[0]); }));
    crossing.setStandardInputs(sheets.fromPower());
    crossing.startJob<qicad::schematic::JobKind::Connectivity>();
    crossing.waitForJobs();
    REQUIRE(crossing.connectivity() != nullptr);
    CHECK(crossing.connectivity()->net("/Power/on Timing") != nullptr);
}

TEST_CASE("top-level sheets: the electrical rules are checked across them all") {
    const TopLevelSheets sheets;
    const auto made = sheets.power.checkElectricalRulesAndWait(sheets.fromPower());
    REQUIRE_OK(made);
    const erc::Report& report = *made;
    CHECK(report.warnings.empty());
    CHECK((namesOf(report.sheets) == Lines{"/Logic/IO/ 1", "/Logic/IO/Timing/ 2", "/Power/ 3"}));
    CHECK((report.sheets[1].uuidPath == erc::SheetPath{qicad::Uuid(logicUuid), qicad::Uuid(timingUuid)}));

    // Each top-level sheet's hierarchical label is one nothing can connect.
    Lines labels;
    for (const auto& violation : report.violations) {
        if (violation.check == erc::Check::PinNotConnected && violation.items.at(0).kind == erc::ItemKind::HierarchicalLabel) {
            labels.push_back(violation.items[0].sheet);
        }
    }
    CHECK((labels == Lines{logicPath, powerPath}));

    // The JSON report has the sheets as they are listed and walked, the text as
    // they are numbered.
    Lines walked;
    for (const auto& sheet : erc::reportJson(report, {})["sheets"]) {
        walked.push_back(sheet["path"].get<std::string>() + " " + sheet["uuid_path"].get<std::string>());
    }
    CHECK((walked == Lines{"/Power/ " + powerPath, "/Logic/IO/ " + logicPath, "/Logic/IO/Timing/ " + timingPath}));
    const std::string text = erc::reportFile(report, {});
    CHECK(text.find("***** Sheet /Logic/IO/\n") < text.find("***** Sheet /Power/\n"));
    CHECK(text.find("***** Sheet /Power/\n") != std::string::npos);

    // The same from the other, and from the background job.
    const auto other = sheets.logic.checkElectricalRulesAndWait(sheets.fromLogic());
    REQUIRE_OK(other);
    CHECK(other->sheets == report.sheets);
    CHECK(other->violations == report.violations);
    qicad::Schematic root(sheets.logic);
    root.setStandardInputs(sheets.fromLogic());
    root.startJob<qicad::schematic::JobKind::ElectricalRules>();
    root.waitForJobs();
    REQUIRE(root.electricalRuleReport() != nullptr);
    CHECK(root.electricalRuleReport()->sheets == report.sheets);
    CHECK(root.electricalRuleReport()->violations == report.violations);

    // A reference two of them give is found.
    qicad::Schematic repeated(sheets.power);
    REQUIRE_OK(repeated.transaction("Repeat R2", [](auto& m) {
        auto item = m.document().items()[0];
        auto& symbol = qicad::get<qicad::schematic::SymbolInstanceItem>(item);
        symbol.instances[0].paths[0].reference = "R2";
        REQUIRE_OK(m.replaceItem(m.document().itemIds()[0], std::move(item)));
    }));
    const auto duplicates = repeated.checkElectricalRulesAndWait(sheets.fromPower());
    REQUIRE_OK(duplicates);
    CHECK(std::ranges::count(duplicates->violations, erc::Check::DuplicateReference, &erc::Violation::check) == 1);

    // One that cannot be read is warned of, and the rest are checked, under the
    // names they have with it.
    const auto partial = sheets.power.checkElectricalRulesAndWait(sheets.from("power.kicad_sch", "logic/logic.kicad_sch"));
    REQUIRE_OK(partial);
    CHECK((namesOf(partial->sheets) == Lines{"/Power/ 3"}));
    REQUIRE(partial->warnings.size() == 1);
    CHECK(partial->warnings[0].message.starts_with("a top-level sheet of the project could not be read, so is not checked: "));
}

TEST_CASE("top-level sheets: a netlist has the components of them all") {
    const TopLevelSheets sheets;
    qicad::netlist::Options options;
    options.date = "2026-01-02T03:04:05+0000";
    const auto made = sheets.power.netlist(sheets.fromPower(), options);
    REQUIRE_OK(made);
    CHECK(made->warnings.empty());
    Lines listed;
    for (const auto& sheet : made->design.sheets) {
        listed.push_back(std::to_string(sheet.number) + " " + sheet.names + " " + sheet.tstamps + " " + sheet.source);
    }
    // The UUID of a top-level sheet is left out, as that of the only one is.
    CHECK((listed == Lines{"1 /Logic/IO/ / logic.kicad_sch", "2 /Logic/IO/Timing/ /" + timingUuid + "/ timing.kicad_sch", "3 /Power/ / power.kicad_sch"}));
    Lines components;
    for (const auto& component : made->components) {
        components.push_back(component.reference + " " + component.sheetNames + " " + component.sheetPath);
    }
    CHECK((components == Lines{"R2 /Logic/IO/ /", "R3 /Logic/IO/Timing/ /" + timingUuid + "/", "R1 /Power/ /"}));
    const auto global = std::ranges::find(made->nets, "G", &qicad::netlist::Net::name);
    REQUIRE(global != made->nets.end());
    CHECK(global->nodes.size() == 3);
    CHECK(std::ranges::find(made->nets, "/Logic{slash}IO/Timing/X", &qicad::netlist::Net::name) != made->nets.end());
    // Both have a chain called Both: that of the one listed first is taken.
    REQUIRE(made->netChains.size() == 2);
    CHECK(made->netChains[0].name == "Both");
    CHECK((made->netChains[0].members == qicad::StringList{"/Power/X"}));
    CHECK(made->netChains[1].name == "Other");

    // Every format has the same from the other, but for the file it is said to be
    // of.
    const auto other = sheets.logic.netlist(sheets.fromLogic(), options);
    REQUIRE_OK(other);
    CHECK(other->design.sheets == made->design.sheets);
    CHECK(other->components == made->components);
    CHECK(other->nets == made->nets);
    CHECK(other->netChains == made->netChains);

    // Below either, OrCAD's identities start in the same way.
    options.format = qicad::netlist::Format::OrcadPcb2;
    const auto orcad = sheets.power.netlistFiles(sheets.fromPower(), options);
    REQUIRE_OK(orcad);
    for (const std::string& start : {std::string(" ( /e0000000-"), " ( /" + timingUuid + "/e0000000-"}) {
        CHECK(orcad->text.contains(start));
    }
    CHECK(!orcad->text.contains(logicUuid));
    CHECK(!orcad->text.contains(powerUuid));

    // Allegro's rooms are the sheets' names.
    options.format = qicad::netlist::Format::Allegro;
    const auto allegro = sheets.power.netlistFiles(sheets.fromPower(), options);
    REQUIRE_OK(allegro);
    for (const char* room : {"'ROOM' 'Power'", "'ROOM' 'Logic-IO'", "'ROOM' 'Logic-IO-Timing'"}) {
        CHECK(allegro->text.contains(room));
    }

    options.format = qicad::netlist::Format::KiCad;
    // One that cannot be read fails it.
    const auto failed = sheets.power.netlist(sheets.from("power.kicad_sch", "logic/logic.kicad_sch"), options);
    REQUIRE(!failed.has_value());
    CHECK(failed.error().message.starts_with("a top-level sheet of the project cannot be read: "));

    // Two of one name are warned of, as two sheets on one are.
    const TopLevelSheets named("Power");
    const auto repeated = named.power.netlist(named.fromPower(), options);
    REQUIRE_OK(repeated);
    REQUIRE(repeated->warnings.size() == 1);
    CHECK(repeated->warnings[0].message == "the sheet name \"Power\" is used more than once in the project");
}

TEST_CASE("top-level sheets: page numbers are repaired across them all") {
    const auto numbered = [](const TopLevelSheets& sheets) {
        Lines out;
        for (const auto& page : qicad::detail::schematicPages(sheets.logic, sheets.fromLogic())) {
            out.push_back(page.sheetPath + " " + page.sheet.page.value_or("none"));
        }
        return out;
    };
    // Both first in their own walks, the one listed first keeps the number they
    // share; Timing, second in its walk, gives way to Power though its own
    // top-level sheet does not.
    CHECK((numbered(TopLevelSheets("Logic", "1", "1")) == Lines{"/Power/ 1", "/Logic/ 3", "/Logic/Timing/ 2"}));
    CHECK((numbered(TopLevelSheets("Logic", "2", "1")) == Lines{"/Logic/ 1", "/Logic/Timing/ 3", "/Power/ 2"}));
    // With none, in the order of the list.
    CHECK((numbered(TopLevelSheets("Logic", "", "")) == Lines{"/Power/ 1", "/Logic/ 3", "/Logic/Timing/ 2"}));
}

TEST_CASE("top-level sheets: ones with a UUID in common are told of") {
    const TopLevelSheets sheets;
    auto same = qicad::Project::parse(R"({"schematic": {"top_level_sheets": [{"uuid": ")" + powerUuid +
                                      R"(", "name": "A", "filename": "power.kicad_sch"}, {"uuid": ")" + powerUuid +
                                      R"(", "name": "B", "filename": "copy.kicad_sch"}]}})");
    REQUIRE_OK(same);
    qicad::Environment environment = sheets.fromPower();
    environment.project = &*same;
    environment.schematicCache->set(sheets.directory / "copy.kicad_sch", std::make_shared<const qicad::Schematic>(sheets.power));
    const auto report = sheets.power.checkElectricalRulesAndWait(environment);
    REQUIRE_OK(report);
    REQUIRE(!report->warnings.empty());
    CHECK(report->warnings[0].code == qicad::ErrorCode::DuplicateEntry);
    CHECK((namesOf(report->sheets) == Lines{"/B/ 1", "/A/ 3"}));
    CHECK(sheets.power.pdfData(environment).has_value());
    CHECK(sheets.power.netlist(environment, {}).has_value());
}
