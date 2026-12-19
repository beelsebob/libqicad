/// @file
/// Checking how a board's copper connects: items of a net left apart, dangling tracks, isolated
/// copper and starved thermal reliefs.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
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
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::geo::BRep2d;
    using qicad::geo::Box2d;

    const std::string lowUuid = "00000000-0000-0000-0000-00000000000a";
    const std::string highUuid = "00000000-0000-0000-0000-00000000000b";
    const std::string highestUuid = "00000000-0000-0000-0000-00000000000c";
    const std::string otherUuid = "00000000-0000-0000-0000-00000000000d";

    /// An Edge.Cuts rectangle far round everything, for the checks that want a board.
    const std::string outline = "(gr_rect (start -100 -100) (end 100 100) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid \"00000000-0000-0000-0000-0000000000ff\"))\n";

    qicad::Board parsed(const std::string& body, const std::string& version = "20260206") {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version " + version + ")\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n" +
            body + outline + ")");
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

    std::string segment(double x0, double y0, double x1, double y1, const std::string& net = "GND", const std::string& uuid = lowUuid, const std::string& layer = "F.Cu",
                        double width = 0.2) {
        return "(segment (start " + number(x0) + " " + number(y0) + ") (end " + number(x1) + " " + number(y1) + ") (width " + number(width) + ") (layer \"" + layer +
               "\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    std::string via(double x, double y, const std::string& net = "GND", const std::string& uuid = lowUuid, const std::string& extra = "") {
        return "(via (at " + number(x) + " " + number(y) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + extra + " (net \"" + net + "\") (uuid \"" + uuid +
               "\"))\n";
    }

    /// A 1 mm square pad, numbered `name`, at (x, y) in its footprint.
    std::string pad(const std::string& name, double x, double y, const std::string& net, const std::string& uuid, const std::string& extra = "",
                    const std::string& layers = "\"F.Cu\"") {
        return "(pad \"" + name + "\" smd rect (at " + number(x) + " " + number(y) + ") (size 1 1) " + extra + " (layers " + layers + ")" +
               (net.empty() ? "" : " (net \"" + net + "\")") + " (uuid \"" + uuid + "\"))";
    }

    /// A footprint at (x, y) holding `body`.
    std::string footprint(double x, double y, const std::string& body, const std::string& reference = "U1", const std::string& layer = "F.Cu") {
        return "(footprint \"L:F\" (layer \"" + layer + "\") (at " + number(x) + " " + number(y) + ")\n  (property \"Reference\" \"" + reference +
               "\" (at 0 0) (layer \"F.SilkS\") (hide yes) (effects (font (size 1 1))))\n  " + body + ")\n";
    }

    /// A footprint at (x, y) of one 1 mm square pad on `net`.
    std::string padAt(double x, double y, const std::string& net, const std::string& uuid, const std::string& reference = "U1", const std::string& extra = "") {
        return footprint(x, y, pad("1", 0, 0, net, uuid, extra), reference);
    }

    std::string corners(double left, double top, double right, double bottom) {
        return "(pts (xy " + number(left) + " " + number(top) + ") (xy " + number(right) + " " + number(top) + ") (xy " + number(right) + " " + number(bottom) +
               ") (xy " + number(left) + " " + number(bottom) + "))";
    }

    /// A zone of `net` on `layer`, its outline the first rectangle and its stored fill a part for
    /// each of `parts`, which are left, top, right, bottom.
    std::string zone(const std::vector<std::array<double, 4>>& parts, const std::string& net = "GND", const std::string& layer = "F.Cu", const std::string& uuid = highestUuid,
                     const std::string& extra = "") {
        const auto& first = parts.front();
        std::string out = "(zone (net \"" + net + "\") (layer \"" + layer + "\") (uuid \"" + uuid + "\") " + extra + " (polygon " + corners(first[0], first[1], first[2], first[3]) +
                          ") (fill yes)";
        for (const auto& part : parts) {
            out += " (filled_polygon (layer \"" + layer + "\") " + corners(part[0], part[1], part[2], part[3]) + ")";
        }
        return out + ")\n";
    }

    drc::Report checked(const qicad::Board& board, Check check, const qicad::CustomRules* rules = nullptr, const qicad::Project* inProject = nullptr) {
        qicad::Environment environment;
        environment.project = inProject;
        drc::RuleSet set = board.designRules(environment, rules);
        set.checks = {{check, qicad::Severity::Error}};
        auto report = board.checkDesignRulesAndWait(std::move(set), environment);
        REQUIRE_OK(report);
        return std::move(*report);
    }

    drc::Report checked(const qicad::Board& board, Check check, const std::string& rules) {
        const qicad::CustomRules parsedRules = rulesOf(rules);
        return checked(board, check, &parsedRules);
    }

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

    /// The UUIDs of a violation's items, in order.
    std::vector<std::string> itemUuids(const drc::Violation& violation) {
        std::vector<std::string> out;
        for (const auto& item : violation.items) {
            out.push_back(item.uuid.str());
        }
        return out;
    }

    /// A square of fill from (0, 0) to (20, 20) round a pad 1 mm square at (10, 10), with a gap
    /// 0.5 mm wide round the pad and a spoke 0.4 mm wide to it from each side listed: 0 from the
    /// right, 1 from below, 2 from the left and 3 from above.
    BRep2d spokedFill(const std::vector<int>& sides) {
        BRep2d fill = Box2d{{0, 0}, {20, 20}}.brep().subtracted(Box2d{{9, 9}, {11, 11}}.brep());
        for (const int side : sides) {
            const Box2d spoke = side == 0   ? Box2d{{10, 9.8}, {11.2, 10.2}}
                                : side == 1 ? Box2d{{9.8, 10}, {10.2, 11.2}}
                                : side == 2 ? Box2d{{8.8, 9.8}, {10, 10.2}}
                                            : Box2d{{9.8, 8.8}, {10.2, 10}};
            fill = fill.united(spoke.brep());
        }
        return fill;
    }

    /// A board of a GND zone over (0, 0) to (20, 20), its fill `fill`, and a GND pad at (10, 10)
    /// with `extra`, or else `pad`; and `more`.
    qicad::Board thermalBoard(const BRep2d& fill, const std::string& extra = "", const std::string& zoneExtra = "", const std::string& more = "",
                              const std::string& pad = "") {
        qicad::Board board =
            parsed(zone({{0, 0, 20, 20}}, "GND", "F.Cu", lowUuid, zoneExtra) + (pad.empty() ? padAt(10, 10, "GND", highUuid, "U1", extra) : footprint(10, 10, pad)) + more);
        REQUIRE_OK(board.setZoneFill(*board.zones(), {{"F.Cu", false, fill, {}}}));
        return board;
    }

}  // namespace


// --- unconnected items -----------------------------------------------------------------

TEST_CASE("unconnected items: two pads of a net left apart are a missing connection") {
    const auto violation = only(checked(parsed(padAt(0, 0, "GND", highUuid, "U1") + padAt(10, 0, "GND", lowUuid, "U2")), Check::UnconnectedItems));
    CHECK(violation.check == Check::UnconnectedItems);
    CHECK(violation.severity == qicad::Severity::Error);
    CHECK(!violation.measurement);
    // Its items by their UUIDs, the first the source, marked at its anchor on no layer.
    CHECK((itemUuids(violation) == std::vector{lowUuid, highUuid}));
    CHECK(std::holds_alternative<drc::WholeItem>(violation.items[0].part));
    REQUIRE(violation.locations.size() == 2);
    CHECK(violation.locations[0].item == std::optional<std::size_t>{0});
    CHECK(near(violation.locations[0].point.x(), 10.0));
    CHECK(near(violation.locations[1].point.x(), 0.0));
    CHECK(!violation.locations[0].layer);
    CHECK(violation.marker->type == drc::MarkerType::UnconnectedItems);
    CHECK((markerItems(violation) == std::vector{lowUuid, highUuid}));
    CHECK(violation.marker->xNanometres == 10000000);
    CHECK(!violation.marker->layer);

    // A track between them joins them.
    CHECK(checked(parsed(padAt(0, 0, "GND", highUuid, "U1") + padAt(10, 0, "GND", lowUuid, "U2") + segment(0, 0, 10, 0, "GND", otherUuid)), Check::UnconnectedItems)
              .violations.empty());
}

