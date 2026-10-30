// How long layer removal takes to decide whether lands are connected, and how
// that grows with the number of items on the board.  Each case checks its
// results, a time limit at its largest size and how fast the time grows, and
// prints what it measured.  The limits are for an optimised library on a
// desktop machine; an unoptimised one gets `slowdown` times as long.
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(KICAD_RW_OPTIMISED_LIBRARY)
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

    /// A board with three copper layers holding `count` vias on its net that
    /// remove their unused lands, in rows of 32 half a millimetre apart, so
    /// that each land overlaps its neighbours' though none reaches the holes
    /// they offer; and a track on In1.Cu from every third via, within its
    /// land.
    kicad::Board denseBoard(int count) {
        // A length in tenths of a millimetre, in millimetres.
        const auto mm = [](int tenths) {
            return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
        };
        std::string vias;
        std::string tracks;
        for (int i = 0; i < count; ++i) {
            const int x = (i % 32) * 5;
            const int y = (i / 32) * 5;
            vias += "(via (at " + mm(x) + " " + mm(y) +
                    ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))\n";
            if (i % 3 == 0) {
                tracks += "(segment (start " + mm(x) + " " + mm(y) + ") (end " + mm(x) + " " + mm(y + 1) + ") (width 0.1) (layer \"In1.Cu\") (net \"GND\"))\n";
            }
        }
        auto parsed = kicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal))\n  (net 0 \"\") (net 1 \"GND\")\n" +
            vias + tracks + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return kicad::Board{};
        }
        return std::move(*parsed);
    }

    /// The number of lands the first `count` items of `b` keep across its
    /// layers.
    std::size_t keptLands(const kicad::Board& b, int count) {
        std::size_t kept = 0;
        for (int i = 0; i < count; ++i) {
            for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
                kept += b.copperShapes(b.items()[static_cast<std::size_t>(i)], layer, environment).value().size();
            }
        }
        return kept;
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
    std::cout << "    removing unused lands: " << std::fixed << std::setprecision(4) << largeTime * 1000 << " ms at " << size * factor
              << " items, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.00002 * slowdown);
    CHECK(exponent <= 0.5);
}

TEST_CASE("performance: removing unused lands across a dense board") {
    // Every via asked for on every layer, on a board made afresh, so that
    // its index of nearby copper is built each time.
    const int size = 400;
    const int factor = 4;
    const kicad::Board small = denseBoard(size);
    const kicad::Board large = denseBoard(size * factor);
    // Only the vias with a track keep a land, on In1.Cu.
    CHECK(keptLands(large, size * factor) == static_cast<std::size_t>((size * factor + 2) / 3));

    const auto passTime = [](const kicad::Board& b, int count) {
        return seconds([&] {
            const kicad::Board fresh{kicad::board::Content{b.content()}};
            (void)keptLands(fresh, count);
        });
    };
    const double smallTime = passTime(small, size);
    const double largeTime = passTime(large, size * factor);
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    removing unused lands: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor
              << " vias, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.025 * slowdown);
    CHECK(exponent <= 1.25);
}
