/// @file
/// How long finding every zone's clearances takes, and how that grows with
/// the number of items on the board.  Each case checks its results, a time
/// limit at its largest size and how fast the time grows, and prints what it
/// measured.  The limits are for an optimised library on a desktop machine;
/// an unoptimised one gets `slowdown` times as long.
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>

#include "QiCad/Board.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/CustomRules.hpp"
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

    /// A board with two copper layers, `count` cells in rows of 32, each
    /// 10 mm square, and in each cell a GND zone on both layers holding a
    /// track, a via and a two-pad footprint on nets of their own (cycling
    /// through 50 nets, a fifth of them power nets).  So each zone has the
    /// same few neighbours however big the board.
    qicad::Board gridBoard(int count) {
        std::string nets = "(net 0 \"\") (net 1 \"GND\")";
        for (int n = 0; n < 50; ++n) {
            nets += " (net " + std::to_string(n + 2) + " \"" + (n % 5 == 0 ? "PWR" : "N") + std::to_string(n) + "\")";
        }
        std::string body;
        for (int i = 0; i < count; ++i) {
            const int x = (i % 32) * 10;
            const int y = (i / 32) * 10;
            const auto at = [&](double dx, double dy) {
                return std::to_string(x + dx) + " " + std::to_string(y + dy);
            };
            const auto net = [&](int k) {
                const int n = (i * 3 + k) % 50;
                return "(net \"" + std::string(n % 5 == 0 ? "PWR" : "N") + std::to_string(n) + "\")";
            };
            body += "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (connect_pads (clearance 0.2)) (polygon (pts (xy " + at(0.5, 0.5) + ") (xy " +
                    at(9.5, 0.5) + ") (xy " + at(9.5, 9.5) + ") (xy " + at(0.5, 9.5) + "))))\n";
            body += "(segment (start " + at(2, 2) + ") (end " + at(8, 2) + ") (width 0.2) (layer \"F.Cu\") " + net(0) + ")\n";
            body += "(via (at " + at(5, 5) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + net(1) + ")\n";
            body += "(footprint \"L:R\" (layer \"F.Cu\") (at " + at(5, 8) +
                    ")\n"
                    "  (property \"Reference\" \"R" +
                    std::to_string(i) +
                    "\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
                    "  (pad \"1\" smd rect (at -1 0) (size 1 1) (layers \"F.Cu\") " +
                    net(2) +
                    ")\n"
                    "  (pad \"2\" thru_hole circle (at 1 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") " +
                    net(3) + "))\n";
        }
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user))\n  " +
            nets + "\n" + body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    qicad::Project netClasses() {
        auto parsed = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 0.15}, {"name": "Power", "clearance": 0.4}],
                                                "netclass_patterns": [{"pattern": "PWR*", "netclass": "Power"}]}})");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the project does not parse: " + parsed.error().message);
            return qicad::Project{};
        }
        return std::move(*parsed);
    }

    /// Rules of the kinds boards use: by net class, item type, footprint and
    /// layer.
    qicad::CustomRules typicalRules() {
        auto parsed = qicad::CustomRules::parse(
            "(version 1)\n"
            "(rule \"pads\" (constraint clearance (min 0.3mm)) (condition \"A.Type == 'Pad' && B.Type == 'Zone'\"))\n"
            "(rule \"power\" (constraint clearance (min 0.5mm)) (condition \"A.hasNetclass('Power') && B.Net_Name == 'GND'\"))\n"
            "(rule \"resistors\" (constraint clearance (min 0.35mm)) (condition \"A.memberOfFootprint('R1*') && A.isPlated()\"))\n"
            "(rule \"back\" (layer \"B.Cu\") (constraint clearance (min 0.25mm)) (condition \"A.Type == 'Via' || B.Type == 'Via'\"))\n"
            "(rule \"wide\" (constraint clearance (min 0.45mm)) (condition \"A.Line_Width > 0.3mm\"))\n");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the rules do not parse: " + parsed.error().message);
            return qicad::CustomRules{};
        }
        return std::move(*parsed);
    }

    /// The number of clearances found for every zone of `b`, resolving them
    /// afresh.
    std::size_t allClearances(const qicad::Board& b, const qicad::Environment& environment, const qicad::CustomRules* rules) {
        const qicad::ClearanceResolver resolver(b, environment, rules);
        std::size_t found = 0;
        for (const auto& [zone, clearances] : resolver.zoneClearances()) {
            found += clearances.size();
        }
        return found;
    }

    void measure(const char* what, const qicad::CustomRules* rules, double limit) {
        const int size = 256;
        const int factor = 4;
        const qicad::Board small = gridBoard(size);
        const qicad::Board large = gridBoard(size * factor);
        const qicad::Project project = netClasses();
        qicad::Environment environment;
        environment.project = &project;
        // Per cell: the track, the SMD pad (front only), and the via and the
        // through-hole pad on both layers.
        CHECK(allClearances(large, environment, rules) == static_cast<std::size_t>(size * factor * 6));

        const double smallTime = seconds([&] { (void)allClearances(small, environment, rules); });
        const double largeTime = seconds([&] { (void)allClearances(large, environment, rules); });
        const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
        std::cout << "    " << what << ": " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor << " zones, growing as n^"
                  << exponent << '\n'
                  << std::defaultfloat;
        CHECK(largeTime <= limit * slowdown);
        CHECK(exponent <= 1.25);
    }

}  // namespace

TEST_CASE("performance: every zone's clearances under net classes") {
    measure("zone clearances, net classes", nullptr, 0.005);
}

TEST_CASE("performance: every zone's clearances under custom rules") {
    const qicad::CustomRules rules = typicalRules();
    measure("zone clearances, custom rules", &rules, 0.008);
}

TEST_CASE("performance: one pair's clearance") {
    const qicad::Board b = gridBoard(1024);
    const qicad::Project project = netClasses();
    qicad::Environment environment;
    environment.project = &project;
    const qicad::CustomRules rules = typicalRules();
    const qicad::ClearanceResolver resolver(b, environment, &rules);
    // The first zone and its footprint's through-hole pad, a resistor R0 on N3.
    const qicad::board::ItemReference zone{0, std::nullopt};
    const qicad::board::ItemReference pad{3, 2};
    REQUIRE(resolver.clearance(zone, pad, "B.Cu"));
    CHECK(resolver.clearance(zone, pad, "F.Cu")->rule == "pads");
    const int lookups = 10000;
    const double time = seconds([&] {
        for (int i = 0; i < lookups; ++i) {
            (void)resolver.clearance(zone, pad, i % 2 ? "F.Cu" : "B.Cu");
        }
    });
    std::cout << "    one pair's clearance: " << std::fixed << std::setprecision(3) << time / lookups * 1e6 << " us\n" << std::defaultfloat;
    CHECK(time / lookups <= 0.000001 * slowdown);
}