TEST_CASE("unconnected items: copper touching at an edge or a point connects") {
    const std::string pads = padAt(0, 0, "GND", lowUuid, "U1") + padAt(10, 0, "GND", highUuid, "U2");
    // The track's round ends meet the pads' edges, and go no further.
    CHECK(checked(parsed(pads + segment(0.6, 0, 9.4, 0, "GND", otherUuid)), Check::UnconnectedItems).violations.empty());
    // Short of them, the track is a component of its own, joined to each.
    const auto apart = checked(parsed(pads + segment(0.61, 0, 9.39, 0, "GND", otherUuid)), Check::UnconnectedItems);
    REQUIRE(apart.violations.size() == 2);
    CHECK(std::ranges::all_of(apart.violations, [](const drc::Violation& violation) { return violation.items[1].uuid.str() == otherUuid; }));
    // Two pads meeting at a corner.
    CHECK(checked(parsed(padAt(0, 0, "GND", lowUuid, "U1") + padAt(1, 1, "GND", highUuid, "U2")), Check::UnconnectedItems).violations.empty());
    CHECK(checked(parsed(padAt(0, 0, "GND", lowUuid, "U1") + padAt(1.01, 1, "GND", highUuid, "U2")), Check::UnconnectedItems).violations.size() == 1);
}

TEST_CASE("unconnected items: the groups are joined by the shortest links between their anchors") {
    const auto report = checked(parsed(padAt(0, 0, "GND", lowUuid, "U1") + padAt(10, 0, "GND", highUuid, "U2") + padAt(30, 0, "GND", highestUuid, "U3")),
                                Check::UnconnectedItems);
    REQUIRE(report.violations.size() == 2);
    std::vector<std::pair<double, double>> spans;
    for (const auto& violation : report.violations) {
        const double a = violation.locations[0].point.x();
        const double b = violation.locations[1].point.x();
        spans.emplace_back(std::min(a, b), std::max(a, b));
    }
    std::ranges::sort(spans);
    CHECK(near(spans[0].first, 0.0));
    CHECK(near(spans[0].second, 10.0));
    CHECK(near(spans[1].first, 10.0));
    CHECK(near(spans[1].second, 30.0));

    // A track's ends are anchors too: the link runs from its end, not from its pad.
    const auto fromTrack = only(checked(parsed(padAt(0, 0, "GND", lowUuid, "U1") + segment(0, 0, 8, 0, "GND", otherUuid) + padAt(10, 0, "GND", highUuid, "U2")),
                                        Check::UnconnectedItems));
    CHECK((itemUuids(fromTrack) == std::vector{highUuid, otherUuid}));
    CHECK(near(fromTrack.locations[0].point.x(), 10.0));
    CHECK(near(fromTrack.locations[1].point.x(), 8.0));
    CHECK(fromTrack.marker->xNanometres == 10000000);
    // A fill's one anchor is the first vertex of its outline, so the link runs from the pad, though
    // the fill's edge comes nearer.
    const auto overFill = only(checked(parsed(padAt(5, 5, "GND", lowUuid, "U1") + zone({{0, 0, 20, 10}}) + padAt(25, 5, "GND", highUuid, "U2")), Check::UnconnectedItems));
    CHECK((itemUuids(overFill) == std::vector{lowUuid, highUuid}));
    CHECK(near(overFill.locations[0].point.x(), 5.0));
    CHECK(near(overFill.locations[1].point.x(), 25.0));
    CHECK(overFill.marker->xNanometres == 5000000);
    // Nearer that vertex than the pad, the link runs from it.
    const auto fromFill = only(checked(parsed(padAt(15, 5, "GND", lowUuid, "U1") + zone({{0, 0, 20, 10}}) + padAt(-3, 0, "GND", highUuid, "U2")), Check::UnconnectedItems));
    CHECK((itemUuids(fromFill) == std::vector{highUuid, highestUuid}));
    CHECK(near(fromFill.locations[1].point.x(), 0.0));
    CHECK(near(fromFill.locations[1].point.y(), 0.0));
}

TEST_CASE("unconnected items: a pad's anchors are its declared lands' centres, and a pad with none has none") {
    // A land offset from the pad by its padstack record on the back: two centres.
    const std::string offset = "(pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") (net \"GND\")"
                               " (padstack (mode custom) (layer \"B.Cu\" (shape circle) (size 1 1) (offset 3 0))) (uuid \"" + lowUuid + "\"))";
    const auto twice = only(checked(parsed(footprint(0, 0, offset) + padAt(6, 0, "GND", highUuid, "U2")), Check::UnconnectedItems));
    CHECK(near(twice.locations[0].point.x(), 3.0));
    // A non-plated hole whose drill takes its whole land keeps its anchor, as does a land taken off.
    const std::string hole = "(pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))";
    CHECK(near(only(checked(parsed(footprint(0, 0, hole) + padAt(6, 0, "GND", highUuid, "U2")), Check::UnconnectedItems)).locations[0].point.x(), 0.0));
    // A pad on no copper layer declares no land, and takes no part.
    const std::string mask = "(pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Mask\") (net \"GND\") (uuid \"" + lowUuid + "\"))";
    CHECK(checked(parsed(footprint(0, 0, mask) + padAt(6, 0, "GND", highUuid, "U2")), Check::UnconnectedItems).violations.empty());
}

TEST_CASE("unconnected items: equally long links are taken by their ends' keys") {
    // Four pads at the corners of a square, each side as long: three sides are taken, by the
    // UUIDs of their ends, lower first, and the side of the two highest is left.
    const auto report = checked(parsed(padAt(0, 0, "GND", lowUuid, "U1") + padAt(10, 0, "GND", highUuid, "U2") + padAt(10, 10, "GND", highestUuid, "U3") +
                                       padAt(0, 10, "GND", otherUuid, "U4")),
                                Check::UnconnectedItems);
    std::vector<std::vector<std::string>> links;
    for (const auto& violation : report.violations) {
        links.push_back(itemUuids(violation));
    }
    std::ranges::sort(links);
    CHECK((links == std::vector<std::vector<std::string>>{{lowUuid, highUuid}, {lowUuid, otherUuid}, {highUuid, highestUuid}}));
}

