/// @file
/// A fixed-size vector of numbers, templated on its dimensionality and the
/// type its elements are stored as, and the common vector, point and colour
/// types built on it.  The common types (and Vector and to_string) are also
/// available in the kicad namespace.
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

#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Inline.hpp"

namespace qicad::geo {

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

        static constexpr std::size_t dimensions = N;  ///< How many dimensions it has.

        /// @name Construction
        /// @{

        /// Every element zero.
        constexpr Vector() noexcept : _elements{} {}

        /// Every element `value`: `Vector3f(1)` is (1, 1, 1), where the braced
        /// `Vector3f{1}` is (1, 0, 0).
        explicit constexpr Vector(T value) noexcept { _elements.fill(value); }

        /// The elements in order (`Vector3f{1, 2}`); any not given are zero.  At
        /// most `N` values may be given.
        QICAD_INLINE constexpr Vector(std::initializer_list<T> values) noexcept : _elements{} {
            assert(values.size() <= N);
            for (std::size_t i = 0; i < std::min(values.size(), N); ++i) {
                _elements[i] = values.begin()[i];
            }
        }

        /// `x` and `y`; any further elements are zero.
        QICAD_INLINE constexpr Vector(T x, T y) noexcept
            requires(N >= 2)
            : _elements{} {
            _elements[0] = x;
            _elements[1] = y;
        }

        /// `x`, `y` and `z`; any further elements are zero.
        QICAD_INLINE constexpr Vector(T x, T y, T z) noexcept
            requires(N >= 3)
            : _elements{} {
            _elements[0] = x;
            _elements[1] = y;
            _elements[2] = z;
        }

        /// `x`, `y`, `z` and `w`; any further elements are zero.
        QICAD_INLINE constexpr Vector(T x, T y, T z, T w) noexcept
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
        /// @}

        /// @name Elements
        /// @{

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

        /// Element `index`.
        [[nodiscard]] constexpr T& operator[](std::size_t index) noexcept {
            assert(index < N);
            return _elements[index];
        }

        /// The elements by name: x, y, z, w for coordinates, and r, g, b, a or
        /// red, green, blue, alpha for colours, are the first four elements.
        [[nodiscard]] constexpr const T& x() const noexcept { return _elements[0]; }

        /// The first element.
        [[nodiscard]] constexpr T& x() noexcept { return _elements[0]; }

        /// The second element.
        [[nodiscard]] constexpr const T& y() const noexcept
            requires(N >= 2)
        {
            return _elements[1];
        }

        /// The second element.
        [[nodiscard]] constexpr T& y() noexcept
            requires(N >= 2)
        {
            return _elements[1];
        }

        /// The third element.
        [[nodiscard]] constexpr const T& z() const noexcept
            requires(N >= 3)
        {
            return _elements[2];
        }

        /// The third element.
        [[nodiscard]] constexpr T& z() noexcept
            requires(N >= 3)
        {
            return _elements[2];
        }

        /// The fourth element.
        [[nodiscard]] constexpr const T& w() const noexcept
            requires(N >= 4)
        {
            return _elements[3];
        }

        /// The fourth element.
        [[nodiscard]] constexpr T& w() noexcept
            requires(N >= 4)
        {
            return _elements[3];
        }

        /// The first element, as a colour's red.
        [[nodiscard]] constexpr const T& r() const noexcept { return x(); }

        /// The first element, as a colour's red.
        [[nodiscard]] constexpr T& r() noexcept { return x(); }

        /// The second element, as a colour's green.
        [[nodiscard]] constexpr const T& g() const noexcept
            requires(N >= 2)
        {
            return y();
        }

        /// The second element, as a colour's green.
        [[nodiscard]] constexpr T& g() noexcept
            requires(N >= 2)
        {
            return y();
        }

        /// The third element, as a colour's blue.
        [[nodiscard]] constexpr const T& b() const noexcept
            requires(N >= 3)
        {
            return z();
        }

        /// The third element, as a colour's blue.
        [[nodiscard]] constexpr T& b() noexcept
            requires(N >= 3)
        {
            return z();
        }

        /// The fourth element, as a colour's alpha.
        [[nodiscard]] constexpr const T& a() const noexcept
            requires(N >= 4)
        {
            return w();
        }

