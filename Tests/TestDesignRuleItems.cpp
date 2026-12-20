/// @file
/// Checking a board's items one at a time: track sizes and angles, text sizes, what rules and
/// keepouts do not allow, assertions, dangling vias and how wide pads' connections to fills are.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/DesignRules.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::board::ItemReference;
    using qicad::customRules::ItemKind;

    const std::string lowUuid = "00000000-0000-0000-0000-00000000000a";
    const std::string highUuid = "00000000-0000-0000-0000-00000000000b";
    const std::string highestUuid = "00000000-0000-0000-0000-00000000000c";

    /// An Edge.Cuts rectangle far round everything, for the checks that want a board.
    const std::string outline = "(gr_rect (start -100 -100) (end 100 100) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"00000000-0000-0000-0000-0000000000ff\"))\n";

    qicad::Board parsed(const std::string& body) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (5 \"F.SilkS\" user) (7 \"B.SilkS\" user) (25 \"Edge.Cuts\" user) (27 \"Dwgs.User\" user)"
            " (31 \"F.CrtYd\" user) (29 \"B.CrtYd\" user) (33 \"Margin\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n" +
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

    qicad::Project limited(const std::string& name, double value) {
        return project(R"({"board": {"design_settings": {"rules": {")" + name + R"(": )" + std::to_string(value) + "}}}}");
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

    std::string corners(double x0, double y0, double x1, double y1) {
        return "(start " + number(x0) + " " + number(y0) + ") (end " + number(x1) + " " + number(y1) + ")";
    }

    std::string segment(double x0, double y0, double x1, double y1, const std::string& uuid = lowUuid, const std::string& net = "GND", const std::string& layer = "F.Cu", double width = 0.2) {
        return "(segment " + corners(x0, y0, x1, y1) + " (width " + number(width) + ") (layer \"" + layer + "\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    /// A quarter circle of radius 5 about (0, 0), from (5, 0) to (0, 5).
    std::string quarterArc(const std::string& uuid = lowUuid, double width = 0.2) {
        return "(arc (start 5 0) (mid 3.535534 3.535534) (end 0 5) (width " + number(width) + ") (layer \"F.Cu\") (net \"GND\") (uuid \"" + uuid + "\"))\n";
    }

    std::string via(double x, double y, const std::string& net = "GND", const std::string& uuid = lowUuid, const std::string& extra = "") {
        return "(via " + extra + " (at " + number(x) + " " + number(y) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    std::string text(double x, double y, const std::string& layer, const std::string& effects = "(font (size 1 1))", const std::string& uuid = lowUuid) {
        return "(gr_text \"note\" (at " + number(x) + " " + number(y) + ") (layer \"" + layer + "\") (uuid \"" + uuid + "\") (effects " + effects + "))\n";
    }

    /// A footprint at (x, y) holding `body`.
    std::string footprint(double x, double y, const std::string& body, const std::string& uuid = highestUuid, const std::string& layer = "F.Cu") {
        return "(footprint \"L:F\" (layer \"" + layer + "\") (at " + number(x) + " " + number(y) + ") (uuid \"" + uuid + "\")\n  (property \"Reference\" \"U7\" (at 0 0) (layer \"Dwgs.User\") (hide yes) (effects (font (size 1 1))))\n  " + body + ")\n";
    }

    /// A pad 1 mm square at the footprint's origin.
    std::string pad(const std::string& net = "GND", const std::string& kind = "smd", const std::string& extra = "", const std::string& uuid = highUuid, const std::string& layers = "\"F.Cu\"") {
        return "(pad \"1\" " + kind + " rect (at 0 0) (size 1 1) " + extra + " (layers " + layers + ") (net \"" + net + "\") (uuid \"" + uuid + "\"))";
    }

    std::string polygon(double left, double top, double right, double bottom) {
        return "(pts (xy " + number(left) + " " + number(top) + ") (xy " + number(right) + " " + number(top) + ") (xy " + number(right) + " " + number(bottom) + ") (xy " + number(left) + " " + number(bottom) + "))";
    }

    /// A zone on `layer` of `net`, whose stored fill is that rectangle.
    std::string filledZone(double left, double top, double right, double bottom, const std::string& net = "GND", const std::string& layer = "F.Cu", const std::string& uuid = highestUuid) {
        const std::string points = polygon(left, top, right, bottom);
        return "(zone (net \"" + net + "\") (layer \"" + layer + "\") (uuid \"" + uuid + "\") (polygon " + points + ") (fill yes) (filled_polygon (layer \"" + layer + "\") " + points + "))\n";
    }

    /// A keepout on `layers` of the rectangle, not allowing what `rules` says.
    std::string keepout(double left, double top, double right, double bottom, const std::string& rules, const std::string& layers = "(layer \"F.Cu\")", const std::string& uuid = highUuid) {
        return "(zone " + layers + " (uuid \"" + uuid + "\") (name \"K\") (keepout " + rules + ") (polygon " + polygon(left, top, right, bottom) + "))\n";
    }

    const std::string allAllowed = "(tracks allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed)";

    /// A stored fill reaching a pad at (10, 10), a square of 1 mm on F.Cu, by one spoke `width`
    /// wide from the left, and the pad's footprint.
    std::string spokedPad(double width, const std::string& net = "GND") {
        const std::string half = number(width / 2.0);
        const std::string low = number(10.0 - width / 2.0);
        const std::string high = number(10.0 + width / 2.0);
        const std::string points = "(pts (xy 0 0) (xy 9 0) (xy 9 " + low + ") (xy 9.75 " + low + ") (xy 9.75 " + high + ") (xy 9 " + high + ") (xy 9 20) (xy 0 20))";
        return "(zone (net \"" + net + "\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(0, 0, 9, 20) + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + points + "))\n" + footprint(10, 10, pad());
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
        return std::move(*report);
    }

    drc::Report checked(const qicad::Board& board, Check check, const std::string& rules = "", const qicad::Project* inProject = nullptr) {
        if (rules.empty()) {
            return checked(board, std::vector<Check>{check}, nullptr, inProject);
        }
        const qicad::CustomRules parsedRules = rulesOf(rules);
        return checked(board, std::vector<Check>{check}, &parsedRules, inProject);
    }

    /// Checked under `environment`, for text in the test faces, with no system fonts.
    drc::Report checkedIn(const qicad::Board& board, Check check, const std::string& rules, const qicad::Environment& environment) {
        const qicad::CustomRules parsedRules = rulesOf(rules);
        drc::RuleSet set = board.designRules(environment, &parsedRules);
        set.checks = {{check, qicad::Severity::Error}};
        auto report = board.checkDesignRulesAndWait(std::move(set), environment);
        REQUIRE_OK(report);
        return std::move(*report);
    }

    const qicad::Environment testFaces{{std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts"}, false};

    bool near(double a, double b, double within = 1e-6) {
        return std::abs(a - b) < within;
    }

    drc::Violation only(const drc::Report& report, const std::source_location& from = std::source_location::current()) {
        if (report.violations.size() != 1) {
            test::fail(from.file_name(), static_cast<int>(from.line()), "expected one violation, not " + std::to_string(report.violations.size()));
            throw test::Abort{};
        }
        return *report.violations.begin();
    }

    std::vector<std::string> markerItems(const drc::Violation& violation) {
        std::vector<std::string> out;
        for (const auto& uuid : violation.marker->items) {
            out.push_back(uuid.str());
        }
        return out;
    }

}  // namespace

// --- tracks ---------------------------------------------------------------------------

TEST_CASE("track width: the project's minimum holds where no rule does") {
    const qicad::Project p = limited("min_track_width", 0.25);
    const auto violation = only(checked(parsed(segment(1, 2, 5, 2)), Check::TrackWidth, "", &p));
    CHECK(violation.check == Check::TrackWidth);
    CHECK(near(violation.measurement->measured, 0.2));
    CHECK(near(violation.measurement->required, 0.25));
    CHECK(!violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Millimetres);
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::Project);
    // The item alone, marked at its middle, its layer not persisted.
    CHECK(markerItems(violation) == (std::vector{lowUuid}));
    CHECK(violation.marker->xNanometres == 3'000'000);
    CHECK(violation.marker->yNanometres == 2'000'000);
    CHECK(!violation.marker->layer);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));

    // Exactly the limit passes, with no epsilon either way, and nothing is required without one.
    const qicad::Project exact = limited("min_track_width", 0.2);
    CHECK(checked(parsed(segment(1, 2, 5, 2)), Check::TrackWidth, "", &exact).violations.empty());
    const qicad::Project past = limited("min_track_width", 0.2004);
    CHECK(checked(parsed(segment(1, 2, 5, 2)), Check::TrackWidth, "", &past).violations.size() == 1);
    CHECK(checked(parsed(segment(1, 2, 5, 2)), Check::TrackWidth).violations.empty());
}

TEST_CASE("track width: a selected rule replaces the project's minimum, whatever it states") {
    const qicad::Project p = limited("min_track_width", 0.25);
    const qicad::Board board = parsed(segment(1, 2, 5, 2));
    // A smaller minimum is not raised by the project's.
    CHECK(checked(board, Check::TrackWidth, "(rule w (constraint track_width (min 0.1mm)))", &p).violations.empty());
    // A rule with only `opt` replaces it, and supplies no minimum of its own.
    CHECK(checked(board, Check::TrackWidth, "(rule w (constraint track_width (opt 0.5mm)))", &p).violations.empty());
    // A rule that does not select the item leaves it.
    CHECK(checked(board, Check::TrackWidth, "(rule w (constraint track_width (min 0.1mm)) (condition \"A.NetName == 'VCC'\"))", &p).violations.size() == 1);
    // A later rule's `max` leaves an earlier rule's `min`.
    const auto violation = only(checked(board, Check::TrackWidth, "(rule low (constraint track_width (min 0.3mm))) (rule high (constraint track_width (max 1mm)))", &p));
    CHECK(near(violation.measurement->required, 0.3));
    CHECK(violation.measurement->source.name == "low");
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::Rule);
}

TEST_CASE("track width: a maximum, both failing, and routed arcs") {
    const qicad::Board board = parsed(segment(1, 2, 5, 2));
    const auto tooWide = only(checked(board, Check::TrackWidth, "(rule w (constraint track_width (max 0.15mm)))"));
    CHECK(near(tooWide.measurement->required, 0.15));
    CHECK(tooWide.measurement->maximum);
    // The minimum is what is reported, as of `hole_size`.
    const auto both = only(checked(board, Check::TrackWidth, "(rule w (constraint track_width (min 0.3mm) (max 0.1mm)))"));
    CHECK(near(both.measurement->required, 0.3));
    CHECK(!both.measurement->maximum);
    // An arc is marked at its start.
    const auto arc = only(checked(parsed(quarterArc(lowUuid, 0.1)), Check::TrackWidth, "(rule w (constraint track_width (min 0.15mm)))"));
    CHECK(arc.marker->xNanometres == 5'000'000);
    CHECK(arc.marker->yNanometres == 0);
    // Both a layer selector and a condition on the layer under test.
    CHECK(checked(board, Check::TrackWidth, "(rule w (layer \"B.Cu\") (constraint track_width (min 0.3mm)))").violations.empty());
    CHECK(checked(board, Check::TrackWidth, "(rule w (layer \"F.Cu\") (constraint track_width (min 0.3mm)))").violations.size() == 1);
    CHECK(checked(board, Check::TrackWidth, "(rule w (constraint track_width (min 0.3mm)) (condition \"L == 'B.Cu'\"))").violations.empty());
}

TEST_CASE("track width: a rule's severity decides, and exclusions apply") {
    const qicad::Board board = parsed(segment(1, 2, 5, 2));
    CHECK(only(checked(board, Check::TrackWidth, "(rule w (severity warning) (constraint track_width (min 0.3mm)))")).severity == qicad::Severity::Warning);
    CHECK(only(checked(board, Check::TrackWidth, "(rule w (severity exclusion) (constraint track_width (min 0.3mm)))")).exclusion.has_value());
    const auto first = only(checked(board, Check::TrackWidth, "(rule w (constraint track_width (min 0.3mm)))"));
    qicad::Environment environment;
    const qicad::CustomRules rules = rulesOf("(rule w (constraint track_width (min 0.3mm)))");
    drc::RuleSet set = board.designRules(environment, &rules);
    set.checks = {{Check::TrackWidth, qicad::Severity::Error}};
    set.exclusions.push_back(*drc::exclusion(first));
    auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    CHECK(only(*report).exclusion.has_value());
}

