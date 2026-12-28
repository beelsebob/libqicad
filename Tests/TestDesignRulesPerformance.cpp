/// @file
/// How long checking a board's copper takes, and how that grows with the number of
/// items on the board.  Each case checks its results, a time limit at its largest
/// size and how fast the time grows, and prints what it measured.  The limits are for
/// an optimised library on a desktop machine; an unoptimised one gets `slowdown`
/// times as long.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <future>
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(QICAD_OPTIMISED_LIBRARY)
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    const std::string edgeStroke = "(stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\")";

    /// An outline around a board of that many rows of cells, its planes and all.
    std::string rectangleAround(int rows) {
        return "(gr_rect (start -3 -3) (end 1003 " + std::to_string(rows * 10 + 3) + ") " + edgeStroke + ")\n";
    }

    /// A board of `count` cells in rows of 100, 10 mm square, each holding two tracks
    /// on the front and two on the back of nets of their own, a via and a two-pad
    /// footprint, with one plane on each side under it all: nothing near enough to
    /// break a rule, though the planes hold a hole for every via and pad.
    std::string gridBoard(int count, const std::string& outline = "") {
        std::string nets = "(net 0 \"\") (net 1 \"GND\")";
        for (int n = 0; n < 50; ++n) {
            nets += " (net " + std::to_string(n + 2) + " \"N" + std::to_string(n) + "\")";
        }
        const int rows = (count + 99) / 100;
        const auto corner = [](double x, double y) {
            return "(xy " + std::to_string(x) + " " + std::to_string(y) + ")";
        };
        std::string body;
        for (const char* layer : {"F.Cu", "B.Cu"}) {
            body += "(zone (net \"GND\") (layer \"" + std::string(layer) + "\") (polygon (pts " + corner(-1, -1) + " " + corner(1001, -1) + " " +
                    corner(1001, rows * 10 + 1) + " " + corner(-1, rows * 10 + 1) + ")))\n";
        }
        for (int i = 0; i < count; ++i) {
            const int x = (i % 100) * 10;
            const int y = (i / 100) * 10;
            const auto at = [&](double dx, double dy) {
                return std::to_string(x + dx) + " " + std::to_string(y + dy);
            };
            const auto net = [&](int k) {
                return "(net \"N" + std::to_string((i * 3 + k) % 50) + "\")";
            };
            for (int k = 0; k < 2; ++k) {
                const std::string row = std::to_string(1.0 + k);
                body += "(segment (start " + at(1, 1.0 + k) + ") (end " + at(9, 1.0 + k) + ") (width 0.2) (layer \"F.Cu\") " + net(k) + ")\n";
                body += "(segment (start " + at(1, 3.0 + k) + ") (end " + at(9, 3.0 + k) + ") (width 0.2) (layer \"B.Cu\") " + net(k + 2) + ")\n";
            }
            body += "(via (at " + at(5, 6) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + net(4) + ")\n";
            body += "(footprint \"L:F\" (layer \"F.Cu\") (at " + at(5, 8) +
                    ")\n"
                    "  (property \"Reference\" \"U" +
                    std::to_string(i) +
                    "\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                    "  (pad \"1\" smd rect (at -1 0) (size 1 1) (layers \"F.Cu\") " +
                    net(5) +
                    ")\n"
                    "  (pad \"2\" smd rect (at 1 0) (size 1 1) (layers \"F.Cu\") " +
                    net(6) + "))\n";
        }
        return "(kicad_pcb (version 20260206)\n"
               "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n  " +
               nets + "\n" + (outline.empty() ? rectangleAround(rows) : outline) + body + ")";
    }

    double secondsSince(std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }

    /// Whether `report` says only what is true of any grid board: that its vias, tracks and pads
    /// connect to nothing, nor do its planes reach anything of their net, and its footprints have
    /// no courtyards.
    bool onlyUnconnected(const qicad::drc::Report& report) {
        return std::ranges::all_of(report.violations, [](const qicad::drc::Violation& violation) {
            using qicad::drc::Check;
            return violation.check == Check::ViaDangling || violation.check == Check::TrackDangling || violation.check == Check::UnconnectedItems ||
                   (violation.check == Check::IsolatedCopper && violation.items[0].net == "GND") || violation.check == Check::MissingCourtyard;
        });
    }

}  // namespace

