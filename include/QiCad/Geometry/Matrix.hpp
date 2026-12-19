/// @file
/// A fixed-size two-dimensional matrix of numbers, templated on its width and
/// height and the type its elements are stored as, and the common square
/// matrix types built on it.  The common types (and Matrix and to_string) are
/// also available in the kicad namespace.
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include "QiCad/Geometry/Vector.hpp"

namespace qicad::geo {

    /// A matrix `W` columns wide and `H` rows high whose elements are stored as
    /// `T`, held as `W` column vectors of `H` elements and looked up by x (the
    /// column) then y (the row): `m[x]` is a column and `m[x, y]` an element.
    ///
    /// As with Vector, arithmetic is carried out in the type `T` promotes to
    /// and converted back to `T`, so integer matrices wrap or truncate as their
    /// element type does.  Vectors are columns: a matrix multiplies a vector of
    /// `W` elements on its right, giving one of `H`, and a vector of `H`
    /// elements on its left, giving one of `W`.
    template <std::size_t W, std::size_t H, class T>
        requires(W >= 1 && H >= 1 && std::is_arithmetic_v<T>)
    class Matrix {
    public:
        using value_type = T;
        /// The vectors this matrix's own columns and rows are held and returned as.
        using Column = Vector<H, T>;
        /// A row of the matrix.
        using Row = Vector<W, T>;
        /// The type lengths and angles are computed in (see Vector).
        using Real = typename Column::Real;

        static constexpr std::size_t width = W;   ///< How many columns it has.
        static constexpr std::size_t height = H;  ///< How many rows it has.

        /// @name Construction
        /// @{

        /// Every element zero.
        constexpr Matrix() noexcept : _columns{} {}

        /// The columns in order, left to right, so `Matrix2x2f{{1, 2}, {3, 4}}`
        /// has (1, 2) as its first column and (1, 3) as its first row.  Any
        /// columns not given are zero, as are any elements not given within a
        /// column.  At most `W` columns may be given.
        constexpr Matrix(std::initializer_list<Column> columns) noexcept : _columns{} {
            assert(columns.size() <= W);
            std::copy_n(columns.begin(), std::min(columns.size(), W), _columns.begin());
        }

        constexpr Matrix(const Matrix&) noexcept = default;
        constexpr Matrix(Matrix&&) noexcept = default;
        constexpr Matrix& operator=(const Matrix&) noexcept = default;
        constexpr Matrix& operator=(Matrix&&) noexcept = default;

        /// `other` with its elements converted to `T` (with static_cast, as for
        /// Vector).
        template <class U>
            requires(!std::is_same_v<U, T>)
        explicit constexpr Matrix(const Matrix<W, H, U>& other) noexcept {
            for (std::size_t x = 0; x < W; ++x) {
                _columns[x] = Column(other[x]);
            }
        }

        /// Ones on the leading diagonal and zeros elsewhere.
        [[nodiscard]] static constexpr Matrix identity() noexcept
            requires(W == H)
        {
            Matrix out;
            for (std::size_t i = 0; i < W; ++i) {
                out._columns[i][i] = T{1};
            }
            return out;
        }
        /// @}

        /// @name Elements
        /// @{

        /// The column at `x`, which must be less than `W`.
        [[nodiscard]] constexpr const Column& operator[](std::size_t x) const noexcept {
            assert(x < W);
            return _columns[x];
        }

        /// Column `x`.
        [[nodiscard]] constexpr Column& operator[](std::size_t x) noexcept {
            assert(x < W);
            return _columns[x];
        }

        /// The element in column `x` and row `y`; `m[x, y]` is `m[x][y]`.
        [[nodiscard]] constexpr const T& operator[](std::size_t x, std::size_t y) const noexcept { return (*this)[x][y]; }

        /// The element in column `x` and row `y`.
        [[nodiscard]] constexpr T& operator[](std::size_t x, std::size_t y) noexcept { return (*this)[x][y]; }

        /// The column at `x`, as `(*this)[x]`.
        [[nodiscard]] constexpr const Column& column(std::size_t x) const noexcept { return (*this)[x]; }

        /// Column `x`.
        [[nodiscard]] constexpr Column& column(std::size_t x) noexcept { return (*this)[x]; }

        /// A copy of the row at `y`, which must be less than `H`.
        [[nodiscard]] constexpr Row row(std::size_t y) const noexcept {
            assert(y < H);
            Row out;
            for (std::size_t x = 0; x < W; ++x) {
                out[x] = _columns[x][y];
            }
            return out;
        }

        /// Replace the row at `y`, which must be less than `H`.
        constexpr void setRow(std::size_t y, const Row& values) noexcept {
            assert(y < H);
            for (std::size_t x = 0; x < W; ++x) {
                _columns[x][y] = values[x];
            }
        }

