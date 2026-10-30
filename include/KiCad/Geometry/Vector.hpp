// A fixed-size vector of numbers, templated on its dimensionality and the
// type its elements are stored as, and the common vector, point and colour
// types built on it.  The common types (and Vector and to_string) are also
// available in the kicad namespace.
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <string>
#include <type_traits>

#include "KiCad/Geometry/Angle.hpp"

namespace kicad::geometry {

    /// An `N`-dimensional vector whose elements are stored as `T`.
    ///
    /// Arithmetic is carried out element by element in the type `T` promotes
    /// to and converted back to `T`, so integer vectors wrap or truncate as
    /// their element type does, and dividing an integer vector by zero is
    /// undefined.  Lengths and angles are computed in `Real`: `T` itself for
    /// floating-point vectors, `double` otherwise.
    template <std::size_t N, class T>
        requires(N >= 1 && std::is_arithmetic_v<T>)
    class Vector {
    public:
        using value_type = T;
        /// The type lengths and angles are computed in.
        using Real = std::conditional_t<std::is_floating_point_v<T>, T, double>;

        static constexpr std::size_t dimensions = N;

        // --- construction ------------------------------------------------------

        /// Every element zero.
        constexpr Vector() noexcept : _elements{} {}

        /// Every element `value`: `Vector3f(1)` is (1, 1, 1), where the braced
        /// `Vector3f{1}` is (1, 0, 0).
        explicit constexpr Vector(T value) noexcept { _elements.fill(value); }

        /// The elements in order (`Vector3f{1, 2}`); any not given are zero.  At
        /// most `N` values may be given.
        constexpr Vector(std::initializer_list<T> values) noexcept : _elements{} {
            assert(values.size() <= N);
            std::copy_n(values.begin(), std::min(values.size(), N), _elements.begin());
        }

        /// `x` and `y`; any further elements are zero.
        constexpr Vector(T x, T y) noexcept
            requires(N >= 2)
            : _elements{} {
            _elements[0] = x;
            _elements[1] = y;
        }

        /// `x`, `y` and `z`; any further elements are zero.
        constexpr Vector(T x, T y, T z) noexcept
            requires(N >= 3)
            : _elements{} {
            _elements[0] = x;
            _elements[1] = y;
            _elements[2] = z;
        }

        /// `x`, `y`, `z` and `w`; any further elements are zero.
        constexpr Vector(T x, T y, T z, T w) noexcept
            requires(N >= 4)
            : _elements{} {
            _elements[0] = x;
            _elements[1] = y;
            _elements[2] = z;
            _elements[3] = w;
        }

        constexpr Vector(const Vector&) noexcept = default;
        constexpr Vector(Vector&&) noexcept = default;
        constexpr Vector& operator=(const Vector&) noexcept = default;
        constexpr Vector& operator=(Vector&&) noexcept = default;

        /// `other` with its elements converted to `T` (with static_cast: values
        /// are not rescaled, so a float colour of 1.0 becomes 1, not 255).
        template <class U>
            requires(!std::is_same_v<U, T>)
        explicit constexpr Vector(const Vector<N, U>& other) noexcept {
            for (std::size_t i = 0; i < N; ++i) {
                _elements[i] = static_cast<T>(other[i]);
            }
        }

        /// `other` extended to `N` dimensions, the added elements being `fill`.
        template <std::size_t M>
            requires(M < N)
        explicit constexpr Vector(const Vector<M, T>& other, T fill = T{}) noexcept {
            _elements.fill(fill);
            for (std::size_t i = 0; i < M; ++i) {
                _elements[i] = other[i];
            }
        }

        // --- elements ----------------------------------------------------------

        /// The first `M` elements, as an `M`-dimensional vector.
        template <std::size_t M>
            requires(M >= 1 && M < N)
        [[nodiscard]] constexpr Vector<M, T> first() const noexcept {
            Vector<M, T> out;
            for (std::size_t i = 0; i < M; ++i) {
                out[i] = _elements[i];
            }
            return out;
        }

        /// The element at `index`, which must be less than `N`.
        [[nodiscard]] constexpr const T& operator[](std::size_t index) const noexcept {
            assert(index < N);
            return _elements[index];
        }

        [[nodiscard]] constexpr T& operator[](std::size_t index) noexcept {
            assert(index < N);
            return _elements[index];
        }

        /// The elements by name: x, y, z, w for coordinates, and r, g, b, a or
        /// red, green, blue, alpha for colours, are the first four elements.
        [[nodiscard]] constexpr const T& x() const noexcept { return _elements[0]; }

        [[nodiscard]] constexpr T& x() noexcept { return _elements[0]; }

        [[nodiscard]] constexpr const T& y() const noexcept
            requires(N >= 2)
        {
            return _elements[1];
        }

        [[nodiscard]] constexpr T& y() noexcept
            requires(N >= 2)
        {
            return _elements[1];
        }

        [[nodiscard]] constexpr const T& z() const noexcept
            requires(N >= 3)
        {
            return _elements[2];
        }

        [[nodiscard]] constexpr T& z() noexcept
            requires(N >= 3)
        {
            return _elements[2];
        }

