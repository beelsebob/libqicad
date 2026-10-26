#include <cmath>
#include <type_traits>

#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "TestFramework.hpp"

using kicad::geometry::Box;
using kicad::geometry::Box2d;
using kicad::geometry::Box3f;
using kicad::geometry::Line;
using kicad::geometry::Line2d;
using kicad::geometry::Line3d;
using kicad::geometry::Polygon;
using kicad::geometry::Polygon2d;
using kicad::geometry::Vector;
using kicad::geometry::Vector2d;
using kicad::geometry::Vector3d;
using kicad::geometry::Vector3f;

namespace {

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    static_assert(Line3d::dimensions == 3 && Box3f::dimensions == 3 && Polygon2d::dimensions == 2);
    static_assert(std::is_same_v<Line<2, int>::Real, double> && std::is_same_v<Polygon<float>::Real, float>);

    // Boxes work at compile time.
    static_assert(Box<2, int>{{4, 1}, {2, 3}}.min() == Vector<2, int>(2, 1));
    static_assert(Box<2, int>{{4, 1}, {2, 3}}.size() == Vector<2, int>(2, 2));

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
