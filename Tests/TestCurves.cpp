#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Ellipse.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

using kicad::geometry::Angled;
using kicad::geometry::Arc2d;
using kicad::geometry::Bezier2d;
using kicad::geometry::Box2d;
using kicad::geometry::BRep2d;
using kicad::geometry::Circle2d;
using kicad::geometry::Ellipse2d;
using kicad::geometry::EllipseArc2d;
using kicad::geometry::Matrix3x3d;
using kicad::geometry::rotationMatrix;
using kicad::geometry::RoundBox2d;
using kicad::geometry::scaleMatrix;
using kicad::geometry::translationMatrix;
using kicad::geometry::Vector2d;

namespace {

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    bool near(const Vector2d& a, const Vector2d& b) {
        return (a - b).magnitude() < 1e-9;
    }

    bool near(const Box2d& a, const Box2d& b) {
        return near(a.min(), b.min()) && near(a.max(), b.max());
    }

    constexpr double pi = std::numbers::pi;

    // Every point of `ellipse` moved by `matrix` lies on the ellipse transform()
    // gives.
    bool movesWithPoints(const Ellipse2d& ellipse, const Matrix3x3d& matrix) {
        const Ellipse2d moved = ellipse.transformed(matrix);
        for (int i = 0; i < 8; ++i) {
            const Vector2d offset = transformPoint(matrix, ellipse.pointAt(Angled::degrees(i * 45.0))) - moved.center;
            const double c = moved.rotation.cos();
            const double s = moved.rotation.sin();
            const double along = (offset.x() * c + offset.y() * s) / moved.radii.x();
            const double across = (-offset.x() * s + offset.y() * c) / moved.radii.y();
            if (!near(along * along + across * across, 1.0)) {
                return false;
            }
        }
        return true;
    }

    // The area of the points within `h` of the polyline through `points`,
    // counted on a grid of spacing `step` over `box`.
    double reachArea(const std::vector<Vector2d>& points, double h, const Box2d& box, double step) {
        long inside = 0;
        for (double x = box.min().x() - h; x <= box.max().x() + h; x += step) {
            for (double y = box.min().y() - h; y <= box.max().y() + h; y += step) {
                const Vector2d p{x, y};
                for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                    const Vector2d d = points[i + 1] - points[i];
                    const double t = std::clamp((p - points[i]).dot(d) / d.dot(d), 0.0, 1.0);
                    if ((points[i] + d * t - p).magnitude() <= h) {
                        ++inside;
                        break;
                    }
                }
            }
        }
        return static_cast<double>(inside) * step * step;
    }

}  // namespace

TEST_CASE("geometry: circles") {
    const Circle2d c{{1, 2}, 3};
    CHECK(near(c.area(), 9 * pi));
    CHECK(near(c.pointAt(Angled::degrees(90)), Vector2d{1, 5}));
    CHECK((c.boundingBox() == Box2d{{-2, -1}, {4, 5}}));
    const Ellipse2d moved = c.transformed(translationMatrix(Vector2d{1, 1}) * scaleMatrix(Vector2d{-2, 2}));
    CHECK(near(moved.center, Vector2d{-1, 5}));
    CHECK(near(moved.radii, Vector2d{6, 6}));
    const Circle2d placed = c.transformed(kicad::geometry::RigidTransform{{10, 0}, Angled::degrees(90)});
    CHECK(near(placed.center, Vector2d{8, 1}));
    CHECK(placed.radius == 3);
    const Circle2d unturned = c.transformed(kicad::geometry::RigidTransform{{10, 0}, std::nullopt});
    CHECK(near(unturned.center, Vector2d{11, 2}));
    const Ellipse2d stretched = c.transformed(scaleMatrix(Vector2d{1, 3}));
    CHECK(near(stretched.radii, Vector2d{9, 3}));
    CHECK(near(stretched.boundingBox(), Box2d{{-2, -3}, {4, 15}}));
}

