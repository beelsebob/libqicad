/// @file
/// Checking a board's drilled holes: against copper and each other, their sizes,
/// their lands, and stacks of microvias.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::board::ItemReference;

    const char* const lowUuid = "00000000-0000-0000-0000-00000000000a";
    const char* const highUuid = "00000000-0000-0000-0000-00000000000b";
    const char* const highestUuid = "00000000-0000-0000-0000-00000000000c";

    const std::string nets = "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n";

    const std::string thick = "  (general (thickness 1.6))\n";
    const std::string stackup =
        "(setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
        "  (layer \"dielectric 1\" (type \"prepreg\") (thickness 0.1) addsublayer (thickness 0.1))\n"
        "  (layer \"In1.Cu\" (type \"copper\") (thickness 0.035))\n"
        "  (layer \"dielectric 2\" (type \"core\") (thickness 1.0))\n"
        "  (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n";

    /// Three copper layers.
    qicad::Board parsed(const std::string& body, const std::string& before = "") {
        auto board = qicad::Board::parse("(kicad_pcb (version 20260206)\n" + before +
                                         "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user))\n" + nets + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    /// Four copper layers.
    qicad::Board parsedFour(const std::string& body, const std::string& before = "") {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n" + before +
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user))\n" +
            nets + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    /// Two copper layers, with a mask on each.
    qicad::Board parsedTwo(const std::string& body) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (37 \"F.SilkS\" user))\n" +
            nets + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    qicad::Project project(const std::string& text) {
        auto read = qicad::Project::parse(text);
        if (!read) {
            test::fail(__FILE__, __LINE__, "the project does not parse: " + read.error().message);
            return qicad::Project{};
        }
        return std::move(*read);
    }

    qicad::CustomRules rulesOf(const std::string& text) {
        auto read = qicad::CustomRules::parse("(version 1)\n" + text);
        if (!read) {
            test::fail(__FILE__, __LINE__, "the rules do not parse: " + read.error().message);
            return qicad::CustomRules{};
        }
        return std::move(*read);
    }

    std::string number(double value) {
        return std::to_string(value);
    }

    /// A horizontal track, 0.2 mm wide, from (-5, y) to (5, y).
    std::string track(double y, const std::string& net, const std::string& layer = "In1.Cu", const std::string& uuid = highUuid) {
        return "(segment (start -5 " + number(y) + ") (end 5 " + number(y) + ") (width 0.2) (layer \"" + layer + "\")" + (net.empty() ? "" : " (net \"" + net + "\")") +
               " (uuid \"" + uuid + "\"))\n";
    }

    /// A vertical track, 0.2 mm wide, at x from y -5 to y 5.
    std::string upright(double x, const std::string& net, const std::string& layer = "In1.Cu") {
        return "(segment (start " + number(x) + " -5) (end " + number(x) + " 5) (width 0.2) (layer \"" + layer + "\") (net \"" + net + "\") (uuid \"" + highUuid + "\"))\n";
    }

    /// A via with no land between its ends, so that its hole is all it has on In1.Cu.
    std::string bareVia(double x, double y, const std::string& net = "GND", const std::string& uuid = lowUuid) {
        return "(via (at " + number(x) + " " + number(y) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes) (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    std::string via(double x, double y, const std::string& net = "GND", const std::string& uuid = lowUuid) {
        return "(via (at " + number(x) + " " + number(y) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    /// A via of type `type` (`blind`, `micro`, or "" for through) from `from` to `to`.
    std::string spanningVia(const std::string& type, const std::string& from, const std::string& to, double x, double y, const std::string& uuid = lowUuid,
                            double size = 0.3, double drill = 0.1) {
        return "(via " + type + " (at " + number(x) + " " + number(y) + ") (size " + number(size) + ") (drill " + number(drill) + ") (layers \"" + from + "\" \"" + to +
               "\") (net \"GND\") (uuid \"" + uuid + "\"))\n";
    }

    /// A footprint at (x, y) holding `pads`.
    std::string footprint(double x, double y, const std::string& pads, const std::string& extra = "") {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at " + number(x) + " " + number(y) + ") " + extra +
               "\n  (property \"Reference\" \"U7\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n  " + pads + ")\n";
    }

    /// A mounting hole of diameter 1 mm: no net and no copper.
    std::string mountingHole(double x, double y) {
        return footprint(x, y, "(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\" \"*.Mask\") (uuid \"" + std::string(lowUuid) + "\"))");
    }

    /// A 20 mm square zone, filled solid as a file holds it, without connecting anything.
    std::string filledZone(const std::string& net, const std::string& layer = "In1.Cu") {
        const std::string corners = "(pts (xy -10 -10) (xy 10 -10) (xy 10 10) (xy -10 10))";
        return "(zone (net \"" + net + "\") (layer \"" + layer + "\") (uuid \"" + highUuid + "\") (connect_pads (clearance 0.1)) (polygon " + corners +
               ") (fill yes) (filled_polygon (layer \"" + layer + "\") " + corners + "))\n";
    }

    drc::Report checked(const qicad::Board& board, const std::vector<Check>& checks, const qicad::CustomRules* rules = nullptr, const qicad::Project* inProject = nullptr,
                        double epsilon = 0.0005) {
        qicad::Environment environment;
        environment.project = inProject;
        drc::RuleSet set = board.designRules(environment, rules);
        set.checks.clear();
        for (const Check check : checks) {
            set.checks.emplace(check, qicad::Severity::Error);
        }
        set.clearanceEpsilon = epsilon;
        auto report = board.checkDesignRulesAndWait(std::move(set), environment);
        REQUIRE_OK(report);
        for (const auto& warning : report->warnings) {
            std::cerr << "    warning: " << warning.message << '\n';
        }
        return std::move(*report);
    }

    drc::Report checked(const qicad::Board& board, Check check, const std::string& rules = "", const qicad::Project* inProject = nullptr) {
        if (rules.empty()) {
            return checked(board, std::vector<Check>{check}, nullptr, inProject);
        }
        const qicad::CustomRules parsedRules = rulesOf(rules);
        return checked(board, std::vector<Check>{check}, &parsedRules, inProject);
    }

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-6;
    }

    /// How many of `report`'s violations are on `layer`.
    std::size_t countOn(const drc::Report& report, const std::string& layer) {
        return static_cast<std::size_t>(std::ranges::count_if(report.violations, [&](const drc::Violation violation) {
            const auto layers = drc::layersOf(violation);
            return std::ranges::find(layers, layer) != layers.end();
        }));
    }

    /// The only violation of `report`, which must have just the one.
    drc::Violation only(const drc::Report& report, const std::source_location& from = std::source_location::current()) {
        if (report.violations.size() != 1) {
            test::fail(from.file_name(), static_cast<int>(from.line()), "expected one violation, not " + std::to_string(report.violations.size()));
            throw test::Abort{};
        }
        return *report.violations.begin();
    }

}  // namespace

// --- holes against copper ---------------------------------------------------------

TEST_CASE("hole rules: a hole keeps clear of other nets' copper where it has no land") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0.35, "VCC"));
    const drc::Report report = checked(board, Check::HoleClearance);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::HoleClearance);
    CHECK(violation.severity == qicad::Severity::Error);

    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[0].reference == (ItemReference{0, std::nullopt}));
    CHECK(std::holds_alternative<drc::Hole>(violation.items[0].part));
    CHECK(violation.items[0].net == "GND");
    CHECK(std::holds_alternative<drc::WholeItem>(violation.items[1].part));
    CHECK(violation.items[1].net == "VCC");

    REQUIRE(violation.measurement.has_value());
    CHECK(near(violation.measurement->measured, 0.1));
    CHECK(near(violation.measurement->required, 0.25));
    CHECK(!violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Millimetres);
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::BuiltIn);

    REQUIRE(violation.locations.size() == 2);
    CHECK(violation.locations[0].layer == std::optional<std::string>("In1.Cu"));

    // On the hole, nearest the track, the lower UUID first and no layer.
    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == drc::MarkerType::HoleClearance);
    CHECK(violation.marker->xNanometres == 0);
    CHECK(violation.marker->yNanometres == 150000);
    CHECK(!violation.marker->layer.has_value());
    REQUIRE(violation.marker->items.size() == 2);
    CHECK(violation.marker->items[0].str() == lowUuid);
    CHECK(violation.marker->items[1].str() == highUuid);
}

TEST_CASE("hole rules: the marker takes the lower UUID first, whichever is the hole") {
    const qicad::Board board = parsed(bareVia(0, 0, "GND", highestUuid) + track(0.35, "VCC", "In1.Cu", lowUuid));
    const drc::Violation violation = only(checked(board, Check::HoleClearance));
    CHECK(std::holds_alternative<drc::WholeItem>(violation.items[0].part));
    CHECK(std::holds_alternative<drc::Hole>(violation.items[1].part));
    CHECK(violation.marker->items[0].str() == lowUuid);
    // On the track, nearest the hole.
    CHECK(violation.marker->yNanometres == 250000);
}

TEST_CASE("hole rules: what sets the hole clearance") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0.35, "VCC"));

    const qicad::Project wide = project(R"({"board": {"design_settings": {"rules": {"min_hole_clearance": 0.2}}}})");
    const drc::Violation byProject = only(checked(board, Check::HoleClearance, "", &wide));
    CHECK(near(byProject.measurement->required, 0.2));
    CHECK(byProject.measurement->source.kind == drc::RequirementSource::Kind::Project);

    const qicad::Project narrow = project(R"({"board": {"design_settings": {"rules": {"min_hole_clearance": 0.05}}}})");
    CHECK(checked(board, Check::HoleClearance, "", &narrow).violations.empty());

    const drc::Report byRule = checked(board, Check::HoleClearance, "(rule \"far\" (severity warning) (constraint hole_clearance (min 0.5mm)))", &narrow);
    const drc::Violation ruled = only(byRule);
    CHECK(near(ruled.measurement->required, 0.5));
    CHECK(ruled.measurement->source.kind == drc::RequirementSource::Kind::Rule);
    CHECK(ruled.measurement->source.name == "far");
    CHECK(ruled.severity == qicad::Severity::Warning);

    // A rule is no floor's subject, and a negative one permits anything.
    CHECK(checked(board, Check::HoleClearance, "(rule \"near\" (constraint hole_clearance (min 0.05mm)))", &wide).violations.empty());
    CHECK(checked(board, Check::HoleClearance, "(rule \"any\" (constraint hole_clearance (min -1mm)))", &wide).violations.empty());

    // A rule for another layer leaves it as it was, and a rule's exclusion excludes.
    CHECK(checked(board, Check::HoleClearance, "(rule \"other\" (layer \"F.Cu\") (constraint hole_clearance (min 0.05mm)))").violations.size() == 1);
    const drc::Report excluding = checked(board, Check::HoleClearance, "(rule \"seen\" (severity exclusion) (constraint hole_clearance (min 0.5mm)))");
    CHECK(only(excluding).exclusion.has_value());

    // A condition may ask about either item, and about the hole.
    CHECK(checked(board, Check::HoleClearance, "(rule \"near\" (constraint hole_clearance (min 0.05mm)) (condition \"B.Via_Type == 'Through'\"))").violations.empty());
    CHECK(checked(board, Check::HoleClearance, "(rule \"near\" (constraint hole_clearance (min 0.05mm)) (condition \"A.Hole_Size_X > 1mm\"))").violations.size() == 1);
}

TEST_CASE("hole rules: which pairs have a hole clearance") {
    // One net: not for a via and a track.
    CHECK(checked(parsed(bareVia(0, 0) + track(0.35, "GND")), Check::HoleClearance).violations.empty());
    // No net in a hole, and one in the copper: yes.
    CHECK(checked(parsed(mountingHole(0, 0) + track(0.7, "VCC")), Check::HoleClearance).violations.size() == 1);
    // No net in either: yes, for a pad and a track.
    CHECK(near(only(checked(parsed(mountingHole(0, 0) + track(0.7, "")), Check::HoleClearance)).measurement->measured, 0.1));
    // A hole keeps clear only of the layers it goes through.
    CHECK(checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + track(0.2, "VCC", "B.Cu")), Check::HoleClearance).violations.empty());
    CHECK(checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + track(0.2, "VCC", "F.Cu")), Check::HoleClearance).violations.size() == 1);
    // A through pad's hole goes through every layer, whatever lands it has.
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"F.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) + "\"))";
    CHECK(checked(parsed(footprint(0, 0, pad) + track(0.5, "VCC", "B.Cu")), Check::HoleClearance).violations.size() == 1);
    // Text is not among what a hole clearance compares.
    const std::string text = "(gr_text \"X\" (at 0 0.3) (layer \"In1.Cu\") (effects (font (size 1 1))))\n";
    CHECK(checked(parsed(bareVia(0, 0) + text), Check::HoleClearance).violations.empty());
}

TEST_CASE("hole rules: what a shared net excuses") {
    const auto results = [](const std::string& body) { return checked(parsed(body), Check::HoleClearance).violations.size(); };
    const auto measured = [](const std::string& body, const std::source_location& from = std::source_location::current()) {
        return only(checked(parsed(body), Check::HoleClearance), from).measurement->measured;
    };
    // A via and routed copper of its net, even running through its hole.
    CHECK(results(via(0, 0) + track(0, "GND", "F.Cu")) == 0);
    CHECK(results(bareVia(0, 0) + track(0.1, "GND")) == 0);
    CHECK(results(bareVia(0, 0) + track(0.35, "GND")) == 0);
    CHECK(results(via(0, 0) + via(0.3, 0, "GND", highUuid)) == 0);
    // Having no net is having the same one, here.
    CHECK(results(bareVia(0, 0, "") + track(0.1, "")) == 0);
    // So stacked microvias on a net have no hole clearance, and on two nets they have: each
    // hole against the other's land, the two one finding.
    const std::string lower = "(via micro (at 0 0) (size 0.3) (drill 0.1) (layers \"In1.Cu\" \"In2.Cu\") (net \"VCC\") (uuid \"" + std::string(highUuid) + "\"))\n";
    CHECK(checked(parsedFour(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0) + spanningVia("micro", "In1.Cu", "In2.Cu", 0, 0, highUuid)), Check::HoleClearance).violations.empty());
    CHECK(checked(parsedFour(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0) + lower), Check::HoleClearance).violations.size() == 1);

    // A zone on a net and what is on that net, a via's or a pad's hole.
    const auto pad = [](const std::string& net) { return footprint(0, 0, "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"*.Cu\") (net \"" + net + "\"))"); };
    CHECK(results(via(0, 0) + filledZone("GND")) == 0);
    CHECK(results(bareVia(0, 0) + filledZone("GND")) == 0);
    CHECK(results(pad("GND") + filledZone("GND")) == 0);
    // A zone with no net has no excuse, and nor does what has none on a zone with one.
    CHECK(near(measured(bareVia(0, 0, "") + filledZone("")), 0.0));
    CHECK(near(measured(bareVia(0, 0, "") + filledZone("GND")), 0.0));
    CHECK(near(measured(bareVia(0, 0) + filledZone("")), 0.0));

    // Two pads on a net, but not two with none, for which each hole has the other's land: one
    // finding, the less clearance of the two.
    const auto padPair = [](const std::string& first, const std::string& second) {
        return "(pad \"" + first + "\" thru_hole circle (at 0 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\"))\n(pad \"" + second + "\" thru_hole circle (at 0.7 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\"))";
    };
    const std::string onNet = "(pad \"1\" thru_hole circle (at 0 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\") (net \"GND\"))\n(pad \"2\" thru_hole circle (at 0.7 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\") (net \"GND\"))";
    CHECK(results(footprint(0, 0, onNet)) == 0);
    CHECK(results(footprint(0, 0, padPair("1", "2"))) == 1);
    // Unless they are one pad: in one footprint, with one number that is not empty.
    CHECK(results(footprint(0, 0, padPair("1", "1"))) == 0);
    CHECK(results(footprint(0, 0, padPair("", ""))) == 1);
    const std::string apartFirst = "(pad \"1\" thru_hole circle (at 0 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\"))";
    CHECK(results(footprint(0, 0, apartFirst) + footprint(0.7, 0, apartFirst)) == 1);
    const std::string twoNets = "(pad \"1\" thru_hole circle (at 0 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\") (net \"GND\"))\n(pad \"1\" thru_hole circle (at 0.7 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\") (net \"VCC\"))";
    CHECK(results(footprint(0, 0, twoNets)) == 0);

    // A pad and anything else on its net: a track on its land, in its hole, or only near it.
    CHECK(results(pad("GND") + track(0.5, "GND", "F.Cu")) == 0);
    CHECK(results(pad("GND") + track(0, "GND", "F.Cu")) == 0);
    const std::string smallLand = footprint(0, 0, "(pad \"1\" thru_hole circle (at 0 0) (size 0.7 0.7) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))");
    CHECK(results(smallLand + track(0.55, "GND", "F.Cu")) == 0);
    // Or a via in it, a pad with no hole for its hole to find.
    const std::string surface = footprint(0, 0, "(pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\"))");
    CHECK(results(surface + bareVia(0, 0)) == 0);
    // Or a shape bearing its net, which a via has no such excuse from, not being routed.
    const std::string shape = "(gr_line (start -5 0.35) (end 5 0.35) (stroke (width 0.2) (type solid)) (layer \"In1.Cu\") (net \"GND\") (uuid \"" + std::string(highUuid) + "\"))\n";
    CHECK(results(pad("GND") + shape) == 0);
    CHECK(near(measured(bareVia(0, 0) + shape), 0.1));

    // Sharing no net excuses nothing, however it meets a land.
    CHECK(near(measured(via(0, 0) + track(0.35, "VCC", "F.Cu")), 0.1));
    CHECK(near(measured(pad("GND") + track(0.5, "VCC", "F.Cu")), 0.1));
    CHECK(near(measured(surface + bareVia(0, 0, "VCC")), 0.0));
    // With no net to share, a pad has no excuse either, from a track or a via.
    const std::string netless = footprint(0, 0, "(pad \"\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"*.Cu\"))");
    CHECK(near(measured(netless + track(0.5, "", "F.Cu")), 0.1));
    CHECK(near(measured(footprint(0, 0, "(pad \"\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\"))") + bareVia(0, 0, "")), 0.0));
    // A physical clearance is another matter, whatever is excused.
    const std::string physical = "(rule \"p\" (constraint physical_hole_clearance (min 0.2mm)))";
    CHECK(near(only(checked(parsed(via(0, 0) + track(0.35, "GND", "F.Cu")), Check::PhysicalHoleClearance, physical)).measurement->measured, 0.1));
    CHECK(checked(parsed(bareVia(0, 0) + filledZone("GND")), Check::PhysicalHoleClearance, physical).violations.size() == 1);
    // And text is its alone, though both are run.
    const std::string text = "(gr_text \"X\" (at 0 0.3) (layer \"In1.Cu\") (effects (font (size 1 1))))\n";
    const qicad::CustomRules physicalRule = rulesOf(physical);
    const drc::Violation ofText = only(checked(parsed(bareVia(0, 0) + text), std::vector<Check>{Check::HoleClearance, Check::PhysicalHoleClearance}, &physicalRule));
    CHECK(ofText.check == Check::PhysicalHoleClearance);
}