TEST_CASE("performance: copper design rules grow in step with the board") {
    const auto parsedProject = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    int largestCount = 0;
    for (const int count : {400, 1600}) {
        auto parsed = qicad::Board::parse(gridBoard(count));
        REQUIRE_OK(parsed);
        qicad::Board& board = *parsed;

        // The fills first, as they are no part of what is being timed.
        const auto fillStart = std::chrono::steady_clock::now();
        board.setStandardInputs(environment, nullptr);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));
        const double fillSeconds = secondsSince(fillStart);

        const auto start = std::chrono::steady_clock::now();
        std::promise<qicad::Result<qicad::drc::Report>> promise;
        auto arrived = promise.get_future();
        std::size_t pairs = 0;
        board.checkDesignRules(
            environment, nullptr, [&](qicad::Result<qicad::drc::Report> report) { promise.set_value(std::move(report)); },
            [&](const qicad::drc::Progress& progress) { pairs = progress.total; });
        auto report = arrived.get();
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        CHECK(onlyUnconnected(*report));
        std::cout << "    " << std::setw(6) << count << " cells, " << board.items().size() << " items, " << pairs << " pairs: " << std::fixed
                  << std::setprecision(3) << elapsed << " s to check (" << fillSeconds << " s to fill)\n";
        smaller = largest;
        largest = elapsed;
        largestCount = count;
    }
    CHECK(largest < 20.0 * slowdown);
    // Four times the board, with a tree of the planes' edges: nowhere near sixteen
    // times as long, as looking through them for each item would be.
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
    CHECK(largestCount == 1600);
}

