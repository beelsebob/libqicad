#include <cmath>
#include <numbers>

#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

using kicad::geometry::aboutPoint;
using kicad::geometry::affineMatrix;
using kicad::geometry::Angled;
using kicad::geometry::Matrix;
using kicad::geometry::Matrix2x2d;
using kicad::geometry::Matrix3x3d;
using kicad::geometry::Matrix4x4d;
using kicad::geometry::reflectionMatrix;
using kicad::geometry::RigidTransform;
using kicad::geometry::rotationMatrix;
using kicad::geometry::scaleMatrix;
using kicad::geometry::transformDirection;
using kicad::geometry::transformPoint;
using kicad::geometry::translationMatrix;
using kicad::geometry::Vector;
using kicad::geometry::Vector2d;
using kicad::geometry::Vector3d;

namespace {

    template <std::size_t N>
    bool near(const Vector<N, double>& a, const Vector<N, double>& b) {
        return (a - b).magnitude() < 1e-9;
    }

    template <std::size_t N>
    bool near(const Matrix<N, N, double>& a, const Matrix<N, N, double>& b) {
        for (std::size_t x = 0; x < N; ++x) {
            if (!near(a[x], b[x])) {
                return false;
            }
        }
        return true;
    }

    constexpr double pi = std::numbers::pi;

    // Rotations take an Angle rather than a bare number; reflections need
    // floating-point elements.
    template <class T>
    concept CanRotate = requires(T angle) { rotationMatrix(angle); };
    template <class V>
    concept CanReflect = requires(V v) { reflectionMatrix(v); };

    static_assert(CanRotate<Angled> && !CanRotate<double> && !CanRotate<int>);
    static_assert(CanReflect<Vector2d> && !CanReflect<Vector<2, int>>);

    // The other transforms work at compile time, and with integers.
    static_assert(translationMatrix(Vector<2, int>(1, 2)) == Matrix<3, 3, int>{{1, 0, 0}, {0, 1, 0}, {1, 2, 1}});
    static_assert(transformPoint(scaleMatrix(Vector<2, int>(2, 3)), Vector<2, int>(1, 1)) == Vector<2, int>(2, 3));
    static_assert(scaleMatrix<3>(2) == scaleMatrix(Vector<3, int>(2, 2, 2)));

}  // namespace

TEST_CASE("transform: translation moves points but not directions") {
    const Matrix3x3d move = translationMatrix(Vector2d(3, 4));
    CHECK((transformPoint(move, Vector2d(1, 1)) == Vector2d(4, 5)));
    CHECK((transformDirection(move, Vector2d(1, 1)) == Vector2d(1, 1)));
    CHECK((transformPoint(translationMatrix(Vector3d(1, 2, 3)), Vector3d()) == Vector3d(1, 2, 3)));

    REQUIRE(move.inverse().has_value());
    CHECK(near(*move.inverse(), translationMatrix(Vector2d(-3, -4))));
}

TEST_CASE("transform: scaling and affine matrices") {
    CHECK((transformPoint(scaleMatrix(Vector2d(2, -1)), Vector2d(3, 4)) == Vector2d(6, -4)));  // -1 mirrors
    CHECK((transformDirection(scaleMatrix<3>(0.5), Vector3d(2, 4, 6)) == Vector3d(1, 2, 3)));

    const Matrix3x3d shear = affineMatrix(Matrix2x2d{{1, 0}, {1, 1}}, Vector2d(10, 0));
    CHECK((transformPoint(shear, Vector2d(0, 2)) == Vector2d(12, 2)));
    CHECK((affineMatrix(Matrix2x2d::identity()) == Matrix3x3d::identity()));
}

TEST_CASE("transform: two-dimensional rotation turns x toward y") {
    const Matrix3x3d quarter = rotationMatrix(Angled::radians(pi / 2));
    CHECK(near(transformPoint(quarter, Vector2d(1, 0)), Vector2d(0, 1)));
    CHECK(near(transformPoint(quarter, Vector2d(0, 1)), Vector2d(-1, 0)));
    CHECK(near(transformPoint(rotationMatrix(Angled::radians(pi)), Vector2d(2, 3)), Vector2d(-2, -3)));
    CHECK(near(rotationMatrix(Angled::radians(pi / 3)) * rotationMatrix(Angled::radians(pi / 6)), quarter));
    CHECK(near(rotationMatrix(Angled::radians(0.0)), Matrix3x3d::identity()));
}

