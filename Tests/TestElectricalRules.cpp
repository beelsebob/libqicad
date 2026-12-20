/// @file
/// Electrical rule checking.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "NumberedSheets.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/SymbolLibraries.hpp"
#include "QiCad/Worksheet.hpp"
#include "TestFramework.hpp"

namespace {

    namespace erc = qicad::erc;
    using erc::Check;

    constexpr const char* effects = "(effects (font (size 1.27 1.27)))";
    constexpr const char* rootUuid = "a0000000-0000-4000-8000-000000000001";

    int nextId = 100;

    std::string uuid() {
        return "(uuid \"e0000000-0000-4000-8000-000000" + std::to_string(100000 + nextId++) + "\")";
    }

    std::string num(double v) {
        return std::to_string(v);
    }

    std::string wire(double x0, double y0, double x1, double y1) {
        return "(wire (pts (xy " + num(x0) + " " + num(y0) + ") (xy " + num(x1) + " " + num(y1) + ")) (stroke (width 0) (type default)) " + uuid() + ")";
    }

    std::string label(const std::string& kind, const std::string& text, double x, double y) {
        const std::string shape = kind == "global_label" || kind == "hierarchical_label" ? " (shape input)" : "";
        return "(" + kind + " \"" + text + "\"" + shape + " (at " + num(x) + " " + num(y) + " 0) " + effects + " " + uuid() + ")";
    }

    std::string text(const std::string& shown, double x, double y) {
        return "(text \"" + shown + "\" (at " + num(x) + " " + num(y) + " 0) " + effects + " " + uuid() + ")";
    }

    std::string noConnect(double x, double y) {
        return "(no_connect (at " + num(x) + " " + num(y) + ") " + uuid() + ")";
    }

    std::string sheet(const std::string& name, double x, double y) {
        return "(sheet (at " + num(x) + " " + num(y) + ") (size 10.16 10.16) " + uuid() + " (property \"Sheetname\" \"" + name + "\" (at " + num(x) + " " +
               num(y) + " 0) " + effects + ") (property \"Sheetfile\" \"missing-" + name + ".kicad_sch\" (at " + num(x) + " " + num(y + 11) + " 0) " + effects +
               "))";
    }

    /// `part` placed at (x, y) as `reference`: its pin 1 at (x - 2.54, y), any pin 2 at (x + 2.54, y).
    std::string placed(const std::string& part, const std::string& reference, double x, double y, int unit = 1, const std::string& value = "v") {
        const std::string u = std::to_string(unit);
        return "(symbol (lib_id \"" + part + "\") (at " + num(x) + " " + num(y) + " 0) (unit " + u +
               ") (body_style 1)"
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " +
               uuid() + " (property \"Reference\" \"" + reference + "\" (at 0 0 0) " + effects +
               ")"
               " (property \"Value\" \"" +
               value + "\" (at 0 0 0) " + effects +
               ")"
               " (instances (project \"p\" (path \"/" +
               rootUuid + "\" (reference \"" + reference + "\") (unit " + u + ")))))";
    }

    std::string pin(const char* type, double x, const char* name, const char* number, bool hidden = false) {
        return std::string("(pin ") + type + " line (at " + num(x) + " 0 0) (length 1)" + (hidden ? " (hide yes)" : "") + " (name \"" + name + "\" " + effects +
               ") (number \"" + number + "\" " + effects + "))";
    }

    std::string library() {
        const auto part = [](const std::string& id, const std::string& body, const std::string& flags = "") {
            const std::string name = id.substr(id.find(':') + 1);
            return "(symbol \"" + id + "\"" + flags + " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes)" + body + ")";
        };
        return "(lib_symbols " + part("L:R", "(symbol \"R_1_1\" " + pin("passive", -2.54, "", "1") + pin("passive", 2.54, "", "2") + ")") +
               part("L:IN", "(symbol \"IN_1_1\" " + pin("input", -2.54, "IN", "1") + ")") +
               part("L:OUT", "(symbol \"OUT_1_1\" " + pin("output", -2.54, "OUT", "1") + ")") +
               part("L:U", "(symbol \"U_1_1\" " + pin("passive", -2.54, "A", "1") + ") (symbol \"U_2_1\" " + pin("input", -2.54, "B", "2") + ")") +
               part("P:GND", "(symbol \"GND_1_1\" " + pin("power_in", 0, "GND", "1", true) + ")", " (power global)") +
               part("P:FLG", "(symbol \"FLG_1_1\" " + pin("power_out", 0, "pwr", "1", true) + ")", " (power global)") + ")";
    }

    qicad::Schematic schematic(const std::string& items) {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" +
                                              library() + items + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    qicad::Environment shown(const qicad::Schematic& root, qicad::Environment environment = {}) {
        return environment.forSchematic(root, "root.kicad_sch");
    }

    erc::Report checked(const qicad::Schematic& root, std::optional<erc::RuleSet> rules = std::nullopt, qicad::Environment environment = {}) {
        environment = shown(root, std::move(environment));
        auto report = root.checkElectricalRulesAndWait(rules ? std::move(*rules) : root.electricalRules(environment), environment);
        REQUIRE(report.has_value());
        return std::move(*report);
    }

    std::size_t count(const erc::Report& report, Check check) {
        return static_cast<std::size_t>(std::ranges::count_if(report.violations, [&](const erc::Violation& v) { return v.check == check; }));
    }

    const erc::Violation& first(const erc::Report& report, Check check) {
        const auto found = std::ranges::find_if(report.violations, [&](const erc::Violation& v) { return v.check == check; });
        REQUIRE(found != report.violations.end());
        return *found;
    }

    qicad::Project projectWith(const std::string& json) {
        auto parsed = qicad::Project::parse(json);
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

}  // namespace

TEST_CASE("erc: the checks, their keys, defaults and marker types") {
    CHECK(erc::allChecks().size() == static_cast<std::size_t>(Check::PinToPinError) + 1);
    for (const Check check : erc::allChecks()) {
        const auto back = erc::check(erc::to_string(check));
        REQUIRE(back.has_value());
        CHECK(*back == (check == Check::PinToPinError ? Check::PinToPin : check));
    }
    CHECK(erc::to_string(Check::GenericError) == "generic-error");
    CHECK(erc::defaultSeverity(Check::FourWayJunction) == qicad::Severity::Ignore);
    CHECK(erc::defaultSeverity(Check::PinToPin) == qicad::Severity::Warning);
    CHECK(erc::defaultSeverity(Check::PinToPinError) == qicad::Severity::Error);
    CHECK(erc::to_string(erc::markerType(Check::PinToPin)) == "ERCET_PIN_TO_PIN_WARNING");
    CHECK(erc::to_string(erc::markerType(Check::PinToPinError)) == "ERCET_PIN_TO_PIN_ERROR");
    CHECK(erc::to_string(erc::markerType(Check::DifferentUnitFootprint)) == "ERCET_DIFFERENT_UNIT_FP");
    CHECK(erc::markerType("ERCET_POWERPIN_NOT_DRIVEN") == erc::MarkerType::PowerPinNotDriven);
    CHECK(!erc::markerType("ERCET_NONSENSE"));
    // The default matrix: output to output is an error, unspecified to input a warning.
    const auto map = erc::defaultPinMap();
    CHECK(map[1][1] == qicad::project::PinConflict::Error);
    CHECK(map[6][0] == qicad::project::PinConflict::Warning);
    CHECK(map[4][4] == qicad::project::PinConflict::Ok);
}

TEST_CASE("erc: exclusions decode from objects and legacy strings, and encode back") {
    const auto json = qicad::Json::parse(R"({"marker": {"error_type": "ERCET_PIN_NOT_CONNECTED", "position": {"x_nm": "25400000", "y_nm": "12700000"},
        "items": [{"value": "11111111-1111-4111-8111-111111111111"}],
        "sheet_specific_path": {"path": [{"value": "22222222-2222-4222-8222-222222222222"}]},
        "main_item_sheet_path": {"path": [{"value": "22222222-2222-4222-8222-222222222222"}]}}, "comment": "Intentional"})");
    const auto exclusion = erc::decodeExclusion(json);
    REQUIRE(exclusion.has_value());
    CHECK(exclusion->marker.type == erc::MarkerType::PinNotConnected);
    CHECK(exclusion->marker.xNanometres == 25400000);
    CHECK(exclusion->marker.yNanometres == 12700000);
    REQUIRE(exclusion->marker.items.size() == 1);
    CHECK(exclusion->marker.sheetSpecificPath.has_value());
    CHECK(!exclusion->marker.auxItemSheetPath.has_value());
    CHECK(exclusion->comment == std::optional<std::string>("Intentional"));
    CHECK(erc::decodeExclusion(erc::encode(*exclusion)) == exclusion);

    // Legacy: the settings key, and internal units of 100 nm.
    const auto legacy = erc::decodeExclusion(qicad::Json("label_dangling|254000|127000|11111111-1111-4111-8111-111111111111|"));
    REQUIRE(legacy.has_value());
    CHECK(legacy->marker.type == erc::MarkerType::LabelNotConnected);
    CHECK(legacy->marker.xNanometres == 25400000);
    CHECK(legacy->marker.items.size() == 1);
    CHECK(!legacy->marker.sheetSpecificPath.has_value());
    // Not the marker type's name.
    CHECK(!erc::decodeExclusion(qicad::Json("ERCET_LABEL_NOT_CONNECTED|254000|127000|11111111-1111-4111-8111-111111111111|")).has_value());
    CHECK(!erc::decodeExclusion(qicad::Json("label_dangling|1|2")).has_value());
    // With paths: each slash-prefixed, the root's UUID first, empty parts ignored.
    const auto pathed =
        erc::decodeExclusion(qicad::Json("pin_not_connected|0|0|11111111-1111-4111-8111-111111111111||/22222222-2222-4222-8222-222222222222/"
                                         "/33333333-3333-4333-8333-333333333333|/22222222-2222-4222-8222-222222222222|"));
    REQUIRE(pathed.has_value());
    CHECK((pathed->marker.sheetSpecificPath == std::optional<erc::SheetPath>(erc::SheetPath{
                                                   qicad::Uuid("22222222-2222-4222-8222-222222222222"), qicad::Uuid("33333333-3333-4333-8333-333333333333")})));
    CHECK(pathed->marker.mainItemSheetPath->size() == 1);
    CHECK(!pathed->marker.auxItemSheetPath.has_value());
    CHECK(!erc::decodeExclusion(qicad::Json::parse(R"({"marker": {"error_type": "NOPE"}})")).has_value());
}