TEST_CASE("track segment length: by its centre line, only under a rule") {
    const qicad::Board board = parsed(segment(0, 0, 3, 4));
    CHECK(checked(board, Check::TrackSegmentLength).violations.empty());
    const auto tooShort = only(checked(board, Check::TrackSegmentLength, "(rule l (constraint track_segment_length (min 6mm)))"));
    CHECK(near(tooShort.measurement->measured, 5.0));
    CHECK(near(tooShort.measurement->required, 6.0));
    CHECK(!tooShort.measurement->maximum);
    CHECK(markerItems(tooShort) == (std::vector{lowUuid}));
    CHECK(tooShort.marker->xNanometres == 1'500'000);
    CHECK(tooShort.marker->yNanometres == 2'000'000);
    const auto tooLong = only(checked(board, Check::TrackSegmentLength, "(rule l (constraint track_segment_length (max 4mm)))"));
    CHECK(tooLong.measurement->maximum);
    // Exactly it passes either way.
    CHECK(checked(board, Check::TrackSegmentLength, "(rule l (constraint track_segment_length (min 5mm) (max 5mm)))").violations.empty());
}

TEST_CASE("track segment length: a routed arc's is along its curve") {
    const auto violation = only(checked(parsed(quarterArc()), Check::TrackSegmentLength, "(rule l (constraint track_segment_length (max 7mm)))"));
    CHECK(near(violation.measurement->measured, 5.0 * 3.14159265358979 / 2.0, 1e-4));
    CHECK(violation.marker->xNanometres == 5'000'000);
}

TEST_CASE("track angle: only under a rule, between tracks that end at one place") {
    // A right-angle turn is 90, whichever way round its segments are stored.
    const qicad::Board turn = parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 5, highUuid));
    CHECK(checked(turn, Check::TrackAngle).violations.empty());
    const auto violation = only(checked(turn, Check::TrackAngle, "(rule a (constraint track_angle (min 135)))"));
    CHECK(near(violation.measurement->measured, 90.0));
    CHECK(near(violation.measurement->required, 135.0));
    CHECK(!violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Degrees);
    CHECK(markerItems(violation) == (std::vector{lowUuid, highUuid}));
    CHECK(violation.marker->xNanometres == 5'000'000);
    CHECK(violation.marker->yNanometres == 0);
    CHECK(checked(turn, Check::TrackAngle, "(rule a (constraint track_angle (min 90)))").violations.empty());
    CHECK(only(checked(turn, Check::TrackAngle, "(rule a (constraint track_angle (max 45)))")).measurement->maximum);

    const qicad::Board reversed = parsed(segment(5, 0, 0, 0, highUuid) + segment(5, 5, 5, 0, lowUuid));
    CHECK(near(only(checked(reversed, Check::TrackAngle, "(rule a (constraint track_angle (min 135)))")).measurement->measured, 90.0));

    // Straight on is 180 and doubling back 0, and 135 exactly is no less than 135.
    CHECK(near(only(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 9, 0, highUuid)), Check::TrackAngle, "(rule a (constraint track_angle (max 170)))")).measurement->measured, 180.0));
    CHECK(near(only(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 1, 0, highUuid)), Check::TrackAngle, "(rule a (constraint track_angle (min 10)))")).measurement->measured, 0.0));
    CHECK(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 8, 3, highUuid)), Check::TrackAngle, "(rule a (constraint track_angle (min 135)))").violations.empty());
}

TEST_CASE("track angle: what does not meet has no angle, and what meets anywhere does") {
    const std::string rule = "(rule a (constraint track_angle (min 135)))";
    // Another net, another layer, and a gap.
    CHECK(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 5, highUuid, "VCC")), Check::TrackAngle, rule).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 5, highUuid, "GND", "B.Cu")), Check::TrackAngle, rule).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 1, 5, 5, highUuid)), Check::TrackAngle, rule).violations.empty());
    // A segment of no length has no direction, and lines along each other sharing no end have no one place.
    CHECK(checked(parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 0, highUuid)), Check::TrackAngle, rule).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 0, lowUuid) + segment(2, 0, 8, 0, highUuid)), Check::TrackAngle, rule).violations.empty());
    // One ending part way along another, or crossing it, each as it is stored, or back if the
    // place is its stored end; and inside one, an angle above 90 has 90 taken off it.
    const auto tee = only(checked(parsed(segment(0, 0, 10, 0, lowUuid) + segment(3, 0, 3, 5, highUuid)), Check::TrackAngle, rule));
    CHECK(near(tee.measurement->measured, 90.0));
    CHECK(tee.marker->xNanometres == 3'000'000);
    CHECK(tee.marker->yNanometres == 0);
    const std::string max = "(rule a (constraint track_angle (max 10)))";
    const auto crossing = only(checked(parsed(segment(0, 0, 10, 0, lowUuid) + segment(3, -1, 7, 3, highUuid)), Check::TrackAngle, max));
    CHECK(near(crossing.measurement->measured, 45.0));
    CHECK(crossing.marker->xNanometres == 4'000'000);
    CHECK(near(only(checked(parsed(segment(0, 0, 10, 0, lowUuid) + segment(7, 3, 3, -1, highUuid)), Check::TrackAngle, max)).measurement->measured, 45.0));
    CHECK(near(only(checked(parsed(segment(0, 0, 10, 0, lowUuid) + segment(3, 0, 0, 3, highUuid)), Check::TrackAngle, max)).measurement->measured, 45.0));
    CHECK(near(only(checked(parsed(segment(10, 0, 0, 0, lowUuid) + segment(0, 3, 3, 0, highUuid)), Check::TrackAngle, max)).measurement->measured, 45.0));
    // Not what is left of a half turn: 3 across and 4 up makes 126.87, so 36.87, and not 53.13.
    CHECK(near(only(checked(parsed(segment(0, 0, 10, 0, lowUuid) + segment(5, 0, 2, 4, highUuid)), Check::TrackAngle, max)).measurement->measured, 36.869898, 1e-5));
    // The same two ending together keep their angle above 90.
    CHECK(near(only(checked(parsed(segment(0, 0, 3, 0, lowUuid) + segment(3, 0, 6, 3, highUuid)), Check::TrackAngle, max)).measurement->measured, 135.0));
    // Exactly: an end a nanometre off the other's centre line does not meet it, on it does.
    CHECK(checked(parsed(segment(0, 0, 10, 10, lowUuid) + segment(5, 5.000001, 5, 9, highUuid)), Check::TrackAngle, max).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 10, lowUuid) + segment(5, 5, 5, 9, highUuid)), Check::TrackAngle, max).violations.size() == 1);
    // Three meeting are three angles.
    const qicad::Board three = parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 5, highUuid) + segment(5, 0, 5, -5, highestUuid));
    CHECK(checked(three, Check::TrackAngle, rule).violations.size() == 2);
    CHECK(checked(three, Check::TrackAngle, "(rule a (constraint track_angle (max 170)))").violations.size() == 1);
}

TEST_CASE("track angle: routed arcs have none, and rules may name both tracks") {
    const std::string rule = "(rule a (constraint track_angle (min 135)))";
    CHECK(checked(parsed(quarterArc() + segment(0, 5, 0, 9, highUuid)), Check::TrackAngle, rule).violations.empty());
    const qicad::Board turn = parsed(segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 5, highUuid, "GND"));
    CHECK(checked(turn, Check::TrackAngle, "(rule a (constraint track_angle (min 135)) (condition \"A.NetName == 'GND' && B.NetName == 'VCC'\"))").violations.empty());
    CHECK(checked(turn, Check::TrackAngle, "(rule a (constraint track_angle (min 135)) (condition \"A.NetName == 'GND' && B.NetName == 'GND'\"))").violations.size() == 1);
}

TEST_CASE("track angle: a meeting inside a pad is skipped") {
    const std::string rule = "(rule a (constraint track_angle (min 135)))";
    const std::string turn = segment(0, 0, 5, 0, lowUuid) + segment(5, 0, 5, 5, highUuid);
    CHECK(checked(parsed(turn + footprint(5, 0, pad("GND", "smd", "", "00000000-0000-0000-0000-00000000000d"))), Check::TrackAngle, rule).violations.empty());
    // In its hole, as much as on its copper.
    const std::string drilled = "(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 1) (layers \"*.Cu\") (net \"GND\") (uuid \"00000000-0000-0000-0000-00000000000d\"))";
    CHECK(checked(parsed(turn + footprint(5, 0, drilled)), Check::TrackAngle, rule).violations.empty());
    // A pad away from it, on another layer, or a via, leaves it.
    CHECK(checked(parsed(turn + footprint(8, 0, pad("GND", "smd", "", "00000000-0000-0000-0000-00000000000d"))), Check::TrackAngle, rule).violations.size() == 1);
    CHECK(checked(parsed(turn + footprint(5, 0, pad("GND", "smd", "", "00000000-0000-0000-0000-00000000000d", "\"B.Cu\""))), Check::TrackAngle, rule).violations.size() == 1);
    CHECK(checked(parsed(turn + via(5, 0, "GND", "00000000-0000-0000-0000-00000000000d")), Check::TrackAngle, rule).violations.size() == 1);
}

// --- text -----------------------------------------------------------------------------

TEST_CASE("text height: under a rule on any layer, or the project's limit on silkscreen") {
    const std::string small = "(font (size 0.5 0.6) (thickness 0.1))";
    const auto violation = only(checked(parsed(text(1, 2, "F.Cu", small)), Check::TextHeight, "(rule t (constraint text_height (min 0.8mm)))"));
    CHECK(violation.check == Check::TextHeight);
    CHECK(near(violation.measurement->measured, 0.5));
    CHECK(near(violation.measurement->required, 0.8));
    CHECK(markerItems(violation) == (std::vector{lowUuid}));
    CHECK(violation.marker->xNanometres == 1'000'000);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));
    CHECK(checked(parsed(text(1, 2, "Dwgs.User", small)), Check::TextHeight, "(rule t (constraint text_height (min 0.8mm)))").violations.size() == 1);
    CHECK(only(checked(parsed(text(1, 2, "F.Cu", small)), Check::TextHeight, "(rule t (constraint text_height (max 0.4mm)))")).measurement->maximum);

    const qicad::Project p = limited("min_text_height", 0.8);
    CHECK(checked(parsed(text(1, 2, "F.SilkS", small)), Check::TextHeight, "", &p).violations.size() == 1);
    CHECK(checked(parsed(text(1, 2, "B.SilkS", small)), Check::TextHeight, "", &p).violations.size() == 1);
    CHECK(checked(parsed(text(1, 2, "F.Cu", small)), Check::TextHeight, "", &p).violations.empty());
    // Nothing is required with neither, and a selected rule replaces the limit.
    CHECK(checked(parsed(text(1, 2, "F.SilkS", small)), Check::TextHeight).violations.empty());
    CHECK(checked(parsed(text(1, 2, "F.SilkS", small)), Check::TextHeight, "(rule t (constraint text_height (min 0.1mm)))", &p).violations.empty());
    CHECK(only(checked(parsed(text(1, 2, "F.SilkS", small)), Check::TextHeight, "", &p)).measurement->source.kind == drc::RequirementSource::Kind::Project);
}

TEST_CASE("text thickness: its pen as drawn, stated or not, and none for an outline face") {
    const std::string rule = "(rule t (constraint text_thickness (min 0.15mm)))";
    CHECK(near(only(checked(parsed(text(1, 2, "F.Cu", "(font (size 1 1) (thickness 0.1))")), Check::LineWidth, rule)).measurement->measured, 0.1));
    // With none stated, an eighth of its width, or a fifth if bold, and no more than a quarter.
    CHECK(near(only(checked(parsed(text(1, 2, "F.Cu", "(font (size 1 1))")), Check::LineWidth, rule)).measurement->measured, 0.125));
    CHECK(checked(parsed(text(1, 2, "F.Cu", "(font (size 1 1) bold)")), Check::LineWidth, rule).violations.empty());
    CHECK(near(only(checked(parsed(text(1, 2, "F.Cu", "(font (size 0.4 0.4) (thickness 0.3))")), Check::LineWidth, rule)).measurement->measured, 0.1));
    // The stroke faces have a pen.
    CHECK(checked(parsed(text(1, 2, "F.Cu", "(font (face \"KiCad Font\") (size 1 1) (thickness 0.1))")), Check::LineWidth, rule).violations.size() == 1);
    CHECK(checked(parsed(text(1, 2, "F.Cu", "(font (face \"Default Font\") (size 1 1) (thickness 0.1))")), Check::LineWidth, rule).violations.size() == 1);
    // A file of this version stores a bold stroke font's base width, and is drawn wider.
    auto bold = qicad::Board::parse(
        "(kicad_pcb (version 20260826) (layers (0 \"F.Cu\" signal)) (gr_text \"note\" (at 1 2) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1) (thickness 0.1) bold))))");
    REQUIRE_OK(bold);
    CHECK(near(only(checked(*bold, Check::LineWidth, "(rule t (constraint text_thickness (min 0.2mm)))")).measurement->measured, 0.16));

    const qicad::Project p = limited("min_text_thickness", 0.2);
    CHECK(checked(parsed(text(1, 2, "F.SilkS")), Check::LineWidth, "", &p).violations.size() == 1);
    CHECK(checked(parsed(text(1, 2, "F.Cu")), Check::LineWidth, "", &p).violations.empty());
}

