/// @file
/// Checking footprints' courtyards and the silkscreen: whether each footprint has a courtyard,
/// whether it is one, whether two overlap and what holes are in one; and how near silkscreen
/// comes to other silkscreen, to openings in the mask and to the board's edge.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <optional>
#include <source_location>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::board::ItemReference;

    const std::string lowUuid = "00000000-0000-0000-0000-00000000000a";
    const std::string highUuid = "00000000-0000-0000-0000-00000000000b";
    const std::string highestUuid = "00000000-0000-0000-0000-00000000000c";
    const std::string fourthUuid = "00000000-0000-0000-0000-00000000000d";
    const std::string fifthUuid = "00000000-0000-0000-0000-00000000000e";
    const std::string sixthUuid = "00000000-0000-0000-0000-00000000000f";

    qicad::Board parsed(const std::string& body) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (5 \"F.SilkS\" user) (7 \"B.SilkS\" user)"
            " (13 \"F.Paste\" user) (25 \"Edge.Cuts\" user) (27 \"Margin\" user) (29 \"B.CrtYd\" user) (31 \"F.CrtYd\" user) (35 \"F.Fab\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\")\n"
            "  (gr_rect (start -50 -50) (end 50 50) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"00000000-0000-0000-0000-0000000000ff\"))\n" +
            body + ")");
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

    std::string corners(double left, double top, double right, double bottom) {
        return "(start " + number(left) + " " + number(top) + ") (end " + number(right) + " " + number(bottom) + ")";
    }

    /// A footprint at (x, y) holding `body`, its reference on F.Fab, out of the silkscreen's way.
    std::string footprint(double x, double y, const std::string& uuid, const std::string& body, const std::string& extra = "", const std::string& layer = "F.Cu",
                          const std::string& reference = "U1") {
        return "(footprint \"L:F\" (layer \"" + layer + "\") (at " + number(x) + " " + number(y) + ") (uuid \"" + uuid + "\") " + extra +
               "\n  (property \"Reference\" \"" + reference + "\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n  " + body + ")\n";
    }

    /// A rectangle in a footprint, `half` either way of its origin, on `layer`.
    std::string courtyard(double halfWidth, double halfHeight, const std::string& layer = "F.CrtYd", const std::string& uuid = sixthUuid) {
        return "(fp_rect " + corners(-halfWidth, -halfHeight, halfWidth, halfHeight) + " (stroke (width 0.05) (type solid)) (fill no) (layer \"" + layer + "\") (uuid \"" + uuid +
               "\"))";
    }

    std::string footprintLine(double x0, double y0, double x1, double y1, const std::string& layer) {
        return "(fp_line " + corners(x0, y0, x1, y1) + " (stroke (width 0.05) (type solid)) (layer \"" + layer + "\"))";
    }

    std::string throughPad(double x, double y, const std::string& kind = "thru_hole", const std::string& uuid = fifthUuid) {
        return "(pad \"1\" " + kind + " circle (at " + number(x) + " " + number(y) + ") (size 1.6 1.6) (drill 0.8) (layers \"*.Cu\" \"*.Mask\") (uuid \"" + uuid + "\"))";
    }

    /// A 1 mm square surface pad at the footprint's origin, with an extra member if wanted.
    std::string surfacePad(const std::string& extra = "", const std::string& uuid = fifthUuid) {
        return "(pad \"1\" smd rect (at 0 0) (size 1 1) " + extra + " (layers \"F.Cu\" \"F.Mask\") (net \"GND\") (uuid \"" + uuid + "\"))";
    }

    /// A line 0.2 mm wide on `layer`, from (x0, y) to (x1, y).
    std::string line(double x0, double x1, double y, const std::string& layer = "F.SilkS", const std::string& uuid = lowUuid) {
        return "(gr_line " + corners(x0, y, x1, y) + " (stroke (width 0.2) (type solid)) (layer \"" + layer + "\") (uuid \"" + uuid + "\"))\n";
    }

    std::string text(double x, double y, const std::string& layer = "F.SilkS", const std::string& uuid = highUuid, const std::string& shown = "X") {
        return "(gr_text \"" + shown + "\" (at " + number(x) + " " + number(y) + ") (layer \"" + layer + "\") (uuid \"" + uuid + "\") (effects (font (size 1 1) (thickness 0.15))))\n";
    }

    drc::Report checked(const qicad::Board& board, const std::vector<Check>& checks, const qicad::CustomRules* rules = nullptr, const qicad::Project* inProject = nullptr) {
        qicad::Environment environment;
        environment.project = inProject;
        drc::RuleSet set = board.designRules(environment, rules);
        set.checks.clear();
        for (const Check check : checks) {
            set.checks.emplace(check, qicad::Severity::Error);
        }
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

    drc::Violation only(const drc::Report& report, const std::source_location& from = std::source_location::current()) {
        if (report.violations.size() != 1) {
            test::fail(from.file_name(), static_cast<int>(from.line()), "expected one violation, not " + std::to_string(report.violations.size()));
            throw test::Abort{};
        }
        return *report.violations.begin();
    }

    std::size_t countOf(const drc::Report& report, Check check) {
        return static_cast<std::size_t>(std::ranges::count(report.violations, check, &drc::Violation::check));
    }

    const std::vector<Check> courtyardChecks{Check::CourtyardsOverlap, Check::MalformedCourtyard, Check::MissingCourtyard, Check::PthInsideCourtyard, Check::NpthInsideCourtyard};
    const std::vector<Check> holeChecks{Check::PthInsideCourtyard, Check::NpthInsideCourtyard};
    const std::vector<Check> openingChecks{Check::SilkscreenOverlap, Check::SilkscreenOverCopper};
    /// A rule asking nothing but that silk not touch, which brings in what is on every layer.
    const std::string touchRule = "(rule \"touch\" (constraint silk_clearance (min 0mm)))";

}  // namespace

// --- courtyards -----------------------------------------------------------------------

TEST_CASE("courtyards: a footprint with one on either side has nothing wrong with it") {
    CHECK(checked(parsed(footprint(0, 0, lowUuid, courtyard(2, 1))), courtyardChecks).violations.empty());
    CHECK(checked(parsed(footprint(0, 0, lowUuid, courtyard(2, 1, "B.CrtYd"))), courtyardChecks).violations.empty());
    // Lines joined end to end, either way round, ends within 0.02 mm meeting.
    const auto lines = [](double gap) {
        return footprintLine(-2, -1, 2, -1, "F.CrtYd") + footprintLine(2, 1, 2, -1, "F.CrtYd") + footprintLine(2, 1, -2, 1, "F.CrtYd") +
               footprintLine(-2, 1, -2 - gap, -1, "F.CrtYd");
    };
    CHECK(checked(parsed(footprint(0, 0, lowUuid, lines(0.005))), courtyardChecks).violations.empty());
    CHECK(checked(parsed(footprint(0, 0, lowUuid, lines(0.019))), courtyardChecks).violations.empty());
    CHECK(only(checked(parsed(footprint(0, 0, lowUuid, lines(0.021))), courtyardChecks)).check == Check::MalformedCourtyard);
}