TEST_CASE("performance: holes under every rule grow in step with the board") {
    const auto parsedProject = qicad::Project::parse(
        R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2, "via_diameter": 0.6, "via_drill": 0.3}]}})");
    REQUIRE_OK(parsedProject);
    const auto rules = qicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"apart\" (constraint hole_to_hole (min 0.25mm)))\n"
        "(rule \"away\" (constraint physical_hole_clearance (min 0.1mm)))\n"
        "(rule \"sized\" (constraint hole_size (min 0.2mm)))\n"
        "(rule \"ringed\" (constraint annular_width (min 0.1mm)))\n"
        "(rule \"stacked\" (constraint microvia_stack_depth (max 2)))\n");
    REQUIRE_OK(rules);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        auto parsed = qicad::Board::parse(gridBoard(count));
        REQUIRE_OK(parsed);
        qicad::Board& board = *parsed;
        board.setStandardInputs(environment, &*rules);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));

        const auto start = std::chrono::steady_clock::now();
        auto report = board.checkDesignRulesAndWait(environment, &*rules);
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        CHECK(onlyUnconnected(*report));
        std::cout << "    " << std::setw(6) << count << " cells, " << board.items().size() << " items: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
        smaller = largest;
        largest = elapsed;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: the board's edge and physical clearance grow in step with the board") {
    const auto parsedProject = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    const auto rules = qicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"away\" (constraint physical_clearance (min 0.05mm)))\n");
    REQUIRE_OK(rules);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        const int height = (count + 99) / 100 * 10;
        // A rectangle has edges to look along, and a circle nothing to rule anything out by
        // its box: every item on the board is looked at against it.
        const std::string rectangle = rectangleAround(height / 10);
        const std::string circle = "(gr_circle (center 500 " + std::to_string(height / 2) + ") (end 1200 " + std::to_string(height / 2) + ") " + edgeStroke + ")\n";
        double slowest = 0;
        for (const std::string& outline : {rectangle, circle}) {
            auto parsed = qicad::Board::parse(gridBoard(count, outline));
            REQUIRE_OK(parsed);
            qicad::Board& board = *parsed;
            board.setStandardInputs(environment, &*rules);
            board.startJob<qicad::board::JobKind::ZoneFill>();
            board.waitForJobs();
            REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));

            const auto start = std::chrono::steady_clock::now();
            auto report = board.checkDesignRulesAndWait(environment, &*rules);
            const double elapsed = secondsSince(start);
            REQUIRE_OK(report);
            CHECK(onlyUnconnected(*report));
            std::cout << "    " << std::setw(6) << count << " cells, " << board.items().size() << " items, " << (outline == rectangle ? "rectangle" : "circle") << ": "
                      << std::fixed << std::setprecision(3) << elapsed << " s\n";
            slowest = std::max(slowest, elapsed);
        }
        smaller = largest;
        largest = slowest;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: single items under every rule grow in step with the board") {
    const auto parsedProject = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    const auto rules = qicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"wide\" (constraint track_width (min 0.1mm)))\n"
        "(rule \"long\" (constraint track_segment_length (min 0.1mm)))\n"
        "(rule \"turned\" (constraint track_angle (min 90)))\n"
        "(rule \"legible\" (constraint text_height (min 0.1mm)) (constraint text_thickness (min 0.01mm)))\n"
        "(rule \"forbidden\" (constraint disallow micro_via text) (condition \"A.NetName == 'none'\"))\n"
        "(rule \"asserted\" (constraint assertion \"A.Type != 'none'\"))\n"
        "(rule \"necks\" (constraint connection_width (min 0.15mm)))\n");
    REQUIRE_OK(rules);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        const int rows = (count + 99) / 100;
        // Besides the grid, for each cell a pad and a via on the planes' net, to look at against
        // them, and a keepout on the back over all of it, which every track there is in.
        std::string extra = rectangleAround(rows);
        extra += "(zone (layer \"B.Cu\") (keepout (tracks not_allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed)) (polygon (pts (xy -1 -1) (xy 1001 -1) (xy 1001 " + std::to_string(rows * 10 + 1) + ") (xy -1 " + std::to_string(rows * 10 + 1) + "))))\n";
        for (int i = 0; i < count; ++i) {
            const int x = (i % 100) * 10;
            const int y = (i / 100) * 10;
            extra += "(via (at " + std::to_string(x + 8) + " " + std::to_string(y + 6) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
            extra += "(footprint \"L:G\" (layer \"F.Cu\") (at " + std::to_string(x + 2) + " " + std::to_string(y + 6) + ") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"GND\")))\n";
        }
        auto parsed = qicad::Board::parse(gridBoard(count, extra));
        REQUIRE_OK(parsed);
        qicad::Board& board = *parsed;
        board.setStandardInputs(environment, &*rules);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));

        const auto start = std::chrono::steady_clock::now();
        auto report = board.checkDesignRulesAndWait(environment, &*rules);
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        // The back's tracks, in the keepout, and the grid's own vias.
        const auto counted = [&](qicad::drc::Check check) { return std::ranges::count(report->violations, check, &qicad::drc::Violation::check); };
        CHECK(counted(qicad::drc::Check::ItemsNotAllowed) == 2 * count);
        CHECK(counted(qicad::drc::Check::ViaDangling) == count);
        // The planes' fills give each pad on them its spokes and leave no island, and the rest is
        // the grid's own nets, their items connecting nothing.
        CHECK(counted(qicad::drc::Check::StarvedThermal) == 0);
        CHECK(counted(qicad::drc::Check::IsolatedCopper) == 0);
        CHECK(std::ranges::all_of(report->violations, [](const qicad::drc::Violation& violation) {
            using qicad::drc::Check;
            return violation.check == Check::ItemsNotAllowed || violation.check == Check::ViaDangling || violation.check == Check::MissingCourtyard ||
                   ((violation.check == Check::TrackDangling || violation.check == Check::UnconnectedItems) && violation.items[0].net.starts_with('N'));
        }));
        std::cout << "    " << std::setw(6) << count << " cells, " << board.items().size() << " items: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
        smaller = largest;
        largest = elapsed;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: courtyards and silkscreen grow in step with the board") {
    const auto parsedProject = qicad::Project::parse(R"({"board": {"design_settings": {"rules": {"min_silk_clearance": 0.15}}}})");
    REQUIRE_OK(parsedProject);
    const auto rules = qicad::CustomRules::parse("(version 1)\n(rule \"apart\" (constraint courtyard_clearance (min 2mm)))\n");
    REQUIRE_OK(rules);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        // A footprint in each cell 10 mm square: a courtyard 2 mm from its neighbours either side,
        // which the rule asks for exactly, and on the silkscreen an outline round its reference and
        // its two pads, open in the mask.  All are near enough to compare, and none breaks a rule.
        const int rows = (count + 99) / 100;
        std::string body = rectangleAround(rows);
        for (int i = 0; i < count; ++i) {
            const int x = (i % 100) * 10 + 5;
            const int y = (i / 100) * 10 + 5;
            body += "(footprint \"L:F\" (layer \"F.Cu\") (at " + std::to_string(x) + " " + std::to_string(y) + ")\n"
                    "  (property \"Reference\" \"U" + std::to_string(i) + "\" (at 0 -0.8) (layer \"F.SilkS\") (effects (font (size 1 1) (thickness 0.15))))\n"
                    "  (fp_rect (start -3 -2) (end 3 2) (stroke (width 0.12) (type solid)) (fill no) (layer \"F.SilkS\"))\n"
                    "  (fp_rect (start -4 -2.5) (end 4 2.5) (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\"))\n"
                    "  (pad \"1\" smd rect (at -2 0.9) (size 0.8 0.8) (layers \"F.Cu\" \"F.Mask\"))\n"
                    "  (pad \"2\" smd rect (at 2 0.9) (size 0.8 0.8) (layers \"F.Cu\" \"F.Mask\")))\n";
        }
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n"
                                          "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user) (31 \"F.CrtYd\" user))\n"
                                          "  (net 0 \"\")\n" + body + ")");
        REQUIRE_OK(parsed);
        const qicad::Board& board = *parsed;
        qicad::drc::RuleSet set = board.designRules(environment, &*rules);
        set.checks.clear();
        for (const auto check : qicad::drc::allChecks()) {
            if (qicad::drc::constraintTypes(check).size() == 1 && qicad::drc::constraintTypes(check)[0] == qicad::customRules::ConstraintType::SilkscreenClearance) {
                set.checks.emplace(check, qicad::Severity::Error);
            }
        }
        for (const auto check : {qicad::drc::Check::CourtyardsOverlap, qicad::drc::Check::MalformedCourtyard, qicad::drc::Check::MissingCourtyard,
                                 qicad::drc::Check::PthInsideCourtyard, qicad::drc::Check::NpthInsideCourtyard}) {
            set.checks.emplace(check, qicad::Severity::Error);
        }
        REQUIRE(set.checks.size() == 8);

        std::size_t compared = 0;
        const auto start = std::chrono::steady_clock::now();
        auto report = board.checkDesignRulesAndWait(std::move(set), environment, [&](const qicad::drc::Progress& progress) { compared = progress.total; });
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        CHECK(report->violations.empty());
        // Each footprint, its outline against its reference and pads, and its courtyard against
        // its neighbour's along the row, at least, so that it is not timing finding nothing.
        CHECK(compared >= static_cast<std::size_t>(count) * 4);
        std::cout << "    " << std::setw(6) << count << " footprints, " << compared << " to check: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
        smaller = largest;
        largest = elapsed;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: the solder mask grows in step with the board") {
    const auto parsedProject = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        // In each cell 10 mm square, a footprint of four pads of nets of their own, open in the mask with
        // a web of 0.1 mm between them, exactly the board's minimum, so that each is measured; a via not
        // tented; and two tracks, all on a plane whose fill keeps further off than the openings reach.
        // Nothing is bridged.
        const int rows = (count + 99) / 100;
        std::string nets = "(net 0 \"\") (net 1 \"GND\")";
        for (int n = 0; n < 50; ++n) {
            nets += " (net " + std::to_string(n + 2) + " \"N" + std::to_string(n) + "\")";
        }
        std::string body = rectangleAround(rows);
        body += "(zone (net \"GND\") (layer \"F.Cu\") (polygon (pts (xy -1 -1) (xy 1001 -1) (xy 1001 " + std::to_string(rows * 10 + 1) + ") (xy -1 " +
                std::to_string(rows * 10 + 1) + "))))\n";
        for (int i = 0; i < count; ++i) {
            const int x = (i % 100) * 10;
            const int y = (i / 100) * 10;
            const auto at = [&](double dx, double dy) {
                return std::to_string(x + dx) + " " + std::to_string(y + dy);
            };
            const auto net = [&](int k) {
                return "(net \"N" + std::to_string((i * 7 + k) % 50) + "\")";
            };
            for (int k = 0; k < 2; ++k) {
                body += "(segment (start " + at(1, 1.0 + k) + ") (end " + at(9, 1.0 + k) + ") (width 0.2) (layer \"F.Cu\") " + net(k) + ")\n";
            }
            body += "(via (at " + at(5, 5) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + net(2) + ")\n";
            body += "(footprint \"L:F\" (layer \"F.Cu\") (at " + at(5, 8) + ")\n";
            for (int p = 0; p < 4; ++p) {
                body += "  (pad \"" + std::to_string(p + 1) + "\" smd rect (at " + std::to_string(-1.8 + 1.2 * p) + " 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\") " + net(3 + p) + ")\n";
            }
            body += ")\n";
        }
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n"
                                          "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
                                          "  (setup (pad_to_mask_clearance 0.05) (solder_mask_min_width 0.1))\n  " +
                                          nets + "\n" + body + ")");
        REQUIRE_OK(parsed);
        qicad::Board& board = *parsed;
        board.setStandardInputs(environment, nullptr);
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));

        qicad::drc::RuleSet set = board.designRules(environment, nullptr);
        set.checks = {{qicad::drc::Check::SolderMaskBridge, qicad::Severity::Error}};
        std::size_t compared = 0;
        const auto start = std::chrono::steady_clock::now();
        auto report = board.checkDesignRulesAndWait(std::move(set), environment, [&](const qicad::drc::Progress& progress) { compared = progress.total; });
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        CHECK(report->violations.empty());
        // Each footprint's pads and its via on both sides, and its pads' neighbours, at least.
        CHECK(compared >= static_cast<std::size_t>(count) * 9);
        std::cout << "    " << std::setw(6) << count << " cells, " << compared << " to check: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
        smaller = largest;
        largest = elapsed;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: routes' lengths and differential pairs grow in step with the board") {
    auto rules = qicad::CustomRules::parse(
        "(version 1)\n"
        "(rule length (condition \"A.inDiffPair('*')\") (constraint length (max 30mm)))\n"
        "(rule skew (condition \"A.inDiffPair('*')\") (constraint skew (max 1mm) (within_diff_pairs)))\n"
        "(rule gap (condition \"AB.isCoupledDiffPair()\") (constraint diff_pair_gap (min 0.15mm) (max 0.25mm)))\n"
        "(rule apart (condition \"A.inDiffPair('*')\") (constraint diff_pair_uncoupled (max 1mm)))\n"
        "(rule vias (condition \"!A.inDiffPair('*')\") (constraint via_count (max 3)))\n");
    REQUIRE_OK(rules);
    const qicad::Environment environment;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        // In each cell 10 mm square, a differential pair of its own, out and back round a half circle,
        // its two nets 0.2 mm apart all the way, so that every piece of one faces every piece of the other
        // of its kind, and where they are further apart the other net lies between; and a net of its own
        // through two vias.  Nothing breaks a rule: what runs apart is the outer arc's extra 0.3 pi mm.
        const int rows = (count + 99) / 100;
        std::string nets = "(net 0 \"\")";
        std::string body = rectangleAround(rows);
        for (int i = 0; i < count; ++i) {
            const std::string name = "/C" + std::to_string(i) + "/";
            nets += " (net " + std::to_string(3 * i + 1) + " \"" + name + "D+\") (net " + std::to_string(3 * i + 2) + " \"" + name + "D-\") (net " +
                    std::to_string(3 * i + 3) + " \"" + name + "S\")";
            const double x = (i % 100) * 10.0;
            const double y = (i / 100) * 10.0;
            const auto at = [&](double dx, double dy) { return std::to_string(x + dx) + " " + std::to_string(y + dy); };
            const auto route = [&](const std::string& net, double radius) {
                const std::string tail = " (width 0.1) (layer \"F.Cu\") (net \"" + name + net + "\"))\n";
                return "(segment (start " + at(1, 3.5 - radius) + ") (end " + at(8, 3.5 - radius) + ")" + tail + "(arc (start " + at(8, 3.5 - radius) + ") (mid " +
                       at(8 + radius, 3.5) + ") (end " + at(8, 3.5 + radius) + ")" + tail + "(segment (start " + at(8, 3.5 + radius) + ") (end " +
                       at(1, 3.5 + radius) + ")" + tail;
            };
            body += route("D+", 1.5) + route("D-", 1.2);
            const std::string single = " (net \"" + name + "S\"))\n";
            body += "(segment (start " + at(1, 8) + ") (end " + at(4, 8) + ") (width 0.2) (layer \"F.Cu\")" + single;
            body += "(via (at " + at(4, 8) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")" + single;
            body += "(segment (start " + at(4, 8) + ") (end " + at(6, 8) + ") (width 0.2) (layer \"B.Cu\")" + single;
            body += "(via (at " + at(6, 8) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")" + single;
            body += "(segment (start " + at(6, 8) + ") (end " + at(9, 8) + ") (width 0.2) (layer \"F.Cu\")" + single;
        }
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n"
                                          "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n  " +
                                          nets + "\n" + body + ")");
        REQUIRE_OK(parsed);
        const qicad::Board& board = *parsed;
        qicad::drc::RuleSet set = board.designRules(environment, &*rules);
        set.checks = {{qicad::drc::Check::LengthOutOfRange, qicad::Severity::Error},
                      {qicad::drc::Check::SkewOutOfRange, qicad::Severity::Error},
                      {qicad::drc::Check::TooManyVias, qicad::Severity::Error},
                      {qicad::drc::Check::DifferentialPairGapOutOfRange, qicad::Severity::Error},
                      {qicad::drc::Check::DifferentialPairUncoupledLengthTooLong, qicad::Severity::Error}};
        std::size_t checked = 0;
        const auto start = std::chrono::steady_clock::now();
        auto report = board.checkDesignRulesAndWait(std::move(set), environment, [&](const qicad::drc::Progress& progress) { checked = progress.total; });
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        CHECK(report->violations.empty());
        // In each cell five routes, one pair, five places its two nets face each other (each straight with
        // both of the other's, two having the other net's track between, and the arcs), and four ends of
        // tracks in vias' lands.
        CHECK(checked == static_cast<std::size_t>(count) * 15);
        std::cout << "    " << std::setw(6) << count << " pairs, " << board.items().size() << " items: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
        smaller = largest;
        largest = elapsed;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: checking again after an edit takes much less than checking it all") {
    const auto parsedProject = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    auto parsed = qicad::Board::parse(gridBoard(1600, rectangleAround(16)));
    REQUIRE_OK(parsed);
    qicad::Board& board = *parsed;
    board.setStandardInputs(environment, nullptr);
    // The fills first, so that only the checks are timed.
    const auto check = [&] {
        REQUIRE_OK(board.runJob<qicad::board::JobKind::ZoneFill>());
        const auto start = std::chrono::steady_clock::now();
        REQUIRE_OK(board.runJob<qicad::board::JobKind::DesignRules>());
        return secondsSince(start);
    };
    const double whole = check();
    double again = 1e9;
    for (int i = 0; i < 3; ++i) {
        REQUIRE_OK(board.transaction("Add a track", [&](qicad::Mutable<qicad::Board>& change) {
            qicad::board::SegmentItem segment{qicad::geo::RigidTransform{{502.5 + 10.0 * i, 79.5}}, "F.Cu"};
            segment.end = qicad::Vector2d{1.0, 0.0};
            segment.width = 0.2;
            segment.net = qicad::NetName{"N7"};
            change.addItem(segment);
        }));
        again = std::min(again, check());
    }
    std::cout << "    1600 cells: all of it " << whole * 1e3 << " ms, after an edit " << again * 1e3 << " ms\n";
    CHECK(again < 0.75 * whole);
    CHECK(again < 0.5 * slowdown);
}

