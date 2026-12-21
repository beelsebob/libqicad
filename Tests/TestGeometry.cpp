/// @file
/// Lines, boxes, polygons and the shapes made of them.
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <type_traits>
#include <vector>

#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/BoxTree.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/OrientedBox.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

using qicad::geo::aboutPoint;
using qicad::geo::Angled;
using qicad::geo::Box;
using qicad::geo::Box2d;
using qicad::geo::Box3d;
using qicad::geo::Box3f;
using qicad::geo::BoxTree2d;
using qicad::geo::BoxTree3d;
using qicad::geo::Line;
using qicad::geo::Line2d;
using qicad::geo::Line3d;
using qicad::geo::OrientedBox2d;
using qicad::geo::Polygon;
using qicad::geo::Polygon2d;
using qicad::geo::reflectionMatrix;
using qicad::geo::rotationMatrix;
using qicad::geo::scaleMatrix;
using qicad::geo::translationMatrix;
using qicad::geo::Vector;
using qicad::geo::Vector2d;
using qicad::geo::Vector3d;
using qicad::geo::Vector3f;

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

TEST_CASE("geometry: box trees find the boxes overlapping a region") {
    // A spread of boxes of many sizes, some corners given backward, with
    // every region's boxes checked against testing them all.
    std::vector<Box2d> boxes;
    for (int i = 0; i < 500; ++i) {
        const double x = std::fmod(i * 37.1, 100.0);
        const double y = std::fmod(i * 61.7, 100.0);
        const double size = 0.1 + std::fmod(i * 7.3, 5.0);
        boxes.push_back(i % 3 == 0 ? Box2d{{x + size, y + size}, {x, y}} : Box2d{{x, y}, {x + size, y + size / 2}});
    }
    const BoxTree2d tree{boxes};
    CHECK(tree.size() == boxes.size());
    const auto overlaps = [](const Box2d& a, const Box2d& b) {
        return a.min().x() <= b.max().x() && b.min().x() <= a.max().x() && a.min().y() <= b.max().y() && b.min().y() <= a.max().y();
    };
    for (int i = 0; i < 50; ++i) {
        const Box2d region{{i * 2.0, std::fmod(i * 13.0, 100.0)}, {i * 2.0 + i % 7, std::fmod(i * 13.0, 100.0) + 3}};
        std::vector<std::size_t> expected;
        for (std::size_t k = 0; k < boxes.size(); ++k) {
            if (overlaps(boxes[k], region)) {
                expected.push_back(k);
            }
        }
        CHECK((tree.overlapping(region) == expected));
        CHECK(tree.anyOverlapping(region, [](std::size_t) { return true; }) == !expected.empty());
    }

    // Boxes that only touch the region overlap it, as a point region does.
    const BoxTree2d grid{std::vector<Box2d>{{{0, 0}, {1, 1}}, {{1, 0}, {2, 1}}, {{3, 3}, {4, 4}}}};
    CHECK((grid.overlapping(Box2d{{1, 1}, {1, 1}}) == std::vector<std::size_t>{0, 1}));
    CHECK((grid.overlapping(Box2d{{2.5, 0}, {2.9, 5}}).empty()));

    // The search stops at the first box the predicate accepts.
    int asked = 0;
    CHECK(grid.anyOverlapping(Box2d{{0, 0}, {4, 4}}, [&](std::size_t) {
        ++asked;
        return true;
    }));
    CHECK(asked == 1);
}

TEST_CASE("geometry: box trees of many boxes, their halves built at once, find what testing every box would") {
    // Sizes either side of a leaf's and of where a node's halves are built on
    // different threads, each node's place in the tree worked out beforehand.
    for (const int count : {8, 9, 17, 4095, 4096, 4097, 20001}) {
        std::vector<Box2d> boxes;
        for (int i = 0; i < count; ++i) {
            const double x = std::fmod(i * 37.1, 1000.0);
            const double y = std::fmod(i * 61.7, 1000.0);
            const double size = 0.1 + std::fmod(i * 7.3, 5.0);
            boxes.push_back({{x, y}, {x + size, y + size / 2}});
        }
        const BoxTree2d tree{boxes};
        CHECK(tree.size() == boxes.size());
        for (int i = 0; i < 20; ++i) {
            const Box2d region{{i * 50.0, std::fmod(i * 130.0, 1000.0)}, {i * 50.0 + 40, std::fmod(i * 130.0, 1000.0) + 30}};
            std::vector<std::size_t> expected;
            for (std::size_t k = 0; k < boxes.size(); ++k) {
                if (boxes[k].min().x() <= region.max().x() && region.min().x() <= boxes[k].max().x() && boxes[k].min().y() <= region.max().y() &&
                    region.min().y() <= boxes[k].max().y()) {
                    expected.push_back(k);
                }
            }
            CHECK((tree.overlapping(region) == expected));
        }
    }
}

TEST_CASE("geometry: box trees with no boxes, unplaced boxes and three dimensions") {
    const BoxTree2d none;
    CHECK(none.empty());
    CHECK(none.overlapping(Box2d{{0, 0}, {1, 1}}).empty());
    CHECK(BoxTree2d{std::vector<Box2d>{}}.overlapping(Box2d{{0, 0}, {1, 1}}).empty());

    // A box with a NaN coordinate could be anywhere; one reaching to
    // infinity is found wherever it reaches.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    const BoxTree2d odd{std::vector<Box2d>{{{0, 0}, {1, 1}}, {{nan, 0}, {1, 1}}, {{-infinity, 5}, {infinity, 6}}}};
    CHECK(odd.size() == 3);
    CHECK((odd.overlapping(Box2d{{50, 50}, {60, 60}}) == std::vector<std::size_t>{1}));
    CHECK((odd.overlapping(Box2d{{1e300, 5.5}, {1e300, 5.5}}) == std::vector<std::size_t>{1, 2}));

    std::vector<Box3d> cubes;
    for (int i = 0; i < 100; ++i) {
        const double at = i;
        cubes.push_back({{at, at, at}, {at + 1.5, at + 1.5, at + 1.5}});
    }
    const BoxTree3d stack{cubes};
    CHECK((stack.overlapping(Box3d{{50.2, 50.2, 50.2}, {50.4, 50.4, 50.4}}) == std::vector<std::size_t>{49, 50}));
    CHECK((stack.overlapping(Box3d{{50.2, 50.2, 0}, {50.4, 50.4, 10}}).empty()));
}
