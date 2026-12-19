/// @file
/// The text variables of a schematic's pages and symbols.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Item.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Symbol.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::schematic::Property;

    Property field(const std::string& name, const std::string& value) {
        Property property;
        property.name = name;
        property.text.text = value;
        return property;
    }

    qicad::schematic::SheetItem sheet(const std::string& uuid, const std::string& name, const std::string& page, std::vector<Property> more = {}) {
        qicad::schematic::SheetItem out;
        out.uuid() = qicad::Uuid(uuid);
        out.properties = {field("Sheetname", name), field("Sheetfile", "a.kicad_sch")};
        out.properties.insert(out.properties.end(), more.begin(), more.end());
        out.instances.push_back({.name = "demo", .paths = {{.path = "/r", .page = page}}});
        return out;
    }

    /// A symbol with a reference for each of `uses` (sheet path, reference).
    qicad::schematic::SymbolInstanceItem symbol(const std::string& uuid, std::vector<Property> fields,
                                                const std::vector<std::pair<std::string, std::string>>& uses, const std::string& libraryId = "Device:R",
                                                std::int64_t unit = 2) {
        qicad::schematic::SymbolInstanceItem out;
        out.uuid() = qicad::Uuid(uuid);
        out.libraryId = libraryId;
        out.unit = unit;
        out.bodyStyle = 1;
        out.properties = std::move(fields);
        qicad::schematic::InstanceProject<qicad::schematic::SymbolSheetInstance> project{.name = "demo"};
        for (const auto& [path, reference] : uses) {
            project.paths.push_back({.path = path, .reference = reference});
        }
        out.instances.push_back(project);
        return out;
    }

    /// A definition `id` of `units` units, unit 2 named `unitName` when given.
    qicad::Symbol definition(const std::string& id, int units, const std::optional<std::string>& unitName = std::nullopt) {
        qicad::Symbol out;
        out.setLibraryId(id);
        out.items().emplace_back(field("Description", "Dual amplifier"));
        out.items().emplace_back(field("ki_keywords", "opamp"));
        for (int unit = 1; unit <= units; ++unit) {
            qicad::schematic::SymbolBody body;
            body.name = id.substr(id.find(':') + 1) + "_" + std::to_string(unit) + "_1";
            if (unit == 2) {
                body.unitName = unitName;
            }
            out.items().emplace_back(body);
        }
        return out;
    }

    /// demo: the root (`/r`, page 1, titled) places a.kicad_sch twice, as A1
    /// (page 2, with a `Rev` field) and A2 (page 3); a.kicad_sch holds a
    /// resistor, R1 in A1 and R2 in A2.  The root holds U1, and both units of
    /// the dual amplifier U2 (U2A, U2B).
    struct Demo {
        fs::path directory = fs::temp_directory_path() / "qicad_schematic_text_test";
        qicad::Schematic root;
        qicad::Environment environment;

        Demo() {
            fs::remove_all(directory);
            fs::create_directories(directory);
            qicad::schematic::Content child;
            child.rootSheetId = qicad::Uuid("c");
            child.items.emplace_back(symbol("res", {field("Reference", "R?"), field("Value", "10k"), field("Footprint", "R_0603"),
                                                    field("Tolerance", "${VALUE} 1%"), field("Loop", "${R1:Loop}")},
                                            {{"/r/a1", "R1"}, {"/r/a2", "R2"}}));
            REQUIRE_OK(qicad::Schematic(std::move(child)).write(directory / "a.kicad_sch"));

            qicad::schematic::Content content;
            content.rootSheetId = qicad::Uuid("r");
            qicad::TitleBlock titleBlock;
            titleBlock.title = "Root title";
            content.titleBlock = titleBlock;
            content.items.emplace_back(sheet("a1", "A1", "2", {field("Rev", "B")}));
            content.items.emplace_back(sheet("a2", "A2", "3"));
            content.items.emplace_back(symbol("u", {field("Reference", "U1"), field("Value", "MCU")}, {{"/r", "U1"}}));
            content.items.emplace_back(symbol("ua", {field("Reference", "U2"), field("Value", "first")}, {{"/r", "U2"}}, "Amp:Dual", 1));
            content.items.emplace_back(symbol("ub", {field("Reference", "U2"), field("Value", "second")}, {{"/r", "U2"}}, "Amp:Dual", 2));
            content.librarySymbols.emplace_back(definition("Amp:Dual", 2));
            content.sheetInstances.push_back({.path = "/", .page = "1"});
            root = qicad::Schematic(std::move(content));
            environment.projectPath = directory / "demo.kicad_pro";
            environment = environment.forSchematic(root, (directory / "demo.kicad_sch").string());
        }
        ~Demo() { fs::remove_all(directory); }
    };

    const qicad::schematic::SymbolInstanceItem& firstSymbol(const qicad::Schematic& document) {
        for (const auto& item : document.items()) {
            if (const auto* found = qicad::getIf<qicad::schematic::SymbolInstanceItem>(&item)) {
                return *found;
            }
        }
        throw std::logic_error("no symbol");
    }

}  // namespace