TEST_CASE("unconnected items: copper graphics of the net join what they touch, and are anchors") {
    const std::string pads = padAt(0, 0, "GND", lowUuid, "U1") + padAt(10, 0, "GND", highUuid, "U2");
    const auto line = [](double x0, double y0, double x1, double y1, const std::string& net = "GND") {
        return "(gr_line (start " + number(x0) + " " + number(y0) + ") (end " + number(x1) + " " + number(y1) +
               ") (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"" + net + "\") (uuid \"" + otherUuid + "\"))\n";
    };
    CHECK(checked(parsed(pads + line(0, 0, 10, 0)), Check::UnconnectedItems).violations.empty());
    // Apart, it is a component of its own, reached at its ends.
    const auto apart = checked(parsed(pads + line(2, 5, 8, 5)), Check::UnconnectedItems);
    REQUIRE(apart.violations.size() == 2);
    CHECK(std::ranges::all_of(apart.violations, [](const drc::Violation& violation) { return violation.items[1].uuid.str() == otherUuid; }));
    // A netless one is no part of it.
    CHECK(checked(parsed(pads + line(0, 0, 10, 0, "")), Check::UnconnectedItems).violations.size() == 1);
    // It mends a dangling end, and connects an island, as a track would.
    CHECK(checked(parsed(segment(0, 0, 10, 0, "GND", highestUuid) + padAt(0, 0, "GND", lowUuid) + line(10, 0, 15, 0)), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}) + line(14, 5, 16, 5)), Check::IsolatedCopper).violations.empty());
    CHECK(checked(parsed(padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}) + line(14, 5, 16, 5, "")), Check::IsolatedCopper).violations.size() == 1);
}

TEST_CASE("unconnected items: a graphic's anchors are as its shape says") {
    const std::string pad = padAt(0, 0, "GND", lowUuid, "U1");
    const auto linkTo = [&](const std::string& graphic) { return only(checked(parsed(pad + graphic), Check::UnconnectedItems)).locations[1].point; };
    const auto shape = [](const std::string& body, const std::string& fill = "no") {
        return body + " (stroke (width 0.1) (type solid)) (fill " + fill + ") (layer \"F.Cu\") (net \"GND\") (uuid \"" + otherUuid + "\"))\n";
    };
    // A circle's nearest cardinal point; filled, its centre.
    const auto circle = linkTo(shape("(gr_circle (center 10 0) (end 12 0)"));
    CHECK(near(circle.x(), 8.0));
    CHECK(near(circle.y(), 0.0));
    CHECK(near(linkTo(shape("(gr_circle (center 10 0) (end 12 0)", "yes")).x(), 10.0));
    // A rectangle's nearest corner; filled, its centre.
    const auto corner = linkTo(shape("(gr_rect (start 5 1) (end 9 5)"));
    CHECK(near(corner.x(), 5.0));
    CHECK(near(corner.y(), 1.0));
    const auto middle = linkTo(shape("(gr_rect (start 5 1) (end 9 5)", "yes"));
    CHECK(near(middle.x(), 7.0));
    CHECK(near(middle.y(), 3.0));
    // Hatched, it is an outline still.
    CHECK(near(linkTo(shape("(gr_rect (start 5 1) (end 9 5)", "hatch")).x(), 5.0));
    // An arc's middle, nearer than its ends.
    const auto arc = linkTo(shape("(gr_arc (start 10 5) (mid 5 0) (end 10 -5)"));
    CHECK(near(arc.x(), 5.0));
    CHECK(near(arc.y(), 0.0));
}

TEST_CASE("unconnected items: vias join layers, and a land taken off joins nothing there") {
    const std::string front = padAt(0, 0, "GND", lowUuid, "U1") + segment(0, 0, 5, 0, "GND", "00000000-0000-0000-0000-000000000011");
    const std::string back = footprint(10, 0, pad("1", 0, 0, "GND", highUuid, "", "\"B.Cu\""), "U2", "B.Cu");
    const std::string backTrack = segment(5, 0, 10, 0, "GND", "00000000-0000-0000-0000-000000000012", "B.Cu");
    CHECK(checked(parsed(front + via(5, 0, "GND", otherUuid) + backTrack + back), Check::UnconnectedItems).violations.empty());
    const auto apart = only(checked(parsed(front + via(5, 0, "GND", otherUuid) + back), Check::UnconnectedItems));
    CHECK(apart.items[0].uuid.str() == highUuid);
    CHECK(near(apart.locations[0].point.x(), 10.0));
    CHECK(near(apart.locations[1].point.x(), 5.0));

    // In a fill on the back, the via joins it; with its land there taken off, it does not.
    const std::string plane = zone({{0, -10, 20, 10}}, "GND", "B.Cu", highestUuid);
    const std::string backPad = footprint(15, 5, pad("1", 0, 0, "GND", highUuid, "", "\"B.Cu\""), "U2", "B.Cu");
    CHECK(checked(parsed(front + via(5, 0, "GND", otherUuid) + plane + backPad), Check::UnconnectedItems).violations.empty());
    const auto removed = only(checked(parsed(front + via(5, 0, "GND", otherUuid, "(remove_unused_layers yes) (keep_end_layers no)") + plane + backPad), Check::UnconnectedItems));
    CHECK((itemUuids(removed) == std::vector{lowUuid, highestUuid}));
    CHECK(near(removed.locations[1].point.y(), -10.0));
}

TEST_CASE("unconnected items: a fill joins what touches it, and fills that meet are joined") {
    const std::string pads = padAt(5, 5, "GND", lowUuid, "U1") + padAt(15, 5, "GND", highUuid, "U2");
    CHECK(checked(parsed(pads + zone({{0, 0, 20, 10}})), Check::UnconnectedItems).violations.empty());
    // A fill between the pads, meeting each at its edge.
    CHECK(checked(parsed(pads + zone({{5.5, 0, 14.5, 10}})), Check::UnconnectedItems).violations.empty());
    CHECK(checked(parsed(pads + zone({{5.51, 0, 14.5, 10}})), Check::UnconnectedItems).violations.size() == 1);
    // Two zones' fills meeting along an edge.
    CHECK(checked(parsed(pads + zone({{0, 0, 10, 10}}, "GND", "F.Cu", highestUuid) + zone({{10, 0, 20, 10}}, "GND", "F.Cu", otherUuid)), Check::UnconnectedItems)
              .violations.empty());
    // Apart, the link is between their nearest anchors: here a pad and the other fill's first
    // vertex.
    const auto apart =
        only(checked(parsed(pads + zone({{0, 0, 10, 10}}, "GND", "F.Cu", highestUuid) + zone({{10.1, 0, 20, 10}}, "GND", "F.Cu", otherUuid)), Check::UnconnectedItems));
    CHECK((itemUuids(apart) == std::vector{lowUuid, otherUuid}));
    CHECK(near(apart.locations[0].point.x(), 5.0));
    CHECK(near(apart.locations[1].point.x(), 10.1));
    // A fill of another net joins nothing of this one.
    CHECK(checked(parsed(pads + zone({{0, 0, 20, 10}}, "VCC")), Check::UnconnectedItems).violations.size() == 1);
}

TEST_CASE("unconnected items: copper of a net with no pad is joined too, and still dangling or isolated") {
    const std::string pads = padAt(5, 5, "GND", lowUuid, "U1") + padAt(15, 5, "GND", highUuid, "U2") + segment(5, 5, 15, 5, "GND", otherUuid);
    // A pour on another layer that nothing reaches.
    const qicad::Board pour = parsed(pads + zone({{0, 0, 20, 10}}, "GND", "In1.Cu"));
    CHECK(checked(pour, Check::UnconnectedItems).violations.size() == 1);
    CHECK(checked(pour, Check::IsolatedCopper).violations.size() == 1);
    // A stub of track, and a via, reaching nothing.
    const qicad::Board stubs = parsed(pads + segment(30, 0, 40, 0, "GND", "00000000-0000-0000-0000-000000000012") + via(50, 0, "GND", "00000000-0000-0000-0000-000000000013"));
    CHECK(checked(stubs, Check::UnconnectedItems).violations.size() == 2);
    CHECK(checked(stubs, Check::TrackDangling).violations.size() == 1);

    // An island of a zone that otherwise reaches its net, joined to the rest of it.
    const qicad::Board islanded = parsed(padAt(5, 5, "GND", lowUuid, "U1") + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}));
    const auto island = only(checked(islanded, Check::UnconnectedItems));
    CHECK((itemUuids(island) == std::vector{lowUuid, highestUuid}));
    CHECK(near(island.locations[0].point.x(), 5.0));
    CHECK(near(island.locations[1].point.x(), 12.0));
    CHECK(checked(islanded, Check::IsolatedCopper).violations.size() == 1);
}