TEST_CASE("geometry: arcs") {
    const Arc2d a{{0, 0}, 2, Angled::degrees(0), Angled::degrees(90)};
    CHECK(near(a.endPoint(), Vector2d{0, 2}));
    CHECK(near(a.midPoint(), Vector2d{std::sqrt(2.0), std::sqrt(2.0)}));
    CHECK(near(a.length(), pi));
    CHECK(near(a.boundingBox(), Box2d{{0, 0}, {2, 2}}));
    const Arc2d back{{0, 0}, 1, Angled::degrees(45), Angled::degrees(-90)};
    CHECK(near(back.boundingBox().max().x(), 1.0));
    const Arc2d wide{{0, 0}, 1, Angled::degrees(-45), Angled::degrees(270)};
    CHECK(near(wide.boundingBox(), Box2d{{-1, -std::sqrt(0.5)}, {1, 1}}));

    const auto mirrored = a.transformed(scaleMatrix(Vector2d{-1, 1}));
    CHECK(near(mirrored.startPoint(), Vector2d{-2, 0}));
    CHECK(near(mirrored.endPoint(), Vector2d{0, 2}));
    CHECK(mirrored.start.unit() == kicad::geometry::AngleUnit::Degrees);
    const EllipseArc2d stretched = a.transformed(scaleMatrix(Vector2d{1, 3}));
    CHECK(near(stretched.startPoint(), Vector2d{2, 0}));
    CHECK(near(stretched.endPoint(), Vector2d{0, 6}));
    CHECK(near(stretched.boundingBox(), Box2d{{0, 0}, {2, 6}}));
    const auto turned = a.transformed(rotationMatrix(Angled::degrees(90)));
    CHECK(near(turned.startPoint(), Vector2d{0, 2}));
    CHECK(near(turned.endPoint(), Vector2d{-2, 0}));
}

TEST_CASE("geometry: ellipses") {
    const Ellipse2d e{{0, 0}, {2, 1}, Angled::degrees(90)};
    CHECK(near(e.pointAt(Angled::degrees(0)), Vector2d{0, 2}));
    CHECK(near(e.boundingBox(), Box2d{{-1, -2}, {1, 2}}));
    CHECK(near(e.area(), 2 * pi));

    const Matrix3x3d shear{{1, 0, 0}, {0.5, 1, 0}, {3, 4, 1}};
    CHECK(movesWithPoints(e, shear));
    CHECK(movesWithPoints(e, scaleMatrix(Vector2d{-1, 3})));
    const auto stretched = Ellipse2d{{0, 0}, {1, 1}, {}}.transformed(scaleMatrix(Vector2d{1, 3}));
    CHECK(near(stretched.radii, Vector2d{3, 1}));
}

TEST_CASE("geometry: elliptical arcs") {
    const EllipseArc2d a{{0, 0}, {2, 1}, {}, Angled::degrees(0), Angled::degrees(90)};
    CHECK(near(a.endPoint(), Vector2d{0, 1}));
    CHECK(near(a.boundingBox(), Box2d{{0, 0}, {2, 1}}));
    const EllipseArc2d tilted{{0, 0}, {2, 1}, Angled::degrees(30), Angled::degrees(0), Angled::degrees(360)};
    CHECK(near(tilted.boundingBox(), tilted.ellipse().boundingBox()));

    for (const Matrix3x3d& matrix : {Matrix3x3d{{1, 0, 0}, {0.5, 1, 0}, {3, 4, 1}}, scaleMatrix(Vector2d{-1, 3}), rotationMatrix(Angled::degrees(30))}) {
        const auto moved = a.transformed(matrix);
        CHECK(near(moved.startPoint(), transformPoint(matrix, a.startPoint())));
        CHECK(near(moved.endPoint(), transformPoint(matrix, a.endPoint())));
        const auto middle = transformPoint(matrix, a.pointAt(Angled::degrees(45)));
        CHECK(near(moved.pointAt(moved.start + moved.sweep / 2.0), middle) || moved.boundingBox().contains(middle));
    }
}

TEST_CASE("geometry: beziers") {
    const Bezier2d b{{0, 0}, {0, 2}, {2, 2}, {2, 0}};
    CHECK(near(b.pointAt(0.5), Vector2d{1, 1.5}));
    CHECK(near(b.boundingBox(), Box2d{{0, 0}, {2, 1.5}}));
    const auto moved = b.transformed(translationMatrix(Vector2d{1, 1}));
    CHECK(near(moved.pointAt(0.5), Vector2d{2, 2.5}));
}