TEST_CASE("hole rules: a hole overlapping copper measures nothing, and says where") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0, "VCC"));
    const drc::Violation violation = only(checked(board, Check::HoleClearance));
    CHECK(near(violation.measurement->measured, 0.0));
    CHECK(near(violation.measurement->required, 0.25));
    REQUIRE(violation.locations.size() == 1);
    CHECK(!violation.locations[0].item.has_value());
    REQUIRE(violation.locations[0].region.has_value());
    CHECK(violation.locations[0].layer == std::optional<std::string>("In1.Cu"));
    // The least point of the hole and the track, on the grid.
    CHECK(violation.marker->xNanometres == -150000);
    CHECK(violation.marker->yNanometres == 0);
}

TEST_CASE("hole rules: a slot is measured as what it is, and the drill's offset moves no hole") {
    const auto slotPad = [](const std::string& at) {
        return "(pad \"1\" np_thru_hole oval (at 0 0 " + at + ") (size 2 1) (drill oval 2 1) (layers \"*.Cu\") (uuid \"" + std::string(lowUuid) + "\"))";
    };
    // Along x, it reaches 1 mm along it, and 0.5 mm across.
    const drc::Violation beside = only(checked(parsed(footprint(0, 0, slotPad("0")) + track(0.7, "VCC")), Check::HoleClearance));
    CHECK(near(beside.measurement->measured, 0.1));
    const drc::Violation atEnd = only(checked(parsed(footprint(0, 0, slotPad("0")) + upright(1.3, "VCC")), Check::HoleClearance));
    CHECK(near(atEnd.measurement->measured, 0.2));
    // Clear of it where a disc as wide as it is long would not be.
    CHECK(checked(parsed(footprint(0, 0, slotPad("0")) + track(0.95, "VCC")), Check::HoleClearance).violations.empty());
    // Turned with the pad, whose stored angle is its absolute one on the board: a
    // footprint turned the same way does not turn it again, and one stored as 0 stays
    // along x however its footprint is turned.
    const drc::Violation turned = only(checked(parsed(footprint(0, 0, slotPad("90")) + upright(0.7, "VCC")), Check::HoleClearance));
    CHECK(near(turned.measurement->measured, 0.1));
    const auto inTurnedFootprint = [&](const std::string& angle) {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0 90)\n  " + slotPad(angle) + ")\n";
    };
    const drc::Violation alongY = only(checked(parsed(inTurnedFootprint("90") + upright(0.7, "VCC")), Check::HoleClearance));
    CHECK(near(alongY.measurement->measured, 0.1));
    const drc::Violation alongX = only(checked(parsed(inTurnedFootprint("0") + upright(0.7, "VCC")), Check::HoleClearance));
    CHECK(near(alongX.measurement->measured, 0.0));

    // The land moves by the offset; the hole stays on the pad.
    const std::string offset = "(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 0.6 (offset 0.5 0)) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) + "\"))";
    CHECK(checked(parsed(footprint(0, 0, offset) + upright(0.75, "VCC")), Check::HoleClearance).violations.empty());
    const drc::Violation moved = only(checked(parsed(footprint(0, 0, offset) + upright(-0.6, "VCC")), Check::HoleClearance));
    CHECK(near(moved.measurement->measured, 0.2));
}

TEST_CASE("hole rules: a hole through a fill of another net") {
    const qicad::Board crossed = parsed(bareVia(0, 0) + filledZone("VCC"));
    const drc::Violation violation = only(checked(crossed, Check::HoleClearance));
    CHECK(near(violation.measurement->measured, 0.0));
    CHECK(std::holds_alternative<drc::FillPart>(violation.items[1].part));

    // Not of its own net, and not if the fill is on another layer.
    CHECK(checked(parsed(bareVia(0, 0) + filledZone("GND")), Check::HoleClearance).violations.empty());
    CHECK(checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + filledZone("VCC", "B.Cu")), Check::HoleClearance).violations.empty());

    // A fill made under the rule keeps clear of it, as filling keeps clear of holes.
    const std::string outline = "(zone (net \"VCC\") (layer \"In1.Cu\") (polygon (pts (xy -10 -10) (xy 10 -10) (xy 10 10) (xy -10 10))))\n";
    qicad::Board fresh = parsed(bareVia(0, 0) + mountingHole(5, 5) + outline);
    const qicad::CustomRules rules = rulesOf("(rule \"far\" (constraint hole_clearance (min 1mm)))");
    qicad::Environment environment;
    fresh.setStandardInputs(environment, &rules);
    fresh.startJob<qicad::board::JobKind::DesignRules>();
    fresh.waitForJobs();
    REQUIRE(!fresh.jobError(qicad::board::JobKind::DesignRules));
    const auto report = fresh.designRuleReport();
    REQUIRE(report != nullptr);
    CHECK(report->measured == drc::MeasuredFills::Authoritative);
    for (const auto& found : report->violations) {
        CHECK(found.check != Check::HoleClearance);
    }
}

TEST_CASE("hole rules: a fill keeps clear of a hole as it is on the layer") {
    const auto refilled = [](const std::string& body, const std::string& before = "") {
        qicad::Board board = parsed(body, before);
        const qicad::Environment environment;
        board.setStandardInputs(environment, nullptr);
        board.startJob<qicad::board::JobKind::DesignRules>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::DesignRules));
        const auto report = board.designRuleReport();
        REQUIRE(report != nullptr);
        return static_cast<std::size_t>(std::ranges::count(report->violations, Check::HoleClearance, &drc::Violation::check));
    };
    const std::string plane = "(zone (net \"VCC\") (layer \"In1.Cu\") (polygon (pts (xy -10 -10) (xy 10 -10) (xy 10 10) (xy -10 10))))\n";
    // Wider than the land and any clearance of it, so that nothing else would keep it off.
    const std::string backdrilled = "(via (at 0 0) (size 0.6) (drill 0.3) (backdrill (size 1.5) (layers \"In1.Cu\" \"B.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    CHECK(refilled(backdrilled + plane) == 0);
    const std::string tertiary = "(via (at 0 0) (size 0.6) (drill 0.3) (tertiary_drill (size 1.5) (layers \"F.Cu\" \"In1.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    CHECK(refilled(tertiary + plane) == 0);
    const std::string machinedVia = "(via (at 0 0) (size 0.6) (drill 0.3) (front_post_machining counterbore (size 1.5) (depth 0.5)) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    CHECK(refilled(machinedVia + plane, stackup) == 0);
    const std::string machinedPad = footprint(0, 0, "(pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.3) (front_post_machining counterbore (size 1.5) (depth 0.5)) (layers \"*.Cu\") (net \"GND\"))");
    CHECK(refilled(machinedPad + plane, stackup) == 0);
    // A fill not on a layer it reaches has only its primary drill to clear.
    const std::string outOfReach = "(via (at 0 0) (size 0.6) (drill 0.3) (backdrill (size 1.5) (layers \"B.Cu\" \"B.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    CHECK(refilled(outOfReach + plane) == 0);

    // On the fill's own net, the primary drill stays connected copper, and the opening goes.
    const auto fillAround = [](const std::string& body, const std::string& before = "") {
        qicad::Board board = parsed(body, before);
        const qicad::Environment environment;
        board.setStandardInputs(environment, nullptr);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
        auto fill = board.copperShape(board.items()[1], "In1.Cu", environment);
        REQUIRE_OK(fill);
        return std::move(*fill);
    };
    const std::string own = "(zone (net \"GND\") (layer \"In1.Cu\") (connect_pads yes) (polygon (pts (xy -10 -10) (xy 10 -10) (xy 10 10) (xy -10 10))))\n";
    const auto whole = fillAround("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n" + own);
    CHECK(whole.windingAt(qicad::Point2d{0.2, 0.0}) != 0);
    const auto opened = fillAround(backdrilled + own);
    CHECK(opened.windingAt(qicad::Point2d{0.7, 0.0}) == 0);
    CHECK(opened.windingAt(qicad::Point2d{0.8, 0.0}) != 0);
    // A physical hole clearance adds to it.
    {
        qicad::Board board = parsed(backdrilled + own);
        const qicad::CustomRules rules = rulesOf("(rule \"gap\" (constraint physical_hole_clearance (min 0.5mm)))");
        const qicad::Environment environment;
        board.setStandardInputs(environment, &rules);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
        const auto fill = board.copperShape(board.items()[1], "In1.Cu", environment);
        REQUIRE_OK(fill);
        CHECK(fill->windingAt(qicad::Point2d{1.2, 0.0}) == 0);
        CHECK(fill->windingAt(qicad::Point2d{1.3, 0.0}) != 0);
    }
    // A layer it does not reach keeps its primary drill's connection.
    const auto beyond = fillAround("(via (at 0 0) (size 0.6) (drill 0.3) (backdrill (size 1.5) (layers \"B.Cu\" \"B.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n" + own);
    CHECK(beyond.windingAt(qicad::Point2d{0.2, 0.0}) != 0);

    // Measuring the fill itself: it starts as far off as the opening and its clearance.
    qicad::Board board = parsed(backdrilled + plane);
    const qicad::Environment environment;
    board.setStandardInputs(environment, nullptr);
    board.startJob<qicad::board::JobKind::ZoneFill>();
    board.waitForJobs();
    REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
    const auto fill = board.copperShape(board.items()[1], "In1.Cu", environment);
    REQUIRE_OK(fill);
    CHECK(fill->windingAt(qicad::Point2d{0.9, 0.0}) == 0);
    CHECK(fill->windingAt(qicad::Point2d{1.1, 0.0}) != 0);
}

TEST_CASE("hole rules: a hole clearance is tested a little inside its distance") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0.4999, "VCC"));
    CHECK(checked(board, std::vector<Check>{Check::HoleClearance}).violations.empty());
    CHECK(checked(board, std::vector<Check>{Check::HoleClearance}, nullptr, nullptr, 0.0).violations.size() == 1);
}

TEST_CASE("hole rules: a net tie's pads need keep no hole clearance") {
    const auto pads = [](const std::string& tied) {
        return footprint(0, 0,
                         "(pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.3) (layers \"*.Cu\") (net \"GND\"))\n"
                         "(pad \"2\" thru_hole circle (at 0.65 0) (size 0.6 0.6) (drill 0.3) (layers \"*.Cu\") (net \"VCC\"))",
                         tied);
    };
    CHECK(checked(parsed(pads("(net_tie_pad_groups \"1, 2\")")), Check::HoleClearance).violations.empty());
    // Each hole against the other's land, on each of the three layers, the two one finding.
    CHECK(checked(parsed(pads("")), Check::HoleClearance).violations.size() == 3);

    // A track on the other tied net may come near the hole only within its own pad's land.
    const auto reaching = [&](double landFrom, double x) {
        const std::string tie =
            "(pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.3) (layers \"*.Cu\") (net \"GND\"))\n"
            "(pad \"2\" smd rect (at " + number(landFrom + 1.0) + " 0) (size 2 2) (layers \"In1.Cu\") (net \"VCC\"))";
        return checked(parsed(footprint(0, 0, tie, "(net_tie_pad_groups \"1, 2\")") + upright(x, "VCC")), Check::HoleClearance);
    };
    CHECK(reaching(0.2, 0.35).violations.empty());
    // Out of that land, nothing excuses it.
    CHECK(reaching(1.0, 0.35).violations.size() == 1);
}

TEST_CASE("hole rules: physical hole clearance holds whatever the net, and only by a rule") {
    const std::string rule = "(rule \"apart\" (constraint physical_hole_clearance (min 0.3mm)))";
    const qicad::Board sameNet = parsed(bareVia(0, 0) + track(0.35, "GND"));
    CHECK(checked(sameNet, Check::PhysicalHoleClearance).violations.empty());
    const drc::Violation violation = only(checked(sameNet, Check::PhysicalHoleClearance, rule));
    CHECK(violation.check == Check::PhysicalHoleClearance);
    CHECK(near(violation.measurement->measured, 0.1));
    CHECK(near(violation.measurement->required, 0.3));
    CHECK(violation.marker->type == drc::MarkerType::HoleClearance);

    // Its own land is not another item, though a fill of its own net is.
    CHECK(checked(parsed(via(0, 0)), Check::PhysicalHoleClearance, rule).violations.empty());
    CHECK(checked(parsed(bareVia(0, 0) + filledZone("GND")), Check::PhysicalHoleClearance, rule).violations.size() == 1);
    // No net in either, and text, which is copper there all the same.
    CHECK(countOn(checked(parsed(mountingHole(0, 0) + track(0.7, "")), Check::PhysicalHoleClearance, rule), "In1.Cu") == 1);
    const std::string text = "(gr_text \"X\" (at 0 0.5) (layer \"In1.Cu\") (effects (font (size 1 1))))\n";
    CHECK(checked(parsed(bareVia(0, 0) + text), Check::PhysicalHoleClearance, rule).violations.size() == 1);

    // Unlike a hole clearance, it is tested at its stated distance.
    const qicad::Board justInside = parsed(bareVia(0, 0) + track(0.4999, "VCC"));
    CHECK(checked(justInside, Check::HoleClearance).violations.empty());
    CHECK(checked(justInside, Check::PhysicalHoleClearance, "(rule \"apart\" (constraint physical_hole_clearance (min 0.25mm)))").violations.size() == 1);

    // It reports apart from a hole clearance broken by the same pair.
    const qicad::CustomRules rules = rulesOf(rule);
    const drc::Report both = checked(parsed(bareVia(0, 0) + track(0.35, "VCC")), std::vector<Check>{Check::HoleClearance, Check::PhysicalHoleClearance}, &rules);
    CHECK(both.violations.size() == 2);

    // Its severity is that of hole_clearance.
    const qicad::Project p = project(R"({"board": {"design_settings": {"rule_severities": {"hole_clearance": "warning"}}}})");
    qicad::Environment environment;
    environment.project = &p;
    auto report = sameNet.checkDesignRulesAndWait(environment, &rules);
    REQUIRE_OK(report);
    bool seen = false;
    for (const auto& found : report->violations) {
        if (found.check == Check::PhysicalHoleClearance) {
            seen = true;
            CHECK(found.severity == qicad::Severity::Warning);
        }
    }
    CHECK(seen);
}

TEST_CASE("hole rules: physical hole clearance against a footprint's enclosed courtyard") {
    const auto board = [](const std::string& body) {
        auto parsedBoard = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user) (31 \"F.CrtYd\" user) (30 \"B.CrtYd\" user))\n" +
            nets + body + ")");
        if (!parsedBoard) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsedBoard.error().message);
            return qicad::Board{};
        }
        return std::move(*parsedBoard);
    };
    // For footprints alone, as these have reference text on their silkscreen as well.
    const std::string rule = "(rule \"apart\" (constraint physical_hole_clearance (min 0.5mm)) (condition \"A.Type == 'Footprint' || B.Type == 'Footprint'\"))";
    const auto rect = [](double left, double top, double right, double bottom, const std::string& layer = "F.CrtYd", double width = 0.1) {
        return "(fp_rect (start " + number(left) + " " + number(top) + ") (end " + number(right) + " " + number(bottom) + ") (stroke (width " + number(width) +
               ") (type solid)) (fill no) (layer \"" + layer + "\"))";
    };
    const auto owning = [](const std::string& body) {
        return footprint(0, 0, body, "(uuid \"" + std::string(highestUuid) + "\")");
    };

    // Near it from outside, measured to what it encloses, and named by the footprint.
    const qicad::Board outside = board(via(0, 0) + owning(rect(-5, 0.5, 5, 5)));
    const drc::Report nearby = checked(outside, Check::PhysicalHoleClearance, rule);
    const drc::Violation violation = only(nearby);
    CHECK(near(violation.measurement->measured, 0.35));
    CHECK(countOn(nearby, "F.CrtYd") == 1);
    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[1].reference == (ItemReference{1, std::nullopt}));
    CHECK(drc::itemName(violation.items[1], outside) == "footprint U7");
    REQUIRE(violation.marker->items.size() == 2);
    CHECK(violation.marker->items[0].str() == lowUuid);
    CHECK(violation.marker->items[1].str() == highestUuid);
    CHECK(checked(outside, Check::HoleClearance).violations.empty());

    // Inside it there is no clearance at all, however far from its lines.
    const drc::Violation inside = only(checked(board(via(0, 2.5) + owning(rect(-5, 0.5, 5, 5))), Check::PhysicalHoleClearance, rule));
    CHECK(near(inside.measurement->measured, 0.0));
    // Far outside it there is nothing to report.
    CHECK(checked(board(via(0, -5) + owning(rect(-5, 0.5, 5, 5))), Check::PhysicalHoleClearance, rule).violations.empty());

    // Never its own footprint's.
    const std::string ownPad = "(pad \"1\" thru_hole circle (at 0 2.5) (size 0.6 0.6) (drill 0.3) (layers \"F.Cu\") (net \"GND\"))";
    CHECK(checked(board(owning(ownPad + rect(-5, 0.5, 5, 5))), Check::PhysicalHoleClearance, rule).violations.empty());

    // It is what the graphics enclose, not their strokes.
    CHECK(near(only(checked(board(via(0, 0) + owning(rect(-5, 0.5, 5, 5, "F.CrtYd", 0.4))), Check::PhysicalHoleClearance, rule)).measurement->measured, 0.35));
    // Lines make one as a rectangle does, joined as an outline's are.
    const auto line = [](double x0, double y0, double x1, double y1) {
        return "(fp_line (start " + number(x0) + " " + number(y0) + ") (end " + number(x1) + " " + number(y1) + ") (stroke (width 0.1) (type solid)) (layer \"F.CrtYd\"))";
    };
    const std::string threeSides = line(-5, 0.5, 5, 0.5) + line(5, 0.5, 5, 5) + line(5, 5, -5, 5);
    CHECK(near(only(checked(board(via(0, 2.5) + owning(threeSides + line(-5, 5, -5, 0.5))), Check::PhysicalHoleClearance, rule)).measurement->measured, 0.0));
    // Those that do not close enclose nothing, and are no body, near or not.
    CHECK(checked(board(via(0, 0) + owning(threeSides)), Check::PhysicalHoleClearance, rule).violations.empty());

    // Of several closed ones, all, whichever comes first.
    const std::string around = rect(-5, 0.5, 5, 5);
    const std::string elsewhere = rect(50, 50, 60, 60);
    CHECK(near(only(checked(board(via(0, 2.5) + owning(around + elsewhere)), Check::PhysicalHoleClearance, rule)).measurement->measured, 0.0));
    CHECK(near(only(checked(board(via(0, 2.5) + owning(elsewhere + around)), Check::PhysicalHoleClearance, rule)).measurement->measured, 0.0));
    // One inside another is a hole in it, so a hole in that is measured to its edge.
    CHECK(near(only(checked(board(via(0, 2.5) + owning(rect(-8, -2, 8, 8) + rect(-2, 2, 2, 4))), Check::PhysicalHoleClearance, rule)).measurement->measured, 0.35));

    // What is merely drawn on the layer, and no footprint's, is no courtyard.
    const std::string drawn = "(gr_rect (start -5 0.5) (end 5 5) (stroke (width 0.1) (type solid)) (fill no) (layer \"F.CrtYd\"))\n";
    CHECK(checked(board(via(0, 2.5) + drawn), Check::PhysicalHoleClearance, rule).violations.empty());

    // A hole goes by the side it reaches.
    const std::string fromBack = spanningVia("blind", "In1.Cu", "B.Cu", 0, 2.5, lowUuid, 0.6, 0.3);
    CHECK(checked(board(fromBack + owning(rect(-5, 0.5, 5, 5))), Check::PhysicalHoleClearance, rule).violations.empty());
    CHECK(checked(board(fromBack + owning(rect(-5, 0.5, 5, 5, "B.CrtYd"))), Check::PhysicalHoleClearance, rule).violations.size() == 1);

    // To a rule it is a footprint, on that layer.
    const qicad::Board within = board(via(0, 2.5) + owning(rect(-5, 0.5, 5, 5)));
    CHECK(checked(within, Check::PhysicalHoleClearance, rule).violations.size() == 1);
    CHECK(checked(within, Check::PhysicalHoleClearance, "(rule \"apart\" (constraint physical_hole_clearance (min 0.5mm)) (condition \"A.Type == 'Graphic' || B.Type == 'Graphic'\"))").violations.empty());
    CHECK(checked(within, Check::PhysicalHoleClearance, "(rule \"apart\" (layer \"F.CrtYd\") (constraint physical_hole_clearance (min 0.5mm)))").violations.size() == 1);
    CHECK(checked(within, Check::PhysicalHoleClearance, "(rule \"apart\" (layer \"F.SilkS\") (constraint physical_hole_clearance (min 0.5mm)))").violations.empty());
}