TEST_CASE("unconnected items: other nets' copper joins nothing, and netless items need nothing") {
    const std::string pads = padAt(0, 0, "GND", lowUuid, "U1") + padAt(10, 0, "GND", highUuid, "U2");
    const auto report = checked(parsed(pads + segment(0, 0, 10, 0, "VCC", otherUuid)), Check::UnconnectedItems);
    const auto violation = only(report);
    CHECK(violation.items[0].net == "GND");
    CHECK(checked(parsed(padAt(0, 0, "", lowUuid, "U1") + padAt(10, 0, "", highUuid, "U2")), Check::UnconnectedItems).violations.empty());
}

TEST_CASE("unconnected items: pads of one jumper group are joined in their footprint, whatever their nets") {
    const std::string pads = pad("1", -2, 0, "GND", lowUuid) + pad("2", 2, 0, "GND", highUuid);
    CHECK(checked(parsed(footprint(0, 0, pads)), Check::UnconnectedItems).violations.size() == 1);
    CHECK(checked(parsed(footprint(0, 0, "(jumper_pad_groups (\"1\" \"2\")) " + pads)), Check::UnconnectedItems).violations.empty());

    // GND through a jumper to VCC, along a VCC track, and through another jumper back to GND.
    const std::string first = pad("1", -2, 0, "GND", lowUuid) + pad("2", 2, 0, "VCC", highUuid);
    const std::string second = pad("1", -2, 0, "VCC", highestUuid) + pad("2", 2, 0, "GND", otherUuid);
    const std::string between = segment(2, 0, 18, 0, "VCC", "00000000-0000-0000-0000-000000000012");
    const std::string jumpered = "(jumper_pad_groups (\"1\" \"2\")) ";
    CHECK(checked(parsed(footprint(0, 0, jumpered + first, "J1") + footprint(20, 0, jumpered + second, "J2") + between), Check::UnconnectedItems).violations.empty());
    const auto apart = only(checked(parsed(footprint(0, 0, jumpered + first, "J1") + footprint(20, 0, second, "J2") + between), Check::UnconnectedItems));
    CHECK(apart.items[0].net == "GND");

    // Pads of one number, where duplicates are said to be jumpers.
    const std::string twins = pad("1", -2, 0, "GND", lowUuid) + pad("1", 2, 0, "GND", highUuid);
    CHECK(checked(parsed(footprint(0, 0, twins)), Check::UnconnectedItems).violations.size() == 1);
    CHECK(checked(parsed(footprint(0, 0, "(duplicate_pad_numbers_are_jumpers yes) " + twins)), Check::UnconnectedItems).violations.empty());
}

TEST_CASE("unconnected items: an exclusion matches on any layer") {
    const qicad::Board board = parsed(padAt(0, 0, "GND", highUuid, "U1") + padAt(10, 0, "GND", lowUuid, "U2"));
    const auto violation = only(checked(board, Check::UnconnectedItems));
    auto exclusion = drc::exclusion(violation);
    REQUIRE(exclusion.has_value());
    exclusion->marker.layer = "BL_B_Cu";
    qicad::Environment environment;
    drc::RuleSet set = board.designRules(environment, nullptr);
    set.checks = {{Check::UnconnectedItems, qicad::Severity::Error}};
    set.exclusions.push_back(*exclusion);
    const auto report = board.checkDesignRulesAndWait(std::move(set), environment);
    REQUIRE_OK(report);
    CHECK(only(*report).exclusion.has_value());
}

// --- dangling tracks -------------------------------------------------------------------

TEST_CASE("track dangling: a track free at either end, at the first free end") {
    const auto both = only(checked(parsed(segment(0, 0, 10, 0)), Check::TrackDangling));
    CHECK(!std::get<drc::TrackEnd>(both.items[0].part).end);
    CHECK(near(both.locations[0].point.x(), 0.0));
    CHECK(both.locations[0].layer == "F.Cu");
    CHECK(both.marker->type == drc::MarkerType::DanglingTrack);
    CHECK((markerItems(both) == std::vector{lowUuid}));
    CHECK(both.marker->xNanometres == 0);
    CHECK(!both.marker->layer);
    // Its start connected, its end.
    const auto end = only(checked(parsed(segment(0, 0, 10, 0) + padAt(0, 0, "GND", highUuid)), Check::TrackDangling));
    CHECK(std::get<drc::TrackEnd>(end.items[0].part).end);
    CHECK(end.marker->xNanometres == 10000000);
}

TEST_CASE("track dangling: lands, tracks and fills of its net connect an end") {
    // Into a pad: that end connects.
    const auto intoPad = only(checked(parsed(segment(0, 0, 10, 0) + padAt(10, 0, "GND", highUuid)), Check::TrackDangling));
    CHECK(!std::get<drc::TrackEnd>(intoPad.items[0].part).end);
    const std::string start = padAt(0, 0, "GND", otherUuid, "U2");
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + padAt(10, 0, "GND", highUuid)), Check::TrackDangling).violations.empty());
    // A land of another named net shorts it, and joins the end as far as dangling goes.
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + padAt(10, 0, "VCC", highUuid)), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + padAt(10, 0, "", highUuid)), Check::TrackDangling).violations.size() == 1);
    // Two tracks meeting end to end, and one ending part way along another, which mends
    // neither of the other's ends.
    CHECK(checked(parsed(segment(0, 0, 10, 0) + segment(10, 0, 20, 0, "GND", highUuid)), Check::TrackDangling).violations.size() == 2);
    const auto tee = checked(parsed(segment(0, 0, 10, 0) + segment(5, 0, 5, 10, "GND", highUuid)), Check::TrackDangling);
    REQUIRE(tee.violations.size() == 2);
    for (const auto& violation : tee.violations) {
        const bool crossed = violation.items[0].uuid.str() == lowUuid;
        CHECK(near(violation.locations[0].point.x(), crossed ? 0.0 : 5.0));
        CHECK(near(violation.locations[0].point.y(), crossed ? 0.0 : 10.0));
    }
    // A via, and a fill of its net.
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + via(10, 0, "GND", highUuid)), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + zone({{8, -2, 20, 2}})), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + zone({{8, -2, 20, 2}}, "VCC")), Check::TrackDangling).violations.empty());
}

TEST_CASE("track dangling: what touches an end connects it") {
    // The track's round end reaches 10.1, the pad's edge.
    const std::string start = padAt(0, 0, "GND", otherUuid, "U2");
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + padAt(10.6, 0, "GND", highUuid)), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + padAt(10.61, 0, "GND", highUuid)), Check::TrackDangling).violations.size() == 1);
    // And a fill's edge.
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + zone({{10.1, -2, 20, 2}})), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(0, 0, 10, 0) + start + zone({{10.11, -2, 20, 2}})), Check::TrackDangling).violations.size() == 1);
}

