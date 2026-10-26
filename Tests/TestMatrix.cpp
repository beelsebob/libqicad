#include <cmath>
#include <cstdint>
#include <string>
#include <type_traits>
#include <unordered_set>

#include "KiCad/Geometry/Matrix.hpp"
#include "TestFramework.hpp"

using kicad::geometry::Matrix;
using kicad::geometry::Matrix2x2d;
using kicad::geometry::Matrix2x2f;
using kicad::geometry::Matrix3x3d;
using kicad::geometry::Matrix3x3f;
using kicad::geometry::Matrix4x4d;
using kicad::geometry::Vector;
using kicad::geometry::Vector2d;
using kicad::geometry::Vector3d;

namespace {

    template <std::size_t W, std::size_t H>
    bool near(const Matrix<W, H, double>& a, const Matrix<W, H, double>& b) {
        for (std::size_t x = 0; x < W; ++x) {
            for (std::size_t y = 0; y < H; ++y) {
                if (std::abs(a[x, y] - b[x, y]) >= 1e-9) {
                    return false;
                }
            }
        }
        return true;
    }

    // Three columns wide and two rows high.
    using Wide = Matrix<3, 2, int>;
    // Two columns wide and three rows high.
    using Tall = Matrix<2, 3, int>;

    // Members that only make sense for some shapes or element types.
    template <class M>
    concept HasDeterminant = requires(M m) { m.determinant(); };
    template <class M>
    concept HasInverse = requires(M m) { m.inverse(); };
    template <class M>
    concept HasIdentity = requires { M::identity(); };
    template <class M>
    concept HasSubmatrix = requires(M m) { m.submatrix(0, 0); };

    static_assert(HasDeterminant<Matrix3x3f> && !HasDeterminant<Wide>);
    static_assert(HasInverse<Matrix3x3f> && !HasInverse<Matrix<3, 3, int>> && !HasInverse<Wide>);
    static_assert(HasIdentity<Matrix2x2f> && !HasIdentity<Tall>);
    static_assert(HasSubmatrix<Wide> && !HasSubmatrix<Matrix<1, 3, int>>);
    static_assert(Wide::width == 3 && Wide::height == 2);
    static_assert(std::is_same_v<Wide::Column, Vector<2, int>> && std::is_same_v<Wide::Row, Vector<3, int>>);
    static_assert(std::is_same_v<Wide::Real, double> && std::is_same_v<Matrix2x2f::Real, float>);
    static_assert(std::is_same_v<decltype(Wide{}.transposed()), Tall>);
    static_assert(std::is_same_v<decltype(Wide{} * Tall{}), Matrix<2, 2, int>>);
    // Conversions are explicit.
    static_assert(!std::is_convertible_v<Matrix3x3f, Matrix3x3d> && std::is_constructible_v<Matrix3x3d, Matrix3x3f>);

    // Construction and arithmetic work at compile time.
    static_assert(Matrix<2, 2, int>::identity() == Matrix<2, 2, int>{{1, 0}, {0, 1}});
    static_assert(Matrix<3, 3, int>{{2, 0, 1}, {1, 3, 2}, {1, 1, 4}}.determinant() == 18);
    static_assert(Matrix<2, 2, int>{{0, 1}, {-1, 0}} * Vector<2, int>(1, 0) == Vector<2, int>(0, 1));

}  // namespace

TEST_CASE("matrix: construction and lookup by x, y") {
    CHECK((Matrix2x2d() == Matrix2x2d{{0, 0}, {0, 0}}));
    CHECK((Matrix3x3d{{1, 2}} == Matrix3x3d{{1, 2, 0}, {0, 0, 0}, {0, 0, 0}}));  // the rest are zero
    CHECK((Matrix3x3d::identity() == Matrix3x3d{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}));

    // Each braced vector is a column, left to right.
    const Wide m{{1, 2}, {3, 4}, {5, 6}};
    CHECK((m[1] == Vector<2, int>(3, 4)));
    CHECK((m.column(2) == Vector<2, int>(5, 6)));
    CHECK_EQ((m[2, 1]), 6);
    CHECK_EQ(m[2][1], 6);
    CHECK_EQ((m[0, 1]), 2);
    CHECK((m.row(0) == Vector<3, int>(1, 3, 5)));
    CHECK((m.row(1) == Vector<3, int>(2, 4, 6)));

    Wide changed = m;
    changed[0, 0] = 9;
    changed[1] = Vector<2, int>(7, 8);
    changed.setRow(1, Vector<3, int>(-1, -2, -3));
    CHECK((changed == Wide{{9, -1}, {7, -2}, {5, -3}}));

    // Changing the storage type converts each element, without rescaling.
    CHECK((Matrix<2, 2, int>(Matrix2x2d{{1.9, 2}, {3, -4.5}}) == Matrix<2, 2, int>{{1, 2}, {3, -4}}));
}

