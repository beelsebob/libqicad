/// @file
/// Schematic::upgradeInstances(): what an older root holds for its whole
/// project, moved to the files it is for.
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Environment.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "QiCad/Schematic/Legacy.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::schematic::SheetItem;
    using qicad::schematic::SymbolInstanceItem;

    const std::string rootUuid = "a0000000-0000-4000-8000-000000000001";
    const std::string leafUuid = "a0000000-0000-4000-8000-000000000002";
    const std::string middleUuid = "a0000000-0000-4000-8000-000000000003";

    std::string id(int n) {
        return "b0000000-0000-4000-8000-0000000000" + std::to_string(10 + n);
    }

    std::string sheet(int n, const std::string& file) {
        return "(sheet (at 10 10) (size 5 5) (uuid \"" + id(n) + "\") (property \"Sheetname\" \"S" + std::to_string(n) +
               "\" (at 0 0 0)) (property \"Sheetfile\" \"" + file + "\" (at 0 0 0)))";
    }

    std::string symbol(int n, const std::string& more = "") {
        return "(symbol (lib_id \"L:S\") (at 0 0 0) (unit 1) (in_bom yes) (on_board yes) (uuid \"" + id(n) +
               "\") (property \"Reference\" \"R?\" (at 0 0 0)) (property \"Value\" \"10k\" (at 0 0 0)) (property \"Footprint\" \"\" (at 0 0 0)) " + more + ")";
    }

    qicad::Schematic parsed(const std::string& items, const std::string& uuid = rootUuid, int version = 20211123) {
        auto result =
            qicad::Schematic::parse("(kicad_sch (version " + std::to_string(version) + ") (generator \"test\") (uuid \"" + uuid + "\") (paper \"A4\") " + items + ")",
                                    qicad::ReadOptions{.projectName = "demo"});
        REQUIRE_OK(result);
        return std::move(result->value);
    }

    std::string reference(const std::string& path, const std::string& text, const std::string& more = "(value \"\") (footprint \"\")") {
        return "(path \"" + path + "\" (reference \"" + text + "\") (unit 1) " + more + ")";
    }

    /// For a project `demo` with the files given, none of which is on disk.
    qicad::Environment environment(std::vector<std::pair<std::string, qicad::Schematic>> files) {
        qicad::Environment out;
        out.projectPath = fs::temp_directory_path() / "qicad_schematic_upgrade_test" / "demo.kicad_pro";
        out.schematicCache = std::make_shared<qicad::SchematicCache>();
        for (auto& [file, schematic] : files) {
            out.schematicCache->set(out.projectPath->parent_path() / file, std::make_shared<const qicad::Schematic>(std::move(schematic)));
        }
        return out;
    }

    template <class T>
    const T& only(const qicad::Schematic& schematic) {
        const T* found = nullptr;
        for (const auto& item : schematic.items()) {
            if (const T* held = qicad::getIf<T>(&item)) {
                REQUIRE(found == nullptr);
                found = held;
            }
        }
        REQUIRE(found != nullptr);
        return *found;
    }

    /// `PROJECT PATH VALUE`, for each instance of `item`.
    template <class Item, class Value>
    std::vector<std::string> recorded(const Item& item, Value value) {
        std::vector<std::string> out;
        for (const auto& project : item.instances) {
            for (const auto& entry : project.paths) {
                out.push_back(project.name + " " + entry.path + " " + (entry.*value).value_or("none"));
            }
        }
        return out;
    }

    using Lines = std::vector<std::string>;
    constexpr auto referenceOf = &qicad::schematic::SymbolSheetInstance::reference;
    constexpr auto pageOf = &qicad::schematic::SheetInstance::page;

    const std::string ownPage = "(sheet_instances (path \"/\" (page \"1\"))";

}  // namespace

