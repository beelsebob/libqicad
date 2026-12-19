/// @file
/// How long drawing a board takes, and how that grows with the number of
/// items on it.  Each case checks its results, a time limit at its largest
/// size and how fast the time grows, and prints what it measured.  The limits
/// are for an optimised library on a desktop machine; an unoptimised one gets
/// `slowdown` times as long.
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Stylesheet.hpp"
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

    /// A board of `count` footprints on a 3 mm grid, each with a surface
    /// mount pad open on F.Mask and a silkscreen line across it, so that
    /// trimming the silkscreen to the mask cuts every line.
    qicad::Board silkBoard(int count) {
        std::string body;
        for (int i = 0; i < count; ++i) {
            const std::string x = std::to_string(3 * (i % 32));
            const std::string y = std::to_string(3 * (i / 32));
            body += "(footprint \"L:F\" (layer \"F.Cu\") (at " + x + " " + y +
                    ")\n"
                    "  (fp_line (start -1 0) (end 1 0) (stroke (width 0.12) (type solid)) (layer \"F.SilkS\"))\n"
                    "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\")))\n";
        }
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user) (39 \"F.Mask\" user))\n  (net 0 \"\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// A board of `count` footprints on a 3 mm grid, each with its
    /// reference in the stroke font on F.Fab and a pad on F.Cu, and beside
    /// each a zone the size of a teardrop, outlined and hatched when drawn.
    qicad::Board textBoard(int count) {
        std::string body;
        for (int i = 0; i < count; ++i) {
            const double x = 3.0 * (i % 32);
            const double y = 3.0 * (i / 32);
            body += "(footprint \"L:F\" (layer \"F.Cu\") (at " + std::to_string(x) + " " + std::to_string(y) +
                    ")\n"
                    "  (fp_text reference \"R" +
                    std::to_string(i + 1) +
                    "\" (at 0 -1) (layer \"F.Fab\") (effects (font (size 0.8 0.8) (thickness 0.12))))\n"
                    "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\")))\n";
            const auto at = [&](double dx, double dy) { return "(xy " + std::to_string(x + dx) + " " + std::to_string(y + dy) + ")"; };
            body += "(zone (net 0) (net_name \"\") (layer \"F.Cu\") (hatch edge 0.5) (polygon (pts " + at(0.6, -0.1) + at(1.4, -0.1) + at(1.4, 0.1) +
                    at(0.6, 0.1) + ")))\n";
        }
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (49 \"F.Fab\" user))\n  (net 0 \"\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

}  // namespace

TEST_CASE("performance: silkscreen trimmed to the solder mask") {
    // Each line is cut by the openings near it, not by all of them.
    qicad::Environment environment;
    environment.stylesheet.edit().pcb.drawing.layers.push_back({{std::string("F.SilkS")}, 0});
    environment.stylesheet.edit().pcb.drawing.trimSilkscreenToSolderMask = true;
    const int size = 128;
    const int factor = 4;
    const qicad::Board small = silkBoard(size);
    const qicad::Board large = silkBoard(size * factor);
    const auto data = large.pdfData(environment, nullptr);
    REQUIRE_OK(data);

    const auto drawTime = [&](const qicad::Board& b) {
        return seconds([&] { (void)b.pdfData(environment, nullptr); });
    };
    const double smallTime = drawTime(small);
    const double largeTime = drawTime(large);
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    trimming silkscreen: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor
              << " footprints, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.06 * slowdown);
    CHECK(exponent <= 1.25);
}

TEST_CASE("performance: footprint text and small zones") {
    // Stroke-font text is not simplified again once its strokes are united,
    // and a zone narrower than its hatched band is not shrunk to find it.
    qicad::Environment environment;
    environment.stylesheet.edit().pcb.drawing.layers.push_back({{std::string("F.Cu"), std::string("F.Fab")}, 0});
    const int size = 256;
    const int factor = 4;
    const qicad::Board small = textBoard(size);
    const qicad::Board large = textBoard(size * factor);
    const auto data = large.pdfData(environment, nullptr);
    REQUIRE_OK(data);

    const auto drawTime = [&](const qicad::Board& b) {
        return seconds([&] { (void)b.pdfData(environment, nullptr); });
    };
    const double smallTime = drawTime(small);
    const double largeTime = drawTime(large);
    const double exponent = std::log(largeTime / smallTime) / std::log(static_cast<double>(factor));
    std::cout << "    drawing text and small zones: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms for " << size * factor
              << " footprints, growing as n^" << exponent << '\n'
              << std::defaultfloat;
    CHECK(largeTime <= 0.2 * slowdown);
    CHECK(exponent <= 1.4);
}
