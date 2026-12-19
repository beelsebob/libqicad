/// @file
/// Checking the solder mask: openings in it that reach copper of two nets, and openings that meet or leave
/// less than the board's least web of mask between them, all reported as solder_mask_bridge.
#include <algorithm>
#include <cmath>
#include <cstddef>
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
#include "QiCad/Json.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    namespace drc = qicad::drc;
    using drc::Check;
    using qicad::board::ItemReference;

    const std::string firstUuid = "00000000-0000-0000-0000-00000000000a";
    const std::string secondUuid = "00000000-0000-0000-0000-00000000000b";
    const std::string thirdUuid = "00000000-0000-0000-0000-00000000000c";
    const std::string fourthUuid = "00000000-0000-0000-0000-00000000000d";
    const std::string fifthUuid = "00000000-0000-0000-0000-00000000000e";

    /// A board of `body`, with `setup` as its setup's members.
    qicad::Board parsed(const std::string& body, const std::string& setup = "(pad_to_mask_clearance 0)") {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user) (35 "
            "\"F.Fab\" user))\n"
            "  (setup " +
            setup +
            ")\n"
            "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\") (net 3 \"SIG\")\n"
            "  (gr_rect (start -50 -50) (end 50 50) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\") (uuid "
            "\"00000000-0000-0000-0000-0000000000ff\"))\n" +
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

    /// A 1 mm square surface pad at (x, y) in its footprint, on `net` ("" for none).
    std::string pad(const std::string& name, double x, double y, const std::string& net, const std::string& uuid, const std::string& extra = "",
                    const std::string& shape = "rect") {
        return "(pad \"" + name + "\" smd " + shape + " (at " + number(x) + " " + number(y) + ") (size 1 1) " + extra + " (layers \"F.Cu\" \"F.Mask\")" +
               (net.empty() ? "" : " (net \"" + net + "\")") + " (uuid \"" + uuid + "\"))";
    }

    /// A footprint at (x, y) holding `body`.
    std::string footprint(double x, double y, const std::string& uuid, const std::string& body, const std::string& extra = "") {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at " + number(x) + " " + number(y) + ") (uuid \"" + uuid + "\") " + extra +
               "\n  (property \"Reference\" \"U1\" (at 0 0) (layer \"F.Fab\") (hide yes) (effects (font (size 1 1))))\n  " + body + ")\n";
    }

    /// Two pads of a footprint at (10, 10), their lands 0.2 mm apart, on GND and `net`.
    std::string twoPads(const std::string& net = "VCC", const std::string& extra = "", const std::string& attributes = "") {
        return footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid, extra) + pad("2", 0.6, 0, net, secondUuid, extra), attributes);
    }

    /// A filled rectangle on `layer`.
    std::string filledRect(double left, double top, double right, double bottom, const std::string& uuid, const std::string& layer = "F.Mask") {
        return "(gr_rect (start " + number(left) + " " + number(top) + ") (end " + number(right) + " " + number(bottom) +
               ") (stroke (width 0) (type solid)) (fill yes) (layer \"" + layer + "\") (uuid \"" + uuid + "\"))\n";
    }

    std::string track(double x0, double y0, double x1, double y1, const std::string& net, const std::string& uuid, double width = 0.1) {
        return "(segment (start " + number(x0) + " " + number(y0) + ") (end " + number(x1) + " " + number(y1) + ") (width " + number(width) +
               ") (layer \"F.Cu\") (net \"" + net + "\") (uuid \"" + uuid + "\"))\n";
    }

    drc::Report checked(const qicad::Board& board, const qicad::CustomRules* rules = nullptr, const qicad::Project* inProject = nullptr) {
        qicad::Environment environment;
        environment.project = inProject;
        drc::RuleSet set = board.designRules(environment, rules);
        set.checks = {{Check::SolderMaskBridge, qicad::Severity::Error}};
        auto report = board.checkDesignRulesAndWait(std::move(set), environment);
        REQUIRE_OK(report);
        for (const auto& warning : report->warnings) {
            std::cerr << "    warning: " << warning.message << '\n';
        }
        return std::move(*report);
    }

    drc::Report checked(const qicad::Board& board, const std::string& rules, const qicad::Project* inProject = nullptr) {
        const qicad::CustomRules parsedRules = rulesOf(rules);
        return checked(board, &parsedRules, inProject);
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

    /// The violation of `report` whose items are `items`, in order.
    const drc::Violation* withItems(const drc::Report& report, const std::vector<ItemReference>& items) {
        for (const drc::Violation& violation : report.violations) {
            if (violation.items.size() == items.size() && std::ranges::equal(violation.items, items, {}, &drc::ViolationItem::reference)) {
                return &violation;
            }
        }
        return nullptr;
    }

    std::vector<qicad::Uuid> uuids(std::initializer_list<std::string> texts) {
        std::vector<qicad::Uuid> out;
        for (const auto& text : texts) {
            out.emplace_back(text);
        }
        return out;
    }

}  // namespace

