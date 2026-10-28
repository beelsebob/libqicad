#include <cmath>
#include <numbers>
#include <type_traits>

#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/OrientedBox.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

using kicad::geometry::aboutPoint;
using kicad::geometry::Angled;
using kicad::geometry::Box;
using kicad::geometry::Box2d;
using kicad::geometry::Box3d;
using kicad::geometry::OrientedBox2d;
using kicad::geometry::Box3f;
using kicad::geometry::Line;
using kicad::geometry::Line2d;
using kicad::geometry::Line3d;
using kicad::geometry::Polygon;
using kicad::geometry::Polygon2d;
using kicad::geometry::reflectionMatrix;
using kicad::geometry::rotationMatrix;
using kicad::geometry::scaleMatrix;
using kicad::geometry::translationMatrix;
using kicad::geometry::Vector;
using kicad::geometry::Vector2d;
using kicad::geometry::Vector3d;
using kicad::geometry::Vector3f;

namespace {

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    template <std::size_t N>
    bool near(const Vector<N, double>& a, const Vector<N, double>& b) {
        return (a - b).magnitude() < 1e-9;
    }

    constexpr double pi = std::numbers::pi;

    static_assert(Line3d::dimensions == 3 && Box3f::dimensions == 3 && Polygon2d::dimensions == 2);
    static_assert(std::is_same_v<Line<2, int>::Real, double> && std::is_same_v<Polygon<float>::Real, float>);

    // Boxes work at compile time.
    static_assert(Box<2, int>{{4, 1}, {2, 3}}.min() == Vector<2, int>(2, 1));
    static_assert(Box<2, int>{{4, 1}, {2, 3}}.size() == Vector<2, int>(2, 2));

    // Transforming boxes and lines works at compile time, and with integers.
    static_assert(Box<2, int>{{4, 1}, {2, 3}}.transformed(translationMatrix(Vector<2, int>(1, 1))).boundingBox() == Box<2, int>{{3, 2}, {5, 4}});
    static_assert(Line<2, int>{{1, 2}, {3, 4}}.transformed(scaleMatrix<2>(2)) == Line<2, int>{{2, 4}, {6, 8}});

}  // namespace

TEST_CASE("geometry: lines") {
    const Line2d l{{1, 1}, {4, 5}};
    CHECK((l.direction() == Vector2d{3, 4}));
    CHECK(near(l.length(), 5.0));
    CHECK(near(Line3d{{0, 0, 0}, {1, 2, 2}}.length(), 3.0));
    CHECK((Line2d{} == Line2d{{0, 0}, {0, 0}}));
}

TEST_CASE("geometry: boxes keep their corners as given") {
    const Box2d b{{10, 0}, {0, 5}};
    CHECK((b.start == Vector2d{10, 0}));
    CHECK((b.min() == Vector2d{0, 0}));
    CHECK((b.max() == Vector2d{10, 5}));
    CHECK((b.size() == Vector2d{10, 5}));
    CHECK(b.contains(Vector2d{10, 5}));  // the boundary is inside
    CHECK(b.contains(Vector2d{3, 2}));
    CHECK(!b.contains(Vector2d{-1, 2}));
    CHECK((Box3f{{0, 0, 0}, {1, 1, 1}}.size() == Vector3f(1, 1, 1)));
}

TEST_CASE("geometry: polygon area") {
    const Polygon2d square{{{0, 0}, {2, 0}, {2, 2}, {0, 2}}};
    CHECK(near(square.signedArea(), 4.0));
    const Polygon2d reversed{{{0, 2}, {2, 2}, {2, 0}, {0, 0}}};
    CHECK(near(reversed.signedArea(), -4.0));
    CHECK(near(Polygon2d{{{0, 0}, {1, 1}}}.signedArea(), 0.0));
    CHECK(near(Polygon<int>{{{0, 0}, {3, 0}, {0, 3}}}.signedArea(), 4.5));
}

TEST_CASE("geometry: bounding boxes") {
    const Box2d b{{10, 0}, {0, 5}};
    CHECK((b.boundingBox() == b));
    CHECK((Line2d{{4, 1}, {1, 5}}.boundingBox() == Box2d{{4, 1}, {1, 5}}));
    const Polygon2d triangle{{{3, -1}, {-2, 4}, {1, 7}}};
    CHECK((triangle.boundingBox() == Box2d{{-2, -1}, {3, 7}}));
    CHECK((Polygon2d{}.boundingBox() == Box2d{}));
}