TEST_CASE("text size: text boxes, footprint text and fields, and table cells take part") {
    const std::string rule = "(rule t (constraint text_height (min 2mm)))";
    const std::string box = "(gr_text_box \"note\" (start 1 1) (end 9 5) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))\n";
    CHECK(checked(parsed(box), Check::TextHeight, rule).violations.size() == 1);
    const std::string fpText = "(fp_text user \"note\" (at 1 1) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    const auto inFootprint = only(checked(parsed(footprint(10, 20, fpText)), Check::TextHeight, rule));
    CHECK(inFootprint.items.front().reference.child.has_value());
    // Placed by its footprint.
    CHECK(inFootprint.marker->xNanometres == 11'000'000);
    CHECK(inFootprint.marker->yNanometres == 21'000'000);
    const std::string field = "(property \"Note\" \"x\" (at 1 1) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(footprint(10, 20, field)), Check::TextHeight, rule).violations.size() == 1);
    const std::string table = "(table (column_count 1) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (column_widths 10) (row_heights 5) (cells "
                              "(table_cell \"note\" (start 4 2) (end 14 7) (span 1 1) (layer \"F.SilkS\") (uuid \"" + highUuid + "\") (effects (font (size 1 1))))))\n";
    const auto cell = only(checked(parsed(table), Check::TextHeight, rule));
    CHECK(cell.items.front().reference.cell == std::optional<std::size_t>(0));
    CHECK(markerItems(cell) == (std::vector{highUuid}));
    // A dimension's, at its start.
    const std::string dimension = "(dimension (type aligned) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (pts (xy 0 0) (xy 10 0)) (height 2) (gr_text \"10\" (at 5 2) (layer \"F.SilkS\") (effects (font (size 1 1)))) (format (units 2) (units_format 1) (precision 2)) (style (thickness 0.1) (arrow_length 1.27) (text_position_mode 0)))\n";
    const auto measured = only(checked(parsed(dimension), Check::TextHeight, rule));
    CHECK(measured.marker->xNanometres == 0);
    CHECK(markerItems(measured) == (std::vector{lowUuid}));
    // A barcode's is not among them.
    const std::string barcode = "(barcode (at 5 5) (layer \"F.SilkS\") (size 5 5) (text \"x\") (text_height 1) (type qr) (ecc_level M) (hide no) (knockout no) (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(barcode), Check::TextHeight, rule).violations.empty());
}

TEST_CASE("text size: neither hidden text nor text that shows nothing is measured") {
    const std::string rule = "(rule t (constraint text_height (min 2mm)))";
    const std::string hiddenUser = "(fp_text user \"note\" (at 1 1) (layer \"F.SilkS\") (hide yes) (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(footprint(10, 20, hiddenUser)), Check::TextHeight, rule).violations.empty());
    CHECK(checked(parsed("(gr_text \"\" (at 1 2) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))\n"), Check::TextHeight, rule)
              .violations.empty());
    // Spaces are something.
    CHECK(checked(parsed("(gr_text \"  \" (at 1 2) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))\n"), Check::LineWidth,
                  "(rule t (constraint text_thickness (min 0.5mm)))")
              .violations.size() == 1);
}

TEST_CASE("text size: a scaled footprint's text is measured as stored") {
    const std::string fpText = "(fp_text user \"note\" (at 1 1) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1) (thickness 0.1))))";
    const std::string scaled = "(footprint \"L:F\" (layer \"F.Cu\") (transform (translate 10 20) (rotate 0) (scale 2 3)) (uuid \"" + highestUuid + "\") " + fpText + ")\n";
    CHECK(near(only(checked(parsed(scaled), Check::TextHeight, "(rule t (constraint text_height (min 4mm)))")).measurement->measured, 1.0));
    CHECK(near(only(checked(parsed(scaled), Check::LineWidth, "(rule t (constraint text_thickness (min 0.3mm)))")).measurement->measured, 0.1));
}

TEST_CASE("text thickness: a face of outlines is tested by thinning its glyphs") {
    const auto inFace = [](const std::string& shown, const std::string& layer = "F.Cu") {
        return parsed("(gr_text \"" + shown + "\" (at 1 2) (layer \"" + layer + "\") (uuid \"" + lowUuid + "\") (effects (font (face \"QiCad Test\") (size 2 2))))\n");
    };
    const auto rule = [](const std::string& minimum) { return "(rule t (constraint text_thickness (min " + minimum + ")))"; };
    // An outline face's em is 1.4 times the size, here 2.8 mm, so A's box is 1.4 by 1.96 mm: well within that
    // nothing changes much.  Thinned and thickened again with square corners, it loses a triangle of
    // (sqrt(2) - 1)^2 r^2 at each corner, r half the minimum: 9.0% of it at 1.2 mm, and at 1.3 mm 10.6%, too much.
    CHECK(checkedIn(inFace("A"), Check::LineWidth, rule("0.5mm"), testFaces).violations.empty());
    CHECK(checkedIn(inFace("A"), Check::LineWidth, rule("1.2mm"), testFaces).violations.empty());
    const auto tooThin = only(checkedIn(inFace("A"), Check::LineWidth, rule("1.3mm"), testFaces));
    // There is no one width to say it is, so it says nothing it did not measure, only what required it.
    CHECK(!tooThin.measurement);
    CHECK((tooThin.source == drc::RequirementSource{drc::RequirementSource::Kind::Rule, "t"}));
    CHECK(markerItems(tooThin) == (std::vector{lowUuid}));
    CHECK(tooThin.marker->xNanometres == 1'000'000);
    // Each glyph is tested alone.  At an em of 1 mm, A's box (0.5 by 0.7) and B's (0.6 by 0.7) lose only
    // their corners, 4 (sqrt(2) - 1)^2 r^2 apiece: at 0.46 mm, 10.4% of A, though 8.6% of B and 9.4% of the two.
    const auto small = parsed("(gr_text \"AB\" (at 1 2) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (face \"QiCad Test\") (size 0.714286 0.714286))))\n");
    CHECK(checkedIn(small, Check::LineWidth, rule("0.46mm"), testFaces).violations.size() == 1);
    const auto onlyB = parsed("(gr_text \"B\" (at 1 2) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (face \"QiCad Test\") (size 0.714286 0.714286))))\n");
    CHECK(checkedIn(onlyB, Check::LineWidth, rule("0.46mm"), testFaces).violations.empty());
    // O is a ring, whose stroke goes before its box would.
    CHECK(checkedIn(inFace("O"), Check::LineWidth, rule("0.01mm"), testFaces).violations.empty());
    CHECK(checkedIn(inFace("O"), Check::LineWidth, rule("1mm"), testFaces).violations.size() == 1);
    // Only a minimum: no pen to be too wide, and nothing to thin with a text of no glyphs.
    CHECK(checkedIn(inFace("A"), Check::LineWidth, "(rule t (constraint text_thickness (max 0.001mm)))", testFaces).violations.empty());
    CHECK(checkedIn(inFace(""), Check::LineWidth, rule("1.3mm"), testFaces).violations.empty());
    // Its height is measured as any other's.
    CHECK(near(only(checkedIn(inFace("A"), Check::TextHeight, "(rule t (constraint text_height (min 3mm)))", testFaces)).measurement->measured, 2.0));
    // The project's limit too, on silkscreen.
    qicad::Environment limitedFaces = testFaces;
    const qicad::Project p = limited("min_text_thickness", 1.3);
    limitedFaces.project = &p;
    drc::RuleSet set = inFace("A", "F.SilkS").designRules(limitedFaces, nullptr);
    set.checks = {{Check::LineWidth, qicad::Severity::Error}};
    auto report = inFace("A", "F.SilkS").checkDesignRulesAndWait(std::move(set), limitedFaces);
    REQUIRE_OK(report);
    CHECK(report->violations.size() == 1);
}

TEST_CASE("text thickness: a glyph fails as soon as thinning splits it, though thickening would join it again") {
    // Two 1 mm squares overlapping by 0.08 mm at a corner: a neck 0.113 mm across, between two notches
    // facing each other.
    using qicad::geo::BRep2d;
    BRep2d glyph;
    auto& loop = glyph.loops.emplace_back();
    const std::vector<qicad::Point2d> corners{{0, 0}, {1, 0}, {1, 0.92}, {1.92, 0.92}, {1.92, 1.92}, {0.92, 1.92}, {0.92, 1}, {0, 1}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        loop.edges.emplace_back(qicad::geo::Line2d{corners[i], corners[(i + 1) % corners.size()]});
    }
    CHECK(!qicad::detail::glyphTooThin(glyph, 0.1));
    // Thinned by 0.06 mm it is in two, and that fails it, though thickened again as far, square or
    // round, the two are one.
    CHECK(qicad::detail::glyphTooThin(glyph, 0.12));
    const BRep2d thinned = glyph.expanded(-0.06, BRep2d::Join::square);
    CHECK(thinned.loops.size() == 2);
    CHECK(thinned.expanded(0.06, BRep2d::Join::square).loops.size() == 1);
    CHECK(glyph.expanded(-0.06).expanded(0.06).loops.size() == 1);
}

TEST_CASE("text thickness: a face that cannot be drawn is said so") {
    const qicad::Board board = parsed("(gr_text \"A\" (at 1 2) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (face \"No Such Face\") (size 2 2))))\n");
    const auto report = checkedIn(board, Check::LineWidth, "(rule t (constraint text_thickness (min 0.5mm)))", testFaces);
    CHECK(report.violations.empty());
    CHECK(std::ranges::any_of(report.warnings, [](const qicad::Error& warning) { return warning.message.find("No Such Face") != std::string::npos; }));
}

// --- what is not allowed --------------------------------------------------------------

TEST_CASE("disallow: a rule names items by their kinds") {
    const std::string hole = "(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\") (uuid \"" + highUuid + "\"))";
    const auto reports = [&](const std::string& kinds, const std::string& body) {
        return checked(parsed(body), Check::ItemsNotAllowed, "(rule d (constraint disallow " + kinds + "))").violations.size();
    };
    CHECK(reports("track", segment(0, 0, 5, 0)) == 1);
    CHECK(reports("track", quarterArc()) == 1);
    CHECK(reports("via", segment(0, 0, 5, 0)) == 0);
    CHECK(reports("via", via(0, 0)) == 1);
    CHECK(reports("through_via", via(0, 0)) == 1);
    CHECK(reports("blind_via", via(0, 0)) == 0);
    CHECK(reports("blind_via", via(0, 0, "GND", lowUuid, "blind")) == 1);
    CHECK(reports("micro_via", via(0, 0, "GND", lowUuid, "micro")) == 1);
    CHECK(reports("buried_via", via(0, 0, "GND", lowUuid, "buried")) == 1);
    CHECK(reports("via", via(0, 0, "GND", lowUuid, "micro")) == 1);
    CHECK(reports("pad", footprint(0, 0, pad())) == 1);
    CHECK(reports("hole", footprint(0, 0, pad())) == 0);
    CHECK(reports("hole", footprint(0, 0, hole)) == 1);
    CHECK(reports("hole", via(0, 0)) == 1);
    CHECK(reports("zone", filledZone(0, 0, 5, 5)) == 1);
    CHECK(reports("zone", keepout(0, 0, 5, 5, allAllowed)) == 0);
    CHECK(reports("text", text(1, 2, "F.SilkS")) == 1);
    CHECK(reports("graphic", text(1, 2, "F.SilkS")) == 0);
    CHECK(reports("graphic", "(gr_line (start 0 0) (end 5 0) (stroke (width 0.2) (type solid)) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\"))\n") == 1);
    CHECK(reports("footprint", footprint(0, 0, "")) == 1);
    // One result for an item's ordinary kind, whichever name it, and one apart for its hole.
    CHECK(reports("via through_via", via(0, 0)) == 1);
    CHECK(reports("via through_via hole", via(0, 0)) == 2);
    CHECK(reports("pad hole", footprint(0, 0, hole)) == 2);
    CHECK(reports("pad hole", footprint(0, 0, pad())) == 1);
    // A teardrop is a track.
    const std::string teardrop = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (attr (teardrop (type padvia))) (polygon " + polygon(0, 0, 5, 5) + "))\n";
    CHECK(reports("track", teardrop) == 1);
    CHECK(reports("zone", teardrop) == 0);
}

