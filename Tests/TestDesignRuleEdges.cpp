/// @file
/// Checking a board's edge and physical clearance: whether the outline is one, how near
/// copper comes to it, what lies outside it, and how far apart items are.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <numbers>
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

    qicad::Board parsed(const std::string& body) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user) (27 \"Dwgs.User\" user)"
            " (31 \"F.CrtYd\" user) (33 \"Margin\" user))\n"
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

    qicad::Project limited(double edgeClearance) {
        return project(R"({"board": {"design_settings": {"rules": {"min_copper_edge_clearance": )" + std::to_string(edgeClearance) + "}}}}");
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

    /// A rectangle on Edge.Cuts, by default the closed board of these tests.
    std::string edgeRect(double left = 0, double top = 0, double right = 20, double bottom = 20, const std::string& uuid = highUuid, double width = 0.1, const std::string& fill = "no") {
        return "(gr_rect " + corners(left, top, right, bottom) + " (stroke (width " + number(width) + ") (type solid)) (fill " + fill + ") (layer \"Edge.Cuts\") (uuid \"" + uuid + "\"))\n";
    }

    std::string edgeLine(double x0, double y0, double x1, double y1, const std::string& uuid) {
        return "(gr_line " + corners(x0, y0, x1, y1) + " (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\") (uuid \"" + uuid + "\"))\n";
    }

    /// A track on F.Cu of GND, 0.2 mm wide, from (5, y) to (15, y).
    std::string track(double y, const std::string& uuid = lowUuid, const std::string& net = "GND", const std::string& layer = "F.Cu") {
        return "(segment (start 5 " + number(y) + ") (end 15 " + number(y) + ") (width 0.2) (layer \"" + layer + "\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    /// A line 0.2 mm wide on `layer`, from (5, y) to (15, y).
    std::string line(double y, const std::string& layer, const std::string& uuid = lowUuid) {
        return "(gr_line " + corners(5, y, 15, y) + " (stroke (width 0.2) (type solid)) (layer \"" + layer + "\") (uuid \"" + uuid + "\"))\n";
    }

    std::string text(double x, double y, const std::string& layer, const std::string& uuid = lowUuid) {
        return "(gr_text \"note\" (at " + number(x) + " " + number(y) + ") (layer \"" + layer + "\") (uuid \"" + uuid + "\") (effects (font (size 1 1))))\n";
    }

    std::string via(double x, double y, const std::string& extra = "") {
        return "(via (at " + number(x) + " " + number(y) + ") (size 0.6) (drill 0.3) " + extra + " (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    }

    /// A footprint at (x, y) holding `body`.
    std::string footprint(double x, double y, const std::string& body) {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at " + number(x) + " " + number(y) + ")\n  (property \"Reference\" \"U7\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n  " +
               body + ")\n";
    }

    std::string pad(const std::string& kind = "smd", const std::string& extra = "") {
        return "(pad \"1\" " + kind + " rect (at 0 0) (size 1 1) " + extra + " (layers \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))";
    }

    std::string mountingHole(double x, double y) {
        return footprint(x, y, "(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\" \"*.Mask\") (uuid \"" + lowUuid + "\"))");
    }

    std::string polygon(double left, double top, double right, double bottom) {
        return "(pts (xy " + number(left) + " " + number(top) + ") (xy " + number(right) + " " + number(top) + ") (xy " + number(right) + " " + number(bottom) + ") (xy " + number(left) + " " +
               number(bottom) + "))";
    }

    /// A zone on F.Cu of GND, whose stored fill is that rectangle.
    std::string filledZone(double left, double top, double right, double bottom, const std::string& uuid = lowUuid) {
        const std::string points = polygon(left, top, right, bottom);
        return "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + uuid + "\") (polygon " + points + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + points + "))\n";
    }

    /// A zone on F.Cu of GND yet to be filled, far around the board.
    std::string unfilledZone() {
        return "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(-5, -5, 25, 25) + "))\n";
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

    drc::Violation only(const drc::Report& report, const std::source_location& from = std::source_location::current()) {
        if (report.violations.size() != 1) {
            test::fail(from.file_name(), static_cast<int>(from.line()), "expected one violation, not " + std::to_string(report.violations.size()));
            throw test::Abort{};
        }
        return *report.violations.begin();
    }

    std::size_t countOn(const drc::Report& report, const std::string& layer) {
        return static_cast<std::size_t>(std::ranges::count_if(report.violations, [&](const drc::Violation& violation) {
            const auto layers = drc::layersOf(violation);
            return std::ranges::find(layers, layer) != layers.end();
        }));
    }

    std::size_t countOf(const drc::Report& report, Check check) {
        return static_cast<std::size_t>(std::ranges::count(report.violations, check, &drc::Violation::check));
    }

    /// `board` with its zones filled anew.
    void refill(qicad::Board& board, const qicad::Environment& environment, const qicad::CustomRules* rules = nullptr) {
        board.setStandardInputs(environment, rules);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
    }

    const std::vector<Check> bothEdgeChecks{Check::CopperEdgeClearance, Check::CopperOutsideBoard};

}  // namespace

// --- the outline ----------------------------------------------------------------------

TEST_CASE("board edge: a closed outline has nothing wrong with it") {
    CHECK(checked(parsed(edgeRect()), Check::InvalidOutline).violations.empty());
    // Nested loops alternate, and separate ones are separate boards.
    CHECK(checked(parsed(edgeRect() + edgeRect(5, 5, 15, 15, highestUuid) + edgeRect(8, 8, 12, 12, fourthUuid)), Check::InvalidOutline).violations.empty());
    CHECK(checked(parsed(edgeRect() + edgeRect(30, 0, 40, 10, highestUuid)), Check::InvalidOutline).violations.empty());
    // Lines joined, either way round.
    const std::string square = edgeLine(0, 0, 20, 0, lowUuid) + edgeLine(20, 20, 20, 0, highUuid) + edgeLine(20, 20, 0, 20, highestUuid);
    CHECK(checked(parsed(square + edgeLine(0, 20, 0, 0, fourthUuid)), Check::InvalidOutline).violations.empty());
    // Ends within 0.01 mm of each other meet.
    CHECK(checked(parsed(square + edgeLine(0, 20, 0.005, 0.005, fourthUuid)), Check::InvalidOutline).violations.empty());
}

TEST_CASE("board edge: no outline at all is invalid, and names the board") {
    const drc::Violation none = only(checked(parsed(track(5)), Check::InvalidOutline));
    CHECK(none.check == Check::InvalidOutline);
    CHECK(none.items.empty());
    CHECK((none.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::Missing}}));
    REQUIRE(none.locations.size() == 1);
    CHECK(none.locations[0].layer == std::optional<std::string>("Edge.Cuts"));
    REQUIRE(none.marker.has_value());
    CHECK(none.marker->items.empty());
    // At the middle of the board: the track goes from 4.9 to 15.1 across, 4.9 to 5.1 down.
    CHECK(none.marker->xNanometres == 10000000);
    CHECK(none.marker->yNanometres == 5000000);
    CHECK(near(none.locations[0].point.x(), 10.0));
    CHECK(drc::defaultSeverity(Check::InvalidOutline) == qicad::Severity::Error);
    // At the origin, for a board with nothing on it.
    const drc::Violation empty = only(checked(parsed(""), Check::InvalidOutline));
    CHECK(empty.marker->xNanometres == 0);
    CHECK(empty.marker->yNanometres == 0);
    // Text there is no outline, nor is anything on Margin.
    CHECK(only(checked(parsed(text(1, 1, "Edge.Cuts")), Check::InvalidOutline)).items.empty());
    CHECK(only(checked(parsed(line(1, "Margin")), Check::InvalidOutline)).items.empty());
    // And it has nothing to be outside of.
    CHECK(checked(parsed(track(5)), bothEdgeChecks).violations.empty());
}

TEST_CASE("board edge: a run that does not close names its ends") {
    const drc::Report report = checked(parsed(edgeLine(0, 0, 20, 0, lowUuid) + edgeLine(20, 0, 20, 20, highUuid) + edgeLine(20, 20, 0, 20, highestUuid)), Check::InvalidOutline);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::InvalidOutline);
    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[0].uuid.str() == lowUuid);
    CHECK(violation.items[1].uuid.str() == highestUuid);
    REQUIRE(violation.locations.size() == 2);
    for (const auto& location : violation.locations) {
        CHECK(location.layer == std::optional<std::string>("Edge.Cuts"));
        CHECK(near(location.point.x(), 0.0));
    }
    // The two shapes it ends at, midway between their nearest points.
    REQUIRE(violation.marker.has_value());
    CHECK(violation.marker->type == drc::MarkerType::InvalidOutline);
    CHECK(violation.marker->xNanometres == 0);
    CHECK(violation.marker->yNanometres == 10000000);
    REQUIRE(violation.marker->items.size() == 2);
    CHECK(violation.marker->items[0].str() == lowUuid);
    CHECK(violation.marker->items[1].str() == highestUuid);
    CHECK(!violation.measurement.has_value());
    CHECK((violation.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::Open}}));
    CHECK(drc::describe(violation, parsed("")).ends_with(": not a closed shape"));

    // Those nearest points may be where they join, its loose ends being its locations.
    const drc::Violation corner = only(checked(parsed(edgeLine(0, 0, 10, 0, lowUuid) + edgeLine(10, 0, 10, 10, highUuid)), Check::InvalidOutline));
    CHECK(corner.marker->xNanometres == 10000000);
    CHECK(corner.marker->yNanometres == 0);
    REQUIRE(corner.locations.size() == 2);
    CHECK(near(std::min(corner.locations[0].point.x(), corner.locations[1].point.x()), 0.0));
    // And if their boxes overlap with some width and height, it is at the middle of that.
    const drc::Violation leaning = only(checked(parsed(edgeLine(0, 0, 10, 10, lowUuid) + edgeLine(10, 10, 4, 0, highUuid)), Check::InvalidOutline));
    CHECK(leaning.marker->xNanometres == 7000000);
    CHECK(leaning.marker->yNanometres == 5000000);

    // A gap wider than the join is not joined.
    const std::string square = edgeLine(0, 0, 20, 0, lowUuid) + edgeLine(20, 0, 20, 20, highUuid) + edgeLine(20, 20, 0, 20, highestUuid);
    CHECK(checked(parsed(square + edgeLine(0, 20, 0.02, 0.02, fourthUuid)), Check::InvalidOutline).violations.size() == 1);

    // A line alone is the shape at both its loose ends, so is named twice, as KiCad names it;
    // its marker is a single shape's, at the lesser of its ends.
    const drc::Violation lone = only(checked(parsed(edgeLine(0, 3, 20, 3, lowUuid)), Check::InvalidOutline));
    REQUIRE(lone.items.size() == 2);
    CHECK(lone.items[0].uuid.str() == lowUuid);
    CHECK(lone.items[1].uuid.str() == lowUuid);
    CHECK(lone.locations.size() == 2);
    CHECK(lone.marker->xNanometres == 0);
    CHECK(lone.marker->yNanometres == 3000000);

    // A stray line off a good outline is what is reported, and not the outline.
    const drc::Violation stray = only(checked(parsed(edgeRect() + edgeLine(20, 10, 30, 10, lowUuid)), Check::InvalidOutline));
    REQUIRE(stray.items.size() == 2);
    CHECK(stray.items[0].uuid.str() == lowUuid);
    CHECK(stray.items[1].uuid.str() == lowUuid);

    // Each fault is its own.
    CHECK(checked(parsed(edgeLine(0, 0, 10, 0, lowUuid) + edgeLine(0, 5, 10, 5, highUuid)), Check::InvalidOutline).violations.size() == 2);
}

TEST_CASE("board edge: a loop crossing itself says where") {
    const std::string bowTie = "(gr_poly (pts (xy 0 0) (xy 10 10) (xy 10 0) (xy 0 10)) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"" + lowUuid + "\"))\n";
    const drc::Violation drawn = only(checked(parsed(bowTie), Check::InvalidOutline));
    REQUIRE(drawn.items.size() == 1);
    REQUIRE(drawn.locations.size() == 1);
    CHECK(near(drawn.locations[0].point.x(), 5.0));
    CHECK(near(drawn.locations[0].point.y(), 5.0));
    CHECK(drawn.marker->xNanometres == 5000000);
    CHECK(drawn.marker->yNanometres == 5000000);
    CHECK((drawn.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::SelfCrossing}}));

    // Of lines, the two that cross, and no others of the loop.
    const drc::Violation lines = only(checked(parsed(edgeLine(0, 0, 10, 10, lowUuid) + edgeLine(10, 10, 10, 0, fourthUuid) + edgeLine(10, 0, 0, 10, highUuid) + edgeLine(0, 10, 0, 0, highestUuid)), Check::InvalidOutline));
    REQUIRE(lines.items.size() == 2);
    CHECK(lines.items[0].uuid.str() == lowUuid);
    CHECK(lines.items[1].uuid.str() == highUuid);
    CHECK(near(lines.locations[0].point.x(), 5.0));

    // What encloses no area is no outline either.
    const drc::Violation flat = only(checked(parsed(edgeRect(0, 0, 10, 0, lowUuid)), Check::InvalidOutline));
    CHECK(flat.items.size() == 1);
    CHECK((flat.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::SelfCrossing}}));
}