TEST_CASE("track dangling: one item touching both ends of a short track joins one of them") {
    // A long track joined at both ends by pads, and a short one lying along its middle.
    const std::string held = segment(0, 0, 10, 0, "GND", highUuid) + padAt(0, 0, "GND", otherUuid, "U2") + padAt(10, 0, "GND", highestUuid, "U3");
    const auto stub = [&](double from, double to) {
        const drc::Violation violation = only(checked(parsed(held + segment(from, 0, to, 0)), Check::TrackDangling));
        CHECK(violation.items[0].uuid.str() == lowUuid);
        return violation;
    };
    // The long track joins the end nearer one of its ends, leaving the other free.
    const auto towardEnd = stub(5.0, 5.05);
    CHECK(!std::get<drc::TrackEnd>(towardEnd.items[0].part).end);
    CHECK(near(towardEnd.locations[0].point.x(), 5.0));
    const auto towardStart = stub(5.05, 5.0);
    CHECK(std::get<drc::TrackEnd>(towardStart.items[0].part).end);
    CHECK(near(towardStart.locations[0].point.x(), 5.0));
    // As near, it joins the short track's end.
    const auto even = stub(4.99, 5.01);
    CHECK(!std::get<drc::TrackEnd>(even.items[0].part).end);
    // A fill joins both ends, and so does a pad or via, though the track's round ends reach
    // beyond it.
    CHECK(checked(parsed(segment(0, 0, 0.05, 0) + zone({{-1, -1, 1, 1}})), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(-0.1, 0, 0.1, 0) + padAt(0, 0, "GND", highUuid)), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(-0.45, 0, 0.45, 0) + padAt(0, 0, "GND", highUuid)), Check::TrackDangling).violations.empty());
    CHECK(checked(parsed(segment(-0.25, 0, 0.25, 0) + via(0, 0, "GND", highUuid)), Check::TrackDangling).violations.empty());
    // Two items, one at each end, join both.
    CHECK(checked(parsed(segment(0, 0, 10, 0) + padAt(0, 0, "GND", highUuid, "U2") + padAt(10, 0, "GND", highestUuid, "U3")), Check::TrackDangling).violations.empty());
}

TEST_CASE("track dangling: netless copper connects netless tracks, but a netless fill does not") {
    const std::string track = segment(0, 0, 10, 0, "") + padAt(0, 0, "", highUuid, "U1");
    CHECK(checked(parsed(track + padAt(10, 0, "", otherUuid, "U2")), Check::TrackDangling).violations.empty());
    const auto fill = only(checked(parsed(track + zone({{8, -2, 20, 2}}, "")), Check::TrackDangling));
    CHECK(std::get<drc::TrackEnd>(fill.items[0].part).end);
}

TEST_CASE("track dangling: a routed arc's ends") {
    const std::string arc = "(arc (start 5 0) (mid 3.535534 3.535534) (end 0 5) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n";
    const auto violation = only(checked(parsed(arc + padAt(0, 5, "GND", highUuid)), Check::TrackDangling));
    CHECK(!std::get<drc::TrackEnd>(violation.items[0].part).end);
    CHECK(near(violation.locations[0].point.x(), 5.0));
    CHECK(near(violation.locations[0].point.y(), 0.0));
}

// --- isolated copper -------------------------------------------------------------------

TEST_CASE("isolated copper: a part of a fill reaching nothing of its net") {
    const auto violation = only(checked(parsed(padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}})), Check::IsolatedCopper));
    CHECK(violation.severity == qicad::Severity::Error);
    // The zone alone, at the first point of the island's outline as it is stored.
    REQUIRE(violation.items.size() == 1);
    CHECK(violation.items[0].uuid.str() == highestUuid);
    CHECK(std::holds_alternative<drc::WholeItem>(violation.items[0].part));
    CHECK(near(violation.locations[0].point.x(), 12.0));
    CHECK(near(violation.locations[0].point.y(), 0.0));
    CHECK(violation.locations[0].layer == "F.Cu");
    CHECK((markerItems(violation) == std::vector{highestUuid}));
    CHECK(!violation.marker->layer);
    // Stored from another corner, it is marked there.
    const std::string turned = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                               ") (fill yes) (filled_polygon (layer \"F.Cu\") " + corners(0, 0, 10, 10) +
                               ") (filled_polygon (layer \"F.Cu\") (pts (xy 20 10) (xy 12 10) (xy 12 0) (xy 20 0))))\n";
    const auto stored = only(checked(parsed(padAt(5, 5, "GND", lowUuid) + turned), Check::IsolatedCopper));
    CHECK(near(stored.locations[0].point.x(), 20.0));
    CHECK(near(stored.locations[0].point.y(), 10.0));
}

TEST_CASE("isolated copper: a pour none of whose parts reach anything is isolated too") {
    CHECK(checked(parsed(zone({{0, 0, 10, 10}, {12, 0, 20, 10}})), Check::IsolatedCopper).violations.size() == 2);
    // On each layer apart: reaching its net on one layer does not connect its parts on another.
    const std::string both = "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                             ") (fill yes) (filled_polygon (layer \"F.Cu\") " + corners(0, 0, 20, 10) + ") (filled_polygon (layer \"B.Cu\") " + corners(0, 0, 9, 10) +
                             ") (filled_polygon (layer \"B.Cu\") " + corners(11, 0, 20, 10) + "))\n";
    const auto report = checked(parsed(padAt(5, 5, "GND", lowUuid) + both), Check::IsolatedCopper);
    REQUIRE(report.violations.size() == 2);
    CHECK(std::ranges::all_of(report.violations, [](const drc::Violation& violation) { return violation.locations[0].layer == "B.Cu"; }));
}

TEST_CASE("isolated copper: a part reaches its net through other fills, and vias") {
    // Through another zone's fill of its net, which reaches a pad.
    const std::string split = padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}) + zone({{20, 0, 30, 10}}, "GND", "F.Cu", otherUuid);
    CHECK(checked(parsed(split + padAt(25, 5, "GND", highUuid, "U2")), Check::IsolatedCopper).violations.empty());
    // Without it, both are islands.
    const auto apart = checked(parsed(split), Check::IsolatedCopper);
    std::vector<std::string> zones;
    for (const auto& violation : apart.violations) {
        zones.push_back(violation.items[0].uuid.str());
    }
    std::ranges::sort(zones);
    CHECK((zones == std::vector{highestUuid, otherUuid}));
    // Through a via of its net, wherever the via goes.
    CHECK(checked(parsed(padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}) + via(15, 5, "GND", otherUuid)), Check::IsolatedCopper).violations.empty());
    CHECK(checked(parsed(padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}) + via(15, 5, "VCC", otherUuid)), Check::IsolatedCopper).violations.size() == 1);
}