TEST_CASE("performance: shorts against a large stale fill") {
    const auto parsedProject = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    qicad::Environment environment;
    environment.project = &*parsedProject;
    auto parsed = qicad::Board::parse(gridBoard(1600));
    REQUIRE_OK(parsed);
    qicad::Board& board = *parsed;
    board.setStandardInputs(environment, nullptr);
    board.startJob<qicad::board::JobKind::ZoneFill>();
    board.waitForJobs();
    REQUIRE(!board.jobError(qicad::board::JobKind::ZoneFill));

    // Vias of another net put down since, each in the middle of a plane's fill.
    const int added = 200;
    REQUIRE_OK(board.transaction("Add vias", [&](qicad::Mutable<qicad::Board>& change) {
        for (int i = 0; i < added; ++i) {
            qicad::board::ViaItem via{qicad::geo::RigidTransform{{(i % 100) * 10.0 + 2.5, (i / 100) * 10.0 + 9.5}}};
            via.size = 0.6;
            via.drill = 0.3;
            via.net = qicad::NetName{"N7"};
            change.addItem(via);
        }
    }));
    const auto start = std::chrono::steady_clock::now();
    std::promise<qicad::Result<qicad::drc::Report>> promise;
    auto arrived = promise.get_future();
    board.checkDesignRules(environment, nullptr, [&](qicad::Result<qicad::drc::Report> report) { promise.set_value(std::move(report)); });
    auto report = arrived.get();
    const double elapsed = secondsSince(start);
    REQUIRE_OK(report);
    std::size_t shorts = 0;
    for (const auto& violation : report->violations) {
        shorts += violation.check == qicad::drc::Check::ShortingItems ? 1 : 0;
    }
    std::cout << "    " << shorts << " shorts of " << report->violations.size() << " violations: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
    CHECK(shorts >= static_cast<std::size_t>(added));
    CHECK(elapsed < 20.0 * slowdown);
}