// --- openings meeting, or nearer than the least web ----------------------------------------

TEST_CASE("mask: two pads' openings meeting are compared only under a least web") {
    // Lands 0.2 apart, each opening grown by 0.15, overlap by 0.1, neither showing the other's copper.
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.15)")).violations.empty());
    const drc::Violation bridge = only(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)")));
    CHECK(bridge.check == Check::SolderMaskBridge);
    CHECK(bridge.severity == qicad::Severity::Error);
    REQUIRE(bridge.items.size() == 2);
    CHECK((bridge.items[0].reference == ItemReference{1, 1}));
    CHECK(bridge.items[0].net == "GND");
    CHECK((bridge.items[1].reference == ItemReference{1, 2}));
    CHECK(bridge.items[1].net == "VCC");
    // How near they came only made them a candidate: a bridge measures nothing.
    CHECK(!bridge.measurement.has_value());
    // At the middle of where the two pads' copper comes nearest, shown on the mask, which the marker keeps
    // no part of.
    REQUIRE(bridge.locations.size() == 1);
    CHECK(near(bridge.locations[0].point.x(), 10.0));
    CHECK(near(bridge.locations[0].point.y(), 9.5));
    CHECK(bridge.locations[0].layer == std::optional<std::string>("F.Mask"));
    REQUIRE(bridge.locations[0].region.has_value());
    REQUIRE(bridge.marker.has_value());
    CHECK(bridge.marker->type == drc::MarkerType::SolderMaskBridge);
    CHECK(bridge.marker->items == uuids({firstUuid, secondUuid}));
    CHECK(bridge.marker->xNanometres == 10000000);
    CHECK(bridge.marker->yNanometres == 9500000);
    CHECK(!bridge.marker->layer.has_value());
    // Touching is meeting.
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.1) (solder_mask_min_width 0.05)")).violations.size() == 1);
    CHECK(drc::describe(bridge, parsed(twoPads())).starts_with("Solder mask bridge: "));
}

TEST_CASE("mask: two openings nearer than the board's least web") {
    // Lands 0.2 apart, openings grown by 0.05, so 0.1 apart.
    const drc::Violation near = only(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.15)")));
    CHECK(!near.measurement.has_value());
    CHECK(::near(near.locations[0].point.x(), 10.0));
    // Exactly the width passes; with none, nothing is compared.
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.1)")).violations.empty());
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.05)")).violations.empty());
    // A solder_mask_sliver rule neither requires nor refines it.
    const std::string rule = "(rule \"web\" (constraint solder_mask_sliver (min 0.15mm)))";
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.05)"), rule).violations.empty());
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.12)"), rule).violations.size() == 1);
    // A legacy project's width was the board's to take on import, and is no fallback.
    const qicad::Project legacy = project(R"({"board": {"design_settings": {"rules": {"solder_mask_min_width": 0.15}}}})");
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.05)"), nullptr, &legacy).violations.empty());
}

TEST_CASE("mask: openings of one net pass, but not of none") {
    const std::string setup = "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)";
    CHECK(checked(parsed(twoPads("GND"), setup)).violations.empty());
    // An item with no net is on no net in common, even with another with none.
    const std::string half = footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid) + pad("2", 0.6, 0, "", secondUuid));
    CHECK(checked(parsed(half, setup)).violations.size() == 1);
    const std::string netless = footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "", firstUuid) + pad("2", 0.6, 0, "", secondUuid));
    CHECK(checked(parsed(netless, setup)).violations.size() == 1);
}

TEST_CASE("mask: round openings are compared on their curves") {
    // Lands of 1 mm diameter, centres 1.5 apart along a 3-4-5 diagonal, grown by 0.05: 0.4 apart.
    const std::string body = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid, "", "circle") + pad("2", 0.9, 1.2, "VCC", secondUuid, "", "circle"));
    CHECK(checked(parsed(body, "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.4)")).violations.empty());
    const drc::Violation web = only(checked(parsed(body, "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.4001)")));
    // Midway between the lands, 0.5 from each centre along the diagonal.
    CHECK(std::abs(web.locations[0].point.x() - (10 + 0.75 * 0.6)) < 1e-9);
    CHECK(std::abs(web.locations[0].point.y() - (10 + 0.75 * 0.8)) < 1e-9);
}