TEST_CASE("courtyards: a footprint with none is missing one, unless it may be") {
    const drc::Violation missing = only(checked(parsed(footprint(3, 4, lowUuid, surfacePad())), Check::MissingCourtyard));
    CHECK(missing.check == Check::MissingCourtyard);
    REQUIRE(missing.items.size() == 1);
    CHECK((missing.items[0].reference == ItemReference{1, std::nullopt}));
    REQUIRE(missing.locations.size() == 1);
    CHECK(!missing.locations[0].layer.has_value());
    CHECK(near(missing.locations[0].point.x(), 3.0));
    REQUIRE(missing.marker.has_value());
    CHECK(missing.marker->type == drc::MarkerType::MissingCourtyard);
    CHECK(missing.marker->items == std::vector<qicad::Uuid>{qicad::Uuid(lowUuid)});
    CHECK(missing.marker->xNanometres == 3000000);
    CHECK(missing.marker->yNanometres == 4000000);
    CHECK(drc::defaultSeverity(Check::MissingCourtyard) == qicad::Severity::Ignore);
    CHECK(checked(parsed(footprint(3, 4, lowUuid, surfacePad(), "(attr smd allow_missing_courtyard)")), Check::MissingCourtyard).violations.empty());
    // Text on the layer is no courtyard.
    const std::string onCourtyard = "(fp_text user \"x\" (at 0 0) (layer \"F.CrtYd\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(footprint(3, 4, lowUuid, onCourtyard)), Check::MissingCourtyard).violations.size() == 1);
}

TEST_CASE("courtyards: a run that does not close is malformed, and not missing as well") {
    const std::string open = footprintLine(-2, -1, 2, -1, "F.CrtYd") + footprintLine(2, -1, 2, 1, "F.CrtYd") + footprintLine(2, 1, -2, 1, "F.CrtYd");
    const drc::Report report = checked(parsed(footprint(10, 10, lowUuid, open)), courtyardChecks);
    // Nothing closes, so it has no valid courtyard, but what is malformed says so instead.
    const drc::Violation malformed = only(report);
    CHECK(malformed.check == Check::MalformedCourtyard);
    REQUIRE(malformed.items.size() == 1);
    CHECK((malformed.items[0].reference == ItemReference{1, std::nullopt}));
    // Its two loose ends, on the courtyard layer.
    REQUIRE(malformed.locations.size() == 2);
    CHECK(malformed.locations[0].layer == std::optional<std::string>("F.CrtYd"));
    std::vector<std::pair<double, double>> ends;
    for (const auto& location : malformed.locations) {
        ends.emplace_back(std::round(location.point.x() * 1000) / 1000, std::round(location.point.y() * 1000) / 1000);
    }
    std::ranges::sort(ends);
    CHECK(ends == (std::vector<std::pair<double, double>>{{8.0, 9.0}, {8.0, 11.0}}));
    REQUIRE(malformed.marker.has_value());
    CHECK(malformed.marker->type == drc::MarkerType::MalformedCourtyard);
    CHECK(malformed.marker->items == std::vector<qicad::Uuid>{qicad::Uuid(lowUuid)});
    CHECK((malformed.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::Open}}));
    // A loop crossing itself is one too.
    const std::string bow = footprintLine(-2, -1, 2, 1, "F.CrtYd") + footprintLine(2, 1, 2, -1, "F.CrtYd") + footprintLine(2, -1, -2, 1, "F.CrtYd") +
                            footprintLine(-2, 1, -2, -1, "F.CrtYd");
    CHECK(countOf(checked(parsed(footprint(0, 0, lowUuid, bow)), courtyardChecks), Check::MalformedCourtyard) == 1);
    // A loop that closes beside what is wrong is a courtyard still, so it is not missing.
    const std::string stray = footprintLine(5, 5, 6, 5, "F.CrtYd");
    const drc::Report closed = checked(parsed(footprint(0, 0, lowUuid, courtyard(2, 1) + stray)), courtyardChecks);
    CHECK(countOf(closed, Check::MalformedCourtyard) == 1);
    CHECK(countOf(closed, Check::MissingCourtyard) == 0);
}

TEST_CASE("courtyards: two overlapping on one side report, a touch passing") {
    const std::string first = footprint(0, 0, highUuid, courtyard(2, 1));
    const drc::Violation overlap = only(checked(parsed(first + footprint(3, 0, lowUuid, courtyard(2, 1))), courtyardChecks));
    CHECK(overlap.check == Check::CourtyardsOverlap);
    // The footprints, UUIDs ascending.
    REQUIRE(overlap.items.size() == 2);
    CHECK(overlap.items[0].uuid == qicad::Uuid(lowUuid));
    CHECK(overlap.items[1].uuid == qicad::Uuid(highUuid));
    REQUIRE(overlap.locations.size() == 1);
    CHECK(overlap.locations[0].layer == std::optional<std::string>("F.CrtYd"));
    REQUIRE(overlap.locations[0].region.has_value());
    CHECK(near(std::abs(overlap.locations[0].region->signedArea()), 2.0));
    // At the least grid point of the overlap, which is x from 1 to 2 and y from -1 to 1.
    REQUIRE(overlap.marker.has_value());
    CHECK(overlap.marker->type == drc::MarkerType::OverlappingFootprints);
    CHECK(overlap.marker->xNanometres == 1000000);
    CHECK(overlap.marker->yNanometres == -1000000);
    CHECK(overlap.marker->items.size() == 2);
    // Nothing is required where no rule says, so nothing is measured.
    CHECK(!overlap.measurement.has_value());

    CHECK(checked(parsed(first + footprint(4, 0, lowUuid, courtyard(2, 1))), courtyardChecks).violations.empty());
    CHECK(checked(parsed(first + footprint(3, 0, lowUuid, courtyard(2, 1, "B.CrtYd"))), courtyardChecks).violations.empty());
    // One inside the other overlaps all of it, but not inside a hole in it.
    CHECK(countOf(checked(parsed(first + footprint(0, 0, lowUuid, courtyard(1, 0.5))), courtyardChecks), Check::CourtyardsOverlap) == 1);
    const std::string ring = footprint(0, 0, highUuid, courtyard(4, 4) + courtyard(2, 2, "F.CrtYd", fourthUuid));
    CHECK(checked(parsed(ring + footprint(0, 0, lowUuid, courtyard(1, 1))), courtyardChecks).violations.empty());
    CHECK(countOf(checked(parsed(ring + footprint(1.5, 0, lowUuid, courtyard(1, 1))), courtyardChecks), Check::CourtyardsOverlap) == 1);
    // On the back too.
    const drc::Violation back = only(checked(parsed(footprint(0, 0, highUuid, courtyard(2, 1, "B.CrtYd")) + footprint(3, 0, lowUuid, courtyard(2, 1, "B.CrtYd"))), courtyardChecks));
    CHECK(back.locations[0].layer == std::optional<std::string>("B.CrtYd"));
}