TEST_CASE("erc: a project's severities, pin matrix and exclusions make the rule set") {
    const qicad::Project project = projectWith(R"json({"meta": {"filename": "p.kicad_pro", "version": 3}, "schematic": {"connection_grid_size": 25.0}, "erc": {
        "rule_severities": {"pin_not_connected": "warning", "four_way_junction": "error", "generic-error": "ignore", "unresolved_variable": "ignore",
                            "pin_to_pin": "error"},
        "erc_exclusions": [42, {"marker": {"error_type": "ERCET_WIRE_DANGLING", "position": {"x_nm": "0", "y_nm": "0"}, "items": []}}]}})json");
    qicad::Environment environment;
    environment.project = &project;
    const auto root = schematic("");
    const erc::RuleSet rules = root.electricalRules(environment);
    CHECK(rules.checks.at(Check::PinNotConnected) == qicad::Severity::Warning);
    CHECK(rules.checks.at(Check::FourWayJunction) == qicad::Severity::Error);
    CHECK(rules.checks.at(Check::Unannotated) == qicad::Severity::Error);
    // Assertions keep their own severities (unresolved_variable at ignore stops
    // them being looked for at all).
    CHECK(rules.checks.at(Check::GenericError) == qicad::Severity::Error);
    CHECK(rules.checks.at(Check::GenericWarning) == qicad::Severity::Warning);
    CHECK(rules.checks.at(Check::UnresolvedVariable) == qicad::Severity::Ignore);
    // pin_to_pin cannot make the matrix's warnings errors.
    CHECK(rules.checks.at(Check::PinToPin) == qicad::Severity::Warning);
    CHECK(rules.checks.at(Check::PinToPinError) == qicad::Severity::Error);
    // The connection grid, from mils.
    CHECK(std::abs(rules.connectionGrid - 0.635) < 1e-9);
    CHECK(std::abs(root.electricalRules({}).connectionGrid - 1.27) < 1e-9);
    CHECK(project.schematicSettings()->connectionGridSize == std::optional<double>(25.0));
    CHECK(rules.exclusions.size() == 1);
    CHECK(rules.warnings.size() == 1);

    // 25 to 10000 mil once rounded to 100 nm, else 50 mil, with a warning.
    const auto grid = [&](const std::string& mils) {
        const qicad::Project gridded =
            projectWith(R"({"meta": {"filename": "p.kicad_pro", "version": 3}, "schematic": {"connection_grid_size": )" + mils + "}}");
        qicad::Environment in;
        in.project = &gridded;
        const erc::RuleSet set = root.electricalRules(in);
        return std::pair(set.connectionGrid, set.warnings.size());
    };
    CHECK(std::abs(grid("24.999").first - 0.635) < 1e-9);
    CHECK(grid("24.999").second == 0);
    CHECK(std::abs(grid("10000").first - 254.0) < 1e-9);
    CHECK(std::abs(grid("20").first - 1.27) < 1e-9);
    CHECK(grid("20").second == 1);
    CHECK(std::abs(grid("10001").first - 1.27) < 1e-9);
    CHECK(std::abs(grid("-50").first - 1.27) < 1e-9);
}

TEST_CASE("erc: a lone resistor's pins are not connected, and wired pins are") {
    const auto lone = checked(schematic(placed("L:R", "R1", 25.4, 25.4)));
    CHECK_EQ(lone.violations.size(), std::size_t{2});
    CHECK_EQ(count(lone, Check::PinNotConnected), std::size_t{2});
    const erc::Violation& violation = lone.violations.front();
    CHECK(violation.severity == qicad::Severity::Error);
    REQUIRE(violation.items.size() == 1);
    CHECK(violation.items[0].kind == erc::ItemKind::Pin);
    CHECK(violation.items[0].reference == "R1");
    CHECK(violation.items[0].text == "1");
    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == erc::MarkerType::PinNotConnected);
    CHECK(violation.marker->xNanometres == 22860000);
    CHECK(violation.marker->yNanometres == 25400000);
    CHECK(violation.marker->sheetSpecificPath == std::optional<erc::SheetPath>(erc::SheetPath{qicad::Uuid(rootUuid)}));
    CHECK(erc::describe(violation) == "Pin not connected: pin 1 of R1");
    CHECK(erc::totals(lone).errors == 2);

    // R1 pin 2 wired to R2 pin 1: only the outer pins are left.
    const auto pair = checked(schematic(placed("L:R", "R1", 25.4, 25.4) + placed("L:R", "R2", 38.1, 25.4) + wire(27.94, 25.4, 35.56, 25.4)));
    CHECK_EQ(count(pair, Check::PinNotConnected), std::size_t{2});
    CHECK_EQ(count(pair, Check::UnconnectedWireEndpoint), std::size_t{0});
    // A no-connect flag on a pin says it is meant to be so.
    const auto flagged = checked(schematic(placed("L:R", "R1", 25.4, 25.4) + noConnect(22.86, 25.4)));
    CHECK_EQ(count(flagged, Check::PinNotConnected), std::size_t{1});
    CHECK_EQ(count(flagged, Check::NoConnectDangling), std::size_t{0});
    CHECK_EQ(count(flagged, Check::NoConnectConnected), std::size_t{0});
}

TEST_CASE("erc: wires and flags with nothing to connect") {
    const auto report = checked(schematic(wire(25.4, 25.4, 50.8, 25.4) + noConnect(76.2, 76.2)));
    CHECK_EQ(count(report, Check::WireDangling), std::size_t{1});
    CHECK_EQ(count(report, Check::UnconnectedWireEndpoint), std::size_t{2});
    CHECK_EQ(count(report, Check::NoConnectDangling), std::size_t{1});
    CHECK(first(report, Check::WireDangling).items.at(0).kind == erc::ItemKind::Wire);
    CHECK(first(report, Check::WireDangling).marker->sheetSpecificPath.has_value());
    CHECK(!first(report, Check::WireDangling).marker->mainItemSheetPath.has_value());
    // Its wires by UUID, whatever their order in the file, at the first one's first end.
    const std::string low = "e0000000-0000-4000-8000-000000000001";
    const auto ordered = checked(
        schematic(wire(25.4, 25.4, 38.1, 25.4) + "(wire (pts (xy 50.8 25.4) (xy 38.1 25.4)) (stroke (width 0) (type default)) (uuid \"" + low + "\"))"));
    const erc::Violation& floating = first(ordered, Check::WireDangling);
    REQUIRE(floating.items.size() == 2);
    CHECK(floating.items[0].uuid == qicad::Uuid(low));
    CHECK(floating.locations.at(0).point.x() == 50.8);
    // A no-connect flag joining two pins is a connected flag.
    const auto joined =
        checked(schematic(placed("L:R", "R1", 25.4, 25.4) + placed("L:R", "R2", 38.1, 25.4) + wire(27.94, 25.4, 35.56, 25.4) + noConnect(27.94, 25.4)));
    CHECK_EQ(count(joined, Check::NoConnectConnected), std::size_t{1});
    // The pin first, then the flag; its main item's path, and no auxiliary one.
    const erc::Violation& conflict = first(joined, Check::NoConnectConnected);
    REQUIRE(conflict.items.size() == 2);
    CHECK(conflict.items[0].kind == erc::ItemKind::Pin);
    CHECK(conflict.items[1].kind == erc::ItemKind::NoConnect);
    CHECK(conflict.marker->mainItemSheetPath.has_value());
    CHECK(!conflict.marker->auxItemSheetPath.has_value());
    // A flag on a hierarchical label is a termination; a root hierarchical label
    // is not connected, a marker with no sheet paths at all.
    const auto ended = checked(schematic(label("hierarchical_label", "H", 25.4, 25.4) + noConnect(25.4, 25.4)));
    CHECK_EQ(count(ended, Check::NoConnectDangling), std::size_t{0});
    CHECK_EQ(count(ended, Check::NoConnectConnected), std::size_t{0});
    const erc::Violation& rootLabel = first(ended, Check::PinNotConnected);
    CHECK(!rootLabel.marker->sheetSpecificPath.has_value());
    CHECK(!rootLabel.marker->mainItemSheetPath.has_value());
}

TEST_CASE("erc: pin compatibility follows the matrix, one finding per pin") {
    const std::string outputs = placed("L:OUT", "U1", 25.4, 25.4) + placed("L:OUT", "U2", 38.1, 25.4) + wire(22.86, 25.4, 35.56, 25.4);
    const auto root = schematic(outputs);
    const auto report = checked(root);
    CHECK_EQ(count(report, Check::PinToPinError), std::size_t{1});
    CHECK_EQ(count(report, Check::PinToPin), std::size_t{0});
    const erc::Violation& error = first(report, Check::PinToPinError);
    CHECK(error.severity == qicad::Severity::Error);
    CHECK(error.marker->type == erc::MarkerType::PinToPinError);
    CHECK(error.items.size() == 2);
    CHECK(erc::describe(error) == "Conflicting pin types connected (output and output): pin 1 (OUT) of U1, pin 1 (OUT) of U2");

    // The matrix decides: made a warning, it is reported as one.
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.pinMap[1][1] = qicad::project::PinConflict::Warning;
    const auto warned = checked(root, rules);
    CHECK_EQ(count(warned, Check::PinToPin), std::size_t{1});
    CHECK_EQ(count(warned, Check::PinToPinError), std::size_t{0});
    // An ignored classification is set aside.
    rules.checks[Check::PinToPin] = qicad::Severity::Ignore;
    CHECK_EQ(count(checked(root, rules), Check::PinToPin), std::size_t{0});
}

TEST_CASE("erc: inputs need a driver, and power inputs a power output") {
    const std::string inputs = placed("L:IN", "U1", 25.4, 25.4) + placed("L:IN", "U2", 38.1, 25.4) + wire(22.86, 25.4, 35.56, 25.4);
    const auto root = schematic(inputs);
    CHECK_EQ(count(checked(root), Check::PinNotDriven), std::size_t{1});
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.showAllErrors = true;
    CHECK_EQ(count(checked(root, rules), Check::PinNotDriven), std::size_t{2});
    // A resistor drives them.
    CHECK_EQ(count(checked(schematic(inputs + placed("L:R", "R1", 50.8, 25.4) + wire(35.56, 25.4, 48.26, 25.4))), Check::PinNotDriven), std::size_t{0});

    const std::string ground = placed("P:GND", "#PWR01", 25.4, 25.4, 1, "GND") + placed("L:R", "R1", 30.48, 25.4) + wire(25.4, 25.4, 27.94, 25.4);
    const auto undriven = checked(schematic(ground));
    CHECK_EQ(count(undriven, Check::PowerPinNotDriven), std::size_t{1});
    CHECK(first(undriven, Check::PowerPinNotDriven).items.at(0).net == "GND");
    CHECK_EQ(count(checked(schematic(ground + placed("P:FLG", "#FLG01", 25.4, 25.4, 1, "PWR_FLAG"))), Check::PowerPinNotDriven), std::size_t{0});
}