TEST_CASE("board edge: loops crossing, or one loop twice, are no outline") {
    const drc::Violation crossing = only(checked(parsed(edgeRect(0, 0, 10, 10, lowUuid) + edgeRect(5, 5, 15, 15, highUuid)), Check::InvalidOutline));
    REQUIRE(crossing.items.size() == 2);
    REQUIRE(crossing.locations.size() == 1);
    // They cross at (10, 5) and (5, 10): the least by x.
    CHECK(near(crossing.locations[0].point.x(), 5.0));
    CHECK(near(crossing.locations[0].point.y(), 10.0));
    // Its marker is at the middle of where their boxes overlap.
    CHECK(crossing.marker->xNanometres == 7500000);
    CHECK(crossing.marker->yNanometres == 7500000);
    CHECK((crossing.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::Crossing}}));

    const drc::Violation twice = only(checked(parsed(edgeRect(0, 0, 10, 10, lowUuid) + edgeRect(0, 0, 10, 10, highUuid)), Check::InvalidOutline));
    CHECK(twice.items.size() == 2);
    CHECK((twice.detail == drc::Detail{drc::OutlineProblem{drc::OutlineCondition::Crossing}}));
    CHECK(twice.marker->xNanometres == 5000000);
    CHECK(twice.marker->yNanometres == 5000000);

    // Touching along an edge, at a point, or nested and touching, the outline can be made
    // of, with nothing more to go wrong: there is no separate test of touching.
    CHECK(checked(parsed(edgeRect(0, 0, 10, 10, lowUuid) + edgeRect(10, 0, 20, 10, highUuid)), Check::InvalidOutline).violations.empty());
    CHECK(checked(parsed(edgeRect(0, 0, 10, 10, lowUuid) + edgeRect(10, 10, 20, 20, highUuid)), Check::InvalidOutline).violations.empty());
    CHECK(checked(parsed(edgeRect() + edgeRect(0, 5, 5, 15, highestUuid)), Check::InvalidOutline).violations.empty());

    // So this has no outside.
    const qicad::Board drawnTwice = parsed(edgeRect(0, 0, 10, 10, lowUuid) + edgeRect(0, 0, 10, 10, highUuid) + track(50, highestUuid));
    CHECK(checked(drawnTwice, Check::CopperOutsideBoard).violations.empty());
}

TEST_CASE("board edge: text and its like on Edge.Cuts are reported, showing or not") {
    qicad::Board board = parsed(edgeRect() + text(7, 8, "Edge.Cuts"));
    CHECK(checked(board, Check::InvalidOutline).violations.empty());
    const drc::Violation violation = only(checked(board, Check::TextOnEdgeCuts));
    CHECK(violation.check == Check::TextOnEdgeCuts);
    REQUIRE(violation.items.size() == 1);
    CHECK(violation.items[0].reference == (ItemReference{1, std::nullopt}));
    CHECK(violation.locations.front().layer == std::optional<std::string>("Edge.Cuts"));
    CHECK(violation.marker->type == drc::MarkerType::TextOnEdgeCuts);
    CHECK(violation.marker->xNanometres == 7000000);
    CHECK(violation.marker->yNanometres == 8000000);
    CHECK(!violation.marker->layer.has_value());

    // In a footprint, where it is on the board.
    const std::string note = "(fp_text user \"note\" (at 1 1) (layer \"Edge.Cuts\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    const drc::Violation placed = only(checked(parsed(edgeRect() + footprint(3, 4, note)), Check::TextOnEdgeCuts));
    CHECK(placed.marker->xNanometres == 4000000);
    CHECK(placed.marker->yNanometres == 5000000);

    // Hidden, it is there all the same.
    const std::string hidden = "(fp_text user \"note\" (at 1 1) (layer \"Edge.Cuts\") (hide yes) (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(edgeRect() + footprint(3, 4, hidden)), Check::TextOnEdgeCuts).violations.size() == 1);
    const std::string field = "(property \"Note\" \"x\" (at 1 1) (layer \"Edge.Cuts\") (hide yes) (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(edgeRect() + footprint(3, 4, field)), Check::TextOnEdgeCuts).violations.size() == 1);

    // A text box, a barcode, a dimension and a table.
    const std::string box = "(gr_text_box \"note\" (start 1 1) (end 5 5) (layer \"Edge.Cuts\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))\n";
    CHECK(only(checked(parsed(edgeRect() + box), Check::TextOnEdgeCuts)).marker->xNanometres == 1000000);
    const std::string barcode = "(barcode (at 5 3) (size 4 4) (layer \"Edge.Cuts\") (text \"HELLO\") (code \"qr\") (ecc_level \"M\"))\n";
    CHECK(only(checked(parsed(edgeRect() + barcode), Check::TextOnEdgeCuts)).marker->xNanometres == 5000000);
    const std::string dimension = "(dimension (type aligned) (layer \"Edge.Cuts\") (pts (xy 2 3) (xy 5 3)) (height 2) "
                                  "(style (thickness 0.2) (arrow_length 1) (extension_offset 0.5) (extension_height 0.5) (arrow_direction outward)))\n";
    CHECK(only(checked(parsed(edgeRect() + dimension), Check::TextOnEdgeCuts)).marker->xNanometres == 2000000);
    // A table and each of its cells are items of their own.
    const auto table = [](const std::string& tableLayer, const std::string& cellLayer) {
        return "(table (column_count 1) (layer \"" + tableLayer + "\") (uuid \"" + lowUuid + "\") (column_widths 10) (row_heights 5 5) (cells "
               "(table_cell \"\" (start 4 2) (end 14 7) (span 1 1) (layer \"" + cellLayer + "\") (uuid \"" + highestUuid + "\") (effects (font (size 1 1)))) "
               "(table_cell \"\" (start 4 7) (end 14 12) (span 1 1) (layer \"" + cellLayer + "\") (uuid \"" + fourthUuid + "\") (effects (font (size 1 1))))))\n";
    };
    const drc::Report whole = checked(parsed(edgeRect() + table("Edge.Cuts", "Edge.Cuts")), Check::TextOnEdgeCuts);
    REQUIRE(whole.violations.size() == 3);
    std::vector<std::string> uuids;
    for (const auto& one : whole.violations) {
        REQUIRE(one.items.size() == 1);
        REQUIRE(one.marker->items.size() == 1);
        uuids.push_back(one.marker->items[0].str());
        const bool isTable = one.marker->items[0].str() == lowUuid;
        CHECK(one.items[0].reference.cell.has_value() != isTable);
        // A table is where its first cell is.
        CHECK(one.marker->yNanometres == (one.marker->items[0].str() == fourthUuid ? 7000000 : 2000000));
    }
    std::ranges::sort(uuids);
    CHECK(uuids == (std::vector<std::string>{lowUuid, highestUuid, fourthUuid}));
    // A cell can be there without its table, or a table without its cells.
    const drc::Report cells = checked(parsed(edgeRect() + table("F.SilkS", "Edge.Cuts")), Check::TextOnEdgeCuts);
    CHECK(cells.violations.size() == 2);
    CHECK(checked(parsed(edgeRect() + table("Edge.Cuts", "F.SilkS")), Check::TextOnEdgeCuts).violations.size() == 1);
    CHECK(drc::itemName(cells.violations.begin()->items[0], parsed(edgeRect() + table("F.SilkS", "Edge.Cuts"))) == "cell 1 \"\" of table");

    // A shape there is the outline, and text elsewhere is nothing to do with it.
    CHECK(checked(parsed(edgeRect()), Check::TextOnEdgeCuts).violations.empty());
    CHECK(checked(parsed(edgeRect() + text(7, 8, "F.SilkS")), Check::TextOnEdgeCuts).violations.empty());
    // It does not ask for an outline.
    CHECK(checked(parsed(text(7, 8, "Edge.Cuts")), Check::TextOnEdgeCuts).violations.size() == 1);
}

// --- copper against the edge ------------------------------------------------------------

TEST_CASE("board edge: copper keeps clear by the built-in value, from the centre line") {
    const drc::Report report = checked(parsed(edgeRect() + track(0.4)), Check::CopperEdgeClearance);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::CopperEdgeClearance);
    CHECK(violation.severity == qicad::Severity::Error);
    REQUIRE(violation.measurement.has_value());
    // 0.4 less half of the track's width, and the edge's stroke does not count.
    CHECK(near(violation.measurement->measured, 0.3));
    CHECK(near(violation.measurement->required, 0.5));
    CHECK(!violation.measurement->maximum);
    CHECK(violation.measurement->unit == drc::Unit::Millimetres);
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::BuiltIn);
    CHECK(countOn(report, "F.Cu") == 1);

    // The obstacle and then the item, whichever UUID is the lesser.
    for (const std::string& uuid : {lowUuid, highestUuid}) {
        const drc::Violation either = only(checked(parsed(edgeRect() + track(0.4, uuid)), Check::CopperEdgeClearance));
        REQUIRE(either.items.size() == 2);
        CHECK(either.items[0].uuid.str() == highUuid);
        CHECK(either.items[1].uuid.str() == uuid);
        REQUIRE(either.marker->items.size() == 2);
        CHECK(either.marker->items[0].str() == highUuid);
        CHECK(either.marker->items[1].str() == uuid);
        CHECK(either.marker->type == drc::MarkerType::EdgeClearance);
        CHECK(!either.marker->layer.has_value());
        // On the obstacle.
        CHECK(either.marker->xNanometres == 5000000);
        CHECK(either.marker->yNanometres == 0);
    }
    CHECK(drc::markerCompatibility(Check::CopperEdgeClearance) == drc::MarkerCompatibility::Unstable);

    // Clear of it, and exactly at the limit, pass.
    CHECK(checked(parsed(edgeRect() + track(0.6)), Check::CopperEdgeClearance).violations.empty());
    CHECK(checked(parsed(edgeRect() + track(10)), Check::CopperEdgeClearance).violations.empty());
}

TEST_CASE("board edge: the tolerance applies") {
    const auto at = [](double y, double epsilon) {
        return checked(parsed(edgeRect() + track(y)), std::vector<Check>{Check::CopperEdgeClearance}, nullptr, nullptr, epsilon).violations.size();
    };
    CHECK(at(0.5996, 0.0005) == 0);
    CHECK(at(0.5994, 0.0005) == 1);
    CHECK(at(0.5996, 0.0) == 1);
}

TEST_CASE("board edge: the project's limit is the fallback beneath rules") {
    const qicad::Project tight = limited(0.2);
    const qicad::Board board = parsed(edgeRect() + track(0.4));
    CHECK(checked(board, Check::CopperEdgeClearance, "", &tight).violations.empty());

    const qicad::Project wide = limited(1.0);
    const drc::Violation violation = only(checked(board, Check::CopperEdgeClearance, "", &wide));
    CHECK(near(violation.measurement->required, 1.0));
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::Project);

    // A rule replaces it, whichever is the larger.
    CHECK(checked(board, Check::CopperEdgeClearance, "(rule \"edge\" (constraint edge_clearance (min 0.1mm)))", &wide).violations.empty());
    const drc::Violation ruled = only(checked(board, Check::CopperEdgeClearance, "(rule \"edge\" (severity warning) (constraint edge_clearance (min 2mm)))", &tight));
    CHECK(near(ruled.measurement->required, 2.0));
    CHECK(ruled.measurement->source.kind == drc::RequirementSource::Kind::Rule);
    CHECK(ruled.measurement->source.name == "edge");
    CHECK(ruled.severity == qicad::Severity::Warning);

    // The pair is the item and the shape, either way round.
    const std::string forEdge = "(rule \"edge\" (constraint edge_clearance (min 2mm)) (condition \"A.Type == 'Graphic' && A.Layer == 'Edge.Cuts'\"))";
    CHECK(only(checked(board, Check::CopperEdgeClearance, forEdge, &tight)).measurement->source.name == "edge");
    // An exclusion by rule.
    const drc::Violation excluded = only(checked(board, Check::CopperEdgeClearance, "(rule \"edge\" (severity exclusion) (constraint edge_clearance (min 2mm)))", &tight));
    CHECK(excluded.exclusion.has_value());
}

TEST_CASE("board edge: a rule for any layer the board has holds of all its copper") {
    const qicad::Project tight = limited(0.2);
    const qicad::Board board = parsed(edgeRect() + track(0.4));
    // Evaluated with no layer, so this track on F.Cu answers to it.
    CHECK(near(only(checked(board, Check::CopperEdgeClearance, "(rule \"edge\" (layer \"B.Cu\") (constraint edge_clearance (min 2mm)))", &tight)).measurement->required, 2.0));
    // A layer the board does not have selects nothing, so leaves the fallback.
    CHECK(checked(board, Check::CopperEdgeClearance, "(rule \"edge\" (layer \"In9.Cu\") (constraint edge_clearance (min 2mm)))", &tight).violations.empty());
}