TEST_CASE("courtyards: a courtyard_clearance rule keeps them apart, exactly") {
    const std::string first = footprint(0, 0, highUuid, courtyard(2, 1));
    const std::string rule = "(rule \"apart\" (constraint courtyard_clearance (min 1mm)))";
    const drc::Violation close = only(checked(parsed(first + footprint(4.5, 0, lowUuid, courtyard(2, 1))), Check::CourtyardsOverlap, rule));
    REQUIRE(close.measurement.has_value());
    CHECK(near(close.measurement->measured, 0.5));
    CHECK(near(close.measurement->required, 1.0));
    CHECK(close.measurement->source.kind == drc::RequirementSource::Kind::Rule);
    CHECK(close.measurement->source.name == "apart");
    // Exactly its distance passes.
    CHECK(checked(parsed(first + footprint(5, 0, lowUuid, courtyard(2, 1))), Check::CourtyardsOverlap, rule).violations.empty());
    // A negative one permits overlap.
    CHECK(checked(parsed(first + footprint(3, 0, lowUuid, courtyard(2, 1))), Check::CourtyardsOverlap, "(rule \"over\" (constraint courtyard_clearance (min -1mm)))").violations.empty());
    // A rule's severity is the violation's.
    const drc::Violation warned = only(checked(parsed(first + footprint(4.5, 0, lowUuid, courtyard(2, 1))), Check::CourtyardsOverlap,
                                               "(rule \"apart\" (severity warning) (constraint courtyard_clearance (min 1mm)))"));
    CHECK(warned.severity == qicad::Severity::Warning);
    // Nor does one requiring nothing measure anything.
    CHECK(!only(checked(parsed(first + footprint(3, 0, lowUuid, courtyard(2, 1))), Check::CourtyardsOverlap, "(rule \"none\" (constraint courtyard_clearance (min 0mm)))"))
               .measurement.has_value());
    // An ignored one is no comparison at all.
    CHECK(checked(parsed(first + footprint(3, 0, lowUuid, courtyard(2, 1))), Check::CourtyardsOverlap, "(rule \"quiet\" (severity ignore) (constraint courtyard_clearance (min 0mm)))")
              .violations.empty());
}

TEST_CASE("courtyards: a malformed one takes no part in overlap, but holes are still in it") {
    const std::string stray = footprintLine(5, 5, 6, 5, "F.CrtYd");
    const drc::Report report = checked(parsed(footprint(0, 0, highUuid, courtyard(2, 1) + stray) + footprint(1, 0, lowUuid, courtyard(2, 1))), courtyardChecks);
    CHECK(countOf(report, Check::MalformedCourtyard) == 1);
    CHECK(countOf(report, Check::CourtyardsOverlap) == 0);
    // What of it closes still holds another's hole.
    const drc::Report holed = checked(parsed(footprint(0, 0, highUuid, courtyard(3, 3) + stray) + footprint(0, 0, lowUuid, throughPad(-1, 0))), holeChecks);
    CHECK(countOf(holed, Check::PthInsideCourtyard) == 1);
}

TEST_CASE("courtyards: another footprint's holes inside one are reported") {
    const std::string holder = footprint(0, 0, highUuid, courtyard(3, 3) + throughPad(1, 0, "thru_hole", highestUuid));
    // Its own pad is no matter.
    CHECK(checked(parsed(holder), courtyardChecks).violations.empty());
    // (The other footprint has no courtyard of its own, so only the holes are checked below.)
    const drc::Violation plated = only(checked(parsed(holder + footprint(0, 0, lowUuid, throughPad(-1, 0))), Check::PthInsideCourtyard));
    CHECK(plated.check == Check::PthInsideCourtyard);
    // The pad, then the footprint whose courtyard it is.
    REQUIRE(plated.items.size() == 2);
    CHECK((plated.items[0].reference == ItemReference{2, 1}));
    CHECK(std::holds_alternative<drc::Hole>(plated.items[0].part));
    CHECK((plated.items[1].reference == ItemReference{1, std::nullopt}));
    REQUIRE(plated.marker.has_value());
    CHECK(plated.marker->type == drc::MarkerType::PthInCourtyard);
    CHECK(plated.marker->items == (std::vector<qicad::Uuid>{qicad::Uuid(fifthUuid), qicad::Uuid(highUuid)}));
    REQUIRE(plated.locations.size() == 1);
    CHECK(plated.locations[0].layer == std::optional<std::string>("F.CrtYd"));
    // At the pad's position.
    CHECK(plated.marker->xNanometres == -1000000);
    CHECK(plated.marker->yNanometres == 0);
    // Its drill touching the courtyard is enough: radius 0.4, 3.4 from the middle.
    CHECK(checked(parsed(holder + footprint(0, 0, lowUuid, throughPad(-3.4, 0))), Check::PthInsideCourtyard).violations.size() == 1);
    CHECK(checked(parsed(holder + footprint(0, 0, lowUuid, throughPad(-3.401, 0))), Check::PthInsideCourtyard).violations.empty());

    const drc::Violation bare = only(checked(parsed(holder + footprint(0, 0, lowUuid, throughPad(-1, 0, "np_thru_hole"))), holeChecks));
    CHECK(bare.check == Check::NpthInsideCourtyard);
    // A hole outside, or a via, is no matter.
    CHECK(checked(parsed(holder + footprint(0, 0, lowUuid, throughPad(-5, 0))), holeChecks).violations.empty());
    const std::string via = "(via (at -1 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(holder + via), holeChecks).violations.empty());
    // A hole goes through the board, so is in a courtyard on the back as well, once.
    const std::string backHolder = footprint(0, 0, highUuid, courtyard(3, 3, "B.CrtYd"), "", "B.Cu");
    const drc::Violation back = only(checked(parsed(backHolder + footprint(0, 0, lowUuid, throughPad(-1, 0))), holeChecks));
    CHECK(back.locations[0].layer == std::optional<std::string>("B.CrtYd"));
    const std::string both = footprint(0, 0, highUuid, courtyard(3, 3) + courtyard(3, 3, "B.CrtYd", fourthUuid));
    CHECK(only(checked(parsed(both + footprint(0, 0, lowUuid, throughPad(-1, 0))), holeChecks)).locations[0].layer == std::optional<std::string>("F.CrtYd"));
}

TEST_CASE("courtyards: what is drawn on a courtyard layer outside any footprint is no one's") {
    const std::string loose = "(gr_rect " + corners(1, -1, 5, 1) + " (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(footprint(0, 0, highUuid, courtyard(2, 1)) + loose), courtyardChecks).violations.empty());
}

TEST_CASE("courtyards: the legacy settings migrate to their checks") {
    const qicad::Project old = project(R"({"board": {"design_settings": {"rule_severities": {"legacy_no_courtyard_defined": true, "legacy_courtyards_overlap": false}}}})");
    qicad::Environment environment;
    environment.project = &old;
    const drc::RuleSet set = parsed("").designRules(environment, nullptr);
    CHECK(set.checks.at(Check::MissingCourtyard) == qicad::Severity::Error);
    CHECK(set.checks.at(Check::CourtyardsOverlap) == qicad::Severity::Ignore);
    // And are gone once read, the checks' own keys written in their place.
    const auto written = old.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("legacy_") == std::string::npos);
    CHECK(written->find("\"missing_courtyard\": \"error\"") != std::string::npos);
    // Migrating writes over a check's own key.
    const qicad::Project both = project(R"({"board": {"design_settings": {"rule_severities": {"legacy_courtyards_overlap": false, "courtyards_overlap": "warning"}}}})");
    environment.project = &both;
    CHECK(parsed("").designRules(environment, nullptr).checks.at(Check::CourtyardsOverlap) == qicad::Severity::Ignore);
}