TEST_CASE("erc: names at odds on a wire, and labels connected to too little") {
    const auto names = checked(schematic(wire(25.4, 25.4, 50.8, 25.4) + label("label", "A", 25.4, 25.4) + label("label", "B", 50.8, 25.4)));
    CHECK_EQ(count(names, Check::MultipleNetNames), std::size_t{1});
    CHECK((std::get<erc::Names>(first(names, Check::MultipleNetNames).detail).names == std::vector<std::string>{"A", "B"}));

    const auto labels =
        checked(schematic(label("label", "X", 76.2, 76.2) + placed("L:R", "R1", 25.4, 25.4) + wire(22.86, 25.4, 12.7, 25.4) + label("label", "Y", 12.7, 25.4)));
    CHECK_EQ(count(labels, Check::LabelDangling), std::size_t{1});
    CHECK(first(labels, Check::LabelDangling).items.at(0).text == "X");
    CHECK_EQ(count(labels, Check::IsolatedPinLabel), std::size_t{1});
    CHECK(first(labels, Check::IsolatedPinLabel).items.at(0).text == "Y");

    const auto similar = checked(schematic(label("label", "SDA", 25.4, 25.4) + label("label", "sda", 50.8, 50.8) + label("label", "+5V", 76.2, 76.2) +
                                           label("label", "5v", 101.6, 101.6)));
    CHECK_EQ(count(similar, Check::SimilarLabels), std::size_t{2});

    // Split at the last digit: 3V3 is not +3.3V, but 4k7 is 4.7k.
    // (Made in order, as the one with the lesser UUID is named first.)
    const std::string lesser = label("label", "4k7", 76.2, 76.2);
    const std::string greater = label("label", "4.7k", 101.6, 101.6);
    const auto values = checked(schematic(label("label", "3V3", 25.4, 25.4) + label("label", "+3.3V", 50.8, 50.8) + lesser + greater));
    REQUIRE(count(values, Check::SimilarLabels) == 1);
    const erc::Violation& alike = first(values, Check::SimilarLabels);
    CHECK((std::get<erc::Names>(alike.detail).names == std::vector<std::string>{"4k7", "4.7k"}));
    CHECK(alike.locations.at(0).point.x() == 76.2);
    CHECK(alike.marker->auxItemSheetPath.has_value());

    // A local and a global name alike: at the global one, which comes first.
    const auto same = checked(schematic(label("label", "SIG", 25.4, 25.4) + label("global_label", "SIG", 50.8, 50.8)));
    const erc::Violation& clash = first(same, Check::SameLocalGlobalLabel);
    CHECK(clash.items.at(0).kind == erc::ItemKind::GlobalLabel);
    CHECK(clash.locations.at(0).point.x() == 50.8);
}

TEST_CASE("erc: geometry: off the grid, and four ends at one point") {
    const auto off = checked(schematic(wire(25.4, 25.4, 26.0, 25.4)));
    CHECK_EQ(count(off, Check::EndpointOffGrid), std::size_t{1});
    CHECK(first(off, Check::EndpointOffGrid).locations.at(0).point.x() == 26.0);
    CHECK(first(off, Check::EndpointOffGrid).marker->mainItemSheetPath.has_value());
    // A finer grid accepts it.
    const auto root = schematic(wire(25.4, 25.4, 26.0, 25.4));
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.connectionGrid = 0.1;
    CHECK_EQ(count(checked(root, rules), Check::EndpointOffGrid), std::size_t{0});

    const auto star =
        checked(schematic(wire(25.4, 25.4, 25.4, 12.7) + wire(25.4, 25.4, 25.4, 38.1) + wire(25.4, 25.4, 12.7, 25.4) + wire(25.4, 25.4, 38.1, 25.4)));
    CHECK_EQ(count(star, Check::FourWayJunction), std::size_t{1});
    CHECK(first(star, Check::FourWayJunction).severity == qicad::Severity::Ignore);
    CHECK(erc::totals(star).ignored == 1);
}

TEST_CASE("erc: units and annotation") {
    const auto missing = checked(schematic(placed("L:U", "U1", 25.4, 25.4, 1)));
    CHECK_EQ(count(missing, Check::MissingUnit), std::size_t{1});
    CHECK_EQ(count(missing, Check::MissingInputPin), std::size_t{1});
    CHECK_EQ(count(missing, Check::MissingBidiPin), std::size_t{0});
    CHECK((std::get<erc::MissingUnits>(first(missing, Check::MissingUnit).detail).units == std::vector<std::string>{"B"}));
    CHECK_EQ(count(checked(schematic(placed("L:U", "U1", 25.4, 25.4, 1) + placed("L:U", "U1", 50.8, 25.4, 2))), Check::MissingUnit), std::size_t{0});
    // Two units of one reference with different values.
    const auto values = checked(schematic(placed("L:U", "U1", 25.4, 25.4, 1, "a") + placed("L:U", "U1", 50.8, 25.4, 2, "b")));
    CHECK_EQ(count(values, Check::UnitValueMismatch), std::size_t{1});

    const auto annotation = checked(schematic(placed("L:R", "R?", 25.4, 25.4) + placed("L:R", "R1", 50.8, 25.4) + placed("L:R", "R1", 76.2, 25.4)));
    CHECK_EQ(count(annotation, Check::Unannotated), std::size_t{1});
    CHECK_EQ(count(annotation, Check::DuplicateReference), std::size_t{1});

    // Only the first, by reference, of the unannotated and extra units.
    const auto stops = checked(schematic(placed("L:R", "R?", 25.4, 25.4) + placed("L:R", "C?", 50.8, 25.4) + placed("L:U", "U1", 76.2, 25.4, 3)));
    CHECK_EQ(count(stops, Check::Unannotated) + count(stops, Check::ExtraUnits), std::size_t{1});
    const erc::Violation& unannotated = first(stops, Check::Unannotated);
    CHECK(unannotated.items.at(0).reference == "C?");
    // Annotation markers have no sheet paths, and are grouped under the root.
    CHECK(!unannotated.marker->sheetSpecificPath.has_value());
    CHECK(!unannotated.marker->mainItemSheetPath.has_value());
    // A missing unit's pins include those its units share, of every style.
    CHECK_EQ(count(missing, Check::MissingPowerPin), std::size_t{0});
}

TEST_CASE("erc: text variables and assertions, and sheet names") {
    const auto report =
        checked(schematic(text("${NOPE} and ${PROJECTNAME}", 25.4, 25.4) + text("${ERC_WARNING check this}", 50.8, 25.4) + text("\\\\${ESCAPED}", 76.2, 25.4)));
    CHECK_EQ(count(report, Check::UnresolvedVariable), std::size_t{1});
    CHECK(std::get<erc::UnresolvedReference>(first(report, Check::UnresolvedVariable).detail).reference == "${NOPE}");
    CHECK_EQ(count(report, Check::GenericWarning), std::size_t{1});
    CHECK(std::get<erc::Assertion>(first(report, Check::GenericWarning).detail).message == "check this");
    CHECK(first(report, Check::GenericWarning).severity == qicad::Severity::Warning);

    const auto sheets = checked(schematic(sheet("Child", 25.4, 25.4) + sheet("child", 76.2, 25.4)));
    CHECK_EQ(count(sheets, Check::DuplicateSheetNames), std::size_t{1});
    // At the first sheet, both items' paths named.
    const erc::Violation& twice = first(sheets, Check::DuplicateSheetNames);
    CHECK(twice.locations.at(0).point.x() == 25.4);
    CHECK(twice.marker->auxItemSheetPath.has_value());
}

TEST_CASE("erc: assertions: warnings first, as written, and only with unresolved variables") {
    const auto root = schematic(text("${ERC_ERROR b}${ERC_WARNING a}", 25.4, 25.4) + text("${ERC_WARNING ${NOPE}}", 50.8, 25.4) + text("${NOPE}", 76.2, 25.4) +
                                placed("L:R", "R1", 101.6, 25.4, 1, "${NOPE}"));
    const auto report = checked(root);
    std::vector<std::string> messages;
    for (const auto& violation : report.violations) {
        if (violation.check == Check::GenericWarning || violation.check == Check::GenericError) {
            messages.push_back(std::get<erc::Assertion>(violation.detail).message);
        }
    }
    // Each message runs to the first closing brace, not expanded.
    CHECK((messages == std::vector<std::string>{"a", "b", "${NOPE"}));
    // Text with an assertion is not checked for variables too.
    CHECK_EQ(count(report, Check::UnresolvedVariable), std::size_t{2});
    // A field is located by its text as stored, its symbol the marker's item.
    const auto field = std::ranges::find_if(
        report.violations, [](const erc::Violation& v) { return v.check == Check::UnresolvedVariable && v.items.at(0).kind == erc::ItemKind::Field; });
    REQUIRE(field != report.violations.end());
    CHECK(!field->marker->child.has_value());
    CHECK(field->marker->items.size() == 1);
    CHECK(field->marker->mainItemSheetPath.has_value());
    CHECK(field->items.at(0).name == "Value");
    // A field's assertion is located by the field's text, as stored.
    const auto asserted = checked(schematic(placed("L:R", "R1", 25.4, 25.4, 1, "${ERC_ERROR bad}")));
    REQUIRE(count(asserted, Check::GenericError) == 1);
    CHECK(first(asserted, Check::GenericError).marker->child == std::optional<std::string>("${ERC_ERROR bad}"));
    CHECK(first(asserted, Check::GenericError).marker->items.size() == 1);

    // Ignoring unresolved variables stops assertions being looked for at all.
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.checks[Check::UnresolvedVariable] = qicad::Severity::Ignore;
    const auto quiet = checked(root, rules);
    CHECK_EQ(count(quiet, Check::GenericWarning) + count(quiet, Check::GenericError), std::size_t{0});
    CHECK_EQ(count(quiet, Check::UnresolvedVariable), std::size_t{2});
    CHECK(first(quiet, Check::UnresolvedVariable).severity == qicad::Severity::Ignore);
}

TEST_CASE("erc: the worksheet's text is checked on each page") {
    const auto worksheet = qicad::Worksheet::parse("(kicad_wks (version 20231118) (generator test) (tbtext \"${NOPE_WKS}\" (name \"\") (pos 50 50)))");
    REQUIRE(worksheet.has_value());
    qicad::Environment environment;
    environment.stylesheet.edit().worksheet = worksheet->content();
    const auto report = checked(schematic(""), std::nullopt, environment);
    REQUIRE(count(report, Check::UnresolvedVariable) == 1);
    const erc::Violation& found = first(report, Check::UnresolvedVariable);
    CHECK(found.items.at(0).kind == erc::ItemKind::WorksheetText);
    // No item of the schematic's: its sheet instance's path only, and no child.
    CHECK(found.marker->items.empty());
    CHECK(!found.marker->child.has_value());
    CHECK(found.marker->sheetSpecificPath.has_value());
    CHECK(!found.marker->mainItemSheetPath.has_value());
    // Reports say it is in the drawing sheet, and name no item.
    erc::ReportFileOptions options;
    const std::string text = erc::reportFile(report, options);
    CHECK(text.find("[unresolved_variable]: Unresolved text variable in drawing sheet (${NOPE_WKS})\n    ; error\n\n") != std::string::npos);
    const auto asserting = qicad::Worksheet::parse("(kicad_wks (version 20231118) (generator test) (tbtext \"${ERC_WARNING w}\" (name \"\") (pos 50 50)))");
    REQUIRE(asserting.has_value());
    environment.stylesheet.edit().worksheet = asserting->content();
    const std::string asserted = erc::reportFile(checked(schematic(""), std::nullopt, environment), options);
    CHECK(asserted.find("[generic-warning]: Assertion warning (w) (in drawing sheet)\n") != std::string::npos);
    // Without a worksheet, nothing.
    environment.stylesheet.edit().schematic.drawing.worksheet = false;
    CHECK_EQ(count(checked(schematic(""), std::nullopt, environment), Check::UnresolvedVariable), std::size_t{0});
}

