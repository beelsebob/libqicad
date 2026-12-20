/// @file
/// Circles, arcs, ellipses and Bézier curves.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

using qicad::geo::Angled;
using qicad::geo::Arc2d;
using qicad::geo::Bezier2d;
using qicad::geo::Box2d;
using qicad::geo::BRep2d;
using qicad::geo::Circle2d;
using qicad::geo::Ellipse2d;
using qicad::geo::EllipseArc2d;
using qicad::geo::Matrix3x3d;
using qicad::geo::OffsetCurve2d;
using qicad::geo::rotationMatrix;
using qicad::geo::RoundBox2d;
using qicad::geo::scaleMatrix;
using qicad::geo::translationMatrix;
using qicad::geo::Vector2d;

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
    // summed over columns of spacing `step` across `box`.
    double reachArea(const std::vector<Vector2d>& points, double h, const Box2d& box, double step) {
        // Each segment's reach is a capsule, which is convex, so it meets
        // each column in one span.  The spans of every segment in a column
        // are joined, and their length summed.
        const double left = box.min().x() - h;
        const long columns = static_cast<long>(std::ceil((box.max().x() + h - left) / step));
        std::vector<std::vector<std::pair<double, double>>> spans(static_cast<std::size_t>(columns));
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vector2d& a = points[i];
            const Vector2d& b = points[i + 1];
            const Vector2d d = b - a;
            const double length = d.magnitude();
            const Vector2d n = length > 0 ? Vector2d{-d.y(), d.x()} * (h / length) : Vector2d{0, 0};
            // The band swept by the segment, a convex quadrilateral.
            const Vector2d corners[] = {a + n, b + n, b - n, a - n};
            const long c0 = std::max(static_cast<long>(std::ceil((std::min(a.x(), b.x()) - h - left) / step - 0.5)), 0L);
            const long c1 = std::min(static_cast<long>(std::floor((std::max(a.x(), b.x()) + h - left) / step - 0.5)), columns - 1);
            for (long c = c0; c <= c1; ++c) {
                const double x = left + (static_cast<double>(c) + 0.5) * step;
                double low = std::numeric_limits<double>::max();
                double high = -low;
                for (const Vector2d& end : {a, b}) {
                    const double dx = x - end.x();
                    if (std::abs(dx) <= h) {
                        const double dy = std::sqrt(h * h - dx * dx);
                        low = std::min(low, end.y() - dy);
                        high = std::max(high, end.y() + dy);
                    }
                }
                for (int k = 0; k < 4; ++k) {
                    const Vector2d& p = corners[k];
                    const Vector2d& q = corners[(k + 1) % 4];
                    if ((p.x() <= x && x <= q.x()) || (q.x() <= x && x <= p.x())) {
                        // An edge along the column meets it at both ends.
                        const double y0 = p.x() == q.x() ? p.y() : p.y() + (q.y() - p.y()) * (x - p.x()) / (q.x() - p.x());
                        const double y1 = p.x() == q.x() ? q.y() : y0;
                        low = std::min({low, y0, y1});
                        high = std::max({high, y0, y1});
                    }
                }
                if (low <= high) {
                    spans[static_cast<std::size_t>(c)].emplace_back(low, high);
                }
            }
        }
        double total = 0;
        for (auto& column : spans) {
            if (column.empty()) {
                continue;
            }
            std::sort(column.begin(), column.end());
            auto [from, to] = column.front();
            for (const auto& [low, high] : column) {
                if (low > to) {
                    total += to - from;
                    from = low;
                    to = high;
                } else {
                    to = std::max(to, high);
                }
            }
            total += to - from;
        }
        return total * step;
    }

    // A curve from (1.28, 12.29) bulging out to x = 2.4965... and back to
    // (2.18, 8.86), its control points moved the same way from a line's,
    // so that it's a quadratic along x and its cubic coefficient there is
    // nothing but rounding.  Where the curve turns back in x is then lost
    // to cancellation by the textbook root of a quadratic.
    Bezier2d quadraticAlongX() {
        return {
            {1.2822877338143477, 12.292174377848387},
            {2.5044809187185817, 11.391080443062725},
            {2.8040124371595825, 10.248176039232678},
            {2.1808822891373505, 8.8634611663582472}};
    }

    // How far quadraticAlongX() reaches along x, and the height it does so.
    constexpr double quadraticReach = 2.4965108631;
    constexpr double quadraticReachHeight = 10.1835160981;

    // `curve` with x and y swapped, so that what it did along x it does
    // along y.
    Bezier2d turned(const Bezier2d& curve) {
        const auto swap = [](const Vector2d& p) {
            return Vector2d{p.y(), p.x()};
        };
        return {swap(curve.start), swap(curve.control1), swap(curve.control2), swap(curve.end)};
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
    const Circle2d placed = c.transformed(qicad::geo::RigidTransform{{10, 0}, Angled::degrees(90)});
    CHECK(near(placed.center, Vector2d{12, -1}));
    CHECK(placed.radius == 3);
    const Circle2d unturned = c.transformed(qicad::geo::RigidTransform{{10, 0}});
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
    CHECK(mirrored.start.unit() == qicad::geo::AngleUnit::Degrees);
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

    // A quadratic along one axis still has its box reach as far along it as
    // it does, however its cubic coefficient there rounds.
    const Bezier2d bulge = quadraticAlongX();
    CHECK(std::abs(bulge.boundingBox().max().x() - quadraticReach) < 1e-9);
    CHECK(std::abs(turned(bulge).boundingBox().max().y() - quadraticReach) < 1e-9);
    bool inside = true;
    for (int i = 0; i <= 1000; ++i) {
        const Vector2d p = bulge.pointAt(i / 1000.0);
        const Box2d box = bulge.boundingBox();
        inside = inside && p.x() >= box.min().x() - 1e-12 && p.x() <= box.max().x() + 1e-12 && p.y() >= box.min().y() - 1e-12 && p.y() <= box.max().y() + 1e-12;
    }
    CHECK(inside);
}