TEST_CASE("board edge: -0.01 asks for half the widest stroke, for every edge") {
    const qicad::Project legacy = limited(-0.01);
    // Half of 1 mm.
    const drc::Violation wide = only(checked(parsed(edgeRect(0, 0, 20, 20, highUuid, 1.0) + track(0.4)), Check::CopperEdgeClearance, "", &legacy));
    CHECK(near(wide.measurement->required, 0.5));
    CHECK(wide.measurement->source.kind == drc::RequirementSource::Kind::Project);
    // The widest of any, measured from an edge that is not it.
    const drc::Violation mixed = only(checked(parsed(edgeRect() + edgeRect(8, 8, 12, 12, highestUuid, 2.0) + track(0.6)), Check::CopperEdgeClearance, "", &legacy));
    CHECK(near(mixed.measurement->required, 1.0));
    CHECK(mixed.items[0].uuid.str() == highUuid);
    // A stroke on Margin does not come into it.
    const std::string thick = "(gr_line (start 50 50) (end 60 50) (stroke (width 8) (type solid)) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(edgeRect() + thick + track(0.6)), Check::CopperEdgeClearance, "", &legacy).violations.empty());
    // No width asks for nothing, so all it stops is contact.
    CHECK(checked(parsed(edgeRect(0, 0, 20, 20, highUuid, 0.0) + track(0.2)), Check::CopperEdgeClearance, "", &legacy).violations.empty());
    CHECK(checked(parsed(edgeRect(0, 0, 20, 20, highUuid, 0.0) + track(0.1)), Check::CopperEdgeClearance, "", &legacy).violations.size() == 1);
}

TEST_CASE("board edge: only a negative requirement permits contact") {
    const qicad::Board across = parsed(edgeRect() + track(0));
    const qicad::Project negative = limited(-0.005);
    CHECK(checked(across, Check::CopperEdgeClearance, "", &negative).violations.empty());
    CHECK(checked(across, Check::CopperEdgeClearance, "(rule \"edge\" (constraint edge_clearance (min -1mm)))").violations.empty());

    // Nothing required still reports copper crossing the edge, or reaching it...
    const qicad::Project none = limited(0.0);
    const drc::Violation crossing = only(checked(across, Check::CopperEdgeClearance, "", &none));
    CHECK(near(crossing.measurement->measured, 0.0));
    CHECK(near(crossing.measurement->required, 0.0));
    CHECK(checked(parsed(edgeRect() + track(0.1)), Check::CopperEdgeClearance, "", &none).violations.size() == 1);
    // ...but however close it comes short of that, passes.
    CHECK(checked(parsed(edgeRect() + track(0.1001)), Check::CopperEdgeClearance, "", &none).violations.empty());
    CHECK(checked(across, Check::CopperEdgeClearance, "(rule \"edge\" (constraint edge_clearance (min 0mm)))").violations.size() == 1);
    // The tolerance does not make a contact of less than it pass.
    CHECK(checked(across, Check::CopperEdgeClearance, "(rule \"edge\" (constraint edge_clearance (min 0.0001mm)))").violations.size() == 1);
}

TEST_CASE("board edge: copper crossing it measures nothing") {
    const std::string across = "(segment (start 10 -1) (end 10 1) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const drc::Report report = checked(parsed(edgeRect() + across), bothEdgeChecks);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::CopperEdgeClearance);
    CHECK(near(violation.measurement->measured, 0.0));
    // Where its sides cross the edge, the least by x.
    CHECK(violation.marker->xNanometres == 9900000);
    CHECK(violation.marker->yNanometres == 0);
}

TEST_CASE("board edge: one finding for an item, of the nearest obstacle") {
    // Near two sides of the board, of separate lines: the nearer alone.
    const std::string square = edgeLine(0, 0, 20, 0, highUuid) + edgeLine(20, 0, 20, 20, highestUuid) + edgeLine(20, 20, 0, 20, fourthUuid) + edgeLine(0, 20, 0, 0, fifthUuid);
    const std::string corner = "(segment (start 0.45 0.35) (end 5 0.35) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const drc::Violation nearer = only(checked(parsed(square + corner), Check::CopperEdgeClearance));
    CHECK(near(nearer.measurement->measured, 0.25));
    CHECK(nearer.items[0].uuid.str() == highUuid);

    // Equally near, it goes by neither the order of the file nor the UUIDs' alone.
    const std::string above = edgeLine(0, 0, 20, 0, highUuid);
    const std::string below = edgeLine(0, 20, 20, 20, highestUuid);
    const std::string between = "(segment (start 5 10) (end 15 10) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const std::string far = "(rule \"far\" (constraint edge_clearance (min 12mm)))";
    const drc::Violation oneWay = only(checked(parsed(above + below + between), Check::CopperEdgeClearance, far));
    const drc::Violation otherWay = only(checked(parsed(below + above + between), Check::CopperEdgeClearance, far));
    CHECK(oneWay.items[0].uuid.str() == highUuid);
    CHECK(*oneWay.marker == *otherWay.marker);

    // A through via's land, the same on every layer, once, named by the first.
    const drc::Report through = checked(parsed(edgeRect() + via(10, 0.6)), Check::CopperEdgeClearance);
    const drc::Violation land = only(through);
    CHECK(near(land.measurement->measured, 0.3));
    CHECK(countOn(through, "F.Cu") == 1);

    // Lands of different sizes find one item, obstacle and place: one finding, of the nearest.
    const std::string stack = "(via (at 10 0.6) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid +
                              "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 0.8)) (layer \"B.Cu\" (size 0.6))))\n";
    const drc::Report records = checked(parsed(edgeRect() + stack), Check::CopperEdgeClearance);
    CHECK(near(only(records).measurement->measured, 0.2));
    CHECK(countOn(records, "In1.Cu") == 1);

    // Copper on two layers finding different places is two findings.
    const std::string twoLayers = "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(0, 0, 20, 20) + ") (fill yes) (filled_polygon (layer \"F.Cu\") " +
                                  polygon(5, 0.2, 10, 5) + ") (filled_polygon (layer \"B.Cu\") " + polygon(12, 0.2, 15, 5) + "))\n";
    const drc::Report places = checked(parsed(edgeRect() + twoLayers), Check::CopperEdgeClearance);
    CHECK(places.violations.size() == 2);
    CHECK(countOn(places, "F.Cu") == 1);
    CHECK(countOn(places, "B.Cu") == 1);
}

TEST_CASE("board edge: all copper takes part, but for connector and castellated pads") {
    // One with no land between its ends is the same.
    CHECK(checked(parsed(edgeRect() + via(10, 0.6, "(start_end_only yes)")), Check::CopperEdgeClearance).violations.size() == 1);

    // A pad's land.
    const drc::Violation land = only(checked(parsed(edgeRect() + footprint(10, 0.9, pad())), Check::CopperEdgeClearance));
    CHECK(near(land.measurement->measured, 0.4));
    CHECK(land.items[1].reference == (ItemReference{1, 1}));
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.9, pad("connect"))), Check::CopperEdgeClearance).violations.empty());
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.9, pad("smd", "(property pad_prop_castellated)"))), Check::CopperEdgeClearance).violations.empty());
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.9, pad("smd", "(property pad_prop_heatsink)"))), Check::CopperEdgeClearance).violations.size() == 1);

    // A copper graphic, and one on another layer, which is none of its business.
    CHECK(checked(parsed(edgeRect() + line(0.4, "F.Cu")), Check::CopperEdgeClearance).violations.size() == 1);
    CHECK(checked(parsed(edgeRect() + line(0.4, "F.SilkS")), Check::CopperEdgeClearance).violations.empty());

    // A barcode, text, a text box, a dimension and a table on copper.
    const std::string barcode = "(barcode (at 10 1) (size 4 4) (layer \"F.Cu\") (text \"HELLO\") (code \"qr\") (ecc_level \"M\"))\n";
    CHECK(checked(parsed(edgeRect() + barcode), Check::CopperEdgeClearance).violations.size() == 1);
    CHECK(checked(parsed(edgeRect() + text(10, 0.2, "F.Cu")), Check::CopperEdgeClearance).violations.size() == 1);
    // Their copper starts some way in from where they are placed.
    const std::string wide = "(rule \"edge\" (constraint edge_clearance (min 2mm)))";
    const std::string box = "(gr_text_box \"note\" (start 5 0.2) (end 9 3) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))\n";
    CHECK(checked(parsed(edgeRect() + box), Check::CopperEdgeClearance, wide).violations.size() == 1);
    const std::string dimension = "(dimension (type aligned) (layer \"F.Cu\") (pts (xy 5 0.2) (xy 9 0.2)) (height 2) "
                                  "(style (thickness 0.2) (arrow_length 1) (extension_offset 0.5) (extension_height 0.5) (arrow_direction outward)))\n";
    CHECK(checked(parsed(edgeRect() + dimension), Check::CopperEdgeClearance, wide).violations.size() == 1);

    // A table and its cells are measured apart: its border, and the text in each.
    const auto table = [](const std::string& note) {
        return "(table (column_count 1) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (column_widths 4) (row_heights 3) "
               "(cells (table_cell \"" + note + "\" (start 5 0.2) (end 9 3.2) (span 1 1) (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (effects (font (size 1 1))))))\n";
    };
    const drc::Report parts = checked(parsed(edgeRect() + table("note")), Check::CopperEdgeClearance, wide);
    REQUIRE(parts.violations.size() == 2);
    // Its own body is the whole of it, so an obstacle inside it is in contact with it.
    const std::string insideTable = "(gr_circle (center 7 1.5) (end 7.2 1.5) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"" + fifthUuid + "\"))\n";
    CHECK(near(only(checked(parsed(insideTable + table("")), Check::CopperEdgeClearance)).measurement->measured, 0.0));
    CHECK(std::ranges::count_if(parts.violations, [](const drc::Violation& one) { return one.items[1].reference.cell.has_value(); }) == 1);
    for (const auto& one : parts.violations) {
        // Its border comes nearer than the text in its cell.
        CHECK((one.items[1].reference.cell ? one.measurement->measured > 0.3 : one.measurement->measured < 0.3));
        CHECK(one.marker->items[1].str() == (one.items[1].reference.cell ? highestUuid : lowUuid));
    }
    // An empty cell has no body.
    CHECK(checked(parsed(edgeRect() + table("")), Check::CopperEdgeClearance, wide).violations.size() == 1);

    // Footprint text is measured if it shows; hidden, of any kind, it is a field not there.
    const auto fpText = [](const std::string& role, const std::string& extra) {
        return "(fp_text " + role + " \"note\" (at 0 0) (layer \"F.Cu\") " + extra + " (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    };
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.2, fpText("user", ""))), Check::CopperEdgeClearance).violations.size() == 1);
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.2, fpText("user", "(hide yes)"))), Check::CopperEdgeClearance).violations.empty());
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.2, fpText("reference", "(hide yes)"))), Check::CopperEdgeClearance).violations.empty());
    const std::string field = "(property \"Note\" \"x\" (at 0 0) (layer \"F.Cu\") (hide yes) (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))";
    CHECK(checked(parsed(edgeRect() + footprint(10, 0.2, field)), Check::CopperEdgeClearance).violations.empty());

    // A rule area is no copper.
    const std::string keepout = "(zone (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints not_allowed)) (polygon " +
                                polygon(-1, -1, 21, 21) + "))\n";
    CHECK(checked(parsed(edgeRect() + keepout), Check::CopperEdgeClearance).violations.empty());
}