TEST_CASE("erc: the pin matrix is read in the pins' sorted order") {
    // U1's pin is an input and U2's an output: the pair is (input, output).
    const auto root = schematic(placed("L:IN", "U1", 25.4, 25.4) + placed("L:OUT", "U2", 38.1, 25.4) + wire(22.86, 25.4, 35.56, 25.4));
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.pinMap[0][1] = qicad::project::PinConflict::Error;
    CHECK_EQ(count(checked(root, rules), Check::PinToPinError), std::size_t{1});
    // The other entry is not consulted.
    rules.pinMap[0][1] = qicad::project::PinConflict::Ok;
    rules.pinMap[1][0] = qicad::project::PinConflict::Error;
    CHECK_EQ(count(checked(root, rules), Check::PinToPinError), std::size_t{0});
    // A matrix warning is a warning, whatever pin_to_pin's severity.
    rules.pinMap[0][1] = qicad::project::PinConflict::Warning;
    rules.checks[Check::PinToPin] = qicad::Severity::Error;
    const auto warned = checked(root, rules);
    REQUIRE(count(warned, Check::PinToPin) == 1);
    CHECK(first(warned, Check::PinToPin).severity == qicad::Severity::Warning);
    CHECK(first(warned, Check::PinToPin).marker->auxItemSheetPath.has_value());
}

TEST_CASE("erc: reports in KiCad's text and JSON forms") {
    const auto root = schematic(placed("L:R", "R1", 25.4, 25.4));
    const auto report = checked(root);
    erc::ReportFileOptions options;
    options.schematicName = "root.kicad_sch";
    options.created = "2026-12-06T10:00:00";
    options.checks = root.electricalRules(shown(root)).checks;
    std::string ignored;
    for (const Check check : erc::allChecks()) {
        if (check != Check::PinToPinError && options.checks.at(check) == qicad::Severity::Ignore) {
            ignored += "    - " + std::string(erc::title(check)) + "\n";
        }
    }
    CHECK(!ignored.empty());
    CHECK_EQ(erc::reportFile(report, options),
             "ERC report (2026-12-06T10:00:00, Encoding UTF8)\n"
             "Report includes: Errors, Warnings\n"
             "\n"
             "***** Sheet /\n"
             "[pin_not_connected]: Pin not connected\n"
             "    ; error\n"
             "    @(22.86 mm, 25.40 mm): Symbol R1 Pin 1 [Passive, Line]\n"
             "[pin_not_connected]: Pin not connected\n"
             "    ; error\n"
             "    @(27.94 mm, 25.40 mm): Symbol R1 Pin 2 [Passive, Line]\n"
             "\n"
             " ** ERC messages: 2  Errors 2  Warnings 0\n"
             "\n"
             " ** Ignored checks:\n" +
                 ignored);

    // Excluded violations, when asked for, with their comments.
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.exclusions.push_back(*erc::exclusion(report.violations[0], "on purpose"));
    const auto excluded = checked(root, rules);
    options.exclusions = true;
    const std::string text = erc::reportFile(excluded, options);
    CHECK(text.find("Report includes: Errors, Warnings, Exclusions\n") != std::string::npos);
    CHECK(text.find("    ; error (excluded)\n    on purpose\n") != std::string::npos);
    CHECK(text.find(" ** ERC messages: 2  Errors 2  Warnings 0\n") != std::string::npos);
    options.exclusions = false;
    CHECK(erc::reportFile(excluded, options).find(" ** ERC messages: 1  Errors 1  Warnings 0\n") != std::string::npos);

    // Inches to three places, mils to none, and a small value in scientific notation.
    options.exclusions = false;
    options.units = erc::ReportUnits::Inches;
    CHECK(erc::reportFile(report, options).find("    @(0.900 in, 1.000 in): Symbol R1 Pin 1 [Passive, Line]\n") != std::string::npos);
    options.units = erc::ReportUnits::Mils;
    CHECK(erc::reportFile(report, options).find("    @(900 mils, 1000 mils): Symbol R1 Pin 1 [Passive, Line]\n") != std::string::npos);
    options.units = erc::ReportUnits::Millimetres;
    const auto near = checked(schematic(placed("L:R", "R1", 2.54004, 25.4)));
    CHECK(erc::reportFile(near, options).find("    @(4.000e-05 mm, 25.40 mm): Symbol R1 Pin 1 [Passive, Line]\n") != std::string::npos);

    options.units = erc::ReportUnits::Mils;
    options.exclusions = true;
    const qicad::OrderedJson json = erc::reportJson(excluded, options);
    std::vector<std::string> keys;
    for (auto it = json.begin(); it != json.end(); ++it) {
        keys.push_back(it.key());
    }
    CHECK((keys ==
           std::vector<std::string>{"$schema", "source", "date", "kicad_version", "coordinate_units", "included_severities", "sheets", "ignored_checks"}));
    CHECK(json["$schema"] == "https://schemas.kicad.org/erc.v1.json");
    CHECK(json["source"] == "root.kicad_sch");
    CHECK(json["coordinate_units"] == "mils");
    CHECK(json["included_severities"].size() == 3);
    REQUIRE(json["sheets"].size() == 1);
    CHECK(json["sheets"][0]["path"] == "/");
    const auto& violations = json["sheets"][0]["violations"];
    REQUIRE(violations.size() == 2);
    CHECK(violations[0]["type"] == "pin_not_connected");
    CHECK(violations[0]["severity"] == "error");
    CHECK(violations[0]["excluded"] == true);
    CHECK(violations[0]["comment"] == "on purpose");
    CHECK(!violations[1].contains("excluded"));
    // 22.86 mm is 900 mil.
    CHECK(std::abs(violations[0]["items"][0]["pos"]["x"].get<double>() - 900.0) < 1e-6);
    CHECK(json["ignored_checks"][0].contains("key"));
}

TEST_CASE("erc: exclusions mark what they match") {
    const auto root = schematic(placed("L:R", "R1", 25.4, 25.4));
    const auto report = checked(root);
    REQUIRE(report.violations.size() == 2);
    const auto exclusion = erc::exclusion(report.violations[0], "on purpose");
    REQUIRE(exclusion.has_value());
    erc::RuleSet rules = root.electricalRules(shown(root));
    rules.exclusions.push_back(*erc::decodeExclusion(erc::encode(*exclusion)));
    const auto excluded = checked(root, rules);
    REQUIRE(excluded.violations.size() == 2);
    CHECK(excluded.violations[0].exclusion == exclusion);
    CHECK(!excluded.violations[1].exclusion);
    CHECK((erc::totals(excluded) == erc::Totals{1, 0, 0, 1}));
    const qicad::Json json = erc::encode(excluded);
    CHECK(json["totals"]["excluded"] == 1);
    CHECK(json["violations"][0]["check"] == "pin_not_connected");
    CHECK(json["violations"][0]["exclusion"]["comment"] == "on purpose");
    // What no file holds is skipped, and said so.
    CHECK(std::ranges::any_of(excluded.skipped, [](const erc::SkippedCheck& s) { return s.check == Check::LibSymbolIssues; }));
    const auto groups = erc::bySheet(excluded);
    REQUIRE(groups.size() == 1);
    CHECK(groups[0].violations.size() == 2);
}

TEST_CASE("erc: the ElectricalRules job reports as a direct check does") {
    auto root = schematic(placed("L:R", "R1", 25.4, 25.4));
    const qicad::Environment environment = shown(root);
    root.setStandardInputs(environment);
    root.startJob<qicad::schematic::JobKind::ElectricalRules>();
    root.waitForJobs();
    const auto report = root.electricalRuleReport();
    REQUIRE(report != nullptr);
    CHECK(root.isCurrent(*report));
    const auto direct = root.checkElectricalRulesAndWait(environment);
    REQUIRE(direct.has_value());
    CHECK(report->violations == direct->violations);
    CHECK(root.connectivity() != nullptr);
    // Progress reaches its total.
    std::size_t last = 0;
    std::size_t total = 1;
    REQUIRE(root.checkElectricalRulesAndWait(environment,
                                             [&](const erc::Progress& progress) {
                                                 last = progress.checked;
                                                 total = progress.total;
                                             })
                .has_value());
    CHECK(last == total);
}

TEST_CASE("erc: sheet pins and hierarchical labels must match on each use of a sheet") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_test";
    fs::remove_all(directory);
    fs::create_directories(directory);
    // The child: hierarchical labels IN and EXTRA, each on a wire to a resistor.
    const auto child = schematic(placed("L:R", "R10", 25.4, 25.4) + wire(22.86, 25.4, 12.7, 25.4) + label("hierarchical_label", "IN", 12.7, 25.4) +
                                 placed("L:R", "R11", 25.4, 50.8) + wire(22.86, 50.8, 12.7, 50.8) + label("hierarchical_label", "EXTRA", 12.7, 50.8) +
                                 label("label", " ", 76.2, 76.2));
    REQUIRE(child.write(directory / "child.kicad_sch").has_value());
    const auto sheetWith = [&](const std::string& id, const std::string& name, double y, const std::string& pins) {
        return "(sheet (at 50.8 " + num(y) + ") (size 20.32 10.16) (uuid \"" + id + "\")" + pins + " (property \"Sheetname\" \"" + name + "\" (at 50.8 0 0) " +
               effects + ") (property \"Sheetfile\" \"child.kicad_sch\" (at 50.8 0 0) " + effects + "))";
    };
    const auto sheetPin = [&](const std::string& name, double y) {
        return " (pin \"" + name + "\" input (at 50.8 " + num(y) + " 180) " + effects + " " + uuid() + ")";
    };
    // S1 has pins IN and OUT, S2 only IN; each wired to a resistor.
    const auto root = schematic(sheetWith("b0000000-0000-4000-8000-000000000001", "S1", 25.4, sheetPin("IN", 27.94) + sheetPin("OUT", 30.48)) +
                                sheetWith("b0000000-0000-4000-8000-000000000002", "S2", 76.2, sheetPin("IN", 78.74)));
    qicad::Environment environment;
    environment.projectPath = directory / "p.kicad_pro";
    environment = environment.forSchematic(root, (directory / "p.kicad_sch").string());
    auto made = root.checkElectricalRulesAndWait(environment);
    fs::remove_all(directory);
    REQUIRE(made.has_value());
    const erc::Report& report = *made;
    REQUIRE(report.sheets.size() == 3);
    CHECK(report.sheets[1].name == "/S1/");
    // OUT has no label; EXTRA has no pin, on each use.
    CHECK_EQ(count(report, Check::HierLabelMismatch), std::size_t{3});
    std::vector<std::string> names;
    std::vector<erc::Marker> extra;
    for (const auto& violation : report.violations) {
        if (violation.check == Check::HierLabelMismatch) {
            names.push_back(std::get<erc::Names>(violation.detail).names.at(0));
            if (names.back() == "EXTRA") {
                extra.push_back(*violation.marker);
            }
        }
    }
    CHECK(std::ranges::count(names, "OUT") == 1);
    CHECK(std::ranges::count(names, "EXTRA") == 2);
    // The one label, on two uses: its markers differ by their sheet paths.
    REQUIRE(extra.size() == 2);
    CHECK(extra[0].items == extra[1].items);
    CHECK(extra[0].sheetSpecificPath != extra[1].sheetSpecificPath);
    CHECK(extra[0].sheetSpecificPath->size() == 2);
    // The sheet pins have nothing at their anchors in the root.
    const auto sheetPins = std::ranges::count_if(
        report.violations, [](const erc::Violation& v) { return v.check == Check::PinNotConnected && v.items.at(0).kind == erc::ItemKind::SheetPin; });
    CHECK(sheetPins == 3);
    // Document checks run on each use, but off-grid ends on the first only.
    CHECK_EQ(count(report, Check::EmptyLabelName), std::size_t{2});
    // The JSON report lists every sheet, in hierarchy order.
    erc::ReportFileOptions options;
    const qicad::OrderedJson json = erc::reportJson(report, options);
    REQUIRE(json["sheets"].size() == 3);
    CHECK(json["sheets"][1]["path"] == "/S1/");
}