TEST_CASE("isolated copper: a netless zone's parts all are, but a thieving zone and teardrops have none") {
    // Netless copper does not connect a netless zone.
    CHECK(checked(parsed(padAt(5, 5, "", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}, "")), Check::IsolatedCopper).violations.size() == 2);
    CHECK(checked(parsed(padAt(5, 5, "GND", lowUuid) + zone({{0, 0, 10, 10}, {12, 0, 20, 10}}, "GND", "F.Cu", highestUuid, "(attr (teardrop (type padvia)))")),
                  Check::IsolatedCopper)
              .violations.empty());
    const std::string thieving = "(zone (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                                 ") (fill yes (mode thieving) (thieving (type squares) (size 1) (gap 0.5) (width 0.2) (stagger no) (orientation 0))) (filled_polygon (layer \"F.Cu\") " +
                                 corners(0, 0, 1, 1) + ") (filled_polygon (layer \"F.Cu\") " + corners(2, 0, 3, 1) + "))\n";
    CHECK(checked(parsed(thieving, "20260513"), Check::IsolatedCopper).violations.empty());
}

TEST_CASE("isolated copper: a stored part with no copper as it is drawn is no island, and needs no connection") {
    // Spikes narrower than the fill's half-nanometre tolerance among a zone's stored parts, as
    // a fill can leave where it meets another zone: one along the edge of the zone's other
    // part, one a wedge, and one off on its own.  Drawn, none is copper.
    const std::string spikes = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                               ") (fill yes) (filled_polygon (layer \"F.Cu\") " + corners(0, 0, 10, 10) +
                               ") (filled_polygon (layer \"F.Cu\") (pts (xy 2 -0.0000001) (xy 4 -0.0000001) (xy 2 -0.0000004)))"
                               " (filled_polygon (layer \"F.Cu\") (pts (xy 6 -0.0000001) (xy 8 -0.000001) (xy 6.0001 -0.0000001)))"
                               " (filled_polygon (layer \"F.Cu\") (pts (xy 14 5) (xy 16 5) (xy 14.0001 5.0000003))))\n";
    const qicad::Board board = parsed(padAt(5, 5, "GND", lowUuid) + spikes);
    CHECK(checked(board, Check::IsolatedCopper).violations.empty());
    CHECK(checked(board, Check::UnconnectedItems).violations.empty());
    // A part with copper as narrow is still an island.
    const std::string sliver = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                               ") (fill yes) (filled_polygon (layer \"F.Cu\") " + corners(0, 0, 10, 10) +
                               ") (filled_polygon (layer \"F.Cu\") (pts (xy 14 5) (xy 16 5) (xy 16 5.001) (xy 14 5.001))))\n";
    CHECK(checked(parsed(padAt(5, 5, "GND", lowUuid) + sliver), Check::IsolatedCopper).violations.size() == 1);
}

TEST_CASE("isolated copper: a graphic of its net connects a part for filling as it does here") {
    // A GND pour cut in two by a VCC track, removing its islands; a GND graphic in the side without
    // the pad keeps that side.
    const auto parts = [&](const std::string& more) {
        const std::string body = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                                 ") (fill (island_removal_mode 0)))\n" + padAt(5, 5, "GND", lowUuid) + segment(10, -1, 10, 11, "VCC", otherUuid) + more;
        qicad::Board board = parsed(body);
        board.setStandardInputs(qicad::Environment{}, nullptr);
        board.startJob<qicad::board::JobKind::DesignRules>();
        board.waitForJobs();
        REQUIRE(board.designRuleReport() != nullptr);
        CHECK(std::ranges::none_of(board.designRuleReport()->violations, [](const drc::Violation& violation) { return violation.check == Check::IsolatedCopper; }));
        return board.filledPolygons(*board.zones()).size();
    };
    CHECK(parts("") == 1);
    const std::string graphic = "(gr_line (start 14 5) (end 16 5) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (net \"GND\") (uuid \"00000000-0000-0000-0000-000000000012\"))\n";
    CHECK(parts(graphic) == 2);
}

TEST_CASE("isolated copper: what this library's fill keeps as islands, and nothing else") {
    // A GND pour cut in two by a VCC track, keeping its islands: the side without the pad is one.
    const std::string body = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + highestUuid + "\") (polygon " + corners(0, 0, 20, 10) +
                             ") (fill (island_removal_mode 1)))\n" + padAt(5, 5, "GND", lowUuid) + segment(10, -1, 10, 11, "VCC", otherUuid);
    qicad::Board board = parsed(body);
    board.setStandardInputs(qicad::Environment{}, nullptr);
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    const auto report = board.designRuleReport();
    REQUIRE(report != nullptr);
    std::vector<std::pair<double, double>> kept;
    for (const auto& polygon : board.filledPolygons(*board.zones())) {
        if (polygon.island) {
            const auto first = BRep2d::startPoint(polygon.shape.loops.front().edges.front());
            kept.emplace_back(first.x(), first.y());
        }
    }
    REQUIRE(kept.size() == 1);
    std::vector<std::pair<double, double>> reported;
    for (const auto& violation : report->violations) {
        if (violation.check == Check::IsolatedCopper) {
            reported.emplace_back(violation.locations[0].point.x(), violation.locations[0].point.y());
        }
    }
    CHECK(reported == kept);
}

// --- starved thermals ------------------------------------------------------------------

TEST_CASE("starved thermal: a pad with fewer spokes than the two required") {
    CHECK(checked(thermalBoard(spokedFill({0, 1, 2, 3})), Check::StarvedThermal).violations.empty());
    CHECK(checked(thermalBoard(spokedFill({0, 2})), Check::StarvedThermal).violations.empty());
    const auto violation = only(checked(thermalBoard(spokedFill({2})), Check::StarvedThermal));
    CHECK(violation.severity == qicad::Severity::Error);
    // Fixed roles: the zone, then the pad, marked at the pad on its layer.
    CHECK((itemUuids(violation) == std::vector{lowUuid, highUuid}));
    CHECK((markerItems(violation) == std::vector{lowUuid, highUuid}));
    CHECK(violation.marker->type == drc::MarkerType::StarvedThermal);
    CHECK(violation.marker->xNanometres == 10000000);
    CHECK(violation.marker->yNanometres == 10000000);
    CHECK(violation.marker->layer == "BL_F_Cu");
    REQUIRE(violation.measurement.has_value());
    CHECK(violation.measurement->measured == 1.0);
    CHECK(violation.measurement->required == 2.0);
    CHECK(violation.measurement->unit == drc::Unit::Count);
    CHECK(violation.measurement->source.kind == drc::RequirementSource::Kind::BuiltIn);
    // A pad the fill does not cross the gap to at all is not judged.
    CHECK(checked(thermalBoard(spokedFill({})), Check::StarvedThermal).violations.empty());
}

TEST_CASE("starved thermal: the project's count, and a rule's, which replaces it") {
    const qicad::Project three = project(R"({"board": {"design_settings": {"rules": {"min_resolved_spokes": 3}}}})");
    const auto fromProject = only(checked(thermalBoard(spokedFill({0, 2})), Check::StarvedThermal, nullptr, &three));
    CHECK(fromProject.measurement->required == 3.0);
    CHECK(fromProject.measurement->source.kind == drc::RequirementSource::Kind::Project);

    const qicad::CustomRules one = rulesOf("(rule \"one\" (constraint min_resolved_spokes 1))");
    CHECK(checked(thermalBoard(spokedFill({2})), Check::StarvedThermal, &one, &three).violations.empty());
    const auto ruled = only(checked(thermalBoard(spokedFill({0, 1, 2})), Check::StarvedThermal, "(rule \"four\" (severity warning) (constraint min_resolved_spokes 4))"));
    CHECK(ruled.severity == qicad::Severity::Warning);
    CHECK(ruled.measurement->measured == 3.0);
    CHECK(ruled.measurement->source.kind == drc::RequirementSource::Kind::Rule);
    CHECK(ruled.measurement->source.name == "four");
    // A rule naming the zone and the pad either way round.
    CHECK(checked(thermalBoard(spokedFill({2})), Check::StarvedThermal, "(rule \"one\" (constraint min_resolved_spokes 1) (condition \"A.Type == 'Pad' && B.Type == 'Zone'\"))")
              .violations.empty());
}

TEST_CASE("starved thermal: a custom pad's thermal template says how many it needs") {
    // Three vectors, right, left and down: two spokes are too few, and three enough.
    const std::string custom = "(pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\") (options (clearance outline) (anchor rect))"
                               " (primitives (gr_vector (start 0 0) (end 2 0)) (gr_vector (start 0 0) (end -2 0)) (gr_vector (start 0 0) (end 0 2)))"
                               " (uuid \"" + highUuid + "\"))";
    const auto starved = only(checked(thermalBoard(spokedFill({0, 2}), "", "", "", custom), Check::StarvedThermal));
    CHECK(starved.measurement->measured == 2.0);
    CHECK(starved.measurement->required == 3.0);
    CHECK(starved.measurement->source.kind == drc::RequirementSource::Kind::Pad);
    CHECK(checked(thermalBoard(spokedFill({0, 1, 2}), "", "", "", custom), Check::StarvedThermal).violations.empty());
    // A rule's count gives way to it, but the rule still decides the severity.
    const auto ruled = only(checked(thermalBoard(spokedFill({0, 2}), "", "", "", custom), Check::StarvedThermal,
                                    "(rule \"one\" (severity warning) (constraint min_resolved_spokes 1))"));
    CHECK(ruled.measurement->required == 3.0);
    CHECK(ruled.severity == qicad::Severity::Warning);
}

TEST_CASE("starved thermal: tracks and graphics of the net from the pad to the fill are spokes") {
    // One spoke of fill from the left, and a GND track out to the right.
    const std::string track = segment(10, 10, 15, 10, "GND", otherUuid, "F.Cu", 0.4);
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", track), Check::StarvedThermal).violations.empty());
    // Of another net, it is no spoke.
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", segment(10, 10, 15, 10, "VCC", otherUuid, "F.Cu", 0.4)), Check::StarvedThermal).violations.size() == 1);
    // Nor is one that does not reach the pad, nor one whose other end is not in the fill.
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", segment(10.8, 10, 15, 10, "GND", otherUuid, "F.Cu", 0.4)), Check::StarvedThermal).violations.size() == 1);
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", segment(10.2, 10, 10.6, 10, "GND", otherUuid, "F.Cu", 0.4)), Check::StarvedThermal).violations.size() == 1);
    // A copper graphic of its net likewise.
    const std::string graphic = "(gr_line (start 10 10) (end 15 10) (stroke (width 0.4) (type solid)) (layer \"F.Cu\") (net \"GND\") (uuid \"" + otherUuid + "\"))\n";
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", graphic), Check::StarvedThermal).violations.empty());
    // A closed one by its connection points: a rectangle's corners, one on the pad and another in
    // the fill; but filled, its one anchor is its centre, and it is none.
    const auto box = [&](const std::string& fill) {
        return "(gr_rect (start 10.2 9.8) (end 15 10.2) (stroke (width 0.1) (type solid)) (fill " + fill + ") (layer \"F.Cu\") (net \"GND\") (uuid \"" + otherUuid + "\"))\n";
    };
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", box("no")), Check::StarvedThermal).violations.empty());
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", box("yes")), Check::StarvedThermal).violations.size() == 1);
    // Nor is a netless one.
    const std::string netless = "(gr_line (start 10 10) (end 15 10) (stroke (width 0.4) (type solid)) (layer \"F.Cu\") (uuid \"" + otherUuid + "\"))\n";
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", netless), Check::StarvedThermal).violations.size() == 1);
    // Its end in the pad's side must be strictly inside the land grown by half the gap, 10.75 here.
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", segment(10.74, 10, 15, 10, "GND", otherUuid, "F.Cu", 0.6)), Check::StarvedThermal).violations.empty());
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", segment(10.75, 10, 15, 10, "GND", otherUuid, "F.Cu", 0.6)), Check::StarvedThermal).violations.size() == 1);
    // Each counts once, even along a spoke of fill.
    CHECK(checked(thermalBoard(spokedFill({2}), "", "", segment(10, 10, 5, 10, "GND", otherUuid, "F.Cu", 0.4)), Check::StarvedThermal).violations.empty());
    const auto three = checked(thermalBoard(spokedFill({2}), "", "", segment(10, 10, 5, 10, "GND", otherUuid, "F.Cu", 0.4)), Check::StarvedThermal,
                               "(rule \"three\" (constraint min_resolved_spokes 3))");
    CHECK(only(three).measurement->measured == 2.0);
}

TEST_CASE("starved thermal: spokes to a part of the fill joined to nothing else count only alone") {
    // The pad's one spoke from the left reaches a part of the fill that only it joins; a second part
    // meets the pad by spokes from the right and the top, and reaches a via besides.  The spokes end
    // inside the land apart, so the parts stay two.
    const BRep2d island = Box2d{{0, 0}, {8, 20}}.brep().united(Box2d{{0, 9.8}, {9.7, 10.2}}.brep());
    const BRep2d joined = Box2d{{12, 0}, {20, 20}}.brep().united(Box2d{{8.5, 0}, {12.5, 8}}.brep()).united(Box2d{{10.3, 9.8}, {12.5, 10.2}}.brep()).united(Box2d{{9.8, 0}, {10.2, 9.7}}.brep());
    const auto board = [&](const std::vector<BRep2d>& parts) {
        qicad::Board out = parsed(zone({{0, 0, 20, 20}}, "GND", "F.Cu", lowUuid) + padAt(10, 10, "GND", highUuid) + via(15, 15, "GND", otherUuid));
        std::vector<qicad::board::FilledPolygon> polygons;
        for (const BRep2d& part : parts) {
            polygons.push_back({"F.Cu", false, part, {}});
        }
        REQUIRE_OK(out.setZoneFill(*out.zones(), polygons));
        return out;
    };
    // The second part's two spokes count, the island's not.
    const qicad::CustomRules three = rulesOf("(rule \"three\" (constraint min_resolved_spokes 3))");
    const auto counted = only(checked(board({island, joined}), Check::StarvedThermal, &three));
    CHECK(counted.measurement->measured == 2.0);
    // With only the island, its spoke counts.
    const auto alone = only(checked(board({island}), Check::StarvedThermal));
    CHECK(alone.measurement->measured == 1.0);
}

TEST_CASE("starved thermal: only pads connecting by thermal reliefs with a gap") {
    // Solid, or by no connection, has no spokes to count.
    CHECK(checked(thermalBoard(spokedFill({2}), "(zone_connect 2)"), Check::StarvedThermal).violations.empty());
    CHECK(checked(thermalBoard(spokedFill({2}), "(zone_connect 0)"), Check::StarvedThermal).violations.empty());
    CHECK(checked(thermalBoard(spokedFill({2}), "", "(connect_pads yes (clearance 0.5))"), Check::StarvedThermal).violations.empty());
    // No gap.
    CHECK(checked(thermalBoard(spokedFill({2}), "(thermal_gap 0)"), Check::StarvedThermal).violations.empty());
    // A fill covering the land all round, as a stale one may.
    CHECK(checked(thermalBoard(Box2d{{0, 0}, {20, 20}}.brep()), Check::StarvedThermal).violations.empty());
}

TEST_CASE("starved thermal: only pads within the zone's outline's box, on a layer it has a fill on") {
    qicad::Board outside = parsed(zone({{0, 0, 20, 20}}, "GND", "F.Cu", lowUuid) + padAt(30, 10, "GND", highUuid));
    CHECK(checked(outside, Check::StarvedThermal).violations.empty());
    qicad::Board unfilled = parsed("(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + corners(0, 0, 20, 20) + "))\n" + padAt(10, 10, "GND", highUuid));
    CHECK(checked(unfilled, Check::StarvedThermal).violations.empty());
}