TEST_CASE("geometry: boundary representations") {
    using Edge = BRep2d::Edge;
    // A 4 x 2 rectangle with its right side bulged out by a half circle,
    // turning from x toward y, and a square hole turning the other way.
    BRep2d shape{{
        {{Edge{qicad::geo::Line2d{{0, 0}, {4, 0}}}, Edge{Arc2d{{4, 1}, 1, Angled::degrees(-90), Angled::degrees(180)}},
          Edge{qicad::geo::Line2d{{4, 2}, {0, 2}}}, Edge{qicad::geo::Line2d{{0, 2}, {0, 0}}}}},
        {{Edge{qicad::geo::Line2d{{1, 0.5}, {1, 1.5}}}, Edge{qicad::geo::Line2d{{1, 1.5}, {2, 1.5}}}, Edge{qicad::geo::Line2d{{2, 1.5}, {2, 0.5}}},
          Edge{qicad::geo::Line2d{{2, 0.5}, {1, 0.5}}}}},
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
    const BRep2d lens{{{{Edge{qicad::geo::Line2d{{3, 0}, {0, 0}}}, Edge{Bezier2d{{0, 0}, {0, 3}, {3, 3}, {3, 0}}}}}}};
    CHECK(lens.closed());
    CHECK(near(std::abs(lens.signedArea()), 5.4));
    CHECK(near(lens.boundingBox(), Box2d{{0, 0}, {3, 2.25}}));

    BRep2d open{{{{Edge{qicad::geo::Line2d{{0, 0}, {1, 0}}}}}}};
    CHECK(!open.closed());
    CHECK((BRep2d{}.boundingBox() == Box2d{}));
}

TEST_CASE("geometry: boundary representation unions") {
    using Edge = BRep2d::Edge;
    using qicad::geo::Line2d;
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

    // A circle whose halves meet at (2.5, 0), one ending a hair below the
    // other's start after rounding, against a piece of another circle whose
    // middle is level with that hair: the piece is still found inside.
    const BRep2d column = circle(0, 0, 1).united(circle(0, 1.5, 1));
    const BRep2d branched = column.united(circle(1.5, 0, 1));
    CHECK(branched.loops.size() == 1);
    CHECK(branched.closed(1e-9));
    CHECK(near(branched.signedArea(), 3 * pi - 2 * (2 * std::acos(0.75) - 0.75 * std::sqrt(1.75))));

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

    const auto floats = qicad::geo::BRep2f{}.united(qicad::geo::BRep2f{});
    CHECK(floats.loops.empty());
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

    const qicad::geo::RoundBox3d cube{{{0, 0, 0}, {2, 2, 2}}, 1};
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

    const qicad::geo::Polygon2d triangle{{{0, 0}, {0, 2}, {2, 0}}};
    const auto triangleOutline = triangle.brep();
    CHECK(triangleOutline.loops[0].edges.size() == 3);
    CHECK(triangleOutline.closed());
    CHECK(near(triangleOutline.signedArea(), triangle.signedArea()));
    CHECK(qicad::geo::Polygon2d{}.brep().loops[0].edges.empty());
}

TEST_CASE("geometry: strokes as boundary representations") {
    using qicad::geo::Line2d;
    using qicad::geo::Polygon2d;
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
        {{qicad::geo::Line2d{{0, 0}, {1, 1}}, qicad::geo::Line2d{{1, 1}, {1, 0}}, qicad::geo::Line2d{{1, 0}, {0, 1}}, qicad::geo::Line2d{{0, 1}, {0, 0}}}});
    const BRep2d resolved = eight.simplified();
    CHECK(near(resolved.signedArea(), 0.5));
    for (const auto& loop : resolved.loops) {
        CHECK(loop.signedArea() > 0);
    }

    // Far from the origin, where the tolerance is a fraction of a
    // nanometre, a loop with jogs a nanometre or two across, shorter than
    // the reach its sides are tested at, stays one closed loop: a step back
    // between two rising sides, and a step up then back along a side.
    const std::vector<Vector2d> jogged{{385.0, 20.0}, {387.625017, 20.0}, {387.633017, 20.0015}, {387.633017, 20.0014990},
                                       {390.0, 20.4}, {390.0, 29.0}, {390.0, 29.000002}, {389.999999, 29.000002},
                                       {389.999999, 30.0}, {385.0, 30.0}};
    BRep2d jogLoop;
    jogLoop.loops.emplace_back();
    for (std::size_t i = 0; i < jogged.size(); ++i) {
        jogLoop.loops.back().edges.emplace_back(qicad::geo::Line2d{jogged[i], jogged[(i + 1) % jogged.size()]});
    }
    const BRep2d unjogged = jogLoop.simplified();
    CHECK(unjogged.closed(1e-9));
    CHECK(unjogged.loops.size() == 1);
    CHECK(std::abs(unjogged.signedArea() - jogLoop.signedArea()) < 1e-6);
}

TEST_CASE("geometry: strokes of Béziers bending tighter than the pen") {
    // Each bends tighter than half the pen's width somewhere, so that one
    // side's offset folds, or stops and turns back.  The stroke is one
    // closed loop, the region within half the width of the curve.
    struct Case {
        const char* what;
        Bezier2d curve;
    };
    const Case cases[] = {
        {"a hook closing at the start, as the default font closes a brace", {{0, 0}, {1.5, 0}, {0, 10.75}, {0, 16}}},
        {"the same hook at the end", {{0, 16}, {0, 10.75}, {1.5, 0}, {0, 0}}},
        {"a fold reaching right up to the end", {{0, 0}, {0, -1.5}, {-1.5, -2}, {-2, -2}}},
        {"a tight turn partway along", {{0, 0}, {4, 0}, {4, 0.5}, {0, 0.5}}},
        {"a hook bending back on a long leg, as in the default font's R", {{7, 7.5}, {7, 10}, {2.33, 2.5}, {0, 0}}},
        {"a curve whose last control point is its end", {{0, 0}, {4, 4}, {8, 0}, {8, 0}}},
        {"a line drawn there, back and on again, as the default font draws a dot", {{0, 0}, {0, 1}, {0, 0}, {0, 1}}},
    };
    for (const auto& [what, curve] : cases) {
        const BRep2d stroke = curve.strokeBrep(2);
        std::vector<Vector2d> along;
        for (int i = 0; i <= 2000; ++i) {
            along.push_back(curve.pointAt(i / 2000.0));
        }
        const double expected = reachArea(along, 1, curve.boundingBox(), 0.01);
        if (!stroke.closed(1e-9) || stroke.loops.size() != 1 || std::abs(stroke.signedArea() - expected) > 0.001 * expected) {
            test::fail(__FILE__, __LINE__, std::string("the stroke of ") + what + " is not one closed loop round the points within reach");
        }
        // It can be joined with other shapes.
        CHECK(near(stroke.united(stroke).signedArea(), stroke.signedArea()));
    }
    // The line drawn back and forth is exactly the capsule round it.
    CHECK(near(cases[6].curve.strokeBrep(2).signedArea(), 2 + pi));
}

TEST_CASE("geometry: boundary representation intersections and differences") {
    using Edge = BRep2d::Edge;
    using qicad::geo::Line2d;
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

    // Two overlapping squares share a unit square, and each loses it.
    const BRep2d shared = square(0, 0, 2).intersected(square(1, 1, 2));
    CHECK(shared.loops.size() == 1);
    CHECK(shared.loops[0].edges.size() == 4);
    CHECK(shared.closed(1e-9));
    CHECK(near(shared.signedArea(), 1.0));
    CHECK(near(shared.boundingBox(), Box2d{{1, 1}, {2, 2}}));
    const BRep2d notched = square(0, 0, 2).subtracted(square(1, 1, 2));
    CHECK(notched.loops.size() == 1);
    CHECK(notched.loops[0].edges.size() == 6);
    CHECK(notched.closed(1e-9));
    CHECK(near(notched.signedArea(), 3.0));
    CHECK(near(notched.boundingBox(), Box2d{{0, 0}, {2, 2}}));

    // Apart, nothing is shared and nothing is taken away.
    CHECK(square(0, 0, 1).intersected(square(2, 0, 1)).loops.empty());
    CHECK(near(square(0, 0, 1).subtracted(square(2, 0, 1)).signedArea(), 1.0));

    // One inside the other: the inner is shared, and taking it from the
    // outer leaves a hole turning the other way, while taking the outer
    // from it leaves nothing.
    CHECK(near(square(0, 0, 4).intersected(square(1, 1, 1)).signedArea(), 1.0));
    CHECK(near(square(1, 1, 1).intersected(square(0, 0, 4)).signedArea(), 1.0));
    const BRep2d holed = square(0, 0, 4).subtracted(square(1, 1, 1));
    CHECK(holed.loops.size() == 2);
    CHECK(holed.closed(1e-9));
    CHECK(near(holed.signedArea(), 15.0));
    CHECK(std::ranges::count_if(holed.loops, [](const BRep2d::Loop& loop) { return near(loop.signedArea(), -1.0); }) == 1);
    CHECK(square(1, 1, 1).subtracted(square(0, 0, 4)).loops.empty());

    // Sharing only a side, the squares share no area and take none from
    // each other; sharing everything, they share all of it and leave
    // nothing.
    CHECK(square(0, 0, 1).intersected(square(1, 0, 1)).loops.empty());
    const BRep2d beside = square(0, 0, 1).subtracted(square(1, 0, 1));
    CHECK(beside.loops.size() == 1);
    CHECK(beside.closed(1e-9));
    CHECK(near(beside.signedArea(), 1.0));
    const BRep2d same = square(0, 0, 1).intersected(square(0, 0, 1));
    CHECK(same.loops.size() == 1);
    CHECK(near(same.signedArea(), 1.0));
    CHECK(square(0, 0, 1).subtracted(square(0, 0, 1)).loops.empty());

    // A circle over a square's corner keeps its arcs as arcs.
    const BRep2d corner = square(0, 0, 2).intersected(circle(2, 2, 1));
    CHECK(corner.loops.size() == 1);
    CHECK(corner.closed(1e-9));
    CHECK(near(corner.signedArea(), pi / 4));
    CHECK(std::ranges::any_of(corner.loops[0].edges, [](const Edge& e) { return std::holds_alternative<Arc2d>(e); }));
    const BRep2d bitten = square(0, 0, 2).subtracted(circle(2, 2, 1));
    CHECK(bitten.loops.size() == 1);
    CHECK(bitten.closed(1e-9));
    CHECK(near(bitten.signedArea(), 4 - pi / 4));
    CHECK(std::ranges::any_of(bitten.loops[0].edges, [](const Edge& e) { return std::holds_alternative<Arc2d>(e); }));

    // Two equal circles a radius apart share a lens.
    const double lensArea = 2 * pi / 3 - std::sqrt(3.0) / 2;
    CHECK(near(circle(0, 0, 1).intersected(circle(1, 0, 1)).signedArea(), lensArea));
    CHECK(near(circle(0, 0, 1).subtracted(circle(1, 0, 1)).signedArea(), pi - lensArea));

    // A square with a hole, and another square over the hole's corner: the
    // cut joins the hole.
    BRep2d framed = square(0, 0, 4);
    framed.loops.push_back(square(1, 1, 2).loops[0].reversed());
    CHECK(near(framed.intersected(square(0.5, 0.5, 1.5)).signedArea(), 1.25));
    const BRep2d cut = framed.subtracted(square(0.5, 0.5, 1.5));
    CHECK(cut.loops.size() == 2);
    CHECK(cut.closed(1e-9));
    CHECK(near(cut.signedArea(), 12 - 1.25));

    // A Bézier lens with a square across part of its flat side.
    const BRep2d lens{{{{Edge{Line2d{{0, 0}, {3, 0}}}, Edge{Bezier2d{{3, 0}, {3, 3}, {0, 3}, {0, 0}}}}}}};
    CHECK(lens.intersected(square(1, -1, 1)).loops.empty());
    CHECK(near(lens.subtracted(square(1, -1, 1)).signedArea(), 5.4));
    CHECK(near(lens.intersected(square(1, -0.5, 1)).signedArea(), 0.5));
    const BRep2d trimmed = lens.subtracted(square(1, -0.5, 1));
    CHECK(trimmed.loops.size() == 1);
    CHECK(trimmed.closed(1e-9));
    CHECK(near(trimmed.signedArea(), 4.9));

    // A shape bounded on one side by a curve that's a quadratic along x,
    // and a strip just short of where the curve reaches furthest, beyond
    // where the textbook roots put its turn: the strip is wholly outside
    // the region east of the curve.  Turned so the curve's a quadratic
    // along y, a bar just short of its top is wholly inside the region
    // south of it.
    const Bezier2d bulge = quadraticAlongX();
    const BRep2d east{
        {{{Edge{bulge}, Edge{Line2d{bulge.end, {3.5, bulge.end.y()}}}, Edge{Line2d{{3.5, bulge.end.y()}, {3.5, bulge.start.y()}}},
           Edge{Line2d{{3.5, bulge.start.y()}, bulge.start}}}}}};
    const BRep2d strip = RoundBox2d{{{2.3, quadraticReachHeight - 0.02}, {2.49, quadraticReachHeight + 0.02}}, 0}.brep();
    CHECK(east.intersected(strip).loops.empty());
    CHECK(strip.subtracted(east).closed(1e-9));
    CHECK(near(strip.subtracted(east).signedArea(), strip.signedArea()));
    CHECK(near(east.united(strip).signedArea(), east.signedArea() + strip.signedArea()));
    const Bezier2d arch = turned(bulge);
    const BRep2d south{
        {{{Edge{arch}, Edge{Line2d{arch.end, {arch.end.x(), 0}}}, Edge{Line2d{{arch.end.x(), 0}, {arch.start.x(), 0}}},
           Edge{Line2d{{arch.start.x(), 0}, arch.start}}}}}};
    const BRep2d bar = RoundBox2d{{{quadraticReachHeight - 0.02, 2.3}, {quadraticReachHeight + 0.02, 2.49}}, 0}.brep();
    CHECK(south.intersected(bar).closed(1e-9));
    CHECK(near(south.intersected(bar).signedArea(), bar.signedArea()));
    CHECK(bar.subtracted(south).loops.empty());
    CHECK(near(south.united(bar).signedArea(), south.signedArea()));

    CHECK(qicad::geo::BRep2f{}.intersected(qicad::geo::BRep2f{}).loops.empty());
    CHECK(qicad::geo::BRep2f{}.subtracted(qicad::geo::BRep2f{}).loops.empty());
}

TEST_CASE("geometry: unions and differences of many boundary representations") {
    using Edge = BRep2d::Edge;
    using qicad::geo::Line2d;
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

    // A row of squares, each over half the next, given in no order, makes
    // one bar, its sides' pieces joined back into one edge apiece.
    std::vector<BRep2d> row;
    for (int i = 0; i < 20; ++i) {
        row.push_back(square((i * 7) % 20, 0, 2));
    }
    const BRep2d bar = BRep2d::united(row);
    CHECK(bar.loops.size() == 1);
    CHECK(bar.loops[0].edges.size() == 4);
    CHECK(bar.closed(1e-9));
    CHECK(near(bar.signedArea(), 42.0));

    // Apart, each keeps its own loop.
    std::vector<BRep2d> apart;
    for (int i = 0; i < 10; ++i) {
        apart.push_back(square(3 * i, 0, 1));
    }
    CHECK(BRep2d::united(apart).loops.size() == 10);
    CHECK(near(BRep2d::united(apart).signedArea(), 10.0));

    // A grid of circles, each over its neighbours across and down but not
    // diagonally, leaves a hole among each four.
    std::vector<BRep2d> circles;
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 5; ++j) {
            circles.push_back(circle(1.5 * i, 1.5 * j, 1));
        }
    }
    const double lensArea = 2 * std::acos(0.75) - 0.75 * std::sqrt(1.75);
    const BRep2d grid = BRep2d::united(circles);
    CHECK(grid.loops.size() == 17);
    CHECK(grid.closed(1e-9));
    CHECK(near(grid.signedArea(), 25 * pi - 40 * lensArea));
    CHECK(std::ranges::count_if(grid.loops, [](const BRep2d::Loop& loop) { return loop.signedArea() < 0; }) == 16);
    CHECK(std::ranges::all_of(
        grid.loops, [](const BRep2d::Loop& loop) { return std::ranges::all_of(loop.edges, [](const Edge& e) { return std::holds_alternative<Arc2d>(e); }); }));
    // Uniting them one at a time comes to the same.
    BRep2d oneByOne;
    for (const BRep2d& c : circles) {
        oneByOne = oneByOne.united(c);
    }
    CHECK(oneByOne.loops.size() == 17);
    CHECK(oneByOne.closed(1e-9));
    CHECK(near(oneByOne.signedArea(), grid.signedArea()));

    // A shape turned the other way round is turned back, here to fill part
    // of another's hole.
    BRep2d framed = square(0, 0, 4);
    framed.loops.push_back(square(1, 1, 2).loops[0].reversed());
    BRep2d backward = square(1.5, 1.5, 1);
    backward.loops[0] = backward.loops[0].reversed();
    const BRep2d patched = BRep2d::united(std::vector<BRep2d>{framed, backward});
    CHECK(patched.loops.size() == 3);
    CHECK(near(patched.signedArea(), 16 - 4 + 1));

    // Taking several away takes their union: two overlapping circles leave
    // one hole and a third its own.
    const BRep2d plate = square(0, 0, 10);
    const std::vector<BRep2d> cutters{circle(3, 3, 1), circle(4, 3, 1), circle(7, 7, 1)};
    const BRep2d cut = plate.subtracted(cutters);
    const double pairLens = 2 * pi / 3 - std::sqrt(3.0) / 2;
    CHECK(cut.loops.size() == 3);
    CHECK(cut.closed(1e-9));
    CHECK(near(cut.signedArea(), 100 - (2 * pi - pairLens) - pi));
    CHECK(std::ranges::count_if(cut.loops, [](const BRep2d::Loop& loop) { return loop.signedArea() < 0; }) == 2);

    // One reaching past the edge notches it, and none leaves it whole.
    CHECK(near(plate.subtracted(std::vector<BRep2d>{square(-1, 4, 2)}).signedArea(), 98.0));
    CHECK(plate.subtracted(std::vector<BRep2d>{square(-1, 4, 2)}).loops.size() == 1);
    CHECK(near(plate.subtracted(std::vector<BRep2d>{}).signedArea(), 100.0));
    CHECK(BRep2d::united(std::vector<BRep2d>{}).loops.empty());
    CHECK(qicad::geo::BRep2f::united(std::vector<qicad::geo::BRep2f>{}).loops.empty());
}

TEST_CASE("geometry: expanded boundary representations") {
    using qicad::geo::Polygon2d;
    const BRep2d square = Box2d{{0, 0}, {2, 2}}.brep();

    // Growing rounds the corners; shrinking keeps them square.
    const BRep2d grown = square.expanded(1);
    CHECK(grown.loops.size() == 1);
    CHECK(grown.closed(1e-9));
    CHECK(near(grown.signedArea(), 12 + pi));
    CHECK(near(grown.boundingBox(), Box2d{{-1, -1}, {3, 3}}));
    const BRep2d shrunk = square.expanded(-0.5);
    CHECK(shrunk.loops.size() == 1);
    CHECK(shrunk.closed(1e-9));
    CHECK(near(shrunk.signedArea(), 1.0));
    CHECK(near(shrunk.boundingBox(), Box2d{{0.5, 0.5}, {1.5, 1.5}}));
    CHECK(square.expanded(-1.5).loops.empty());
    CHECK((square.expanded(0) == square));

    // Turning the other way, the shape is grown just the same.
    BRep2d backward = square;
    backward.loops[0] = backward.loops[0].reversed();
    CHECK(near(backward.expanded(1).signedArea(), 12 + pi));
    CHECK(near(backward.expanded(-0.5).signedArea(), 1.0));

    // An L: growing it fills in the inside corner square, and shrinking it
    // rounds that corner to the amount.
    const Polygon2d ell{{{0, 0}, {2, 0}, {2, 1}, {1, 1}, {1, 2}, {0, 2}}};
    const BRep2d fat = ell.expandedBrep(0.5);
    CHECK(fat.loops.size() == 1);
    CHECK(fat.closed(1e-9));
    CHECK(near(fat.signedArea(), 3 + 8 * 0.5 + 5 * pi / 16 - 0.25));
    const BRep2d thin = ell.expandedBrep(-0.25);
    CHECK(thin.loops.size() == 1);
    CHECK(thin.closed(1e-9));
    CHECK(near(thin.signedArea(), 1.25 + 0.0625 * (1 - pi / 4)));
    CHECK(std::ranges::any_of(thin.loops[0].edges, [](const BRep2d::Edge& e) { return std::holds_alternative<Arc2d>(e); }));

    // A frame: growing it shrinks the hole, square, until it's gone.
    BRep2d frame = Box2d{{0, 0}, {4, 4}}.brep();
    frame.loops.push_back(Box2d{{1, 1}, {3, 3}}.brep().loops[0].reversed());
    const BRep2d thicker = frame.expanded(0.5);
    CHECK(thicker.loops.size() == 2);
    CHECK(thicker.closed(1e-9));
    CHECK(near(thicker.signedArea(), 24 + pi / 4 - 1));
    const BRep2d filled = frame.expanded(1.5);
    CHECK(filled.loops.size() == 1);
    CHECK(near(filled.signedArea(), 40 + 2.25 * pi));
    const BRep2d thinner = frame.expanded(-0.25);
    CHECK(thinner.loops.size() == 2);
    CHECK(near(thinner.signedArea(), 3.5 * 3.5 - (2.5 * 2.5 - (4 - pi) * 0.0625)));
}

TEST_CASE("geometry: shapes shrunk by more than half their width vanish") {
    // A pen much wider than the shape strokes its boundary into one that
    // need not cover it, so this does not rest on the stroke.
    const BRep2d thin = Box2d{{0, 0}, {0.2, 0.5}}.brep();
    CHECK(thin.expanded(-0.75).loops.empty());
    CHECK(thin.expanded(-0.1).loops.empty());
    CHECK(thin.expanded(-0.75, BRep2d::Join::square).loops.empty());
    // A track's stroke, half a millimetre wide.
    const BRep2d track = BRep2d::stroke(qicad::geo::Line2d{{0, 0}, {1, 0}}, 0.5);
    CHECK(track.expanded(-0.75).loops.empty());
    CHECK(track.expanded(-0.25).loops.empty());
    CHECK(!track.expanded(-0.2).loops.empty());
}

