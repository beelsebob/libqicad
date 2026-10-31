// An angle that remembers the unit it is held in, so code that builds or reads
// one always names its unit, and converting between degrees and radians
// happens in one place.  Angle, AngleUnit, to_string and the common angle
// types are also available in the kicad namespace.
#pragma once

#include <cmath>
#include <compare>
#include <concepts>
#include <format>
#include <numbers>
#include <string>

namespace kicad::geo {

    /// The units an Angle may be held in.
    enum class AngleUnit {
        Radians,
        Degrees,
        /// Tenths of a degree, as symbol-library text stores its angle.
        TenthsOfDegree,
    };

    /// An angle, held as a `T` in a unit.
    ///
    /// An angle is built by naming its unit (`Angled::degrees(90)`) and read in
    /// the unit wanted (`angle.radians()`), so the unit is written wherever an
    /// angle meets a plain number.  The value is kept exactly as given and is
    /// converted only when read in another unit, so an angle read from a file
    /// in degrees and written back in degrees is unchanged.  A positive angle
    /// turns the x axis toward the y axis.
    template <std::floating_point T>
    class Angle {
    public:
        using value_type = T;

        // --- construction ------------------------------------------------------

        /// A zero angle, held in degrees.
        constexpr Angle() noexcept = default;

        /// `value` in `unit`.
        constexpr Angle(T value, AngleUnit unit) noexcept : _value(value), _unit(unit) {}

        /// `other`'s value converted to `T`, in the same unit.
        template <std::floating_point U>
            requires(!std::is_same_v<U, T>)
        explicit constexpr Angle(const Angle<U>& other) noexcept : _value(static_cast<T>(other.value())), _unit(other.unit()) {}

        [[nodiscard]] static constexpr Angle radians(T value) noexcept { return Angle(value, AngleUnit::Radians); }

        [[nodiscard]] static constexpr Angle degrees(T value) noexcept { return Angle(value, AngleUnit::Degrees); }

        [[nodiscard]] static constexpr Angle tenthsOfDegree(T value) noexcept { return Angle(value, AngleUnit::TenthsOfDegree); }

        // --- the value ---------------------------------------------------------

        /// The value as held, in unit().
        [[nodiscard]] constexpr T value() const noexcept { return _value; }

        [[nodiscard]] constexpr AngleUnit unit() const noexcept { return _unit; }

        /// The angle in `unit`: the held value when that is its unit, and
        /// otherwise the value converted.
        [[nodiscard]] constexpr T in(AngleUnit unit) const noexcept {
            if (unit == _unit) {
                return _value;
            }
            return fromDegrees(toDegrees(_value, _unit), unit);
        }

        [[nodiscard]] constexpr T radians() const noexcept { return in(AngleUnit::Radians); }

        [[nodiscard]] constexpr T degrees() const noexcept { return in(AngleUnit::Degrees); }

        [[nodiscard]] constexpr T tenthsOfDegree() const noexcept { return in(AngleUnit::TenthsOfDegree); }

        /// The same angle held in `unit`.
        [[nodiscard]] constexpr Angle to(AngleUnit unit) const noexcept { return Angle(in(unit), unit); }

        // --- geometry -----------------------------------------------------------

        [[nodiscard]] T sin() const noexcept { return std::sin(radians()); }

        [[nodiscard]] T cos() const noexcept { return std::cos(radians()); }

        [[nodiscard]] T tan() const noexcept { return std::tan(radians()); }

        /// The same direction as an angle from zero up to (not including) a
        /// full turn, in the same unit.
        [[nodiscard]] Angle normalised() const noexcept {
            const T turn = fromDegrees(T{360}, _unit);
            T value = std::fmod(_value, turn);
            if (value < T{}) {
                value += turn;
            }
            // A tiny negative value can round up to a whole turn; adding zero
            // turns negative zero positive.
            return Angle(value == turn ? T{} : value + T{}, _unit);
        }

        /// The same direction as an angle from minus a half turn up to (not
        /// including) a half turn, in the same unit.
        [[nodiscard]] Angle normalisedSigned() const noexcept {
            const T half = fromDegrees(T{180}, _unit);
            return Angle(Angle(_value + half, _unit).normalised().value() - half, _unit);
        }