TEST_CASE("hole rules: physical hole clearance holds on non-copper layers") {
    const auto board = [](const std::string& body) {
        auto parsedBoard = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user) (36 \"B.SilkS\" user) (41 \"Dwgs.User\" user) (31 \"F.CrtYd\" user) (30 \"B.CrtYd\" user))\n" +
            nets + body + ")");
        if (!parsedBoard) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsedBoard.error().message);
            return qicad::Board{};
        }
        return std::move(*parsedBoard);
    };
    const auto line = [](const std::string& layer) {
        return "(gr_line (start -5 0.5) (end 5 0.5) (stroke (width 0.1) (type solid)) (layer \"" + layer + "\") (uuid \"" + std::string(highUuid) + "\"))\n";
    };
    const std::string rule = "(rule \"apart\" (constraint physical_hole_clearance (min 0.5mm)))";

    // On silk: a graphic, and text.
    const drc::Violation silk = only(checked(board(via(0, 0) + line("F.SilkS")), Check::PhysicalHoleClearance, rule));
    CHECK(drc::layersOf(silk) == (std::vector<std::string>{"F.SilkS"}));
    CHECK(near(silk.measurement->measured, 0.3));
    const std::string text = "(gr_text \"X\" (at 0 0.5) (layer \"F.SilkS\") (effects (font (size 1 1))))\n";
    CHECK(countOn(checked(board(via(0, 0) + text), Check::PhysicalHoleClearance, rule), "F.SilkS") == 1);
    // A hole clearance does not go there.
    CHECK(checked(board(via(0, 0) + line("F.SilkS")), Check::HoleClearance).violations.empty());
    // A table and its cell are bodies of their own, by their own UUIDs.
    const auto table = [](const std::string& note) {
        return "(table (column_count 1) (layer \"F.SilkS\") (uuid \"" + std::string(highUuid) + "\") (column_widths 4) (row_heights 3) (cells "
               "(table_cell \"" + note + "\" (start -2 0.5) (end 2 3.5) (span 1 1) (layer \"F.SilkS\") (uuid \"" + std::string(highestUuid) + "\") (effects (font (size 1 1))))))\n";
    };
    const std::string wide = "(rule \"apart\" (constraint physical_hole_clearance (min 3mm)))";
    CHECK(checked(board(via(0, 0) + table("")), Check::PhysicalHoleClearance, wide).violations.size() == 1);
    const drc::Report tableAndCell = checked(board(via(0, 0) + table("note")), Check::PhysicalHoleClearance, wide);
    REQUIRE(tableAndCell.violations.size() == 2);
    CHECK(std::ranges::count_if(tableAndCell.violations, [](const drc::Violation& one) {
              return std::ranges::any_of(one.items, [](const drc::ViolationItem& item) { return item.reference.cell.has_value(); });
          }) == 1);
    // A drawing layer is no part of what is made.
    CHECK(checked(board(via(0, 0) + line("Dwgs.User")), Check::PhysicalHoleClearance, rule).violations.empty());

    // A via reaches only the side its span comes to, and a pad's hole both.
    const std::string fromBack = spanningVia("blind", "In1.Cu", "B.Cu", 0, 0, lowUuid, 0.6, 0.3);
    CHECK(checked(board(fromBack + line("F.SilkS")), Check::PhysicalHoleClearance, rule).violations.empty());
    CHECK(checked(board(fromBack + line("B.SilkS")), Check::PhysicalHoleClearance, rule).violations.size() == 1);
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.3) (layers \"F.Cu\") (net \"GND\"))";
    CHECK(countOn(checked(board(footprint(0, 0, pad) + line("B.SilkS")), Check::PhysicalHoleClearance, rule), "B.SilkS") == 1);

    // A rule for one layer holds on that alone, copper or not.
    const std::string onSilk = "(rule \"apart\" (layer \"F.SilkS\") (constraint physical_hole_clearance (min 0.5mm)))";
    CHECK(checked(board(via(0, 0) + line("F.SilkS")), Check::PhysicalHoleClearance, onSilk).violations.size() == 1);
    CHECK(checked(board(via(0, 0) + line("B.SilkS")), Check::PhysicalHoleClearance, onSilk).violations.empty());
    CHECK(checked(board(via(0, 0) + track(0.5, "VCC", "B.Cu")), Check::PhysicalHoleClearance, onSilk).violations.empty());
    const std::string onCopper = "(rule \"apart\" (layer \"F.Cu\") (constraint physical_hole_clearance (min 0.5mm)))";
    CHECK(checked(board(via(0, 0) + line("F.SilkS")), Check::PhysicalHoleClearance, onCopper).violations.empty());
    // A condition can tell what it is looking at, on a layer that is not copper.
    const std::string graphics = "(rule \"apart\" (constraint physical_hole_clearance (min 0.5mm)) (condition \"A.Type == 'Graphic' || B.Type == 'Graphic'\"))";
    CHECK(checked(board(via(0, 0) + line("F.SilkS")), Check::PhysicalHoleClearance, graphics).violations.size() == 1);
    const std::string notGraphics = "(rule \"apart\" (constraint physical_hole_clearance (min 0.5mm)) (condition \"A.Type == 'Text' || B.Type == 'Text'\"))";
    CHECK(checked(board(via(0, 0) + line("F.SilkS")), Check::PhysicalHoleClearance, notGraphics).violations.empty());

    // The job's copy of the board can do this too.
    qicad::Board viaJob = board(via(0, 0) + line("F.SilkS"));
    const qicad::CustomRules rules = rulesOf(rule);
    const qicad::Environment environment;
    viaJob.setStandardInputs(environment, &rules);
    viaJob.startJob<qicad::board::JobKind::DesignRules>();
    viaJob.waitForJobs();
    REQUIRE(!viaJob.jobError(qicad::board::JobKind::DesignRules));
    const auto report = viaJob.designRuleReport();
    REQUIRE(report != nullptr);
    CHECK(countOn(*report, "F.SilkS") == 1);
    CHECK(report->warnings.empty());
}

// --- holes against holes -----------------------------------------------------------

TEST_CASE("hole rules: holes too close") {
    const std::string rule = "(rule \"apart\" (constraint hole_to_hole (min 0.25mm)))";
    const qicad::Board board = parsed(via(0, 0, "GND", highUuid) + via(0.5, 0, "VCC", lowUuid));
    CHECK(checked(board, Check::HoleToHole).violations.empty());
    const drc::Violation violation = only(checked(board, Check::HoleToHole, rule));
    CHECK(violation.check == Check::HoleToHole);
    CHECK(near(violation.measurement->measured, 0.2));
    CHECK(near(violation.measurement->required, 0.25));
    CHECK(violation.measurement->source.name == "apart");
    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[0].reference == (ItemReference{1, std::nullopt}));
    CHECK(std::holds_alternative<drc::Hole>(violation.items[0].part));
    CHECK(std::holds_alternative<drc::Hole>(violation.items[1].part));
    CHECK(drc::layersOf(violation).empty());
    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == drc::MarkerType::DrilledHolesTooClose);
    CHECK(violation.marker->items[0].str() == lowUuid);
    CHECK(violation.marker->xNanometres == 350000);
    CHECK(violation.marker->yNanometres == 0);

    // At its default severity.
    const qicad::CustomRules rules = rulesOf(rule);
    auto report = board.checkDesignRulesAndWait(qicad::Environment{}, &rules);
    REQUIRE_OK(report);
    const auto found = std::ranges::find(report->violations, Check::HoleToHole, &drc::Violation::check);
    REQUIRE(found != report->violations.end());
    CHECK(found->severity == qicad::Severity::Warning);

    // Passing at exactly the distance, and with a rule that says less.
    CHECK(checked(board, Check::HoleToHole, "(rule \"apart\" (constraint hole_to_hole (min 0.2mm)))").violations.empty());
}

TEST_CASE("hole rules: holes are compared whatever their nets and plating") {
    const std::string rule = "(rule \"apart\" (constraint hole_to_hole (min 0.5mm)))";
    // One net, and a plated hole against a mounting hole.
    CHECK(checked(parsed(via(0, 0, "GND") + via(0.5, 0, "GND", highUuid)), Check::HoleToHole, rule).violations.size() == 1);
    CHECK(checked(parsed(via(0, 0, "GND") + mountingHole(0.8, 0)), Check::HoleToHole, rule).violations.size() == 1);
    // Two pads of one footprint.
    const std::string pads =
        "(pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.3) (layers \"*.Cu\") (net \"GND\"))\n"
        "(pad \"2\" thru_hole circle (at 0.5 0) (size 0.6 0.6) (drill 0.3) (layers \"*.Cu\") (net \"VCC\"))";
    CHECK(checked(parsed(footprint(10, 10, pads)), Check::HoleToHole, rule).violations.size() == 1);
    // One copper layer in common is enough, as where one lands and the other starts,
    // and with none they are not compared.
    CHECK(checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + spanningVia("blind", "In1.Cu", "B.Cu", 0.2, 0, highUuid)), Check::HoleToHole, rule).violations.size() == 1);
    CHECK(checked(parsedFour(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + spanningVia("blind", "In2.Cu", "B.Cu", 0.2, 0, highUuid)), Check::HoleToHole, rule).violations.empty());
    // Overlapping holes measure nothing, with what they share.
    const drc::Violation overlapping = only(checked(parsed(via(0, 0) + via(0.2, 0, "GND", highUuid)), Check::HoleToHole, rule));
    CHECK(near(overlapping.measurement->measured, 0.0));
    REQUIRE(overlapping.locations.size() == 1);
    CHECK(overlapping.locations[0].region.has_value());
}

TEST_CASE("hole rules: what sets how far apart holes are") {
    const qicad::Board board = parsed(via(0, 0) + via(0.5, 0, "VCC", highUuid));
    const qicad::Project limit = project(R"({"board": {"design_settings": {"rules": {"min_hole_to_hole": 0.25}}}})");
    const drc::Violation byProject = only(checked(board, Check::HoleToHole, "", &limit));
    CHECK(near(byProject.measurement->required, 0.25));
    CHECK(byProject.measurement->source.kind == drc::RequirementSource::Kind::Project);

    // A rule replaces it, for less or for more.
    CHECK(checked(board, Check::HoleToHole, "(rule \"near\" (constraint hole_to_hole (min 0.1mm)))", &limit).violations.empty());
    CHECK(near(only(checked(board, Check::HoleToHole, "(rule \"far\" (constraint hole_to_hole (min 1mm)))", &limit)).measurement->required, 1.0));

    // It is tested a little inside its distance.
    CHECK(checked(parsed(via(0, 0) + via(0.5499, 0, "VCC", highUuid)), Check::HoleToHole, "", &limit).violations.empty());

    // It is tested without a layer, so a rule for one holds of them all if the board has
    // that layer, and is not selected if it does not.
    const qicad::CustomRules onOne = rulesOf("(rule \"far\" (layer \"F.Cu\") (constraint hole_to_hole (min 1mm)))");
    const drc::Report report = checked(board, std::vector<Check>{Check::HoleToHole}, &onOne, &limit);
    CHECK(near(only(report).measurement->required, 1.0));
    CHECK(report.warnings.empty());
    CHECK(near(only(checked(board, Check::HoleToHole, "(rule \"far\" (layer \"In9.Cu\") (constraint hole_to_hole (min 1mm)))", &limit)).measurement->required, 0.25));
}

TEST_CASE("hole rules: holes on one centre are co-located, and not too close as well") {
    const qicad::Board board = parsed(via(1, 1, "GND", highUuid) + via(1, 1, "VCC", lowUuid));
    const qicad::CustomRules rule = rulesOf("(rule \"apart\" (constraint hole_to_hole (min 0.5mm)))");
    const drc::Report report = checked(board, std::vector<Check>{Check::HoleToHole, Check::HolesCoLocated}, &rule);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::HolesCoLocated);
    CHECK(!violation.measurement.has_value());
    CHECK(violation.marker->type == drc::MarkerType::DrilledHolesCoLocated);
    CHECK(violation.marker->xNanometres == 1000000);
    CHECK(violation.marker->items[0].str() == lowUuid);

    // Reported with no rule, at its default severity.
    auto defaults = board.checkDesignRulesAndWait(qicad::Environment{}, nullptr);
    REQUIRE_OK(defaults);
    const auto found = std::ranges::find(defaults->violations, Check::HolesCoLocated, &drc::Violation::check);
    REQUIRE(found != defaults->violations.end());
    CHECK(found->severity == qicad::Severity::Warning);

    // Without that check, they are as close as can be.
    const drc::Violation near = only(checked(board, std::vector<Check>{Check::HoleToHole}, &rule));
    CHECK(near.check == Check::HoleToHole);

    // At ignore it is off, so the holes are too close as well, and both are listed.
    qicad::Environment environment;
    drc::RuleSet ignoring = board.designRules(environment, &rule);
    ignoring.checks = {{Check::HolesCoLocated, qicad::Severity::Ignore}, {Check::HoleToHole, qicad::Severity::Error}};
    auto both = board.checkDesignRulesAndWait(std::move(ignoring), environment);
    REQUIRE_OK(both);
    CHECK(both->violations.size() == 2);
    CHECK(drc::totals(*both).errors == 1);
    CHECK(drc::totals(*both).ignored == 1);

    // Nearer than the checker's epsilon is one centre, on the grid or not, and further
    // is not.
    CHECK(checked(parsed(via(1, 1) + via(1.0004, 1, "VCC", highUuid)), Check::HolesCoLocated).violations.size() == 1);
    CHECK(checked(parsed(via(1, 1) + via(1.001, 1, "VCC", highUuid)), Check::HolesCoLocated).violations.empty());
    CHECK(checked(parsed(via(1, 1) + via(1, 1, "VCC", highUuid)), std::vector<Check>{Check::HolesCoLocated}, nullptr, nullptr, 0.0).violations.size() == 1);
    // Two microvias are not compared, so a stack of them reports neither, though another
    // kind of hole is compared with one as with any other.
    const qicad::Board stacked = parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0) + spanningVia("micro", "In1.Cu", "B.Cu", 0, 0, highUuid));
    CHECK(checked(stacked, Check::HolesCoLocated).violations.empty());
    CHECK(checked(stacked, Check::HoleToHole, "(rule \"apart\" (constraint hole_to_hole (min 0.5mm)))").violations.empty());
    CHECK(checked(parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0) + via(0, 0, "GND", highUuid)), Check::HolesCoLocated).violations.size() == 1);
    CHECK(checked(parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0) + mountingHole(0.7, 0)), Check::HoleToHole, "(rule \"apart\" (constraint hole_to_hole (min 0.5mm)))").violations.size() == 1);
    CHECK(checked(parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0) + spanningVia("micro", "In1.Cu", "B.Cu", 0.2, 0, highUuid)), Check::HoleToHole, "(rule \"apart\" (constraint hole_to_hole (min 0.5mm)))").violations.empty());
    // Blind vias do: with the layer in common that one lands on, and not without one.
    const qicad::Board blindOnBlind = parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + spanningVia("blind", "In1.Cu", "B.Cu", 0, 0, highUuid));
    CHECK(checked(blindOnBlind, Check::HolesCoLocated).violations.size() == 1);
    const qicad::Board opposite = parsedFour(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + spanningVia("blind", "In2.Cu", "B.Cu", 0, 0, highUuid));
    CHECK(checked(opposite, Check::HolesCoLocated).violations.empty());
    // A through via does share a drill with a blind one on its centre.
    const qicad::Board shared = parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0) + via(0, 0, "GND", highUuid));
    CHECK(checked(shared, Check::HolesCoLocated).violations.size() == 1);
}

// --- hole sizes ----------------------------------------------------------------------