TEST_CASE("erc: sheets are in the order of their page numbers, and in the JSON report as they are walked") {
    test::NumberedSheets sheets("erc");
    auto made = sheets.root.checkElectricalRulesAndWait(sheets.environment);
    REQUIRE(made.has_value());
    const erc::Report& report = *made;
    std::vector<std::string> names;
    std::vector<std::size_t> traversal;
    for (const auto& sheet : report.sheets) {
        names.push_back(sheet.name);
        traversal.push_back(sheet.traversal);
    }
    // N is before the sheet placing it, and the root last.
    CHECK((names == std::vector<std::string>{"/B/N/", "/B/", "/A/", "/"}));
    CHECK((traversal == std::vector<std::size_t>{3, 2, 1, 0}));

    // Violations are found sheet by sheet in that order.
    std::vector<std::size_t> unconnected;
    for (const auto& violation : report.violations) {
        if (violation.check == Check::PinNotConnected && violation.items.at(0).kind == erc::ItemKind::Pin) {
            unconnected.push_back(
                static_cast<std::size_t>(std::ranges::find(report.sheets, violation.items[0].sheet, &erc::ReportSheet::path) - report.sheets.begin()));
        }
    }
    CHECK(unconnected.size() == 8);
    CHECK(std::ranges::is_sorted(unconnected));

    // The root's hierarchical label, whose marker names no sheet, is the root's.
    const auto label = std::ranges::find_if(
        report.violations, [](const erc::Violation& v) { return v.check == Check::PinNotConnected && v.items.at(0).kind == erc::ItemKind::HierarchicalLabel; });
    REQUIRE(label != report.violations.end());
    REQUIRE(label->marker.has_value());
    CHECK(!label->marker->mainItemSheetPath);
    const auto groups = erc::bySheet(report);
    REQUIRE(!groups.empty());
    CHECK(groups.back().sheet == 3);
    CHECK(std::ranges::find(groups.back().violations, static_cast<std::size_t>(label - report.violations.begin())) != groups.back().violations.end());

    const std::string text = erc::reportFile(report, {});
    std::vector<std::size_t> at;
    for (const char* name : {"/B/N/", "/B/", "/A/", "/"}) {
        at.push_back(text.find("\n***** Sheet " + std::string(name) + "\n"));
    }
    CHECK(at.back() != std::string::npos);
    CHECK(std::ranges::is_sorted(at));
    const qicad::OrderedJson json = erc::reportJson(report, {});
    std::vector<std::string> walked;
    for (const auto& sheet : json["sheets"]) {
        walked.push_back(sheet["path"].get<std::string>());
    }
    CHECK((walked == std::vector<std::string>{"/", "/A/", "/B/", "/B/N/"}));

    // The background job takes them in the same order.
    sheets.root.setStandardInputs(sheets.environment);
    sheets.root.startJob<qicad::schematic::JobKind::ElectricalRules>();
    sheets.root.waitForJobs();
    const auto job = sheets.root.electricalRuleReport();
    REQUIRE(job != nullptr);
    CHECK(job->sheets == report.sheets);
    CHECK(job->violations == report.violations);

    // With A's page number, or none, B has the first one free: 2.
    for (const char* page : {"3", ""}) {
        const test::NumberedSheets repaired("erc", page);
        const auto again = repaired.root.checkElectricalRulesAndWait(repaired.environment);
        REQUIRE(again.has_value());
        std::vector<std::string> pages;
        for (const auto& sheet : again->sheets) {
            pages.push_back(sheet.name + " " + sheet.page.value_or("none"));
        }
        CHECK((pages == std::vector<std::string>{"/B/N/ 1", "/B/ 2", "/A/ 3", "/ 5"}));
    }
}

namespace {

    /// `symbols` as the library `L`, in `directory`, which a project table there names.
    std::shared_ptr<const qicad::SymbolLibraries> librariesWith(const std::filesystem::path& directory, const std::string& symbols) {
        std::filesystem::create_directories(directory);
        std::ofstream(directory / "L.kicad_sym", std::ios::binary) << "(kicad_symbol_lib (version 20261130) (generator \"test\")\n" << symbols << ")\n";
        std::ofstream(directory / "sym-lib-table", std::ios::binary)
            << "(sym_lib_table (version 7) (lib (name \"L\")(type \"KiCad\")(uri \"${KIPRJMOD}/L.kicad_sym\")(options \"\")(descr \"\")))\n";
        auto opened = qicad::SymbolLibraries::open(std::nullopt, directory / "sym-lib-table");
        REQUIRE(opened.has_value());
        return opened->value;
    }

    std::string librarySymbol(const std::string& name, const std::string& bodies, const std::string& more = "") {
        return "(symbol \"" + name + "\"" + more + " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) " + bodies + ")";
    }

    /// The library's R, as the schematics here cache it, and IN, with a longer pin than theirs.
    std::string resistorAndLongerInput(const std::string& resistorFields = "") {
        std::string longer = pin("input", -2.54, "IN", "1");
        longer.replace(longer.find("(length 1)"), 10, "(length 2)");
        return librarySymbol("R", resistorFields + " (symbol \"R_1_1\" " + pin("passive", -2.54, "", "1") + pin("passive", 2.54, "", "2") + ")") +
               librarySymbol("IN", "(symbol \"IN_1_1\" " + longer + ")");
    }

    std::vector<std::string> reasonsFor(const erc::Report& report) {
        std::vector<std::string> out;
        for (const auto& violation : report.violations) {
            if (violation.check == Check::LibSymbolIssues) {
                out.push_back(std::get<erc::LibrarySymbol>(violation.detail).reason);
            }
        }
        std::ranges::sort(out);
        return out;
    }

}  // namespace

TEST_CASE("erc: placed symbols are compared with their libraries'") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_library_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.symbolLibraries = librariesWith(directory, resistorAndLongerInput());
    const auto root = schematic(placed("L:R", "R1", 25.4, 25.4) + placed("L:R", "R2", 50.8, 25.4) + placed("L:IN", "U1", 25.4, 50.8) +
                                placed("L:IN", "U2", 50.8, 50.8) + placed("L:OUT", "U3", 76.2, 50.8) + placed("P:GND", "#PWR1", 76.2, 76.2));
    const auto report = checked(root, std::nullopt, environment);
    fs::remove_all(directory);
    CHECK(std::ranges::none_of(
        report.skipped, [](const erc::SkippedCheck& skipped) { return skipped.check == Check::LibSymbolIssues || skipped.check == Check::LibSymbolMismatch; }));
    // R matches; IN does not, and each use of it says so.
    CHECK_EQ(count(report, Check::LibSymbolMismatch), std::size_t{2});
    const erc::Violation& mismatch = first(report, Check::LibSymbolMismatch);
    CHECK(mismatch.severity == qicad::Severity::Warning);
    REQUIRE(mismatch.items.size() == 1);
    CHECK(mismatch.items[0].kind == erc::ItemKind::Symbol);
    CHECK(mismatch.items[0].reference == "U1");
    const auto& named = std::get<erc::LibrarySymbol>(mismatch.detail);
    CHECK(named.library == "L");
    CHECK(named.symbol == "IN");
    REQUIRE(mismatch.marker.has_value());
    CHECK(mismatch.marker->type == erc::MarkerType::LibSymbolMismatch);
    CHECK(mismatch.marker->xNanometres == 25400000);
    CHECK(mismatch.marker->yNanometres == 50800000);
    const std::string file = erc::reportFile(report, erc::ReportFileOptions{});
    CHECK(file.find("[lib_symbol_mismatch]: Symbol 'IN' doesn't match copy in library 'L'\n") != std::string::npos);
    // OUT is not in the library, and there is no library P.
    CHECK(reasonsFor(report) == (std::vector<std::string>{"no_library", "no_symbol"}));
    CHECK(file.find("[lib_symbol_issues]: Symbol 'OUT' not found in symbol library 'L'\n") != std::string::npos);
    CHECK(file.find("[lib_symbol_issues]: The current configuration does not include the symbol library 'P'\n") != std::string::npos);

    // Without libraries, neither check runs.
    const auto without = checked(root);
    CHECK(without.skipped.contains(erc::SkippedCheck{Check::LibSymbolIssues, erc::Unavailability::NeedsSymbolLibraries}));
    CHECK(without.skipped.contains(erc::SkippedCheck{Check::LibSymbolMismatch, erc::Unavailability::NeedsSymbolLibraries}));
    CHECK_EQ(count(without, Check::LibSymbolMismatch) + count(without, Check::LibSymbolIssues), std::size_t{0});
}

TEST_CASE("erc: library messages show the names decoded") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_library_names_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.symbolLibraries = librariesWith(directory, resistorAndLongerInput());
    fs::remove_all(directory);
    auto parsed =
        qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" + "(lib_symbols " +
                                librarySymbol("A{slash}B:X{colon}Y", "(symbol \"X{colon}Y_1_1\" " + pin("passive", -2.54, "", "1") + ")") + ")" +
                                placed("A{slash}B:X{colon}Y", "U1", 25.4, 25.4) + "(sheet_instances (path \"/\" (page \"1\"))))");
    REQUIRE(parsed.has_value());
    const auto report = checked(*parsed, std::nullopt, environment);
    CHECK(
        erc::reportFile(report, erc::ReportFileOptions{}).find("[lib_symbol_issues]: The current configuration does not include the symbol library 'A/B'\n") !=
        std::string::npos);
}

TEST_CASE("erc: the project's switches say how symbols are compared") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_library_switches_test";
    fs::remove_all(directory);
    // The library's R has a field the cached copy lacks.
    qicad::Environment environment;
    environment.symbolLibraries = librariesWith(directory, resistorAndLongerInput("(property \"MPN\" \"1\" (at 0 0 0) " + std::string(effects) + ")"));
    const auto root = schematic(placed("L:R", "R1", 25.4, 25.4));
    const auto plain = checked(root, std::nullopt, environment);
    fs::remove_all(directory);
    CHECK_EQ(count(plain, Check::LibSymbolIssues), std::size_t{0});
    CHECK_EQ(count(plain, Check::LibSymbolMismatch), std::size_t{0});
    // The library is kept once read.
    const qicad::Project project =
        projectWith(R"({"meta": {"filename": "p.kicad_pro", "version": 3}, "schematic": {"compare_symbols": {"extra_fields": true}}})");
    environment.project = &project;
    CHECK_EQ(count(checked(root, std::nullopt, environment), Check::LibSymbolMismatch), std::size_t{1});
}