TEST_CASE("board edge: a layer with no land for a via or pad is measured by its drill") {
    // A land narrower than its drill leaves no copper on any layer, so the drill is its body.
    const auto narrow = [](double x, double y) {
        return "(via (at " + number(x) + " " + number(y) + ") (size 0.2) (drill 0.3) (start_end_only yes) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    };
    const drc::Report report = checked(parsed(edgeRect() + narrow(10, 0.6)), Check::CopperEdgeClearance);
    const drc::Violation inner = only(report);
    CHECK(near(inner.measurement->measured, 0.45));
    CHECK(countOn(report, "F.Cu") == 1);
    CHECK(std::holds_alternative<drc::Hole>(inner.items[1].part));
    CHECK(drc::itemName(inner.items[1], parsed(edgeRect() + narrow(10, 0.6))) == "via hole");
    // Where its land is the nearer, that is what is reported, from the outer layer.
    CHECK(countOn(checked(parsed(edgeRect() + via(10, 0.6, "(start_end_only yes)")), Check::CopperEdgeClearance), "F.Cu") == 1);

    // So too for what is outside, and if that one shape meets the board, the item passes.
    CHECK(checked(parsed(edgeRect() + narrow(-0.12, 10)), Check::CopperOutsideBoard).violations.empty());
    CHECK(checked(parsed(edgeRect() + narrow(-1, 10)), Check::CopperOutsideBoard).violations.size() == 1);
}

TEST_CASE("board edge: holes are no test of their own") {
    // A hole with no copper has nothing to report, of either kind.
    CHECK(checked(parsed(edgeRect() + mountingHole(10, 0.9)), bothEdgeChecks).violations.empty());
    CHECK(checked(parsed(edgeRect() + mountingHole(30, 30)), bothEdgeChecks).violations.empty());
    const std::string slot = footprint(10, 1.9, "(pad \"\" np_thru_hole oval (at 0 0) (size 1 3) (drill oval 1 3) (layers \"*.Cu\") (uuid \"" + lowUuid + "\"))");
    CHECK(checked(parsed(edgeRect() + slot), bothEdgeChecks).violations.empty());

    // A land is measured, and its hole inside it not as well.
    const drc::Violation land = only(checked(parsed(edgeRect() + via(10, 0.6)), Check::CopperEdgeClearance));
    CHECK(std::ranges::none_of(land.items, [](const drc::ViolationItem& item) { return std::holds_alternative<drc::Hole>(item.part); }));

    // Nor does what opens a hole up reach out of its land's measure.
    CHECK(checked(parsed(edgeRect() + via(10, 2, "(front_post_machining counterbore (size 3.4) (depth 0.5))")), Check::CopperEdgeClearance).violations.empty());
}

TEST_CASE("board edge: what is drawn on Margin is an obstacle, stroke and all") {
    const auto margin = [](double width, const std::string& extra = "") {
        return "(gr_line (start 3 2) (end 17 2) (stroke (width " + number(width) + ") (type solid)) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n" + extra;
    };
    // 1.1 to the edge of the stroke at 1.5, from the track's at 1.1.
    const drc::Violation stroked = only(checked(parsed(edgeRect() + margin(1) + track(1)), Check::CopperEdgeClearance));
    CHECK(near(stroked.measurement->measured, 0.4));
    CHECK(stroked.items[0].uuid.str() == highestUuid);
    // Where Edge.Cuts' would be measured from its centre line, and this passes.
    CHECK(checked(parsed(edgeRect() + edgeRect(3, 2, 17, 18, highestUuid, 1.0) + track(1)), Check::CopperEdgeClearance).violations.empty());

    // A rectangle not filled is its stroke, so has nothing to say of what is well inside it.
    const std::string open = "(gr_rect (start 2 2) (end 18 18) (stroke (width 0.2) (type solid)) (fill no) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(edgeRect() + open + track(10)), Check::CopperEdgeClearance).violations.empty());
    // Filled, it does.
    const std::string solid = "(gr_rect (start 2 2) (end 18 18) (stroke (width 0.2) (type solid)) (fill yes) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(near(only(checked(parsed(edgeRect() + solid + track(10)), Check::CopperEdgeClearance)).measurement->measured, 0.0));

    // Hatched, a rectangle or polygon is still only its stroke, and its hatch marks nothing.
    const std::string hatched = "(gr_rect (start 2 2) (end 18 18) (stroke (width 0.2) (type solid)) (fill hatch) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(edgeRect() + hatched + track(10)), Check::CopperEdgeClearance).violations.empty());
    CHECK(near(only(checked(parsed(edgeRect() + hatched + track(2.6)), Check::CopperEdgeClearance)).measurement->measured, 0.4));
    // But a circle or ellipse hatched is the region it holds.
    const std::string hatchedCircle = "(gr_circle (center 10 10) (end 15 10) (stroke (width 0.2) (type solid)) (fill hatch) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(near(only(checked(parsed(edgeRect() + hatchedCircle + track(10)), Check::CopperEdgeClearance)).measurement->measured, 0.0));
    // An arc filled is still a curve, stroked.
    const std::string filledArc = "(gr_arc (start 3 15) (mid 10 8) (end 17 15) (stroke (width 0.2) (type solid)) (fill yes) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(edgeRect() + filledArc + track(13)), Check::CopperEdgeClearance).violations.empty());

    // It is no part of the outline, so says nothing of what is outside.
    const std::string around = "(gr_rect (start -9 -9) (end 29 29) (stroke (width 0.2) (type solid)) (fill no) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(checked(parsed(edgeRect() + around), Check::InvalidOutline).violations.empty());
    CHECK(checked(parsed(edgeRect() + around + track(-5)), Check::CopperOutsideBoard).violations.size() == 1);

    // Text on it, or on Edge.Cuts, is no obstacle.
    CHECK(checked(parsed(edgeRect() + text(10, 5, "Margin", highestUuid) + track(5)), Check::CopperEdgeClearance).violations.empty());
    CHECK(checked(parsed(edgeRect() + text(10, 5, "Edge.Cuts", highestUuid) + track(5)), Check::CopperEdgeClearance).violations.empty());

    // A rule can tell it from the edge.
    const std::string forMargin = "(rule \"margin\" (constraint edge_clearance (min 3mm)) (condition \"A.Layer == 'Margin'\"))";
    CHECK(only(checked(parsed(edgeRect() + margin(1) + track(5)), Check::CopperEdgeClearance, forMargin)).measurement->source.name == "margin");
}

TEST_CASE("board edge: a filled Edge.Cuts shape is tested as what it fills") {
    CHECK(checked(parsed(edgeRect() + track(10)), Check::CopperEdgeClearance).violations.empty());
    const std::string solid = edgeRect(2, 2, 18, 18, highestUuid, 0.1, "yes");
    const drc::Violation inside = only(checked(parsed(edgeRect() + solid + track(10)), Check::CopperEdgeClearance));
    CHECK(near(inside.measurement->measured, 0.0));
    CHECK(inside.items[0].uuid.str() == highestUuid);
    // Clear of it, it is measured as any other.
    const std::string small = edgeRect(2, 2, 18, 8, highestUuid, 0.1, "yes");
    CHECK(near(only(checked(parsed(edgeRect() + small + track(8.3)), Check::CopperEdgeClearance)).measurement->measured, 0.2));
    // And it is still a loop of the outline.
    CHECK(checked(parsed(edgeRect() + solid), Check::InvalidOutline).violations.empty());
    // Hatched, a rectangle is its centre line, and a circle what it holds.
    CHECK(checked(parsed(edgeRect() + edgeRect(2, 2, 18, 18, highestUuid, 0.1, "hatch") + track(10)), Check::CopperEdgeClearance).violations.empty());
    const std::string hatchedCircle = "(gr_circle (center 10 10) (end 15 10) (stroke (width 0.2) (type solid)) (fill hatch) (layer \"Edge.Cuts\") (uuid \"" + highestUuid + "\"))\n";
    CHECK(near(only(checked(parsed(edgeRect() + hatchedCircle + track(10)), Check::CopperEdgeClearance)).measurement->measured, 0.0));
}

TEST_CASE("board edge: a stored fill is measured, however stale") {
    const drc::Violation near_ = only(checked(parsed(edgeRect() + filledZone(0.2, 0.2, 19.8, 19.8)), Check::CopperEdgeClearance));
    CHECK(near(near_.measurement->measured, 0.2));
    CHECK(std::holds_alternative<drc::FillPart>(near_.items[1].part));
    // A fill over the whole board has every edge within it.
    const drc::Violation over = only(checked(parsed(edgeRect() + filledZone(-1, -1, 21, 21)), Check::CopperEdgeClearance));
    CHECK(near(over.measurement->measured, 0.0));
    // A zone's outline is not its fill.
    const std::string unfilled = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(-1, -1, 21, 21) + "))\n";
    CHECK(checked(parsed(edgeRect() + unfilled), Check::CopperEdgeClearance).violations.empty());
}

TEST_CASE("board edge: a fresh fill passes") {
    const std::string circle = "(gr_circle (center 10 10) (end 20 10) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"" + highUuid + "\"))\n";
    for (const std::string& outline : {edgeRect(), circle}) {
        qicad::Board board = parsed(outline + unfilledZone());
        const qicad::Environment environment;
        refill(board, environment);
        CHECK(checked(board, bothEdgeChecks).violations.empty());
        // And it is there to pass.
        CHECK(!checked(board, Check::CopperEdgeClearance, "(rule \"edge\" (constraint edge_clearance (min 1mm)))").violations.empty());
    }
}

TEST_CASE("board edge: what a fresh fill does not keep clear of, it reports") {
    // With nothing required, it is clipped to the edge, so is in contact with it.
    const qicad::Project none = limited(0.0);
    {
        qicad::Environment environment;
        environment.project = &none;
        qicad::Board board = parsed(edgeRect() + unfilledZone());
        refill(board, environment);
        CHECK(near(only(checked(board, Check::CopperEdgeClearance, "", &none)).measurement->measured, 0.0));
    }
    // And filling keeps clear of Edge.Cuts alone, not of Margin.
    {
        const qicad::Environment environment;
        qicad::Board board = parsed(edgeRect() + "(gr_line (start 3 2) (end 17 2) (stroke (width 1) (type solid)) (layer \"Margin\") (uuid \"" + highestUuid + "\"))\n" + unfilledZone());
        refill(board, environment);
        CHECK(only(checked(board, Check::CopperEdgeClearance)).items[0].uuid.str() == highestUuid);
    }
}

TEST_CASE("board edge: a fresh fill still passes written and read back, flattened") {
    // Curves on both sides of it: the board's rounded corner, which it stays inside, and a
    // cutout, which it goes around.
    const std::string outline = edgeLine(5, 0, 20, 0, highUuid) + edgeLine(20, 0, 20, 20, highestUuid) + edgeLine(20, 20, 0, 20, fourthUuid) + edgeLine(0, 20, 0, 5, fifthUuid) +
                                "(gr_arc (start 0 5) (mid 1.464466 1.464466) (end 5 0) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\") (uuid \"00000000-0000-0000-0000-00000000000f\"))\n"
                                "(gr_circle (center 10 10) (end 13 10) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"00000000-0000-0000-0000-000000000010\"))\n";
    qicad::Board board = parsed(outline + unfilledZone());
    CHECK(checked(board, Check::InvalidOutline).violations.empty());
    const qicad::Environment environment;
    refill(board, environment);
    CHECK(checked(board, bothEdgeChecks).violations.empty());
    auto written = board.serialize();
    REQUIRE_OK(written);
    auto reread = qicad::Board::parse(*written);
    REQUIRE_OK(reread);
    CHECK(checked(*reread, bothEdgeChecks).violations.empty());
}

TEST_CASE("board edge: the DesignRules job says the same, of its own fills") {
    const qicad::CustomRules rules = rulesOf("(rule \"silk\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Layer == 'F.SilkS'\"))");
    qicad::Board board = parsed(edgeRect() + unfilledZone() + track(0.4, highestUuid, "VCC") + track(-10, fourthUuid, "VCC") + line(5, "F.SilkS", fifthUuid) +
                                line(5.3, "F.SilkS", "00000000-0000-0000-0000-00000000000f"));
    const qicad::Environment environment;
    board.setStandardInputs(environment, &rules);
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    REQUIRE(!board.jobError(qicad::board::JobKind::DesignRules));
    const auto report = board.designRuleReport();
    REQUIRE(report != nullptr);
    CHECK(report->measured == drc::MeasuredFills::Authoritative);
    CHECK(countOf(*report, Check::CopperEdgeClearance) == 1);
    CHECK(countOf(*report, Check::CopperOutsideBoard) == 1);
    CHECK(countOf(*report, Check::PhysicalClearance) == 1);
    // The fill the job made kept clear of the edge: what is too close is the track.
    for (const auto& violation : report->violations) {
        if (violation.check == Check::CopperEdgeClearance) {
            CHECK(violation.items[1].net == "VCC");
        }
    }
}

TEST_CASE("board edge: a footprint's Edge.Cuts shape is an edge like any other") {
    const std::string cutout = footprint(10, 10, "(fp_circle (center 0 0) (end 1 0) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"" + highestUuid + "\"))");
    const qicad::Board board = parsed(edgeRect() + cutout + track(8.7));
    const drc::Violation violation = only(checked(board, Check::CopperEdgeClearance));
    CHECK(near(violation.measurement->measured, 0.2));
    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[0].uuid.str() == highestUuid);
    CHECK(violation.items[0].reference == (ItemReference{1, 1}));
    CHECK(drc::itemName(violation.items[0], board) == "board edge of U7");
    CHECK(checked(board, Check::InvalidOutline).violations.empty());
}

TEST_CASE("board edge: an invalid outline is still compared with, but has no outside") {
    const std::string open = edgeLine(0, 0, 20, 0, highUuid) + edgeLine(20, 0, 20, 20, highestUuid);
    const std::string farAway = "(segment (start 50 50) (end 60 50) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const drc::Report report = checked(parsed(open + track(0.4) + farAway), bothEdgeChecks);
    CHECK(countOf(report, Check::CopperEdgeClearance) == 1);
    CHECK(countOf(report, Check::CopperOutsideBoard) == 0);
    CHECK(report.skipped.empty());
}

// --- copper outside the board -------------------------------------------------------------