TEST_CASE("courtyards: reports read as what they are") {
    const qicad::Board board = parsed(footprint(0, 0, highUuid, courtyard(2, 1), "", "F.Cu", "U2") + footprint(3, 0, lowUuid, courtyard(2, 1)));
    const drc::Violation overlap = only(checked(board, courtyardChecks));
    CHECK(drc::describe(overlap, board) == "Overlapping courtyards: footprint U1 (no net) and footprint U2 (no net) on F.CrtYd");
    const qicad::Board holed = parsed(footprint(0, 0, highUuid, courtyard(3, 3), "", "F.Cu", "U2") + footprint(0, 0, lowUuid, throughPad(-1, 0)));
    CHECK(drc::describe(only(checked(holed, Check::PthInsideCourtyard)), holed) == "Plated hole in a courtyard: hole of pad 1 of U1 (no net) and footprint U2 (no net) on F.CrtYd");
}

// --- the silkscreen -------------------------------------------------------------------

TEST_CASE("silkscreen: silkscreen over silkscreen overlaps, but for one parent's drawing") {
    const drc::Violation over = only(checked(parsed(line(5, 15, 10) + text(10, 10)), Check::SilkscreenOverlap));
    CHECK(over.check == Check::SilkscreenOverlap);
    REQUIRE(over.items.size() == 2);
    CHECK(over.items[0].uuid == qicad::Uuid(lowUuid));
    CHECK(over.items[1].uuid == qicad::Uuid(highUuid));
    REQUIRE(over.locations.size() == 1);
    CHECK(over.locations[0].layer == std::optional<std::string>("F.SilkS"));
    CHECK(over.locations[0].region.has_value());
    REQUIRE(over.marker.has_value());
    CHECK(over.marker->type == drc::MarkerType::SilkscreenClearance);
    CHECK(!over.measurement.has_value());
    // Nothing required, it says what required nothing.
    CHECK((over.source == drc::RequirementSource{drc::RequirementSource::Kind::BuiltIn, {}}));
    CHECK(drc::defaultSeverity(Check::SilkscreenOverlap) == qicad::Severity::Warning);
    // Lines crossing are one drawing, the board's or a footprint's; one of each are two.
    const std::string cross = "(gr_line (start 10 5) (end 10 15) (stroke (width 0.2) (type solid)) (layer \"F.SilkS\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(line(5, 15, 10) + cross), Check::SilkscreenOverlap).violations.empty());
    const std::string drawing = footprintLine(-5, 0, 5, 0, "F.SilkS") + footprintLine(0, -5, 0, 5, "F.SilkS");
    CHECK(checked(parsed(footprint(10, 10, highestUuid, drawing)), Check::SilkscreenOverlap).violations.empty());
    CHECK(checked(parsed(footprint(10, 10, highestUuid, footprintLine(0, -5, 0, 5, "F.SilkS")) + line(5, 15, 10)), Check::SilkscreenOverlap).violations.size() == 1);
    // A barcode is no drawing's line, so is compared with the board's own.
    const std::string barcode = "(barcode (at 10 10) (size 4 4) (layer \"F.SilkS\") (text \"HELLO\") (code \"qr\") (ecc_level \"M\") (uuid \"" + highUuid + "\"))\n";
    const std::string diagonal = "(gr_line (start 5 5) (end 15 15) (stroke (width 0.2) (type solid)) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(barcode + diagonal), Check::SilkscreenOverlap).violations.size() == 1);
    // Another footprint's lines are another drawing.
    CHECK(checked(parsed(footprint(10, 10, highestUuid, footprintLine(-5, 0, 5, 0, "F.SilkS")) + footprint(10, 10, fourthUuid, footprintLine(0, -5, 0, 5, "F.SilkS"))),
                  Check::SilkscreenOverlap)
              .violations.size() == 1);
    // Two texts overlap, and nothing on the other side does.
    CHECK(checked(parsed(text(10, 10, "F.SilkS", lowUuid) + text(10.2, 10)), Check::SilkscreenOverlap).violations.size() == 1);
    CHECK(checked(parsed(line(5, 15, 10, "B.SilkS") + text(10, 10)), Check::SilkscreenOverlap).violations.empty());
    // Apart, nothing is required.
    CHECK(checked(parsed(line(5, 15, 13) + text(10, 10)), Check::SilkscreenOverlap).violations.empty());
}

TEST_CASE("silkscreen: a hidden field is not silkscreen") {
    const auto field = [](const std::string& hidden) {
        return footprint(10, 10, highestUuid, "(property \"Value\" \"XXXX\" (at 0 0) (layer \"F.SilkS\") " + hidden + " (uuid \"" + fourthUuid + "\") (effects (font (size 1 1))))");
    };
    CHECK(checked(parsed(field("") + line(5, 15, 10)), Check::SilkscreenOverlap).violations.size() == 1);
    CHECK(checked(parsed(field("(hide yes)") + line(5, 15, 10)), Check::SilkscreenOverlap).violations.empty());
}

TEST_CASE("silkscreen: the project's limit is the fallback beneath rules") {
    // The text is 1 mm high at y 10, so its foot near 10.5; the line's edge is at 12.9.
    const qicad::Project limited = project(R"({"board": {"design_settings": {"rules": {"min_silk_clearance": 3}}}})");
    const drc::Violation near_ = only(checked(parsed(line(5, 15, 13) + text(10, 10)), Check::SilkscreenOverlap, "", &limited));
    REQUIRE(near_.measurement.has_value());
    CHECK(near_.measurement->measured > 2.0);
    CHECK(near_.measurement->measured < 3.0);
    CHECK(near(near_.measurement->required, 3.0));
    CHECK(near_.measurement->source.kind == drc::RequirementSource::Kind::Project);
    // A rule replaces it, whatever it says.
    CHECK(checked(parsed(line(5, 15, 13) + text(10, 10)), Check::SilkscreenOverlap, "(rule \"tight\" (constraint silk_clearance (min 0.1mm)))", &limited).violations.empty());
    const drc::Violation ruled = only(checked(parsed(line(5, 15, 13) + text(10, 10)), Check::SilkscreenOverlap, "(rule \"wide\" (layer \"F.SilkS\") (constraint silk_clearance (min 5mm)))"));
    CHECK(ruled.measurement->source.name == "wide");
}