TEST_CASE("mask: two items are compared whatever other openings do") {
    // A rectangle opening all the gap still leaves the two pads' openings 0.1 apart as items.
    const drc::Report crossed =
        checked(parsed(twoPads() + filledRect(9.8, 9.3, 10.2, 10.7, thirdUuid), "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.15)"));
    const drc::Violation* pads = withItems(crossed, {{1, 1}, {1, 2}});
    REQUIRE(pads != nullptr);
    CHECK(pads->items.size() == 2);
}

// --- exemptions ------------------------------------------------------------------------------

TEST_CASE("mask: a footprint may allow its own pads to be bridged") {
    const std::string setup = "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)";
    CHECK(checked(parsed(twoPads("VCC", "", "(attr smd allow_soldermask_bridges)"), setup)).violations.empty());
    CHECK(checked(parsed(twoPads(), setup + " (allow_soldermask_bridges_in_footprints yes)")).violations.empty());
    CHECK(checked(parsed(twoPads(), setup + " (allow_soldermask_bridges_in_footprints no)")).violations.size() == 1);
    // The board's allows pads of one footprint only.
    const auto apart = [](const std::string& attributes) {
        return footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid), attributes) +
               footprint(10, 10, fourthUuid, pad("1", 0.6, 0, "VCC", secondUuid));
    };
    CHECK(checked(parsed(apart(""), setup + " (allow_soldermask_bridges_in_footprints yes)")).violations.size() == 1);
    // A footprint's allows what is found through its own openings: of two compared, the first by UUID.
    CHECK(checked(parsed(apart("(attr smd allow_soldermask_bridges)"), setup)).violations.empty());
    const std::string second = footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid)) +
                               footprint(10, 10, fourthUuid, pad("1", 0.6, 0, "VCC", secondUuid), "(attr smd allow_soldermask_bridges)");
    CHECK(checked(parsed(second, setup)).violations.size() == 1);
    // But not what another item's opening finds of its copper.
    const std::string shown = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid), "(attr smd allow_soldermask_bridges)") +
                              "(via (at 10.9 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"VCC\") (uuid \"" + secondUuid + "\"))\n";
    CHECK(checked(parsed(shown, "(pad_to_mask_clearance 0.45)")).violations.size() == 1);
}

TEST_CASE("mask: a net tie's pads, and one pad's parts, may share an opening") {
    const std::string setup = "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)";
    CHECK(checked(parsed(twoPads("VCC", "", "(net_tie_pad_groups \"1,2\")"), setup)).violations.empty());
    const std::string onePad = footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid) + pad("1", 0.6, 0, "VCC", secondUuid));
    CHECK(checked(parsed(onePad, setup)).violations.empty());
    // A short is no waiver: a track of another net touching the pad, shown by its opening.
    const std::string touching = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(10.5, 10, 13, 10, "VCC", secondUuid);
    CHECK(checked(parsed(touching, "(pad_to_mask_clearance 0.15)")).violations.size() == 1);
}