        [[nodiscard]] constexpr const T& w() const noexcept
            requires(N >= 4)
        {
            return _elements[3];
        }

        [[nodiscard]] constexpr T& w() noexcept
            requires(N >= 4)
        {
            return _elements[3];
        }

        [[nodiscard]] constexpr const T& r() const noexcept { return x(); }

        [[nodiscard]] constexpr T& r() noexcept { return x(); }

        [[nodiscard]] constexpr const T& g() const noexcept
            requires(N >= 2)
        {
            return y();
        }

        [[nodiscard]] constexpr T& g() noexcept
            requires(N >= 2)
        {
            return y();
        }

        [[nodiscard]] constexpr const T& b() const noexcept
            requires(N >= 3)
        {
            return z();
        }

        [[nodiscard]] constexpr T& b() noexcept
            requires(N >= 3)
        {
            return z();
        }

        [[nodiscard]] constexpr const T& a() const noexcept
            requires(N >= 4)
        {
            return w();
        }

        [[nodiscard]] constexpr T& a() noexcept
            requires(N >= 4)
        {
            return w();
        }

        [[nodiscard]] constexpr const T& red() const noexcept { return x(); }

        [[nodiscard]] constexpr T& red() noexcept { return x(); }

        [[nodiscard]] constexpr const T& green() const noexcept
            requires(N >= 2)
        {
            return y();
        }

        [[nodiscard]] constexpr T& green() noexcept
            requires(N >= 2)
        {
            return y();
        }

        [[nodiscard]] constexpr const T& blue() const noexcept
            requires(N >= 3)
        {
            return z();
        }

        [[nodiscard]] constexpr T& blue() noexcept
            requires(N >= 3)
        {
            return z();
        }

        [[nodiscard]] constexpr const T& alpha() const noexcept
            requires(N >= 4)
        {
            return w();
        }

        [[nodiscard]] constexpr T& alpha() noexcept
            requires(N >= 4)
        {
            return w();
        }

        // --- scalar arithmetic -------------------------------------------------

        constexpr Vector& operator+=(T scalar) noexcept {
            return apply([scalar](T e) { return e + scalar; });
        }

        constexpr Vector& operator-=(T scalar) noexcept {
            return apply([scalar](T e) { return e - scalar; });
        }

        constexpr Vector& operator*=(T scalar) noexcept {
            return apply([scalar](T e) { return e * scalar; });
        }

        constexpr Vector& operator/=(T scalar) noexcept {
            return apply([scalar](T e) { return e / scalar; });
        }

        [[nodiscard]] friend constexpr Vector operator+(Vector v, T scalar) noexcept { return v += scalar; }

        [[nodiscard]] friend constexpr Vector operator+(T scalar, Vector v) noexcept { return v += scalar; }
        
        [[nodiscard]] friend constexpr Vector operator-(Vector v) noexcept {
            for (size_t x = 0; x < N; ++ x) {
                v[x] = -v[x];
            }
            return v;
        }
        
        [[nodiscard]] friend constexpr Vector operator-(Vector v, T scalar) noexcept { return v -= scalar; }

        [[nodiscard]] friend constexpr Vector operator*(Vector v, T scalar) noexcept { return v *= scalar; }

        [[nodiscard]] friend constexpr Vector operator*(T scalar, Vector v) noexcept { return v *= scalar; }

        [[nodiscard]] friend constexpr Vector operator/(Vector v, T scalar) noexcept { return v /= scalar; }

        [[nodiscard]] friend constexpr Vector operator/(T scalar, Vector v) noexcept {
            for (size_t i = 0; i < N; ++i) {
                v[i] = scalar / v[i];
            }
            return v;
        }

        // --- piecewise arithmetic ----------------------------------------------

        constexpr Vector& operator+=(const Vector& other) noexcept { return apply(other, std::plus<>{}); }

        constexpr Vector& operator-=(const Vector& other) noexcept { return apply(other, std::minus<>{}); }

        constexpr Vector& operator*=(const Vector& other) noexcept { return apply(other, std::multiplies<>{}); }

        constexpr Vector& operator/=(const Vector& other) noexcept { return apply(other, std::divides<>{}); }

        [[nodiscard]] friend constexpr Vector operator+(Vector v, const Vector& other) noexcept { return v += other; }

        [[nodiscard]] friend constexpr Vector operator-(Vector v, const Vector& other) noexcept { return v -= other; }

        [[nodiscard]] friend constexpr Vector operator*(Vector v, const Vector& other) noexcept { return v *= other; }

        [[nodiscard]] friend constexpr Vector operator/(Vector v, const Vector& other) noexcept { return v /= other; }

        // --- geometry -----------------------------------------------------------

        /// The sum of the products of corresponding elements.
        [[nodiscard]] constexpr T dot(const Vector& other) const noexcept {
            T sum{};
            for (std::size_t i = 0; i < N; ++i) {
                sum = static_cast<T>(sum + _elements[i] * other._elements[i]);
            }
            return sum;
        }