TEST_CASE("erc: a cached symbol whose pin numbers clash is not compared") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_library_clash_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.symbolLibraries = librariesWith(directory, librarySymbol("D", "(symbol \"D_1_1\" " + pin("passive", -2.54, "", "1") + ")"));
    REQUIRE(environment.symbolLibraries->find("L:D").has_value());
    fs::remove_all(directory);
    const auto cachedAs = [&](const std::string& flags, const char* first, const char* second) {
        auto parsed = qicad::Schematic::parse(
            "(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) + "\") (paper \"A4\")" + "(lib_symbols " +
            librarySymbol("L:D", "(symbol \"D_1_1\" " + pin("passive", -2.54, "", first) + pin("passive", 2.54, "", second) + ")", flags) + ")" +
            placed("L:D", "D1", 25.4, 25.4) + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE(parsed.has_value());
        return checked(*parsed, std::nullopt, environment);
    };
    CHECK_EQ(count(cachedAs("", "1", "1"), Check::LibSymbolMismatch), std::size_t{0});
    // Stacked numbers clash by their contacts.
    CHECK_EQ(count(cachedAs("", "[1,2]", "2"), Check::LibSymbolMismatch), std::size_t{0});
    // Unless duplicates are jumpers, or nothing clashes.
    CHECK_EQ(count(cachedAs(" (duplicate_pin_numbers_are_jumpers yes)", "1", "1"), Check::LibSymbolMismatch), std::size_t{1});
    CHECK_EQ(count(cachedAs("", "1", "2"), Check::LibSymbolMismatch), std::size_t{1});
}

TEST_CASE("erc: a symbol on a sheet used twice is reported on each use") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_library_sheets_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.symbolLibraries = librariesWith(directory, resistorAndLongerInput());
    const auto child = schematic(placed("L:IN", "U1", 25.4, 25.4));
    REQUIRE(child.write(directory / "child.kicad_sch").has_value());
    const auto sheetWith = [&](const std::string& id, const std::string& name, double y) {
        return "(sheet (at 50.8 " + num(y) + ") (size 20.32 10.16) (uuid \"" + id + "\") (property \"Sheetname\" \"" + name + "\" (at 50.8 0 0) " + effects +
               ") (property \"Sheetfile\" \"child.kicad_sch\" (at 50.8 0 0) " + effects + "))";
    };
    const auto root = schematic(sheetWith("b0000000-0000-4000-8000-000000000011", "S1", 25.4) + sheetWith("b0000000-0000-4000-8000-000000000012", "S2", 76.2));
    environment.projectPath = directory / "p.kicad_pro";
    environment = environment.forSchematic(root, (directory / "p.kicad_sch").string());
    auto made = root.checkElectricalRulesAndWait(environment);
    fs::remove_all(directory);
    REQUIRE(made.has_value());
    std::vector<erc::Marker> markers;
    for (const auto& violation : made->violations) {
        if (violation.check == Check::LibSymbolMismatch) {
            markers.push_back(*violation.marker);
        }
    }
    REQUIRE(markers.size() == 2);
    CHECK(markers[0].items == markers[1].items);
    CHECK(markers[0].sheetSpecificPath != markers[1].sheetSpecificPath);
}

namespace {

    /// A placed symbol as `placed` gives one, with a Footprint field, more
    /// members (before `instances`) and more members of its root instance.
    std::string placedWith(const std::string& part, const std::string& reference, double x, double y, int unit, const std::string& footprint,
                           const std::string& members = "", const std::string& instance = "") {
        const std::string u = std::to_string(unit);
        return "(symbol (lib_id \"" + part + "\") (at " + num(x) + " " + num(y) + " 0) (unit " + u +
               ") (body_style 1)"
               " (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " +
               uuid() + " (property \"Reference\" \"" + reference + "\" (at 0 0 0) " + effects +
               ")"
               " (property \"Value\" \"v\" (at 0 0 0) " +
               effects +
               ")"
               " (property \"Footprint\" \"" +
               footprint + "\" (at 0 0 0) " + effects + ") " + members + " (instances (project \"p\" (path \"/" + rootUuid + "\" (reference \"" + reference +
               "\") (unit " + u + ") " + instance + "))))";
    }

    /// A schematic of `items` whose cache holds `symbols` (and nothing else).
    qicad::Schematic schematicOf(const std::string& symbols, const std::string& items) {
        auto parsed = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"" + std::string(rootUuid) +
                                              "\") (paper \"A4\") (lib_symbols " + symbols + ")" + items + "(sheet_instances (path \"/\" (page \"1\"))))");
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }

    std::string footprintWithPads(const std::string& name, const std::vector<std::string>& pads) {
        std::string out = "(footprint \"" + name + "\" (version 20260206) (layer \"F.Cu\")";
        for (std::size_t i = 0; i < pads.size(); ++i) {
            out += " (pad \"" + pads[i] + "\" smd rect (at " + std::to_string(i) + " 0) (size 1 1) (layers \"F.Cu\"))";
        }
        return out + ")";
    }

    /// Footprint library F (R_0603: pads 1 and 2, and an unnumbered one; SOT23: 1 to 3) and
    /// the same directory disabled as D, through a project table in `directory`.
    std::shared_ptr<const qicad::FootprintLibraries> footprintsIn(const std::filesystem::path& directory) {
        std::filesystem::create_directories(directory / "F.pretty");
        std::ofstream(directory / "F.pretty" / "R_0603.kicad_mod", std::ios::binary) << footprintWithPads("R_0603", {"1", "2", ""});
        std::ofstream(directory / "F.pretty" / "SOT23.kicad_mod", std::ios::binary) << footprintWithPads("SOT23", {"1", "2", "3", "3"});
        std::ofstream(directory / "fp-lib-table", std::ios::binary)
            << "(fp_lib_table (version 7) (lib (name \"F\")(type \"KiCad\")(uri \"${KIPRJMOD}/F.pretty\")(options \"\")(descr \"\"))"
               " (lib (name \"D\")(type \"KiCad\")(uri \"${KIPRJMOD}/F.pretty\")(options \"\")(descr \"\")(disabled))"
               " (lib (name \"G\")(type \"KiCad\")(uri \"${KIPRJMOD}/G.pretty\")(options \"\")(descr \"\")))\n";
        auto opened = qicad::FootprintLibraries::open(std::nullopt, directory / "fp-lib-table");
        REQUIRE(opened.has_value());
        return opened->value;
    }

    std::vector<std::string> messagesOf(const erc::Report& report, Check check) {
        std::vector<std::string> out;
        const std::string file = erc::reportFile(report, erc::ReportFileOptions{});
        const std::string key = "[" + std::string(erc::to_string(check)) + "]: ";
        for (std::size_t at = file.find(key); at != std::string::npos; at = file.find(key, at + 1)) {
            const std::size_t start = at + key.size();
            out.push_back(file.substr(start, file.find('\n', start) - start));
        }
        return out;
    }

    /// Q: pins 1 and 2 as R's, and 3 two further right; maps and associations as given.
    std::string threePin(const std::string& more) {
        return librarySymbol(
            "L:Q", "(symbol \"Q_1_1\" " + pin("passive", -2.54, "", "1") + pin("passive", 2.54, "", "2") + pin("passive", 5.08, "C", "3") + ")", " " + more);
    }

}  // namespace

TEST_CASE("erc: footprint fields name footprints the libraries have") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_footprint_links_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.footprintLibraries = footprintsIn(directory);
    const auto root = schematic(placedWith("L:R", "R1", 25.4, 25.4, 1, "F:R_0603") + placedWith("L:R", "R2", 38.1, 25.4, 1, "F:Missing") +
                                placedWith("L:R", "R3", 50.8, 25.4, 1, "D:R_0603") + placedWith("L:R", "R4", 63.5, 25.4, 1, "R_0603") +
                                placedWith("L:R", "R5", 76.2, 25.4, 1, "") + placedWith("L:R", "R6", 88.9, 25.4, 1, "F:a<b") +
                                placedWith("L:R", "R7", 101.6, 25.4, 1, "G:R_0603") + placedWith("L:R", "R8", 114.3, 25.4, 1, "F:Bad"));
    // A footprint whose file is there, unreadable or not, passes.
    std::ofstream(directory / "F.pretty" / "Bad.kicad_mod", std::ios::binary) << "(not a footprint";
    const auto report = checked(root, std::nullopt, environment);
    fs::remove_all(directory);
    CHECK(std::ranges::none_of(report.skipped, [](const erc::SkippedCheck& s) { return s.check == Check::FootprintLinkIssues; }));
    CHECK((messagesOf(report, Check::FootprintLinkIssues) == std::vector<std::string>{
                                                                 "Footprint 'Missing' not found in library 'F'",
                                                                 "The footprint library 'D' is not enabled in the current configuration",
                                                                 "The current configuration does not include the footprint library ''",
                                                                 "Footprint 'a_b' not found in library 'F'",
                                                                 "The current configuration does not include the footprint library 'G'",
                                                             }));
    const erc::Violation& link = first(report, Check::FootprintLinkIssues);
    CHECK(link.severity == qicad::Severity::Warning);
    CHECK(link.items.at(0).reference == "R2");
    CHECK(link.marker->mainItemSheetPath.has_value());
    const auto& detail = std::get<erc::FootprintLink>(link.detail);
    CHECK((detail == erc::FootprintLink{"F:Missing", "F", "Missing", "no_footprint", detail.message, ""}));
    // An unreadable library says where it was looked for.
    const auto unavailable = std::ranges::find_if(report.violations, [](const erc::Violation& v) {
        const auto* found = std::get_if<erc::FootprintLink>(&v.detail);
        return found && found->library == "G";
    });
    REQUIRE(unavailable != report.violations.end());
    CHECK(std::get<erc::FootprintLink>(unavailable->detail).reason == "library_unavailable");
    CHECK(std::get<erc::FootprintLink>(unavailable->detail).uri.ends_with("G.pretty"));

    // Without footprint libraries, none of the footprint checks runs.
    const auto without = checked(root);
    for (const Check check : {Check::FootprintLinkIssues, Check::PinMapBadPad, Check::PinMapUnmappedPin}) {
        CHECK(without.skipped.contains(erc::SkippedCheck{check, erc::Unavailability::NeedsFootprintLibraries}));
    }
}

TEST_CASE("erc: pin maps name pads their footprints have") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_pin_map_pads_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.footprintLibraries = footprintsIn(directory);
    // SOT names a pad 9 SOT23 lacks (in a stacked destination); OTHER is bound to no footprint;
    // a map bound to a footprint that cannot be had is not checked.
    const std::string q = threePin(
        "(associated_footprints (footprint \"F:SOT23\" (map \"SOT\")) (footprint \"F:Gone\" (map \"SOT\")) (footprint \"F:R_0603\")) "
        "(pin_maps (pin_map \"SOT\" (entry \"1\" \"1\") (entry \"2\" \"[3,9]\") (entry \"3\" \"2\")) (pin_map \"OTHER\" (entry \"1\" \"7\")))");
    const std::string placements = placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:SOT23") + placedWith("L:Q", "Q2", 50.8, 25.4, 1, "F:SOT23");
    const auto report = checked(schematicOf(q, placements), std::nullopt, environment);
    fs::remove_all(directory);
    // Once for each placed symbol, naming the associated footprint, without instance paths.
    CHECK((messagesOf(report, Check::PinMapBadPad) == std::vector<std::string>{
                                                          "Pin map 'SOT' references pad '9' not present on footprint 'F:SOT23'",
                                                          "Pin map 'SOT' references pad '9' not present on footprint 'F:SOT23'",
                                                      }));
    const erc::Violation& bad = first(report, Check::PinMapBadPad);
    CHECK(bad.severity == qicad::Severity::Error);
    CHECK(!bad.marker->sheetSpecificPath.has_value());
    CHECK(!bad.marker->mainItemSheetPath.has_value());
    CHECK((std::get<erc::FootprintPad>(bad.detail) == erc::FootprintPad{"SOT", "2", "9", "F:SOT23"}));
}