TEST_CASE("matrix: submatrices and transposition") {
    const Matrix<3, 3, int> m{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    CHECK((m.submatrix(0, 0) == Matrix<2, 2, int>{{5, 6}, {8, 9}}));
    CHECK((m.submatrix(1, 2) == Matrix<2, 2, int>{{1, 2}, {7, 8}}));
    CHECK((Wide{{1, 2}, {3, 4}, {5, 6}}.submatrix(2, 0) == Matrix<2, 1, int>{{2}, {4}}));

    const Wide w{{1, 2}, {3, 4}, {5, 6}};
    CHECK((w.transposed() == Tall{{1, 3, 5}, {2, 4, 6}}));
    CHECK((w.transposed().transposed() == w));
}

TEST_CASE("matrix: arithmetic") {
    const Matrix2x2d a{{1, 2}, {3, 4}};
    CHECK((a + 1.0 == Matrix2x2d{{2, 3}, {4, 5}}));
    CHECK((1.0 + a == Matrix2x2d{{2, 3}, {4, 5}}));
    CHECK((a - 1.0 == Matrix2x2d{{0, 1}, {2, 3}}));
    CHECK((a * 2.0 == Matrix2x2d{{2, 4}, {6, 8}}));
    CHECK((2.0 * a == Matrix2x2d{{2, 4}, {6, 8}}));
    CHECK((a / 2.0 == Matrix2x2d{{0.5, 1}, {1.5, 2}}));
    CHECK((a + a == a * 2.0));
    CHECK((a - a == Matrix2x2d()));
    // Integer elements wrap as their type does.
    CHECK((Matrix<1, 1, std::uint8_t>{{250}} + std::uint8_t{10} == Matrix<1, 1, std::uint8_t>{{4}}));
}

TEST_CASE("matrix: products") {
    const Wide w{{1, 2}, {3, 4}, {5, 6}};
    // A vector on the right is a column; one on the left is a row.
    CHECK((w * Vector<3, int>(1, 1, 1) == Vector<2, int>(9, 12)));
    CHECK((Vector<2, int>(1, 1) * w == Vector<3, int>(3, 7, 11)));

    const Tall t{{1, 0, 1}, {0, 1, 0}};
    CHECK((w * t == Matrix<2, 2, int>{{6, 8}, {3, 4}}));
    CHECK((t * w == Matrix<3, 3, int>{{1, 2, 1}, {3, 4, 3}, {5, 6, 5}}));

    // Columns are where the basis vectors go: a quarter turn anticlockwise.
    const Matrix2x2d turn{{0, 1}, {-1, 0}};
    CHECK((turn * Vector2d(1, 0) == Vector2d(0, 1)));
    CHECK((turn * Vector2d(0, 1) == Vector2d(-1, 0)));
    Matrix2x2d half = turn;
    half *= turn;
    CHECK((half == Matrix2x2d{{-1, 0}, {0, -1}}));
    CHECK((Matrix2x2d::identity() * turn == turn));
    CHECK((turn * Matrix2x2d::identity() == turn));
}

TEST_CASE("matrix: trace, determinant and inverse") {
    CHECK_EQ((Matrix<3, 3, int>{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}}.trace()), 15);
    CHECK_EQ((Matrix2x2d{{1, 2}, {3, 4}}.determinant()), -2.0);
    CHECK_EQ((Matrix<1, 1, int>{{7}}.determinant()), 7);
    CHECK_EQ((Matrix4x4d::identity() * 2.0).determinant(), 16.0);
    const Matrix<3, 3, int> m{{2, 0, 1}, {1, 3, 2}, {1, 1, 4}};
    CHECK_EQ(m.determinant(), m.transposed().determinant());
    CHECK_EQ((Matrix<3, 3, int>{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}}.determinant()), 0);

    const Matrix3x3d d(m);
    const auto inverse = d.inverse();
    REQUIRE(inverse.has_value());
    CHECK(near(*inverse * d, Matrix3x3d::identity()));
    CHECK(near(d * *inverse, Matrix3x3d::identity()));

    // A zero on the diagonal needs a pivot.
    const Matrix2x2d swap{{0, 1}, {1, 0}};
    REQUIRE(swap.inverse().has_value());
    CHECK(near(*swap.inverse(), swap));

    CHECK(!(Matrix3x3d{{1, 2, 3}, {2, 4, 6}, {0, 0, 1}}.inverse().has_value()));
    CHECK(!Matrix2x2d().inverse().has_value());
}

TEST_CASE("matrix: equality, hashing and text") {
    CHECK((Matrix2x2f{{1, 2}, {3, 4}} == Matrix2x2f{{1, 2}, {3, 4}}));
    CHECK((Matrix2x2f{{1, 2}, {3, 4}} != Matrix2x2f{{1, 3}, {2, 4}}));

    std::unordered_set<Matrix2x2f> set{Matrix2x2f{{1, 2}, {3, 4}}, Matrix2x2f{{1, 2}, {3, 4}}, Matrix2x2f{{1, 3}, {2, 4}}};
    CHECK_EQ(set.size(), std::size_t{2});

    CHECK_EQ(kicad::geometry::to_string(Wide{{1, 2}, {3, 4}, {5, 6}}), std::string("((1, 2), (3, 4), (5, 6))"));
    CHECK_EQ(kicad::to_string((Matrix<1, 1, std::uint8_t>{{200}})), std::string("((200))"));
}