TEST_CASE("geometry: expanded shapes") {
    using qicad::geo::Line2d;
    using qicad::geo::Polygon2d;

    CHECK(near(Circle2d{{1, 2}, 2}.expandedBrep(1).signedArea(), 9 * pi));
    CHECK(near(Circle2d{{1, 2}, 2}.expandedBrep(-1).signedArea(), pi));
    CHECK((Circle2d{{1, 2}, 2}.expandedBrep(-2).loops.empty()));

    // A box grown has rounded corners, a box shrunk square ones, both
    // matching the general BRep::expanded().
    const Box2d box{{4, 2}, {0, 0}};
    CHECK(near(box.expandedBrep(1).signedArea(), 20 + pi));
    CHECK(near(box.expandedBrep(1).signedArea(), box.brep().expanded(1).signedArea()));
    CHECK(near(box.expandedBrep(-0.5).signedArea(), 3.0));
    CHECK(near(box.expandedBrep(-0.5).boundingBox(), Box2d{{0.5, 0.5}, {3.5, 1.5}}));
    CHECK(box.expandedBrep(-1).loops.empty());

    // A rounded box keeps its corners' centres.
    const RoundBox2d rounded{{{0, 0}, {6, 4}}, 2};
    CHECK(near(rounded.expandedBrep(1).signedArea(), 48 - (4 - pi) * 9));
    CHECK(near(rounded.expandedBrep(-1).signedArea(), 4 + pi));
    CHECK(near(rounded.expandedBrep(-1).signedArea(), rounded.brep().expanded(-1).signedArea()));
    CHECK(rounded.expandedBrep(-2).loops.empty());
    CHECK(near(RoundBox2d{{{0, 0}, {6, 4}}, 0.5}.expandedBrep(-1).signedArea(), 8.0));

    // A convex shape grown by r gains its perimeter times r and a disc of
    // radius r, either way round.
    const Polygon2d triangle{{{0, 0}, {4, 0}, {0, 3}}};
    CHECK(near(triangle.expandedBrep(0.5).signedArea(), 6 + 12 * 0.5 + pi * 0.25));
    const Polygon2d backward{{{0, 3}, {4, 0}, {0, 0}}};
    CHECK(near(backward.expandedBrep(0.5).signedArea(), 6 + 12 * 0.5 + pi * 0.25));

    // An ellipse's offsets are close, and shrinking one bending gently
    // enough loses its perimeter times r and gains the disc back.
    const Ellipse2d ellipse{{1, -1}, {4, 3}, Angled::degrees(30)};
    double perimeter = 0;
    const int steps = 20000;
    for (int i = 0; i < steps; ++i) {
        const double t = 2 * pi * (i + 0.5) / steps;
        perimeter += std::hypot(4 * std::sin(t), 3 * std::cos(t)) * 2 * pi / steps;
    }
    const BRep2d outer = ellipse.expandedBrep(0.5);
    CHECK(outer.loops.size() == 1);
    CHECK(outer.closed(1e-9));
    CHECK(std::abs(outer.signedArea() - (12 * pi + perimeter * 0.5 + pi * 0.25)) < 1e-5 * outer.signedArea());
    const BRep2d inner = ellipse.expandedBrep(-0.5);
    CHECK(inner.loops.size() == 1);
    CHECK(inner.closed(1e-9));
    CHECK(std::abs(inner.signedArea() - (12 * pi - perimeter * 0.5 + pi * 0.25)) < 1e-5 * inner.signedArea());

    // A curve has no inside, so it grows into its stroke and no further.
    CHECK(near(Line2d{{0, 0}, {4, 0}}.expandedBrep(1).signedArea(), 8 + pi));
    CHECK((Line2d{{0, 0}, {4, 0}}.expandedBrep(0).loops.empty()));
    CHECK((Line2d{{0, 0}, {4, 0}}.expandedBrep(-1).loops.empty()));
    const Arc2d arc{{0, 0}, 3, Angled::degrees(0), Angled::degrees(90)};
    CHECK((arc.expandedBrep(1) == arc.strokeBrep(2)));
    const EllipseArc2d halfEllipse{{0, 0}, {4, 3}, Angled::degrees(0), Angled::degrees(0), Angled::degrees(180)};
    CHECK((halfEllipse.expandedBrep(0.25) == halfEllipse.strokeBrep(0.5)));
    const Bezier2d curve{{0, 0}, {1, 1}, {3, 1}, {4, 0}};
    CHECK((curve.expandedBrep(0.25) == curve.strokeBrep(0.5)));
}

namespace {

    double distanceToLine(const Vector2d& point, const qicad::geo::Line2d& line) {
        const Vector2d along = line.end - line.start;
        const double length2 = along.x() * along.x() + along.y() * along.y();
        const double t = length2 > 0 ? std::clamp(((point - line.start).x() * along.x() + (point - line.start).y() * along.y()) / length2, 0.0, 1.0) : 0.0;
        return (point - (line.start + along * t)).magnitude();
    }

    // How far the farthest of many points along `edge` lies from the lines
    // of `flat`, which must all be lines.
    double straying(const BRep2d::Edge& edge, const BRep2d& flat) {
        double out = 0;
        for (int i = 0; i <= 2000; ++i) {
            const double s = i / 2000.0;
            const Vector2d point = std::visit(
                [&](const auto& e) -> Vector2d {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, qicad::geo::Line2d>) {
                        return e.start + (e.end - e.start) * s;
                    } else if constexpr (std::is_same_v<E, Bezier2d> || std::is_same_v<E, qicad::geo::OffsetCurve2d>) {
                        return e.pointAt(s);
                    } else {
                        return e.pointAt(e.start + e.sweep * s);
                    }
                },
                edge);
            double nearest = std::numeric_limits<double>::max();
            for (const auto& loop : flat.loops) {
                for (const auto& line : loop.edges) {
                    nearest = std::min(nearest, distanceToLine(point, std::get<qicad::geo::Line2d>(line)));
                }
            }
            out = std::max(out, nearest);
        }
        return out;
    }

    bool allLines(const BRep2d& shape) {
        return std::ranges::all_of(shape.loops, [](const BRep2d::Loop& loop) {
            return std::ranges::all_of(loop.edges, [](const BRep2d::Edge& edge) { return std::holds_alternative<qicad::geo::Line2d>(edge); });
        });
    }

}  // namespace

TEST_CASE("geometry: flattened boundary representations") {
    // Every curve within the tolerance of its lines, which meet end to end.
    const std::vector<BRep2d::Edge> curves = {
        Arc2d{{1, 2}, 10, Angled::degrees(15), Angled::degrees(300)},
        Arc2d{{0, 0}, 3, Angled::degrees(90), Angled::degrees(-120)},
        EllipseArc2d{{0, 0}, {4, 3}, Angled::degrees(30), Angled::degrees(0), Angled::degrees(180)},
        Bezier2d{{0, 0}, {1, 5}, {3, -5}, {4, 0}},
    };
    for (const double tolerance : {0.005, 0.05}) {
        for (const auto& curve : curves) {
            const BRep2d flat = BRep2d{{{{curve}}}}.flattened(tolerance);
            REQUIRE(flat.loops.size() == 1);
            CHECK(allLines(flat));
            CHECK(flat.loops[0].edges.size() > 1);
            CHECK(straying(curve, flat) <= tolerance * (1 + 1e-9));
            CHECK(near(BRep2d::startPoint(flat.loops[0].edges.front()), BRep2d::startPoint(curve)));
            CHECK(near(BRep2d::endPoint(flat.loops[0].edges.back()), BRep2d::endPoint(curve)));
            for (std::size_t i = 1; i < flat.loops[0].edges.size(); ++i) {
                CHECK(near(BRep2d::endPoint(flat.loops[0].edges[i - 1]), BRep2d::startPoint(flat.loops[0].edges[i])));
            }
        }
    }
    // A looser tolerance needs fewer lines.
    const BRep2d circle = Circle2d{{0, 0}, 10}.brep();
    CHECK(circle.flattened(0.05).loops[0].edges.size() < circle.flattened(0.005).loops[0].edges.size());
    // Lines are kept, and no tolerance flattens nothing.
    const BRep2d square = Box2d{{0, 0}, {2, 2}}.brep();
    CHECK((square.flattened(0.005) == square));
    CHECK((circle.flattened(0) == circle));
    // A circle smaller than the tolerance keeps some area.
    const BRep2d tiny = Circle2d{{0, 0}, 0.001}.brep().flattened(0.005);
    CHECK(tiny.loops[0].edges.size() >= 3);
    CHECK(tiny.signedArea() > 0);
}

TEST_CASE("geometry: distances to lines and circular arcs") {
    // The right half of the unit circle, from the bottom up, and the same
    // run the other way: a point toward it from the centre is its radius
    // less away, and one beyond an end, round either way, is that far from
    // the nearer end.  It crosses the direction 0, where angles wrap.
    for (const Arc2d& arc : {Arc2d{{0, 0}, 1, Angled::degrees(270), Angled::degrees(180)}, Arc2d{{0, 0}, 1, Angled::degrees(90), Angled::degrees(-180)}}) {
        const BRep2d shape{{BRep2d::Loop{{arc}}}};
        CHECK(near(shape.distanceTo({2, 0.1}), std::hypot(2, 0.1) - 1));
        CHECK(near(shape.distanceTo({0.3, -0.4}), 0.5));
        CHECK(near(shape.distanceTo({-1, 2}), std::sqrt(2.0)));
        CHECK(near(shape.distanceTo({-1, -2}), std::sqrt(2.0)));
        // Halfway round from the middle, as far from either end.
        CHECK(near(shape.distanceTo({-2, 0}), std::sqrt(5.0)));
        CHECK(near(shape.distanceTo({0, 0}), 1));
    }
    // A line: across from it, or beyond an end, from that end.
    const BRep2d line{{BRep2d::Loop{{qicad::geo::Line2d{{0, 0}, {4, 0}}}}}};
    CHECK(near(line.distanceTo({1, 3}), 3));
    CHECK(near(line.distanceTo({7, -4}), 5));
    CHECK(near(line.distanceTo({-3, 4}), 5));
}

TEST_CASE("geometry: shapes of circular arcs meet when they touch, and not a hair apart") {
    // Within the tolerance their size gives them (a few nanometres at most
    // here), and a tenth of a micrometre apart.
    const auto disk = [](double x, double y, double r) { return Circle2d{{x, y}, r}.brep(); };
    // Disks touching outside, overlapping, and apart.
    CHECK(disk(0, 0, 1).meets(disk(2, 0, 1)));
    CHECK(disk(0, 0, 1).meets(disk(2 + 1e-10, 0, 1)));
    CHECK(!disk(0, 0, 1).meets(disk(2 + 1e-7, 0, 1)));
    CHECK(disk(0, 0, 1).meets(disk(1.5, 0.5, 1)));
    CHECK(!disk(0, 0, 1).meets(disk(1.5, 1.5, 0.5)));
    // A disk in a ring's hole, touching it from inside or not; and one
    // about the same centre, its edge along the hole's or inside it.
    const BRep2d ring = disk(0, 0, 3).subtracted(disk(0, 0, 2));
    CHECK(ring.meets(disk(1, 0, 1)));
    CHECK(!ring.meets(disk(1 - 1e-7, 0, 1)));
    CHECK(ring.meets(disk(0, 0, 2)));
    CHECK(!ring.meets(disk(0, 0, 2 - 1e-7)));
    CHECK(!disk(0, 0, 2 - 1e-7).meets(ring));
    // A square's side against a disk, and a corner of a rounded box.
    const BRep2d square = Box2d{{1, -0.5}, {2, 0.5}}.brep();
    CHECK(square.meets(disk(0, 0, 1)));
    CHECK(!square.meets(disk(0, 0, 1 - 1e-7)));
    const BRep2d rounded = RoundBox2d{{{0, 0}, {2, 2}}, 0.5}.brep();
    const double corner = 1.5 + 0.5 / std::sqrt(2.0);  // the corner arc's point toward (3, 3)
    CHECK(rounded.meets(disk(corner + 1 / std::sqrt(2.0), corner + 1 / std::sqrt(2.0), 1)));
    CHECK(!rounded.meets(disk(corner + 1 / std::sqrt(2.0) + 1e-7, corner + 1 / std::sqrt(2.0) + 1e-7, 1)));
}

TEST_CASE("geometry: windings round circles and rounded corners") {
    // Inside or out by distance, the ray from each point crossing the arcs
    // at one height or another, level with a circle's top or bottom among
    // them, but for points within a hair of an edge.
    const Vector2d center{0.3, -0.2};
    const BRep2d circle = Circle2d{center, 1}.brep();
    const BRep2d rounded = RoundBox2d{{{-1, -1}, {1, 1}}, 0.4}.brep().subtracted(Circle2d{{0, 0}, 0.3}.brep());
    const auto inRounded = [](const Vector2d& p) {
        const double x = std::max(std::abs(p.x()) - 0.6, 0.0);
        const double y = std::max(std::abs(p.y()) - 0.6, 0.0);
        return std::abs(p.x()) < 1 && std::abs(p.y()) < 1 && std::hypot(x, y) < 0.4 && p.magnitude() > 0.3;
    };
    const auto edgeOfRounded = [](const Vector2d& p) {
        const double x = std::max(std::abs(p.x()) - 0.6, 0.0);
        const double y = std::max(std::abs(p.y()) - 0.6, 0.0);
        const double box = std::abs(p.x()) <= 0.6 || std::abs(p.y()) <= 0.6 ? std::min(std::abs(1 - std::abs(p.x())), std::abs(1 - std::abs(p.y())))
                                                                                    : std::abs(std::hypot(x, y) - 0.4);
        return std::min(box, std::abs(p.magnitude() - 0.3)) < 1e-9;
    };
    int checked = 0;
    for (int i = -60; i <= 60; ++i) {
        for (int j = -60; j <= 60; ++j) {
            const Vector2d p{i / 40.0, j / 40.0};
            if (std::abs((p - center).magnitude() - 1) > 1e-9) {
                CHECK((circle.windingAt(p) != 0) == ((p - center).magnitude() < 1));
                ++checked;
            }
            if (!edgeOfRounded(p)) {
                CHECK((rounded.windingAt(p) != 0) == inRounded(p));
            }
        }
    }
    CHECK(checked > 14000);
    // Level with the circle's top and bottom: outside, beside them, but
    // inside just below the top and above the bottom.
    for (const double side : {-1.0, 1.0}) {
        CHECK(circle.windingAt({center.x() - 2, center.y() + side}) == 0);
        CHECK(circle.windingAt({center.x() + 2, center.y() + side}) == 0);
        CHECK(circle.windingAt({center.x(), center.y() + side * (1 - 1e-6)}) != 0);
        CHECK(circle.windingAt({center.x() - 2, center.y() + side * (1 - 1e-6)}) == 0);
    }
}