TEST_CASE("geometry: boundary representations") {
    using Edge = BRep2d::Edge;
    // A 4 x 2 rectangle with its right side bulged out by a half circle,
    // turning from x toward y, and a square hole turning the other way.
    BRep2d shape{{
        {{Edge{kicad::geometry::Line2d{{0, 0}, {4, 0}}}, Edge{Arc2d{{4, 1}, 1, Angled::degrees(-90), Angled::degrees(180)}},
          Edge{kicad::geometry::Line2d{{4, 2}, {0, 2}}}, Edge{kicad::geometry::Line2d{{0, 2}, {0, 0}}}}},
        {{Edge{kicad::geometry::Line2d{{1, 0.5}, {1, 1.5}}}, Edge{kicad::geometry::Line2d{{1, 1.5}, {2, 1.5}}},
          Edge{kicad::geometry::Line2d{{2, 1.5}, {2, 0.5}}}, Edge{kicad::geometry::Line2d{{2, 0.5}, {1, 0.5}}}}},
    }};
    CHECK(shape.closed(1e-12));
    CHECK(near(shape.loops[0].signedArea(), 8 + pi / 2));
    CHECK(near(shape.loops[1].signedArea(), -1.0));
    CHECK(near(shape.signedArea(), 7 + pi / 2));
    CHECK(near(shape.boundingBox(), Box2d{{0, 0}, {5, 2}}));

    const BRep2d moved = shape.transformed(translationMatrix(Vector2d{3, -1}) * scaleMatrix(Vector2d{-1, 2}));
    CHECK(std::holds_alternative<EllipseArc2d>(moved.loops[0].edges[1]));
    CHECK(moved.closed(1e-9));
    CHECK(near(moved.signedArea(), -2 * (7 + pi / 2)));
    CHECK(near(moved.boundingBox(), Box2d{{-2, -1}, {3, 3}}));

    // A Bézier closed by a line: under the curve y = 9t(1 - t) and
    // x = 9t^2 - 6t^3, so the area is 162 times the integral of t^2 (1 - t)^2.
    const BRep2d lens{{{{Edge{kicad::geometry::Line2d{{3, 0}, {0, 0}}}, Edge{Bezier2d{{0, 0}, {0, 3}, {3, 3}, {3, 0}}}}}}};
    CHECK(lens.closed());
    CHECK(near(std::abs(lens.signedArea()), 5.4));
    CHECK(near(lens.boundingBox(), Box2d{{0, 0}, {3, 2.25}}));

    BRep2d open{{{{Edge{kicad::geometry::Line2d{{0, 0}, {1, 0}}}}}}};
    CHECK(!open.closed());
    CHECK((BRep2d{}.boundingBox() == Box2d{}));
}