        /// Whether the angle is a whole number of quarter turns, as 0, 90, 180
        /// and 270 degrees (and their multiples) are.  Compared in degrees, so
        /// an angle held in radians is cardinal only when it converts exactly.
        [[nodiscard]] bool isCardinal() const noexcept {
            const T d = to(AngleUnit::Degrees).normalised().value();
            return d == T{0} || d == T{90} || d == T{180} || d == T{270};
        }

        // --- arithmetic ----------------------------------------------------------

        /// Sums and differences are held in the left operand's unit, the right
        /// one being converted to it when its unit differs.
        constexpr Angle& operator+=(const Angle& other) noexcept {
            _value += other.in(_unit);
            return *this;
        }

        constexpr Angle& operator-=(const Angle& other) noexcept {
            _value -= other.in(_unit);
            return *this;
        }

        constexpr Angle& operator*=(T scalar) noexcept {
            _value *= scalar;
            return *this;
        }

        constexpr Angle& operator/=(T scalar) noexcept {
            _value /= scalar;
            return *this;
        }

        [[nodiscard]] constexpr Angle operator-() const noexcept { return Angle(-_value, _unit); }

        [[nodiscard]] friend constexpr Angle operator+(Angle a, const Angle& b) noexcept { return a += b; }

        [[nodiscard]] friend constexpr Angle operator-(Angle a, const Angle& b) noexcept { return a -= b; }

        [[nodiscard]] friend constexpr Angle operator*(Angle a, T scalar) noexcept { return a *= scalar; }

        [[nodiscard]] friend constexpr Angle operator*(T scalar, Angle a) noexcept { return a *= scalar; }

        [[nodiscard]] friend constexpr Angle operator/(Angle a, T scalar) noexcept { return a /= scalar; }

        // --- comparison --------------------------------------------------------

        /// Angles held in the same unit compare by their values; angles held in
        /// different units compare in radians, so `degrees(180)` and
        /// `radians(pi)` are equal only if the conversion is exact.
        friend constexpr bool operator==(const Angle& a, const Angle& b) noexcept {
            return a._unit == b._unit ? a._value == b._value : a.radians() == b.radians();
        }

        friend constexpr std::partial_ordering operator<=>(const Angle& a, const Angle& b) noexcept {
            return a._unit == b._unit ? a._value <=> b._value : a.radians() <=> b.radians();
        }

    private:
        static constexpr T toDegrees(T value, AngleUnit unit) noexcept {
            switch (unit) {
                case AngleUnit::Radians:
                    return value * T{180} / std::numbers::pi_v<T>;
                case AngleUnit::TenthsOfDegree:
                    return value / T{10};
                case AngleUnit::Degrees:
                    break;
            }
            return value;
        }

        static constexpr T fromDegrees(T value, AngleUnit unit) noexcept {
            switch (unit) {
                case AngleUnit::Radians:
                    return value * std::numbers::pi_v<T> / T{180};
                case AngleUnit::TenthsOfDegree:
                    return value * T{10};
                case AngleUnit::Degrees:
                    break;
            }
            return value;
        }

        T _value{};
        AngleUnit _unit = AngleUnit::Degrees;
    };

    /// The value in its shortest exact form and its unit: `90°`, `1.5 rad`, or
    /// `900 tenths of a degree`.
    template <std::floating_point T>
    [[nodiscard]] std::string to_string(const Angle<T>& angle) {
        switch (angle.unit()) {
            case AngleUnit::Radians:
                return std::format("{} rad", angle.value());
            case AngleUnit::TenthsOfDegree:
                return std::format("{} tenths of a degree", angle.value());
            case AngleUnit::Degrees:
                break;
        }
        return std::format("{}°", angle.value());
    }

    // --- common angles ----------------------------------------------------------

    using Anglef = Angle<float>;
    using Angled = Angle<double>;

}  // namespace kicad::geo

namespace kicad {

    using geo::Angle;
    using geo::AngleUnit;
    using geo::to_string;

    using geo::Angled;
    using geo::Anglef;

}  // namespace kicad