TEST_CASE("starved thermal: spokes this library's fill prunes are not counted") {
    // VCC tracks where three of the four spokes would land.
    const std::string body = "(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + corners(0, 0, 20, 20) + "))\n" +
                             padAt(10, 10, "GND", highUuid) + segment(8.875, 0, 8.875, 20, "VCC", "00000000-0000-0000-0000-000000000011") +
                             segment(0, 8.875, 20, 8.875, "VCC", "00000000-0000-0000-0000-000000000012") +
                             segment(0, 11.125, 20, 11.125, "VCC", "00000000-0000-0000-0000-000000000013");
    qicad::Board board = parsed(body);
    board.setStandardInputs(qicad::Environment{}, nullptr);
    board.startJob<qicad::board::JobKind::DesignRules>();
    board.waitForJobs();
    const auto report = board.designRuleReport();
    REQUIRE(report != nullptr);
    std::vector<drc::Violation> starved;
    std::ranges::copy_if(report->violations, std::back_inserter(starved), [](const drc::Violation& violation) { return violation.check == Check::StarvedThermal; });
    REQUIRE(starved.size() == 1);
    CHECK(starved.front().measurement->measured == 1.0);

    // Without them, all four.
    qicad::Board clear = parsed("(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + lowUuid + "\") (polygon " + corners(0, 0, 20, 20) + "))\n" + padAt(10, 10, "GND", highUuid));
    clear.setStandardInputs(qicad::Environment{}, nullptr);
    clear.startJob<qicad::board::JobKind::DesignRules>();
    clear.waitForJobs();
    REQUIRE(clear.designRuleReport() != nullptr);
    CHECK(std::ranges::none_of(clear.designRuleReport()->violations, [](const drc::Violation& violation) { return violation.check == Check::StarvedThermal; }));
}