TEST_CASE("geometry: boundary representation unions") {
    using Edge = BRep2d::Edge;
    using kicad::geometry::Line2d;
    const auto square = [](double x, double y, double size) {
        return BRep2d{
            {{{Edge{Line2d{{x, y}, {x + size, y}}}, Edge{Line2d{{x + size, y}, {x + size, y + size}}}, Edge{Line2d{{x + size, y + size}, {x, y + size}}},
               Edge{Line2d{{x, y + size}, {x, y}}}}}}};
    };
    const auto circle = [](double x, double y, double radius) {
        return BRep2d{
            {{{Edge{Arc2d{{x, y}, radius, Angled::degrees(0), Angled::degrees(180)}},
               Edge{Arc2d{{x, y}, radius, Angled::degrees(180), Angled::degrees(180)}}}}}};
    };

    // Two overlapping squares make one eight-sided loop.
    const BRep2d squares = square(0, 0, 2).united(square(1, 1, 2));
    CHECK(squares.loops.size() == 1);
    CHECK(squares.loops[0].edges.size() == 8);
    CHECK(squares.closed(1e-9));
    CHECK(near(squares.signedArea(), 7.0));
    CHECK(near(squares.boundingBox(), Box2d{{0, 0}, {3, 3}}));

    // Apart, both loops are kept; one inside the other leaves the outer.
    CHECK(square(0, 0, 1).united(square(2, 0, 1)).loops.size() == 2);
    CHECK(near(square(0, 0, 1).united(square(2, 0, 1)).signedArea(), 2.0));
    const BRep2d nested = square(0, 0, 4).united(square(1, 1, 1));
    CHECK(nested.loops.size() == 1);
    CHECK(near(nested.signedArea(), 16.0));
    CHECK(near(square(1, 1, 1).united(square(0, 0, 4)).signedArea(), 16.0));

    // Sharing a side, or the whole shape, leaves the outline once.
    const BRep2d sideBySide = square(0, 0, 1).united(square(1, 0, 1));
    CHECK(sideBySide.loops.size() == 1);
    CHECK(sideBySide.closed(1e-9));
    CHECK(near(sideBySide.signedArea(), 2.0));
    const BRep2d same = square(0, 0, 1).united(square(0, 0, 1));
    CHECK(same.loops.size() == 1);
    CHECK(near(same.signedArea(), 1.0));

    // A circle over a square's corner keeps its arcs as arcs: the square
    // plus three quarters of the circle.
    const BRep2d rounded = square(0, 0, 2).united(circle(2, 2, 1));
    CHECK(rounded.loops.size() == 1);
    CHECK(rounded.closed(1e-9));
    CHECK(near(rounded.signedArea(), 4 + 0.75 * pi));
    CHECK(std::ranges::any_of(rounded.loops[0].edges, [](const Edge& e) { return std::holds_alternative<Arc2d>(e); }));
    CHECK(near(rounded.boundingBox(), Box2d{{0, 0}, {3, 3}}));

    // Two equal circles a radius apart: the lens they share is counted once.
    const BRep2d circles = circle(0, 0, 1).united(circle(1, 0, 1));
    CHECK(circles.loops.size() == 1);
    CHECK(near(circles.signedArea(), 2 * pi - (2 * pi / 3 - std::sqrt(3.0) / 2)));

    // A square with a hole, filled in part by another square.
    BRep2d framed = square(0, 0, 4);
    BRep2d hole = square(1, 1, 2);
    std::ranges::reverse(hole.loops[0].edges);
    for (auto& edge : hole.loops[0].edges) {
        auto& line = std::get<Line2d>(edge);
        std::swap(line.start, line.end);
    }
    framed.loops.push_back(hole.loops[0]);
    const BRep2d patched = framed.united(square(0.5, 0.5, 1.5));
    CHECK(patched.loops.size() == 2);
    CHECK(near(patched.signedArea(), 16 - 4 + 1));

    // A Bézier lens sitting on a square, sharing part of a side.
    const BRep2d lens{{{{Edge{Line2d{{0, 0}, {3, 0}}}, Edge{Bezier2d{{3, 0}, {3, 3}, {0, 3}, {0, 0}}}}}}};
    const BRep2d both = lens.united(square(1, -1, 1));
    CHECK(both.loops.size() == 1);
    CHECK(both.closed(1e-9));
    CHECK(near(both.signedArea(), 5.4 + 1));

    const auto floats = kicad::geometry::BRep2f{}.united(kicad::geometry::BRep2f{});
    CHECK(floats.loops.empty());
}