TEST_CASE("schematic upgrade: references and pages go to the files they are for") {
    // A leaf used twice from the middle sheet, and placed there by one symbol.
    const std::string left = "/" + id(1) + "/" + id(2);
    const std::string right = "/" + id(1) + "/" + id(3);
    qicad::Schematic root = parsed(sheet(1, "middle.kicad_sch") + symbol(7) + ownPage + " (path \"/" + id(1) + "\" (page \"2\")) (path \"" + left +
                                   "\" (page \"3\")) (path \"" + right + "\" (page \"4\"))) (symbol_instances " + reference("/" + id(7), "R1") +
                                   reference(left + "/" + id(8), "R2", "(value \"4k7\") (footprint \"\")") +
                                   reference(right + "/" + id(8), "R3", "(value \"4k7\") (footprint \"\")") + ")");
    const auto where = environment({{"middle.kicad_sch", parsed(sheet(2, "leaf.kicad_sch") + sheet(3, "leaf.kicad_sch"), middleUuid)},
                                    {"leaf.kicad_sch", parsed(symbol(8, "(instances (project \"other\" (path \"/x\" (reference \"R9\") (unit 1))))"), leafUuid)}});

    // Another project uses the leaf with the value it has.
    const auto shared = root.upgradeInstances(where);
    REQUIRE(!shared);
    CHECK(shared.error().code == qicad::ErrorCode::ConversionRefused);
    CHECK(shared.error().message.find("is \"4k7\" here and \"10k\" for other projects") != std::string::npos);
    CHECK(!root._legacy().symbolInstances().empty());

    const auto alone = environment({{"middle.kicad_sch", parsed(sheet(2, "leaf.kicad_sch") + sheet(3, "leaf.kicad_sch"), middleUuid)},
                                    {"leaf.kicad_sch", parsed(symbol(8), leafUuid)}});
    const auto changed = root.upgradeInstances(alone);
    REQUIRE_OK(changed);
    const std::string top = "/" + rootUuid;
    CHECK((recorded(only<SymbolInstanceItem>(root), referenceOf) == Lines{"demo " + top + " R1"}));
    CHECK((recorded(only<SheetItem>(root), pageOf) == Lines{"demo " + top + " 2"}));
    CHECK(root._legacy().symbolInstances().empty());
    REQUIRE(root.sheetInstances().size() == 1);
    CHECK(root.sheetInstances()[0].path == "/");
    CHECK(root.serialize().has_value());

    REQUIRE(changed->size() == 2);
    const auto& middle = *changed->at(0).schematic;
    CHECK(changed->at(0).path.filename() == "middle.kicad_sch");
    Lines pages;
    for (const auto& item : middle.items()) {
        const auto records = recorded(qicad::get<SheetItem>(item), pageOf);
        pages.insert(pages.end(), records.begin(), records.end());
    }
    CHECK((pages == Lines{"demo " + top + "/" + id(1) + " 3", "demo " + top + "/" + id(1) + " 4"}));
    const auto& resistor = only<SymbolInstanceItem>(*changed->at(1).schematic);
    CHECK((recorded(resistor, referenceOf) == Lines{"demo " + top + left + " R2", "demo " + top + right + " R3"}));
    CHECK(resistor.properties.at(1).text.text == "4k7");
    CHECK(resistor.properties.at(2).text.text.empty());
    CHECK(changed->at(1).schematic->serialize().has_value());

    // Once is enough, and a later file has none to move.
    const auto again = root.upgradeInstances(alone);
    REQUIRE_OK(again);
    CHECK(again->empty());
}

TEST_CASE("schematic upgrade: what cannot be moved fails it whole") {
    const auto refusedWith = [](const std::string& records, const qicad::Environment& where, const std::string& why) {
        qicad::Schematic root = parsed(sheet(1, "leaf.kicad_sch") + sheet(2, "leaf.kicad_sch") + records);
        const auto result = root.upgradeInstances(where);
        REQUIRE(!result);
        if (result.error().message.find(why) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "expected \"" + why + "\" in: " + result.error().message);
        }
        CHECK(!root.serialize().has_value());
    };
    const auto where = environment({{"leaf.kicad_sch", parsed(symbol(8), leafUuid)}});
    // Nothing has that path, though a symbol has that UUID.
    refusedWith("(symbol_instances " + reference("/" + id(3) + "/" + id(8), "R2") + ")", where, "the reference R2 of the symbol /");
    refusedWith("(sheet_instances (path \"/" + id(1) + "/" + id(9) + "\" (page \"7\")))", where, "the page number of the sheet /");
    // The symbol has one value for both uses of its sheet.
    refusedWith("(symbol_instances " + reference("/" + id(1) + "/" + id(8), "R2", "(value \"1k\") (footprint \"\")") +
                    reference("/" + id(2) + "/" + id(8), "R3", "(value \"2k\") (footprint \"\")") + ")",
                where, "differs from one use of its sheet to another (\"1k\", \"2k\")");
    const std::string one = "(symbol_instances " + reference("/" + id(1) + "/" + id(8), "R2") + ")";
    refusedWith(one, environment({}), "leaf.kicad_sch");
    refusedWith(one, qicad::Environment{}, "its project is not known");

    // Nor can the references be changed until they are where they belong.
    qicad::Schematic root = parsed(sheet(1, "leaf.kicad_sch") + one);
    const auto annotated = root.annotate(where);
    REQUIRE(!annotated);
    CHECK(annotated.error().code == qicad::ErrorCode::ConversionRefused);
}
