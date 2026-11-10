// The text variables of a schematic's pages and symbols.
#include <filesystem>
#include <string>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Item.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/SheetItem.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::schematic::Property;

    Property field(const std::string& name, const std::string& value) {
        Property property;
        property.name = name;
        property.text.text = value;
        return property;
    }

    kicad::schematic::SheetItem sheet(const std::string& uuid, const std::string& name, const std::string& page, std::vector<Property> more = {}) {
        kicad::schematic::SheetItem out;
        out.uuid() = kicad::Uuid(uuid);
        out.properties = {field("Sheetname", name), field("Sheetfile", "a.kicad_sch")};
        out.properties.insert(out.properties.end(), more.begin(), more.end());
        out.instances.push_back({.name = "demo", .paths = {{.path = "/r", .page = page}}});
        return out;
    }

    /// A symbol with a reference for each of `uses` (sheet path, reference).
    kicad::schematic::SymbolInstanceItem symbol(const std::string& uuid, std::vector<Property> fields,
                                                const std::vector<std::pair<std::string, std::string>>& uses) {
        kicad::schematic::SymbolInstanceItem out;
        out.uuid() = kicad::Uuid(uuid);
        out.libraryId = "Device:R";
        out.unit = 2;
        out.bodyStyle = 1;
        out.properties = std::move(fields);
        kicad::schematic::InstanceProject<kicad::schematic::SymbolSheetInstance> project{.name = "demo"};
        for (const auto& [path, reference] : uses) {
            project.paths.push_back({.path = path, .reference = reference});
        }
        out.instances.push_back(project);
        return out;
    }

    /// demo: the root (`/r`, page 1, titled) places a.kicad_sch twice, as A1
    /// (page 2, with a `Rev` field) and A2 (page 3); a.kicad_sch holds a
    /// resistor, R1 in A1 and R2 in A2.  The root holds U1.
    struct Demo {
        fs::path directory = fs::temp_directory_path() / "kicad_rw_schematic_text_test";
        kicad::Schematic root;
        kicad::Environment environment;

        Demo() {
            fs::remove_all(directory);
            fs::create_directories(directory);
            kicad::schematic::Content child;
            child.rootSheetId = kicad::Uuid("c");
            child.items.emplace_back(symbol("res", {field("Reference", "R?"), field("Value", "10k"), field("Footprint", "R_0603"),
                                                    field("Tolerance", "${VALUE} 1%"), field("Loop", "${R1:Loop}")},
                                            {{"/r/a1", "R1"}, {"/r/a2", "R2"}}));
            REQUIRE_OK(kicad::Schematic(std::move(child)).write(directory / "a.kicad_sch"));

            kicad::schematic::Content content;
            content.rootSheetId = kicad::Uuid("r");
            kicad::TitleBlock titleBlock;
            titleBlock.title = "Root title";
            content.titleBlock = titleBlock;
            content.items.emplace_back(sheet("a1", "A1", "2", {field("Rev", "B")}));
            content.items.emplace_back(sheet("a2", "A2", "3"));
            content.items.emplace_back(symbol("u", {field("Reference", "U1"), field("Value", "MCU")}, {{"/r", "U1"}}));
            content.sheetInstances.push_back({.path = "/", .page = "1"});
            root = kicad::Schematic(std::move(content));
            environment.projectPath = directory / "demo.kicad_pro";
            environment = environment.forSchematic(root, (directory / "demo.kicad_sch").string());
        }
        ~Demo() { fs::remove_all(directory); }
    };

    const kicad::schematic::SymbolInstanceItem& firstSymbol(const kicad::Schematic& document) {
        for (const auto& item : document.items()) {
            if (const auto* found = kicad::getIf<kicad::schematic::SymbolInstanceItem>(&item)) {
                return *found;
            }
        }
        throw std::logic_error("no symbol");
    }

}  // namespace

TEST_CASE("schematic text: pages carry their hierarchy") {
    Demo demo;
    const auto pages = kicad::detail::schematicPages(demo.root, demo.environment);
    REQUIRE(pages.size() == 3U);
    CHECK(pages[0].sheetPath == "/");
    CHECK(pages[0].placing == nullptr);
    CHECK(pages[1].sheetPath == "/A1/");
    CHECK(pages[1].parent == std::optional<std::size_t>(0));
    REQUIRE(pages[1].placing != nullptr);
    CHECK(pages[1].placing->uuid() == std::optional(kicad::Uuid("a1")));
    CHECK(pages[2].sheetPath == "/A2/");
    // One file, read once, shown on both pages.
    CHECK(pages[1].document == pages[2].document);
}