TEST_CASE("erc: connected pins map to pads, by override, map or number") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_unmapped_pins_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.footprintLibraries = footprintsIn(directory);
    // R_0603 has pads 1 and 2: pin 3 maps to none by its own number.
    const std::string q = threePin(
        "(associated_footprints (footprint \"F:SOT23\" (map \"SOT\")) (footprint \"F:R_0603\")) "
        "(pin_maps (pin_map \"SOT\" (entry \"3\" \"9\")) (pin_map \"R\" (entry \"3\" \"1\")))");
    // Each placement's three pins wired, unless asked otherwise.
    const auto wiredAt = [](double x, double y, bool third = true) {
        return wire(x - 2.54, y, x - 2.54, y + 5) + wire(x + 2.54, y, x + 2.54, y + 5) + (third ? wire(x + 5.08, y, x + 5.08, y + 5) : std::string());
    };
    const auto check = [&](const std::string& placement, double x, bool third = true, qicad::Environment in = {}) {
        in.footprintLibraries = environment.footprintLibraries;
        return messagesOf(checked(schematicOf(q, placement + wiredAt(x, 25.4, third)), std::nullopt, in), Check::PinMapUnmappedPin);
    };
    const std::vector<std::string> unmapped{"Pin '3' is connected but maps to no pad on footprint 'F:R_0603'"};
    // Library default: R_0603's association binds no map, so pin 3 falls back on its number.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603"), 25.4) == unmapped);
    // A dangling pin is not checked.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603"), 25.4, false).empty());
    // A label, or another symbol's pin, at its connection point closes it; a bus does not.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603") + label("label", "N", 30.48, 25.4), 25.4, false) == unmapped);
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603") + placedWith("L:Q", "Q2", 33.02, 25.4, 1, "F:R_0603"), 25.4, false) == unmapped);
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603") + "(bus (pts (xy 30.48 20) (xy 30.48 30)) (stroke (width 0) (type default)) " + uuid() + ")",
                25.4, false)
              .empty());
    {
        // Another symbol's hidden pin closes it too, but not a pin of a unit it does not use.
        const std::string h =
            librarySymbol("L:H", "(symbol \"H_1_1\" " + pin("passive", -2.54, "", "1", true) + ") (symbol \"H_2_1\" " + pin("passive", 0, "", "2") + ")");
        const auto unmappedWith = [&](int unit) {
            const std::string items =
                placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603") + placedWith("L:H", "H1", 33.02, 25.4, unit, "") + wiredAt(25.4, 25.4, false);
            return messagesOf(checked(schematicOf(q + h, items), std::nullopt, environment), Check::PinMapUnmappedPin);
        };
        CHECK(unmappedWith(1) == unmapped);
        CHECK(unmappedWith(2).empty());
    }
    {
        // Nor does a pin of its own symbol: S's pin 3 is on pin 2, which nothing else touches.
        const std::string s =
            librarySymbol("L:S", "(symbol \"S_1_1\" " + pin("passive", -2.54, "", "1") + pin("passive", 2.54, "", "2") + pin("passive", 2.54, "", "3") + ")",
                          " (associated_footprints (footprint \"F:R_0603\"))");
        const auto report =
            checked(schematicOf(s, placedWith("L:S", "S1", 25.4, 25.4, 1, "F:R_0603") + wire(22.86, 25.4, 22.86, 30)), std::nullopt, environment);
        CHECK(messagesOf(report, Check::PinMapUnmappedPin).empty());
    }
    // A named map's entry, or an edit, maps it, whatever the pad.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603", "(pin_map_override (mode named_map) (map \"R\"))"), 25.4).empty());
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603", "(pin_map_override (edit \"3\" \"42\"))"), 25.4).empty());
    // A named map that is not there is library default.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603", "(pin_map_override (mode named_map) (map \"NONE\"))"), 25.4) == unmapped);
    // Identity ignores the edits.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603", "(pin_map_override (mode identity) (edit \"3\" \"1\"))"), 25.4) == unmapped);
    // SOT23's association binds SOT, whose entry maps pin 3 (to a pad it lacks: pin_map_bad_pad's business).
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:SOT23"), 25.4).empty());
    // A footprint that cannot be had is not checked.
    CHECK(check(placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:Gone"), 25.4).empty());
    // The active variant's override, which otherwise inherits the base's.
    const std::string varied = placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603", "(pin_map_override (edit \"3\" \"1\"))",
                                          "(variant (name \"V\") (pin_map_override (mode library_default))) (variant (name \"W\") (dnp yes))");
    CHECK(check(varied, 25.4).empty());
    qicad::Environment inV;
    inV.variant = "V";
    CHECK(check(varied, 25.4, true, inV) == unmapped);
    qicad::Environment inW;
    inW.variant = "W";
    CHECK(check(varied, 25.4, true, inW).empty());

    // The report names the pin at its connection point, with its sheet paths.
    const auto report = checked(schematicOf(q, placedWith("L:Q", "Q1", 25.4, 25.4, 1, "F:R_0603") + wiredAt(25.4, 25.4)), std::nullopt, environment);
    const erc::Violation& pin = first(report, Check::PinMapUnmappedPin);
    CHECK(pin.severity == qicad::Severity::Warning);
    CHECK(pin.items.at(0).kind == erc::ItemKind::Pin);
    CHECK(pin.marker->xNanometres == 30480000);
    CHECK(pin.marker->mainItemSheetPath.has_value());
    fs::remove_all(directory);
}

TEST_CASE("erc: a later unit's delegating override is unit 1's") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_delegate_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    environment.footprintLibraries = footprintsIn(directory);
    // Unit 1 has pin 1, unit 2 pin 3, which R_0603 has no pad for.
    const std::string d =
        librarySymbol("L:D", "(symbol \"D_1_1\" " + pin("passive", -2.54, "", "1") + ") (symbol \"D_2_1\" " + pin("passive", -2.54, "", "3") + ")",
                      " (associated_footprints (footprint \"F:R_0603\"))");
    const auto run = [&](const std::string& firstUnit, const std::string& secondUnit) {
        const std::string items = placedWith("L:D", "D1", 25.4, 25.4, 1, "F:R_0603", firstUnit) +
                                  placedWith("L:D", "d1", 50.8, 25.4, 2, "F:R_0603", secondUnit) + wire(22.86, 25.4, 22.86, 30) + wire(48.26, 25.4, 48.26, 30);
        return count(checked(schematicOf(d, items), std::nullopt, environment), Check::PinMapUnmappedPin);
    };
    const std::string edit = "(pin_map_override (edit \"3\" \"2\"))";
    const std::string delegate = "(pin_map_override (mode delegate))";
    CHECK_EQ(run("", ""), std::size_t{1});
    // Unit 2 delegates to unit 1 (its reference in another case), whose edit maps pin 3.
    CHECK_EQ(run(edit, delegate), std::size_t{0});
    CHECK_EQ(run(edit, ""), std::size_t{1});
    // Unit 1 delegating too is library default.
    CHECK_EQ(run(delegate, delegate), std::size_t{1});
    fs::remove_all(directory);
}

TEST_CASE("erc: variants' alternate symbols can be had, and fit") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_erc_variant_test";
    fs::remove_all(directory);
    qicad::Environment environment;
    // R as cached; R3 with a third pin; RT with pin 1 moved and pin 2 an input; RS with two units (one more).
    std::string moved = pin("passive", -5.08, "", "1");
    environment.symbolLibraries = librariesWith(
        directory,
        resistorAndLongerInput() +
            librarySymbol("R3", "(symbol \"R3_1_1\" " + pin("passive", -2.54, "", "1") + pin("passive", 2.54, "", "2") + pin("passive", 5.08, "", "3") + ")") +
            librarySymbol("RT", "(symbol \"RT_1_1\" " + moved + pin("input", 2.54, "", "2") + ")") +
            librarySymbol("RS", "(symbol \"RS_1_1\" " + pin("passive", -2.54, "", "1") + pin("passive", 2.54, "", "2") + ") (symbol \"RS_2_1\")") +
            librarySymbol("R1", "(symbol \"R1_1_1\" " + pin("passive", -2.54, "", "1") + ")"));
    const std::string variants =
        "(variant (name \"Self\") (symbol_override \"L:R\")) (variant (name \"Gone\") (symbol_override \"L:Nope\")) "
        "(variant (name \"Three\") (symbol_override \"L:R3\")) (variant (name \"Moved\") (symbol_override \"L:RT\")) "
        "(variant (name \"Units\") (symbol_override \"L:RS\")) (variant (name \"Fewer\") (symbol_override \"L:R1\"))";
    const auto root = schematic(placedWith("L:R", "R1", 25.4, 25.4, 1, "", "", variants));
    // Every variant is checked, whichever is active.
    environment.variant = "Self";
    const auto report = checked(root, std::nullopt, environment);
    fs::remove_all(directory);
    CHECK((messagesOf(report, Check::VariantSymbolInvalid) == std::vector<std::string>{"Variant 'Gone': symbol 'L:Nope' not found in libraries"}));
    CHECK((messagesOf(report, Check::VariantSymbolIncompatible) ==
           std::vector<std::string>{
               "Variant 'Three', alternate 'L:R3': Unit 1, body style 1: candidate has extra pin '3'",
               "Variant 'Moved', alternate 'L:RT': Unit 1, body style 1: pin '1' position mismatch (-25400,0) vs (-50800,0)",
               "Variant 'Moved', alternate 'L:RT': Unit 1, body style 1: pin '2' type mismatch ('passive' vs 'input')",
               "Variant 'Fewer', alternate 'L:R1': Unit 1, body style 1: pin '2' not found in candidate",
           }));
    const erc::Violation& invalid = first(report, Check::VariantSymbolInvalid);
    CHECK(invalid.severity == qicad::Severity::Error);
    CHECK(invalid.marker->xNanometres == 25400000);
    CHECK(invalid.marker->mainItemSheetPath.has_value());
    CHECK((std::get<erc::VariantSymbol>(invalid.detail) == erc::VariantSymbol{"Gone", "L:Nope", ""}));
    CHECK(first(report, Check::VariantSymbolIncompatible).severity == qicad::Severity::Warning);

    // Without symbol libraries neither runs.
    const auto without = checked(root);
    CHECK(without.skipped.contains(erc::SkippedCheck{Check::VariantSymbolInvalid, erc::Unavailability::NeedsSymbolLibraries}));
    CHECK(without.skipped.contains(erc::SkippedCheck{Check::VariantSymbolIncompatible, erc::Unavailability::NeedsSymbolLibraries}));
}