TEST_CASE("geometry: windings and distances found together are those found alone") {
    // A rounded box with a hole and an island in it, and a grid of points
    // in and round it, some on its edges: what windingsAt() and beyond()
    // give each is what windingAt() and distanceTo() give it.
    const BRep2d shape = RoundBox2d{{{-1, -1}, {1, 1}}, 0.4}
                             .brep()
                             .subtracted(Circle2d{{0, 0}, 0.5}.brep())
                             .united(Circle2d{{0, 0}, 0.2}.brep())
                             .united(Box2d{{1.5, -0.25}, {2, 0.25}}.brep());
    std::vector<Vector2d> points;
    for (int i = -50; i <= 50; ++i) {
        for (int j = -30; j <= 30; ++j) {
            points.emplace_back(i / 20.0, j / 20.0);
        }
    }
    const std::vector<int> windings = shape.windingsAt(points);
    REQUIRE(windings.size() == points.size());
    for (const double distance : {0.0, 1e-12, 0.05, 0.3}) {
        const std::vector<bool> clear = shape.beyond(points, distance);
        REQUIRE(clear.size() == points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            CHECK(clear[i] == (shape.distanceTo(points[i]) > distance));
        }
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        CHECK(windings[i] == shape.windingAt(points[i]));
    }
    CHECK(BRep2d{}.windingsAt(points) == std::vector<int>(points.size(), 0));
}

TEST_CASE("geometry: windings, components and fractured shapes") {
    const BRep2d plate = Box2d{{0, 0}, {10, 10}}.brep().subtracted(Box2d{{2, 2}, {4, 4}}.brep()).subtracted(Circle2d{{7, 7}, 1}.brep());
    const BRep2d shape = plate.united(Box2d{{20, 0}, {22, 2}}.brep());
    CHECK(shape.windingAt({1, 1}) != 0);
    CHECK(shape.windingAt({3, 3}) == 0);
    CHECK(shape.windingAt({7, 7}) == 0);
    CHECK(shape.windingAt({21, 1}) != 0);
    CHECK(shape.windingAt({15, 5}) == 0);

    // Each outer loop with the holes inside it.
    const auto parts = shape.components();
    REQUIRE(parts.size() == 2);
    const auto& holed = parts[0].loops.size() == 3 ? parts[0] : parts[1];
    const auto& plain = parts[0].loops.size() == 3 ? parts[1] : parts[0];
    CHECK(holed.loops.size() == 3);
    CHECK(plain.loops.size() == 1);
    CHECK(near(holed.signedArea(), 100 - 4 - pi));
    CHECK(near(plain.signedArea(), 4));
    // A hole goes in the smallest outer loop round it: an island in a hole,
    // holding a hole of its own, keeps that one, and the outer loop the
    // hole the island sits in.
    const BRep2d nested = Box2d{{0, 0}, {10, 10}}.brep().subtracted(Box2d{{2, 2}, {8, 8}}.brep()).united(
        Box2d{{3, 3}, {7, 7}}.brep().subtracted(Box2d{{4, 4}, {6, 6}}.brep()));
    const auto rings = nested.components();
    REQUIRE(rings.size() == 2);
    CHECK((rings[0].loops.size() == 2 && rings[1].loops.size() == 2));
    const auto& outer = rings[0].signedArea() > rings[1].signedArea() ? rings[0] : rings[1];
    const auto& island = rings[0].signedArea() > rings[1].signedArea() ? rings[1] : rings[0];
    CHECK(near(outer.signedArea(), 100 - 36));
    CHECK(near(island.signedArea(), 16 - 4));

    // One loop for each part, the holes bridged in, with the same area and
    // the circle still made of arcs.
    const BRep2d fractured = shape.fractured();
    REQUIRE(fractured.loops.size() == 2);
    CHECK(fractured.closed(1e-9));
    CHECK(std::abs(fractured.signedArea() - shape.signedArea()) < 1e-9);
    CHECK(std::ranges::any_of(fractured.loops, [](const BRep2d::Loop& loop) {
        return std::ranges::any_of(loop.edges, [](const BRep2d::Edge& edge) { return std::holds_alternative<Arc2d>(edge); });
    }));
    const BRep2d resolved = fractured.simplified();
    CHECK(std::abs(resolved.signedArea() - shape.signedArea()) < 1e-9);
    CHECK(resolved.windingAt({3, 3}) == 0);
    CHECK(resolved.windingAt({7, 7}) == 0);
    CHECK(resolved.windingAt({1, 1}) != 0);
    // A shape without holes is unchanged.
    CHECK((Box2d{{0, 0}, {2, 2}}.brep().fractured().loops.size() == 1));
}

TEST_CASE("geometry: simplifying keeps loops whole round pieces shorter than the tolerance") {
    // A rounded square whose first edge is a sliver of a corner arc, and
    // whose line before the rest of that arc stops short of it.
    const BRep2d rounded = Box2d{{0, 0}, {2, 2}}.brep().expanded(0.5);
    REQUIRE(rounded.loops.size() == 1);
    auto edges = rounded.loops[0].edges;
    const auto arc = std::ranges::find_if(edges, [](const BRep2d::Edge& edge) { return std::holds_alternative<Arc2d>(edge); });
    REQUIRE(arc != edges.end());
    const Arc2d whole = std::get<Arc2d>(*arc);
    const Angled sliver = whole.sweep * (1e-7 / std::abs(whole.sweep.radians()));
    const Arc2d head{whole.center, whole.radius, whole.start, sliver};
    const Arc2d rest{whole.center, whole.radius, whole.start + sliver, whole.sweep - sliver};
    const std::size_t at = static_cast<std::size_t>(arc - edges.begin());
    std::vector<BRep2d::Edge> loop{head, rest};
    for (std::size_t i = 1; i < edges.size(); ++i) {
        loop.push_back(edges[(at + i) % edges.size()]);
    }
    std::get<qicad::geo::Line2d>(loop.back()).end -= Vector2d{1e-7, 1e-7};
    const BRep2d split{{{loop}}};

    const BRep2d simplified = split.simplified(5e-6);
    REQUIRE(simplified.loops.size() == 1);
    CHECK(simplified.closed(1e-12));
    CHECK(std::abs(simplified.signedArea() - rounded.signedArea()) < 1e-6);
    // So it combines at a finer tolerance with nothing left open.
    const BRep2d corner = simplified.intersected(Box2d{{1, 1}, {5, 5}}.brep());
    REQUIRE(corner.loops.size() == 1);
    CHECK(corner.closed(1e-12));
    CHECK(std::abs(corner.signedArea() - (2.25 - 0.25 * (1 - pi / 4))) < 1e-6);
}

TEST_CASE("geometry: simplifying keeps loops whole round jogs turning back a little more than the tolerance") {
    const auto line = [](double x0, double y0, double x1, double y1) { return BRep2d::Edge{qicad::geo::Line2d{{x0, y0}, {x1, y1}}}; };
    // A cached fill's square whose bottom side jogs 15 nm on, then 5.4 nm
    // back steeply, every point of that within 5 nm of the step on: so the
    // step back is dropped as running along it, and the sides either side
    // of it end further apart than the tolerance.
    const double tolerance = 5e-6;
    BRep2d jogged;
    jogged.loops.push_back(BRep2d::Loop{{line(60, 52, 61, 52), line(61, 52, 61 + 1.5e-5, 52), line(61 + 1.5e-5, 52, 61 + 1.2e-5, 52 - 4.5e-6),
                                         line(61 + 1.2e-5, 52 - 4.5e-6, 62, 52 - 4.5e-6), line(62, 52 - 4.5e-6, 62, 53), line(62, 53, 60, 53),
                                         line(60, 53, 60, 52)}});
    const BRep2d simplified = jogged.simplified(tolerance);
    REQUIRE(simplified.loops.size() == 1);
    CHECK(simplified.closed(1e-12));
    CHECK(std::abs(simplified.signedArea() - jogged.signedArea()) < 1e-9);
}

TEST_CASE("geometry: shapes meeting at shallow angles combine into closed loops") {
    const auto arc = [](double x, double y, double r, double start, double sweep) {
        return BRep2d::Edge{Arc2d{{x, y}, r, Angled::radians(start), Angled::radians(sweep)}};
    };
    const auto shape = [](std::vector<std::vector<BRep2d::Edge>> loops) {
        BRep2d out;
        for (auto& edges : loops) {
            out.loops.push_back(BRep2d::Loop{std::move(edges)});
        }
        return out;
    };
    // Arcs' ends are left where they fall, a fraction of the tolerance from
    // the next edge's start, so far from the origin the area summed about it
    // is out by that gap times the distance.
    const auto check = [](const BRep2d& combined, double area) {
        CHECK(combined.closed(1e-6));
        CHECK(std::abs(combined.signedArea() - area) < 1e-4);
    };

    // Round caps of two strokes of a zero-length track, a micrometre apart,
    // crossing where one has a vertex: a piece leaving the crossing lies
    // within the tolerance of the other circle at its middle, but not all
    // along.
    const double r = 0.124;
    const double tolerance = 4.25e-7;
    const BRep2d cap = shape({{arc(456.14027212652059, 101.75258647825767, 0.248, 5.4977786287545314, 8.5150273650347892e-06),
                               arc(456.22795262077636, 101.66490449078553, r, 5.4977956588089931, 6.283168277125152)}});
    const BRep2d disk = shape({{arc(456.22795336738767, 101.66490523739051, r, 0, 2 * pi)}});
    check(cap.united(disk, tolerance), pi * r * r);
    // The same with the crossing a micrometre from where the circle's last
    // piece leaves the other's boundary.
    const BRep2d cap2 = shape({{arc(454.19572851896658, 100.37372783277058, 0.248, 3.9269847701845029, 6.0468022558397143e-06),
                                arc(454.1080467479099, 100.28604712209622, r, 3.9269968637888204, 6.2831732069116288)}});
    const BRep2d disk2 = shape({{arc(454.10804727809938, 100.2860465919035, r, 0, 2 * pi)}});
    check(cap2.united(disk2, 4.2303655974389929e-07), pi * r * r);

    // A stroke's cap crossing another's side 0.1 mm from an end, at 2
    // degrees, where the chords sampling them cross off the end.
    const BRep2d bent = shape({{arc(208.18993399999999, 125.382381, 0.524, 5.4870998218836142, 0.010686743784065658),
                                arc(208.4727765489591, 125.09953812400997, r, 5.4977865656676803, pi),
                                arc(208.18993399999999, 125.382381, 0.276, 5.4977865656676803, -0.010686743784065658),
                                arc(208.46973778607261, 125.09653166678507, r, 8.6286924754734073, pi)}});
    const BRep2d swept = shape({{arc(208.12218899999999, 125.382381, 0.574, 3.6653402636526677, 1.9295507462201495),
                                 arc(208.46973778607264, 125.09653166678507, r, 5.5948910098728177, pi),
                                 arc(208.12218899999999, 125.382381, 0.326, 5.5948910098728177, -1.9295507462201495),
                                 arc(207.73251106036778, 125.15732300000001, r, 6.8069329172424613, pi)}});
    const BRep2d both = bent.united(swept, 1.9427088699206626e-07);
    CHECK(both.closed(1e-6));
    CHECK(both.signedArea() > swept.signedArea());
    CHECK(both.signedArea() < swept.signedArea() + bent.signedArea());

    // A stroke's cap running 2 degrees across the end of another's side,
    // and the ends where two strokes meet half a micrometre apart.
    const BRep2d track = shape({{BRep2d::Edge{qicad::geo::Line2d{{361.52630900000003, 88.577010000000001}, {361.78992298576753, 88.577010000000001}}},
                                 arc(361.78992298576753, 88.701009999999997, r, -pi / 2, pi),
                                 BRep2d::Edge{qicad::geo::Line2d{{361.78992298576753, 88.825009999999992}, {361.52630900000003, 88.825009999999992}}},
                                 arc(361.52630900000003, 88.701009999999997, r, pi / 2, pi)}});
    const BRep2d turn = shape({{arc(361.90395799999999, 88.478532999999999, 0.374, 2.0439519676989777, 0.00049724850488916178),
                                arc(361.78992298576753, 88.701009999999997, r, 2.044449216203867, pi),
                                arc(361.90395799999999, 88.478532999999999, 0.126, 2.044449216203867, -0.00049724850488916178),
                                arc(361.79003362621648, 88.701066676233594, r, 5.1855446212887708, pi)}});
    CHECK(track.united(turn, 3.3705870958624082e-07).closed(1e-6));
    const BRep2d crossA = shape({{BRep2d::Edge{qicad::geo::Line2d{{365.48926152209771, 94.373259087690926}, {365.51077552209779, 94.351747087690924}}},
                                  arc(365.687544, 94.528531999999998, 0.25, -2.3561480066702436, pi),
                                  arc(365.75825139116091, 94.599245964923625, 0.15, 0.78544617462219146, 2.1598974377355522),
                                  arc(365.59532260883907, 94.479330035076373, 0.15, 1.4652132664145179, 2.4618240340948248)}});
    const BRep2d crossB = shape({{BRep2d::Edge{qicad::geo::Line2d{{365.86431247790227, 94.705316912309073}, {365.84279847790219, 94.726828912309074}}},
                                  arc(365.66602999999998, 94.550044, 0.25, 0.78544464691954963, pi),
                                  arc(365.59532260883907, 94.479330035076373, 0.15, 3.9270357642530973, 2.1599005016944379),
                                  arc(365.75825139116091, 94.599245964923625, 0.15, -1.6763793871751926, 2.4618240340947422)}});
    CHECK(crossA.united(crossB, 3.4080589562654495e-07).closed(1e-6));

    // A stroke along a run barely turning, far from the origin, so its
    // inside folds back by less than the tolerance across: one closed loop
    // whose inside side meets at the turn, not a fold.
    BRep2d run;
    run.loops.push_back(BRep2d::Loop{{qicad::geo::Line2d{{22.800318446753188, 125.3847851997302}, {22.790259890147038, 133.71909690336594}},
                                      qicad::geo::Line2d{{22.790259890147038, 133.71909690336594}, {22.803853935349593, 139.75942899938588}}}});
    const BRep2d stroke = run.stroked(0.248, 1.3e-7);
    REQUIRE(stroke.loops.size() == 1);
    CHECK(stroke.closed(1e-9));
    for (const auto& edge : stroke.loops[0].edges) {
        const auto* line = std::get_if<qicad::geo::Line2d>(&edge);
        CHECK((line == nullptr || (line->end - line->start).magnitude() > 1e-3));
    }
}