TEST_CASE("silkscreen: over a pad, its opening in the mask reports, and its copper under a rule") {
    // The pad and its opening are 9.5 to 10.5 each way; the line's edge 10.9.
    const std::string pad = footprint(10, 10, highestUuid, surfacePad());
    // With no rule, the mask alone, which holds silk to nothing less than not touching.
    CHECK(only(checked(parsed(pad + line(5, 15, 10)), openingChecks)).check == Check::SilkscreenOverCopper);
    const qicad::CustomRules touch = rulesOf(touchRule);
    const drc::Report over = checked(parsed(pad + line(5, 15, 10)), openingChecks, &touch);
    REQUIRE(over.violations.size() == 2);
    const drc::Violation copper = *std::ranges::find(over.violations, Check::SilkscreenOverlap, &drc::Violation::check);
    REQUIRE(copper.items.size() == 2);
    CHECK(copper.items[0].uuid == qicad::Uuid(lowUuid));
    CHECK((copper.items[1].reference == ItemReference{1, 1}));
    CHECK(copper.marker->type == drc::MarkerType::SilkscreenClearance);
    CHECK(copper.locations[0].layer == std::optional<std::string>("F.SilkS"));
    CHECK(!copper.measurement.has_value());
    const drc::Violation mask = *std::ranges::find(over.violations, Check::SilkscreenOverCopper, &drc::Violation::check);
    CHECK((mask.items[1].reference == ItemReference{1, 1}));
    CHECK(mask.marker->type == drc::MarkerType::SilkscreenMaskClearance);

    // Nothing is required apart, but the project's limit can be.
    CHECK(checked(parsed(pad + line(5, 15, 11)), openingChecks).violations.empty());
    const qicad::Project limited = project(R"({"board": {"design_settings": {"rules": {"min_silk_clearance": 0.5}}}})");
    // The project's limit holds of silk against silk alone; a rule reaches the rest.
    CHECK(checked(parsed(pad + line(5, 15, 11)), openingChecks, nullptr, &limited).violations.empty());
    const qicad::CustomRules wide = rulesOf("(rule \"wide\" (constraint silk_clearance (min 0.5mm)))");
    const drc::Report near_ = checked(parsed(pad + line(5, 15, 11)), openingChecks, &wide);
    REQUIRE(near_.violations.size() == 2);
    for (const auto& violation : near_.violations) {
        REQUIRE(violation.measurement.has_value());
        CHECK(near(violation.measurement->measured, 0.4));
        CHECK(near(violation.measurement->required, 0.5));
    }
    // Silk on the back is not near the front's.
    CHECK(checked(parsed(pad + line(5, 15, 10, "B.SilkS")), openingChecks).violations.empty());
    // With nothing required, touching is as much contact as overlapping: the line's edge on the pad's.
    CHECK(checked(parsed(pad + line(5, 15, 10.6)), openingChecks).violations.size() == 1);
    CHECK(checked(parsed(pad + line(5, 15, 10.6)), openingChecks, &touch).violations.size() == 2);
    // A negative rule permits anything near copper, but the mask's openings never less than touching.
    const qicad::CustomRules apart = rulesOf("(rule \"apart\" (constraint silk_clearance (min -1mm)))");
    CHECK(only(checked(parsed(pad + line(5, 15, 10)), openingChecks, &apart)).check == Check::SilkscreenOverCopper);
}

TEST_CASE("silkscreen: a rule is tested on the layer of what silk is compared with") {
    // The line's edge is 0.4 from the pad's copper and its opening.
    const std::string board = footprint(10, 10, highestUuid, surfacePad()) + line(5, 15, 11);
    const auto found = [&](const std::string& layer) {
        const qicad::CustomRules rules = rulesOf("(rule \"wide\" (layer \"" + layer + "\") (constraint silk_clearance (min 0.5mm)))");
        return checked(parsed(board), openingChecks, &rules);
    };
    const drc::Report onCopper = found("F.Cu");
    CHECK(countOf(onCopper, Check::SilkscreenOverlap) == 1);
    CHECK(countOf(onCopper, Check::SilkscreenOverCopper) == 0);
    const drc::Report onMask = found("F.Mask");
    CHECK(countOf(onMask, Check::SilkscreenOverlap) == 0);
    CHECK(countOf(onMask, Check::SilkscreenOverCopper) == 1);
    CHECK(found("F.SilkS").violations.empty());
    // Silk against silk is tested on the silkscreen, and against the edge on Edge.Cuts.
    const std::string silkRule = "(rule \"wide\" (layer \"F.SilkS\") (constraint silk_clearance (min 5mm)))";
    CHECK(checked(parsed(line(5, 15, 13) + text(10, 10)), Check::SilkscreenOverlap, silkRule).violations.size() == 1);
    CHECK(checked(parsed(line(40, 49, 0)), Check::SilkscreenEdgeClearance, silkRule).violations.empty());
    CHECK(checked(parsed(line(40, 49, 0)), Check::SilkscreenEdgeClearance, "(rule \"edge\" (layer \"Edge.Cuts\") (constraint silk_clearance (min 1.5mm)))").violations.size() == 1);
}

TEST_CASE("silkscreen: a pad's opening grows by its margin") {
    // The line's edge is 0.4 from the land, so a margin of 0.45 takes the opening over it.
    const auto opening = [](const std::string& body, const std::string& rules = "") {
        return checked(parsed(body + line(5, 15, 11)), Check::SilkscreenOverCopper, rules).violations.size();
    };
    CHECK(opening(footprint(10, 10, highestUuid, surfacePad("(solder_mask_margin 0.45)"))) == 1);
    CHECK(opening(footprint(10, 10, highestUuid, surfacePad("(solder_mask_margin 0.35)"))) == 0);
    // The footprint's, where the pad has none.
    CHECK(opening(footprint(10, 10, highestUuid, surfacePad(), "(solder_mask_margin 0.45)")) == 1);
    // A rule's, which wins over the pad's own.
    const std::string rule = "(rule \"open\" (constraint solder_mask_expansion (opt 0.45mm)))";
    CHECK(opening(footprint(10, 10, highestUuid, surfacePad()), rule) == 1);
    CHECK(opening(footprint(10, 10, highestUuid, surfacePad("(solder_mask_margin 0)")), rule) == 1);
    CHECK(opening(footprint(10, 10, highestUuid, surfacePad("(solder_mask_margin 0.45)")), "(rule \"shut\" (constraint solder_mask_expansion (opt 0mm)))") == 0);
    // A zone's stored fill on the mask opens it, reaching the line; with none stored, nothing.
    const std::string zone = "(zone (layer \"F.Mask\") (polygon (pts (xy 9 9) (xy 11 9) (xy 11 10.95) (xy 9 10.95))) (fill yes) (filled_polygon (layer \"F.Mask\") (pts (xy 9 9) (xy 11 9) (xy 11 10.95) (xy 9 10.95))))\n";
    CHECK(opening(zone) == 1);
    CHECK(opening("(zone (layer \"F.Mask\") (polygon (pts (xy 9 9) (xy 11 9) (xy 11 10.95) (xy 9 10.95))))\n") == 0);
    // A pad on no mask layer opens nothing, though its copper is still there.
    const std::string covered = "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (uuid \"" + fifthUuid + "\"))";
    const qicad::CustomRules touch = rulesOf(touchRule);
    const drc::Report under = checked(parsed(footprint(10, 10, highestUuid, covered) + line(5, 15, 10)), openingChecks, &touch);
    CHECK(countOf(under, Check::SilkscreenOverCopper) == 0);
    CHECK(countOf(under, Check::SilkscreenOverlap) == 1);
}