TEST_CASE("disallow: what a rule's result says") {
    const auto violation = only(checked(parsed(via(1, 2)), Check::ItemsNotAllowed, "(rule d (constraint disallow via))"));
    CHECK(markerItems(violation) == (std::vector{lowUuid}));
    CHECK(violation.marker->xNanometres == 1'000'000);
    CHECK(!violation.measurement);
    CHECK((violation.source == drc::RequirementSource{drc::RequirementSource::Kind::Rule, "d"}));
    REQUIRE(std::holds_alternative<drc::DisallowedKind>(violation.detail));
    CHECK(std::get<drc::DisallowedKind>(violation.detail).kind == ItemKind::Via);
    // Named by its hole, it is its hole that is at fault.
    CHECK(std::holds_alternative<drc::Hole>(only(checked(parsed(via(1, 2)), Check::ItemsNotAllowed, "(rule d (constraint disallow hole))")).items.front().part));
    // A routed arc's stored position is its centre.
    const auto arc = only(checked(parsed(quarterArc()), Check::ItemsNotAllowed, "(rule d (constraint disallow track))"));
    CHECK(std::abs(arc.marker->xNanometres) < 10);
    CHECK(std::abs(arc.marker->yNanometres) < 10);
    const auto zone = only(checked(parsed(filledZone(3, 4, 5, 5)), Check::ItemsNotAllowed, "(rule d (constraint disallow zone))"));
    // A zone's is its first outline corner, and a footprint's its own.
    CHECK(zone.marker->xNanometres == 3'000'000);
    CHECK(zone.marker->yNanometres == 4'000'000);
    const auto placed = only(checked(parsed(footprint(7, 8, "")), Check::ItemsNotAllowed, "(rule d (constraint disallow footprint))"));
    CHECK(placed.marker->xNanometres == 7'000'000);
    CHECK(markerItems(placed) == (std::vector{highestUuid}));
    CHECK(placed.items.front().reference == (ItemReference{0, std::nullopt}));
}

TEST_CASE("disallow: a rule's condition and layer select items, and a severity decides") {
    const std::string body = via(0, 0, "GND", lowUuid) + via(5, 0, "VCC", highUuid);
    CHECK(markerItems(only(checked(parsed(body), Check::ItemsNotAllowed, "(rule d (constraint disallow via) (condition \"A.NetName == 'VCC'\"))"))) == (std::vector{highUuid}));
    const std::string layered = segment(0, 0, 5, 0, lowUuid) + segment(0, 1, 5, 1, highUuid, "GND", "B.Cu");
    CHECK(markerItems(only(checked(parsed(layered), Check::ItemsNotAllowed, "(rule d (layer \"B.Cu\") (constraint disallow track))"))) == (std::vector{highUuid}));
    // A through via is on B.Cu among others.
    CHECK(checked(parsed(via(0, 0)), Check::ItemsNotAllowed, "(rule d (layer \"B.Cu\") (constraint disallow via))").violations.size() == 1);
    CHECK(checked(parsed(via(0, 0)), Check::ItemsNotAllowed, "(rule d (layer \"F.SilkS\") (constraint disallow via))").violations.empty());
    // Text on a layer that is not copper.
    CHECK(checked(parsed(text(0, 0, "F.SilkS") + text(5, 0, "B.SilkS", "(font (size 1 1))", highUuid)), Check::ItemsNotAllowed, "(rule d (layer \"F.SilkS\") (constraint disallow text))").violations.size() == 1);
    CHECK(only(checked(parsed(via(0, 0)), Check::ItemsNotAllowed, "(rule d (severity warning) (constraint disallow via))")).severity == qicad::Severity::Warning);
    // A rule listing something else says nothing of it, and the last one listing it is taken.
    CHECK(only(checked(parsed(via(0, 0)), Check::ItemsNotAllowed, "(rule d (severity warning) (constraint disallow via)) (rule e (constraint disallow track))")).severity == qicad::Severity::Warning);
    CHECK(only(checked(parsed(via(0, 0)), Check::ItemsNotAllowed, "(rule d (severity warning) (constraint disallow via)) (rule e (constraint disallow via))")).severity == qicad::Severity::Error);
}

TEST_CASE("disallow: an item's hole is decided apart from it") {
    const auto report = checked(parsed(via(1, 2)), Check::ItemsNotAllowed, "(rule d (severity warning) (constraint disallow via)) (rule e (constraint disallow hole))");
    REQUIRE(report.violations.size() == 2);
    for (const auto& violation : report.violations) {
        const bool ofHole = std::holds_alternative<drc::Hole>(violation.items.front().part);
        CHECK(std::get<drc::DisallowedKind>(violation.detail).kind == (ofHole ? ItemKind::Hole : ItemKind::Via));
        CHECK(violation.severity == (ofHole ? qicad::Severity::Error : qicad::Severity::Warning));
    }
}

TEST_CASE("disallow: hidden text is as much a subject, and what cannot be told is warned of") {
    const std::string hidden = "(fp_text user \"note\" (at 1 1) (layer \"F.SilkS\") (hide yes) (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    const auto ofHidden = checked(parsed(footprint(10, 20, hidden)), Check::ItemsNotAllowed, "(rule d (constraint disallow text) (condition \"A.Layer == 'F.SilkS'\"))");
    CHECK(markerItems(only(ofHidden)) == (std::vector{lowUuid}));
    CHECK(checked(parsed(footprint(10, 20, hidden)), Check::AssertionFailure, "(rule a (constraint assertion \"A.Type == 'None'\") (condition \"A.Layer == 'F.SilkS'\"))").violations.size() == 1);
    const auto report = checked(parsed(via(0, 0)), Check::ItemsNotAllowed, "(rule d (constraint disallow via) (condition \"A.intersectsArea('K')\"))");
    CHECK(report.violations.empty());
    CHECK(std::ranges::any_of(report.warnings, [](const qicad::Error& warning) { return warning.message.find("intersectsarea") != std::string::npos; }));
}

TEST_CASE("keepout: what it does not allow, on its layers, by what the item has there") {
    const std::string area = keepout(0, 0, 10, 10, "(tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints allowed)");
    const auto violation = only(checked(parsed(area + segment(5, 5, 15, 5, lowUuid)), Check::ItemsNotAllowed));
    // The offending item alone, with no keepout, though a person is told which.
    CHECK(markerItems(violation) == (std::vector{lowUuid}));
    CHECK(violation.items.size() == 2);
    CHECK(violation.items[1].uuid.str() == highUuid);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));
    CHECK(violation.locations.front().region.has_value());
    CHECK(std::get<drc::DisallowedKind>(violation.detail).kind == ItemKind::Track);
    // The least point on the grid of where they overlap: the tip of the track's round end.
    CHECK(violation.marker->xNanometres == 4'900'000);
    CHECK(violation.marker->yNanometres == 5'000'000);
    // Another layer, or apart.
    CHECK(checked(parsed(area + segment(5, 5, 15, 5, lowUuid, "GND", "B.Cu")), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(area + segment(11, 5, 15, 5, lowUuid)), Check::ItemsNotAllowed).violations.empty());
    // Allowed, it says nothing.
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed) + segment(5, 5, 15, 5, lowUuid)), Check::ItemsNotAllowed).violations.empty());
    // A body touching its exact outline meets it, at no clearance, as a little further off does not.
    const auto touching = only(checked(parsed(area + segment(10.1, 5, 15, 5, lowUuid)), Check::ItemsNotAllowed));
    CHECK(touching.marker->xNanometres == 10'000'000);
    CHECK(touching.marker->yNanometres == 5'000'000);
    CHECK(checked(parsed(area + segment(10.11, 5, 15, 5, lowUuid)), Check::ItemsNotAllowed).violations.empty());
    // A via or pad is compared with the outline drawn in by the epsilon: touching it, or in it by
    // no more than that, it is not in it.
    const std::string noVias = keepout(0, 0, 10, 10, "(vias not_allowed)");
    CHECK(checked(parsed(noVias + via(10.3, 5)), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(noVias + via(10.2997, 5)), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(noVias + via(10.29, 5)), Check::ItemsNotAllowed).violations.size() == 1);
    CHECK(checked(parsed(area + footprint(10.5, 5, pad())), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(area + footprint(10.49, 5, pad())), Check::ItemsNotAllowed).violations.size() == 1);

    CHECK(std::get<drc::DisallowedKind>(only(checked(parsed(area + via(5, 5, "GND", lowUuid)), Check::ItemsNotAllowed)).detail).kind == ItemKind::Via);
    // A pad, on a layer it has.
    CHECK(std::get<drc::DisallowedKind>(only(checked(parsed(area + footprint(5, 5, pad())), Check::ItemsNotAllowed)).detail).kind == ItemKind::Pad);
    CHECK(checked(parsed(area + footprint(5, 5, pad("GND", "smd", "", highUuid, "\"B.Cu\""))), Check::ItemsNotAllowed).violations.empty());
    // A fill, by what is stored, though filling leaves none.
    CHECK(std::get<drc::DisallowedKind>(only(checked(parsed(area + filledZone(5, 5, 15, 15)), Check::ItemsNotAllowed)).detail).kind == ItemKind::Zone);
    CHECK(checked(parsed(area + "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(5, 5, 15, 15) + "))\n"), Check::ItemsNotAllowed).violations.empty());
}

TEST_CASE("keepout: a fill is not in it for touching its outline, or by less than the epsilon") {
    const std::string area = keepout(0, 0, 10, 10, "(copperpour not_allowed)");
    CHECK(checked(parsed(area + filledZone(10, 0, 20, 10)), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(area + filledZone(9.9997, 0, 20, 10)), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(area + filledZone(9.99, 0, 20, 10)), Check::ItemsNotAllowed).violations.size() == 1);
}

TEST_CASE("keepout: a teardrop's fill answers to what it says of tracks") {
    const std::string points = polygon(5, 5, 15, 15);
    const std::string teardrop = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (attr (teardrop (type padvia))) (polygon " + points + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + points + "))\n";
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed) + teardrop), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(keepout(0, 0, 10, 10, "(tracks allowed) (copperpour not_allowed)") + teardrop), Check::ItemsNotAllowed).violations.empty());
    CHECK(std::get<drc::DisallowedKind>(only(checked(parsed(keepout(0, 0, 10, 10, "(tracks not_allowed) (copperpour allowed)") + teardrop), Check::ItemsNotAllowed)).detail).kind == ItemKind::Track);
}

TEST_CASE("keepout: a through via on each of its layers, with or without a land") {
    const std::string area = keepout(0, 0, 10, 10, "(vias not_allowed)", "(layers \"F.Cu\" \"B.Cu\" \"In1.Cu\")");
    CHECK(checked(parsed(area + via(5, 5)), Check::ItemsNotAllowed).violations.size() == 3);
    CHECK(checked(parsed(keepout(0, 0, 10, 10, "(vias not_allowed)", "(layers \"*.Cu\")") + via(5, 5)), Check::ItemsNotAllowed).violations.size() == 3);
    CHECK(checked(parsed(keepout(0, 0, 10, 10, "(vias not_allowed)", "(layers \"F&B.Cu\")") + via(5, 5)), Check::ItemsNotAllowed).violations.size() == 2);
    CHECK(checked(parsed(keepout(0, 0, 10, 10, "(vias not_allowed)", "(layer \"In1.Cu\")") + "(via (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (remove_unused_layers yes) (net \"GND\") (uuid \"" + lowUuid + "\"))\n"), Check::ItemsNotAllowed).violations.size() == 1);
}

TEST_CASE("keepout: a footprint by what it has on the layer tested") {
    const std::string area = keepout(0, 0, 10, 10, "(footprints not_allowed)", "(layers \"F.Cu\" \"B.Cu\")");
    const auto courtyard = [](double half, const std::string& layer) {
        return "(fp_rect (start " + number(-half) + " " + number(-half) + ") (end " + number(half) + " " + number(half) + ") (stroke (width 0.05) (type solid)) (fill no) (layer \"" + layer + "\") (uuid \"" + lowUuid + "\"))";
    };
    // On copper, its pad, with its courtyard counting for nothing.
    const auto violation = only(checked(parsed(area + footprint(10, 5, pad())), Check::ItemsNotAllowed));
    CHECK(std::get<drc::DisallowedKind>(violation.detail).kind == ItemKind::Footprint);
    CHECK(markerItems(violation) == (std::vector{highestUuid}));
    CHECK(checked(parsed(area + footprint(12, 5, pad() + courtyard(4, "F.CrtYd"))), Check::ItemsNotAllowed).violations.empty());
    // Whichever side it is on, as long as it has something on the layer: a pad on B.Cu of one on the front.
    CHECK(checked(parsed(keepout(0, 0, 10, 10, "(footprints not_allowed)", "(layer \"B.Cu\")") + footprint(5, 5, pad("GND", "smd", "", highUuid, "\"B.Cu\""))), Check::ItemsNotAllowed).violations.size() == 1);
    CHECK(checked(parsed(keepout(0, 0, 10, 10, "(footprints not_allowed)", "(layer \"B.Cu\")") + footprint(5, 5, pad())), Check::ItemsNotAllowed).violations.empty());
    // Its graphics and barcodes, not its text.
    const std::string graphic = "(fp_rect (start -1 -1) (end 1 1) (stroke (width 0.05) (type solid)) (fill no) (layer \"F.Cu\") (uuid \"" + lowUuid + "\"))";
    CHECK(checked(parsed(area + footprint(5, 5, graphic)), Check::ItemsNotAllowed).violations.size() == 1);
    const std::string note = "(fp_text user \"note\" (at 0 0) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(area + footprint(5, 5, note)), Check::ItemsNotAllowed).violations.empty());
    // One result for it against a keepout, on the first layer it meets it: the layers are a gate.
    const std::string through = "(pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 1) (layers \"*.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))";
    const auto once = only(checked(parsed(area + footprint(5, 5, through)), Check::ItemsNotAllowed));
    CHECK(once.locations.front().layer == std::optional<std::string>("F.Cu"));
    // On a courtyard layer, its courtyard, whatever its pad does.
    const std::string onCourtyard = keepout(0, 0, 10, 10, "(footprints not_allowed)", "(layer \"F.CrtYd\")");
    CHECK(checked(parsed(onCourtyard + footprint(12, 5, pad() + courtyard(4, "F.CrtYd"))), Check::ItemsNotAllowed).violations.size() == 1);
    CHECK(checked(parsed(onCourtyard + footprint(12, 5, pad() + courtyard(1, "F.CrtYd"))), Check::ItemsNotAllowed).violations.empty());
    CHECK(checked(parsed(onCourtyard + footprint(5, 5, pad())), Check::ItemsNotAllowed).violations.empty());
}

