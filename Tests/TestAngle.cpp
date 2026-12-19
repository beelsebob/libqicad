/// @file
/// Angles, and the units they hold.
#include <cmath>
#include <numbers>
#include <string>
#include <type_traits>

#include "QiCad/Geometry/Angle.hpp"
#include "TestFramework.hpp"

using qicad::geo::Angle;
using qicad::geo::Angled;
using qicad::geo::Anglef;
using qicad::geo::AngleUnit;

namespace {

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    constexpr double pi = std::numbers::pi;

    // A bare number is not an angle: the unit has to be named.
    static_assert(!std::is_convertible_v<double, Angled>);
    static_assert(!std::is_constructible_v<Angled, double>);

    // Building, converting and adding angles work at compile time.
    static_assert(Angled::tenthsOfDegree(900).degrees() == 90.0);
    static_assert(Angled::degrees(90) + Angled::degrees(45) == Angled::degrees(135));
    static_assert(Angled().unit() == AngleUnit::Degrees && Angled().value() == 0.0);

}  // namespace

TEST_CASE("angle: holds its value in the unit it was given") {
    const Angled right = Angled::degrees(90);
    CHECK(right.unit() == AngleUnit::Degrees);
    CHECK_EQ(right.value(), 90.0);
    CHECK_EQ(right.degrees(), 90.0);
    CHECK(near(right.radians(), pi / 2));
    CHECK_EQ(right.tenthsOfDegree(), 900.0);

    // Read in its own unit, a value is returned exactly as given.
    CHECK_EQ(Angled::degrees(0.1).degrees(), 0.1);
    CHECK_EQ(Angled::radians(0.1).radians(), 0.1);
    CHECK_EQ(Angled::tenthsOfDegree(0.1).tenthsOfDegree(), 0.1);

    CHECK(near(Angled::radians(pi).degrees(), 180.0));
    CHECK_EQ(Angled::tenthsOfDegree(450).degrees(), 45.0);
    CHECK_EQ(Angled(30, AngleUnit::Degrees), Angled::degrees(30));
}

TEST_CASE("angle: converts to another unit on request") {
    const Angled half = Angled::degrees(180).to(AngleUnit::Radians);
    CHECK(half.unit() == AngleUnit::Radians);
    CHECK(near(half.value(), pi));
    CHECK(Angled::degrees(45).to(AngleUnit::TenthsOfDegree).unit() == AngleUnit::TenthsOfDegree);
    CHECK_EQ(Angled::degrees(45).to(AngleUnit::TenthsOfDegree).value(), 450.0);

    const Anglef narrowed(Angled::degrees(30));
    CHECK(narrowed.unit() == AngleUnit::Degrees);
    CHECK_EQ(narrowed.value(), 30.0f);
}

TEST_CASE("angle: arithmetic keeps the left operand's unit") {
    CHECK_EQ(Angled::degrees(10) + Angled::degrees(20), Angled::degrees(30));
    CHECK_EQ(Angled::degrees(10) - Angled::degrees(20), Angled::degrees(-10));
    CHECK_EQ(-Angled::degrees(10), Angled::degrees(-10));
    CHECK_EQ(Angled::degrees(10) * 3.0, Angled::degrees(30));
    CHECK_EQ(3.0 * Angled::degrees(10), Angled::degrees(30));
    CHECK_EQ(Angled::degrees(30) / 2.0, Angled::degrees(15));

    const Angled mixed = Angled::degrees(90) + Angled::tenthsOfDegree(450);
    CHECK(mixed.unit() == AngleUnit::Degrees);
    CHECK_EQ(mixed.value(), 135.0);

    const Angled turned = Angled::radians(pi) + Angled::degrees(90);
    CHECK(turned.unit() == AngleUnit::Radians);
    CHECK(near(turned.value(), 3 * pi / 2));
}

TEST_CASE("angle: compares as the same angle across units") {
    CHECK(Angled::degrees(90) == Angled::tenthsOfDegree(900));
    CHECK(Angled::degrees(90) != Angled::degrees(-270));  // the same direction, but not the same angle
    CHECK(Angled::degrees(0) == Angled::radians(0));
    CHECK(Angled::degrees(-0.0) == Angled::degrees(0));
    CHECK(Angled::degrees(10) < Angled::degrees(20));
    CHECK(Angled::radians(1) > Angled::degrees(45));
    CHECK(!(Angled::degrees(std::nan("")) == Angled::degrees(std::nan(""))));
}

TEST_CASE("angle: normalises into one turn") {
    CHECK_EQ(Angled::degrees(-90).normalised(), Angled::degrees(270));
    CHECK_EQ(Angled::degrees(720).normalised(), Angled::degrees(0));
    CHECK_EQ(Angled::degrees(400).normalised(), Angled::degrees(40));
    CHECK_EQ(Angled::tenthsOfDegree(-900).normalised().value(), 2700.0);
    CHECK(!std::signbit(Angled::degrees(-0.0).normalised().value()));
    CHECK(!std::signbit(Angled::degrees(-360).normalised().value()));

    const Angled r = Angled::radians(-pi / 2).normalised();
    CHECK(r.unit() == AngleUnit::Radians);
    CHECK(near(r.value(), 3 * pi / 2));
}

TEST_CASE("angle: recognises quarter turns") {
    for (const double degrees : {0.0, 90.0, 180.0, 270.0, 360.0, -90.0, 450.0, -720.0}) {
        CHECK(Angled::degrees(degrees).isCardinal());
    }
    CHECK(Angled::tenthsOfDegree(900).isCardinal());
    CHECK(!Angled::degrees(45).isCardinal());
    CHECK(!Angled::degrees(90.5).isCardinal());
    CHECK(!Angled::tenthsOfDegree(90).isCardinal());
}

TEST_CASE("angle: trigonometry works in any unit") {
    CHECK(near(Angled::degrees(30).sin(), 0.5));
    CHECK(near(Angled::degrees(60).cos(), 0.5));
    CHECK(near(Angled::tenthsOfDegree(450).tan(), 1.0));
    CHECK(near(Angled::radians(pi / 2).sin(), 1.0));
}

TEST_CASE("angle: to_string names the unit it is held in") {
    CHECK_EQ(qicad::to_string(Angled::degrees(90)), std::string("90°"));
    CHECK_EQ(qicad::to_string(Angled::radians(1.5)), std::string("1.5 rad"));
    CHECK_EQ(qicad::to_string(Angled::tenthsOfDegree(900)), std::string("900 tenths of a degree"));
    CHECK_EQ(qicad::to_string(Angle<float>::degrees(0.5f)), std::string("0.5°"));
}