TEST_CASE("silkscreen: a via not tented opens the mask") {
    const auto via = [](const std::string& tenting) {
        return "(via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + tenting + " (net \"GND\") (uuid \"" + highestUuid + "\"))\n";
    };
    CHECK(checked(parsed(via("(tenting (front no) (back yes))") + line(5, 15, 10)), Check::SilkscreenOverCopper).violations.size() == 1);
    CHECK(checked(parsed(via("(tenting (front yes) (back no))") + line(5, 15, 10)), Check::SilkscreenOverCopper).violations.empty());
    CHECK(checked(parsed(via("(tenting (front yes) (back no))") + line(5, 15, 10, "B.SilkS")), Check::SilkscreenOverCopper).violations.size() == 1);
    // Its land is copper either way, for a rule to reach.
    CHECK(checked(parsed(via("(tenting (front yes) (back yes))") + line(5, 15, 10)), Check::SilkscreenOverlap, touchRule).violations.size() == 1);
}

TEST_CASE("silkscreen: what is on its side's copper and technical layers, and on the edge, is kept clear of") {
    // Text, which is compared with graphics whoever's they are, under a rule: with none, nothing is.
    const auto over = [](const std::string& body) {
        return checked(parsed(body + text(10, 10, "F.SilkS", lowUuid)), Check::SilkscreenOverlap, touchRule).violations.size();
    };
    const std::string track = "(segment (start 10 5) (end 10 15) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(track + text(10, 10, "F.SilkS", lowUuid)), Check::SilkscreenOverlap).violations.empty());
    // A rule reaches the layers it selects alone.
    CHECK(checked(parsed(track + text(10, 10, "F.SilkS", lowUuid)), Check::SilkscreenOverlap, "(rule \"fab\" (layer \"F.Fab\") (constraint silk_clearance (min 0mm)))")
              .violations.empty());
    // Copper of any kind: a track, and a zone by its fill.
    CHECK(over("(segment (start 10 5) (end 10 15) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n") == 1);
    CHECK(over("(segment (start 10 5) (end 10 15) (width 0.2) (layer \"B.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n") == 0);
    const std::string square = "(pts (xy 8 8) (xy 12 8) (xy 12 12) (xy 8 12))";
    CHECK(over("(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + highUuid + "\") (polygon " + square + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + square + "))\n") == 1);
    // What is drawn on paste, courtyard and fabrication layers, and on Edge.Cuts and Margin.
    for (const char* layer : {"F.Paste", "F.CrtYd", "F.Fab", "Edge.Cuts", "Margin"}) {
        const std::string drawn = "(gr_line (start 10 5) (end 10 15) (stroke (width 0.1) (type solid)) (layer \"" + std::string(layer) + "\") (uuid \"" + highUuid + "\"))\n";
        CHECK(over(drawn) == 1);
    }
    // But not the mask, which has its own check, nor what is drawn on a layer of the other side.
    const std::string onMask = "(gr_line (start 10 5) (end 10 15) (stroke (width 0.1) (type solid)) (layer \"F.Mask\") (uuid \"" + highUuid + "\"))\n";
    CHECK(over(onMask) == 0);
    CHECK(checked(parsed(onMask + text(10, 10, "F.SilkS", lowUuid)), Check::SilkscreenOverCopper).violations.size() == 1);
    // A graphic on the board is one drawing with the board's other graphics, whatever their layers.
    for (const char* layer : {"F.Mask", "F.Fab", "Edge.Cuts"}) {
        const std::string drawn = "(gr_line (start 10 5) (end 10 15) (stroke (width 0.1) (type solid)) (layer \"" + std::string(layer) + "\") (uuid \"" + highUuid + "\"))\n";
        CHECK(checked(parsed(drawn + line(5, 15, 10)), openingChecks).violations.empty());
    }
    CHECK(over("(gr_line (start 10 5) (end 10 15) (stroke (width 0.1) (type solid)) (layer \"B.CrtYd\") (uuid \"" + highUuid + "\"))\n") == 0);
    // A footprint's own drawing on those layers is no matter; another's is.
    const std::string own = footprintLine(-5, 0, 5, 0, "F.SilkS") + footprintLine(0, -5, 0, 5, "F.CrtYd") + footprintLine(0, -5, 0, 5, "F.Fab");
    CHECK(checked(parsed(footprint(10, 10, highestUuid, own)), Check::SilkscreenOverlap, touchRule).violations.empty());
    CHECK(checked(parsed(footprint(10, 10, highestUuid, footprintLine(-5, 0, 5, 0, "F.SilkS")) + footprint(10, 10, fourthUuid, footprintLine(0, -5, 0, 5, "F.Fab"))),
                  Check::SilkscreenOverlap, touchRule)
              .violations.size() == 1);
}

TEST_CASE("silkscreen: what crosses or nears the board's edge") {
    const drc::Violation crossing = only(checked(parsed(line(45, 55, 0)), Check::SilkscreenEdgeClearance));
    CHECK(crossing.check == Check::SilkscreenEdgeClearance);
    // The edge's shape, then the silk.
    REQUIRE(crossing.items.size() == 2);
    CHECK(crossing.items[0].uuid == qicad::Uuid("00000000-0000-0000-0000-0000000000ff"));
    CHECK(crossing.items[1].uuid == qicad::Uuid(lowUuid));
    CHECK(crossing.marker->items == (std::vector<qicad::Uuid>{qicad::Uuid("00000000-0000-0000-0000-0000000000ff"), qicad::Uuid(lowUuid)}));
    // Nothing was required, so nothing is measured.
    CHECK(!crossing.measurement.has_value());
    CHECK(crossing.marker->type == drc::MarkerType::SilkscreenEdgeClearance);
    // On the edge where it meets the line's stroke, the least of those places.
    CHECK(crossing.marker->xNanometres == 50000000);
    CHECK(crossing.marker->yNanometres == -100000);
    // Apart, nothing is required, but the project's limit can be.
    CHECK(checked(parsed(line(40, 49, 0)), Check::SilkscreenEdgeClearance).violations.empty());
    const qicad::Project limited = project(R"({"board": {"design_settings": {"rules": {"min_silk_clearance": 1.5}}}})");
    CHECK(checked(parsed(line(40, 49, 0)), Check::SilkscreenEdgeClearance, "", &limited).violations.empty());
    const drc::Violation inside = only(checked(parsed(line(40, 49, 0)), Check::SilkscreenEdgeClearance, "(rule \"wide\" (constraint silk_clearance (min 1.5mm)))"));
    CHECK(near(inside.measurement->measured, 0.9));
    // Wholly outside, touching nothing, it is not reported.
    CHECK(checked(parsed(line(60, 70, 0)), Check::SilkscreenEdgeClearance).violations.empty());
}

TEST_CASE("silkscreen: courtyards and the silkscreen are grouped by no net") {
    const qicad::Board board = parsed(footprint(10, 10, highestUuid, surfacePad()) + line(5, 15, 10));
    const qicad::CustomRules touch = rulesOf(touchRule);
    const auto groups = drc::groupViolations(checked(board, openingChecks, &touch));
    REQUIRE(groups.size() == 2);
    CHECK(groups[0].nets.empty());
    CHECK(groups[1].nets.empty());
    CHECK(drc::describe(groups[0]) == "Silkscreen overlap");
    CHECK(drc::describe(groups[1]) == "Silkscreen clipped by solder mask");
}

TEST_CASE("silkscreen: exclusions match their markers") {
    const qicad::Board board = parsed(line(5, 15, 10) + text(10, 10));
    const drc::Violation found = only(checked(board, Check::SilkscreenOverlap));
    qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::SilkscreenOverlap, qicad::Severity::Warning}};
    set.exclusions.push_back(*drc::exclusion(found, "known"));
    auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    REQUIRE(report->violations.size() == 1);
    REQUIRE(report->violations.begin()->exclusion.has_value());
    CHECK(report->violations.begin()->exclusion->comment == std::optional<std::string>("known"));
}

// --- footprints, text and layers, an item at a time ---------------------------------------