TEST_CASE("hole rules: a hole's size") {
    const qicad::Board board = parsed(via(0, 0));
    CHECK(checked(board, Check::DrillOutOfRange).violations.empty());
    const drc::Violation small = only(checked(board, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 0.4mm)))"));
    CHECK(small.check == Check::DrillOutOfRange);
    CHECK(near(small.measurement->measured, 0.3));
    CHECK(near(small.measurement->required, 0.4));
    CHECK(!small.measurement->maximum);
    REQUIRE(small.items.size() == 1);
    CHECK(std::holds_alternative<drc::Hole>(small.items[0].part));
    CHECK(small.marker->type == drc::MarkerType::DrillOutOfRange);
    CHECK(small.marker->xNanometres == 0);
    REQUIRE(small.marker->items.size() == 1);
    CHECK(small.marker->items[0].str() == lowUuid);
    CHECK(drc::layersOf(small).empty());

    const drc::Violation big = only(checked(board, Check::DrillOutOfRange, "(rule \"b\" (constraint hole_size (max 0.2mm)))"));
    CHECK(big.measurement->maximum);
    CHECK(near(big.measurement->required, 0.2));

    // Equal passes, whatever rounding would make of it.
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 0.3mm)))").violations.empty());
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min \"0.1mm + 0.2mm\")))").violations.empty());

    // A microvia has a check of its own, and only that.
    const qicad::Board micro = parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0));
    const std::string rule = "(rule \"s\" (constraint hole_size (min 0.4mm)))";
    CHECK(checked(micro, Check::DrillOutOfRange, rule).violations.empty());
    const drc::Violation tiny = only(checked(micro, Check::MicroviaDrillOutOfRange, rule));
    CHECK(tiny.check == Check::MicroviaDrillOutOfRange);
    CHECK(tiny.marker->type == drc::MarkerType::MicroviaDrillOutOfRange);
}

TEST_CASE("hole rules: an oval hole is held by its minor and major diameters") {
    const std::string slot = "(pad \"1\" thru_hole oval (at 0 0) (size 3 2) (drill oval 2 1) (layers \"*.Cu\") (net \"GND\"))";
    const qicad::Board board = parsed(footprint(0, 0, slot));
    const drc::Violation narrow = only(checked(board, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 1.5mm)))"));
    CHECK(near(narrow.measurement->measured, 1.0));
    const drc::Violation lengthy = only(checked(board, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (max 1.5mm)))"));
    CHECK(near(lengthy.measurement->measured, 2.0));
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 1mm) (max 2mm)))").violations.empty());

    // Turned or not, and scaled with its footprint.
    const std::string upright = "(pad \"1\" thru_hole oval (at 0 0 90) (size 2 3) (drill oval 1 2) (layers \"*.Cu\") (net \"GND\"))";
    const drc::Violation turned = only(checked(parsed(footprint(0, 0, upright)), Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 1.5mm)))"));
    CHECK(near(turned.measurement->measured, 1.0));
    const std::string scaled =
        "(footprint \"L:F\" (layer \"F.Cu\") (transform (translate 0 0) (rotate 0) (scale 2 2))\n"
        "  (pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 0.5) (layers \"*.Cu\") (net \"GND\")))\n";
    const drc::Violation doubled = only(checked(parsed(scaled), Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 1.5mm)))"));
    CHECK(near(doubled.measurement->measured, 1.0));

    // A mounting hole has a size, and a hole with no copper is held by rules too.
    CHECK(checked(parsed(mountingHole(0, 0)), Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (max 0.5mm)))").violations.size() == 1);
    const std::string noCopper = "(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Mask\"))";
    const qicad::Board bare = parsed(footprint(0, 0, noCopper));
    CHECK(checked(bare, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (max 0.5mm)))").violations.size() == 1);
    CHECK(checked(bare, Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (max 0.5mm)) (condition \"A.Pad_Type == 'NPTH, mechanical'\"))").violations.size() == 1);
}

TEST_CASE("hole rules: what sets a hole's size") {
    const qicad::Board board = parsed(via(0, 0));
    const qicad::Board micro = parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0));
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.3) (layers \"*.Cu\") (net \"GND\"))";

    // What a net class gives is what a router aims for: it requires nothing.
    const qicad::Project classes = project(R"({"net_settings": {"classes": [{"name": "Default", "via_drill": 0.4, "via_diameter": 0.8, "microvia_drill": 0.2, "microvia_diameter": 0.4}]}})");
    CHECK(checked(board, Check::DrillOutOfRange, "", &classes).violations.empty());
    CHECK(checked(micro, Check::MicroviaDrillOutOfRange, "", &classes).violations.empty());

    // What the project limits is a minimum: a through hole's for a via or any pad.
    const qicad::Project limits = project(R"({"board": {"design_settings": {"rules": {"min_through_hole_diameter": 0.4, "min_microvia_drill": 0.2}}}})");
    const drc::Violation byProject = only(checked(board, Check::DrillOutOfRange, "", &limits));
    CHECK(near(byProject.measurement->required, 0.4));
    CHECK(byProject.measurement->source.kind == drc::RequirementSource::Kind::Project);
    CHECK(checked(parsed(footprint(0, 0, pad)), Check::DrillOutOfRange, "", &limits).violations.size() == 1);
    const std::string smallHole = "(pad \"\" np_thru_hole circle (at 0 0) (size 0.3 0.3) (drill 0.3) (layers \"*.Cu\"))";
    CHECK(checked(parsed(footprint(0, 0, smallHole)), Check::DrillOutOfRange, "", &limits).violations.size() == 1);
    // A microvia's by its own, and a through hole's limit is no business of its.
    const drc::Violation byItsOwn = only(checked(micro, Check::MicroviaDrillOutOfRange, "", &limits));
    CHECK(near(byItsOwn.measurement->required, 0.2));
    const qicad::Project wideOnly = project(R"({"board": {"design_settings": {"rules": {"min_through_hole_diameter": 0.4}}}})");
    CHECK(checked(micro, Check::MicroviaDrillOutOfRange, "", &wideOnly).violations.empty());

    // A rule replaces the limit whichever of its values it states.
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"r\" (constraint hole_size (min 0.1mm)))", &limits).violations.empty());
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"r\" (constraint hole_size (max 5mm)))", &limits).violations.empty());
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"r\" (constraint hole_size (opt 0.5mm)))", &limits).violations.empty());
    // A rule not selected leaves it as it was.
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"r\" (constraint hole_size (min 0.1mm)) (condition \"A.Type == 'Pad'\"))", &limits).violations.size() == 1);

    // A later rule replaces only what it states, and severity goes with the bound.
    const drc::Violation kept = only(checked(board, Check::DrillOutOfRange,
                                             "(rule \"first\" (severity warning) (constraint hole_size (min 0.4mm) (max 9mm)))\n"
                                             "(rule \"second\" (constraint hole_size (max 5mm)))"));
    CHECK(kept.measurement->source.name == "first");
    CHECK(kept.severity == qicad::Severity::Warning);
    const drc::Violation replaced = only(checked(board, Check::DrillOutOfRange,
                                                 "(rule \"first\" (severity warning) (constraint hole_size (min 0.1mm) (max 9mm)))\n"
                                                 "(rule \"second\" (constraint hole_size (max 0.2mm)))"));
    CHECK(replaced.measurement->source.name == "second");
    CHECK(replaced.severity == qicad::Severity::Error);

    // It is tested without a layer: a rule for one the board has holds of every hole, even
    // one that does not reach it, so it cannot set a limit for each layer.
    const qicad::CustomRules onBack = rulesOf("(rule \"r\" (layer \"B.Cu\") (constraint hole_size (min 0.4mm)))");
    const drc::Report restricted = checked(board, std::vector<Check>{Check::DrillOutOfRange}, &onBack);
    CHECK(restricted.violations.size() == 1);
    CHECK(restricted.warnings.empty());
    CHECK(checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0)), Check::DrillOutOfRange, "(rule \"r\" (layer \"B.Cu\") (constraint hole_size (min 0.4mm)))").violations.size() == 1);
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"r\" (layer inner) (constraint hole_size (min 0.4mm)))").violations.size() == 1);
    // A rule for what the board does not have selects nothing, so leaves the limit.
    CHECK(checked(board, Check::DrillOutOfRange, "(rule \"r\" (layer \"In9.Cu\") (constraint hole_size (min 0.1mm)))", &limits).violations.size() == 1);
    auto twoLayers = qicad::Board::parse("(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n" + nets + via(0, 0) + ")");
    REQUIRE_OK(twoLayers);
    CHECK(checked(*twoLayers, Check::DrillOutOfRange, "(rule \"r\" (layer inner) (constraint hole_size (min 0.1mm)))", &limits).violations.size() == 1);

    // A value that is not fixed is said to be skipped.
    const qicad::CustomRules notFixed = rulesOf("(rule \"r\" (constraint hole_size (min \"A.Hole_Size_X\")))");
    const drc::Report skipped = checked(board, std::vector<Check>{Check::DrillOutOfRange}, &notFixed);
    CHECK(skipped.violations.empty());
    REQUIRE(skipped.warnings.size() == 1);
    CHECK(skipped.warnings[0].message.find("not a fixed length") != std::string::npos);
}

// --- aspect ratios -------------------------------------------------------------------

TEST_CASE("hole rules: a plated hole's aspect ratio") {
    const std::string rule = "(rule \"deep\" (constraint hole_aspect_ratio (max 5)))";
    // By the board's thickness, for a hole all the way through with no stackup.
    const qicad::Board board = parsed(via(0, 0), thick);
    CHECK(checked(board, Check::HoleAspectRatio).violations.empty());
    const drc::Report report = checked(board, Check::HoleAspectRatio, rule);
    const drc::Violation violation = only(report);
    CHECK(near(violation.measurement->measured, 1.6 / 0.3));
    CHECK(near(violation.measurement->required, 5.0));
    CHECK(violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Ratio);
    CHECK(violation.marker->type == drc::MarkerType::HoleAspectRatio);
    CHECK(report.skipped.empty());

    // By the stackup, where it gives one, and not the board's thickness: for a via, from
    // the outer face of its first foil to the near face of its last, or through that too
    // for a through via.
    const qicad::Board stacked = parsed(via(0, 0) + spanningVia("blind", "F.Cu", "In1.Cu", 5, 5, highUuid), thick + stackup);
    CHECK(checked(stacked, Check::HoleAspectRatio, rule).violations.empty());
    const drc::Violation through = only(checked(parsed(via(0, 0), thick + stackup), Check::HoleAspectRatio, "(rule \"deep\" (constraint hole_aspect_ratio (max 4)))"));
    CHECK(near(through.measurement->measured, 1.305 / 0.3));
    const drc::Violation blind = only(checked(stacked, Check::HoleAspectRatio, "(rule \"deep\" (constraint hole_aspect_ratio (max 1.5)) (condition \"A.Via_Type == 'Blind'\"))"));
    CHECK(near(blind.measurement->measured, 0.235 / 0.1));

    // For a through-hole pad, all of the copper and dielectric, and no mask or silkscreen.
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.2) (layers \"*.Cu\"))";
    const drc::Violation whole = only(checked(parsed(footprint(0, 0, pad), stackup), Check::HoleAspectRatio, rule));
    CHECK(near(whole.measurement->measured, 1.305 / 0.2));
    const std::string withSilk =
        "(setup (stackup (layer \"F.SilkS\" (type \"Top Silk Screen\")) (layer \"F.Mask\" (type \"Top Solder Mask\") (thickness 0.01))\n"
        "  (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
        "  (layer \"dielectric 1\" (type \"core\") (thickness 1.5))\n"
        "  (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n";
    const drc::Violation allOfIt = only(checked(parsed(footprint(0, 0, pad), withSilk), Check::HoleAspectRatio, rule));
    CHECK(near(allOfIt.measurement->measured, 1.57 / 0.2));

    // Equal passes, by what the nanometre grid makes of it.
    CHECK(checked(parsed("(via (at 0 0) (size 0.6) (drill 0.2) (layers \"F.Cu\" \"B.Cu\"))", thick), Check::HoleAspectRatio, "(rule \"r\" (constraint hole_aspect_ratio (max 8)))").violations.empty());

    // An oval is as narrow as its minor diameter; and a hole with no plating has none.
    const std::string slot = "(pad \"1\" thru_hole oval (at 0 0) (size 3 2) (drill oval 2 1) (layers \"*.Cu\"))";
    const drc::Violation oval = only(checked(parsed(footprint(0, 0, slot), thick), Check::HoleAspectRatio, "(rule \"r\" (constraint hole_aspect_ratio (max 1)))"));
    CHECK(near(oval.measurement->measured, 1.6));
    CHECK(checked(parsed(mountingHole(0, 0), thick), Check::HoleAspectRatio, "(rule \"r\" (constraint hole_aspect_ratio (max 1)))").violations.empty());

    // It is tested without a layer, so a rule for one holds of them all.
    CHECK(checked(board, Check::HoleAspectRatio, "(rule \"deep\" (layer \"B.Cu\") (constraint hole_aspect_ratio (max 5)))").violations.size() == 1);
}

TEST_CASE("hole rules: the default stackup, when none is stored") {
    const std::string loose = "(rule \"deep\" (constraint hole_aspect_ratio (max 1)))";
    const auto depth = [&](const std::string& body, double drill) {
        return only(checked(parsedFour(body), Check::HoleAspectRatio, loose)).measurement->measured * drill;
    };
    // 1.6 mm with no thickness, and four foils of 0.035 mm, with three equal dielectrics.
    const double dielectric = (1.6 - 4 * 0.035) / 3.0;
    CHECK(near(depth(via(0, 0), 0.3), 2 * 0.035 + 3 * dielectric + 2 * 0.035));
    CHECK(near(depth(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0), 0.1), 0.035 + dielectric));
    CHECK(near(depth(spanningVia("buried", "In1.Cu", "In2.Cu", 0, 0), 0.1), 0.035 + dielectric));
    CHECK(near(depth(spanningVia("blind", "F.Cu", "In2.Cu", 0, 0), 0.1), 0.035 + dielectric + 0.035 + dielectric));
    // A pad, the whole of it.
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\"))";
    CHECK(near(depth(footprint(0, 0, pad), 0.5), 1.6));

    // The board's thickness if it has one, and enabled mask taking its share of that.
    const auto withLayers = [&](const std::string& layers, const std::string& before, const std::string& body) {
        auto board = qicad::Board::parse("(kicad_pcb (version 20260206)\n" + before + "  (layers " + layers + ")\n" + nets + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    };
    const std::string copper = "(0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal)";
    const std::string masks = " (1 \"F.Mask\" user) (3 \"B.Mask\" user)";
    const std::string through = via(0, 0);
    const auto measured = [&](const qicad::Board& board) {
        return only(checked(board, Check::HoleAspectRatio, loose)).measurement->measured * 0.3;
    };
    CHECK(near(measured(withLayers(copper, "  (general (thickness 1))\n", through)), 1.0));
    CHECK(near(measured(withLayers(copper + masks, "  (general (thickness 1))\n", through)), 0.98));
    const std::string blindOne = spanningVia("blind", "F.Cu", "In1.Cu", 0, 0, lowUuid, 0.6, 0.3);
    CHECK(near(measured(withLayers(copper + masks, "  (general (thickness 1))\n", blindOne)), 0.035 + (1.0 - 3 * 0.035 - 2 * 0.01) / 2.0));

    // From the front the dielectrics are core, then prepreg, and so on.
    const auto crossing = [&](const std::string& from, const std::string& to) {
        return checked(parsedFour(spanningVia("micro", from, to, 0, 0)), Check::MicroviaCrossesCore).violations.size();
    };
    CHECK(crossing("F.Cu", "In1.Cu") == 1);
    CHECK(crossing("In1.Cu", "In2.Cu") == 0);
    CHECK(crossing("In2.Cu", "B.Cu") == 1);
}

TEST_CASE("hole rules: an aspect ratio with a stackup that does not say") {
    const std::string rule = "(rule \"deep\" (constraint hole_aspect_ratio (max 5)))";
    const drc::SkippedCheck skipped{Check::HoleAspectRatio, drc::Unavailability::NeedsStackup};
    // A stored stackup is what there is: missing a thickness, it gives no depth.
    const std::string gap = "(setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035)) (layer \"dielectric 1\" (type \"core\")) (layer \"In1.Cu\" (type \"copper\") (thickness 0.035))\n"
                            "  (layer \"dielectric 2\" (type \"prepreg\") (thickness 1)) (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n";
    const drc::Report none = checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0), gap), Check::HoleAspectRatio, rule);
    CHECK(none.violations.empty());
    CHECK(std::ranges::find(none.skipped, skipped) != none.skipped.end());

    // With some it can tell, it runs for those and counts the rest.
    const std::string body = spanningVia("blind", "In1.Cu", "B.Cu", 0, 0, lowUuid, 0.3, 0.1) + spanningVia("blind", "F.Cu", "In1.Cu", 5, 5, highUuid);
    const drc::Report some = checked(parsed(body, gap), Check::HoleAspectRatio, rule);
    CHECK(some.violations.size() == 1);
    CHECK(some.skipped.empty());
    REQUIRE(some.warnings.size() == 1);
    CHECK(some.warnings[0].message.find("hole_aspect_ratio") != std::string::npos);

    // With no rule there is nothing to want a depth for.
    CHECK(checked(parsed(spanningVia("blind", "F.Cu", "In1.Cu", 0, 0), gap), Check::HoleAspectRatio).skipped.empty());
}

// --- lands ---------------------------------------------------------------------------

TEST_CASE("hole rules: a via's annular ring") {
    const std::string rule = "(rule \"ring\" (constraint annular_width (min 0.2mm)))";
    const qicad::Board board = parsed(via(0, 0));
    CHECK(checked(board, Check::AnnularWidth).violations.empty());
    const drc::Violation violation = only(checked(board, Check::AnnularWidth, rule));
    CHECK(near(violation.measurement->measured, 0.15));
    CHECK(near(violation.measurement->required, 0.2));
    CHECK(violation.marker->type == drc::MarkerType::AnnularWidth);
    CHECK(std::holds_alternative<drc::WholeItem>(violation.items[0].part));
    // All its lands alike: one result, for no layer in particular.
    REQUIRE(violation.locations.size() == 1);
    CHECK(!violation.locations[0].layer.has_value());

    CHECK(checked(board, Check::AnnularWidth, "(rule \"ring\" (constraint annular_width (min 0.15mm)))").violations.empty());
    const drc::Violation wide = only(checked(board, Check::AnnularWidth, "(rule \"ring\" (constraint annular_width (max 0.1mm)))"));
    CHECK(wide.measurement->maximum);

    // A via of no size is measured all the same.
    CHECK(near(only(checked(parsed("(via (at 0 0) (size 0) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))"), Check::ViaDiameter, "(rule \"d\" (constraint via_diameter (min 0.4mm)))")).measurement->measured, 0.0));

    // A drill as wide as the land leaves nothing, though it has no copper to show.
    const drc::Violation gone = only(checked(parsed("(via (at 0 0) (size 0.3) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))"), Check::AnnularWidth, rule));
    CHECK(near(gone.measurement->measured, 0.0));
}