        /// The vector perpendicular to both, following the right-hand rule.
        [[nodiscard]] constexpr Vector cross(const Vector& other) const noexcept
            requires(N == 3)
        {
            const auto& u = _elements;
            const auto& v = other._elements;
            return Vector(static_cast<T>(u[1] * v[2] - u[2] * v[1]), static_cast<T>(u[2] * v[0] - u[0] * v[2]), static_cast<T>(u[0] * v[1] - u[1] * v[0]));
        }

        /// The Euclidean length.
        [[nodiscard]] Real magnitude() const noexcept {
            Real sum{};
            for (const T e : _elements) {
                sum += static_cast<Real>(e) * static_cast<Real>(e);
            }
            return std::sqrt(sum);
        }

        /// Scale to a magnitude of 1.  A zero vector stays zero.
        constexpr void normalise() noexcept
            requires std::floating_point<T>
        {
            if (const T length = magnitude(); length != T{}) {
                *this /= length;
            }
        }

        /// This vector scaled to a magnitude of 1; a zero vector stays zero.
        [[nodiscard]] constexpr Vector normalised() const noexcept
            requires std::floating_point<T>
        {
            Vector out = *this;
            out.normalise();
            return out;
        }

        /// The angle between the two vectors, from 0 to a half turn, held in
        /// radians.  It is zero when either is a zero vector.
        [[nodiscard]] Angle<Real> angleTo(const Vector& other) const noexcept {
            const Real lengths = magnitude() * other.magnitude();
            if (lengths == Real{}) {
                return Angle<Real>::radians(Real{});
            }
            Real dotProduct{};
            for (std::size_t i = 0; i < N; ++i) {
                dotProduct += static_cast<Real>(_elements[i]) * static_cast<Real>(other._elements[i]);
            }
            return Angle<Real>::radians(std::acos(std::clamp(dotProduct / lengths, Real{-1}, Real{1})));
        }

        // --- comparison --------------------------------------------------------

        friend constexpr bool operator==(const Vector&, const Vector&) noexcept = default;

    private:
        template <class F>
        constexpr Vector& apply(F f) noexcept {
            for (T& e : _elements) {
                e = static_cast<T>(f(e));
            }
            return *this;
        }

        template <class F>
        constexpr Vector& apply(const Vector& other, F f) noexcept {
            for (std::size_t i = 0; i < N; ++i) {
                _elements[i] = static_cast<T>(f(_elements[i], other._elements[i]));
            }
            return *this;
        }

        std::array<T, N> _elements;
    };

    /// `(x, y, ...)`.  Integer elements are written as numbers, 8-bit ones
    /// included; floating-point ones in their shortest exact form.
    template <std::size_t N, class T>
    [[nodiscard]] std::string to_string(const Vector<N, T>& v) {
        std::string out = "(";
        for (std::size_t i = 0; i < N; ++i) {
            if (i != 0) {
                out += ", ";
            }
            if constexpr (std::is_integral_v<T>) {
                out += std::format("{}", +v[i]);
            } else {
                out += std::format("{}", v[i]);
            }
        }
        return out + ")";
    }

    // --- common vectors ---------------------------------------------------------

    using Vector2f = Vector<2, float>;
    using Vector2d = Vector<2, double>;
    using Vector3f = Vector<3, float>;
    using Vector3d = Vector<3, double>;
    using Vector4f = Vector<4, float>;
    using Vector4d = Vector<4, double>;

    using Point2f = Vector2f;
    using Point2d = Vector2d;
    using Point3f = Vector3f;
    using Point3d = Vector3d;
    using Point4f = Vector4f;
    using Point4d = Vector4d;

    using Color3u8 = Vector<3, std::uint8_t>;
    using Color3u16 = Vector<3, std::uint16_t>;
    using Color3f = Vector<3, float>;
    using Color4u8 = Vector<4, std::uint8_t>;
    using Color4u16 = Vector<4, std::uint16_t>;
    using Color4f = Vector<4, float>;

}  // namespace kicad::geometry

namespace kicad {

    using geometry::to_string;
    using geometry::Vector;

    using geometry::Vector2d;
    using geometry::Vector2f;
    using geometry::Vector3d;
    using geometry::Vector3f;
    using geometry::Vector4d;
    using geometry::Vector4f;

    using geometry::Point2d;
    using geometry::Point2f;
    using geometry::Point3d;
    using geometry::Point3f;
    using geometry::Point4d;
    using geometry::Point4f;

    using geometry::Color3f;
    using geometry::Color3u16;
    using geometry::Color3u8;
    using geometry::Color4f;
    using geometry::Color4u16;
    using geometry::Color4u8;

}  // namespace kicad

/// Vectors hash by their elements, so they can key unordered containers.
template <std::size_t N, class T>
    requires(N >= 1 && std::is_arithmetic_v<T>)
struct std::hash<kicad::geometry::Vector<N, T>> {
    [[nodiscard]] std::size_t operator()(const kicad::geometry::Vector<N, T>& v) const noexcept {
        std::size_t seed = N;
        for (std::size_t i = 0; i < N; ++i) {
            seed ^= std::hash<T>{}(v[i]) + static_cast<std::size_t>(0x9e3779b97f4a7c15ULL) + (seed << 6) + (seed >> 2);
        }
        return seed;
    }
};