TEST_CASE("board edge: copper wholly outside is one result, as well as any other") {
    const drc::Violation violation = only(checked(parsed(edgeRect() + track(-10)), bothEdgeChecks));
    CHECK(violation.check == Check::CopperOutsideBoard);
    REQUIRE(violation.items.size() == 1);
    CHECK(violation.items[0].uuid.str() == lowUuid);
    CHECK(violation.marker->type == drc::MarkerType::CopperOutsideBoard);
    CHECK(violation.marker->items.size() == 1);
    CHECK(!violation.measurement.has_value());
    // At its stored position, and on the one layer it is on.
    CHECK(violation.marker->xNanometres == 5000000);
    CHECK(violation.marker->yNanometres == -10000000);
    CHECK(violation.locations.front().layer == std::optional<std::string>("F.Cu"));
    CHECK(drc::defaultSeverity(Check::CopperOutsideBoard) == qicad::Severity::Warning);
    CHECK(drc::markerCompatibility(Check::CopperOutsideBoard) == drc::MarkerCompatibility::Stable);

    // Close by, it is that and too close: neither stands in for the other.
    const drc::Report nearby = checked(parsed(edgeRect() + track(-0.2)), bothEdgeChecks);
    CHECK(nearby.violations.size() == 2);
    CHECK(countOf(nearby, Check::CopperOutsideBoard) == 1);
    CHECK(countOf(nearby, Check::CopperEdgeClearance) == 1);

    // Touching it from outside is contact, so is not outside.
    const drc::Violation touching = only(checked(parsed(edgeRect() + track(-0.1)), bothEdgeChecks));
    CHECK(touching.check == Check::CopperEdgeClearance);
    // Inside, or crossing, is not outside either.
    CHECK(checked(parsed(edgeRect() + track(10)), Check::CopperOutsideBoard).violations.empty());
    CHECK(checked(parsed(edgeRect() + track(0)), Check::CopperOutsideBoard).violations.empty());
}

TEST_CASE("board edge: a cutout is outside, and an island in it is not") {
    const std::string cutout = edgeRect() + edgeRect(4, 4, 16, 16, highestUuid);
    CHECK(only(checked(parsed(cutout + track(10)), Check::CopperOutsideBoard)).check == Check::CopperOutsideBoard);
    const std::string island = edgeRect(6, 6, 14, 14, fourthUuid);
    const std::string onIsland = "(segment (start 8 10) (end 12 10) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(cutout + island + onIsland), bothEdgeChecks).violations.empty());
}

TEST_CASE("board edge: an item outside reports once, whatever layers it is on") {
    const drc::Violation throughVia = only(checked(parsed(edgeRect() + via(30, 30)), Check::CopperOutsideBoard));
    CHECK(throughVia.marker->xNanometres == 30000000);
    CHECK(throughVia.marker->yNanometres == 30000000);
    // No one layer to name.
    CHECK(drc::layersOf(throughVia).empty());

    // A pad, where it is on the board.
    const std::string offset = "(pad \"1\" smd rect (at 1 2) (size 1 1) (layers \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))";
    const drc::Violation outsidePad = only(checked(parsed(edgeRect() + footprint(30, 30, offset)), Check::CopperOutsideBoard));
    CHECK(outsidePad.marker->xNanometres == 31000000);
    CHECK(outsidePad.marker->yNanometres == 32000000);

    // An item any of whose copper is on the board passes, the rest of it outside or not.
    const std::string reaches = "(via (at -0.3 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid +
                                "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 1.0)) (layer \"B.Cu\" (size 0.3))))\n";
    CHECK(checked(parsed(edgeRect() + reaches), Check::CopperOutsideBoard).violations.empty());
    const std::string staysOut = "(via (at -2 10) (size 0.3) (drill 0.1) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" + lowUuid +
                                 "\") (padstack (mode front_inner_back) (layer \"Inner\" (size 1.0)) (layer \"B.Cu\" (size 0.3))))\n";
    CHECK(checked(parsed(edgeRect() + staysOut), Check::CopperOutsideBoard).violations.size() == 1);
}

TEST_CASE("board edge: what is outside goes by its copper, and takes no zone") {
    // A zone's fill is taken to have been clipped, however stale it is.
    CHECK(checked(parsed(edgeRect() + filledZone(30, 30, 40, 40)), Check::CopperOutsideBoard).violations.empty());
    CHECK(checked(parsed(edgeRect() + filledZone(-1, -1, 21, 21)), Check::CopperOutsideBoard).violations.empty());
    // A ring around the board has nothing on it, though its box holds it all.
    const std::string ring = "(gr_rect (start -5 -5) (end 25 25) (stroke (width 0.2) (type solid)) (fill no) (layer \"F.Cu\") (uuid \"" + lowUuid + "\"))\n";
    const drc::Violation around = only(checked(parsed(edgeRect() + ring), Check::CopperOutsideBoard));
    CHECK(around.items.size() == 1);
    CHECK(around.marker->xNanometres == -5000000);
    CHECK(around.marker->yNanometres == -5000000);
    // A rectangle filled over it has.
    const std::string filled = "(gr_rect (start -5 -5) (end 25 25) (stroke (width 0.2) (type solid)) (fill yes) (layer \"F.Cu\") (uuid \"" + lowUuid + "\"))\n";
    CHECK(checked(parsed(edgeRect() + filled), Check::CopperOutsideBoard).violations.empty());
    // Text is copper too, and a connector pad left out as it is from the edge.
    CHECK(checked(parsed(edgeRect() + text(30, 30, "F.Cu")), Check::CopperOutsideBoard).violations.size() == 1);
    CHECK(checked(parsed(edgeRect() + footprint(30, 30, pad("connect"))), Check::CopperOutsideBoard).violations.empty());
}

TEST_CASE("board edge: an item outside is marked at its stored position") {
    const auto markedAt = [](const std::string& item) {
        const drc::Violation violation = only(checked(parsed(edgeRect() + item), Check::CopperOutsideBoard));
        return std::pair{violation.marker->xNanometres, violation.marker->yNanometres};
    };
    const std::string stroke = " (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (uuid \"" + lowUuid + "\"))\n";
    const std::pair<std::int64_t, std::int64_t> expected{31000000, 32000000};
    // A line, rectangle or curve where it starts.
    CHECK(markedAt("(gr_line (start 31 32) (end 35 32)" + stroke) == expected);
    CHECK(markedAt("(gr_rect (start 31 32) (end 35 36) (fill no)" + stroke) == expected);
    CHECK(markedAt("(gr_rect (start 31 32) (end 35 36) (radius 1) (fill no)" + stroke) == expected);
    CHECK(markedAt("(gr_curve (pts (xy 31 32) (xy 32 33) (xy 33 33) (xy 34 32))" + stroke) == expected);
    // A polygon at its first vertex.
    CHECK(markedAt("(gr_poly (pts (xy 31 32) (xy 35 32) (xy 35 36)) (fill no)" + stroke) == expected);
    // An arc or circle at its centre.
    CHECK(markedAt("(gr_arc (start 30 32) (mid 31 31) (end 32 32)" + stroke) == expected);
    CHECK(markedAt("(gr_circle (center 31 32) (end 33 32) (fill no)" + stroke) == expected);
    // Text and barcodes where they are placed, in a footprint on the board.
    CHECK(markedAt(text(31, 32, "F.Cu")) == expected);
    CHECK(markedAt("(barcode (at 31 32) (size 4 4) (layer \"F.Cu\") (text \"HELLO\") (code \"qr\") (ecc_level \"M\"))\n") == expected);
    CHECK(markedAt(footprint(30, 30, "(fp_line (start 1 2) (end 3 2)" + stroke)) == expected);
    // A dimension at its start.
    CHECK(markedAt("(dimension (type aligned) (layer \"F.Cu\") (pts (xy 31 32) (xy 35 32)) (height 2) "
                   "(style (thickness 0.2) (arrow_length 1) (extension_offset 0.5) (extension_height 0.5) (arrow_direction outward)))\n") == expected);
    // A hidden field is not an item to be outside.
    CHECK(checked(parsed(edgeRect() + footprint(30, 30, "(fp_text user \"note\" (at 1 2) (layer \"F.Cu\") (hide yes) (uuid \"" + lowUuid + "\") (effects (font (size 1 1))))")), Check::CopperOutsideBoard).violations.empty());
    // A table, as the first of its cells, and each cell, as itself.
    const std::string table = "(table (column_count 1) (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (column_widths 4) (row_heights 3 3) (cells "
                              "(table_cell \"note\" (start 31 32) (end 35 35) (span 1 1) (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (effects (font (size 1 1)))) "
                              "(table_cell \"note\" (start 31 35) (end 35 38) (span 1 1) (layer \"F.Cu\") (uuid \"" + fourthUuid + "\") (effects (font (size 1 1))))))\n";
    const drc::Report parts = checked(parsed(edgeRect() + table), Check::CopperOutsideBoard);
    CHECK(parts.violations.size() == 3);
    for (const auto& part : parts.violations) {
        CHECK(part.marker->yNanometres == (part.marker->items[0].str() == fourthUuid ? 35000000 : 32000000));
    }
}

TEST_CASE("board edge: reports read as what they are") {
    const qicad::Board board = parsed(edgeRect() + track(0.4));
    const drc::Report report = checked(board, Check::CopperEdgeClearance);
    const auto groups = drc::groupViolations(report);
    REQUIRE(groups.size() == 1);
    // The edge has no net to name.
    CHECK(groups[0].nets == std::vector<std::string>{"GND"});
    CHECK(drc::describe(groups[0]) == "Board edge clearance violation in GND");
    CHECK(drc::describe(*report.violations.begin(), board).find("board edge") != std::string::npos);

    const drc::Report faulty = checked(parsed(edgeLine(0, 0, 20, 0, lowUuid)), Check::InvalidOutline);
    const auto faults = drc::groupViolations(faulty);
    REQUIRE(faults.size() == 1);
    CHECK(faults[0].nets.empty());
    CHECK(drc::describe(faults[0]) == "Invalid board outline");
    CHECK(drc::markerCompatibility(Check::InvalidOutline) == drc::MarkerCompatibility::Unstable);
}

TEST_CASE("board edge: exclusions match their markers") {
    const qicad::Board board = parsed(edgeRect() + track(0.4));
    const drc::Violation violation = only(checked(board, Check::CopperEdgeClearance));
    const auto exclusion = drc::exclusion(violation);
    REQUIRE(exclusion.has_value());
    qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::CopperEdgeClearance, qicad::Severity::Error}};
    set.exclusions.push_back(*exclusion);
    auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    CHECK(only(*report).exclusion.has_value());
    CHECK(drc::totals(*report).excluded == 1);
}

// --- physical clearance ---------------------------------------------------------------

namespace {

    const std::string apart = "(rule \"apart\" (constraint physical_clearance (min 0.3mm)))";

}  // namespace

TEST_CASE("physical clearance: holds only by a rule, whatever the nets") {
    const qicad::Board sameNet = parsed(track(0) + track(0.3, highUuid));
    CHECK(checked(sameNet, Check::PhysicalClearance).violations.empty());
    const drc::Report report = checked(sameNet, Check::PhysicalClearance, apart);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::PhysicalClearance);
    CHECK(near(violation.measurement->measured, 0.1));
    CHECK(near(violation.measurement->required, 0.3));
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::Rule);
    CHECK(violation.measurement->source.name == "apart");
    CHECK(countOn(report, "F.Cu") == 1);
    // The marker of a clearance, UUIDs ascending.
    CHECK(violation.marker->type == drc::MarkerType::Clearance);
    REQUIRE(violation.items.size() == 2);
    CHECK(violation.items[0].uuid.str() == lowUuid);
    CHECK(violation.items[1].uuid.str() == highUuid);
    CHECK(drc::describe(drc::groupViolations(report)[0]) == "Physical clearance violation in GND");

    CHECK(only(checked(parsed(track(0) + track(0.3, highUuid, "VCC")), Check::PhysicalClearance, apart)).check == Check::PhysicalClearance);
    // Clear of it, or asked for nothing, passes.
    CHECK(checked(parsed(track(0) + track(0.6, highUuid)), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(sameNet, Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min -1mm)))").violations.empty());
    CHECK(checked(sameNet, Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min 0mm)))").violations.empty());
    // Items on different layers have nothing to compare.
    CHECK(checked(parsed(track(0) + track(0.3, highUuid, "GND", "B.Cu")), Check::PhysicalClearance, apart).violations.empty());
    // Not run if not asked for.
    CHECK(checked(sameNet, Check::Clearance, apart).violations.empty());
}

