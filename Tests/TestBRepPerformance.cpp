// How long BRep's intersections, differences and expansions take, and how that
// grows with the number of edges.  Each case checks its results, a time limit
// at its largest size and how fast the time grows, and prints what it
// measured.  The limits are for an optimised library on a desktop machine;
// an unoptimised one gets `slowdown` times as long.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Ellipse.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "TestFramework.hpp"

using kicad::geo::Angled;
using kicad::geo::BRep2d;
using kicad::geo::Ellipse2d;
using kicad::geo::Line2d;
using kicad::geo::Polygon2d;
using kicad::geo::RoundBox2d;
using kicad::geo::Vector2d;

namespace {

    constexpr double pi = std::numbers::pi;

#if defined(KICAD_RW_OPTIMISED_LIBRARY)
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    bool near(double a, double b, double tolerance = 1e-9) {
        return std::abs(a - b) <= tolerance * std::max(1.0, std::abs(b));
    }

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

    struct Timing {
        // The time at the larger size, in seconds.
        double seconds;
        // The k for which the time goes as size^k, between the two sizes.
        double exponent;
    };

    // How long `work(size)` takes at `size` and at `factor` times that, in
    // `unit`s.
    Timing timing(std::string_view name, std::string_view unit, const std::function<void(int)>& work, int size, int factor) {
        const double small = seconds([&] { work(size); });
        const double large = seconds([&] { work(size * factor); });
        const double exponent = std::log(large / small) / std::log(static_cast<double>(factor));
        std::cout << "    " << name << ": " << std::fixed << std::setprecision(2) << large * 1000 << " ms at " << size * factor << ' ' << unit
                  << ", growing as n^" << exponent << '\n'
                  << std::defaultfloat;
        return {large, exponent};
    }

    // A star of `points` points about `center`, 2 * points edges turning
    // from the x axis toward the y axis, its points `outer` from the centre
    // and the notches between them `inner`.
    BRep2d star(int points, const Vector2d& center, double outer, double inner, double phase = 0) {
        Polygon2d polygon;
        for (int i = 0; i < 2 * points; ++i) {
            const double angle = phase + pi * i / points;
            const double r = i % 2 == 0 ? outer : inner;
            polygon.points.push_back(center + Vector2d{r * std::cos(angle), r * std::sin(angle)});
        }
        return polygon.brep();
    }

    // A pad's clearance outline: a 2 x 1 pad with corners rounded to 0.3,
    // grown by 0.5, whose area is a 3 x 2 box less its corners rounded to
    // 0.8.
    BRep2d clearance(double x, double y) {
        return RoundBox2d{{{x, y}, {x + 2, y + 1}}, 0.3}.expandedBrep(0.5);
    }

    constexpr double clearanceArea = 6 - (4 - pi) * 0.64;

    // `pads` pad clearances in a square grid across a 100 x 100 zone.
    std::vector<BRep2d> clearances(int pads) {
        const int across = static_cast<int>(std::lround(std::sqrt(pads)));
        const double pitch = 90.0 / across;
        std::vector<BRep2d> out;
        for (int i = 0; i < across; ++i) {
            for (int j = 0; j < across; ++j) {
                out.push_back(clearance(5 + pitch * i, 5 + pitch * j));
            }
        }
        return out;
    }

}  // namespace

TEST_CASE("performance: intersecting and subtracting crossing outlines") {
    // Two stars turned half a point apart, so every edge of one crosses
    // edges of the other.  What they share and what each keeps of the
    // other add back up to the whole.
    const auto both = [](int points) {
        const BRep2d a = star(points, {0, 0}, 10, 8);
        const BRep2d b = star(points, {0.5, 0}, 10, 8, pi / (2 * points));
        const BRep2d shared = a.intersected(b);
        const BRep2d left = a.subtracted(b);
        CHECK(shared.closed(1e-9));
        CHECK(left.closed(1e-9));
        CHECK(near(shared.signedArea() + left.signedArea(), a.signedArea()));
    };
    const auto intersect = [](int points) {
        (void)star(points, {0, 0}, 10, 8).intersected(star(points, {0.5, 0}, 10, 8, pi / (2 * points)));
    };
    const auto subtract = [](int points) {
        (void)star(points, {0, 0}, 10, 8).subtracted(star(points, {0.5, 0}, 10, 8, pi / (2 * points)));
    };
    both(64);

    // The edges near each piece are found without looking at the rest, and
    // the pieces' windings are counted together in one sweep, but the
    // spikes' boxes overlap in proportion to their number, so the time still
    // grows faster than the edges do.
    const Timing intersection = timing("intersecting stars", "points", intersect, 128, 4);
    CHECK(intersection.seconds <= 0.012 * slowdown);
    CHECK(intersection.exponent <= 1.8);
    const Timing difference = timing("subtracting stars", "points", subtract, 128, 4);
    CHECK(difference.seconds <= 0.012 * slowdown);
    CHECK(difference.exponent <= 1.8);
}

