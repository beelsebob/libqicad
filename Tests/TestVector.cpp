#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <unordered_set>
#include <utility>

#include "KiCad/Geometry/Vector.hpp"
#include "TestFramework.hpp"

using kicad::geometry::Angled;
using kicad::geometry::Color3f;
using kicad::geometry::Color3u8;
using kicad::geometry::Color4f;
using kicad::geometry::Color4u8;
using kicad::geometry::Point2d;
using kicad::geometry::Vector;
using kicad::geometry::Vector2f;
using kicad::geometry::Vector3d;
using kicad::geometry::Vector3f;
using kicad::geometry::Vector4f;

namespace {

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    // Members that only make sense for some dimensions or element types.
    template <class V>
    concept HasZ = requires(V v) { v.z(); };
    template <class V>
    concept HasCross = requires(V v) { v.cross(v); };
    template <class V>
    concept CanNormalise = requires(V v) { v.normalised(); };
    template <class V, std::size_t M>
    concept HasFirst = requires(V v) { v.template first<M>(); };

    static_assert(!HasZ<Vector2f> && HasZ<Vector3f> && HasZ<Vector4f>);
    static_assert(HasCross<Vector3f> && !HasCross<Vector2f> && !HasCross<Vector4f>);
    static_assert(CanNormalise<Vector3f> && !CanNormalise<Color3u8>);
    static_assert(HasFirst<Vector4f, 2> && !HasFirst<Vector4f, 4> && !HasFirst<Vector2f, 3>);
    static_assert(Vector3f::dimensions == 3);
    static_assert(std::is_same_v<Color3u8::Real, double> && std::is_same_v<Vector2f::Real, float>);
    // Conversions are explicit.
    static_assert(!std::is_convertible_v<Vector3f, Vector3d> && std::is_constructible_v<Vector3d, Vector3f>);
    static_assert(!std::is_convertible_v<Vector2f, Vector3f> && std::is_constructible_v<Vector3f, Vector2f>);

    // Construction and arithmetic work at compile time.
    static_assert(Vector3f(1, 2, 3) + Vector3f(1, 1, 1) == Vector3f(2, 3, 4));
    static_assert(Vector3f(1, 0, 0).cross(Vector3f(0, 1, 0)) == Vector3f(0, 0, 1));

}  // namespace

TEST_CASE("vector: construction") {
    CHECK((Vector3f() == Vector3f(0, 0, 0)));
    CHECK((Vector3f(2.5f) == Vector3f(2.5f, 2.5f, 2.5f)));
    CHECK((Vector4f{1, 2} == Vector4f(1, 2, 0, 0)));  // the rest are zero
    CHECK((Vector3f{1, 2, 3} == Vector3f(1, 2, 3)));

    const Vector2f xy(1, 2);
    CHECK_EQ(xy.x(), 1.0f);
    CHECK_EQ(xy.y(), 2.0f);
    const Vector3f xyz(1, 2, 3);
    CHECK_EQ(xyz.z(), 3.0f);
    const Vector4f xyzw(1, 2, 3, 4);
    CHECK_EQ(xyzw.w(), 4.0f);
    CHECK((Vector4f(1, 2) == Vector4f(1, 2, 0, 0)));

    Vector3f copy = xyz;
    CHECK((copy == xyz));
    Vector3f moved = std::move(copy);
    CHECK((moved == xyz));

    // Changing the storage type converts each element, without rescaling.
    const Vector3d widened(xyz);
    CHECK((widened == Vector3d(1, 2, 3)));
    CHECK((Color3u8(Color3f(1.9f, 0, 255)) == Color3u8(1, 0, 255)));

    // Adding dimensions: zero, or a given value.
    CHECK((Vector4f(xyz) == Vector4f(1, 2, 3, 0)));
    CHECK((Color4f(Color3f(0.5f, 0.5f, 0.5f), 1.0f) == Color4f(0.5f, 0.5f, 0.5f, 1.0f)));
}