TEST_CASE("geometry: transforming lines moves both ends") {
    const Line2d l{{1, 0}, {3, 0}};
    const Line2d turned = l.transformed(rotationMatrix(Angled::radians(pi / 2)));
    CHECK(near(turned.start, Vector2d{0, 1}));
    CHECK(near(turned.end, Vector2d{0, 3}));
    CHECK(near(turned.length(), l.length()));

    Line3d moved{{0, 0, 0}, {1, 1, 1}};
    moved.transform(translationMatrix(Vector3d{1, 2, 3}));
    CHECK((moved == Line3d{{1, 2, 3}, {2, 3, 4}}));
}

TEST_CASE("geometry: transforming boxes keeps them oriented") {
    // Axis-aligned transforms bound the moved box exactly, corners ordered.
    const Box2d b{{4, 3}, {0, 1}};
    CHECK((b.transformed(translationMatrix(Vector2d{1, -1})).boundingBox() == Box2d{{1, 0}, {5, 2}}));
    CHECK((b.transformed(scaleMatrix(Vector2d{-1, 2})).boundingBox() == Box2d{{-4, 2}, {0, 6}}));
    const Box2d quarter = b.transformed(rotationMatrix(Angled::radians(pi / 2))).boundingBox();
    CHECK(near(quarter.start, Vector2d{-3, 0}));
    CHECK(near(quarter.end, Vector2d{-1, 4}));

    // Other turns bound the turned box with the smallest box around it, but
    // the oriented box holds only the points the turned one covers.
    const OrientedBox2d diamond = Box2d{{-1, -1}, {1, 1}}.transformed(rotationMatrix(Angled::radians(pi / 4)));
    CHECK(near(diamond.boundingBox().start, Vector2d{-std::numbers::sqrt2, -std::numbers::sqrt2}));
    CHECK(near(diamond.boundingBox().end, Vector2d{std::numbers::sqrt2, std::numbers::sqrt2}));
    CHECK(diamond.contains(Vector2d{1.4, 0}));
    CHECK(!diamond.contains(Vector2d{1, 1}));
    CHECK(near(diamond.corner(0), Vector2d{0, -std::numbers::sqrt2}));

    // Transforms compose, the later one applied after.
    const OrientedBox2d moved = diamond.transformed(translationMatrix(Vector2d{10, 0}));
    CHECK(moved.contains(Vector2d{11.4, 0}));
    CHECK(!moved.contains(Vector2d{1.4, 0}));

    // A flattening transform contains nothing.
    CHECK(!(Box2d{{0, 0}, {1, 1}}.transformed(scaleMatrix(Vector2d{1, 0})).contains(Vector2d{0.5, 0})));

    // All eight corners count in three dimensions.
    const Box3d cube = Box3d{{0, 0, 0}, {1, 1, 1}}.transformed(rotationMatrix(Vector3d{0, 0, 1}, Angled::radians(pi))).boundingBox();
    CHECK(near(cube.start, Vector3d{-1, -1, 0}));
    CHECK(near(cube.end, Vector3d{0, 0, 1}));
}

TEST_CASE("geometry: transforming polygons moves every point") {
    const Polygon2d square{{{0, 0}, {2, 0}, {2, 2}, {0, 2}}};
    const Polygon2d turned = square.transformed(aboutPoint(rotationMatrix(Angled::radians(pi / 2)), Vector2d{1, 1}));
    REQUIRE(turned.points.size() == 4);
    CHECK(near(turned.points[0], Vector2d{2, 0}));
    CHECK(near(turned.points[1], Vector2d{2, 2}));
    CHECK(near(turned.points[2], Vector2d{0, 2}));
    CHECK(near(turned.points[3], Vector2d{0, 0}));
    CHECK(near(turned.signedArea(), 4.0));

    // A mirror reverses the turn of the points.
    Polygon2d mirrored = square;
    mirrored.transform(reflectionMatrix(Vector2d{1, 0}));
    CHECK((mirrored.points[1] == Vector2d{-2, 0}));
    CHECK(near(mirrored.signedArea(), -4.0));

    CHECK((Polygon2d{}.transformed(scaleMatrix<2>(2.0)) == Polygon2d{}));
}
