/// @file
/// How long refilling a board's zones takes, and how that grows with the
/// number of footprints in them.  Each case checks its results, a time limit
/// at its largest size and how fast the time grows, and prints what it
/// measured.  The limits are for an optimised library on a desktop machine;
/// an unoptimised one gets `slowdown` times as long.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(QICAD_OPTIMISED_LIBRARY)
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    // The shortest of several runs of `work`, in seconds: run until the runs
    // add up to a tenth of a second, at least three times (so that one burst
    // of other work cannot decide it) and at most five.
    double seconds(const std::function<void()>& work) {
        double best = 0;
        double total = 0;
        for (int run = 0; run < 5 && (run < 3 || total < 0.1); ++run) {
            const auto start = std::chrono::steady_clock::now();
            work();
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            best = run == 0 ? elapsed : std::min(best, elapsed);
            total += elapsed;
        }
        return best;
    }

    /// A board with four copper layers, an Edge.Cuts outline and, under a
    /// GND zone on `zoneLayers` (the outer layers unless given), `count` 5 mm
    /// cells in rows of 8, as a keyboard's switches are laid out.  Each cell
    /// holds a footprint with a through-hole pad on GND (reached by thermal
    /// reliefs), a through-hole pad and an SMD pad on a net of its own
    /// joined by a track (cleared), and a GND via (joined solidly).
    qicad::Board keyboard(int count, const std::string& zoneLayers = "\"F.Cu\" \"B.Cu\"") {
        const int rows = (count + 7) / 8;
        const auto n = [](double v) { return std::to_string(v); };
        std::string nets = "(net 0 \"\") (net 1 \"GND\")";
        std::string body;
        for (int i = 0; i < count; ++i) {
            const double x = 5.0 * (i % 8);
            const double y = 5.0 * (i / 8);
            const std::string net = "(net \"ROW" + std::to_string(i) + "\")";
            nets += " (net " + std::to_string(i + 2) + " \"ROW" + std::to_string(i) + "\")";
            body += "(footprint \"Switch\" (layer \"F.Cu\") (at " + n(x + 2.5) + " " + n(y + 2.5) +
                    ")\n"
                    "  (property \"Reference\" \"SW" +
                    std::to_string(i) +
                    "\" (at 0 -2) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                    "  (pad \"1\" thru_hole circle (at -1.27 0) (size 1.7 1.7) (drill 1) (layers \"*.Cu\") (net \"GND\"))\n"
                    "  (pad \"2\" thru_hole circle (at 1.27 0) (size 1.7 1.7) (drill 1) (layers \"*.Cu\") " +
                    net +
                    ")\n"
                    "  (pad \"3\" smd rect (at 1.27 1.8) (size 1 0.6) (layers \"F.Cu\") " +
                    net + "))\n";
            body += "(segment (start " + n(x + 3.77) + " " + n(y + 2.5) + ") (end " + n(x + 3.77) + " " + n(y + 4.3) + ") (width 0.25) (layer \"F.Cu\") " +
                    net + ")\n";
            body += "(via (at " + n(x + 0.6) + " " + n(y + 0.6) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
        }
        body +="(gr_rect (start -1 -1) (end " + n(41.0) + " " + n(5.0 * rows + 1) + ") (layer \"Edge.Cuts\") (stroke (width 0.1)))\n";
        body += "(zone (net \"GND\") (layers " + zoneLayers + ") (name \"GND\") (connect_pads (clearance 0.3)) (min_thickness 0.25) "
                "(fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5)) (polygon (pts (xy -1 -1) (xy " +
                n(41.0) + " -1) (xy " + n(41.0) + " " + n(5.0 * rows + 1) + ") (xy -1 " + n(5.0 * rows + 1) + "))))\n";
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user) (37 \"F.SilkS\" user))\n  " +
            nets + "\n" + body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// A board with two copper layers and, on F.Cu, `count` 1 mm square
    /// zones 3 mm apart in rows of 16, each on a net of its own and ranked
    /// above the next, as a board's teardrops are, over a GND zone under
    /// them all, with a GND through-hole pad between each two.
    qicad::Board teardrops(int count) {
        const auto n = [](double v) { return std::to_string(v); };
        std::string nets = "(net 0 \"\") (net 1 \"GND\")";
        std::string body;
        const int rows = (count + 15) / 16;
        for (int i = 0; i < count; ++i) {
            const double x = 3.0 * (i % 16);
            const double y = 3.0 * (i / 16);
            const std::string net = "T" + std::to_string(i);
            nets += " (net " + std::to_string(i + 2) + " \"" + net + "\")";
            body += "(zone (net \"" + net + "\") (layer \"F.Cu\") (name \"" + net + "\") (priority " + std::to_string(count - i) +
                    ") (min_thickness 0) (polygon (pts (xy " + n(x) + " " + n(y) + ") (xy " + n(x + 1) + " " + n(y) + ") (xy " + n(x + 1) + " " + n(y + 1) +
                    ") (xy " + n(x) + " " + n(y + 1) + "))))\n";
            body += "(footprint \"Pad\" (layer \"F.Cu\") (at " + n(x + 2) + " " + n(y + 0.5) +
                    ") (pad \"1\" thru_hole circle (at 0 0) (size 0.8 0.8) (drill 0.4) (layers \"*.Cu\") (net \"GND\")))\n";
        }
        body += "(zone (net \"GND\") (layer \"F.Cu\") (name \"GND\") (min_thickness 0) (polygon (pts (xy -1 -1) (xy 48 -1) (xy 48 " + n(3.0 * rows) +
                ") (xy -1 " + n(3.0 * rows) + "))))\n";
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n  " +
            nets + "\n" + body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// Net classes by pattern, as a keyboard's rows and columns are given
    /// theirs.
    qicad::Project netClasses() {
        auto parsed = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.2}, {"name": "Matrix", "clearance": 0.25}],
                                                "netclass_patterns": [{"pattern": "COL*", "netclass": "Matrix"}, {"pattern": "ROW*", "netclass": "Matrix"}]}})");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the project does not parse: " + parsed.error().message);
            return qicad::Project{};
        }
        return std::move(*parsed);
    }

    /// The `zones` zones of `b` refilled under `environment`, waiting for
    /// the results: the fills, or none if the refill failed.
    std::vector<qicad::board::ZoneFillResult> refilled(const qicad::Board& b, const qicad::Environment& environment, std::size_t zones = 1) {
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<qicad::board::ZoneFillResult> results;
        bool failed = false;
        b.refillZones(environment, nullptr, [&](qicad::Result<qicad::board::ZoneFillResult> result) {
            const std::lock_guard lock(mutex);
            if (result) {
                results.push_back(std::move(*result));
            } else {
                failed = true;
            }
            changed.notify_all();
        });
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return failed || results.size() >= zones; });
        return failed ? std::vector<qicad::board::ZoneFillResult>{} : std::move(results);
    }

}  // namespace