TEST_CASE("geometry: boundary representation intersections and differences") {
    using Edge = BRep2d::Edge;
    using kicad::geometry::Line2d;
    const auto square = [](double x, double y, double size) {
        return BRep2d{
            {{{Edge{Line2d{{x, y}, {x + size, y}}}, Edge{Line2d{{x + size, y}, {x + size, y + size}}}, Edge{Line2d{{x + size, y + size}, {x, y + size}}},
               Edge{Line2d{{x, y + size}, {x, y}}}}}}};
    };
    const auto circle = [](double x, double y, double radius) {
        return BRep2d{
            {{{Edge{Arc2d{{x, y}, radius, Angled::degrees(0), Angled::degrees(180)}},
               Edge{Arc2d{{x, y}, radius, Angled::degrees(180), Angled::degrees(180)}}}}}};
    };

    // Overlapping squares share a unit square, and each loses it.
    const BRep2d common = square(0, 0, 2).intersected(square(1, 1, 2));
    CHECK(common.loops.size() == 1);
    CHECK(common.closed(1e-9));
    CHECK(near(common.signedArea(), 1.0));
    CHECK(near(common.boundingBox(), Box2d{{1, 1}, {2, 2}}));
    const BRep2d notched = square(0, 0, 2).subtracted(square(1, 1, 2));
    CHECK(notched.loops.size() == 1);
    CHECK(notched.closed(1e-9));
    CHECK(notched.loops[0].edges.size() == 6);
    CHECK(near(notched.signedArea(), 3.0));

    // Apart: nothing in common, nothing taken away.
    CHECK(square(0, 0, 1).intersected(square(2, 0, 1)).loops.empty());
    CHECK(near(square(0, 0, 1).subtracted(square(2, 0, 1)).signedArea(), 1.0));

    // One inside the other: the inner is common; taking it away leaves a hole.
    CHECK(near(square(0, 0, 4).intersected(square(1, 1, 1)).signedArea(), 1.0));
    const BRep2d holed = square(0, 0, 4).subtracted(square(1, 1, 1));
    CHECK(holed.loops.size() == 2);
    CHECK(near(holed.signedArea(), 15.0));
    CHECK(square(1, 1, 1).subtracted(square(0, 0, 4)).loops.empty());

    // Shared sides: side by side squares share no area; the same square
    // intersected is itself, and taken from itself is nothing.
    CHECK(near(square(0, 0, 1).intersected(square(1, 0, 1)).signedArea(), 0.0));
    CHECK(near(square(0, 0, 2).subtracted(square(1, 0, 1)).signedArea(), 3.0));
    CHECK(near(square(0, 0, 1).subtracted(square(1, 0, 1)).signedArea(), 1.0));
    CHECK(near(square(0, 0, 1).intersected(square(0, 0, 1)).signedArea(), 1.0));
    CHECK(square(0, 0, 1).subtracted(square(0, 0, 1)).loops.empty());

    // A circle over a square's corner: a quarter is common, and the square
    // loses it, keeping the arc as an arc.
    const BRep2d bitten = square(0, 0, 2).subtracted(circle(2, 2, 1));
    CHECK(bitten.loops.size() == 1);
    CHECK(bitten.closed(1e-9));
    CHECK(near(bitten.signedArea(), 4 - 0.25 * pi));
    CHECK(std::ranges::any_of(bitten.loops[0].edges, [](const Edge& e) { return std::holds_alternative<Arc2d>(e); }));
    CHECK(near(square(0, 0, 2).intersected(circle(2, 2, 1)).signedArea(), 0.25 * pi));

    // A wide square cutting another in two, across its middle.
    const BRep2d halves = square(0, 0, 4).subtracted(BRep2d{{{{Edge{Line2d{{-1, 1.5}, {5, 1.5}}}, Edge{Line2d{{5, 1.5}, {5, 2.5}}},
                                                               Edge{Line2d{{5, 2.5}, {-1, 2.5}}}, Edge{Line2d{{-1, 2.5}, {-1, 1.5}}}}}}});
    CHECK(halves.loops.size() == 2);
    CHECK(near(halves.signedArea(), 12.0));
}