TEST_CASE("keepout: one in a footprint is no bar to the footprint, but is to what it holds") {
    const std::string held = "(zone (layer \"F.Cu\") (uuid \"" + highUuid + "\") (name \"K\") (keepout (tracks not_allowed) (pads not_allowed) (footprints not_allowed)) (polygon " + polygon(3, 3, 7, 7) + "))";
    const auto report = checked(parsed(footprint(5, 5, pad("GND", "smd", "", lowUuid) + held) + segment(5, 5, 15, 5, "00000000-0000-0000-0000-00000000000d")), Check::ItemsNotAllowed);
    REQUIRE(report.violations.size() == 2);
    std::vector<ItemKind> kinds;
    for (const auto& violation : report.violations) {
        kinds.push_back(std::get<drc::DisallowedKind>(violation.detail).kind);
    }
    CHECK(std::ranges::count(kinds, ItemKind::Track) == 1);
    CHECK(std::ranges::count(kinds, ItemKind::Pad) == 1);
    // Another footprint is barred by it.
    const std::string other = "(footprint \"L:G\" (layer \"F.Cu\") (at 4 4) (uuid \"00000000-0000-0000-0000-00000000000e\") " + pad("GND", "smd", "", "00000000-0000-0000-0000-00000000000f") + ")\n";
    const std::string footprintsOnly = "(zone (layer \"F.Cu\") (uuid \"" + highUuid + "\") (name \"K\") (keepout (footprints not_allowed)) (polygon " + polygon(3, 3, 7, 7) + "))";
    const auto barred = only(checked(parsed(footprint(5, 5, pad("GND", "smd", "", lowUuid) + footprintsOnly) + other), Check::ItemsNotAllowed));
    CHECK(markerItems(barred) == (std::vector<std::string>{"00000000-0000-0000-0000-00000000000e"}));
}

TEST_CASE("keepout: a rule's result and a keepout's are two findings, with markers of their own") {
    const std::string area = keepout(0, 0, 10, 10, "(tracks not_allowed)");
    const auto report = checked(parsed(area + segment(5, 5, 15, 5, lowUuid)), Check::ItemsNotAllowed, "(rule d (constraint disallow track))");
    CHECK(report.violations.size() == 2);
}

// --- assertions -----------------------------------------------------------------------

TEST_CASE("assertion: reports the items a rule selects that it does not hold of") {
    const std::string body = segment(1, 2, 5, 2, lowUuid) + segment(1, 4, 5, 4, highUuid, "VCC");
    const auto violation = only(checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"A.NetName == 'GND'\") (condition \"A.Type == 'Track'\"))"));
    CHECK(markerItems(violation) == (std::vector{highUuid}));
    CHECK(violation.marker->xNanometres == 1'000'000);
    CHECK(violation.marker->yNanometres == 4'000'000);
    CHECK(!violation.measurement);
    REQUIRE(std::holds_alternative<drc::FailedAssertion>(violation.detail));
    CHECK(std::get<drc::FailedAssertion>(violation.detail).expression == "A.NetName == 'GND'");
    // Not selected, it is not asked; true, it passes; and nothing is asked with no rule.
    CHECK(checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"A.NetName == 'GND'\") (condition \"A.NetName == 'GND'\"))").violations.empty());
    CHECK(checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"A.Type == 'Track'\"))").violations.empty());
    CHECK(checked(parsed(body), Check::AssertionFailure).violations.empty());
    // An empty one holds of anything.
    CHECK(checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"\"))").violations.empty());
}

TEST_CASE("assertion: takes in every item, on any layer, and a footprint") {
    const std::string rule = "(rule a (constraint assertion \"A.Type == 'None'\"))";
    CHECK(checked(parsed(text(1, 2, "F.SilkS")), Check::AssertionFailure, rule).violations.size() == 1);
    CHECK(checked(parsed("(gr_line (start 0 0) (end 5 0) (stroke (width 0.2) (type solid)) (layer \"Dwgs.User\") (uuid \"" + lowUuid + "\"))\n"), Check::AssertionFailure, rule).violations.size() == 1);
    const auto placed = only(checked(parsed(footprint(7, 8, "")), Check::AssertionFailure, "(rule a (constraint assertion \"A.Library_Link == 'L:G'\") (condition \"A.Type == 'Footprint'\"))"));
    CHECK(placed.marker->xNanometres == 7'000'000);
    CHECK(checked(parsed(footprint(7, 8, "")), Check::AssertionFailure, "(rule a (constraint assertion \"A.Library_Link == 'L:F'\") (condition \"A.Type == 'Footprint'\"))").violations.empty());
    // A rule area is among them, on a board or in a footprint, on the layers it names.
    const auto area = only(checked(parsed(keepout(3, 4, 10, 10, allAllowed)), Check::AssertionFailure, rule));
    CHECK(markerItems(area) == (std::vector{highUuid}));
    CHECK(area.marker->xNanometres == 3'000'000);
    CHECK(area.marker->yNanometres == 4'000'000);
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed)), Check::AssertionFailure, "(rule a (constraint assertion \"A.Type == 'Zone'\"))").violations.empty());
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed)), Check::AssertionFailure, "(rule a (layer \"B.Cu\") (constraint assertion \"A.Type == 'None'\"))").violations.empty());
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed)), Check::AssertionFailure, "(rule a (layer \"F.Cu\") (constraint assertion \"A.Type == 'None'\"))").violations.size() == 1);
    // A property an item does not have fails it, as nothing else selects by type.
    CHECK(checked(parsed(segment(0, 0, 5, 0)), Check::AssertionFailure, "(rule a (constraint assertion \"A.Via_Type == 'Through'\"))").violations.size() == 1);
    // A rule's `disallow` still has nothing to say of rule areas, and nor do they interfere with copper.
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed)), Check::ItemsNotAllowed, "(rule d (constraint disallow zone text))").violations.empty());
    const qicad::CustomRules everything = rulesOf(rule);
    CHECK(checked(parsed(keepout(0, 0, 10, 10, allAllowed) + segment(5, 5, 15, 5, lowUuid) + segment(5, 5.3, 15, 5.3, highestUuid, "VCC")), std::vector<Check>{Check::ShortingItems}, &everything).violations.empty());
}

TEST_CASE("assertion: each rule's on one item is a failure of its own, once") {
    const auto report = checked(parsed(via(0, 0)), Check::AssertionFailure, "(rule a (constraint assertion \"A.NetName == 'VCC'\")) (rule b (constraint assertion \"A.NetName == 'SIG'\"))");
    CHECK(report.violations.size() == 2);
    // A condition on the layer under test holds on one of its layers.
    CHECK(checked(parsed(via(0, 0)), Check::AssertionFailure, "(rule a (constraint assertion \"L == 'F.Cu'\"))").violations.size() == 1);
    CHECK(checked(parsed(via(0, 0)), Check::AssertionFailure, "(rule a (layer \"B.Cu\") (constraint assertion \"L == 'B.Cu'\"))").violations.empty());
    CHECK(only(checked(parsed(via(0, 0)), Check::AssertionFailure, "(rule a (severity warning) (constraint assertion \"A.NetName == 'VCC'\"))")).severity == qicad::Severity::Warning);
}

TEST_CASE("assertion: one that calls what cannot be evaluated is not tested, and says so") {
    const std::string body = segment(1, 2, 5, 2);
    const auto report = checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"A.intersectsArea('K')\"))");
    CHECK(report.violations.empty());
    // It names the assertion and the function, and neither passes nor fails it.
    CHECK(std::ranges::any_of(report.warnings, [](const qicad::Error& warning) { return warning.message.find("A.intersectsArea('K')") != std::string::npos && warning.message.find("intersectsarea()") != std::string::npos; }));
    CHECK(std::ranges::find(report.skipped, drc::SkippedCheck{Check::AssertionFailure, drc::Unavailability::NeedsGeneratedData}) != report.skipped.end());
    // Nor does one whose rule selects by such a function fail, which it might be false of.
    const auto selecting = checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"A.NetName == 'VCC'\") (condition \"A.intersectsArea('K')\"))");
    CHECK(selecting.violations.empty());
    CHECK(std::ranges::find(selecting.skipped, drc::SkippedCheck{Check::AssertionFailure, drc::Unavailability::NeedsGeneratedData}) != selecting.skipped.end());
    CHECK(std::ranges::any_of(selecting.warnings, [](const qicad::Error& warning) { return warning.message.find("A.NetName == 'VCC'") != std::string::npos; }));
    // Others still run, so the check as a whole does.
    const auto both = checked(parsed(body), Check::AssertionFailure, "(rule a (constraint assertion \"A.intersectsArea('K')\")) (rule b (constraint assertion \"A.NetName == 'VCC'\"))");
    CHECK(both.violations.size() == 1);
    CHECK(both.skipped.empty());
}

// --- dangling vias --------------------------------------------------------------------

TEST_CASE("via dangling: one connected on no layer, or on one") {
    const auto alone = only(checked(parsed(via(5, 5)), Check::ViaDangling));
    CHECK(alone.check == Check::ViaDangling);
    CHECK(markerItems(alone) == (std::vector{lowUuid}));
    CHECK(alone.marker->xNanometres == 5'000'000);
    CHECK(!alone.measurement);
    const std::string front = segment(5, 5, 10, 5, highUuid);
    CHECK(checked(parsed(via(5, 5) + front), Check::ViaDangling).violations.size() == 1);
    // On two it is connected, though both on no more than a track each.
    const std::string back = segment(5, 5, 10, 5, highestUuid, "GND", "B.Cu");
    CHECK(checked(parsed(via(5, 5) + front + back), Check::ViaDangling).violations.empty());
    // A routed arc connects too.
    const std::string arc = "(arc (start 5 5) (mid 6 6) (end 7 5) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(via(5, 5) + arc + back), Check::ViaDangling).violations.empty());
    // Copper of another named net is a short, and connects it as far as dangling goes.
    CHECK(checked(parsed(via(5, 5) + segment(5, 5, 10, 5, highUuid, "VCC") + back), Check::ViaDangling).violations.empty());
    // Two tracks on one layer are one layer.
    CHECK(checked(parsed(via(5, 5) + front + segment(5, 5, 5, 10, highestUuid)), Check::ViaDangling).violations.size() == 1);
}