TEST_CASE("schematic text: a page's own values") {
    Demo demo;
    const auto pages = kicad::detail::schematicPages(demo.root, demo.environment);
    const auto onRoot = kicad::detail::inSheetScope(demo.environment, pages, 0);
    CHECK(onRoot.shownText("${#}/${##} ${SHEETPATH} ${FILENAME} ${TITLE}") == "1/3 / demo.kicad_sch Root title");
    const auto onA1 = kicad::detail::inSheetScope(demo.environment, pages, 1);
    // The child's title block is its own: empty, not the root's.
    CHECK(onA1.shownText("${#}/${##} ${SHEETNAME} ${SHEETPATH} ${FILENAME} [${TITLE}] ${Rev}") == "2/3 A1 /A1/ a.kicad_sch [] B");
    const auto onA2 = kicad::detail::inSheetScope(demo.environment, pages, 2);
    CHECK(onA2.shownText("${#} ${SHEETNAME} ${Rev}") == "3 A2 ${Rev}");
    // Outside a page scope only the document's own sources are searched.
    CHECK(demo.environment.shownText("${TITLE} ${#}") == "Root title ${#}");
}

TEST_CASE("schematic text: a symbol's fields on each use of its sheet") {
    Demo demo;
    const auto pages = kicad::detail::schematicPages(demo.root, demo.environment);
    const auto& resistor = firstSymbol(*pages[1].document);
    const auto onA1 = kicad::detail::inSymbolScope(kicad::detail::inSheetScope(demo.environment, pages, 1), resistor, "/r/a1");
    CHECK(onA1.shownText("${REFERENCE} ${Reference} ${VALUE} ${FOOTPRINT} ${UNIT} ${Tolerance} ${SHEETNAME}") == "R1 R1 10k R_0603 2 10k 1% A1");
    const auto onA2 = kicad::detail::inSymbolScope(kicad::detail::inSheetScope(demo.environment, pages, 2), resistor, "/r/a2");
    CHECK(onA2.shownText("${REFERENCE} on ${#}") == "R2 on 3");
}

TEST_CASE("schematic text: a variant's field values") {
    Demo demo;
    auto resistor = firstSymbol(*kicad::detail::schematicPages(demo.root, demo.environment)[1].document);
    kicad::schematic::Variant cheap;
    cheap.name = "Cheap";
    cheap.fields.push_back({.name = "Value", .value = "22k"});
    resistor.instances[0].paths[0].variants.push_back(cheap);
    CHECK(kicad::detail::symbolValues(resistor, "/r/a1", demo.environment).at("VALUE") == "10k");
    demo.environment.variant = "Cheap";
    CHECK(kicad::detail::symbolValues(resistor, "/r/a1", demo.environment).at("VALUE") == "22k");
    CHECK(kicad::detail::symbolValues(resistor, "/r/a2", demo.environment).at("VALUE") == "10k");
}

TEST_CASE("schematic text: cross-references across the hierarchy") {
    Demo demo;
    CHECK(demo.environment.shownText("${R2:REFERENCE} ${R1:Tolerance} ${U1:VALUE} ${R1:SHEETNAME}") == "R2 10k 1% MCU ${R1:SHEETNAME}");
    CHECK(demo.environment.shownText("${R9:VALUE} ${R1:Nothing}") == "${R9:VALUE} ${R1:Nothing}");
    // A field referring to itself is left as it is, without looping.
    CHECK(demo.environment.shownText("${R1:Loop}").find("R1:Loop") != std::string::npos);
}

TEST_CASE("schematic text: lookup order") {
    Demo demo;
    kicad::project::Content content;
    content.textVariables = kicad::StringMap{{"TITLE", "Project title"}, {"SUPPLIER", "Acme"}};
    const kicad::Project project(std::move(content));
    demo.environment.project = &project;
    // The title block wins over the project; the project fills the rest.
    CHECK(demo.environment.shownText("${TITLE} ${SUPPLIER} ${PROJECTNAME}") == "Root title Acme demo");
    // Without a shown document, text is as stored.
    kicad::Environment plain;
    CHECK(plain.shownText("${TITLE}") == "${TITLE}");
}
