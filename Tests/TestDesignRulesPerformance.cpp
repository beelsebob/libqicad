// How long checking a board's copper takes, and how that grows with the number of
// items on the board.  Each case checks its results, a time limit at its largest
// size and how fast the time grows, and prints what it measured.  The limits are for
// an optimised library on a desktop machine; an unoptimised one gets `slowdown`
// times as long.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <future>
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>

#include "KiCad/Board.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(KICAD_RW_OPTIMISED_LIBRARY)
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
    /// connect to nothing, nor do its planes reach anything of their net.
    bool onlyUnconnected(const kicad::drc::Report& report) {
        return std::ranges::all_of(report.violations, [](const kicad::drc::Violation& violation) {
            using kicad::drc::Check;
            return violation.check == Check::ViaDangling || violation.check == Check::TrackDangling || violation.check == Check::UnconnectedItems ||
                   (violation.check == Check::IsolatedCopper && violation.items[0].net == "GND");
        });
    }

}  // namespace

TEST_CASE("performance: copper design rules grow in step with the board") {
    const auto parsedProject = kicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    kicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    int largestCount = 0;
    for (const int count : {400, 1600}) {
        auto parsed = kicad::Board::parse(gridBoard(count));
        REQUIRE_OK(parsed);
        kicad::Board& board = *parsed;

        // The fills first, as they are no part of what is being timed.
        const auto fillStart = std::chrono::steady_clock::now();
        board.setStandardInputs(environment);
        board.ensureJob(kicad::board::JobKind::ZoneFill);
        board.waitForJobs();
        REQUIRE(!board.jobError(kicad::board::JobKind::ZoneFill));
        const double fillSeconds = secondsSince(fillStart);

        const auto start = std::chrono::steady_clock::now();
        std::promise<kicad::Result<kicad::drc::Report>> promise;
        auto arrived = promise.get_future();
        std::size_t pairs = 0;
        board.checkDesignRules(
            environment, nullptr, [&](kicad::Result<kicad::drc::Report> report) { promise.set_value(std::move(report)); },
            [&](const kicad::drc::Progress& progress) { pairs = progress.total; });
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
    const auto parsedProject = kicad::Project::parse(
        R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2, "via_diameter": 0.6, "via_drill": 0.3}]}})");
    REQUIRE_OK(parsedProject);
    const auto rules = kicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"apart\" (constraint hole_to_hole (min 0.25mm)))\n"
        "(rule \"away\" (constraint physical_hole_clearance (min 0.1mm)))\n"
        "(rule \"sized\" (constraint hole_size (min 0.2mm)))\n"
        "(rule \"ringed\" (constraint annular_width (min 0.1mm)))\n"
        "(rule \"stacked\" (constraint microvia_stack_depth (max 2)))\n");
    REQUIRE_OK(rules);
    kicad::Environment environment;
    environment.project = &*parsedProject;
    double smaller = 0;
    double largest = 0;
    for (const int count : {400, 1600}) {
        auto parsed = kicad::Board::parse(gridBoard(count));
        REQUIRE_OK(parsed);
        kicad::Board& board = *parsed;
        board.setStandardInputs(environment, &*rules);
        board.ensureJob(kicad::board::JobKind::ZoneFill);
        board.waitForJobs();
        REQUIRE(!board.jobError(kicad::board::JobKind::ZoneFill));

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
    const auto parsedProject = kicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    const auto rules = kicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"away\" (constraint physical_clearance (min 0.05mm)))\n");
    REQUIRE_OK(rules);
    kicad::Environment environment;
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
            auto parsed = kicad::Board::parse(gridBoard(count, outline));
            REQUIRE_OK(parsed);
            kicad::Board& board = *parsed;
            board.setStandardInputs(environment, &*rules);
            board.ensureJob(kicad::board::JobKind::ZoneFill);
            board.waitForJobs();
            REQUIRE(!board.jobError(kicad::board::JobKind::ZoneFill));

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
    const auto parsedProject = kicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    const auto rules = kicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"wide\" (constraint track_width (min 0.1mm)))\n"
        "(rule \"long\" (constraint track_segment_length (min 0.1mm)))\n"
        "(rule \"turned\" (constraint track_angle (min 90)))\n"
        "(rule \"legible\" (constraint text_height (min 0.1mm)) (constraint text_thickness (min 0.01mm)))\n"
        "(rule \"forbidden\" (constraint disallow micro_via text) (condition \"A.NetName == 'none'\"))\n"
        "(rule \"asserted\" (constraint assertion \"A.Type != 'none'\"))\n"
        "(rule \"necks\" (constraint connection_width (min 0.15mm)))\n");
    REQUIRE_OK(rules);
    kicad::Environment environment;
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
        auto parsed = kicad::Board::parse(gridBoard(count, extra));
        REQUIRE_OK(parsed);
        kicad::Board& board = *parsed;
        board.setStandardInputs(environment, &*rules);
        board.ensureJob(kicad::board::JobKind::ZoneFill);
        board.waitForJobs();
        REQUIRE(!board.jobError(kicad::board::JobKind::ZoneFill));

        const auto start = std::chrono::steady_clock::now();
        auto report = board.checkDesignRulesAndWait(environment, &*rules);
        const double elapsed = secondsSince(start);
        REQUIRE_OK(report);
        // The back's tracks, in the keepout, and the grid's own vias.
        const auto counted = [&](kicad::drc::Check check) { return std::ranges::count(report->violations, check, &kicad::drc::Violation::check); };
        CHECK(counted(kicad::drc::Check::ItemsNotAllowed) == 2 * count);
        CHECK(counted(kicad::drc::Check::ViaDangling) == count);
        // The planes' fills give each pad on them its spokes and leave no island, and the rest is
        // the grid's own nets, their items connecting nothing.
        CHECK(counted(kicad::drc::Check::StarvedThermal) == 0);
        CHECK(counted(kicad::drc::Check::IsolatedCopper) == 0);
        CHECK(std::ranges::all_of(report->violations, [](const kicad::drc::Violation& violation) {
            using kicad::drc::Check;
            return violation.check == Check::ItemsNotAllowed || violation.check == Check::ViaDangling ||
                   ((violation.check == Check::TrackDangling || violation.check == Check::UnconnectedItems) && violation.items[0].net.starts_with('N'));
        }));
        std::cout << "    " << std::setw(6) << count << " cells, " << board.items().size() << " items: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
        smaller = largest;
        largest = elapsed;
    }
    CHECK(largest < 20.0 * slowdown);
    CHECK(largest < smaller * 10.0 + 0.05 * slowdown);
}