TEST_CASE("geometry: combined loops close between arcs further apart than the tolerance") {
    const auto arc = [](double x, double y, double r, double start, double sweep) {
        return BRep2d::Edge{Arc2d{{x, y}, r, Angled::radians(start), Angled::radians(sweep)}};
    };
    // A fill's edge, as a combination can leave it: an arc running into a
    // piece of another 0.46 nm long, then a track's side.
    const double h = 0.049;
    const BRep2d::Edge bend = arc(198.57074270573017, 64.23387410853017, 1.3088031085326124, -0.7854006676514415, -0.7853935289083483);
    const BRep2d::Edge sliver = arc(198.570745, 63.156871, 0.2318, -1.5707943574589416, -1.9693359549766143e-06);
    const BRep2d::Edge side = qicad::geo::Line2d{{198.570745, 62.925071}, {179.7116, 62.925071}};

    // Uniting the bend's stroke with the sliver's drops a piece of the
    // sliver's shorter than the tolerance, leaving two arcs 0.6 nm apart,
    // further than it: a line joins them, so the loop is closed to within
    // the tolerance the next combination takes.
    const double tolerance = 1.86e-7;
    const BRep2d joined = BRep2d::stroke(bend, 2 * h).united(BRep2d::stroke(sliver, 2 * h), tolerance);
    REQUIRE(joined.loops.size() == 1);
    CHECK(joined.closed(tolerance));

    // So the stroke of the run is one closed loop (it was left open by the
    // 18.9 mm of the track's side), covering the bend's annular sector, the
    // side's band and their two half-disc caps; the joints barely turn.
    BRep2d run;
    run.loops.push_back(BRep2d::Loop{{bend, sliver, side}});
    const BRep2d stroke = run.stroked(2 * h);
    REQUIRE(stroke.loops.size() == 1);
    CHECK(stroke.closed(1e-6));
    const double expected = 0.7853935289083483 * 1.3088031085326124 * 2 * h + (198.570745 - 179.7116) * 2 * h + pi * h * h;
    CHECK(std::abs(stroke.signedArea() - expected) < 1e-5);
}

TEST_CASE("geometry: strokes leave out edges within the reach of uniting them") {
    const double h = 0.049;
    // The 0.46 nm piece of an arc above, running into a track's side: the
    // side's cap covers it, so the stroke is the side's band alone, with no
    // nanometre pieces of the sliver's own stroke.
    const BRep2d::Edge sliver = Arc2d{{198.570745, 63.156871}, 0.2318, Angled::radians(-1.5707943574589416), Angled::radians(-1.9693359549766143e-06)};
    BRep2d run;
    run.loops.push_back(BRep2d::Loop{{sliver, qicad::geo::Line2d{{198.570745, 62.925071}, {179.7116, 62.925071}}}});
    const BRep2d stroke = run.stroked(2 * h);
    REQUIRE(stroke.loops.size() == 1);
    CHECK(stroke.closed(1e-6));
    CHECK(stroke.loops[0].edges.size() == 4);
    for (const auto& edge : stroke.loops[0].edges) {
        const Box2d box = std::visit([](const auto& e) { return Box2d{e.boundingBox()}; }, edge);
        CHECK((box.max() - box.min()).magnitude() > 1e-3);
    }
    CHECK(std::abs(stroke.signedArea() - ((198.570745 - 179.7116) * 2 * h + pi * h * h)) < 1e-9);

    // A loop with nothing longer is still stroked: its band, barely more
    // than a disc.
    BRep2d dot;
    dot.loops.push_back(BRep2d::Loop{{sliver}});
    const BRep2d disc = dot.stroked(2 * h);
    CHECK(disc.closed(1e-6));
    CHECK(std::abs(disc.signedArea() - (1.9693359549766143e-06 * 0.2318 * 2 * h + pi * h * h)) < 1e-10);

    // A run of lines stops either side of a tiny one, and its caps there
    // overlap: one band with round ends.
    BRep2d lines;
    lines.loops.push_back(BRep2d::Loop{{qicad::geo::Line2d{{100, 50}, {110, 50}}, qicad::geo::Line2d{{110, 50}, {110 + 3e-7, 50}},
                                        qicad::geo::Line2d{{110 + 3e-7, 50}, {120, 50}}}});
    const BRep2d band = lines.stroked(2 * h);
    REQUIRE(band.loops.size() == 1);
    CHECK(band.closed(1e-6));
    CHECK(std::abs(band.signedArea() - (20 * 2 * h + pi * h * h)) < 1e-9);
}

TEST_CASE("geometry: square shrinks leave corners barely turning round") {
    const auto arc = [](double x, double y, double r, double start, double sweep) {
        return BRep2d::Edge{Arc2d{{x, y}, r, Angled::radians(start), Angled::radians(sweep)}};
    };
    const auto line = [](double x0, double y0, double x1, double y1) { return BRep2d::Edge{qicad::geo::Line2d{{x0, y0}, {x1, y1}}}; };
    // A fill's edges where fillets meet track sides a few millionths of a
    // radian off tangent (one by way of a 0.29 nm piece of a pad's arc),
    // the rest of it cut short by chords.  Their square cuts would be
    // needles 0.35 nm across, which took away left the loop open.
    BRep2d shape;
    shape.loops.push_back(BRep2d::Loop{{line(103.63885688181064, 56.648310742249748, 103.62074532963392, 56.644767492386464),
                                        line(103.62074532963392, 56.644767492386464, 110.32159811259035, 43.561705721997058),
                                        arc(110.77090099999999, 43.586744000000003, 0.44999999999999996, 3.1972620208750246, 4.1558278519283505),
                                        line(110.98699457386621, 43.981463605965715, 110.998, 43.981558999999997),
                                        arc(110.998, 44.231558999999997, 0.25, -1.5707963267948966, 1.1745201504709257e-06),
                                        line(110.99800029363004, 43.981559000000168, 130.30199999999999, 43.981558999999649),
                                        arc(130.30199904848334, 43.519749976102538, 0.46180902389809197, 1.570794266383331, -0.78539292982459197),
                                        line(130.62854630470278, 43.846299304702775, 134.09166999999999, 43.407253999997899),
                                        arc(134.09167322013539, 44.326755931026355, 0.91950193103409461, -1.5707998288380014, 0.78540678663030106),
                                        line(134.74186260060134, 43.676573210012684, 103.63885688181064, 56.648310742249748)}});
    for (const double distance : {0.1, 0.2}) {
        const BRep2d square = shape.expanded(-distance, BRep2d::Join::square);
        const BRep2d round = shape.expanded(-distance);
        REQUIRE(square.loops.size() == 1);
        CHECK(square.closed(1e-6));
        // The real corners' cuts take in a little more than their arcs.
        CHECK(square.signedArea() < round.signedArea());
        CHECK(square.signedArea() > round.signedArea() - 0.02);
    }
}

TEST_CASE("geometry: shapes meet by area, along an edge or at a point, with no gap") {
    const BRep2d square = Box2d{{0, 0}, {2, 2}}.brep();
    CHECK(square.meets(Box2d{{1, 1}, {3, 3}}.brep()));                   // sharing area
    CHECK(square.meets(Box2d{{2, 0}, {4, 2}}.brep()));                   // along an edge
    CHECK(square.meets(Box2d{{2, 0.5}, {4, 1.5}}.brep()));               // along part of one
    CHECK(square.meets(Box2d{{2, 2}, {4, 4}}.brep()));                   // at a corner
    CHECK(square.meets(Circle2d{{3, 1}, 1}.brep()));                     // a curve touching a side
    CHECK(square.meets(Box2d{{0.5, 0.5}, {1.5, 1.5}}.brep()));           // wholly inside
    CHECK((Box2d{{0.5, 0.5}, {1.5, 1.5}}.brep().meets(square)));
    CHECK(!square.meets(Box2d{{2 + 1e-6, 0}, {4, 2}}.brep()));           // a nanometre apart
    CHECK(!square.meets(Circle2d{{3 + 1e-6, 1}, 1}.brep()));
    CHECK(!square.meets(BRep2d{}));
}

TEST_CASE("geometry: square joins cut corners square to their bisector") {
    // An L: 10 by 5 and 5 by 10 overlapping, with its concave corner at (5, 5).
    BRep2d::Loop loop;
    const std::vector<Vector2d> corners = {{0, 0}, {10, 0}, {10, 5}, {5, 5}, {5, 10}, {0, 10}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        loop.edges.emplace_back(qicad::geo::Line2d{corners[i], corners[(i + 1) % corners.size()]});
    }
    const BRep2d ell{{loop}};
    const double d = 0.5;
    // Shrunk, the arms and, at the concave corner, what lies past the cut
    // through (5, 5) less d along the bisector: a triangle with legs of
    // (2 - sqrt 2) d, where a round join keeps a square less a quarter disc.
    const double arms = 2 * (10 - 2 * d) * (5 - 2 * d) - (5 - 2 * d) * (5 - 2 * d);
    const double leg = (2 - std::numbers::sqrt2) * d;
    CHECK(std::abs(ell.expanded(-d).signedArea() - (arms + d * d * (1 - pi / 4))) < 1e-9);
    CHECK(std::abs(ell.expanded(-d, BRep2d::Join::square).signedArea() - (arms + leg * leg / 2)) < 1e-9);
    // Grown, a convex corner is squared off instead of rounded: of the d by
    // d box at each corner, all but the triangle beyond the cut.
    const BRep2d square = Box2d{{0, 0}, {2, 2}}.brep();
    const double squared = 4 + 4 * 2 * d + 4 * d * d * 2 * (std::numbers::sqrt2 - 1);
    CHECK(std::abs(square.expanded(d, BRep2d::Join::square).signedArea() - squared) < 1e-9);
    CHECK((square.expanded(d, BRep2d::Join::round) == square.expanded(d)));
}

TEST_CASE("geometry: curves lying along each other are not cut where they run together") {
    using Edge = BRep2d::Edge;
    using qicad::geo::Line2d;
    const auto edges = [](const BRep2d& shape) {
        std::size_t out = 0;
        for (const auto& loop : shape.loops) {
            out += loop.edges.size();
        }
        return out;
    };
    const auto curves = [](const BRep2d& shape) {
        std::size_t out = 0;
        for (const auto& loop : shape.loops) {
            out += static_cast<std::size_t>(std::ranges::count_if(loop.edges, [](const Edge& e) { return std::holds_alternative<Bezier2d>(e); }));
        }
        return out;
    };

    // A Bézier stroke and a copy of it, as a pad's copper and its mask
    // opening share a boundary: combined, the outline keeps its own edges.
    // Exact, its sides are two offsets of the curve; fitted with Béziers,
    // some forty of them, whose polylines meet at every corner, and each was
    // once cut there, into some sixteen hundred pieces.
    const BRep2d exact = BRep2d::stroke(Edge{Bezier2d{{14, 22}, {16, 24}, {17, 20}, {18, 22}}}, 0.3);
    const BRep2d fitted = exact.toBeziers();
    REQUIRE(std::ranges::any_of(exact.loops.front().edges, [](const Edge& e) { return std::holds_alternative<OffsetCurve2d>(e); }));
    REQUIRE(edges(fitted) > 20);
    const BRep2d square{{{{Edge{Line2d{{10, 18}, {22, 18}}}, Edge{Line2d{{22, 18}, {22, 26}}}, Edge{Line2d{{22, 26}, {10, 26}}},
                           Edge{Line2d{{10, 26}, {10, 18}}}}}}};
    for (const BRep2d* shape : {&exact, &fitted}) {
        const BRep2d& stroke = *shape;
        const BRep2d copy = stroke;
        for (const BRep2d& combined : {stroke.intersected(copy), stroke.united(copy)}) {
            CHECK_EQ(edges(combined), edges(stroke));
            CHECK(near(combined.signedArea(), stroke.signedArea()));
            CHECK(combined.closed(1e-9));
        }
        CHECK(stroke.subtracted(copy).loops.empty());
        // Taken from a larger shape, the stroke leaves a hole of its own
        // edges, which it fills again, running the other way along them.
        const BRep2d holed = square.subtracted(stroke);
        CHECK_EQ(edges(holed), 4 + edges(stroke));
        CHECK_EQ(edges(holed.united(stroke)), std::size_t{4});
        CHECK(near(holed.united(stroke).signedArea(), square.signedArea()));
    }

    // An arch, and the region between it and its chord (turning from the y
    // axis toward the x axis, which the results turn the other way).
    const Bezier2d arch{{0, 0}, {1, 2}, {3, 2}, {4, 0}};
    const auto under = [&](double from, double to) {
        const Edge piece = BRep2d::part(Edge{arch}, from, to);
        return BRep2d{{{{piece, Edge{Line2d{BRep2d::pointAlong(piece, 1), BRep2d::pointAlong(piece, 0)}}}}}};
    };
    // The arch whole against it cut in two: the pieces, and one line.
    BRep2d halves = under(0, 0.5);
    halves.loops[0].edges.insert(halves.loops[0].edges.begin() + 1, BRep2d::part(Edge{arch}, 0.5, 1));
    halves.loops[0].edges.back() = Edge{Line2d{arch.end, arch.start}};
    for (const BRep2d& combined : {under(0, 1).intersected(halves), under(0, 1).united(halves)}) {
        CHECK_EQ(edges(combined), std::size_t{3});
        CHECK_EQ(curves(combined), std::size_t{2});
        CHECK(near(combined.signedArea(), -under(0, 1).signedArea()));
    }
    CHECK(under(0, 1).subtracted(halves).loops.empty());
    // Two pieces of it overlapping from 0.3 to 0.7: they share that stretch
    // as one curve, bounded by their chords, which cross.
    const BRep2d shared = under(0, 0.7).intersected(under(0.3, 1));
    REQUIRE(shared.loops.size() == 1);
    CHECK_EQ(edges(shared), std::size_t{3});
    CHECK_EQ(curves(shared), std::size_t{1});
    CHECK(shared.closed(1e-9));
}