TEST_CASE("footprints: a net tie naming a pad the footprint lacks, or one twice, is malformed") {
    const auto tied = [](const std::string& groups) {
        const std::string pads = "(pad \"1\" smd rect (at -1 0) (size 1 1) (layers \"F.Cu\") (uuid \"" + fourthUuid + "\"))"
                                 "(pad \"2\" smd rect (at 1 0) (size 1 1) (layers \"F.Cu\") (uuid \"" + fifthUuid + "\"))";
        return checked(parsed(footprint(3, 4, lowUuid, pads, "(net_tie_pad_groups " + groups + ")")), Check::Footprint);
    };
    CHECK(tied("\"1, 2\"").violations.empty());
    const drc::Violation unknown = only(tied("\"1, 3\""));
    CHECK(unknown.check == Check::Footprint);
    REQUIRE(unknown.items.size() == 1);
    CHECK((unknown.items[0].reference == ItemReference{1, std::nullopt}));
    CHECK(unknown.marker->type == drc::MarkerType::Footprint);
    CHECK(unknown.marker->xNanometres == 3000000);
    CHECK(unknown.locations[0].layer == std::optional<std::string>("F.Cu"));
    CHECK(tied("\"1 1\"").violations.size() == 1);
    // Each number wrong is a violation of its own.
    const drc::Report both = tied("\"1, 3\" \"2, 2, 2\"");
    REQUIRE(both.violations.size() == 2);
    CHECK((std::get<drc::NetTieFault>(both.violations.begin()->detail) == drc::NetTieFault{0, "3", false}));
    CHECK((std::get<drc::NetTieFault>(std::next(both.violations.begin())->detail) == drc::NetTieFault{1, "2", true}));
    CHECK(checked(parsed(footprint(3, 4, lowUuid, "")), Check::Footprint).violations.empty());
}

TEST_CASE("footprints: a declared type its pads disagree with") {
    const std::string surface = "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (uuid \"" + fifthUuid + "\"))";
    const std::string through = throughPad(0, 0);
    const auto typed = [](const std::string& attributes, const std::string& pads) {
        return checked(parsed(footprint(3, 4, lowUuid, pads, attributes)), Check::FootprintTypeMismatch).violations.size();
    };
    CHECK(typed("(attr smd)", through) == 1);
    CHECK(typed("(attr through_hole)", surface) == 1);
    // A plated hole makes it through-hole, whatever surface pads it has too.
    CHECK(typed("(attr through_hole)", surface + through) == 0);
    CHECK(typed("(attr smd)", surface) == 0);
    // Nothing to disagree with: no type, or no pads that say one.
    CHECK(typed("", through) == 0);
    CHECK(typed("(attr smd)", throughPad(0, 0, "np_thru_hole")) == 0);
    // Nor do pads made for something special, nor a surface pad on no copper.
    const std::string castellated = "(pad \"1\" thru_hole circle (at 0 0) (size 1.6 1.6) (drill 0.8) (property pad_prop_castellated) (layers \"*.Cu\" \"*.Mask\") (uuid \"" +
                                    fifthUuid + "\"))";
    CHECK(typed("(attr smd)", castellated) == 0);
    CHECK(typed("(attr smd)", castellated + throughPad(2, 0, "thru_hole", fourthUuid)) == 1);
    const std::string fiducial = "(pad \"\" smd circle (at 0 0) (size 1 1) (property pad_prop_fiducial_glob) (layers \"F.Cu\" \"F.Mask\") (uuid \"" + fifthUuid + "\"))";
    CHECK(typed("(attr through_hole)", fiducial) == 0);
    CHECK(typed("(attr through_hole)", "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Mask\") (uuid \"" + fifthUuid + "\"))") == 0);
    // A test point is an ordinary pad.
    CHECK(typed("(attr through_hole)", "(pad \"1\" smd circle (at 0 0) (size 1 1) (property pad_prop_testpoint) (layers \"F.Cu\" \"F.Mask\") (uuid \"" + fifthUuid + "\"))") ==
          1);
    CHECK(drc::defaultSeverity(Check::FootprintTypeMismatch) == qicad::Severity::Ignore);
}

TEST_CASE("footprints: one scaled with pads") {
    const auto scaled = [](const std::string& scale, const std::string& body) {
        const std::string text = "(footprint \"L:F\" (layer \"F.Cu\") (transform (translate 10 20) (rotate 0) (scale " + scale + ")) (uuid \"" + lowUuid + "\") " + body + ")\n";
        return checked(parsed(text), Check::FootprintScaledWithPads).violations.size();
    };
    CHECK(scaled("2 3", surfacePad()) == 1);
    CHECK(scaled("1 1.5", surfacePad()) == 1);
    CHECK(scaled("1 1", surfacePad()) == 0);
    CHECK(scaled("2 3", footprintLine(-1, 0, 1, 0, "F.SilkS")) == 0);
}

TEST_CASE("text: mirrored on the front, or not on the back") {
    const auto shown = [](const std::string& layer, const std::string& justify, const std::string& extra = "") {
        return "(gr_text \"X\" (at 10 10) (layer \"" + layer + "\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1)) " + justify + " " + extra + "))\n";
    };
    const std::vector<Check> both{Check::MirroredTextOnFrontLayer, Check::NonmirroredTextOnBackLayer};
    const drc::Violation front = only(checked(parsed(shown("F.SilkS", "(justify mirror)")), both));
    CHECK(front.check == Check::MirroredTextOnFrontLayer);
    CHECK(front.locations[0].layer == std::optional<std::string>("F.SilkS"));
    CHECK(front.marker->xNanometres == 10000000);
    CHECK(checked(parsed(shown("F.SilkS", "")), both).violations.empty());
    CHECK(only(checked(parsed(shown("B.SilkS", "")), both)).check == Check::NonmirroredTextOnBackLayer);
    CHECK(checked(parsed(shown("B.SilkS", "(justify left mirror)")), both).violations.empty());
    CHECK(only(checked(parsed(shown("F.Cu", "(justify mirror)")), both)).check == Check::MirroredTextOnFrontLayer);
    // Not on other layers, nor on one the board has not got, nor hidden.
    CHECK(checked(parsed(shown("Dwgs.User", "(justify mirror)")), both).violations.empty());
    CHECK(checked(parsed(shown("B.Fab", "")), both).violations.empty());
    // A layer the board's table hides is skipped.
    auto hiding = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (7 \"B.SilkS\" user hide))\n" + shown("B.SilkS", "") + ")");
    REQUIRE_OK(hiding);
    CHECK(checked(*hiding, both).violations.empty());
    // A footprint's field, and a hidden one.
    const auto field = [](const std::string& hidden) {
        return footprint(10, 10, highestUuid, "(property \"Value\" \"10k\" (at 0 0) (layer \"B.SilkS\") " + hidden + " (uuid \"" + fourthUuid + "\") (effects (font (size 1 1))))");
    };
    const drc::Violation value = only(checked(parsed(field("")), both));
    CHECK((value.items[0].reference == ItemReference{1, 1}));
    CHECK(checked(parsed(field("(hide yes)")), both).violations.empty());
}