TEST_CASE("via dangling: lands and fills connect, touching being enough") {
    const std::string back = segment(5, 5, 10, 5, highUuid, "GND", "B.Cu");
    CHECK(checked(parsed(via(5, 5) + back + footprint(5, 5, pad("GND", "smd", "", "00000000-0000-0000-0000-00000000000d"))), Check::ViaDangling).violations.empty());
    CHECK(checked(parsed(via(5, 5) + back + filledZone(0, 0, 10, 10)), Check::ViaDangling).violations.empty());
    // A short connects a via that is not free to a land or fill of another net; a free via only
    // to a track, routed arc, graphic or via not free, as neither a land nor a fill could take its net.
    const std::string otherPad = footprint(5, 5, pad("VCC", "smd", "", "00000000-0000-0000-0000-00000000000d"));
    CHECK(checked(parsed(via(5, 5) + back + otherPad), Check::ViaDangling).violations.empty());
    CHECK(checked(parsed(via(5, 5) + back + filledZone(0, 0, 10, 10, "VCC")), Check::ViaDangling).violations.empty());
    const std::string free = via(5, 5, "GND", lowUuid, "(free yes)");
    CHECK(checked(parsed(free + back + otherPad), Check::ViaDangling).violations.size() == 1);
    CHECK(checked(parsed(free + back + filledZone(0, 0, 10, 10, "VCC")), Check::ViaDangling).violations.size() == 1);
    CHECK(checked(parsed(free + back + segment(5, 5, 10, 5, "00000000-0000-0000-0000-00000000000e", "VCC")), Check::ViaDangling).violations.empty());
    // Another via on one layer in common.
    const std::string buried = "(via blind (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\") (uuid \"" + highestUuid + "\"))\n";
    const std::string other = "(via blind (at 5 5) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const std::string onFront = segment(5, 5, 10, 5, "00000000-0000-0000-0000-00000000000d");
    const std::string onBack = segment(5, 5, 10, 5, "00000000-0000-0000-0000-00000000000e", "GND", "B.Cu");
    CHECK(checked(parsed(buried + other + onFront + onBack), Check::ViaDangling).violations.empty());
    // A fill's edge at the land's edge touches it, and that connects; a little further, it does not.
    CHECK(checked(parsed(via(5, 5) + back + filledZone(5.3, 0, 10, 10)), Check::ViaDangling).violations.empty());
    CHECK(checked(parsed(via(5, 5) + back + filledZone(5.31, 0, 10, 10)), Check::ViaDangling).violations.size() == 1);
    // A track on the copper's edge likewise.
    CHECK(checked(parsed(via(5, 5) + back + segment(5, 5.4, 10, 5.4, highestUuid)), Check::ViaDangling).violations.empty());
    CHECK(checked(parsed(via(5, 5) + back + segment(5, 5.41, 10, 5.41, highestUuid)), Check::ViaDangling).violations.size() == 1);
    // A graphic of its net connects as a track does.
    const std::string graphic = "(gr_line (start 5 5) (end 10 5) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(via(5, 5) + back + graphic), Check::ViaDangling).violations.empty());
}

TEST_CASE("via dangling: a land taken off connects nothing there") {
    // Unused, its inner land goes, and that is no layer connected.
    const std::string removing = "(via (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (remove_unused_layers yes) (keep_end_layers yes) (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(removing + segment(5, 5, 10, 5, highUuid)), Check::ViaDangling).violations.size() == 1);
    CHECK(checked(parsed(removing + segment(5, 5, 10, 5, highUuid) + segment(5, 5, 10, 5, highestUuid, "GND", "In1.Cu")), Check::ViaDangling).violations.empty());
}

TEST_CASE("via dangling: a free via with no net is exempt, and one with a net is not") {
    const std::string freeNetless = "(via (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (free yes) (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(freeNetless), Check::ViaDangling).violations.empty());
    const std::string freeOnNet = "(via (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (free yes) (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(freeOnNet), Check::ViaDangling).violations.size() == 1);
}

TEST_CASE("via dangling: a rule's severity decides, and netless copper but a netless fill connects netless vias") {
    CHECK(only(checked(parsed(via(5, 5)), Check::ViaDangling, "(rule d (severity warning) (constraint via_dangling))")).severity == qicad::Severity::Warning);
    CHECK(only(checked(parsed(via(5, 5)), Check::ViaDangling, "(rule d (severity ignore) (constraint via_dangling))")).severity == qicad::Severity::Ignore);
    CHECK(only(checked(parsed(via(5, 5)), Check::ViaDangling, "(rule d (severity ignore) (constraint via_dangling) (condition \"A.NetName == 'VCC'\"))")).severity == qicad::Severity::Error);
    const std::string netless = "(via (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (uuid \"" + lowUuid + "\"))\n";
    const std::string front = "(segment (start 5 5) (end 10 5) (width 0.2) (layer \"F.Cu\") (uuid \"" + highUuid + "\"))\n";
    const std::string back = "(segment (start 5 5) (end 10 5) (width 0.2) (layer \"B.Cu\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(netless + front + back), Check::ViaDangling).violations.empty());
    CHECK(checked(parsed(netless), Check::ViaDangling).violations.size() == 1);
    // A netless zone is not of one net with netless copper.
    CHECK(checked(parsed(netless + front + filledZone(0, 0, 10, 10, "", "B.Cu")), Check::ViaDangling).violations.size() == 1);
}

// --- connection width ----------------------------------------------------------------

namespace {

    /// A pad 1 mm square at (x, 0), a footprint of its own.
    std::string squarePad(double x, const std::string& net, const std::string& fuuid, const std::string& puuid) {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at " + number(x) + " 0) (uuid \"" + fuuid + "\") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") " + (net.empty() ? std::string() : "(net \"" + net + "\") ") + "(uuid \"" + puuid + "\")))\n";
    }

    /// Two pads joined by a track `width` wide along y = 0.
    std::string joinedPads(double width = 0.2, const std::string& net = "GND") {
        const std::string track = "(segment (start 0 0) (end 20 0) (width " + number(width) + ") (layer \"F.Cu\") " + (net.empty() ? std::string() : "(net \"" + net + "\") ") + "(uuid \"" + lowUuid + "\"))\n";
        return track + squarePad(0, net, "00000000-0000-0000-0000-000000000101", "00000000-0000-0000-0000-000000000102") + squarePad(20, net, "00000000-0000-0000-0000-000000000103", "00000000-0000-0000-0000-000000000104");
    }

}  // namespace

TEST_CASE("connection width: a neck in a fill, by the rule or the project") {
    const std::string rule = "(rule c (constraint connection_width (min 0.3mm)))";
    const auto violation = only(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, rule));
    CHECK(violation.check == Check::ConnectionWidth);
    CHECK(near(violation.measurement->measured, 0.2));
    CHECK(near(violation.measurement->required, 0.3));
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::Rule);
    // What holds it, and a span of two points across it, the marker at the least.
    REQUIRE(violation.locations.size() == 2);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));
    CHECK(near(violation.locations[0].point.x(), 9.0));
    CHECK(near(violation.locations[0].point.y(), 9.9));
    CHECK(near(violation.locations[1].point.x(), 9.0));
    CHECK(near(violation.locations[1].point.y(), 10.1));
    CHECK(markerItems(violation) == (std::vector{lowUuid}));
    CHECK(violation.marker->yNanometres == 9'900'000);
    CHECK(!violation.marker->layer);
    // Wide enough, or nothing asked.
    CHECK(checked(parsed(spokedPad(0.4)), Check::ConnectionWidth, rule).violations.empty());
    CHECK(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth).violations.empty());
    const qicad::Project p = limited("min_connection", 0.3);
    CHECK(only(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, "", &p)).measurement->source.kind == drc::RequirementSource::Kind::Project);
    // A selected rule replaces the project's.
    CHECK(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, "(rule c (constraint connection_width (min 0.1mm)))", &p).violations.empty());
    const qicad::Project none = limited("min_connection", 0.0);
    CHECK(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, "", &none).violations.empty());
}

TEST_CASE("connection width: exactly the minimum passes, and anything less does not") {
    const std::string rule = "(rule c (constraint connection_width (min 0.3mm)))";
    CHECK(checked(parsed(spokedPad(0.3)), Check::ConnectionWidth, rule).violations.empty());
    const auto narrow = only(checked(parsed(spokedPad(0.2999)), Check::ConnectionWidth, rule));
    CHECK(near(narrow.measurement->measured, 0.2999));
    CHECK(near(narrow.measurement->required, 0.3));
    // Nothing is held back for how coarse the board's error is, or the epsilon.
    const qicad::Project p = project(R"({"board": {"design_settings": {"rules": {"max_error": 0.05}}}})");
    CHECK(checked(parsed(spokedPad(0.2999)), Check::ConnectionWidth, rule, &p).violations.size() == 1);
}

TEST_CASE("connection width: a neck may be far from any pad, and divides copper of substance") {
    const std::string rule = "(rule c (constraint connection_width (min 0.3mm)))";
    const auto zoneOf = [](const std::string& points) { return "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(0, 0, 20, 20) + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + points + "))\n"; };
    // A waist between two halves of a fill, wide enough and then not.
    CHECK(checked(parsed(zoneOf("(pts (xy 0 0) (xy 20 0) (xy 20 9) (xy 12 9) (xy 12 11) (xy 20 11) (xy 20 20) (xy 0 20) (xy 0 11) (xy 8 11) (xy 8 9) (xy 0 9))")), Check::ConnectionWidth, rule).violations.empty());
    // A pair at one end sets aside the corners next to it, so the other end does not report again.
    const auto neck = only(checked(parsed(zoneOf("(pts (xy 0 0) (xy 20 0) (xy 20 9) (xy 10.1 9) (xy 10.1 11) (xy 20 11) (xy 20 20) (xy 0 20) (xy 0 11) (xy 9.9 11) (xy 9.9 9) (xy 0 9))")), Check::ConnectionWidth, rule));
    CHECK(near(neck.measurement->measured, 0.2));
    // A slit in a fill is no neck: its corners are next to each other, and going across it from them
    // does not go into copper.
    CHECK(checked(parsed(zoneOf("(pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20) (xy 0 10.1) (xy 9 10.1) (xy 9 9.9) (xy 0 9.9))")), Check::ConnectionWidth, rule).violations.empty());
    // But a span need not lie in copper between its ends: only leave them into it.  Two notches'
    // tips, with a slit running up between them, are 0.4 mm apart across the slit.
    const std::string slitBetween = "(pts (xy 0 0) (xy 20 0) (xy 20 9) (xy 10.2 10) (xy 20 11) (xy 20 20) (xy 10.01 20) (xy 10.01 5) (xy 9.99 5) (xy 9.99 20) (xy 0 20) (xy 0 11) (xy 9.8 10) (xy 0 9))";
    CHECK(near(only(checked(parsed(zoneOf(slitBetween)), Check::ConnectionWidth, "(rule c (constraint connection_width (min 0.5mm)))")).measurement->measured, 0.4));
    // Nothing of any substance beyond it is no neck: a free finger, along an axis, as a side
    // has to reach further than the width along both.
    CHECK(checked(parsed(zoneOf("(pts (xy 0 0) (xy 10 0) (xy 10 9.9) (xy 15 9.9) (xy 15 10.1) (xy 10 10.1) (xy 10 20) (xy 0 20))")), Check::ConnectionWidth, rule).violations.empty());
    CHECK(checked(parsed(zoneOf("(pts (xy 0 0) (xy 10 0) (xy 10 9.9) (xy 15 14.9) (xy 15 15.1) (xy 10 10.1) (xy 10 20) (xy 0 20))")), Check::ConnectionWidth, rule).violations.size() == 1);
    // Each retained pair is its own, with no merging of nearby places: past the corners set aside
    // by the first pair, the strip's next narrowing reports again, though only a little way off.
    const std::string stepped = "(pts (xy 0 0) (xy 20 0) (xy 20 9) (xy 10.1 9) (xy 10.1 9.5) (xy 10.05 9.5) (xy 10.05 9.8) (xy 10.1 9.8) (xy 10.1 11) (xy 20 11) (xy 20 20) (xy 0 20) (xy 0 11) (xy 9.9 11) (xy 9.9 9.8) (xy 9.95 9.8) (xy 9.95 9.5) (xy 9.9 9.5) (xy 9.9 9) (xy 0 9))";
    CHECK(checked(parsed(zoneOf(stepped)), Check::ConnectionWidth, rule).violations.size() >= 2);
}