        /// The fourth element, as a colour's alpha.
        [[nodiscard]] constexpr T& a() noexcept
            requires(N >= 4)
        {
            return w();
        }

        /// The first element, as a colour's red.
        [[nodiscard]] constexpr const T& red() const noexcept { return x(); }

        /// The first element, as a colour's red.
        [[nodiscard]] constexpr T& red() noexcept { return x(); }

        /// The second element, as a colour's green.
        [[nodiscard]] constexpr const T& green() const noexcept
            requires(N >= 2)
        {
            return y();
        }

        /// The second element, as a colour's green.
        [[nodiscard]] constexpr T& green() noexcept
            requires(N >= 2)
        {
            return y();
        }

        /// The third element, as a colour's blue.
        [[nodiscard]] constexpr const T& blue() const noexcept
            requires(N >= 3)
        {
            return z();
        }

        /// The third element, as a colour's blue.
        [[nodiscard]] constexpr T& blue() noexcept
            requires(N >= 3)
        {
            return z();
        }

        /// The fourth element, as a colour's alpha.
        [[nodiscard]] constexpr const T& alpha() const noexcept
            requires(N >= 4)
        {
            return w();
        }

        /// The fourth element, as a colour's alpha.
        [[nodiscard]] constexpr T& alpha() noexcept
            requires(N >= 4)
        {
            return w();
        }
        /// @}

        /// @name Scalar arithmetic
        /// @{

        /// Add `scalar` to every element.
        QICAD_INLINE constexpr Vector& operator+=(T scalar) noexcept {
            return apply([scalar](T e) { return e + scalar; });
        }

        /// Take `scalar` from every element.
        QICAD_INLINE constexpr Vector& operator-=(T scalar) noexcept {
            return apply([scalar](T e) { return e - scalar; });
        }

        /// Multiply every element by `scalar`.
        QICAD_INLINE constexpr Vector& operator*=(T scalar) noexcept {
            return apply([scalar](T e) { return e * scalar; });
        }

        /// Divide every element by `scalar`.
        QICAD_INLINE constexpr Vector& operator/=(T scalar) noexcept {
            return apply([scalar](T e) { return e / scalar; });
        }

        /// `v` with `scalar` added to every element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator+(Vector v, T scalar) noexcept { return v += scalar; }

        /// `v` with `scalar` added to every element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator+(T scalar, Vector v) noexcept { return v += scalar; }
        