TEST_CASE("geometry: uniting copper whose curves meet all but tangentially closes every loop") {
    using Edge = BRep2d::Edge;
    // A track's round end and a routed arc's, halves of one circle, inside a fill whose corners
    // round off against them: where they meet the pieces are split some tens of nanometres apart,
    // further than the 5 nm the board's copper is joined at, and the runs were left open.
    const std::vector<BRep2d> shapes{
        BRep2d{{{{
                Edge{qicad::geo::Line2d{{97.160429359801597, 54.215856716038886}, {96.228068359801597, 53.28349671603889}}},
                Edge{Arc2d{{96.298778999999996, 53.212786000000001}, 0.10000000000000001, Angled::radians(2.3561939539190875), Angled::radians(3.1415926535897931)}},
                Edge{qicad::geo::Line2d{{96.369489640198395, 53.142075283961113}, {97.301850640198396, 54.074435283961108}}},
                Edge{Arc2d{{97.231139999999996, 54.145145999999997}, 0.10000000000000001, Angled::radians(-0.78539869967070564), Angled::radians(3.1415926535897931)}}}}}},
        BRep2d{{{{
                Edge{Arc2d{{96.890043597056163, 54.48624133354928}, 0.58238240294430832, Angled::radians(-0.78539659581095189), Angled::radians(0.78539797739268113)}},
                Edge{Arc2d{{97.372426000000004, 54.486241999999997}, 0.10000000000000001, Angled::radians(1.3815817292428532e-06), Angled::radians(3.1415926535897931)}},
                Edge{Arc2d{{96.890043597056163, 54.48624133354928}, 0.38238240294430825, Angled::radians(1.3815817292428532e-06), Angled::radians(-0.78539797739268113)}},
                Edge{Arc2d{{97.231139999999996, 54.145145999999997}, 0.10000000000000001, Angled::radians(2.356196057778841), Angled::radians(3.1415926535897931)}}}}}},
        BRep2d{{{{
                Edge{qicad::geo::Line2d{{97.150963000000019, 54.204909999999991}, {97.067772456991818, 54.123063598343272}}},
                Edge{Arc2d{{97.075977953627614, 54.114723345052155}, 0.011699999999999999, Angled::radians(2.3480501826544264), Angled::radians(1.5789406343328438)}},
                Edge{qicad::geo::Line2d{{97.067704804287729, 54.10645019571227}, {97.19251189158966, 53.981643108410346}}},
                Edge{Arc2d{{97.200785040929546, 53.989916257750231}, 0.011699999999999999, Angled::radians(-2.3561944901923164), Angled::radians(1.5707913795081609)}},
                Edge{qicad::geo::Line2d{{97.209058149339683, 53.98164306748081}, {97.301551255964569, 54.07413525893039}}},
                Edge{Arc2d{{97.293278147554432, 54.082408449199811}, 0.011699999999999999, Angled::radians(-0.78540311068415569), Angled::radians(0.072429854507828823)}},
                Edge{qicad::geo::Line2d{{97.302128266913115, 54.074755646619259}, {97.31131699999996, 54.085381999999967}}},
                Edge{qicad::geo::Line2d{{97.31131699999996, 54.085381999999967}, {97.59386308073627, 54.28034274946156}}},
                Edge{Arc2d{{97.58721826367227, 54.289972723822174}, 0.011699999999999999, Angled::radians(-0.96680386868711354), Angled::radians(1.5056190489857688)}},
                Edge{qicad::geo::Line2d{{97.597260575352763, 54.29597622081242}, {97.489542129708866, 54.47616157055964}}},
                Edge{Arc2d{{97.479499818028373, 54.470158073569394}, 0.011699999999999999, Angled::radians(0.53881518029865527), Angled::radians(1.4259150724366347)}},
                Edge{qicad::geo::Line2d{{97.475009077373102, 54.480961926973023}, {97.122496582998266, 54.334436226295701}}},
                Edge{Arc2d{{97.126987323653537, 54.323632372892071}, 0.011699999999999999, Angled::radians(1.9647302527352901), Angled::radians(1.4728797782612491)}},
                Edge{qicad::geo::Line2d{{97.115796205149508, 54.320219329290119}, {97.150963000000019, 54.204909999999991}}}}}}}};
    const BRep2d merged = BRep2d::united(std::span<const BRep2d>(shapes), 5e-6);
    REQUIRE(!merged.loops.empty());
    for (const auto& loop : merged.loops) {
        CHECK(loop.closed(1e-5));
    }
}

namespace {

    // A case saved from the board or the tests: a header "R operands operation tolerance"
    // (operation 0 unites, 1 intersects, 2 subtracts), then each operand after "S", each of
    // its loops after "O", and each edge as "L x0 y0 x1 y1", "A cx cy radius start sweep" or
    // "B" and a Bézier's four points.  Lines starting "#" say what the case is.
    struct ArrangementCase {
        std::size_t operands = 0;
        int operation = 0;
        double tolerance = 0;
        std::vector<BRep2d> shapes;
    };

    ArrangementCase readArrangement(const std::filesystem::path& path) {
        using Edge = BRep2d::Edge;
        ArrangementCase out;
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream fields(line);
            std::string kind;
            fields >> kind;
            if (kind == "R") {
                fields >> out.operands >> out.operation >> out.tolerance;
            } else if (kind == "S") {
                out.shapes.emplace_back();
            } else if (kind == "O") {
                out.shapes.back().loops.emplace_back();
            } else if (kind == "L") {
                double x0, y0, x1, y1;
                fields >> x0 >> y0 >> x1 >> y1;
                out.shapes.back().loops.back().edges.push_back(Edge{qicad::geo::Line2d{{x0, y0}, {x1, y1}}});
            } else if (kind == "A") {
                double cx, cy, radius, start, sweep;
                fields >> cx >> cy >> radius >> start >> sweep;
                out.shapes.back().loops.back().edges.push_back(Edge{Arc2d{{cx, cy}, radius, Angled::radians(start), Angled::radians(sweep)}});
            } else if (kind == "B") {
                double v[8];
                for (double& value : v) {
                    fields >> value;
                }
                out.shapes.back().loops.back().edges.push_back(Edge{Bezier2d{{v[0], v[1]}, {v[2], v[3]}, {v[4], v[5]}, {v[6], v[7]}}});
            }
        }
        return out;
    }

} // namespace

TEST_CASE("geometry: combining shapes that meet at tangents, shallow crossings and tiny pieces") {
    // Each case once left a combination whose loops didn't close, or whose pieces were kept
    // on the wrong side.  The result must close every loop and agree with the operands about
    // every point clear of their edges.
    const std::filesystem::path directory = std::filesystem::path(QICAD_TEST_DATA_DIR) / "Arrangements";
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        paths.push_back(entry.path());
    }
    std::ranges::sort(paths);
    REQUIRE(paths.size() >= 9);
    for (const auto& path : paths) {
        const std::string name = path.filename().string();
        const auto expect = [&](bool holds, const std::string& what, int line) {
            if (!holds) {
                test::fail(__FILE__, line, name + ": " + what);
            }
        };
        const ArrangementCase given = readArrangement(path);
        REQUIRE(given.shapes.size() == given.operands);
        BRep2d result;
        if (given.operands == 1) {
            result = given.shapes[0].simplified(given.tolerance);
        } else if (given.operation == 0) {
            result = given.shapes[0].united(given.shapes[1], given.tolerance);
        } else if (given.operation == 1) {
            result = given.shapes[0].intersected(given.shapes[1], given.tolerance);
        } else {
            result = given.shapes[0].subtracted(given.shapes[1], given.tolerance);
        }
        expect(!result.loops.empty(), "the result is empty", __LINE__);
        std::size_t open = 0;
        for (const auto& loop : result.loops) {
            open += loop.closed(4 * given.tolerance) ? 0U : 1U;
        }
        expect(open == 0, std::to_string(open) + " loops are open", __LINE__);
        // The operands' box, and points on a grid over it clear of every operand's edges.
        Box2d box = given.shapes[0].boundingBox();
        for (const auto& shape : given.shapes) {
            const Box2d more = shape.boundingBox();
            box = Box2d{Vector2d{std::min(box.start.x(), more.start.x()), std::min(box.start.y(), more.start.y())},
                        Vector2d{std::max(box.end.x(), more.end.x()), std::max(box.end.y(), more.end.y())}};
        }
        const double size = std::max(box.end.x() - box.start.x(), box.end.y() - box.start.y());
        const double clear = std::max(size / 1000, 1000 * given.tolerance);
        constexpr int steps = 60;
        std::size_t judged = 0;
        std::size_t wrong = 0;
        for (int i = 0; i <= steps; ++i) {
            for (int j = 0; j <= steps; ++j) {
                const Vector2d point{box.start.x() + (box.end.x() - box.start.x()) * i / steps, box.start.y() + (box.end.y() - box.start.y()) * j / steps};
                bool nearEdge = result.distanceTo(point) < clear;
                for (const auto& shape : given.shapes) {
                    nearEdge = nearEdge || shape.distanceTo(point) < clear;
                }
                if (nearEdge) {
                    continue;
                }
                const bool a = given.shapes[0].windingAt(point) != 0;
                const bool b = given.operands > 1 && given.shapes[1].windingAt(point) != 0;
                const bool expected = given.operands == 1 ? a : given.operation == 0 ? a || b : given.operation == 1 ? a && b : a && !b;
                ++judged;
                if ((result.windingAt(point) != 0) != expected) {
                    ++wrong;
                }
            }
        }
        expect(judged > 100, "only " + std::to_string(judged) + " points are clear of the edges", __LINE__);
        expect(wrong == 0, std::to_string(wrong) + " of " + std::to_string(judged) + " points are on the wrong side", __LINE__);
    }
}

TEST_CASE("geometry: offsets fitted with Béziers") {
    const Bezier2d base{{0, 0}, {3, 4}, {7, -4}, {10, 0}};
    const BRep2d::Edge baseEdge = base;
    for (const double distance : {0.5, -0.5}) {
        const OffsetCurve2d offset{base, distance, 0.0, 1.0};
        for (const double maxError : {1e-3, 1e-6}) {
            const auto pieces = offset.toBezier(maxError);
            REQUIRE(!pieces.empty());
            // End to end, from the offset's start to its end.
            CHECK(near(pieces.front().start, offset.startPoint()));
            CHECK(near(pieces.back().end, offset.endPoint()));
            for (std::size_t i = 1; i < pieces.size(); ++i) {
                CHECK(pieces[i].start == pieces[i - 1].end);
            }
            // Every point of every piece is the distance from the base, within the error:
            // the base bends gently enough that its offset doesn't fold.
            double worst = 0.0;
            for (const auto& piece : pieces) {
                for (int k = 0; k <= 16; ++k) {
                    const Vector2d point = piece.pointAt(k / 16.0);
                    const Vector2d foot = BRep2d::pointAlong(baseEdge, BRep2d::placeNearest(baseEdge, point));
                    worst = std::max(worst, std::abs((point - foot).magnitude() - std::abs(distance)));
                }
            }
            CHECK(worst <= maxError * 1.01);
        }
        // Finer asks for more pieces; the default, a 16384th of the distance, is finer still
        // than a millimetre's thousandth here.
        CHECK(offset.toBezier(1e-6).size() > offset.toBezier(1e-2).size());
        CHECK(!offset.toBezier().empty());
    }

    // An offset by nothing of a Bézier is that Bézier, one piece.
    const auto same = OffsetCurve2d{base, 0.0, 0.0, 1.0}.toBezier(1e-9);
    REQUIRE(same.size() == 1);
    CHECK(near(same.front().control1, base.control1));
    CHECK(near(same.front().control2, base.control2));

    // A stroke's offset sides become Béziers, its lines and arcs left as they are, the area
    // much the same.
    const BRep2d stroke = base.strokeBrep(1.0);
    const auto count = [](const BRep2d& shape, auto kind) {
        std::size_t out = 0;
        for (const auto& loop : shape.loops) {
            out += static_cast<std::size_t>(std::ranges::count_if(loop.edges, [&](const BRep2d::Edge& e) { return e.index() == kind; }));
        }
        return out;
    };
    constexpr std::size_t offsetKind = 4;
    constexpr std::size_t arcKind = 1;
    REQUIRE(count(stroke, offsetKind) == 2);
    const BRep2d fitted = stroke.toBeziers(1e-6);
    CHECK(count(fitted, offsetKind) == 0);
    CHECK(count(fitted, arcKind) == count(stroke, arcKind));
    CHECK(fitted.loops.size() == stroke.loops.size());
    CHECK(fitted.closed(1e-9));
    CHECK(std::abs(fitted.signedArea() - stroke.signedArea()) < 1e-4);

    // A transform that doesn't keep shapes takes offsets to Béziers.
    BRep2d squashed = stroke;
    squashed.transform(scaleMatrix(Vector2d{1.0, 0.5}));
    CHECK(count(squashed, offsetKind) == 0);
    CHECK(std::abs(squashed.signedArea() - stroke.signedArea() / 2) < 1e-4);
}

TEST_CASE("geometry: shapes whose offset sides bulge past their ends are combined from outside them") {
    // Strokes of two curves of a glyph, meeting end to end.  Each side of a
    // stroke is an offset of its curve, which near the shared end runs
    // all but upright and, a little way back, lies further left than where
    // it ends: further than the point just left of the leftmost point, from
    // which the booleans count how the shapes wind outside, if that is found
    // among points sampled along the side and not where it turns.
    const Bezier2d first{{0.30038671875, -0.31986132812500001}, {0.18038671875000001, -0.32002734375000003}, {0.100470703125, -0.38013769531250002}, {0.1006357421875, -0.50013769531249996}};
    const Bezier2d second{{0.1006357421875, -0.50013769531249996}, {0.1007744140625, -0.60013769531250005}, {0.16085742187499999, -0.66005468749999996}, {0.28085742187500001, -0.659888671875}};
    const BRep2d a = BRep2d::stroke(first, 0.15);
    const BRep2d b = BRep2d::stroke(second, 0.15);
    const double both = a.intersected(b).signedArea();
    CHECK(both > 0.0);
    for (const BRep2d& united : {a.united(b), b.united(a)}) {
        CHECK_EQ(united.loops.size(), std::size_t{1});
        CHECK(united.closed(1e-9));
        CHECK(std::abs(united.signedArea() - (a.signedArea() + b.signedArea() - both)) < 1e-9);
    }
    CHECK(std::abs(a.subtracted(b).signedArea() - (a.signedArea() - both)) < 1e-9);
}

