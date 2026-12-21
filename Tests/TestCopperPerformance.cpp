/// @file
/// How long finding an item's copper takes: layer removal deciding whether
/// lands are connected, and a footprint's pads, and how that grows with the
/// number of items on the board.  Each case checks its
/// results, a time limit at its largest size and how fast the time grows, and
/// prints what it measured.  The limits are for an optimised library on a
/// desktop machine; an unoptimised one gets `slowdown` times as long.
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(QICAD_OPTIMISED_LIBRARY)
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    const qicad::Environment environment;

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

    /// A board with three copper layers holding a via at the origin that
    /// removes its unused lands, and `count` items on its net (tracks, vias and a
    /// footprint's through-hole pads, in turn) on a grid from 10 mm away,
    /// none near it.
    qicad::Board farBoard(int count) {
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
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal))\n  (net 0 \"\") (net 1 \"GND\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// A board with three copper layers holding `count` vias on its net that
    /// remove their unused lands, in rows of 32 half a millimetre apart, so
    /// that each land overlaps its neighbours' though none reaches the holes
    /// they offer; and a track on In1.Cu from every third via, within its
    /// land.
    qicad::Board denseBoard(int count) {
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
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal))\n  (net 0 \"\") (net 1 \"GND\")\n" +
            vias + tracks + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// A board with two copper layers holding a footprint of `count`
    /// through-hole pads in rows of 16, each on a net of its own, and its
    /// reference on the silkscreen.
    qicad::Board padBoard(int count) {
        std::string nets = "(net 0 \"\")";
        std::string pads;
        for (int i = 0; i < count; ++i) {
            const std::string name = (i % 2 ? "COL" : "ROW") + std::to_string(i);
            nets += " (net " + std::to_string(i + 1) + " \"" + name + "\")";
            pads += "  (pad \"" + std::to_string(i + 1) + "\" thru_hole circle (at " + std::to_string(2 * (i % 16)) + " " + std::to_string(2 * (i / 16)) +
                    ") (size 1.7 1.7) (drill 1) (layers \"*.Cu\") (net \"" + name + "\"))\n";
        }
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user))\n  " +
            nets +
            "\n(footprint \"L:Matrix\" (layer \"F.Cu\") (at 0 0)\n"
            "  (property \"Reference\" \"U1\" (at 0 -2) (layer \"F.SilkS\") (effects (font (size 1 1))))\n" +
            pads + "))");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// The number of lands the first `count` items of `b` keep across its
    /// layers.
    std::size_t keptLands(const qicad::Board& b, int count) {
        std::size_t kept = 0;
        for (int i = 0; i < count; ++i) {
            for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
                kept += b.copperShapes(b.items()[static_cast<std::size_t>(i)], layer, environment).value().size();
            }
        }
        return kept;
    }

    /// The time to ask for the origin via's copper on every layer of `b`.
    double landTime(const qicad::Board& b) {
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
    const qicad::Board small = farBoard(size);
    const qicad::Board large = farBoard(size * factor);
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
    const qicad::Board small = denseBoard(size);
    const qicad::Board large = denseBoard(size * factor);
    // Only the vias with a track keep a land, on In1.Cu.
    CHECK(keptLands(large, size * factor) == static_cast<std::size_t>((size * factor + 2) / 3));

    const auto passTime = [](const qicad::Board& b, int count) {
        return seconds([&] {
            const qicad::Board fresh{qicad::board::Content{b.content()}};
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

TEST_CASE("performance: a footprint's pads under net classes by pattern") {
    // What the footprint gives text in it, its pads' net classes among them,
    // is worked out only for text that asks, and once for the footprint.
    auto parsed = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default"}, {"name": "Matrix"}],
                                            "netclass_patterns": [{"pattern": "COL*", "netclass": "Matrix"}, {"pattern": "ROW*", "netclass": "Matrix"}]}})");
    REQUIRE_OK(parsed);
    qicad::Environment classed;
    classed.project = &*parsed;
    const int size = 64;
    const int factor = 4;
    const qicad::Board small = padBoard(size);
    const qicad::Board large = padBoard(size * factor);
    const auto shapes = large.copperShapes(large.items().front(), "F.Cu", classed);
    REQUIRE_OK(shapes);
    CHECK(shapes->size() == static_cast<std::size_t>(size * factor));

    const auto padTime = [&](const qicad::Board& b) {
        return seconds([&] { (void)b.copperShapes(b.items().front(), "F.Cu", classed); });
    };
    const double smallTime = padTime(small);
    const double largeTime = padTime(large);
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    a footprint's pads: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor
              << " pads, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.004 * slowdown);
    CHECK(exponent <= 1.25);
}

TEST_CASE("performance: copper under an environment showing the board") {
    // Copper is drawn in an environment without the board, and a copy of one
    // shares its stylesheet, so showing the board costs hardly anything.
    const int count = 2000;
    const qicad::Board b = farBoard(count);
    qicad::Environment showing;
    showing.board = &b;
    const auto passTime = [&](const qicad::Environment& under) {
        return seconds([&] {
            for (const auto& item : b.items()) {
                (void)b.copperShapes(item, "F.Cu", under);
            }
        });
    };
    const double without = passTime(environment);
    const double with = passTime(showing);
    const double extra = (with - without) / static_cast<double>(b.items().size());
    std::cout << "    copper of " << b.items().size() << " items: " << std::fixed << std::setprecision(3) << with * 1000 << " ms showing the board, "
              << without * 1000 << " ms not, " << extra * 1e6 << " us more an item\n"
              << std::defaultfloat;
    CHECK(extra <= 0.000001 * slowdown);
}

TEST_CASE("performance: a scene of only the components reads none of the board's copper") {
    // Tracks crossing on both faces, and no footprints: a scene of only the
    // components has nothing to do, and takes far less time than reading even
    // one face's copper (as a scene with the board's copper must).
    std::string body;
    for (int i = 0; i < 60; ++i) {
        const std::string a = std::to_string(i);
        for (const char* layer : {"F.Cu", "B.Cu"}) {
            body += std::string("(segment (start ") + a + " 0) (end " + a + " 60) (width 0.3) (layer \"" + layer + "\"))\n";
            body += std::string("(segment (start 0 ") + a + ") (end 60 " + a + ") (width 0.3) (layer \"" + layer + "\"))\n";
        }
    }
    auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n" + body + ")");
    REQUIRE_OK(parsed);
    const qicad::Board& b = *parsed;
    qicad::board::MeshOptions only;
    only.model.boardBody = false;
    only.meltSolder = false;
    std::size_t components = 1;
    const double scene = seconds([&] {
        auto made = b.scene3d(environment, nullptr, only);
        components = made ? made->components.size() + made->boardParts.size() : 1;
    });
    CHECK_EQ(components, std::size_t{0});
    const double copper = seconds([&] {
        for (const auto& item : b.items()) {
            (void)b.copperShapes(item, "F.Cu", environment);
        }
    });
    std::cout << "    a scene of no components over " << b.items().size() << " tracks: " << std::fixed << std::setprecision(3) << scene * 1000
              << " ms, against " << copper * 1000 << " ms reading one face's copper\n"
              << std::defaultfloat;
    CHECK(scene < copper / 4);
}