        /// `v` with every element's sign changed.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator-(Vector v) noexcept {
            for (size_t x = 0; x < N; ++ x) {
                v[x] = -v[x];
            }
            return v;
        }
        
        /// `v` with `scalar` taken from every element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator-(Vector v, T scalar) noexcept { return v -= scalar; }

        /// `v` with every element multiplied by `scalar`.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator*(Vector v, T scalar) noexcept { return v *= scalar; }

        /// `v` with every element multiplied by `scalar`.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator*(T scalar, Vector v) noexcept { return v *= scalar; }

        /// `v` with every element divided by `scalar`.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator/(Vector v, T scalar) noexcept { return v /= scalar; }

        /// `scalar` divided by each element of `v`.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator/(T scalar, Vector v) noexcept {
            for (size_t i = 0; i < N; ++i) {
                v[i] = scalar / v[i];
            }
            return v;
        }
        /// @}

        /// @name Piecewise arithmetic
        /// @{

        /// Add `other`, element by element.
        QICAD_INLINE constexpr Vector& operator+=(const Vector& other) noexcept { return apply(other, std::plus<>{}); }

        /// Take `other` away, element by element.
        QICAD_INLINE constexpr Vector& operator-=(const Vector& other) noexcept { return apply(other, std::minus<>{}); }

        /// Multiply by `other`, element by element.
        QICAD_INLINE constexpr Vector& operator*=(const Vector& other) noexcept { return apply(other, std::multiplies<>{}); }

        /// Divide by `other`, element by element.
        QICAD_INLINE constexpr Vector& operator/=(const Vector& other) noexcept { return apply(other, std::divides<>{}); }

        /// The sum, element by element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator+(Vector v, const Vector& other) noexcept { return v += other; }

        /// The difference, element by element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator-(Vector v, const Vector& other) noexcept { return v -= other; }

        /// The product, element by element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator*(Vector v, const Vector& other) noexcept { return v *= other; }

        /// The quotient, element by element.
        QICAD_INLINE [[nodiscard]] friend constexpr Vector operator/(Vector v, const Vector& other) noexcept { return v /= other; }
        /// @}

        /// @name Geometry
        /// @{

        /// The sum of the products of corresponding elements.
        QICAD_INLINE [[nodiscard]] constexpr T dot(const Vector& other) const noexcept {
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
        QICAD_INLINE [[nodiscard]] Real magnitude() const noexcept {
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
        /// @}

        /// @name Comparison
        /// @{

        friend constexpr bool operator==(const Vector&, const Vector&) noexcept = default;
        /// @}

    private:
        template <class F>
        QICAD_INLINE constexpr Vector& apply(F f) noexcept {
            for (T& e : _elements) {
                e = static_cast<T>(f(e));
            }
            return *this;
        }

        template <class F>
        QICAD_INLINE constexpr Vector& apply(const Vector& other, F f) noexcept {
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

    /// @name Common vectors
    /// @{

    /// A Vector of floats, in 2 dimensions.
    using Vector2f = Vector<2, float>;
    /// A Vector of doubles, in 2 dimensions.
    using Vector2d = Vector<2, double>;
    /// A Vector of floats, in 3 dimensions.
    using Vector3f = Vector<3, float>;
    /// A Vector of doubles, in 3 dimensions.
    using Vector3d = Vector<3, double>;
    /// A Vector of floats, in 4 dimensions.
    using Vector4f = Vector<4, float>;
    /// A Vector of doubles, in 4 dimensions.
    using Vector4d = Vector<4, double>;

    /// A point in the plane, as floats.
    using Point2f = Vector2f;
    /// A point in the plane, as doubles.
    using Point2d = Vector2d;
    /// A point in space, as floats.
    using Point3f = Vector3f;
    /// A point in space, as doubles.
    using Point3d = Vector3d;
    /// A point in space in homogeneous coordinates, as floats.
    using Point4f = Vector4f;
    /// A point in space in homogeneous coordinates, as doubles.
    using Point4d = Vector4d;

    /// A colour in 8 bits each of red, green and blue.
    using Color3u8 = Vector<3, std::uint8_t>;
    /// A colour in 16 bits each of red, green and blue.
    using Color3u16 = Vector<3, std::uint16_t>;
    /// A Vector of floats, in 3 dimensions.
    using Color3f = Vector<3, float>;
    /// A colour in 8 bits each of red, green, blue and alpha.
    using Color4u8 = Vector<4, std::uint8_t>;
    /// A colour in 16 bits each of red, green, blue and alpha.
    using Color4u16 = Vector<4, std::uint16_t>;
    /// A Vector of floats, in 4 dimensions.
    using Color4f = Vector<4, float>;
    /// @}

}  // namespace qicad::geo

namespace qicad {

    using geo::to_string;
    using geo::Vector;

    using geo::Vector2d;
    using geo::Vector2f;
    using geo::Vector3d;
    using geo::Vector3f;
    using geo::Vector4d;
    using geo::Vector4f;

    using geo::Point2d;
    using geo::Point2f;
    using geo::Point3d;
    using geo::Point3f;
    using geo::Point4d;
    using geo::Point4f;

    using geo::Color3f;
    using geo::Color3u16;
    using geo::Color3u8;
    using geo::Color4f;
    using geo::Color4u16;
    using geo::Color4u8;

}  // namespace qicad

/// Vectors hash by their elements, so they can key unordered containers.
template <std::size_t N, class T>
    requires(N >= 1 && std::is_arithmetic_v<T>)
struct std::hash<qicad::geo::Vector<N, T>> {
    /// The hash of every element of `v`.
    [[nodiscard]] std::size_t operator()(const qicad::geo::Vector<N, T>& v) const noexcept {
        std::size_t seed = N;
        for (std::size_t i = 0; i < N; ++i) {
            seed ^= std::hash<T>{}(v[i]) + static_cast<std::size_t>(0x9e3779b97f4a7c15ULL) + (seed << 6) + (seed >> 2);
        }
        return seed;
    }
};