TEST_CASE("connection width: lone copper has no neck, and joined copper may") {
    const std::string rule = "(rule c (constraint connection_width (min 0.3mm)))";
    // An isolated narrow track, or routed arc, or a small pad, has no concave corner to start at.
    CHECK(checked(parsed(segment(0, 0, 20, 0)), Check::ConnectionWidth, rule).violations.empty());
    CHECK(checked(parsed(quarterArc()), Check::ConnectionWidth, rule).violations.empty());
    const std::string narrowPad = "(pad \"1\" smd rect (at 0 0) (size 0.2 1) (layers \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))";
    CHECK(checked(parsed(footprint(5, 5, narrowPad)), Check::ConnectionWidth, rule).violations.empty());
    // Between two pads, it does, measured across the track, one pair at the first end.
    const auto joined = only(checked(parsed(joinedPads()), Check::ConnectionWidth, rule));
    CHECK(near(joined.measurement->measured, 0.2));
    CHECK(joined.items.front().net == "GND");
    CHECK(joined.marker->xNanometres == 500'000);
    CHECK(joined.marker->yNanometres == -100'000);
    CHECK(near(joined.locations[1].point.y(), 0.1));
    CHECK(checked(parsed(joinedPads(0.3)), Check::ConnectionWidth, rule).violations.empty());
    // Running into a fill from a free end, it is a finger, and to a pad, a neck.
    CHECK(checked(parsed(filledZone(0, -5, 10, 5) + segment(5, 0, 15, 0, lowUuid)), Check::ConnectionWidth, rule).violations.empty());
    const auto toPad = only(checked(parsed(filledZone(0, -5, 10, 5) + segment(5, 0, 15, 0, lowUuid) + squarePad(15, "GND", "00000000-0000-0000-0000-000000000101", "00000000-0000-0000-0000-000000000102")), Check::ConnectionWidth, rule));
    CHECK(near(toPad.measurement->measured, 0.2));
    // A corner is none.
    CHECK(checked(parsed(segment(0, 0, 5, 0, lowUuid, "GND", "F.Cu", 0.5) + segment(5, 0, 5, 5, highUuid, "GND", "F.Cu", 0.5)), Check::ConnectionWidth, rule).violations.empty());
    // A land's hole is no part of it, as its ring is `annular_width`'s to measure.
    CHECK(checked(parsed(via(5, 5)), Check::ConnectionWidth, rule).violations.empty());
    const std::string ring = "(via (at 0 0) (size 0.6) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(ring + segment(0, 0, 20, 0, lowUuid, "GND", "F.Cu", 0.3)), Check::ConnectionWidth, "(rule c (constraint connection_width (min 0.25mm)))").violations.empty());
}

TEST_CASE("connection width: a span between two loops can be a neck, each of them of substance") {
    const std::string rule = "(rule c (constraint connection_width (min 0.3mm)))";
    const qicad::Environment environment;
    const qicad::CustomRules parsedRules = rulesOf(rule);
    const auto filled = [&](const std::string& body) {
        qicad::Board board = parsed(outline + body);
        board.setStandardInputs(environment, nullptr);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
        return board;
    };
    // A web 0.2 mm wide between the clearances of two vias, its corners on each of two holes.
    const std::string plane = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (connect_pads (clearance 0.2)) (min_thickness 0.05) (fill yes) (polygon " + polygon(0, 0, 20, 20) + "))\n";
    const qicad::Board web = filled(plane + via(9.4, 10, "VCC", highUuid) + via(10.6, 10, "VCC", highestUuid));
    const auto shapes = web.copperShapes(web.items()[1], "F.Cu", environment);
    REQUIRE_OK(shapes);
    REQUIRE(shapes->size() == 1);
    CHECK(shapes->front().shape.loops.size() == 3);
    const auto betweenHoles = only(checked(web, std::vector<Check>{Check::ConnectionWidth}, &parsedRules));
    // Its span is from circle to circle, exactly.
    CHECK(near(betweenHoles.measurement->measured, 0.2));
    CHECK(markerItems(betweenHoles) == (std::vector{lowUuid}));
    CHECK(near(betweenHoles.locations[0].point.x(), 9.9));
    CHECK(near(betweenHoles.locations[0].point.y(), 10.0));
    CHECK(near(betweenHoles.locations[1].point.x(), 10.1));
    const std::string tighter = "(rule c (constraint connection_width (min 0.15mm)))";
    const qicad::CustomRules tighterRules = rulesOf(tighter);
    CHECK(checked(web, std::vector<Check>{Check::ConnectionWidth}, &tighterRules).violations.empty());
    // Vias far apart have no web, and a hole's own corners no span across it.
    CHECK(checked(filled(plane + via(5, 10, "VCC", highUuid) + via(15, 10, "VCC", highestUuid)), std::vector<Check>{Check::ConnectionWidth}, &parsedRules).violations.empty());
    // A loop no wider or higher than the tested width is no substance, so a small enough clearance
    // beside a fill's corner reports nothing.
    const std::string tiny = "(rule c (constraint connection_width (min 1.2mm)))";
    const qicad::CustomRules tinyRules = rulesOf(tiny);
    CHECK(checked(web, std::vector<Check>{Check::ConnectionWidth}, &tinyRules).violations.empty());
    // From a hole to a concave corner of the outer edge, and none from a straight edge, having no
    // corner to start from.
    const std::string notched = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (connect_pads (clearance 0.2)) (min_thickness 0.05) (fill yes) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20) (xy 0 11) (xy 1 10) (xy 0 9))))\n";
    CHECK(near(only(checked(filled(notched + via(1.7, 10, "VCC", highUuid)), std::vector<Check>{Check::ConnectionWidth}, &parsedRules)).measurement->measured, 0.2));
    CHECK(checked(filled(plane + via(0.7, 10, "VCC", highUuid)), std::vector<Check>{Check::ConnectionWidth}, &parsedRules).violations.empty());
    // What filling makes of a thermal relief: each spoke, with a hole either side of it.
    const std::string zone = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (connect_pads (clearance 0.5)) (min_thickness 0.1) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.25)) (polygon " + polygon(0, 0, 20, 20) + "))\n";
    const qicad::Board thermal = filled(zone + footprint(10, 10, pad()));
    const auto spokes = checked(thermal, std::vector<Check>{Check::ConnectionWidth}, &parsedRules);
    CHECK(spokes.violations.size() >= 2);
    for (const auto& violation : spokes.violations) {
        CHECK(near(violation.measurement->measured, 0.25));
    }
    const qicad::CustomRules wideEnough = rulesOf("(rule c (constraint connection_width (min 0.25mm)))");
    CHECK(checked(thermal, std::vector<Check>{Check::ConnectionWidth}, &wideEnough).violations.empty());
}

TEST_CASE("connection width: curves are measured as the BRep holds them, not as polygons") {
    const qicad::Environment environment;
    const auto filled = [&](const std::string& body) {
        qicad::Board board = parsed(outline + body);
        board.setStandardInputs(environment, nullptr);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
        return board;
    };
    const auto report = [&](const qicad::Board& board, const std::string& minimum, const qicad::Project* inProject = nullptr) {
        const qicad::CustomRules rules = rulesOf("(rule c (constraint connection_width (min " + minimum + ")))");
        return checked(board, std::vector<Check>{Check::ConnectionWidth}, &rules, inProject);
    };
    const std::string plane = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (connect_pads (clearance 0.2)) (min_thickness 0.05) (fill yes) (polygon " + polygon(0, 0, 20, 20) + "))\n";
    const qicad::Board web = filled(plane + via(9.4, 10, "VCC", highUuid) + via(10.6, 10, "VCC", highestUuid));
    // The web is 0.2 mm exactly, which passes at that; polygons of those circles would make it
    // wider than it is, and pass 0.201 mm as well.
    CHECK(report(web, "0.2mm").violations.empty());
    CHECK(near(only(report(web, "0.201mm")).measurement->measured, 0.2));
    // However coarse the board's error, which flattens nothing.
    const qicad::Project coarse = project(R"({"board": {"design_settings": {"rules": {"max_error": 0.05}}}})");
    CHECK(near(only(report(web, "0.201mm", &coarse)).measurement->measured, 0.2));
    // Two circles offset from each other: the nearest points lie along the line between centres,
    // wherever the circles' edges happen to start.
    const qicad::Board slanted = filled(plane + via(9.5, 9.5, "VCC", highUuid) + via(10.3, 10.3, "VCC", highestUuid));
    CHECK(near(only(report(slanted, "0.3mm")).measurement->measured, std::hypot(0.8, 0.8) - 1.0));
    // A concave curve and a concave corner.
    const std::string notched = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (connect_pads (clearance 0.2)) (min_thickness 0.05) (fill yes) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 20) (xy 0 20) (xy 0 11) (xy 1 10) (xy 0 9))))\n";
    CHECK(near(only(report(filled(notched + via(1.75, 10.1, "VCC", highUuid)), "0.3mm")).measurement->measured, std::hypot(0.75, 0.1) - 0.5));
    // A routed arc between two pads, from where it leaves one: a little over its width, as a pad's
    // edge cuts it at a slant there, and nothing to do with chords of it.
    const std::string arc = "(arc (start 5 0) (mid 3.535534 3.535534) (end 0 5) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const std::string pads = "(footprint \"L:F\" (layer \"F.Cu\") (at 5 0) (uuid \"00000000-0000-0000-0000-000000000101\") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (uuid \"00000000-0000-0000-0000-000000000102\")))\n"
                             "(footprint \"L:F\" (layer \"F.Cu\") (at 0 5) (uuid \"00000000-0000-0000-0000-000000000103\") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (uuid \"00000000-0000-0000-0000-000000000104\")))\n";
    const auto bent = report(parsed(arc + pads), "0.3mm");
    REQUIRE(!bent.violations.empty());
    for (const auto& violation : bent.violations) {
        CHECK(near(violation.measurement->measured, 0.2, 2e-3));
    }
    CHECK(report(parsed(arc + pads), "0.2mm").violations.empty());
    // A stored fill is the polygons it was read as, whose corners are corners.
    CHECK(near(only(report(parsed(spokedPad(0.2)), "0.3mm")).measurement->measured, 0.2));
}

TEST_CASE("connection width: each minimum has a pass, reporting only what a rule of that minimum holds") {
    const std::string two = "(rule low (constraint connection_width (min 0.3mm))) (rule high (constraint connection_width (min 0.6mm)) (condition \"A.NetName == 'VCC'\"))";
    // The pass at 0.6 mm finds it too, but the rule holding of it says 0.3 mm, so that one says nothing.
    const auto gnd = only(checked(parsed(joinedPads(0.2)), Check::ConnectionWidth, two));
    CHECK(near(gnd.measurement->required, 0.3));
    CHECK(gnd.measurement->source.name == "low");
    CHECK(checked(parsed(joinedPads(0.4)), Check::ConnectionWidth, two).violations.empty());
    const auto vcc = only(checked(parsed(joinedPads(0.4, "VCC")), Check::ConnectionWidth, two));
    CHECK(near(vcc.measurement->required, 0.6));
    CHECK(vcc.measurement->source.name == "high");
    // The project's limit has its pass, reporting where no rule is selected.
    const qicad::Project p = limited("min_connection", 0.5);
    const std::string onlyVcc = "(rule high (constraint connection_width (min 0.6mm)) (condition \"A.NetName == 'VCC'\"))";
    CHECK(near(only(checked(parsed(joinedPads(0.4)), Check::ConnectionWidth, onlyVcc, &p)).measurement->required, 0.5));
    CHECK(near(only(checked(parsed(joinedPads(0.4, "VCC")), Check::ConnectionWidth, onlyVcc, &p)).measurement->required, 0.6));
    // A larger pass looks further round the span's middle, so can find a pair a smaller one does not,
    // and each reports by its own rule.  The pad is 0.5 mm from the root of this spoke.
    const std::string byPad = "(rule low (constraint connection_width (min 0.3mm))) (rule high (constraint connection_width (min 0.6mm)) (condition \"A.Type == 'Pad'\"))";
    const auto both = checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, byPad);
    std::vector<double> required;
    for (const auto& violation : both.violations) {
        required.push_back(violation.measurement->required);
    }
    std::ranges::sort(required);
    REQUIRE(required.size() == 2);
    CHECK(near(required[0], 0.3));
    CHECK(near(required[1], 0.6));
}

TEST_CASE("connection width: copper is taken together by net and layer, netless copper a net of its own") {
    const std::string rule = "(rule c (constraint connection_width (min 0.25mm)))";
    // Two tracks side by side are as wide as they are together.
    const std::string together = "(segment (start 0 0.1) (end 20 0.1) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n" + joinedPads();
    CHECK(checked(parsed(together), Check::ConnectionWidth, rule).violations.empty());
    const auto both = only(checked(parsed(together), Check::ConnectionWidth, "(rule c (constraint connection_width (min 0.35mm)))"));
    CHECK(near(both.measurement->measured, 0.3));
    CHECK(markerItems(both).size() >= 2);
    // Not across nets or layers.
    const std::string otherNet = "(segment (start 0 0.1) (end 20 0.1) (width 0.2) (layer \"F.Cu\") (net \"VCC\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(otherNet + joinedPads()), Check::ConnectionWidth, rule).violations.size() == 1);
    const std::string otherLayer = "(segment (start 0 0.1) (end 20 0.1) (width 0.2) (layer \"B.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(otherLayer + joinedPads()), Check::ConnectionWidth, rule).violations.size() == 1);
    // The gap between two parts of a net is outside either.
    const std::string apart = segment(0, 0, 20, 0, lowUuid, "GND", "F.Cu", 0.5) + segment(0, 0.6, 20, 0.6, highUuid, "GND", "F.Cu", 0.5);
    CHECK(checked(parsed(apart), Check::ConnectionWidth, rule).violations.empty());
    // Copper with no net is a net of its own.
    CHECK(checked(parsed(joinedPads(0.2, "")), Check::ConnectionWidth, rule).violations.size() == 1);
    // Graphics are not among what makes it.
    const std::string graphic = "(gr_rect (start -1 -1) (end 21 1) (stroke (width 0.1) (type solid)) (fill yes) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(graphic + joinedPads()), Check::ConnectionWidth, rule).violations.size() == 1);
}