TEST_CASE("hole rules: each record of a via's padstack is measured as it is") {
    const std::string rule = "(rule \"ring\" (constraint annular_width (min 0.1mm)))";
    const std::string padstack =
        "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    const drc::Violation violation = only(checked(parsed(padstack), Check::AnnularWidth, rule));
    CHECK(near(violation.measurement->measured, 0.05));
    REQUIRE(violation.locations.size() == 1);
    CHECK(violation.locations[0].layer == std::optional<std::string>("Inner"));
    // Which is a name for this result alone, its marker keeping no layer.
    CHECK(!violation.marker->layer.has_value());

    // `start_end_only` takes the land off the board, but not the record from its padstack.
    const std::string removed =
        "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes) (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    CHECK(drc::layersOf(only(checked(parsed(removed), Check::AnnularWidth, rule))) == (std::vector<std::string>{"Inner"}));

    // Two sizes wrong are two results, each naming its record.
    const std::string twoSizes =
        "(via (at 0 0) (size 0.4) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.35)) (layer \"B.Cu\" (size 0.8))))";
    const drc::Report two = checked(parsed(twoSizes), Check::AnnularWidth, rule);
    REQUIRE(two.violations.size() == 2);
    for (const auto& found : two.violations) {
        REQUIRE(found.locations.size() == 1);
        CHECK(found.locations[0].layer.has_value());
    }
    // A rule for a layer the board has holds a via's one record, with no result for that layer.
    const drc::Violation one = only(checked(parsed(via(0, 0)), Check::AnnularWidth, "(rule \"ring\" (layer \"In1.Cu\") (constraint annular_width (min 0.2mm)))"));
    REQUIRE(one.locations.size() == 1);
    CHECK(!one.locations[0].layer.has_value());
    // But one for a layer it does not have holds nothing.
    CHECK(checked(parsedTwo(via(0, 0)), Check::AnnularWidth, "(rule \"ring\" (layer \"In1.Cu\") (constraint annular_width (min 0.2mm)))").violations.empty());

    // Each layer of a padstack keeps its own result, the same bound or not.
    const std::string same =
        "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode custom) (layer \"In1.Cu\" (size 0.4)) (layer \"B.Cu\" (size 0.4))))";
    const drc::Report both = checked(parsed(same), Check::AnnularWidth, rule);
    REQUIRE(both.violations.size() == 2);
    CHECK(countOn(both, "In1.Cu") == 1);
    CHECK(countOn(both, "B.Cu") == 1);
    const std::string allNarrow =
        "(via (at 0 0) (size 0.4) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.4))))";
    const drc::Report three = checked(parsed(allNarrow), Check::ViaDiameter, "(rule \"d\" (constraint via_diameter (min 0.5mm)))");
    CHECK(three.violations.size() == 3);
    // Though one exclusion, its marker having no layer, covers them all.
    qicad::Environment environment;
    const qicad::Board narrowBoard = parsed(allNarrow);
    const qicad::CustomRules narrowRule = rulesOf("(rule \"d\" (constraint via_diameter (min 0.5mm)))");
    drc::RuleSet excluding = narrowBoard.designRules(environment, &narrowRule);
    excluding.checks = {{Check::ViaDiameter, qicad::Severity::Error}};
    excluding.exclusions.push_back(*drc::exclusion(*three.violations.begin()));
    auto excluded = narrowBoard.checkDesignRulesAndWait(std::move(excluding), environment);
    REQUIRE_OK(excluded);
    CHECK(drc::totals(*excluded).excluded == 3);
    // A via with no padstack has one record, so one result, by the one rule that wins as
    // for anything else: the last, not whichever would be the worst.
    CHECK(checked(parsed(via(0, 0)), Check::ViaDiameter, "(rule \"d\" (constraint via_diameter (min 0.7mm)))").violations.size() == 1);
    const std::string nearRule = "(rule \"near\" (layer \"F.Cu\") (constraint via_diameter (min 0.7mm)))\n";
    const std::string farRule = "(rule \"far\" (layer \"B.Cu\") (constraint via_diameter (min 0.8mm)))\n";
    const drc::Violation lastFar = only(checked(parsed(via(0, 0)), Check::ViaDiameter, nearRule + farRule));
    CHECK(lastFar.measurement->source.name == "far");
    CHECK(drc::layersOf(lastFar).empty());
    const drc::Violation lastNear = only(checked(parsed(via(0, 0)), Check::ViaDiameter, farRule + nearRule));
    CHECK(lastNear.measurement->source.name == "near");
    CHECK(near(lastNear.measurement->required, 0.7));
    // An inner record likewise, however many inner layers it takes.
    const std::string inners =
        "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    const std::string diameter = "(rule \"d\" (constraint via_diameter (min 0.5mm)))";
    CHECK(drc::layersOf(only(checked(parsedFour(inners), Check::ViaDiameter, diameter))) == (std::vector<std::string>{"Inner"}));
    CHECK(drc::layersOf(only(checked(parsedFour(inners), Check::ViaDiameter, "(rule \"d\" (layer \"In2.Cu\") (constraint via_diameter (min 0.5mm)))"))) == (std::vector<std::string>{"Inner"}));
    // On a board with no inner layers, that record is a ghost.
    CHECK(checked(parsedTwo(inners), Check::ViaDiameter, diameter).violations.empty());
}

TEST_CASE("hole rules: a land is measured whether or not anything connects to it") {
    const std::string narrow = "(rule \"d\" (constraint via_diameter (min 0.7mm)))";
    const std::string thin = "(rule \"ring\" (constraint annular_width (min 0.2mm)))";
    const std::string removing = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (remove_unused_layers yes) (keep_end_layers no) (net \"GND\") (uuid \"" +
                                 std::string(lowUuid) + "\"))\n";
    // Nothing connects to it, so it would have no lands at all, but the check is of
    // what its padstack gives it: all alike, so one result on no layer.
    const drc::Violation diameter = only(checked(parsed(removing), Check::ViaDiameter, narrow));
    CHECK(near(diameter.measurement->measured, 0.6));
    CHECK(drc::layersOf(diameter).empty());
    const drc::Violation ring = only(checked(parsed(removing), Check::AnnularWidth, thin));
    CHECK(near(ring.measurement->measured, 0.15));
    // A rule for one layer holds that one record, and says no more of the layer.
    const drc::Violation onFront = only(checked(parsed(removing), Check::ViaDiameter, "(rule \"d\" (layer \"F.Cu\") (constraint via_diameter (min 0.7mm)))"));
    CHECK(drc::layersOf(onFront).empty());

    // A pad's likewise.
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"*.Cu\") (remove_unused_layers yes) (keep_end_layers yes) (net \"GND\"))";
    const drc::Violation inner = only(checked(parsed(footprint(0, 0, pad)), Check::AnnularWidth, "(rule \"ring\" (layer \"In1.Cu\") (constraint annular_width (min 0.5mm)))"));
    CHECK(drc::layersOf(inner).empty());

    // Not even `start_end_only` takes a record away, nor is a pad's one record tied to
    // the layers it lists.
    const std::string onlyEnds = "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes) (net \"GND\") (uuid \"" + std::string(lowUuid) +
                                 "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    CHECK(drc::layersOf(only(checked(parsed(onlyEnds), Check::ViaDiameter, narrow))) == (std::vector<std::string>{"Inner"}));
    const std::string frontOnly = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"F.Cu\") (net \"GND\"))";
    CHECK(drc::layersOf(only(checked(parsed(footprint(0, 0, frontOnly)), Check::AnnularWidth, "(rule \"ring\" (layer \"B.Cu\") (constraint annular_width (min 0.5mm)))"))).empty());

    // Ghost layers are skipped: of a front, inner and back padstack, the front only if the
    // drill starts there, and the back only if it ends there.
    const std::string backGhost = "(via blind (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
                                  "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.8)) (layer \"B.Cu\" (size 0.4))))";
    CHECK(checked(parsed(backGhost), Check::ViaDiameter, narrow).violations.empty());
    const std::string frontGhost = "(via buried (at 0 0) (size 0.4) (drill 0.3) (layers \"In1.Cu\" \"In2.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
                                   "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.8)) (layer \"B.Cu\" (size 0.4))))";
    CHECK(checked(parsedFour(frontGhost), Check::ViaDiameter, narrow).violations.empty());
    // But that is not every layer outside its span: a `custom` padstack's are there.
    const std::string custom = "(via blind (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
                               "\") (padstack (mode custom) (layer \"In1.Cu\" (size 0.8)) (layer \"B.Cu\" (size 0.4))))";
    CHECK(drc::layersOf(only(checked(parsed(custom), Check::ViaDiameter, narrow))) == (std::vector<std::string>{"B.Cu"}));
    // One it holds no record for is not checked, though it takes the front's size.
    const std::string noRecord = "(via (at 0 0) (size 0.4) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
                                 "\") (padstack (mode custom) (layer \"In1.Cu\" (size 0.8))))";
    CHECK(drc::layersOf(only(checked(parsed(noRecord), Check::ViaDiameter, narrow))) == (std::vector<std::string>{"F.Cu"}));
}

TEST_CASE("hole rules: what sets a land's bounds") {
    const qicad::Board board = parsed(via(0, 0));
    const qicad::Project limits = project(R"({"board": {"design_settings": {"rules": {"min_via_annular_width": 0.2, "min_via_diameter": 0.7, "min_microvia_diameter": 0.4}}}})");
    const drc::Violation ring = only(checked(board, Check::AnnularWidth, "", &limits));
    CHECK(near(ring.measurement->required, 0.2));
    CHECK(ring.measurement->source.kind == drc::RequirementSource::Kind::Project);
    const drc::Violation diameter = only(checked(board, Check::ViaDiameter, "", &limits));
    CHECK(near(diameter.measurement->required, 0.7));
    CHECK(diameter.measurement->source.kind == drc::RequirementSource::Kind::Project);

    // A microvia by its own limit, and a pad's ring by the same one as a via's.
    const drc::Violation micro = only(checked(parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0)), Check::ViaDiameter, "", &limits));
    CHECK(near(micro.measurement->required, 0.4));
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.8) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(checked(parsed(footprint(0, 0, pad)), Check::AnnularWidth, "", &limits).violations.size() == 1);

    // A rule replaces either.
    CHECK(checked(board, Check::AnnularWidth, "(rule \"r\" (constraint annular_width (min 0.1mm)))", &limits).violations.empty());
    CHECK(checked(board, Check::ViaDiameter, "(rule \"r\" (constraint via_diameter (max 9mm)))", &limits).violations.empty());

    // A net class's values require nothing, of a land as of a drill.
    const qicad::Project classes = project(R"({"net_settings": {"classes": [{"name": "Default", "via_diameter": 0.8, "microvia_diameter": 0.4}]}})");
    CHECK(checked(board, Check::ViaDiameter, "", &classes).violations.empty());
    CHECK(checked(parsed(spanningVia("micro", "F.Cu", "In1.Cu", 0, 0)), Check::ViaDiameter, "", &classes).violations.empty());
}

TEST_CASE("hole rules: a backdrill or post-machining opens a hole up") {
    const std::string uuid = "(uuid \"" + std::string(lowUuid) + "\")";
    const std::string drilled = "(via (at 0 0) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers \"In1.Cu\" \"B.Cu\")) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes) (net \"GND\") " + uuid + ")\n";

    // A hole clearance goes by what is there on each layer.
    const drc::Violation widened = only(checked(parsed(drilled + track(0.55, "VCC", "In1.Cu")), Check::HoleClearance));
    CHECK(near(widened.measurement->measured, 0.2));
    CHECK(checked(parsed(drilled + track(0.55, "VCC", "F.Cu")), Check::HoleClearance).violations.empty());
    // As a physical clearance does.
    CHECK(checked(parsed(drilled + track(0.55, "GND", "In1.Cu")), Check::PhysicalHoleClearance, "(rule \"p\" (constraint physical_hole_clearance (min 0.25mm)))").violations.size() == 1);
    CHECK(checked(parsed(drilled + track(0.55, "GND", "F.Cu")), Check::PhysicalHoleClearance, "(rule \"p\" (constraint physical_hole_clearance (min 0.25mm)))").violations.empty());
    // A fill further from the primary drill than the larger one is found all the same.
    const std::string small = "(zone (net \"VCC\") (layer \"In1.Cu\") (uuid \"" + std::string(highUuid) + "\") (polygon (pts (xy 0.3 -5) (xy 5 -5) (xy 5 5) (xy 0.3 5))) (fill yes) (filled_polygon (layer \"In1.Cu\") (pts (xy 0.42 -5) (xy 5 -5) (xy 5 5) (xy 0.42 5))))\n";
    const drc::Violation againstFill = only(checked(parsed(drilled + small), Check::HoleClearance));
    CHECK(near(againstFill.measurement->measured, 0.17));

    // A land's ring is not changed by any of it.
    const std::string rings = "(rule \"ring\" (constraint annular_width (min 0.1mm)))";
    CHECK(checked(parsed(drilled), Check::AnnularWidth, rings).violations.empty());
    CHECK(near(only(checked(parsed(drilled), Check::AnnularWidth, "(rule \"ring\" (constraint annular_width (min 0.2mm)))")).measurement->measured, 0.15));

    // Its size and aspect ratio by the primary drill.
    CHECK(near(only(checked(parsed(drilled), Check::DrillOutOfRange, "(rule \"s\" (constraint hole_size (min 0.4mm)))")).measurement->measured, 0.3));
    const drc::Violation aspect = only(checked(parsed(drilled, thick), Check::HoleAspectRatio, "(rule \"r\" (constraint hole_aspect_ratio (max 5)))"));
    CHECK(near(aspect.measurement->measured, 1.6 / 0.3));

    // Hole to hole by the largest made there, whatever the layer.
    const drc::Violation apart = only(checked(parsed(drilled + via(0.6, 0, "VCC", highUuid)), Check::HoleToHole, "(rule \"apart\" (constraint hole_to_hole (min 0.25mm)))"));
    CHECK(near(apart.measurement->measured, 0.2));
    CHECK(checked(parsed(via(0, 0) + via(0.6, 0, "VCC", highUuid)), Check::HoleToHole, "(rule \"apart\" (constraint hole_to_hole (min 0.25mm)))").violations.empty());
    // A tertiary drill as a backdrill, a smaller one changing nothing.
    const std::string tertiary = "(via (at 0 0) (size 0.6) (drill 0.3) (tertiary_drill (size 0.5) (layers \"F.Cu\" \"In1.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") " + uuid + ")\n";
    CHECK(near(only(checked(parsed(tertiary + track(0.55, "VCC", "In1.Cu")), Check::HoleClearance)).measurement->measured, 0.2));
    CHECK(checked(parsed(tertiary + track(0.55, "VCC", "B.Cu")), Check::HoleClearance).violations.empty());
    CHECK(checked(parsed(tertiary), Check::AnnularWidth, rings).violations.empty());
    const std::string smaller = "(via (at 0 0) (size 0.6) (drill 0.3) (backdrill (size 0.2) (layers \"In1.Cu\" \"B.Cu\")) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") " + uuid + ")\n";
    CHECK(checked(parsed(smaller + track(0.55, "VCC", "In1.Cu")), Check::HoleClearance).violations.empty());

    // A slot widened by a round drill is both of them.
    const std::string slot = "(pad \"1\" thru_hole oval (at 0 0) (size 4 3) (drill oval 2 1) (backdrill (size 1.5) (layers \"In1.Cu\" \"B.Cu\")) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(near(only(checked(parsed(footprint(0, 0, slot) + track(0.8, "VCC", "In1.Cu")), Check::HoleClearance)).measurement->measured, 0.0));
    CHECK(near(only(checked(parsed(footprint(0, 0, slot) + track(0.8, "VCC", "F.Cu")), Check::HoleClearance)).measurement->measured, 0.2));

    // Post-machining from a face opens up the layer there, and those nearer than its depth.
    const auto machined = [](const std::string& machining) {
        return footprint(0, 0, "(pad \"1\" thru_hole circle (at 0 0) (size 1.2 1.2) (drill 0.4) " + machining + " (layers \"*.Cu\") (net \"GND\"))");
    };
    const std::string far = "(rule \"far\" (constraint hole_clearance (min 5mm)))";
    // How wide `body`'s hole is on `layer`, from how far it is from a track's edge there.
    const auto widthOf = [&](const std::string& body, const std::string& layer, const std::string& before = stackup) {
        return 2.0 * (1.9 - only(checked(parsed(body + track(2.0, "VCC", layer), before), Check::HoleClearance, far)).measurement->measured);
    };
    const auto opening = [&](const std::string& machining, const std::string& layer, const std::string& before = stackup) {
        return widthOf(machined(machining), layer, before);
    };
    const std::string front = "(front_post_machining counterbore (size 1) (depth 0.1))";
    CHECK(near(opening(front, "F.Cu"), 1.0));
    CHECK(near(opening(front, "In1.Cu"), 0.4));
    CHECK(near(opening(front, "B.Cu"), 0.4));
    const std::string back = "(back_post_machining counterbore (size 1) (depth 0.1))";
    CHECK(near(opening(back, "B.Cu"), 1.0));
    CHECK(near(opening(back, "In1.Cu"), 0.4));
    CHECK(near(opening(back, "F.Cu"), 0.4));
    // Nor is a land's ring opened up.
    CHECK(checked(parsed(machined(front), stackup), Check::AnnularWidth, "(rule \"ring\" (constraint annular_width (min 0.4mm)))").violations.empty());

    // In1.Cu is 0.2525 mm in: all of the first foil, 0.2 mm of dielectric, half its own.
    // So a depth just past that reaches it, and one of just that does not.
    const auto counterbore = [](const std::string& face, const std::string& depth) {
        return "(" + face + "_post_machining counterbore (size 1) (depth " + depth + "))";
    };
    CHECK(near(opening(counterbore("front", "0.2526"), "In1.Cu"), 1.0));
    CHECK(near(opening(counterbore("front", "0.2525"), "In1.Cu"), 0.4));
    // From the back, it is 1.0525 mm in.
    CHECK(near(opening(counterbore("back", "1.05"), "In1.Cu"), 0.4));
    CHECK(near(opening(counterbore("back", "1.06"), "In1.Cu"), 1.0));
    // And the other face's foil its whole thickness, whichever way, with half of the foil
    // passed on the way: 1.2875 mm.
    CHECK(near(opening(counterbore("back", "1.2875"), "F.Cu"), 0.4));
    CHECK(near(opening(counterbore("back", "1.2876"), "F.Cu"), 1.0));
    CHECK(near(opening(counterbore("front", "1.2875"), "B.Cu"), 0.4));
    CHECK(near(opening(counterbore("front", "1.2876"), "B.Cu"), 1.0));

    // Half of every inner foil counts, the ones passed as well as the one reached.  From
    // the front, In1.Cu is at 0.145 mm, In2.Cu at 0.665 and B.Cu at 0.815; from the back,
    // In2.Cu is at 0.17, In1.Cu at 0.68 and F.Cu at 0.815.
    const std::string uneven =
        "(setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035)) (layer \"dielectric 1\" (type \"prepreg\") (thickness 0.1))\n"
        "  (layer \"In1.Cu\" (type \"copper\") (thickness 0.02)) (layer \"dielectric 2\" (type \"core\") (thickness 0.5))\n"
        "  (layer \"In2.Cu\" (type \"copper\") (thickness 0.04)) (layer \"dielectric 3\" (type \"prepreg\") (thickness 0.1))\n"
        "  (layer \"B.Cu\" (type \"copper\") (thickness 0.05))))\n";
    const auto openingOfFour = [&](const std::string& machining, const std::string& layer) {
        return 2.0 * (1.9 - only(checked(parsedFour(machined(machining) + track(2.0, "VCC", layer), uneven), Check::HoleClearance, far)).measurement->measured);
    };
    CHECK(near(openingOfFour(counterbore("front", "0.145"), "In1.Cu"), 0.4));
    CHECK(near(openingOfFour(counterbore("front", "0.1451"), "In1.Cu"), 1.0));
    CHECK(near(openingOfFour(counterbore("front", "0.665"), "In2.Cu"), 0.4));
    CHECK(near(openingOfFour(counterbore("front", "0.6651"), "In2.Cu"), 1.0));
    CHECK(near(openingOfFour(counterbore("front", "0.815"), "B.Cu"), 0.4));
    CHECK(near(openingOfFour(counterbore("front", "0.8151"), "B.Cu"), 1.0));
    CHECK(near(openingOfFour(counterbore("back", "0.17"), "In2.Cu"), 0.4));
    CHECK(near(openingOfFour(counterbore("back", "0.1701"), "In2.Cu"), 1.0));
    CHECK(near(openingOfFour(counterbore("back", "0.68"), "In1.Cu"), 0.4));
    CHECK(near(openingOfFour(counterbore("back", "0.6801"), "In1.Cu"), 1.0));
    CHECK(near(openingOfFour(counterbore("back", "0.815"), "F.Cu"), 0.4));
    CHECK(near(openingOfFour(counterbore("back", "0.8151"), "F.Cu"), 1.0));
    // A countersink narrows by that same distance: at 90 degrees, by twice it.
    CHECK(near(openingOfFour("(front_post_machining countersink (size 2) (angle 90))", "In2.Cu"), 0.67));

    // With no stored stackup, the default one says, and there is nothing to warn of: it
    // has In1.Cu 0.8 mm in.
    const drc::Report defaulted = checked(parsed(machined(front) + track(2.0, "VCC", "F.Cu")), Check::HoleClearance, far);
    CHECK(defaulted.warnings.empty());
    CHECK(near(2.0 * (1.9 - only(defaulted).measurement->measured), 1.0));
    CHECK(near(opening(front, "In1.Cu", ""), 0.4));
    CHECK(near(opening(counterbore("front", "0.8"), "In1.Cu", ""), 0.4));
    CHECK(near(opening(counterbore("front", "0.81"), "In1.Cu", ""), 1.0));

    // A stored stackup that leaves out a thickness tells only of the layer at its face.
    const std::string gap = "(setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035)) (layer \"dielectric 1\" (type \"core\")) (layer \"In1.Cu\" (type \"copper\") (thickness 0.035))\n"
                            "  (layer \"dielectric 2\" (type \"prepreg\") (thickness 1)) (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n";
    CHECK(near(opening(front, "F.Cu", gap), 1.0));
    CHECK(near(opening(counterbore("front", "1.5"), "In1.Cu", gap), 0.4));
    CHECK(near(opening(counterbore("back", "1.5"), "B.Cu", gap), 1.0));
    const drc::Report unknown = checked(parsed(machined(front) + track(2.0, "VCC", "In1.Cu"), gap), Check::HoleClearance, far);
    REQUIRE(unknown.warnings.size() == 1);
    CHECK(unknown.warnings[0].message.find("post-machining") != std::string::npos);
    // And with no depth, not even that.
    CHECK(near(opening("(front_post_machining counterbore (size 1))", "F.Cu", gap), 0.4));

    // A counterbore with no depth reaches nothing, though its size still counts.
    const std::string noDepth = "(front_post_machining counterbore (size 1))";
    CHECK(near(opening(noDepth, "F.Cu"), 0.4));
    const std::string apartRule = "(rule \"apart\" (constraint hole_to_hole (min 0.5mm)))";
    CHECK(near(only(checked(parsed(machined(noDepth) + via(1.1, 0, "VCC", highUuid), stackup), Check::HoleToHole, apartRule)).measurement->measured, 0.45));
    CHECK(near(only(checked(parsed(machined(front) + via(1.1, 0, "VCC", highUuid)), Check::HoleToHole, apartRule)).measurement->measured, 0.45));

    // A countersink narrows by its whole cone's angle, in degrees, on a pad as
    // on a via: at 90 degrees, by twice how far down it is.
    const std::string sunk = "(front_post_machining countersink (size 1) (angle 90))";
    CHECK(near(opening(sunk, "F.Cu"), 1.0));
    CHECK(near(opening(sunk, "In1.Cu"), 0.495));
    // Which with that size says how deep it is, 0.5 mm here, not reaching the back.
    CHECK(near(opening(sunk, "B.Cu"), 0.4));
    // A depth it states stops it short, and with no angle it does not narrow.
    CHECK(near(opening("(front_post_machining countersink (size 1) (depth 0.1) (angle 90))", "In1.Cu"), 0.4));
    CHECK(near(opening("(front_post_machining countersink (size 1) (depth 0.3))", "In1.Cu"), 1.0));
    // A via's the same, and what is read is written back as it was.
    const std::string sunkVia = "(via (at 0 0) (size 1.2) (drill 0.4) (front_post_machining countersink (size 1) (angle 90)) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") " + uuid + ")\n";
    CHECK(near(widthOf(sunkVia, "In1.Cu"), 0.495));
    const auto written = parsed(sunkVia + machined("(front_post_machining countersink (size 1) (angle 82.5))")).serialize();
    REQUIRE_OK(written);
    CHECK(test::flat(*written).find("(front_post_machining countersink (size 1) (angle 90))") != std::string::npos);
    CHECK(test::flat(*written).find("(front_post_machining countersink (size 1) (angle 82.5))") != std::string::npos);
    // Written to a tenth of a degree.
    const auto rounded = parsed(sunkVia + machined("(front_post_machining countersink (size 1) (angle 82.54))")).serialize();
    REQUIRE_OK(rounded);
    CHECK(test::flat(*rounded).find("(front_post_machining countersink (size 1) (angle 82.5))") != std::string::npos);
}