TEST_CASE("performance: shorts against a large stale fill") {
    const auto parsedProject = kicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}]}})");
    REQUIRE_OK(parsedProject);
    kicad::Environment environment;
    environment.project = &*parsedProject;
    auto parsed = kicad::Board::parse(gridBoard(1600));
    REQUIRE_OK(parsed);
    kicad::Board& board = *parsed;
    board.setStandardInputs(environment);
    board.ensureJob(kicad::board::JobKind::ZoneFill);
    board.waitForJobs();
    REQUIRE(!board.jobError(kicad::board::JobKind::ZoneFill));

    // Vias of another net put down since, each in the middle of a plane's fill.
    const int added = 200;
    REQUIRE_OK(board.transaction("Add vias", [&](kicad::Mutable<kicad::Board>& change) {
        for (int i = 0; i < added; ++i) {
            kicad::board::ViaItem via{kicad::geo::RigidTransform{{(i % 100) * 10.0 + 2.5, (i / 100) * 10.0 + 9.5}}};
            via.size = 0.6;
            via.drill = 0.3;
            via.net = kicad::NetName{"N7"};
            change.addItem(via);
        }
    }));
    const auto start = std::chrono::steady_clock::now();
    std::promise<kicad::Result<kicad::drc::Report>> promise;
    auto arrived = promise.get_future();
    board.checkDesignRules(environment, nullptr, [&](kicad::Result<kicad::drc::Report> report) { promise.set_value(std::move(report)); });
    auto report = arrived.get();
    const double elapsed = secondsSince(start);
    REQUIRE_OK(report);
    std::size_t shorts = 0;
    for (const auto& violation : report->violations) {
        shorts += violation.check == kicad::drc::Check::ShortingItems ? 1 : 0;
    }
    std::cout << "    " << shorts << " shorts of " << report->violations.size() << " violations: " << std::fixed << std::setprecision(3) << elapsed << " s\n";
    CHECK(shorts >= static_cast<std::size_t>(added));
    CHECK(elapsed < 20.0 * slowdown);
}