TEST_CASE("geometry: strokes of curves cover just what lies within half their width of them") {
    // Each stroke against the region within half its width of a polyline
    // finely through its curve, measured row by row: on each row, the
    // stretches across the polyline's segments' swept discs, each a
    // rectangle and a disc at each end, merged where they overlap.  So the
    // folds trimmed from the sides of curves bending tighter than that, the
    // sides of curves that loop round across themselves, and whole ellipses
    // whose inner sides fold are all measured against what they should
    // cover, as nothing in the stroke's own making is.  Rows so far apart
    // count a little too much where the region rounds off across them, up
    // to two ten-thousandths of a square millimetre here and less the closer
    // they are; a fold left in or trimmed wrongly is far more.
    using Edge = BRep2d::Edge;
    const auto within = [](const std::vector<Vector2d>& points, double h) {
        double low = std::numeric_limits<double>::max();
        double high = std::numeric_limits<double>::lowest();
        for (const Vector2d& p : points) {
            low = std::min(low, p.y() - h);
            high = std::max(high, p.y() + h);
        }
        constexpr int rows = 3000;
        const double step = (high - low) / rows;
        // The segments reaching each row.
        std::vector<std::vector<std::size_t>> reaching(rows);
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const double bottom = std::min(points[i].y(), points[i + 1].y()) - h;
            const double top = std::max(points[i].y(), points[i + 1].y()) + h;
            const int first = std::max(0, static_cast<int>(std::floor((bottom - low) / step - 0.5)));
            const int last = std::min(rows - 1, static_cast<int>(std::ceil((top - low) / step - 0.5)));
            for (int row = first; row <= last; ++row) {
                reaching[static_cast<std::size_t>(row)].push_back(i);
            }
        }
        double area = 0;
        std::vector<std::pair<double, double>> spans;
        for (int row = 0; row < rows; ++row) {
            const double y = low + step * (row + 0.5);
            spans.clear();
            for (const std::size_t i : reaching[static_cast<std::size_t>(row)]) {
                const Vector2d a = points[i];
                const Vector2d b = points[i + 1];
                if (std::min(a.y(), b.y()) - h > y || std::max(a.y(), b.y()) + h < y) {
                    continue;
                }
                double from = std::numeric_limits<double>::max();
                double to = std::numeric_limits<double>::lowest();
                for (const Vector2d& end : {a, b}) {
                    if (const double dy = y - end.y(); std::abs(dy) <= h) {
                        const double dx = std::sqrt(h * h - dy * dy);
                        from = std::min(from, end.x() - dx);
                        to = std::max(to, end.x() + dx);
                    }
                }
                const Vector2d d = b - a;
                if (const double length = d.magnitude(); length > 0) {
                    const Vector2d across = Vector2d{-d.y(), d.x()} * (h / length);
                    const Vector2d corners[] = {a + across, b + across, b - across, a - across};
                    for (int k = 0; k < 4; ++k) {
                        const Vector2d p = corners[k];
                        const Vector2d q = corners[(k + 1) % 4];
                        if ((p.y() - y) * (q.y() - y) <= 0 && p.y() != q.y()) {
                            const double x = p.x() + (q.x() - p.x()) * (y - p.y()) / (q.y() - p.y());
                            from = std::min(from, x);
                            to = std::max(to, x);
                        }
                    }
                }
                if (to > from) {
                    spans.emplace_back(from, to);
                }
            }
            std::ranges::sort(spans, {}, &std::pair<double, double>::first);
            double start = std::numeric_limits<double>::lowest();
            double end = start;
            for (const auto& [from, to] : spans) {
                if (from > end) {
                    area += (end - start) * step;
                    start = from;
                    end = to;
                } else {
                    end = std::max(end, to);
                }
            }
            area += (end - start) * step;
        }
        return area;
    };
    const auto check = [&](const Edge& edge, double width, std::size_t loops, int line) {
        std::vector<Vector2d> points;
        constexpr int pieces = 2000;
        for (int i = 0; i <= pieces; ++i) {
            const double t = static_cast<double>(i) / pieces;
            if (const auto* curve = std::get_if<Bezier2d>(&edge)) {
                points.push_back(curve->pointAt(t));
            } else {
                const auto& arc = std::get<EllipseArc2d>(edge);
                points.push_back(arc.pointAt(arc.start + arc.sweep * t));
            }
        }
        const BRep2d stroke = BRep2d::stroke(edge, width);
        const double expected = within(points, width / 2);
        if (stroke.loops.size() != loops || !stroke.closed(1e-9) || !(std::abs(stroke.signedArea() - expected) < 5e-4)) {
            test::fail(__FILE__, line,
                       std::format("the stroke has {} loops (not {}) and an area of {:.7f}, not {:.7f}", stroke.loops.size(), loops, stroke.signedArea(), expected));
        }
    };
    // Elliptical arcs round the tight ends of an ellipse, the inner side
    // folding between them, or up to an end, or both.
    check(Edge{EllipseArc2d{{0, 0}, {6, 1.5}, Angled::degrees(0), Angled::degrees(-60), Angled::degrees(120)}}, 1.2, 1, __LINE__);
    check(Edge{EllipseArc2d{{0, 0}, {5, 1}, Angled::degrees(90), Angled::degrees(150), Angled::degrees(60)}}, 1.5, 1, __LINE__);
    check(Edge{EllipseArc2d{{0, 0}, {1.5, 6}, Angled::degrees(0), Angled::degrees(60), Angled::degrees(60)}}, 1.2, 1, __LINE__);
    // Whole ellipses, their holes the inner sides with both folds trimmed.
    check(Edge{EllipseArc2d{{0, 0}, {6, 1.5}, Angled::degrees(15), Angled::degrees(0), Angled::degrees(360)}}, 1.0, 2, __LINE__);
    check(Edge{EllipseArc2d{{0, 0}, {6, 1.5}, Angled::degrees(15), Angled::degrees(0), Angled::degrees(360)}}, 2.5, 2, __LINE__);
    // Béziers folding, turning back on themselves and wiggling.
    check(Edge{Bezier2d{{5, 30}, {15, 22}, {15, 38}, {6, 30.5}}}, 1.2, 2, __LINE__);
    check(Edge{Bezier2d{{25, 25}, {35, 35}, {25, 35}, {35, 25}}}, 0.8, 1, __LINE__);
    check(Edge{Bezier2d{{40, 30}, {50, 30}, {40, 30.3}, {50, 30.3}}}, 0.5, 1, __LINE__);
    check(Edge{Bezier2d{{0, 0}, {10, 10}, {0, 10}, {10, 0}}}, 0.5, 1, __LINE__);
    // A Bézier looping round across itself: thin, the stroke has a hole
    // inside the loop; thicker, the loop fills in, and its inner side, all
    // within the stroke, folds where the curve bends tightest.
    check(Edge{Bezier2d{{5, 12}, {25, 20}, {5, 20}, {20, 12}}}, 0.3, 2, __LINE__);
    check(Edge{Bezier2d{{5, 12}, {25, 20}, {5, 20}, {20, 12}}}, 0.6, 1, __LINE__);
}

TEST_CASE("geometry: an edge that crosses itself is split where it does") {
    // A loop of a Bézier looping round across itself and the line back
    // from its end: simplified, it's the region inside the loop and the
    // region the line closes, as it is with the Bézier in pieces, each
    // turning too little to cross itself, which cross each other there.
    using Edge = BRep2d::Edge;
    const Bezier2d curve{{5, 12}, {25, 20}, {5, 20}, {20, 12}};
    const BRep2d whole{{{{Edge{curve}, Edge{qicad::geo::Line2d{curve.end, curve.start}}}}}};
    BRep2d pieces;
    auto& loop = pieces.loops.emplace_back();
    for (int k = 0; k < 8; ++k) {
        loop.edges.emplace_back(curve.piece(k / 8.0, (k + 1) / 8.0));
    }
    loop.edges.emplace_back(qicad::geo::Line2d{curve.end, curve.start});
    const BRep2d simple = whole.simplified();
    const BRep2d expected = pieces.simplified();
    REQUIRE(expected.loops.size() == 2);
    CHECK_EQ(simple.loops.size(), expected.loops.size());
    CHECK(std::abs(simple.signedArea() - expected.signedArea()) < 1e-9);
    CHECK(simple.closed(1e-9));
    CHECK(simple.subtracted(expected).loops.empty());
    CHECK(expected.subtracted(simple).loops.empty());
    // Each loop ends and begins where the curve crosses itself.
    for (const auto& part : simple.loops) {
        CHECK(std::ranges::any_of(part.edges, [](const Edge& e) { return std::holds_alternative<Bezier2d>(e); }));
    }
}

TEST_CASE("geometry: shapes touching tangentially where an edge ends are not cut beside it") {
    // The strokes of the two halves of a curve, each with a round end where
    // they meet, tangent there to the other's sides: finding where the round
    // end and the side meet settles slowly where they touch, and stopped
    // once a millionth of a millimetre off, cutting the side and the end
    // there into slivers.  United, they're the stroke of the whole curve,
    // edge for edge but for each side in two, offsets of two curves.
    using Edge = BRep2d::Edge;
    const auto edges = [](const BRep2d& shape) {
        std::size_t out = 0;
        for (const auto& loop : shape.loops) {
            out += loop.edges.size();
        }
        return out;
    };
    const auto shortest = [](const BRep2d& shape) {
        double out = std::numeric_limits<double>::max();
        for (const auto& loop : shape.loops) {
            for (const Edge& e : loop.edges) {
                out = std::min(out, (BRep2d::endPoint(e) - BRep2d::startPoint(e)).magnitude());
            }
        }
        return out;
    };
    for (const Bezier2d& curve : {Bezier2d{{0, 0}, {2, 2}, {3, -2}, {4, 0}}, Bezier2d{{0, 0}, {1, 3}, {3, 3}, {4, 0}}}) {
        const double width = 0.6;
        const BRep2d whole = BRep2d::stroke(curve, width);
        const BRep2d halves = BRep2d::stroke(curve.piece(0, 0.5), width).united(BRep2d::stroke(curve.piece(0.5, 1), width));
        CHECK_EQ(edges(halves), edges(whole) + 2);
        CHECK(std::abs(halves.signedArea() - whole.signedArea()) < 1e-9);
        CHECK(shortest(halves) > 1e-3);
    }
    // A curve looping round so tightly that its stroke is made so, in
    // halves.
    const BRep2d loop = BRep2d::stroke(Bezier2d{{5, 12}, {25, 20}, {5, 20}, {20, 12}}, 0.6);
    CHECK(shortest(loop) > 1e-3);
    CHECK_EQ(edges(loop), std::size_t{7});
}

TEST_CASE("geometry: an offset's swept area is exact far from the origin") {
    // A silkscreen glyph's curve 72 mm out, where the points' own rounding once
    // kept the area's quadrature halving to its limit on every piece.
    const Bezier2d base{{7.56043, 72.1652}, {7.60043, 72.2252}, {7.64043, 72.2452}, {7.70043, 72.2452}};
    for (const double distance : {0.075, -0.075}) {
        const OffsetCurve2d offset{base, distance, 0.0, 1.0};
        // Against the polygon through a million points, measured from the start.
        const int count = 1 << 20;
        const Vector2d origin = offset.startPoint();
        double polygon = 0.0;
        Vector2d last = origin;
        for (int i = 1; i <= count; ++i) {
            const Vector2d point = offset.pointAt(static_cast<double>(i) / count);
            polygon += (last - origin).x() * (point - origin).y() - (last - origin).y() * (point - origin).x();
            last = point;
        }
        polygon += origin.x() * offset.endPoint().y() - origin.y() * offset.endPoint().x();
        const BRep2d::Edge edge = offset;
        const BRep2d shape{{BRep2d::Loop{{edge, qicad::geo::Line2d{offset.endPoint(), offset.startPoint()}}}}};
        CHECK(std::abs(shape.signedArea() * 2.0 - (polygon + offset.endPoint().x() * origin.y() - offset.endPoint().y() * origin.x())) <= 1e-12);
    }
}