TEST_CASE("transform: three-dimensional rotation follows the right-hand rule") {
    CHECK(near(transformPoint(rotationMatrix(Vector3d(0, 0, 1), Angled::radians(pi / 2)), Vector3d(1, 0, 0)), Vector3d(0, 1, 0)));
    CHECK(near(transformPoint(rotationMatrix(Vector3d(1, 0, 0), Angled::radians(pi / 2)), Vector3d(0, 1, 0)), Vector3d(0, 0, 1)));
    CHECK(near(transformPoint(rotationMatrix(Vector3d(0, 1, 0), Angled::radians(pi / 2)), Vector3d(0, 0, 1)), Vector3d(1, 0, 0)));

    // The axis need not be of length 1: a third of a turn about (1, 1, 1)
    // cycles the axes.
    const Matrix4x4d third = rotationMatrix(Vector3d(2, 2, 2), Angled::radians(2 * pi / 3));
    CHECK(near(transformPoint(third, Vector3d(1, 0, 0)), Vector3d(0, 1, 0)));
    CHECK(near(transformPoint(third, Vector3d(0, 1, 0)), Vector3d(0, 0, 1)));

    CHECK((rotationMatrix(Vector3d(), Angled::radians(1.0)) == Matrix4x4d::identity()));
}

TEST_CASE("transform: reflection") {
    CHECK(near(transformPoint(reflectionMatrix(Vector2d(1, 0)), Vector2d(2, 3)), Vector2d(-2, 3)));
    CHECK(near(transformPoint(reflectionMatrix(Vector2d(1, 1)), Vector2d(2, 0)), Vector2d(0, -2)));
    CHECK(near(transformPoint(reflectionMatrix(Vector3d(0, 0, 5)), Vector3d(1, 2, 3)), Vector3d(1, 2, -3)));
    CHECK((reflectionMatrix(Vector2d()) == Matrix3x3d::identity()));
}

TEST_CASE("transform: composition and transforming about a point") {
    // The rightmost transform applies first.
    const Matrix3x3d turnThenMove = translationMatrix(Vector2d(10, 0)) * rotationMatrix(Angled::radians(pi / 2));
    CHECK(near(transformPoint(turnThenMove, Vector2d(1, 0)), Vector2d(10, 1)));
    const Matrix3x3d moveThenTurn = rotationMatrix(Angled::radians(pi / 2)) * translationMatrix(Vector2d(10, 0));
    CHECK(near(transformPoint(moveThenTurn, Vector2d(1, 0)), Vector2d(0, 11)));

    const Matrix3x3d half = aboutPoint(rotationMatrix(Angled::radians(pi)), Vector2d(1, 1));
    CHECK(near(transformPoint(half, Vector2d(1, 1)), Vector2d(1, 1)));
    CHECK(near(transformPoint(half, Vector2d(2, 1)), Vector2d(0, 1)));
    CHECK(near(transformPoint(aboutPoint(scaleMatrix<2>(2.0), Vector2d(1, 1)), Vector2d(2, 2)), Vector2d(3, 3)));
}

TEST_CASE("transform: rigid transforms rotate by degrees and then move") {
    const RigidTransform placed{{10, 20}, Angled::degrees(90.0)};
    CHECK(near(transformPoint(placed.matrix(), Vector2d(1, 0)), Vector2d(10, 21)));  // x turns toward y
    CHECK(near(transformPoint(placed.matrix(), Vector2d()), Vector2d(10, 20)));
    CHECK(near(placed.matrix(), translationMatrix(Vector2d(10, 20)) * rotationMatrix(Angled::radians(pi / 2))));

    // An angle left out is no rotation.
    const RigidTransform unrotated{{1, 2}};
    CHECK((unrotated.matrix() == translationMatrix(Vector2d(1, 2))));
    CHECK((unrotated == RigidTransform{{1, 2}, Angled::degrees(0.0)}));

    // The inverse undoes the turn and the move.
    CHECK(near(placed.inverseMatrix() * placed.matrix(), kicad::geometry::Matrix3x3d::identity()));
}