TEST_CASE("erc: items as KiCad's reports describe them") {
    using erc::ItemKind;
    erc::ViolationItem pin;
    pin.kind = ItemKind::Pin;
    pin.reference = "U1A";
    pin.baseReference = "U{slash}1";
    pin.text = "3";
    pin.name = "+IN";
    pin.pinType = qicad::schematic::PinElectricalType::TriState;
    pin.pinShape = qicad::schematic::PinGraphicStyle::EdgeClockHigh;
    CHECK_EQ(erc::kicadItemDescription(pin), std::string("Symbol U/1 Pin 3 [+IN, Tri-state, Falling edge clock]"));
    pin.hidden = true;
    pin.name.clear();
    pin.pinType = qicad::schematic::PinElectricalType::NoConnect;
    CHECK_EQ(erc::kicadItemDescription(pin), std::string("Symbol U/1 Hidden pin 3 [Unconnected, Falling edge clock]"));

    erc::ViolationItem symbol;
    symbol.kind = ItemKind::Symbol;
    symbol.reference = "U1A";
    symbol.baseReference = "U1";
    symbol.libraryItem = "LM358";
    CHECK_EQ(erc::kicadItemDescription(symbol), std::string("Symbol U1 [LM358]"));
    // Each over 36 characters is cut to 34 and "...", after decoding; tabs and line breaks are spaces.
    symbol.baseReference = "R{slash}\t" + std::string(33, 'x');
    symbol.libraryItem = std::string(34, 'y') + "\u00e9z";
    CHECK_EQ(erc::kicadItemDescription(symbol), std::string("Symbol R/ " + std::string(33, 'x') + " [" + std::string(34, 'y') + "\u00e9z]"));
    symbol.baseReference += "\n";
    symbol.libraryItem += "!";
    CHECK_EQ(erc::kicadItemDescription(symbol), std::string("Symbol R/ " + std::string(31, 'x') + "... [" + std::string(34, 'y') + "...]"));

    erc::ViolationItem line;
    line.kind = ItemKind::Wire;
    line.position = {10, 10};
    line.end = qicad::Point2d{10, 12.54};
    CHECK_EQ(erc::kicadItemDescription(line), std::string("Vertical Wire, length 2.54"));
    line.kind = ItemKind::Bus;
    line.end = qicad::Point2d{13, 14};
    CHECK_EQ(erc::kicadItemDescription(line), std::string("Bus, length 5.00"));
    CHECK_EQ(erc::kicadItemDescription(line, erc::ReportUnits::Mils), std::string("Bus, length 197"));

    const auto described = [](ItemKind kind, std::string text = {}, std::string name = {}) {
        erc::ViolationItem item;
        item.kind = kind;
        item.text = std::move(text);
        item.name = std::move(name);
        return erc::kicadItemDescription(item);
    };
    CHECK_EQ(described(ItemKind::Label, "SDA"), std::string("Label 'SDA'"));
    CHECK_EQ(described(ItemKind::GlobalLabel, "VCC"), std::string("Global Label 'VCC'"));
    CHECK_EQ(described(ItemKind::HierarchicalLabel, "CLK"), std::string("Hierarchical Label 'CLK'"));
    CHECK_EQ(described(ItemKind::SheetPin, "CLK"), std::string("Hierarchical Sheet Pin 'CLK'"));
    CHECK_EQ(described(ItemKind::Field, "", "Value"), std::string("Field Value (empty)"));
    CHECK_EQ(described(ItemKind::Field, "10k", "Value"), std::string("Field Value '10k'"));
    CHECK_EQ(described(ItemKind::Text, "note"), std::string("Graphic Text 'note'"));
    CHECK_EQ(described(ItemKind::TextBox, "note"), std::string("Text box 'note'"));
    CHECK_EQ(described(ItemKind::Junction), std::string("Junction"));
    CHECK_EQ(described(ItemKind::NoConnect), std::string("No Connect"));
    CHECK_EQ(described(ItemKind::BusEntry), std::string("Bus to wire entry"));
    CHECK_EQ(described(ItemKind::DirectiveLabel), std::string("Directive Label"));
    CHECK(described(ItemKind::WorksheetText, "x").empty());
    erc::ViolationItem directive;
    directive.kind = ItemKind::DirectiveLabel;
    directive.firstField = std::pair(std::string("Netclass"), std::string());
    CHECK_EQ(erc::kicadItemDescription(directive), std::string("Directive Label [Netclass (empty)]"));
    erc::ViolationItem sheet;
    sheet.kind = ItemKind::Sheet;
    sheet.reference = "Child";
    CHECK_EQ(erc::kicadItemDescription(sheet), std::string("Hierarchical Sheet 'Child'"));
}

TEST_CASE("erc: reference suffixes of sheets") {
    const auto placing = [](const std::string& name, double x, const std::string& id, const std::string& page, const std::string& suffix) {
        return "(sheet (at " + num(x) + " 10) (size 10 10) (uuid \"" + id + "\") (property \"Sheetname\" \"" + name + "\" (at 0 0 0) " + effects +
               ") (property \"Sheetfile\" \"child.kicad_sch\" (at 0 0 0) " + effects + ") (property \"Reference Suffix\" \"" + suffix + "\" (at 0 0 0) " +
               effects + ") (instances (project \"p\" (path \"/" + rootUuid + "\" (page \"" + page + "\")))))";
    };
    const std::string a = "a0000000-0000-4000-8000-00000000000a";
    const std::string b = "a0000000-0000-4000-8000-00000000000b";
    const qicad::Project sharing = projectWith(R"({"schematic": {"annotation": {"reused_sheet_suffixes": true}}})");
    const auto report = [&](const std::string& suffixA, const std::string& suffixB, const std::string& referenceA, const std::string& referenceB,
                            const qicad::Project* project, const std::string& pageB = "3", double xB = 40) {
        const std::string path = std::string("/") + rootUuid + "/";
        std::string symbol = placed("L:R", "R1", 50, 50);
        const auto instances = symbol.find(" (instances");
        symbol = symbol.substr(0, instances) + " (instances (project \"p\" (path \"" + path + a + "\" (reference \"" + referenceA + "\") (unit 1)) (path \"" +
                 path + b + "\" (reference \"" + referenceB + "\") (unit 1)))))";
        const auto root = schematic(placing("A", 10, a, "2", suffixA) + placing("B", xB, b, pageB, suffixB));
        qicad::Environment environment;
        environment.projectPath = std::filesystem::temp_directory_path() / "qicad_erc_suffix_test" / "p.kicad_pro";
        environment.project = project;
        auto child = qicad::Schematic::parse("(kicad_sch (version 20261130) (generator test) (uuid \"b0000000-0000-4000-8000-000000000001\") (paper \"A4\")" +
                                             library() + symbol + ")");
        REQUIRE_OK(child);
        environment.schematicCache->set(environment.projectPath->parent_path() / "child.kicad_sch",
                                        std::make_shared<const qicad::Schematic>(std::move(*child)));
        environment = environment.forSchematic(root, (environment.projectPath->parent_path() / "p.kicad_sch").string());
        auto done = root.checkElectricalRulesAndWait(root.electricalRules(environment), environment);
        REQUIRE_OK(done);
        return std::move(*done);
    };
    const auto message = [](const erc::Report& found, Check check) {
        return erc::describe(first(found, check));
    };
    const auto good = report("_A", "_B", "R1_A", "R1_B", &sharing);
    CHECK_EQ(count(good, Check::DuplicateSheetSuffix), 0U);
    CHECK_EQ(count(good, Check::ReferenceSuffixMismatch), 0U);
    const auto same = report("_A", "_A", "R1_A", "R1_A", &sharing);
    CHECK_EQ(count(same, Check::DuplicateSheetSuffix), 1U);
    const auto& duplicate = first(same, Check::DuplicateSheetSuffix);
    CHECK(duplicate.severity == qicad::Severity::Error);
    // The later use, then the first, on the sheet that places them.
    REQUIRE(duplicate.items.size() == 2);
    CHECK(duplicate.items[0].reference == "B");
    CHECK(duplicate.items[1].reference == "A");
    REQUIRE(duplicate.marker.has_value());
    CHECK(duplicate.marker->mainItemSheetPath == duplicate.marker->sheetSpecificPath);
    CHECK(duplicate.marker->auxItemSheetPath == duplicate.marker->sheetSpecificPath);
    // None at all is the same suffix too.
    CHECK_EQ(count(report("", "", "R1", "R1", &sharing), Check::DuplicateSheetSuffix), 1U);

    // Recorded without its suffix: shown with it all the same.
    const auto missing = report("_A", "_B", "R1_A", "R1", &sharing);
    REQUIRE(count(missing, Check::ReferenceSuffixMismatch) == 1);
    const auto& mismatch = first(missing, Check::ReferenceSuffixMismatch);
    CHECK(mismatch.severity == qicad::Severity::Warning);
    CHECK(mismatch.items[0].reference == "R1_B");
    CHECK(message(missing, Check::ReferenceSuffixMismatch).find("Reference R1 was saved without the suffix _B") != std::string::npos);
    CHECK_EQ(count(report("_A", "_B", "R1_A", "R1_A", &sharing), Check::ReferenceSuffixMismatch), 1U);
    CHECK_EQ(count(report("_A", "_B", "#PWR1", "#PWR?", &sharing), Check::ReferenceSuffixMismatch), 1U);
    // Another number than the first use's, with a suffix or without.
    CHECK(message(report("_A", "_B", "R1_A", "R2_B", &sharing), Check::ReferenceSuffixMismatch).find("Reference R2_B does not share the base of R1_A") !=
          std::string::npos);
    CHECK_EQ(count(report("", "", "R1", "R2", &sharing), Check::ReferenceSuffixMismatch), 1U);
    CHECK_EQ(count(report("_A", "_B", "R1_A", "R?", &sharing), Check::ReferenceSuffixMismatch), 0U);
    CHECK_EQ(count(report("_A", "_B", "#PWR1_A", "#PWR2_B", &sharing), Check::ReferenceSuffixMismatch), 0U);

    // The first use is that of the least page number, and of the sheet to the left where two have the same.
    const auto firstUse = [&](const std::string& pageB, double xB) {
        return first(report("_A", "_B", "R1_A", "R2_B", &sharing, pageB, xB), Check::ReferenceSuffixMismatch).items[0].reference;
    };
    CHECK_EQ(firstUse("3", 5), std::string("R2_B"));
    CHECK_EQ(firstUse("0", 40), std::string("R1_A"));
    CHECK_EQ(firstUse("2", 40), std::string("R2_B"));
    CHECK_EQ(firstUse("2", 5), std::string("R1_A"));

    // Neither is checked where uses do not share their numbers.
    const auto apart = report("_A", "_A", "R1_A", "R2", nullptr);
    CHECK_EQ(count(apart, Check::DuplicateSheetSuffix), 0U);
    CHECK_EQ(count(apart, Check::ReferenceSuffixMismatch), 0U);
    CHECK(good.skipped.contains(erc::SkippedCheck{Check::LibraryPartNotReleased, erc::Unavailability::NeedsWorkspace}));
}