TEST_CASE("hole rules: a plated pad's annular ring") {
    const auto ring = [](const std::string& pad, const std::string& rule = "(rule \"ring\" (constraint annular_width (min 0.25mm)))") {
        return checked(parsed(footprint(0, 0, pad)), Check::AnnularWidth, rule);
    };
    // At its narrowest.
    const drc::Violation rectangle = only(ring("(pad \"1\" thru_hole rect (at 0 0) (size 1 2) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))"));
    CHECK(near(rectangle.measurement->measured, 0.2));
    const std::string turned = "(pad \"1\" thru_hole rect (at 0 0 90) (size 1 2) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(near(only(ring(turned)).measurement->measured, 0.2));
    const std::string slot = "(pad \"1\" thru_hole oval (at 0 0) (size 3 2) (drill oval 2.5 1.8) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(near(only(ring(slot)).measurement->measured, 0.1));
    // The drill's offset moves the land from the hole.
    const std::string offset = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6 (offset 0.1 0)) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(near(only(ring(offset)).measurement->measured, 0.1));
    // A hole through its edge has no ring there, and nor has one off it.
    const std::string through = "(pad \"1\" thru_hole rect (at 0 0) (size 0.5 2) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(near(only(ring(through)).measurement->measured, 0.0));
    const std::string offLand = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.2 (offset 5 0)) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(near(only(ring(offLand)).measurement->measured, 0.0));
    // Each land by what is there.
    const std::string padstack =
        "(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 0.6) (layers \"*.Cu\") (net \"GND\")\n"
        "  (padstack (mode front_inner_back) (layer \"Inner\" (shape circle) (size 1 1)) (layer \"B.Cu\" (shape circle) (size 2 2))))";
    const drc::Violation inner = only(ring(padstack));
    CHECK(near(inner.measurement->measured, 0.2));
    CHECK(drc::layersOf(inner) == (std::vector<std::string>{"Inner"}));

    // Clear of that, and no ring asked of a hole with no plating or an SMD pad.
    CHECK(ring("(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))").violations.empty());
    CHECK(ring("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 0.9) (layers \"*.Cu\"))").violations.empty());
    CHECK(ring("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\"))").violations.empty());
    // A pad and a via together; each footprint's pads apart.
    const std::string pads =
        "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))\n"
        "(pad \"2\" thru_hole circle (at 5 0) (size 2 2) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))\n"
        "(pad \"3\" thru_hole circle (at 9 0) (size 1 1) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))";
    const drc::Report several = ring(pads);
    CHECK(several.violations.size() == 2);
}

TEST_CASE("hole rules: a via's diameter") {
    const std::string rule = "(rule \"d\" (constraint via_diameter (min 0.7mm)))";
    const qicad::Board board = parsed(via(0, 0));
    CHECK(checked(board, Check::ViaDiameter).violations.empty());
    const drc::Violation violation = only(checked(board, Check::ViaDiameter, rule));
    CHECK(violation.check == Check::ViaDiameter);
    CHECK(near(violation.measurement->measured, 0.6));
    CHECK(near(violation.measurement->required, 0.7));
    CHECK(violation.marker->type == drc::MarkerType::ViaDiameter);
    REQUIRE(violation.locations.size() == 1);
    CHECK(!violation.locations[0].layer.has_value());
    CHECK(checked(board, Check::ViaDiameter, "(rule \"d\" (constraint via_diameter (min 0.6mm)))").violations.empty());
    const drc::Violation wide = only(checked(board, Check::ViaDiameter, "(rule \"d\" (constraint via_diameter (max 0.5mm)))"));
    CHECK(wide.measurement->maximum);

    // Pads are not vias.
    const std::string pad = "(pad \"1\" thru_hole circle (at 0 0) (size 0.5 0.5) (drill 0.3) (layers \"*.Cu\") (net \"GND\"))";
    CHECK(checked(parsed(footprint(0, 0, pad)), Check::ViaDiameter, rule).violations.empty());

    // Each record: one narrow inner one, even if `start_end_only` has it flash no land.
    const std::string padstack =
        "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    const drc::Violation inner = only(checked(parsed(padstack), Check::ViaDiameter, rule));
    CHECK(near(inner.measurement->measured, 0.4));
    CHECK(drc::layersOf(inner) == (std::vector<std::string>{"Inner"}));
    const std::string removed =
        "(via (at 0 0) (size 0.8) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes) (net \"GND\") (uuid \"" + std::string(lowUuid) +
        "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    CHECK(near(only(checked(parsed(removed), Check::ViaDiameter, rule)).measurement->measured, 0.4));
}

// --- stacks of microvias -------------------------------------------------------------

TEST_CASE("hole rules: microvias stacked too deep") {
    const std::string rule = "(rule \"stack\" (constraint microvia_stack_depth (max 2)))";
    const std::string stack3 = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1, highUuid) + spanningVia("micro", "In1.Cu", "In2.Cu", 1, 1, highestUuid) +
                               spanningVia("micro", "In2.Cu", "B.Cu", 1, 1, lowUuid);
    const qicad::Board board = parsedFour(stack3);
    CHECK(checked(board, Check::MicroviaStackDepth).violations.empty());
    const drc::Violation violation = only(checked(board, Check::MicroviaStackDepth, rule));
    CHECK(violation.check == Check::MicroviaStackDepth);
    CHECK(near(violation.measurement->measured, 3.0));
    CHECK(near(violation.measurement->required, 2.0));
    CHECK(violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Count);
    CHECK(violation.measurement->source.name == "stack");
    // Reported on its top microvia alone, at that microvia's position.
    REQUIRE(violation.items.size() == 1);
    CHECK(violation.items[0].uuid.str() == highUuid);
    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == drc::MarkerType::MicroviaStackDepth);
    CHECK(violation.marker->xNanometres == 1000000);
    REQUIRE(violation.marker->items.size() == 1);
    CHECK(violation.marker->items[0].str() == highUuid);
    CHECK(drc::markerCompatibility(Check::MicroviaStackDepth) == drc::MarkerCompatibility::Stable);
    CHECK(checked(board, Check::MicroviaStackDepth, "(rule \"stack\" (constraint microvia_stack_depth (max 3)))").violations.empty());

    // Stacks are made of microvias whose holes overlap where one lands and the next
    // starts, on one axis or not.
    const std::string one = "(rule \"stack\" (constraint microvia_stack_depth (max 1)))";
    const std::string two = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1) + spanningVia("micro", "In1.Cu", "In2.Cu", 1, 1, highUuid);
    CHECK(checked(parsedFour(two), Check::MicroviaStackDepth, rule).violations.empty());
    CHECK(checked(parsedFour(two), Check::MicroviaStackDepth, one).violations.size() == 1);
    const std::string overlapping = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1) + spanningVia("micro", "In1.Cu", "In2.Cu", 1.05, 1, highUuid);
    CHECK(checked(parsedFour(overlapping), Check::MicroviaStackDepth, one).violations.size() == 1);
    const std::string aside = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1) + spanningVia("micro", "In1.Cu", "In2.Cu", 1.2, 1, highUuid);
    CHECK(checked(parsedFour(aside), Check::MicroviaStackDepth, one).violations.empty());
    const std::string touching = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1) + spanningVia("micro", "In1.Cu", "In2.Cu", 1.1, 1, highUuid);
    CHECK(checked(parsedFour(touching), Check::MicroviaStackDepth, one).violations.size() == 1);
    const std::string apart = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1) + spanningVia("micro", "In2.Cu", "B.Cu", 1, 1, highUuid);
    CHECK(checked(parsedFour(apart), Check::MicroviaStackDepth, one).violations.empty());
    const std::string blindToo = spanningVia("micro", "F.Cu", "In1.Cu", 1, 1) + spanningVia("blind", "In1.Cu", "In2.Cu", 1, 1, highUuid);
    CHECK(checked(parsedFour(blindToo), Check::MicroviaStackDepth, one).violations.empty());

    // A microvia alone is no stack, whatever the rule.
    CHECK(checked(parsedFour(spanningVia("micro", "F.Cu", "In1.Cu", 1, 1)), Check::MicroviaStackDepth, "(rule \"none\" (constraint microvia_stack_depth (max 0)))").violations.empty());

    // The rule is the top microvia's, at its layer.
    const drc::Violation onTop = only(checked(parsedFour(two), Check::MicroviaStackDepth, "(rule \"stack\" (layer \"F.Cu\") (severity warning) (constraint microvia_stack_depth (max 1)))"));
    CHECK(onTop.severity == qicad::Severity::Warning);
    CHECK(checked(parsedFour(two), Check::MicroviaStackDepth, "(rule \"stack\" (layer \"In1.Cu\") (constraint microvia_stack_depth (max 1)))").violations.empty());
    CHECK(checked(parsedFour(two), Check::MicroviaStackDepth, "(rule \"stack\" (constraint microvia_stack_depth (max 1)) (condition \"A.NetName == 'VCC'\"))").violations.empty());

    // Two stacks, one reported apiece.
    const std::string twoStacks = two + spanningVia("micro", "F.Cu", "In1.Cu", 5, 5, highestUuid) + spanningVia("micro", "In1.Cu", "In2.Cu", 5, 5, "00000000-0000-0000-0000-00000000000d");
    CHECK(checked(parsedFour(twoStacks), Check::MicroviaStackDepth, one).violations.size() == 2);
    // A stack that forks goes one way, not whichever is longest, nor by UUID, but by a grid
    // as wide as the widest microvia's drill, here 0.1 mm: column, row, then as on the board.
    // `deadEnd` stops at two hops, and `goesOn` has another under it, so says which was taken.
    const auto depthOf = [&](double topX, double topY, const std::vector<std::string>& under, const std::string& elsewhere = "") {
        std::string body = spanningVia("micro", "F.Cu", "In1.Cu", topX, topY);
        for (const std::string& way : under) {
            body += way;
        }
        const drc::Report report = checked(parsedFour(body + elsewhere), Check::MicroviaStackDepth, one);
        // Being the specification's way, it has nothing to warn of.
        CHECK(report.warnings.empty());
        return only(report).measurement->measured;
    };
    const auto deadEnd = [](double x, double y) { return spanningVia("micro", "In1.Cu", "In2.Cu", x, y, highestUuid); };
    const auto goesOn = [](double x, double y, double nextX, double nextY) {
        return spanningVia("micro", "In1.Cu", "In2.Cu", x, y, highUuid) + spanningVia("micro", "In2.Cu", "B.Cu", nextX, nextY, "00000000-0000-0000-0000-00000000000d");
    };
    // Within one square, as on the board.
    CHECK(near(depthOf(1.05, 1.05, {deadEnd(1.02, 1.05), goesOn(1.08, 1.05, 1.17, 1.05)}), 2.0));
    CHECK(near(depthOf(1.05, 1.05, {goesOn(1.08, 1.05, 1.17, 1.05), deadEnd(1.02, 1.05)}), 3.0));
    // An earlier column comes first, wherever it is on the board.
    CHECK(near(depthOf(1.05, 1.05, {goesOn(1.12, 1.05, 1.21, 1.05), deadEnd(0.98, 1.05)}), 2.0));
    CHECK(near(depthOf(1.05, 1.05, {deadEnd(1.12, 1.05), goesOn(0.98, 1.05, 0.89, 1.05)}), 3.0));
    // Then an earlier row.
    CHECK(near(depthOf(1.05, 1.05, {goesOn(1.05, 1.12, 1.05, 1.21), deadEnd(1.05, 0.98)}), 2.0));
    CHECK(near(depthOf(1.05, 1.05, {deadEnd(1.05, 1.12), goesOn(1.05, 0.98, 1.05, 0.89)}), 3.0));
    // A column before a row, the row being later.
    CHECK(near(depthOf(1.05, 1.05, {deadEnd(1.05, 0.98), goesOn(0.98, 1.12, 0.92, 1.18)}), 3.0));
    // The grid starts at the origin and rounds down, on either side of it.
    CHECK(near(depthOf(0.0, 0.0, {goesOn(0.01, 0.0, 0.1, 0.0), deadEnd(-0.01, 0.0)}), 2.0));
    // Its squares are as wide as the widest drill of any microvia, wherever that is: here
    // all of these are in one, so it goes as on the board.
    const std::string wide = spanningVia("micro", "F.Cu", "In1.Cu", 50, 50, "00000000-0000-0000-0000-00000000000e", 2.0, 1.0);
    CHECK(near(depthOf(1.5, 1.5, {goesOn(1.57, 1.5, 1.66, 1.5), deadEnd(1.43, 1.5)}), 2.0));
    CHECK(near(depthOf(1.5, 1.5, {goesOn(1.57, 1.5, 1.66, 1.5), deadEnd(1.43, 1.5)}, wide), 3.0));
    // Of any microvia between two different copper layers the board has, that is.
    const std::string missingLayer = spanningVia("micro", "F.Cu", "In9.Cu", 50, 50, "00000000-0000-0000-0000-00000000000e", 2.0, 1.0);
    const std::string oneLayer = spanningVia("micro", "In1.Cu", "In1.Cu", 50, 50, "00000000-0000-0000-0000-00000000000e", 2.0, 1.0);
    CHECK(near(depthOf(1.5, 1.5, {goesOn(1.57, 1.5, 1.66, 1.5), deadEnd(1.43, 1.5)}, missingLayer), 2.0));
    CHECK(near(depthOf(1.5, 1.5, {goesOn(1.57, 1.5, 1.66, 1.5), deadEnd(1.43, 1.5)}, oneLayer), 2.0));
    // Down from the uppermost hop, whichever way round each names its layers.
    const drc::Violation upsideDown = only(checked(parsedFour(spanningVia("micro", "In1.Cu", "In2.Cu", 1, 1, highUuid) + spanningVia("micro", "In1.Cu", "F.Cu", 1, 1, lowUuid)), Check::MicroviaStackDepth, one));
    CHECK(near(upsideDown.measurement->measured, 2.0));
    CHECK(upsideDown.items[0].uuid.str() == lowUuid);
}