TEST_CASE("geometry: an offset curve lies its distance to the left of its curve") {
    // Each against its curve as worked out here: a Bézier's points and
    // derivatives from its control points, an elliptical arc's from its
    // radii and rotation.
    using qicad::geo::transformPoint;
    const Bezier2d bezier{{0, 0}, {2, 3}, {5, -1}, {7, 2}};
    const EllipseArc2d arc{{1, 2}, {6, 1.5}, Angled::degrees(20), Angled::degrees(-30), Angled::degrees(300)};
    // The curve's point and first and second derivatives at `u`.
    struct Jet {
        Vector2d point;
        Vector2d first;
        Vector2d second;
    };
    const auto bezierAt = [&](double u) {
        const double v = 1 - u;
        const Vector2d d1 = (bezier.control1 - bezier.start) * (3 * v * v) + (bezier.control2 - bezier.control1) * (6 * v * u) + (bezier.end - bezier.control2) * (3 * u * u);
        const Vector2d d2 = (bezier.control2 - bezier.control1 * 2.0 + bezier.start) * (6 * v) + (bezier.end - bezier.control2 * 2.0 + bezier.control1) * (6 * u);
        return Jet{bezier.pointAt(u), d1, d2};
    };
    const auto arcAt = [&](double u) {
        const double angle = arc.start.radians() + arc.sweep.radians() * u;
        const double w = arc.sweep.radians();
        const auto turned = [&](const Vector2d& v) {
            return Vector2d{v.x() * arc.rotation.cos() - v.y() * arc.rotation.sin(), v.x() * arc.rotation.sin() + v.y() * arc.rotation.cos()};
        };
        const Vector2d d1 = turned({-arc.radii.x() * std::sin(angle), arc.radii.y() * std::cos(angle)}) * w;
        const Vector2d d2 = turned({-arc.radii.x() * std::cos(angle), -arc.radii.y() * std::sin(angle)}) * (w * w);
        return Jet{arc.pointAt(Angled::radians(angle)), d1, d2};
    };
    for (const double distance : {0.4, -0.4, 1.0}) {
        for (const bool ellipse : {false, true}) {
            const OffsetCurve2d offset{ellipse ? OffsetCurve2d::Base{arc} : OffsetCurve2d::Base{bezier}, distance, 0.1, 0.9};
            const auto curveAt = [&](double s) { return ellipse ? arcAt(0.1 + 0.8 * s) : bezierAt(0.1 + 0.8 * s); };
            // Where it folds: where the distance passes the curve's radius on its inside.
            const auto fold = [&](double s) {
                const Jet jet = curveAt(s);
                const double speed = jet.first.magnitude();
                return 1 - distance * (jet.first.x() * jet.second.y() - jet.first.y() * jet.second.x()) / (speed * speed * speed);
            };
            const std::vector<double> cusps = offset.cusps();
            std::vector<Vector2d> samples;
            for (int k = 0; k <= 64; ++k) {
                const double s = k / 64.0;
                const Jet jet = curveAt(s);
                const Vector2d left = Vector2d{-jet.first.y(), jet.first.x()} * (1.0 / jet.first.magnitude());
                CHECK(near(offset.pointAt(s), jet.point + left * distance));
                samples.push_back(offset.pointAt(s));
                // The derivatives as the points and the first derivative change, away from cusps.
                const double h = 1e-5;
                if (s > h && s < 1 - h && std::ranges::none_of(cusps, [&](double c) { return std::abs(c - s) < 0.02; })) {
                    const Vector2d first = (offset.pointAt(s + h) - offset.pointAt(s - h)) * (1 / (2 * h));
                    const Vector2d second = (offset.derivativeAt(s + h) - offset.derivativeAt(s - h)) * (1 / (2 * h));
                    CHECK((first - offset.derivativeAt(s)).magnitude() < 1e-6 * std::max(1.0, first.magnitude()));
                    CHECK((second - offset.secondAt(s)).magnitude() < 1e-4 * std::max(1.0, second.magnitude()));
                }
            }
            // Where it stops and turns back, as where it folds: its way flips
            // at each cusp, one wherever the fold measure changes sign.
            std::size_t folds = 0;
            for (int k = 0; k < 4096; ++k) {
                folds += (fold(k / 4096.0) > 0) != (fold((k + 1) / 4096.0) > 0) ? 1U : 0U;
            }
            CHECK_EQ(cusps.size(), folds);
            CHECK((ellipse && distance > 0) == (folds > 0));
            for (std::size_t i = 0; i < cusps.size(); ++i) {
                CHECK(std::abs(fold(cusps[i])) < 1e-9);
                CHECK(offset.derivativeAt(cusps[i]).magnitude() < 1e-6 * curveAt(cusps[i]).first.magnitude());
                const double before = i == 0 ? cusps[i] / 2 : (cusps[i - 1] + cusps[i]) / 2;
                const double after = i + 1 == cusps.size() ? (cusps[i] + 1) / 2 : (cusps[i] + cusps[i + 1]) / 2;
                CHECK(offset.derivativeAt(before).dot(curveAt(before).first) * offset.derivativeAt(after).dot(curveAt(after).first) < 0);
            }
            // It turns in each axis only where it runs across it, or stops.
            for (std::size_t axis = 0; axis < 2; ++axis) {
                for (const double s : offset.turns(axis)) {
                    CHECK(std::abs(offset.derivativeAt(s)[axis]) < 1e-9 * offset.derivativeAt(0.5).magnitude() ||
                          std::ranges::any_of(cusps, [&](double c) { return std::abs(c - s) < 1e-9; }));
                }
            }
            // The box holds it all, its sides reached.
            const Box2d box = offset.boundingBox();
            for (int k = 0; k <= 4096; ++k) {
                const Vector2d p = offset.pointAt(k / 4096.0);
                CHECK((p.x() >= box.start.x() - 1e-12 && p.x() <= box.end.x() + 1e-12 && p.y() >= box.start.y() - 1e-12 && p.y() <= box.end.y() + 1e-12));
            }
            Box2d sampled{samples.front(), samples.front()};
            for (int k = 0; k <= 65536; ++k) {
                const Vector2d p = offset.pointAt(k / 65536.0);
                sampled = {Vector2d{std::min(sampled.start.x(), p.x()), std::min(sampled.start.y(), p.y())},
                           Vector2d{std::max(sampled.end.x(), p.x()), std::max(sampled.end.y(), p.y())}};
            }
            CHECK((sampled.start - box.start).magnitude() < 1e-6);
            CHECK((sampled.end - box.end).magnitude() < 1e-6);
            // Reversed and in pieces, the same curve.
            CHECK(near(offset.reversed().pointAt(0.3), offset.pointAt(0.7)));
            CHECK(near(offset.piece(0.2, 0.7).pointAt(0.4), offset.pointAt(0.4)));
            // Moved, turned and scaled, or mirrored, still the offset of its
            // curve, the distance scaled with it and, mirrored, turned to the
            // other side.
            for (const Matrix3x3d& matrix : {translationMatrix(Vector2d{3, -1}) * rotationMatrix(Angled::degrees(35)) * scaleMatrix(Vector2d{2, 2}),
                                             scaleMatrix(Vector2d{1, -1}) * rotationMatrix(Angled::degrees(10))}) {
                REQUIRE(OffsetCurve2d::similarity(matrix));
                const OffsetCurve2d moved = offset.transformed(matrix);
                for (const double s : {0.0, 0.35, 1.0}) {
                    CHECK(near(moved.pointAt(s), transformPoint(matrix, offset.pointAt(s))));
                }
            }
        }
    }
    // A whole ellipse's offset inside it, short of folding, encloses what
    // the ellipse does, less its perimeter times the distance, and a circle
    // of that radius more.
    const EllipseArc2d whole{{1, 2}, {6, 1.5}, Angled::degrees(20), Angled::degrees(0), Angled::degrees(360)};
    double perimeter = 0;
    for (int k = 0; k < 100000; ++k) {
        perimeter += (whole.pointAt(Angled::degrees((k + 1) * 360.0 / 100000)) - whole.pointAt(Angled::degrees(k * 360.0 / 100000))).magnitude();
    }
    const double d = 0.3;
    const BRep2d inside{{{{BRep2d::Edge{OffsetCurve2d{whole, d, 0.0, 1.0}}}}}};
    CHECK(std::abs(inside.signedArea() - (std::numbers::pi * 6 * 1.5 - perimeter * d + std::numbers::pi * d * d)) < 1e-6);
}

TEST_CASE("geometry: combining shapes with exact offsets and their cusps") {
    // Strokes of elliptical arcs round tight ends, their inner sides folded
    // and trimmed, crossing each other: their union, intersection and
    // difference agree with each other, and with those of the same strokes
    // with Béziers fitted to their sides.
    using Edge = BRep2d::Edge;
    const BRep2d a = BRep2d::stroke(Edge{EllipseArc2d{{0, 0}, {6, 1.5}, Angled::degrees(0), Angled::degrees(-60), Angled::degrees(120)}}, 1.2);
    const BRep2d b = BRep2d::stroke(Edge{EllipseArc2d{{4, 1}, {5, 1}, Angled::degrees(70), Angled::degrees(150), Angled::degrees(80)}}, 1.5);
    const BRep2d fa = a.toBeziers(1e-9);
    const BRep2d fb = b.toBeziers(1e-9);
    const BRep2d both = a.intersected(b);
    REQUIRE(both.signedArea() > 0.1);
    const BRep2d either = a.united(b);
    const BRep2d less = a.subtracted(b);
    for (const BRep2d* shape : {&both, &either, &less}) {
        CHECK(shape->closed(1e-9));
    }
    CHECK(std::abs(either.signedArea() - (a.signedArea() + b.signedArea() - both.signedArea())) < 1e-9);
    CHECK(std::abs(less.signedArea() - (a.signedArea() - both.signedArea())) < 1e-9);
    CHECK(std::abs(both.signedArea() - fa.intersected(fb).signedArea()) < 1e-7);
    CHECK(std::abs(either.signedArea() - fa.united(fb).signedArea()) < 1e-7);
    CHECK(std::abs(less.signedArea() - fa.subtracted(fb).signedArea()) < 1e-7);
    CHECK_EQ(either.loops.size(), fa.united(fb).loops.size());

    // The region between an arch and its offset inside it, further than
    // the arch's tightest bend: the offset left whole, folds and all, so
    // that it crosses itself below the fold, which is trimmed off at the
    // crossing, as with Béziers fitted to the offset between its cusps.
    const Bezier2d curve{{0, 0}, {6, 10}, {4, 10}, {10, 0}};
    const OffsetCurve2d side{curve, -1.0, 0.0, 1.0};
    REQUIRE(side.cusps().size() == 2);
    BRep2d whole;
    {
        auto& loop = whole.loops.emplace_back();
        loop.edges.emplace_back(curve);
        loop.edges.emplace_back(qicad::geo::Line2d{curve.end, side.endPoint()});
        loop.edges.emplace_back(side.reversed());
        loop.edges.emplace_back(qicad::geo::Line2d{side.startPoint(), curve.start});
    }
    const BRep2d fitted = whole.toBeziers(1e-9);
    const BRep2d simple = whole.simplified();
    const BRep2d expected = fitted.simplified();
    REQUIRE(simple.loops.size() == 1);
    CHECK_EQ(simple.loops.size(), expected.loops.size());
    CHECK(std::abs(simple.signedArea() - expected.signedArea()) < 1e-7);
    CHECK(std::abs(simple.signedArea()) < std::abs(whole.signedArea()) - 1e-3);
    CHECK(simple.closed(1e-9));
    // Its outline: the arch, the two lines and the offset in two pieces,
    // from each end to where it crosses itself.
    CHECK_EQ(simple.loops[0].edges.size(), 5u);
}

namespace {

    double area(const std::vector<Vector2d>& points) { return qicad::geo::Polygon2d{points}.signedArea(); }

    double area(const std::vector<qicad::geo::PolygonWithHoles2d>& polygons) {
        double out = 0;
        for (const auto& polygon : polygons) {
            out += area(polygon.outline);
            for (const auto& hole : polygon.holes) {
                out += area(hole);
            }
        }
        return out;
    }

    /// Whether outlines turn one way and holes the other, with no point given twice running,
    /// the last and first included.
    bool wellFormed(const std::vector<qicad::geo::PolygonWithHoles2d>& polygons) {
        const auto distinct = [](const std::vector<Vector2d>& points) {
            for (std::size_t i = 0; i < points.size(); ++i) {
                if ((points[(i + 1) % points.size()] - points[i]).magnitude() < 1e-9) {
                    return false;
                }
            }
            return points.size() >= 3;
        };
        return std::ranges::all_of(polygons, [&](const auto& polygon) {
            return distinct(polygon.outline) && area(polygon.outline) > 0 &&
                   std::ranges::all_of(polygon.holes, [&](const auto& hole) { return distinct(hole) && area(hole) < 0; });
        });
    }

    /// A loop of lines through `points`, with the edge closing it only when `closed`.
    BRep2d::Loop linesThrough(const std::vector<Vector2d>& points, bool closed) {
        BRep2d::Loop loop;
        for (std::size_t i = 0; i + (closed ? 0 : 1) < points.size(); ++i) {
            loop.edges.emplace_back(qicad::geo::Line2d{points[i], points[(i + 1) % points.size()]});
        }
        return loop;
    }

}  // namespace

TEST_CASE("geometry: a shape as polygons has each corner once, however its loops close") {
    // Far from the origin, where an open loop's own area means nothing.
    const std::vector<Vector2d> corners = {{100, 50}, {104, 50}, {104, 52}, {100, 52}};
    const auto closed = BRep2d{{linesThrough(corners, true)}}.polygons(0.01);
    const auto open = BRep2d{{linesThrough(corners, false)}}.polygons(0.01);
    REQUIRE(closed.size() == 1);
    CHECK(closed[0].outline == corners);
    CHECK(closed[0].holes.empty());
    CHECK(open == closed);

    // A last edge that ends a rounding error from the first is closed already.
    auto rounded = linesThrough(corners, true);
    std::get<qicad::geo::Line2d>(rounded.edges.back()).end += Vector2d{1e-13, -1e-13};
    CHECK(BRep2d{{rounded}}.polygons(0.01) == closed);

    // Holes' closing edges may be left out too, and a shape turning the other way is turned round.
    const BRep2d plate{{linesThrough({{0, 0}, {10, 0}, {10, 10}, {0, 10}}, false), linesThrough({{2, 2}, {2, 4}, {4, 4}, {4, 2}}, false)}};
    const BRep2d backward{{plate.loops[0].reversed(), plate.loops[1].reversed()}};
    for (const BRep2d& shape : {plate, backward}) {
        const auto holed = shape.polygons(0.01);
        REQUIRE(holed.size() == 1);
        REQUIRE(holed[0].holes.size() == 1);
        CHECK(holed[0].outline.size() == 4 && holed[0].holes[0].size() == 4);
        CHECK(wellFormed(holed));
        CHECK(near(area(holed), 96));
    }
}

TEST_CASE("geometry: a shape's polygons have the holes that are in them") {
    const auto disc = [](double radius) { return Circle2d{{30, -20}, radius}.brep(); };
    const BRep2d ring = disc(10).subtracted(disc(8));
    const BRep2d holed = ring.united(disc(5).subtracted(disc(2)));
    const BRep2d apart = holed.united(Box2d{{50, 0}, {52, 2}}.brep());
    for (const double tolerance : {0.5, 0.01, 0.0001}) {
        // Each line is within the tolerance of its arc, so the area is within
        // the tolerance times the length of the edges.
        const auto close = [&](const BRep2d& shape, double length) {
            const auto polygons = shape.polygons(tolerance);
            return wellFormed(polygons) && std::abs(area(polygons) - shape.signedArea()) <= tolerance * length;
        };
        CHECK(close(ring, 2 * pi * 18));
        CHECK(close(holed, 2 * pi * 25));
        CHECK(close(apart, 2 * pi * 25 + 8));

        const auto one = ring.polygons(tolerance);
        REQUIRE(one.size() == 1);
        CHECK(one[0].holes.size() == 1);

        const auto two = holed.polygons(tolerance);
        REQUIRE(two.size() == 2);
        CHECK(two[0].holes.size() == 1 && two[1].holes.size() == 1);
        // Each hole is inside its own outline, not the other's.
        for (const auto& polygon : two) {
            const bool outer = area(polygon.outline) > 150;
            CHECK(std::abs(area(polygon.holes[0])) > (outer ? 100 : 0) && std::abs(area(polygon.holes[0])) < (outer ? 202 : 13));
        }
        CHECK(apart.polygons(tolerance).size() == 3);
    }
    // No tolerance picks one rather than leaving curves out.
    for (const double none : {0.0, -1.0}) {
        const auto picked = ring.polygons(none);
        REQUIRE(picked.size() == 1);
        CHECK(std::abs(area(picked) - ring.signedArea()) < 0.002 * 2 * pi * 18);
    }
    // Every kind of curve.
    const BRep2d curved = Ellipse2d{{0, 0}, {3, 1}, {}}.brep().expanded(0.5);
    const auto flat = curved.polygons(0.001);
    REQUIRE(flat.size() == 1);
    CHECK(wellFormed(flat));
    CHECK(std::abs(area(flat) - curved.signedArea()) < 0.001 * 20);
}

TEST_CASE("geometry: loops enclosing nothing give no polygons") {
    CHECK(BRep2d{}.polygons(0.01).empty());
    CHECK((BRep2d{{BRep2d::Loop{}}}.polygons(0.01).empty()));
    // A point, a line there and back, and three corners along one line, not at round numbers.
    CHECK((BRep2d{{linesThrough({{3, 3}, {3, 3}, {3, 3}}, true)}}.polygons(0.01).empty()));
    CHECK((BRep2d{{linesThrough({{3, 3}, {7, 4}}, true)}}.polygons(0.01).empty()));
    CHECK((BRep2d{{linesThrough({{100.1, 70.3}, {100.2, 70.6}, {100.4, 71.2}}, true)}}.polygons(0.01).empty()));
    // Beside a loop that does, they are left out, outlines and holes alike.
    BRep2d square = Box2d{{0, 0}, {10, 10}}.brep();
    square.loops.push_back(linesThrough({{3, 3}, {7, 4}}, true));
    square.loops.push_back(linesThrough({{5, 5}, {5, 5}}, true));
    const auto polygons = square.polygons(0.01);
    REQUIRE(polygons.size() == 1);
    CHECK(polygons[0].holes.empty());
}