        /// This matrix with column `x` and row `y` removed, a `Matrix<W - 1,
        /// H - 1, T>`.
        [[nodiscard]] constexpr auto submatrix(std::size_t x, std::size_t y) const noexcept
            requires(W >= 2 && H >= 2)
        {
            assert(x < W && y < H);
            Matrix<W - 1, H - 1, T> out;
            for (std::size_t i = 0, outX = 0; i < W; ++i) {
                if (i == x) {
                    continue;
                }
                for (std::size_t j = 0, outY = 0; j < H; ++j) {
                    if (j != y) {
                        out[outX, outY++] = _columns[i][j];
                    }
                }
                ++outX;
            }
            return out;
        }
        /// @}

        /// @name Scalar arithmetic
        /// @{

        /// Add `scalar` to every element.
        constexpr Matrix& operator+=(T scalar) noexcept {
            return apply([scalar](Column& c) { c += scalar; });
        }

        /// Take `scalar` from every element.
        constexpr Matrix& operator-=(T scalar) noexcept {
            return apply([scalar](Column& c) { c -= scalar; });
        }

        /// Multiply every element by `scalar`.
        constexpr Matrix& operator*=(T scalar) noexcept {
            return apply([scalar](Column& c) { c *= scalar; });
        }

        /// Divide every element by `scalar`.
        constexpr Matrix& operator/=(T scalar) noexcept {
            return apply([scalar](Column& c) { c /= scalar; });
        }

        /// `m` with `scalar` added to every element.
        [[nodiscard]] friend constexpr Matrix operator+(Matrix m, T scalar) noexcept { return m += scalar; }

        /// `m` with `scalar` added to every element.
        [[nodiscard]] friend constexpr Matrix operator+(T scalar, Matrix m) noexcept { return m += scalar; }

        /// `m` with `scalar` taken from every element.
        [[nodiscard]] friend constexpr Matrix operator-(Matrix m, T scalar) noexcept { return m -= scalar; }

        /// `m` with every element multiplied by `scalar`.
        [[nodiscard]] friend constexpr Matrix operator*(Matrix m, T scalar) noexcept { return m *= scalar; }

        /// `m` with every element multiplied by `scalar`.
        [[nodiscard]] friend constexpr Matrix operator*(T scalar, Matrix m) noexcept { return m *= scalar; }

        /// `m` with every element divided by `scalar`.
        [[nodiscard]] friend constexpr Matrix operator/(Matrix m, T scalar) noexcept { return m /= scalar; }
        /// @}

        /// @name Matrix arithmetic
        /// @{

        /// Element-by-element sums and differences.
        constexpr Matrix& operator+=(const Matrix& other) noexcept {
            for (std::size_t x = 0; x < W; ++x) {
                _columns[x] += other._columns[x];
            }
            return *this;
        }

        /// Take `other` from it, element by element.
        constexpr Matrix& operator-=(const Matrix& other) noexcept {
            for (std::size_t x = 0; x < W; ++x) {
                _columns[x] -= other._columns[x];
            }
            return *this;
        }

        /// The sum, element by element.
        [[nodiscard]] friend constexpr Matrix operator+(Matrix m, const Matrix& other) noexcept { return m += other; }

        /// The difference, element by element.
        [[nodiscard]] friend constexpr Matrix operator-(Matrix m, const Matrix& other) noexcept { return m -= other; }

        /// The matrix product `*this * other`.  (`*` between matrices is the
        /// matrix product, not element by element.)
        constexpr Matrix& operator*=(const Matrix& other) noexcept
            requires(W == H)
        {
            return *this = *this * other;
        }

        /// The matrix product of `m` and `v` taken as a column vector of `W`
        /// elements, giving a column vector of `H`.
        [[nodiscard]] friend constexpr Vector<H, T> operator*(const Matrix& m, const Vector<W, T>& v) noexcept {
            Vector<H, T> out;
            for (std::size_t x = 0; x < W; ++x) {
                out += m._columns[x] * v[x];
            }
            return out;
        }

        /// The matrix product of `v` taken as a row vector of `H` elements and
        /// `m`, giving a row vector of `W`.
        [[nodiscard]] friend constexpr Vector<W, T> operator*(const Vector<H, T>& v, const Matrix& m) noexcept {
            Vector<W, T> out;
            for (std::size_t x = 0; x < W; ++x) {
                out[x] = v.dot(m._columns[x]);
            }
            return out;
        }
        /// @}

        /// @name Linear algebra
        /// @{

        /// The matrix with rows and columns swapped.
        [[nodiscard]] constexpr Matrix<H, W, T> transposed() const noexcept {
            Matrix<H, W, T> out;
            for (std::size_t y = 0; y < H; ++y) {
                out[y] = row(y);
            }
            return out;
        }

        /// The sum of the elements on the leading diagonal.
        [[nodiscard]] constexpr T trace() const noexcept
            requires(W == H)
        {
            T sum{};
            for (std::size_t i = 0; i < W; ++i) {
                sum = static_cast<T>(sum + _columns[i][i]);
            }
            return sum;
        }