TEST_CASE("performance: refilling a zone round a grid of footprints") {
    // Most of the time goes on filtering the fill by its minimum width,
    // twice for each layer as thermal spokes join it (once to find which
    // spokes reach the fill, once for the fill with them), which grows a
    // little faster than the fill's edges do; the two layers are filled at
    // once.  Finding the fill's parts and which of them its net's copper
    // reaches, and the footprints' copper, take little.
    const int size = 32;
    const int factor = 4;
    const qicad::Board small = keyboard(size);
    const qicad::Board large = keyboard(size * factor);
    const qicad::Project project = netClasses();
    qicad::Environment environment;
    environment.project = &project;

    // On each layer one piece, reaching every GND pad and via.
    const auto fills = refilled(large, environment);
    REQUIRE(fills.size() == 1);
    for (const char* layer : {"F.Cu", "B.Cu"}) {
        std::size_t pieces = 0;
        for (const auto& polygon : fills.front().filledPolygons) {
            if (polygon.layer == layer) {
                ++pieces;
                CHECK(!polygon.island);
            }
        }
        CHECK(pieces == 1);
    }

    const double smallTime = seconds([&] { (void)refilled(small, environment); });
    const double largeTime = seconds([&] { (void)refilled(large, environment); });
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    refilling a zone: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor
              << " footprints, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 1.6 * slowdown);
    CHECK(exponent <= 1.36);
}