TEST_CASE("schematic text: pages carry their hierarchy") {
    Demo demo;
    const auto pages = qicad::detail::schematicPages(demo.root, demo.environment);
    REQUIRE(pages.size() == 3U);
    CHECK(pages[0].sheetPath == "/");
    CHECK(pages[0].placing == nullptr);
    CHECK(pages[1].sheetPath == "/A1/");
    CHECK(pages[1].parent == std::optional<std::size_t>(0));
    REQUIRE(pages[1].placing != nullptr);
    CHECK(pages[1].placing->uuid() == std::optional(qicad::Uuid("a1")));
    CHECK(pages[2].sheetPath == "/A2/");
    // One file, read once, shown on both pages.
    CHECK(pages[1].document == pages[2].document);
}

TEST_CASE("schematic text: a page's own values") {
    Demo demo;
    const auto pages = qicad::detail::schematicPages(demo.root, demo.environment);
    const auto onRoot = qicad::detail::inSheetScope(demo.environment, pages, 0);
    CHECK(onRoot.shownText("${#}/${##} ${SHEETNAME} ${SHEETPATH} ${FILENAME} ${TITLE}") == "1/3 Root / demo.kicad_sch Root title");
    const auto onA1 = qicad::detail::inSheetScope(demo.environment, pages, 1);
    // The child's title block is its own: empty, not the root's.
    CHECK(onA1.shownText("${#}/${##} ${SHEETNAME} ${SHEETPATH} ${FILENAME} [${TITLE}] ${Rev}") == "2/3 A1 /A1/ a.kicad_sch [] B");
    const auto onA2 = qicad::detail::inSheetScope(demo.environment, pages, 2);
    CHECK(onA2.shownText("${#} ${SHEETNAME} ${Rev}") == "3 A2 ${Rev}");
    // Outside a page scope only the document's own sources are searched.
    CHECK(demo.environment.shownText("${TITLE} ${#}") == "Root title ${#}");
}

TEST_CASE("schematic text: a symbol's fields on each use of its sheet") {
    Demo demo;
    const auto pages = qicad::detail::schematicPages(demo.root, demo.environment);
    const auto& resistor = firstSymbol(*pages[1].document);
    const auto onA1 = qicad::detail::inSymbolScope(qicad::detail::inSheetScope(demo.environment, pages, 1), resistor, "/r/a1");
    CHECK(onA1.shownText("${REFERENCE} ${Reference} ${VALUE} ${FOOTPRINT} [${UNIT}] ${Tolerance} ${SHEETNAME}") == "R1 R1 10k R_0603 [] 10k 1% A1");
    // Fields case-insensitively, and as properties with underscores for spaces.
    CHECK(onA1.shownText("${tolerance} ${PROPERTY.TOLERANCE} ${SYMBOL_LIBRARY}:${SYMBOL_NAME}") == "10k 1% 10k 1% Device:R");
    const auto onA2 = qicad::detail::inSymbolScope(qicad::detail::inSheetScope(demo.environment, pages, 2), resistor, "/r/a2");
    CHECK(onA2.shownText("${REFERENCE} on ${#}") == "R2 on 3");
}