TEST_CASE("performance: subtracting pad clearances from a zone") {
    // A zone filled the way a copper pour is cut: a grid of pad clearances
    // taken away one after another, each leaving a hole.
    const auto fill = [](int pads) {
        BRep2d zone = RoundBox2d{{{0, 0}, {100, 100}}, 0}.brep();
        for (const BRep2d& cut : clearances(pads)) {
            zone = zone.subtracted(cut);
        }
        return zone;
    };
    const BRep2d zone = fill(36);
    CHECK(zone.loops.size() == 37);
    CHECK(zone.closed(1e-9));
    CHECK(near(zone.signedArea(), 10000 - 36 * clearanceArea));

    const Timing pads = timing("subtracting pad clearances", "pads", fill, 36, 4);
    CHECK(pads.seconds <= 0.1 * slowdown);
    CHECK(pads.exponent <= 2.25);
}

TEST_CASE("performance: subtracting pad clearances from a zone at once") {
    // The same zone with its clearances taken away together: their union is
    // found in one pass and taken away once, so the time grows little faster
    // than the number of pads.
    const auto fill = [](int pads) {
        return RoundBox2d{{{0, 0}, {100, 100}}, 0}.brep().subtracted(clearances(pads));
    };
    const BRep2d zone = fill(36);
    CHECK(zone.loops.size() == 37);
    CHECK(zone.closed(1e-9));
    CHECK(near(zone.signedArea(), 10000 - 36 * clearanceArea));

    const Timing pads = timing("subtracting pad clearances at once", "pads", fill, 144, 4);
    CHECK(pads.seconds <= 0.04 * slowdown);
    CHECK(pads.exponent <= 1.3);
}

TEST_CASE("performance: expanding outlines") {
    // A star grows by more than its notches are deep at the points, and
    // shrinks by less than its points are wide.  Growing it covers it, and
    // shrinking it leaves part of it.  Either way each side is moved and
    // each corner rounded, one edge apiece however many pieces the strokes
    // were cut into on the way.
    const BRep2d outline = star(16, {0, 0}, 10, 8);
    const BRep2d grown = outline.expanded(0.5);
    const BRep2d shrunk = outline.expanded(-0.3);
    CHECK(grown.loops.size() == 1);
    CHECK(grown.loops[0].edges.size() == 48);
    CHECK(grown.closed(1e-9));
    CHECK(shrunk.loops.size() == 1);
    CHECK(shrunk.loops[0].edges.size() == 48);
    CHECK(shrunk.closed(1e-9));
    CHECK(near(grown.intersected(outline).signedArea(), outline.signedArea()));
    CHECK(near(shrunk.subtracted(outline).signedArea(), 0));
    CHECK(shrunk.signedArea() < outline.signedArea() && outline.signedArea() < grown.signedArea());

    const auto grow = [](int points) {
        (void)star(points, {0, 0}, 10, 8).expanded(0.5);
    };
    const auto shrink = [](int points) {
        (void)star(points, {0, 0}, 10, 8).expanded(-0.3);
    };
    // The edges' strokes are joined in pairs, then pairs of those, and so
    // on, so the time grows little faster than the number of edges.
    const Timing growing = timing("growing a star", "points", grow, 64, 4);
    CHECK(growing.seconds <= 0.06 * slowdown);
    CHECK(growing.exponent <= 1.25);
    const Timing shrinking = timing("shrinking a star", "points", shrink, 64, 4);
    CHECK(shrinking.seconds <= 0.06 * slowdown);
    CHECK(shrinking.exponent <= 1.25);
}