TEST_CASE("geometry: boundary representation offsets") {
    using Edge = BRep2d::Edge;
    using kicad::geometry::Line2d;
    const auto rectangle = [](double x, double y, double w, double h) {
        return BRep2d{{{{Edge{Line2d{{x, y}, {x + w, y}}}, Edge{Line2d{{x + w, y}, {x + w, y + h}}}, Edge{Line2d{{x + w, y + h}, {x, y + h}}},
                         Edge{Line2d{{x, y + h}, {x, y}}}}}}};
    };

    // Inflating rounds the corners: the square, four sides' worth of strip
    // and a whole disc at the corners.
    const BRep2d grown = rectangle(0, 0, 2, 2).inflated(0.5);
    CHECK(grown.loops.size() == 1);
    CHECK(grown.closed(1e-9));
    CHECK(near(grown.signedArea(), 4 + 4 * 2 * 0.5 + pi * 0.25));
    CHECK(near(grown.boundingBox(), Box2d{{-0.5, -0.5}, {2.5, 2.5}}));
    CHECK(std::ranges::count_if(grown.loops[0].edges, [](const Edge& e) { return std::holds_alternative<Arc2d>(e); }) >= 4);

    // Deflating keeps the corners sharp.
    const BRep2d shrunk = rectangle(0, 0, 2, 2).deflated(0.5);
    CHECK(shrunk.loops.size() == 1);
    CHECK(near(shrunk.signedArea(), 1.0));
    CHECK(near(shrunk.boundingBox(), Box2d{{0.5, 0.5}, {1.5, 1.5}}));
    CHECK(rectangle(0, 0, 2, 0.8).deflated(0.5).loops.empty());

    // A hole shrinks as the shape grows, and closes when it grows enough.
    BRep2d framed = rectangle(0, 0, 4, 4);
    framed.loops.push_back(rectangle(1, 1, 2, 2).loops[0].reversed());
    const BRep2d thicker = framed.inflated(0.5);
    CHECK(thicker.loops.size() == 2);
    CHECK(near(thicker.signedArea(), 16 + 4 * 4 * 0.5 + pi * 0.25 - 1));
    CHECK(framed.inflated(1.5).loops.size() == 1);
    CHECK(near(framed.deflated(0.25).signedArea(), 3.5 * 3.5 - (2.5 * 2.5 - (4 - pi) * 0.0625)));

    // Arcs move with their edges: a disc grows and shrinks as a disc.
    const BRep2d disc{{{{Edge{Arc2d{{0, 0}, 1, Angled::degrees(0), Angled::degrees(180)}}, Edge{Arc2d{{0, 0}, 1, Angled::degrees(180), Angled::degrees(180)}}}}}};
    CHECK(near(disc.inflated(0.5).signedArea(), pi * 2.25));
    CHECK(near(disc.deflated(0.5).signedArea(), pi * 0.25));
    CHECK(disc.deflated(1.5).loops.empty());

    // Opening cuts a narrow neck between two squares and rounds their
    // corners, leaving a small bump where the neck met each.
    const BRep2d dumbbell = rectangle(0, 0, 2, 2).united(rectangle(2, 0.8, 2, 0.4)).united(rectangle(4, 0, 2, 2));
    REQUIRE(dumbbell.loops.size() == 1);
    const BRep2d opened = dumbbell.opened(0.25);
    CHECK(opened.loops.size() == 2);
    CHECK(opened.closed(1e-9));
    CHECK(near(opened.loops[0].signedArea(), opened.loops[1].signedArea()));
    CHECK(opened.loops[0].signedArea() > 4 - (4 - pi) * 0.0625);
    CHECK(opened.loops[0].signedArea() < 4);

    // Nothing, or a distance of nothing, changes nothing.
    CHECK(BRep2d{}.inflated(1).loops.empty());
    CHECK(rectangle(0, 0, 1, 1).inflated(0) == rectangle(0, 0, 1, 1));
}

TEST_CASE("geometry: round boxes") {
    const RoundBox2d r{{{4, 2}, {0, 0}}, 0.5};
    CHECK(r.roundingRadius() == 0.5);
    CHECK((r.innerBox() == Box2d{{0.5, 0.5}, {3.5, 1.5}}));
    CHECK((r.boundingBox() == Box2d{{4, 2}, {0, 0}}));
    CHECK(near(r.area(), 8 - (4 - pi) * 0.25));
    CHECK(r.contains(Vector2d{2, 0}));
    CHECK(r.contains(Vector2d{0.2, 0.2}));
    CHECK(!r.contains(Vector2d{0.1, 0.1}));

    const auto outline = r.brep();
    CHECK(outline.loops[0].edges.size() == 8);
    CHECK(outline.closed(1e-12));
    CHECK(near(outline.signedArea(), r.area()));
    CHECK(near(outline.boundingBox(), Box2d{{0, 0}, {4, 2}}));

    // Too large a radius makes the short sides semicircles.
    const RoundBox2d stadium{{{0, 0}, {4, 2}}, 5};
    CHECK(stadium.roundingRadius() == 1);
    CHECK(stadium.brep().loops[0].edges.size() == 6);
    CHECK(near(stadium.brep().signedArea(), 4 + pi));
    const RoundBox2d square{{{0, 0}, {1, 1}}, 0};
    CHECK(square.brep().loops[0].edges.size() == 4);

    const kicad::geometry::RoundBox3d cube{{{0, 0, 0}, {2, 2, 2}}, 1};
    CHECK(cube.contains({1, 1, 1}));
    CHECK(!cube.contains({0.1, 0.1, 1}));
    CHECK(cube.contains({1, 0, 1}));
}