TEST_CASE("connection width: rules are tested of the first two found around the neck's middle") {
    CHECK(checked(parsed(joinedPads()), Check::ConnectionWidth, "(rule c (constraint connection_width (min 0.3mm)) (condition \"A.NetName == 'VCC'\"))").violations.empty());
    CHECK(checked(parsed(joinedPads()), Check::ConnectionWidth, "(rule c (constraint connection_width (min 0.3mm)) (condition \"A.NetName == 'GND'\"))").violations.size() == 1);
    CHECK(only(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, "(rule c (severity warning) (constraint connection_width (min 0.3mm)))")).severity == qicad::Severity::Warning);
    CHECK(checked(parsed(joinedPads()), Check::ConnectionWidth, "(rule c (layer \"B.Cu\") (constraint connection_width (min 0.3mm)))").violations.empty());
    // A rule selecting with only `opt` replaces the project's limit, and asks nothing.
    const qicad::Project p = limited("min_connection", 0.3);
    CHECK(checked(parsed(joinedPads()), Check::ConnectionWidth, "(rule c (constraint connection_width (opt 0.5mm)))", &p).violations.empty());
    // One found alone has no `B`; two are a pair, in either order.
    const std::string pair = "(rule c (constraint connection_width (min 0.3mm)) (condition \"A.Type == 'Track' && B.Type == 'Pad'\"))";
    CHECK(checked(parsed(joinedPads()), Check::ConnectionWidth, pair).violations.size() == 1);
    CHECK(checked(parsed(spokedPad(0.2)), Check::ConnectionWidth, pair).violations.empty());
    // Found within the pass's minimum of its middle, not only touching the span: a pad off a short
    // spoke's root is found, so marked, as one further off is not.
    const auto spokeTo = [](double root) {
        const std::string points = "(pts (xy 0 0) (xy " + number(root) + " 0) (xy " + number(root) + " 9.9) (xy 9.75 9.9) (xy 9.75 10.1) (xy " + number(root) + " 10.1) (xy " + number(root) + " 20) (xy 0 20))";
        return "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(0, 0, root, 20) + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + points + "))\n" + footprint(10, 10, pad());
    };
    const std::string plain = "(rule c (constraint connection_width (min 0.3mm)))";
    CHECK(markerItems(only(checked(parsed(spokeTo(9.0)), Check::ConnectionWidth, plain))) == (std::vector{lowUuid}));
    CHECK(markerItems(only(checked(parsed(spokeTo(9.3)), Check::ConnectionWidth, plain))) == (std::vector{lowUuid, highUuid}));
}

// --- reports --------------------------------------------------------------------------

TEST_CASE("single-item checks: are named in a report, and give what they found") {
    const qicad::CustomRules rules = rulesOf(
        "(rule w (constraint track_width (min 0.3mm)))\n"
        "(rule a (constraint track_angle (min 135)))\n"
        "(rule s (constraint assertion \"A.NetName == 'VCC'\") (condition \"A.Type == 'Via'\"))\n"
        "(rule d (constraint disallow via))\n");
    const qicad::Board board = parsed(outline + segment(1, 1, 5, 1, lowUuid) + segment(5, 1, 5, 5, highUuid) + via(30, 30, "GND", highestUuid));
    const auto report = checked(board, std::vector<Check>{Check::TrackWidth, Check::TrackAngle, Check::AssertionFailure, Check::ItemsNotAllowed, Check::ViaDangling}, &rules);
    const auto find = [&](Check check) { return std::ranges::find(report.violations, check, &drc::Violation::check); };
    REQUIRE(find(Check::TrackAngle) != report.violations.end());
    CHECK(drc::measurementText(*find(Check::TrackAngle)->measurement).measured == "90\xC2\xB0");
    CHECK(drc::describe(*find(Check::TrackAngle), board).find("Track angle out of range") == 0);
    CHECK(drc::describe(*find(Check::AssertionFailure), board).find("A.NetName == 'VCC'") != std::string::npos);
    CHECK(drc::describe(*find(Check::ItemsNotAllowed), board).find("via not allowed") != std::string::npos);
    const qicad::Json encoded = drc::encode(report, board);
    bool sawAssertion = false;
    bool sawDisallowed = false;
    for (const auto& violation : encoded["violations"]) {
        sawAssertion = sawAssertion || violation.contains("assertion");
        sawDisallowed = sawDisallowed || violation.contains("disallowed");
    }
    CHECK(sawAssertion);
    CHECK(sawDisallowed);
    const auto groups = drc::groupViolations(report);
    const auto dangling = std::ranges::find(groups, Check::ViaDangling, &drc::ViolationGroup::check);
    REQUIRE(dangling != groups.end());
    CHECK(drc::describe(*dangling) == "Dangling via in GND");
    // A keepout having no net says nothing of what is in it.
    const qicad::Board inArea = parsed(keepout(0, 0, 10, 10, "(tracks not_allowed)") + segment(5, 5, 15, 5, lowUuid));
    const auto areaGroups = drc::groupViolations(checked(inArea, Check::ItemsNotAllowed));
    REQUIRE(areaGroups.size() == 1);
    CHECK(areaGroups.front().nets == (std::vector<std::string>{"GND"}));
    CHECK(drc::markerCompatibility(Check::ItemsNotAllowed) == drc::MarkerCompatibility::StableItems);
    // Text has nothing to do with a net, nor what has none to speak of.
    const qicad::CustomRules small = rulesOf("(rule t (constraint text_height (min 2mm))) (rule d (constraint disallow text))");
    const auto textGroups = drc::groupViolations(checked(parsed(text(1, 2, "F.SilkS")), std::vector<Check>{Check::TextHeight, Check::ItemsNotAllowed}, &small));
    REQUIRE(textGroups.size() == 2);
    CHECK(textGroups[0].nets.empty());
    CHECK(textGroups[1].nets.empty());
}

TEST_CASE("single-item checks: only those asked for are run, and none needs an outline") {
    const qicad::Board board = parsed(segment(1, 2, 5, 2) + via(1, 2, "GND", highUuid));
    const qicad::Environment environment;
    const qicad::CustomRules rules = rulesOf("(rule w (constraint track_width (min 0.3mm)))");
    CHECK(checked(board, std::vector<Check>{Check::TrackSegmentLength}, &rules).violations.empty());
    CHECK(checked(board, std::vector<Check>{Check::TrackWidth}, &rules).violations.size() == 1);
    CHECK(checked(board, std::vector<Check>{Check::ViaDangling}, &rules).violations.size() == 1);
    // A check at `ignore` still runs, with its violations marked.
    drc::RuleSet set = board.designRules(environment, &rules);
    set.checks = {{Check::TrackWidth, qicad::Severity::Ignore}};
    auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    CHECK(only(*report).severity == qicad::Severity::Ignore);
}

TEST_CASE("drc: line widths of graphics and of text boxes' borders") {
    const std::string rule = "(rule t (constraint line_width (min 0.15mm)))";
    const auto line = [](const std::string& width, const std::string& layer, const std::string& uuid = lowUuid) {
        return "(gr_line (start 0 0) (end 5 0) (stroke (width " + width + ") (type solid)) (layer \"" + layer + "\") (uuid \"" + uuid + "\"))\n";
    };
    CHECK(near(only(checked(parsed(line("0.1", "F.Cu")), Check::LineWidth, rule)).measurement->measured, 0.1));
    CHECK(checked(parsed(line("0.2", "F.Cu")), Check::LineWidth, rule).violations.empty());
    // One in a footprint too.
    CHECK(checked(parsed(footprint(5, 5, "(fp_line (start 0 0) (end 1 0) (stroke (width 0.1) (type solid)) (layer \"F.SilkS\") (uuid \"" + lowUuid + "\"))")),
                  Check::LineWidth, rule)
              .violations.size() == 1);
    // A shape that is filled solid is not its outline.
    const auto circle = [](const std::string& fill) {
        return "(gr_circle (center 0 0) (end 1 0) (stroke (width 0.1) (type solid)) (fill " + fill + ") (layer \"F.Cu\") (uuid \"" + lowUuid + "\"))\n";
    };
    CHECK(checked(parsed(circle("no")), Check::LineWidth, rule).violations.size() == 1);
    CHECK(checked(parsed(circle("yes")), Check::LineWidth, rule).violations.empty());
    // A text box's border, if it has one, beside its text.
    const auto box = [](const std::string& border, const std::string& thickness) {
        return "(gr_text_box \"note\" (start 0 0) (end 10 5) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1) (thickness " + thickness +
               "))) (border " + border + ") (stroke (width 0.1) (type solid)))\n";
    };
    CHECK(checked(parsed(box("yes", "0.2")), Check::LineWidth, rule).violations.size() == 1);
    CHECK(checked(parsed(box("no", "0.2")), Check::LineWidth, rule).violations.empty());
    CHECK(checked(parsed(box("yes", "0.12")), Check::LineWidth, rule).violations.size() == 2);
    // Each is a finding though they are as wide as each other.
    const auto both = checked(parsed(box("yes", "0.1")), Check::LineWidth, rule);
    REQUIRE(both.violations.size() == 2);
    CHECK(std::holds_alternative<drc::NoDetail>(both.violations.begin()->detail));
    CHECK(std::holds_alternative<drc::TextStrokes>(std::next(both.violations.begin())->detail));
    // What has no width has the default; but a hatched shape has none, and an old file's unfilled shape can be a solid one.
    const auto shape = [](const std::string& what, const std::string& width, const std::string& fill, const std::string& layer = "F.Cu") {
        return "(" + what + " " + width + " " + fill + " (layer \"" + layer + "\") (uuid \"" + lowUuid + "\"))\n";
    };
    const std::string round = "gr_circle (center 0 0) (end 1 0)";
    const std::string triangle = "gr_poly (pts (xy 0 0) (xy 5 0) (xy 5 5))";
    const std::string zero = "(stroke (width 0) (type solid))";
    const std::string thin = "(stroke (width 0.05) (type solid))";
    CHECK(near(only(checked(parsed(shape(round, zero, "(fill no)")), Check::LineWidth, rule)).measurement->measured, 0.1));
    CHECK(near(only(checked(parsed(shape("gr_line (start 0 0) (end 5 0)", zero, "")), Check::LineWidth, rule)).measurement->measured, 0.1));
    CHECK(near(only(checked(parsed(shape(round, zero, "(fill hatch)")), Check::LineWidth, rule)).measurement->measured, 0.0));
    CHECK(checked(parsed(shape(round, zero, "")), Check::LineWidth, rule).violations.empty());
    const std::string rounded = "gr_rect (start 0 0) (end 5 5) (radius 1)";
    CHECK(checked(parsed(shape(rounded, zero, "")), Check::LineWidth, rule).violations.empty());
    CHECK(near(only(checked(parsed(shape(rounded, zero, "(fill no)")), Check::LineWidth, rule)).measurement->measured, 0.1));
    CHECK(near(only(checked(parsed(shape(round, thin, "")), Check::LineWidth, rule)).measurement->measured, 0.05));
    CHECK(checked(parsed(shape(triangle, thin, "")), Check::LineWidth, rule).violations.empty());
    CHECK(checked(parsed(shape(triangle, thin, "(fill no)")), Check::LineWidth, rule).violations.size() == 1);
    CHECK(checked(parsed(shape(triangle, thin, "", "Edge.Cuts")), Check::LineWidth, rule).violations.size() == 1);
    // A silkscreen's lines have a least width without the project giving one, though not where it gives 0.
    const auto builtIn = only(checked(parsed(line("0.07", "F.SilkS")), Check::LineWidth, ""));
    CHECK(near(builtIn.measurement->required, 0.08));
    CHECK(builtIn.measurement->source.kind == drc::RequirementSource::Kind::BuiltIn);
    CHECK(checked(parsed(line("0.08", "F.SilkS")), Check::LineWidth, "").violations.empty());
    CHECK(checked(parsed(line("0.07", "F.Cu")), Check::LineWidth, "").violations.empty());
    const qicad::Project none = limited("min_silk_line_width", 0.0);
    CHECK(checked(parsed(line("0.07", "F.SilkS")), Check::LineWidth, "", &none).violations.empty());
    // The board's own minimum is for both silkscreens alone, under either name.
    for (const char* name : {"min_silk_line_width", "min_text_thickness"}) {
        const qicad::Project p = limited(name, 0.15);
        CHECK(checked(parsed(line("0.1", "F.SilkS")), Check::LineWidth, "", &p).violations.size() == 1);
        CHECK(checked(parsed(line("0.1", "B.SilkS")), Check::LineWidth, "", &p).violations.size() == 1);
        CHECK(checked(parsed(line("0.1", "F.Cu")), Check::LineWidth, "", &p).violations.empty());
    }
    // The old spelling is the same rule.
    CHECK(checked(parsed(line("0.1", "F.Cu")), Check::LineWidth, "(rule t (constraint text_thickness (min 0.15mm)))").violations.size() == 1);
}

TEST_CASE("drc: a track angle in degrees is the bare number") {
    const std::string corner = "(segment (start 0 0) (end 5 0) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid +
                               "\"))\n(segment (start 5 0) (end 5 5) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    for (const char* limit : {"135", "135deg"}) {
        CHECK(checked(parsed(corner), Check::TrackAngle, std::string("(rule a (constraint track_angle (min ") + limit + ")))").violations.size() == 1);
    }
    CHECK(checked(parsed(corner), Check::TrackAngle, "(rule a (constraint track_angle (min 45deg)))").violations.empty());
}