TEST_CASE("hole rules: stacked microvias are to be filled") {
    const auto hop = [](const std::string& from, const std::string& to, const std::string& uuid, const std::string& filling) {
        return "(via micro (at 1 1) (size 0.3) (drill 0.1) (layers \"" + from + "\" \"" + to + "\") (uuid \"" + uuid + "\") " + filling + ")\n";
    };
    const auto top = [&](const std::string& filling) {
        return hop("F.Cu", "In1.Cu", lowUuid, filling);
    };
    const auto next = [&](const std::string& filling) {
        return hop("In1.Cu", "In2.Cu", highUuid, filling);
    };
    // Each member apart, with no measure to give.
    const drc::Report both = checked(parsedFour(top("") + next("")), Check::MicroviaStackNotFilled);
    CHECK(both.violations.size() == 2);
    const drc::Violation one = only(checked(parsedFour(top("(filling yes)") + next("")), Check::MicroviaStackNotFilled));
    CHECK(one.check == Check::MicroviaStackNotFilled);
    CHECK(one.items[0].uuid.str() == highUuid);
    CHECK(!one.measurement.has_value());
    CHECK(one.marker->type == drc::MarkerType::MicroviaStackNotFilled);
    CHECK(one.marker->xNanometres == 1000000);
    CHECK(checked(parsedFour(top("(filling yes)") + next("(filling yes)")), Check::MicroviaStackNotFilled).violations.empty());

    // A microvia alone need not be.
    CHECK(checked(parsedFour(top("")), Check::MicroviaStackNotFilled).violations.empty());

    // A via with no flag of its own takes the board's, and its own wins.
    const auto withDefault = [&](const std::string& version, const std::string& body) {
        auto parsedBoard = qicad::Board::parse("(kicad_pcb (version " + version + ")\n  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal))\n"
                                               "  (setup (filling yes))\n" + nets + body + ")");
        if (!parsedBoard) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsedBoard.error().message);
            return qicad::Board{};
        }
        return std::move(*parsedBoard);
    };
    CHECK(checked(withDefault("20260206", top("") + next("")), Check::MicroviaStackNotFilled).violations.empty());
    CHECK(checked(withDefault("20260206", top("") + next("(filling no)")), Check::MicroviaStackNotFilled).violations.size() == 1);
    // Before boards had defaults, its absence means no.
    CHECK(checked(withDefault("20241229", top("") + next("")), Check::MicroviaStackNotFilled).violations.size() == 2);

    // At its default severity, and with no rule to ask for it.
    auto report = parsedFour(top("") + next("")).checkDesignRulesAndWait(qicad::Environment{}, nullptr);
    REQUIRE_OK(report);
    const auto found = std::ranges::find(report->violations, Check::MicroviaStackNotFilled, &drc::Violation::check);
    REQUIRE(found != report->violations.end());
    CHECK(found->severity == qicad::Severity::Warning);
}

TEST_CASE("hole rules: a microvia crossing a core") {
    const std::string body = spanningVia("micro", "In1.Cu", "B.Cu", 1, 1, highUuid) + spanningVia("micro", "F.Cu", "In1.Cu", 5, 5, lowUuid);
    const drc::Violation violation = only(checked(parsed(body, stackup), Check::MicroviaCrossesCore));
    CHECK(violation.check == Check::MicroviaCrossesCore);
    CHECK(violation.items[0].uuid.str() == highUuid);
    CHECK(violation.marker->xNanometres == 1000000);
    CHECK(!violation.measurement.has_value());

    // Only a microvia, and only a dielectric classed as one.
    CHECK(checked(parsed(spanningVia("blind", "In1.Cu", "B.Cu", 1, 1), stackup), Check::MicroviaCrossesCore).violations.empty());
    const std::string prepregs =
        "(setup (stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
        "  (layer \"dielectric 1\" (type \"prepreg\") (thickness 0.1))\n"
        "  (layer \"In1.Cu\" (type \"copper\") (thickness 0.035))\n"
        "  (layer \"dielectric 2\" (type \"prepreg\") (thickness 1.0))\n"
        "  (layer \"B.Cu\" (type \"copper\") (thickness 0.035))))\n";
    CHECK(checked(parsed(body, prepregs), Check::MicroviaCrossesCore).violations.empty());

    // With none stored, the default's are the ones, core first from the front.
    const drc::Report byDefault = checked(parsed(body), Check::MicroviaCrossesCore);
    CHECK(only(byDefault).items[0].uuid.str() == lowUuid);
    CHECK(byDefault.skipped.empty());
}

TEST_CASE("hole rules: a generated microvia stack has to tile its span") {
    const char* const hopA = "00000000-0000-0000-0000-000000000011";
    const char* const hopB = "00000000-0000-0000-0000-000000000012";
    const char* const hopC = "00000000-0000-0000-0000-000000000013";
    const auto record = [](const std::string& start, const std::string& end, const std::string& members, const std::string& type = "via_stack") {
        return "(generated (uuid \"" + std::string(lowUuid) + "\") (type " + type + ") (name \"S\") (layer \"F.Cu\") (origin (xy 1 2)) (start_layer \"" + start + "\") (end_layer \"" + end +
               "\") (style \"stacked\") (filled yes) (capped no) (members " + members + "))\n";
    };
    const auto quoted = [](std::initializer_list<const char*> uuids) {
        std::string out;
        for (const char* uuid : uuids) {
            out += "\"" + std::string(uuid) + "\" ";
        }
        return out;
    };
    const std::string hops = spanningVia("micro", "F.Cu", "In1.Cu", 1, 2, hopA) + spanningVia("micro", "In1.Cu", "In2.Cu", 1, 2, hopB) + spanningVia("micro", "In2.Cu", "B.Cu", 1, 2, hopC);
    const auto malformed = [&](const std::string& body) {
        return checked(parsedFour(body), Check::MalformedMicroviaStackSpan);
    };
    CHECK(malformed(hops + record("F.Cu", "B.Cu", quoted({hopA, hopB, hopC}))).violations.empty());
    CHECK(malformed(hops + record("F.Cu", "In2.Cu", quoted({hopA, hopB}))).violations.empty());
    // Declared bottom first, the same.
    CHECK(malformed(hops + record("B.Cu", "F.Cu", quoted({hopC, hopB, hopA}))).violations.empty());

    // A gap: said of the record, at its origin.
    const drc::Report gap = malformed(hops + record("F.Cu", "B.Cu", quoted({hopA, hopC})));
    const drc::Violation violation = only(gap);
    CHECK(violation.check == Check::MalformedMicroviaStackSpan);
    CHECK(violation.marker->type == drc::MarkerType::MalformedMicroviaStackSpan);
    CHECK(violation.marker->xNanometres == 1000000);
    CHECK(violation.marker->yNanometres == 2000000);
    REQUIRE(violation.marker->items.size() == 1);
    CHECK(violation.marker->items[0].str() == lowUuid);

    // A hop beyond its span, one twice, or one not between adjacent layers.
    CHECK(malformed(hops + record("In1.Cu", "B.Cu", quoted({hopA, hopB, hopC}))).violations.size() == 1);
    const std::string twice = hops + spanningVia("micro", "In1.Cu", "In2.Cu", 1, 2, "00000000-0000-0000-0000-000000000014");
    CHECK(malformed(twice + record("F.Cu", "B.Cu", quoted({hopA, hopB, "00000000-0000-0000-0000-000000000014", hopC}))).violations.size() == 1);
    const std::string long_hop = spanningVia("micro", "F.Cu", "In2.Cu", 1, 2, hopA) + spanningVia("micro", "In2.Cu", "B.Cu", 1, 2, hopC);
    CHECK(malformed(long_hop + record("F.Cu", "B.Cu", quoted({hopA, hopC}))).violations.size() == 1);
    // A layer that is not there, or a span of nothing.
    CHECK(malformed(hops + record("F.Cu", "In9.Cu", quoted({hopA, hopB, hopC}))).violations.size() == 1);
    CHECK(malformed(hops + record("F.Cu", "F.Cu", quoted({hopA}))).violations.size() == 1);
    // With no microvia in it, nothing is said, even of a layer that is not there.
    CHECK(malformed(record("F.Cu", "B.Cu", "")).violations.empty());
    CHECK(malformed(record("F.Cu", "In9.Cu", "")).violations.empty());
    const std::string throughOnly = spanningVia("", "F.Cu", "B.Cu", 3, 3, hopA);
    CHECK(malformed(throughOnly + record("F.Cu", "B.Cu", quoted({hopA}))).violations.empty());
    // Other generators are not stacks, and vias nothing owns are not looked at.
    CHECK(malformed(hops + record("F.Cu", "B.Cu", "", "tuning_pattern")).violations.empty());
    CHECK(malformed(hops).violations.empty());

    // A person is told what it is.
    const qicad::Board board = parsedFour(hops + record("F.Cu", "B.Cu", quoted({hopA, hopC})));
    const drc::Violation named = only(checked(board, Check::MalformedMicroviaStackSpan));
    CHECK(drc::itemName(named.items[0], board) == "via stack");
}

TEST_CASE("hole rules: a through-hole pad with no hole") {
    const auto padded = [](const std::string& pad) {
        return parsed(footprint(10, 10, pad));
    };
    const drc::Violation violation = only(checked(padded("(pad \"1\" thru_hole circle (at 1 0) (size 1 1) (layers \"*.Cu\") (uuid \"" + std::string(lowUuid) + "\"))"), Check::ThroughHolePadWithoutHole));
    CHECK(violation.check == Check::ThroughHolePadWithoutHole);
    CHECK(violation.marker->type == drc::MarkerType::ThroughHolePadWithNoHole);
    CHECK(violation.marker->xNanometres == 11000000);
    CHECK(violation.marker->yNanometres == 10000000);
    REQUIRE(violation.marker->items.size() == 1);
    CHECK(violation.marker->items[0].str() == lowUuid);
    CHECK(!violation.measurement.has_value());

    // Plated or not.
    CHECK(checked(padded("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (layers \"*.Cu\"))"), Check::ThroughHolePadWithoutHole).violations.size() == 1);
    // An oblong one needs both its sizes.
    CHECK(checked(padded("(pad \"1\" thru_hole oval (at 0 0) (size 2 1) (drill oval 1 0) (layers \"*.Cu\"))"), Check::ThroughHolePadWithoutHole).violations.size() == 1);
    // A drill of no size is none.
    CHECK(checked(padded("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0) (layers \"*.Cu\"))"), Check::ThroughHolePadWithoutHole).violations.size() == 1);
    // With one, and other kinds of pad, there is nothing to say.
    CHECK(checked(padded("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\"))"), Check::ThroughHolePadWithoutHole).violations.empty());
    CHECK(checked(padded("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\"))"), Check::ThroughHolePadWithoutHole).violations.empty());
    CHECK(checked(parsed(via(0, 0)), Check::ThroughHolePadWithoutHole).violations.empty());
}

// --- how pads are made ---------------------------------------------------------------

namespace {

    /// What a footprint holding `pads` is found wrong with, in order.
    std::vector<drc::PadCondition> padConditions(const std::string& pads) {
        const drc::Report report = checked(parsed(footprint(0, 0, pads)), std::vector<Check>{Check::Padstack, Check::PadstackInvalid});
        std::vector<drc::PadCondition> out;
        for (const auto& violation : report.violations) {
            out.push_back(std::get<drc::PadProblem>(violation.detail).condition);
        }
        return out;
    }

    using Conditions = std::vector<drc::PadCondition>;

}  // namespace

TEST_CASE("pad rules: pads made as they should be") {
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\" \"*.Mask\"))").empty());
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\" \"F.Paste\"))").empty());
    CHECK(padConditions("(pad \"1\" smd roundrect (at 0 0) (size 1 2) (roundrect_rratio 0.5) (chamfer_ratio 0.5) (layers \"B.Cu\" \"B.Mask\" \"B.Paste\"))").empty());
    CHECK(padConditions("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\" \"*.Mask\"))").empty());
    CHECK(padConditions("(pad \"1\" connect rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\"))").empty());
    CHECK(padConditions("(pad \"1\" smd trapezoid (at 0 0) (size 1 2) (rect_delta 2 1) (layers \"F.Cu\"))").empty());
    CHECK(padConditions("(pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\") (primitives (gr_circle (center 0.5 0) (end 1 0) (width 0.1) (fill yes))))").empty());
}

TEST_CASE("pad rules: what cannot be built") {
    using C = drc::PadCondition;
    // A land of no size, either way, on the pad or a layer of its padstack.
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 0 1) (layers \"F.Cu\"))") == Conditions{C::NonPositiveLand});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 0) (layers \"F.Cu\"))") == Conditions{C::NonPositiveLand});
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 0.5) (layers \"*.Cu\") (padstack (mode custom) (layer \"In1.Cu\" (shape rect) (size 0 2))))") ==
          Conditions{C::NonPositiveLand});
    // A drill of no more than 4 nm, either way, and just past that is fine.
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.000004) (layers \"*.Cu\"))") == Conditions{C::DrillTooSmall});
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.000005) (layers \"*.Cu\"))").empty());
    CHECK(padConditions("(pad \"1\" thru_hole oval (at 0 0) (size 2 2) (drill oval 1 0.000004) (layers \"*.Cu\"))") == Conditions{C::DrillTooSmall});
    // Nor is one of no width: it is a pad with no hole, which another check reports.  One
    // with width but no height is both.
    CHECK(padConditions("(pad \"1\" thru_hole oval (at 0 0) (size 2 2) (drill oval 1 0) (layers \"*.Cu\"))") == Conditions{C::DrillTooSmall});
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0) (layers \"*.Cu\"))").empty());
    CHECK(padConditions("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 0) (layers \"*.Cu\"))").empty());
    // A drill on a surface pad.
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (drill 0.3) (layers \"F.Cu\"))") == Conditions{C::DrillOnSurfacePad});
    CHECK(padConditions("(pad \"1\" connect rect (at 0 0) (size 1 1) (drill 0.3) (layers \"F.Cu\"))") == Conditions{C::DrillOnSurfacePad});
    // Corners.
    CHECK(padConditions("(pad \"1\" smd roundrect (at 0 0) (size 1 1) (roundrect_rratio -0.1) (layers \"F.Cu\"))") == Conditions{C::NegativeRatio});
    CHECK(padConditions("(pad \"1\" smd roundrect (at 0 0) (size 1 1) (chamfer_ratio -0.1) (layers \"F.Cu\"))") == Conditions{C::NegativeRatio});
    CHECK(padConditions("(pad \"1\" smd roundrect (at 0 0) (size 1 1) (chamfer_ratio 0.51) (layers \"F.Cu\"))") == Conditions{C::ExcessiveChamfer});
    // A trapezoid's delta: each component against the side it narrows.
    CHECK(padConditions("(pad \"1\" smd trapezoid (at 0 0) (size 1 2) (rect_delta 2.1 0) (layers \"F.Cu\"))") == Conditions{C::TrapezoidDeltaTooLarge});
    CHECK(padConditions("(pad \"1\" smd trapezoid (at 0 0) (size 1 2) (rect_delta 0 1.1) (layers \"F.Cu\"))") == Conditions{C::TrapezoidDeltaTooLarge});
    // Custom primitives that do not join up with the anchor.
    CHECK(padConditions("(pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\") (primitives (gr_circle (center 5 0) (end 6 0) (width 0.1) (fill yes))))") ==
          Conditions{C::CustomPadNotOnePolygon});
}