TEST_CASE("geometry: closed shapes as boundary representations") {
    const Box2d box{{3, 2}, {0, 0}};
    const auto boxOutline = box.brep();
    CHECK(boxOutline.loops[0].edges.size() == 4);
    CHECK(boxOutline.closed());
    CHECK(near(boxOutline.signedArea(), 6.0));
    CHECK(near(boxOutline.boundingBox(), Box2d{{0, 0}, {3, 2}}));

    const Circle2d circle{{1, 2}, 3};
    const auto circleOutline = circle.brep();
    CHECK(circleOutline.closed(1e-12));
    CHECK(near(circleOutline.signedArea(), circle.area()));
    CHECK(near(circleOutline.boundingBox(), circle.boundingBox()));

    const Ellipse2d ellipse{{0, 0}, {2, 1}, Angled::degrees(30)};
    const auto ellipseOutline = ellipse.brep();
    CHECK(ellipseOutline.closed(1e-12));
    CHECK(near(ellipseOutline.signedArea(), ellipse.area()));
    CHECK(near(ellipseOutline.boundingBox(), ellipse.boundingBox()));

    const kicad::geometry::Polygon2d triangle{{{0, 0}, {0, 2}, {2, 0}}};
    const auto triangleOutline = triangle.brep();
    CHECK(triangleOutline.loops[0].edges.size() == 3);
    CHECK(triangleOutline.closed());
    CHECK(near(triangleOutline.signedArea(), triangle.signedArea()));
    CHECK(kicad::geometry::Polygon2d{}.brep().loops[0].edges.empty());
}

TEST_CASE("geometry: strokes as boundary representations") {
    using kicad::geometry::Line2d;
    using kicad::geometry::Polygon2d;
    // A pen of width 2 along a segment of length 4 draws a 4 by 2 rectangle
    // and two half discs.
    const BRep2d capsule = Line2d{{0, 0}, {4, 0}}.strokeBrep(2);
    CHECK(capsule.closed(1e-12));
    CHECK(near(capsule.signedArea(), 8 + pi));
    CHECK(near(Line2d{{1, 1}, {1, 1}}.strokeBrep(2).signedArea(), pi));
    CHECK((Line2d{{0, 0}, {4, 0}}.strokeBrep(0).loops.empty()));

    const BRep2d ring = Circle2d{{0, 0}, 3}.strokeBrep(2);
    CHECK(ring.loops.size() == 2);
    CHECK(near(ring.signedArea(), pi * (16 - 4)));
    CHECK((Circle2d{{0, 0}, 1}.strokeBrep(4).loops.size() == 1));
    CHECK(near(Circle2d{{0, 0}, 1}.strokeBrep(4).signedArea(), 9 * pi));

    // A quarter arc of radius 3, swept either way: a quarter of the ring and
    // two half discs.
    const double quarter = pi * (16 - 4) / 4 + pi;
    const BRep2d bend = Arc2d{{0, 0}, 3, Angled::degrees(0), Angled::degrees(90)}.strokeBrep(2);
    CHECK(bend.closed(1e-12));
    CHECK(near(bend.signedArea(), quarter));
    CHECK(near(Arc2d{{0, 0}, 3, Angled::degrees(90), Angled::degrees(-90)}.strokeBrep(2).signedArea(), quarter));
    // Nearly a full turn, the caps overlap.
    const BRep2d almost = Arc2d{{0, 0}, 3, Angled::degrees(0), Angled::degrees(350)}.strokeBrep(2);
    CHECK(almost.closed(1e-9));
    CHECK(almost.signedArea() < pi * 12 + 1e-6);
    CHECK(almost.signedArea() > pi * 12 * 350 / 360);
    // Thicker than the radius, the stroke covers the centre: the half disc
    // of radius 3 and, below it, the lower halves of the end discs, which
    // overlap.
    const BRep2d fat = Arc2d{{0, 0}, 1, Angled::degrees(0), Angled::degrees(180)}.strokeBrep(4);
    CHECK(fat.closed(1e-9));
    CHECK(std::abs(fat.signedArea() - (4.5 * pi + 4 * pi - (4 * pi / 3 - std::sqrt(3.0)))) < 1e-6);

    const BRep2d frame = Box2d{{0, 0}, {4, 3}}.strokeBrep(2);
    CHECK(frame.loops.size() == 2);
    CHECK(near(frame.signedArea(), 6 * 5 - (4 - pi) - 2 * 1));
    CHECK((Box2d{{0, 0}, {4, 1}}.strokeBrep(2).loops.size() == 1));
    const BRep2d roundFrame = RoundBox2d{{{0, 0}, {6, 4}}, 2}.strokeBrep(2);
    CHECK(near(roundFrame.signedArea(), RoundBox2d{{{-1, -1}, {7, 5}}, 3}.area() - RoundBox2d{{{1, 1}, {5, 3}}, 1}.area()));

    // The triangle's sides as capsules, joined: the sides' rectangles, and
    // round corners making up one whole disc.
    const Polygon2d triangle{{{0, 0}, {4, 0}, {0, 3}}};
    const BRep2d outline = triangle.strokeBrep(0.5);
    CHECK(outline.loops.size() == 2);
    const double inner = 6 * std::pow(1 - 0.25 * 12 / 6 / 2, 2);  // the triangle shrunk by its inradius ratio
    CHECK(std::abs(outline.signedArea() - (12 * 0.25 + pi * 0.0625 + 6 - inner)) < 1e-6);

    // Curves without exact offsets come out close.
    const BRep2d ellipseRing = Ellipse2d{{0, 0}, {4, 3}, Angled::degrees(30)}.strokeBrep(0.5);
    CHECK(ellipseRing.loops.size() == 2);
    // A band along a curve has its length times its width as area.
    const double perimeter = 22.1034921607095;  // of the ellipse with radii 4 and 3
    CHECK(std::abs(ellipseRing.signedArea() - perimeter * 0.5) < 1e-4);
    const BRep2d halfEllipse = EllipseArc2d{{0, 0}, {4, 3}, Angled::degrees(0), Angled::degrees(0), Angled::degrees(180)}.strokeBrep(0.5);
    CHECK(halfEllipse.closed(1e-9));
    CHECK(std::abs(halfEllipse.signedArea() - (perimeter / 2 * 0.5 + pi * 0.0625)) < 1e-4);
    // A straight Bézier is a capsule.
    const BRep2d straight = Bezier2d{{0, 0}, {1, 0}, {3, 0}, {4, 0}}.strokeBrep(2);
    CHECK(straight.closed(1e-9));
    CHECK(near(straight.signedArea(), 8 + pi));
    // A stroked BRep takes in every edge.
    const BRep2d boxStroke = Box2d{{0, 0}, {4, 3}}.brep().stroked(2);
    CHECK(near(boxStroke.signedArea(), frame.signedArea()));
}