TEST_CASE("performance: expanding shapes") {
    // Round boxes are grown directly; ellipses, polygons and lines through
    // BRep, each as a zone fill grows pads, outlines and tracks.
    const double boxes = seconds([] {
        for (int i = 0; i < 1000; ++i) {
            (void)RoundBox2d{{{0, 0}, {2, 1}}, 0.3}.expandedBrep(0.5);
        }
    });
    std::cout << "    growing 1000 round boxes: " << boxes * 1000 << " ms\n";
    CHECK(boxes <= 0.0005 * slowdown);

    const double tracks = seconds([] {
        for (int i = 0; i < 100; ++i) {
            (void)Line2d{{0, 0}, {10, static_cast<double>(i)}}.expandedBrep(0.5);
        }
    });
    std::cout << "    growing 100 tracks: " << tracks * 1000 << " ms\n";
    CHECK(tracks <= 0.00005 * slowdown);

    const Ellipse2d ellipse{{1, -1}, {4, 3}, Angled::degrees(30)};
    CHECK(ellipse.expandedBrep(0.5).closed(1e-9));
    const double ellipses = seconds([&] {
        (void)ellipse.expandedBrep(0.5);
        (void)ellipse.expandedBrep(-0.5);
    });
    std::cout << "    growing and shrinking an ellipse: " << ellipses * 1000 << " ms\n";
    CHECK(ellipses <= 0.0015 * slowdown);

    Polygon2d polygon;
    for (int i = 0; i < 32; ++i) {
        polygon.points.push_back({10 * std::cos(pi * i / 16), 10 * std::sin(pi * i / 16)});
    }
    const double polygons = seconds([&] {
        (void)polygon.expandedBrep(0.5);
        (void)polygon.expandedBrep(-0.5);
    });
    std::cout << "    growing and shrinking a 32-sided polygon: " << polygons * 1000 << " ms\n";
    CHECK(polygons <= 0.003 * slowdown);
}

TEST_CASE("performance: stroking text") {
    // Text in the stroke font, as a footprint's fields are drawn: each run
    // of a glyph's strokes outlined in one piece, and the pieces joined.
    // Glyphs' strokes are kept once worked out, so text drawn at a
    // thickness of its own is stroked afresh.
    const std::string line = "Part Code PC-10k on F.Cu (0.25 mm) ";
    // Every printable character, each a glyph of its own.
    std::string distinct;
    for (char c = '!'; c <= '~'; ++c) {
        distinct.push_back(c);
    }
    int drawn = 0;
    const auto stroked = [&](const std::string& from, int characters, bool afresh) {
        kicad::Text text;
        text.font.height = 1.0;
        text.font.thickness = afresh ? 0.08 + 1e-9 * ++drawn : 0.08;
        for (int i = 0; i < characters; ++i) {
            text.text.push_back(from[static_cast<std::size_t>(i) % from.size()]);
        }
        return text.brep({}, false);
    };
    const auto shape = stroked(line, static_cast<int>(line.size()), true);
    REQUIRE(shape.has_value());
    // Closed within the tolerance its size gives it.
    CHECK(shape->closed(1e-8));
    CHECK(shape->signedArea() > 0);
    const auto again = stroked(line, static_cast<int>(line.size()), false);
    REQUIRE(again.has_value());
    CHECK(near(again->signedArea(), shape->signedArea(), 1e-6));

    // Only glyphs whose boxes meet are united, so the time grows little
    // faster than the number of glyphs stroked, and much less once their
    // strokes are kept.
    const Timing afresh = timing("stroking new glyphs", "characters", [&](int characters) { (void)stroked(distinct, characters, true); }, 16, 4);
    CHECK(afresh.seconds <= 0.04 * slowdown);
    CHECK(afresh.exponent <= 1.3);
    const Timing kept = timing("stroking text again", "characters", [&](int characters) { (void)stroked(line, characters, false); }, 16, 4);
    CHECK(kept.seconds <= 0.001 * slowdown);
    CHECK(kept.exponent <= 1.25);
}