TEST_CASE("layers: what is placed on a copper layer the board has not got") {
    const auto found = [](const std::string& body) { return checked(parsed(body), Check::ItemOnDisabledLayer); };
    const drc::Violation track = only(found("(segment (start 0 0) (end 5 0) (width 0.2) (layer \"In1.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n"));
    CHECK(track.check == Check::ItemOnDisabledLayer);
    // The layer is for a person to read, and no part of the marker.
    CHECK(track.locations[0].layer == std::optional<std::string>("In1.Cu"));
    CHECK(!track.marker->layer.has_value());
    CHECK(found("(gr_line (start 0 0) (end 5 0) (stroke (width 0.2) (type solid)) (layer \"In2.Cu\") (uuid \"" + lowUuid + "\"))\n").violations.size() == 1);
    CHECK(found("(via (at 3 3) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"In2.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n").violations.size() == 1);
    CHECK(found("(via (at 3 3) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n").violations.empty());
    // A surface pad by its first copper layer, but never a through-hole pad.
    const std::string onInner = "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"In1.Cu\") (uuid \"" + fifthUuid + "\"))";
    CHECK((only(found(footprint(3, 4, lowUuid, onInner))).items[0].reference == ItemReference{1, 1}));
    const std::string throughInner = "(pad \"1\" thru_hole circle (at 0 0) (size 1.6 1.6) (drill 0.8) (layers \"F.Cu\" \"In1.Cu\") (uuid \"" + fifthUuid + "\"))";
    CHECK(found(footprint(3, 4, lowUuid, throughInner)).violations.empty());
    // A pad's principal layer is the first of its copper layers in the canonical sequence, F.Cu, B.Cu, then
    // the inner layers, whatever order it lists them in.
    const auto listing = [](const std::string& layers) {
        return "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers " + layers + ") (uuid \"" + fifthUuid + "\"))";
    };
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In1.Cu\" \"F.Cu\""))).violations.empty());
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In2.Cu\" \"B.Cu\""))).violations.empty());
    CHECK(only(found(footprint(3, 4, lowUuid, listing("\"In2.Cu\" \"In1.Cu\"")))).locations[0].layer == std::optional<std::string>("In1.Cu"));
    CHECK(found(footprint(3, 4, lowUuid, listing("\"*.Cu\""))).violations.empty());
    // Technical layers come among the copper ones by their canonical IDs: F.Mask before B.Cu and every
    // inner layer, F.SilkS between In1.Cu and In2.Cu.
    CHECK(found(footprint(3, 4, lowUuid, listing("\"F.Mask\" \"F.Paste\""))).violations.empty());
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In1.Cu\" \"F.Mask\""))).violations.empty());
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In1.Cu\" \"F.SilkS\""))).violations.size() == 1);
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In2.Cu\" \"F.SilkS\""))).violations.empty());
    // A wildcard is what it matches on the board: F.Mask here, so before In1.Cu.
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In1.Cu\" \"*.Mask\""))).violations.empty());
    CHECK(found(footprint(3, 4, lowUuid, listing("\"In1.Cu\" \"*.Paste\""))).violations.size() == 1);
    // A table, and each of its cells, on its own layer or its table's.
    const auto cell = [](const std::string& uuid, double top, const std::string& layer) {
        return "(table_cell \"note\" (start 31 " + number(top) + ") (end 35 " + number(top + 3) + ") (span 1 1) (layer \"" + layer + "\") (uuid \"" + uuid +
               "\") (effects (font (size 1 1)))) ";
    };
    const auto table = [&](const std::string& layer, const std::string& cells) {
        return "(table (column_count 1) (layer \"" + layer + "\") (uuid \"" + lowUuid + "\") (column_widths 4) (row_heights 3 3) (cells " + cells + "))\n";
    };
    CHECK(found(table("In1.Cu", cell(highestUuid, 32, "In1.Cu") + cell(fourthUuid, 35, "In1.Cu"))).violations.size() == 3);
    const drc::Violation alone = only(found(table("F.Cu", cell(highestUuid, 32, "F.Cu") + cell(fourthUuid, 35, "In1.Cu"))));
    CHECK((alone.items[0].reference == ItemReference{1, std::nullopt, 1}));
    // Nothing on a layer that is not copper.
    CHECK(found("(gr_line (start 0 0) (end 5 0) (stroke (width 0.2) (type solid)) (layer \"User.9\") (uuid \"" + lowUuid + "\"))\n").violations.empty());
}

TEST_CASE("courtyards: KiCad's inset, reproduced only when asked") {
    CHECK(drc::to_string(drc::KiCadQuirk::CourtyardInset) == "courtyard-inset");
    CHECK(drc::kicadQuirk("courtyard-inset") == drc::KiCadQuirk::CourtyardInset);
    CHECK(!drc::kicadQuirk("courtyard"));
    CHECK(drc::allKiCadQuirks().size() == 1);

    // As checked(), KiCad's courtyard inset reproduced.
    const auto likeKiCad = [](const qicad::Board& board, const std::vector<Check>& checks) {
        drc::RuleSet set = board.designRules(qicad::Environment{}, nullptr);
        set.checks.clear();
        for (const Check check : checks) {
            set.checks.emplace(check, qicad::Severity::Error);
        }
        set.kicadQuirks = {drc::KiCadQuirk::CourtyardInset};
        auto report = board.checkDesignRulesAndWait(std::move(set), qicad::Environment{});
        REQUIRE_OK(report);
        return std::move(*report);
    };

    // Two courtyards overlapping by 0.008 mm: reported, but not as KiCad shrinks each by 0.005 mm.
    const std::string first = footprint(0, 0, highUuid, courtyard(2, 1));
    const qicad::Board slight = parsed(first + footprint(3.992, 0, lowUuid, courtyard(2, 1)));
    CHECK(countOf(checked(slight, courtyardChecks), Check::CourtyardsOverlap) == 1);
    CHECK(countOf(likeKiCad(slight, courtyardChecks), Check::CourtyardsOverlap) == 0);
    // By 0.012 mm, reported either way: as KiCad sees it, 0.002 mm by 1.99 mm.
    const drc::Violation deeper = only(likeKiCad(parsed(first + footprint(3.988, 0, lowUuid, courtyard(2, 1))), courtyardChecks));
    CHECK(std::abs(std::abs(deeper.locations[0].region->signedArea()) - 0.002 * 1.99) < 1e-9);

    // A hole of radius 0.4 entering a courtyard by 0.003 mm, and by 0.008 mm.
    const std::string holder = footprint(0, 0, highUuid, courtyard(3, 3));
    const qicad::Board entering = parsed(holder + footprint(0, 0, lowUuid, throughPad(-3.397, 0)));
    CHECK(checked(entering, Check::PthInsideCourtyard).violations.size() == 1);
    CHECK(likeKiCad(entering, {Check::PthInsideCourtyard}).violations.empty());
    CHECK(likeKiCad(parsed(holder + footprint(0, 0, lowUuid, throughPad(-3.392, 0))), {Check::PthInsideCourtyard}).violations.size() == 1);

    // The DesignRules job reproduces it when its standard inputs ask.
    qicad::Board board = parsed(first + footprint(3.992, 0, lowUuid, courtyard(2, 1)));
    const auto overlapsFromJob = [&](const std::set<drc::KiCadQuirk>& quirks) {
        board.setStandardInputs(qicad::Environment{}, nullptr, quirks);
        board.startJob<qicad::board::JobKind::DesignRules>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::DesignRules));
        return countOf(*board.designRuleReport(), Check::CourtyardsOverlap);
    };
    CHECK(overlapsFromJob({}) == 1);
    CHECK(overlapsFromJob({drc::KiCadQuirk::CourtyardInset}) == 0);
}