TEST_CASE("physical clearance: nothing is excused") {
    // Copper that connects.
    const std::string joining = "(segment (start 15 0) (end 20 0) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    const drc::Violation connected = only(checked(parsed(track(0) + joining), Check::PhysicalClearance, apart));
    CHECK(near(connected.measurement->measured, 0.0));
    REQUIRE(connected.locations.size() == 1);
    CHECK(connected.locations[0].region.has_value());
    // A pad in a fill of its net, which filling connects rather than clears.
    const std::string padHere = footprint(10, 10, "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))");
    CHECK(near(only(checked(parsed(filledZone(0, 0, 20, 20) + padHere), Check::PhysicalClearance, apart)).measurement->measured, 0.0));
    // Two pads of a net tie, and two pads of one number.
    const auto twoPads = [](const std::string& first, const std::string& second, const std::string& extra) {
        return footprint(10, 10, extra + " (pad \"" + first + "\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n  (pad \"" + second +
                                     "\" smd rect (at 1 0) (size 1 1) (layers \"F.Cu\") (net \"VCC\") (uuid \"" + highUuid + "\"))");
    };
    CHECK(checked(parsed(twoPads("1", "2", "(net_tie_pad_groups \"1,2\")")), Check::PhysicalClearance, apart).violations.size() == 1);
    CHECK(checked(parsed(twoPads("1", "1", "")), Check::PhysicalClearance, apart).violations.size() == 1);
    // Two items of one footprint on its silkscreen.
    const std::string drawn = footprint(10, 10, "(fp_line (start 0 0) (end 5 0) (stroke (width 0.2) (type solid)) (layer \"F.SilkS\") (uuid \"" + lowUuid +
                                                    "\"))\n  (fp_line (start 0 0.3) (end 5 0.3) (stroke (width 0.2) (type solid)) (layer \"F.SilkS\") (uuid \"" + highUuid + "\"))");
    const std::string lines = "(rule \"apart\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Type == 'Graphic' && B.Type == 'Graphic'\"))";
    CHECK(checked(parsed(drawn), Check::PhysicalClearance, lines).violations.size() == 1);
}

TEST_CASE("physical clearance: no tolerance, only exactly its distance passes") {
    const qicad::CustomRules rules = rulesOf(apart);
    const auto at = [&](double y, double epsilon) {
        return checked(parsed(track(0) + track(y, highUuid)), std::vector<Check>{Check::PhysicalClearance}, &rules, nullptr, epsilon).violations.size();
    };
    // Whatever tolerance the rest are set to, and to the nanometre.
    CHECK(at(0.4996, 0.0005) == 1);
    CHECK(at(0.4996, 0.0) == 1);
    CHECK(at(0.49999, 0.0005) == 1);
    CHECK(at(0.499999, 0.0005) == 1);
    // A distance is not rounded to the grid before it is compared: these lie on it, and are
    // 300000.89 nm apart, within a nanometre of what is asked for.
    const std::string diagonals = "(segment (start 0 0) (end 10 10) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n"
                                  "(segment (start 0.353554 -0.353554) (end 10.353554 9.646446) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(diagonals), Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min 0.3mm)))").violations.empty());
    CHECK(checked(parsed(diagonals), Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min 0.300001mm)))").violations.size() == 1);
    CHECK(at(0.5, 0.0005) == 0);
    CHECK(at(0.5, 0.0) == 0);
    CHECK(at(0.6, 0.0005) == 0);
}

TEST_CASE("physical clearance: takes in all on copper") {
    CHECK(checked(parsed(track(0) + text(10, 0.5, "F.Cu", highUuid)), Check::PhysicalClearance, apart).violations.size() == 1);
    CHECK(checked(parsed(track(0) + line(0.3, "F.Cu", highUuid)), Check::PhysicalClearance, apart).violations.size() == 1);
    // A pad and a via, even of one net.
    const std::string padHere = footprint(10, 1, "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))");
    CHECK(checked(parsed(track(0.4) + padHere), Check::PhysicalClearance, apart).violations.size() == 1);
    CHECK(checked(parsed(track(0, highUuid) + via(10, 0.5)), Check::PhysicalClearance, apart).violations.size() == 1);
    // A fill, by what is stored: a track of its own net lying in it.
    const drc::Violation inFill = only(checked(parsed(filledZone(0, 0, 20, 20) + track(10, highUuid)), Check::PhysicalClearance, apart));
    CHECK(near(inFill.measurement->measured, 0.0));
    CHECK(std::ranges::any_of(inFill.items, [](const drc::ViolationItem& item) { return std::holds_alternative<drc::FillPart>(item.part); }));
    // A zone's outline is no material.
    const std::string unfilled = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(0, 0, 20, 20) + "))\n";
    CHECK(checked(parsed(unfilled + track(10, highUuid)), Check::PhysicalClearance, apart).violations.empty());
    // Holes are for physical_hole_clearance: this one has no copper to compare.
    CHECK(checked(parsed(mountingHole(10, 0.5) + track(0, highUuid)), Check::PhysicalClearance, apart).violations.empty());

    // Footprint text is measured if it shows; hidden, of any kind, it is a field not there.
    const auto fpText = [](const std::string& role, const std::string& extra) {
        return footprint(10, 0.5, "(fp_text " + role + " \"note\" (at 0 0) (layer \"F.Cu\") " + extra + " (uuid \"" + highUuid + "\") (effects (font (size 1 1))))");
    };
    CHECK(checked(parsed(track(0) + fpText("user", "")), Check::PhysicalClearance, apart).violations.size() == 1);
    CHECK(checked(parsed(track(0) + fpText("user", "(hide yes)")), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(track(0) + fpText("value", "(hide yes)")), Check::PhysicalClearance, apart).violations.empty());
}

TEST_CASE("physical clearance: a table and each cell are bodies of their own") {
    const auto table = [](const std::string& first, const std::string& second, const std::string& layer = "F.Cu") {
        return "(table (column_count 1) (layer \"" + layer + "\") (uuid \"" + highUuid + "\") (column_widths 10) (row_heights 3 3) (cells "
               "(table_cell \"" + first + "\" (start 5 1) (end 15 4) (span 1 1) (layer \"" + layer + "\") (uuid \"" + highestUuid + "\") (effects (font (size 1 1)))) "
               "(table_cell \"" + second + "\" (start 5 4) (end 15 7) (span 1 1) (layer \"" + layer + "\") (uuid \"" + fourthUuid + "\") (effects (font (size 1 1))))))\n";
    };
    // A track along the top of it: its border is what is near, and no cell's text.
    const drc::Violation border = only(checked(parsed(table("", "") + track(0.8)), Check::PhysicalClearance, apart));
    CHECK(std::ranges::none_of(border.items, [](const drc::ViolationItem& item) { return item.reference.cell.has_value(); }));

    // Its own body is the whole of its outer rectangle, not just the lines of it.
    CHECK(near(only(checked(parsed(table("", "") + track(2.5)), Check::PhysicalClearance, apart)).measurement->measured, 0.0));

    // A wide rule finds the cell's text as well, and that by its own UUID.
    const std::string wide = "(rule \"wide\" (constraint physical_clearance (min 2mm)) (condition \"A.Type == 'Track' || B.Type == 'Track'\"))";
    const drc::Report both = checked(parsed(table("note", "") + track(0.8)), Check::PhysicalClearance, wide);
    REQUIRE(both.violations.size() == 2);
    const auto ofCell = std::ranges::find_if(both.violations, [](const drc::Violation& one) {
        return std::ranges::any_of(one.items, [](const drc::ViolationItem& item) { return item.reference.cell.has_value(); });
    });
    REQUIRE(ofCell != both.violations.end());
    CHECK(std::ranges::find(ofCell->marker->items, qicad::Uuid{highestUuid}) != ofCell->marker->items.end());

    // A rule can pick a cell out from its table.
    const std::string cellsOnly = "(rule \"cells\" (constraint physical_clearance (min 2mm)) (condition \"A.Type == 'Table Cell' || B.Type == 'Table Cell'\"))";
    const drc::Violation picked = only(checked(parsed(table("note", "") + track(0.8)), Check::PhysicalClearance, cellsOnly));
    CHECK(picked.measurement->source.name == "cells");

    // A cell holding a stroke, which KiCad's writer does not write, has a frame by it.
    const auto framed = [](const std::string& stroke) {
        return "(table (column_count 1) (layer \"F.Cu\") (uuid \"" + highUuid + "\") (column_widths 10) (row_heights 3) (cells "
               "(table_cell \"\" (start 5 1) (end 15 4) (span 1 1) " + stroke + " (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (effects (font (size 1 1))))))\n";
    };
    CHECK(checked(parsed(framed("") + track(0.8)), Check::PhysicalClearance, cellsOnly).violations.empty());
    const drc::Violation stroked = only(checked(parsed(framed("(stroke (width 0.2) (type solid))") + track(0.5)), Check::PhysicalClearance, cellsOnly));
    CHECK(near(stroked.measurement->measured, 0.3));
    // With no width it is still a line to be near, and with a negative one nothing.
    CHECK(near(only(checked(parsed(framed("(stroke (width 0) (type solid))") + track(0.5)), Check::PhysicalClearance, cellsOnly)).measurement->measured, 0.4));
    CHECK(checked(parsed(framed("(stroke (width -1) (type solid))") + track(0.5)), Check::PhysicalClearance, cellsOnly).violations.empty());

    // A cell is never compared with its own table, however close, though two of its cells are.
    const std::string unconditional = "(rule \"all\" (constraint physical_clearance (min 5mm)))";
    const drc::Report within = checked(parsed(table("note", "note")), Check::PhysicalClearance, unconditional);
    REQUIRE(within.violations.size() == 1);
    REQUIRE(within.violations.begin()->items.size() == 2);
    CHECK(within.violations.begin()->items[0].reference.cell.has_value());
    CHECK(within.violations.begin()->items[1].reference.cell.has_value());

    // And so on the other physical layers.
    CHECK(checked(parsed(table("note", "note", "F.SilkS")), Check::PhysicalClearance, unconditional).violations.size() == 1);
}

TEST_CASE("physical clearance: two zones are not compared") {
    CHECK(checked(parsed(filledZone(0, 0, 4, 20) + filledZone(4.2, 0, 10, 20, highUuid)), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(filledZone(0, 0, 10, 20) + filledZone(5, 0, 15, 20, highUuid)), Check::PhysicalClearance, apart).violations.empty());
}