TEST_CASE("mask: a bridged_mask rule of severity ignore lets a candidate be") {
    const qicad::Board board = parsed(twoPads(), "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)");
    // Two items' openings need both ignored.
    CHECK(only(checked(board, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (condition \"A.NetName == 'VCC'\"))")).severity ==
          qicad::Severity::Error);
    CHECK(checked(board, "(rule \"bridged\" (constraint bridged_mask) (severity ignore))").violations.empty());
    // It sets no severity otherwise.
    CHECK(only(checked(board, "(rule \"bridged\" (constraint bridged_mask) (severity warning))")).severity == qicad::Severity::Error);
    CHECK(!only(checked(board, "(rule \"bridged\" (constraint bridged_mask) (severity exclusion))")).exclusion.has_value());
    // Two openings are tested on the mask.
    CHECK(checked(board, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (layer \"F.Mask\"))").violations.empty());
    CHECK(checked(board, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (layer \"F.Cu\"))").violations.size() == 1);
    // An opening reaching copper: the opening's item on the mask, the copper on the outer layer.
    const qicad::Board reaching =
        parsed(footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(8, 10.6, 12, 10.6, "VCC", secondUuid), "(pad_to_mask_clearance 0.1)");
    CHECK(checked(reaching, "(rule \"bridged\" (constraint bridged_mask) (severity ignore))").violations.empty());
    CHECK(checked(reaching, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (layer \"F.Mask\"))").violations.size() == 1);
    CHECK(checked(reaching, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (layer \"F.Cu\"))").violations.size() == 1);
    CHECK(checked(reaching,
                  "(rule \"pad\" (constraint bridged_mask) (severity ignore) (layer \"F.Mask\") (condition \"A.Type == 'Pad'\"))\n"
                  "(rule \"track\" (constraint bridged_mask) (severity ignore) (layer \"F.Cu\") (condition \"A.Type == 'Track'\"))")
              .violations.empty());
    // A simple aperture ignored is enough for what it collects.
    const qicad::Board drawn = parsed(twoPads() + filledRect(9, 9, 11, 11, thirdUuid));
    CHECK(checked(drawn, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (condition \"A.Type == 'Graphic'\"))").violations.empty());
    CHECK(checked(drawn, "(rule \"bridged\" (constraint bridged_mask) (severity ignore) (condition \"A.NetName == 'VCC'\"))").violations.size() == 1);
}

// --- openings reaching copper -----------------------------------------------------------------

TEST_CASE("mask: copper of another net reached by a pad's opening") {
    // The land's edge is at y 10.5 and its opening's at 10.6; the track runs from 10.55 to 10.65.
    const std::string body = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(8, 10.6, 12, 10.6, "VCC", secondUuid);
    const drc::Violation bridge = only(checked(parsed(body, "(pad_to_mask_clearance 0.1)")));
    REQUIRE(bridge.items.size() == 2);
    CHECK((bridge.items[0].reference == ItemReference{1, 1}));
    CHECK((bridge.items[1].reference == ItemReference{2, std::nullopt}));
    CHECK(!bridge.measurement.has_value());
    // Midway between the land's edge and the track's, where the land's starts.
    CHECK(near(bridge.locations[0].point.x(), 9.5));
    CHECK(near(bridge.locations[0].point.y(), 10.525));
    // What of the track shows.
    REQUIRE(bridge.locations[0].region.has_value());
    CHECK(near(bridge.locations[0].region->boundingBox().start.y(), 10.55));
    // Past the opening, nothing is reached; nor by one only touching it.
    CHECK(checked(parsed(footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(8, 10.7, 12, 10.7, "VCC", secondUuid),
                         "(pad_to_mask_clearance 0.1)"))
              .violations.empty());
    CHECK(checked(parsed(footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(8, 10.65, 12, 10.65, "VCC", secondUuid),
                         "(pad_to_mask_clearance 0.1)"))
              .violations.empty());
    // Copper of its own net is no bridge.
    CHECK(checked(parsed(footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(8, 10.6, 12, 10.6, "GND", secondUuid),
                         "(pad_to_mask_clearance 0.1)"))
              .violations.empty());
}

TEST_CASE("mask: the board's mask-to-copper clearance reaches further") {
    const std::string body = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(8, 10.7, 12, 10.7, "VCC", secondUuid);
    // The track's edge is 0.05 from the opening.
    const drc::Violation bridge = only(checked(parsed(body, "(pad_to_mask_clearance 0.1) (solder_mask_to_copper_clearance 0.06)")));
    CHECK(near(bridge.locations[0].point.y(), 10.575));
    CHECK(!bridge.locations[0].region.has_value());
    // Exactly that far is not reached.
    CHECK(checked(parsed(body, "(pad_to_mask_clearance 0.1) (solder_mask_to_copper_clearance 0.05)")).violations.empty());
    // A legacy project's is no fallback.
    const qicad::Project wide = project(R"({"board": {"design_settings": {"rules": {"solder_mask_to_copper_clearance": 0.06}}}})");
    CHECK(checked(parsed(body, "(pad_to_mask_clearance 0.1)"), nullptr, &wide).violations.empty());
}

TEST_CASE("mask: a pour of another net reached by a pad's opening") {
    // Its fill keeps 0.05 from the land, inside the opening's 0.1, its hole bridged into its outline as
    // a file holds one.
    const std::string corners = "(pts (xy 5 5) (xy 15 5) (xy 15 15) (xy 5 15))";
    const std::string clear =
        "(zone (net \"VCC\") (layer \"F.Cu\") (uuid \"" + secondUuid + "\") (polygon " + corners +
        ") (fill yes) (filled_polygon (layer \"F.Cu\") (pts (xy 5 5) (xy 15 5) (xy 15 15) (xy 5 15) (xy 5 5) (xy 9.45 9.45) (xy 9.45 10.55) (xy "
        "10.55 10.55) (xy 10.55 9.45) (xy 9.45 9.45))))\n";
    const drc::Violation bridge = only(checked(parsed(footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + clear, "(pad_to_mask_clearance 0.1)")));
    REQUIRE(bridge.items.size() == 2);
    CHECK((bridge.items[1].reference == ItemReference{2, std::nullopt}));
    CHECK(bridge.items[1].net == "VCC");
    CHECK(checked(parsed(footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + clear, "(pad_to_mask_clearance 0.04)")).violations.empty());
}

TEST_CASE("mask: outer copper naming the mask opens it") {
    // A GND track 0.1 above the land, whose own margin of 0.12 takes its opening into the land.
    const auto body = [](const std::string& layers) {
        return footprint(10, 10, fifthUuid, pad("1", 0, 0, "VCC", firstUuid)) + "(segment (start 8 10.65) (end 12 10.65) (width 0.1) " + layers +
               " (solder_mask_margin 0.12) (net \"GND\") (uuid \"" + secondUuid + "\"))\n";
    };
    const drc::Violation bridge = only(checked(parsed(body("(layers \"F.Cu\" \"F.Mask\")"))));
    CHECK((bridge.items[0].reference == ItemReference{1, 1}));
    CHECK((bridge.items[1].reference == ItemReference{2, std::nullopt}));
    // On its copper layer alone, it opens nothing.
    CHECK(checked(parsed(body("(layer \"F.Cu\")"))).violations.empty());
    // A rule selected decides its margin, as a pad's.
    CHECK(checked(parsed(body("(layers \"F.Cu\" \"F.Mask\")")), "(rule \"shut\" (constraint solder_mask_expansion (opt 0mm)))").violations.empty());
    // As is one no rule selects, where any rule gives the constraint.
    CHECK(checked(parsed(body("(layers \"F.Cu\" \"F.Mask\")")), "(rule \"elsewhere\" (constraint solder_mask_expansion (opt 0.5mm)) (condition \"A.NetName == 'SIG'\"))")
              .violations.empty());
}

// --- simple apertures ---------------------------------------------------------------------------

TEST_CASE("mask: a simple aperture over copper of two nets") {
    // Lands 0.2 apart, with no margin; the rectangle opens both.
    const drc::Violation bridge = only(checked(parsed(twoPads() + filledRect(9, 9, 11, 11, thirdUuid))));
    // The aperture first, then the copper.
    REQUIRE(bridge.items.size() == 3);
    CHECK((bridge.items[0].reference == ItemReference{2, std::nullopt}));
    CHECK((bridge.items[1].reference == ItemReference{1, 1}));
    CHECK((bridge.items[2].reference == ItemReference{1, 2}));
    CHECK(bridge.marker->items == uuids({thirdUuid, firstUuid, secondUuid}));
    CHECK(!bridge.marker->layer.has_value());
    CHECK(near(bridge.locations[0].point.x(), 10.0));
    CHECK(near(bridge.locations[0].point.y(), 9.5));
    // Over one net's copper alone, it joins nothing; nor copper with no net.
    CHECK(checked(parsed(twoPads("GND") + filledRect(9, 9, 11, 11, thirdUuid))).violations.empty());
    CHECK(checked(parsed(twoPads("") + filledRect(9, 9, 11, 11, thirdUuid))).violations.empty());
    CHECK(checked(parsed(twoPads() + filledRect(9, 9, 9.95, 11, thirdUuid))).violations.empty());
    // Each two items it collects of two nets, the aperture and the two: three pads of three nets, and a
    // fourth of one of them, whose two VCC pads join nothing between them.
    const std::string three = footprint(10, 10, fifthUuid,
                                        pad("1", -1.2, 0, "GND", firstUuid) + pad("2", 0, 0, "VCC", secondUuid) + pad("3", 1.2, 0, "SIG", fourthUuid) +
                                            pad("4", 2.4, 0, "VCC", "00000000-0000-0000-0000-000000000010"));
    const drc::Report each = checked(parsed(three + filledRect(8, 9, 13, 11, thirdUuid)));
    CHECK(each.violations.size() == 5);
    for (const std::vector<ItemReference>& pair : std::vector<std::vector<ItemReference>>{{{1, 1}, {1, 2}}, {{1, 1}, {1, 3}}, {{1, 1}, {1, 4}}, {{1, 2}, {1, 3}}, {{1, 3}, {1, 4}}}) {
        CHECK(withItems(each, {{2, std::nullopt}, pair[0], pair[1]}) != nullptr);
    }
    // Its marker is between those two, however far apart: the first and fourth pads, 2.6 between their centres.
    const drc::Violation* across = withItems(each, {{2, std::nullopt}, {1, 1}, {1, 4}});
    REQUIRE(across != nullptr);
    CHECK(near(across->locations[0].point.x(), 10.6));
    const drc::Violation* last = withItems(each, {{2, std::nullopt}, {1, 3}, {1, 4}});
    REQUIRE(last != nullptr);
    CHECK(near(last->locations[0].point.x(), 11.8));
    // It reaches a pad through the pad's own opening: here it shows the first pad, and meets the second's
    // opening, 0.04 from the first's.
    const drc::Violation reached = only(checked(parsed(twoPads() + filledRect(9.5, 9, 10.03, 11, thirdUuid), "(pad_to_mask_clearance 0.08)")));
    CHECK(reached.items.size() == 3);
}

TEST_CASE("mask: a simple aperture keeps one track of what it collects") {
    // A GND pad and two VCC tracks under one rectangle: the first track by UUID stays.
    const std::string body = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid)) + track(9.2, 10.8, 10.8, 10.8, "VCC", fourthUuid) +
                             track(9.2, 10.65, 10.8, 10.65, "VCC", secondUuid) + filledRect(9, 9, 11, 11, thirdUuid);
    const drc::Violation bridge = only(checked(parsed(body)));
    CHECK(bridge.marker->items == uuids({thirdUuid, firstUuid, secondUuid}));
    // Pads and vias are not throttled.
    const std::string pads = footprint(10, 10, fifthUuid,
                                       pad("1", -1.2, 0, "GND", firstUuid) + pad("2", 0, 0, "VCC", secondUuid) + pad("3", 1.2, 0, "VCC", fourthUuid));
    CHECK(checked(parsed(pads + filledRect(8, 9, 12, 11, thirdUuid))).violations.size() == 2);
}

TEST_CASE("mask: a run reports no more than 199 bridges") {
    std::string body;
    char uuid[40];
    for (int i = 0; i < 205; ++i) {
        const auto id = [&](int k) {
            std::snprintf(uuid, sizeof uuid, "00000000-0000-0000-0001-%012x", i * 3 + k);
            return std::string(uuid);
        };
        const std::string a = id(0), b = id(1), f = id(2);
        const std::string at = "(at " + number(10 + 3 * (i % 20)) + " " + number(10 + 3 * (i / 20)) + ")";
        if (i < 100) {
            body += footprint(10 + 3 * (i % 20), 10 + 3 * (i / 20), f, pad("1", -0.6, 0, "GND", a) + pad("2", 0.6, 0, "VCC", b));
        } else {
            // The rest on the back, which comes first.
            body += "(footprint \"L:F\" (layer \"B.Cu\") " + at + " (uuid \"" + f + "\")\n" +
                    "  (pad \"1\" smd rect (at -0.6 0) (size 1 1) (layers \"B.Cu\" \"B.Mask\") (net \"GND\") (uuid \"" + a + "\"))\n" +
                    "  (pad \"2\" smd rect (at 0.6 0) (size 1 1) (layers \"B.Cu\" \"B.Mask\") (net \"VCC\") (uuid \"" + b + "\")))\n";
        }
    }
    const drc::Report report = checked(parsed(body, "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)"));
    CHECK(report.violations.size() == 199);
    // All 105 of the back's are kept, then the front's first by their items' UUIDs: the last six of its 100
    // go, and nothing is said.
    std::size_t backs = 0;
    for (const drc::Violation& violation : report.violations) {
        if (violation.locations[0].layer == std::optional<std::string>("B.Mask")) {
            ++backs;
        } else {
            CHECK(violation.items[0].uuid < qicad::Uuid("00000000-0000-0000-0001-00000000011a"));
        }
    }
    CHECK(backs == 105);
    CHECK(std::ranges::none_of(report.warnings, [](const qicad::Error& w) { return w.message.find("solder mask bridge") != std::string::npos; }));
}

TEST_CASE("mask: a simple aperture is not compared with other openings") {
    // Openings 0.1 apart under a least web of 0.05; the rectangle meets the first pad's opening, 0.03 short of
    // its land, and a second rectangle meets the first.
    const std::string setup = "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.05)";
    const std::string rect = filledRect(7, 9, 8.87, 11, thirdUuid);
    CHECK(checked(parsed(twoPads() + rect, setup)).violations.empty());
    CHECK(checked(parsed(twoPads() + rect + filledRect(6, 9, 7.01, 11, fourthUuid), setup)).violations.empty());
    // Taking in the second pad's opening too, it joins the two.
    CHECK(only(checked(parsed(twoPads() + filledRect(7, 9, 10.2, 9.47, thirdUuid), setup))).items.size() == 3);
}

TEST_CASE("mask: a zone's stored fill on the mask is a simple aperture") {
    const auto zone = [](const std::string& fill) {
        return "(zone (layer \"F.Mask\") (uuid \"" + std::string(thirdUuid) + "\") (polygon (pts (xy 9 9) (xy 11 9) (xy 11 11) (xy 9 11))) " + fill + ")\n";
    };
    const std::string filled = "(fill yes) (filled_polygon (layer \"F.Mask\") (pts (xy 9 9) (xy 11 9) (xy 11 11) (xy 9 11)))";
    const drc::Violation bridge = only(checked(parsed(twoPads() + zone(filled))));
    REQUIRE(bridge.items.size() == 3);
    CHECK((bridge.items[0].reference == ItemReference{2, std::nullopt}));
    // With nothing stored, it opens nothing.
    CHECK(checked(parsed(twoPads() + zone(""))).violations.empty());
}

// --- margins ----------------------------------------------------------------------------------

TEST_CASE("mask: a via not tented opens the mask by the board's margin") {
    const auto via = [](const std::string& tenting) {
        return "(via (at 10.9 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + tenting + " (net \"VCC\") (uuid \"" + secondUuid + "\"))\n";
    };
    const std::string pads = footprint(10, 10, fifthUuid, pad("1", 0, 0, "GND", firstUuid));
    // Land to land 0.1; both openings grow by 0.05, so touch.
    const std::string setup = "(pad_to_mask_clearance 0.05) (solder_mask_min_width 0.01)";
    const drc::Violation bridge = only(checked(parsed(pads + via(""), setup)));
    CHECK((bridge.items[1].reference == ItemReference{2, std::nullopt}));
    CHECK(checked(parsed(pads + via("(tenting (front yes) (back no))"), setup)).violations.empty());
    CHECK(checked(parsed(pads + via(""), setup + " (tenting (front yes) (back yes))")).violations.empty());
    // A rule grows the pad's opening but not the via's: 0.01 short of the via's land.
    const std::string rule = "(rule \"open\" (constraint solder_mask_expansion (opt 0.09mm)))";
    CHECK(checked(parsed(pads + via(""), "(solder_mask_min_width 0.005)"), rule).violations.empty());
    CHECK(checked(parsed(pads + via(""), "(pad_to_mask_clearance 0.09) (solder_mask_min_width 0.005)")).violations.size() == 1);
}

TEST_CASE("mask: a rule's expansion decides a pad's margin") {
    // Openings meeting are compared under any least web.
    const std::string setup = "(pad_to_mask_clearance 0) (solder_mask_min_width 0.01)";
    const std::string grown = "(rule \"grown\" (constraint solder_mask_expansion (opt 0.15mm)))";
    // Over the pad's own margin.
    CHECK(checked(parsed(twoPads("VCC", "(solder_mask_margin 0)"), setup), grown).violations.size() == 1);
    // A rule selected without an `opt` gives no margin, whatever the pad's own.
    const std::string bare = "(rule \"bare\" (constraint solder_mask_expansion (min 0.1mm)))";
    CHECK(checked(parsed(twoPads("VCC", "(solder_mask_margin 0.15)"), setup), bare).violations.empty());
    CHECK(checked(parsed(twoPads("VCC", "(solder_mask_margin 0.15)"), setup)).violations.size() == 1);
    // Any expansion rule decides every margin: a pad no rule selects is grown by nothing, whatever its own,
    // its footprint's or the board's.
    const std::string elsewhere = "(rule \"elsewhere\" (constraint solder_mask_expansion (opt 0.15mm)) (condition \"A.NetName == 'SIG'\"))";
    CHECK(checked(parsed(twoPads("VCC", "(solder_mask_margin 0.15)"), setup), elsewhere).violations.empty());
    CHECK(checked(parsed(twoPads("VCC", "", "(solder_mask_margin 0.15)"), setup), elsewhere).violations.empty());
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.01)"), elsewhere).violations.empty());
    // Then the footprint's, then the board's; a legacy project's is no fallback.
    CHECK(checked(parsed(twoPads("VCC", "", "(solder_mask_margin 0.15)"), setup)).violations.size() == 1);
    CHECK(checked(parsed(twoPads(), "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.01)")).violations.size() == 1);
    const qicad::Project legacy = project(R"({"board": {"design_settings": {"rules": {"solder_mask_clearance": 0.15}}}})");
    CHECK(checked(parsed(twoPads(), "(solder_mask_min_width 0.01)"), nullptr, &legacy).violations.empty());
    // A pad on the mask alone is the shape it stores, grown by nothing: a simple aperture.
    const std::string maskOnly = "(pad \"\" smd rect (at 0 0) (size 1.5 1) (solder_mask_margin 0.3) (layers \"F.Mask\") (uuid \"" + fourthUuid + "\"))";
    CHECK(
        checked(parsed(footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid) + pad("2", 0.6, 0, "VCC", secondUuid) + maskOnly))).violations.size() ==
        1);
    const std::string narrow = "(pad \"\" smd rect (at -0.6 0) (size 0.5 0.5) (solder_mask_margin 0.6) (layers \"F.Mask\") (uuid \"" + fourthUuid + "\"))";
    CHECK(checked(parsed(footprint(10, 10, fifthUuid, pad("1", -0.6, 0, "GND", firstUuid) + pad("2", 0.6, 0, "VCC", secondUuid) + narrow))).violations.empty());
}

// --- reporting -------------------------------------------------------------------------------

TEST_CASE("mask: bridges are grouped by their nets") {
    const qicad::Board board = parsed(twoPads(), "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)");
    const drc::Report report = checked(board);
    const std::vector<drc::ViolationGroup> groups = drc::groupViolations(report);
    REQUIRE(groups.size() == 1);
    CHECK((groups[0].nets == std::vector<std::string>{"GND", "VCC"}));
    CHECK(drc::describe(groups[0]) == "Solder mask bridge in GND and VCC");
    const std::string described = drc::describe(*report.violations.begin(), board);
    // It measures nothing, so says nothing of a requirement.
    CHECK(described.find("required") == std::string::npos);
    const qicad::Json json = drc::encode(report, board);
    CHECK(json["violations"][0]["check"] == "solder_mask_bridge");
    CHECK(!json["violations"][0].contains("mask"));
    CHECK(!json["violations"][0]["marker"].contains("layer"));
}

TEST_CASE("mask: its severity is solder_mask_bridge's, or solder_mask_sliver's, and exclusions match") {
    CHECK(drc::check("solder_mask_sliver") == std::optional(Check::SolderMaskBridge));
    CHECK(drc::defaultSeverity(Check::SolderMaskBridge) == qicad::Severity::Error);
    const qicad::Board board = parsed(twoPads(), "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)");
    const qicad::Project warned = project(R"({"board": {"design_settings": {"rule_severities": {"solder_mask_sliver": "warning"}}}})");
    qicad::Environment environment;
    environment.project = &warned;
    const drc::RuleSet set = board.designRules(environment, nullptr);
    CHECK(set.checks.at(Check::SolderMaskBridge) == qicad::Severity::Warning);
    const drc::Violation found = only(checked(board));
    drc::RuleSet excluding = board.designRules(qicad::Environment{}, nullptr);
    excluding.checks = {{Check::SolderMaskBridge, qicad::Severity::Error}};
    excluding.exclusions.push_back(*drc::exclusion(found, "known"));
    CHECK(!excluding.exclusions[0].marker.layer.has_value());
    CHECK(drc::decodeExclusion(drc::encode(excluding.exclusions[0])) == std::optional(excluding.exclusions[0]));
    auto report = board.checkDesignRulesAndWait(std::move(excluding), qicad::Environment{});
    REQUIRE_OK(report);
    REQUIRE(report->violations.size() == 1);
    REQUIRE(report->violations.begin()->exclusion.has_value());
    CHECK(report->violations.begin()->exclusion->comment == std::optional<std::string>("known"));
}

TEST_CASE("mask: what is on the back's mask is checked there") {
    const std::string back = "(footprint \"L:F\" (layer \"B.Cu\") (at 10 10) (uuid \"" + fifthUuid +
                             "\")\n"
                             "  (pad \"1\" smd rect (at -0.6 0) (size 1 1) (layers \"B.Cu\" \"B.Mask\") (net \"GND\") (uuid \"" +
                             firstUuid +
                             "\"))\n"
                             "  (pad \"2\" smd rect (at 0.6 0) (size 1 1) (layers \"B.Cu\" \"B.Mask\") (net \"VCC\") (uuid \"" +
                             secondUuid + "\")))\n";
    const drc::Violation bridge = only(checked(parsed(back, "(pad_to_mask_clearance 0.15) (solder_mask_min_width 0.05)")));
    CHECK(bridge.locations[0].layer == std::optional<std::string>("B.Mask"));
    CHECK(!bridge.marker->layer.has_value());
}
