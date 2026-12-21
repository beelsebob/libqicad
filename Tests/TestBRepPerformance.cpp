/// @file
/// How long BRep's intersections, differences and expansions take, and how that
/// grows with the number of edges.  Each case checks its results, a time limit
/// at its largest size and how fast the time grows, and prints what it
/// measured.  The limits are for an optimised library on a desktop machine;
/// an unoptimised one gets `slowdown` times as long.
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

#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "TestFramework.hpp"

using qicad::geo::Angled;
using qicad::geo::BRep2d;
using qicad::geo::Ellipse2d;
using qicad::geo::Line2d;
using qicad::geo::Polygon2d;
using qicad::geo::RoundBox2d;
using qicad::geo::Vector2d;

namespace {

    constexpr double pi = std::numbers::pi;

#if defined(QICAD_OPTIMISED_LIBRARY)
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    bool near(double a, double b, double tolerance = 1e-9) {
        return std::abs(a - b) <= tolerance * std::max(1.0, std::abs(b));
    }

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

    // The pad whose clearance clearance() gives.
    BRep2d land(double x, double y) {
        return RoundBox2d{{{x, y}, {x + 2, y + 1}}, 0.3}.brep();
    }

    // `pads` of `shape` (clearance() or land()) in a square grid across a
    // 100 x 100 zone.
    std::vector<BRep2d> grid(int pads, BRep2d (*shape)(double, double)) {
        const int across = static_cast<int>(std::lround(std::sqrt(pads)));
        const double pitch = 90.0 / across;
        std::vector<BRep2d> out;
        for (int i = 0; i < across; ++i) {
            for (int j = 0; j < across; ++j) {
                out.push_back(shape(5 + pitch * i, 5 + pitch * j));
            }
        }
        return out;
    }

    // `pads` pad clearances in a square grid across a 100 x 100 zone.
    std::vector<BRep2d> clearances(int pads) {
        return grid(pads, clearance);
    }