TEST_CASE("physical clearance: the outer outlines of one zone's fill keep apart, with the tolerance") {
    const auto twoParts = [](double gap) {
        return "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + polygon(0, 0, 20, 20) + ") (fill yes) (filled_polygon (layer \"F.Cu\") " + polygon(0, 0, 5, 20) +
               ") (filled_polygon (layer \"F.Cu\") " + polygon(5 + gap, 0, 10, 20) + "))\n";
    };
    const drc::Report report = checked(parsed(twoParts(0.2)), Check::PhysicalClearance, apart);
    const drc::Violation violation = only(report);
    CHECK(violation.check == Check::PhysicalClearance);
    CHECK(near(violation.measurement->measured, 0.2));
    CHECK(near(violation.measurement->required, 0.3));
    // The zone alone, with where each part comes nearest.
    REQUIRE(violation.items.size() == 1);
    CHECK(violation.items[0].uuid.str() == lowUuid);
    CHECK(violation.marker->items.size() == 1);
    REQUIRE(violation.locations.size() == 2);
    CHECK(violation.locations[0].layer == std::optional<std::string>("F.Cu"));
    CHECK(near(std::abs(violation.locations[0].point.x() - violation.locations[1].point.x()), 0.2));
    CHECK(std::holds_alternative<drc::FillPart>(violation.items[0].part));

    // Apart enough passes, and within the tolerance as other pairs do not.
    CHECK(checked(parsed(twoParts(0.4)), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(twoParts(0.2996)), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(twoParts(0.2994)), Check::PhysicalClearance, apart).violations.size() == 1);
    // A rule that is not for it leaves it alone, and with none there is nothing to report.
    CHECK(checked(parsed(twoParts(0.2)), Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Type == 'Track'\"))").violations.empty());
    CHECK(checked(parsed(twoParts(0.2)), Check::PhysicalClearance).violations.empty());
    // The zone is A, and there is no B for a rule to ask of.
    CHECK(only(checked(parsed(twoParts(0.2)), Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Type == 'Zone'\"))")).measurement->source.name == "apart");
    CHECK(checked(parsed(twoParts(0.2)), Check::PhysicalClearance, "(rule \"apart\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Type == 'Zone' && B.Type == 'Zone'\"))").violations.empty());
    // An outer outline is not compared with itself: a neck of copper is no gap.
    CHECK(checked(parsed(filledZone(0, 0, 0.1, 20)), Check::PhysicalClearance, apart).violations.empty());
}

namespace {

    /// A zone on F.Cu whose stored fill is a 20 mm square with the hole `hole` in it, as a
    /// file holds one: joined to its outside by a cut that goes there and back.
    std::string zoneWithHole(const std::vector<std::pair<double, double>>& hole) {
        std::string points = "(pts (xy -10 -10) (xy 10 -10) (xy 10 10) (xy -10 10) (xy -10 " + number(hole.front().second) + ")";
        for (const auto& [x, y] : hole) {
            points += " (xy " + number(x) + " " + number(y) + ")";
        }
        points += " (xy " + number(hole.front().first) + " " + number(hole.front().second) + ") (xy -10 " + number(hole.front().second) + "))";
        return "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon (pts (xy -10 -10) (xy 10 -10) (xy 10 10) (xy -10 10))) (fill yes) (filled_polygon (layer \"F.Cu\") " + points + "))\n";
    }

    std::vector<std::pair<double, double>> rectangleHole(double width, double height) {
        return {{-width / 2, -height / 2}, {-width / 2, height / 2}, {width / 2, height / 2}, {width / 2, -height / 2}};
    }

    /// A round hole flattened as a stored fill's would be.
    std::vector<std::pair<double, double>> roundHole(double diameter, int sides = 64) {
        std::vector<std::pair<double, double>> out;
        for (int k = 0; k < sides; ++k) {
            const double angle = -2.0 * 3.14159265358979 * k / sides + 3.14159265358979;
            out.emplace_back(std::round(diameter / 2 * std::cos(angle) * 1e6) / 1e6, std::round(diameter / 2 * std::sin(angle) * 1e6) / 1e6);
        }
        return out;
    }

}  // namespace

TEST_CASE("physical clearance: a narrow gap across a hole in a fill reports") {
    // A slit: its long sides come back toward each other.
    const drc::Violation slit = only(checked(parsed(zoneWithHole(rectangleHole(0.2, 5))), Check::PhysicalClearance, apart));
    CHECK(near(slit.measurement->measured, 0.2));
    CHECK(near(slit.measurement->required, 0.3));
    REQUIRE(slit.items.size() == 1);
    CHECK(slit.items[0].uuid.str() == lowUuid);
    CHECK(slit.marker->type == drc::MarkerType::Clearance);
    CHECK(slit.marker->items.size() == 1);
    REQUIRE(slit.locations.size() == 2);
    CHECK(near(std::abs(slit.locations[0].point.x() - slit.locations[1].point.x()), 0.2));

    // The tolerance applies, here.
    const qicad::CustomRules rules = rulesOf(apart);
    CHECK(checked(parsed(zoneWithHole(rectangleHole(0.2996, 5))), std::vector<Check>{Check::PhysicalClearance}, &rules).violations.empty());
    CHECK(checked(parsed(zoneWithHole(rectangleHole(0.2994, 5))), std::vector<Check>{Check::PhysicalClearance}, &rules).violations.size() == 1);

    // A wide hole has no gap to speak of, and a square corner's sides are neighbours.
    CHECK(checked(parsed(zoneWithHole(rectangleHole(5, 5))), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(zoneWithHole(rectangleHole(0.4, 0.4))), Check::PhysicalClearance, apart).violations.empty());
    // A small one is a gap all the same, across it.
    CHECK(near(only(checked(parsed(zoneWithHole(rectangleHole(0.2, 0.2))), Check::PhysicalClearance, apart)).measurement->measured, 0.2));

    // Round, flattened into many short sides, its neighbouring sides are never what is near,
    // though what is measured is as near as its sides that are turned far enough come.
    CHECK(checked(parsed(zoneWithHole(roundHole(1.0))), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(zoneWithHole(roundHole(0.4))), Check::PhysicalClearance, apart).violations.empty());
    const drc::Violation small = only(checked(parsed(zoneWithHole(roundHole(0.2))), Check::PhysicalClearance, apart));
    CHECK(std::abs(small.measurement->measured - 0.2) < 0.01);

    // One narrow place with several sides to it is one report...
    const drc::Report chimney = checked(parsed(zoneWithHole({{-3, -2}, {-3, 2}, {-0.1, 2}, {-0.1, 3}, {0.1, 3}, {0.1, 2}, {3, 2}, {3, -2}})), Check::PhysicalClearance, apart);
    CHECK(near(only(chimney).measurement->measured, 0.2));
    // ...as are two whose middles are less than twice the requirement apart, at the narrower...
    const drc::Report closeNecks = checked(parsed(zoneWithHole({{-3, -2}, {-3, 2}, {-0.1, 2}, {-0.1, 3}, {0.1, 3}, {0.1, 2}, {0.375, 2}, {0.375, 3}, {0.625, 3}, {0.625, 2}, {3, 2}, {3, -2}})), Check::PhysicalClearance, apart);
    CHECK(near(only(closeNecks).measurement->measured, 0.2));
    // ...and two further apart are two, not just the narrower.
    const drc::Report twoNecks = checked(parsed(zoneWithHole({{-3, -2}, {-3, 2}, {-2.1, 2}, {-2.1, 3}, {-1.9, 3}, {-1.9, 2}, {1.9, 2}, {1.9, 3}, {2.15, 3}, {2.15, 2}, {3, 2}, {3, -2}})), Check::PhysicalClearance, apart);
    REQUIRE(twoNecks.violations.size() == 2);

    // It goes by the boundary, not by what is between: this finger of copper is a neck, with
    // the hole on both sides of it, and its sides come back toward each other all the same.
    // A long one makes findings at both of its ends.
    const drc::Report finger = checked(parsed(zoneWithHole({{-3, -2}, {-3, 2}, {-0.1, 2}, {-0.1, -1}, {0.1, -1}, {0.1, 2}, {3, 2}, {3, -2}})), Check::PhysicalClearance, apart);
    REQUIRE(finger.violations.size() == 2);
    for (const auto& one : finger.violations) {
        CHECK(near(one.measurement->measured, 0.2));
    }

    // The same of a fresh fill, its curves exact, around a via of another net.
    const std::string otherNet = "(via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"VCC\") (uuid \"" + highUuid + "\"))\n";
    const qicad::CustomRules wide = rulesOf("(rule \"zones\" (constraint physical_clearance (min 3mm)) (condition \"A.Type == 'Zone'\"))");
    qicad::Board board = parsed(unfilledZone() + otherNet);
    const qicad::Environment environment;
    refill(board, environment);
    const drc::Report report = checked(board, std::vector<Check>{Check::PhysicalClearance}, &wide);
    const auto across = std::ranges::find_if(report.violations, [](const drc::Violation& one) { return one.items.size() == 1; });
    REQUIRE(across != report.violations.end());
    CHECK(across->measurement->measured > 1.0);
    CHECK(across->measurement->measured < 3.0);

    // Written as polygons and read back, it is those that are measured, which turn their last
    // side far enough a little before the curve would: by about one chord, some 25 micrometres
    // across this hole at the default error of 5 micrometres.
    auto written = board.serialize();
    REQUIRE_OK(written);
    auto reread = qicad::Board::parse(*written);
    REQUIRE_OK(reread);
    const drc::Report again = checked(*reread, std::vector<Check>{Check::PhysicalClearance}, &wide);
    const auto acrossAgain = std::ranges::find_if(again.violations, [](const drc::Violation& one) { return one.items.size() == 1; });
    REQUIRE(acrossAgain != again.violations.end());
    CHECK(std::abs(across->measurement->measured - acrossAgain->measurement->measured) < 0.03);
}

TEST_CASE("physical clearance: how sharply a hole must turn back is a setting") {
    // A 30 degree point: its two sides are turned by 150 degrees.
    const qicad::Board pointed = parsed(zoneWithHole({{0, 0}, {5, 1.339746}, {5, -1.339746}}));
    const auto run = [&](double tolerance) {
        const qicad::CustomRules rules = rulesOf(apart);
        const qicad::Environment environment;
        drc::RuleSet set = pointed.designRules(environment, &rules);
        set.checks = {{Check::PhysicalClearance, qicad::Severity::Error}};
        set.sliverAngleTolerance = tolerance;
        auto report = pointed.checkDesignRulesAndWait(std::move(set), environment);
        REQUIRE_OK(report);
        return std::move(*report);
    };
    // By default sides must come within 20 degrees of opposite, so these are neighbours.
    CHECK(drc::RuleSet{}.sliverAngleTolerance == 20.0);
    CHECK(run(20.0).violations.empty());
    // Asked to take any within 40 degrees, the point is a gap of nothing.
    CHECK(near(only(run(40.0)).measurement->measured, 0.0));
}

namespace {

    namespace geo = qicad::geo;
    using geo::Angled;
    using geo::BRep2d;
    using qicad::Point2d;
    using qicad::Vector2d;

    std::string zoneRule(double min) {
        return "(rule \"zones\" (constraint physical_clearance (min " + number(min) + "mm)) (condition \"A.Type == 'Zone'\"))";
    }

    /// A zone whose fill is `shape` as it is, as a fresh fill is held and no file could hold it.
    qicad::Board filledWith(BRep2d shape) {
        qicad::Board board = parsed(unfilledZone());
        qicad::board::FilledPolygon polygon;
        polygon.layer = "F.Cu";
        polygon.shape = std::move(shape);
        REQUIRE_OK(board.setZoneFill(*board.zones(), {std::move(polygon)}));
        return board;
    }

    /// A wide plate with the hole `hole`, which is left as it is but for the way it turns.
    BRep2d plateWith(BRep2d::Loop hole) {
        BRep2d out = geo::Box2d{Point2d{-100, -100}, Point2d{100, 100}}.brep();
        if ((hole.signedArea() > 0.0) == (out.signedArea() > 0.0)) {
            hole = hole.reversed();
        }
        out.loops.push_back(std::move(hole));
        return out;
    }

    /// A lens between an arc of radius 2 and its chord, which turns by 150 degrees at each end.
    BRep2d::Loop lens() {
        const geo::Arc2d arc{Point2d{}, 2.0, Angled::degrees(120.0), Angled::degrees(-60.0)};
        return {{arc, geo::Line2d{arc.endPoint(), arc.startPoint()}}};
    }

    double narrowestOf(const drc::Report& report) {
        REQUIRE(!report.violations.empty());
        double out = report.violations.begin()->measurement->measured;
        for (const auto& violation : report.violations) {
            out = std::min(out, violation.measurement->measured);
        }
        return out;
    }

}  // namespace

TEST_CASE("physical clearance: a round hole in a fill is measured as it curves") {
    constexpr double radius = 0.5;
    const auto across = [&](double limit) { return 2.0 * radius * std::sin(limit * std::numbers::pi / 360.0); };
    const qicad::Board board = filledWith(plateWith(geo::Circle2d{Point2d{}, radius}.brep().loops.front()));
    // Round, every place has as its neighbours all that runs within 160 degrees of it, and so
    // as near as it comes is the place where those end.
    const drc::Violation one = only(checked(board, Check::PhysicalClearance, zoneRule(1.0)));
    CHECK(std::abs(one.measurement->measured - across(160.0)) < 1e-9);
    REQUIRE(one.locations.size() == 2);
    CHECK(std::abs(std::hypot(one.locations[0].point.x(), one.locations[0].point.y()) - radius) < 1e-9);
    CHECK(std::abs(std::hypot(one.locations[1].point.x(), one.locations[1].point.y()) - radius) < 1e-9);

    // So that is what is tested, the epsilon aside.  Polygons of it at the board's error would
    // come tens of micrometres nearer than this, and report.
    CHECK(checked(board, Check::PhysicalClearance, zoneRule(across(160.0) + 0.0005 - 1e-5)).violations.empty());
    CHECK(checked(board, Check::PhysicalClearance, zoneRule(across(160.0) + 0.0005 + 1e-5)).violations.size() == 1);

    // However coarse the board's error, which flattens nothing.
    const qicad::Project coarse = project(R"({"board": {"design_settings": {"rules": {"max_error": 0.05}}}})");
    CHECK(std::abs(only(checked(board, Check::PhysicalClearance, zoneRule(1.0), &coarse)).measurement->measured - across(160.0)) < 1e-9);

    // However many arcs it is cut into.
    const geo::Arc2d first{Point2d{}, radius, Angled::degrees(10.0), Angled::degrees(100.0)};
    const geo::Arc2d second{Point2d{}, radius, Angled::degrees(110.0), Angled::degrees(260.0)};
    const qicad::Board cut = filledWith(plateWith({{first, second}}));
    CHECK(std::abs(only(checked(cut, Check::PhysicalClearance, zoneRule(1.0))).measurement->measured - across(160.0)) < 1e-9);

    // And how sharply it must turn back is the same setting as for polygons.
    const qicad::CustomRules rules = rulesOf(zoneRule(1.0));
    const qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, &rules);
    set.checks = {{Check::PhysicalClearance, qicad::Severity::Error}};
    set.sliverAngleTolerance = 40.0;
    auto wider = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(wider);
    CHECK(std::abs(only(*wider).measurement->measured - across(140.0)) < 1e-9);
}

TEST_CASE("physical clearance: the outer outlines of a fill are measured as they curve") {
    // Two discs along a slant, so that no flattening of them would have a corner just where
    // they come nearest.
    const auto apartBy = [](double gap) {
        const Vector2d along{std::cos(0.65), std::sin(0.65)};
        BRep2d out = geo::Circle2d{Point2d{} - along * (1.0 + gap / 2.0), 1.0}.brep();
        out.loops.push_back(geo::Circle2d{Point2d{} + along * (1.0 + gap / 2.0), 1.0}.brep().loops.front());
        return filledWith(std::move(out));
    };
    CHECK(near(only(checked(apartBy(0.2), Check::PhysicalClearance, zoneRule(0.3))).measurement->measured, 0.2));
    CHECK(checked(apartBy(0.2996), Check::PhysicalClearance, zoneRule(0.3)).violations.empty());
    CHECK(near(only(checked(apartBy(0.2994), Check::PhysicalClearance, zoneRule(0.3))).measurement->measured, 0.2994));
}