TEST_CASE("geometry: strokes trim where their sides fold") {
    // A Bézier bending back on itself far tighter than the pen.
    const Bezier2d hairpin{{0, 0}, {4, 0}, {4, 1}, {0, 1}};
    const BRep2d bent = hairpin.strokeBrep(2);
    CHECK(bent.closed(1e-9));
    std::vector<Vector2d> along;
    for (int i = 0; i <= 400; ++i) {
        along.push_back(hairpin.pointAt(i / 400.0));
    }
    const double expected = reachArea(along, 1, hairpin.boundingBox(), 0.01);
    CHECK(std::abs(bent.signedArea() - expected) < 0.01 * expected);
    // The result can be joined with other shapes.
    CHECK(near(bent.united(bent).signedArea(), bent.signedArea()));

    // An ellipse whose ends bend tighter than the pen, but which is wider
    // than it: the hole keeps only its unfolded part.
    const Ellipse2d ellipse{{0, 0}, {4, 1.5}, Angled::degrees(0)};
    const BRep2d ring = ellipse.strokeBrep(1.5);
    CHECK(ring.closed(1e-9));
    CHECK(ring.loops.size() == 2);
    along.clear();
    for (int i = 0; i <= 720; ++i) {
        along.push_back(ellipse.pointAt(Angled::degrees(i * 0.5)));
    }
    const double ringExpected = reachArea(along, 0.75, ellipse.boundingBox(), 0.01);
    CHECK(std::abs(ring.signedArea() - ringExpected) < 0.01 * ringExpected);

    // A loop crossing itself resolves to where it winds nonzero, turning
    // the usual way: a bow tie of two triangles, one of which turned the
    // other way.
    BRep2d eight;
    eight.loops.push_back(
        {{kicad::geometry::Line2d{{0, 0}, {1, 1}}, kicad::geometry::Line2d{{1, 1}, {1, 0}}, kicad::geometry::Line2d{{1, 0}, {0, 1}},
          kicad::geometry::Line2d{{0, 1}, {0, 0}}}});
    const BRep2d resolved = eight.simplified();
    CHECK(near(resolved.signedArea(), 0.5));
    for (const auto& loop : resolved.loops) {
        CHECK(loop.signedArea() > 0);
    }
}