        /// The determinant, by cofactor expansion down the first column, which
        /// is exact for integer matrices but grows factorially with size: it is
        /// meant for the small matrices geometry uses.
        [[nodiscard]] constexpr T determinant() const noexcept
            requires(W == H)
        {
            if constexpr (W == 1) {
                return _columns[0][0];
            } else if constexpr (W == 2) {
                return static_cast<T>(_columns[0][0] * _columns[1][1] - _columns[1][0] * _columns[0][1]);
            } else {
                T sum{};
                for (std::size_t y = 0; y < H; ++y) {
                    const T term = static_cast<T>(_columns[0][y] * submatrix(0, y).determinant());
                    sum = static_cast<T>(y % 2 == 0 ? sum + term : sum - term);
                }
                return sum;
            }
        }

        /// The matrix that multiplies with this one to give the identity, by
        /// Gauss-Jordan elimination on columns with partial pivoting; none when
        /// this matrix is singular (when elimination meets a row of zeros).
        [[nodiscard]] constexpr std::optional<Matrix> inverse() const noexcept
            requires(W == H && std::floating_point<T>)
        {
            constexpr auto magnitude = [](T value) {
                return value < T{} ? -value : value;
            };
            // Column operations that reduce `work` to the identity, applied to
            // the identity, build the inverse.
            Matrix work = *this;
            Matrix out = identity();
            for (std::size_t y = 0; y < H; ++y) {
                std::size_t pivot = y;
                for (std::size_t x = y + 1; x < W; ++x) {
                    if (magnitude(work._columns[x][y]) > magnitude(work._columns[pivot][y])) {
                        pivot = x;
                    }
                }
                if (work._columns[pivot][y] == T{}) {
                    return std::nullopt;
                }
                std::swap(work._columns[y], work._columns[pivot]);
                std::swap(out._columns[y], out._columns[pivot]);

                const T scale = work._columns[y][y];
                work._columns[y] /= scale;
                out._columns[y] /= scale;
                for (std::size_t x = 0; x < W; ++x) {
                    if (x != y) {
                        const T factor = work._columns[x][y];
                        work._columns[x] -= work._columns[y] * factor;
                        out._columns[x] -= out._columns[y] * factor;
                    }
                }
            }
            return out;
        }
        /// @}

        /// @name Comparison
        /// @{

        friend constexpr bool operator==(const Matrix&, const Matrix&) noexcept = default;
        /// @}

    private:
        template <class F>
        constexpr Matrix& apply(F f) noexcept {
            for (Column& c : _columns) {
                f(c);
            }
            return *this;
        }

        std::array<Column, W> _columns;
    };

    /// The matrix product of `a` and `b`: `a`'s width must match `b`'s height.
    template <std::size_t K, std::size_t H, std::size_t W, class T>
    [[nodiscard]] constexpr Matrix<W, H, T> operator*(const Matrix<K, H, T>& a, const Matrix<W, K, T>& b) noexcept {
        Matrix<W, H, T> out;
        for (std::size_t x = 0; x < W; ++x) {
            out[x] = a * b[x];
        }
        return out;
    }

    /// `((a, b, ...), (c, d, ...), ...)`: the columns in order, as the
    /// initializer-list constructor takes them, each written as a Vector is.
    template <std::size_t W, std::size_t H, class T>
    [[nodiscard]] std::string to_string(const Matrix<W, H, T>& m) {
        std::string out = "(";
        for (std::size_t x = 0; x < W; ++x) {
            if (x != 0) {
                out += ", ";
            }
            out += to_string(m[x]);
        }
        return out + ")";
    }

    /// @name Common matrices
    /// @{

    /// A Matrix of floats, in 2 dimensions.
    using Matrix2x2f = Matrix<2, 2, float>;
    /// A Matrix of doubles, in 2 dimensions.
    using Matrix2x2d = Matrix<2, 2, double>;
    /// A Matrix of floats, in 3 dimensions.
    using Matrix3x3f = Matrix<3, 3, float>;
    /// A Matrix of doubles, in 3 dimensions.
    using Matrix3x3d = Matrix<3, 3, double>;
    /// A Matrix of floats, in 4 dimensions.
    using Matrix4x4f = Matrix<4, 4, float>;
    /// A Matrix of doubles, in 4 dimensions.
    using Matrix4x4d = Matrix<4, 4, double>;
    /// @}

}  // namespace qicad::geo

namespace qicad {

    using geo::Matrix;
    using geo::to_string;

    using geo::Matrix2x2d;
    using geo::Matrix2x2f;
    using geo::Matrix3x3d;
    using geo::Matrix3x3f;
    using geo::Matrix4x4d;
    using geo::Matrix4x4f;

}  // namespace qicad

/// Matrices hash by their elements, so they can key unordered containers.
template <std::size_t W, std::size_t H, class T>
    requires(W >= 1 && H >= 1 && std::is_arithmetic_v<T>)
struct std::hash<qicad::geo::Matrix<W, H, T>> {
    /// The hash of every element of `m`.
    [[nodiscard]] std::size_t operator()(const qicad::geo::Matrix<W, H, T>& m) const noexcept {
        std::size_t seed = W * H;
        for (std::size_t x = 0; x < W; ++x) {
            seed ^= std::hash<qicad::geo::Vector<H, T>>{}(m[x]) + static_cast<std::size_t>(0x9e3779b97f4a7c15ULL) + (seed << 6) + (seed >> 2);
        }
        return seed;
    }
};
