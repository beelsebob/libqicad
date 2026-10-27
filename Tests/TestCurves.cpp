#include <cmath>
#include <numbers>
#include <optional>

#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Ellipse.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

using kicad::geometry::Angled;
using kicad::geometry::Arc2d;
using kicad::geometry::Bezier2d;
using kicad::geometry::Box2d;
using kicad::geometry::Circle2d;
using kicad::geometry::Ellipse2d;
using kicad::geometry::EllipseArc2d;
using kicad::geometry::Matrix3x3d;
using kicad::geometry::rotationMatrix;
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