TEST_CASE("physical clearance: a curve's neighbours end where it has turned far enough from a line") {
    // A lens's chord is a neighbour of the arc until the arc has turned 10 degrees on from
    // where they meet, which has no corner or square line to mark it.  From there, it is as far
    // from the chord as that place on the arc is, at each end.
    const drc::Report report = checked(filledWith(plateWith(lens())), Check::PhysicalClearance, zoneRule(0.2));
    const double expected = 2.0 * (std::cos(20.0 * std::numbers::pi / 180.0) - std::cos(30.0 * std::numbers::pi / 180.0));
    REQUIRE(report.violations.size() == 2);
    for (const auto& one : report.violations) {
        CHECK(near(one.measurement->measured, expected));
    }
}

TEST_CASE("physical clearance: a curve can have more than one narrow place, or one all along") {
    // One arc, facing two fingers of copper: from the arc, each is a place of its own.
    const geo::Arc2d arc{Point2d{0, -40}, 50.0, Angled::radians(std::atan2(40.0, -30.0)), Angled::radians(std::atan2(40.0, 30.0) - std::atan2(40.0, -30.0))};
    BRep2d::Loop fingers{{arc}};
    const std::vector<Point2d> corners{{30, 0}, {12, 0}, {12, 8}, {8, 8}, {8, 0}, {-8, 0}, {-8, 8}, {-12, 8}, {-12, 0}, {-30, 0}};
    for (std::size_t k = 0; k + 1 < corners.size(); ++k) {
        fingers.edges.emplace_back(geo::Line2d{corners[k], corners[k + 1]});
    }
    const drc::Report two = checked(filledWith(plateWith(fingers)), Check::PhysicalClearance, zoneRule(0.9));
    REQUIRE(two.violations.size() == 2);
    for (const auto& one : two.violations) {
        CHECK(near(one.measurement->measured, 50.0 - std::hypot(12.0, 48.0)));
    }

    // Two arcs about one centre stay as near as they come all along: that is one narrow place.
    const geo::Arc2d outer{Point2d{}, 10.2, Angled::degrees(30.0), Angled::degrees(120.0)};
    const geo::Arc2d inner{Point2d{}, 10.0, Angled::degrees(150.0), Angled::degrees(-120.0)};
    const BRep2d::Loop slit{{outer, geo::Line2d{outer.endPoint(), inner.startPoint()}, inner, geo::Line2d{inner.endPoint(), outer.startPoint()}}};
    CHECK(near(only(checked(filledWith(plateWith(slit)), Check::PhysicalClearance, zoneRule(0.3))).measurement->measured, 0.2));
}

TEST_CASE("physical clearance: a slim ellipse is narrow round its tips, not along its sides") {
    constexpr double a = 3.0;
    constexpr double b = 0.1;
    const auto loop = geo::Ellipse2d{Point2d{}, Vector2d{a, b}, Angled::degrees(0.0)}.brep().loops.front();
    const drc::Report report = checked(filledWith(plateWith(loop)), Check::PhysicalClearance, zoneRule(0.3));
    // Its sides are nearest each other at the places either side of a tip that run 160 degrees
    // from each other, and get further apart toward its middle, where it is widest.  Polygons of it
    // would add a report for each side of them along the way.
    const double from = std::atan(b / a * std::tan(80.0 * std::numbers::pi / 180.0));
    REQUIRE(report.violations.size() == 2);
    for (const auto& one : report.violations) {
        CHECK(near(one.measurement->measured, 2.0 * b * std::sin(from)));
        CHECK(near(std::abs(one.locations[0].point.x()), a * std::cos(from)));
    }
}

TEST_CASE("physical clearance: two curves are nearest where the line between them is square to both") {
    // An hourglass, of two arcs bulging toward each other.
    const geo::Arc2d upper{Point2d{0, 1.1}, 1.0, Angled::radians(std::atan2(-0.6, -0.8)), Angled::radians(std::atan2(-0.6, 0.8) - std::atan2(-0.6, -0.8))};
    const geo::Arc2d lower{Point2d{0, -1.1}, 1.0, Angled::radians(std::atan2(0.6, 0.8)), Angled::radians(std::atan2(0.6, -0.8) - std::atan2(0.6, 0.8))};
    const BRep2d::Loop hourglass{{upper, geo::Line2d{upper.endPoint(), lower.startPoint()}, lower, geo::Line2d{lower.endPoint(), upper.startPoint()}}};
    const drc::Violation one = only(checked(filledWith(plateWith(hourglass)), Check::PhysicalClearance, zoneRule(0.3)));
    CHECK(near(one.measurement->measured, 0.2));
    CHECK(near(one.locations[0].point.x(), 0.0));
    CHECK(near(std::abs(one.locations[0].point.y()), 0.1));
}

// In a case for each few shapes, so that none takes long.
namespace {

    /// Checks that a hole of each shape measures the same, under its minimum,
    /// as a fine polygon of it.
    void curvesMeasureAsPolygons(const std::vector<std::pair<BRep2d::Loop, double>>& shapes) {
        for (const auto& [loop, minimum] : shapes) {
            const BRep2d shape = plateWith(loop);
            const double exact = narrowestOf(checked(filledWith(shape), Check::PhysicalClearance, zoneRule(minimum)));
            const double polygons = narrowestOf(checked(filledWith(shape.flattened(1e-5)), Check::PhysicalClearance, zoneRule(minimum)));
            CHECK(std::abs(exact - polygons) < 2e-3);
        }
    }

}  // namespace

TEST_CASE("physical clearance: curves measure what ever finer polygons of them come to, circles and ellipses") {
    curvesMeasureAsPolygons({
        {geo::Circle2d{Point2d{}, 0.5}.brep().loops.front(), 1.0},
        {geo::Ellipse2d{Point2d{}, Vector2d{3.0, 0.1}, Angled::degrees(0.0)}.brep().loops.front(), 0.3},
        {geo::Ellipse2d{Point2d{}, Vector2d{1.0, 0.6}, Angled::degrees(25.0)}.brep().loops.front(), 1.5},
    });
}

TEST_CASE("physical clearance: curves measure what ever finer polygons of them come to, round boxes and lenses") {
    curvesMeasureAsPolygons({
        {geo::RoundBox2d{geo::Box2d{Point2d{-2, -0.2}, Point2d{2, 0.2}}, 0.2}.brep().loops.front(), 0.5},
        {lens(), 0.2},
    });
}

TEST_CASE("physical clearance: curves measure what ever finer polygons of them come to, a hairpin") {
    const auto hairpin = geo::Bezier2d{Point2d{0, 0}, Point2d{8, 3}, Point2d{8, -3}, Point2d{0, -0.2}};
    curvesMeasureAsPolygons({{{{hairpin, geo::Line2d{hairpin.end, hairpin.start}}}, 5.0}});
}

TEST_CASE("physical clearance: curves measure what ever finer polygons of them come to, an arc between lines") {
    // Lines not tangent to the arc, to a point, where they turn sharply.
    const geo::Arc2d cap{Point2d{}, 1.0, Angled::degrees(70.0), Angled::degrees(220.0)};
    curvesMeasureAsPolygons({{{{cap, geo::Line2d{cap.endPoint(), Point2d{3, 0}}, geo::Line2d{Point2d{3, 0}, cap.startPoint()}}}, 5.0}});
}

TEST_CASE("physical clearance: holds on the board's other layers, and only those") {
    const auto between = [](const std::string& layer) {
        return line(0, layer) + line(0.3, layer, highUuid);
    };
    const drc::Report silk = checked(parsed(between("F.SilkS")), Check::PhysicalClearance, apart);
    CHECK(countOn(silk, "F.SilkS") == 1);
    CHECK(near(only(silk).measurement->measured, 0.1));
    CHECK(countOn(checked(parsed(between("F.Mask")), Check::PhysicalClearance, apart), "F.Mask") == 1);
    CHECK(checked(parsed(between("F.CrtYd")), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(between("Dwgs.User")), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(between("Edge.Cuts")), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(between("Margin")), Check::PhysicalClearance, apart).violations.empty());

    CHECK(checked(parsed(line(0, "F.SilkS") + text(10, 0.5, "F.SilkS", highUuid)), Check::PhysicalClearance, apart).violations.size() == 1);

    // A pad's aperture is no material there.
    const std::string aperture = footprint(10, 0.5, "(pad \"1\" smd rect (at 0 0) (size 0.5 0.5) (layers \"F.Cu\" \"F.Mask\") (uuid \"" + highUuid + "\"))");
    CHECK(checked(parsed(line(0, "F.Mask") + aperture), Check::PhysicalClearance, apart).violations.empty());

    // Footprint text is there if it shows, and hidden, of any kind, it is not.
    const auto maskText = [](const std::string& role, const std::string& extra) {
        return footprint(10, 0.5, "(fp_text " + role + " \"note\" (at 0 0) (layer \"F.Mask\") " + extra + " (uuid \"" + highUuid + "\") (effects (font (size 1 1))))");
    };
    CHECK(checked(parsed(line(0, "F.Mask") + maskText("user", "")), Check::PhysicalClearance, apart).violations.size() == 1);
    CHECK(checked(parsed(line(0, "F.Mask") + maskText("user", "(hide yes)")), Check::PhysicalClearance, apart).violations.empty());
    CHECK(checked(parsed(line(0, "F.Mask") + maskText("reference", "(hide yes)")), Check::PhysicalClearance, apart).violations.empty());

    // A rule can hold of one layer alone, by naming it.
    const std::string onSilk = "(rule \"apart\" (layer \"F.SilkS\") (constraint physical_clearance (min 0.3mm)))";
    CHECK(checked(parsed(between("F.SilkS")), Check::PhysicalClearance, onSilk).violations.size() == 1);
    CHECK(checked(parsed(between("F.Mask")), Check::PhysicalClearance, onSilk).violations.empty());
    CHECK(checked(parsed(track(0) + track(0.3, highUuid)), Check::PhysicalClearance, onSilk).violations.empty());
    // A condition can tell what it is looking at.
    const std::string graphics = "(rule \"apart\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Type == 'Graphic' && B.Type == 'Graphic'\"))";
    CHECK(checked(parsed(between("F.SilkS")), Check::PhysicalClearance, graphics).violations.size() == 1);
    CHECK(checked(parsed(track(0) + track(0.3, highUuid)), Check::PhysicalClearance, graphics).violations.empty());
}

TEST_CASE("physical clearance: a fresh fill keeps to it") {
    const std::string graphic = "(gr_line (start 5 10) (end 15 10) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    const qicad::CustomRules rules = rulesOf("(rule \"apart\" (constraint physical_clearance (min 0.5mm)) (condition \"A.Type == 'Graphic' && B.Type == 'Zone'\"))");
    qicad::Board board = parsed(unfilledZone() + graphic);
    const qicad::Environment environment;
    refill(board, environment, &rules);
    CHECK(checked(board, std::vector<Check>{Check::PhysicalClearance}, &rules).violations.empty());
    // It is what kept them apart.
    const qicad::CustomRules wider = rulesOf("(rule \"apart\" (constraint physical_clearance (min 0.6mm)) (condition \"A.Type == 'Graphic' && B.Type == 'Zone'\"))");
    CHECK(checked(board, std::vector<Check>{Check::PhysicalClearance}, &wider).violations.size() == 1);
    // And it does so written and read back, flattened round the line's ends.
    auto written = board.serialize();
    REQUIRE_OK(written);
    auto reread = qicad::Board::parse(*written);
    REQUIRE_OK(reread);
    CHECK(checked(*reread, std::vector<Check>{Check::PhysicalClearance}, &rules).violations.empty());
}

TEST_CASE("physical clearance: follows clearance's severity") {
    const qicad::Project quieter = project(R"({"board": {"design_settings": {"rule_severities": {"clearance": "warning"}}}})");
    const qicad::CustomRules rules = rulesOf(apart);
    qicad::Environment environment;
    environment.project = &quieter;
    const qicad::Board board = parsed(track(0) + track(0.3, highUuid));
    auto report = board.checkDesignRulesAndWait(environment, &rules);
    REQUIRE_OK(report);
    REQUIRE(countOf(*report, Check::PhysicalClearance) == 1);
    const auto found = std::ranges::find(report->violations, Check::PhysicalClearance, &drc::Violation::check);
    CHECK(found->severity == qicad::Severity::Warning);
}

TEST_CASE("physical hole clearance: exactly its distance passes, on the board's grid") {
    // These lie on the grid, but their difference in floating point does not quite.
    const std::string hole = "(via (at 10 0) (size 0.2) (drill 0.2) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes) (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const std::string atDistance = "(segment (start 5 0.3) (end 15 0.3) (width 0.2) (layer \"In1.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(hole + atDistance), Check::PhysicalHoleClearance, "(rule \"apart\" (constraint physical_hole_clearance (min 0.1mm)))").violations.empty());
}

TEST_CASE("edges and physical clearance: nothing is skipped of them") {
    const qicad::Board board = parsed(edgeRect() + track(10));
    const drc::Report report = checked(board, std::vector<Check>{Check::CopperEdgeClearance, Check::CopperOutsideBoard, Check::InvalidOutline, Check::TextOnEdgeCuts, Check::PhysicalClearance});
    CHECK(report.skipped.empty());
    CHECK(report.violations.empty());
}
