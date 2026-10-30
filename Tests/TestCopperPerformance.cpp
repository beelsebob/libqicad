// How long layer removal takes to decide a land is unconnected, and how that
// grows with the number of items on the board.  The case checks its result,
// a time limit at its largest size and how fast the time grows, and prints
// what it measured.  The limits are for an optimised build on a desktop
// machine; an unoptimised build gets `slowdown` times as long.
#include <chrono>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(__OPTIMIZE__) || (defined(_MSC_VER) && defined(NDEBUG))
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    const kicad::Environment environment;

    // The shortest of several runs of `work`, in seconds: run until the runs
    // add up to a tenth of a second, and at most five times.
    double seconds(const std::function<void()>& work) {
        double best = 0;
        double total = 0;
        for (int run = 0; run < 5 && total < 0.1; ++run) {
            const auto start = std::chrono::steady_clock::now();
            work();
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            best = run == 0 ? elapsed : std::min(best, elapsed);
            total += elapsed;
        }
        return best;
    }

    /// A board with three copper layers holding a via at the origin that
    /// removes its unused lands, and `count` items on its net (tracks, vias and a
    /// footprint's through-hole pads, in turn) on a grid from 10 mm away,
    /// none near it.
    kicad::Board farBoard(int count) {
        std::string body = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))\n";
        std::string pads;
        for (int i = 0; i < count; ++i) {
            const std::string x = std::to_string(10 + (i % 32) * 2);
            const std::string y = std::to_string(10 + (i / 32) * 2);
            switch (i % 3) {
            case 0:
                body += "(segment (start " + x + " " + y + ") (end " + x + ".5 " + y + ") (width 0.2) (layer \"In1.Cu\") (net \"GND\"))\n";
                break;
            case 1:
                body += "(via (at " + x + " " + y + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
                break;
            default:
                pads += "  (pad \"" + std::to_string(i) + "\" thru_hole circle (at " + x + " " + y + ") (size 1 1) (drill 0.5) (layers \"*.Cu\") (net \"GND\"))\n";
                break;
            }
        }
        body += "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n" + pads + ")\n";
        auto parsed = kicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal))\n  (net 0 \"\") (net 1 \"GND\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return kicad::Board{};
        }
        return std::move(*parsed);
    }

    /// The time to ask for the origin via's copper on every layer of `b`.
    double landTime(const kicad::Board& b) {
        return seconds([&] {
            for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
                (void)b.copperShapes(b.items().front(), layer, environment);
            }
        });
    }

}  // namespace

TEST_CASE("performance: removing unused lands among far-away items") {
    const int size = 200;
    const int factor = 4;
    const kicad::Board small = farBoard(size);
    const kicad::Board large = farBoard(size * factor);
    for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
        const auto shapes = large.copperShapes(large.items().front(), layer, environment);
        REQUIRE_OK(shapes);
        CHECK(shapes->empty());
    }

    const double smallTime = landTime(small);
    const double largeTime = landTime(large);
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    removing unused lands: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms at " << size * factor
              << " items, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.05 * slowdown);
    CHECK(exponent <= 1.5);
}