TEST_CASE("vector: first and element access") {
    const Vector4f v(1, 2, 3, 4);
    CHECK((v.first<2>() == Vector2f(1, 2)));
    CHECK((v.first<3>() == Vector3f(1, 2, 3)));

    CHECK_EQ(v[0], 1.0f);
    CHECK_EQ(v[3], 4.0f);
    Vector4f m = v;
    m[1] = 9;
    m.z() = 8;
    CHECK((m == Vector4f(1, 9, 8, 4)));

    Color4u8 c(10, 20, 30, 40);
    CHECK_EQ(c.r(), 10);
    CHECK_EQ(c.g(), 20);
    CHECK_EQ(c.b(), 30);
    CHECK_EQ(c.a(), 40);
    CHECK_EQ(c.red(), c.x());
    CHECK_EQ(c.green(), c.y());
    CHECK_EQ(c.blue(), c.z());
    CHECK_EQ(c.alpha(), c.w());
    c.alpha() = 255;
    CHECK_EQ(c[3], 255);
}

TEST_CASE("vector: scalar arithmetic") {
    const Vector3f v(2, 4, 6);
    CHECK((v + 1.0f == Vector3f(3, 5, 7)));
    CHECK((1.0f + v == Vector3f(3, 5, 7)));
    CHECK((v - 1.0f == Vector3f(1, 3, 5)));
    CHECK((v * 2.0f == Vector3f(4, 8, 12)));
    CHECK((2.0f * v == Vector3f(4, 8, 12)));
    CHECK((v / 2.0f == Vector3f(1, 2, 3)));
    Vector3f m = v;
    m += 1;
    m -= 2;
    m *= 3;
    m /= 3;
    CHECK((m == Vector3f(1, 3, 5)));
    // Integer elements wrap as their type does.
    CHECK((Color3u8(250, 0, 10) + std::uint8_t{10} == Color3u8(4, 10, 20)));
}

TEST_CASE("vector: piecewise arithmetic") {
    const Vector3f a(2, 4, 6);
    const Vector3f b(1, 2, 3);
    CHECK((a + b == Vector3f(3, 6, 9)));
    CHECK((a - b == Vector3f(1, 2, 3)));
    CHECK((a * b == Vector3f(2, 8, 18)));
    CHECK((a / b == Vector3f(2, 2, 2)));
    Vector3f m = a;
    m += b;
    m -= b;
    m *= b;
    m /= b;
    CHECK((m == a));
}

TEST_CASE("vector: geometry") {
    const Vector3d x(1, 0, 0);
    const Vector3d y(0, 1, 0);
    CHECK_EQ(Vector3d(1, 2, 3).dot(Vector3d(4, 5, 6)), 32.0);
    CHECK((x.cross(y) == Vector3d(0, 0, 1)));
    CHECK((y.cross(x) == Vector3d(0, 0, -1)));
    CHECK(near(Vector3d(2, 3, 6).magnitude(), 7.0));
    CHECK(near(Color3u8(3, 4, 0).magnitude(), 5.0));  // computed in double

    const Vector3d n = Vector3d(0, 3, 4).normalised();
    CHECK(near(n.magnitude(), 1.0));
    CHECK(near(n.y(), 0.6));
    Vector3d zero;
    zero.normalise();
    CHECK((zero == Vector3d()));  // a zero vector stays zero

    CHECK(near(x.angleTo(y).radians(), std::numbers::pi / 2));
    CHECK(near(x.angleTo(-1.0 * x).radians(), std::numbers::pi));
    CHECK(near(x.angleTo(x).radians(), 0.0));
    CHECK(near(Point2d(1, 1).angleTo(Point2d(1, 0)).radians(), std::numbers::pi / 4));
    CHECK_EQ(x.angleTo(Vector3d()), Angled::radians(0.0));
}

TEST_CASE("vector: equality, hashing and text") {
    CHECK((Vector2f(1, 2) == Vector2f(1, 2)));
    CHECK((Vector2f(1, 2) != Vector2f(2, 1)));

    std::unordered_set<Vector2f> set{Vector2f(1, 2), Vector2f(1, 2), Vector2f(2, 1)};
    CHECK_EQ(set.size(), std::size_t{2});
    CHECK_EQ(std::hash<Vector2f>{}(Vector2f(1, 2)), std::hash<Vector2f>{}(Vector2f(1, 2)));

    CHECK_EQ(kicad::geometry::to_string(Vector3f(1, 2.5f, -3)), std::string("(1, 2.5, -3)"));
    CHECK_EQ(kicad::geometry::to_string(Color4u8(255, 0, 128, 7)), std::string("(255, 0, 128, 7)"));  // numbers, not characters
    CHECK_EQ(kicad::geometry::to_string(Vector<1, int>(5)), std::string("(5)"));
}