TEST_CASE("schematic text: a variant's field values") {
    Demo demo;
    auto resistor = firstSymbol(*qicad::detail::schematicPages(demo.root, demo.environment)[1].document);
    qicad::schematic::Variant cheap;
    cheap.name = "Cheap";
    cheap.fields.push_back({.name = "Value", .value = "22k"});
    resistor.instances[0].paths[0].variants.push_back(cheap);
    CHECK(qicad::detail::symbolValues(resistor, "/r/a1", demo.environment).at("VALUE") == "10k");
    demo.environment.variant = "Cheap";
    CHECK(qicad::detail::symbolValues(resistor, "/r/a1", demo.environment).at("VALUE") == "22k");
    CHECK(qicad::detail::symbolValues(resistor, "/r/a2", demo.environment).at("VALUE") == "10k");
}

TEST_CASE("schematic text: cross-references across the hierarchy") {
    Demo demo;
    CHECK(demo.environment.shownText("${R2:REFERENCE} ${R1:Tolerance} ${U1:VALUE}") == "R2 10k 1% MCU");
    CHECK(demo.environment.shownText("${R9:VALUE} ${R1:Nothing} ${R1:SHEETNAME}") == "<Unresolved: R9> <Unresolved: R1:Nothing> <Unresolved: R1:SHEETNAME>");
    // By instance path first: the sheet's path, then the symbol's UUID.
    CHECK(demo.environment.shownText("${/r/a2/res:REFERENCE} ${/r/u:VALUE}") == "R2 MCU");
    CHECK(demo.environment.shownText("${/r/zz:VALUE}") == "<Unknown reference: /r/zz>");
    // An exact displayed reference wins; a parent reference takes the last
    // unit with a one-letter suffix.
    CHECK(demo.environment.shownText("${U2A:VALUE} ${U2B:VALUE} ${U2:VALUE} ${U2B:SHORT_REFERENCE}") == "first second second U2");
    // A field referring to itself is left as it is, without looping.
    CHECK(demo.environment.shownText("${R1:Loop}").find("R1:Loop") != std::string::npos);
}

TEST_CASE("schematic text: lookup order") {
    Demo demo;
    qicad::project::Content content;
    content.textVariables = qicad::StringMap{{"TITLE", "Project title"}, {"SUPPLIER", "Acme"}};
    const qicad::Project project(std::move(content));
    demo.environment.project = &project;
    // The title block wins over the project; the project fills the rest.
    CHECK(demo.environment.shownText("${TITLE} ${SUPPLIER} ${PROJECTNAME}") == "Root title Acme demo");
    // Without a shown document, text is as stored.
    qicad::Environment plain;
    CHECK(plain.shownText("${TITLE}") == "${TITLE}");
}

TEST_CASE("schematic text: a multi-unit symbol's references") {
    Demo demo;
    const auto pages = qicad::detail::schematicPages(demo.root, demo.environment);
    std::vector<const qicad::schematic::SymbolInstanceItem*> amplifiers;
    for (const auto& item : demo.root.items()) {
        if (const auto* found = qicad::getIf<qicad::schematic::SymbolInstanceItem>(&item); found && found->libraryId == "Amp:Dual") {
            amplifiers.push_back(found);
        }
    }
    REQUIRE(amplifiers.size() == 2U);
    const auto onRoot = qicad::detail::inSheetScope(demo.environment, pages, 0);
    const auto second = qicad::detail::inSymbolScope(onRoot, demo.root, *amplifiers[1], "/r");
    CHECK(second.shownText("${REFERENCE} ${SHORT_REFERENCE} ${UNIT} ${SYMBOL_DESCRIPTION} ${SYMBOL_KEYWORDS}") == "U2B U2 B Dual amplifier opamp");
    // Without the definition the unit cannot be told.
    CHECK(qicad::detail::inSymbolScope(onRoot, *amplifiers[1], "/r").shownText("${REFERENCE}") == "U2");
}