TEST_CASE("performance: refilling a zone on several layers at once") {
    // A layer's fills depend only on the fills above them there, so each
    // layer is filled on a thread of its own: given the cores, a zone on all
    // four layers takes little longer than one on the front alone, where
    // the SMD pads and tracks are.
    const int count = 64;
    const qicad::Board front = keyboard(count, "\"F.Cu\"");
    const qicad::Board all = keyboard(count, "\"F.Cu\" \"In1.Cu\" \"In2.Cu\" \"B.Cu\"");
    const qicad::Project project = netClasses();
    qicad::Environment environment;
    environment.project = &project;

    // On each layer one piece, reaching every GND pad and via.
    const auto fills = refilled(all, environment);
    REQUIRE(fills.size() == 1);
    for (const char* layer : {"F.Cu", "In1.Cu", "In2.Cu", "B.Cu"}) {
        CHECK(std::ranges::count_if(fills.front().filledPolygons, [&](const qicad::board::FilledPolygon& polygon) {
                  return polygon.layer == layer && !polygon.island;
              }) == 1);
    }

    const double frontTime = seconds([&] { (void)refilled(front, environment); });
    const double allTime = seconds([&] { (void)refilled(all, environment); });
    std::cout << "    refilling a zone on four layers: " << std::fixed << std::setprecision(2) << allTime * 1000 << " ms, "
              << allTime / frontTime << " times as long as on the front alone\n"
              << std::defaultfloat;
    CHECK(allTime <= 0.6 * slowdown);
    if (std::thread::hardware_concurrency() >= 4) {
        CHECK(allTime <= 2 * frontTime);
    }
}

TEST_CASE("performance: refilling many small zones ranked above one another") {
    // Each zone gives way only to the copper, holes and higher zones whose
    // clearances reach it, so the time grows with the number of zones, not
    // with its square, however many there are above it.
    const int size = 64;
    const int factor = 4;
    const qicad::Board small = teardrops(size);
    const qicad::Board large = teardrops(size * factor);
    const qicad::Environment environment;
    const std::size_t zones = static_cast<std::size_t>(size * factor + 1);

    // Each square fills whole, and the GND zone round them all.
    const auto fills = refilled(large, environment, zones);
    REQUIRE(fills.size() == zones);
    for (const auto& fill : fills) {
        CHECK(fill.filledPolygons.size() == 1);
    }

    const double smallTime = seconds([&] { (void)refilled(small, environment, static_cast<std::size_t>(size + 1)); });
    const double largeTime = seconds([&] { (void)refilled(large, environment, zones); });
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    refilling small zones: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor
              << " zones, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.15 * slowdown);
    CHECK(exponent <= 1.45);
}

TEST_CASE("zone fill performance: an edit costs what it touches, however big the board") {
    // Zones side by side on both copper layers, each with its own tracks and
    // vias: after filling the whole board, a track in one zone takes in one fill.
    const auto zonedBoard = [](int count) {
        std::string body;
        for (int i = 0; i < count; ++i) {
            const int x = (i % 16) * 40;
            const int y = (i / 16) * 20;
            const auto at = [&](double dx, double dy) { return std::to_string(x + dx) + " " + std::to_string(y + dy); };
            body += "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (polygon (pts (xy " + at(1, 1) + ") (xy " + at(39, 1) + ") (xy " + at(39, 19) + ") (xy " + at(1, 19) + "))))\n";
            for (int t = 0; t < 10; ++t) {
                body += "(segment (start " + at(3, 2.0 + 1.5 * t) + ") (end " + at(37, 2.0 + 1.5 * t) + ") (width 0.2) (layer \"F.Cu\") (net \"VCC\"))\n";
                body += "(via (at " + at(3.0 + 3.0 * t, 18) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
            }
        }
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n" + body + ")");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    };
    const auto oneEdit = [](qicad::Board& board) {
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        const auto start = std::chrono::steady_clock::now();
        qicad::board::SegmentItem track{qicad::geo::RigidTransform{{3, 17.2}}, "F.Cu"};
        track.end = qicad::Vector2d{34, 0};
        track.width = 0.2;
        track.net = qicad::NetName{"VCC"};
        REQUIRE_OK(board.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track); }));
        board.startJob<qicad::board::JobKind::ZoneFill>();
        board.waitForJobs();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    constexpr int size = 16;
    constexpr int factor = 8;
    qicad::Board small = zonedBoard(size);
    qicad::Board large = zonedBoard(size * factor);
    const auto wholeStart = std::chrono::steady_clock::now();
    large.startJob<qicad::board::JobKind::ZoneFill>();
    large.waitForJobs();
    const double whole = std::chrono::duration<double>(std::chrono::steady_clock::now() - wholeStart).count();
    const double smallTime = oneEdit(small);
    const double largeTime = oneEdit(large);
    CHECK(qicad::detail::BoardAccess::lastFill(large)->filled.size() == 1);
    std::cout << "    one track among " << large.items().size() << " items: " << std::fixed << std::setprecision(1) << largeTime * 1000 << " ms (" << smallTime * 1000 << " ms among "
              << small.items().size() << ", " << whole * 1000 << " ms filling the whole board)\n";
    CHECK(largeTime < whole / 4);
}