// --- reporting -------------------------------------------------------------------------

TEST_CASE("connectivity checks: are named in a report, and give what they found") {
    const qicad::Board board = parsed(padAt(0, 0, "GND", highUuid, "U1") + padAt(10, 0, "GND", lowUuid, "U2"));
    const auto missing = only(checked(board, Check::UnconnectedItems));
    CHECK(drc::describe(missing, board) == "Missing connection: pad 1 of U2 (net GND) and pad 1 of U1 (net GND)");
    // A track free at its end, and another free at both.
    const qicad::Board tracks = parsed(padAt(20, 0, "VCC", highUuid, "U1") + segment(20, 0, 30, 0, "VCC", otherUuid) + segment(40, 0, 50, 0, "VCC", lowUuid));
    const auto dangling = checked(tracks, Check::TrackDangling);
    REQUIRE(dangling.violations.size() == 2);
    CHECK(drc::describe(*dangling.violations.begin(), tracks).find("Dangling track: ") == 0);
    const qicad::Json json = drc::encode(dangling, tracks);
    std::vector<std::string> ends;
    for (const auto& violation : json["violations"]) {
        ends.push_back(violation["items"][0]["track_end"].get<std::string>());
    }
    std::ranges::sort(ends);
    CHECK((ends == std::vector<std::string>{"end", "start"}));
    CHECK(json["violations"][0]["items"][0]["name"].get<std::string>().find(" of track") != std::string::npos);
}

// --- copper slivers -------------------------------------------------------------------

namespace {

    /// A filled copper polygon on F.Cu through `points`, of `net`.
    std::string copperPolygon(const std::string& points, const std::string& net, const std::string& uuid) {
        return "(gr_poly (pts " + points + ") (stroke (width 0) (type solid)) (fill yes) (layer \"F.Cu\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

}  // namespace

TEST_CASE("copper sliver: a long, sharp point of copper, whatever its net") {
    // A spike 5 mm long and 0.6 wide at its foot, about 7 degrees at its point.
    const std::string spike = copperPolygon("(xy 0 0) (xy 5 0.3) (xy 0 0.6)", "GND", lowUuid);
    const auto found = only(checked(parsed(spike), Check::CopperSliver));
    CHECK(found.items.empty());
    CHECK(near(found.locations[0].point.x(), 5.0));
    CHECK(near(found.locations[0].point.y(), 0.3));
    CHECK(found.locations[0].layer == "F.Cu");
    REQUIRE(found.marker.has_value());
    CHECK(found.marker->type == drc::MarkerType::CopperSliver);
    CHECK(found.marker->layer == std::optional<std::string>(*drc::markerLayer("F.Cu")));
    // Wider than the tolerance's 20 degrees, no sliver.
    CHECK(checked(parsed(copperPolygon("(xy 0 0) (xy 2 0.6) (xy 0 1.2)", "GND", lowUuid)), Check::CopperSliver).violations.empty());
    // As sharp, but its sides' far ends no further apart than the width's 0.08 mm: no sliver.
    CHECK(checked(parsed(copperPolygon("(xy 0 0) (xy 0.1 0.006) (xy 0 0.012)", "GND", lowUuid)), Check::CopperSliver).violations.empty());
    // An arc of 0.3 mm meeting a line along its tangent: a sliver at the point, though 0.23 mm
    // along them the two are already more than 20 degrees apart.
    const auto horn = only(checked(parsed(copperPolygon("(xy 0 0) (xy 1 0) (xy 1 0.3) (xy 0.3 0.3) (arc (start 0.3 0.3) (mid 0.212132 0.087868) (end 0 0))", "GND", lowUuid)),
                                   Check::CopperSliver));
    CHECK(near(horn.locations[0].point.x(), 0.0));
    CHECK(near(horn.locations[0].point.y(), 0.0));
    // Two rounds just touching meet along one tangent, but with nothing between them there.
    const std::string touching = "(gr_circle (center 0 0) (end 0.5 0) (stroke (width 0) (type solid)) (fill yes) (layer \"F.Cu\") (net \"GND\") (uuid \"" + lowUuid + "\"))\n"
                                 "(gr_circle (center 1 0) (end 1.5 0) (stroke (width 0) (type solid)) (fill yes) (layer \"F.Cu\") (net \"GND\") (uuid \"" + highUuid + "\"))\n";
    CHECK(checked(parsed(touching), Check::CopperSliver).violations.empty());
    // A sharp notch between copper is no point of copper.
    CHECK(checked(parsed(copperPolygon("(xy 0 0) (xy 10 0) (xy 10 2) (xy 5 0.3) (xy 0 2)", "GND", lowUuid)), Check::CopperSliver).violations.empty());
    // Copper of two nets is one shape: a point made of both is a sliver.
    const std::string halves = copperPolygon("(xy 0 0) (xy 5 0.3) (xy 0 0.3)", "GND", lowUuid) + copperPolygon("(xy 0 0.3) (xy 5 0.3) (xy 0 0.6)", "VCC", highUuid);
    CHECK(checked(parsed(halves), Check::CopperSliver).violations.size() == 1);
}

TEST_CASE("copper sliver: the point beside a gap of a nanometre in copper, and none beside a third of one") {
    // A wedge 4 mm long below a pour's edge, its upper side running from the edge out to its point
    // `gap` below it, as one zone's fill can lie along another's: the gap opens at the point.
    const auto wedge = [&](const std::string& gap) {
        return copperPolygon("(xy 0 0) (xy 10 0) (xy 10 5) (xy 0 5)", "GND", lowUuid) + copperPolygon("(xy 2 0) (xy 6 -" + gap + ") (xy 2 -0.3)", "GND", highUuid);
    };
    // A nanometre is kept, so the point is copper's own, about 4 degrees.
    const auto found = only(checked(parsed(wedge("0.000001")), Check::CopperSliver));
    CHECK(near(found.locations[0].point.x(), 6.0));
    CHECK(near(found.locations[0].point.y(), -0.000001, 1e-9));
    // Under the half-nanometre tolerance, the point is on the edge, and the copper runs on past it.
    CHECK(checked(parsed(wedge("0.0000003")), Check::CopperSliver).violations.empty());
}