TEST_CASE("schematic text: unit suffixes") {
    const qicad::Symbol dual = definition("Amp:Dual", 2);
    const qicad::Symbol many = definition("Amp:Many", 30);
    const qicad::Symbol named = definition("Amp:Named", 2, "Power");
    const qicad::Symbol single = definition("Amp:Single", 1);
    qicad::Environment environment;
    CHECK(qicad::detail::unitSuffix(&single, 1, environment).empty());
    CHECK(qicad::detail::unitSuffix(nullptr, 2, environment).empty());
    CHECK(qicad::detail::unitSuffix(&dual, 1, environment) == "A");
    CHECK(qicad::detail::unitSuffix(&many, 26, environment) == "Z");
    CHECK(qicad::detail::unitSuffix(&many, 27, environment) == "AA");
    CHECK(qicad::detail::unitSuffix(&many, 28, environment) == "AB");
    CHECK(qicad::detail::unitSuffix(&named, 2, environment) == "Power");

    qicad::project::Content content;
    content.schematicSettings = qicad::project::SchematicSettings{};
    content.schematicSettings->subpartIdSeparator = '.';
    content.schematicSettings->subpartFirstId = '1';
    const qicad::Project decimal(std::move(content));
    environment.project = &decimal;
    CHECK(qicad::detail::unitSuffix(&dual, 2, environment) == ".2");
    CHECK(qicad::detail::unitSuffix(&named, 2, environment) == ".Power");

    // Decimal units count from 1 whatever the digit.
    qicad::project::Content fromZero;
    fromZero.schematicSettings = qicad::project::SchematicSettings{};
    fromZero.schematicSettings->subpartFirstId = '0';
    const qicad::Project zero(std::move(fromZero));
    environment.project = &zero;
    CHECK(qicad::detail::unitSuffix(&dual, 1, environment) == "1");
    CHECK(qicad::detail::unitSuffix(&dual, 2, environment) == "2");
}

TEST_CASE("schematic text: a symbol's footprint parts and status flags") {
    auto placed = symbol("a0000000-0000-4000-8000-0000000000f1", {field("Reference", "R1"), field("Footprint", "Pads")}, {{"/r", "R1"}});
    placed.doNotPopulate = true;
    placed.inBom = false;
    const qicad::Environment environment;
    const auto values = qicad::detail::symbolValues(placed, "/r", environment);
    // Without a colon the whole footprint is the library.
    CHECK(values.at("FOOTPRINT_LIBRARY") == "Pads");
    CHECK(values.at("FOOTPRINT_NAME").empty());
    CHECK(values.at("DNP") == "DNP");
    CHECK(values.at("EXCLUDE_FROM_BOM") == "Excluded from BOM");
    CHECK(values.at("EXCLUDE_FROM_BOARD").empty());
    CHECK(values.at("EXCLUDE_FROM_SIM").empty());
    CHECK(values.at("SYMBOL_IS_POWER").empty());
    // A sheet excluded from simulation excludes what it holds.
    qicad::detail::SheetStatus status;
    status.excludeFromSim = true;
    qicad::Schematic document;
    const auto inSheet = qicad::detail::symbolValues(document, placed, "/r", environment, status);
    CHECK(inSheet.at("EXCLUDE_FROM_SIM") == "Excluded from simulation");
}

TEST_CASE("schematic text: calculations") {
    Demo demo;
    CHECK(demo.environment.shownText("@{1 + 2} \\@{1 + 2}") == "3 @{1 + 2}");
}

TEST_CASE("schematic text: shared brace escapes") {
    using qicad::detail::decodedBraceEscapes;
    CHECK(decodedBraceEscapes("A{slash}B") == "A/B");
    CHECK(decodedBraceEscapes("{quote}{comma}{space}{dollar}{brace}") == "', ${");
    CHECK(decodedBraceEscapes("{unknown}") == "{unknown}");
    CHECK(decodedBraceEscapes("${A{slash}B}") == "${A/B}");
    CHECK(decodedBraceEscapes("~{x}") == "~{x}");
    CHECK(decodedBraceEscapes("{brace}slash}") == "{slash}");
}