    // A zone's fill round a grid of `pads` pad clearances, each a hole, its
    // outline jagged with 2 * `pads` edges, as clearances along a fill's
    // edge leave it.
    BRep2d holedZone(int pads) {
        return star(pads, {50, 50}, 70, 69).subtracted(clearances(pads));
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

TEST_CASE("performance: expanding outlines, and a star with many points as a stress test") {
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

    // A stress test rather than a benchmark: the strokes of a star's many sides all cross near
    // its middle, as no real outline's do, so this only checks that a large one still comes
    // out whole and in reasonable time, not how the time grows.
    const BRep2d many = star(256, {0, 0}, 10, 8);
    BRep2d grownMany;
    BRep2d shrunkMany;
    const double growing = seconds([&] { grownMany = many.expanded(0.5); });
    const double shrinking = seconds([&] { shrunkMany = many.expanded(-0.3); });
    CHECK(grownMany.loops.size() == 1);
    CHECK(grownMany.closed(1e-9));
    CHECK(near(grownMany.intersected(many).signedArea(), many.signedArea()));
    CHECK(grownMany.signedArea() > many.signedArea());
    CHECK(shrunkMany.loops.size() == 1);
    CHECK(shrunkMany.closed(1e-9));
    CHECK(near(shrunkMany.subtracted(many).signedArea(), 0));
    CHECK(shrunkMany.signedArea() < many.signedArea());
    std::cout << "    a 256-pointed star: " << std::fixed << std::setprecision(2) << growing * 1000 << " ms to grow, " << shrinking * 1000 << " ms to shrink\n"
              << std::defaultfloat;
    CHECK(growing <= 0.25 * slowdown);
    CHECK(shrinking <= 0.25 * slowdown);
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
        qicad::Text text;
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

TEST_CASE("performance: finding a zone fill's parts") {
    // A fill as a zone's is left: a jagged outline round a grid of pad
    // clearances, each a hole, and in each the pad's land, an island of its
    // own.  Each outer loop is looked through once for all the holes it
    // might hold, rather than once for each, and only for those its box
    // reaches.
    const auto fill = [](int pads) {
        std::vector<BRep2d> parts = grid(pads, land);
        parts.push_back(holedZone(pads));
        return BRep2d::united(parts);
    };
    const int size = 144;
    const int factor = 4;
    const BRep2d small = fill(size);
    const BRep2d large = fill(size * factor);
    const auto parts = large.components();
    REQUIRE(parts.size() == static_cast<std::size_t>(size * factor + 1));
    CHECK(std::ranges::count_if(parts, [&](const BRep2d& part) { return part.loops.size() == static_cast<std::size_t>(size * factor + 1); }) == 1);
    CHECK(std::ranges::count_if(parts, [](const BRep2d& part) { return part.loops.size() == 1; }) == size * factor);

    const Timing timed = timing("finding a fill's parts", "pads", [&](int pads) { (void)(pads == size ? small : large).components(); }, size, factor);
    CHECK(timed.seconds <= 0.004 * slowdown);
    CHECK(timed.exponent <= 1.3);
}

TEST_CASE("performance: winding round points of a zone fill") {
    // How often a fill winds round a point, as placing a pad's spokes asks
    // of it: only the edges whose boxes reach the point's ray toward +x are
    // followed, the rest passed over by their boxes.
    const int size = 144;
    const int factor = 4;
    const BRep2d small = holedZone(size);
    const BRep2d large = holedZone(size * factor);
    CHECK(large.windingAt({2, 2}) != 0);
    CHECK(large.windingAt({5.1, 5.1}) == 0);
    CHECK(large.windingAt({-30, 50}) == 0);

    // 64 points along the zone's diagonal.
    const auto across = [&](const BRep2d& zone) {
        int inside = 0;
        for (int i = 0; i < 64; ++i) {
            inside += zone.windingAt({1.5 * i + 1, 1.5 * i + 0.7}) != 0 ? 1 : 0;
        }
        return inside;
    };
    CHECK(across(large) > 0);
    const Timing timed = timing("winding round 64 points", "pads", [&](int pads) { (void)across(pads == size ? small : large); }, size, factor);
    CHECK(timed.seconds <= 0.015 * slowdown);
    CHECK(timed.exponent <= 1.25);
}

TEST_CASE("performance: whether vias meet a zone fill") {
    // As finding a fill's islands asks of each via of its net: a via joined
    // solidly lies wholly inside the fill, crossing none of its edges, so
    // each is looked through for a point of the other inside it.  Only the
    // fill's edges whose boxes reach the via's are prepared, and its winding
    // round the via found from its edges' boxes.
    const int size = 144;
    const int factor = 4;
    // Vias between the pads' clearances, left and right.
    const auto vias = [](int pads) {
        const int across = static_cast<int>(std::lround(std::sqrt(pads)));
        const double pitch = 90.0 / across;
        std::vector<BRep2d> out;
        for (int i = 0; i + 1 < across; ++i) {
            for (int j = 0; j < across; ++j) {
                out.push_back(qicad::geo::Circle2d{{5 + pitch * i + (pitch + 2) / 2, 5 + pitch * j + 0.5}, 0.2}.brep());
            }
        }
        return out;
    };
    const BRep2d small = holedZone(size);
    const BRep2d large = holedZone(size * factor);
    const std::vector<BRep2d> smallVias = vias(size);
    const std::vector<BRep2d> largeVias = vias(size * factor);
    CHECK(std::ranges::all_of(largeVias, [&](const BRep2d& via) { return large.meets(via) && via.meets(large); }));
    // A land within its clearance meets nothing, but grown past it, it does.
    const std::vector<BRep2d> lands = grid(size * factor, land);
    CHECK(!large.meets(lands.front()));
    CHECK(large.meets(lands.front().expanded(0.6)));

    // The first 64 vias.
    const auto meeting = [&](const BRep2d& zone, const std::vector<BRep2d>& near) {
        int met = 0;
        for (std::size_t i = 0; i < 64; ++i) {
            met += zone.meets(near[i]) ? 1 : 0;
        }
        return met;
    };
    const Timing timed = timing(
        "64 vias meeting a fill", "pads", [&](int pads) { (void)(pads == size ? meeting(small, smallVias) : meeting(large, largeVias)); }, size, factor);
    CHECK(timed.seconds <= 0.04 * slowdown);
    CHECK(timed.exponent <= 1.25);
}

TEST_CASE("performance: whether lands in their clearances meet a zone fill") {
    // As finding a fill's islands asks of a land of its net left in its
    // clearance hole: the land's edges and the hole's corner arcs have boxes
    // that overlap, so each such pair is asked how close it comes, which
    // for lines and circular arcs is found directly rather than searched
    // for along them.
    const int size = 144;
    const int factor = 4;
    const BRep2d small = holedZone(size);
    const BRep2d large = holedZone(size * factor);
    const std::vector<BRep2d> smallLands = grid(size, land);
    const std::vector<BRep2d> largeLands = grid(size * factor, land);
    CHECK(std::ranges::none_of(largeLands, [&](const BRep2d& pad) { return large.meets(pad) || pad.meets(large); }));

    // The first 64 lands.
    const auto meeting = [&](const BRep2d& zone, const std::vector<BRep2d>& lands) {
        int met = 0;
        for (std::size_t i = 0; i < 64; ++i) {
            met += zone.meets(lands[i]) ? 1 : 0;
        }
        return met;
    };
    const Timing timed = timing(
        "64 lands in their clearances", "pads", [&](int pads) { (void)(pads == size ? meeting(small, smallLands) : meeting(large, largeLands)); }, size,
        factor);
    CHECK(timed.seconds <= 0.04 * slowdown);
    CHECK(timed.exponent <= 1.25);
}

TEST_CASE("performance: simplifying a zone fill whose holes are bridged into one loop") {
    // A fill as a file may hold it: one loop round a square, which runs up a
    // bridge from its bottom edge to each column of holes, round each hole
    // and on up to the next, then back down the same bridges, so every bridge
    // is two lines lying along each other.  Each hole is a 32-sided polygon,
    // as round drills' clearances are filled.  Simplifying it takes the
    // bridges out, leaving the square and a loop for each hole.
    const auto fill = [](int across) {
        const int sides = 32;
        const double pitch = 100.0 / across;
        const double radius = pitch * 0.3;
        // The corner `i` of the hole at `cx, cy`, from its bottom, turning
        // clockwise, as a hole in a fill turning anticlockwise does.
        const auto corner = [&](double cx, double cy, int i) {
            const double a = -pi / 2 - 2 * pi * i / sides;
            return Vector2d{cx + radius * std::cos(a), cy + radius * std::sin(a)};
        };
        Polygon2d polygon;
        polygon.points.push_back({0, 0});
        for (int c = 0; c < across; ++c) {
            const double cx = pitch * (c + 0.5);
            polygon.points.push_back({cx, 0});
            // Up each hole's left side, the last all the way round.
            for (int r = 0; r < across; ++r) {
                for (int i = 0; i <= (r + 1 == across ? sides : sides / 2); ++i) {
                    polygon.points.push_back(corner(cx, pitch * (r + 0.5), i));
                }
            }
            // Back down the others' right sides.
            for (int r = across - 1; r-- > 0;) {
                for (int i = sides / 2; i <= sides; ++i) {
                    polygon.points.push_back(corner(cx, pitch * (r + 0.5), i));
                }
            }
            polygon.points.push_back({cx, 0});
        }
        for (const Vector2d& point : {Vector2d{100, 0}, Vector2d{100, 100}, Vector2d{0, 100}}) {
            polygon.points.push_back(point);
        }
        // Without the corners repeated where a bridge meets what it joins.
        std::erase_if(polygon.points, [&, last = Vector2d{-1, -1}](const Vector2d& point) mutable {
            const bool repeated = point == last;
            last = point;
            return repeated;
        });
        return polygon.brep();
    };
    const int size = 25;
    const int factor = 2;
    const BRep2d small = fill(size);
    const BRep2d large = fill(size * factor);
    const BRep2d simplified = large.simplified(5e-7);
    REQUIRE(simplified.loops.size() == static_cast<std::size_t>(size * factor * size * factor + 1));
    const double radius = 100.0 / (size * factor) * 0.3;
    const double hole = 16 * radius * radius * std::sin(2 * pi / 32);
    CHECK(near(simplified.signedArea(), 10000 - size * factor * size * factor * hole, 1e-9));

    const Timing timed = timing(
        "simplifying a bridged fill", "holes across", [&](int across) { (void)(across == size ? small : large).simplified(5e-7); }, size, factor);
    // n holes across are n * n holes, so time in proportion to the edges grows as n^2.
    CHECK(timed.seconds <= 0.035 * slowdown);
    CHECK(timed.exponent <= 2.3);
}