TEST_CASE("pad rules: what is questionable") {
    using C = drc::PadCondition;
    // A plated hole and its copper.
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"In1.Cu\"))") == Conditions{C::NoOuterCopper});
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"F.Cu\"))").empty());
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 0.5 0.5) (drill 0.5) (layers \"*.Cu\"))") == Conditions{C::DrillLeavesNoCopper});
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 0.5 0.5) (drill 0.7) (layers \"*.Cu\"))") == Conditions{C::DrillLeavesNoCopper});
    // Copper left is all that is asked of it, the drill being contained by it or not.
    CHECK(padConditions("(pad \"1\" thru_hole rect (at 0 0) (size 0.5 2) (drill 0.7) (layers \"*.Cu\"))").empty());
    CHECK(padConditions("(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.2 (offset 5 0)) (layers \"*.Cu\"))").empty());
    CHECK(padConditions("(pad \"1\" thru_hole rect (at 0 0) (size 0.5 2) (drill 0.5) (layers \"*.Cu\"))").empty());
    // A non-plated drill's centre, against its copper land alone: with none, nothing is
    // measured, not its mask nor any shape it has unlayered.
    CHECK(padConditions("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 0.5 (offset 5 0)) (layers \"*.Cu\"))") == Conditions{C::NonPlatedDrillOffLand});
    CHECK(padConditions("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 0.5 (offset 0.1 0)) (layers \"*.Cu\"))").empty());
    const auto masked = [](const std::string& pad) {
        return checked(parsedTwo(footprint(0, 0, pad)), std::vector<Check>{Check::Padstack}).violations.size();
    };
    CHECK(masked("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 0.5 (offset 5 0)) (layers \"*.Mask\"))") == 0);
    CHECK(masked("(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 0.5 (offset 5 0)) (layers \"*.Cu\" \"*.Mask\"))") == 1);

    // Margins.
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (clearance -0.1) (layers \"F.Cu\"))") == Conditions{C::NegativeClearance});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_mask_margin -1.1) (layers \"F.Cu\"))") == Conditions{C::MaskMarginTooNegative});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_mask_margin -1) (layers \"F.Cu\"))").empty());
    CHECK(padConditions("(pad \"1\" smd custom (at 0 0) (size 1 1) (solder_mask_margin -0.5) (layers \"F.Cu\") (primitives (gr_line (start 0 0) (end 0.4 0) (width 0.1))))") ==
          Conditions{C::MaskMarginTooNegative});
    // Paste: each dimension, its margin and its ratio's part of it added once, not doubled.
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin -0.5) (layers \"F.Cu\" \"F.Paste\"))").empty());
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin -1) (layers \"F.Cu\" \"F.Paste\"))") == Conditions{C::NoPasteLeft});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin_ratio -0.5) (layers \"F.Cu\" \"F.Paste\"))").empty());
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin_ratio -1) (layers \"F.Cu\" \"F.Paste\"))") == Conditions{C::NoPasteLeft});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin -0.6) (solder_paste_margin_ratio -0.4) (layers \"F.Cu\" \"F.Paste\"))") == Conditions{C::NoPasteLeft});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin -0.5) (solder_paste_margin_ratio -0.4) (layers \"F.Cu\" \"F.Paste\"))").empty());
    // Whether or not there is any paste layer.
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 2) (solder_paste_margin -5) (layers \"F.Cu\"))") == Conditions{C::NoPasteLeft});
    // A custom pad by all that bounds it, not only its anchor.
    const std::string primitive = "(primitives (gr_circle (center 0 0) (end 1 0) (width 0.1) (fill yes)))";
    CHECK(padConditions("(pad \"1\" smd custom (at 0 0) (size 0.2 0.2) (solder_paste_margin -0.5) (layers \"F.Cu\") " + primitive + ")").empty());
    CHECK(padConditions("(pad \"1\" smd custom (at 0 0) (size 0.2 0.2) (solder_paste_margin -5) (layers \"F.Cu\") " + primitive + ")") == Conditions{C::NoPasteLeft});
    // The pad's own margins are the only ones that count.
    const std::string plain = "(pad \"1\" smd rect (at 0 0) (size 1 2) (layers \"F.Cu\"))";
    CHECK(checked(parsed(footprint(0, 0, plain, "(solder_mask_margin -5) (solder_paste_margin -5)")), std::vector<Check>{Check::Padstack}).violations.empty());
    const qicad::Project margins = project(R"({"board": {"design_settings": {"rules": {"solder_mask_clearance": -5, "solder_paste_clearance": -5}}}})");
    CHECK(checked(parsed(footprint(0, 0, plain)), Check::Padstack, "", &margins).violations.empty());
    CHECK(padConditions("(pad \"1\" smd roundrect (at 0 0) (size 1 2) (roundrect_rratio 0.51) (layers \"F.Cu\"))") == Conditions{C::ExcessiveRadius});

    // The layers of a surface pad or connector.
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"B.Cu\"))") == Conditions{C::SmdOnBothSides});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F&B.Cu\"))") == Conditions{C::SmdOnBothSides});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"B.Mask\"))") == Conditions{C::SmdWithWrongSideLayers});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"B.Cu\" \"F.Paste\"))") == Conditions{C::SmdWithWrongSideLayers});
    CHECK(padConditions("(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"In1.Cu\"))") == Conditions{C::SmdOnlyOnInnerLayers});
    CHECK(padConditions("(pad \"1\" connect rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Paste\"))") == Conditions{C::ConnectorWithPaste});
}

TEST_CASE("pad rules: what each property fits") {
    using C = drc::PadCondition;
    const auto pad = [](const std::string& kind, const std::string& property) {
        const std::string drilled = kind == "smd" || kind == "connect" ? "" : "(drill 0.5) ";
        const std::string layers = kind == "smd" || kind == "connect" ? "(layers \"F.Cu\")" : "(layers \"*.Cu\")";
        return padConditions("(pad \"1\" " + kind + " circle (at 0 0) (size 1 1) " + drilled + "(property " + property + ") " + layers + ")");
    };
    const Conditions doesNot{C::PropertyDoesNotFit};
    for (const char* property : {"pad_prop_fiducial_glob", "pad_prop_fiducial_loc", "pad_prop_testpoint", "pad_prop_heatsink"}) {
        CHECK(pad("np_thru_hole", property) == doesNot);
        CHECK(pad("thru_hole", property).empty());
        CHECK(pad("smd", property).empty());
    }
    for (const char* property : {"pad_prop_castellated", "pad_prop_mechanical"}) {
        CHECK(pad("thru_hole", property).empty());
        CHECK(pad("smd", property) == doesNot);
        CHECK(pad("np_thru_hole", property) == doesNot);
    }
    CHECK(pad("smd", "pad_prop_bga").empty());
    CHECK(pad("thru_hole", "pad_prop_bga") == doesNot);
    CHECK(pad("connect", "pad_prop_bga") == doesNot);
    CHECK(pad("thru_hole", "pad_prop_pressfit").empty());
    CHECK(pad("smd", "pad_prop_pressfit") == doesNot);
    CHECK(padConditions("(pad \"1\" thru_hole oval (at 0 0) (size 3 2) (drill oval 2 1) (property pad_prop_pressfit) (layers \"*.Cu\"))") == doesNot);
}

TEST_CASE("pad rules: as reports show them") {
    using C = drc::PadCondition;
    // Several conditions of one pad are not collapsed into one.
    const std::string bad = "(pad \"1\" smd rect (at 1 0) (size 1 1) (clearance -0.1) (layers \"F.Cu\" \"B.Cu\") (uuid \"" + std::string(lowUuid) + "\"))";
    const qicad::Board board = parsed(footprint(10, 10, bad));
    const drc::Report report = checked(board, std::vector<Check>{Check::Padstack});
    CHECK(report.violations.size() == 2);
    const drc::Violation& first = *report.violations.begin();
    CHECK(first.check == Check::Padstack);
    CHECK(first.marker->type == drc::MarkerType::Padstack);
    CHECK(first.marker->xNanometres == 11000000);
    CHECK(first.marker->yNanometres == 10000000);
    REQUIRE(first.marker->items.size() == 1);
    CHECK(first.marker->items[0].str() == lowUuid);
    CHECK(!first.measurement.has_value());
    CHECK(std::get<drc::PadProblem>(first.detail).condition == C::NegativeClearance);
    CHECK(drc::describe(first, board) == "Questionable pad: pad 1 of U7 (no net): negative local clearance");

    // One exclusion covers them, having one marker.
    qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::Padstack, qicad::Severity::Error}};
    set.exclusions.push_back(*drc::exclusion(first));
    auto excluded = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(excluded);
    CHECK(drc::totals(*excluded).excluded == 2);

    // In JSON.
    const qicad::Json json = drc::encode(report, board);
    CHECK(json["violations"][0]["condition"] == "negative local clearance");

    // At their default severities, with no rule to ask for them.
    const qicad::Board both = parsed(footprint(0, 0, "(pad \"1\" smd rect (at 0 0) (size 0 1) (clearance -0.1) (layers \"F.Cu\"))"));
    auto defaults = both.checkDesignRulesAndWait(qicad::Environment{}, nullptr);
    REQUIRE_OK(defaults);
    const auto severityOf = [&](Check check) {
        return std::ranges::find(defaults->violations, check, &drc::Violation::check)->severity;
    };
    CHECK(severityOf(Check::Padstack) == qicad::Severity::Warning);
    CHECK(severityOf(Check::PadstackInvalid) == qicad::Severity::Error);

    // Asked for one check, only that one's are found.
    CHECK(checked(both, std::vector<Check>{Check::PadstackInvalid}).violations.size() == 1);
    CHECK(checked(both, std::vector<Check>{Check::Clearance}).violations.empty());

    // Names for groups.
    drc::ViolationGroup group{Check::Padstack, {}, {first}};
    CHECK(drc::groupTitle(group) == "Questionable pad");
    group.check = Check::PadstackInvalid;
    group.violations.push_back(first);
    CHECK(drc::groupTitle(group) == "Invalid pads");
}

// --- reports -------------------------------------------------------------------------

TEST_CASE("hole rules: as reports show them") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0.35, "VCC") + footprint(5, 5, "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.6) (layers \"*.Cu\") (net \"GND\"))"));
    const qicad::CustomRules rules = rulesOf(
        "(rule \"s\" (constraint hole_size (min 0.7mm)))\n"
        "(rule \"r\" (constraint annular_width (min 0.5mm)))\n"
        "(rule \"d\" (constraint via_diameter (min 0.7mm)))");
    const drc::Report report = checked(board, std::vector<Check>{Check::HoleClearance, Check::DrillOutOfRange, Check::AnnularWidth, Check::ViaDiameter}, &rules);
    const auto of = [&](Check check) {
        return std::ranges::find(report.violations, check, &drc::Violation::check);
    };
    REQUIRE(of(Check::HoleClearance) != report.violations.end());
    CHECK(drc::describe(*of(Check::HoleClearance), board) == "Hole clearance violation: via hole (net GND) and track (net VCC) on In1.Cu: 0.1mm, at least 0.25mm required by the default");
    CHECK(drc::itemName(of(Check::HoleClearance)->items[0], board) == "via hole");
    CHECK(drc::describe(*of(Check::ViaDiameter), board) == "Via diameter out of range: via (net GND): 0.6mm, at least 0.7mm required by rule \"d\"");

    // A pad's hole, by the pad.
    const auto holeOfPad = std::ranges::find_if(report.violations, [](const drc::Violation violation) { return violation.check == Check::DrillOutOfRange && violation.items[0].reference.child; });
    REQUIRE(holeOfPad != report.violations.end());
    CHECK(drc::itemName(holeOfPad->items[0], board) == "hole of pad 1 of U7");

    // In JSON.
    const qicad::Json json = drc::encode(report, board);
    bool sawHole = false;
    for (const auto& entry : json["violations"]) {
        if (entry["check"] == "hole_clearance") {
            CHECK(entry["items"][0]["hole"] == true);
            CHECK(!entry["items"][1].contains("hole"));
            sawHole = true;
        }
    }
    CHECK(sawHole);

    // What groups them.
    drc::ViolationGroup group{Check::HoleToHole, {}, {*of(Check::HoleClearance)}};
    CHECK(drc::groupTitle(group) == "Holes too close");
    group.check = Check::HoleClearance;
    CHECK(drc::groupTitle(group) == "Hole clearance violation");
    group.violations.push_back(*of(Check::HoleClearance));
    CHECK(drc::groupTitle(group) == "Hole clearance violations");
    group.check = Check::MicroviaStackDepth;
    CHECK(drc::groupTitle(group) == "Microvia stacks too deep");
    group.check = Check::MicroviaStackNotFilled;
    CHECK(drc::groupTitle(group) == "Stacked microvias not filled");
    group.check = Check::ThroughHolePadWithoutHole;
    CHECK(drc::groupTitle(group) == "Through-hole pads without a hole");

    // Figures without a length are shown without a unit.
    const drc::MeasurementText ratio = drc::measurementText(drc::Measurement{16.0 / 3.0, 5.0, true, drc::Unit::Ratio, {}});
    CHECK(ratio.measured == "5.33");
    CHECK(ratio.required == "5");
    const drc::MeasurementText count = drc::measurementText(drc::Measurement{3.0, 2.0, true, drc::Unit::Count, {}});
    CHECK(count.measured == "3");
    CHECK(count.required == "2");
}

TEST_CASE("hole rules: a marker excludes what it marks") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0.35, "VCC"));
    const drc::Report first = checked(board, Check::HoleClearance);
    const auto exclusion = drc::exclusion(only(first), "reviewed");
    REQUIRE(exclusion.has_value());

    qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::HoleClearance, qicad::Severity::Error}};
    set.exclusions.push_back(*exclusion);
    auto again = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(again);
    const drc::Violation violation = only(*again);
    REQUIRE(violation.exclusion.has_value());
    CHECK(violation.exclusion->comment == std::optional<std::string>("reviewed"));
    CHECK(drc::totals(*again).excluded == 1);
    CHECK(drc::totals(*again).errors == 0);
}

TEST_CASE("hole rules: progress counts up to what there was to do") {
    const qicad::Board board = parsed(bareVia(0, 0) + track(0.35, "VCC") + via(3, 3, "VCC", highestUuid));
    const qicad::CustomRules rules = rulesOf(
        "(rule \"a\" (constraint hole_to_hole (min 5mm)))\n"
        "(rule \"b\" (constraint annular_width (min 0.1mm)))");
    qicad::Environment environment;
    std::size_t last = 0;
    std::size_t total = 0;
    bool steady = true;
    auto report = board.checkDesignRulesAndWait(environment, &rules, [&](const drc::Progress& progress) {
        steady = steady && progress.checked >= last && (total == 0 || progress.total == total);
        last = progress.checked;
        total = progress.total;
    });
    REQUIRE_OK(report);
    CHECK(steady);
    CHECK(total > 0);
    CHECK(last == total);
}

TEST_CASE("hole rules: asked for nothing, nothing is done") {
    const qicad::Board board = parsed(via(0, 0) + track(0.35, "VCC"));
    const drc::Report report = checked(board, std::vector<Check>{});
    CHECK(report.violations.empty());
    CHECK(report.skipped.empty());
    // And on a board with no copper layers to go through.
    auto none = qicad::Board::parse("(kicad_pcb (version 20260206) (layers (37 \"F.SilkS\" user)))");
    REQUIRE_OK(none);
    CHECK(checked(*none, std::vector<Check>{Check::HoleClearance, Check::HoleToHole}).violations.empty());
}

TEST_CASE("hole rules: what another finding already says is not said again") {
    // Two pads, each hole against the other's land: 0.05 mm from the first's hole to the second's
    // land, 0.2 mm from the second's hole to the first's.  One finding, the closer.
    const std::string uneven =
        "(pad \"1\" thru_hole circle (at 0 0) (size 0.8 0.8) (drill 0.4) (layers \"F.Cu\"))\n"
        "(pad \"2\" thru_hole circle (at 0.75 0) (size 1 1) (drill 0.3) (layers \"F.Cu\"))";
    const drc::Report pads = checked(parsed(footprint(0, 0, uneven)), Check::HoleClearance);
    REQUIRE(pads.violations.size() == 1);
    CHECK(near(pads.violations.begin()->measurement->measured, 0.05));

    // A track of another net across a via's hole is a short; its hole clearance is not said too,
    // though it is when the short is not looked for.
    const qicad::Board crossing = parsed(via(0, 0) + track(0, "VCC", "F.Cu"));
    CHECK(checked(crossing, Check::HoleClearance).violations.size() == 1);
    const drc::Report both = checked(crossing, std::vector<Check>{Check::HoleClearance, Check::ShortingItems, Check::Clearance});
    CHECK(both.violations.size() == 1);
    CHECK(both.violations.begin()->check == Check::ShortingItems);
    // Nor over its land alone, 0.1 mm from its hole.
    const drc::Report onLand = checked(parsed(via(0, 0) + track(0.35, "VCC", "F.Cu")), std::vector<Check>{Check::HoleClearance, Check::ShortingItems, Check::Clearance});
    CHECK(onLand.violations.size() == 1);
    CHECK(onLand.violations.begin()->check == Check::ShortingItems);
    // Nor near it, where a clearance says it: 0.05 mm from its land, 0.2 mm from its hole.
    const qicad::CustomRules rules = rulesOf("(rule \"apart\" (constraint clearance (min 0.2mm)))");
    const drc::Report beside = checked(parsed(via(0, 0) + track(0.45, "VCC", "F.Cu")), std::vector<Check>{Check::HoleClearance, Check::ShortingItems, Check::Clearance}, &rules);
    CHECK(beside.violations.size() == 1);
    CHECK(beside.violations.begin()->check == Check::Clearance);
}

TEST_CASE("hole rules: a via's size is put down to its net class's rule, the board's minimum broken") {
    // GND's own class sets no via sizes, so Default's are its; VCC's class sets its own.
    const qicad::Project p = project(R"({"board": {"design_settings": {"rules": {"min_via_diameter": 0.7, "min_through_hole_diameter": 0.4}}},
        "net_settings": {"classes": [{"name": "Default", "priority": 2147483647, "via_diameter": 0.8, "via_drill": 0.4},
                                     {"name": "Ground", "priority": 1, "clearance": 0.2},
                                     {"name": "Power", "priority": 1, "via_diameter": 0.9, "via_drill": 0.5}],
                         "netclass_assignments": {"GND": ["Ground"], "VCC": ["Power"]}}})");
    const auto ruleOf = [&](const std::string& body, Check check, const qicad::CustomRules* rules = nullptr) -> std::optional<drc::RequirementSource> {
        const drc::Violation violation = only(checked(parsed(body), std::vector<Check>{check}, rules, &p));
        REQUIRE(violation.measurement.has_value());
        // The bound broken is the board's, whichever rule is selected.
        return violation.measurement->rule;
    };
    // 0.6 across, under the board's 0.7; and a 0.3 drill, under its 0.4.
    const auto via = [](const std::string& net) {
        return "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")" + (net.empty() ? std::string() : " (net \"" + net + "\")") + " (uuid \"" + lowUuid + "\"))\n";
    };
    const auto netClass = [](const std::string& name) { return drc::RequirementSource{drc::RequirementSource::Kind::NetClass, name}; };
    CHECK(ruleOf(via("GND"), Check::ViaDiameter) == netClass("Default"));
    CHECK(ruleOf(via("VCC"), Check::ViaDiameter) == netClass("Power"));
    CHECK(ruleOf(via("GND"), Check::DrillOutOfRange) == netClass("Default"));
    CHECK(ruleOf(via("VCC"), Check::DrillOutOfRange) == netClass("Power"));
    // With no net, no net-class rule: the board's.
    CHECK(!ruleOf(via(""), Check::ViaDiameter));
    // A custom rule selected is the rule, and set the bound.
    const qicad::CustomRules custom = rulesOf("(rule \"vias\" (constraint via_diameter (min 0.65mm)))");
    CHECK(!ruleOf(via("GND"), Check::ViaDiameter, &custom));

    // As a report says it: the board's minimum in the title, the class's rule below.
    const qicad::Board board = parsed(via("GND"));
    qicad::Environment environment;
    environment.project = &p;
    drc::RuleSet rules = board.designRules(environment, nullptr);
    rules.checks = {{Check::ViaDiameter, qicad::Severity::Error}};
    auto report = board.checkDesignRulesAndWait(rules, environment);
    REQUIRE_OK(report);
    drc::ReportFileOptions options;
    options.checks = rules.checks;
    const std::string file = drc::reportFile(*report, board, options);
    CHECK(file.find("(board setup constraints min diameter 0.7000 mm; actual 0.6000 mm)") != std::string::npos);
    CHECK(file.find("    Rule: netclass 'Default'; error") != std::string::npos);
}
